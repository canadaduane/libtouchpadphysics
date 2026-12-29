#include <math.h>
#include <stddef.h>
#include <string.h>

#include "tpp_test.h"
#include "touchpadphysics-evdev.h"
#include "touchpadphysics-evdev-linux.h"

/* ABI layout assertions shared with Rust bindings and trace replay tooling. */
_Static_assert(sizeof(tpp_device_info_t) == 48, "tpp_device_info_t size");
_Static_assert(offsetof(tpp_device_info_t, width_mm) == 0, "tpp_device_info_t.width_mm");
_Static_assert(offsetof(tpp_device_info_t, height_mm) == 8, "tpp_device_info_t.height_mm");
_Static_assert(offsetof(tpp_device_info_t, lookback_ns) == 16, "tpp_device_info_t.lookback_ns");
_Static_assert(offsetof(tpp_device_info_t, is_clickpad) == 24, "tpp_device_info_t.is_clickpad");
_Static_assert(offsetof(tpp_device_info_t, reserved) == 25, "tpp_device_info_t.reserved");
_Static_assert(offsetof(tpp_device_info_t, x_counts) == 32, "tpp_device_info_t.x_counts");
_Static_assert(offsetof(tpp_device_info_t, y_counts) == 36, "tpp_device_info_t.y_counts");
_Static_assert(offsetof(tpp_device_info_t, firmware_deadband_mm) == 40, "tpp_device_info_t.firmware_deadband_mm");

_Static_assert(sizeof(tpp_config_t) == 104, "tpp_config_t size");
_Static_assert(offsetof(tpp_config_t, pointer_scale) == 0, "tpp_config_t.pointer_scale");
_Static_assert(offsetof(tpp_config_t, scroll_scale) == 8, "tpp_config_t.scroll_scale");
_Static_assert(offsetof(tpp_config_t, dwt_timeout_s) == 16, "tpp_config_t.dwt_timeout_s");
_Static_assert(offsetof(tpp_config_t, tap_drag_timeout_s) == 24, "tpp_config_t.tap_drag_timeout_s");
_Static_assert(offsetof(tpp_config_t, tap_drag_lock_timeout_s) == 32, "tpp_config_t.tap_drag_lock_timeout_s");
_Static_assert(offsetof(tpp_config_t, multifinger_drag_timeout_s) == 40, "tpp_config_t.multifinger_drag_timeout_s");
_Static_assert(offsetof(tpp_config_t, pointer_touchdown_mm) == 48, "tpp_config_t.pointer_touchdown_mm");
_Static_assert(offsetof(tpp_config_t, scroll_touchdown_mm) == 56, "tpp_config_t.scroll_touchdown_mm");
_Static_assert(offsetof(tpp_config_t, reversal_cushion_mm) == 64, "tpp_config_t.reversal_cushion_mm");
_Static_assert(offsetof(tpp_config_t, tap_drag_lock) == 72, "tpp_config_t.tap_drag_lock");
_Static_assert(offsetof(tpp_config_t, tap_button_map) == 76, "tpp_config_t.tap_button_map");
_Static_assert(offsetof(tpp_config_t, click_method) == 80, "tpp_config_t.click_method");
_Static_assert(offsetof(tpp_config_t, accel_profile) == 84, "tpp_config_t.accel_profile");
_Static_assert(offsetof(tpp_config_t, scroll_method) == 88, "tpp_config_t.scroll_method");
_Static_assert(offsetof(tpp_config_t, multifinger_drag) == 92, "tpp_config_t.multifinger_drag");
_Static_assert(offsetof(tpp_config_t, natural_scroll) == 96, "tpp_config_t.natural_scroll");
_Static_assert(offsetof(tpp_config_t, tap_to_click) == 97, "tpp_config_t.tap_to_click");
_Static_assert(offsetof(tpp_config_t, tap_drag) == 98, "tpp_config_t.tap_drag");
_Static_assert(offsetof(tpp_config_t, momentum_enabled) == 99, "tpp_config_t.momentum_enabled");
_Static_assert(offsetof(tpp_config_t, disable_while_typing) == 100, "tpp_config_t.disable_while_typing");
_Static_assert(offsetof(tpp_config_t, left_handed) == 101, "tpp_config_t.left_handed");
_Static_assert(offsetof(tpp_config_t, middle_button_emulation) == 102, "tpp_config_t.middle_button_emulation");
_Static_assert(offsetof(tpp_config_t, pinch_enabled) == 103, "tpp_config_t.pinch_enabled");

_Static_assert(sizeof(tpp_contact_t) == 72, "tpp_contact_t size");
_Static_assert(offsetof(tpp_contact_t, id) == 0, "tpp_contact_t.id");
_Static_assert(offsetof(tpp_contact_t, state) == 4, "tpp_contact_t.state");
_Static_assert(offsetof(tpp_contact_t, flags) == 8, "tpp_contact_t.flags");
_Static_assert(offsetof(tpp_contact_t, reserved) == 12, "tpp_contact_t.reserved");
_Static_assert(offsetof(tpp_contact_t, x_mm) == 16, "tpp_contact_t.x_mm");
_Static_assert(offsetof(tpp_contact_t, y_mm) == 24, "tpp_contact_t.y_mm");
_Static_assert(offsetof(tpp_contact_t, size) == 32, "tpp_contact_t.size");
_Static_assert(offsetof(tpp_contact_t, major_mm) == 40, "tpp_contact_t.major_mm");
_Static_assert(offsetof(tpp_contact_t, minor_mm) == 48, "tpp_contact_t.minor_mm");
_Static_assert(offsetof(tpp_contact_t, orientation_rad) == 56, "tpp_contact_t.orientation_rad");
_Static_assert(offsetof(tpp_contact_t, pressure) == 64, "tpp_contact_t.pressure");

_Static_assert(sizeof(tpp_telemetry_target_t) == 48, "tpp_telemetry_target_t size");
_Static_assert(offsetof(tpp_telemetry_target_t, contact_id) == 0, "tpp_telemetry_target_t.contact_id");
_Static_assert(offsetof(tpp_telemetry_target_t, reason) == 4, "tpp_telemetry_target_t.reason");
_Static_assert(offsetof(tpp_telemetry_target_t, wanted_flags) == 8, "tpp_telemetry_target_t.wanted_flags");
_Static_assert(offsetof(tpp_telemetry_target_t, reserved) == 12, "tpp_telemetry_target_t.reserved");
_Static_assert(offsetof(tpp_telemetry_target_t, x_mm) == 16, "tpp_telemetry_target_t.x_mm");
_Static_assert(offsetof(tpp_telemetry_target_t, y_mm) == 24, "tpp_telemetry_target_t.y_mm");
_Static_assert(offsetof(tpp_telemetry_target_t, touchdown_ns) == 32, "tpp_telemetry_target_t.touchdown_ns");
_Static_assert(offsetof(tpp_telemetry_target_t, deadline_ns) == 40, "tpp_telemetry_target_t.deadline_ns");

