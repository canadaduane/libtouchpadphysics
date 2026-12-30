//! Optional hardware sensor assist bindings for `libtouchpadphysics`.
//!
//! Probes supported Linux touchpad sensors (such as PixArt PJP274 / PIXA3854 over `hidraw`)
//! and delivers physical contact ellipse and calibrated pressure measurements back into
//! [`touchpadphysics::Engine::push_contact_telemetry`].

use core::ffi::{c_char, c_int, CStr};
use core::fmt;
use core::mem::{size_of, MaybeUninit};
use core::ptr::NonNull;
use std::ffi::CString;

#[cfg(unix)]
use std::os::fd::BorrowedFd;

use touchpadphysics::{ContactTelemetry, DeviceInfo, TelemetryDemand};
use touchpadphysics_sys as sys;

#[allow(non_camel_case_types)]
mod ffi {
    use core::ffi::{c_char, c_int};
    use core::marker::{PhantomData, PhantomPinned};
    use touchpadphysics_sys as sys;

    pub const TPP_ASSIST_PROBE_UNSUPPORTED: u32 = 1;
    pub const TPP_ASSIST_PROBE_NO_PERMISSION: u32 = 2;
    pub const TPP_ASSIST_PROBE_IO_ERROR: u32 = 3;
    pub const TPP_ASSIST_PROBE_INVALID_ARGS: u32 = 4;

    #[repr(C)]
    pub struct tpp_assist_t {
        _data: [u8; 0],
        _marker: PhantomData<(*mut u8, PhantomPinned)>,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq)]
    pub struct tpp_heatmap_params_t {
        pub cell_threshold: f64,
        pub saddle_ratio: f64,
        pub reference_peak: f64,
        pub match_radius_mm: f64,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub struct tpp_assist_timing_params_t {
        pub initial_estimate_ns: u64,
        pub budget_margin_ns: u64,
        pub backoff_base_ns: u64,
        pub backoff_max_ns: u64,
        pub reprobe_interval_ns: u64,
        pub error_backoff_threshold: u32,
        pub reserved: u32,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq)]
    pub struct tpp_assist_options_t {
        pub heatmap: tpp_heatmap_params_t,
        pub timing: tpp_assist_timing_params_t,
        pub partial_row_margin: u32,
        pub allow_partial_reads: bool,
        pub reserved: [u8; 3],
    }

    extern "C" {
        pub fn tpp_assist_options_default(
            opts: *mut tpp_assist_options_t,
            opts_size: usize,
        ) -> bool;
        pub fn tpp_assist_options_validate(
            opts: *const tpp_assist_options_t,
            opts_size: usize,
        ) -> bool;
        pub fn tpp_assist_probe_evdev(
            evdev_sysname: *const c_char,
            dev: *const sys::tpp_device_info_t,
            opts: *const tpp_assist_options_t,
            opts_size: usize,
            status_out: *mut u32,
        ) -> *mut tpp_assist_t;
        pub fn tpp_assist_destroy(assist: *mut tpp_assist_t);
        pub fn tpp_assist_driver_name(assist: *const tpp_assist_t) -> *const c_char;
        pub fn tpp_assist_firmware_deadband_mm(assist: *const tpp_assist_t) -> f64;
        pub fn tpp_assist_get_notify_fd(assist: *const tpp_assist_t) -> c_int;
        pub fn tpp_assist_get_latency(
            assist: *const tpp_assist_t,
            observed_tail_ns_out: *mut u64,
            margin_ns_out: *mut u64,
        );
        pub fn tpp_assist_update_demand(
            assist: *mut tpp_assist_t,
            now_ns: u64,
            demand: *const sys::tpp_telemetry_demand_t,
        );
        pub fn tpp_assist_poll(
            assist: *mut tpp_assist_t,
            out_items: *mut sys::tpp_contact_telemetry_t,
            max_items: c_int,
        ) -> c_int;
        pub fn tpp_assist_pause(assist: *mut tpp_assist_t);
        pub fn tpp_assist_resume(assist: *mut tpp_assist_t);
        pub fn tpp_assist_reset(assist: *mut tpp_assist_t);
    }
}

