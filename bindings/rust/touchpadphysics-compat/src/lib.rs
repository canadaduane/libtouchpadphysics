//! Safe Rust wrapper for `libtouchpadphysics-compat`.
//!
//! Provides zero-syscall client scroll compatibility rule tables, toolkit soname
//! classification, and per-seat `wl_fixed_t`-safe scroll adaptation.

use core::ffi::CStr;
use core::mem::MaybeUninit;
use core::ptr::{self, NonNull};
use std::ffi::CString;

use touchpadphysics::EventBatch;

pub const PROFILE_NAME_MAX: usize = ffi::TPP_COMPAT_PROFILE_NAME_MAX;
pub const MIN_QUANTIZE_MULT: u32 = ffi::TPP_COMPAT_MIN_QUANTIZE_MULT;
pub const MAX_QUANTIZE_MULT: u32 = ffi::TPP_COMPAT_MAX_QUANTIZE_MULT;
pub const MAX_SCALE: f64 = ffi::TPP_COMPAT_MAX_SCALE;

#[allow(non_camel_case_types, dead_code)]
pub mod ffi {
    use core::ffi::c_char;
    use core::marker::{PhantomData, PhantomPinned};
    use touchpadphysics_sys as sys;

    pub const TPP_COMPAT_PROFILE_NAME_MAX: usize = 48;
    pub const TPP_COMPAT_MIN_QUANTIZE_MULT: u32 = 2;
    pub const TPP_COMPAT_MAX_QUANTIZE_MULT: u32 = 128;
    pub const TPP_COMPAT_MAX_SCALE: f64 = 100.0;

    pub const TPP_COMPAT_PROTO_ANY: u32 = 0;
    pub const TPP_COMPAT_PROTO_WAYLAND: u32 = 1;
    pub const TPP_COMPAT_PROTO_X11: u32 = 2;

    pub const TPP_COMPAT_TIER_DEFAULT: u32 = 0;
    pub const TPP_COMPAT_TIER_PROBE: u32 = 1;
    pub const TPP_COMPAT_TIER_BUILTIN: u32 = 2;
    pub const TPP_COMPAT_TIER_SYSTEM: u32 = 3;
    pub const TPP_COMPAT_TIER_USER: u32 = 4;

    pub const TPP_COMPAT_SCALE_CONTINUOUS: u32 = 0;
    pub const TPP_COMPAT_SCALE_QUANTIZED_INT: u32 = 1;

    pub const TPP_COMPAT_STOP_NORMAL: u32 = 0;
    pub const TPP_COMPAT_STOP_NO_HOLD_CANCEL: u32 = 1;
    pub const TPP_COMPAT_STOP_SUPPRESS: u32 = 2;

