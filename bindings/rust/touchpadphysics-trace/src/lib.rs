//! OS-independent rolling binary trace ring and canonical `schema_version: 1` JSONL serializer
//! for `libtouchpadphysics`.

use core::ffi::{c_char, c_void};
use core::fmt;
use core::mem::MaybeUninit;
use core::ptr::NonNull;
use std::ffi::CString;
use std::io;

use touchpadphysics::{
    Config, Contact, ContactTelemetry, DeviceInfo, EvdevButton, EventBatch, LogRecord,
    TelemetryTarget,
};
use touchpadphysics_sys as sys;

#[cfg(feature = "hardware-assist")]
use touchpadphysics_hardware::{HeatmapFrame, HeatmapGeometry};

pub const SCHEMA_VERSION: u32 = ffi::TPP_TRACE_SCHEMA_VERSION;
pub const DEFAULT_WINDOW_SECS: u64 = ffi::TPP_TRACE_DEFAULT_WINDOW_SECS;
pub const MIN_WINDOW_SECS: u64 = ffi::TPP_TRACE_MIN_WINDOW_SECS;
pub const MAX_WINDOW_SECS: u64 = ffi::TPP_TRACE_MAX_WINDOW_SECS;
pub const DEFAULT_MAX_BYTES: usize = ffi::TPP_TRACE_DEFAULT_MAX_BYTES;
pub const MIN_MAX_BYTES: usize = ffi::TPP_TRACE_MIN_MAX_BYTES;
pub const MAX_NOTE_LEN: usize = ffi::TPP_TRACE_MAX_NOTE_LEN;

#[allow(non_camel_case_types)]
mod ffi {
    use core::ffi::{c_char, c_void};
    use core::marker::{PhantomData, PhantomPinned};
    use touchpadphysics_sys as sys;

    pub const TPP_TRACE_SCHEMA_VERSION: u32 = 1;
    pub const TPP_TRACE_DEFAULT_WINDOW_SECS: u64 = 300;
    pub const TPP_TRACE_MIN_WINDOW_SECS: u64 = 10;
    pub const TPP_TRACE_MAX_WINDOW_SECS: u64 = 3600;
    pub const TPP_TRACE_DEFAULT_MAX_BYTES: usize = 16 * 1024 * 1024;
    pub const TPP_TRACE_MIN_MAX_BYTES: usize = 1024;
    pub const TPP_TRACE_MAX_NOTE_LEN: usize = 80;

    pub type tpp_trace_write_fn =
        unsafe extern "C" fn(data: *const c_char, len: usize, user_data: *mut c_void) -> bool;