_Static_assert(sizeof(tpp_telemetry_demand_t) == 488, "tpp_telemetry_demand_t size");
_Static_assert(offsetof(tpp_telemetry_demand_t, count) == 0, "tpp_telemetry_demand_t.count");
_Static_assert(offsetof(tpp_telemetry_demand_t, reserved) == 4, "tpp_telemetry_demand_t.reserved");
_Static_assert(offsetof(tpp_telemetry_demand_t, targets) == 8, "tpp_telemetry_demand_t.targets");

_Static_assert(sizeof(tpp_contact_telemetry_t) == 48, "tpp_contact_telemetry_t size");
_Static_assert(offsetof(tpp_contact_telemetry_t, contact_id) == 0, "tpp_contact_telemetry_t.contact_id");
_Static_assert(offsetof(tpp_contact_telemetry_t, flags) == 4, "tpp_contact_telemetry_t.flags");
_Static_assert(offsetof(tpp_contact_telemetry_t, sample_time_ns) == 8, "tpp_contact_telemetry_t.sample_time_ns");
_Static_assert(offsetof(tpp_contact_telemetry_t, major_mm) == 16, "tpp_contact_telemetry_t.major_mm");
_Static_assert(offsetof(tpp_contact_telemetry_t, minor_mm) == 24, "tpp_contact_telemetry_t.minor_mm");
_Static_assert(offsetof(tpp_contact_telemetry_t, orientation_rad) == 32, "tpp_contact_telemetry_t.orientation_rad");
_Static_assert(offsetof(tpp_contact_telemetry_t, pressure) == 40, "tpp_contact_telemetry_t.pressure");

_Static_assert(sizeof(tpp_event_pointer_motion_t) == 16, "tpp_event_pointer_motion_t size");
_Static_assert(offsetof(tpp_event_pointer_motion_t, dx) == 0, "tpp_event_pointer_motion_t.dx");
_Static_assert(offsetof(tpp_event_pointer_motion_t, dy) == 8, "tpp_event_pointer_motion_t.dy");

_Static_assert(offsetof(tpp_event_button_t, code) == 0, "tpp_event_button_t.code");
_Static_assert(offsetof(tpp_event_button_t, pressed) == 4, "tpp_event_button_t.pressed");

_Static_assert(sizeof(tpp_event_scroll_t) == 24, "tpp_event_scroll_t size");
_Static_assert(offsetof(tpp_event_scroll_t, dx) == 0, "tpp_event_scroll_t.dx");
_Static_assert(offsetof(tpp_event_scroll_t, dy) == 8, "tpp_event_scroll_t.dy");
_Static_assert(offsetof(tpp_event_scroll_t, scroll_phase) == 16, "tpp_event_scroll_t.scroll_phase");
_Static_assert(offsetof(tpp_event_scroll_t, momentum_phase) == 20, "tpp_event_scroll_t.momentum_phase");

_Static_assert(offsetof(tpp_event_scroll_stop_t, reason) == 0, "tpp_event_scroll_stop_t.reason");
_Static_assert(offsetof(tpp_event_scroll_stop_t, horizontal) == 4, "tpp_event_scroll_stop_t.horizontal");
_Static_assert(offsetof(tpp_event_scroll_stop_t, vertical) == 5, "tpp_event_scroll_stop_t.vertical");

_Static_assert(offsetof(tpp_event_gesture_swipe_begin_t, fingers) == 0, "tpp_event_gesture_swipe_begin_t.fingers");

_Static_assert(sizeof(tpp_event_gesture_swipe_update_t) == 24, "tpp_event_gesture_swipe_update_t size");
_Static_assert(offsetof(tpp_event_gesture_swipe_update_t, dx_mm) == 0, "tpp_event_gesture_swipe_update_t.dx_mm");
_Static_assert(offsetof(tpp_event_gesture_swipe_update_t, dy_mm) == 8, "tpp_event_gesture_swipe_update_t.dy_mm");
_Static_assert(offsetof(tpp_event_gesture_swipe_update_t, fingers) == 16, "tpp_event_gesture_swipe_update_t.fingers");

_Static_assert(offsetof(tpp_event_gesture_swipe_end_t, fingers) == 0, "tpp_event_gesture_swipe_end_t.fingers");
_Static_assert(offsetof(tpp_event_gesture_swipe_end_t, cancelled) == 4, "tpp_event_gesture_swipe_end_t.cancelled");

_Static_assert(offsetof(tpp_event_gesture_pinch_begin_t, fingers) == 0, "tpp_event_gesture_pinch_begin_t.fingers");

_Static_assert(sizeof(tpp_event_gesture_pinch_update_t) == 40, "tpp_event_gesture_pinch_update_t size");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, dx_mm) == 0, "tpp_event_gesture_pinch_update_t.dx_mm");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, dy_mm) == 8, "tpp_event_gesture_pinch_update_t.dy_mm");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, scale) == 16, "tpp_event_gesture_pinch_update_t.scale");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, rotation_deg) == 24, "tpp_event_gesture_pinch_update_t.rotation_deg");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, fingers) == 32, "tpp_event_gesture_pinch_update_t.fingers");

_Static_assert(offsetof(tpp_event_gesture_pinch_end_t, fingers) == 0, "tpp_event_gesture_pinch_end_t.fingers");
_Static_assert(offsetof(tpp_event_gesture_pinch_end_t, cancelled) == 4, "tpp_event_gesture_pinch_end_t.cancelled");

_Static_assert(sizeof(tpp_event_data_t) == 40, "tpp_event_data_t size");
_Static_assert(sizeof(tpp_event_t) == 48, "tpp_event_t size");
_Static_assert(offsetof(tpp_event_t, type) == 0, "tpp_event_t.type");
_Static_assert(offsetof(tpp_event_t, reserved) == 4, "tpp_event_t.reserved");
_Static_assert(offsetof(tpp_event_t, data) == 8, "tpp_event_t.data");

_Static_assert(sizeof(tpp_event_batch_t) == 776, "tpp_event_batch_t size");
_Static_assert(offsetof(tpp_event_batch_t, count) == 0, "tpp_event_batch_t.count");
_Static_assert(offsetof(tpp_event_batch_t, overflow) == 4, "tpp_event_batch_t.overflow");
_Static_assert(offsetof(tpp_event_batch_t, need_vsync_tick) == 5, "tpp_event_batch_t.need_vsync_tick");
_Static_assert(offsetof(tpp_event_batch_t, reserved) == 6, "tpp_event_batch_t.reserved");
_Static_assert(offsetof(tpp_event_batch_t, events) == 8, "tpp_event_batch_t.events");

