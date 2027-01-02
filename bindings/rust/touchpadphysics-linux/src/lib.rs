//! Linux single-fd `epoll` runtime wrapper for `libtouchpadphysics`.
//!
//! Wraps `evdev` reading, `CLOCK_MONOTONIC` enforcement, `SYN_DROPPED` recovery, optional
//! `libtouchpadphysics-hardware` assist wiring, and an opt-in fallback tick pacer (`timerfd`)
//! behind one pollable file descriptor (`AsFd`), while re-exporting core `touchpadphysics` types.

use core::ffi::{c_int, CStr};
use core::fmt;
use core::mem::{size_of, MaybeUninit};
use core::ptr::NonNull;
use std::ffi::CString;

#[cfg(target_os = "linux")]
use std::os::fd::{AsFd, AsRawFd, BorrowedFd, RawFd};

pub use touchpadphysics::{
    AccelProfile, ClickMethod, Config, ConfigOverrideResult, Contact, ContactFlags, ContactState,
    ContactTelemetry,
    DeviceInfo, DragLock, EvdevButton, EvdevCaps, EvdevFrame, Event, EventBatch, LogBatch,
    LogFilter, LogLevel, LogPayload, LogRecord, LogSubsystem, LogSubsystems, MultifingerDrag,
    Phase,
    PhysicsFlags, ScrollMethod, ScrollStopReason, TapButtonMap, TelemetryReason, TelemetryTarget,
    BTN_LEFT, BTN_MIDDLE, BTN_RIGHT, DEFAULT_FRICTION_SMOOTH_TAU_S, GESTURE_PX_PER_MM,
    MAX_FINE_SCALE, MAX_FRICTION_SMOOTH_TAU_S, MAX_REVERSAL_CUSHION_MM, MAX_TOUCHDOWN_MM,
    MIN_FINE_SCALE,
};

#[cfg(feature = "hardware-assist")]
pub use touchpadphysics_hardware::{HeatmapFrame, HeatmapGeometry};

#[cfg(feature = "compat")]
pub use touchpadphysics_compat::{
    CompatClient, CompatMatchInfo, CompatPolicy, CompatProtocol, CompatScaleMode, CompatStopMode,
    CompatTier,
};

use touchpadphysics_sys as sys;

pub const EVDEV_RING_CAPACITY: usize = ffi::TPP_LINUX_EVDEV_RING_CAPACITY;
pub const APPLIED_TELEMETRY_RING_CAPACITY: usize = ffi::TPP_LINUX_APPLIED_TELEMETRY_RING_CAPACITY;

#[allow(non_camel_case_types, dead_code)]
mod ffi {
    use core::ffi::{c_char, c_int};
    use core::marker::{PhantomData, PhantomPinned};
    use touchpadphysics_sys as sys;

    pub const TPP_LINUX_EVDEV_RING_CAPACITY: usize = 32;
    pub const TPP_LINUX_APPLIED_TELEMETRY_RING_CAPACITY: usize = 32;

    pub const TPP_LINUX_ERR_NONE: u32 = 0;
    pub const TPP_LINUX_ERR_INVALID_ARGS: u32 = 1;
    pub const TPP_LINUX_ERR_INVALID_CONFIG: u32 = 2;
    pub const TPP_LINUX_ERR_CLOCK_SETUP_FAILED: u32 = 3;
    pub const TPP_LINUX_ERR_NOT_A_TOUCHPAD: u32 = 4;
    pub const TPP_LINUX_ERR_IO: u32 = 5;
    pub const TPP_LINUX_ERR_EPOLL: u32 = 6;
    pub const TPP_LINUX_ERR_ALLOC: u32 = 7;

    pub const TPP_LINUX_ASSIST_OK: u32 = 0;
    pub const TPP_LINUX_ASSIST_UNSUPPORTED: u32 = 1;
    pub const TPP_LINUX_ASSIST_NO_PERMISSION: u32 = 2;
    pub const TPP_LINUX_ASSIST_IO_ERROR: u32 = 3;
    pub const TPP_LINUX_ASSIST_INVALID_ARGS: u32 = 4;
    pub const TPP_LINUX_ASSIST_DISABLED: u32 = 5;

    pub const TPP_LINUX_DISPATCH_OK: u32 = 0;
    pub const TPP_LINUX_DISPATCH_MORE: u32 = 1;
    pub const TPP_LINUX_DISPATCH_DEVICE_REMOVED: u32 = 2;
    pub const TPP_LINUX_DISPATCH_IO_ERROR: u32 = 3;

