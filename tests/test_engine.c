/* Public C11 API and Wayland contract tests against libtouchpadphysics.so. */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "touchpadphysics.h"
#include "tpp_test.h"

static tpp_engine_t *create_default_engine(bool is_buttonpad, const tpp_config_t *cfg) {
    tpp_device_info_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.width_mm = 120.0;
    dev.height_mm = 80.0;
    dev.lookback_ns = 0;
    dev.is_buttonpad = is_buttonpad;
    return tpp_engine_create(&dev, cfg);
}

static tpp_actions_t tick_vsync_at(tpp_engine_t *eng, uint64_t present_ns) {
    tpp_actions_t out;
    tpp_tick_vsync(eng, present_ns, present_ns, &out);
    return out;
}

static tpp_actions_t push_btn_at(tpp_engine_t *eng, uint64_t t_ns, uint32_t code, bool down) {
    tpp_actions_t out;
    tpp_push_button(eng, t_ns, code, down, &out);
    return out;
}

static void test_create_validation_and_defaults(void) {
    TPP_CHECK(tpp_engine_create(NULL, NULL) == NULL);

    const double bad_dims[4][2] = {
        { 0.0, 80.0 },
        { 120.0, 0.0 },
        { -5.0, 80.0 },
        { NAN, 80.0 },
    };
    for (int i = 0; i < 4; i++) {
        tpp_device_info_t bad = { bad_dims[i][0], bad_dims[i][1], 0, true };
        TPP_CHECK(tpp_engine_create(&bad, NULL) == NULL);
    }

    tpp_config_t cfg;
    tpp_config_default(&cfg);
    TPP_CHECK_NEAR(cfg.pointer_scale, 1.0, 1e-9);
    TPP_CHECK_NEAR(cfg.scroll_scale, 1.0, 1e-9);
    TPP_CHECK_NEAR(cfg.dwt_timeout_s, 0.300, 1e-9);
    TPP_CHECK_NEAR(cfg.tap_drag_timeout_s, 0.200, 1e-9);
    TPP_CHECK(cfg.natural_scroll && cfg.tap_to_click && cfg.tap_drag);
    TPP_CHECK(cfg.momentum_enabled && cfg.disable_while_typing);

    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);
    TPP_CHECK(!tpp_need_vsync_tick(eng));
    tpp_engine_destroy(eng);
}

typedef struct {
    double sum_x;
    double sum_y;
    int both_frames;
} diagonal_result_t;

static diagonal_result_t run_diagonal_scroll(bool natural) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.natural_scroll = natural;

    tpp_engine_t *eng = create_default_engine(true, &cfg);
    diagonal_result_t r = { 0.0, 0.0, 0 };
    if (!eng) {
        TPP_CHECK(eng != NULL);
        return r;
    }

    uint64_t t0 = 1000000000ULL;
    uint64_t next_s = t0;
    uint64_t next_v = t0 + 11000000ULL;
    int k = 0;

    for (int f = 0; f < 25; f++) {
        while (next_s <= next_v) {
            double x = 30.0 + k * 0.9;
            double y = 15.0 + k * 0.9;
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, st, x, y, 0.6),
                tpp_make_contact(2, st, x + 16.0, y, 0.6),
            };
            tpp_push_contacts(eng, next_s, next_s, cs, 2);
            k++;
            next_s += sensor_dt;
        }
        tpp_actions_t act = tick_vsync_at(eng, next_v);
        r.sum_x += act.scroll_dx;
        r.sum_y += act.scroll_dy;
        if (act.scroll_dx != 0.0 && act.scroll_dy != 0.0) {
            r.both_frames++;
        }
        next_v += vsync_dt;
    }

    tpp_engine_destroy(eng);
    return r;
}

static void test_wayland_2d_scroll_signs_and_natural_toggle(void) {
    diagonal_result_t nat = run_diagonal_scroll(true);
    diagonal_result_t cls = run_diagonal_scroll(false);

    /* Natural scroll: fingers UP (+y_mm) reveal lower content (+scroll_dy);
     * fingers RIGHT (+x_mm) reveal left content (-scroll_dx).
     */
    TPP_CHECK(nat.sum_y > 80.0 && nat.sum_x < -80.0);
    TPP_CHECK(nat.both_frames >= 8);
    TPP_CHECK(cls.sum_y < -80.0 && cls.sum_x > 80.0);
    TPP_CHECK(cls.both_frames >= 8);
    TPP_CHECK_NEAR(nat.sum_y + cls.sum_y, 0.0, 1e-6);
    TPP_CHECK_NEAR(nat.sum_x + cls.sum_x, 0.0, 1e-6);
}