_Static_assert(sizeof(tpp_evdev_caps_t) == 68, "tpp_evdev_caps_t size");
_Static_assert(offsetof(tpp_evdev_caps_t, x_min) == 0, "tpp_evdev_caps_t.x_min");
_Static_assert(offsetof(tpp_evdev_caps_t, x_max) == 4, "tpp_evdev_caps_t.x_max");
_Static_assert(offsetof(tpp_evdev_caps_t, x_res) == 8, "tpp_evdev_caps_t.x_res");
_Static_assert(offsetof(tpp_evdev_caps_t, y_min) == 12, "tpp_evdev_caps_t.y_min");
_Static_assert(offsetof(tpp_evdev_caps_t, y_max) == 16, "tpp_evdev_caps_t.y_max");
_Static_assert(offsetof(tpp_evdev_caps_t, y_res) == 20, "tpp_evdev_caps_t.y_res");
_Static_assert(offsetof(tpp_evdev_caps_t, num_slots) == 24, "tpp_evdev_caps_t.num_slots");
_Static_assert(offsetof(tpp_evdev_caps_t, major_min) == 28, "tpp_evdev_caps_t.major_min");
_Static_assert(offsetof(tpp_evdev_caps_t, major_max) == 32, "tpp_evdev_caps_t.major_max");
_Static_assert(offsetof(tpp_evdev_caps_t, major_res) == 36, "tpp_evdev_caps_t.major_res");
_Static_assert(offsetof(tpp_evdev_caps_t, minor_min) == 40, "tpp_evdev_caps_t.minor_min");
_Static_assert(offsetof(tpp_evdev_caps_t, minor_max) == 44, "tpp_evdev_caps_t.minor_max");
_Static_assert(offsetof(tpp_evdev_caps_t, minor_res) == 48, "tpp_evdev_caps_t.minor_res");
_Static_assert(offsetof(tpp_evdev_caps_t, orientation_min) == 52, "tpp_evdev_caps_t.orientation_min");
_Static_assert(offsetof(tpp_evdev_caps_t, orientation_max) == 56, "tpp_evdev_caps_t.orientation_max");
_Static_assert(offsetof(tpp_evdev_caps_t, is_clickpad) == 60, "tpp_evdev_caps_t.is_clickpad");
_Static_assert(offsetof(tpp_evdev_caps_t, has_touch_major) == 61, "tpp_evdev_caps_t.has_touch_major");
_Static_assert(offsetof(tpp_evdev_caps_t, has_touch_minor) == 62, "tpp_evdev_caps_t.has_touch_minor");
_Static_assert(offsetof(tpp_evdev_caps_t, has_orientation) == 63, "tpp_evdev_caps_t.has_orientation");
_Static_assert(offsetof(tpp_evdev_caps_t, has_distance) == 64, "tpp_evdev_caps_t.has_distance");
_Static_assert(offsetof(tpp_evdev_caps_t, has_tool_type) == 65, "tpp_evdev_caps_t.has_tool_type");
_Static_assert(offsetof(tpp_evdev_caps_t, reserved) == 66, "tpp_evdev_caps_t.reserved");

_Static_assert(sizeof(tpp_evdev_slot_sync_t) == 32, "tpp_evdev_slot_sync_t size");
_Static_assert(sizeof(tpp_evdev_button_t) == 16, "tpp_evdev_button_t size");
_Static_assert(offsetof(tpp_evdev_button_t, t_ns) == 0, "tpp_evdev_button_t.t_ns");
_Static_assert(offsetof(tpp_evdev_button_t, code) == 8, "tpp_evdev_button_t.code");
_Static_assert(offsetof(tpp_evdev_button_t, pressed) == 12, "tpp_evdev_button_t.pressed");

_Static_assert(sizeof(tpp_evdev_frame_t) == 872, "tpp_evdev_frame_t size");
_Static_assert(offsetof(tpp_evdev_frame_t, ev_time_ns) == 0, "tpp_evdev_frame_t.ev_time_ns");
_Static_assert(offsetof(tpp_evdev_frame_t, n_contacts) == 8, "tpp_evdev_frame_t.n_contacts");
_Static_assert(offsetof(tpp_evdev_frame_t, n_buttons) == 12, "tpp_evdev_frame_t.n_buttons");
_Static_assert(offsetof(tpp_evdev_frame_t, syn_dropped) == 16, "tpp_evdev_frame_t.syn_dropped");
_Static_assert(offsetof(tpp_evdev_frame_t, reserved) == 17, "tpp_evdev_frame_t.reserved");
_Static_assert(offsetof(tpp_evdev_frame_t, contacts) == 24, "tpp_evdev_frame_t.contacts");
_Static_assert(offsetof(tpp_evdev_frame_t, buttons) == 744, "tpp_evdev_frame_t.buttons");

static tpp_evdev_caps_t sample_caps(void) {
    tpp_evdev_caps_t c;
    memset(&c, 0, sizeof(c));
    c.x_min = 0;
    c.x_max = 1200;
    c.x_res = 10;       /* 120.0 mm wide */
    c.y_min = 0;
    c.y_max = 800;
    c.y_res = 10;       /* 80.0 mm tall */
    c.num_slots = 5;
    c.major_min = 0;
    c.major_max = 400;
    c.major_res = 10;   /* typical_major = 100 => major=100 -> size=1.0, major_mm=10.0 */
    c.minor_min = 0;
    c.minor_max = 400;
    c.minor_res = 10;
    c.orientation_min = -90;
    c.orientation_max = 90;
    c.is_clickpad = true;
    c.has_touch_major = true;
    c.has_touch_minor = true;
    c.has_orientation = true;
    c.has_distance = true;
    c.has_tool_type = true;
    return c;
}

static void test_invalid_caps_and_device_info(void) {
    TPP_CHECK(tpp_evdev_decoder_create(NULL, NULL) == NULL);

    tpp_evdev_caps_t bad = sample_caps();
    bad.x_max = bad.x_min;
    TPP_CHECK(tpp_evdev_decoder_create(&bad, NULL) == NULL);

    tpp_evdev_caps_t caps = sample_caps();
    tpp_device_info_t info;
    tpp_evdev_caps_to_device_info(&caps, &info);
    TPP_CHECK_NEAR(info.width_mm, 120.0, 1e-6);
    TPP_CHECK_NEAR(info.height_mm, 80.0, 1e-6);
    TPP_CHECK_EQ_U64(info.lookback_ns, 0);
    TPP_CHECK(info.is_clickpad);
    TPP_CHECK_EQ_U64(info.x_counts, 1200);
    TPP_CHECK_EQ_U64(info.y_counts, 800);
}