    #[repr(C)]
    pub struct tpp_linux_device_t {
        _data: [u8; 0],
        _marker: PhantomData<(*mut u8, PhantomPinned)>,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq)]
    pub struct tpp_linux_device_options_t {
        pub width_mm_override: f64,
        pub height_mm_override: f64,
        pub lookback_ns: u64,
        pub vsync_refresh_period_ns: u64,
        pub enable_hardware_assist: bool,
        pub start_disabled: bool,
        pub enable_compat: bool,
        pub reserved: [u8; 5],
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
    pub struct tpp_linux_error_t {
        pub kind: u32,
        pub os_errno: i32,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
    pub struct tpp_linux_dispatch_result_t {
        pub event_time_ns: u64,
        pub fallback_present_ns: u64,
        pub status: u32,
        pub os_errno: i32,
        pub wake_vsync: bool,
        pub need_vsync_tick: bool,
        pub from_fallback: bool,
        pub reserved: [u8; 5],
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, Default, PartialEq)]
    pub struct tpp_linux_applied_telemetry_t {
        pub applied_t_ns: u64,
        pub item: sys::tpp_contact_telemetry_t,
    }

    #[cfg(feature = "hardware-assist")]
    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq)]
    pub struct tpp_heatmap_geometry_t {
        pub rows: u32,
        pub cols: u32,
        pub width_mm: f64,
        pub height_mm: f64,
        pub origin_top_left: bool,
        pub reserved: [u8; 7],
    }

    #[cfg(feature = "hardware-assist")]
    #[repr(C)]
    #[derive(Copy, Clone)]
    pub struct tpp_assist_heatmap_frame_t {
        pub t_start_ns: u64,
        pub t_end_ns: u64,
        pub geom: tpp_heatmap_geometry_t,
        pub rows_read: u32,
        pub decoded_cells: u32,
        pub n_targets: u32,
        pub n_blobs: u32,
        pub n_matched: u32,
        pub is_reprobe: bool,
        pub reserved: [u8; 3],
        pub targets: [sys::tpp_telemetry_target_t; sys::TPP_MAX_CONTACTS],
        pub cells: [i16; touchpadphysics_hardware::HEATMAP_MAX_CELLS],
    }

    extern "C" {
        pub fn tpp_linux_device_options_default(
            opts: *mut tpp_linux_device_options_t,
            opts_size: usize,
        ) -> bool;
        pub fn tpp_linux_device_options_validate(
            opts: *const tpp_linux_device_options_t,
            opts_size: usize,
        ) -> bool;

        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_create(
            evdev_fd: c_int,
            evdev_sysname: *const c_char,
            opts: *const tpp_linux_device_options_t,
            opts_size: usize,
            cfg: *const sys::tpp_config_t,
            err_out: *mut tpp_linux_error_t,
        ) -> *mut tpp_linux_device_t;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_destroy(dev: *mut tpp_linux_device_t);
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_get_fd(dev: *const tpp_linux_device_t) -> c_int;

        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_suspend(
            dev: *mut tpp_linux_device_t,
            out: *mut sys::tpp_event_batch_t,
        );
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_resume(
            dev: *mut tpp_linux_device_t,
            new_evdev_fd: c_int,
            err_out: *mut tpp_linux_error_t,
        ) -> bool;

        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_dispatch(
            dev: *mut tpp_linux_device_t,
            out: *mut sys::tpp_event_batch_t,
        ) -> tpp_linux_dispatch_result_t;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_tick_vsync(
            dev: *mut tpp_linux_device_t,
            target_present_ns: u64,
            now_ns: u64,
            out: *mut sys::tpp_event_batch_t,
        ) -> bool;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_need_vsync_tick(dev: *const tpp_linux_device_t) -> bool;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_set_refresh_period(
            dev: *mut tpp_linux_device_t,
            refresh_period_ns: u64,
        ) -> bool;

        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_set_config(
            dev: *mut tpp_linux_device_t,
            cfg: *const sys::tpp_config_t,
            out: *mut sys::tpp_event_batch_t,
        ) -> bool;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_set_enabled(
            dev: *mut tpp_linux_device_t,
            enabled: bool,
            out: *mut sys::tpp_event_batch_t,
        ) -> bool;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_is_enabled(dev: *const tpp_linux_device_t) -> bool;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_notify_typing(dev: *mut tpp_linux_device_t, t_ns: u64);
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_set_physics_flags(
            dev: *mut tpp_linux_device_t,
            flags: u32,
            out: *mut sys::tpp_event_batch_t,
        ) -> bool;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_notify_focus_changed(
            dev: *mut tpp_linux_device_t,
            out: *mut sys::tpp_event_batch_t,
        ) -> bool;

        #[cfg(all(target_os = "linux", feature = "compat"))]
        pub fn tpp_linux_device_notify_pointer_focus(
            dev: *mut tpp_linux_device_t,
            client: *const touchpadphysics_compat::ffi::tpp_compat_client_t,
            match_info_out: *mut touchpadphysics_compat::ffi::tpp_compat_match_info_t,
            out: *mut sys::tpp_event_batch_t,
        ) -> bool;

        #[cfg(all(target_os = "linux", feature = "compat"))]
        pub fn tpp_linux_device_reload_compat(dev: *mut tpp_linux_device_t) -> bool;

        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_get_info(
            dev: *const tpp_linux_device_t,
            out: *mut sys::tpp_device_info_t,
        ) -> bool;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_assist_driver_name(dev: *const tpp_linux_device_t)
            -> *const c_char;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_assist_probe_result(
            dev: *const tpp_linux_device_t,
            status_out: *mut u32,
            detail_out: *mut sys::tpp_log_record_t,
        ) -> bool;

        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_set_log_filter(
            dev: *mut tpp_linux_device_t,
            level: u32,
            subsystem_mask: u32,
        );
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_drain_logs(
            dev: *mut tpp_linux_device_t,
            out_records: *mut sys::tpp_log_record_t,
            max_records: u32,
            dropped_out: *mut u32,
            more_out: *mut bool,
        ) -> u32;

        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_set_evdev_capture(
            dev: *mut tpp_linux_device_t,
            enabled: bool,
        ) -> bool;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_drain_evdev_frames(
            dev: *mut tpp_linux_device_t,
            out_frames: *mut sys::tpp_evdev_frame_t,
            max_frames: u32,
            dropped_out: *mut u32,
        ) -> u32;

        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_set_telemetry_capture(
            dev: *mut tpp_linux_device_t,
            enabled: bool,
        ) -> bool;
        #[cfg(target_os = "linux")]
        pub fn tpp_linux_device_drain_applied_telemetry(
            dev: *mut tpp_linux_device_t,
            out_records: *mut tpp_linux_applied_telemetry_t,
            max_records: u32,
            dropped_out: *mut u32,
        ) -> u32;

        #[cfg(all(target_os = "linux", feature = "hardware-assist"))]
        pub fn tpp_linux_device_set_assist_raw_capture(
            dev: *mut tpp_linux_device_t,
            enabled: bool,
        ) -> bool;
        #[cfg(all(target_os = "linux", feature = "hardware-assist"))]
        pub fn tpp_linux_device_drain_assist_raw_frames(
            dev: *mut tpp_linux_device_t,
            out_frames: *mut tpp_assist_heatmap_frame_t,
            max_frames: u32,
            dropped_out: *mut u32,
        ) -> u32;

        #[cfg(target_os = "linux")]
        pub fn tpp_linux_sysname_is_external_bus(evdev_sysname: *const c_char) -> bool;
    }
}

