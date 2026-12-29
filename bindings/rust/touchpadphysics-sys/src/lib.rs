#![allow(non_camel_case_types)]

use core::ffi::c_int;

pub const TPP_MAX_CONTACTS: usize = 10;
pub const TPP_MAX_EVENTS: usize = 16;
pub const TPP_DEFAULT_LOOKBACK_NS: u64 = 8_500_000;
pub const TPP_MAX_LOOKBACK_NS: u64 = 100_000_000;

pub const TPP_MAX_FIRMWARE_DEADBAND_MM: f64 = 2.0;
pub const TPP_MAX_TOUCHDOWN_MM: f64 = 5.0;
pub const TPP_MAX_REVERSAL_CUSHION_MM: f64 = 1.0;

pub const TPP_BTN_LEFT: u32 = 0x110;
pub const TPP_BTN_RIGHT: u32 = 0x111;
pub const TPP_BTN_MIDDLE: u32 = 0x112;

pub const TPP_EVDEV_MAX_SLOTS: usize = 16;
pub const TPP_EVDEV_MAX_BUTTON_EVENTS: usize = 8;

pub const TPP_EV_SYN: u16 = 0x00;
pub const TPP_EV_KEY: u16 = 0x01;
pub const TPP_EV_ABS: u16 = 0x03;

pub const TPP_SYN_REPORT: u16 = 0x00;
pub const TPP_SYN_DROPPED: u16 = 0x03;

pub const TPP_ABS_MT_SLOT: u16 = 0x2f;
pub const TPP_ABS_MT_TOUCH_MAJOR: u16 = 0x30;
pub const TPP_ABS_MT_TOUCH_MINOR: u16 = 0x31;
pub const TPP_ABS_MT_ORIENTATION: u16 = 0x34;
pub const TPP_ABS_MT_POSITION_X: u16 = 0x35;
pub const TPP_ABS_MT_POSITION_Y: u16 = 0x36;
pub const TPP_ABS_MT_TOOL_TYPE: u16 = 0x37;
pub const TPP_ABS_MT_TRACKING_ID: u16 = 0x39;
pub const TPP_ABS_MT_DISTANCE: u16 = 0x3b;

pub const TPP_MT_TOOL_FINGER: i32 = 0;
pub const TPP_MT_TOOL_PEN: i32 = 1;
pub const TPP_MT_TOOL_PALM: i32 = 2;

pub const TPP_CONTACT_NOT_TOUCHING: u32 = 0;
pub const TPP_CONTACT_START_IN_RANGE: u32 = 1;
pub const TPP_CONTACT_HOVER: u32 = 2;
pub const TPP_CONTACT_MAKE_TOUCH: u32 = 3;
pub const TPP_CONTACT_TOUCHING: u32 = 4;
pub const TPP_CONTACT_BREAK_TOUCH: u32 = 5;

pub const TPP_CONTACT_HAS_SIZE: u32 = 1 << 0;
pub const TPP_CONTACT_HAS_ELLIPSE: u32 = 1 << 1;
pub const TPP_CONTACT_HAS_ORIENTATION: u32 = 1 << 2;
pub const TPP_CONTACT_HAS_PRESSURE: u32 = 1 << 3;
pub const TPP_CONTACT_FW_PALM: u32 = 1 << 4;
pub const TPP_CONTACT_TELEMETRY_FLAGS_MASK: u32 =
    TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_ORIENTATION | TPP_CONTACT_HAS_PRESSURE | TPP_CONTACT_FW_PALM;

pub const TPP_TELEMETRY_REASON_TAP_VERIFY: u32 = 1;
pub const TPP_TELEMETRY_REASON_PALM_VERIFY: u32 = 2;

pub const TPP_PHASE_NONE: u32 = 0;
pub const TPP_PHASE_BEGAN: u32 = 1;
pub const TPP_PHASE_CHANGED: u32 = 2;
pub const TPP_PHASE_ENDED: u32 = 3;