static void test_device_info_override_and_validation(void) {
    tpp_evdev_caps_t caps = sample_caps();

    /* Non-zero axis minimums and zero kernel resolution still derive exact logical counts. */
    tpp_evdev_caps_t offset_caps = caps;
    offset_caps.x_min = -100;
    offset_caps.x_max = 1237;
    offset_caps.x_res = 0;
    offset_caps.y_min = 50;
    offset_caps.y_max = 926;
    offset_caps.y_res = 0;
    tpp_device_info_t offset_info;
    tpp_evdev_caps_to_device_info(&offset_caps, &offset_info);
    TPP_CHECK_NEAR(offset_info.width_mm, 100.0, 1e-6);
    TPP_CHECK_NEAR(offset_info.height_mm, 70.0, 1e-6);
    TPP_CHECK_EQ_U64(offset_info.x_counts, 1337);
    TPP_CHECK_EQ_U64(offset_info.y_counts, 876);

    tpp_device_info_t bad_dev = { .width_mm = 0.0, .height_mm = 75.0, .lookback_ns = 0, .is_clickpad = true };
    TPP_CHECK(tpp_evdev_decoder_create(&caps, &bad_dev) == NULL);

    bad_dev.width_mm = -10.0;
    TPP_CHECK(tpp_evdev_decoder_create(&caps, &bad_dev) == NULL);

    bad_dev.width_mm = 115.0;
    bad_dev.height_mm = 0.0;
    TPP_CHECK(tpp_evdev_decoder_create(&caps, &bad_dev) == NULL);

    bad_dev.height_mm = NAN;
    TPP_CHECK(tpp_evdev_decoder_create(&caps, &bad_dev) == NULL);

    bad_dev.height_mm = INFINITY;
    TPP_CHECK(tpp_evdev_decoder_create(&caps, &bad_dev) == NULL);

    bad_dev.width_mm = NAN;
    bad_dev.height_mm = 75.0;
    TPP_CHECK(tpp_evdev_decoder_create(&caps, &bad_dev) == NULL);

    /* Override non-zero kernel resolution (120 x 80 mm) with 115 x 75 mm. */
    tpp_device_info_t override_dev = {
        .width_mm = 115.0,
        .height_mm = 75.0,
        .lookback_ns = 0,
        .is_clickpad = true,
    };
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps, &override_dev);
    TPP_REQUIRE(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t = 1500000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 1, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, caps.x_max, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, caps.y_min, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 1, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 2, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, caps.x_min, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, caps.y_max, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));

    TPP_CHECK_EQ_I64(f.n_contacts, 2);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 115.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 75.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[1].x_mm, 0.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[1].y_mm, 0.0, 1e-6);
    tpp_evdev_decoder_destroy(dec);

    /* Override zero kernel resolution (would otherwise fall back to 100 x 70 mm) with 115 x 75 mm. */
    tpp_evdev_caps_t zero_res_caps = caps;
    zero_res_caps.x_res = 0;
    zero_res_caps.y_res = 0;

    tpp_evdev_decoder_t *dec_zero = tpp_evdev_decoder_create(&zero_res_caps, &override_dev);
    TPP_REQUIRE(dec_zero != NULL);

    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 3, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, zero_res_caps.x_max, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, zero_res_caps.y_min, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_SLOT, 1, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 4, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, zero_res_caps.x_min, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, zero_res_caps.y_max, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_SLOT, 2, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 5, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 600, t, &f);
    tpp_evdev_decoder_feed(dec_zero, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 400, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec_zero, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));

    TPP_CHECK_EQ_I64(f.n_contacts, 3);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 115.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 75.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[1].x_mm, 0.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[1].y_mm, 0.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[2].x_mm, 57.5, 1e-6);
    TPP_CHECK_NEAR(f.contacts[2].y_mm, 37.5, 1e-6);
    tpp_evdev_decoder_destroy(dec_zero);
}

static void test_slot_switching_and_y_flip(void) {
    tpp_evdev_caps_t caps = sample_caps();
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps, NULL);
    TPP_REQUIRE(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t1 = 1000000000ULL;

    /* Slot 0 lands at top-left raw (100, 0) -> (10 mm, 80 mm). */
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t1, &f));
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 42, t1, &f));
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 100, t1, &f));
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 0, t1, &f));
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOUCH_MAJOR, 60, t1, &f));
    /* Slot 1 lands at bottom-right raw (1200, 800) -> (120 mm, 0 mm). */
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 1, t1, &f));
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 43, t1, &f));
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 1200, t1, &f));
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 800, t1, &f));
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOUCH_MAJOR, 100, t1, &f));
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t1, &f));

    TPP_CHECK_EQ_I64(f.n_contacts, 2);
    TPP_CHECK(!f.syn_dropped);
    TPP_CHECK_EQ_U64(f.ev_time_ns, t1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 42);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 10.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 80.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].size, 0.6, 1e-6);

    TPP_CHECK_EQ_I64(f.contacts[1].id, 43);
    TPP_CHECK_EQ_I64(f.contacts[1].state, TPP_CONTACT_MAKE_TOUCH);
    TPP_CHECK_NEAR(f.contacts[1].x_mm, 120.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[1].y_mm, 0.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[1].size, 1.0, 1e-6);

    /* Next frame: slot 0 lifts, slot 1 moves and transitions MakeTouch -> Touching. */
    uint64_t t2 = t1 + 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t2, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, -1, t2, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 1, t2, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 600, t2, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t2, &f));

    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 43);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_TOUCHING);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 120.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 20.0, 1e-6);

    tpp_evdev_decoder_destroy(dec);
}

