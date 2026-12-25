#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "touchpadphysics.h"
#include "touchpadphysics-evdev.h"
#include "touchpadphysics-evdev-linux.h"

/* ABI layout assertions shared with Rust bindings and Python ctypes tests. */
_Static_assert(sizeof(tpp_contact_t) == 32, "tpp_contact_t size");
_Static_assert(offsetof(tpp_contact_t, id) == 0, "tpp_contact_t.id");
_Static_assert(offsetof(tpp_contact_t, state) == 4, "tpp_contact_t.state");
_Static_assert(offsetof(tpp_contact_t, x_mm) == 8, "tpp_contact_t.x_mm");
_Static_assert(offsetof(tpp_contact_t, y_mm) == 16, "tpp_contact_t.y_mm");
_Static_assert(offsetof(tpp_contact_t, size) == 24, "tpp_contact_t.size");

_Static_assert(offsetof(tpp_actions_t, ptr_dx) == 0, "tpp_actions_t.ptr_dx");
_Static_assert(offsetof(tpp_actions_t, ptr_dy) == 8, "tpp_actions_t.ptr_dy");
_Static_assert(offsetof(tpp_actions_t, scroll_dx) == 16, "tpp_actions_t.scroll_dx");
_Static_assert(offsetof(tpp_actions_t, scroll_dy) == 24, "tpp_actions_t.scroll_dy");
_Static_assert(offsetof(tpp_actions_t, gesture_dx_mm) == 32, "tpp_actions_t.gesture_dx_mm");
_Static_assert(offsetof(tpp_actions_t, gesture_dy_mm) == 40, "tpp_actions_t.gesture_dy_mm");
_Static_assert(offsetof(tpp_actions_t, btn_code) == 48, "tpp_actions_t.btn_code");
_Static_assert(offsetof(tpp_actions_t, btn_action) == 52, "tpp_actions_t.btn_action");
_Static_assert(offsetof(tpp_actions_t, scroll_phase) == 56, "tpp_actions_t.scroll_phase");
_Static_assert(offsetof(tpp_actions_t, momentum_phase) == 60, "tpp_actions_t.momentum_phase");
_Static_assert(offsetof(tpp_actions_t, gesture_phase) == 64, "tpp_actions_t.gesture_phase");
_Static_assert(offsetof(tpp_actions_t, gesture_fingers) == 68, "tpp_actions_t.gesture_fingers");
_Static_assert(offsetof(tpp_actions_t, scroll_stop_x) == 72, "tpp_actions_t.scroll_stop_x");
_Static_assert(offsetof(tpp_actions_t, scroll_stop_y) == 73, "tpp_actions_t.scroll_stop_y");
_Static_assert(offsetof(tpp_actions_t, momentum_caught) == 74, "tpp_actions_t.momentum_caught");
_Static_assert(offsetof(tpp_actions_t, need_vsync_tick) == 75, "tpp_actions_t.need_vsync_tick");

static bool near(double a, double b, double eps) {
    return fabs(a - b) <= eps;
}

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
    assert(tpp_evdev_decoder_create(NULL) == NULL);

    tpp_evdev_caps_t bad = sample_caps();
    bad.x_max = bad.x_min;
    assert(tpp_evdev_decoder_create(&bad) == NULL);

    tpp_evdev_caps_t caps = sample_caps();
    tpp_device_info_t info;
    tpp_evdev_caps_to_device_info(&caps, &info);
    assert(near(info.width_mm, 120.0, 1e-6));
    assert(near(info.height_mm, 80.0, 1e-6));
    assert(info.lookback_ns == 0);
    assert(info.is_buttonpad == true);
}

static void test_slot_switching_and_y_flip(void) {
    tpp_evdev_caps_t caps = sample_caps();
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps);
    assert(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t1 = 1000000000ULL;

    /* Slot 0 lands at top-left raw (100, 0) -> (10 mm, 80 mm). */
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t1, &f));
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 42, t1, &f));
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 100, t1, &f));
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 0, t1, &f));
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOUCH_MAJOR, 60, t1, &f));
    /* Slot 1 lands at bottom-right raw (1200, 800) -> (120 mm, 0 mm). */
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 1, t1, &f));
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 43, t1, &f));
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 1200, t1, &f));
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 800, t1, &f));
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOUCH_MAJOR, 100, t1, &f));
    assert(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t1, &f));

    assert(f.n_contacts == 2);
    assert(!f.syn_dropped);
    assert(f.ev_time_ns == t1 && f.hw_t_ns == t1);
    assert(f.contacts[0].id == 42 && f.contacts[0].state == TPP_CONTACT_MAKE_TOUCH);
    assert(near(f.contacts[0].x_mm, 10.0, 1e-6));
    assert(near(f.contacts[0].y_mm, 80.0, 1e-6));
    assert(near(f.contacts[0].size, 0.6, 1e-6));

    assert(f.contacts[1].id == 43 && f.contacts[1].state == TPP_CONTACT_MAKE_TOUCH);
    assert(near(f.contacts[1].x_mm, 120.0, 1e-6));
    assert(near(f.contacts[1].y_mm, 0.0, 1e-6));
    assert(near(f.contacts[1].size, 1.0, 1e-6));

    /* Next frame: slot 0 lifts, slot 1 moves and transitions MakeTouch -> Touching. */
    uint64_t t2 = t1 + 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t2, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, -1, t2, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 1, t2, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 600, t2, &f);
    assert(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t2, &f));

    assert(f.n_contacts == 1);
    assert(f.contacts[0].id == 43 && f.contacts[0].state == TPP_CONTACT_TOUCHING);
    assert(near(f.contacts[0].x_mm, 120.0, 1e-6));
    assert(near(f.contacts[0].y_mm, 20.0, 1e-6));

    tpp_evdev_decoder_destroy(dec);
}