static void test_per_axis_scroll_stop_and_momentum_coast(void) {
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);

    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;
    const uint64_t t0 = 1000000000ULL;
    const double v_mm_s = 180.0;

    typedef struct {
        uint64_t ts;
        int n;
        tpp_contact_t cs[2];
    } ev_t;
    ev_t events[17];
    for (int k = 0; k < 16; k++) {
        uint64_t ts = t0 + (uint64_t)k * sensor_dt;
        double y = 10.0 + v_mm_s * ((double)(ts - t0) / 1e9);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        events[k].ts = ts;
        events[k].n = 2;
        events[k].cs[0] = tpp_make_contact(10, st, 55.0, y, 0.6);
        events[k].cs[1] = tpp_make_contact(11, st, 73.0, y, 0.6);
    }
    events[16].ts = t0 + 16ULL * sensor_dt;
    events[16].n = 0;

    int ev_i = 0;
    uint64_t next_v = t0 + 13000000ULL;
    int stop_x_count = 0;
    int stop_y_count = 0;
    bool saw_mom_began = false;
    bool saw_mom_ended = false;
    bool saw_idle = false;

    for (int iter = 0; iter < 100; iter++) {
        while (ev_i < 17 && events[ev_i].ts <= next_v) {
            tpp_push_contacts(eng, events[ev_i].ts, events[ev_i].ts,
                              events[ev_i].n > 0 ? events[ev_i].cs : NULL, events[ev_i].n);
            ev_i++;
        }
        tpp_actions_t act = tick_vsync_at(eng, next_v);
        if (act.scroll_stop_x) stop_x_count++;
        if (act.scroll_stop_y) stop_y_count++;

        if (act.momentum_phase == TPP_PHASE_BEGAN) {
            saw_mom_began = true;
            TPP_CHECK(!act.scroll_stop_x && !act.scroll_stop_y);
        }
        if (act.momentum_phase == TPP_PHASE_CHANGED) {
            TPP_CHECK(!act.scroll_stop_x && !act.scroll_stop_y);
        }
        if (act.momentum_phase == TPP_PHASE_ENDED) {
            saw_mom_ended = true;
            TPP_CHECK(act.scroll_stop_y && !act.scroll_stop_x);
        }

        if (ev_i >= 17 && !act.need_vsync_tick) {
            saw_idle = true;
            break;
        }
        next_v += vsync_dt;
    }

    TPP_CHECK(saw_mom_began && saw_mom_ended && saw_idle);
    TPP_CHECK_EQ_I64(stop_y_count, 1);
    TPP_CHECK_EQ_I64(stop_x_count, 0);
    tpp_engine_destroy(eng);
}

static uint64_t start_momentum_flick(tpp_engine_t *eng, uint64_t t0, bool diagonal) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    typedef struct {
        uint64_t ts;
        int n;
        tpp_contact_t cs[2];
    } ev_t;
    ev_t events[16];
    for (int k = 0; k < 15; k++) {
        uint64_t ts = t0 + (uint64_t)k * sensor_dt;
        double d = 180.0 * ((double)(ts - t0) / 1e9);
        double x = diagonal ? (30.0 + d) : 55.0;
        double y = 10.0 + d;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        events[k].ts = ts;
        events[k].n = 2;
        events[k].cs[0] = tpp_make_contact(1, st, x, y, 0.6);
        events[k].cs[1] = tpp_make_contact(2, st, x + 18.0, y, 0.6);
    }
    uint64_t t_lift = t0 + 15ULL * sensor_dt;
    events[15].ts = t_lift;
    events[15].n = 0;

    int ev_i = 0;
    uint64_t v = t0 + 12000000ULL;
    tpp_actions_t act;
    memset(&act, 0, sizeof(act));

    while (ev_i < 16 || v < t_lift + 40000000ULL) {
        while (ev_i < 16 && events[ev_i].ts <= v) {
            tpp_push_contacts(eng, events[ev_i].ts, events[ev_i].ts,
                              events[ev_i].n > 0 ? events[ev_i].cs : NULL, events[ev_i].n);
            ev_i++;
        }
        act = tick_vsync_at(eng, v);
        v += vsync_dt;
    }
    TPP_CHECK(act.need_vsync_tick && act.scroll_dy > 0.0);
    return v;
}

