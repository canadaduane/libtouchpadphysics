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

use touchpadphysics::{
    ContactTelemetry, DeviceInfo, LogBatch, LogLevel, LogRecord, LogSubsystems, TelemetryDemand,
    TelemetryTarget,
};
use touchpadphysics_sys as sys;

/// Maximum number of cells supported in a 2D capacitance heatmap.
pub const HEATMAP_MAX_CELLS: usize = ffi::TPP_HEATMAP_MAX_CELLS;

/// Capacity of the opt-in raw heatmap ring buffer inside `HardwareAssist`.
pub const ASSIST_RAW_RING_CAPACITY: usize = ffi::TPP_ASSIST_RAW_RING_CAPACITY;

#[allow(non_camel_case_types)]
mod ffi {
    use core::ffi::{c_char, c_int};
    use core::marker::{PhantomData, PhantomPinned};
    use touchpadphysics_sys as sys;

    pub const TPP_HEATMAP_MAX_CELLS: usize = 2048;
    pub const TPP_ASSIST_RAW_RING_CAPACITY: usize = 16;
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
    pub struct tpp_heatmap_geometry_t {
        pub rows: u32,
        pub cols: u32,
        pub width_mm: f64,
        pub height_mm: f64,
        pub origin_top_left: bool,
        pub reserved: [u8; 7],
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

    #[repr(C)]
    #[derive(Copy, Clone)]
    pub struct tpp_assist_probe_result_t {
        pub status: u32,
        pub reserved: u32,
        pub detail: sys::tpp_log_record_t,
    }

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
        pub cells: [i16; TPP_HEATMAP_MAX_CELLS],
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
            result_out: *mut tpp_assist_probe_result_t,
            result_size: usize,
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
        pub fn tpp_assist_set_log_filter(
            assist: *mut tpp_assist_t,
            level: u32,
            subsystem_mask: u32,
        );
        pub fn tpp_assist_drain_logs(
            assist: *mut tpp_assist_t,
            out_records: *mut sys::tpp_log_record_t,
            max_records: u32,
            dropped_out: *mut u32,
        ) -> u32;
        pub fn tpp_assist_set_raw_capture(assist: *mut tpp_assist_t, enabled: bool) -> bool;
        pub fn tpp_assist_drain_raw_frames(
            assist: *mut tpp_assist_t,
            out_frames: *mut tpp_assist_heatmap_frame_t,
            max_frames: u32,
            dropped_out: *mut u32,
        ) -> u32;
    }
}

/// Category of failure returned when a hardware assist probe does not attach a driver.
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum AssistProbeErrorKind {
    /// Touchpad hardware has no matching sensor assist driver.
    Unsupported = ffi::TPP_ASSIST_PROBE_UNSUPPORTED,
    /// Matching hardware was found, but the current process lacks permission to open its hidraw node.
    NoPermission = ffi::TPP_ASSIST_PROBE_NO_PERMISSION,
    /// Probing the hardware failed with an I/O or initialization error.
    IoError = ffi::TPP_ASSIST_PROBE_IO_ERROR,
    /// Caller supplied invalid device info, options, or evdev sysname.
    InvalidArgs = ffi::TPP_ASSIST_PROBE_INVALID_ARGS,
}

impl AssistProbeErrorKind {
    fn from_raw(status: u32) -> Self {
        match status {
            ffi::TPP_ASSIST_PROBE_NO_PERMISSION => Self::NoPermission,
            ffi::TPP_ASSIST_PROBE_IO_ERROR => Self::IoError,
            ffi::TPP_ASSIST_PROBE_INVALID_ARGS => Self::InvalidArgs,
            _ => Self::Unsupported,
        }
    }

    const fn message(self) -> &'static str {
        match self {
            Self::Unsupported => "touchpad hardware has no matching sensor assist driver",
            Self::NoPermission => "permission denied opening touchpad hidraw device",
            Self::IoError => "I/O error while probing touchpad sensor assist hardware",
            Self::InvalidArgs => "invalid device info, options, or evdev sysname",
        }
    }
}

impl fmt::Display for AssistProbeErrorKind {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.message())
    }
}

/// Structured error returned when [`HardwareAssist::probe_evdev`] fails to attach a driver.
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct AssistProbeError {
    pub kind: AssistProbeErrorKind,
    pub detail: Option<LogRecord>,
}