static void test_hover_and_palm_and_buttons(void) {
    tpp_evdev_caps_t caps = sample_caps();
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps);
    assert(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t = 2000000000ULL;

    /* Start hovering (distance > 0) -> StartInRange, then Hover. */
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_SLOT, 0, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TRACKING_ID, 7, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_X, 500, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_POSITION_Y, 400, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_DISTANCE, 5, t, &f);
    assert(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    assert(f.n_contacts == 1 && f.contacts[0].state == TPP_CONTACT_START_IN_RANGE);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_DISTANCE, 3, t, &f);
    assert(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    assert(f.n_contacts == 1 && f.contacts[0].state == TPP_CONTACT_HOVER);

    /* Touch down (distance == 0) -> MakeTouch, then Touching. */
    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_DISTANCE, 0, t, &f);
    assert(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    assert(f.n_contacts == 1 && f.contacts[0].state == TPP_CONTACT_MAKE_TOUCH);

    t += 7000000ULL;
    tpp_evdev_decoder_feed(dec, TPP_EV_ABS, TPP_ABS_MT_TOOL_TYPE, TPP_MT_TOOL_PALM, t, &f);
    tpp_evdev_decoder_feed(dec, TPP_EV_KEY, TPP_BTN_LEFT, 1, t, &f);
    assert(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    assert(f.n_contacts == 1 && f.contacts[0].state == TPP_CONTACT_TOUCHING);
    assert(f.contacts[0].size >= 9.9);
    assert(f.n_buttons == 1);
    assert(f.buttons[0].code == TPP_BTN_LEFT && f.buttons[0].down == true && f.buttons[0].t_ns == t);

    tpp_evdev_decoder_destroy(dec);
}

static void test_syn_dropped_and_sync_slot(void) {
    tpp_evdev_caps_t caps = sample_caps();
    tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps);
    assert(dec != NULL);

    tpp_evdev_frame_t f;
    uint64_t t = 3000000000ULL;

    /* Queue an event, then hit SYN_DROPPED and resync slot 2 directly. */
    tpp_evdev_decoder_feed(dec, TPP_EV_KEY, TPP_BTN_LEFT, 1, t, &f);
    assert(!tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_DROPPED, 0, t, &f));

    tpp_evdev_decoder_sync_slot(dec, 0, -1, 0, 0, 0, 0, TPP_MT_TOOL_FINGER);
    tpp_evdev_decoder_sync_slot(dec, 2, 99, 600, 200, 80, 0, TPP_MT_TOOL_FINGER);
    tpp_evdev_decoder_set_current_slot(dec, 2);

    t += 7000000ULL;
    assert(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    assert(f.syn_dropped == true);
    assert(f.n_buttons == 0);
    assert(f.n_contacts == 1);
    assert(f.contacts[0].id == 99 && f.contacts[0].state == TPP_CONTACT_MAKE_TOUCH);
    assert(near(f.contacts[0].x_mm, 60.0, 1e-6));
    assert(near(f.contacts[0].y_mm, 60.0, 1e-6));
    assert(near(f.contacts[0].size, 0.8, 1e-6));

    /* Subsequent SYN_REPORT clears syn_dropped flag. */
    t += 7000000ULL;
    assert(tpp_evdev_decoder_feed(dec, TPP_EV_SYN, TPP_SYN_REPORT, 0, t, &f));
    assert(f.syn_dropped == false);

    tpp_evdev_decoder_destroy(dec);
}

static void test_linux_helper_invalid_fd(void) {
#ifdef __linux__
    tpp_evdev_caps_t caps;
    tpp_device_info_t info;
    assert(tpp_evdev_caps_from_fd(-1, &caps, &info) < 0);
#endif
}

int main(void) {
    test_invalid_caps_and_device_info();
    test_slot_switching_and_y_flip();
    test_hover_and_palm_and_buttons();
    test_syn_dropped_and_sync_slot();
    test_linux_helper_invalid_fd();
    printf("[PASS] All evdev decoder and ABI layout tests passed.\n");
    return 0;
}