static void test_momentum_caught_and_modifier_and_focus_cancel(void) {
    /* 1. Finger touchdown catches active momentum -> momentum_caught + vertical stop only. */
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);
    uint64_t v = start_momentum_flick(eng, 1000000000ULL, false);
    uint64_t t_catch = v + 60000000ULL;
    tpp_contact_t c_catch = tpp_make_contact(9, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.6);
    tpp_push_contacts(eng, t_catch, t_catch, &c_catch, 1);
    tpp_actions_t act = tick_vsync_at(eng, t_catch + 15000000ULL);
    TPP_CHECK(act.momentum_caught);
    TPP_CHECK_EQ_U64(act.momentum_phase, TPP_PHASE_CANCELLED);
    TPP_CHECK(act.scroll_stop_y && !act.scroll_stop_x);
    tpp_engine_destroy(eng);

    /* 2. Modifier press cancels active 2D momentum immediately with both stops. */
    tpp_engine_t *eng2 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng2 != NULL);
    uint64_t v2 = start_momentum_flick(eng2, 2000000000ULL, true);
    tpp_actions_t act_mod;
    tpp_notify_keyboard(eng2, v2, true, true, &act_mod);
    TPP_CHECK_EQ_U64(act_mod.momentum_phase, TPP_PHASE_CANCELLED);
    TPP_CHECK(act_mod.scroll_stop_x && act_mod.scroll_stop_y);
    TPP_CHECK(!act_mod.need_vsync_tick);
    tpp_engine_destroy(eng2);

    /* 3. Focus change cancels active vertical momentum immediately with scroll_stop_y. */
    tpp_engine_t *eng3 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng3 != NULL);
    uint64_t v3 = start_momentum_flick(eng3, 3000000000ULL, false);
    tpp_actions_t act_foc;
    tpp_notify_focus_changed(eng3, v3, &act_foc);
    TPP_CHECK_EQ_U64(act_foc.momentum_phase, TPP_PHASE_CANCELLED);
    TPP_CHECK(act_foc.scroll_stop_y && !act_foc.scroll_stop_x);
    TPP_CHECK(!act_foc.need_vsync_tick);
    tpp_engine_destroy(eng3);
}

static void test_three_finger_gesture_retains_count_on_end(void) {
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);

    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;
    const uint64_t t0 = 1000000000ULL;

    for (int k = 0; k < 12; k++) {
        uint64_t ts = t0 + (uint64_t)k * sensor_dt;
        double dx = k * 1.5;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[3] = {
            tpp_make_contact(1, st, 40.0 + dx, 40.0, 0.6),
            tpp_make_contact(2, st, 58.0 + dx, 40.0, 0.6),
            tpp_make_contact(3, st, 76.0 + dx, 40.0, 0.6),
        };
        tpp_push_contacts(eng, ts, ts, cs, 3);
    }
    tpp_push_contacts(eng, t0 + 12ULL * sensor_dt, t0 + 12ULL * sensor_dt, NULL, 0);

    bool saw_began = false;
    bool saw_changed = false;
    bool saw_ended = false;
    double sum_dx = 0.0;
    uint64_t v = t0 + 12000000ULL;

    for (int i = 0; i < 12; i++) {
        tpp_actions_t act = tick_vsync_at(eng, v);
        if (act.gesture_phase == TPP_PHASE_BEGAN) {
            saw_began = true;
            TPP_CHECK_EQ_I64(act.gesture_fingers, 3);
        } else if (act.gesture_phase == TPP_PHASE_CHANGED) {
            saw_changed = true;
            TPP_CHECK_EQ_I64(act.gesture_fingers, 3);
        } else if (act.gesture_phase == TPP_PHASE_ENDED) {
            saw_ended = true;
            TPP_CHECK_EQ_I64(act.gesture_fingers, 3);
        }
        sum_dx += act.gesture_dx_mm;
        v += vsync_dt;
    }

    TPP_CHECK(saw_began && saw_changed && saw_ended);
    TPP_CHECK(sum_dx > 10.0);
    tpp_engine_destroy(eng);
}