/// Configuration options for creating a [`LinuxDevice`].
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct LinuxDeviceOptions {
    pub width_mm_override: f64,
    pub height_mm_override: f64,
    pub lookback_ns: u64,
    pub vsync_refresh_period_ns: u64,
    pub enable_hardware_assist: bool,
    pub start_disabled: bool,
    pub enable_compat: bool,
}

impl Default for LinuxDeviceOptions {
    fn default() -> Self {
        let mut raw = MaybeUninit::<ffi::tpp_linux_device_options_t>::uninit();
        let ok = unsafe {
            ffi::tpp_linux_device_options_default(
                raw.as_mut_ptr(),
                size_of::<ffi::tpp_linux_device_options_t>(),
            )
        };
        assert!(ok, "tpp_linux_device_options_default failed");
        let raw = unsafe { raw.assume_init() };
        Self::from_raw(raw)
    }
}

impl LinuxDeviceOptions {
    fn from_raw(raw: ffi::tpp_linux_device_options_t) -> Self {
        Self {
            width_mm_override: raw.width_mm_override,
            height_mm_override: raw.height_mm_override,
            lookback_ns: raw.lookback_ns,
            vsync_refresh_period_ns: raw.vsync_refresh_period_ns,
            enable_hardware_assist: raw.enable_hardware_assist,
            start_disabled: raw.start_disabled,
            enable_compat: raw.enable_compat,
        }
    }

    fn to_raw(self) -> ffi::tpp_linux_device_options_t {
        ffi::tpp_linux_device_options_t {
            width_mm_override: self.width_mm_override,
            height_mm_override: self.height_mm_override,
            lookback_ns: self.lookback_ns,
            vsync_refresh_period_ns: self.vsync_refresh_period_ns,
            enable_hardware_assist: self.enable_hardware_assist,
            start_disabled: self.start_disabled,
            enable_compat: self.enable_compat,
            reserved: [0; 5],
        }
    }

    /// Applies positive finite physical size overrides (for example from `libinput_device_get_size()`).
    pub fn with_size_override(mut self, size_mm: Option<(f64, f64)>) -> Self {
        if let Some((w, h)) = size_mm {
            if w.is_finite() && h.is_finite() && w > 0.0 && h > 0.0 {
                self.width_mm_override = w;
                self.height_mm_override = h;
            }
        }
        self
    }

    /// Returns `true` if all options pass C validation.
    pub fn is_valid(&self) -> bool {
        let raw = self.to_raw();
        unsafe {
            ffi::tpp_linux_device_options_validate(
                &raw,
                size_of::<ffi::tpp_linux_device_options_t>(),
            )
        }
    }
}

/// Failure category returned by [`LinuxDevice::new`] and [`LinuxDevice::resume`].
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum LinuxErrorKind {
    InvalidArgs = ffi::TPP_LINUX_ERR_INVALID_ARGS,
    InvalidConfig = ffi::TPP_LINUX_ERR_INVALID_CONFIG,
    ClockSetupFailed = ffi::TPP_LINUX_ERR_CLOCK_SETUP_FAILED,
    NotATouchpad = ffi::TPP_LINUX_ERR_NOT_A_TOUCHPAD,
    Io = ffi::TPP_LINUX_ERR_IO,
    Epoll = ffi::TPP_LINUX_ERR_EPOLL,
    Alloc = ffi::TPP_LINUX_ERR_ALLOC,
}

impl LinuxErrorKind {
    fn from_raw(v: u32) -> Self {
        match v {
            ffi::TPP_LINUX_ERR_INVALID_ARGS => Self::InvalidArgs,
            ffi::TPP_LINUX_ERR_INVALID_CONFIG => Self::InvalidConfig,
            ffi::TPP_LINUX_ERR_CLOCK_SETUP_FAILED => Self::ClockSetupFailed,
            ffi::TPP_LINUX_ERR_NOT_A_TOUCHPAD => Self::NotATouchpad,
            ffi::TPP_LINUX_ERR_IO => Self::Io,
            ffi::TPP_LINUX_ERR_EPOLL => Self::Epoll,
            ffi::TPP_LINUX_ERR_ALLOC => Self::Alloc,
            _ => Self::Io,
        }
    }
}

/// Error returned when creating or resuming a [`LinuxDevice`].
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub struct LinuxError {
    pub kind: LinuxErrorKind,
    pub os_errno: Option<i32>,
}

impl LinuxError {
    fn from_raw(raw: ffi::tpp_linux_error_t) -> Self {
        Self {
            kind: LinuxErrorKind::from_raw(raw.kind),
            os_errno: (raw.os_errno > 0).then_some(raw.os_errno),
        }
    }
}

impl fmt::Display for LinuxError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let msg = match self.kind {
            LinuxErrorKind::InvalidArgs => "invalid linux device arguments",
            LinuxErrorKind::InvalidConfig => "invalid touchpadphysics config",
            LinuxErrorKind::ClockSetupFailed => "EVIOCSCLOCKID(CLOCK_MONOTONIC) failed",
            LinuxErrorKind::NotATouchpad => "evdev device is not a compatible MT touchpad",
            LinuxErrorKind::Io => "evdev I/O error",
            LinuxErrorKind::Epoll => "epoll or timerfd setup failed",
            LinuxErrorKind::Alloc => "allocation failed",
        };
        if let Some(errno) = self.os_errno {
            write!(f, "{msg} (errno {errno})")
        } else {
            f.write_str(msg)
        }
    }
}