static void test_hover_and_palm_and_buttons(void) {
    tpp_evdev_caps_t caps = sample_caps();
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps, NULL);
    TPP_REQUIRE(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t = 2000000000ULL;

    /* Start hovering (distance > 0) -> StartInRange, then Hover. */
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 7, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 500, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 400, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_DISTANCE, 5, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_START_IN_RANGE);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_DISTANCE, 3, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_HOVER);

    /* Touch down (distance == 0) -> MakeTouch, then Touching. */
    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_DISTANCE, 0, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOUCH_MAJOR, 140, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOUCH_MINOR, 100, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_ORIENTATION, 45, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOOL_TYPE, TPP_MT_TOOL_PALM, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_KEY, TPP_BTN_LEFT, 1, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_TOUCHING);
    TPP_CHECK((f.contacts[0].flags & TPP_CONTACT_FW_PALM) != 0U);
    TPP_CHECK((f.contacts[0].flags & TPP_CONTACT_HAS_ELLIPSE) != 0U);
    TPP_CHECK((f.contacts[0].flags & TPP_CONTACT_HAS_ORIENTATION) != 0U);
    TPP_CHECK((f.contacts[0].flags & TPP_CONTACT_HAS_SIZE) != 0U);
    TPP_CHECK((f.contacts[0].flags & TPP_CONTACT_HAS_PRESSURE) == 0U);
    TPP_CHECK_NEAR(f.contacts[0].major_mm, 14.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].minor_mm, 10.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].size, 1.4, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].orientation_rad, 0.7853981633974483, 1e-6);
    TPP_CHECK_EQ_I64(f.n_buttons, 1);
    TPP_CHECK_EQ_U64(f.buttons[0].code, TPP_BTN_LEFT);
    TPP_CHECK(f.buttons[0].pressed);
    TPP_CHECK_EQ_U64(f.buttons[0].t_ns, t);

    tpp_evdev_decoder_destroy(dec);
}

static void test_syn_dropped_and_sync_slot(void) {
    tpp_evdev_caps_t caps = sample_caps();
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps, NULL);
    TPP_REQUIRE(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t = 3000000000ULL;

    /* Queue an event, then hit SYN_DROPPED and resync slot 2 directly. */
    tpp_evdev_decoder_feed(dec, TPP_EV_KEY, TPP_BTN_LEFT, 1, t, &f);
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_DROPPED, 0, t, &f));

    tpp_evdev_slot_sync_t s0 = { .tracking_id = -1, .tool_type = TPP_MT_TOOL_FINGER };
    tpp_evdev_slot_sync_t s2 = {
        .tracking_id = 99,
        .raw_x = 600,
        .raw_y = 200,
        .touch_major = 80,
        .touch_minor = 60,
        .orientation = 90,
        .distance = 0,
        .tool_type = TPP_MT_TOOL_FINGER,
    };
    tpp_evdev_decoder_sync_slot(dec, 0, &s0);
    tpp_evdev_decoder_sync_slot(dec, 2, &s2);
    tpp_evdev_decoder_set_current_slot(dec, 2);

    t += 7000000ULL;
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK(f.syn_dropped);
    TPP_CHECK_EQ_I64(f.n_buttons, 0);
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 99);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 60.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 60.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].size, 0.8, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].major_mm, 8.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].minor_mm, 6.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].orientation_rad, 0.0, 1e-6);

    /* Subsequent SYN_REPORT clears syn_dropped flag. */
    t += 7000000ULL;
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK(!f.syn_dropped);

    tpp_evdev_decoder_destroy(dec);
}

static void test_out_of_range_slot_does_not_corrupt_previous_slot(void) {
    tpp_evdev_caps_t caps = sample_caps();
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps, NULL);
    TPP_REQUIRE(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t = 4000000000ULL;

    /* Land contact 11 in slot 0 at (20 mm, 50 mm). */
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 11, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 200, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 300, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 11);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 20.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 50.0, 1e-6);

    /* Out-of-range ABS_MT_SLOT (>= num_slots) must not write into slot 0. */
    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, caps.num_slots, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, -1, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 999, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 700, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 11);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_TOUCHING);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 20.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 50.0, 1e-6);

    /* Negative slot via tpp_evdev_decoder_set_current_slot() must also ignore updates. */
    t += 7000000ULL;
    tpp_evdev_decoder_set_current_slot(dec, 0);
    tpp_evdev_decoder_set_current_slot(dec, -1);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 99, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 1100, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 100, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 11);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_TOUCHING);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 20.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 50.0, 1e-6);

    tpp_evdev_decoder_destroy(dec);
}

static void test_null_frame_out_advances_slot_phase(void) {
    tpp_evdev_caps_t caps = sample_caps();
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps, NULL);
    TPP_REQUIRE(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t = 5000000000ULL;

    /* Feed SYN_DROPPED, a landing contact, and a button, then commit with frame_out == NULL. */
    TPP_CHECK(!tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_DROPPED, 0, t, NULL));
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t, NULL);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 55, t, NULL);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 500, t, NULL);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 400, t, NULL);
    tpp_evdev_decoder_feed(dec, TPP_EV_KEY, TPP_BTN_LEFT, 1, t, NULL);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, NULL));

    /* Next SYN_REPORT with &f sees advanced TOUCHING state and cleared button/syn_dropped. */
    t += 7000000ULL;
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK(!f.syn_dropped);
    TPP_CHECK_EQ_I64(f.n_buttons, 0);
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 55);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_TOUCHING);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 50.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 40.0, 1e-6);

    tpp_evdev_decoder_destroy(dec);
}

static void test_hover_bounce_and_type_b_attribute_persistence(void) {
    tpp_evdev_caps_t caps = sample_caps();
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps, NULL);
    TPP_REQUIRE(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t = 6000000000ULL;

    /* MAKE_TOUCH -> TOUCHING -> START_IN_RANGE -> HOVER -> MAKE_TOUCH -> TOUCHING. */
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 10, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 400, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 400, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOUCH_MAJOR, 80, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);
    TPP_CHECK_NEAR(f.contacts[0].size, 0.8, 1e-6);

    t += 7000000ULL;
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_TOUCHING);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_DISTANCE, 4, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_START_IN_RANGE);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_DISTANCE, 2, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_HOVER);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_DISTANCE, 0, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);

    t += 7000000ULL;
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_TOUCHING);

    /* Palm flag persists across TRACKING_ID transitions until explicitly changed to finger. */
    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOOL_TYPE, TPP_MT_TOOL_PALM, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK((f.contacts[0].flags & TPP_CONTACT_FW_PALM) != 0U);
    TPP_CHECK_NEAR(f.contacts[0].size, 0.8, 1e-6);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, -1, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 0);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 20, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 20);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);
    TPP_CHECK((f.contacts[0].flags & TPP_CONTACT_FW_PALM) != 0U);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOOL_TYPE, TPP_MT_TOOL_FINGER, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK((f.contacts[0].flags & TPP_CONTACT_FW_PALM) == 0U);
    TPP_CHECK_NEAR(f.contacts[0].size, 0.8, 1e-6);

    /* sync_slot() with tracking_id < 0 still updates cached attributes for subsequent landings. */
    tpp_evdev_slot_sync_t cached = {
        .tracking_id = -1,
        .raw_x = 300,
        .raw_y = 200,
        .touch_major = 60,
        .touch_minor = 50,
        .orientation = 0,
        .distance = 0,
        .tool_type = TPP_MT_TOOL_FINGER,
    };
    tpp_evdev_decoder_sync_slot(dec, 0, &cached);
    tpp_evdev_decoder_set_current_slot(dec, 0);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 30, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 30);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 30.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 60.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].size, 0.6, 1e-6);

    tpp_evdev_decoder_destroy(dec);
}