static void test_immediate_clickfinger_flush(void) {
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);
    uint64_t t0 = 1000000000ULL;

    /* 2 fingers + BTN_LEFT immediately -> BTN_RIGHT with zero VSync tick needed. */
    tpp_contact_t cs2[2] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 68.0, 40.0, 0.6),
    };
    tpp_push_contacts(eng, t0, t0, cs2, 2);
    tpp_actions_t act_dn = push_btn_at(eng, t0, TPP_BTN_LEFT, true);
    TPP_CHECK_EQ_U64(act_dn.btn_code, TPP_BTN_RIGHT);
    TPP_CHECK_EQ_U64(act_dn.btn_action, TPP_BTN_PRESS);

    /* Lift one finger before switch release -> still releases BTN_RIGHT. */
    tpp_contact_t cs1 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 50.0, 40.0, 0.6);
    tpp_push_contacts(eng, t0 + 20000000ULL, t0 + 20000000ULL, &cs1, 1);
    tpp_actions_t act_up = push_btn_at(eng, t0 + 20000000ULL, TPP_BTN_LEFT, false);
    TPP_CHECK_EQ_U64(act_up.btn_code, TPP_BTN_RIGHT);
    TPP_CHECK_EQ_U64(act_up.btn_action, TPP_BTN_RELEASE);

    /* Wide palm pair (> 65 mm) + BTN_LEFT -> routes to BTN_LEFT, not BTN_RIGHT. */
    uint64_t t1 = 2000000000ULL;
    tpp_contact_t cs_palm[2] = {
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 5.0, 25.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 85.0, 45.0, 0.6),
    };
    tpp_push_contacts(eng, t1, t1, cs_palm, 2);
    tpp_actions_t act_palm = push_btn_at(eng, t1, TPP_BTN_LEFT, true);
    TPP_CHECK_EQ_U64(act_palm.btn_code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_U64(act_palm.btn_action, TPP_BTN_PRESS);
    push_btn_at(eng, t1 + 10000000ULL, TPP_BTN_LEFT, false);
    tpp_engine_destroy(eng);
}

static void test_vsync_resampling_smoothness_141_to_60(void) {
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);

    const uint64_t sensor_dt = 7080000ULL; /* 141.2 Hz */
    const uint64_t vsync_dt = 16682000ULL; /* 59.94 Hz */
    const uint64_t t0 = 1000000000ULL;
    const double v_mm_s = 120.0;

    uint64_t next_s = t0;
    uint64_t next_v = t0 + 11000000ULL;
    int k = 0;
    double deltas[40];

    for (int f = 0; f < 40; f++) {
        while (next_s <= next_v) {
            double y = 10.0 + v_mm_s * ((double)(next_s - t0) / 1e9);
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, st, 55.0, y, 0.6),
                tpp_make_contact(2, st, 73.0, y, 0.6),
            };
            tpp_push_contacts(eng, next_s, next_s, cs, 2);
            k++;
            next_s += sensor_dt;
        }
        tpp_actions_t act = tick_vsync_at(eng, next_v);
        deltas[f] = act.scroll_dy;
        next_v += vsync_dt;
    }

    double max_rel = 0.0;
    for (int i = 6; i < 40; i++) {
        TPP_CHECK(deltas[i] > 0.0);
        if (i > 6) {
            double denom = (deltas[i - 1] > 1e-6) ? deltas[i - 1] : 1e-6;
            double rel = fabs(deltas[i] - deltas[i - 1]) / denom * 100.0;
            if (rel > max_rel) max_rel = rel;
        }
    }
    TPP_CHECK(max_rel < 6.0);
    tpp_engine_destroy(eng);
}