impl std::error::Error for LinuxError {}

/// Startup hardware assist probe status reported by [`LinuxDevice::assist_probe_result`].
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum AssistProbeStatus {
    Ok = ffi::TPP_LINUX_ASSIST_OK,
    Unsupported = ffi::TPP_LINUX_ASSIST_UNSUPPORTED,
    NoPermission = ffi::TPP_LINUX_ASSIST_NO_PERMISSION,
    IoError = ffi::TPP_LINUX_ASSIST_IO_ERROR,
    InvalidArgs = ffi::TPP_LINUX_ASSIST_INVALID_ARGS,
    Disabled = ffi::TPP_LINUX_ASSIST_DISABLED,
}

impl AssistProbeStatus {
    fn from_raw(v: u32) -> Self {
        match v {
            ffi::TPP_LINUX_ASSIST_OK => Self::Ok,
            ffi::TPP_LINUX_ASSIST_UNSUPPORTED => Self::Unsupported,
            ffi::TPP_LINUX_ASSIST_NO_PERMISSION => Self::NoPermission,
            ffi::TPP_LINUX_ASSIST_IO_ERROR => Self::IoError,
            ffi::TPP_LINUX_ASSIST_INVALID_ARGS => Self::InvalidArgs,
            _ => Self::Disabled,
        }
    }
}

/// Startup hardware assist probe outcome for diagnostics.
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct AssistProbeInfo {
    pub status: AssistProbeStatus,
    pub detail: Option<LogRecord>,
}

/// Completion status of one [`LinuxDevice::dispatch`] call.
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum LinuxDispatchStatus {
    Ok = ffi::TPP_LINUX_DISPATCH_OK,
    More = ffi::TPP_LINUX_DISPATCH_MORE,
    DeviceRemoved = ffi::TPP_LINUX_DISPATCH_DEVICE_REMOVED,
    IoError = ffi::TPP_LINUX_DISPATCH_IO_ERROR,
}

impl LinuxDispatchStatus {
    fn from_raw(v: u32) -> Self {
        match v {
            ffi::TPP_LINUX_DISPATCH_OK => Self::Ok,
            ffi::TPP_LINUX_DISPATCH_MORE => Self::More,
            ffi::TPP_LINUX_DISPATCH_DEVICE_REMOVED => Self::DeviceRemoved,
            ffi::TPP_LINUX_DISPATCH_IO_ERROR => Self::IoError,
            _ => Self::IoError,
        }
    }
}

/// Metadata returned alongside each [`EventBatch`] from [`LinuxDevice::dispatch`].
#[must_use = "check status, wake_vsync, and dispatch returned EventBatch"]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub struct LinuxDispatchResult {
    pub event_time_ns: u64,
    pub fallback_present_ns: u64,
    pub status: LinuxDispatchStatus,
    pub os_errno: Option<i32>,
    pub wake_vsync: bool,
    pub need_vsync_tick: bool,
    pub from_fallback: bool,
}

impl LinuxDispatchResult {
    fn from_raw(raw: ffi::tpp_linux_dispatch_result_t) -> Self {
        Self {
            event_time_ns: raw.event_time_ns,
            fallback_present_ns: raw.fallback_present_ns,
            status: LinuxDispatchStatus::from_raw(raw.status),
            os_errno: (raw.os_errno > 0).then_some(raw.os_errno),
            wake_vsync: raw.wake_vsync,
            need_vsync_tick: raw.need_vsync_tick,
            from_fallback: raw.from_fallback,
        }
    }
}

/// Captured hardware telemetry record applied inside [`LinuxDevice::dispatch`].
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct AppliedTelemetryRecord {
    pub applied_t_ns: u64,
    pub item: ContactTelemetry,
}

/// Per-touchpad Linux single-fd `epoll` reactor owning its `evdev` file descriptor wrapper `F`.
///
/// Ownership of `F` ensures `tpp_linux_device_destroy()` removes `evdev_fd` from internal `epoll`
/// strictly before `F` is dropped (e.g. calling `LibSeatSession::close()`), and [`Self::suspend`]
/// returns `F` only after `epoll` removal.
#[cfg(target_os = "linux")]
pub struct LinuxDevice<F: AsFd> {
    ptr: NonNull<ffi::tpp_linux_device_t>,
    evdev_fd: Option<F>,
    evdev_scratch: Option<Box<[MaybeUninit<sys::tpp_evdev_frame_t>]>>,
    telemetry_scratch: Option<Box<[MaybeUninit<ffi::tpp_linux_applied_telemetry_t>]>>,
    #[cfg(feature = "hardware-assist")]
    raw_scratch: Option<Box<[MaybeUninit<ffi::tpp_assist_heatmap_frame_t>]>>,
}

// `tpp_linux_device_t` holds no global mutable state; thread safety follows `F: Send`.
#[cfg(target_os = "linux")]
unsafe impl<F: AsFd + Send> Send for LinuxDevice<F> {}

#[cfg(target_os = "linux")]
impl<F: AsFd> fmt::Debug for LinuxDevice<F> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("LinuxDevice")
            .field("attached", &self.evdev_fd.is_some())
            .field("enabled", &self.is_enabled())
            .finish_non_exhaustive()
    }
}

#[cfg(target_os = "linux")]
impl<F: AsFd> AsFd for LinuxDevice<F> {
    fn as_fd(&self) -> BorrowedFd<'_> {
        let fd = unsafe { ffi::tpp_linux_device_get_fd(self.ptr.as_ptr()) };
        assert!(fd >= 0, "LinuxDevice internal epoll fd must be valid");
        unsafe { BorrowedFd::borrow_raw(fd) }
    }
}

#[cfg(target_os = "linux")]
impl<F: AsFd> AsRawFd for LinuxDevice<F> {
    fn as_raw_fd(&self) -> RawFd {
        unsafe { ffi::tpp_linux_device_get_fd(self.ptr.as_ptr()) }
    }
}