static void test_decoder_boundary_limits_and_reset(void) {
    /* Button overflow (> TPP_EVDEV_MAX_BUTTON_EVENTS = 8) clamps cleanly to 8. */
    tpp_evdev_caps_t caps = sample_caps();
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps, NULL);
    TPP_REQUIRE(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t = 7000000000ULL;
    for (int i = 0; i < TPP_EVDEV_MAX_BUTTON_EVENTS + 4; i++) {
        uint16_t code = (i % 2 == 0) ? TPP_BTN_LEFT : TPP_BTN_RIGHT;
        int32_t val = (i % 2 == 0) ? 1 : 0;
        tpp_evdev_decoder_feed(dec, TPP_EV_KEY, code, val, t + (uint64_t)i, &f);
    }
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t + 100, &f));
    TPP_CHECK_EQ_I64(f.n_buttons, TPP_EVDEV_MAX_BUTTON_EVENTS);
    for (int i = 0; i < TPP_EVDEV_MAX_BUTTON_EVENTS; i++) {
        uint32_t expected_code = (i % 2 == 0) ? TPP_BTN_LEFT : TPP_BTN_RIGHT;
        bool expected_pressed = (i % 2 == 0);
        TPP_CHECK_EQ_U64(f.buttons[i].t_ns, t + (uint64_t)i);
        TPP_CHECK_EQ_U64(f.buttons[i].code, expected_code);
        TPP_CHECK(f.buttons[i].pressed == expected_pressed);
    }

    /* Reset clears active slots, pending buttons, syn_dropped, and resets cur_slot to 0. */
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 1, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 100, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 100, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 1, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 2, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 200, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 200, t, &f);
    tpp_evdev_decoder_set_current_slot(dec, -1);
    tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_DROPPED, 0, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_KEY, TPP_BTN_LEFT, 1, t, &f);

    tpp_evdev_decoder_reset(dec);

    /* Without ABS_MT_SLOT, updates must land in slot 0 after reset. */
    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 77, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 300, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 200, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK(!f.syn_dropped);
    TPP_CHECK_EQ_I64(f.n_buttons, 0);
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 77);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);
    TPP_CHECK_NEAR(f.contacts[0].x_mm, 30.0, 1e-6);
    TPP_CHECK_NEAR(f.contacts[0].y_mm, 60.0, 1e-6);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, -1, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 0);
    tpp_evdev_decoder_destroy(dec);

    /* Activating 12 slots (> TPP_MAX_CONTACTS = 10) still advances phases on slots 10..11. */
    tpp_evdev_caps_t caps12 = sample_caps();
    caps12.num_slots = 12;
    tpp_evdev_decoder_t *dec12 = tpp_evdev_decoder_create(&caps12, NULL);
    TPP_REQUIRE(dec12 != NULL);

    t += 7000000ULL;
    for (int32_t s = 0; s < 12; s++) {
        tpp_evdev_decoder_feed(dec12, TPP_EV_ABS, TPP_ABS_MT_SLOT, s, t, &f);
        tpp_evdev_decoder_feed(dec12, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 100 + s, t, &f);
        tpp_evdev_decoder_feed(dec12, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 50 * s, t, &f);
        tpp_evdev_decoder_feed(dec12, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 40 * s, t, &f);
    }
    TPP_CHECK(tpp_evdev_decoder_feed(dec12, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, TPP_MAX_CONTACTS);
    for (int32_t i = 0; i < TPP_MAX_CONTACTS; i++) {
        TPP_CHECK_EQ_I64(f.contacts[i].id, 100 + i);
        TPP_CHECK_EQ_I64(f.contacts[i].state, TPP_CONTACT_MAKE_TOUCH);
    }

    t += 7000000ULL;
    for (int32_t s = 0; s < 6; s++) {
        tpp_evdev_decoder_feed(dec12, TPP_EV_ABS, TPP_ABS_MT_SLOT, s, t, &f);
        tpp_evdev_decoder_feed(dec12, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, -1, t, &f);
    }
    TPP_CHECK(tpp_evdev_decoder_feed(dec12, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 6);
    for (int32_t i = 0; i < 6; i++) {
        TPP_CHECK_EQ_I64(f.contacts[i].id, 106 + i);
        TPP_CHECK_EQ_I64(f.contacts[i].state, TPP_CONTACT_TOUCHING);
    }
    tpp_evdev_decoder_destroy(dec12);

    /* major_res == 0 sets only HAS_SIZE (not HAS_ELLIPSE), using 0.25 * (major_max - major_min). */
    tpp_evdev_caps_t major_caps = sample_caps();
    major_caps.major_res = 0;
    major_caps.major_min = -1000000000;
    major_caps.major_max = 2000000000; /* 3e9 exceeds INT32_MAX; typical_major = 750000000.0 */
    tpp_evdev_decoder_t *dec_major = tpp_evdev_decoder_create(&major_caps, NULL);
    TPP_REQUIRE(dec_major != NULL);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec_major, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t, &f);
    tpp_evdev_decoder_feed(dec_major, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 1, t, &f);
    tpp_evdev_decoder_feed(dec_major, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 600, t, &f);
    tpp_evdev_decoder_feed(dec_major, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 400, t, &f);
    tpp_evdev_decoder_feed(dec_major, TPP_EV_ABS, TPP_ABS_MT_TOUCH_MAJOR, 750000000, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec_major, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK((f.contacts[0].flags & TPP_CONTACT_HAS_SIZE) != 0U);
    TPP_CHECK((f.contacts[0].flags & TPP_CONTACT_HAS_ELLIPSE) == 0U);
    TPP_CHECK_NEAR(f.contacts[0].size, 1.0, 1e-6);
    tpp_evdev_decoder_destroy(dec_major);

    /* num_slots <= 0 defaults to TPP_EVDEV_DEFAULT_SLOTS (5). */
    const int32_t nonpositive_slots[2] = { 0, -3 };
    for (size_t i = 0; i < 2; i++) {
        tpp_evdev_caps_t zero_slots = sample_caps();
        zero_slots.num_slots = nonpositive_slots[i];
        tpp_evdev_decoder_t *dec_def = tpp_evdev_decoder_create(&zero_slots, NULL);
        TPP_REQUIRE(dec_def != NULL);

        t += 7000000ULL;
        tpp_evdev_decoder_feed(dec_def, TPP_EV_ABS, TPP_ABS_MT_SLOT, TPP_EVDEV_DEFAULT_SLOTS - 1, t, &f);
        tpp_evdev_decoder_feed(dec_def, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 40, t, &f);
        tpp_evdev_decoder_feed(dec_def, TPP_EV_ABS, TPP_ABS_MT_SLOT, TPP_EVDEV_DEFAULT_SLOTS, t, &f);
        tpp_evdev_decoder_feed(dec_def, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 41, t, &f);
        TPP_CHECK(tpp_evdev_decoder_feed(dec_def, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
        TPP_CHECK_EQ_I64(f.n_contacts, 1);
        TPP_CHECK_EQ_I64(f.contacts[0].id, 40);
        tpp_evdev_decoder_destroy(dec_def);
    }

    /* num_slots > TPP_EVDEV_MAX_SLOTS (16) clamps to 16. */
    tpp_evdev_caps_t big_slots = sample_caps();
    big_slots.num_slots = 32;
    tpp_evdev_decoder_t *dec_max = tpp_evdev_decoder_create(&big_slots, NULL);
    TPP_REQUIRE(dec_max != NULL);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec_max, TPP_EV_ABS, TPP_ABS_MT_SLOT, TPP_EVDEV_MAX_SLOTS - 1, t, &f);
    tpp_evdev_decoder_feed(dec_max, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 50, t, &f);
    tpp_evdev_decoder_feed(dec_max, TPP_EV_ABS, TPP_ABS_MT_SLOT, TPP_EVDEV_MAX_SLOTS, t, &f);
    tpp_evdev_decoder_feed(dec_max, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 51, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec_max, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].id, 50);
    tpp_evdev_decoder_destroy(dec_max);
}

#ifdef __linux__
static void set_linux_bit(uint8_t *bits, size_t nbytes, unsigned int bit) {
    size_t idx = bit / 8U;
    if (idx < nbytes) {
        bits[idx] |= (uint8_t)(1U << (bit % 8U));
    }
}

static void clear_linux_bit(uint8_t *bits, size_t nbytes, unsigned int bit) {
    size_t idx = bit / 8U;
    if (idx < nbytes) {
        bits[idx] &= (uint8_t)~(1U << (bit % 8U));
    }
}

static tpp_evdev_linux_probe_t sample_linux_probe(void) {
    tpp_evdev_linux_probe_t p;
    memset(&p, 0, sizeof(p));
    set_linux_bit(p.ev_bits, sizeof(p.ev_bits), EV_ABS);
    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_MT_SLOT);
    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_MT_TRACKING_ID);
    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_MT_POSITION_X);
    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_MT_POSITION_Y);
    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_MT_TOUCH_MAJOR);
    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_MT_TOUCH_MINOR);
    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_MT_ORIENTATION);
    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_MT_DISTANCE);
    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_MT_TOOL_TYPE);
    set_linux_bit(p.prop_bits, sizeof(p.prop_bits), INPUT_PROP_BUTTONPAD);

    p.mt_x.minimum = 0;
    p.mt_x.maximum = 1200;
    p.mt_x.resolution = 10;

    p.mt_y.minimum = 0;
    p.mt_y.maximum = 800;
    p.mt_y.resolution = 10;

    p.mt_slot.minimum = 0;
    p.mt_slot.maximum = 4;

    p.mt_major.minimum = 0;
    p.mt_major.maximum = 400;
    p.mt_major.resolution = 10;

    p.mt_minor.minimum = 0;
    p.mt_minor.maximum = 300;
    p.mt_minor.resolution = 10;

    p.mt_orientation.minimum = -90;
    p.mt_orientation.maximum = 90;
    return p;
}
#endif