    #[repr(C)]
    pub struct tpp_trace_recorder_t {
        _data: [u8; 0],
        _marker: PhantomData<(*mut u8, PhantomPinned)>,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, Default, PartialEq)]
    pub struct tpp_trace_heatmap_geom_t {
        pub rows: u32,
        pub cols: u32,
        pub width_mm: f64,
        pub height_mm: f64,
        pub origin_top_left: bool,
        pub reserved: [u8; 7],
    }

    #[repr(C)]
    #[derive(Copy, Clone)]
    pub struct tpp_trace_heatmap_frame_t {
        pub t_start_ns: u64,
        pub t_end_ns: u64,
        pub geom: tpp_trace_heatmap_geom_t,
        pub rows_read: u32,
        pub decoded_cells: u32,
        pub n_blobs: u32,
        pub n_matched: u32,
        pub n_targets: u32,
        pub n_cells: u32,
        pub is_reprobe: bool,
        pub reserved: [u8; 7],
        pub targets: *const sys::tpp_telemetry_target_t,
        pub cells: *const i16,
    }

    #[repr(C)]
    #[derive(Copy, Clone)]
    pub struct tpp_trace_device_meta_t {
        pub sysname: *const c_char,
        pub name: *const c_char,
        pub assist_driver: *const c_char,
        pub dev_info: sys::tpp_device_info_t,
        pub config: sys::tpp_config_t,
        pub heatmap_geom: tpp_trace_heatmap_geom_t,
        pub has_heatmap_geom: bool,
        pub reserved: [u8; 7],
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
    pub struct tpp_trace_stats_t {
        pub entry_count: u64,
        pub approx_bytes: u64,
        pub evicted_count: u64,
    }

    extern "C" {
        pub fn tpp_trace_recorder_create(
            window_secs: u64,
            max_bytes: usize,
        ) -> *mut tpp_trace_recorder_t;
        pub fn tpp_trace_recorder_destroy(rec: *mut tpp_trace_recorder_t);
        pub fn tpp_trace_recorder_clear(rec: *mut tpp_trace_recorder_t);
        pub fn tpp_trace_recorder_stats(
            rec: *const tpp_trace_recorder_t,
            out: *mut tpp_trace_stats_t,
        ) -> bool;

        pub fn tpp_trace_record_evdev_frame(
            rec: *mut tpp_trace_recorder_t,
            t_ns: u64,
            device_sysname: *const c_char,
            syn_dropped: bool,
            contacts: *const sys::tpp_contact_t,
            n_contacts: i32,
            buttons: *const sys::tpp_evdev_button_t,
            n_buttons: i32,
        );
        pub fn tpp_trace_record_typing(rec: *mut tpp_trace_recorder_t, t_ns: u64);
        pub fn tpp_trace_record_physics_flags(
            rec: *mut tpp_trace_recorder_t,
            t_ns: u64,
            flags: u32,
        );
        pub fn tpp_trace_record_focus_changed(rec: *mut tpp_trace_recorder_t, t_ns: u64);
        pub fn tpp_trace_record_vsync_tick(
            rec: *mut tpp_trace_recorder_t,
            present_ns: u64,
            now_ns: u64,
        );
        pub fn tpp_trace_record_heatmap_frame(
            rec: *mut tpp_trace_recorder_t,
            device_sysname: *const c_char,
            frame: *const tpp_trace_heatmap_frame_t,
        );
        pub fn tpp_trace_record_telemetry_applied(
            rec: *mut tpp_trace_recorder_t,
            t_ns: u64,
            device_sysname: *const c_char,
            items: *const sys::tpp_contact_telemetry_t,
            n_items: i32,
        );
        pub fn tpp_trace_record_tpp_events(
            rec: *mut tpp_trace_recorder_t,
            t_ns: u64,
            device_sysname: *const c_char,
            batch: *const sys::tpp_event_batch_t,
        );
        pub fn tpp_trace_record_log(
            rec: *mut tpp_trace_recorder_t,
            device_sysname: *const c_char,
            record: *const sys::tpp_log_record_t,
            fallback_t_ns: u64,
        );

        pub fn tpp_trace_sanitize_note(
            raw: *const c_char,
            out: *mut c_char,
            out_cap: usize,
        ) -> usize;

        pub fn tpp_trace_parse_window_secs(spec: *const c_char) -> u64;

        pub fn tpp_trace_dump_jsonl(
            rec: *const tpp_trace_recorder_t,
            devices: *const tpp_trace_device_meta_t,
            n_devices: u32,
            wall_unix_ms: i64,
            dump_t_ns: u64,
            note: *const c_char,
            write_fn: tpp_trace_write_fn,
            user_data: *mut c_void,
        ) -> bool;
    }
}

#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct TraceHeatmapGeom {
    pub rows: u32,
    pub cols: u32,
    pub width_mm: f64,
    pub height_mm: f64,
    pub origin_top_left: bool,
}

impl TraceHeatmapGeom {
    fn to_raw(self) -> ffi::tpp_trace_heatmap_geom_t {
        ffi::tpp_trace_heatmap_geom_t {
            rows: self.rows,
            cols: self.cols,
            width_mm: self.width_mm,
            height_mm: self.height_mm,
            origin_top_left: self.origin_top_left,
            reserved: [0; 7],
        }
    }
}