#[cfg(target_os = "linux")]
impl<F: AsFd> Drop for LinuxDevice<F> {
    fn drop(&mut self) {
        // Destroy C device FIRST so evdev_fd is unregistered from internal epoll before `F` drops.
        unsafe { ffi::tpp_linux_device_destroy(self.ptr.as_ptr()) };
        let _ = self.evdev_fd.take();
    }
}

#[cfg(target_os = "linux")]
impl<F: AsFd> LinuxDevice<F> {
    /// Creates a per-touchpad Linux reactor taking ownership of `evdev_fd`.
    ///
    /// On failure, returns `(error, evdev_fd)` so the caller can drop or close `evdev_fd` cleanly.
    pub fn new(
        evdev_fd: F,
        evdev_sysname: &str,
        opts: LinuxDeviceOptions,
        cfg: Option<Config>,
    ) -> Result<Self, (LinuxError, F)> {
        let Ok(c_sysname) = CString::new(evdev_sysname) else {
            return Err((
                LinuxError {
                    kind: LinuxErrorKind::InvalidArgs,
                    os_errno: Some(22),
                },
                evdev_fd,
            ));
        };
        let raw_opts = opts.to_raw();
        let raw_cfg = cfg.map(sys::tpp_config_t::from);
        let cfg_ptr = raw_cfg
            .as_ref()
            .map_or(core::ptr::null(), |c| c as *const sys::tpp_config_t);
        let mut raw_err = ffi::tpp_linux_error_t::default();
        let raw_fd: c_int = evdev_fd.as_fd().as_raw_fd();
        let ptr = unsafe {
            ffi::tpp_linux_device_create(
                raw_fd,
                c_sysname.as_ptr(),
                &raw_opts,
                size_of::<ffi::tpp_linux_device_options_t>(),
                cfg_ptr,
                &mut raw_err,
            )
        };
        match NonNull::new(ptr) {
            Some(ptr) => Ok(Self {
                ptr,
                evdev_fd: Some(evdev_fd),
                evdev_scratch: None,
                telemetry_scratch: None,
                #[cfg(feature = "hardware-assist")]
                raw_scratch: None,
            }),
            None => Err((LinuxError::from_raw(raw_err), evdev_fd)),
        }
    }

    /// Suspends the device, removes `evdev_fd` from internal `epoll`, zeroes telemetry latency
    /// before pausing assist, and returns `(cleanup_batch, evdev_fd)` so the caller can close
    /// `evdev_fd` safely through `libseat`/`logind`.
    pub fn suspend(&mut self) -> (EventBatch, Option<F>) {
        let mut raw_batch = MaybeUninit::<sys::tpp_event_batch_t>::uninit();
        unsafe {
            ffi::tpp_linux_device_suspend(self.ptr.as_ptr(), raw_batch.as_mut_ptr());
        }
        let batch = unsafe { EventBatch::from_raw(raw_batch.assume_init()) };
        let fd = self.evdev_fd.take();
        (batch, fd)
    }

    /// Resumes a suspended device with a newly opened `evdev_fd`.
    /// On error, leaves the device suspended and returns `(error, new_evdev_fd)`.
    pub fn resume(&mut self, new_evdev_fd: F) -> Result<(), (LinuxError, F)> {
        let mut raw_err = ffi::tpp_linux_error_t::default();
        let raw_fd: c_int = new_evdev_fd.as_fd().as_raw_fd();
        let ok = unsafe {
            ffi::tpp_linux_device_resume(self.ptr.as_ptr(), raw_fd, &mut raw_err)
        };
        if ok {
            self.evdev_fd = Some(new_evdev_fd);
            Ok(())
        } else {
            Err((LinuxError::from_raw(raw_err), new_evdev_fd))
        }
    }

    /// Drains one step of pending work whenever [`AsFd::as_fd`] becomes readable.
    /// Loop while `result.status == LinuxDispatchStatus::More`.
    pub fn dispatch(&mut self) -> (LinuxDispatchResult, EventBatch) {
        let mut raw_batch = MaybeUninit::<sys::tpp_event_batch_t>::uninit();
        let raw_res = unsafe {
            ffi::tpp_linux_device_dispatch(self.ptr.as_ptr(), raw_batch.as_mut_ptr())
        };
        let batch = unsafe { EventBatch::from_raw(raw_batch.assume_init()) };
        (LinuxDispatchResult::from_raw(raw_res), batch)
    }

    /// Ticks the engine on a compositor VBlank, pumps assist demand, and updates the fallback pacer.
    pub fn tick_vsync(&mut self, target_present_ns: u64, now_ns: u64) -> EventBatch {
        let mut raw_batch = MaybeUninit::<sys::tpp_event_batch_t>::uninit();
        unsafe {
            let _ = ffi::tpp_linux_device_tick_vsync(
                self.ptr.as_ptr(),
                target_present_ns,
                now_ns,
                raw_batch.as_mut_ptr(),
            );
            EventBatch::from_raw(raw_batch.assume_init())
        }
    }

    pub fn need_vsync_tick(&self) -> bool {
        unsafe { ffi::tpp_linux_device_need_vsync_tick(self.ptr.as_ptr()) }
    }

    pub fn set_refresh_period(&mut self, refresh_period_ns: u64) -> bool {
        unsafe { ffi::tpp_linux_device_set_refresh_period(self.ptr.as_ptr(), refresh_period_ns) }
    }

    pub fn set_config(&mut self, cfg: Config) -> Option<EventBatch> {
        let raw_cfg: sys::tpp_config_t = cfg.into();
        let mut raw_batch = MaybeUninit::<sys::tpp_event_batch_t>::uninit();
        let ok = unsafe {
            ffi::tpp_linux_device_set_config(self.ptr.as_ptr(), &raw_cfg, raw_batch.as_mut_ptr())
        };
        if ok {
            Some(unsafe { EventBatch::from_raw(raw_batch.assume_init()) })
        } else {
            None
        }
    }

