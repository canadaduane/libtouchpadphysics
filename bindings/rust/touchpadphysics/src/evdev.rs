use core::fmt;
use core::mem::MaybeUninit;
use core::ptr::NonNull;

use touchpadphysics_sys as sys;

use crate::inline_buf::InlineBuf;
use crate::{Contact, DeviceInfo};

pub const EV_SYN: u16 = sys::TPP_EV_SYN;
pub const EV_KEY: u16 = sys::TPP_EV_KEY;
pub const EV_ABS: u16 = sys::TPP_EV_ABS;
pub const SYN_REPORT: u16 = sys::TPP_SYN_REPORT;
pub const SYN_DROPPED: u16 = sys::TPP_SYN_DROPPED;
pub const ABS_MT_SLOT: u16 = sys::TPP_ABS_MT_SLOT;
pub const ABS_MT_TOUCH_MAJOR: u16 = sys::TPP_ABS_MT_TOUCH_MAJOR;
pub const ABS_MT_TOUCH_MINOR: u16 = sys::TPP_ABS_MT_TOUCH_MINOR;
pub const ABS_MT_ORIENTATION: u16 = sys::TPP_ABS_MT_ORIENTATION;
pub const ABS_MT_POSITION_X: u16 = sys::TPP_ABS_MT_POSITION_X;
pub const ABS_MT_POSITION_Y: u16 = sys::TPP_ABS_MT_POSITION_Y;
pub const ABS_MT_TOOL_TYPE: u16 = sys::TPP_ABS_MT_TOOL_TYPE;
pub const ABS_MT_TRACKING_ID: u16 = sys::TPP_ABS_MT_TRACKING_ID;
pub const ABS_MT_DISTANCE: u16 = sys::TPP_ABS_MT_DISTANCE;
pub const MT_TOOL_FINGER: i32 = sys::TPP_MT_TOOL_FINGER;
pub const MT_TOOL_PEN: i32 = sys::TPP_MT_TOOL_PEN;
pub const MT_TOOL_PALM: i32 = sys::TPP_MT_TOOL_PALM;

/// Hardware capability metadata for a Linux evdev Type B multitouch touchpad.
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct EvdevCaps {
    pub x_min: i32,
    pub x_max: i32,
    pub x_res: i32,
    pub y_min: i32,
    pub y_max: i32,
    pub y_res: i32,
    pub num_slots: i32,
    pub major_min: i32,
    pub major_max: i32,
    pub major_res: i32,
    pub minor_min: i32,
    pub minor_max: i32,
    pub minor_res: i32,
    pub orientation_min: i32,
    pub orientation_max: i32,
    pub is_clickpad: bool,
    pub has_touch_major: bool,
    pub has_touch_minor: bool,
    pub has_orientation: bool,
    pub has_distance: bool,
    pub has_tool_type: bool,
}

/// Snapshot of one MT slot's cached kernel attributes for [`EvdevDecoder::sync_slot`].
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub struct EvdevSlotSync {
    pub tracking_id: i32,
    pub raw_x: i32,
    pub raw_y: i32,
    pub touch_major: i32,
    pub touch_minor: i32,
    pub orientation: i32,
    pub distance: i32,
    pub tool_type: i32,
}

impl EvdevSlotSync {
    /// Returns an inactive MT slot snapshot (`tracking_id = -1`).
    pub const fn inactive() -> Self {
        Self {
            tracking_id: -1,
            raw_x: 0,
            raw_y: 0,
            touch_major: 0,
            touch_minor: 0,
            orientation: 0,
            distance: 0,
            tool_type: MT_TOOL_FINGER,
        }
    }
}

impl Default for EvdevSlotSync {
    fn default() -> Self {
        Self::inactive()
    }
}

impl From<EvdevSlotSync> for sys::tpp_evdev_slot_sync_t {
    fn from(s: EvdevSlotSync) -> Self {
        Self {
            tracking_id: s.tracking_id,
            raw_x: s.raw_x,
            raw_y: s.raw_y,
            touch_major: s.touch_major,
            touch_minor: s.touch_minor,
            orientation: s.orientation,
            distance: s.distance,
            tool_type: s.tool_type,
        }
    }
}

impl EvdevCaps {
    /// Derives physical dimensions, logical spans, and the buttonpad flag from evdev capabilities.
    pub fn to_device_info(&self) -> DeviceInfo {
        let raw: sys::tpp_evdev_caps_t = (*self).into();
        let mut out = MaybeUninit::<sys::tpp_device_info_t>::uninit();
        unsafe {
            sys::tpp_evdev_caps_to_device_info(&raw, out.as_mut_ptr());
            out.assume_init().into()
        }
    }
}

