#[allow(dead_code, non_camel_case_types)]
mod abi_check_common {
    use core::ffi::{c_char, CStr};

    #[repr(C)]
    pub struct tpp_abi_field_t {
        pub name: *const c_char,
        pub struct_size: usize,
        pub struct_align: usize,
        pub field_offset: usize,
        pub field_size: usize,
    }

    #[repr(C)]
    pub struct tpp_abi_u64_const_t {
        pub name: *const c_char,
        pub value: u64,
    }

    #[repr(C)]
    pub struct tpp_abi_i64_const_t {
        pub name: *const c_char,
        pub value: i64,
    }

    #[repr(C)]
    pub struct tpp_abi_f64_const_t {
        pub name: *const c_char,
        pub value: f64,
    }

    pub struct RustFieldDesc {
        pub name: &'static str,
        pub struct_size: usize,
        pub struct_align: usize,
        pub field_offset: usize,
        pub field_size: usize,
    }

    pub const fn field_size_of<T, F>(_: fn(&T) -> &F) -> usize {
        core::mem::size_of::<F>()
    }

    fn c_name(ptr: *const c_char) -> &'static str {
        assert!(!ptr.is_null(), "C ABI table entry had NULL name");
        unsafe { CStr::from_ptr(ptr) }
            .to_str()
            .expect("C ABI table entry name must be valid UTF-8")
    }

    pub fn assert_fields_match(
        rust_fields: &[RustFieldDesc],
        c_ptr: *const tpp_abi_field_t,
        c_len: usize,
    ) {
        assert!(!c_ptr.is_null(), "C ABI field table pointer was NULL");
        assert_eq!(
            rust_fields.len(),
            c_len,
            "Rust and C ABI field table lengths differ"
        );
        let c_fields = unsafe { core::slice::from_raw_parts(c_ptr, c_len) };
        for (r, c) in rust_fields.iter().zip(c_fields.iter()) {
            let cname = c_name(c.name);
            assert_eq!(r.name, cname, "ABI field table ordering/name mismatch");
            assert_eq!(
                r.struct_size, c.struct_size,
                "struct size mismatch for {cname}: Rust={}, C={}",
                r.struct_size, c.struct_size
            );
            assert_eq!(
                r.struct_align, c.struct_align,
                "struct align mismatch for {cname}: Rust={}, C={}",
                r.struct_align, c.struct_align
            );
            assert_eq!(
                r.field_offset, c.field_offset,
                "field offset mismatch for {cname}: Rust={}, C={}",
                r.field_offset, c.field_offset
            );
            assert_eq!(
                r.field_size, c.field_size,
                "field size mismatch for {cname}: Rust={}, C={}",
                r.field_size, c.field_size
            );
        }
    }

    pub fn assert_u64_consts_match(
        rust_consts: &[(&'static str, u64)],
        c_ptr: *const tpp_abi_u64_const_t,
        c_len: usize,
    ) {
        assert!(!c_ptr.is_null(), "C ABI u64 const table pointer was NULL");
        assert_eq!(
            rust_consts.len(),
            c_len,
            "Rust and C ABI u64 const table lengths differ"
        );
        let c_consts = unsafe { core::slice::from_raw_parts(c_ptr, c_len) };
        for (&(rname, rval), c) in rust_consts.iter().zip(c_consts.iter()) {
            let cname = c_name(c.name);
            assert_eq!(rname, cname, "ABI u64 const table ordering/name mismatch");
            assert_eq!(
                rval, c.value,
                "u64 const mismatch for {cname}: Rust={rval}, C={}",
                c.value
            );
        }
    }

    pub fn assert_i64_consts_match(
        rust_consts: &[(&'static str, i64)],
        c_ptr: *const tpp_abi_i64_const_t,
        c_len: usize,
    ) {
        assert!(!c_ptr.is_null(), "C ABI i64 const table pointer was NULL");
        assert_eq!(
            rust_consts.len(),
            c_len,
            "Rust and C ABI i64 const table lengths differ"
        );
        let c_consts = unsafe { core::slice::from_raw_parts(c_ptr, c_len) };
        for (&(rname, rval), c) in rust_consts.iter().zip(c_consts.iter()) {
            let cname = c_name(c.name);
            assert_eq!(rname, cname, "ABI i64 const table ordering/name mismatch");
            assert_eq!(
                rval, c.value,
                "i64 const mismatch for {cname}: Rust={rval}, C={}",
                c.value
            );
        }
    }

    pub fn assert_f64_consts_match(
        rust_consts: &[(&'static str, f64)],
        c_ptr: *const tpp_abi_f64_const_t,
        c_len: usize,
    ) {
        assert!(!c_ptr.is_null(), "C ABI f64 const table pointer was NULL");
        assert_eq!(
            rust_consts.len(),
            c_len,
            "Rust and C ABI f64 const table lengths differ"
        );
        let c_consts = unsafe { core::slice::from_raw_parts(c_ptr, c_len) };
        for (&(rname, rval), c) in rust_consts.iter().zip(c_consts.iter()) {
            let cname = c_name(c.name);
            assert_eq!(rname, cname, "ABI f64 const table ordering/name mismatch");
            assert_eq!(
                rval.to_bits(),
                c.value.to_bits(),
                "f64 const mismatch for {cname}: Rust={rval:?}, C={:?}",
                c.value
            );
        }
    }
}

#[allow(unused_macros)]
macro_rules! rust_abi_type {
    ($ty:ty) => {
        abi_check_common::RustFieldDesc {
            name: stringify!($ty),
            struct_size: core::mem::size_of::<$ty>(),
            struct_align: core::mem::align_of::<$ty>(),
            field_offset: 0,
            field_size: core::mem::size_of::<$ty>(),
        }
    };
}

#[allow(unused_macros)]
macro_rules! rust_abi_field {
    ($ty:ty, $field:ident) => {
        rust_abi_field!($ty, $field, stringify!($field))
    };
    ($ty:ty, $field:ident, $c_name:expr) => {
        abi_check_common::RustFieldDesc {
            name: concat!(stringify!($ty), ".", $c_name),
            struct_size: core::mem::size_of::<$ty>(),
            struct_align: core::mem::align_of::<$ty>(),
            field_offset: core::mem::offset_of!($ty, $field),
            field_size: abi_check_common::field_size_of::<$ty, _>(|v| &v.$field),
        }
    };
}

#[allow(unused_macros)]
macro_rules! rust_abi_u64 {
    ($c:ident) => {
        (stringify!($c), $c as u64)
    };
}

#[allow(unused_macros)]
macro_rules! rust_abi_i64 {
    ($c:ident) => {
        (stringify!($c), $c as i64)
    };
}

#[allow(unused_macros)]
macro_rules! rust_abi_f64 {
    ($c:ident) => {
        (stringify!($c), $c as f64)
    };
}
