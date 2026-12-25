#include <math.h>
#include <stddef.h>
#include <string.h>

#include "tpp_test.h"
#include "touchpadphysics-evdev.h"
#include "touchpadphysics-evdev-linux.h"

/* ABI layout assertions shared with Rust bindings and trace replay tooling. */
_Static_assert(sizeof(tpp_device_info_t) == 32, "tpp_device_info_t size");
_Static_assert(offsetof(tpp_device_info_t, width_mm) == 0, "tpp_device_info_t.width_mm");
_Static_assert(offsetof(tpp_device_info_t, height_mm) == 8, "tpp_device_info_t.height_mm");
_Static_assert(offsetof(tpp_device_info_t, lookback_ns) == 16, "tpp_device_info_t.lookback_ns");
_Static_assert(offsetof(tpp_device_info_t, is_buttonpad) == 24, "tpp_device_info_t.is_buttonpad");

_Static_assert(sizeof(tpp_config_t) == 40, "tpp_config_t size");
_Static_assert(offsetof(tpp_config_t, pointer_scale) == 0, "tpp_config_t.pointer_scale");
_Static_assert(offsetof(tpp_config_t, scroll_scale) == 8, "tpp_config_t.scroll_scale");
_Static_assert(offsetof(tpp_config_t, dwt_timeout_s) == 16, "tpp_config_t.dwt_timeout_s");
_Static_assert(offsetof(tpp_config_t, tap_drag_timeout_s) == 24, "tpp_config_t.tap_drag_timeout_s");
_Static_assert(offsetof(tpp_config_t, natural_scroll) == 32, "tpp_config_t.natural_scroll");
_Static_assert(offsetof(tpp_config_t, tap_to_click) == 33, "tpp_config_t.tap_to_click");
_Static_assert(offsetof(tpp_config_t, tap_drag) == 34, "tpp_config_t.tap_drag");
_Static_assert(offsetof(tpp_config_t, momentum_enabled) == 35, "tpp_config_t.momentum_enabled");
_Static_assert(offsetof(tpp_config_t, disable_while_typing) == 36, "tpp_config_t.disable_while_typing");

_Static_assert(sizeof(tpp_contact_t) == 32, "tpp_contact_t size");
_Static_assert(offsetof(tpp_contact_t, id) == 0, "tpp_contact_t.id");
_Static_assert(offsetof(tpp_contact_t, state) == 4, "tpp_contact_t.state");
_Static_assert(offsetof(tpp_contact_t, x_mm) == 8, "tpp_contact_t.x_mm");
_Static_assert(offsetof(tpp_contact_t, y_mm) == 16, "tpp_contact_t.y_mm");
_Static_assert(offsetof(tpp_contact_t, size) == 24, "tpp_contact_t.size");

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

_Static_assert(sizeof(tpp_event_data_t) == 24, "tpp_event_data_t size");
_Static_assert(sizeof(tpp_event_t) == 32, "tpp_event_t size");
_Static_assert(offsetof(tpp_event_t, type) == 0, "tpp_event_t.type");
_Static_assert(offsetof(tpp_event_t, reserved) == 4, "tpp_event_t.reserved");
_Static_assert(offsetof(tpp_event_t, data) == 8, "tpp_event_t.data");

_Static_assert(sizeof(tpp_event_batch_t) == 520, "tpp_event_batch_t size");
_Static_assert(offsetof(tpp_event_batch_t, count) == 0, "tpp_event_batch_t.count");
_Static_assert(offsetof(tpp_event_batch_t, overflow) == 4, "tpp_event_batch_t.overflow");
_Static_assert(offsetof(tpp_event_batch_t, need_vsync_tick) == 5, "tpp_event_batch_t.need_vsync_tick");
_Static_assert(offsetof(tpp_event_batch_t, reserved) == 6, "tpp_event_batch_t.reserved");
_Static_assert(offsetof(tpp_event_batch_t, events) == 8, "tpp_event_batch_t.events");