impl From<EvdevCaps> for sys::tpp_evdev_caps_t {
    fn from(c: EvdevCaps) -> Self {
        Self {
            x_min: c.x_min,
            x_max: c.x_max,
            x_res: c.x_res,
            y_min: c.y_min,
            y_max: c.y_max,
            y_res: c.y_res,
            num_slots: c.num_slots,
            major_min: c.major_min,
            major_max: c.major_max,
            major_res: c.major_res,
            minor_min: c.minor_min,
            minor_max: c.minor_max,
            minor_res: c.minor_res,
            orientation_min: c.orientation_min,
            orientation_max: c.orientation_max,
            is_clickpad: c.is_clickpad,
            has_touch_major: c.has_touch_major,
            has_touch_minor: c.has_touch_minor,
            has_orientation: c.has_orientation,
            has_distance: c.has_distance,
            has_tool_type: c.has_tool_type,
            reserved: [0; 2],
        }
    }
}

impl From<sys::tpp_evdev_caps_t> for EvdevCaps {
    fn from(c: sys::tpp_evdev_caps_t) -> Self {
        Self {
            x_min: c.x_min,
            x_max: c.x_max,
            x_res: c.x_res,
            y_min: c.y_min,
            y_max: c.y_max,
            y_res: c.y_res,
            num_slots: c.num_slots,
            major_min: c.major_min,
            major_max: c.major_max,
            major_res: c.major_res,
            minor_min: c.minor_min,
            minor_max: c.minor_max,
            minor_res: c.minor_res,
            orientation_min: c.orientation_min,
            orientation_max: c.orientation_max,
            is_clickpad: c.is_clickpad,
            has_touch_major: c.has_touch_major,
            has_touch_minor: c.has_touch_minor,
            has_orientation: c.has_orientation,
            has_distance: c.has_distance,
            has_tool_type: c.has_tool_type,
        }
    }
}

/// Physical button transition buffered before a `SYN_REPORT` frame.
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub struct EvdevButton {
    pub t_ns: u64,
    pub code: u32,
    pub pressed: bool,
}

impl From<sys::tpp_evdev_button_t> for EvdevButton {
    fn from(b: sys::tpp_evdev_button_t) -> Self {
        Self {
            t_ns: b.t_ns,
            code: b.code,
            pressed: b.pressed,
        }
    }
}

/// Decoded evdev `SYN_REPORT` frame containing contacts and buffered button transitions.
///
/// Pass `(frame.ev_time_ns, frame.ev_time_ns)` to [`Engine::push_contacts`](crate::Engine::push_contacts)
/// on Linux evdev devices.
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct EvdevFrame {
    pub ev_time_ns: u64,
    pub syn_dropped: bool,
    contacts: InlineBuf<Contact, { sys::TPP_MAX_CONTACTS }>,
    buttons: InlineBuf<EvdevButton, { sys::TPP_EVDEV_MAX_BUTTON_EVENTS }>,
}

impl EvdevFrame {
    /// Decodes a raw C [`sys::tpp_evdev_frame_t`].
    pub fn from_raw(frame: sys::tpp_evdev_frame_t) -> Self {
        let n_contacts = (frame.n_contacts.max(0) as usize).min(sys::TPP_MAX_CONTACTS);
        let n_buttons = (frame.n_buttons.max(0) as usize).min(sys::TPP_EVDEV_MAX_BUTTON_EVENTS);

        let mut contacts = InlineBuf::new();
        for &c in &frame.contacts[..n_contacts] {
            contacts.push(Contact::from_raw(c));
        }
        let mut buttons = InlineBuf::new();
        for &b in &frame.buttons[..n_buttons] {
            buttons.push(EvdevButton::from(b));
        }

        Self {
            ev_time_ns: frame.ev_time_ns,
            syn_dropped: frame.syn_dropped,
            contacts,
            buttons,
        }
    }

    /// Returns the decoded contacts for this frame.
    pub fn contacts(&self) -> &[Contact] {
        self.contacts.as_slice()
    }

    /// Returns the physical button transitions buffered before this frame.
    pub fn buttons(&self) -> &[EvdevButton] {
        self.buttons.as_slice()
    }
}

/// Pure, zero-syscall Linux evdev Type B multitouch decoder.
pub struct EvdevDecoder {
    ptr: NonNull<sys::tpp_evdev_decoder_t>,
}

// EvdevDecoder holds all state inside its heap allocation with no shared global mutable state.
unsafe impl Send for EvdevDecoder {}

impl fmt::Debug for EvdevDecoder {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("EvdevDecoder").finish_non_exhaustive()
    }
}

impl EvdevDecoder {
    /// Creates a decoder for the given evdev capabilities.
    ///
    /// Pass the same [`DeviceInfo`] used for [`Engine::new`](crate::Engine::new) so decoded
    /// coordinates match engine geometry when physical dimensions are overridden. Passing `None`
    /// derives dimensions via [`EvdevCaps::to_device_info`]. Returns `None` if X or Y ranges are
    /// invalid or `dev` fails [`DeviceInfo::is_valid`].
    pub fn new(caps: EvdevCaps, dev: Option<DeviceInfo>) -> Option<Self> {
        let raw_caps: sys::tpp_evdev_caps_t = caps.into();
        let raw_dev = dev.map(sys::tpp_device_info_t::from);
        let dev_ptr = raw_dev
            .as_ref()
            .map_or(core::ptr::null(), |d| d as *const sys::tpp_device_info_t);
        let ptr = unsafe { sys::tpp_evdev_decoder_create(&raw_caps, dev_ptr) };
        NonNull::new(ptr).map(|ptr| Self { ptr })
    }