#[cfg(feature = "hardware-assist")]
impl From<HeatmapGeometry> for TraceHeatmapGeom {
    fn from(g: HeatmapGeometry) -> Self {
        Self {
            rows: g.rows,
            cols: g.cols,
            width_mm: g.width_mm,
            height_mm: g.height_mm,
            origin_top_left: g.origin_top_left,
        }
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct TraceDeviceMeta {
    pub sysname: String,
    pub name: String,
    pub dev_info: DeviceInfo,
    pub config: Config,
    pub assist_driver: Option<String>,
    pub heatmap_geom: Option<TraceHeatmapGeom>,
}

#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct TraceStats {
    pub entry_count: u64,
    pub approx_bytes: u64,
    pub evicted_count: u64,
}

/// Sanitizes an incident dump note using the canonical C11 allowlist.
pub fn sanitize_note(raw: &str) -> Option<String> {
    let clean_in = raw.replace('\0', " ");
    let c_in = CString::new(clean_in).ok()?;
    let mut buf = [0u8; MAX_NOTE_LEN + 1];
    let n = unsafe {
        ffi::tpp_trace_sanitize_note(c_in.as_ptr(), buf.as_mut_ptr().cast(), buf.len())
    };
    if n == 0 {
        None
    } else {
        String::from_utf8(buf[..n].to_vec()).ok()
    }
}

/// Parses a trace window specification string (for example `"300"`, `"true"`, `"off"`).
///
/// Returns `None` when disabled, invalid, or containing an interior NUL byte.
pub fn parse_window_secs(raw: Option<&str>) -> Option<u64> {
    let spec = raw?;
    let c_spec = CString::new(spec).ok()?;
    let secs = unsafe { ffi::tpp_trace_parse_window_secs(c_spec.as_ptr()) };
    (secs > 0).then_some(secs)
}

fn cstring_lossy(s: &str) -> CString {
    CString::new(s).unwrap_or_else(|_| {
        let cleaned: Vec<u8> = s.bytes().filter(|&b| b != 0).collect();
        CString::new(cleaned).expect("nul-stripped bytes form valid CString")
    })
}

/// Summary of capture-ring drops and latest heatmap geometry observed during one
/// [`TraceRecorder::record_linux_dispatch`] call.
#[cfg(all(feature = "linux", target_os = "linux"))]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct LinuxTraceDrainStats {
    pub dropped_evdev: u32,
    pub dropped_telemetry: u32,
    pub dropped_assist_raw: u32,
    pub last_heatmap_geom: Option<TraceHeatmapGeom>,
}

#[cfg(all(feature = "linux", target_os = "linux"))]
#[derive(Default)]
struct LinuxDrainScratch {
    evdev_frames: Vec<touchpadphysics::EvdevFrame>,
    applied_telemetry: Vec<touchpadphysics_linux::AppliedTelemetryRecord>,
    grouped_telemetry: Vec<ContactTelemetry>,
    #[cfg(feature = "hardware-assist")]
    raw_frames: Vec<HeatmapFrame>,
}

/// Rolling in-RAM binary trace ring buffer with canonical `schema_version: 1` JSONL export.
pub struct TraceRecorder {
    ptr: NonNull<ffi::tpp_trace_recorder_t>,
    #[cfg(all(feature = "linux", target_os = "linux"))]
    linux_scratch: LinuxDrainScratch,
}

// `tpp_trace_recorder_t` owns all its allocations with no global mutable state.
unsafe impl Send for TraceRecorder {}

impl fmt::Debug for TraceRecorder {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("TraceRecorder")
            .field("stats", &self.stats())
            .finish()
    }
}

impl Drop for TraceRecorder {
    fn drop(&mut self) {
        unsafe { ffi::tpp_trace_recorder_destroy(self.ptr.as_ptr()) };
    }
}

impl TraceRecorder {
    pub fn new(window_secs: u64, max_bytes: usize) -> Option<Self> {
        let ptr = unsafe { ffi::tpp_trace_recorder_create(window_secs, max_bytes) };
        NonNull::new(ptr).map(|ptr| Self {
            ptr,
            #[cfg(all(feature = "linux", target_os = "linux"))]
            linux_scratch: LinuxDrainScratch::default(),
        })
    }

    pub fn clear(&mut self) {
        unsafe { ffi::tpp_trace_recorder_clear(self.ptr.as_ptr()) };
    }

    pub fn stats(&self) -> TraceStats {
        let mut raw = MaybeUninit::<ffi::tpp_trace_stats_t>::uninit();
        let ok = unsafe { ffi::tpp_trace_recorder_stats(self.ptr.as_ptr(), raw.as_mut_ptr()) };
        if !ok {
            return TraceStats::default();
        }
        let raw = unsafe { raw.assume_init() };
        TraceStats {
            entry_count: raw.entry_count,
            approx_bytes: raw.approx_bytes,
            evicted_count: raw.evicted_count,
        }
    }