    pub fn set_enabled(&mut self, enabled: bool) -> EventBatch {
        let mut raw_batch = MaybeUninit::<sys::tpp_event_batch_t>::uninit();
        unsafe {
            let _ = ffi::tpp_linux_device_set_enabled(
                self.ptr.as_ptr(),
                enabled,
                raw_batch.as_mut_ptr(),
            );
            EventBatch::from_raw(raw_batch.assume_init())
        }
    }

    pub fn is_enabled(&self) -> bool {
        unsafe { ffi::tpp_linux_device_is_enabled(self.ptr.as_ptr()) }
    }

    pub fn notify_typing(&mut self, t_ns: u64) {
        unsafe { ffi::tpp_linux_device_notify_typing(self.ptr.as_ptr(), t_ns) };
    }

    pub fn set_physics_flags(&mut self, flags: PhysicsFlags) -> EventBatch {
        let mut raw_batch = MaybeUninit::<sys::tpp_event_batch_t>::uninit();
        unsafe {
            let _ = ffi::tpp_linux_device_set_physics_flags(
                self.ptr.as_ptr(),
                flags.bits(),
                raw_batch.as_mut_ptr(),
            );
            EventBatch::from_raw(raw_batch.assume_init())
        }
    }

    pub fn notify_focus_changed(&mut self) -> EventBatch {
        let mut raw_batch = MaybeUninit::<sys::tpp_event_batch_t>::uninit();
        unsafe {
            let _ = ffi::tpp_linux_device_notify_focus_changed(
                self.ptr.as_ptr(),
                raw_batch.as_mut_ptr(),
            );
            EventBatch::from_raw(raw_batch.assume_init())
        }
    }

    #[cfg(feature = "compat")]
    pub fn notify_pointer_focus(
        &mut self,
        client: Option<&CompatClient<'_>>,
    ) -> (EventBatch, CompatMatchInfo) {
        let c_app = client
            .and_then(|c| c.app_id)
            .and_then(|s| CString::new(s).ok());
        let c_inst = client
            .and_then(|c| c.wm_instance)
            .and_then(|s| CString::new(s).ok());
        let raw_client = client.map(|c| touchpadphysics_compat::ffi::tpp_compat_client_t {
            protocol: c.protocol as u32,
            pid: c.pid,
            app_id: c_app.as_ref().map_or(core::ptr::null(), |s| s.as_ptr()),
            wm_instance: c_inst.as_ref().map_or(core::ptr::null(), |s| s.as_ptr()),
        });
        let client_ptr = raw_client
            .as_ref()
            .map_or(core::ptr::null(), |c| c as *const _);
        let mut raw_info =
            MaybeUninit::<touchpadphysics_compat::ffi::tpp_compat_match_info_t>::zeroed();
        let mut raw_batch = MaybeUninit::<sys::tpp_event_batch_t>::uninit();
        unsafe {
            let _ = ffi::tpp_linux_device_notify_pointer_focus(
                self.ptr.as_ptr(),
                client_ptr,
                raw_info.as_mut_ptr(),
                raw_batch.as_mut_ptr(),
            );
            (
                EventBatch::from_raw(raw_batch.assume_init()),
                CompatMatchInfo::from_raw(raw_info.assume_init()),
            )
        }
    }

    #[cfg(feature = "compat")]
    pub fn reload_compat(&mut self) -> bool {
        unsafe { ffi::tpp_linux_device_reload_compat(self.ptr.as_ptr()) }
    }

    pub fn device_info(&self) -> DeviceInfo {
        let mut raw = MaybeUninit::<sys::tpp_device_info_t>::uninit();
        let ok = unsafe { ffi::tpp_linux_device_get_info(self.ptr.as_ptr(), raw.as_mut_ptr()) };
        assert!(ok, "tpp_linux_device_get_info failed on valid LinuxDevice");
        unsafe { raw.assume_init().into() }
    }

    pub fn assist_driver_name(&self) -> Option<&str> {
        let ptr = unsafe { ffi::tpp_linux_device_assist_driver_name(self.ptr.as_ptr()) };
        if ptr.is_null() {
            return None;
        }
        unsafe { CStr::from_ptr(ptr) }.to_str().ok()
    }

    pub fn assist_probe_result(&self) -> AssistProbeInfo {
        let mut status: u32 = ffi::TPP_LINUX_ASSIST_DISABLED;
        let mut detail = MaybeUninit::<sys::tpp_log_record_t>::zeroed();
        let _ = unsafe {
            ffi::tpp_linux_device_assist_probe_result(
                self.ptr.as_ptr(),
                &mut status,
                detail.as_mut_ptr(),
            )
        };
        let detail = unsafe { LogRecord::from_raw(detail.assume_init()) };
        AssistProbeInfo {
            status: AssistProbeStatus::from_raw(status),
            detail,
        }
    }

    pub fn set_log_filter(&mut self, level: LogLevel, subsystems: LogSubsystems) {
        unsafe {
            ffi::tpp_linux_device_set_log_filter(
                self.ptr.as_ptr(),
                level as u32,
                subsystems.bits(),
            );
        }
    }

    /// Drains one unified batch of up to `LOG_RING_CAPACITY` logs from engine and assist.
    /// Returns `(batch, more)` where `more` is `true` if unread records may remain.
    pub fn drain_logs(&mut self) -> (LogBatch, bool) {
        let mut more = false;
        let batch = unsafe {
            LogBatch::drain_with(|out_ptr, cap, dropped_out| {
                ffi::tpp_linux_device_drain_logs(
                    self.ptr.as_ptr(),
                    out_ptr,
                    cap,
                    dropped_out,
                    &mut more,
                )
            })
        };
        (batch, more)
    }

