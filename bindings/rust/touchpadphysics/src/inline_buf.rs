use core::fmt;
use core::iter::FusedIterator;
use core::mem::MaybeUninit;

/// Fixed-capacity inline buffer for `Copy` elements with zero heap allocation.
#[derive(Copy, Clone)]
pub(crate) struct InlineBuf<T: Copy, const N: usize> {
    buf: [MaybeUninit<T>; N],
    len: usize,
}

impl<T: Copy, const N: usize> InlineBuf<T, N> {
    pub(crate) const fn new() -> Self {
        Self {
            buf: [const { MaybeUninit::uninit() }; N],
            len: 0,
        }
    }

    pub(crate) fn push(&mut self, value: T) -> bool {
        if self.len < N {
            self.buf[self.len].write(value);
            self.len += 1;
            true
        } else {
            false
        }
    }

    pub(crate) fn len(&self) -> usize {
        self.len
    }

    pub(crate) fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub(crate) fn as_slice(&self) -> &[T] {
        // SAFETY: `self.buf[..self.len]` is initialized and `self.len <= N`.
        unsafe { core::slice::from_raw_parts(self.buf.as_ptr().cast::<T>(), self.len) }
    }
}

impl<T: Copy, const N: usize> Default for InlineBuf<T, N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<T: Copy + fmt::Debug, const N: usize> fmt::Debug for InlineBuf<T, N> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        fmt::Debug::fmt(self.as_slice(), f)
    }
}

impl<T: Copy + PartialEq, const N: usize> PartialEq for InlineBuf<T, N> {
    fn eq(&self, other: &Self) -> bool {
        self.as_slice() == other.as_slice()
    }
}

impl<T: Copy + Eq, const N: usize> Eq for InlineBuf<T, N> {}

#[derive(Clone)]
pub(crate) struct InlineBufIntoIter<T: Copy, const N: usize> {
    buf: InlineBuf<T, N>,
    idx: usize,
}

impl<T: Copy + fmt::Debug, const N: usize> fmt::Debug for InlineBufIntoIter<T, N> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        fmt::Debug::fmt(&self.buf.as_slice()[self.idx..], f)
    }
}

impl<T: Copy, const N: usize> IntoIterator for InlineBuf<T, N> {
    type Item = T;
    type IntoIter = InlineBufIntoIter<T, N>;

    fn into_iter(self) -> Self::IntoIter {
        InlineBufIntoIter { buf: self, idx: 0 }
    }
}

impl<T: Copy, const N: usize> Iterator for InlineBufIntoIter<T, N> {
    type Item = T;

    fn next(&mut self) -> Option<Self::Item> {
        if self.idx >= self.buf.len {
            return None;
        }
        // SAFETY: `self.idx < self.buf.len <= N`, so the slot was initialized by `push`.
        let item = unsafe { self.buf.buf[self.idx].assume_init() };
        self.idx += 1;
        Some(item)
    }

    fn size_hint(&self) -> (usize, Option<usize>) {
        let rem = self.buf.len - self.idx;
        (rem, Some(rem))
    }
}

impl<T: Copy, const N: usize> ExactSizeIterator for InlineBufIntoIter<T, N> {
    fn len(&self) -> usize {
        self.buf.len - self.idx
    }
}

impl<T: Copy, const N: usize> FusedIterator for InlineBufIntoIter<T, N> {}

macro_rules! impl_inline_batch {
    ($batch:ident, $iter:ident, $item:ty, $field:ident, $cap:expr, $noun:literal) => {
        impl $batch {
            #[doc = concat!("Returns the number of ", $noun, " in this batch.")]
            pub fn len(&self) -> usize {
                self.$field.len()
            }

            #[doc = concat!("Returns `true` when this batch contains no ", $noun, ".")]
            pub fn is_empty(&self) -> bool {
                self.$field.is_empty()
            }

            #[doc = concat!("Returns the ", $noun, " in this batch as a slice.")]
            pub fn as_slice(&self) -> &[$item] {
                self.$field.as_slice()
            }

            #[doc = concat!("Returns a borrowing iterator over the ", $noun, " in this batch.")]
            pub fn iter(&self) -> core::slice::Iter<'_, $item> {
                self.$field.as_slice().iter()
            }
        }

        impl AsRef<[$item]> for $batch {
            fn as_ref(&self) -> &[$item] {
                self.as_slice()
            }
        }

        #[doc = concat!("By-value iterator over a [`", stringify!($batch), "`].")]
        #[derive(Debug, Clone)]
        pub struct $iter(crate::inline_buf::InlineBufIntoIter<$item, $cap>);

        impl Iterator for $iter {
            type Item = $item;

            fn next(&mut self) -> Option<Self::Item> {
                self.0.next()
            }

            fn size_hint(&self) -> (usize, Option<usize>) {
                self.0.size_hint()
            }
        }

        impl ExactSizeIterator for $iter {
            fn len(&self) -> usize {
                self.0.len()
            }
        }

        impl core::iter::FusedIterator for $iter {}

        impl IntoIterator for $batch {
            type Item = $item;
            type IntoIter = $iter;

            fn into_iter(self) -> Self::IntoIter {
                $iter(self.$field.into_iter())
            }
        }

        impl<'a> IntoIterator for &'a $batch {
            type Item = &'a $item;
            type IntoIter = core::slice::Iter<'a, $item>;

            fn into_iter(self) -> Self::IntoIter {
                self.iter()
            }
        }
    };
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn push_saturates_at_capacity_and_copies() {
        let mut buf = InlineBuf::<u32, 3>::new();
        assert!(buf.is_empty());
        assert_eq!(buf.len(), 0);
        assert_eq!(buf.as_slice(), &[]);

        assert!(buf.push(10));
        assert!(buf.push(20));
        assert!(buf.push(30));
        assert!(!buf.push(40));
        assert!(!buf.is_empty());
        assert_eq!(buf.len(), 3);
        assert_eq!(buf.as_slice(), &[10, 20, 30]);

        let copied = buf;
        assert_eq!(copied, buf);
        assert_eq!(copied.as_slice(), &[10, 20, 30]);
    }

    #[test]
    fn into_iter_exact_size_and_fused() {
        let mut buf = InlineBuf::<u32, 4>::default();
        buf.push(1);
        buf.push(2);

        let mut iter = buf.into_iter();
        assert_eq!(iter.len(), 2);
        assert_eq!(iter.size_hint(), (2, Some(2)));
        assert_eq!(iter.next(), Some(1));
        assert_eq!(iter.len(), 1);
        assert_eq!(iter.next(), Some(2));
        assert_eq!(iter.len(), 0);
        assert_eq!(iter.next(), None);
        assert_eq!(iter.next(), None);
    }
}
