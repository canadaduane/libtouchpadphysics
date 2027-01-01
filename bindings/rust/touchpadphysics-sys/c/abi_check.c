#include "touchpadphysics.h"
#include "touchpadphysics-evdev.h"

#include "../../abi_check_common.h"

TPP_ABI_ASSERT_U32_ENUM(tpp_drag_lock_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_tap_button_map_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_click_method_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_accel_profile_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_scroll_method_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_multifinger_drag_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_contact_state_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_contact_flags_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_telemetry_reason_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_phase_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_event_type_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_scroll_stop_reason_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_physics_flags_t);

TPP_ABI_ASSERT_U32_ENUM(tpp_log_level_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_log_subsystem_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_log_kind_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_log_palm_reason_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_log_contact_promote_reason_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_log_tap_commit_path_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_log_tap_cancel_reason_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_log_mode_id_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_log_multifinger_drag_state_id_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_log_assist_probe_step_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_log_assist_err_reason_t);

static const tpp_abi_field_t k_sys_abi_fields[] = {
    TPP_ABI_FIELD(tpp_device_info_t, width_mm),
    TPP_ABI_FIELD(tpp_device_info_t, height_mm),
    TPP_ABI_FIELD(tpp_device_info_t, lookback_ns),
    TPP_ABI_FIELD(tpp_device_info_t, is_clickpad),
    TPP_ABI_FIELD(tpp_device_info_t, reserved),
    TPP_ABI_FIELD(tpp_device_info_t, x_counts),
    TPP_ABI_FIELD(tpp_device_info_t, y_counts),
    TPP_ABI_FIELD(tpp_device_info_t, firmware_deadband_mm),

    TPP_ABI_FIELD(tpp_config_t, pointer_scale),
    TPP_ABI_FIELD(tpp_config_t, scroll_scale),
    TPP_ABI_FIELD(tpp_config_t, fine_pointer_scale),
    TPP_ABI_FIELD(tpp_config_t, fine_scroll_scale),
    TPP_ABI_FIELD(tpp_config_t, dwt_timeout_s),
    TPP_ABI_FIELD(tpp_config_t, tap_drag_timeout_s),
    TPP_ABI_FIELD(tpp_config_t, tap_drag_lock_timeout_s),
    TPP_ABI_FIELD(tpp_config_t, multifinger_drag_timeout_s),
    TPP_ABI_FIELD(tpp_config_t, pointer_touchdown_mm),
    TPP_ABI_FIELD(tpp_config_t, scroll_touchdown_mm),
    TPP_ABI_FIELD(tpp_config_t, reversal_cushion_mm),
    TPP_ABI_FIELD(tpp_config_t, scroll_friction_smooth_tau_s),
    TPP_ABI_FIELD(tpp_config_t, tap_drag_lock),
    TPP_ABI_FIELD(tpp_config_t, tap_button_map),
    TPP_ABI_FIELD(tpp_config_t, click_method),
    TPP_ABI_FIELD(tpp_config_t, accel_profile),
    TPP_ABI_FIELD(tpp_config_t, scroll_method),
    TPP_ABI_FIELD(tpp_config_t, multifinger_drag),
    TPP_ABI_FIELD(tpp_config_t, natural_scroll),
    TPP_ABI_FIELD(tpp_config_t, tap_to_click),
    TPP_ABI_FIELD(tpp_config_t, tap_drag),
    TPP_ABI_FIELD(tpp_config_t, momentum_enabled),
    TPP_ABI_FIELD(tpp_config_t, disable_while_typing),
    TPP_ABI_FIELD(tpp_config_t, left_handed),
    TPP_ABI_FIELD(tpp_config_t, middle_button_emulation),
    TPP_ABI_FIELD(tpp_config_t, pinch_enabled),

    TPP_ABI_FIELD(tpp_contact_t, id),
    TPP_ABI_FIELD(tpp_contact_t, state),
    TPP_ABI_FIELD(tpp_contact_t, flags),
    TPP_ABI_FIELD(tpp_contact_t, reserved),
    TPP_ABI_FIELD(tpp_contact_t, x_mm),
    TPP_ABI_FIELD(tpp_contact_t, y_mm),
    TPP_ABI_FIELD(tpp_contact_t, size),
    TPP_ABI_FIELD(tpp_contact_t, major_mm),
    TPP_ABI_FIELD(tpp_contact_t, minor_mm),
    TPP_ABI_FIELD(tpp_contact_t, orientation_rad),
    TPP_ABI_FIELD(tpp_contact_t, pressure),

    TPP_ABI_FIELD(tpp_telemetry_target_t, contact_id),
    TPP_ABI_FIELD(tpp_telemetry_target_t, reason),
    TPP_ABI_FIELD(tpp_telemetry_target_t, wanted_flags),
    TPP_ABI_FIELD(tpp_telemetry_target_t, reserved),
    TPP_ABI_FIELD(tpp_telemetry_target_t, x_mm),
    TPP_ABI_FIELD(tpp_telemetry_target_t, y_mm),
    TPP_ABI_FIELD(tpp_telemetry_target_t, touchdown_ns),
    TPP_ABI_FIELD(tpp_telemetry_target_t, deadline_ns),

    TPP_ABI_FIELD(tpp_telemetry_demand_t, count),
    TPP_ABI_FIELD(tpp_telemetry_demand_t, reserved),
    TPP_ABI_FIELD(tpp_telemetry_demand_t, targets),

    TPP_ABI_FIELD(tpp_contact_telemetry_t, contact_id),
    TPP_ABI_FIELD(tpp_contact_telemetry_t, flags),
    TPP_ABI_FIELD(tpp_contact_telemetry_t, sample_time_ns),
    TPP_ABI_FIELD(tpp_contact_telemetry_t, major_mm),
    TPP_ABI_FIELD(tpp_contact_telemetry_t, minor_mm),
    TPP_ABI_FIELD(tpp_contact_telemetry_t, orientation_rad),
    TPP_ABI_FIELD(tpp_contact_telemetry_t, pressure),

    TPP_ABI_FIELD(tpp_event_pointer_motion_t, dx),
    TPP_ABI_FIELD(tpp_event_pointer_motion_t, dy),

    TPP_ABI_FIELD(tpp_event_button_t, code),
    TPP_ABI_FIELD(tpp_event_button_t, pressed),

    TPP_ABI_FIELD(tpp_event_scroll_t, dx),
    TPP_ABI_FIELD(tpp_event_scroll_t, dy),
    TPP_ABI_FIELD(tpp_event_scroll_t, scroll_phase),
    TPP_ABI_FIELD(tpp_event_scroll_t, momentum_phase),

    TPP_ABI_FIELD(tpp_event_scroll_stop_t, reason),
    TPP_ABI_FIELD(tpp_event_scroll_stop_t, horizontal),
    TPP_ABI_FIELD(tpp_event_scroll_stop_t, vertical),
    TPP_ABI_FIELD(tpp_event_scroll_stop_t, suppress_client_fling),
    TPP_ABI_FIELD(tpp_event_scroll_stop_t, reserved),

    TPP_ABI_FIELD(tpp_event_gesture_swipe_begin_t, fingers),

    TPP_ABI_FIELD(tpp_event_gesture_swipe_update_t, dx_mm),
    TPP_ABI_FIELD(tpp_event_gesture_swipe_update_t, dy_mm),
    TPP_ABI_FIELD(tpp_event_gesture_swipe_update_t, fingers),
    TPP_ABI_FIELD(tpp_event_gesture_swipe_update_t, reserved),

    TPP_ABI_FIELD(tpp_event_gesture_swipe_end_t, fingers),
    TPP_ABI_FIELD(tpp_event_gesture_swipe_end_t, cancelled),

    TPP_ABI_FIELD(tpp_event_gesture_pinch_begin_t, fingers),

    TPP_ABI_FIELD(tpp_event_gesture_pinch_update_t, dx_mm),
    TPP_ABI_FIELD(tpp_event_gesture_pinch_update_t, dy_mm),
    TPP_ABI_FIELD(tpp_event_gesture_pinch_update_t, scale),
    TPP_ABI_FIELD(tpp_event_gesture_pinch_update_t, rotation_deg),
    TPP_ABI_FIELD(tpp_event_gesture_pinch_update_t, fingers),
    TPP_ABI_FIELD(tpp_event_gesture_pinch_update_t, reserved),

    TPP_ABI_FIELD(tpp_event_gesture_pinch_end_t, fingers),
    TPP_ABI_FIELD(tpp_event_gesture_pinch_end_t, cancelled),

    TPP_ABI_TYPE(tpp_event_data_t),

    TPP_ABI_FIELD(tpp_event_t, type),
    TPP_ABI_FIELD(tpp_event_t, reserved),
    TPP_ABI_FIELD(tpp_event_t, data),

    TPP_ABI_FIELD(tpp_event_batch_t, count),
    TPP_ABI_FIELD(tpp_event_batch_t, overflow),
    TPP_ABI_FIELD(tpp_event_batch_t, need_vsync_tick),
    TPP_ABI_FIELD(tpp_event_batch_t, reserved),
    TPP_ABI_FIELD(tpp_event_batch_t, events),

    TPP_ABI_FIELD(tpp_evdev_caps_t, x_min),
    TPP_ABI_FIELD(tpp_evdev_caps_t, x_max),
    TPP_ABI_FIELD(tpp_evdev_caps_t, x_res),
    TPP_ABI_FIELD(tpp_evdev_caps_t, y_min),
    TPP_ABI_FIELD(tpp_evdev_caps_t, y_max),
    TPP_ABI_FIELD(tpp_evdev_caps_t, y_res),
    TPP_ABI_FIELD(tpp_evdev_caps_t, num_slots),
    TPP_ABI_FIELD(tpp_evdev_caps_t, major_min),
    TPP_ABI_FIELD(tpp_evdev_caps_t, major_max),
    TPP_ABI_FIELD(tpp_evdev_caps_t, major_res),
    TPP_ABI_FIELD(tpp_evdev_caps_t, minor_min),
    TPP_ABI_FIELD(tpp_evdev_caps_t, minor_max),
    TPP_ABI_FIELD(tpp_evdev_caps_t, minor_res),
    TPP_ABI_FIELD(tpp_evdev_caps_t, orientation_min),
    TPP_ABI_FIELD(tpp_evdev_caps_t, orientation_max),
    TPP_ABI_FIELD(tpp_evdev_caps_t, is_clickpad),
    TPP_ABI_FIELD(tpp_evdev_caps_t, has_touch_major),
    TPP_ABI_FIELD(tpp_evdev_caps_t, has_touch_minor),
    TPP_ABI_FIELD(tpp_evdev_caps_t, has_orientation),
    TPP_ABI_FIELD(tpp_evdev_caps_t, has_distance),
    TPP_ABI_FIELD(tpp_evdev_caps_t, has_tool_type),
    TPP_ABI_FIELD(tpp_evdev_caps_t, reserved),

    TPP_ABI_FIELD(tpp_evdev_slot_sync_t, tracking_id),
    TPP_ABI_FIELD(tpp_evdev_slot_sync_t, raw_x),
    TPP_ABI_FIELD(tpp_evdev_slot_sync_t, raw_y),
    TPP_ABI_FIELD(tpp_evdev_slot_sync_t, touch_major),
    TPP_ABI_FIELD(tpp_evdev_slot_sync_t, touch_minor),
    TPP_ABI_FIELD(tpp_evdev_slot_sync_t, orientation),
    TPP_ABI_FIELD(tpp_evdev_slot_sync_t, distance),
    TPP_ABI_FIELD(tpp_evdev_slot_sync_t, tool_type),

    TPP_ABI_FIELD(tpp_evdev_button_t, t_ns),
    TPP_ABI_FIELD(tpp_evdev_button_t, code),
    TPP_ABI_FIELD(tpp_evdev_button_t, pressed),
    TPP_ABI_FIELD(tpp_evdev_button_t, reserved),

    TPP_ABI_FIELD(tpp_evdev_frame_t, ev_time_ns),
    TPP_ABI_FIELD(tpp_evdev_frame_t, n_contacts),
    TPP_ABI_FIELD(tpp_evdev_frame_t, n_buttons),
    TPP_ABI_FIELD(tpp_evdev_frame_t, syn_dropped),
    TPP_ABI_FIELD(tpp_evdev_frame_t, reserved),
    TPP_ABI_FIELD(tpp_evdev_frame_t, contacts),
    TPP_ABI_FIELD(tpp_evdev_frame_t, buttons),

    TPP_ABI_FIELD(tpp_log_engine_overflow_t, dropped_event_type),
    TPP_ABI_FIELD(tpp_log_engine_overflow_t, reserved),

    TPP_ABI_FIELD(tpp_log_telemetry_window_t, observed_tail_ns),
    TPP_ABI_FIELD(tpp_log_telemetry_window_t, margin_ns),
    TPP_ABI_FIELD(tpp_log_telemetry_window_t, verify_window_ns),
    TPP_ABI_FIELD(tpp_log_telemetry_window_t, ceiling_ns),
    TPP_ABI_FIELD(tpp_log_telemetry_window_t, failed_open),
    TPP_ABI_FIELD(tpp_log_telemetry_window_t, reserved),

    TPP_ABI_FIELD(tpp_log_palm_t, x_mm),
    TPP_ABI_FIELD(tpp_log_palm_t, y_mm),
    TPP_ABI_FIELD(tpp_log_palm_t, major_mm),
    TPP_ABI_FIELD(tpp_log_palm_t, pressure),
    TPP_ABI_FIELD(tpp_log_palm_t, flags),
    TPP_ABI_FIELD(tpp_log_palm_t, reason),
    TPP_ABI_FIELD(tpp_log_palm_t, from_async_telemetry),
    TPP_ABI_FIELD(tpp_log_palm_t, reserved),

    TPP_ABI_FIELD(tpp_log_pair_span_t, span_mm),
    TPP_ABI_FIELD(tpp_log_pair_span_t, max_span_mm),
    TPP_ABI_FIELD(tpp_log_pair_span_t, dropped_contact_id),
    TPP_ABI_FIELD(tpp_log_pair_span_t, kept_contact_id),

    TPP_ABI_FIELD(tpp_log_telemetry_cleared_t, age_ns),
    TPP_ABI_FIELD(tpp_log_telemetry_cleared_t, major_mm),
    TPP_ABI_FIELD(tpp_log_telemetry_cleared_t, minor_mm),
    TPP_ABI_FIELD(tpp_log_telemetry_cleared_t, pressure),
    TPP_ABI_FIELD(tpp_log_telemetry_cleared_t, x_mm),
    TPP_ABI_FIELD(tpp_log_telemetry_cleared_t, y_mm),
    TPP_ABI_FIELD(tpp_log_telemetry_cleared_t, flags),
    TPP_ABI_FIELD(tpp_log_telemetry_cleared_t, has_tap_anchor),
    TPP_ABI_FIELD(tpp_log_telemetry_cleared_t, reserved),

    TPP_ABI_FIELD(tpp_log_contact_promoted_t, x_mm),
    TPP_ABI_FIELD(tpp_log_contact_promoted_t, y_mm),
    TPP_ABI_FIELD(tpp_log_contact_promoted_t, reason),
    TPP_ABI_FIELD(tpp_log_contact_promoted_t, flags),

    TPP_ABI_FIELD(tpp_log_tap_cancel_t, travel_mm),
    TPP_ABI_FIELD(tpp_log_tap_cancel_t, duration_s),
    TPP_ABI_FIELD(tpp_log_tap_cancel_t, reason),
    TPP_ABI_FIELD(tpp_log_tap_cancel_t, fingers),

    TPP_ABI_FIELD(tpp_log_tap_verify_t, deadline_ns),
    TPP_ABI_FIELD(tpp_log_tap_verify_t, button_code),
    TPP_ABI_FIELD(tpp_log_tap_verify_t, reserved),

    TPP_ABI_FIELD(tpp_log_tap_commit_t, x_mm),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, y_mm),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, major_mm),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, pressure),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, travel_mm),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, duration_s),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, dt_since_key_s),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, flags),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, button_code),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, commit_path),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, fingers),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, verified),
    TPP_ABI_FIELD(tpp_log_tap_commit_t, has_last_key),

    TPP_ABI_FIELD(tpp_log_dwt_t, dt_since_key_s),

    TPP_ABI_FIELD(tpp_log_state_change_t, from_state),
    TPP_ABI_FIELD(tpp_log_state_change_t, to_state),
    TPP_ABI_FIELD(tpp_log_state_change_t, fingers),
    TPP_ABI_FIELD(tpp_log_state_change_t, reserved),

    TPP_ABI_FIELD(tpp_log_momentum_t, vx_pt_s),
    TPP_ABI_FIELD(tpp_log_momentum_t, vy_pt_s),
    TPP_ABI_FIELD(tpp_log_momentum_t, speed_pt_s),
    TPP_ABI_FIELD(tpp_log_momentum_t, reason),
    TPP_ABI_FIELD(tpp_log_momentum_t, reserved),

    TPP_ABI_FIELD(tpp_log_pinch_t, span_delta_mm),
    TPP_ABI_FIELD(tpp_log_pinch_t, angle_deg),
    TPP_ABI_FIELD(tpp_log_pinch_t, centroid_mm),
    TPP_ABI_FIELD(tpp_log_pinch_t, rel_mm),
    TPP_ABI_FIELD(tpp_log_pinch_t, is_pinch),
    TPP_ABI_FIELD(tpp_log_pinch_t, reserved),

    TPP_ABI_FIELD(tpp_log_assist_probe_t, step),
    TPP_ABI_FIELD(tpp_log_assist_probe_t, os_errno),
    TPP_ABI_FIELD(tpp_log_assist_probe_t, part_id),
    TPP_ABI_FIELD(tpp_log_assist_probe_t, rows),
    TPP_ABI_FIELD(tpp_log_assist_probe_t, cols),
    TPP_ABI_FIELD(tpp_log_assist_probe_t, reserved),

    TPP_ABI_FIELD(tpp_log_assist_read_t, duration_ns),
    TPP_ABI_FIELD(tpp_log_assist_read_t, reason),
    TPP_ABI_FIELD(tpp_log_assist_read_t, os_errno),
    TPP_ABI_FIELD(tpp_log_assist_read_t, rows_read),
    TPP_ABI_FIELD(tpp_log_assist_read_t, n_blobs),
    TPP_ABI_FIELD(tpp_log_assist_read_t, n_matched),
    TPP_ABI_FIELD(tpp_log_assist_read_t, consecutive_errors),
    TPP_ABI_FIELD(tpp_log_assist_read_t, n_targets),
    TPP_ABI_FIELD(tpp_log_assist_read_t, reserved),

    TPP_ABI_FIELD(tpp_log_assist_backoff_t, backoff_ns),
    TPP_ABI_FIELD(tpp_log_assist_backoff_t, consecutive_errors),
    TPP_ABI_FIELD(tpp_log_assist_backoff_t, in_backoff),
    TPP_ABI_FIELD(tpp_log_assist_backoff_t, reserved),

    TPP_ABI_FIELD(tpp_log_assist_reprobe_t, elapsed_ns),

    TPP_ABI_TYPE(tpp_log_data_t),

    TPP_ABI_FIELD(tpp_log_record_t, t_ns),
    TPP_ABI_FIELD(tpp_log_record_t, level),
    TPP_ABI_FIELD(tpp_log_record_t, subsystem),
    TPP_ABI_FIELD(tpp_log_record_t, kind),
    TPP_ABI_FIELD(tpp_log_record_t, contact_id),
    TPP_ABI_FIELD(tpp_log_record_t, data),

    TPP_ABI_FIELD(tpp_config_override_result_t, applied),
    TPP_ABI_FIELD(tpp_config_override_result_t, rejected),

    TPP_ABI_FIELD(tpp_log_filter_t, levels),
    TPP_ABI_FIELD(tpp_log_filter_t, reserved),
};

