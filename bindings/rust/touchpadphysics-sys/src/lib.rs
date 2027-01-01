#![no_std]
#![allow(non_camel_case_types)]

use core::ffi::{c_char, c_int};
use core::marker::{PhantomData, PhantomPinned};

pub const TPP_MAX_CONTACTS: usize = 10;
pub const TPP_MAX_EVENTS: usize = 16;
pub const TPP_DEFAULT_LOOKBACK_NS: u64 = 8_500_000;
pub const TPP_MAX_LOOKBACK_NS: u64 = 100_000_000;

pub const TPP_MAX_FIRMWARE_DEADBAND_MM: f64 = 2.0;
pub const TPP_MAX_TOUCHDOWN_MM: f64 = 5.0;
pub const TPP_MAX_REVERSAL_CUSHION_MM: f64 = 1.0;
pub const TPP_DEFAULT_FRICTION_SMOOTH_TAU_S: f64 = 0.035;
pub const TPP_MAX_FRICTION_SMOOTH_TAU_S: f64 = 0.100;
pub const TPP_DEFAULT_FINE_SCALE: f64 = 0.25;
pub const TPP_MIN_FINE_SCALE: f64 = 0.1;
pub const TPP_MAX_FINE_SCALE: f64 = 10.0;
pub const TPP_GESTURE_PX_PER_MM: f64 = 10.0;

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

pub const TPP_LOG_RING_CAPACITY: usize = 64;
pub const TPP_LOG_CONTACT_ID_NONE: i32 = -1;

pub const TPP_LOG_OFF: u32 = 0;
pub const TPP_LOG_ERROR: u32 = 1;
pub const TPP_LOG_WARN: u32 = 2;
pub const TPP_LOG_INFO: u32 = 3;
pub const TPP_LOG_DEBUG: u32 = 4;
pub const TPP_LOG_TRACE: u32 = 5;

pub const TPP_LOG_SUBSYS_ENGINE: u32 = 1 << 0;
pub const TPP_LOG_SUBSYS_CONTACTS: u32 = 1 << 1;
pub const TPP_LOG_SUBSYS_SCROLL: u32 = 1 << 2;
pub const TPP_LOG_SUBSYS_TAP: u32 = 1 << 3;
pub const TPP_LOG_SUBSYS_GESTURE: u32 = 1 << 4;
pub const TPP_LOG_SUBSYS_ASSIST: u32 = 1 << 5;
pub const TPP_LOG_SUBSYS_ALL: u32 = TPP_LOG_SUBSYS_ENGINE
    | TPP_LOG_SUBSYS_CONTACTS
    | TPP_LOG_SUBSYS_SCROLL
    | TPP_LOG_SUBSYS_TAP
    | TPP_LOG_SUBSYS_GESTURE
    | TPP_LOG_SUBSYS_ASSIST;
pub const TPP_LOG_SUBSYS_COUNT: usize = 6;

pub const TPP_LOG_CONFIG_REJECTED: u32 = 1;
pub const TPP_LOG_EVENT_BATCH_OVERFLOW: u32 = 2;
pub const TPP_LOG_TELEMETRY_WINDOW_CHANGED: u32 = 3;
pub const TPP_LOG_ENGINE_RESET: u32 = 4;
pub const TPP_LOG_PALM_LOCKED: u32 = 5;
pub const TPP_LOG_THUMB_SUPPRESSED: u32 = 6;
pub const TPP_LOG_PAIR_SPAN_DROPPED: u32 = 7;
pub const TPP_LOG_TELEMETRY_CLEARED: u32 = 8;
pub const TPP_LOG_CONTACT_PROMOTED: u32 = 9;
pub const TPP_LOG_TAP_CANCELLED: u32 = 10;
pub const TPP_LOG_TAP_VERIFY_WAIT: u32 = 11;
pub const TPP_LOG_TAP_COMMITTED: u32 = 12;
pub const TPP_LOG_DWT_SUPPRESSED: u32 = 13;
pub const TPP_LOG_MODE_CHANGED: u32 = 14;
pub const TPP_LOG_SCROLL_MOMENTUM_LAUNCH: u32 = 15;
pub const TPP_LOG_SCROLL_MOMENTUM_CANCEL: u32 = 16;
pub const TPP_LOG_PINCH_CLASSIFIED: u32 = 17;
pub const TPP_LOG_MULTIFINGER_DRAG_STATE: u32 = 18;
pub const TPP_LOG_ASSIST_PROBE_FAIL: u32 = 19;
pub const TPP_LOG_ASSIST_READ_OK: u32 = 20;
pub const TPP_LOG_ASSIST_READ_ERR: u32 = 21;
pub const TPP_LOG_ASSIST_BACKOFF_CHANGED: u32 = 22;
pub const TPP_LOG_ASSIST_REPROBE: u32 = 23;

pub const TPP_LOG_PALM_REASON_EDGE: u32 = 1;
pub const TPP_LOG_PALM_REASON_SIZE: u32 = 2;
pub const TPP_LOG_PALM_REASON_ELLIPSE: u32 = 3;
pub const TPP_LOG_PALM_REASON_PRESSURE: u32 = 4;
pub const TPP_LOG_PALM_REASON_FW_PALM: u32 = 5;
pub const TPP_LOG_PALM_REASON_THUMB_RESTING: u32 = 6;
pub const TPP_LOG_PALM_REASON_THUMB_SOFTBUTTON: u32 = 7;

pub const TPP_LOG_PROMOTE_EDGE_ESCAPED: u32 = 1;
pub const TPP_LOG_PROMOTE_EDGE_PAIRED: u32 = 2;
pub const TPP_LOG_PROMOTE_THUMB_CLEARED: u32 = 3;

pub const TPP_LOG_TAP_COMMIT_IMMEDIATE: u32 = 1;
pub const TPP_LOG_TAP_COMMIT_EARLY_RELEASE: u32 = 2;
pub const TPP_LOG_TAP_COMMIT_VERIFY_TIMEOUT: u32 = 3;
pub const TPP_LOG_TAP_COMMIT_TAPPED_TIMEOUT: u32 = 4;
pub const TPP_LOG_TAP_COMMIT_FLUSHED: u32 = 5;