pub const TPP_EVENT_POINTER_MOTION: u32 = 1;
pub const TPP_EVENT_BUTTON: u32 = 2;
pub const TPP_EVENT_SCROLL: u32 = 3;
pub const TPP_EVENT_SCROLL_STOP: u32 = 4;
pub const TPP_EVENT_GESTURE_SWIPE_BEGIN: u32 = 5;
pub const TPP_EVENT_GESTURE_SWIPE_UPDATE: u32 = 6;
pub const TPP_EVENT_GESTURE_SWIPE_END: u32 = 7;
pub const TPP_EVENT_GESTURE_PINCH_BEGIN: u32 = 8;
pub const TPP_EVENT_GESTURE_PINCH_UPDATE: u32 = 9;
pub const TPP_EVENT_GESTURE_PINCH_END: u32 = 10;

pub const TPP_SCROLL_STOP_NATURAL: u32 = 0;
pub const TPP_SCROLL_STOP_TOUCH_CAUGHT: u32 = 1;
pub const TPP_SCROLL_STOP_CANCELLED: u32 = 2;

pub const TPP_MOD_NONE: u32 = 0;
pub const TPP_MOD_CTRL: u32 = 1 << 0;
pub const TPP_MOD_ALT: u32 = 1 << 1;
pub const TPP_MOD_SUPER: u32 = 1 << 2;
pub const TPP_MOD_SHIFT: u32 = 1 << 3;

pub const TPP_DRAG_LOCK_NONE: u32 = 0;
pub const TPP_DRAG_LOCK_TIMEOUT: u32 = 1;
pub const TPP_DRAG_LOCK_STICKY: u32 = 2;

pub const TPP_TAP_MAP_LRM: u32 = 0;
pub const TPP_TAP_MAP_LMR: u32 = 1;

pub const TPP_CLICK_METHOD_CLICKFINGER: u32 = 0;
pub const TPP_CLICK_METHOD_BUTTON_AREAS: u32 = 1;
pub const TPP_CLICK_METHOD_NONE: u32 = 2;

pub const TPP_ACCEL_ADAPTIVE: u32 = 0;
pub const TPP_ACCEL_FLAT: u32 = 1;

pub const TPP_SCROLL_TWO_FINGER: u32 = 0;
pub const TPP_SCROLL_EDGE: u32 = 1;
pub const TPP_SCROLL_NONE: u32 = 2;

pub const TPP_MULTIFINGER_DRAG_NONE: u32 = 0;
pub const TPP_MULTIFINGER_DRAG_3_FINGERS: u32 = 1;
pub const TPP_MULTIFINGER_DRAG_4_FINGERS: u32 = 2;

#[repr(C)]
pub struct tpp_engine_t {
    _private: [u8; 0],
}

#[repr(C)]
pub struct tpp_evdev_decoder_t {
    _private: [u8; 0],
}