/// Reason a hardware assist probe did not attach a driver.
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum AssistProbeError {
    /// Touchpad hardware has no matching sensor assist driver.
    Unsupported = ffi::TPP_ASSIST_PROBE_UNSUPPORTED,
    /// Matching hardware was found, but the current process lacks permission to open its hidraw node.
    NoPermission = ffi::TPP_ASSIST_PROBE_NO_PERMISSION,
    /// Probing the hardware failed with an I/O or initialization error.
    IoError = ffi::TPP_ASSIST_PROBE_IO_ERROR,
    /// Caller supplied invalid device info, options, or evdev sysname.
    InvalidArgs = ffi::TPP_ASSIST_PROBE_INVALID_ARGS,
}

impl AssistProbeError {
    fn from_raw(status: u32) -> Self {
        match status {
            ffi::TPP_ASSIST_PROBE_NO_PERMISSION => Self::NoPermission,
            ffi::TPP_ASSIST_PROBE_IO_ERROR => Self::IoError,
            ffi::TPP_ASSIST_PROBE_INVALID_ARGS => Self::InvalidArgs,
            _ => Self::Unsupported,
        }
    }
}

impl fmt::Display for AssistProbeError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let msg = match self {
            Self::Unsupported => "touchpad hardware has no matching sensor assist driver",
            Self::NoPermission => "permission denied opening touchpad hidraw device",
            Self::IoError => "I/O error while probing touchpad sensor assist hardware",
            Self::InvalidArgs => "invalid device info, options, or evdev sysname",
        };
        f.write_str(msg)
    }
}

impl std::error::Error for AssistProbeError {}

/// Tunable 2D heatmap segmentation and matching parameters.
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct HeatmapParams {
    pub cell_threshold: f64,
    pub saddle_ratio: f64,
    pub reference_peak: f64,
    pub match_radius_mm: f64,
}

impl Default for HeatmapParams {
    fn default() -> Self {
        AssistOptions::default().heatmap
    }
}

impl From<HeatmapParams> for ffi::tpp_heatmap_params_t {
    fn from(h: HeatmapParams) -> Self {
        Self {
            cell_threshold: h.cell_threshold,
            saddle_ratio: h.saddle_ratio,
            reference_peak: h.reference_peak,
            match_radius_mm: h.match_radius_mm,
        }
    }
}

impl From<ffi::tpp_heatmap_params_t> for HeatmapParams {
    fn from(h: ffi::tpp_heatmap_params_t) -> Self {
        Self {
            cell_threshold: h.cell_threshold,
            saddle_ratio: h.saddle_ratio,
            reference_peak: h.reference_peak,
            match_radius_mm: h.match_radius_mm,
        }
    }
}

/// Tunable 20-sample latency window, backoff, and re-probe parameters.
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub struct AssistTimingParams {
    pub initial_estimate_ns: u64,
    pub budget_margin_ns: u64,
    pub backoff_base_ns: u64,
    pub backoff_max_ns: u64,
    pub reprobe_interval_ns: u64,
    pub error_backoff_threshold: u32,
}

impl Default for AssistTimingParams {
    fn default() -> Self {
        AssistOptions::default().timing
    }
}

impl From<AssistTimingParams> for ffi::tpp_assist_timing_params_t {
    fn from(t: AssistTimingParams) -> Self {
        Self {
            initial_estimate_ns: t.initial_estimate_ns,
            budget_margin_ns: t.budget_margin_ns,
            backoff_base_ns: t.backoff_base_ns,
            backoff_max_ns: t.backoff_max_ns,
            reprobe_interval_ns: t.reprobe_interval_ns,
            error_backoff_threshold: t.error_backoff_threshold,
            reserved: 0,
        }
    }
}

impl From<ffi::tpp_assist_timing_params_t> for AssistTimingParams {
    fn from(t: ffi::tpp_assist_timing_params_t) -> Self {
        Self {
            initial_estimate_ns: t.initial_estimate_ns,
            budget_margin_ns: t.budget_margin_ns,
            backoff_base_ns: t.backoff_base_ns,
            backoff_max_ns: t.backoff_max_ns,
            reprobe_interval_ns: t.reprobe_interval_ns,
            error_backoff_threshold: t.error_backoff_threshold,
        }
    }
}

/// Options passed to [`HardwareAssist::probe_evdev`].
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct AssistOptions {
    pub heatmap: HeatmapParams,
    pub timing: AssistTimingParams,
    pub partial_row_margin: u32,
    pub allow_partial_reads: bool,
}