    #[repr(C)]
    pub struct tpp_compat_table_t {
        _data: [u8; 0],
        _marker: PhantomData<(*mut u8, PhantomPinned)>,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq)]
    pub struct tpp_compat_policy_t {
        pub scale: f64,
        pub scale_mode: u32,
        pub client_int_multiplier: u32,
        pub stop_mode: u32,
        pub reserved: u32,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone)]
    pub struct tpp_compat_client_t {
        pub protocol: u32,
        pub pid: i32,
        pub app_id: *const c_char,
        pub wm_instance: *const c_char,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq)]
    pub struct tpp_compat_match_info_t {
        pub policy: tpp_compat_policy_t,
        pub tier: u32,
        pub reserved: u32,
        pub profile_name: [c_char; TPP_COMPAT_PROFILE_NAME_MAX],
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq)]
    pub struct tpp_compat_adapter_t {
        pub policy: tpp_compat_policy_t,
        pub accum_x: f64,
        pub accum_y: f64,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
    pub struct tpp_compat_stop_result_t {
        pub emit_horizontal: bool,
        pub emit_vertical: bool,
        pub emit_hold_cancel: bool,
        pub reserved: [u8; 5],
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
    pub struct tpp_compat_parse_result_t {
        pub line_number: u32,
        pub rejected_lines: u32,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
    pub struct tpp_compat_soname_scan_t {
        pub saw_gecko: bool,
        pub saw_webkit2gtk_4: bool,
        pub saw_webkitgtk_6: bool,
        pub reserved: [u8; 5],
    }

    extern "C" {
        pub fn tpp_compat_policy_flat() -> tpp_compat_policy_t;
        pub fn tpp_compat_policy_validate(policy: *const tpp_compat_policy_t) -> bool;

        pub fn tpp_compat_table_create(include_builtins: bool) -> *mut tpp_compat_table_t;
        pub fn tpp_compat_table_destroy(table: *mut tpp_compat_table_t);
        pub fn tpp_compat_table_load_text(
            table: *mut tpp_compat_table_t,
            tier: u32,
            text: *const c_char,
            text_len: usize,
            parse_result_out: *mut tpp_compat_parse_result_t,
        ) -> bool;
        pub fn tpp_compat_table_find_profile(
            table: *const tpp_compat_table_t,
            name: *const c_char,
            policy_out: *mut tpp_compat_policy_t,
        ) -> bool;
        pub fn tpp_compat_table_resolve(
            table: *const tpp_compat_table_t,
            client: *const tpp_compat_client_t,
            policy_out: *mut tpp_compat_policy_t,
            match_info_out: *mut tpp_compat_match_info_t,
        ) -> bool;

        pub fn tpp_compat_soname_scan_init(scan: *mut tpp_compat_soname_scan_t);
        pub fn tpp_compat_soname_scan_feed_path(
            scan: *mut tpp_compat_soname_scan_t,
            path: *const c_char,
            path_len: usize,
        );
        pub fn tpp_compat_soname_scan_resolve(
            scan: *const tpp_compat_soname_scan_t,
            table: *const tpp_compat_table_t,
            policy_out: *mut tpp_compat_policy_t,
            match_info_out: *mut tpp_compat_match_info_t,
        ) -> bool;

        pub fn tpp_compat_adapter_init(adapter: *mut tpp_compat_adapter_t);
        pub fn tpp_compat_adapter_set_policy(
            adapter: *mut tpp_compat_adapter_t,
            policy: *const tpp_compat_policy_t,
        ) -> bool;
        pub fn tpp_compat_adapter_reset(adapter: *mut tpp_compat_adapter_t);
        pub fn tpp_compat_adapter_step_scroll(
            adapter: *mut tpp_compat_adapter_t,
            dx: f64,
            dy: f64,
            out_dx: *mut f64,
            out_dy: *mut f64,
        ) -> bool;
        pub fn tpp_compat_adapter_step_stop(
            adapter: *mut tpp_compat_adapter_t,
            horizontal: bool,
            vertical: bool,
            suppress_client_fling: bool,
            out_stop: *mut tpp_compat_stop_result_t,
        );
        pub fn tpp_compat_adapter_apply_batch(
            adapter: *mut tpp_compat_adapter_t,
            batch: *mut sys::tpp_event_batch_t,
        );
    }
}

#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Hash)]
pub enum CompatProtocol {
    Any = ffi::TPP_COMPAT_PROTO_ANY,
    Wayland = ffi::TPP_COMPAT_PROTO_WAYLAND,
    X11 = ffi::TPP_COMPAT_PROTO_X11,
}

#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Hash)]
pub enum CompatTier {
    Default = ffi::TPP_COMPAT_TIER_DEFAULT,
    Probe = ffi::TPP_COMPAT_TIER_PROBE,
    Builtin = ffi::TPP_COMPAT_TIER_BUILTIN,
    System = ffi::TPP_COMPAT_TIER_SYSTEM,
    User = ffi::TPP_COMPAT_TIER_USER,
}

impl CompatTier {
    pub fn from_raw(v: u32) -> Self {
        match v {
            ffi::TPP_COMPAT_TIER_PROBE => Self::Probe,
            ffi::TPP_COMPAT_TIER_BUILTIN => Self::Builtin,
            ffi::TPP_COMPAT_TIER_SYSTEM => Self::System,
            ffi::TPP_COMPAT_TIER_USER => Self::User,
            _ => Self::Default,
        }
    }
}

#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Hash)]
pub enum CompatScaleMode {
    Continuous = ffi::TPP_COMPAT_SCALE_CONTINUOUS,
    QuantizedInt = ffi::TPP_COMPAT_SCALE_QUANTIZED_INT,
}

impl CompatScaleMode {
    fn from_raw(v: u32) -> Self {
        match v {
            ffi::TPP_COMPAT_SCALE_QUANTIZED_INT => Self::QuantizedInt,
            _ => Self::Continuous,
        }
    }
}

#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Hash)]
pub enum CompatStopMode {
    Normal = ffi::TPP_COMPAT_STOP_NORMAL,
    NoHoldCancel = ffi::TPP_COMPAT_STOP_NO_HOLD_CANCEL,
    Suppress = ffi::TPP_COMPAT_STOP_SUPPRESS,
}

impl CompatStopMode {
    fn from_raw(v: u32) -> Self {
        match v {
            ffi::TPP_COMPAT_STOP_NO_HOLD_CANCEL => Self::NoHoldCancel,
            ffi::TPP_COMPAT_STOP_SUPPRESS => Self::Suppress,
            _ => Self::Normal,
        }
    }
}

#[derive(Debug, Copy, Clone, PartialEq)]
pub struct CompatPolicy {
    pub scale: f64,
    pub scale_mode: CompatScaleMode,
    pub client_int_multiplier: u32,
    pub stop_mode: CompatStopMode,
}

impl Default for CompatPolicy {
    fn default() -> Self {
        Self::flat()
    }
}

impl CompatPolicy {
    pub fn flat() -> Self {
        let raw = unsafe { ffi::tpp_compat_policy_flat() };
        Self::from_raw(raw)
    }

    pub fn from_raw(raw: ffi::tpp_compat_policy_t) -> Self {
        Self {
            scale: raw.scale,
            scale_mode: CompatScaleMode::from_raw(raw.scale_mode),
            client_int_multiplier: raw.client_int_multiplier,
            stop_mode: CompatStopMode::from_raw(raw.stop_mode),
        }
    }

    pub fn to_raw(self) -> ffi::tpp_compat_policy_t {
        ffi::tpp_compat_policy_t {
            scale: self.scale,
            scale_mode: self.scale_mode as u32,
            client_int_multiplier: self.client_int_multiplier,
            stop_mode: self.stop_mode as u32,
            reserved: 0,
        }
    }

    pub fn is_valid(&self) -> bool {
        let raw = self.to_raw();
        unsafe { ffi::tpp_compat_policy_validate(&raw) }
    }
}

/// Focused client surface identity passed to [`CompatTable::resolve`] or `LinuxDevice::notify_pointer_focus`.
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub struct CompatClient<'a> {
    pub protocol: CompatProtocol,
    pub pid: i32,
    pub app_id: Option<&'a str>,
    pub wm_instance: Option<&'a str>,
}

impl<'a> CompatClient<'a> {
    pub fn wayland(pid: i32, app_id: Option<&'a str>) -> Self {
        Self {
            protocol: CompatProtocol::Wayland,
            pid,
            app_id,
            wm_instance: None,
        }
    }

    pub fn x11(app_id: Option<&'a str>, wm_instance: Option<&'a str>) -> Self {
        Self {
            protocol: CompatProtocol::X11,
            pid: 0,
            app_id,
            wm_instance,
        }
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct CompatMatchInfo {
    pub policy: CompatPolicy,
    pub tier: CompatTier,
    pub profile_name: String,
}

impl CompatMatchInfo {
    pub fn from_raw(raw: ffi::tpp_compat_match_info_t) -> Self {
        let mut buf = raw.profile_name;
        buf[PROFILE_NAME_MAX - 1] = 0;
        let name = unsafe { CStr::from_ptr(buf.as_ptr()) }
            .to_string_lossy()
            .into_owned();
        Self {
            policy: CompatPolicy::from_raw(raw.policy),
            tier: CompatTier::from_raw(raw.tier),
            profile_name: name,
        }
    }
}

#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct CompatParseResult {
    pub line_number: u32,
    pub rejected_lines: u32,
}

#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct CompatStopResult {
    pub emit_horizontal: bool,
    pub emit_vertical: bool,
    pub emit_hold_cancel: bool,
}

#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct CompatSonameScan {
    raw: ffi::tpp_compat_soname_scan_t,
}