pub const TPP_LOG_TAP_CANCEL_PALM: u32 = 1;
pub const TPP_LOG_TAP_CANCEL_ASYNC_PALM: u32 = 2;
pub const TPP_LOG_TAP_CANCEL_MOVE: u32 = 3;
pub const TPP_LOG_TAP_CANCEL_DURATION: u32 = 4;
pub const TPP_LOG_TAP_CANCEL_MOMENTUM: u32 = 5;
pub const TPP_LOG_TAP_CANCEL_SCROLL: u32 = 6;
pub const TPP_LOG_TAP_CANCEL_PINCH: u32 = 7;
pub const TPP_LOG_TAP_CANCEL_BUTTON: u32 = 8;
pub const TPP_LOG_TAP_CANCEL_CONFIG: u32 = 9;

pub const TPP_LOG_MODE_IDLE: u32 = 0;
pub const TPP_LOG_MODE_POINTER: u32 = 1;
pub const TPP_LOG_MODE_TWO_FINGER: u32 = 2;
pub const TPP_LOG_MODE_EDGE_SCROLL: u32 = 3;
pub const TPP_LOG_MODE_GESTURE: u32 = 4;
pub const TPP_LOG_MODE_MULTIFINGER_DRAG: u32 = 5;

pub const TPP_LOG_MF_DRAG_IDLE: u32 = 0;
pub const TPP_LOG_MF_DRAG_LOCKED_OUT: u32 = 1;
pub const TPP_LOG_MF_DRAG_ARMED: u32 = 2;
pub const TPP_LOG_MF_DRAG_ACTIVE: u32 = 3;
pub const TPP_LOG_MF_DRAG_LIFT_DEBOUNCE: u32 = 4;
pub const TPP_LOG_MF_DRAG_WAIT_RELEASE: u32 = 5;
pub const TPP_LOG_MF_DRAG_WAIT_RESUME: u32 = 6;

pub const TPP_LOG_ASSIST_PROBE_OPEN: u32 = 1;
pub const TPP_LOG_ASSIST_PROBE_FLOCK: u32 = 2;
pub const TPP_LOG_ASSIST_PROBE_REG_READ: u32 = 3;
pub const TPP_LOG_ASSIST_PROBE_UNSUPPORTED_PART: u32 = 4;
pub const TPP_LOG_ASSIST_PROBE_SRAM_INIT: u32 = 5;
pub const TPP_LOG_ASSIST_PROBE_EVENTFD: u32 = 6;
pub const TPP_LOG_ASSIST_PROBE_THREAD: u32 = 7;
pub const TPP_LOG_ASSIST_PROBE_ALLOC: u32 = 8;

pub const TPP_LOG_ASSIST_ERR_FLOCK_BUSY: u32 = 1;
pub const TPP_LOG_ASSIST_ERR_IOCTL_FAIL: u32 = 2;
pub const TPP_LOG_ASSIST_ERR_UNPACK_FAIL: u32 = 3;
pub const TPP_LOG_ASSIST_ERR_IMPLAUSIBLE_FRAME: u32 = 4;
pub const TPP_LOG_ASSIST_ERR_RESUME_OPEN_FAIL: u32 = 5;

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

pub const TPP_PHYSICS_FLAG_NONE: u32 = 0;
pub const TPP_PHYSICS_FLAG_MOMENTUM_BRAKE: u32 = 1 << 0;
pub const TPP_PHYSICS_FLAG_FINE_POINTER: u32 = 1 << 1;
pub const TPP_PHYSICS_FLAG_FINE_SCROLL: u32 = 1 << 2;
pub const TPP_PHYSICS_FLAGS_MASK: u32 =
    TPP_PHYSICS_FLAG_MOMENTUM_BRAKE | TPP_PHYSICS_FLAG_FINE_POINTER | TPP_PHYSICS_FLAG_FINE_SCROLL;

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
    _data: [u8; 0],
    _marker: PhantomData<(*mut u8, PhantomPinned)>,
}