    pub fn record_evdev_frame(
        &mut self,
        t_ns: u64,
        device_sysname: &str,
        syn_dropped: bool,
        contacts: &[Contact],
        buttons: &[EvdevButton],
    ) {
        let c_dev = cstring_lossy(device_sysname);
        let mut raw_btns = [sys::tpp_evdev_button_t::default(); sys::TPP_EVDEV_MAX_BUTTON_EVENTS];
        let nb = buttons.len().min(sys::TPP_EVDEV_MAX_BUTTON_EVENTS);
        for (dst, src) in raw_btns[..nb].iter_mut().zip(buttons[..nb].iter()) {
            *dst = sys::tpp_evdev_button_t {
                t_ns: src.t_ns,
                code: src.code,
                pressed: src.pressed,
                reserved: [0; 3],
            };
        }
        // SAFETY: `Contact` is `#[repr(transparent)]` over `sys::tpp_contact_t`.
        let contacts_ptr = contacts.as_ptr().cast::<sys::tpp_contact_t>();
        unsafe {
            ffi::tpp_trace_record_evdev_frame(
                self.ptr.as_ptr(),
                t_ns,
                c_dev.as_ptr(),
                syn_dropped,
                if contacts.is_empty() {
                    core::ptr::null()
                } else {
                    contacts_ptr
                },
                contacts.len().min(sys::TPP_MAX_CONTACTS) as i32,
                if nb == 0 {
                    core::ptr::null()
                } else {
                    raw_btns.as_ptr()
                },
                nb as i32,
            );
        }
    }

    pub fn record_typing(&mut self, t_ns: u64) {
        unsafe { ffi::tpp_trace_record_typing(self.ptr.as_ptr(), t_ns) };
    }

    pub fn record_physics_flags(&mut self, t_ns: u64, bits: u32) {
        unsafe { ffi::tpp_trace_record_physics_flags(self.ptr.as_ptr(), t_ns, bits) };
    }

    pub fn record_focus_changed(&mut self, t_ns: u64) {
        unsafe { ffi::tpp_trace_record_focus_changed(self.ptr.as_ptr(), t_ns) };
    }

    pub fn record_vsync_tick(&mut self, present_ns: u64, now_ns: u64) {
        unsafe { ffi::tpp_trace_record_vsync_tick(self.ptr.as_ptr(), present_ns, now_ns) };
    }

    #[allow(clippy::too_many_arguments)]
    pub fn record_heatmap_frame(
        &mut self,
        device_sysname: &str,
        t_start_ns: u64,
        t_end_ns: u64,
        geom: TraceHeatmapGeom,
        rows_read: u32,
        decoded_cells: u32,
        n_blobs: u32,
        n_matched: u32,
        is_reprobe: bool,
        targets: &[TelemetryTarget],
        cells: &[i16],
    ) {
        let c_dev = cstring_lossy(device_sysname);
        // SAFETY: `TelemetryTarget` is `#[repr(transparent)]` over `sys::tpp_telemetry_target_t`.
        let raw = ffi::tpp_trace_heatmap_frame_t {
            t_start_ns,
            t_end_ns,
            geom: geom.to_raw(),
            rows_read,
            decoded_cells,
            n_blobs,
            n_matched,
            n_targets: targets.len() as u32,
            n_cells: cells.len() as u32,
            is_reprobe,
            reserved: [0; 7],
            targets: if targets.is_empty() {
                core::ptr::null()
            } else {
                targets.as_ptr().cast::<sys::tpp_telemetry_target_t>()
            },
            cells: if cells.is_empty() {
                core::ptr::null()
            } else {
                cells.as_ptr()
            },
        };
        unsafe {
            ffi::tpp_trace_record_heatmap_frame(self.ptr.as_ptr(), c_dev.as_ptr(), &raw);
        }
    }

    #[cfg(feature = "hardware-assist")]
    pub fn record_heatmap_frame_assist(&mut self, device_sysname: &str, frame: &HeatmapFrame) {
        self.record_heatmap_frame(
            device_sysname,
            frame.t_start_ns,
            frame.t_end_ns,
            frame.geom.into(),
            frame.rows_read,
            frame.decoded_cells,
            frame.n_blobs,
            frame.n_matched,
            frame.is_reprobe,
            &frame.targets,
            &frame.cells,
        );
    }