impl CompatSonameScan {
    pub fn new() -> Self {
        let mut raw = MaybeUninit::<ffi::tpp_compat_soname_scan_t>::uninit();
        unsafe { ffi::tpp_compat_soname_scan_init(raw.as_mut_ptr()) };
        Self {
            raw: unsafe { raw.assume_init() },
        }
    }

    pub fn feed_path(&mut self, path: &str) {
        unsafe {
            ffi::tpp_compat_soname_scan_feed_path(
                &mut self.raw,
                path.as_ptr().cast(),
                path.len(),
            );
        }
    }

    pub fn resolve(&self, table: Option<&CompatTable>) -> (bool, CompatMatchInfo) {
        let mut info = MaybeUninit::<ffi::tpp_compat_match_info_t>::zeroed();
        let tptr = table.map_or(ptr::null(), |t| t.ptr.as_ptr());
        let matched = unsafe {
            ffi::tpp_compat_soname_scan_resolve(
                &self.raw,
                tptr,
                ptr::null_mut(),
                info.as_mut_ptr(),
            )
        };
        (matched, CompatMatchInfo::from_raw(unsafe { info.assume_init() }))
    }
}

/// Compiled client scroll compatibility rule table.
pub struct CompatTable {
    ptr: NonNull<ffi::tpp_compat_table_t>,
}