    /// Drains all pending unified engine and assist log batches, invoking `f` for each non-empty
    /// or drop-reporting batch.
    pub fn drain_logs_all(&mut self, mut f: impl FnMut(LogBatch)) {
        loop {
            let (batch, more) = self.drain_logs();
            if !batch.is_empty() || batch.dropped > 0 {
                f(batch);
            }
            if !more {
                break;
            }
        }
    }

    pub fn set_evdev_capture(&mut self, enabled: bool) -> bool {
        let ok = unsafe { ffi::tpp_linux_device_set_evdev_capture(self.ptr.as_ptr(), enabled) };
        if !enabled || !ok {
            self.evdev_scratch = None;
        }
        ok
    }

    pub fn drain_evdev_frames(&mut self, out: &mut Vec<EvdevFrame>) -> u32 {
        let scratch = self.evdev_scratch.get_or_insert_with(|| {
            (0..EVDEV_RING_CAPACITY)
                .map(|_| MaybeUninit::uninit())
                .collect::<Vec<_>>()
                .into_boxed_slice()
        });
        let mut dropped: u32 = 0;
        let n = unsafe {
            ffi::tpp_linux_device_drain_evdev_frames(
                self.ptr.as_ptr(),
                scratch.as_mut_ptr().cast(),
                scratch.len() as u32,
                &mut dropped,
            )
        } as usize;
        let n = n.min(scratch.len());
        out.reserve(n);
        for slot in &scratch[..n] {
            let raw = unsafe { slot.assume_init() };
            out.push(EvdevFrame::from_raw(raw));
        }
        dropped
    }

    pub fn set_telemetry_capture(&mut self, enabled: bool) -> bool {
        let ok = unsafe { ffi::tpp_linux_device_set_telemetry_capture(self.ptr.as_ptr(), enabled) };
        if !enabled || !ok {
            self.telemetry_scratch = None;
        }
        ok
    }

    pub fn drain_applied_telemetry(&mut self, out: &mut Vec<AppliedTelemetryRecord>) -> u32 {
        let scratch = self.telemetry_scratch.get_or_insert_with(|| {
            (0..APPLIED_TELEMETRY_RING_CAPACITY)
                .map(|_| MaybeUninit::uninit())
                .collect::<Vec<_>>()
                .into_boxed_slice()
        });
        let mut dropped: u32 = 0;
        let n = unsafe {
            ffi::tpp_linux_device_drain_applied_telemetry(
                self.ptr.as_ptr(),
                scratch.as_mut_ptr().cast(),
                scratch.len() as u32,
                &mut dropped,
            )
        } as usize;
        let n = n.min(scratch.len());
        out.reserve(n);
        for slot in &scratch[..n] {
            let raw = unsafe { slot.assume_init() };
            out.push(AppliedTelemetryRecord {
                applied_t_ns: raw.applied_t_ns,
                item: ContactTelemetry::from_raw(raw.item),
            });
        }
        dropped
    }

    #[cfg(feature = "hardware-assist")]
    pub fn set_assist_raw_capture(&mut self, enabled: bool) -> bool {
        let ok =
            unsafe { ffi::tpp_linux_device_set_assist_raw_capture(self.ptr.as_ptr(), enabled) };
        if !enabled || !ok {
            self.raw_scratch = None;
        }
        ok
    }

    #[cfg(feature = "hardware-assist")]
    pub fn drain_assist_raw_frames(&mut self, out: &mut Vec<HeatmapFrame>) -> u32 {
        let cap = touchpadphysics_hardware::ASSIST_RAW_RING_CAPACITY;
        let scratch = self.raw_scratch.get_or_insert_with(|| {
            (0..cap)
                .map(|_| MaybeUninit::uninit())
                .collect::<Vec<_>>()
                .into_boxed_slice()
        });
        let mut dropped: u32 = 0;
        let n = unsafe {
            ffi::tpp_linux_device_drain_assist_raw_frames(
                self.ptr.as_ptr(),
                scratch.as_mut_ptr().cast(),
                scratch.len() as u32,
                &mut dropped,
            )
        } as usize;
        let n = n.min(scratch.len());
        out.reserve(n);
        for slot in &scratch[..n] {
            let raw = unsafe { slot.assume_init() };
            let total_cells = (raw.geom.rows as usize)
                .checked_mul(raw.geom.cols as usize)
                .unwrap_or(0)
                .min(touchpadphysics_hardware::HEATMAP_MAX_CELLS);
            if total_cells == 0 {
                continue;
            }
            let nt = (raw.n_targets as usize).min(sys::TPP_MAX_CONTACTS);
            let targets = raw.targets[..nt]
                .iter()
                .map(|&t| TelemetryTarget::from_raw(t))
                .collect();
            let cells = raw.cells[..total_cells].to_vec();
            out.push(HeatmapFrame {
                t_start_ns: raw.t_start_ns,
                t_end_ns: raw.t_end_ns,
                geom: HeatmapGeometry {
                    rows: raw.geom.rows,
                    cols: raw.geom.cols,
                    width_mm: raw.geom.width_mm,
                    height_mm: raw.geom.height_mm,
                    origin_top_left: raw.geom.origin_top_left,
                },
                rows_read: raw.rows_read,
                decoded_cells: raw.decoded_cells,
                n_blobs: raw.n_blobs,
                n_matched: raw.n_matched,
                is_reprobe: raw.is_reprobe,
                targets,
                cells,
            });
        }
        dropped
    }
}