impl AssistProbeError {
    pub const fn new(kind: AssistProbeErrorKind, detail: Option<LogRecord>) -> Self {
        Self { kind, detail }
    }
}

impl fmt::Display for AssistProbeError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.kind.message())?;
        if let Some(detail) = self.detail {
            write!(f, " ({detail})")?;
        }
        Ok(())
    }
}

impl std::error::Error for AssistProbeError {}

/// Physical dimensions and matrix layout of a 2D capacitance sensor grid.
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct HeatmapGeometry {
    pub rows: u32,
    pub cols: u32,
    pub width_mm: f64,
    pub height_mm: f64,
    pub origin_top_left: bool,
}

impl From<ffi::tpp_heatmap_geometry_t> for HeatmapGeometry {
    fn from(g: ffi::tpp_heatmap_geometry_t) -> Self {
        Self {
            rows: g.rows,
            cols: g.cols,
            width_mm: g.width_mm,
            height_mm: g.height_mm,
            origin_top_left: g.origin_top_left,
        }
    }
}

/// One raw 2D capacitance heatmap snapshot captured by [`HardwareAssist`].
#[derive(Debug, Clone, PartialEq)]
pub struct HeatmapFrame {
    pub t_start_ns: u64,
    pub t_end_ns: u64,
    pub geom: HeatmapGeometry,
    pub rows_read: u32,
    pub decoded_cells: u32,
    pub n_blobs: u32,
    pub n_matched: u32,
    pub is_reprobe: bool,
    pub targets: Vec<TelemetryTarget>,
    pub cells: Vec<i16>,
}