unsafe impl Send for CompatTable {}

impl Drop for CompatTable {
    fn drop(&mut self) {
        unsafe { ffi::tpp_compat_table_destroy(self.ptr.as_ptr()) };
    }
}

impl CompatTable {
    pub fn new(include_builtins: bool) -> Option<Self> {
        let ptr = unsafe { ffi::tpp_compat_table_create(include_builtins) };
        NonNull::new(ptr).map(|ptr| Self { ptr })
    }

    pub fn load_text(&mut self, tier: CompatTier, text: &str) -> Result<CompatParseResult, ()> {
        let mut res = ffi::tpp_compat_parse_result_t::default();
        let ok = unsafe {
            ffi::tpp_compat_table_load_text(
                self.ptr.as_ptr(),
                tier as u32,
                text.as_ptr().cast(),
                text.len(),
                &mut res,
            )
        };
        if ok {
            Ok(CompatParseResult {
                line_number: res.line_number,
                rejected_lines: res.rejected_lines,
            })
        } else {
            Err(())
        }
    }

    pub fn find_profile(&self, name: &str) -> Option<CompatPolicy> {
        let c_name = CString::new(name).ok()?;
        let mut raw = MaybeUninit::<ffi::tpp_compat_policy_t>::uninit();
        let ok = unsafe {
            ffi::tpp_compat_table_find_profile(self.ptr.as_ptr(), c_name.as_ptr(), raw.as_mut_ptr())
        };
        ok.then(|| CompatPolicy::from_raw(unsafe { raw.assume_init() }))
    }

    pub fn resolve(&self, client: &CompatClient<'_>) -> (bool, CompatMatchInfo) {
        let c_app = client.app_id.and_then(|s| CString::new(s).ok());
        let c_inst = client.wm_instance.and_then(|s| CString::new(s).ok());
        let raw_client = ffi::tpp_compat_client_t {
            protocol: client.protocol as u32,
            pid: client.pid,
            app_id: c_app.as_ref().map_or(ptr::null(), |s| s.as_ptr()),
            wm_instance: c_inst.as_ref().map_or(ptr::null(), |s| s.as_ptr()),
        };
        let mut info = MaybeUninit::<ffi::tpp_compat_match_info_t>::zeroed();
        let matched = unsafe {
            ffi::tpp_compat_table_resolve(
                self.ptr.as_ptr(),
                &raw_client,
                ptr::null_mut(),
                info.as_mut_ptr(),
            )
        };
        (matched, CompatMatchInfo::from_raw(unsafe { info.assume_init() }))
    }
}

/// Per-seat stateful scroll adapter (stack-allocated, zero heap allocation).
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct CompatAdapter {
    raw: ffi::tpp_compat_adapter_t,
}

impl Default for CompatAdapter {
    fn default() -> Self {
        Self::new()
    }
}

impl CompatAdapter {
    pub fn new() -> Self {
        let mut raw = MaybeUninit::<ffi::tpp_compat_adapter_t>::uninit();
        unsafe { ffi::tpp_compat_adapter_init(raw.as_mut_ptr()) };
        Self {
            raw: unsafe { raw.assume_init() },
        }
    }