impl From<AssistOptions> for ffi::tpp_assist_options_t {
    fn from(o: AssistOptions) -> Self {
        Self {
            heatmap: o.heatmap.into(),
            timing: o.timing.into(),
            partial_row_margin: o.partial_row_margin,
            allow_partial_reads: o.allow_partial_reads,
            reserved: [0; 3],
        }
    }
}

impl From<ffi::tpp_assist_options_t> for AssistOptions {
    fn from(o: ffi::tpp_assist_options_t) -> Self {
        Self {
            heatmap: o.heatmap.into(),
            timing: o.timing.into(),
            partial_row_margin: o.partial_row_margin,
            allow_partial_reads: o.allow_partial_reads,
        }
    }
}

impl Default for AssistOptions {
    fn default() -> Self {
        let mut raw = MaybeUninit::<ffi::tpp_assist_options_t>::uninit();
        let ok = unsafe {
            ffi::tpp_assist_options_default(raw.as_mut_ptr(), size_of::<ffi::tpp_assist_options_t>())
        };
        assert!(ok, "tpp_assist_options_default size mismatch");
        unsafe { raw.assume_init().into() }
    }
}

impl AssistOptions {
    /// Returns `true` when all heatmap and timing parameters are within valid bounds.
    pub fn is_valid(&self) -> bool {
        let raw: ffi::tpp_assist_options_t = (*self).into();
        unsafe {
            ffi::tpp_assist_options_validate(&raw, size_of::<ffi::tpp_assist_options_t>())
        }
    }
}

/// Active background hardware sensor assist driver bound to one touchpad device.
pub struct HardwareAssist {
    ptr: NonNull<ffi::tpp_assist_t>,
}

// The underlying C driver synchronizes internal worker state with a mutex.
unsafe impl Send for HardwareAssist {}

impl fmt::Debug for HardwareAssist {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("HardwareAssist")
            .field("driver", &self.driver_name())
            .finish_non_exhaustive()
    }
}

impl HardwareAssist {
    /// Probes registered hardware assist drivers for Linux evdev sysname `evdev_sysname`
    /// (for example `"event6"`).
    pub fn probe_evdev(
        evdev_sysname: &str,
        dev: DeviceInfo,
        opts: Option<AssistOptions>,
    ) -> Result<Self, AssistProbeError> {
        let c_sysname = CString::new(evdev_sysname).map_err(|_| AssistProbeError::InvalidArgs)?;
        let raw_dev: sys::tpp_device_info_t = dev.into();
        let raw_opts = opts.map(ffi::tpp_assist_options_t::from);
        let (opts_ptr, opts_size) = match &raw_opts {
            Some(o) => (
                o as *const ffi::tpp_assist_options_t,
                size_of::<ffi::tpp_assist_options_t>(),
            ),
            None => (core::ptr::null(), 0),
        };
        let mut status: u32 = ffi::TPP_ASSIST_PROBE_UNSUPPORTED;
        let ptr = unsafe {
            ffi::tpp_assist_probe_evdev(
                c_sysname.as_ptr(),
                &raw_dev,
                opts_ptr,
                opts_size,
                &mut status,
            )
        };
        match NonNull::new(ptr) {
            Some(ptr) => Ok(Self { ptr }),
            None => Err(AssistProbeError::from_raw(status)),
        }
    }

    /// Returns the attached driver name (for example `"pixart"`).
    pub fn driver_name(&self) -> &str {
        let p: *const c_char = unsafe { ffi::tpp_assist_driver_name(self.ptr.as_ptr()) };
        if p.is_null() {
            return "unknown";
        }
        unsafe { CStr::from_ptr(p) }.to_str().unwrap_or("unknown")
    }

    /// Returns the attached sensor's reported firmware deadband in millimeters (`0.0` if none).
    pub fn firmware_deadband_mm(&self) -> f64 {
        unsafe { ffi::tpp_assist_firmware_deadband_mm(self.ptr.as_ptr()) }
    }