static void check_n_finger_tap(tpp_engine_t *eng,
                               uint64_t t_base,
                               int n_fingers,
                               uint32_t expected_btn) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    for (int k = 0; k < 4; k++) {
        tpp_contact_t cs[3];
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        for (int i = 0; i < n_fingers; i++) {
            cs[i] = tpp_make_contact(100 + i, st, 40.0 + i * 16.0, 40.0, 0.6);
        }
        uint64_t ts = t_base + (uint64_t)k * sensor_dt;
        tpp_push_contacts(eng, ts, ts, cs, n_fingers);
    }
    tpp_push_contacts(eng, t_base + 4ULL * sensor_dt, t_base + 4ULL * sensor_dt, NULL, 0);

    uint32_t got_code = 0;
    uint32_t got_action = TPP_BTN_NONE;
    for (int f = 1; f < 6; f++) {
        tpp_actions_t act = tick_vsync_at(eng, t_base + (uint64_t)f * vsync_dt);
        if (act.btn_action != TPP_BTN_NONE) {
            got_code = act.btn_code;
            got_action = act.btn_action;
        }
    }
    TPP_CHECK_EQ_U64(got_code, expected_btn);
    TPP_CHECK_EQ_U64(got_action, TPP_BTN_TAP);
}

static void test_tap_to_click_and_tap_drag(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1. With tap_drag=false: 1L, 2R, 3M all emit TPP_BTN_TAP cleanly. */
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.tap_drag = false;
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    check_n_finger_tap(eng, 1000000000ULL, 1, TPP_BTN_LEFT);
    check_n_finger_tap(eng, 2000000000ULL, 2, TPP_BTN_RIGHT);
    check_n_finger_tap(eng, 3000000000ULL, 3, TPP_BTN_MIDDLE);
    tpp_engine_destroy(eng);

    /* 2. With tap_drag=true: single 1-finger tap presses on lift and releases on timeout. */
    tpp_engine_t *eng2 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng2 != NULL);
    uint64_t t0 = 1000000000ULL;
    for (int k = 0; k < 3; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, 60.0, 40.0, 0.6);
        uint64_t ts = t0 + (uint64_t)k * sensor_dt;
        tpp_push_contacts(eng2, ts, ts, &c, 1);
    }
    tpp_push_contacts(eng2, t0 + 3ULL * sensor_dt, t0 + 3ULL * sensor_dt, NULL, 0);

    uint32_t ev_codes[4];
    uint32_t ev_actions[4];
    int n_ev = 0;
    bool disarmed = false;
    for (int f = 1; f < 25; f++) {
        tpp_actions_t act = tick_vsync_at(eng2, t0 + (uint64_t)f * vsync_dt);
        if (act.btn_action != TPP_BTN_NONE && n_ev < 4) {
            ev_codes[n_ev] = act.btn_code;
            ev_actions[n_ev] = act.btn_action;
            n_ev++;
        }
        if (n_ev >= 2 && !act.need_vsync_tick) {
            disarmed = true;
            break;
        }
    }
    TPP_CHECK_EQ_I64(n_ev, 2);
    if (n_ev == 2) {
        TPP_CHECK_EQ_U64(ev_codes[0], TPP_BTN_LEFT);
        TPP_CHECK_EQ_U64(ev_actions[0], TPP_BTN_PRESS);
        TPP_CHECK_EQ_U64(ev_codes[1], TPP_BTN_LEFT);
        TPP_CHECK_EQ_U64(ev_actions[1], TPP_BTN_RELEASE);
    }
    TPP_CHECK(disarmed);

    /* 3. Double-tap-and-hold: holds BTN_LEFT during drag and releases on lift. */
    uint64_t t1 = 5000000000ULL;
    for (int k = 0; k < 3; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(2, st, 50.0, 40.0, 0.6);
        uint64_t ts = t1 + (uint64_t)k * sensor_dt;
        tpp_push_contacts(eng2, ts, ts, &c, 1);
    }
    tpp_push_contacts(eng2, t1 + 3ULL * sensor_dt, t1 + 3ULL * sensor_dt, NULL, 0);

    uint64_t v = t1 + vsync_dt;
    bool saw_press = false;
    for (int i = 0; i < 4; i++) {
        tpp_actions_t act = tick_vsync_at(eng2, v);
        if (act.btn_code == TPP_BTN_LEFT && act.btn_action == TPP_BTN_PRESS) {
            saw_press = true;
        }
        v += vsync_dt;
    }
    TPP_CHECK(saw_press);

    uint64_t t_retouch = t1 + 3ULL * sensor_dt + 80000000ULL;
    double drag_ptr_x = 0.0;
    for (int k = 0; k < 15; k++) {
        uint64_t ts = t_retouch + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(3, st, 50.0 + k * 1.2, 40.0, 0.6);
        tpp_push_contacts(eng2, ts, ts, &c, 1);
        while (v <= ts + vsync_dt) {
            tpp_actions_t act = tick_vsync_at(eng2, v);
            TPP_CHECK_EQ_U64(act.btn_action, TPP_BTN_NONE);
            drag_ptr_x += act.ptr_dx;
            v += vsync_dt;
        }
    }
    TPP_CHECK(drag_ptr_x > 20.0);

    uint64_t t_drag_lift = t_retouch + 15ULL * sensor_dt;
    tpp_push_contacts(eng2, t_drag_lift, t_drag_lift, NULL, 0);
    bool saw_release = false;
    for (int i = 0; i < 5; i++) {
        tpp_actions_t act = tick_vsync_at(eng2, v);
        if (act.btn_code == TPP_BTN_LEFT && act.btn_action == TPP_BTN_RELEASE) {
            saw_release = true;
        }
        v += vsync_dt;
    }
    TPP_CHECK(saw_release);
    tpp_engine_destroy(eng2);
}