    pub fn policy(&self) -> CompatPolicy {
        CompatPolicy::from_raw(self.raw.policy)
    }

    pub fn set_policy(&mut self, policy: CompatPolicy) -> bool {
        let raw_pol = policy.to_raw();
        unsafe { ffi::tpp_compat_adapter_set_policy(&mut self.raw, &raw_pol) }
    }

    pub fn reset(&mut self) {
        unsafe { ffi::tpp_compat_adapter_reset(&mut self.raw) };
    }

    pub fn step_scroll(&mut self, dx: f64, dy: f64) -> Option<(f64, f64)> {
        let mut out_dx = 0.0;
        let mut out_dy = 0.0;
        let emit = unsafe {
            ffi::tpp_compat_adapter_step_scroll(&mut self.raw, dx, dy, &mut out_dx, &mut out_dy)
        };
        emit.then_some((out_dx, out_dy))
    }

    pub fn step_stop(
        &mut self,
        horizontal: bool,
        vertical: bool,
        suppress_client_fling: bool,
    ) -> CompatStopResult {
        let mut res = ffi::tpp_compat_stop_result_t::default();
        unsafe {
            ffi::tpp_compat_adapter_step_stop(
                &mut self.raw,
                horizontal,
                vertical,
                suppress_client_fling,
                &mut res,
            );
        }
        CompatStopResult {
            emit_horizontal: res.emit_horizontal,
            emit_vertical: res.emit_vertical,
            emit_hold_cancel: res.emit_hold_cancel,
        }
    }