impl HeatmapFrame {
    fn from_raw(raw: &ffi::tpp_assist_heatmap_frame_t) -> Option<Self> {
        let n_cells = (raw.geom.rows as usize).checked_mul(raw.geom.cols as usize)?;
        if n_cells == 0 || n_cells > ffi::TPP_HEATMAP_MAX_CELLS {
            return None;
        }
        let n_targets = (raw.n_targets as usize).min(sys::TPP_MAX_CONTACTS);
        let targets = raw.targets[..n_targets]
            .iter()
            .copied()
            .map(TelemetryTarget::from_raw)
            .collect();
        let cells = raw.cells[..n_cells].to_vec();
        Some(Self {
            t_start_ns: raw.t_start_ns,
            t_end_ns: raw.t_end_ns,
            geom: raw.geom.into(),
            rows_read: raw.rows_read,
            decoded_cells: raw.decoded_cells,
            n_blobs: raw.n_blobs,
            n_matched: raw.n_matched,
            is_reprobe: raw.is_reprobe,
            targets,
            cells,
        })
    }
}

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
    /// Lazy full-capacity scratch buffer (kept at `len == 0`) allocated only while raw capture is
    /// enabled so `drain_raw_frames` avoids both large stack arrays and partial-drain re-arming.
    raw_scratch: Vec<ffi::tpp_assist_heatmap_frame_t>,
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
        let c_sysname = CString::new(evdev_sysname)
            .map_err(|_| AssistProbeError::new(AssistProbeErrorKind::InvalidArgs, None))?;
        let raw_dev: sys::tpp_device_info_t = dev.into();
        let raw_opts = opts.map(ffi::tpp_assist_options_t::from);
        let (opts_ptr, opts_size) = match &raw_opts {
            Some(o) => (
                o as *const ffi::tpp_assist_options_t,
                size_of::<ffi::tpp_assist_options_t>(),
            ),
            None => (core::ptr::null(), 0),
        };
        let mut result = MaybeUninit::<ffi::tpp_assist_probe_result_t>::zeroed();
        let ptr = unsafe {
            ffi::tpp_assist_probe_evdev(
                c_sysname.as_ptr(),
                &raw_dev,
                opts_ptr,
                opts_size,
                result.as_mut_ptr(),
                size_of::<ffi::tpp_assist_probe_result_t>(),
            )
        };
        match NonNull::new(ptr) {
            Some(ptr) => Ok(Self {
                ptr,
                raw_scratch: Vec::new(),
            }),
            None => {
                let result = unsafe { result.assume_init() };
                Err(AssistProbeError::new(
                    AssistProbeErrorKind::from_raw(result.status),
                    // SAFETY: `tpp_assist_probe_evdev` initialized `result.detail` (or left kind == 0).
                    unsafe { LogRecord::from_raw(result.detail) },
                ))
            }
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

    /// Configures pull-based structured diagnostic logging on the assist worker
    /// (default: [`LogLevel::Off`]).
    pub fn set_log_filter(&mut self, level: LogLevel, subsystems: LogSubsystems) {
        unsafe {
            ffi::tpp_assist_set_log_filter(self.ptr.as_ptr(), level as u32, subsystems.bits());
        }
    }

    /// Drains buffered structured log records from the assist worker into a stack-allocated
    /// [`LogBatch`].
    ///
    /// Canonical `notify_fd` wakeup order: [`Self::poll_into`], then [`Self::latency`], then
    /// `drain_logs`, then [`Self::drain_raw_frames`].
    pub fn drain_logs(&mut self) -> LogBatch {
        // SAFETY: `tpp_assist_drain_logs` writes at most `cap` initialized C `tpp_log_record_t`
        // values into `out_ptr` and writes the overflow count into `dropped_out`.
        unsafe {
            LogBatch::drain_with(|out_ptr, cap, dropped_out| {
                ffi::tpp_assist_drain_logs(self.ptr.as_ptr(), out_ptr, cap, dropped_out)
            })
        }
    }

    /// Enables or disables opt-in raw heatmap frame capture on the assist worker (default: `false`).
    ///
    /// Returns `false` if enabling failed to allocate the internal ring or scratch buffer.
    #[must_use]
    pub fn set_raw_capture(&mut self, enabled: bool) -> bool {
        if enabled {
            if self.raw_scratch.capacity() < ASSIST_RAW_RING_CAPACITY {
                let mut buf = Vec::new();
                if buf.try_reserve_exact(ASSIST_RAW_RING_CAPACITY).is_err() {
                    return false;
                }
                self.raw_scratch = buf;
            }
            let ok = unsafe { ffi::tpp_assist_set_raw_capture(self.ptr.as_ptr(), true) };
            if !ok {
                self.raw_scratch = Vec::new();
            }
            ok
        } else {
            let ok = unsafe { ffi::tpp_assist_set_raw_capture(self.ptr.as_ptr(), false) };
            self.raw_scratch = Vec::new();
            ok
        }
    }

    /// Drains buffered raw heatmap frames into `out` in FIFO order and returns the count of
    /// dropped frames since the previous drain.
    ///
    /// Performs a single full-capacity FFI drain so C never spuriously re-arms `notify_fd`,
    /// allocates zero heap memory when no frames are pending, and avoids stack-allocating raw
    /// heatmap frames.
    /// Canonical `notify_fd` wakeup order: [`Self::poll_into`], then [`Self::latency`], then
    /// [`Self::drain_logs`], then `drain_raw_frames`.
    pub fn drain_raw_frames(&mut self, out: &mut Vec<HeatmapFrame>) -> u32 {
        debug_assert!(self.raw_scratch.is_empty());
        if self.raw_scratch.capacity() < ASSIST_RAW_RING_CAPACITY {
            return 0;
        }
        let spare = &mut self.raw_scratch.spare_capacity_mut()[..ASSIST_RAW_RING_CAPACITY];
        let mut dropped = 0u32;
        let count = unsafe {
            ffi::tpp_assist_drain_raw_frames(
                self.ptr.as_ptr(),
                spare.as_mut_ptr() as *mut ffi::tpp_assist_heatmap_frame_t,
                ASSIST_RAW_RING_CAPACITY as u32,
                &mut dropped,
            )
        } as usize;
        let count = count.min(ASSIST_RAW_RING_CAPACITY);
        for slot in &spare[..count] {
            let frame = unsafe { slot.assume_init_ref() };
            if let Some(decoded) = HeatmapFrame::from_raw(frame) {
                out.push(decoded);
            }
        }
        dropped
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
            rust_abi_field!(tpp_heatmap_geometry_t, rows),
            rust_abi_field!(tpp_heatmap_geometry_t, cols),
            rust_abi_field!(tpp_heatmap_geometry_t, width_mm),
            rust_abi_field!(tpp_heatmap_geometry_t, height_mm),
            rust_abi_field!(tpp_heatmap_geometry_t, origin_top_left),
            rust_abi_field!(tpp_heatmap_geometry_t, reserved),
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
            rust_abi_field!(tpp_assist_probe_result_t, status),
            rust_abi_field!(tpp_assist_probe_result_t, reserved),
            rust_abi_field!(tpp_assist_probe_result_t, detail),
            rust_abi_field!(tpp_assist_heatmap_frame_t, t_start_ns),
            rust_abi_field!(tpp_assist_heatmap_frame_t, t_end_ns),
            rust_abi_field!(tpp_assist_heatmap_frame_t, geom),
            rust_abi_field!(tpp_assist_heatmap_frame_t, rows_read),
            rust_abi_field!(tpp_assist_heatmap_frame_t, decoded_cells),
            rust_abi_field!(tpp_assist_heatmap_frame_t, n_targets),
            rust_abi_field!(tpp_assist_heatmap_frame_t, n_blobs),
            rust_abi_field!(tpp_assist_heatmap_frame_t, n_matched),
            rust_abi_field!(tpp_assist_heatmap_frame_t, is_reprobe),
            rust_abi_field!(tpp_assist_heatmap_frame_t, reserved),
            rust_abi_field!(tpp_assist_heatmap_frame_t, targets),
            rust_abi_field!(tpp_assist_heatmap_frame_t, cells),
        ];

        let mut c_len = 0usize;
        let c_ptr = unsafe { tpp_rust_hw_abi_fields(&mut c_len) };
        abi_check_common::assert_fields_match(&rust_fields, c_ptr, c_len);

        let rust_u64s = [
            rust_abi_u64!(TPP_HEATMAP_MAX_CELLS),
            rust_abi_u64!(TPP_ASSIST_RAW_RING_CAPACITY),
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
            AssistProbeErrorKind::Unsupported as u32,
            ffi::TPP_ASSIST_PROBE_UNSUPPORTED
        );
        assert_eq!(
            AssistProbeErrorKind::NoPermission as u32,
            ffi::TPP_ASSIST_PROBE_NO_PERMISSION
        );
        assert_eq!(
            AssistProbeErrorKind::IoError as u32,
            ffi::TPP_ASSIST_PROBE_IO_ERROR
        );
        assert_eq!(
            AssistProbeErrorKind::InvalidArgs as u32,
            ffi::TPP_ASSIST_PROBE_INVALID_ARGS
        );
        for kind in [
            AssistProbeErrorKind::Unsupported,
            AssistProbeErrorKind::NoPermission,
            AssistProbeErrorKind::IoError,
            AssistProbeErrorKind::InvalidArgs,
        ] {
            assert!(!AssistProbeError::new(kind, None).to_string().is_empty());
        }

        let sample_raw = sys::tpp_log_record_t {
            t_ns: 0,
            level: sys::TPP_LOG_WARN,
            subsystem: sys::TPP_LOG_SUBSYS_ASSIST,
            kind: sys::TPP_LOG_ASSIST_PROBE_FAIL,
            contact_id: sys::TPP_LOG_CONTACT_ID_NONE,
            data: sys::tpp_log_data_t {
                assist_probe: sys::tpp_log_assist_probe_t {
                    step: sys::TPP_LOG_ASSIST_PROBE_FLOCK,
                    os_errno: 11,
                    part_id: 0,
                    rows: 0,
                    cols: 0,
                    reserved: 0,
                },
            },
        };
        let detailed_err = AssistProbeError::new(
            AssistProbeErrorKind::IoError,
            // SAFETY: `sample_raw.data.assist_probe` matches `TPP_LOG_ASSIST_PROBE_FAIL`.
            unsafe { LogRecord::from_raw(sample_raw) },
        );
        assert!(detailed_err.detail.is_some());
        assert!(detailed_err.to_string().contains("step=flock"));
        assert!(detailed_err.to_string().contains("errno=11"));

        let mut alloc_raw = sample_raw;
        alloc_raw.data.assist_probe.step = sys::TPP_LOG_ASSIST_PROBE_ALLOC;
        alloc_raw.data.assist_probe.os_errno = 12;
        let alloc_err = AssistProbeError::new(
            AssistProbeErrorKind::IoError,
            // SAFETY: `alloc_raw.data.assist_probe` matches `TPP_LOG_ASSIST_PROBE_FAIL`.
            unsafe { LogRecord::from_raw(alloc_raw) },
        );
        assert!(alloc_err.to_string().contains("step=alloc"));
        assert!(alloc_err.to_string().contains("errno=12"));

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
        assert_eq!(err.kind, AssistProbeErrorKind::Unsupported);
        assert!(err.detail.is_none());

        assert_eq!(
            HardwareAssist::probe_evdev("nonexistent_event999", dev, Some(bad))
                .unwrap_err()
                .kind,
            AssistProbeErrorKind::InvalidArgs
        );
        assert_eq!(
            HardwareAssist::probe_evdev("bad\0name", dev, Some(opts))
                .unwrap_err()
                .kind,
            AssistProbeErrorKind::InvalidArgs
        );
        assert_eq!(
            HardwareAssist::probe_evdev("../event0", dev, Some(opts))
                .unwrap_err()
                .kind,
            AssistProbeErrorKind::InvalidArgs
        );
        let mut bad_dev = dev;
        bad_dev.width_mm = 0.0;
        assert_eq!(
            HardwareAssist::probe_evdev("nonexistent_event999", bad_dev, Some(opts))
                .unwrap_err()
                .kind,
            AssistProbeErrorKind::InvalidArgs
        );
    }

    #[test]
    fn heatmap_frame_from_raw_truncates_clamps_and_rejects_invalid_geometry() {
        let mut raw: ffi::tpp_assist_heatmap_frame_t = unsafe { core::mem::zeroed() };
        raw.t_start_ns = 1_000;
        raw.t_end_ns = 51_000;
        raw.geom = ffi::tpp_heatmap_geometry_t {
            rows: 19,
            cols: 29,
            width_mm: 111.4,
            height_mm: 73.0,
            origin_top_left: true,
            reserved: [0; 7],
        };
        raw.rows_read = 12;
        raw.decoded_cells = 12 * 29;
        raw.n_targets = 2;
        raw.n_blobs = 1;
        raw.n_matched = 1;
        raw.is_reprobe = true;
        raw.targets[0] = sys::tpp_telemetry_target_t {
            contact_id: 7,
            reason: sys::TPP_TELEMETRY_REASON_TAP_VERIFY,
            wanted_flags: sys::TPP_CONTACT_HAS_ELLIPSE | sys::TPP_CONTACT_HAS_PRESSURE,
            reserved: 0,
            x_mm: 50.0,
            y_mm: 30.0,
            touchdown_ns: 900,
            deadline_ns: 80_000,
        };
        raw.targets[1] = sys::tpp_telemetry_target_t {
            contact_id: 9,
            reason: sys::TPP_TELEMETRY_REASON_PALM_VERIFY,
            wanted_flags: sys::TPP_CONTACT_HAS_PRESSURE,
            reserved: 0,
            x_mm: 10.0,
            y_mm: 20.0,
            touchdown_ns: 950,
            deadline_ns: 90_000,
        };
        raw.cells[0] = 321;
        raw.cells[19 * 29 - 1] = -12;
        raw.cells[19 * 29] = 999;

        let frame = HeatmapFrame::from_raw(&raw).expect("valid 19x29 geometry");
        assert_eq!(frame.t_start_ns, 1_000);
        assert_eq!(frame.t_end_ns, 51_000);
        assert_eq!(frame.geom.rows, 19);
        assert_eq!(frame.geom.cols, 29);
        assert!(frame.geom.origin_top_left);
        assert_eq!(frame.rows_read, 12);
        assert_eq!(frame.decoded_cells, 12 * 29);
        assert_eq!(frame.n_blobs, 1);
        assert_eq!(frame.n_matched, 1);
        assert!(frame.is_reprobe);
        assert_eq!(frame.cells.len(), 19 * 29);
        assert_eq!(frame.cells[0], 321);
        assert_eq!(frame.cells[19 * 29 - 1], -12);
        assert_eq!(frame.targets.len(), 2);
        assert_eq!(frame.targets[0].contact_id(), 7);
        assert_eq!(frame.targets[1].contact_id(), 9);

        // Out-of-range n_targets clamps to TPP_MAX_CONTACTS without panicking.
        raw.n_targets = 99;
        let clamped = HeatmapFrame::from_raw(&raw).expect("clamped targets");
        assert_eq!(clamped.targets.len(), sys::TPP_MAX_CONTACTS);

        // Zero or overflowing geometry is rejected cleanly.
        raw.geom.rows = 0;
        assert!(HeatmapFrame::from_raw(&raw).is_none());

        raw.geom.rows = 64;
        raw.geom.cols = 64;
        assert!(HeatmapFrame::from_raw(&raw).is_none());

        raw.geom.rows = u32::MAX;
        raw.geom.cols = u32::MAX;
        assert!(HeatmapFrame::from_raw(&raw).is_none());
    }
}