static const tpp_abi_u64_const_t k_sys_abi_u64_consts[] = {
    TPP_ABI_U64(TPP_MAX_CONTACTS),
    TPP_ABI_U64(TPP_MAX_EVENTS),
    TPP_ABI_U64(TPP_DEFAULT_LOOKBACK_NS),
    TPP_ABI_U64(TPP_MAX_LOOKBACK_NS),

    TPP_ABI_U64(TPP_BTN_LEFT),
    TPP_ABI_U64(TPP_BTN_RIGHT),
    TPP_ABI_U64(TPP_BTN_MIDDLE),

    TPP_ABI_U64(TPP_EVDEV_MAX_SLOTS),
    TPP_ABI_U64(TPP_EVDEV_MAX_BUTTON_EVENTS),

    TPP_ABI_U64(TPP_EV_SYN),
    TPP_ABI_U64(TPP_EV_KEY),
    TPP_ABI_U64(TPP_EV_ABS),

    TPP_ABI_U64(TPP_SYN_REPORT),
    TPP_ABI_U64(TPP_SYN_DROPPED),

    TPP_ABI_U64(TPP_ABS_MT_SLOT),
    TPP_ABI_U64(TPP_ABS_MT_TOUCH_MAJOR),
    TPP_ABI_U64(TPP_ABS_MT_TOUCH_MINOR),
    TPP_ABI_U64(TPP_ABS_MT_ORIENTATION),
    TPP_ABI_U64(TPP_ABS_MT_POSITION_X),
    TPP_ABI_U64(TPP_ABS_MT_POSITION_Y),
    TPP_ABI_U64(TPP_ABS_MT_TOOL_TYPE),
    TPP_ABI_U64(TPP_ABS_MT_TRACKING_ID),
    TPP_ABI_U64(TPP_ABS_MT_DISTANCE),

    TPP_ABI_U64(TPP_CONTACT_NOT_TOUCHING),
    TPP_ABI_U64(TPP_CONTACT_START_IN_RANGE),
    TPP_ABI_U64(TPP_CONTACT_HOVER),
    TPP_ABI_U64(TPP_CONTACT_MAKE_TOUCH),
    TPP_ABI_U64(TPP_CONTACT_TOUCHING),
    TPP_ABI_U64(TPP_CONTACT_BREAK_TOUCH),

    TPP_ABI_U64(TPP_CONTACT_HAS_SIZE),
    TPP_ABI_U64(TPP_CONTACT_HAS_ELLIPSE),
    TPP_ABI_U64(TPP_CONTACT_HAS_ORIENTATION),
    TPP_ABI_U64(TPP_CONTACT_HAS_PRESSURE),
    TPP_ABI_U64(TPP_CONTACT_FW_PALM),
    TPP_ABI_U64(TPP_CONTACT_TELEMETRY_FLAGS_MASK),

    TPP_ABI_U64(TPP_TELEMETRY_REASON_TAP_VERIFY),
    TPP_ABI_U64(TPP_TELEMETRY_REASON_PALM_VERIFY),

    TPP_ABI_U64(TPP_PHASE_NONE),
    TPP_ABI_U64(TPP_PHASE_BEGAN),
    TPP_ABI_U64(TPP_PHASE_CHANGED),
    TPP_ABI_U64(TPP_PHASE_ENDED),

    TPP_ABI_U64(TPP_EVENT_POINTER_MOTION),
    TPP_ABI_U64(TPP_EVENT_BUTTON),
    TPP_ABI_U64(TPP_EVENT_SCROLL),
    TPP_ABI_U64(TPP_EVENT_SCROLL_STOP),
    TPP_ABI_U64(TPP_EVENT_GESTURE_SWIPE_BEGIN),
    TPP_ABI_U64(TPP_EVENT_GESTURE_SWIPE_UPDATE),
    TPP_ABI_U64(TPP_EVENT_GESTURE_SWIPE_END),
    TPP_ABI_U64(TPP_EVENT_GESTURE_PINCH_BEGIN),
    TPP_ABI_U64(TPP_EVENT_GESTURE_PINCH_UPDATE),
    TPP_ABI_U64(TPP_EVENT_GESTURE_PINCH_END),

    TPP_ABI_U64(TPP_SCROLL_STOP_NATURAL),
    TPP_ABI_U64(TPP_SCROLL_STOP_TOUCH_CAUGHT),
    TPP_ABI_U64(TPP_SCROLL_STOP_CANCELLED),

    TPP_ABI_U64(TPP_PHYSICS_FLAG_NONE),
    TPP_ABI_U64(TPP_PHYSICS_FLAG_MOMENTUM_BRAKE),
    TPP_ABI_U64(TPP_PHYSICS_FLAG_FINE_POINTER),
    TPP_ABI_U64(TPP_PHYSICS_FLAG_FINE_SCROLL),
    TPP_ABI_U64(TPP_PHYSICS_FLAGS_MASK),

    TPP_ABI_U64(TPP_DRAG_LOCK_NONE),
    TPP_ABI_U64(TPP_DRAG_LOCK_TIMEOUT),
    TPP_ABI_U64(TPP_DRAG_LOCK_STICKY),

    TPP_ABI_U64(TPP_TAP_MAP_LRM),
    TPP_ABI_U64(TPP_TAP_MAP_LMR),

    TPP_ABI_U64(TPP_CLICK_METHOD_CLICKFINGER),
    TPP_ABI_U64(TPP_CLICK_METHOD_BUTTON_AREAS),
    TPP_ABI_U64(TPP_CLICK_METHOD_NONE),

    TPP_ABI_U64(TPP_ACCEL_ADAPTIVE),
    TPP_ABI_U64(TPP_ACCEL_FLAT),

    TPP_ABI_U64(TPP_SCROLL_TWO_FINGER),
    TPP_ABI_U64(TPP_SCROLL_EDGE),
    TPP_ABI_U64(TPP_SCROLL_NONE),

    TPP_ABI_U64(TPP_MULTIFINGER_DRAG_NONE),
    TPP_ABI_U64(TPP_MULTIFINGER_DRAG_3_FINGERS),
    TPP_ABI_U64(TPP_MULTIFINGER_DRAG_4_FINGERS),

    TPP_ABI_U64(TPP_LOG_RING_CAPACITY),
    TPP_ABI_U64(TPP_LOG_OFF),
    TPP_ABI_U64(TPP_LOG_ERROR),
    TPP_ABI_U64(TPP_LOG_WARN),
    TPP_ABI_U64(TPP_LOG_INFO),
    TPP_ABI_U64(TPP_LOG_DEBUG),
    TPP_ABI_U64(TPP_LOG_TRACE),

    TPP_ABI_U64(TPP_LOG_SUBSYS_ENGINE),
    TPP_ABI_U64(TPP_LOG_SUBSYS_CONTACTS),
    TPP_ABI_U64(TPP_LOG_SUBSYS_SCROLL),
    TPP_ABI_U64(TPP_LOG_SUBSYS_TAP),
    TPP_ABI_U64(TPP_LOG_SUBSYS_GESTURE),
    TPP_ABI_U64(TPP_LOG_SUBSYS_ASSIST),
    TPP_ABI_U64(TPP_LOG_SUBSYS_COUNT),
    TPP_ABI_U64(TPP_LOG_SUBSYS_ALL),

    TPP_ABI_U64(TPP_LOG_CONFIG_REJECTED),
    TPP_ABI_U64(TPP_LOG_EVENT_BATCH_OVERFLOW),
    TPP_ABI_U64(TPP_LOG_TELEMETRY_WINDOW_CHANGED),
    TPP_ABI_U64(TPP_LOG_ENGINE_RESET),
    TPP_ABI_U64(TPP_LOG_PALM_LOCKED),
    TPP_ABI_U64(TPP_LOG_THUMB_SUPPRESSED),
    TPP_ABI_U64(TPP_LOG_PAIR_SPAN_DROPPED),
    TPP_ABI_U64(TPP_LOG_TELEMETRY_CLEARED),
    TPP_ABI_U64(TPP_LOG_CONTACT_PROMOTED),
    TPP_ABI_U64(TPP_LOG_TAP_CANCELLED),
    TPP_ABI_U64(TPP_LOG_TAP_VERIFY_WAIT),
    TPP_ABI_U64(TPP_LOG_TAP_COMMITTED),
    TPP_ABI_U64(TPP_LOG_DWT_SUPPRESSED),
    TPP_ABI_U64(TPP_LOG_MODE_CHANGED),
    TPP_ABI_U64(TPP_LOG_SCROLL_MOMENTUM_LAUNCH),
    TPP_ABI_U64(TPP_LOG_SCROLL_MOMENTUM_CANCEL),
    TPP_ABI_U64(TPP_LOG_PINCH_CLASSIFIED),
    TPP_ABI_U64(TPP_LOG_MULTIFINGER_DRAG_STATE),
    TPP_ABI_U64(TPP_LOG_ASSIST_PROBE_FAIL),
    TPP_ABI_U64(TPP_LOG_ASSIST_READ_OK),
    TPP_ABI_U64(TPP_LOG_ASSIST_READ_ERR),
    TPP_ABI_U64(TPP_LOG_ASSIST_BACKOFF_CHANGED),
    TPP_ABI_U64(TPP_LOG_ASSIST_REPROBE),

    TPP_ABI_U64(TPP_LOG_PALM_REASON_EDGE),
    TPP_ABI_U64(TPP_LOG_PALM_REASON_SIZE),
    TPP_ABI_U64(TPP_LOG_PALM_REASON_ELLIPSE),
    TPP_ABI_U64(TPP_LOG_PALM_REASON_PRESSURE),
    TPP_ABI_U64(TPP_LOG_PALM_REASON_FW_PALM),
    TPP_ABI_U64(TPP_LOG_PALM_REASON_THUMB_RESTING),
    TPP_ABI_U64(TPP_LOG_PALM_REASON_THUMB_SOFTBUTTON),

    TPP_ABI_U64(TPP_LOG_PROMOTE_EDGE_ESCAPED),
    TPP_ABI_U64(TPP_LOG_PROMOTE_EDGE_PAIRED),
    TPP_ABI_U64(TPP_LOG_PROMOTE_THUMB_CLEARED),

    TPP_ABI_U64(TPP_LOG_TAP_COMMIT_IMMEDIATE),
    TPP_ABI_U64(TPP_LOG_TAP_COMMIT_EARLY_RELEASE),
    TPP_ABI_U64(TPP_LOG_TAP_COMMIT_VERIFY_TIMEOUT),
    TPP_ABI_U64(TPP_LOG_TAP_COMMIT_TAPPED_TIMEOUT),
    TPP_ABI_U64(TPP_LOG_TAP_COMMIT_FLUSHED),

    TPP_ABI_U64(TPP_LOG_TAP_CANCEL_PALM),
    TPP_ABI_U64(TPP_LOG_TAP_CANCEL_ASYNC_PALM),
    TPP_ABI_U64(TPP_LOG_TAP_CANCEL_MOVE),
    TPP_ABI_U64(TPP_LOG_TAP_CANCEL_DURATION),
    TPP_ABI_U64(TPP_LOG_TAP_CANCEL_MOMENTUM),
    TPP_ABI_U64(TPP_LOG_TAP_CANCEL_SCROLL),
    TPP_ABI_U64(TPP_LOG_TAP_CANCEL_PINCH),
    TPP_ABI_U64(TPP_LOG_TAP_CANCEL_BUTTON),
    TPP_ABI_U64(TPP_LOG_TAP_CANCEL_CONFIG),

    TPP_ABI_U64(TPP_LOG_MODE_IDLE),
    TPP_ABI_U64(TPP_LOG_MODE_POINTER),
    TPP_ABI_U64(TPP_LOG_MODE_TWO_FINGER),
    TPP_ABI_U64(TPP_LOG_MODE_EDGE_SCROLL),
    TPP_ABI_U64(TPP_LOG_MODE_GESTURE),
    TPP_ABI_U64(TPP_LOG_MODE_MULTIFINGER_DRAG),

    TPP_ABI_U64(TPP_LOG_MF_DRAG_IDLE),
    TPP_ABI_U64(TPP_LOG_MF_DRAG_LOCKED_OUT),
    TPP_ABI_U64(TPP_LOG_MF_DRAG_ARMED),
    TPP_ABI_U64(TPP_LOG_MF_DRAG_ACTIVE),
    TPP_ABI_U64(TPP_LOG_MF_DRAG_LIFT_DEBOUNCE),
    TPP_ABI_U64(TPP_LOG_MF_DRAG_WAIT_RELEASE),
    TPP_ABI_U64(TPP_LOG_MF_DRAG_WAIT_RESUME),

    TPP_ABI_U64(TPP_LOG_ASSIST_PROBE_OPEN),
    TPP_ABI_U64(TPP_LOG_ASSIST_PROBE_FLOCK),
    TPP_ABI_U64(TPP_LOG_ASSIST_PROBE_REG_READ),
    TPP_ABI_U64(TPP_LOG_ASSIST_PROBE_UNSUPPORTED_PART),
    TPP_ABI_U64(TPP_LOG_ASSIST_PROBE_SRAM_INIT),
    TPP_ABI_U64(TPP_LOG_ASSIST_PROBE_EVENTFD),
    TPP_ABI_U64(TPP_LOG_ASSIST_PROBE_THREAD),
    TPP_ABI_U64(TPP_LOG_ASSIST_PROBE_ALLOC),

    TPP_ABI_U64(TPP_LOG_ASSIST_ERR_FLOCK_BUSY),
    TPP_ABI_U64(TPP_LOG_ASSIST_ERR_IOCTL_FAIL),
    TPP_ABI_U64(TPP_LOG_ASSIST_ERR_UNPACK_FAIL),
    TPP_ABI_U64(TPP_LOG_ASSIST_ERR_IMPLAUSIBLE_FRAME),
    TPP_ABI_U64(TPP_LOG_ASSIST_ERR_RESUME_OPEN_FAIL),
};