    /// Returns the readable `eventfd` signaled when new telemetry is ready to poll.
    #[cfg(unix)]
    pub fn notify_fd(&self) -> Option<BorrowedFd<'_>> {
        let fd = unsafe { ffi::tpp_assist_get_notify_fd(self.ptr.as_ptr()) };
        if fd < 0 {
            None
        } else {
            // SAFETY: `fd` is owned by `self` and stays open until `Drop`.
            Some(unsafe { BorrowedFd::borrow_raw(fd) })
        }
    }

    /// Returns `(observed_tail_ns, margin_ns)` for [`touchpadphysics::Engine::set_telemetry_latency`].
    pub fn latency(&self) -> (u64, u64) {
        let mut tail = 0u64;
        let mut margin = 0u64;
        unsafe {
            ffi::tpp_assist_get_latency(self.ptr.as_ptr(), &mut tail, &mut margin);
        }
        (tail, margin)
    }

    /// Publishes the engine's latest telemetry demand at monotonic timestamp `now_ns`.
    pub fn update_demand(&mut self, now_ns: u64, demand: &TelemetryDemand) {
        unsafe {
            ffi::tpp_assist_update_demand(self.ptr.as_ptr(), now_ns, demand.as_raw());
        }
    }

    /// Drains ready telemetry measurements into `out` without heap allocation, clears `notify_fd`,
    /// and returns the number of entries written.
    ///
    /// `[ContactTelemetry::default(); touchpadphysics::MAX_CONTACTS]` is a natural stack buffer
    /// size for callers draining a frame.
    #[must_use]
    pub fn poll_into(&mut self, out: &mut [ContactTelemetry]) -> usize {
        if out.is_empty() {
            return 0;
        }
        let max = out.len().min(c_int::MAX as usize) as c_int;
        let n = unsafe {
            ffi::tpp_assist_poll(
                self.ptr.as_ptr(),
                out.as_mut_ptr() as *mut sys::tpp_contact_telemetry_t,
                max,
            )
        };
        n.max(0) as usize
    }

    /// Pauses background reads and closes the underlying hardware handle across VT switch or suspend.
    pub fn pause(&mut self) {
        unsafe { ffi::tpp_assist_pause(self.ptr.as_ptr()) };
    }

    /// Reopens the hardware handle and clears error backoff after VT resume or wake.
    pub fn resume(&mut self) {
        unsafe { ffi::tpp_assist_resume(self.ptr.as_ptr()) };
    }

    /// Clears fulfilled contact tracking and error backoff on `SYN_DROPPED` or engine reset.
    pub fn reset(&mut self) {
        unsafe { ffi::tpp_assist_reset(self.ptr.as_ptr()) };
    }
}

impl Drop for HardwareAssist {
    fn drop(&mut self) {
        unsafe { ffi::tpp_assist_destroy(self.ptr.as_ptr()) };
    }
}

#[cfg(test)]
mod tests {
    use super::ffi::*;
    use super::*;

    include!("../../abi_check_common.rs");