    pub fn record_telemetry_applied(
        &mut self,
        t_ns: u64,
        device_sysname: &str,
        items: &[ContactTelemetry],
    ) {
        let c_dev = cstring_lossy(device_sysname);
        // SAFETY: `ContactTelemetry` is `#[repr(transparent)]` over `sys::tpp_contact_telemetry_t`.
        let ptr = if items.is_empty() {
            core::ptr::null()
        } else {
            items.as_ptr().cast::<sys::tpp_contact_telemetry_t>()
        };
        unsafe {
            ffi::tpp_trace_record_telemetry_applied(
                self.ptr.as_ptr(),
                t_ns,
                c_dev.as_ptr(),
                ptr,
                items.len().min(sys::TPP_MAX_CONTACTS) as i32,
            );
        }
    }

    pub fn record_tpp_events(
        &mut self,
        t_ns: u64,
        device_sysname: &str,
        batch: &EventBatch,
    ) {
        if batch.is_empty() && !batch.overflow {
            return;
        }
        let c_dev = cstring_lossy(device_sysname);
        let raw = batch.to_raw();
        unsafe {
            ffi::tpp_trace_record_tpp_events(self.ptr.as_ptr(), t_ns, c_dev.as_ptr(), &raw);
        }
    }

    pub fn record_log(
        &mut self,
        device_sysname: &str,
        record: &LogRecord,
        fallback_t_ns: u64,
    ) {
        let c_dev = cstring_lossy(device_sysname);
        let raw = record.to_raw();
        unsafe {
            ffi::tpp_trace_record_log(self.ptr.as_ptr(), c_dev.as_ptr(), &raw, fallback_t_ns);
        }
    }

    #[cfg(all(feature = "linux", target_os = "linux"))]
    fn record_grouped_telemetry(
        &mut self,
        device_sysname: &str,
        records: &[touchpadphysics_linux::AppliedTelemetryRecord],
    ) {
        let mut grouped = core::mem::take(&mut self.linux_scratch.grouped_telemetry);
        let mut idx = 0usize;
        while idx < records.len() {
            let applied_t_ns = records[idx].applied_t_ns;
            grouped.clear();
            while idx < records.len()
                && records[idx].applied_t_ns == applied_t_ns
                && grouped.len() < sys::TPP_MAX_CONTACTS
            {
                grouped.push(records[idx].item);
                idx += 1;
            }
            if !grouped.is_empty() {
                self.record_telemetry_applied(applied_t_ns, device_sysname, &grouped);
            }
        }
        grouped.clear();
        self.linux_scratch.grouped_telemetry = grouped;
    }

    /// Drains a single [`touchpadphysics_linux::LinuxDevice::dispatch`] cycle's capture rings
    /// (decoded evdev frames, timestamp-grouped applied telemetry, and optional hardware-assist
    /// raw heatmap frames), fallback tick metadata, and emitted event batch into `self`.
    ///
    /// Intentionally does **not** drain diagnostic logs: callers should drain logs separately
    /// via `LinuxDevice::drain_logs_all()` so each record can be filtered for system logging
    /// (`tracing`/`journald`) and passed to [`TraceRecorder::record_log`] in one pass.
    #[cfg(all(feature = "linux", target_os = "linux"))]
    pub fn record_linux_dispatch<F: std::os::fd::AsFd>(
        &mut self,
        device_sysname: &str,
        dev: &mut touchpadphysics_linux::LinuxDevice<F>,
        res: &touchpadphysics_linux::LinuxDispatchResult,
        batch: &EventBatch,
    ) -> LinuxTraceDrainStats {
        let mut stats = LinuxTraceDrainStats::default();

        self.linux_scratch.evdev_frames.clear();
        stats.dropped_evdev = dev.drain_evdev_frames(&mut self.linux_scratch.evdev_frames);
        let mut evdev_frames = core::mem::take(&mut self.linux_scratch.evdev_frames);
        for frame in &evdev_frames {
            self.record_evdev_frame(
                frame.ev_time_ns,
                device_sysname,
                frame.syn_dropped,
                frame.contacts(),
                frame.buttons(),
            );
        }
        evdev_frames.clear();
        self.linux_scratch.evdev_frames = evdev_frames;

        self.linux_scratch.applied_telemetry.clear();
        stats.dropped_telemetry =
            dev.drain_applied_telemetry(&mut self.linux_scratch.applied_telemetry);
        let mut applied_telemetry = core::mem::take(&mut self.linux_scratch.applied_telemetry);
        self.record_grouped_telemetry(device_sysname, &applied_telemetry);
        applied_telemetry.clear();
        self.linux_scratch.applied_telemetry = applied_telemetry;

        #[cfg(feature = "hardware-assist")]
        {
            self.linux_scratch.raw_frames.clear();
            stats.dropped_assist_raw =
                dev.drain_assist_raw_frames(&mut self.linux_scratch.raw_frames);
            let mut raw_frames = core::mem::take(&mut self.linux_scratch.raw_frames);
            for frame in raw_frames.drain(..) {
                stats.last_heatmap_geom = Some(frame.geom.into());
                self.record_heatmap_frame_assist(device_sysname, &frame);
            }
            self.linux_scratch.raw_frames = raw_frames;
        }

        if res.from_fallback {
            self.record_vsync_tick(res.fallback_present_ns, res.event_time_ns);
        }
        self.record_tpp_events(res.event_time_ns, device_sysname, batch);

        stats
    }