    pub fn apply_batch(&mut self, batch: &mut EventBatch) {
        let mut raw = batch.to_raw();
        unsafe {
            ffi::tpp_compat_adapter_apply_batch(&mut self.raw, &mut raw);
            *batch = EventBatch::from_raw(raw);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use ffi::*;

    include!("../../abi_check_common.rs");

    extern "C" {
        fn tpp_rust_compat_abi_fields(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_field_t;
        fn tpp_rust_compat_abi_u64_consts(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_u64_const_t;
        fn tpp_rust_compat_abi_f64_consts(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_f64_const_t;
    }

    #[test]
    fn ffi_layout_and_constants_match_c11_headers() {
        let rust_fields = [
            rust_abi_field!(tpp_compat_policy_t, scale),
            rust_abi_field!(tpp_compat_policy_t, scale_mode),
            rust_abi_field!(tpp_compat_policy_t, client_int_multiplier),
            rust_abi_field!(tpp_compat_policy_t, stop_mode),
            rust_abi_field!(tpp_compat_policy_t, reserved),
            rust_abi_field!(tpp_compat_client_t, protocol),
            rust_abi_field!(tpp_compat_client_t, pid),
            rust_abi_field!(tpp_compat_client_t, app_id),
            rust_abi_field!(tpp_compat_client_t, wm_instance),
            rust_abi_field!(tpp_compat_match_info_t, policy),
            rust_abi_field!(tpp_compat_match_info_t, tier),
            rust_abi_field!(tpp_compat_match_info_t, reserved),
            rust_abi_field!(tpp_compat_match_info_t, profile_name),
            rust_abi_field!(tpp_compat_adapter_t, policy),
            rust_abi_field!(tpp_compat_adapter_t, accum_x),
            rust_abi_field!(tpp_compat_adapter_t, accum_y),
            rust_abi_field!(tpp_compat_stop_result_t, emit_horizontal),
            rust_abi_field!(tpp_compat_stop_result_t, emit_vertical),
            rust_abi_field!(tpp_compat_stop_result_t, emit_hold_cancel),
            rust_abi_field!(tpp_compat_stop_result_t, reserved),
            rust_abi_field!(tpp_compat_parse_result_t, line_number),
            rust_abi_field!(tpp_compat_parse_result_t, rejected_lines),
            rust_abi_field!(tpp_compat_soname_scan_t, saw_gecko),
            rust_abi_field!(tpp_compat_soname_scan_t, saw_webkit2gtk_4),
            rust_abi_field!(tpp_compat_soname_scan_t, saw_webkitgtk_6),
            rust_abi_field!(tpp_compat_soname_scan_t, reserved),
        ];
        let mut c_len = 0usize;
        let c_ptr = unsafe { tpp_rust_compat_abi_fields(&mut c_len) };
        abi_check_common::assert_fields_match(&rust_fields, c_ptr, c_len);

        let rust_u64 = [
            rust_abi_u64!(TPP_COMPAT_PROFILE_NAME_MAX),
            rust_abi_u64!(TPP_COMPAT_MIN_QUANTIZE_MULT),
            rust_abi_u64!(TPP_COMPAT_MAX_QUANTIZE_MULT),
            rust_abi_u64!(TPP_COMPAT_PROTO_ANY),
            rust_abi_u64!(TPP_COMPAT_PROTO_WAYLAND),
            rust_abi_u64!(TPP_COMPAT_PROTO_X11),
            rust_abi_u64!(TPP_COMPAT_TIER_DEFAULT),
            rust_abi_u64!(TPP_COMPAT_TIER_PROBE),
            rust_abi_u64!(TPP_COMPAT_TIER_BUILTIN),
            rust_abi_u64!(TPP_COMPAT_TIER_SYSTEM),
            rust_abi_u64!(TPP_COMPAT_TIER_USER),
            rust_abi_u64!(TPP_COMPAT_SCALE_CONTINUOUS),
            rust_abi_u64!(TPP_COMPAT_SCALE_QUANTIZED_INT),
            rust_abi_u64!(TPP_COMPAT_STOP_NORMAL),
            rust_abi_u64!(TPP_COMPAT_STOP_NO_HOLD_CANCEL),
            rust_abi_u64!(TPP_COMPAT_STOP_SUPPRESS),
        ];
        let mut c_u64_len = 0usize;
        let c_u64_ptr = unsafe { tpp_rust_compat_abi_u64_consts(&mut c_u64_len) };
        abi_check_common::assert_u64_consts_match(&rust_u64, c_u64_ptr, c_u64_len);

        let rust_f64 = [rust_abi_f64!(TPP_COMPAT_MAX_SCALE)];
        let mut c_f64_len = 0usize;
        let c_f64_ptr = unsafe { tpp_rust_compat_abi_f64_consts(&mut c_f64_len) };
        abi_check_common::assert_f64_consts_match(&rust_f64, c_f64_ptr, c_f64_len);
    }

    #[test]
    fn table_soname_scan_and_adapter_roundtrip() {
        let mut table = CompatTable::new(true).expect("create builtin table");
        let (matched, info) =
            table.resolve(&CompatClient::x11(Some("steam"), Some("steamwebhelper")));
        assert!(matched);
        assert_eq!(info.tier, CompatTier::Builtin);
        assert_eq!(info.profile_name, "chromium-x11");
        assert_eq!(info.policy.scale_mode, CompatScaleMode::QuantizedInt);
        assert_eq!(info.policy.client_int_multiplier, 12);

        let res = table
            .load_text(
                CompatTier::User,
                "[match]\nprotocol = x11\napp_id = steam\nwm_instance = steamwebhelper\nprofile = flat\n",
            )
            .expect("load user text");
        assert_eq!(res.rejected_lines, 0);
        let (matched, info) =
            table.resolve(&CompatClient::x11(Some("steam"), Some("steamwebhelper")));
        assert!(matched);
        assert_eq!(info.tier, CompatTier::User);
        assert_eq!(info.profile_name, "flat");

        let mut scan = CompatSonameScan::new();
        scan.feed_path("/usr/lib/x86_64-linux-gnu/libwebkit2gtk-4.1.so.0");
        let (probe_hit, probe_info) = scan.resolve(Some(&table));
        assert!(probe_hit);
        assert_eq!(probe_info.tier, CompatTier::Probe);
        assert_eq!(probe_info.policy.scale, 0.25);
        assert_eq!(probe_info.policy.stop_mode, CompatStopMode::Suppress);

        let mut adapter = CompatAdapter::new();
        assert!(adapter.set_policy(table.find_profile("chromium-x11").unwrap()));
        assert_eq!(adapter.step_scroll(0.0, 0.4), None);
        let (_, dy) = adapter.step_scroll(0.0, 0.7).expect("emits 1 px");
        assert!((dy - 22.0 / 256.0).abs() < 1e-12);

        let mut batch = EventBatch::default();
        adapter.apply_batch(&mut batch);
        assert!(batch.is_empty());
    }
}