    /// Clears all slot state and pending button events.
    pub fn reset(&mut self) {
        unsafe { sys::tpp_evdev_decoder_reset(self.ptr.as_ptr()) };
    }

    /// Sets the active MT slot index, for example after reading `EVIOCGABS(ABS_MT_SLOT)`.
    ///
    /// Out-of-range indices place the decoder in an untracked-slot state that ignores `ABS_MT_*`
    /// updates until a valid slot is selected.
    pub fn set_current_slot(&mut self, slot: i32) {
        unsafe { sys::tpp_evdev_decoder_set_current_slot(self.ptr.as_ptr(), slot) };
    }

    /// Synchronizes one MT slot after device open or `SYN_DROPPED` recovery.
    ///
    /// Pass [`EvdevSlotSync::inactive`] (or any state with `tracking_id < 0`) to mark the slot
    /// inactive.
    pub fn sync_slot(&mut self, slot: i32, state: EvdevSlotSync) {
        let raw: sys::tpp_evdev_slot_sync_t = state.into();
        unsafe {
            sys::tpp_evdev_decoder_sync_slot(self.ptr.as_ptr(), slot, &raw);
        }
    }

    /// Feeds one Linux `input_event` tuple and returns a decoded [`EvdevFrame`] on `SYN_REPORT`.
    pub fn feed(
        &mut self,
        ev_type: u16,
        code: u16,
        value: i32,
        ev_time_ns: u64,
    ) -> Option<EvdevFrame> {
        let mut raw = MaybeUninit::<sys::tpp_evdev_frame_t>::uninit();
        let ready = unsafe {
            sys::tpp_evdev_decoder_feed(
                self.ptr.as_ptr(),
                ev_type,
                code,
                value,
                ev_time_ns,
                raw.as_mut_ptr(),
            )
        };
        if !ready {
            return None;
        }
        let frame = unsafe { raw.assume_init() };
        Some(EvdevFrame::from_raw(frame))
    }
}

impl Drop for EvdevDecoder {
    fn drop(&mut self) {
        unsafe { sys::tpp_evdev_decoder_destroy(self.ptr.as_ptr()) };
    }
}

#[cfg(target_os = "linux")]
fn check_errno(rc: core::ffi::c_int) -> std::io::Result<()> {
    if rc < 0 {
        Err(std::io::Error::from_raw_os_error(rc.saturating_neg()))
    } else {
        Ok(())
    }
}

/// Queries Linux evdev multitouch capabilities from `fd` via `EVIOCG*` ioctls.
///
/// Returns an OS error if an ioctl fails or `fd` is not an indirect Type B multitouch touchpad.
#[cfg(target_os = "linux")]
pub fn evdev_caps_from_fd(
    fd: std::os::fd::BorrowedFd<'_>,
) -> std::io::Result<(EvdevCaps, DeviceInfo)> {
    use std::os::fd::AsRawFd;

    let mut caps = MaybeUninit::<sys::tpp_evdev_caps_t>::uninit();
    let mut dev = MaybeUninit::<sys::tpp_device_info_t>::uninit();
    let rc = unsafe {
        sys::tpp_rust_evdev_caps_from_fd(fd.as_raw_fd(), caps.as_mut_ptr(), dev.as_mut_ptr())
    };
    check_errno(rc)?;
    unsafe { Ok((caps.assume_init().into(), dev.assume_init().into())) }
}

/// Synchronizes all MT slots and the current slot index from `fd` via `EVIOCGMTSLOTS` and
/// `EVIOCGABS(ABS_MT_SLOT)`.
///
/// Leaves `dec` untouched if any ioctl fails.
#[cfg(target_os = "linux")]
pub fn evdev_sync_from_fd(
    fd: std::os::fd::BorrowedFd<'_>,
    caps: &EvdevCaps,
    dec: &mut EvdevDecoder,
) -> std::io::Result<()> {
    use std::os::fd::AsRawFd;

    let raw_caps: sys::tpp_evdev_caps_t = (*caps).into();
    let rc =
        unsafe { sys::tpp_rust_evdev_sync_from_fd(fd.as_raw_fd(), &raw_caps, dec.ptr.as_ptr()) };
    check_errno(rc)
}

/// Configures evdev event timestamps on `fd` to use `CLOCK_MONOTONIC` via `EVIOCSCLOCKID`.
#[cfg(target_os = "linux")]
pub fn evdev_set_monotonic_clock(fd: std::os::fd::BorrowedFd<'_>) -> std::io::Result<()> {
    use std::os::fd::AsRawFd;

    let rc = unsafe { sys::tpp_rust_evdev_set_monotonic_clock(fd.as_raw_fd()) };
    check_errno(rc)
}