static void test_linux_helper_invalid_fd(void) {
#ifdef __linux__
    tpp_evdev_caps_t caps = sample_caps();
    tpp_device_info_t info;
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps, NULL);
    TPP_REQUIRE(dec != NULL);

    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_fd(-1, &caps, &info), -EINVAL);
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_fd(-1, &caps, NULL), -EINVAL);
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_fd(0, NULL, &info), -EINVAL);
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_fd(-1, NULL, NULL), -EINVAL);

    TPP_CHECK_EQ_I64(tpp_evdev_sync_from_fd(-1, &caps, dec), -EINVAL);
    TPP_CHECK_EQ_I64(tpp_evdev_sync_from_fd(0, NULL, dec), -EINVAL);
    TPP_CHECK_EQ_I64(tpp_evdev_sync_from_fd(0, &caps, NULL), -EINVAL);

    TPP_CHECK_EQ_I64(tpp_evdev_set_monotonic_clock(-1), -EINVAL);

    tpp_evdev_decoder_destroy(dec);
#endif
}

static void test_linux_probe_capability_parsing(void) {
#ifdef __linux__
    tpp_evdev_linux_probe_t valid = sample_linux_probe();
    tpp_evdev_caps_t sentinel;
    memset(&sentinel, 0x5A, sizeof(sentinel));
    tpp_evdev_caps_t out = sentinel;
    tpp_device_info_t dev;

    /* NULL argument guards. */
    TPP_CHECK(!tpp_evdev_linux_has_mt_touchpad_bits(NULL));
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(NULL, &out, &dev), -EINVAL);
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&valid, NULL, &dev), -EINVAL);
    TPP_CHECK(memcmp(&out, &sentinel, sizeof(out)) == 0);

    /* Missing EV_ABS rejects with -ENOTSUP and leaves caps_out untouched. */
    tpp_evdev_linux_probe_t p = valid;
    clear_linux_bit(p.ev_bits, sizeof(p.ev_bits), EV_ABS);
    TPP_CHECK(!tpp_evdev_linux_has_mt_touchpad_bits(&p));
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, &dev), -ENOTSUP);
    TPP_CHECK(memcmp(&out, &sentinel, sizeof(out)) == 0);

    /* Missing each required ABS_MT_* bit rejects with -ENOTSUP without mutating caps_out. */
    const unsigned int req_bits[4] = {
        ABS_MT_SLOT,
        ABS_MT_TRACKING_ID,
        ABS_MT_POSITION_X,
        ABS_MT_POSITION_Y,
    };
    for (size_t i = 0; i < 4; i++) {
        p = valid;
        clear_linux_bit(p.abs_bits, sizeof(p.abs_bits), req_bits[i]);
        TPP_CHECK(!tpp_evdev_linux_has_mt_touchpad_bits(&p));
        TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, &dev), -ENOTSUP);
        TPP_CHECK(memcmp(&out, &sentinel, sizeof(out)) == 0);
    }

    /* INPUT_PROP_DIRECT touchscreen rejects with -ENOTSUP without mutating caps_out. */
    p = valid;
    set_linux_bit(p.prop_bits, sizeof(p.prop_bits), INPUT_PROP_DIRECT);
    TPP_CHECK(!tpp_evdev_linux_has_mt_touchpad_bits(&p));
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, &dev), -ENOTSUP);
    TPP_CHECK(memcmp(&out, &sentinel, sizeof(out)) == 0);

    /* Degenerate X and Y ranges reject with -ENOTSUP without mutating caps_out. */
    p = valid;
    p.mt_x.maximum = p.mt_x.minimum;
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, &dev), -ENOTSUP);
    TPP_CHECK(memcmp(&out, &sentinel, sizeof(out)) == 0);

    p = valid;
    p.mt_x.maximum = p.mt_x.minimum - 1;
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, &dev), -ENOTSUP);
    TPP_CHECK(memcmp(&out, &sentinel, sizeof(out)) == 0);

    p = valid;
    p.mt_y.maximum = p.mt_y.minimum;
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, &dev), -ENOTSUP);
    TPP_CHECK(memcmp(&out, &sentinel, sizeof(out)) == 0);

    p = valid;
    p.mt_y.maximum = p.mt_y.minimum - 5;
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, &dev), -ENOTSUP);
    TPP_CHECK(memcmp(&out, &sentinel, sizeof(out)) == 0);

    /* Full valid buttonpad probe populates caps_out and dev_out, and works with dev_out == NULL. */
    TPP_CHECK(tpp_evdev_linux_has_mt_touchpad_bits(&valid));
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&valid, &out, &dev), 0);
    TPP_CHECK_EQ_I64(out.x_min, 0);
    TPP_CHECK_EQ_I64(out.x_max, 1200);
    TPP_CHECK_EQ_I64(out.x_res, 10);
    TPP_CHECK_EQ_I64(out.y_min, 0);
    TPP_CHECK_EQ_I64(out.y_max, 800);
    TPP_CHECK_EQ_I64(out.y_res, 10);
    TPP_CHECK_EQ_I64(out.num_slots, 5);
    TPP_CHECK_EQ_I64(out.major_min, 0);
    TPP_CHECK_EQ_I64(out.major_max, 400);
    TPP_CHECK_EQ_I64(out.major_res, 10);
    TPP_CHECK_EQ_I64(out.minor_min, 0);
    TPP_CHECK_EQ_I64(out.minor_max, 300);
    TPP_CHECK_EQ_I64(out.minor_res, 10);
    TPP_CHECK_EQ_I64(out.orientation_min, -90);
    TPP_CHECK_EQ_I64(out.orientation_max, 90);
    TPP_CHECK(out.is_clickpad);
    TPP_CHECK(out.has_touch_major);
    TPP_CHECK(out.has_touch_minor);
    TPP_CHECK(out.has_orientation);
    TPP_CHECK(out.has_distance);
    TPP_CHECK(out.has_tool_type);
    TPP_CHECK_NEAR(dev.width_mm, 120.0, 1e-6);
    TPP_CHECK_NEAR(dev.height_mm, 80.0, 1e-6);
    TPP_CHECK(dev.is_clickpad);

    tpp_evdev_caps_t out_no_dev;
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&valid, &out_no_dev, NULL), 0);
    TPP_CHECK(memcmp(&out, &out_no_dev, sizeof(out)) == 0);

    /* Zero mt_x/mt_y resolution falls back to positive st_x/st_y only when ABS_X/ABS_Y is set. */
    p = valid;
    p.mt_x.resolution = 0;
    p.mt_y.resolution = 0;
    p.st_x.resolution = 12;
    p.st_y.resolution = 15;
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, &dev), 0);
    TPP_CHECK_EQ_I64(out.x_res, 0);
    TPP_CHECK_EQ_I64(out.y_res, 0);

    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_X);
    set_linux_bit(p.abs_bits, sizeof(p.abs_bits), ABS_Y);
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, &dev), 0);
    TPP_CHECK_EQ_I64(out.x_res, 12);
    TPP_CHECK_EQ_I64(out.y_res, 15);
    TPP_CHECK_NEAR(dev.width_mm, 100.0, 1e-6);
    TPP_CHECK_NEAR(dev.height_mm, 800.0 / 15.0, 1e-6);

    /* Parser ignores negative st_x and st_y fallback resolutions. */
    p.st_x.resolution = -12;
    p.st_y.resolution = -15;
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, &dev), 0);
    TPP_CHECK_EQ_I64(out.x_res, 0);
    TPP_CHECK_EQ_I64(out.y_res, 0);

    /* Slot span overflow, inverted range, and negative range handling. */
    p = valid;
    p.mt_slot.minimum = 0;
    p.mt_slot.maximum = INT32_MAX;
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, NULL), 0);
    TPP_CHECK_EQ_I64(out.num_slots, TPP_EVDEV_MAX_SLOTS);

    p = valid;
    p.mt_slot.minimum = 4;
    p.mt_slot.maximum = 1;
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, NULL), 0);
    TPP_CHECK_EQ_I64(out.num_slots, TPP_EVDEV_DEFAULT_SLOTS);

    p = valid;
    p.mt_slot.minimum = -10;
    p.mt_slot.maximum = -5;
    TPP_CHECK_EQ_I64(tpp_evdev_caps_from_linux_probe(&p, &out, NULL), 0);
    TPP_CHECK_EQ_I64(out.num_slots, TPP_EVDEV_DEFAULT_SLOTS);
#endif
}

int main(void) {
    TPP_RUN_TEST(test_invalid_caps_and_device_info);
    TPP_RUN_TEST(test_device_info_override_and_validation);
    TPP_RUN_TEST(test_slot_switching_and_y_flip);
    TPP_RUN_TEST(test_hover_and_palm_and_buttons);
    TPP_RUN_TEST(test_syn_dropped_and_sync_slot);
    TPP_RUN_TEST(test_out_of_range_slot_does_not_corrupt_previous_slot);
    TPP_RUN_TEST(test_null_frame_out_advances_slot_phase);
    TPP_RUN_TEST(test_hover_bounce_and_type_b_attribute_persistence);
    TPP_RUN_TEST(test_decoder_boundary_limits_and_reset);
    TPP_RUN_TEST(test_linux_helper_invalid_fd);
    TPP_RUN_TEST(test_linux_probe_capability_parsing);
    return tpp_test_finish();
}