#[repr(C)]
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct tpp_device_info_t {
    pub width_mm: f64,
    pub height_mm: f64,
    pub lookback_ns: u64,
    pub is_clickpad: bool,
    pub reserved: [u8; 7],
    pub x_counts: u32,
    pub y_counts: u32,
    pub firmware_deadband_mm: f64,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct tpp_config_t {
    pub pointer_scale: f64,
    pub scroll_scale: f64,
    pub dwt_timeout_s: f64,
    pub tap_drag_timeout_s: f64,
    pub tap_drag_lock_timeout_s: f64,
    pub multifinger_drag_timeout_s: f64,
    pub pointer_touchdown_mm: f64,
    pub scroll_touchdown_mm: f64,
    pub reversal_cushion_mm: f64,
    pub tap_drag_lock: u32,
    pub tap_button_map: u32,
    pub click_method: u32,
    pub accel_profile: u32,
    pub scroll_method: u32,
    pub multifinger_drag: u32,
    pub natural_scroll: bool,
    pub tap_to_click: bool,
    pub tap_drag: bool,
    pub momentum_enabled: bool,
    pub disable_while_typing: bool,
    pub left_handed: bool,
    pub middle_button_emulation: bool,
    pub pinch_enabled: bool,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct tpp_contact_t {
    pub id: i32,
    pub state: u32,
    pub flags: u32,
    pub reserved: u32,
    pub x_mm: f64,
    pub y_mm: f64,
    pub size: f64,
    pub major_mm: f64,
    pub minor_mm: f64,
    pub orientation_rad: f64,
    pub pressure: f64,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_telemetry_target_t {
    pub contact_id: i32,
    pub reason: u32,
    pub wanted_flags: u32,
    pub reserved: u32,
    pub x_mm: f64,
    pub y_mm: f64,
    pub touchdown_ns: u64,
    pub deadline_ns: u64,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct tpp_telemetry_demand_t {
    pub count: u32,
    pub reserved: u32,
    pub targets: [tpp_telemetry_target_t; TPP_MAX_CONTACTS],
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_contact_telemetry_t {
    pub contact_id: i32,
    pub flags: u32,
    pub sample_time_ns: u64,
    pub major_mm: f64,
    pub minor_mm: f64,
    pub orientation_rad: f64,
    pub pressure: f64,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_event_pointer_motion_t {
    pub dx: f64,
    pub dy: f64,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_event_button_t {
    pub code: u32,
    pub pressed: bool,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_event_scroll_t {
    pub dx: f64,
    pub dy: f64,
    pub scroll_phase: u32,
    pub momentum_phase: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_event_scroll_stop_t {
    pub reason: u32,
    pub horizontal: bool,
    pub vertical: bool,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_event_gesture_swipe_begin_t {
    pub fingers: i32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_event_gesture_swipe_update_t {
    pub dx_mm: f64,
    pub dy_mm: f64,
    pub fingers: i32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_event_gesture_swipe_end_t {
    pub fingers: i32,
    pub cancelled: bool,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_event_gesture_pinch_begin_t {
    pub fingers: i32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_event_gesture_pinch_update_t {
    pub dx_mm: f64,
    pub dy_mm: f64,
    pub scale: f64,
    pub rotation_deg: f64,
    pub fingers: i32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_event_gesture_pinch_end_t {
    pub fingers: i32,
    pub cancelled: bool,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub union tpp_event_data_t {
    pub pointer_motion: tpp_event_pointer_motion_t,
    pub button: tpp_event_button_t,
    pub scroll: tpp_event_scroll_t,
    pub scroll_stop: tpp_event_scroll_stop_t,
    pub gesture_swipe_begin: tpp_event_gesture_swipe_begin_t,
    pub gesture_swipe_update: tpp_event_gesture_swipe_update_t,
    pub gesture_swipe_end: tpp_event_gesture_swipe_end_t,
    pub gesture_pinch_begin: tpp_event_gesture_pinch_begin_t,
    pub gesture_pinch_update: tpp_event_gesture_pinch_update_t,
    pub gesture_pinch_end: tpp_event_gesture_pinch_end_t,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct tpp_event_t {
    pub type_: u32,
    pub reserved: u32,
    pub data: tpp_event_data_t,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct tpp_event_batch_t {
    pub count: u32,
    pub overflow: bool,
    pub need_vsync_tick: bool,
    pub reserved: u16,
    pub events: [tpp_event_t; TPP_MAX_EVENTS],
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_evdev_caps_t {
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
    pub reserved: [u8; 2],
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_evdev_slot_sync_t {
    pub tracking_id: i32,
    pub raw_x: i32,
    pub raw_y: i32,
    pub touch_major: i32,
    pub touch_minor: i32,
    pub orientation: i32,
    pub distance: i32,
    pub tool_type: i32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_evdev_button_t {
    pub t_ns: u64,
    pub code: u32,
    pub pressed: bool,
    pub reserved: [u8; 3],
}

#[repr(C)]
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct tpp_evdev_frame_t {
    pub ev_time_ns: u64,
    pub n_contacts: i32,
    pub n_buttons: i32,
    pub syn_dropped: bool,
    pub reserved: [u8; 7],
    pub contacts: [tpp_contact_t; TPP_MAX_CONTACTS],
    pub buttons: [tpp_evdev_button_t; TPP_EVDEV_MAX_BUTTON_EVENTS],
}

extern "C" {
    pub fn tpp_device_info_validate(dev: *const tpp_device_info_t) -> bool;
    pub fn tpp_config_default(cfg: *mut tpp_config_t);
    pub fn tpp_config_validate(cfg: *const tpp_config_t) -> bool;

    pub fn tpp_engine_create(
        dev: *const tpp_device_info_t,
        cfg: *const tpp_config_t,
    ) -> *mut tpp_engine_t;
    pub fn tpp_engine_destroy(eng: *mut tpp_engine_t);
    pub fn tpp_engine_set_config(
        eng: *mut tpp_engine_t,
        cfg: *const tpp_config_t,
        out: *mut tpp_event_batch_t,
    ) -> bool;
    pub fn tpp_engine_reset(eng: *mut tpp_engine_t, out: *mut tpp_event_batch_t);

    pub fn tpp_push_contacts(
        eng: *mut tpp_engine_t,
        t_ns: u64,
        hw_t_ns: u64,
        contacts: *const tpp_contact_t,
        n_contacts: i32,
    ) -> bool;

    pub fn tpp_push_button(
        eng: *mut tpp_engine_t,
        t_ns: u64,
        phys_btn_code: u32,
        pressed: bool,
        out: *mut tpp_event_batch_t,
    ) -> bool;

    pub fn tpp_notify_typing_activity(eng: *mut tpp_engine_t, t_ns: u64);

    pub fn tpp_set_modifiers(
        eng: *mut tpp_engine_t,
        modifiers: u32,
        out: *mut tpp_event_batch_t,
    ) -> bool;

    pub fn tpp_notify_focus_changed(
        eng: *mut tpp_engine_t,
        out: *mut tpp_event_batch_t,
    ) -> bool;

    pub fn tpp_tick_vsync(
        eng: *mut tpp_engine_t,
        target_present_ns: u64,
        now_ns: u64,
        out: *mut tpp_event_batch_t,
    ) -> bool;

    pub fn tpp_need_vsync_tick(eng: *const tpp_engine_t) -> bool;

    pub fn tpp_engine_telemetry_demand(
        eng: *const tpp_engine_t,
        out: *mut tpp_telemetry_demand_t,
    );

    pub fn tpp_engine_set_telemetry_latency(
        eng: *mut tpp_engine_t,
        observed_tail_ns: u64,
        margin_ns: u64,
    );

    pub fn tpp_push_contact_telemetry(
        eng: *mut tpp_engine_t,
        items: *const tpp_contact_telemetry_t,
        n_items: i32,
        out: *mut tpp_event_batch_t,
    ) -> bool;

    pub fn tpp_evdev_caps_to_device_info(
        caps: *const tpp_evdev_caps_t,
        dev_out: *mut tpp_device_info_t,
    );
    pub fn tpp_evdev_decoder_create(
        caps: *const tpp_evdev_caps_t,
        dev: *const tpp_device_info_t,
    ) -> *mut tpp_evdev_decoder_t;
    pub fn tpp_evdev_decoder_destroy(dec: *mut tpp_evdev_decoder_t);
    pub fn tpp_evdev_decoder_reset(dec: *mut tpp_evdev_decoder_t);
    pub fn tpp_evdev_decoder_set_current_slot(dec: *mut tpp_evdev_decoder_t, slot: i32);
    pub fn tpp_evdev_decoder_sync_slot(
        dec: *mut tpp_evdev_decoder_t,
        slot: i32,
        state: *const tpp_evdev_slot_sync_t,
    );
    pub fn tpp_evdev_decoder_feed(
        dec: *mut tpp_evdev_decoder_t,
        ev_type: u16,
        code: u16,
        value: i32,
        ev_time_ns: u64,
        frame_out: *mut tpp_evdev_frame_t,
    ) -> bool;

    #[cfg(target_os = "linux")]
    pub fn tpp_rust_evdev_caps_from_fd(
        fd: c_int,
        caps_out: *mut tpp_evdev_caps_t,
        dev_out: *mut tpp_device_info_t,
    ) -> c_int;

    #[cfg(target_os = "linux")]
    pub fn tpp_rust_evdev_sync_from_fd(
        fd: c_int,
        caps: *const tpp_evdev_caps_t,
        dec: *mut tpp_evdev_decoder_t,
    ) -> c_int;

    #[cfg(target_os = "linux")]
    pub fn tpp_rust_evdev_set_monotonic_clock(fd: c_int) -> c_int;
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::mem::{offset_of, size_of};

    #[test]
    fn ffi_layout_matches_c11_abi() {
        assert_eq!(size_of::<tpp_device_info_t>(), 48);
        assert_eq!(offset_of!(tpp_device_info_t, width_mm), 0);
        assert_eq!(offset_of!(tpp_device_info_t, height_mm), 8);
        assert_eq!(offset_of!(tpp_device_info_t, lookback_ns), 16);
        assert_eq!(offset_of!(tpp_device_info_t, is_clickpad), 24);
        assert_eq!(offset_of!(tpp_device_info_t, reserved), 25);
        assert_eq!(offset_of!(tpp_device_info_t, x_counts), 32);
        assert_eq!(offset_of!(tpp_device_info_t, y_counts), 36);
        assert_eq!(offset_of!(tpp_device_info_t, firmware_deadband_mm), 40);

        assert_eq!(size_of::<tpp_config_t>(), 104);
        assert_eq!(offset_of!(tpp_config_t, pointer_scale), 0);
        assert_eq!(offset_of!(tpp_config_t, scroll_scale), 8);
        assert_eq!(offset_of!(tpp_config_t, dwt_timeout_s), 16);
        assert_eq!(offset_of!(tpp_config_t, tap_drag_timeout_s), 24);
        assert_eq!(offset_of!(tpp_config_t, tap_drag_lock_timeout_s), 32);
        assert_eq!(offset_of!(tpp_config_t, multifinger_drag_timeout_s), 40);
        assert_eq!(offset_of!(tpp_config_t, pointer_touchdown_mm), 48);
        assert_eq!(offset_of!(tpp_config_t, scroll_touchdown_mm), 56);
        assert_eq!(offset_of!(tpp_config_t, reversal_cushion_mm), 64);
        assert_eq!(offset_of!(tpp_config_t, tap_drag_lock), 72);
        assert_eq!(offset_of!(tpp_config_t, tap_button_map), 76);
        assert_eq!(offset_of!(tpp_config_t, click_method), 80);
        assert_eq!(offset_of!(tpp_config_t, accel_profile), 84);
        assert_eq!(offset_of!(tpp_config_t, scroll_method), 88);
        assert_eq!(offset_of!(tpp_config_t, multifinger_drag), 92);
        assert_eq!(offset_of!(tpp_config_t, natural_scroll), 96);
        assert_eq!(offset_of!(tpp_config_t, tap_to_click), 97);
        assert_eq!(offset_of!(tpp_config_t, tap_drag), 98);
        assert_eq!(offset_of!(tpp_config_t, momentum_enabled), 99);
        assert_eq!(offset_of!(tpp_config_t, disable_while_typing), 100);
        assert_eq!(offset_of!(tpp_config_t, left_handed), 101);
        assert_eq!(offset_of!(tpp_config_t, middle_button_emulation), 102);
        assert_eq!(offset_of!(tpp_config_t, pinch_enabled), 103);

        assert_eq!(size_of::<tpp_contact_t>(), 72);
        assert_eq!(offset_of!(tpp_contact_t, id), 0);
        assert_eq!(offset_of!(tpp_contact_t, state), 4);
        assert_eq!(offset_of!(tpp_contact_t, flags), 8);
        assert_eq!(offset_of!(tpp_contact_t, reserved), 12);
        assert_eq!(offset_of!(tpp_contact_t, x_mm), 16);
        assert_eq!(offset_of!(tpp_contact_t, y_mm), 24);
        assert_eq!(offset_of!(tpp_contact_t, size), 32);
        assert_eq!(offset_of!(tpp_contact_t, major_mm), 40);
        assert_eq!(offset_of!(tpp_contact_t, minor_mm), 48);
        assert_eq!(offset_of!(tpp_contact_t, orientation_rad), 56);
        assert_eq!(offset_of!(tpp_contact_t, pressure), 64);

        assert_eq!(size_of::<tpp_event_pointer_motion_t>(), 16);
        assert_eq!(offset_of!(tpp_event_pointer_motion_t, dx), 0);
        assert_eq!(offset_of!(tpp_event_pointer_motion_t, dy), 8);

        assert_eq!(offset_of!(tpp_event_button_t, code), 0);
        assert_eq!(offset_of!(tpp_event_button_t, pressed), 4);

        assert_eq!(size_of::<tpp_event_scroll_t>(), 24);
        assert_eq!(offset_of!(tpp_event_scroll_t, dx), 0);
        assert_eq!(offset_of!(tpp_event_scroll_t, dy), 8);
        assert_eq!(offset_of!(tpp_event_scroll_t, scroll_phase), 16);
        assert_eq!(offset_of!(tpp_event_scroll_t, momentum_phase), 20);

        assert_eq!(offset_of!(tpp_event_scroll_stop_t, reason), 0);
        assert_eq!(offset_of!(tpp_event_scroll_stop_t, horizontal), 4);
        assert_eq!(offset_of!(tpp_event_scroll_stop_t, vertical), 5);

        assert_eq!(offset_of!(tpp_event_gesture_swipe_begin_t, fingers), 0);

        assert_eq!(size_of::<tpp_event_gesture_swipe_update_t>(), 24);
        assert_eq!(offset_of!(tpp_event_gesture_swipe_update_t, dx_mm), 0);
        assert_eq!(offset_of!(tpp_event_gesture_swipe_update_t, dy_mm), 8);
        assert_eq!(offset_of!(tpp_event_gesture_swipe_update_t, fingers), 16);
        assert_eq!(offset_of!(tpp_event_gesture_swipe_update_t, reserved), 20);

        assert_eq!(offset_of!(tpp_event_gesture_swipe_end_t, fingers), 0);
        assert_eq!(offset_of!(tpp_event_gesture_swipe_end_t, cancelled), 4);

        assert_eq!(offset_of!(tpp_event_gesture_pinch_begin_t, fingers), 0);

        assert_eq!(size_of::<tpp_event_gesture_pinch_update_t>(), 40);
        assert_eq!(offset_of!(tpp_event_gesture_pinch_update_t, dx_mm), 0);
        assert_eq!(offset_of!(tpp_event_gesture_pinch_update_t, dy_mm), 8);
        assert_eq!(offset_of!(tpp_event_gesture_pinch_update_t, scale), 16);
        assert_eq!(offset_of!(tpp_event_gesture_pinch_update_t, rotation_deg), 24);
        assert_eq!(offset_of!(tpp_event_gesture_pinch_update_t, fingers), 32);
        assert_eq!(offset_of!(tpp_event_gesture_pinch_update_t, reserved), 36);

        assert_eq!(offset_of!(tpp_event_gesture_pinch_end_t, fingers), 0);
        assert_eq!(offset_of!(tpp_event_gesture_pinch_end_t, cancelled), 4);

        assert_eq!(size_of::<tpp_event_data_t>(), 40);
        assert_eq!(size_of::<tpp_event_t>(), 48);
        assert_eq!(offset_of!(tpp_event_t, type_), 0);
        assert_eq!(offset_of!(tpp_event_t, reserved), 4);
        assert_eq!(offset_of!(tpp_event_t, data), 8);

        assert_eq!(size_of::<tpp_event_batch_t>(), 776);
        assert_eq!(offset_of!(tpp_event_batch_t, count), 0);
        assert_eq!(offset_of!(tpp_event_batch_t, overflow), 4);
        assert_eq!(offset_of!(tpp_event_batch_t, need_vsync_tick), 5);
        assert_eq!(offset_of!(tpp_event_batch_t, reserved), 6);
        assert_eq!(offset_of!(tpp_event_batch_t, events), 8);

        assert_eq!(size_of::<tpp_telemetry_target_t>(), 48);
        assert_eq!(offset_of!(tpp_telemetry_target_t, contact_id), 0);
        assert_eq!(offset_of!(tpp_telemetry_target_t, reason), 4);
        assert_eq!(offset_of!(tpp_telemetry_target_t, wanted_flags), 8);
        assert_eq!(offset_of!(tpp_telemetry_target_t, reserved), 12);
        assert_eq!(offset_of!(tpp_telemetry_target_t, x_mm), 16);
        assert_eq!(offset_of!(tpp_telemetry_target_t, y_mm), 24);
        assert_eq!(offset_of!(tpp_telemetry_target_t, touchdown_ns), 32);
        assert_eq!(offset_of!(tpp_telemetry_target_t, deadline_ns), 40);

        assert_eq!(size_of::<tpp_telemetry_demand_t>(), 488);
        assert_eq!(offset_of!(tpp_telemetry_demand_t, count), 0);
        assert_eq!(offset_of!(tpp_telemetry_demand_t, reserved), 4);
        assert_eq!(offset_of!(tpp_telemetry_demand_t, targets), 8);

        assert_eq!(size_of::<tpp_contact_telemetry_t>(), 48);
        assert_eq!(offset_of!(tpp_contact_telemetry_t, contact_id), 0);
        assert_eq!(offset_of!(tpp_contact_telemetry_t, flags), 4);
        assert_eq!(offset_of!(tpp_contact_telemetry_t, sample_time_ns), 8);
        assert_eq!(offset_of!(tpp_contact_telemetry_t, major_mm), 16);
        assert_eq!(offset_of!(tpp_contact_telemetry_t, minor_mm), 24);
        assert_eq!(offset_of!(tpp_contact_telemetry_t, orientation_rad), 32);
        assert_eq!(offset_of!(tpp_contact_telemetry_t, pressure), 40);

        assert_eq!(size_of::<tpp_evdev_caps_t>(), 68);
        assert_eq!(offset_of!(tpp_evdev_caps_t, x_min), 0);
        assert_eq!(offset_of!(tpp_evdev_caps_t, x_max), 4);
        assert_eq!(offset_of!(tpp_evdev_caps_t, x_res), 8);
        assert_eq!(offset_of!(tpp_evdev_caps_t, y_min), 12);
        assert_eq!(offset_of!(tpp_evdev_caps_t, y_max), 16);
        assert_eq!(offset_of!(tpp_evdev_caps_t, y_res), 20);
        assert_eq!(offset_of!(tpp_evdev_caps_t, num_slots), 24);
        assert_eq!(offset_of!(tpp_evdev_caps_t, major_min), 28);
        assert_eq!(offset_of!(tpp_evdev_caps_t, major_max), 32);
        assert_eq!(offset_of!(tpp_evdev_caps_t, major_res), 36);
        assert_eq!(offset_of!(tpp_evdev_caps_t, minor_min), 40);
        assert_eq!(offset_of!(tpp_evdev_caps_t, minor_max), 44);
        assert_eq!(offset_of!(tpp_evdev_caps_t, minor_res), 48);
        assert_eq!(offset_of!(tpp_evdev_caps_t, orientation_min), 52);
        assert_eq!(offset_of!(tpp_evdev_caps_t, orientation_max), 56);
        assert_eq!(offset_of!(tpp_evdev_caps_t, is_clickpad), 60);
        assert_eq!(offset_of!(tpp_evdev_caps_t, has_touch_major), 61);
        assert_eq!(offset_of!(tpp_evdev_caps_t, has_touch_minor), 62);
        assert_eq!(offset_of!(tpp_evdev_caps_t, has_orientation), 63);
        assert_eq!(offset_of!(tpp_evdev_caps_t, has_distance), 64);
        assert_eq!(offset_of!(tpp_evdev_caps_t, has_tool_type), 65);
        assert_eq!(offset_of!(tpp_evdev_caps_t, reserved), 66);

        assert_eq!(size_of::<tpp_evdev_slot_sync_t>(), 32);
        assert_eq!(offset_of!(tpp_evdev_slot_sync_t, tracking_id), 0);
        assert_eq!(offset_of!(tpp_evdev_slot_sync_t, raw_x), 4);
        assert_eq!(offset_of!(tpp_evdev_slot_sync_t, raw_y), 8);
        assert_eq!(offset_of!(tpp_evdev_slot_sync_t, touch_major), 12);
        assert_eq!(offset_of!(tpp_evdev_slot_sync_t, touch_minor), 16);
        assert_eq!(offset_of!(tpp_evdev_slot_sync_t, orientation), 20);
        assert_eq!(offset_of!(tpp_evdev_slot_sync_t, distance), 24);
        assert_eq!(offset_of!(tpp_evdev_slot_sync_t, tool_type), 28);

        assert_eq!(size_of::<tpp_evdev_button_t>(), 16);
        assert_eq!(offset_of!(tpp_evdev_button_t, t_ns), 0);
        assert_eq!(offset_of!(tpp_evdev_button_t, code), 8);
        assert_eq!(offset_of!(tpp_evdev_button_t, pressed), 12);
        assert_eq!(offset_of!(tpp_evdev_button_t, reserved), 13);

        assert_eq!(size_of::<tpp_evdev_frame_t>(), 872);
        assert_eq!(offset_of!(tpp_evdev_frame_t, ev_time_ns), 0);
        assert_eq!(offset_of!(tpp_evdev_frame_t, n_contacts), 8);
        assert_eq!(offset_of!(tpp_evdev_frame_t, n_buttons), 12);
        assert_eq!(offset_of!(tpp_evdev_frame_t, syn_dropped), 16);
        assert_eq!(offset_of!(tpp_evdev_frame_t, reserved), 17);
        assert_eq!(offset_of!(tpp_evdev_frame_t, contacts), 24);
        assert_eq!(offset_of!(tpp_evdev_frame_t, buttons), 744);
    }

    #[test]
    fn config_validate_rejects_invalid_raw_enum_discriminants() {
        let mut cfg = core::mem::MaybeUninit::<tpp_config_t>::uninit();
        let cfg = unsafe {
            tpp_config_default(cfg.as_mut_ptr());
            cfg.assume_init()
        };
        assert!(unsafe { tpp_config_validate(&cfg) });

        let bad_lock = tpp_config_t {
            tap_drag_lock: TPP_DRAG_LOCK_STICKY + 1,
            ..cfg
        };
        assert!(!unsafe { tpp_config_validate(&bad_lock) });

        let bad_map = tpp_config_t {
            tap_button_map: TPP_TAP_MAP_LMR + 1,
            ..cfg
        };
        assert!(!unsafe { tpp_config_validate(&bad_map) });

        let bad_click = tpp_config_t {
            click_method: TPP_CLICK_METHOD_NONE + 1,
            ..cfg
        };
        assert!(!unsafe { tpp_config_validate(&bad_click) });

        let bad_accel = tpp_config_t {
            accel_profile: TPP_ACCEL_FLAT + 1,
            ..cfg
        };
        assert!(!unsafe { tpp_config_validate(&bad_accel) });

        let bad_scroll = tpp_config_t {
            scroll_method: TPP_SCROLL_NONE + 1,
            ..cfg
        };
        assert!(!unsafe { tpp_config_validate(&bad_scroll) });

        let bad_mf_drag = tpp_config_t {
            multifinger_drag: TPP_MULTIFINGER_DRAG_4_FINGERS + 1,
            ..cfg
        };
        assert!(!unsafe { tpp_config_validate(&bad_mf_drag) });
    }
}