_Static_assert(sizeof(tpp_evdev_caps_t) == 44, "tpp_evdev_caps_t size");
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
_Static_assert(offsetof(tpp_evdev_caps_t, is_buttonpad) == 40, "tpp_evdev_caps_t.is_buttonpad");
_Static_assert(offsetof(tpp_evdev_caps_t, has_touch_major) == 41, "tpp_evdev_caps_t.has_touch_major");
_Static_assert(offsetof(tpp_evdev_caps_t, has_distance) == 42, "tpp_evdev_caps_t.has_distance");
_Static_assert(offsetof(tpp_evdev_caps_t, has_tool_type) == 43, "tpp_evdev_caps_t.has_tool_type");

_Static_assert(sizeof(tpp_evdev_button_t) == 16, "tpp_evdev_button_t size");
_Static_assert(offsetof(tpp_evdev_button_t, t_ns) == 0, "tpp_evdev_button_t.t_ns");
_Static_assert(offsetof(tpp_evdev_button_t, code) == 8, "tpp_evdev_button_t.code");
_Static_assert(offsetof(tpp_evdev_button_t, pressed) == 12, "tpp_evdev_button_t.pressed");

_Static_assert(sizeof(tpp_evdev_frame_t) == 472, "tpp_evdev_frame_t size");
_Static_assert(offsetof(tpp_evdev_frame_t, ev_time_ns) == 0, "tpp_evdev_frame_t.ev_time_ns");
_Static_assert(offsetof(tpp_evdev_frame_t, n_contacts) == 8, "tpp_evdev_frame_t.n_contacts");
_Static_assert(offsetof(tpp_evdev_frame_t, n_buttons) == 12, "tpp_evdev_frame_t.n_buttons");
_Static_assert(offsetof(tpp_evdev_frame_t, syn_dropped) == 16, "tpp_evdev_frame_t.syn_dropped");
_Static_assert(offsetof(tpp_evdev_frame_t, reserved) == 17, "tpp_evdev_frame_t.reserved");
_Static_assert(offsetof(tpp_evdev_frame_t, contacts) == 24, "tpp_evdev_frame_t.contacts");
_Static_assert(offsetof(tpp_evdev_frame_t, buttons) == 344, "tpp_evdev_frame_t.buttons");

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
    c.major_res = 10;   /* typical_major = 100 => major=100 -> size=1.0 */
    c.is_buttonpad = true;
    c.has_touch_major = true;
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
    TPP_CHECK(info.is_buttonpad);
}

static void test_device_info_override_and_validation(void) {
    tpp_evdev_caps_t caps = sample_caps();
    tpp_device_info_t bad_dev = { .width_mm = 0.0, .height_mm = 75.0, .lookback_ns = 0, .is_buttonpad = true };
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
        .is_buttonpad = true,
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
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOOL_TYPE, TPP_MT_TOOL_PALM, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_KEY, TPP_BTN_LEFT, 1, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_EQ_I64(f.n_contacts, 1);
    TPP_CHECK_EQ_I64(f.contacts[0].state, TPP_CONTACT_TOUCHING);
    TPP_CHECK(f.contacts[0].size >= 9.9);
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

    tpp_evdev_decoder_sync_slot(dec, 0, -1, 0, 0, 0, 0, TPP_MT_TOOL_FINGER);
    tpp_evdev_decoder_sync_slot(dec, 2, 99, 600, 200, 80, 0, TPP_MT_TOOL_FINGER);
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
    TPP_CHECK(f.contacts[0].size >= 9.9);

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
    TPP_CHECK(f.contacts[0].size >= 9.9);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOOL_TYPE, TPP_MT_TOOL_FINGER, t, &f);
    TPP_CHECK(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    TPP_CHECK_NEAR(f.contacts[0].size, 0.8, 1e-6);

    /* sync_slot() with tracking_id < 0 still updates cached attributes for subsequent landings. */
    tpp_evdev_decoder_sync_slot(dec, 0, -1, 300, 200, 60, 0, TPP_MT_TOOL_FINGER);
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

static void test_linux_helper_invalid_fd(void) {
#ifdef __linux__
    tpp_evdev_caps_t caps;
    tpp_device_info_t info;
    TPP_CHECK(tpp_evdev_caps_from_fd(-1, &caps, &info) < 0);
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
    TPP_RUN_TEST(test_linux_helper_invalid_fd);
    return tpp_test_finish();
}