    /// Streams canonical `schema_version: 1` JSONL (`session_meta`, entries, `marker`) to `writer`.
    pub fn dump_jsonl<W: io::Write>(
        &self,
        devices: &[TraceDeviceMeta],
        wall_unix_ms: i64,
        dump_t_ns: u64,
        note: Option<&str>,
        writer: &mut W,
    ) -> io::Result<()> {
        struct WriteCtx<'a, W: io::Write> {
            writer: &'a mut W,
            err: Option<io::Error>,
        }

        unsafe extern "C" fn trampoline<W: io::Write>(
            data: *const c_char,
            len: usize,
            user_data: *mut c_void,
        ) -> bool {
            let ctx = unsafe { &mut *(user_data as *mut WriteCtx<'_, W>) };
            if ctx.err.is_some() {
                return false;
            }
            let slice = unsafe { core::slice::from_raw_parts(data.cast::<u8>(), len) };
            match ctx.writer.write_all(slice) {
                Ok(()) => true,
                Err(e) => {
                    ctx.err = Some(e);
                    false
                }
            }
        }

        let owned_strings: Vec<(CString, CString, Option<CString>)> = devices
            .iter()
            .map(|d| {
                (
                    cstring_lossy(&d.sysname),
                    cstring_lossy(&d.name),
                    d.assist_driver.as_deref().map(cstring_lossy),
                )
            })
            .collect();

        let raw_devices: Vec<ffi::tpp_trace_device_meta_t> = devices
            .iter()
            .zip(owned_strings.iter())
            .map(|(d, (c_sys, c_name, c_drv))| ffi::tpp_trace_device_meta_t {
                sysname: c_sys.as_ptr(),
                name: c_name.as_ptr(),
                assist_driver: c_drv.as_ref().map_or(core::ptr::null(), |s| s.as_ptr()),
                dev_info: d.dev_info.into(),
                config: d.config.into(),
                heatmap_geom: d.heatmap_geom.unwrap_or_default().to_raw(),
                has_heatmap_geom: d.heatmap_geom.is_some(),
                reserved: [0; 7],
            })
            .collect();

        let c_note = note.map(cstring_lossy);
        let mut ctx = WriteCtx { writer, err: None };

        let ok = unsafe {
            ffi::tpp_trace_dump_jsonl(
                self.ptr.as_ptr(),
                if raw_devices.is_empty() {
                    core::ptr::null()
                } else {
                    raw_devices.as_ptr()
                },
                raw_devices.len() as u32,
                wall_unix_ms,
                dump_t_ns,
                c_note.as_ref().map_or(core::ptr::null(), |s| s.as_ptr()),
                trampoline::<W>,
                (&mut ctx as *mut WriteCtx<'_, W>).cast::<c_void>(),
            )
        };

        if let Some(err) = ctx.err {
            return Err(err);
        }
        if !ok {
            return Err(io::Error::new(
                io::ErrorKind::Other,
                "tpp_trace_dump_jsonl failed",
            ));
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use ffi::*;
    use touchpadphysics::ContactState;

    include!("../../abi_check_common.rs");

    extern "C" {
        fn tpp_rust_trace_abi_fields(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_field_t;
        fn tpp_rust_trace_abi_u64_consts(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_u64_const_t;
    }

    #[test]
    fn ffi_layout_and_constants_match_c11_headers() {
        let rust_fields = [
            rust_abi_field!(tpp_trace_heatmap_geom_t, rows),
            rust_abi_field!(tpp_trace_heatmap_geom_t, cols),
            rust_abi_field!(tpp_trace_heatmap_geom_t, width_mm),
            rust_abi_field!(tpp_trace_heatmap_geom_t, height_mm),
            rust_abi_field!(tpp_trace_heatmap_geom_t, origin_top_left),
            rust_abi_field!(tpp_trace_heatmap_geom_t, reserved),
            rust_abi_field!(tpp_trace_heatmap_frame_t, t_start_ns),
            rust_abi_field!(tpp_trace_heatmap_frame_t, t_end_ns),
            rust_abi_field!(tpp_trace_heatmap_frame_t, geom),
            rust_abi_field!(tpp_trace_heatmap_frame_t, rows_read),
            rust_abi_field!(tpp_trace_heatmap_frame_t, decoded_cells),
            rust_abi_field!(tpp_trace_heatmap_frame_t, n_blobs),
            rust_abi_field!(tpp_trace_heatmap_frame_t, n_matched),
            rust_abi_field!(tpp_trace_heatmap_frame_t, n_targets),
            rust_abi_field!(tpp_trace_heatmap_frame_t, n_cells),
            rust_abi_field!(tpp_trace_heatmap_frame_t, is_reprobe),
            rust_abi_field!(tpp_trace_heatmap_frame_t, reserved),
            rust_abi_field!(tpp_trace_heatmap_frame_t, targets),
            rust_abi_field!(tpp_trace_heatmap_frame_t, cells),
            rust_abi_field!(tpp_trace_device_meta_t, sysname),
            rust_abi_field!(tpp_trace_device_meta_t, name),
            rust_abi_field!(tpp_trace_device_meta_t, assist_driver),
            rust_abi_field!(tpp_trace_device_meta_t, dev_info),
            rust_abi_field!(tpp_trace_device_meta_t, config),
            rust_abi_field!(tpp_trace_device_meta_t, heatmap_geom),
            rust_abi_field!(tpp_trace_device_meta_t, has_heatmap_geom),
            rust_abi_field!(tpp_trace_device_meta_t, reserved),
            rust_abi_field!(tpp_trace_stats_t, entry_count),
            rust_abi_field!(tpp_trace_stats_t, approx_bytes),
            rust_abi_field!(tpp_trace_stats_t, evicted_count),
        ];

        let mut c_len = 0usize;
        let c_ptr = unsafe { tpp_rust_trace_abi_fields(&mut c_len) };
        abi_check_common::assert_fields_match(&rust_fields, c_ptr, c_len);

        let rust_u64 = [
            rust_abi_u64!(TPP_TRACE_SCHEMA_VERSION),
            rust_abi_u64!(TPP_TRACE_DEFAULT_WINDOW_SECS),
            rust_abi_u64!(TPP_TRACE_MIN_WINDOW_SECS),
            rust_abi_u64!(TPP_TRACE_MAX_WINDOW_SECS),
            rust_abi_u64!(TPP_TRACE_DEFAULT_MAX_BYTES),
            rust_abi_u64!(TPP_TRACE_MIN_MAX_BYTES),
            rust_abi_u64!(TPP_TRACE_MAX_NOTE_LEN),
        ];
        let mut c_u64_len = 0usize;
        let c_u64_ptr = unsafe { tpp_rust_trace_abi_u64_consts(&mut c_u64_len) };
        abi_check_common::assert_u64_consts_match(&rust_u64, c_u64_ptr, c_u64_len);
    }

    #[test]
    fn record_and_dump_jsonl_matches_rust_display_format() {
        let mut rec = TraceRecorder::new(300, DEFAULT_MAX_BYTES).expect("valid recorder");
        let contact = Contact::new(14, ContactState::MakeTouch, 54.2, 39.1);
        rec.record_evdev_frame(1_000, "event6", false, &[contact], &[]);
        rec.record_typing(1_100);
        rec.record_physics_flags(1_200, 1);
        rec.record_focus_changed(1_300);
        rec.record_vsync_tick(1_416, 1_400);

        let raw_log = sys::tpp_log_record_t {
            t_ns: 0,
            level: sys::TPP_LOG_DEBUG,
            subsystem: sys::TPP_LOG_SUBSYS_TAP,
            kind: sys::TPP_LOG_TAP_COMMITTED,
            contact_id: 14,
            data: sys::tpp_log_data_t {
                tap_commit: sys::tpp_log_tap_commit_t {
                    x_mm: 55.5,
                    y_mm: 33.25,
                    major_mm: 9.5,
                    pressure: 0.75,
                    travel_mm: 0.12,
                    duration_s: 0.08,
                    dt_since_key_s: 0.0,
                    flags: 0,
                    button_code: touchpadphysics::BTN_LEFT,
                    commit_path: sys::TPP_LOG_TAP_COMMIT_EARLY_RELEASE as u8,
                    fingers: 1,
                    verified: true,
                    has_last_key: false,
                },
            },
        };
        let log = unsafe { LogRecord::from_raw(raw_log) }.expect("valid log record");
        let expected_display = log.to_string();
        rec.record_log("event6", &log, 1_500);

        let meta = TraceDeviceMeta {
            sysname: "event6".to_string(),
            name: "Test Touchpad".to_string(),
            dev_info: DeviceInfo {
                width_mm: 111.4,
                height_mm: 73.0,
                lookback_ns: 0,
                is_clickpad: true,
                x_steps: 0,
                y_steps: 0,
                firmware_deadband_mm: 0.0,
            },
            config: Config::default(),
            assist_driver: Some("pixart".to_string()),
            heatmap_geom: None,
        };

        let mut buf = Vec::new();
        rec.dump_jsonl(&[meta], 1_798_711_512_000, 2_000, Some("thumb graze!"), &mut buf)
            .expect("dump succeeds");
        let text = String::from_utf8(buf).expect("valid UTF-8");
        assert!(text.contains("\"type\":\"session_meta\",\"schema_version\":1"));
        assert!(text.contains("\"x_steps\":0,\"y_steps\":0"));
        assert!(text.contains(&format!("\"message\":\"{expected_display}\"")));
        assert!(text.contains("\"note\":\"thumb graze\""));
        assert_eq!(sanitize_note("  a\tb! "), Some("a b".to_string()));
        assert_eq!(sanitize_note("!!!"), None);
        assert_eq!(parse_window_secs(None), None);
        assert_eq!(parse_window_secs(Some("off")), None);
        assert_eq!(parse_window_secs(Some("300\0extra")), None);
        assert_eq!(parse_window_secs(Some("true")), Some(DEFAULT_WINDOW_SECS));
        assert_eq!(parse_window_secs(Some("5")), Some(MIN_WINDOW_SECS));
        assert_eq!(parse_window_secs(Some("180")), Some(180));
        assert_eq!(parse_window_secs(Some("99999")), Some(MAX_WINDOW_SECS));
        assert_eq!(parse_window_secs(Some("+300")), None);
    }

    #[cfg(all(feature = "linux", target_os = "linux"))]
    #[test]
    fn linux_bridge_groups_applied_telemetry_by_timestamp() {
        let mut rec = TraceRecorder::new(300, DEFAULT_MAX_BYTES).expect("valid recorder");
        let t1 = ContactTelemetry::new(1, 1_000).with_pressure(0.5);
        let t2 = ContactTelemetry::new(2, 1_000).with_pressure(0.6);
        let t3 = ContactTelemetry::new(3, 2_000).with_pressure(0.7);
        rec.record_grouped_telemetry(
            "event6",
            &[
                touchpadphysics_linux::AppliedTelemetryRecord {
                    applied_t_ns: 1_500,
                    item: t1,
                },
                touchpadphysics_linux::AppliedTelemetryRecord {
                    applied_t_ns: 1_500,
                    item: t2,
                },
                touchpadphysics_linux::AppliedTelemetryRecord {
                    applied_t_ns: 2_500,
                    item: t3,
                },
            ],
        );
        // Two grouped telemetry_applied entries (t=1500 with 2 items, t=2500 with 1 item).
        assert_eq!(rec.stats().entry_count, 2);

        let mut buf = Vec::new();
        rec.dump_jsonl(&[], 0, 3_000, None, &mut buf)
            .expect("dump succeeds");
        let text = String::from_utf8(buf).expect("valid UTF-8");
        assert!(text.contains("\"type\":\"telemetry_applied\",\"t_ns\":1500"));
        assert!(text.contains("\"contact_id\":1"));
        assert!(text.contains("\"contact_id\":2"));
        assert!(text.contains("\"type\":\"telemetry_applied\",\"t_ns\":2500"));
        assert!(text.contains("\"contact_id\":3"));
    }
}