    extern "C" {
        fn tpp_rust_hw_abi_fields(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_field_t;
        fn tpp_rust_hw_abi_u64_consts(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_u64_const_t;
    }

    fn assert_send<T: Send>() {}
    fn assert_error<T: std::error::Error>() {}

    #[test]
    fn ffi_layout_and_constants_match_c11_headers() {
        let rust_fields = [
            rust_abi_field!(tpp_heatmap_params_t, cell_threshold),
            rust_abi_field!(tpp_heatmap_params_t, saddle_ratio),
            rust_abi_field!(tpp_heatmap_params_t, reference_peak),
            rust_abi_field!(tpp_heatmap_params_t, match_radius_mm),
            rust_abi_field!(tpp_assist_timing_params_t, initial_estimate_ns),
            rust_abi_field!(tpp_assist_timing_params_t, budget_margin_ns),
            rust_abi_field!(tpp_assist_timing_params_t, backoff_base_ns),
            rust_abi_field!(tpp_assist_timing_params_t, backoff_max_ns),
            rust_abi_field!(tpp_assist_timing_params_t, reprobe_interval_ns),
            rust_abi_field!(tpp_assist_timing_params_t, error_backoff_threshold),
            rust_abi_field!(tpp_assist_timing_params_t, reserved),
            rust_abi_field!(tpp_assist_options_t, heatmap),
            rust_abi_field!(tpp_assist_options_t, timing),
            rust_abi_field!(tpp_assist_options_t, partial_row_margin),
            rust_abi_field!(tpp_assist_options_t, allow_partial_reads),
            rust_abi_field!(tpp_assist_options_t, reserved),
        ];

        let mut c_len = 0usize;
        let c_ptr = unsafe { tpp_rust_hw_abi_fields(&mut c_len) };
        abi_check_common::assert_fields_match(&rust_fields, c_ptr, c_len);

        let rust_u64s = [
            rust_abi_u64!(TPP_ASSIST_PROBE_UNSUPPORTED),
            rust_abi_u64!(TPP_ASSIST_PROBE_NO_PERMISSION),
            rust_abi_u64!(TPP_ASSIST_PROBE_IO_ERROR),
            rust_abi_u64!(TPP_ASSIST_PROBE_INVALID_ARGS),
        ];

        let mut c_u64_len = 0usize;
        let c_u64_ptr = unsafe { tpp_rust_hw_abi_u64_consts(&mut c_u64_len) };
        abi_check_common::assert_u64_consts_match(&rust_u64s, c_u64_ptr, c_u64_len);
    }

    #[test]
    fn options_validation_and_probe_status_contracts() {
        assert_send::<HardwareAssist>();
        assert_error::<AssistProbeError>();

        assert_eq!(
            AssistProbeError::Unsupported as u32,
            ffi::TPP_ASSIST_PROBE_UNSUPPORTED
        );
        assert_eq!(
            AssistProbeError::NoPermission as u32,
            ffi::TPP_ASSIST_PROBE_NO_PERMISSION
        );
        assert_eq!(
            AssistProbeError::IoError as u32,
            ffi::TPP_ASSIST_PROBE_IO_ERROR
        );
        assert_eq!(
            AssistProbeError::InvalidArgs as u32,
            ffi::TPP_ASSIST_PROBE_INVALID_ARGS
        );
        for err in [
            AssistProbeError::Unsupported,
            AssistProbeError::NoPermission,
            AssistProbeError::IoError,
            AssistProbeError::InvalidArgs,
        ] {
            assert!(!err.to_string().is_empty());
        }

        let opts = AssistOptions::default();
        assert!(opts.is_valid());
        assert!(opts.allow_partial_reads);
        assert_eq!(opts.partial_row_margin, 3);
        assert_eq!(HeatmapParams::default(), opts.heatmap);
        assert_eq!(AssistTimingParams::default(), opts.timing);

        let custom = AssistOptions {
            heatmap: HeatmapParams {
                cell_threshold: 42.0,
                saddle_ratio: 0.55,
                reference_peak: 320.0,
                match_radius_mm: 14.0,
            },
            timing: AssistTimingParams {
                initial_estimate_ns: 20_000_000,
                budget_margin_ns: 10_000_000,
                backoff_base_ns: 400_000_000,
                backoff_max_ns: 4_000_000_000,
                reprobe_interval_ns: 6_000_000_000,
                error_backoff_threshold: 4,
            },
            partial_row_margin: 5,
            allow_partial_reads: false,
        };
        assert!(custom.is_valid());
        let roundtrip: AssistOptions = ffi::tpp_assist_options_t::from(custom).into();
        assert_eq!(roundtrip, custom);

        let mut bad = opts;
        bad.heatmap.saddle_ratio = 1.5;
        assert!(!bad.is_valid());

        let dev = DeviceInfo {
            width_mm: 111.42,
            height_mm: 73.0,
            lookback_ns: 0,
            is_clickpad: true,
            x_counts: 1337,
            y_counts: 876,
            firmware_deadband_mm: 0.0,
        };
        let err = HardwareAssist::probe_evdev("nonexistent_event999", dev, Some(opts))
            .expect_err("nonexistent evdev must not attach");
        assert_eq!(err, AssistProbeError::Unsupported);

        assert_eq!(
            HardwareAssist::probe_evdev("nonexistent_event999", dev, Some(bad)).unwrap_err(),
            AssistProbeError::InvalidArgs
        );
        assert_eq!(
            HardwareAssist::probe_evdev("bad\0name", dev, Some(opts)).unwrap_err(),
            AssistProbeError::InvalidArgs
        );
        assert_eq!(
            HardwareAssist::probe_evdev("../event0", dev, Some(opts)).unwrap_err(),
            AssistProbeError::InvalidArgs
        );
        let mut bad_dev = dev;
        bad_dev.width_mm = 0.0;
        assert_eq!(
            HardwareAssist::probe_evdev("nonexistent_event999", bad_dev, Some(opts)).unwrap_err(),
            AssistProbeError::InvalidArgs
        );
    }
}