#[repr(C)]
pub struct tpp_evdev_decoder_t {
    _data: [u8; 0],
    _marker: PhantomData<(*mut u8, PhantomPinned)>,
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
    pub fine_pointer_scale: f64,
    pub fine_scroll_scale: f64,
    pub dwt_timeout_s: f64,
    pub tap_drag_timeout_s: f64,
    pub tap_drag_lock_timeout_s: f64,
    pub multifinger_drag_timeout_s: f64,
    pub pointer_touchdown_mm: f64,
    pub scroll_touchdown_mm: f64,
    pub reversal_cushion_mm: f64,
    pub scroll_friction_smooth_tau_s: f64,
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
    pub suppress_client_fling: bool,
    pub reserved: u8,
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

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_log_engine_overflow_t {
    pub dropped_event_type: u32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_log_telemetry_window_t {
    pub observed_tail_ns: u64,
    pub margin_ns: u64,
    pub verify_window_ns: u64,
    pub ceiling_ns: u64,
    pub failed_open: bool,
    pub reserved: [u8; 7],
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_log_palm_t {
    pub x_mm: f64,
    pub y_mm: f64,
    pub major_mm: f64,
    pub pressure: f64,
    pub flags: u32,
    pub reason: u16,
    pub from_async_telemetry: bool,
    pub reserved: u8,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_log_pair_span_t {
    pub span_mm: f64,
    pub max_span_mm: f64,
    pub dropped_contact_id: i32,
    pub kept_contact_id: i32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_log_telemetry_cleared_t {
    pub age_ns: u64,
    pub major_mm: f32,
    pub minor_mm: f32,
    pub pressure: f32,
    pub x_mm: f32,
    pub y_mm: f32,
    pub flags: u32,
    pub has_tap_anchor: bool,
    pub reserved: [u8; 7],
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_log_contact_promoted_t {
    pub x_mm: f64,
    pub y_mm: f64,
    pub reason: u32,
    pub flags: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_log_tap_cancel_t {
    pub travel_mm: f64,
    pub duration_s: f64,
    pub reason: u32,
    pub fingers: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_log_tap_verify_t {
    pub deadline_ns: u64,
    pub button_code: u32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_log_tap_commit_t {
    pub x_mm: f32,
    pub y_mm: f32,
    pub major_mm: f32,
    pub pressure: f32,
    pub travel_mm: f32,
    pub duration_s: f32,
    pub dt_since_key_s: f32,
    pub flags: u32,
    pub button_code: u32,
    pub commit_path: u8,
    pub fingers: u8,
    pub verified: bool,
    pub has_last_key: bool,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_log_dwt_t {
    pub dt_since_key_s: f64,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_log_state_change_t {
    pub from_state: u32,
    pub to_state: u32,
    pub fingers: i32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_log_momentum_t {
    pub vx_pt_s: f64,
    pub vy_pt_s: f64,
    pub speed_pt_s: f64,
    pub reason: u32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct tpp_log_pinch_t {
    pub span_delta_mm: f64,
    pub angle_deg: f64,
    pub centroid_mm: f64,
    pub rel_mm: f64,
    pub is_pinch: bool,
    pub reserved: [u8; 7],
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_log_assist_probe_t {
    pub step: u32,
    pub os_errno: i32,
    pub part_id: u32,
    pub rows: u32,
    pub cols: u32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_log_assist_read_t {
    pub duration_ns: u64,
    pub reason: u32,
    pub os_errno: i32,
    pub rows_read: u32,
    pub n_blobs: u32,
    pub n_matched: u32,
    pub consecutive_errors: u32,
    pub n_targets: u32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_log_assist_backoff_t {
    pub backoff_ns: u64,
    pub consecutive_errors: u32,
    pub in_backoff: bool,
    pub reserved: [u8; 3],
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_log_assist_reprobe_t {
    pub elapsed_ns: u64,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub union tpp_log_data_t {
    pub overflow: tpp_log_engine_overflow_t,
    pub telemetry_window: tpp_log_telemetry_window_t,
    pub palm: tpp_log_palm_t,
    pub pair_span: tpp_log_pair_span_t,
    pub telemetry_cleared: tpp_log_telemetry_cleared_t,
    pub contact_promoted: tpp_log_contact_promoted_t,
    pub tap_cancel: tpp_log_tap_cancel_t,
    pub tap_verify: tpp_log_tap_verify_t,
    pub tap_commit: tpp_log_tap_commit_t,
    pub dwt: tpp_log_dwt_t,
    pub state_change: tpp_log_state_change_t,
    pub momentum: tpp_log_momentum_t,
    pub pinch: tpp_log_pinch_t,
    pub assist_probe: tpp_log_assist_probe_t,
    pub assist_read: tpp_log_assist_read_t,
    pub assist_backoff: tpp_log_assist_backoff_t,
    pub assist_reprobe: tpp_log_assist_reprobe_t,
    pub raw: [u8; 40],
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct tpp_log_record_t {
    pub t_ns: u64,
    pub level: u32,
    pub subsystem: u32,
    pub kind: u32,
    pub contact_id: i32,
    pub data: tpp_log_data_t,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_config_override_result_t {
    pub applied: u32,
    pub rejected: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct tpp_log_filter_t {
    pub levels: [u8; TPP_LOG_SUBSYS_COUNT],
    pub reserved: [u8; 2],
}

extern "C" {
    pub fn tpp_device_info_validate(dev: *const tpp_device_info_t) -> bool;
    pub fn tpp_config_default(cfg: *mut tpp_config_t);
    pub fn tpp_config_validate(cfg: *const tpp_config_t) -> bool;
    pub fn tpp_config_apply_overrides(
        cfg: *mut tpp_config_t,
        spec: *const c_char,
    ) -> tpp_config_override_result_t;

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

    pub fn tpp_set_physics_flags(
        eng: *mut tpp_engine_t,
        flags: u32,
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

    pub fn tpp_engine_set_log_filter(
        eng: *mut tpp_engine_t,
        level: u32,
        subsystem_mask: u32,
    );

    pub fn tpp_engine_drain_logs(
        eng: *mut tpp_engine_t,
        out_records: *mut tpp_log_record_t,
        max_records: u32,
        dropped_out: *mut u32,
    ) -> u32;

    pub fn tpp_log_level_name(level: u32) -> *const c_char;
    pub fn tpp_log_subsystem_name(subsystem: u32) -> *const c_char;
    pub fn tpp_log_kind_name(kind: u32) -> *const c_char;

    pub fn tpp_log_filter_default(out: *mut tpp_log_filter_t);
    pub fn tpp_log_filter_uniform(level: u32, out: *mut tpp_log_filter_t);
    pub fn tpp_log_filter_parse(spec: *const c_char, out: *mut tpp_log_filter_t);
    pub fn tpp_log_filter_level_for(filter: *const tpp_log_filter_t, subsystem: u32) -> u32;
    pub fn tpp_log_filter_effective(
        filter: *const tpp_log_filter_t,
        min_level: u32,
        out_level: *mut u32,
        out_subsys_mask: *mut u32,
    );
    pub fn tpp_log_filter_allows(
        filter: *const tpp_log_filter_t,
        level: u32,
        subsystem: u32,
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

    include!("../../abi_check_common.rs");

    extern "C" {
        fn tpp_rust_sys_abi_fields(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_field_t;
        fn tpp_rust_sys_abi_u64_consts(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_u64_const_t;
        fn tpp_rust_sys_abi_i64_consts(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_i64_const_t;
        fn tpp_rust_sys_abi_f64_consts(
            count_out: *mut usize,
        ) -> *const abi_check_common::tpp_abi_f64_const_t;
    }

    #[test]
    fn ffi_layout_and_constants_match_c11_headers() {
        let rust_fields = [
            rust_abi_field!(tpp_device_info_t, width_mm),
            rust_abi_field!(tpp_device_info_t, height_mm),
            rust_abi_field!(tpp_device_info_t, lookback_ns),
            rust_abi_field!(tpp_device_info_t, is_clickpad),
            rust_abi_field!(tpp_device_info_t, reserved),
            rust_abi_field!(tpp_device_info_t, x_counts),
            rust_abi_field!(tpp_device_info_t, y_counts),
            rust_abi_field!(tpp_device_info_t, firmware_deadband_mm),
            rust_abi_field!(tpp_config_t, pointer_scale),
            rust_abi_field!(tpp_config_t, scroll_scale),
            rust_abi_field!(tpp_config_t, fine_pointer_scale),
            rust_abi_field!(tpp_config_t, fine_scroll_scale),
            rust_abi_field!(tpp_config_t, dwt_timeout_s),
            rust_abi_field!(tpp_config_t, tap_drag_timeout_s),
            rust_abi_field!(tpp_config_t, tap_drag_lock_timeout_s),
            rust_abi_field!(tpp_config_t, multifinger_drag_timeout_s),
            rust_abi_field!(tpp_config_t, pointer_touchdown_mm),
            rust_abi_field!(tpp_config_t, scroll_touchdown_mm),
            rust_abi_field!(tpp_config_t, reversal_cushion_mm),
            rust_abi_field!(tpp_config_t, scroll_friction_smooth_tau_s),
            rust_abi_field!(tpp_config_t, tap_drag_lock),
            rust_abi_field!(tpp_config_t, tap_button_map),
            rust_abi_field!(tpp_config_t, click_method),
            rust_abi_field!(tpp_config_t, accel_profile),
            rust_abi_field!(tpp_config_t, scroll_method),
            rust_abi_field!(tpp_config_t, multifinger_drag),
            rust_abi_field!(tpp_config_t, natural_scroll),
            rust_abi_field!(tpp_config_t, tap_to_click),
            rust_abi_field!(tpp_config_t, tap_drag),
            rust_abi_field!(tpp_config_t, momentum_enabled),
            rust_abi_field!(tpp_config_t, disable_while_typing),
            rust_abi_field!(tpp_config_t, left_handed),
            rust_abi_field!(tpp_config_t, middle_button_emulation),
            rust_abi_field!(tpp_config_t, pinch_enabled),
            rust_abi_field!(tpp_contact_t, id),
            rust_abi_field!(tpp_contact_t, state),
            rust_abi_field!(tpp_contact_t, flags),
            rust_abi_field!(tpp_contact_t, reserved),
            rust_abi_field!(tpp_contact_t, x_mm),
            rust_abi_field!(tpp_contact_t, y_mm),
            rust_abi_field!(tpp_contact_t, size),
            rust_abi_field!(tpp_contact_t, major_mm),
            rust_abi_field!(tpp_contact_t, minor_mm),
            rust_abi_field!(tpp_contact_t, orientation_rad),
            rust_abi_field!(tpp_contact_t, pressure),
            rust_abi_field!(tpp_telemetry_target_t, contact_id),
            rust_abi_field!(tpp_telemetry_target_t, reason),
            rust_abi_field!(tpp_telemetry_target_t, wanted_flags),
            rust_abi_field!(tpp_telemetry_target_t, reserved),
            rust_abi_field!(tpp_telemetry_target_t, x_mm),
            rust_abi_field!(tpp_telemetry_target_t, y_mm),
            rust_abi_field!(tpp_telemetry_target_t, touchdown_ns),
            rust_abi_field!(tpp_telemetry_target_t, deadline_ns),
            rust_abi_field!(tpp_telemetry_demand_t, count),
            rust_abi_field!(tpp_telemetry_demand_t, reserved),
            rust_abi_field!(tpp_telemetry_demand_t, targets),
            rust_abi_field!(tpp_contact_telemetry_t, contact_id),
            rust_abi_field!(tpp_contact_telemetry_t, flags),
            rust_abi_field!(tpp_contact_telemetry_t, sample_time_ns),
            rust_abi_field!(tpp_contact_telemetry_t, major_mm),
            rust_abi_field!(tpp_contact_telemetry_t, minor_mm),
            rust_abi_field!(tpp_contact_telemetry_t, orientation_rad),
            rust_abi_field!(tpp_contact_telemetry_t, pressure),
            rust_abi_field!(tpp_event_pointer_motion_t, dx),
            rust_abi_field!(tpp_event_pointer_motion_t, dy),
            rust_abi_field!(tpp_event_button_t, code),
            rust_abi_field!(tpp_event_button_t, pressed),
            rust_abi_field!(tpp_event_scroll_t, dx),
            rust_abi_field!(tpp_event_scroll_t, dy),
            rust_abi_field!(tpp_event_scroll_t, scroll_phase),
            rust_abi_field!(tpp_event_scroll_t, momentum_phase),
            rust_abi_field!(tpp_event_scroll_stop_t, reason),
            rust_abi_field!(tpp_event_scroll_stop_t, horizontal),
            rust_abi_field!(tpp_event_scroll_stop_t, vertical),
            rust_abi_field!(tpp_event_scroll_stop_t, suppress_client_fling),
            rust_abi_field!(tpp_event_scroll_stop_t, reserved),
            rust_abi_field!(tpp_event_gesture_swipe_begin_t, fingers),
            rust_abi_field!(tpp_event_gesture_swipe_update_t, dx_mm),
            rust_abi_field!(tpp_event_gesture_swipe_update_t, dy_mm),
            rust_abi_field!(tpp_event_gesture_swipe_update_t, fingers),
            rust_abi_field!(tpp_event_gesture_swipe_update_t, reserved),
            rust_abi_field!(tpp_event_gesture_swipe_end_t, fingers),
            rust_abi_field!(tpp_event_gesture_swipe_end_t, cancelled),
            rust_abi_field!(tpp_event_gesture_pinch_begin_t, fingers),
            rust_abi_field!(tpp_event_gesture_pinch_update_t, dx_mm),
            rust_abi_field!(tpp_event_gesture_pinch_update_t, dy_mm),
            rust_abi_field!(tpp_event_gesture_pinch_update_t, scale),
            rust_abi_field!(tpp_event_gesture_pinch_update_t, rotation_deg),
            rust_abi_field!(tpp_event_gesture_pinch_update_t, fingers),
            rust_abi_field!(tpp_event_gesture_pinch_update_t, reserved),
            rust_abi_field!(tpp_event_gesture_pinch_end_t, fingers),
            rust_abi_field!(tpp_event_gesture_pinch_end_t, cancelled),
            rust_abi_type!(tpp_event_data_t),
            rust_abi_field!(tpp_event_t, type_, "type"),
            rust_abi_field!(tpp_event_t, reserved),
            rust_abi_field!(tpp_event_t, data),
            rust_abi_field!(tpp_event_batch_t, count),
            rust_abi_field!(tpp_event_batch_t, overflow),
            rust_abi_field!(tpp_event_batch_t, need_vsync_tick),
            rust_abi_field!(tpp_event_batch_t, reserved),
            rust_abi_field!(tpp_event_batch_t, events),
            rust_abi_field!(tpp_evdev_caps_t, x_min),
            rust_abi_field!(tpp_evdev_caps_t, x_max),
            rust_abi_field!(tpp_evdev_caps_t, x_res),
            rust_abi_field!(tpp_evdev_caps_t, y_min),
            rust_abi_field!(tpp_evdev_caps_t, y_max),
            rust_abi_field!(tpp_evdev_caps_t, y_res),
            rust_abi_field!(tpp_evdev_caps_t, num_slots),
            rust_abi_field!(tpp_evdev_caps_t, major_min),
            rust_abi_field!(tpp_evdev_caps_t, major_max),
            rust_abi_field!(tpp_evdev_caps_t, major_res),
            rust_abi_field!(tpp_evdev_caps_t, minor_min),
            rust_abi_field!(tpp_evdev_caps_t, minor_max),
            rust_abi_field!(tpp_evdev_caps_t, minor_res),
            rust_abi_field!(tpp_evdev_caps_t, orientation_min),
            rust_abi_field!(tpp_evdev_caps_t, orientation_max),
            rust_abi_field!(tpp_evdev_caps_t, is_clickpad),
            rust_abi_field!(tpp_evdev_caps_t, has_touch_major),
            rust_abi_field!(tpp_evdev_caps_t, has_touch_minor),
            rust_abi_field!(tpp_evdev_caps_t, has_orientation),
            rust_abi_field!(tpp_evdev_caps_t, has_distance),
            rust_abi_field!(tpp_evdev_caps_t, has_tool_type),
            rust_abi_field!(tpp_evdev_caps_t, reserved),
            rust_abi_field!(tpp_evdev_slot_sync_t, tracking_id),
            rust_abi_field!(tpp_evdev_slot_sync_t, raw_x),
            rust_abi_field!(tpp_evdev_slot_sync_t, raw_y),
            rust_abi_field!(tpp_evdev_slot_sync_t, touch_major),
            rust_abi_field!(tpp_evdev_slot_sync_t, touch_minor),
            rust_abi_field!(tpp_evdev_slot_sync_t, orientation),
            rust_abi_field!(tpp_evdev_slot_sync_t, distance),
            rust_abi_field!(tpp_evdev_slot_sync_t, tool_type),
            rust_abi_field!(tpp_evdev_button_t, t_ns),
            rust_abi_field!(tpp_evdev_button_t, code),
            rust_abi_field!(tpp_evdev_button_t, pressed),
            rust_abi_field!(tpp_evdev_button_t, reserved),
            rust_abi_field!(tpp_evdev_frame_t, ev_time_ns),
            rust_abi_field!(tpp_evdev_frame_t, n_contacts),
            rust_abi_field!(tpp_evdev_frame_t, n_buttons),
            rust_abi_field!(tpp_evdev_frame_t, syn_dropped),
            rust_abi_field!(tpp_evdev_frame_t, reserved),
            rust_abi_field!(tpp_evdev_frame_t, contacts),
            rust_abi_field!(tpp_evdev_frame_t, buttons),
            rust_abi_field!(tpp_log_engine_overflow_t, dropped_event_type),
            rust_abi_field!(tpp_log_engine_overflow_t, reserved),
            rust_abi_field!(tpp_log_telemetry_window_t, observed_tail_ns),
            rust_abi_field!(tpp_log_telemetry_window_t, margin_ns),
            rust_abi_field!(tpp_log_telemetry_window_t, verify_window_ns),
            rust_abi_field!(tpp_log_telemetry_window_t, ceiling_ns),
            rust_abi_field!(tpp_log_telemetry_window_t, failed_open),
            rust_abi_field!(tpp_log_telemetry_window_t, reserved),
            rust_abi_field!(tpp_log_palm_t, x_mm),
            rust_abi_field!(tpp_log_palm_t, y_mm),
            rust_abi_field!(tpp_log_palm_t, major_mm),
            rust_abi_field!(tpp_log_palm_t, pressure),
            rust_abi_field!(tpp_log_palm_t, flags),
            rust_abi_field!(tpp_log_palm_t, reason),
            rust_abi_field!(tpp_log_palm_t, from_async_telemetry),
            rust_abi_field!(tpp_log_palm_t, reserved),
            rust_abi_field!(tpp_log_pair_span_t, span_mm),
            rust_abi_field!(tpp_log_pair_span_t, max_span_mm),
            rust_abi_field!(tpp_log_pair_span_t, dropped_contact_id),
            rust_abi_field!(tpp_log_pair_span_t, kept_contact_id),
            rust_abi_field!(tpp_log_telemetry_cleared_t, age_ns),
            rust_abi_field!(tpp_log_telemetry_cleared_t, major_mm),
            rust_abi_field!(tpp_log_telemetry_cleared_t, minor_mm),
            rust_abi_field!(tpp_log_telemetry_cleared_t, pressure),
            rust_abi_field!(tpp_log_telemetry_cleared_t, x_mm),
            rust_abi_field!(tpp_log_telemetry_cleared_t, y_mm),
            rust_abi_field!(tpp_log_telemetry_cleared_t, flags),
            rust_abi_field!(tpp_log_telemetry_cleared_t, has_tap_anchor),
            rust_abi_field!(tpp_log_telemetry_cleared_t, reserved),
            rust_abi_field!(tpp_log_contact_promoted_t, x_mm),
            rust_abi_field!(tpp_log_contact_promoted_t, y_mm),
            rust_abi_field!(tpp_log_contact_promoted_t, reason),
            rust_abi_field!(tpp_log_contact_promoted_t, flags),
            rust_abi_field!(tpp_log_tap_cancel_t, travel_mm),
            rust_abi_field!(tpp_log_tap_cancel_t, duration_s),
            rust_abi_field!(tpp_log_tap_cancel_t, reason),
            rust_abi_field!(tpp_log_tap_cancel_t, fingers),
            rust_abi_field!(tpp_log_tap_verify_t, deadline_ns),
            rust_abi_field!(tpp_log_tap_verify_t, button_code),
            rust_abi_field!(tpp_log_tap_verify_t, reserved),
            rust_abi_field!(tpp_log_tap_commit_t, x_mm),
            rust_abi_field!(tpp_log_tap_commit_t, y_mm),
            rust_abi_field!(tpp_log_tap_commit_t, major_mm),
            rust_abi_field!(tpp_log_tap_commit_t, pressure),
            rust_abi_field!(tpp_log_tap_commit_t, travel_mm),
            rust_abi_field!(tpp_log_tap_commit_t, duration_s),
            rust_abi_field!(tpp_log_tap_commit_t, dt_since_key_s),
            rust_abi_field!(tpp_log_tap_commit_t, flags),
            rust_abi_field!(tpp_log_tap_commit_t, button_code),
            rust_abi_field!(tpp_log_tap_commit_t, commit_path),
            rust_abi_field!(tpp_log_tap_commit_t, fingers),
            rust_abi_field!(tpp_log_tap_commit_t, verified),
            rust_abi_field!(tpp_log_tap_commit_t, has_last_key),
            rust_abi_field!(tpp_log_dwt_t, dt_since_key_s),
            rust_abi_field!(tpp_log_state_change_t, from_state),
            rust_abi_field!(tpp_log_state_change_t, to_state),
            rust_abi_field!(tpp_log_state_change_t, fingers),
            rust_abi_field!(tpp_log_state_change_t, reserved),
            rust_abi_field!(tpp_log_momentum_t, vx_pt_s),
            rust_abi_field!(tpp_log_momentum_t, vy_pt_s),
            rust_abi_field!(tpp_log_momentum_t, speed_pt_s),
            rust_abi_field!(tpp_log_momentum_t, reason),
            rust_abi_field!(tpp_log_momentum_t, reserved),
            rust_abi_field!(tpp_log_pinch_t, span_delta_mm),
            rust_abi_field!(tpp_log_pinch_t, angle_deg),
            rust_abi_field!(tpp_log_pinch_t, centroid_mm),
            rust_abi_field!(tpp_log_pinch_t, rel_mm),
            rust_abi_field!(tpp_log_pinch_t, is_pinch),
            rust_abi_field!(tpp_log_pinch_t, reserved),
            rust_abi_field!(tpp_log_assist_probe_t, step),
            rust_abi_field!(tpp_log_assist_probe_t, os_errno),
            rust_abi_field!(tpp_log_assist_probe_t, part_id),
            rust_abi_field!(tpp_log_assist_probe_t, rows),
            rust_abi_field!(tpp_log_assist_probe_t, cols),
            rust_abi_field!(tpp_log_assist_probe_t, reserved),
            rust_abi_field!(tpp_log_assist_read_t, duration_ns),
            rust_abi_field!(tpp_log_assist_read_t, reason),
            rust_abi_field!(tpp_log_assist_read_t, os_errno),
            rust_abi_field!(tpp_log_assist_read_t, rows_read),
            rust_abi_field!(tpp_log_assist_read_t, n_blobs),
            rust_abi_field!(tpp_log_assist_read_t, n_matched),
            rust_abi_field!(tpp_log_assist_read_t, consecutive_errors),
            rust_abi_field!(tpp_log_assist_read_t, n_targets),
            rust_abi_field!(tpp_log_assist_read_t, reserved),
            rust_abi_field!(tpp_log_assist_backoff_t, backoff_ns),
            rust_abi_field!(tpp_log_assist_backoff_t, consecutive_errors),
            rust_abi_field!(tpp_log_assist_backoff_t, in_backoff),
            rust_abi_field!(tpp_log_assist_backoff_t, reserved),
            rust_abi_field!(tpp_log_assist_reprobe_t, elapsed_ns),
            rust_abi_type!(tpp_log_data_t),
            rust_abi_field!(tpp_log_record_t, t_ns),
            rust_abi_field!(tpp_log_record_t, level),
            rust_abi_field!(tpp_log_record_t, subsystem),
            rust_abi_field!(tpp_log_record_t, kind),
            rust_abi_field!(tpp_log_record_t, contact_id),
            rust_abi_field!(tpp_log_record_t, data),
            rust_abi_field!(tpp_config_override_result_t, applied),
            rust_abi_field!(tpp_config_override_result_t, rejected),
            rust_abi_field!(tpp_log_filter_t, levels),
            rust_abi_field!(tpp_log_filter_t, reserved),
        ];

        let mut c_len = 0usize;
        let c_ptr = unsafe { tpp_rust_sys_abi_fields(&mut c_len) };
        abi_check_common::assert_fields_match(&rust_fields, c_ptr, c_len);

        let rust_u64s = [
            rust_abi_u64!(TPP_MAX_CONTACTS),
            rust_abi_u64!(TPP_MAX_EVENTS),
            rust_abi_u64!(TPP_DEFAULT_LOOKBACK_NS),
            rust_abi_u64!(TPP_MAX_LOOKBACK_NS),
            rust_abi_u64!(TPP_BTN_LEFT),
            rust_abi_u64!(TPP_BTN_RIGHT),
            rust_abi_u64!(TPP_BTN_MIDDLE),
            rust_abi_u64!(TPP_EVDEV_MAX_SLOTS),
            rust_abi_u64!(TPP_EVDEV_MAX_BUTTON_EVENTS),
            rust_abi_u64!(TPP_EV_SYN),
            rust_abi_u64!(TPP_EV_KEY),
            rust_abi_u64!(TPP_EV_ABS),
            rust_abi_u64!(TPP_SYN_REPORT),
            rust_abi_u64!(TPP_SYN_DROPPED),
            rust_abi_u64!(TPP_ABS_MT_SLOT),
            rust_abi_u64!(TPP_ABS_MT_TOUCH_MAJOR),
            rust_abi_u64!(TPP_ABS_MT_TOUCH_MINOR),
            rust_abi_u64!(TPP_ABS_MT_ORIENTATION),
            rust_abi_u64!(TPP_ABS_MT_POSITION_X),
            rust_abi_u64!(TPP_ABS_MT_POSITION_Y),
            rust_abi_u64!(TPP_ABS_MT_TOOL_TYPE),
            rust_abi_u64!(TPP_ABS_MT_TRACKING_ID),
            rust_abi_u64!(TPP_ABS_MT_DISTANCE),
            rust_abi_u64!(TPP_CONTACT_NOT_TOUCHING),
            rust_abi_u64!(TPP_CONTACT_START_IN_RANGE),
            rust_abi_u64!(TPP_CONTACT_HOVER),
            rust_abi_u64!(TPP_CONTACT_MAKE_TOUCH),
            rust_abi_u64!(TPP_CONTACT_TOUCHING),
            rust_abi_u64!(TPP_CONTACT_BREAK_TOUCH),
            rust_abi_u64!(TPP_CONTACT_HAS_SIZE),
            rust_abi_u64!(TPP_CONTACT_HAS_ELLIPSE),
            rust_abi_u64!(TPP_CONTACT_HAS_ORIENTATION),
            rust_abi_u64!(TPP_CONTACT_HAS_PRESSURE),
            rust_abi_u64!(TPP_CONTACT_FW_PALM),
            rust_abi_u64!(TPP_CONTACT_TELEMETRY_FLAGS_MASK),
            rust_abi_u64!(TPP_TELEMETRY_REASON_TAP_VERIFY),
            rust_abi_u64!(TPP_TELEMETRY_REASON_PALM_VERIFY),
            rust_abi_u64!(TPP_PHASE_NONE),
            rust_abi_u64!(TPP_PHASE_BEGAN),
            rust_abi_u64!(TPP_PHASE_CHANGED),
            rust_abi_u64!(TPP_PHASE_ENDED),
            rust_abi_u64!(TPP_EVENT_POINTER_MOTION),
            rust_abi_u64!(TPP_EVENT_BUTTON),
            rust_abi_u64!(TPP_EVENT_SCROLL),
            rust_abi_u64!(TPP_EVENT_SCROLL_STOP),
            rust_abi_u64!(TPP_EVENT_GESTURE_SWIPE_BEGIN),
            rust_abi_u64!(TPP_EVENT_GESTURE_SWIPE_UPDATE),
            rust_abi_u64!(TPP_EVENT_GESTURE_SWIPE_END),
            rust_abi_u64!(TPP_EVENT_GESTURE_PINCH_BEGIN),
            rust_abi_u64!(TPP_EVENT_GESTURE_PINCH_UPDATE),
            rust_abi_u64!(TPP_EVENT_GESTURE_PINCH_END),
            rust_abi_u64!(TPP_SCROLL_STOP_NATURAL),
            rust_abi_u64!(TPP_SCROLL_STOP_TOUCH_CAUGHT),
            rust_abi_u64!(TPP_SCROLL_STOP_CANCELLED),
            rust_abi_u64!(TPP_PHYSICS_FLAG_NONE),
            rust_abi_u64!(TPP_PHYSICS_FLAG_MOMENTUM_BRAKE),
            rust_abi_u64!(TPP_PHYSICS_FLAG_FINE_POINTER),
            rust_abi_u64!(TPP_PHYSICS_FLAG_FINE_SCROLL),
            rust_abi_u64!(TPP_PHYSICS_FLAGS_MASK),
            rust_abi_u64!(TPP_DRAG_LOCK_NONE),
            rust_abi_u64!(TPP_DRAG_LOCK_TIMEOUT),
            rust_abi_u64!(TPP_DRAG_LOCK_STICKY),
            rust_abi_u64!(TPP_TAP_MAP_LRM),
            rust_abi_u64!(TPP_TAP_MAP_LMR),
            rust_abi_u64!(TPP_CLICK_METHOD_CLICKFINGER),
            rust_abi_u64!(TPP_CLICK_METHOD_BUTTON_AREAS),
            rust_abi_u64!(TPP_CLICK_METHOD_NONE),
            rust_abi_u64!(TPP_ACCEL_ADAPTIVE),
            rust_abi_u64!(TPP_ACCEL_FLAT),
            rust_abi_u64!(TPP_SCROLL_TWO_FINGER),
            rust_abi_u64!(TPP_SCROLL_EDGE),
            rust_abi_u64!(TPP_SCROLL_NONE),
            rust_abi_u64!(TPP_MULTIFINGER_DRAG_NONE),
            rust_abi_u64!(TPP_MULTIFINGER_DRAG_3_FINGERS),
            rust_abi_u64!(TPP_MULTIFINGER_DRAG_4_FINGERS),
            rust_abi_u64!(TPP_LOG_RING_CAPACITY),
            rust_abi_u64!(TPP_LOG_OFF),
            rust_abi_u64!(TPP_LOG_ERROR),
            rust_abi_u64!(TPP_LOG_WARN),
            rust_abi_u64!(TPP_LOG_INFO),
            rust_abi_u64!(TPP_LOG_DEBUG),
            rust_abi_u64!(TPP_LOG_TRACE),
            rust_abi_u64!(TPP_LOG_SUBSYS_ENGINE),
            rust_abi_u64!(TPP_LOG_SUBSYS_CONTACTS),
            rust_abi_u64!(TPP_LOG_SUBSYS_SCROLL),
            rust_abi_u64!(TPP_LOG_SUBSYS_TAP),
            rust_abi_u64!(TPP_LOG_SUBSYS_GESTURE),
            rust_abi_u64!(TPP_LOG_SUBSYS_ASSIST),
            rust_abi_u64!(TPP_LOG_SUBSYS_COUNT),
            rust_abi_u64!(TPP_LOG_SUBSYS_ALL),
            rust_abi_u64!(TPP_LOG_CONFIG_REJECTED),
            rust_abi_u64!(TPP_LOG_EVENT_BATCH_OVERFLOW),
            rust_abi_u64!(TPP_LOG_TELEMETRY_WINDOW_CHANGED),
            rust_abi_u64!(TPP_LOG_ENGINE_RESET),
            rust_abi_u64!(TPP_LOG_PALM_LOCKED),
            rust_abi_u64!(TPP_LOG_THUMB_SUPPRESSED),
            rust_abi_u64!(TPP_LOG_PAIR_SPAN_DROPPED),
            rust_abi_u64!(TPP_LOG_TELEMETRY_CLEARED),
            rust_abi_u64!(TPP_LOG_CONTACT_PROMOTED),
            rust_abi_u64!(TPP_LOG_TAP_CANCELLED),
            rust_abi_u64!(TPP_LOG_TAP_VERIFY_WAIT),
            rust_abi_u64!(TPP_LOG_TAP_COMMITTED),
            rust_abi_u64!(TPP_LOG_DWT_SUPPRESSED),
            rust_abi_u64!(TPP_LOG_MODE_CHANGED),
            rust_abi_u64!(TPP_LOG_SCROLL_MOMENTUM_LAUNCH),
            rust_abi_u64!(TPP_LOG_SCROLL_MOMENTUM_CANCEL),
            rust_abi_u64!(TPP_LOG_PINCH_CLASSIFIED),
            rust_abi_u64!(TPP_LOG_MULTIFINGER_DRAG_STATE),
            rust_abi_u64!(TPP_LOG_ASSIST_PROBE_FAIL),
            rust_abi_u64!(TPP_LOG_ASSIST_READ_OK),
            rust_abi_u64!(TPP_LOG_ASSIST_READ_ERR),
            rust_abi_u64!(TPP_LOG_ASSIST_BACKOFF_CHANGED),
            rust_abi_u64!(TPP_LOG_ASSIST_REPROBE),
            rust_abi_u64!(TPP_LOG_PALM_REASON_EDGE),
            rust_abi_u64!(TPP_LOG_PALM_REASON_SIZE),
            rust_abi_u64!(TPP_LOG_PALM_REASON_ELLIPSE),
            rust_abi_u64!(TPP_LOG_PALM_REASON_PRESSURE),
            rust_abi_u64!(TPP_LOG_PALM_REASON_FW_PALM),
            rust_abi_u64!(TPP_LOG_PALM_REASON_THUMB_RESTING),
            rust_abi_u64!(TPP_LOG_PALM_REASON_THUMB_SOFTBUTTON),
            rust_abi_u64!(TPP_LOG_PROMOTE_EDGE_ESCAPED),
            rust_abi_u64!(TPP_LOG_PROMOTE_EDGE_PAIRED),
            rust_abi_u64!(TPP_LOG_PROMOTE_THUMB_CLEARED),
            rust_abi_u64!(TPP_LOG_TAP_COMMIT_IMMEDIATE),
            rust_abi_u64!(TPP_LOG_TAP_COMMIT_EARLY_RELEASE),
            rust_abi_u64!(TPP_LOG_TAP_COMMIT_VERIFY_TIMEOUT),
            rust_abi_u64!(TPP_LOG_TAP_COMMIT_TAPPED_TIMEOUT),
            rust_abi_u64!(TPP_LOG_TAP_COMMIT_FLUSHED),
            rust_abi_u64!(TPP_LOG_TAP_CANCEL_PALM),
            rust_abi_u64!(TPP_LOG_TAP_CANCEL_ASYNC_PALM),
            rust_abi_u64!(TPP_LOG_TAP_CANCEL_MOVE),
            rust_abi_u64!(TPP_LOG_TAP_CANCEL_DURATION),
            rust_abi_u64!(TPP_LOG_TAP_CANCEL_MOMENTUM),
            rust_abi_u64!(TPP_LOG_TAP_CANCEL_SCROLL),
            rust_abi_u64!(TPP_LOG_TAP_CANCEL_PINCH),
            rust_abi_u64!(TPP_LOG_TAP_CANCEL_BUTTON),
            rust_abi_u64!(TPP_LOG_TAP_CANCEL_CONFIG),
            rust_abi_u64!(TPP_LOG_MODE_IDLE),
            rust_abi_u64!(TPP_LOG_MODE_POINTER),
            rust_abi_u64!(TPP_LOG_MODE_TWO_FINGER),
            rust_abi_u64!(TPP_LOG_MODE_EDGE_SCROLL),
            rust_abi_u64!(TPP_LOG_MODE_GESTURE),
            rust_abi_u64!(TPP_LOG_MODE_MULTIFINGER_DRAG),
            rust_abi_u64!(TPP_LOG_MF_DRAG_IDLE),
            rust_abi_u64!(TPP_LOG_MF_DRAG_LOCKED_OUT),
            rust_abi_u64!(TPP_LOG_MF_DRAG_ARMED),
            rust_abi_u64!(TPP_LOG_MF_DRAG_ACTIVE),
            rust_abi_u64!(TPP_LOG_MF_DRAG_LIFT_DEBOUNCE),
            rust_abi_u64!(TPP_LOG_MF_DRAG_WAIT_RELEASE),
            rust_abi_u64!(TPP_LOG_MF_DRAG_WAIT_RESUME),
            rust_abi_u64!(TPP_LOG_ASSIST_PROBE_OPEN),
            rust_abi_u64!(TPP_LOG_ASSIST_PROBE_FLOCK),
            rust_abi_u64!(TPP_LOG_ASSIST_PROBE_REG_READ),
            rust_abi_u64!(TPP_LOG_ASSIST_PROBE_UNSUPPORTED_PART),
            rust_abi_u64!(TPP_LOG_ASSIST_PROBE_SRAM_INIT),
            rust_abi_u64!(TPP_LOG_ASSIST_PROBE_EVENTFD),
            rust_abi_u64!(TPP_LOG_ASSIST_PROBE_THREAD),
            rust_abi_u64!(TPP_LOG_ASSIST_PROBE_ALLOC),
            rust_abi_u64!(TPP_LOG_ASSIST_ERR_FLOCK_BUSY),
            rust_abi_u64!(TPP_LOG_ASSIST_ERR_IOCTL_FAIL),
            rust_abi_u64!(TPP_LOG_ASSIST_ERR_UNPACK_FAIL),
            rust_abi_u64!(TPP_LOG_ASSIST_ERR_IMPLAUSIBLE_FRAME),
            rust_abi_u64!(TPP_LOG_ASSIST_ERR_RESUME_OPEN_FAIL),
        ];

        let mut c_u64_len = 0usize;
        let c_u64_ptr = unsafe { tpp_rust_sys_abi_u64_consts(&mut c_u64_len) };
        abi_check_common::assert_u64_consts_match(&rust_u64s, c_u64_ptr, c_u64_len);

        let rust_i64s = [
            rust_abi_i64!(TPP_MT_TOOL_FINGER),
            rust_abi_i64!(TPP_MT_TOOL_PEN),
            rust_abi_i64!(TPP_MT_TOOL_PALM),
            rust_abi_i64!(TPP_LOG_CONTACT_ID_NONE),
        ];

        let mut c_i64_len = 0usize;
        let c_i64_ptr = unsafe { tpp_rust_sys_abi_i64_consts(&mut c_i64_len) };
        abi_check_common::assert_i64_consts_match(&rust_i64s, c_i64_ptr, c_i64_len);

        let rust_f64s = [
            rust_abi_f64!(TPP_MAX_FIRMWARE_DEADBAND_MM),
            rust_abi_f64!(TPP_MAX_TOUCHDOWN_MM),
            rust_abi_f64!(TPP_MAX_REVERSAL_CUSHION_MM),
            rust_abi_f64!(TPP_DEFAULT_FRICTION_SMOOTH_TAU_S),
            rust_abi_f64!(TPP_MAX_FRICTION_SMOOTH_TAU_S),
            rust_abi_f64!(TPP_DEFAULT_FINE_SCALE),
            rust_abi_f64!(TPP_MIN_FINE_SCALE),
            rust_abi_f64!(TPP_MAX_FINE_SCALE),
            rust_abi_f64!(TPP_GESTURE_PX_PER_MM),
        ];

        let mut c_f64_len = 0usize;
        let c_f64_ptr = unsafe { tpp_rust_sys_abi_f64_consts(&mut c_f64_len) };
        abi_check_common::assert_f64_consts_match(&rust_f64s, c_f64_ptr, c_f64_len);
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