static void test_disable_while_typing(void) {
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);

    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;
    const uint64_t t0 = 1000000000ULL;

    /* Non-modifier keypress arms DWT for 300 ms. */
    tpp_actions_t kact;
    tpp_notify_keyboard(eng, t0, false, false, &kact);

    /* Touch arriving at +50 ms (inside 300 ms DWT window) emits zero motion and zero tap. */
    uint64_t t_brush = t0 + 50000000ULL;
    uint64_t v = t_brush + vsync_dt;
    double moved = 0.0;
    for (int k = 0; k < 12; k++) {
        uint64_t ts = t_brush + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, 50.0 + k * 1.5, 40.0, 0.6);
        tpp_push_contacts(eng, ts, ts, &c, 1);
        while (v <= ts + vsync_dt) {
            tpp_actions_t act = tick_vsync_at(eng, v);
            moved += fabs(act.ptr_dx) + fabs(act.ptr_dy);
            TPP_CHECK_EQ_U64(act.btn_action, TPP_BTN_NONE);
            v += vsync_dt;
        }
    }
    tpp_push_contacts(eng, t_brush + 12ULL * sensor_dt, t_brush + 12ULL * sensor_dt, NULL, 0);
    for (int i = 0; i < 3; i++) {
        tpp_actions_t act = tick_vsync_at(eng, v);
        TPP_CHECK_EQ_U64(act.btn_action, TPP_BTN_NONE);
        v += vsync_dt;
    }
    TPP_CHECK(moved == 0.0);

    /* After 450 ms (> 300 ms DWT window), a new touch tracks normally even if a key arrives mid-stroke. */
    uint64_t t_ok = t0 + 450000000ULL;
    v = t_ok + vsync_dt;
    double moved_after = 0.0;
    for (int k = 0; k < 12; k++) {
        uint64_t ts = t_ok + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(2, st, 50.0 + k * 1.5, 40.0, 0.6);
        tpp_push_contacts(eng, ts, ts, &c, 1);
        if (k == 6) {
            tpp_notify_keyboard(eng, ts, false, false, &kact);
        }
        while (v <= ts + vsync_dt) {
            tpp_actions_t act = tick_vsync_at(eng, v);
            moved_after += fabs(act.ptr_dx);
            v += vsync_dt;
        }
    }
    TPP_CHECK(moved_after > 20.0);
    tpp_engine_destroy(eng);
}

int main(void) {
    TPP_RUN_TEST(test_create_validation_and_defaults);
    TPP_RUN_TEST(test_wayland_2d_scroll_signs_and_natural_toggle);
    TPP_RUN_TEST(test_per_axis_scroll_stop_and_momentum_coast);
    TPP_RUN_TEST(test_momentum_caught_and_modifier_and_focus_cancel);
    TPP_RUN_TEST(test_three_finger_gesture_retains_count_on_end);
    TPP_RUN_TEST(test_immediate_clickfinger_flush);
    TPP_RUN_TEST(test_vsync_resampling_smoothness_141_to_60);
    TPP_RUN_TEST(test_tap_to_click_and_tap_drag);
    TPP_RUN_TEST(test_disable_while_typing);
    return tpp_test_finish();
}