/// Returns `true` when `/sys/class/input/<sysname>` is a non-virtual USB or Bluetooth
/// input device (used by compositors implementing "disable touchpad on external mouse").
///
/// Rejects invalid/traversal sysnames, virtual `uinput` devices (such as `keyd`), and
/// internal buses (I2C, PS/2 i8042, RMI, SPI).
#[cfg(target_os = "linux")]
pub fn sysname_is_external_bus(sysname: &str) -> bool {
    let Ok(c_sysname) = CString::new(sysname) else {
        return false;
    };
    unsafe { ffi::tpp_linux_sysname_is_external_bus(c_sysname.as_ptr()) }
}

#[cfg(test)]
mod tests {
    use super::*;
    use ffi::*;

    include!("../../abi_check_common.rs");

    extern "C" {
        fn tpp_rust_linux_abi_fields(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_field_t;
        fn tpp_rust_linux_abi_u64_consts(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_u64_const_t;
    }

    #[test]
    fn ffi_layout_and_constants_match_c11_headers() {
        let rust_fields = [
            rust_abi_field!(tpp_linux_device_options_t, width_mm_override),
            rust_abi_field!(tpp_linux_device_options_t, height_mm_override),
            rust_abi_field!(tpp_linux_device_options_t, lookback_ns),
            rust_abi_field!(tpp_linux_device_options_t, vsync_refresh_period_ns),
            rust_abi_field!(tpp_linux_device_options_t, enable_hardware_assist),
            rust_abi_field!(tpp_linux_device_options_t, start_disabled),
            rust_abi_field!(tpp_linux_device_options_t, enable_compat),
            rust_abi_field!(tpp_linux_device_options_t, reserved),
            rust_abi_field!(tpp_linux_error_t, kind),
            rust_abi_field!(tpp_linux_error_t, os_errno),
            rust_abi_field!(tpp_linux_dispatch_result_t, event_time_ns),
            rust_abi_field!(tpp_linux_dispatch_result_t, fallback_present_ns),
            rust_abi_field!(tpp_linux_dispatch_result_t, status),
            rust_abi_field!(tpp_linux_dispatch_result_t, os_errno),
            rust_abi_field!(tpp_linux_dispatch_result_t, wake_vsync),
            rust_abi_field!(tpp_linux_dispatch_result_t, need_vsync_tick),
            rust_abi_field!(tpp_linux_dispatch_result_t, from_fallback),
            rust_abi_field!(tpp_linux_dispatch_result_t, reserved),
            rust_abi_field!(tpp_linux_applied_telemetry_t, applied_t_ns),
            rust_abi_field!(tpp_linux_applied_telemetry_t, item),
        ];

        let mut c_len = 0usize;
        let c_ptr = unsafe { tpp_rust_linux_abi_fields(&mut c_len) };
        abi_check_common::assert_fields_match(&rust_fields, c_ptr, c_len);

        let rust_u64 = [
            rust_abi_u64!(TPP_LINUX_EVDEV_RING_CAPACITY),
            rust_abi_u64!(TPP_LINUX_APPLIED_TELEMETRY_RING_CAPACITY),
            rust_abi_u64!(TPP_LINUX_ERR_NONE),
            rust_abi_u64!(TPP_LINUX_ERR_INVALID_ARGS),
            rust_abi_u64!(TPP_LINUX_ERR_INVALID_CONFIG),
            rust_abi_u64!(TPP_LINUX_ERR_CLOCK_SETUP_FAILED),
            rust_abi_u64!(TPP_LINUX_ERR_NOT_A_TOUCHPAD),
            rust_abi_u64!(TPP_LINUX_ERR_IO),
            rust_abi_u64!(TPP_LINUX_ERR_EPOLL),
            rust_abi_u64!(TPP_LINUX_ERR_ALLOC),
            rust_abi_u64!(TPP_LINUX_ASSIST_OK),
            rust_abi_u64!(TPP_LINUX_ASSIST_UNSUPPORTED),
            rust_abi_u64!(TPP_LINUX_ASSIST_NO_PERMISSION),
            rust_abi_u64!(TPP_LINUX_ASSIST_IO_ERROR),
            rust_abi_u64!(TPP_LINUX_ASSIST_INVALID_ARGS),
            rust_abi_u64!(TPP_LINUX_ASSIST_DISABLED),
            rust_abi_u64!(TPP_LINUX_DISPATCH_OK),
            rust_abi_u64!(TPP_LINUX_DISPATCH_MORE),
            rust_abi_u64!(TPP_LINUX_DISPATCH_DEVICE_REMOVED),
            rust_abi_u64!(TPP_LINUX_DISPATCH_IO_ERROR),
        ];
        let mut c_u64_len = 0usize;
        let c_u64_ptr = unsafe { tpp_rust_linux_abi_u64_consts(&mut c_u64_len) };
        abi_check_common::assert_u64_consts_match(&rust_u64, c_u64_ptr, c_u64_len);
    }

    #[test]
    fn options_validation_and_non_evdev_create_returns_fd() {
        let opts = LinuxDeviceOptions::default().with_size_override(Some((111.4, 73.0)));
        assert!(opts.is_valid());
        assert!(opts.enable_compat);
        assert_eq!(opts.width_mm_override, 111.4);

        let bad = LinuxDeviceOptions {
            width_mm_override: f64::NAN,
            ..LinuxDeviceOptions::default()
        };
        assert!(!bad.is_valid());

        #[cfg(target_os = "linux")]
        {
            let devnull = std::fs::File::open("/dev/null").expect("open /dev/null");
            let (err, returned_fd) = LinuxDevice::new(devnull, "event6", opts, None)
                .expect_err("/dev/null is not an evdev touchpad");
            assert_eq!(err.kind, LinuxErrorKind::ClockSetupFailed);
            assert!(err.os_errno.is_some());
            assert!(!err.to_string().is_empty());
            drop(returned_fd);
            assert!(!sysname_is_external_bus(""));
            assert!(!sysname_is_external_bus("../etc"));
            assert!(!sysname_is_external_bus("event\0bad"));
            assert!(!sysname_is_external_bus("nonexistent_event_99999"));
        }
    }
}