static const tpp_abi_i64_const_t k_sys_abi_i64_consts[] = {
    TPP_ABI_I64(TPP_MT_TOOL_FINGER),
    TPP_ABI_I64(TPP_MT_TOOL_PEN),
    TPP_ABI_I64(TPP_MT_TOOL_PALM),
    TPP_ABI_I64(TPP_LOG_CONTACT_ID_NONE),
};

static const tpp_abi_f64_const_t k_sys_abi_f64_consts[] = {
    TPP_ABI_F64(TPP_MAX_FIRMWARE_DEADBAND_MM),
    TPP_ABI_F64(TPP_MAX_TOUCHDOWN_MM),
    TPP_ABI_F64(TPP_MAX_REVERSAL_CUSHION_MM),
    TPP_ABI_F64(TPP_DEFAULT_FRICTION_SMOOTH_TAU_S),
    TPP_ABI_F64(TPP_MAX_FRICTION_SMOOTH_TAU_S),
    TPP_ABI_F64(TPP_DEFAULT_FINE_SCALE),
    TPP_ABI_F64(TPP_MIN_FINE_SCALE),
    TPP_ABI_F64(TPP_MAX_FINE_SCALE),
    TPP_ABI_F64(TPP_GESTURE_PX_PER_MM),
};

const tpp_abi_field_t *tpp_rust_sys_abi_fields(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_sys_abi_fields) / sizeof(k_sys_abi_fields[0]);
    return k_sys_abi_fields;
}

const tpp_abi_u64_const_t *tpp_rust_sys_abi_u64_consts(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_sys_abi_u64_consts) / sizeof(k_sys_abi_u64_consts[0]);
    return k_sys_abi_u64_consts;
}

const tpp_abi_i64_const_t *tpp_rust_sys_abi_i64_consts(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_sys_abi_i64_consts) / sizeof(k_sys_abi_i64_consts[0]);
    return k_sys_abi_i64_consts;
}

const tpp_abi_f64_const_t *tpp_rust_sys_abi_f64_consts(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_sys_abi_f64_consts) / sizeof(k_sys_abi_f64_consts[0]);
    return k_sys_abi_f64_consts;
}
