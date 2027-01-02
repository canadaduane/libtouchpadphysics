/* Public C11 API and Wayland contract tests against libtouchpadphysics.so. */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "touchpadphysics.h"
#include "touchpadphysics-log-fmt.h"
#include "touchpadphysics-tuning.h"
#include "tpp_test.h"

static double quantize_mm(double v_mm, double steps_per_mm) {
    return floor(v_mm * steps_per_mm + 0.5) / steps_per_mm;
}

static tpp_engine_t *create_default_engine(bool is_clickpad, const tpp_config_t *cfg) {
    tpp_device_info_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.width_mm = 120.0;
    dev.height_mm = 80.0;
    dev.lookback_ns = 0;
    dev.is_clickpad = is_clickpad;
    return tpp_engine_create(&dev, cfg);
}

static uint32_t drain_engine_logs_no_drop_at(tpp_engine_t *eng,
                                             tpp_log_record_t recs[TPP_LOG_RING_CAPACITY],
                                             const char *file,
                                             int line) {
    uint32_t dropped = 99U;
    uint32_t n = tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, &dropped);
    if (dropped != 0U) {
        fprintf(stderr, "%s:%d: FAIL: dropped == %" PRIu32 ", expected 0\n",
                file, line, dropped);
        tpp_test_record_fail();
    }
    return n;
}
#define drain_engine_logs_no_drop(eng, recs) \
    drain_engine_logs_no_drop_at((eng), (recs), __FILE__, __LINE__)

static void batch_check_scroll_phases(const tpp_event_batch_t *b) {
    for (uint32_t i = 0; i < b->count; i++) {
        if (b->events[i].type == TPP_EVENT_SCROLL) {
            TPP_CHECK(b->events[i].data.scroll.scroll_phase <= TPP_PHASE_ENDED);
            TPP_CHECK(b->events[i].data.scroll.momentum_phase <= TPP_PHASE_ENDED);
        }
    }
}

static tpp_event_batch_t tick_vsync_at(tpp_engine_t *eng, uint64_t present_ns) {
    tpp_event_batch_t out;
    bool need = tpp_tick_vsync(eng, present_ns, present_ns, &out);
    TPP_CHECK(need == out.need_vsync_tick);
    TPP_CHECK(!out.overflow);
    batch_check_scroll_phases(&out);
    return out;
}

static tpp_event_batch_t push_btn_at(tpp_engine_t *eng, uint64_t t_ns, uint32_t code, bool pressed) {
    tpp_event_batch_t out;
    bool need = tpp_push_button(eng, t_ns, code, pressed, &out);
    TPP_CHECK(need == out.need_vsync_tick);
    TPP_CHECK(!out.overflow);
    batch_check_scroll_phases(&out);
    return out;
}

static void batch_sum_pointer(const tpp_event_batch_t *b, double *dx, double *dy) {
    double sx = 0.0;
    double sy = 0.0;
    for (uint32_t i = 0; i < b->count; i++) {
        if (b->events[i].type == TPP_EVENT_POINTER_MOTION) {
            sx += b->events[i].data.pointer_motion.dx;
            sy += b->events[i].data.pointer_motion.dy;
        }
    }
    if (dx) *dx = sx;
    if (dy) *dy = sy;
}

static void batch_sum_scroll(const tpp_event_batch_t *b, double *dx, double *dy) {
    double sx = 0.0;
    double sy = 0.0;
    for (uint32_t i = 0; i < b->count; i++) {
        if (b->events[i].type == TPP_EVENT_SCROLL) {
            sx += b->events[i].data.scroll.dx;
            sy += b->events[i].data.scroll.dy;
        }
    }
    if (dx) *dx = sx;
    if (dy) *dy = sy;
}

static int batch_find_event(const tpp_event_batch_t *b, tpp_event_type_t type) {
    for (uint32_t i = 0; i < b->count; i++) {
        if (b->events[i].type == (uint32_t)type) {
            return (int)i;
        }
    }
    return -1;
}

static const tpp_event_scroll_stop_t *batch_find_scroll_stop(const tpp_event_batch_t *b) {
    int idx = batch_find_event(b, TPP_EVENT_SCROLL_STOP);
    return (idx >= 0) ? &b->events[idx].data.scroll_stop : NULL;
}

static int batch_count_type(const tpp_event_batch_t *b, tpp_event_type_t type) {
    int count = 0;
    for (uint32_t i = 0; i < b->count; i++) {
        if (b->events[i].type == (uint32_t)type) {
            count++;
        }
    }
    return count;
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
        tpp_device_info_t bad = {
            .width_mm = bad_dims[i][0],
            .height_mm = bad_dims[i][1],
            .lookback_ns = 0,
            .is_clickpad = true,
        };
        TPP_CHECK(tpp_engine_create(&bad, NULL) == NULL);
    }

    const double bad_fw[4] = { -0.01, TPP_MAX_FIRMWARE_DEADBAND_MM + 0.01, NAN, INFINITY };
    for (int i = 0; i < 4; i++) {
        tpp_device_info_t bad = {
            .width_mm = 120.0,
            .height_mm = 80.0,
            .firmware_deadband_mm = bad_fw[i],
        };
        TPP_CHECK(tpp_engine_create(&bad, NULL) == NULL);
    }

    tpp_config_t cfg;
    tpp_config_default(&cfg);
    TPP_CHECK_NEAR(cfg.pointer_scale, 1.0, 1e-9);
    TPP_CHECK_NEAR(cfg.scroll_scale, 1.0, 1e-9);
    TPP_CHECK_NEAR(cfg.dwt_timeout_s, 0.300, 1e-9);
    TPP_CHECK_NEAR(cfg.tap_drag_timeout_s, 0.180, 1e-9);
    TPP_CHECK_NEAR(cfg.tap_drag_lock_timeout_s, 0.500, 1e-9);
    TPP_CHECK_NEAR(cfg.multifinger_drag_timeout_s, 0.500, 1e-9);
    TPP_CHECK_NEAR(cfg.pointer_touchdown_mm, 0.90, 1e-9);
    TPP_CHECK_NEAR(cfg.scroll_touchdown_mm, 1.62, 1e-9);
    TPP_CHECK_NEAR(cfg.reversal_cushion_mm, 0.1875, 1e-9);
    TPP_CHECK_EQ_U64(cfg.tap_drag_lock, TPP_DRAG_LOCK_NONE);
    TPP_CHECK_EQ_U64(cfg.tap_button_map, TPP_TAP_MAP_LRM);
    TPP_CHECK_EQ_U64(cfg.click_method, TPP_CLICK_METHOD_CLICKFINGER);
    TPP_CHECK_EQ_U64(cfg.accel_profile, TPP_ACCEL_ADAPTIVE);
    TPP_CHECK_EQ_U64(cfg.scroll_method, TPP_SCROLL_TWO_FINGER);
    TPP_CHECK_EQ_U64(cfg.multifinger_drag, TPP_MULTIFINGER_DRAG_NONE);
    TPP_CHECK(cfg.natural_scroll && cfg.tap_to_click && cfg.tap_drag);
    TPP_CHECK(cfg.momentum_enabled && cfg.disable_while_typing);
    TPP_CHECK(!cfg.left_handed && !cfg.middle_button_emulation);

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
        tpp_event_batch_t batch = tick_vsync_at(eng, next_v);
        double sx = 0.0;
        double sy = 0.0;
        batch_sum_scroll(&batch, &sx, &sy);
        r.sum_x += sx;
        r.sum_y += sy;
        if (sx != 0.0 && sy != 0.0) {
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
        tpp_event_batch_t batch = tick_vsync_at(eng, next_v);
        const tpp_event_scroll_stop_t *stop = batch_find_scroll_stop(&batch);
        if (stop) {
            if (stop->horizontal) stop_x_count++;
            if (stop->vertical) stop_y_count++;
        }

        for (uint32_t i = 0; i < batch.count; i++) {
            if (batch.events[i].type == TPP_EVENT_SCROLL) {
                uint32_t mph = batch.events[i].data.scroll.momentum_phase;
                if (mph == TPP_PHASE_BEGAN) {
                    saw_mom_began = true;
                    TPP_CHECK(stop == NULL);
                } else if (mph == TPP_PHASE_CHANGED) {
                    TPP_CHECK(stop == NULL);
                } else if (mph == TPP_PHASE_ENDED) {
                    saw_mom_ended = true;
                    TPP_REQUIRE(stop != NULL);
                    TPP_CHECK(stop->vertical && !stop->horizontal);
                    TPP_CHECK_EQ_U64(stop->reason, TPP_SCROLL_STOP_NATURAL);
                }
            }
        }

        if (ev_i >= 17 && !batch.need_vsync_tick) {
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
    tpp_event_batch_t batch;
    memset(&batch, 0, sizeof(batch));

    while (ev_i < 16 || v < t_lift + 40000000ULL) {
        while (ev_i < 16 && events[ev_i].ts <= v) {
            tpp_push_contacts(eng, events[ev_i].ts, events[ev_i].ts,
                              events[ev_i].n > 0 ? events[ev_i].cs : NULL, events[ev_i].n);
            ev_i++;
        }
        batch = tick_vsync_at(eng, v);
        v += vsync_dt;
    }
    double sy = 0.0;
    batch_sum_scroll(&batch, NULL, &sy);
    TPP_CHECK(batch.need_vsync_tick && sy > 0.0);
    return v;
}

static void test_momentum_caught_and_modifier_and_focus_cancel(void) {
    /* 1. Finger touchdown catches active momentum -> TOUCH_CAUGHT + vertical stop only. */
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);
    uint64_t v = start_momentum_flick(eng, 1000000000ULL, false);
    uint64_t t_catch = v + 60000000ULL;
    tpp_contact_t c_catch = tpp_make_contact(9, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.6);
    tpp_push_contacts(eng, t_catch, t_catch, &c_catch, 1);
    tpp_event_batch_t batch = tick_vsync_at(eng, t_catch + 15000000ULL);
    const tpp_event_scroll_stop_t *stop = batch_find_scroll_stop(&batch);
    TPP_REQUIRE(stop != NULL);
    TPP_CHECK_EQ_U64(stop->reason, TPP_SCROLL_STOP_TOUCH_CAUGHT);
    TPP_CHECK(stop->vertical && !stop->horizontal);
    tpp_engine_destroy(eng);

    /* 2. Momentum brake flag cancels active 2D momentum immediately with CANCELLED on both axes. */
    tpp_engine_t *eng2 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng2 != NULL);
    start_momentum_flick(eng2, 2000000000ULL, true);
    tpp_event_batch_t batch_mod;
    bool need_mod = tpp_set_physics_flags(eng2, TPP_PHYSICS_FLAG_MOMENTUM_BRAKE, &batch_mod);
    const tpp_event_scroll_stop_t *stop_mod = batch_find_scroll_stop(&batch_mod);
    TPP_REQUIRE(stop_mod != NULL);
    TPP_CHECK_EQ_U64(stop_mod->reason, TPP_SCROLL_STOP_CANCELLED);
    TPP_CHECK(stop_mod->horizontal && stop_mod->vertical);
    TPP_CHECK(!need_mod && !batch_mod.need_vsync_tick);
    tpp_engine_destroy(eng2);

    /* 3. Focus change cancels active vertical momentum immediately with CANCELLED on vertical axis. */
    tpp_engine_t *eng3 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng3 != NULL);
    start_momentum_flick(eng3, 3000000000ULL, false);
    tpp_event_batch_t batch_foc;
    bool need_foc = tpp_notify_focus_changed(eng3, &batch_foc);
    const tpp_event_scroll_stop_t *stop_foc = batch_find_scroll_stop(&batch_foc);
    TPP_REQUIRE(stop_foc != NULL);
    TPP_CHECK_EQ_U64(stop_foc->reason, TPP_SCROLL_STOP_CANCELLED);
    TPP_CHECK(stop_foc->vertical && !stop_foc->horizontal);
    TPP_CHECK(!need_foc && !batch_foc.need_vsync_tick);
    tpp_engine_destroy(eng3);

    /* 4. Slow active scroll lift below momentum threshold emits NATURAL stop on vertical axis. */
    tpp_engine_t *eng4 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng4 != NULL);
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;
    const uint64_t t0 = 4000000000ULL;
    uint64_t v_slow = t0 + vsync_dt;
    for (int k = 0; k < 20; k++) {
        uint64_t ts = t0 + (uint64_t)k * sensor_dt;
        double y = (k < 15) ? (20.0 + k * 0.25) : (20.0 + 14 * 0.25);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 50.0, y, 0.6),
            tpp_make_contact(2, st, 68.0, y, 0.6),
        };
        tpp_push_contacts(eng4, ts, ts, cs, 2);
        while (v_slow <= ts + vsync_dt) {
            tick_vsync_at(eng4, v_slow);
            v_slow += vsync_dt;
        }
    }
    uint64_t t_lift = t0 + 20ULL * sensor_dt + 100000000ULL;
    tpp_push_contacts(eng4, t_lift, t_lift, NULL, 0);
    bool saw_natural = false;
    for (int i = 0; i < 10; i++) {
        tpp_event_batch_t b = tick_vsync_at(eng4, t_lift + (uint64_t)(i + 1) * vsync_dt);
        const tpp_event_scroll_stop_t *stop_nat = batch_find_scroll_stop(&b);
        if (stop_nat) {
            TPP_CHECK_EQ_U64(stop_nat->reason, TPP_SCROLL_STOP_NATURAL);
            TPP_CHECK(stop_nat->vertical && !stop_nat->horizontal);
            saw_natural = true;
            break;
        }
    }
    TPP_CHECK(saw_natural);
    tpp_engine_destroy(eng4);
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
    bool saw_update = false;
    bool saw_ended = false;
    double sum_dx = 0.0;
    uint64_t v = t0 + 12000000ULL;

    for (int i = 0; i < 12; i++) {
        tpp_event_batch_t batch = tick_vsync_at(eng, v);
        for (uint32_t j = 0; j < batch.count; j++) {
            const tpp_event_t *ev = &batch.events[j];
            if (ev->type == TPP_EVENT_GESTURE_SWIPE_BEGIN) {
                saw_began = true;
                TPP_CHECK_EQ_I64(ev->data.gesture_swipe_begin.fingers, 3);
            } else if (ev->type == TPP_EVENT_GESTURE_SWIPE_UPDATE) {
                saw_update = true;
                TPP_CHECK_EQ_I64(ev->data.gesture_swipe_update.fingers, 3);
                sum_dx += ev->data.gesture_swipe_update.dx_mm;
            } else if (ev->type == TPP_EVENT_GESTURE_SWIPE_END) {
                saw_ended = true;
                TPP_CHECK_EQ_I64(ev->data.gesture_swipe_end.fingers, 3);
                TPP_CHECK(!ev->data.gesture_swipe_end.cancelled);
            }
        }
        v += vsync_dt;
    }

    TPP_CHECK(saw_began && saw_update && saw_ended);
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
    tpp_event_batch_t b_dn = push_btn_at(eng, t0, TPP_BTN_LEFT, true);
    int idx_dn = batch_find_event(&b_dn, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_dn >= 0);
    TPP_CHECK_EQ_U64(b_dn.events[idx_dn].data.button.code, TPP_BTN_RIGHT);
    TPP_CHECK(b_dn.events[idx_dn].data.button.pressed);

    /* Lift one finger before switch release -> still releases BTN_RIGHT. */
    tpp_contact_t cs1 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 50.0, 40.0, 0.6);
    tpp_push_contacts(eng, t0 + 20000000ULL, t0 + 20000000ULL, &cs1, 1);
    tpp_event_batch_t b_up = push_btn_at(eng, t0 + 20000000ULL, TPP_BTN_LEFT, false);
    int idx_up = batch_find_event(&b_up, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_up >= 0);
    TPP_CHECK_EQ_U64(b_up.events[idx_up].data.button.code, TPP_BTN_RIGHT);
    TPP_CHECK(!b_up.events[idx_up].data.button.pressed);

    /* Wide palm pair (> 65 mm) + BTN_LEFT -> routes to BTN_LEFT, not BTN_RIGHT. */
    uint64_t t1 = 2000000000ULL;
    tpp_contact_t cs_palm[2] = {
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 5.0, 25.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 85.0, 45.0, 0.6),
    };
    tpp_push_contacts(eng, t1, t1, cs_palm, 2);
    tpp_event_batch_t b_palm = push_btn_at(eng, t1, TPP_BTN_LEFT, true);
    int idx_palm = batch_find_event(&b_palm, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_palm >= 0);
    TPP_CHECK_EQ_U64(b_palm.events[idx_palm].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(b_palm.events[idx_palm].data.button.pressed);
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
        tpp_event_batch_t batch = tick_vsync_at(eng, next_v);
        double sy = 0.0;
        batch_sum_scroll(&batch, NULL, &sy);
        deltas[f] = sy;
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

    tpp_event_button_t btns[4];
    int n_btns = 0;
    for (int f = 1; f < 6; f++) {
        tpp_event_batch_t batch = tick_vsync_at(eng, t_base + (uint64_t)f * vsync_dt);
        for (uint32_t i = 0; i < batch.count; i++) {
            if (batch.events[i].type == TPP_EVENT_BUTTON && n_btns < 4) {
                btns[n_btns++] = batch.events[i].data.button;
            }
        }
    }
    TPP_CHECK_EQ_I64(n_btns, 2);
    if (n_btns == 2) {
        TPP_CHECK_EQ_U64(btns[0].code, expected_btn);
        TPP_CHECK(btns[0].pressed);
        TPP_CHECK_EQ_U64(btns[1].code, expected_btn);
        TPP_CHECK(!btns[1].pressed);
    }
}

static void test_tap_to_click_and_tap_drag(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1. With tap_drag=false: LRM maps 1L/2R/3M and LMR maps 1L/2M/3R. */
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.tap_drag = false;
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    check_n_finger_tap(eng, 1000000000ULL, 1, TPP_BTN_LEFT);
    check_n_finger_tap(eng, 2000000000ULL, 2, TPP_BTN_RIGHT);
    check_n_finger_tap(eng, 3000000000ULL, 3, TPP_BTN_MIDDLE);

    cfg.tap_button_map = TPP_TAP_MAP_LMR;
    tpp_engine_set_config(eng, &cfg, NULL);
    check_n_finger_tap(eng, 4000000000ULL, 2, TPP_BTN_MIDDLE);
    check_n_finger_tap(eng, 5000000000ULL, 3, TPP_BTN_RIGHT);
    tpp_engine_destroy(eng);

    /* 2. With tap_drag=true: single 1-finger tap defers [PRESS, RELEASE] until timeout (no eager hold). */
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

    bool saw_early_button = false;
    bool saw_deferred_click = false;
    bool disarmed = false;
    for (int f = 1; f < 25; f++) {
        uint64_t vt = t0 + (uint64_t)f * vsync_dt;
        tpp_event_batch_t batch = tick_vsync_at(eng2, vt);
        int n_btns = batch_count_type(&batch, TPP_EVENT_BUTTON);
        if (f <= 4 && n_btns > 0) {
            saw_early_button = true;
        }
        if (n_btns == 2) {
            tpp_event_button_t b2[2];
            int bi = 0;
            for (uint32_t i = 0; i < batch.count && bi < 2; i++) {
                if (batch.events[i].type == TPP_EVENT_BUTTON) {
                    b2[bi++] = batch.events[i].data.button;
                }
            }
            TPP_CHECK_EQ_U64(b2[0].code, TPP_BTN_LEFT);
            TPP_CHECK(b2[0].pressed);
            TPP_CHECK_EQ_U64(b2[1].code, TPP_BTN_LEFT);
            TPP_CHECK(!b2[1].pressed);
            saw_deferred_click = true;
        }
        if (saw_deferred_click && !batch.need_vsync_tick) {
            disarmed = true;
            break;
        }
    }
    TPP_CHECK(!saw_early_button);
    TPP_CHECK(saw_deferred_click && disarmed);

    /* 3. Double-tap-and-hold: presses BTN_LEFT on second touchdown, drags, and releases on lift. */
    uint64_t t1 = 5000000000ULL;
    for (int k = 0; k < 3; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(2, st, 50.0, 40.0, 0.6);
        uint64_t ts = t1 + (uint64_t)k * sensor_dt;
        tpp_push_contacts(eng2, ts, ts, &c, 1);
    }
    tpp_push_contacts(eng2, t1 + 3ULL * sensor_dt, t1 + 3ULL * sensor_dt, NULL, 0);

    uint64_t v = t1 + vsync_dt;
    for (int i = 0; i < 4; i++) {
        tpp_event_batch_t batch = tick_vsync_at(eng2, v);
        TPP_CHECK_EQ_I64(batch_count_type(&batch, TPP_EVENT_BUTTON), 0);
        v += vsync_dt;
    }

    uint64_t t_retouch = t1 + 3ULL * sensor_dt + 80000000ULL;
    bool saw_press_on_retouch = false;
    double drag_ptr_x = 0.0;
    for (int k = 0; k < 15; k++) {
        uint64_t ts = t_retouch + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(3, st, 50.0 + k * 1.2, 40.0, 0.6);
        tpp_push_contacts(eng2, ts, ts, &c, 1);
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t batch = tick_vsync_at(eng2, v);
            for (uint32_t j = 0; j < batch.count; j++) {
                if (batch.events[j].type == TPP_EVENT_BUTTON) {
                    TPP_CHECK(!saw_press_on_retouch);
                    TPP_CHECK_EQ_U64(batch.events[j].data.button.code, TPP_BTN_LEFT);
                    TPP_CHECK(batch.events[j].data.button.pressed);
                    saw_press_on_retouch = true;
                }
            }
            double px = 0.0;
            batch_sum_pointer(&batch, &px, NULL);
            drag_ptr_x += px;
            v += vsync_dt;
        }
    }
    TPP_CHECK(saw_press_on_retouch);
    TPP_CHECK(drag_ptr_x > 20.0);

    uint64_t t_drag_lift = t_retouch + 15ULL * sensor_dt;
    tpp_push_contacts(eng2, t_drag_lift, t_drag_lift, NULL, 0);
    bool saw_release = false;
    for (int i = 0; i < 5; i++) {
        tpp_event_batch_t batch = tick_vsync_at(eng2, v);
        for (uint32_t j = 0; j < batch.count; j++) {
            if (batch.events[j].type == TPP_EVENT_BUTTON &&
                batch.events[j].data.button.code == TPP_BTN_LEFT &&
                !batch.events[j].data.button.pressed) {
                saw_release = true;
            }
        }
        v += vsync_dt;
    }
    TPP_CHECK(saw_release);

    /* 4. Quick double-tap emits click #1 on tap 2 down/up and click #2 on timeout. */
    uint64_t t2 = 8000000000ULL;
    for (int k = 0; k < 3; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(10, st, 55.0, 40.0, 0.6);
        tpp_push_contacts(eng2, t2 + (uint64_t)k * sensor_dt, t2 + (uint64_t)k * sensor_dt, &c, 1);
    }
    tpp_push_contacts(eng2, t2 + 3ULL * sensor_dt, t2 + 3ULL * sensor_dt, NULL, 0);
    uint64_t v2 = t2 + vsync_dt;
    for (int i = 0; i < 4; i++) {
        tick_vsync_at(eng2, v2);
        v2 += vsync_dt;
    }
    uint64_t t2_re = t2 + 3ULL * sensor_dt + 70000000ULL;
    for (int k = 0; k < 3; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(11, st, 55.0, 40.0, 0.6);
        tpp_push_contacts(eng2, t2_re + (uint64_t)k * sensor_dt, t2_re + (uint64_t)k * sensor_dt, &c, 1);
    }
    tpp_push_contacts(eng2, t2_re + 3ULL * sensor_dt, t2_re + 3ULL * sensor_dt, NULL, 0);

    tpp_event_button_t dt_btns[8];
    int n_dt_btns = 0;
    for (int i = 0; i < 25; i++) {
        tpp_event_batch_t batch = tick_vsync_at(eng2, v2);
        for (uint32_t j = 0; j < batch.count && n_dt_btns < 8; j++) {
            if (batch.events[j].type == TPP_EVENT_BUTTON) {
                dt_btns[n_dt_btns++] = batch.events[j].data.button;
            }
        }
        v2 += vsync_dt;
    }
    TPP_CHECK_EQ_I64(n_dt_btns, 4);
    if (n_dt_btns == 4) {
        TPP_CHECK(dt_btns[0].pressed && !dt_btns[1].pressed);
        TPP_CHECK(dt_btns[2].pressed && !dt_btns[3].pressed);
    }

    /* 5. TIMEOUT drag-lock holds BTN_LEFT across lift/reposition and releases after 500 ms. */
    tpp_config_t cfg_lock;
    tpp_config_default(&cfg_lock);
    cfg_lock.tap_drag_lock = TPP_DRAG_LOCK_TIMEOUT;
    tpp_engine_set_config(eng2, &cfg_lock, NULL);

    uint64_t t3 = 12000000000ULL;
    for (int k = 0; k < 3; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(20, st, 50.0, 40.0, 0.6);
        tpp_push_contacts(eng2, t3 + (uint64_t)k * sensor_dt, t3 + (uint64_t)k * sensor_dt, &c, 1);
    }
    tpp_push_contacts(eng2, t3 + 3ULL * sensor_dt, t3 + 3ULL * sensor_dt, NULL, 0);
    uint64_t v3 = t3 + vsync_dt;
    for (int i = 0; i < 4; i++) {
        tick_vsync_at(eng2, v3);
        v3 += vsync_dt;
    }
    uint64_t t3_re = t3 + 3ULL * sensor_dt + 70000000ULL;
    for (int k = 0; k < 8; k++) {
        uint64_t ts = t3_re + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(21, st, 50.0 + k * 1.0, 40.0, 0.6);
        tpp_push_contacts(eng2, ts, ts, &c, 1);
        while (v3 <= ts + vsync_dt) {
            tick_vsync_at(eng2, v3);
            v3 += vsync_dt;
        }
    }
    uint64_t t3_lift = t3_re + 8ULL * sensor_dt;
    tpp_push_contacts(eng2, t3_lift, t3_lift, NULL, 0);
    /* Still held 200 ms after lift, then releases after 500 ms. */
    bool released_early = false;
    bool released_on_timeout = false;
    for (int i = 0; i < 45; i++) {
        tpp_event_batch_t batch = tick_vsync_at(eng2, v3);
        for (uint32_t j = 0; j < batch.count; j++) {
            if (batch.events[j].type == TPP_EVENT_BUTTON && !batch.events[j].data.button.pressed) {
                if (v3 < t3_lift + 450000000ULL) {
                    released_early = true;
                } else {
                    released_on_timeout = true;
                }
            }
        }
        v3 += vsync_dt;
    }
    TPP_CHECK(!released_early);
    TPP_CHECK(released_on_timeout);
    TPP_CHECK(!tpp_need_vsync_tick(eng2));

    /* 6. End-to-end off-to-on tap_to_click physical click toggle emits zero synthetic second clicks. */
    tpp_config_t cfg_tap_off;
    tpp_config_default(&cfg_tap_off);
    cfg_tap_off.tap_to_click = false;
    tpp_engine_set_config(eng2, &cfg_tap_off, NULL);

    uint64_t t4 = 16000000000ULL;
    tpp_contact_t c_tog = tpp_make_contact(30, TPP_CONTACT_MAKE_TOUCH, 55.0, 40.0, 0.6);
    tpp_push_contacts(eng2, t4, t4, &c_tog, 1);
    tpp_event_batch_t b_dn = push_btn_at(eng2, t4 + 5000000ULL, TPP_BTN_LEFT, true);
    TPP_CHECK_EQ_I64(batch_count_type(&b_dn, TPP_EVENT_BUTTON), 1);

    c_tog.state = TPP_CONTACT_TOUCHING;
    tpp_push_contacts(eng2, t4 + 12000000ULL, t4 + 12000000ULL, &c_tog, 1);
    tick_vsync_at(eng2, t4 + 24000000ULL);

    tpp_event_batch_t b_up = push_btn_at(eng2, t4 + 30000000ULL, TPP_BTN_LEFT, false);
    TPP_CHECK_EQ_I64(batch_count_type(&b_up, TPP_EVENT_BUTTON), 1);

    /* UI re-enables tap_to_click while finger is still lifting off the surface. */
    tpp_config_t cfg_tap_on;
    tpp_config_default(&cfg_tap_on);
    tpp_event_batch_t b_cfg_on;
    tpp_engine_set_config(eng2, &cfg_tap_on, &b_cfg_on);
    TPP_CHECK_EQ_I64(batch_count_type(&b_cfg_on, TPP_EVENT_BUTTON), 0);

    tpp_push_contacts(eng2, t4 + 36000000ULL, t4 + 36000000ULL, &c_tog, 1);
    tpp_push_contacts(eng2, t4 + 45000000ULL, t4 + 45000000ULL, NULL, 0);
    uint64_t v4 = t4 + 50000000ULL;
    int phantom_btns = 0;
    for (int i = 0; i < 20; i++) {
        tpp_event_batch_t b = tick_vsync_at(eng2, v4);
        phantom_btns += batch_count_type(&b, TPP_EVENT_BUTTON);
        v4 += vsync_dt;
    }
    TPP_CHECK_EQ_I64(phantom_btns, 0);
    tpp_engine_destroy(eng2);
}

static void test_disable_while_typing(void) {
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);

    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;
    const uint64_t t0 = 1000000000ULL;

    /* Non-modifier keypress arms DWT for 300 ms. */
    tpp_notify_typing_activity(eng, t0);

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
            tpp_event_batch_t batch = tick_vsync_at(eng, v);
            double px = 0.0;
            double py = 0.0;
            batch_sum_pointer(&batch, &px, &py);
            moved += fabs(px) + fabs(py);
            TPP_CHECK_EQ_I64(batch_count_type(&batch, TPP_EVENT_BUTTON), 0);
            v += vsync_dt;
        }
    }
    tpp_push_contacts(eng, t_brush + 12ULL * sensor_dt, t_brush + 12ULL * sensor_dt, NULL, 0);
    for (int i = 0; i < 3; i++) {
        tpp_event_batch_t batch = tick_vsync_at(eng, v);
        TPP_CHECK_EQ_I64(batch_count_type(&batch, TPP_EVENT_BUTTON), 0);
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
            tpp_notify_typing_activity(eng, ts);
        }
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t batch = tick_vsync_at(eng, v);
            double px = 0.0;
            batch_sum_pointer(&batch, &px, NULL);
            moved_after += fabs(px);
            v += vsync_dt;
        }
    }
    TPP_CHECK(moved_after > 20.0);
    tpp_engine_destroy(eng);
}

static void test_delta_before_stop_ordering(void) {
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);

    const uint64_t vsync_dt = 16682000ULL;
    uint64_t v = start_momentum_flick(eng, 1000000000ULL, false);

    bool saw_ordered_final = false;
    for (int iter = 0; iter < 150; iter++) {
        tpp_event_batch_t batch = tick_vsync_at(eng, v);
        int scroll_idx = batch_find_event(&batch, TPP_EVENT_SCROLL);
        int stop_idx = batch_find_event(&batch, TPP_EVENT_SCROLL_STOP);
        if (stop_idx >= 0) {
            TPP_REQUIRE(scroll_idx >= 0);
            TPP_CHECK(scroll_idx < stop_idx);
            TPP_CHECK(batch.events[scroll_idx].data.scroll.dy > 0.0);
            TPP_CHECK_EQ_U64(batch.events[scroll_idx].data.scroll.momentum_phase, TPP_PHASE_ENDED);
            TPP_CHECK_EQ_U64(batch.events[stop_idx].data.scroll_stop.reason, TPP_SCROLL_STOP_NATURAL);
            TPP_CHECK(batch.events[stop_idx].data.scroll_stop.vertical);
            TPP_CHECK(!batch.events[stop_idx].data.scroll_stop.horizontal);
            TPP_CHECK(!batch.events[stop_idx].data.scroll_stop.suppress_client_fling);
            saw_ordered_final = true;
            break;
        }
        v += vsync_dt;
    }

    TPP_CHECK(saw_ordered_final);
    tpp_engine_destroy(eng);
}

static void test_physical_click_overrides_dwt_for_clickfinger_and_drag(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1. Two-finger physical click inside the DWT window routes to BTN_RIGHT without a VSync tick. */
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);
    const uint64_t t0 = 1000000000ULL;
    tpp_notify_typing_activity(eng, t0);

    uint64_t t_click = t0 + 50000000ULL;
    tpp_contact_t cs2[2] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 68.0, 40.0, 0.6),
    };
    tpp_push_contacts(eng, t_click, t_click, cs2, 2);
    tpp_event_batch_t b_dn = push_btn_at(eng, t_click, TPP_BTN_LEFT, true);
    int idx_dn = batch_find_event(&b_dn, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_dn >= 0);
    TPP_CHECK_EQ_U64(b_dn.events[idx_dn].data.button.code, TPP_BTN_RIGHT);
    TPP_CHECK(b_dn.events[idx_dn].data.button.pressed);

    tpp_event_batch_t b_up = push_btn_at(eng, t_click + 20000000ULL, TPP_BTN_LEFT, false);
    int idx_up = batch_find_event(&b_up, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_up >= 0);
    TPP_CHECK_EQ_U64(b_up.events[idx_up].data.button.code, TPP_BTN_RIGHT);
    TPP_CHECK(!b_up.events[idx_up].data.button.pressed);
    tpp_push_contacts(eng, t_click + 25000000ULL, t_click + 25000000ULL, NULL, 0);
    tick_vsync_at(eng, t_click + 40000000ULL);
    tpp_engine_destroy(eng);

    /* 2. One-finger physical click-and-drag inside the DWT window tracks pointer motion while held. */
    tpp_engine_t *eng_drag = create_default_engine(true, NULL);
    TPP_REQUIRE(eng_drag != NULL);
    const uint64_t t1 = 2000000000ULL;
    tpp_notify_typing_activity(eng_drag, t1);

    uint64_t t_drag = t1 + 50000000ULL;
    tpp_contact_t c0 = tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 40.0, 40.0, 0.6);
    tpp_push_contacts(eng_drag, t_drag, t_drag, &c0, 1);
    tpp_event_batch_t b_drag_dn = push_btn_at(eng_drag, t_drag, TPP_BTN_LEFT, true);
    int idx_drag_dn = batch_find_event(&b_drag_dn, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_drag_dn >= 0);
    TPP_CHECK_EQ_U64(b_drag_dn.events[idx_drag_dn].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(b_drag_dn.events[idx_drag_dn].data.button.pressed);

    uint64_t v = t_drag + vsync_dt;
    double drag_dx = 0.0;
    for (int k = 1; k <= 16; k++) {
        uint64_t ts = t_drag + (uint64_t)k * sensor_dt;
        tpp_contact_t c = tpp_make_contact(10, TPP_CONTACT_TOUCHING, 40.0 + k * 1.5, 40.0, 0.6);
        tpp_push_contacts(eng_drag, ts, ts, &c, 1);
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng_drag, v);
            double px = 0.0;
            batch_sum_pointer(&b, &px, NULL);
            drag_dx += px;
            v += vsync_dt;
        }
    }
    TPP_CHECK(drag_dx > 20.0);

    tpp_event_batch_t b_drag_up = push_btn_at(eng_drag, v, TPP_BTN_LEFT, false);
    int idx_drag_up = batch_find_event(&b_drag_up, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_drag_up >= 0);
    TPP_CHECK_EQ_U64(b_drag_up.events[idx_drag_up].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(!b_drag_up.events[idx_drag_up].data.button.pressed);
    tpp_engine_destroy(eng_drag);
}

static void test_tail_coalescing_and_batch_overflow(void) {
    /* 1. Pointer motion tail coalescing across two raw frames in one VSync tick. */
    tpp_engine_t *eng_coal = create_default_engine(true, NULL);
    tpp_engine_t *eng_split = create_default_engine(true, NULL);
    TPP_REQUIRE(eng_coal != NULL && eng_split != NULL);

    const uint64_t t0 = 1000000000ULL;
    tpp_contact_t c_land = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    tpp_contact_t c_unlock = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 52.0, 40.0, 0.6);
    tpp_push_contacts(eng_coal, t0, t0, &c_land, 1);
    tpp_push_contacts(eng_coal, t0 + 20000000ULL, t0 + 20000000ULL, &c_unlock, 1);
    tick_vsync_at(eng_coal, t0 + 35000000ULL);

    tpp_push_contacts(eng_split, t0, t0, &c_land, 1);
    tpp_push_contacts(eng_split, t0 + 20000000ULL, t0 + 20000000ULL, &c_unlock, 1);
    tick_vsync_at(eng_split, t0 + 35000000ULL);

    /* Frame A moves the pointer; frame B adds an edge-rejected palm so the resampler emits both
     * raw frames verbatim in one tick while physics_model tracks only finger 1 on both frames.
     */
    tpp_contact_t frame_a = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 54.0, 40.0, 0.6);
    tpp_contact_t frame_b[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 56.0, 40.0, 0.6),
        tpp_make_contact(99, TPP_CONTACT_MAKE_TOUCH, 115.0, 40.0, 0.6),
    };
    uint64_t t_a = t0 + 50000000ULL;
    uint64_t t_b = t0 + 80000000ULL;

    tpp_push_contacts(eng_coal, t_a, t_a, &frame_a, 1);
    tpp_push_contacts(eng_coal, t_b, t_b, frame_b, 2);
    tpp_event_batch_t b_coal = tick_vsync_at(eng_coal, t_b + 15000000ULL);

    tpp_push_contacts(eng_split, t_a, t_a, &frame_a, 1);
    tpp_event_batch_t b_split_a = tick_vsync_at(eng_split, t_a + 15000000ULL);
    tpp_push_contacts(eng_split, t_b, t_b, frame_b, 2);
    tpp_event_batch_t b_split_b = tick_vsync_at(eng_split, t_b + 15000000ULL);

    double dx_a = 0.0;
    double dx_b = 0.0;
    double dx_coal = 0.0;
    batch_sum_pointer(&b_split_a, &dx_a, NULL);
    batch_sum_pointer(&b_split_b, &dx_b, NULL);
    batch_sum_pointer(&b_coal, &dx_coal, NULL);

    TPP_CHECK(dx_a > 0.0 && dx_b > 0.0);
    TPP_CHECK_EQ_I64(batch_count_type(&b_coal, TPP_EVENT_POINTER_MOTION), 1);
    TPP_CHECK(dx_coal > dx_a);
    TPP_CHECK_NEAR(dx_coal, dx_a + dx_b, 1e-9);
    tpp_engine_destroy(eng_coal);
    tpp_engine_destroy(eng_split);

    /* 2. Active-to-momentum handoff coalesces into one SCROLL event with ENDED + BEGAN phases. */
    tpp_engine_t *eng_scroll = create_default_engine(true, NULL);
    TPP_REQUIRE(eng_scroll != NULL);
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;
    const uint64_t t_s0 = 2000000000ULL;
    uint64_t v_s = t_s0 + 12000000ULL;

    for (int k = 0; k < 14; k++) {
        uint64_t ts = t_s0 + (uint64_t)k * sensor_dt;
        double y = 10.0 + 180.0 * ((double)(ts - t_s0) / 1e9);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 55.0, y, 0.6),
            tpp_make_contact(2, st, 73.0, y, 0.6),
        };
        tpp_push_contacts(eng_scroll, ts, ts, cs, 2);
        while (v_s <= ts + vsync_dt) {
            tick_vsync_at(eng_scroll, v_s);
            v_s += vsync_dt;
        }
    }

    uint64_t ts_last = t_s0 + 14ULL * sensor_dt;
    double y_last = 10.0 + 180.0 * ((double)(ts_last - t_s0) / 1e9);
    tpp_contact_t cs_last[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 55.0, y_last, 0.6),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 73.0, y_last, 0.6),
    };
    uint64_t ts_lift = ts_last + sensor_dt;
    tpp_push_contacts(eng_scroll, ts_last, ts_last, cs_last, 2);
    tpp_push_contacts(eng_scroll, ts_lift, ts_lift, NULL, 0);

    uint64_t v_handoff = ts_lift + 15000000ULL;
    if (v_handoff < v_s) {
        v_handoff = v_s;
    }
    tpp_event_batch_t b_handoff = tick_vsync_at(eng_scroll, v_handoff);
    TPP_CHECK_EQ_I64(batch_count_type(&b_handoff, TPP_EVENT_SCROLL), 1);
    int idx_scroll = batch_find_event(&b_handoff, TPP_EVENT_SCROLL);
    TPP_REQUIRE(idx_scroll >= 0);
    TPP_CHECK(b_handoff.events[idx_scroll].data.scroll.dy > 0.0);
    TPP_CHECK_EQ_U64(b_handoff.events[idx_scroll].data.scroll.scroll_phase, TPP_PHASE_ENDED);
    TPP_CHECK_EQ_U64(b_handoff.events[idx_scroll].data.scroll.momentum_phase, TPP_PHASE_BEGAN);
    TPP_CHECK(batch_find_scroll_stop(&b_handoff) == NULL);
    tpp_engine_destroy(eng_scroll);

    /* 3. Batch overflow caps count at TPP_MAX_EVENTS and sets overflow without writing past bounds. */
    tpp_engine_t *eng_ovf = create_default_engine(true, NULL);
    TPP_REQUIRE(eng_ovf != NULL);
    const uint64_t t_ovf = 3000000000ULL;
    tpp_contact_t cs3[3] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 30.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 48.0, 40.0, 0.6),
        tpp_make_contact(3, TPP_CONTACT_TOUCHING, 66.0, 40.0, 0.6),
    };
    tpp_contact_t cs4[4] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 30.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 48.0, 40.0, 0.6),
        tpp_make_contact(3, TPP_CONTACT_TOUCHING, 66.0, 40.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_TOUCHING, 84.0, 40.0, 0.6),
    };
    for (int k = 0; k < 10; k++) {
        uint64_t ts = t_ovf + (uint64_t)k * 1000000ULL;
        if ((k % 2) == 0) {
            tpp_push_contacts(eng_ovf, ts, ts, cs3, 3);
        } else {
            tpp_push_contacts(eng_ovf, ts, ts, cs4, 4);
        }
    }
    tpp_event_batch_t b_ovf;
    bool need_ovf = tpp_tick_vsync(eng_ovf, t_ovf + 30000000ULL, t_ovf + 30000000ULL, &b_ovf);
    TPP_CHECK(need_ovf == b_ovf.need_vsync_tick);
    TPP_CHECK_EQ_U64(b_ovf.count, TPP_MAX_EVENTS);
    TPP_CHECK(b_ovf.overflow);
    TPP_CHECK_EQ_U64(b_ovf.events[0].type, TPP_EVENT_GESTURE_SWIPE_BEGIN);
    TPP_CHECK_EQ_I64(b_ovf.events[0].data.gesture_swipe_begin.fingers, 3);
    tpp_engine_destroy(eng_ovf);
}

static void test_single_tick_three_finger_gesture(void) {
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);

    /* Push 3-finger touch, move, and full lift before a single VSync tick. */
    const uint64_t t0 = 1000000000ULL;
    tpp_contact_t cs0[3] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 40.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 58.0, 40.0, 0.6),
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 76.0, 40.0, 0.6),
    };
    tpp_contact_t cs1[3] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 45.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 63.0, 40.0, 0.6),
        tpp_make_contact(3, TPP_CONTACT_TOUCHING, 81.0, 40.0, 0.6),
    };
    tpp_push_contacts(eng, t0, t0, cs0, 3);
    tpp_push_contacts(eng, t0 + 4000000ULL, t0 + 4000000ULL, cs1, 3);
    tpp_push_contacts(eng, t0 + 8000000ULL, t0 + 8000000ULL, NULL, 0);

    tpp_event_batch_t batch = tick_vsync_at(eng, t0 + 20000000ULL);
    int idx_begin = batch_find_event(&batch, TPP_EVENT_GESTURE_SWIPE_BEGIN);
    int idx_update = batch_find_event(&batch, TPP_EVENT_GESTURE_SWIPE_UPDATE);
    int idx_end = batch_find_event(&batch, TPP_EVENT_GESTURE_SWIPE_END);

    TPP_REQUIRE(idx_begin >= 0 && idx_end >= 0);
    TPP_CHECK(idx_begin < idx_end);
    if (idx_update >= 0) {
        TPP_CHECK(idx_begin < idx_update && idx_update < idx_end);
        TPP_CHECK(batch.events[idx_update].data.gesture_swipe_update.dx_mm > 0.0);
    }
    TPP_CHECK_EQ_I64(batch.events[idx_begin].data.gesture_swipe_begin.fingers, 3);
    TPP_CHECK_EQ_I64(batch.events[idx_end].data.gesture_swipe_end.fingers, 3);
    TPP_CHECK(!batch.events[idx_end].data.gesture_swipe_end.cancelled);

    /* Also verify 3 -> 4 finger transition emits END(3) before BEGIN(4). */
    const uint64_t t1 = 2000000000ULL;
    tpp_contact_t cs3[3] = {
        tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 30.0, 40.0, 0.6),
        tpp_make_contact(11, TPP_CONTACT_MAKE_TOUCH, 48.0, 40.0, 0.6),
        tpp_make_contact(12, TPP_CONTACT_MAKE_TOUCH, 66.0, 40.0, 0.6),
    };
    tpp_contact_t cs4[4] = {
        tpp_make_contact(10, TPP_CONTACT_TOUCHING, 32.0, 40.0, 0.6),
        tpp_make_contact(11, TPP_CONTACT_TOUCHING, 50.0, 40.0, 0.6),
        tpp_make_contact(12, TPP_CONTACT_TOUCHING, 68.0, 40.0, 0.6),
        tpp_make_contact(13, TPP_CONTACT_MAKE_TOUCH, 86.0, 40.0, 0.6),
    };
    tpp_push_contacts(eng, t1, t1, cs3, 3);
    tick_vsync_at(eng, t1 + 12000000ULL);
    tpp_push_contacts(eng, t1 + 14000000ULL, t1 + 14000000ULL, cs4, 4);
    tpp_event_batch_t b_trans = tick_vsync_at(eng, t1 + 28000000ULL);
    int idx_end3 = batch_find_event(&b_trans, TPP_EVENT_GESTURE_SWIPE_END);
    int idx_beg4 = batch_find_event(&b_trans, TPP_EVENT_GESTURE_SWIPE_BEGIN);
    TPP_REQUIRE(idx_end3 >= 0 && idx_beg4 >= 0);
    TPP_CHECK(idx_end3 < idx_beg4);
    TPP_CHECK_EQ_I64(b_trans.events[idx_end3].data.gesture_swipe_end.fingers, 3);
    TPP_CHECK_EQ_I64(b_trans.events[idx_beg4].data.gesture_swipe_begin.fingers, 4);

    tpp_engine_destroy(eng);
}

static void test_config_disable_and_reset_cleanup(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1. Disabling momentum_enabled mid-glide emits SCROLL_STOP(CANCELLED). */
    tpp_engine_t *eng1 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng1 != NULL);
    start_momentum_flick(eng1, 1000000000ULL, false);
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.momentum_enabled = false;
    tpp_event_batch_t b_cfg_mom;
    bool applied1 = tpp_engine_set_config(eng1, &cfg, &b_cfg_mom);
    const tpp_event_scroll_stop_t *stop1 = batch_find_scroll_stop(&b_cfg_mom);
    TPP_REQUIRE(stop1 != NULL);
    TPP_CHECK_EQ_U64(stop1->reason, TPP_SCROLL_STOP_CANCELLED);
    TPP_CHECK(stop1->vertical && !stop1->horizontal);
    TPP_CHECK(applied1 && !b_cfg_mom.need_vsync_tick);
    tpp_engine_destroy(eng1);

    /* 2. Disabling tap_drag mid-drag emits BUTTON(LEFT, false); disabling drag-lock mid-wait releases. */
    tpp_engine_t *eng2 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng2 != NULL);
    uint64_t t0 = 2000000000ULL;
    for (int k = 0; k < 3; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, 50.0, 40.0, 0.6);
        tpp_push_contacts(eng2, t0 + (uint64_t)k * sensor_dt, t0 + (uint64_t)k * sensor_dt, &c, 1);
    }
    tpp_push_contacts(eng2, t0 + 3ULL * sensor_dt, t0 + 3ULL * sensor_dt, NULL, 0);
    uint64_t v = t0 + vsync_dt;
    for (int i = 0; i < 4; i++) {
        tick_vsync_at(eng2, v);
        v += vsync_dt;
    }
    /* Re-touch to enter TPP_TAP_DRAGGING_OR_DOUBLETAP (BTN_LEFT pressed). */
    uint64_t t_re = t0 + 3ULL * sensor_dt + 70000000ULL;
    tpp_contact_t c_re = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    tpp_push_contacts(eng2, t_re, t_re, &c_re, 1);
    tick_vsync_at(eng2, t_re + vsync_dt);

    tpp_config_default(&cfg);
    cfg.tap_drag = false;
    tpp_event_batch_t b_cfg_drag;
    tpp_engine_set_config(eng2, &cfg, &b_cfg_drag);
    int idx_rel = batch_find_event(&b_cfg_drag, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_rel >= 0);
    TPP_CHECK_EQ_U64(b_cfg_drag.events[idx_rel].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(!b_cfg_drag.events[idx_rel].data.button.pressed);
    tpp_engine_destroy(eng2);

    /* 2b. Disabling tap_drag_lock mid-DRAGGING_WAIT releases BTN_LEFT; reset mid-TAPPED emits 0 buttons. */
    tpp_config_t cfg_sticky;
    tpp_config_default(&cfg_sticky);
    cfg_sticky.tap_drag_lock = TPP_DRAG_LOCK_STICKY;
    tpp_engine_t *eng2b = create_default_engine(true, &cfg_sticky);
    TPP_REQUIRE(eng2b != NULL);
    uint64_t t2b = 2500000000ULL;
    for (int k = 0; k < 3; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, 50.0, 40.0, 0.6);
        tpp_push_contacts(eng2b, t2b + (uint64_t)k * sensor_dt, t2b + (uint64_t)k * sensor_dt, &c, 1);
    }
    tpp_push_contacts(eng2b, t2b + 3ULL * sensor_dt, t2b + 3ULL * sensor_dt, NULL, 0);
    uint64_t v2b = t2b + vsync_dt;
    for (int i = 0; i < 4; i++) {
        tick_vsync_at(eng2b, v2b);
        v2b += vsync_dt;
    }
    /* reset() mid-TAPPED emits no button events because BTN_LEFT was not pressed yet. */
    tpp_event_batch_t b_rst_tapped;
    tpp_engine_reset(eng2b, &b_rst_tapped);
    TPP_CHECK_EQ_I64(batch_count_type(&b_rst_tapped, TPP_EVENT_BUTTON), 0);

    /* Now enter confirmed drag, lift into STICKY DRAGGING_WAIT, and disable drag-lock -> BTN_LEFT release. */
    uint64_t t2c = 3500000000ULL;
    for (int k = 0; k < 3; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(3, st, 50.0, 40.0, 0.6);
        tpp_push_contacts(eng2b, t2c + (uint64_t)k * sensor_dt, t2c + (uint64_t)k * sensor_dt, &c, 1);
    }
    tpp_push_contacts(eng2b, t2c + 3ULL * sensor_dt, t2c + 3ULL * sensor_dt, NULL, 0);
    uint64_t v2c = t2c + vsync_dt;
    for (int i = 0; i < 4; i++) {
        tick_vsync_at(eng2b, v2c);
        v2c += vsync_dt;
    }
    uint64_t t2c_re = t2c + 3ULL * sensor_dt + 70000000ULL;
    for (int k = 0; k < 6; k++) {
        uint64_t ts = t2c_re + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(4, st, 50.0 + k * 1.0, 40.0, 0.6);
        tpp_push_contacts(eng2b, ts, ts, &c, 1);
        while (v2c <= ts + vsync_dt) {
            tick_vsync_at(eng2b, v2c);
            v2c += vsync_dt;
        }
    }
    tpp_push_contacts(eng2b, t2c_re + 6ULL * sensor_dt, t2c_re + 6ULL * sensor_dt, NULL, 0);
    for (int i = 0; i < 3; i++) {
        tick_vsync_at(eng2b, v2c);
        v2c += vsync_dt;
    }
    TPP_CHECK(!tpp_need_vsync_tick(eng2b));

    tpp_config_t cfg_no_lock;
    tpp_config_default(&cfg_no_lock);
    tpp_event_batch_t b_cfg_lock;
    tpp_engine_set_config(eng2b, &cfg_no_lock, &b_cfg_lock);
    int idx_lock_rel = batch_find_event(&b_cfg_lock, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_lock_rel >= 0);
    TPP_CHECK_EQ_U64(b_cfg_lock.events[idx_lock_rel].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(!b_cfg_lock.events[idx_lock_rel].data.button.pressed);
    tpp_engine_destroy(eng2b);

    /* 3. tpp_engine_reset() mid-scroll emits SCROLL_STOP(CANCELLED). */
    tpp_engine_t *eng3 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng3 != NULL);
    start_momentum_flick(eng3, 3000000000ULL, false);
    tpp_event_batch_t b_rst_scroll;
    tpp_engine_reset(eng3, &b_rst_scroll);
    const tpp_event_scroll_stop_t *stop_rst = batch_find_scroll_stop(&b_rst_scroll);
    TPP_REQUIRE(stop_rst != NULL);
    TPP_CHECK_EQ_U64(stop_rst->reason, TPP_SCROLL_STOP_CANCELLED);
    TPP_CHECK(stop_rst->vertical && !stop_rst->horizontal);
    TPP_CHECK(!b_rst_scroll.need_vsync_tick);
    TPP_CHECK(!tpp_need_vsync_tick(eng3));
    tpp_engine_destroy(eng3);

    /* 4. tpp_engine_reset() mid-physical-button hold emits BUTTON(release). */
    tpp_engine_t *eng4 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng4 != NULL);
    tpp_contact_t cs2[2] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 68.0, 40.0, 0.6),
    };
    tpp_push_contacts(eng4, 4000000000ULL, 4000000000ULL, cs2, 2);
    push_btn_at(eng4, 4000000000ULL, TPP_BTN_LEFT, true);
    tpp_event_batch_t b_rst_btn;
    tpp_engine_reset(eng4, &b_rst_btn);
    int idx_btn = batch_find_event(&b_rst_btn, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_btn >= 0);
    TPP_CHECK_EQ_U64(b_rst_btn.events[idx_btn].data.button.code, TPP_BTN_RIGHT);
    TPP_CHECK(!b_rst_btn.events[idx_btn].data.button.pressed);
    tpp_engine_destroy(eng4);

    /* 5. tpp_engine_reset() mid-3-finger gesture emits GESTURE_SWIPE_END(cancelled = true). */
    tpp_engine_t *eng5 = create_default_engine(true, NULL);
    TPP_REQUIRE(eng5 != NULL);
    tpp_contact_t cs3[3] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 40.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 58.0, 40.0, 0.6),
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 76.0, 40.0, 0.6),
    };
    tpp_push_contacts(eng5, 5000000000ULL, 5000000000ULL, cs3, 3);
    tick_vsync_at(eng5, 5015000000ULL);
    tpp_event_batch_t b_rst_gest;
    tpp_engine_reset(eng5, &b_rst_gest);
    int idx_gest = batch_find_event(&b_rst_gest, TPP_EVENT_GESTURE_SWIPE_END);
    TPP_REQUIRE(idx_gest >= 0);
    TPP_CHECK_EQ_I64(b_rst_gest.events[idx_gest].data.gesture_swipe_end.fingers, 3);
    TPP_CHECK(b_rst_gest.events[idx_gest].data.gesture_swipe_end.cancelled);
    TPP_CHECK(!b_rst_gest.need_vsync_tick);
    tpp_engine_destroy(eng5);
}

static void test_physics_flags_momentum_brake_and_typing_isolation(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1. FINE_POINTER, FINE_SCROLL, and unknown high bits do not cancel active momentum. */
    const uint32_t non_brake_flags[3] = {
        TPP_PHYSICS_FLAG_FINE_POINTER,
        TPP_PHYSICS_FLAG_FINE_SCROLL,
        (1U << 31)
    };
    for (int i = 0; i < 3; i++) {
        tpp_engine_t *eng_nb = create_default_engine(true, NULL);
        TPP_REQUIRE(eng_nb != NULL);
        uint64_t v_nb = start_momentum_flick(eng_nb, 1000000000ULL + (uint64_t)i * 500000000ULL, false);
        tpp_event_batch_t b_nb;
        bool need_nb = tpp_set_physics_flags(eng_nb, non_brake_flags[i], &b_nb);
        TPP_CHECK(need_nb && b_nb.need_vsync_tick);
        TPP_CHECK(batch_find_scroll_stop(&b_nb) == NULL);

        tpp_event_batch_t b_coast = tick_vsync_at(eng_nb, v_nb);
        double sy_coast = 0.0;
        batch_sum_scroll(&b_coast, NULL, &sy_coast);
        TPP_CHECK(sy_coast > 0.0);
        TPP_CHECK(b_coast.need_vsync_tick);
        tpp_engine_destroy(eng_nb);
    }

    /* 2. MOMENTUM_BRAKE cancels active momentum with TPP_SCROLL_STOP_CANCELLED. */
    {
        tpp_engine_t *eng = create_default_engine(true, NULL);
        TPP_REQUIRE(eng != NULL);
        start_momentum_flick(eng, 3000000000ULL, false);
        tpp_event_batch_t b_cancel;
        bool need = tpp_set_physics_flags(eng, TPP_PHYSICS_FLAG_MOMENTUM_BRAKE, &b_cancel);
        const tpp_event_scroll_stop_t *stop = batch_find_scroll_stop(&b_cancel);
        TPP_REQUIRE(stop != NULL);
        TPP_CHECK_EQ_U64(stop->reason, TPP_SCROLL_STOP_CANCELLED);
        TPP_CHECK(stop->vertical && !stop->horizontal);
        TPP_CHECK(!need && !b_cancel.need_vsync_tick);
        tpp_engine_destroy(eng);
    }

    /* 3. Clearing MOMENTUM_BRAKE via TPP_PHYSICS_FLAG_NONE restores momentum and does not arm DWT. */
    tpp_engine_t *eng_rel = create_default_engine(true, NULL);
    TPP_REQUIRE(eng_rel != NULL);
    uint64_t v_rel = start_momentum_flick(eng_rel, 5000000000ULL, false);
    tpp_event_batch_t b_hold;
    tpp_set_physics_flags(eng_rel, TPP_PHYSICS_FLAG_MOMENTUM_BRAKE, &b_hold);
    TPP_CHECK(batch_find_scroll_stop(&b_hold) != NULL);

    tpp_event_batch_t b_clear;
    bool need_clear = tpp_set_physics_flags(eng_rel, TPP_PHYSICS_FLAG_NONE, &b_clear);
    TPP_CHECK(!need_clear && !b_clear.need_vsync_tick);
    TPP_CHECK_EQ_U64(b_clear.count, 0);

    /* Pointer stroke immediately after brake release is not suppressed by DWT. */
    uint64_t t_ptr = v_rel + 40000000ULL;
    uint64_t v_ptr = t_ptr + vsync_dt;
    double moved_x = 0.0;
    for (int k = 0; k < 12; k++) {
        uint64_t ts = t_ptr + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(20, st, 50.0 + k * 1.5, 40.0, 0.6);
        tpp_push_contacts(eng_rel, ts, ts, &c, 1);
        while (v_ptr <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng_rel, v_ptr);
            double px = 0.0;
            batch_sum_pointer(&b, &px, NULL);
            moved_x += fabs(px);
            v_ptr += vsync_dt;
        }
    }
    tpp_push_contacts(eng_rel, t_ptr + 12ULL * sensor_dt, t_ptr + 12ULL * sensor_dt, NULL, 0);
    tick_vsync_at(eng_rel, v_ptr);
    TPP_CHECK(moved_x > 20.0);

    /* Subsequent flick launches momentum again after brake was cleared. */
    start_momentum_flick(eng_rel, t_ptr + 200000000ULL, false);
    TPP_CHECK(tpp_need_vsync_tick(eng_rel));
    tpp_engine_destroy(eng_rel);

    /* 4. tpp_notify_typing_activity() arms DWT without altering held physics flags. */
    tpp_engine_t *eng_iso = create_default_engine(true, NULL);
    TPP_REQUIRE(eng_iso != NULL);
    uint64_t t_base = 8000000000ULL;
    tpp_event_batch_t b_m;
    tpp_set_physics_flags(eng_iso, TPP_PHYSICS_FLAG_MOMENTUM_BRAKE, &b_m);
    tpp_notify_typing_activity(eng_iso, t_base);

    /* Inside DWT window (+50 ms): touch is suppressed. */
    uint64_t t_dwt = t_base + 50000000ULL;
    uint64_t v_dwt = t_dwt + vsync_dt;
    double dwt_moved = 0.0;
    for (int k = 0; k < 10; k++) {
        uint64_t ts = t_dwt + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(30, st, 50.0 + k * 1.5, 40.0, 0.6);
        tpp_push_contacts(eng_iso, ts, ts, &c, 1);
        while (v_dwt <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng_iso, v_dwt);
            double px = 0.0;
            batch_sum_pointer(&b, &px, NULL);
            dwt_moved += fabs(px);
            v_dwt += vsync_dt;
        }
    }
    tpp_push_contacts(eng_iso, t_dwt + 10ULL * sensor_dt, t_dwt + 10ULL * sensor_dt, NULL, 0);
    tick_vsync_at(eng_iso, v_dwt);
    TPP_CHECK(dwt_moved == 0.0);

    /* After DWT window (+450 ms): MOMENTUM_BRAKE is still held, so a fast flick does not coast. */
    uint64_t t_flick = t_base + 450000000ULL;
    uint64_t v_f = t_flick + 12000000ULL;
    double active_scroll_y = 0.0;
    for (int k = 0; k < 15; k++) {
        uint64_t ts = t_flick + (uint64_t)k * sensor_dt;
        double y = 10.0 + 180.0 * ((double)(ts - t_flick) / 1e9);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(40, st, 55.0, y, 0.6),
            tpp_make_contact(41, st, 73.0, y, 0.6),
        };
        tpp_push_contacts(eng_iso, ts, ts, cs, 2);
        while (v_f <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng_iso, v_f);
            double sy = 0.0;
            batch_sum_scroll(&b, NULL, &sy);
            active_scroll_y += fabs(sy);
            v_f += vsync_dt;
        }
    }
    TPP_CHECK(active_scroll_y > 10.0);
    uint64_t t_lift = t_flick + 15ULL * sensor_dt;
    tpp_push_contacts(eng_iso, t_lift, t_lift, NULL, 0);
    bool saw_stop_on_lift = false;
    for (int i = 0; i < 4; i++) {
        tpp_event_batch_t b = tick_vsync_at(eng_iso, v_f);
        const tpp_event_scroll_stop_t *stop = batch_find_scroll_stop(&b);
        if (stop != NULL) {
            TPP_CHECK_EQ_U64(stop->reason, TPP_SCROLL_STOP_CANCELLED);
            TPP_CHECK(stop->vertical && !stop->horizontal);
            saw_stop_on_lift = true;
        }
        v_f += vsync_dt;
    }
    TPP_CHECK(saw_stop_on_lift);
    TPP_CHECK(!tpp_need_vsync_tick(eng_iso));
    tpp_engine_destroy(eng_iso);

    /* 5. MOMENTUM_BRAKE also suppresses edge-scroll momentum launch and emits CANCELLED. */
    {
        tpp_config_t edge_cfg;
        tpp_config_default(&edge_cfg);
        edge_cfg.scroll_method = TPP_SCROLL_EDGE;
        tpp_engine_t *eng_edge = create_default_engine(true, &edge_cfg);
        TPP_REQUIRE(eng_edge != NULL);
        tpp_set_physics_flags(eng_edge, TPP_PHYSICS_FLAG_MOMENTUM_BRAKE, NULL);

        uint64_t t0 = 9000000000ULL;
        uint64_t v = t0 + 12000000ULL;
        double edge_sy = 0.0;
        for (int k = 0; k < 15; k++) {
            uint64_t ts = t0 + (uint64_t)k * sensor_dt;
            double y = 12.0 + 180.0 * ((double)(ts - t0) / 1e9);
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t c = tpp_make_contact(50, st, 153.0, y, 0.6);
            tpp_push_contacts(eng_edge, ts, ts, &c, 1);
            while (v <= ts + vsync_dt) {
                tpp_event_batch_t b = tick_vsync_at(eng_edge, v);
                double sy = 0.0;
                batch_sum_scroll(&b, NULL, &sy);
                edge_sy += fabs(sy);
                v += vsync_dt;
            }
        }
        TPP_CHECK(edge_sy > 10.0);
        uint64_t tl = t0 + 15ULL * sensor_dt;
        tpp_push_contacts(eng_edge, tl, tl, NULL, 0);
        bool saw_edge_stop = false;
        for (int i = 0; i < 4; i++) {
            tpp_event_batch_t b = tick_vsync_at(eng_edge, v);
            const tpp_event_scroll_stop_t *stop = batch_find_scroll_stop(&b);
            if (stop != NULL) {
                TPP_CHECK_EQ_U64(stop->reason, TPP_SCROLL_STOP_CANCELLED);
                TPP_CHECK(stop->vertical && !stop->horizontal);
                saw_edge_stop = true;
            }
            v += vsync_dt;
        }
        TPP_CHECK(saw_edge_stop);
        TPP_CHECK(!tpp_need_vsync_tick(eng_edge));
        tpp_engine_destroy(eng_edge);
    }
}

static void test_fine_pointer_and_fine_scroll_physics_flags(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1. FINE_POINTER scales single-finger pointer motion by fine_pointer_scale (0.25 and 2.0)
     * and leaves output bit-for-bit identical when unset.
     */
    {
        tpp_config_t cfg_boost;
        tpp_config_default(&cfg_boost);
        cfg_boost.fine_pointer_scale = 2.0;

        tpp_engine_t *eng_base = create_default_engine(true, NULL);
        tpp_engine_t *eng_fine = create_default_engine(true, NULL);
        tpp_engine_t *eng_boost = create_default_engine(true, &cfg_boost);
        tpp_engine_t *eng_scroll_flag = create_default_engine(true, NULL);
        TPP_REQUIRE(eng_base && eng_fine && eng_boost && eng_scroll_flag);

        tpp_set_physics_flags(eng_fine, TPP_PHYSICS_FLAG_FINE_POINTER, NULL);
        tpp_set_physics_flags(eng_boost, TPP_PHYSICS_FLAG_FINE_POINTER, NULL);
        tpp_set_physics_flags(eng_scroll_flag, TPP_PHYSICS_FLAG_FINE_SCROLL, NULL);

        double base_dx = 0.0, fine_dx = 0.0, boost_dx = 0.0, sflag_dx = 0.0;
        double base_dy = 0.0, fine_dy = 0.0, boost_dy = 0.0, sflag_dy = 0.0;
        uint64_t t0 = 1000000000ULL;
        uint64_t v = t0 + vsync_dt;
        for (int k = 0; k < 20; k++) {
            uint64_t ts = t0 + (uint64_t)k * sensor_dt;
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t c = tpp_make_contact(1, st, 40.0 + k * 0.8, 30.0 + k * 0.4, 0.6);
            tpp_push_contacts(eng_base, ts, ts, &c, 1);
            tpp_push_contacts(eng_fine, ts, ts, &c, 1);
            tpp_push_contacts(eng_boost, ts, ts, &c, 1);
            tpp_push_contacts(eng_scroll_flag, ts, ts, &c, 1);
            while (v <= ts + vsync_dt) {
                tpp_event_batch_t b0 = tick_vsync_at(eng_base, v);
                tpp_event_batch_t b1 = tick_vsync_at(eng_fine, v);
                tpp_event_batch_t b2 = tick_vsync_at(eng_boost, v);
                tpp_event_batch_t b3 = tick_vsync_at(eng_scroll_flag, v);
                double dx, dy;
                batch_sum_pointer(&b0, &dx, &dy); base_dx += dx; base_dy += dy;
                batch_sum_pointer(&b1, &dx, &dy); fine_dx += dx; fine_dy += dy;
                batch_sum_pointer(&b2, &dx, &dy); boost_dx += dx; boost_dy += dy;
                batch_sum_pointer(&b3, &dx, &dy); sflag_dx += dx; sflag_dy += dy;
                v += vsync_dt;
            }
        }
        TPP_CHECK(base_dx > 20.0);
        TPP_CHECK_NEAR(fine_dx, base_dx * 0.25, 1e-9);
        TPP_CHECK_NEAR(fine_dy, base_dy * 0.25, 1e-9);
        TPP_CHECK_NEAR(boost_dx, base_dx * 2.0, 1e-9);
        TPP_CHECK_NEAR(boost_dy, base_dy * 2.0, 1e-9);
        TPP_CHECK(sflag_dx == base_dx && sflag_dy == base_dy);

        tpp_engine_destroy(eng_base);
        tpp_engine_destroy(eng_fine);
        tpp_engine_destroy(eng_boost);
        tpp_engine_destroy(eng_scroll_flag);
    }

    /* 2. FINE_POINTER scales 3-finger drag and toggles mid-drag without dropping BTN_LEFT or jumping. */
    {
        tpp_config_t cfg;
        tpp_config_default(&cfg);
        cfg.multifinger_drag = TPP_MULTIFINGER_DRAG_3_FINGERS;
        tpp_engine_t *eng_ref = create_default_engine(true, &cfg);
        tpp_engine_t *eng_tog = create_default_engine(true, &cfg);
        TPP_REQUIRE(eng_ref && eng_tog);

        uint64_t t0 = 2000000000ULL;
        uint64_t v = t0 + vsync_dt;
        int ref_presses = 0, ref_releases = 0;
        int tog_presses = 0, tog_releases = 0;
        double phase1_ref = 0.0, phase1_tog = 0.0;
        double phase2_ref = 0.0, phase2_tog = 0.0;
        double phase3_ref = 0.0, phase3_tog = 0.0;

        for (int k = 0; k < 45; k++) {
            if (k == 15) {
                tpp_event_batch_t b_on;
                tpp_set_physics_flags(eng_tog, TPP_PHYSICS_FLAG_FINE_POINTER, &b_on);
                TPP_CHECK_EQ_U64(b_on.count, 0);
            } else if (k == 30) {
                tpp_event_batch_t b_off;
                tpp_set_physics_flags(eng_tog, TPP_PHYSICS_FLAG_NONE, &b_off);
                TPP_CHECK_EQ_U64(b_off.count, 0);
            }
            uint64_t ts = t0 + (uint64_t)k * sensor_dt;
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            double x = 30.0 + (double)k * 0.7;
            tpp_contact_t cs[3] = {
                tpp_make_contact(10, st, x, 40.0, 0.6),
                tpp_make_contact(11, st, x + 15.0, 40.0, 0.6),
                tpp_make_contact(12, st, x + 30.0, 40.0, 0.6),
            };
            tpp_push_contacts(eng_ref, ts, ts, cs, 3);
            tpp_push_contacts(eng_tog, ts, ts, cs, 3);
            while (v <= ts + vsync_dt) {
                tpp_event_batch_t br = tick_vsync_at(eng_ref, v);
                tpp_event_batch_t bt = tick_vsync_at(eng_tog, v);
                for (uint32_t i = 0; i < br.count; i++) {
                    if (br.events[i].type == TPP_EVENT_BUTTON) {
                        if (br.events[i].data.button.pressed) ref_presses++;
                        else ref_releases++;
                    }
                }
                for (uint32_t i = 0; i < bt.count; i++) {
                    if (bt.events[i].type == TPP_EVENT_BUTTON) {
                        if (bt.events[i].data.button.pressed) tog_presses++;
                        else tog_releases++;
                    }
                }
                double dxr = 0.0, dxt = 0.0;
                batch_sum_pointer(&br, &dxr, NULL);
                batch_sum_pointer(&bt, &dxt, NULL);
                if (k < 15) {
                    phase1_ref += dxr; phase1_tog += dxt;
                } else if (k >= 18 && k < 30) {
                    phase2_ref += dxr; phase2_tog += dxt;
                } else if (k >= 33) {
                    phase3_ref += dxr; phase3_tog += dxt;
                }
                v += vsync_dt;
            }
        }
        TPP_CHECK_EQ_I64(ref_presses, 1);
        TPP_CHECK_EQ_I64(ref_releases, 0);
        TPP_CHECK_EQ_I64(tog_presses, 1);
        TPP_CHECK_EQ_I64(tog_releases, 0);
        TPP_CHECK(phase1_ref > 5.0 && phase2_ref > 10.0 && phase3_ref > 10.0);
        TPP_CHECK(phase1_tog == phase1_ref);
        TPP_CHECK_NEAR(phase2_tog, phase2_ref * 0.25, 1e-9);
        TPP_CHECK(phase3_tog == phase3_ref);
        tpp_engine_destroy(eng_ref);
        tpp_engine_destroy(eng_tog);
    }

    /* 3. FINE_SCROLL scales active two-finger and edge scroll, leaves momentum coast untouched,
     * and composes orthogonally with MOMENTUM_BRAKE.
     */
    {
        tpp_engine_t *eng_base = create_default_engine(true, NULL);
        tpp_engine_t *eng_fine = create_default_engine(true, NULL);
        tpp_engine_t *eng_pflag = create_default_engine(true, NULL);
        TPP_REQUIRE(eng_base && eng_fine && eng_pflag);

        tpp_set_physics_flags(eng_fine, TPP_PHYSICS_FLAG_FINE_SCROLL, NULL);
        tpp_set_physics_flags(eng_pflag, TPP_PHYSICS_FLAG_FINE_POINTER, NULL);

        double base_sy = 0.0, fine_sy = 0.0, pflag_sy = 0.0;
        uint64_t t0 = 3000000000ULL;
        uint64_t v = t0 + vsync_dt;
        for (int k = 0; k < 18; k++) {
            uint64_t ts = t0 + (uint64_t)k * sensor_dt;
            double y = 12.0 + 170.0 * ((double)(ts - t0) / 1e9);
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(20, st, 55.0, y, 0.6),
                tpp_make_contact(21, st, 73.0, y, 0.6),
            };
            tpp_push_contacts(eng_base, ts, ts, cs, 2);
            tpp_push_contacts(eng_fine, ts, ts, cs, 2);
            tpp_push_contacts(eng_pflag, ts, ts, cs, 2);
            while (v <= ts + vsync_dt) {
                tpp_event_batch_t b0 = tick_vsync_at(eng_base, v);
                tpp_event_batch_t b1 = tick_vsync_at(eng_fine, v);
                tpp_event_batch_t b2 = tick_vsync_at(eng_pflag, v);
                double sy;
                batch_sum_scroll(&b0, NULL, &sy); base_sy += sy;
                batch_sum_scroll(&b1, NULL, &sy); fine_sy += sy;
                batch_sum_scroll(&b2, NULL, &sy); pflag_sy += sy;
                v += vsync_dt;
            }
        }
        TPP_CHECK(fabs(base_sy) > 20.0);
        TPP_CHECK_NEAR(fine_sy, base_sy * 0.25, 1e-9);
        TPP_CHECK(pflag_sy == base_sy);

        /* Lift: momentum coasts identically on base and FINE_SCROLL (not rescaled by FINE_SCROLL). */
        uint64_t t_lift = t0 + 18ULL * sensor_dt;
        tpp_push_contacts(eng_base, t_lift, t_lift, NULL, 0);
        tpp_push_contacts(eng_fine, t_lift, t_lift, NULL, 0);
        double coast_base = 0.0, coast_fine = 0.0;
        for (int i = 0; i < 6; i++) {
            tpp_event_batch_t b0 = tick_vsync_at(eng_base, v);
            tpp_event_batch_t b1 = tick_vsync_at(eng_fine, v);
            double sy0 = 0.0, sy1 = 0.0;
            batch_sum_scroll(&b0, NULL, &sy0);
            batch_sum_scroll(&b1, NULL, &sy1);
            if (i >= 2) {
                coast_base += sy0;
                coast_fine += sy1;
            }
            v += vsync_dt;
        }
        TPP_CHECK(fabs(coast_base) > 10.0);
        TPP_CHECK(coast_fine == coast_base);

        tpp_engine_destroy(eng_base);
        tpp_engine_destroy(eng_fine);
        tpp_engine_destroy(eng_pflag);
    }

    /* 4. Live tpp_engine_set_config() updates fine_pointer_scale while held, and reset clears flags. */
    {
        tpp_engine_t *eng = create_default_engine(true, NULL);
        tpp_engine_t *eng_ref = create_default_engine(true, NULL);
        TPP_REQUIRE(eng && eng_ref);

        tpp_set_physics_flags(eng, TPP_PHYSICS_FLAG_FINE_POINTER, NULL);
        tpp_config_t updated;
        tpp_config_default(&updated);
        updated.fine_pointer_scale = 0.5;
        TPP_CHECK(tpp_engine_set_config(eng, &updated, NULL));

        double dx_upd = 0.0, dx_ref = 0.0;
        uint64_t t0 = 4000000000ULL;
        uint64_t v = t0 + vsync_dt;
        for (int k = 0; k < 15; k++) {
            uint64_t ts = t0 + (uint64_t)k * sensor_dt;
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t c = tpp_make_contact(30, st, 40.0 + k * 0.9, 40.0, 0.6);
            tpp_push_contacts(eng, ts, ts, &c, 1);
            tpp_push_contacts(eng_ref, ts, ts, &c, 1);
            while (v <= ts + vsync_dt) {
                tpp_event_batch_t b = tick_vsync_at(eng, v);
                tpp_event_batch_t br = tick_vsync_at(eng_ref, v);
                double d0 = 0.0, d1 = 0.0;
                batch_sum_pointer(&b, &d0, NULL); dx_upd += d0;
                batch_sum_pointer(&br, &d1, NULL); dx_ref += d1;
                v += vsync_dt;
            }
        }
        TPP_CHECK(dx_ref > 15.0);
        TPP_CHECK_NEAR(dx_upd, dx_ref * 0.5, 1e-9);

        /* Reset clears held FINE_POINTER back to NONE so subsequent stroke runs at 1.0x. */
        tpp_engine_reset(eng, NULL);
        tpp_engine_reset(eng_ref, NULL);
        double after_rst = 0.0, after_ref = 0.0;
        uint64_t t1 = 5000000000ULL;
        v = t1 + vsync_dt;
        for (int k = 0; k < 15; k++) {
            uint64_t ts = t1 + (uint64_t)k * sensor_dt;
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t c = tpp_make_contact(31, st, 40.0 + k * 0.9, 40.0, 0.6);
            tpp_push_contacts(eng, ts, ts, &c, 1);
            tpp_push_contacts(eng_ref, ts, ts, &c, 1);
            while (v <= ts + vsync_dt) {
                tpp_event_batch_t b = tick_vsync_at(eng, v);
                tpp_event_batch_t br = tick_vsync_at(eng_ref, v);
                double d0 = 0.0, d1 = 0.0;
                batch_sum_pointer(&b, &d0, NULL); after_rst += d0;
                batch_sum_pointer(&br, &d1, NULL); after_ref += d1;
                v += vsync_dt;
            }
        }
        TPP_CHECK(after_rst == after_ref);
        tpp_engine_destroy(eng);
        tpp_engine_destroy(eng_ref);
    }

    /* 5. Coarse 12 steps/mm sensor + 60 Hz vs 144 Hz display parity under FINE_POINTER and FINE_SCROLL. */
    {
        tpp_device_info_t coarse_dev = {0};
        coarse_dev.width_mm = 111.4;
        coarse_dev.height_mm = 73.0;
        coarse_dev.is_clickpad = true;
        coarse_dev.x_steps = 1337; /* ~12 steps/mm -> quantization smoother active */
        coarse_dev.y_steps = 876;

        const uint64_t rates[2] = { 16666667ULL, 6944444ULL };
        double ptr_totals[2] = { 0.0, 0.0 };
        double scroll_totals[2] = { 0.0, 0.0 };

        for (int r = 0; r < 2; r++) {
            tpp_engine_t *eng_p = tpp_engine_create(&coarse_dev, NULL);
            tpp_engine_t *eng_p_ref = tpp_engine_create(&coarse_dev, NULL);
            tpp_engine_t *eng_s = tpp_engine_create(&coarse_dev, NULL);
            tpp_engine_t *eng_s_ref = tpp_engine_create(&coarse_dev, NULL);
            TPP_REQUIRE(eng_p && eng_p_ref && eng_s && eng_s_ref);
            tpp_set_physics_flags(eng_p, TPP_PHYSICS_FLAG_FINE_POINTER, NULL);
            tpp_set_physics_flags(eng_s, TPP_PHYSICS_FLAG_FINE_SCROLL, NULL);

            double ref_p = 0.0, ref_s = 0.0;
            uint64_t t0 = 6000000000ULL;
            uint64_t v = t0 + rates[r];
            for (int k = 0; k < 24; k++) {
                uint64_t ts = t0 + (uint64_t)k * sensor_dt;
                tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
                /* Quantize coordinates to 12 steps/mm grid to exercise coarse smoother. */
                double qx = quantize_mm(40.0 + (double)k * 0.25, 12.0);
                double qy = quantize_mm(20.0 + (double)k * 0.35, 12.0);
                tpp_contact_t cp = tpp_make_contact(60, st, qx, 35.0, 0.6);
                tpp_contact_t cs[2] = {
                    tpp_make_contact(61, st, 45.0, qy, 0.6),
                    tpp_make_contact(62, st, 63.0, qy, 0.6),
                };
                tpp_push_contacts(eng_p, ts, ts, &cp, 1);
                tpp_push_contacts(eng_p_ref, ts, ts, &cp, 1);
                tpp_push_contacts(eng_s, ts, ts, cs, 2);
                tpp_push_contacts(eng_s_ref, ts, ts, cs, 2);
                while (v <= ts + rates[r]) {
                    tpp_event_batch_t bp = tick_vsync_at(eng_p, v);
                    tpp_event_batch_t bpr = tick_vsync_at(eng_p_ref, v);
                    tpp_event_batch_t bs = tick_vsync_at(eng_s, v);
                    tpp_event_batch_t bsr = tick_vsync_at(eng_s_ref, v);
                    double d = 0.0;
                    batch_sum_pointer(&bp, &d, NULL); ptr_totals[r] += d;
                    batch_sum_pointer(&bpr, &d, NULL); ref_p += d;
                    batch_sum_scroll(&bs, NULL, &d); scroll_totals[r] += fabs(d);
                    batch_sum_scroll(&bsr, NULL, &d); ref_s += fabs(d);
                    v += rates[r];
                }
            }
            TPP_CHECK(ref_p > 5.0 && ref_s > 10.0);
            TPP_CHECK_NEAR(ptr_totals[r], ref_p * 0.25, 1e-9);
            TPP_CHECK_NEAR(scroll_totals[r], ref_s * 0.25, 1e-9);
            tpp_engine_destroy(eng_p);
            tpp_engine_destroy(eng_p_ref);
            tpp_engine_destroy(eng_s);
            tpp_engine_destroy(eng_s_ref);
        }
        TPP_CHECK_NEAR(ptr_totals[0], ptr_totals[1], ptr_totals[0] * 0.05);
        TPP_CHECK_NEAR(scroll_totals[0], scroll_totals[1], scroll_totals[0] * 0.05);
    }

    /* 6. FINE_POINTER and FINE_SCROLL leave 2-finger pinch and 3-finger swipe unaffected. */
    {
        tpp_engine_t *eng_base = create_default_engine(true, NULL);
        tpp_engine_t *eng_both = create_default_engine(true, NULL);
        TPP_REQUIRE(eng_base && eng_both);
        tpp_set_physics_flags(eng_both,
                              TPP_PHYSICS_FLAG_FINE_POINTER | TPP_PHYSICS_FLAG_FINE_SCROLL,
                              NULL);

        double base_swipe = 0.0, both_swipe = 0.0;
        uint64_t t0 = 7000000000ULL;
        uint64_t v = t0 + vsync_dt;
        for (int k = 0; k < 10; k++) {
            uint64_t ts = t0 + (uint64_t)k * sensor_dt;
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            double x = 35.0 + (double)k * 1.2;
            tpp_contact_t cs[3] = {
                tpp_make_contact(70, st, x, 40.0, 0.6),
                tpp_make_contact(71, st, x + 15.0, 40.0, 0.6),
                tpp_make_contact(72, st, x + 30.0, 40.0, 0.6),
            };
            tpp_push_contacts(eng_base, ts, ts, cs, 3);
            tpp_push_contacts(eng_both, ts, ts, cs, 3);
            while (v <= ts + vsync_dt) {
                tpp_event_batch_t b0 = tick_vsync_at(eng_base, v);
                tpp_event_batch_t b1 = tick_vsync_at(eng_both, v);
                for (uint32_t i = 0; i < b0.count; i++) {
                    if (b0.events[i].type == TPP_EVENT_GESTURE_SWIPE_UPDATE) {
                        base_swipe += b0.events[i].data.gesture_swipe_update.dx_mm;
                    }
                }
                for (uint32_t i = 0; i < b1.count; i++) {
                    if (b1.events[i].type == TPP_EVENT_GESTURE_SWIPE_UPDATE) {
                        both_swipe += b1.events[i].data.gesture_swipe_update.dx_mm;
                    }
                }
                v += vsync_dt;
            }
        }
        TPP_CHECK(base_swipe > 5.0);
        TPP_CHECK(both_swipe == base_swipe);

        tpp_engine_destroy(eng_base);
        tpp_engine_destroy(eng_both);
    }
}

static void test_out_null_contract(void) {
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);

    /* Launch momentum, then cancel with out == NULL via set_physics_flags -> state still mutates. */
    start_momentum_flick(eng, 1000000000ULL, false);
    TPP_CHECK(tpp_need_vsync_tick(eng));
    bool need_after_mod = tpp_set_physics_flags(eng, TPP_PHYSICS_FLAG_MOMENTUM_BRAKE, NULL);
    TPP_CHECK(!need_after_mod);
    TPP_CHECK(!tpp_need_vsync_tick(eng));

    /* Clear flags, launch momentum again, cancel with out == NULL via focus_changed. */
    tpp_set_physics_flags(eng, TPP_PHYSICS_FLAG_NONE, NULL);
    start_momentum_flick(eng, 2000000000ULL, false);
    TPP_CHECK(tpp_need_vsync_tick(eng));
    bool need_after_foc = tpp_notify_focus_changed(eng, NULL);
    TPP_CHECK(!need_after_foc);
    TPP_CHECK(!tpp_need_vsync_tick(eng));

    /* Launch momentum again, cancel via set_config(momentum_enabled = false, out == NULL). */
    start_momentum_flick(eng, 3000000000ULL, false);
    TPP_CHECK(tpp_need_vsync_tick(eng));
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.momentum_enabled = false;
    bool applied_cfg = tpp_engine_set_config(eng, &cfg, NULL);
    TPP_CHECK(applied_cfg);
    TPP_CHECK(!tpp_need_vsync_tick(eng));

    /* Push contacts + button + tick_vsync + reset with out == NULL. */
    uint64_t t4 = 4000000000ULL;
    tpp_contact_t cs2[2] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 68.0, 40.0, 0.6),
    };
    tpp_push_contacts(eng, t4, t4, cs2, 2);
    tpp_push_button(eng, t4, TPP_BTN_LEFT, true, NULL);
    tpp_tick_vsync(eng, t4 + 16000000ULL, t4 + 16000000ULL, NULL);
    /* Verify button state actually mutated by releasing into a non-NULL batch -> BTN_RIGHT release. */
    tpp_event_batch_t b_rel = push_btn_at(eng, t4 + 20000000ULL, TPP_BTN_LEFT, false);
    int idx_rel = batch_find_event(&b_rel, TPP_EVENT_BUTTON);
    TPP_REQUIRE(idx_rel >= 0);
    TPP_CHECK_EQ_U64(b_rel.events[idx_rel].data.button.code, TPP_BTN_RIGHT);
    TPP_CHECK(!b_rel.events[idx_rel].data.button.pressed);

    tpp_engine_reset(eng, NULL);
    TPP_CHECK(!tpp_need_vsync_tick(eng));
    tpp_engine_destroy(eng);
}

static void test_tuning_params_validation_and_isolation(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    tpp_device_info_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.width_mm = 111.4;
    dev.height_mm = 73.0;
    dev.lookback_ns = 0;
    dev.is_clickpad = true;

    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.natural_scroll = false;

    tpp_engine_t *eng = tpp_engine_create(&dev, &cfg);
    TPP_REQUIRE(eng != NULL);

    /* 1. sizeof guards on default / get / set without touching caller or engine memory. */
    tpp_params_t p;
    memset(&p, 0x5A, sizeof(p));
    TPP_CHECK(!tpp_params_default(&p, 0));
    TPP_CHECK(!tpp_params_default(&p, sizeof(p) - 1));
    TPP_CHECK(((const unsigned char *)&p)[0] == 0x5A);
    TPP_CHECK(!tpp_engine_get_params(eng, &p, 0));
    TPP_CHECK(!tpp_engine_get_params(eng, &p, sizeof(p) - 1));
    TPP_CHECK(((const unsigned char *)&p)[0] == 0x5A);

    TPP_CHECK(tpp_engine_get_params(eng, &p, sizeof(p)));
    TPP_CHECK(!p.scroll.quantize_integers);
    TPP_CHECK(tpp_params_validate(&p, sizeof(p)));
    TPP_CHECK(!tpp_params_validate(&p, 0));
    TPP_CHECK(!tpp_params_validate(&p, sizeof(p) - 1));

    /* Apply a valid custom tuning change (including 0.0 disable sentinels). */
    tpp_params_t tuned = p;
    tuned.ptr.click_breakout_mm = 2.5;
    tuned.momentum.tau_tail_s = 0.0;
    tuned.momentum.decel_max_pt_s2 = 0.0;
    TPP_CHECK(!tpp_engine_set_params(eng, &tuned, 0));
    TPP_CHECK(!tpp_engine_set_params(eng, &tuned, sizeof(tuned) - 1));
    TPP_CHECK(tpp_engine_set_params(eng, &tuned, sizeof(tuned)));

    tpp_params_t readback;
    TPP_CHECK(tpp_engine_get_params(eng, &readback, sizeof(readback)));
    TPP_CHECK_NEAR(readback.ptr.click_breakout_mm, 2.5, 1e-9);
    TPP_CHECK_NEAR(readback.momentum.tau_tail_s, 0.0, 1e-9);
    TPP_CHECK_NEAR(readback.momentum.decel_max_pt_s2, 0.0, 1e-9);

    /* 2. Invalid params fail atomically without mutating live params. */
    tpp_params_t bad = tuned;
    bad.ptr.click_breakout_mm = 3.0;
    bad.palm.edge_x_mm = NAN;
    TPP_CHECK(!tpp_engine_set_params(eng, &bad, sizeof(bad)));

    bad = tuned;
    bad.ptr.click_breakout_mm = 3.0;
    bad.momentum.tau_s = 0.0;
    TPP_CHECK(!tpp_engine_set_params(eng, &bad, sizeof(bad)));

    bad = tuned;
    bad.ptr.click_breakout_mm = 3.0;
    bad.ptr.curve.max_gain = ((bad.ptr.curve.out_dpi / 25.4) * bad.ptr.curve.lin) - 0.1;
    TPP_CHECK(!tpp_engine_set_params(eng, &bad, sizeof(bad)));

    TPP_CHECK(tpp_engine_get_params(eng, &readback, sizeof(readback)));
    TPP_CHECK_NEAR(readback.ptr.click_breakout_mm, 2.5, 1e-9);

    /* 3. Calling tpp_params_default() + tpp_engine_set_params() preserves geometry and natural_scroll. */
    tpp_params_t defaults;
    TPP_CHECK(tpp_params_default(&defaults, sizeof(defaults)));
    TPP_CHECK(tpp_engine_set_params(eng, &defaults, sizeof(defaults)));

    /* Right-edge palm rejection at x = 105 mm on 111.4 mm pad (inside 12 mm right margin). */
    uint64_t t0 = 1000000000ULL;
    uint64_t v = t0 + vsync_dt;
    double palm_moved = 0.0;
    for (int k = 0; k < 12; k++) {
        uint64_t ts = t0 + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, 105.0, 20.0 + k * 1.5, 0.6);
        tpp_push_contacts(eng, ts, ts, &c, 1);
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v);
            double px = 0.0;
            double py = 0.0;
            batch_sum_pointer(&b, &px, &py);
            palm_moved += fabs(px) + fabs(py);
            v += vsync_dt;
        }
    }
    tpp_push_contacts(eng, t0 + 12ULL * sensor_dt, t0 + 12ULL * sensor_dt, NULL, 0);
    tick_vsync_at(eng, v);
    TPP_CHECK(palm_moved == 0.0);

    /* Two-finger swipe UP (+y_mm) still emits negative Wayland scroll dy (natural_scroll == false). */
    uint64_t t1 = 2000000000ULL;
    uint64_t next_s = t1;
    uint64_t next_v = t1 + 11000000ULL;
    int k = 0;
    double scroll_sum_y = 0.0;
    for (int f = 0; f < 20; f++) {
        while (next_s <= next_v) {
            double y = 15.0 + k * 0.9;
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(10, st, 40.0, y, 0.6),
                tpp_make_contact(11, st, 58.0, y, 0.6),
            };
            tpp_push_contacts(eng, next_s, next_s, cs, 2);
            k++;
            next_s += sensor_dt;
        }
        tpp_event_batch_t b = tick_vsync_at(eng, next_v);
        double sy = 0.0;
        batch_sum_scroll(&b, NULL, &sy);
        scroll_sum_y += sy;
        next_v += vsync_dt;
    }
    TPP_CHECK(scroll_sum_y < -80.0);

    tpp_engine_destroy(eng);

    /* 4. Post-reset firmware deadband compensation preserves 2f tap-to-right-click when
     *    stationary (0.0 mm) while unlocking scroll on a single 12 steps/mm step (0.083 mm).
     */
    dev.firmware_deadband_mm = 0.40;
    tpp_config_default(&cfg);
    cfg.scroll_touchdown_mm = 0.45;
    eng = tpp_engine_create(&dev, &cfg);
    TPP_REQUIRE(eng != NULL);
    tpp_engine_reset(eng, NULL);

    uint64_t t_tap = 3000000000ULL;
    tpp_contact_t tap2[2] = {
        tpp_make_contact(20, TPP_CONTACT_MAKE_TOUCH, 45.0, 35.0, 0.6),
        tpp_make_contact(21, TPP_CONTACT_MAKE_TOUCH, 63.0, 35.0, 0.6),
    };
    tpp_push_contacts(eng, t_tap, t_tap, tap2, 2);
    tick_vsync_at(eng, t_tap + 10000000ULL);
    tap2[0].state = TPP_CONTACT_TOUCHING;
    tap2[1].state = TPP_CONTACT_TOUCHING;
    tpp_push_contacts(eng, t_tap + 30000000ULL, t_tap + 30000000ULL, tap2, 2);
    tick_vsync_at(eng, t_tap + 40000000ULL);
    tpp_push_contacts(eng, t_tap + 50000000ULL, t_tap + 50000000ULL, NULL, 0);
    tpp_event_batch_t tap_b = tick_vsync_at(eng, t_tap + 60000000ULL);
    bool saw_right_click = false;
    for (uint32_t i = 0; i < tap_b.count; i++) {
        if (tap_b.events[i].type == TPP_EVENT_BUTTON &&
            tap_b.events[i].data.button.code == TPP_BTN_RIGHT &&
            tap_b.events[i].data.button.pressed) {
            saw_right_click = true;
        }
    }
    TPP_CHECK(saw_right_click);

    uint64_t t_sc = 4000000000ULL;
    tpp_contact_t sc2[2] = {
        tpp_make_contact(30, TPP_CONTACT_MAKE_TOUCH, 45.0, 35.0, 0.6),
        tpp_make_contact(31, TPP_CONTACT_MAKE_TOUCH, 63.0, 35.0, 0.6),
    };
    tpp_push_contacts(eng, t_sc, t_sc, sc2, 2);
    tick_vsync_at(eng, t_sc + 10000000ULL);
    sc2[0].state = TPP_CONTACT_TOUCHING;
    sc2[1].state = TPP_CONTACT_TOUCHING;
    sc2[0].y_mm += 0.083;
    sc2[1].y_mm += 0.083;
    tpp_push_contacts(eng, t_sc + 25000000ULL, t_sc + 25000000ULL, sc2, 2);
    tick_vsync_at(eng, t_sc + 35000000ULL);
    sc2[0].y_mm += 0.25;
    sc2[1].y_mm += 0.25;
    tpp_push_contacts(eng, t_sc + 45000000ULL, t_sc + 45000000ULL, sc2, 2);
    tpp_event_batch_t sc_b = tick_vsync_at(eng, t_sc + 55000000ULL);
    double sc_dy = 0.0;
    batch_sum_scroll(&sc_b, NULL, &sc_dy);
    TPP_CHECK(fabs(sc_dy) > 0.0);

    tpp_engine_destroy(eng);
}

static void test_config_validation_and_version_macros(void) {
    /* 1. Version macros expand to non-negative integer constants. */
    _Static_assert(TPP_VERSION_MAJOR + TPP_VERSION_MINOR + TPP_VERSION_PATCH >= 0,
                   "TPP_VERSION_* macros must be non-negative integer constants");

    /* 2. tpp_config_validate() accepts defaults and 0.0 timeout sentinels. */
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    TPP_CHECK(tpp_config_validate(&cfg));

    tpp_config_t zero_timeouts = cfg;
    zero_timeouts.dwt_timeout_s = 0.0;
    zero_timeouts.tap_drag_timeout_s = 0.0;
    zero_timeouts.tap_drag_lock_timeout_s = 0.0;
    zero_timeouts.multifinger_drag_timeout_s = 0.0;
    zero_timeouts.pointer_touchdown_mm = 0.0;
    zero_timeouts.scroll_touchdown_mm = 0.0;
    zero_timeouts.reversal_cushion_mm = 0.0;
    TPP_CHECK(tpp_config_validate(&zero_timeouts));

    tpp_config_t max_deadbands = cfg;
    max_deadbands.fine_pointer_scale = TPP_MAX_FINE_SCALE;
    max_deadbands.fine_scroll_scale = TPP_MAX_FINE_SCALE;
    max_deadbands.pointer_touchdown_mm = TPP_MAX_TOUCHDOWN_MM;
    max_deadbands.scroll_touchdown_mm = TPP_MAX_TOUCHDOWN_MM;
    max_deadbands.reversal_cushion_mm = TPP_MAX_REVERSAL_CUSHION_MM;
    max_deadbands.scroll_friction_smooth_tau_s = TPP_MAX_FRICTION_SMOOTH_TAU_S;
    TPP_CHECK(tpp_config_validate(&max_deadbands));
    TPP_CHECK_NEAR(cfg.fine_pointer_scale, TPP_DEFAULT_FINE_SCALE, 1e-12);
    TPP_CHECK_NEAR(cfg.fine_scroll_scale, TPP_DEFAULT_FINE_SCALE, 1e-12);
    TPP_CHECK_NEAR(cfg.scroll_friction_smooth_tau_s, TPP_DEFAULT_FRICTION_SMOOTH_TAU_S, 1e-12);

    tpp_config_t min_fine = cfg;
    min_fine.fine_pointer_scale = TPP_MIN_FINE_SCALE;
    min_fine.fine_scroll_scale = TPP_MIN_FINE_SCALE;
    TPP_CHECK(tpp_config_validate(&min_fine));

    tpp_config_t zero_friction = cfg;
    zero_friction.scroll_friction_smooth_tau_s = 0.0;
    TPP_CHECK(tpp_config_validate(&zero_friction));

    /* Rejects NULL, non-positive/non-finite scales, out-of-range fine scales, negative/non-finite timeouts, and invalid enums. */
    TPP_CHECK(!tpp_config_validate(NULL));

    const double bad_scales[5] = { 0.0, -1.0, NAN, INFINITY, -INFINITY };
    for (int i = 0; i < 5; i++) {
        tpp_config_t bad = cfg;
        bad.pointer_scale = bad_scales[i];
        TPP_CHECK(!tpp_config_validate(&bad));

        bad = cfg;
        bad.scroll_scale = bad_scales[i];
        TPP_CHECK(!tpp_config_validate(&bad));
    }

    const double bad_fine_scales[7] = {
        0.0, TPP_MIN_FINE_SCALE - 0.01, TPP_MAX_FINE_SCALE + 0.01, -1.0, NAN, INFINITY, -INFINITY
    };
    for (int i = 0; i < 7; i++) {
        tpp_config_t bad = cfg;
        bad.fine_pointer_scale = bad_fine_scales[i];
        TPP_CHECK(!tpp_config_validate(&bad));

        bad = cfg;
        bad.fine_scroll_scale = bad_fine_scales[i];
        TPP_CHECK(!tpp_config_validate(&bad));
    }

    const double bad_timeouts[4] = { -0.001, NAN, INFINITY, -INFINITY };
    for (int i = 0; i < 4; i++) {
        tpp_config_t bad = cfg;
        bad.dwt_timeout_s = bad_timeouts[i];
        TPP_CHECK(!tpp_config_validate(&bad));

        bad = cfg;
        bad.tap_drag_timeout_s = bad_timeouts[i];
        TPP_CHECK(!tpp_config_validate(&bad));

        bad = cfg;
        bad.tap_drag_lock_timeout_s = bad_timeouts[i];
        TPP_CHECK(!tpp_config_validate(&bad));

        bad = cfg;
        bad.multifinger_drag_timeout_s = bad_timeouts[i];
        TPP_CHECK(!tpp_config_validate(&bad));

        bad = cfg;
        bad.pointer_touchdown_mm = bad_timeouts[i];
        TPP_CHECK(!tpp_config_validate(&bad));

        bad = cfg;
        bad.scroll_touchdown_mm = bad_timeouts[i];
        TPP_CHECK(!tpp_config_validate(&bad));

        bad = cfg;
        bad.reversal_cushion_mm = bad_timeouts[i];
        TPP_CHECK(!tpp_config_validate(&bad));

        bad = cfg;
        bad.scroll_friction_smooth_tau_s = bad_timeouts[i];
        TPP_CHECK(!tpp_config_validate(&bad));
    }

    tpp_config_t over = cfg;
    over.pointer_touchdown_mm = TPP_MAX_TOUCHDOWN_MM + 0.001;
    TPP_CHECK(!tpp_config_validate(&over));
    over = cfg;
    over.scroll_touchdown_mm = TPP_MAX_TOUCHDOWN_MM + 0.001;
    TPP_CHECK(!tpp_config_validate(&over));
    over = cfg;
    over.reversal_cushion_mm = TPP_MAX_REVERSAL_CUSHION_MM + 0.001;
    TPP_CHECK(!tpp_config_validate(&over));
    over = cfg;
    over.scroll_friction_smooth_tau_s = TPP_MAX_FRICTION_SMOOTH_TAU_S + 0.001;
    TPP_CHECK(!tpp_config_validate(&over));

    tpp_config_t bad_enum = cfg;
    bad_enum.tap_drag_lock = TPP_DRAG_LOCK_STICKY + 1U;
    TPP_CHECK(!tpp_config_validate(&bad_enum));

    bad_enum = cfg;
    bad_enum.tap_button_map = TPP_TAP_MAP_LMR + 1U;
    TPP_CHECK(!tpp_config_validate(&bad_enum));

    bad_enum = cfg;
    bad_enum.click_method = TPP_CLICK_METHOD_NONE + 1U;
    TPP_CHECK(!tpp_config_validate(&bad_enum));

    bad_enum = cfg;
    bad_enum.accel_profile = TPP_ACCEL_FLAT + 1U;
    TPP_CHECK(!tpp_config_validate(&bad_enum));

    bad_enum = cfg;
    bad_enum.scroll_method = TPP_SCROLL_NONE + 1U;
    TPP_CHECK(!tpp_config_validate(&bad_enum));

    bad_enum = cfg;
    bad_enum.multifinger_drag = TPP_MULTIFINGER_DRAG_4_FINGERS + 1U;
    TPP_CHECK(!tpp_config_validate(&bad_enum));

    /* Verify tpp_device_info_validate() and tpp_engine_create() reject invalid device geometry/bounds. */
    TPP_CHECK(!tpp_device_info_validate(NULL));
    tpp_device_info_t valid_dev = { .width_mm = 120.0, .height_mm = 80.0 };
    TPP_CHECK(tpp_device_info_validate(&valid_dev));

    tpp_device_info_t bad_dev = valid_dev;
    bad_dev.width_mm = 0.0;
    TPP_CHECK(!tpp_device_info_validate(&bad_dev));
    TPP_CHECK(tpp_engine_create(&bad_dev, NULL) == NULL);

    bad_dev = valid_dev;
    bad_dev.height_mm = NAN;
    TPP_CHECK(!tpp_device_info_validate(&bad_dev));
    TPP_CHECK(tpp_engine_create(&bad_dev, NULL) == NULL);

    bad_dev = valid_dev;
    bad_dev.lookback_ns = TPP_MAX_LOOKBACK_NS;
    TPP_CHECK(tpp_device_info_validate(&bad_dev));
    bad_dev.lookback_ns = TPP_MAX_LOOKBACK_NS + 1ULL;
    TPP_CHECK(!tpp_device_info_validate(&bad_dev));
    TPP_CHECK(tpp_engine_create(&bad_dev, NULL) == NULL);

    bad_dev = valid_dev;
    bad_dev.firmware_deadband_mm = TPP_MAX_FIRMWARE_DEADBAND_MM + 0.01;
    TPP_CHECK(!tpp_device_info_validate(&bad_dev));
    TPP_CHECK(tpp_engine_create(&bad_dev, NULL) == NULL);

    /* Verify tpp_engine_create() enforces tpp_config_validate() across each failure class. */
    tpp_config_t bad_create = cfg;
    bad_create.pointer_scale = -1.0;
    TPP_CHECK(create_default_engine(true, &bad_create) == NULL);
    bad_create = cfg;
    bad_create.multifinger_drag_timeout_s = -0.05;
    TPP_CHECK(create_default_engine(true, &bad_create) == NULL);
    TPP_CHECK(create_default_engine(true, &bad_enum) == NULL);

    /* 3. tpp_engine_set_config() rejects NULL and invalid configs, preserving prior valid config
     *    and still populating out->need_vsync_tick accurately.
     */
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    tpp_event_batch_t b_null;
    TPP_CHECK(!tpp_engine_set_config(eng, NULL, &b_null));
    TPP_CHECK_EQ_U64(b_null.count, 0);
    TPP_CHECK(!b_null.need_vsync_tick);

    tpp_config_t invalid_cfg = cfg;
    invalid_cfg.pointer_scale = NAN;
    invalid_cfg.scroll_scale = -1.0;
    tpp_event_batch_t b_inv;
    TPP_CHECK(!tpp_engine_set_config(eng, &invalid_cfg, &b_inv));
    TPP_CHECK_EQ_U64(b_inv.count, 0);
    TPP_CHECK(!b_inv.need_vsync_tick);

    /* Rejecting an invalid config mid-momentum returns false while keeping need_vsync_tick true. */
    tpp_engine_t *eng_mom = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng_mom != NULL);
    start_momentum_flick(eng_mom, 500000000ULL, false);
    TPP_CHECK(tpp_need_vsync_tick(eng_mom));
    tpp_event_batch_t b_inv_mom;
    TPP_CHECK(!tpp_engine_set_config(eng_mom, &invalid_cfg, &b_inv_mom));
    TPP_CHECK_EQ_U64(b_inv_mom.count, 0);
    TPP_CHECK(b_inv_mom.need_vsync_tick);
    TPP_CHECK(tpp_need_vsync_tick(eng_mom));
    tpp_engine_destroy(eng_mom);

    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;
    uint64_t t0 = 1000000000ULL;
    uint64_t v = t0 + vsync_dt;
    double moved_x = 0.0;
    for (int k = 0; k < 12; k++) {
        uint64_t ts = t0 + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, 50.0 + k * 1.5, 40.0, 0.6);
        tpp_push_contacts(eng, ts, ts, &c, 1);
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v);
            double px = 0.0;
            batch_sum_pointer(&b, &px, NULL);
            moved_x += px;
            v += vsync_dt;
        }
    }
    tpp_push_contacts(eng, t0 + 12ULL * sensor_dt, t0 + 12ULL * sensor_dt, NULL, 0);
    tick_vsync_at(eng, v);
    TPP_CHECK(moved_x > 20.0);

    /* 4. Setting tap_drag_timeout_s = 0.0 mid-TPP_TAP_TAPPED flushes [PRESS, RELEASE] cleanly. */
    uint64_t t1 = 3000000000ULL;
    for (int k = 0; k < 3; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(2, st, 60.0, 40.0, 0.6);
        tpp_push_contacts(eng, t1 + (uint64_t)k * sensor_dt, t1 + (uint64_t)k * sensor_dt, &c, 1);
    }
    tpp_push_contacts(eng, t1 + 3ULL * sensor_dt, t1 + 3ULL * sensor_dt, NULL, 0);

    uint64_t v1 = t1 + vsync_dt;
    for (int i = 0; i < 4; i++) {
        tpp_event_batch_t b = tick_vsync_at(eng, v1);
        TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);
        v1 += vsync_dt;
    }
    TPP_CHECK(tpp_need_vsync_tick(eng));

    tpp_config_t disable_drag_timeout = cfg;
    disable_drag_timeout.tap_drag_timeout_s = 0.0;
    tpp_event_batch_t b_flush;
    bool applied_flush = tpp_engine_set_config(eng, &disable_drag_timeout, &b_flush);
    TPP_CHECK(applied_flush);
    TPP_CHECK_EQ_I64(batch_count_type(&b_flush, TPP_EVENT_BUTTON), 2);
    if (b_flush.count >= 2) {
        TPP_CHECK_EQ_U64(b_flush.events[0].data.button.code, TPP_BTN_LEFT);
        TPP_CHECK(b_flush.events[0].data.button.pressed);
        TPP_CHECK_EQ_U64(b_flush.events[1].data.button.code, TPP_BTN_LEFT);
        TPP_CHECK(!b_flush.events[1].data.button.pressed);
    }
    TPP_CHECK(!b_flush.need_vsync_tick);
    TPP_CHECK(!tpp_need_vsync_tick(eng));

    tpp_engine_destroy(eng);
}

static void test_click_methods_left_handed_and_middle_emulation(void) {
    /* 1. Clickpad BUTTON_AREAS works in bottom-right corner inside palm.edge_x_mm,
     *    still rejects oversized palms (TPP_ROLE_PALM_LOCKED), and supports left_handed
     *    and 2-zone middle_button_emulation.
     */
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.click_method = TPP_CLICK_METHOD_BUTTON_AREAS;
    tpp_engine_t *pad = create_default_engine(true, &cfg);
    TPP_REQUIRE(pad != NULL);

    uint64_t t = 1000000000ULL;
    tpp_contact_t corner_finger = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 115.0, 4.0, 0.6);
    tpp_push_contacts(pad, t, t, &corner_finger, 1);
    tpp_event_batch_t b = push_btn_at(pad, t + 1000000ULL, TPP_BTN_LEFT, true);
    int btn_idx = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(b.events[btn_idx].data.button.code, TPP_BTN_RIGHT);
    TPP_CHECK(b.events[btn_idx].data.button.pressed);
    b = push_btn_at(pad, t + 20000000ULL, TPP_BTN_LEFT, false);
    btn_idx = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(b.events[btn_idx].data.button.code, TPP_BTN_RIGHT);
    TPP_CHECK(!b.events[btn_idx].data.button.pressed);

    /* Oversized palm (size > 1.85) in bottom-right corner is ignored -> emits BTN_LEFT. */
    t += 50000000ULL;
    tpp_contact_t big_palm = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 115.0, 4.0, 2.5);
    tpp_push_contacts(pad, t, t, &big_palm, 1);
    b = push_btn_at(pad, t + 1000000ULL, TPP_BTN_LEFT, true);
    btn_idx = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(b.events[btn_idx].data.button.code, TPP_BTN_LEFT);
    push_btn_at(pad, t + 20000000ULL, TPP_BTN_LEFT, false);

    /* Simultaneous bottom-left + bottom-right contacts with middle_button_emulation emit MIDDLE. */
    cfg.middle_button_emulation = true;
    tpp_engine_set_config(pad, &cfg, NULL);
    t += 50000000ULL;
    tpp_contact_t lr_contacts[2] = {
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 15.0, 4.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 105.0, 4.0, 0.6),
    };
    tpp_push_contacts(pad, t, t, lr_contacts, 2);
    b = push_btn_at(pad, t + 1000000ULL, TPP_BTN_LEFT, true);
    btn_idx = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(b.events[btn_idx].data.button.code, TPP_BTN_MIDDLE);
    push_btn_at(pad, t + 20000000ULL, TPP_BTN_LEFT, false);

    /* TPP_CLICK_METHOD_NONE forces BTN_LEFT even with two fingers down. */
    cfg.click_method = TPP_CLICK_METHOD_NONE;
    tpp_engine_set_config(pad, &cfg, NULL);
    t += 50000000ULL;
    tpp_push_contacts(pad, t, t, lr_contacts, 2);
    b = push_btn_at(pad, t + 1000000ULL, TPP_BTN_LEFT, true);
    btn_idx = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(b.events[btn_idx].data.button.code, TPP_BTN_LEFT);
    push_btn_at(pad, t + 20000000ULL, TPP_BTN_LEFT, false);
    tpp_engine_destroy(pad);

    /* 2. Non-buttonpad 50 ms middle-button emulation wakes VSync and flushes on timeout. */
    tpp_config_t nonpad_cfg;
    tpp_config_default(&nonpad_cfg);
    nonpad_cfg.middle_button_emulation = true;
    tpp_engine_t *nonpad = create_default_engine(false, &nonpad_cfg);
    TPP_REQUIRE(nonpad != NULL);

    uint64_t t0 = 2000000000ULL;
    b = push_btn_at(nonpad, t0, TPP_BTN_LEFT, true);
    TPP_CHECK_EQ_U64(b.count, 0);
    TPP_CHECK(b.need_vsync_tick);

    /* VSync tick at t0 + 70 ms (t_sample ~ t0 + 61.5 ms >= 50 ms) flushes BTN_LEFT(true). */
    b = tick_vsync_at(nonpad, t0 + 70000000ULL);
    btn_idx = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(b.events[btn_idx].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(b.events[btn_idx].data.button.pressed);
    TPP_CHECK(!b.need_vsync_tick);

    b = push_btn_at(nonpad, t0 + 100000000ULL, TPP_BTN_LEFT, false);
    btn_idx = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(b.events[btn_idx].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(!b.events[btn_idx].data.button.pressed);

    /* L + R within 25 ms emits BTN_MIDDLE(true) immediately without waiting for VSync. */
    b = push_btn_at(nonpad, t0 + 200000000ULL, TPP_BTN_LEFT, true);
    TPP_CHECK_EQ_U64(b.count, 0);
    b = push_btn_at(nonpad, t0 + 225000000ULL, TPP_BTN_RIGHT, true);
    btn_idx = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(b.events[btn_idx].data.button.code, TPP_BTN_MIDDLE);
    TPP_CHECK(b.events[btn_idx].data.button.pressed);
    TPP_CHECK(!b.need_vsync_tick);

    b = push_btn_at(nonpad, t0 + 260000000ULL, TPP_BTN_LEFT, false);
    btn_idx = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(b.events[btn_idx].data.button.code, TPP_BTN_MIDDLE);
    TPP_CHECK(!b.events[btn_idx].data.button.pressed);

    b = push_btn_at(nonpad, t0 + 270000000ULL, TPP_BTN_RIGHT, false);
    TPP_CHECK_EQ_U64(b.count, 0);
    tpp_engine_destroy(nonpad);
}

static void test_flat_accel_scroll_methods_and_resting_thumb(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1. TPP_SCROLL_NONE disables scrolling, cancels active scroll on config change,
     *    and still allows 2-finger tap and 2-finger clickfinger right-click.
     */
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    uint64_t t = 1000000000ULL;
    uint64_t v = t + vsync_dt;
    double scrolled = 0.0;
    for (int k = 0; k < 10; k++) {
        uint64_t ts = t + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 50.0, 20.0 + k * 1.4, 0.6),
            tpp_make_contact(2, st, 68.0, 20.0 + k * 1.4, 0.6),
        };
        tpp_push_contacts(eng, ts, ts, cs, 2);
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v);
            double sy = 0.0;
            batch_sum_scroll(&b, NULL, &sy);
            scrolled += fabs(sy);
            v += vsync_dt;
        }
    }
    TPP_CHECK(scrolled > 10.0);

    cfg.scroll_method = TPP_SCROLL_NONE;
    tpp_event_batch_t stop_batch;
    tpp_engine_set_config(eng, &cfg, &stop_batch);
    const tpp_event_scroll_stop_t *stop = batch_find_scroll_stop(&stop_batch);
    TPP_REQUIRE(stop != NULL);
    TPP_CHECK_EQ_U64(stop->reason, TPP_SCROLL_STOP_CANCELLED);
    TPP_CHECK(stop->vertical);

    /* Lift, then verify 2-finger tap and 2-finger clickfinger still emit BTN_RIGHT under NONE. */
    t = v + 50000000ULL;
    tpp_push_contacts(eng, t, t, NULL, 0);
    tick_vsync_at(eng, t + vsync_dt);

    t += 100000000ULL;
    tpp_contact_t tap2[2] = {
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 68.0, 40.0, 0.6),
    };
    tpp_push_contacts(eng, t, t, tap2, 2);
    tick_vsync_at(eng, t + vsync_dt);
    tpp_push_contacts(eng, t + 35000000ULL, t + 35000000ULL, NULL, 0);
    tpp_event_batch_t tap_b = tick_vsync_at(eng, t + 55000000ULL);
    int btn_idx = batch_find_event(&tap_b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(tap_b.events[btn_idx].data.button.code, TPP_BTN_RIGHT);

    t += 200000000ULL;
    tpp_push_contacts(eng, t, t, tap2, 2);
    tpp_event_batch_t clk_b = push_btn_at(eng, t + 1000000ULL, TPP_BTN_LEFT, true);
    btn_idx = batch_find_event(&clk_b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(clk_b.events[btn_idx].data.button.code, TPP_BTN_RIGHT);
    push_btn_at(eng, t + 20000000ULL, TPP_BTN_LEFT, false);
    tpp_engine_destroy(eng);

    /* 2. Resting thumb at bottom during tap-and-drag keeps BTN_LEFT held and pointer moving. */
    tpp_config_default(&cfg);
    eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    t = 5000000000ULL;
    /* Tap 1 down & lift */
    tpp_contact_t idx1 = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 60.0, 45.0, 0.6);
    tpp_push_contacts(eng, t, t, &idx1, 1);
    tick_vsync_at(eng, t + vsync_dt);
    tpp_push_contacts(eng, t + 35000000ULL, t + 35000000ULL, NULL, 0);
    tick_vsync_at(eng, t + 55000000ULL);

    /* Tap 2 down within 180 ms -> BTN_LEFT(true) */
    uint64_t t2 = t + 100000000ULL;
    tpp_contact_t idx2 = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 60.0, 45.0, 0.6);
    tpp_push_contacts(eng, t2, t2, &idx2, 1);
    tpp_event_batch_t drag_down = tick_vsync_at(eng, t2 + vsync_dt);
    btn_idx = batch_find_event(&drag_down, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK(drag_down.events[btn_idx].data.button.pressed);

    /* Move index finger while a thumb rests stationary at (40, 4): no BTN_LEFT release! */
    v = t2 + 2ULL * vsync_dt;
    double drag_dx = 0.0;
    for (int k = 1; k <= 12; k++) {
        uint64_t ts = t2 + (uint64_t)k * sensor_dt;
        tpp_contact_t cs[2] = {
            tpp_make_contact(2, TPP_CONTACT_TOUCHING, 60.0 + k * 1.2, 45.0, 0.6),
            tpp_make_contact(9, (k == 1) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING, 40.0, 4.0, 0.8),
        };
        tpp_push_contacts(eng, ts, ts, cs, 2);
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v);
            TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);
            double px = 0.0;
            batch_sum_pointer(&b, &px, NULL);
            drag_dx += px;
            v += vsync_dt;
        }
    }
    TPP_CHECK(drag_dx > 20.0);

    /* Lift index finger while thumb still rests at bottom -> BTN_LEFT releases cleanly. */
    tpp_contact_t thumb_only = tpp_make_contact(9, TPP_CONTACT_TOUCHING, 40.0, 4.0, 0.8);
    uint64_t t_lift = v + sensor_dt;
    tpp_push_contacts(eng, t_lift, t_lift, &thumb_only, 1);
    tpp_event_batch_t drag_up = tick_vsync_at(eng, t_lift + 2ULL * vsync_dt);
    btn_idx = batch_find_event(&drag_up, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(drag_up.events[btn_idx].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(!drag_up.events[btn_idx].data.button.pressed);
    tpp_engine_destroy(eng);

    /* 3. TPP_ACCEL_FLAT survives tpp_engine_reset(). */
    tpp_config_default(&cfg);
    cfg.accel_profile = TPP_ACCEL_FLAT;
    eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);
    tpp_engine_reset(eng, NULL);
    /* Verify a fast stroke after reset still uses constant flat gain (not adaptive). */
    double fast_dx = 0.0;
    t = 7000000000ULL;
    v = t + vsync_dt;
    for (int k = 0; k < 20; k++) {
        uint64_t ts = t + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, 20.0 + k * 2.0, 40.0, 0.6);
        tpp_push_contacts(eng, ts, ts, &c, 1);
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v);
            double px = 0.0;
            batch_sum_pointer(&b, &px, NULL);
            fast_dx += px;
            v += vsync_dt;
        }
    }
    /* At ~280 mm/s, adaptive would produce > 350 pt; flat produces ~38 mm * 3.53 pt/mm ~ 125-140 pt. */
    TPP_CHECK(fast_dx > 80.0 && fast_dx < 180.0);
    tpp_engine_destroy(eng);
}

static void test_edge_scroll_and_thumb_interaction_contracts(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1. Rapid edge-scroll re-touch inside the 50 ms debounce emits SCROLL_STOP(TOUCH_CAUGHT)
     *    before any new active scroll deltas, never mid-scroll.
     */
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.scroll_method = TPP_SCROLL_EDGE;
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    uint64_t t = 1000000000ULL;
    uint64_t v = t + vsync_dt;
    double flick_y = 0.0;
    for (int k = 0; k < 14; k++) {
        uint64_t ts = t + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, 116.0, 15.0 + k * 1.6, 0.6);
        tpp_push_contacts(eng, ts, ts, &c, 1);
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v);
            double sy = 0.0;
            batch_sum_scroll(&b, NULL, &sy);
            flick_y += fabs(sy);
            v += vsync_dt;
        }
    }
    TPP_CHECK(flick_y > 20.0);

    uint64_t t_lift = t + 14ULL * sensor_dt;
    tpp_push_contacts(eng, t_lift, t_lift, NULL, 0);
    tpp_event_batch_t lift_b = tick_vsync_at(eng, t_lift + 10000000ULL);
    TPP_CHECK(lift_b.need_vsync_tick);
    TPP_CHECK(batch_find_scroll_stop(&lift_b) == NULL);

    /* Re-touch 15 ms after lift on a 120 Hz VSync cadence and drag continuously past 120 ms. */
    const uint64_t vsync_120_dt = 8333333ULL;
    uint64_t t_retouch = t_lift + 15000000ULL;
    v = t_retouch + vsync_120_dt;
    bool saw_touch_caught = false;
    bool saw_active_scroll_before_stop = false;
    double post_stop_scroll_y = 0.0;
    for (int k = 0; k < 18; k++) {
        uint64_t ts = t_retouch + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(2, st, 116.0, 20.0 + k * 1.8, 0.6);
        tpp_push_contacts(eng, ts, ts, &c, 1);
        while (v <= ts + vsync_120_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v);
            for (uint32_t i = 0; i < b.count; i++) {
                if (b.events[i].type == TPP_EVENT_SCROLL) {
                    const tpp_event_scroll_t *sc = &b.events[i].data.scroll;
                    TPP_CHECK_NEAR(sc->dx, 0.0, 1e-9);
                    if (!saw_touch_caught && sc->scroll_phase != TPP_PHASE_NONE) {
                        saw_active_scroll_before_stop = true;
                    }
                    if (saw_touch_caught) {
                        post_stop_scroll_y += fabs(sc->dy);
                    }
                } else if (b.events[i].type == TPP_EVENT_SCROLL_STOP) {
                    const tpp_event_scroll_stop_t *ss = &b.events[i].data.scroll_stop;
                    TPP_CHECK(!saw_touch_caught);
                    TPP_CHECK_EQ_U64(ss->reason, TPP_SCROLL_STOP_TOUCH_CAUGHT);
                    TPP_CHECK(!ss->horizontal && ss->vertical);
                    saw_touch_caught = true;
                }
            }
            v += vsync_120_dt;
        }
    }
    TPP_CHECK(saw_touch_caught);
    TPP_CHECK(!saw_active_scroll_before_stop);
    TPP_CHECK(post_stop_scroll_y > 15.0);

    /* Lifting after the re-touch drag coasts cleanly to a vertical-only SCROLL_STOP_NATURAL. */
    tpp_push_contacts(eng, t_retouch + 18ULL * sensor_dt, t_retouch + 18ULL * sensor_dt, NULL, 0);
    bool saw_edge_natural_stop = false;
    for (int f = 0; f < 220; f++) {
        tpp_event_batch_t b = tick_vsync_at(eng, v);
        const tpp_event_scroll_stop_t *s = batch_find_scroll_stop(&b);
        if (s) {
            TPP_CHECK(!s->horizontal && s->vertical);
            TPP_CHECK_EQ_U64(s->reason, TPP_SCROLL_STOP_NATURAL);
            saw_edge_natural_stop = true;
            break;
        }
        v += vsync_120_dt;
    }
    TPP_CHECK(saw_edge_natural_stop);
    tpp_engine_destroy(eng);

    /* 2. Switching TWO_FINGER -> EDGE cancels active scroll (CANCELLED), while switching during
     *    coasting momentum lets momentum finish with SCROLL_STOP_NATURAL.
     */
    tpp_config_default(&cfg);
    eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    t = 3000000000ULL;
    v = t + vsync_dt;
    for (int k = 0; k < 10; k++) {
        uint64_t ts = t + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(10, st, 50.0, 20.0 + k * 1.5, 0.6),
            tpp_make_contact(11, st, 68.0, 20.0 + k * 1.5, 0.6),
        };
        tpp_push_contacts(eng, ts, ts, cs, 2);
        while (v <= ts + vsync_dt) {
            tick_vsync_at(eng, v);
            v += vsync_dt;
        }
    }
    cfg.scroll_method = TPP_SCROLL_EDGE;
    tpp_event_batch_t switch_active_b;
    tpp_engine_set_config(eng, &cfg, &switch_active_b);
    const tpp_event_scroll_stop_t *active_stop = batch_find_scroll_stop(&switch_active_b);
    TPP_REQUIRE(active_stop != NULL);
    TPP_CHECK_EQ_U64(active_stop->reason, TPP_SCROLL_STOP_CANCELLED);
    TPP_CHECK(active_stop->vertical);

    /* Lift, restore TWO_FINGER, flick into momentum, then switch to EDGE mid-coast. */
    t = v + 50000000ULL;
    tpp_push_contacts(eng, t, t, NULL, 0);
    tick_vsync_at(eng, t + vsync_dt);
    cfg.scroll_method = TPP_SCROLL_TWO_FINGER;
    tpp_engine_set_config(eng, &cfg, NULL);

    t += 100000000ULL;
    v = t + vsync_dt;
    for (int k = 0; k < 14; k++) {
        uint64_t ts = t + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(12, st, 50.0, 20.0 + k * 1.8, 0.6),
            tpp_make_contact(13, st, 68.0, 20.0 + k * 1.8, 0.6),
        };
        tpp_push_contacts(eng, ts, ts, cs, 2);
        while (v <= ts + vsync_dt) {
            tick_vsync_at(eng, v);
            v += vsync_dt;
        }
    }
    tpp_push_contacts(eng, t + 14ULL * sensor_dt, t + 14ULL * sensor_dt, NULL, 0);
    tpp_event_batch_t mom_b = tick_vsync_at(eng, v);
    TPP_CHECK(mom_b.need_vsync_tick);
    TPP_CHECK(batch_find_scroll_stop(&mom_b) == NULL);

    cfg.scroll_method = TPP_SCROLL_EDGE;
    tpp_event_batch_t switch_mom_b;
    bool applied_switch = tpp_engine_set_config(eng, &cfg, &switch_mom_b);
    TPP_CHECK(applied_switch);
    TPP_CHECK(switch_mom_b.need_vsync_tick);
    TPP_CHECK(batch_find_scroll_stop(&switch_mom_b) == NULL);

    bool saw_natural_stop = false;
    double coast_y = 0.0;
    for (int f = 0; f < 120; f++) {
        v += vsync_dt;
        tpp_event_batch_t b = tick_vsync_at(eng, v);
        double sy = 0.0;
        batch_sum_scroll(&b, NULL, &sy);
        coast_y += fabs(sy);
        const tpp_event_scroll_stop_t *s = batch_find_scroll_stop(&b);
        if (s) {
            TPP_CHECK_EQ_U64(s->reason, TPP_SCROLL_STOP_NATURAL);
            TPP_CHECK(s->vertical);
            saw_natural_stop = true;
            break;
        }
    }
    TPP_CHECK(coast_y > 10.0);
    TPP_CHECK(saw_natural_stop);
    tpp_engine_destroy(eng);

    /* 3. Brief right-edge touch-and-lift under TPP_SCROLL_EDGE with tap_to_click emits zero buttons. */
    tpp_config_default(&cfg);
    cfg.scroll_method = TPP_SCROLL_EDGE;
    cfg.tap_to_click = true;
    cfg.tap_drag = false;
    eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    t = 5000000000ULL;
    tpp_contact_t edge_graze = tpp_make_contact(20, TPP_CONTACT_MAKE_TOUCH, 116.0, 40.0, 0.6);
    tpp_push_contacts(eng, t, t, &edge_graze, 1);
    tpp_event_batch_t graze_down = tick_vsync_at(eng, t + vsync_dt);
    TPP_CHECK_EQ_I64(batch_count_type(&graze_down, TPP_EVENT_BUTTON), 0);
    tpp_push_contacts(eng, t + 35000000ULL, t + 35000000ULL, NULL, 0);
    tpp_event_batch_t graze_up = tick_vsync_at(eng, t + 55000000ULL);
    TPP_CHECK_EQ_I64(batch_count_type(&graze_up, TPP_EVENT_BUTTON), 0);
    tpp_engine_destroy(eng);

    /* 4. Physical click with resting thumb + active index emits BTN_LEFT under CLICKFINGER,
     *    and BTN_RIGHT when the thumb rests in the bottom-right area under BUTTON_AREAS.
     */
    tpp_config_default(&cfg);
    cfg.click_method = TPP_CLICK_METHOD_CLICKFINGER;
    eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    t = 6000000000ULL;
    tpp_contact_t cf_cs[2] = {
        tpp_make_contact(30, TPP_CONTACT_MAKE_TOUCH, 50.0, 5.0, 0.8),
        tpp_make_contact(31, TPP_CONTACT_MAKE_TOUCH, 70.0, 45.0, 0.6),
    };
    tpp_push_contacts(eng, t, t, cf_cs, 2);
    tpp_event_batch_t cf_click = push_btn_at(eng, t + 1000000ULL, TPP_BTN_LEFT, true);
    int btn_idx = batch_find_event(&cf_click, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(cf_click.events[btn_idx].data.button.code, TPP_BTN_LEFT);
    push_btn_at(eng, t + 20000000ULL, TPP_BTN_LEFT, false);
    tpp_engine_destroy(eng);

    tpp_config_default(&cfg);
    cfg.click_method = TPP_CLICK_METHOD_BUTTON_AREAS;
    eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    t = 7000000000ULL;
    tpp_contact_t ba_cs[2] = {
        tpp_make_contact(40, TPP_CONTACT_MAKE_TOUCH, 100.0, 5.0, 0.8),
        tpp_make_contact(41, TPP_CONTACT_MAKE_TOUCH, 70.0, 45.0, 0.6),
    };
    tpp_push_contacts(eng, t, t, ba_cs, 2);
    tpp_event_batch_t ba_click = push_btn_at(eng, t + 1000000ULL, TPP_BTN_LEFT, true);
    btn_idx = batch_find_event(&ba_click, TPP_EVENT_BUTTON);
    TPP_REQUIRE(btn_idx >= 0);
    TPP_CHECK_EQ_U64(ba_click.events[btn_idx].data.button.code, TPP_BTN_RIGHT);
    push_btn_at(eng, t + 20000000ULL, TPP_BTN_LEFT, false);
    tpp_engine_destroy(eng);
}

static bool start_3fg_drag(tpp_engine_t *eng,
                           uint64_t *t_io,
                           uint64_t *v_io,
                           int32_t base_id,
                           double *first_dx_out,
                           bool *btn_before_motion_out) {
    const uint64_t sensor_dt = 8000000ULL;
    const uint64_t vsync_dt = 16682000ULL;
    uint64_t t = *t_io;
    uint64_t v = *v_io;
    bool saw_press = false;
    bool saw_motion_before_press = false;
    double moved_dx = 0.0;

    for (int k = 0; k < 10; k++) {
        uint64_t ts = t + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[3] = {
            tpp_make_contact(base_id + 0, st, 35.0 + k * 0.9, 45.0, 0.6),
            tpp_make_contact(base_id + 1, st, 55.0 + k * 0.9, 45.0, 0.6),
            tpp_make_contact(base_id + 2, st, 75.0 + k * 0.9, 45.0, 0.6),
        };
        tpp_push_contacts(eng, ts, ts, cs, 3);
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v);
            for (uint32_t i = 0; i < b.count; i++) {
                if (b.events[i].type == TPP_EVENT_BUTTON) {
                    TPP_CHECK_EQ_U64(b.events[i].data.button.code, TPP_BTN_LEFT);
                    TPP_CHECK(b.events[i].data.button.pressed);
                    TPP_CHECK(!saw_press);
                    saw_press = true;
                } else if (b.events[i].type == TPP_EVENT_POINTER_MOTION) {
                    if (!saw_press) saw_motion_before_press = true;
                    moved_dx += b.events[i].data.pointer_motion.dx;
                }
            }
            v += vsync_dt;
        }
    }

    *t_io = t + 10ULL * sensor_dt;
    *v_io = v;
    if (first_dx_out) *first_dx_out = moved_dx;
    if (btn_before_motion_out) *btn_before_motion_out = saw_press && !saw_motion_before_press;
    return saw_press;
}

static void test_multifinger_drag_wayland_lifecycle_and_clutching(void) {
    const uint64_t sensor_dt = 8000000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1. BTN_LEFT(true) precedes first POINTER_MOTION even with tap_to_click == false,
     *    staggered lift (3 -> 2 -> 1 -> 0) enters WAIT_RELEASE, typing does not arm DWT,
     *    staggered clutch resume near timeout expiry keeps BTN_LEFT held, and expiry releases it.
     */
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.tap_to_click = false;
    cfg.multifinger_drag = TPP_MULTIFINGER_DRAG_3_FINGERS;
    cfg.multifinger_drag_timeout_s = 0.500;
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    uint64_t t = 1000000000ULL;
    uint64_t v = t + vsync_dt;
    double dx1 = 0.0;
    bool ordered = false;
    TPP_CHECK(start_3fg_drag(eng, &t, &v, 1, &dx1, &ordered));
    TPP_CHECK(ordered);
    TPP_CHECK(dx1 > 5.0);

    /* Staggered lift 3 -> 2 -> 1 -> 0 over 24 ms enters WAIT_RELEASE without releasing BTN_LEFT. */
    tpp_contact_t lift2[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 44.0, 45.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 64.0, 45.0, 0.6),
    };
    tpp_push_contacts(eng, t, t, lift2, 2);
    t += sensor_dt;
    tpp_push_contacts(eng, t, t, lift2, 1);
    t += sensor_dt;
    tpp_push_contacts(eng, t, t, NULL, 0);
    uint64_t t_lifted = t;

    /* Advance to ~480 ms after lift while typing; BTN_LEFT stays held and need_vsync_tick stays true. */
    tpp_notify_typing_activity(eng, t_lifted + 300000000ULL);
    while (v < t_lifted + 485000000ULL) {
        tpp_event_batch_t b = tick_vsync_at(eng, v);
        TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);
        TPP_CHECK(b.need_vsync_tick);
        v += vsync_dt;
    }

    /* Staggered clutch resume 0 -> 1 -> 2 -> 3 starting 485 ms after lift (crossing the 500 ms
     * WAIT_RELEASE boundary inside WAIT_RESUME's own 90 ms window): zero BTN_LEFT release and
     * DWT does not suppress the re-touch.
     */
    uint64_t t_cl = t_lifted + 485000000ULL;
    tpp_contact_t clutch[3] = {
        tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 40.0, 45.0, 0.6),
        tpp_make_contact(11, TPP_CONTACT_MAKE_TOUCH, 60.0, 45.0, 0.6),
        tpp_make_contact(12, TPP_CONTACT_MAKE_TOUCH, 80.0, 45.0, 0.6),
    };
    tpp_push_contacts(eng, t_cl, t_cl, clutch, 1);
    tpp_event_batch_t b = tick_vsync_at(eng, t_cl + vsync_dt);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);

    clutch[0].state = TPP_CONTACT_TOUCHING;
    tpp_push_contacts(eng, t_cl + 25000000ULL, t_cl + 25000000ULL, clutch, 2);
    b = tick_vsync_at(eng, t_cl + 35000000ULL);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_SCROLL), 0);

    clutch[1].state = TPP_CONTACT_TOUCHING;
    tpp_push_contacts(eng, t_cl + 55000000ULL, t_cl + 55000000ULL, clutch, 3);
    b = tick_vsync_at(eng, t_cl + 66000000ULL);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);

    double resume_dx = 0.0;
    v = t_cl + 72000000ULL;
    for (int k = 1; k <= 8; k++) {
        uint64_t ts = t_cl + 55000000ULL + (uint64_t)k * sensor_dt;
        for (int f = 0; f < 3; f++) {
            clutch[f].state = TPP_CONTACT_TOUCHING;
            clutch[f].x_mm += 1.0;
        }
        tpp_push_contacts(eng, ts, ts, clutch, 3);
        while (v <= ts + vsync_dt) {
            b = tick_vsync_at(eng, v);
            TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);
            double px = 0.0;
            batch_sum_pointer(&b, &px, NULL);
            resume_dx += px;
            v += vsync_dt;
        }
    }
    TPP_CHECK(resume_dx > 5.0);

    /* Focus change during active drag does not release BTN_LEFT. */
    tpp_event_batch_t foc_b;
    tpp_notify_focus_changed(eng, &foc_b);
    TPP_CHECK_EQ_I64(batch_count_type(&foc_b, TPP_EVENT_BUTTON), 0);

    /* Full lift and wait past 500 ms releases BTN_LEFT(false) and stops VSync ticks. */
    uint64_t t_lift2 = v + sensor_dt;
    tpp_push_contacts(eng, t_lift2, t_lift2, NULL, 0);
    v = t_lift2 + vsync_dt;
    bool saw_timeout_release = false;
    for (int f = 0; f < 40; f++) {
        b = tick_vsync_at(eng, v);
        int bi = batch_find_event(&b, TPP_EVENT_BUTTON);
        if (bi >= 0) {
            TPP_CHECK_EQ_U64(b.events[bi].data.button.code, TPP_BTN_LEFT);
            TPP_CHECK(!b.events[bi].data.button.pressed);
            TPP_CHECK(!b.need_vsync_tick);
            saw_timeout_release = true;
            break;
        }
        v += vsync_dt;
    }
    TPP_CHECK(saw_timeout_release);
    tpp_engine_destroy(eng);

    /* 2. Coexistence: 3-finger tap and 3-finger clickfinger (including same-frame movement) emit
     *    BTN_MIDDLE with zero stray BTN_LEFT; quick drop-tap and stationary WAIT_RESUME expiry
     *    release BTN_LEFT with zero extra click.
     */
    tpp_config_default(&cfg);
    cfg.multifinger_drag = TPP_MULTIFINGER_DRAG_3_FINGERS;
    eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    /* 3-finger tap -> BTN_MIDDLE press+release, zero BTN_LEFT. */
    t = 3000000000ULL;
    tpp_contact_t tap3[3] = {
        tpp_make_contact(20, TPP_CONTACT_MAKE_TOUCH, 40.0, 45.0, 0.6),
        tpp_make_contact(21, TPP_CONTACT_MAKE_TOUCH, 60.0, 45.0, 0.6),
        tpp_make_contact(22, TPP_CONTACT_MAKE_TOUCH, 80.0, 45.0, 0.6),
    };
    tpp_push_contacts(eng, t, t, tap3, 3);
    tick_vsync_at(eng, t + vsync_dt);
    tpp_push_contacts(eng, t + 40000000ULL, t + 40000000ULL, NULL, 0);
    b = tick_vsync_at(eng, t + 60000000ULL);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 2);
    if (b.count >= 2) {
        TPP_CHECK_EQ_U64(b.events[0].data.button.code, TPP_BTN_MIDDLE);
        TPP_CHECK(b.events[0].data.button.pressed);
        TPP_CHECK_EQ_U64(b.events[1].data.button.code, TPP_BTN_MIDDLE);
        TPP_CHECK(!b.events[1].data.button.pressed);
    }

    /* 3-finger clickfinger after 25 ms with > 2 mm same-frame shift: ONLY BTN_MIDDLE, no BTN_LEFT. */
    t = 3300000000ULL;
    tpp_contact_t cf3[3] = {
        tpp_make_contact(25, TPP_CONTACT_MAKE_TOUCH, 40.0, 45.0, 0.6),
        tpp_make_contact(26, TPP_CONTACT_MAKE_TOUCH, 60.0, 45.0, 0.6),
        tpp_make_contact(27, TPP_CONTACT_MAKE_TOUCH, 80.0, 45.0, 0.6),
    };
    tpp_push_contacts(eng, t, t, cf3, 3);
    tick_vsync_at(eng, t + vsync_dt);
    for (int f = 0; f < 3; f++) {
        cf3[f].state = TPP_CONTACT_TOUCHING;
        cf3[f].x_mm += 2.5;
    }
    tpp_push_contacts(eng, t + 30000000ULL, t + 30000000ULL, cf3, 3);
    b = push_btn_at(eng, t + 30000000ULL, TPP_BTN_LEFT, true);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 1);
    int cf_bi = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(cf_bi >= 0);
    TPP_CHECK_EQ_U64(b.events[cf_bi].data.button.code, TPP_BTN_MIDDLE);
    TPP_CHECK(b.events[cf_bi].data.button.pressed);
    push_btn_at(eng, t + 60000000ULL, TPP_BTN_LEFT, false);
    tpp_push_contacts(eng, t + 70000000ULL, t + 70000000ULL, NULL, 0);
    tick_vsync_at(eng, t + 90000000ULL);

    /* Quick 1-finger drop-tap during WAIT_RELEASE releases BTN_LEFT and emits zero extra click. */
    t = 4000000000ULL;
    v = t + vsync_dt;
    TPP_CHECK(start_3fg_drag(eng, &t, &v, 30, NULL, NULL));
    tpp_push_contacts(eng, t, t, NULL, 0);
    tick_vsync_at(eng, v);
    tpp_contact_t drop_tap = tpp_make_contact(35, TPP_CONTACT_MAKE_TOUCH, 60.0, 45.0, 0.6);
    tpp_push_contacts(eng, t + 50000000ULL, t + 50000000ULL, &drop_tap, 1);
    tick_vsync_at(eng, t + 66000000ULL);
    tpp_push_contacts(eng, t + 75000000ULL, t + 75000000ULL, NULL, 0);
    b = tick_vsync_at(eng, t + 95000000ULL);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 1);
    if (b.count >= 1) {
        TPP_CHECK_EQ_U64(b.events[0].data.button.code, TPP_BTN_LEFT);
        TPP_CHECK(!b.events[0].data.button.pressed);
    }
    /* Advance well past tap_drag_timeout_s: zero delayed click. */
    b = tick_vsync_at(eng, t + 350000000ULL);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);

    /* Stationary 1-finger touch during WAIT_RELEASE expires WAIT_RESUME via tpp_tick_vsync()
     * past 90 ms, releases BTN_LEFT(false), and consumes the touch so lifting emits zero click.
     */
    t = 5000000000ULL;
    v = t + vsync_dt;
    TPP_CHECK(start_3fg_drag(eng, &t, &v, 40, NULL, NULL));
    tpp_push_contacts(eng, t, t, NULL, 0);
    tick_vsync_at(eng, v);
    tpp_contact_t rest1 = tpp_make_contact(45, TPP_CONTACT_MAKE_TOUCH, 60.0, 45.0, 0.6);
    uint64_t t_rest = t + 50000000ULL;
    tpp_push_contacts(eng, t_rest, t_rest, &rest1, 1);
    b = tick_vsync_at(eng, t_rest + vsync_dt);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);

    bool saw_resume_timeout = false;
    uint64_t v_rest = t_rest + 2ULL * vsync_dt;
    for (int f = 0; f < 10; f++) {
        b = tick_vsync_at(eng, v_rest);
        int rbi = batch_find_event(&b, TPP_EVENT_BUTTON);
        if (rbi >= 0) {
            TPP_CHECK_EQ_U64(b.events[rbi].data.button.code, TPP_BTN_LEFT);
            TPP_CHECK(!b.events[rbi].data.button.pressed);
            saw_resume_timeout = true;
            break;
        }
        v_rest += vsync_dt;
    }
    TPP_CHECK(saw_resume_timeout);

    tpp_push_contacts(eng, v_rest + sensor_dt, v_rest + sensor_dt, NULL, 0);
    b = tick_vsync_at(eng, v_rest + 2ULL * vsync_dt);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);
    b = tick_vsync_at(eng, v_rest + 250000000ULL);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);

    /* 3. timeout_s == 0.0 releases immediately on lift and mid-WAIT_RELEASE; physical BTN_LEFT
     *    hands off with zero duplicate press; set_config disable and reset release BTN_LEFT.
     */
    t = 6000000000ULL;
    v = t + vsync_dt;
    TPP_CHECK(start_3fg_drag(eng, &t, &v, 50, NULL, NULL));
    tpp_push_contacts(eng, t, t, NULL, 0);
    tick_vsync_at(eng, v);
    cfg.multifinger_drag_timeout_s = 0.0;
    tpp_engine_set_config(eng, &cfg, &b);
    int bi = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(bi >= 0);
    TPP_CHECK_EQ_U64(b.events[bi].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(!b.events[bi].data.button.pressed);
    TPP_CHECK(!b.need_vsync_tick);

    t = 6500000000ULL;
    v = t + vsync_dt;
    TPP_CHECK(start_3fg_drag(eng, &t, &v, 55, NULL, NULL));
    tpp_push_contacts(eng, t, t, NULL, 0);
    b = tick_vsync_at(eng, v);
    bi = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(bi >= 0);
    TPP_CHECK_EQ_U64(b.events[bi].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(!b.events[bi].data.button.pressed);
    TPP_CHECK(!b.need_vsync_tick);

    /* Physical BTN_LEFT press during WAIT_RELEASE (0 fingers) hands off with zero duplicate press. */
    cfg.multifinger_drag_timeout_s = 0.500;
    tpp_engine_set_config(eng, &cfg, NULL);
    t = 7000000000ULL;
    v = t + vsync_dt;
    TPP_CHECK(start_3fg_drag(eng, &t, &v, 60, NULL, NULL));
    tpp_push_contacts(eng, t, t, NULL, 0);
    tick_vsync_at(eng, v);
    b = push_btn_at(eng, v + 20000000ULL, TPP_BTN_LEFT, true);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);
    b = push_btn_at(eng, v + 50000000ULL, TPP_BTN_LEFT, false);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 1);
    if (b.count >= 1) {
        TPP_CHECK_EQ_U64(b.events[0].data.button.code, TPP_BTN_LEFT);
        TPP_CHECK(!b.events[0].data.button.pressed);
    }

    /* set_config disable releases BTN_LEFT. */
    t = 8000000000ULL;
    v = t + vsync_dt;
    TPP_CHECK(start_3fg_drag(eng, &t, &v, 70, NULL, NULL));
    cfg.multifinger_drag = TPP_MULTIFINGER_DRAG_NONE;
    tpp_engine_set_config(eng, &cfg, &b);
    bi = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(bi >= 0);
    TPP_CHECK_EQ_U64(b.events[bi].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(!b.events[bi].data.button.pressed);
    tpp_push_contacts(eng, t, t, NULL, 0);
    tick_vsync_at(eng, v);

    /* reset releases BTN_LEFT. */
    cfg.multifinger_drag = TPP_MULTIFINGER_DRAG_3_FINGERS;
    tpp_engine_set_config(eng, &cfg, NULL);
    t = 9000000000ULL;
    v = t + vsync_dt;
    TPP_CHECK(start_3fg_drag(eng, &t, &v, 80, NULL, NULL));
    tpp_engine_reset(eng, &b);
    bi = batch_find_event(&b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(bi >= 0);
    TPP_CHECK_EQ_U64(b.events[bi].data.button.code, TPP_BTN_LEFT);
    TPP_CHECK(!b.events[bi].data.button.pressed);
    tpp_engine_destroy(eng);

    /* 4. Holding physical BTN_RIGHT on a non-clickpad blocks 3-finger drag from arming. */
    tpp_config_default(&cfg);
    cfg.multifinger_drag = TPP_MULTIFINGER_DRAG_3_FINGERS;
    tpp_engine_t *nonpad = create_default_engine(false, &cfg);
    TPP_REQUIRE(nonpad != NULL);

    t = 10000000000ULL;
    b = push_btn_at(nonpad, t, TPP_BTN_RIGHT, true);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 1);
    v = t + vsync_dt;
    for (int k = 0; k < 10; k++) {
        uint64_t ts = t + 10000000ULL + (uint64_t)k * sensor_dt;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[3] = {
            tpp_make_contact(90, st, 35.0 + k * 1.2, 45.0, 0.6),
            tpp_make_contact(91, st, 55.0 + k * 1.2, 45.0, 0.6),
            tpp_make_contact(92, st, 75.0 + k * 1.2, 45.0, 0.6),
        };
        tpp_push_contacts(nonpad, ts, ts, cs, 3);
        while (v <= ts + vsync_dt) {
            b = tick_vsync_at(nonpad, v);
            TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 0);
            double px = 0.0;
            batch_sum_pointer(&b, &px, NULL);
            TPP_CHECK_NEAR(px, 0.0, 1e-9);
            v += vsync_dt;
        }
    }
    push_btn_at(nonpad, v + 10000000ULL, TPP_BTN_RIGHT, false);
    tpp_engine_destroy(nonpad);
}

static void test_late_palm_lock_suppresses_tap_clicks(void) {
    const uint64_t sensor_dt = 7000000ULL;
    const uint64_t vsync_dt = 16666667ULL;

    /* 1. Single contact starting at size 0.0 and upgrading to the 10.0 palm sentinel
     *    emits zero button events for both tap_drag = true and tap_drag = false.
     */
    const bool drag_modes[2] = { true, false };
    for (int m = 0; m < 2; m++) {
        tpp_config_t cfg;
        tpp_config_default(&cfg);
        cfg.tap_drag = drag_modes[m];
        tpp_engine_t *eng = create_default_engine(true, &cfg);
        TPP_REQUIRE(eng != NULL);

        uint64_t t = 1000000000ULL;
        tpp_contact_t f0 = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.0);
        tpp_contact_t f1 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 60.0, 40.0, 0.0);
        tpp_contact_t f2 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 60.0, 40.0, 10.0);
        tpp_push_contacts(eng, t, t, &f0, 1);
        tpp_push_contacts(eng, t + sensor_dt, t + sensor_dt, &f1, 1);
        tpp_push_contacts(eng, t + 2ULL * sensor_dt, t + 2ULL * sensor_dt, &f2, 1);
        tpp_push_contacts(eng, t + 3ULL * sensor_dt, t + 3ULL * sensor_dt, NULL, 0);

        int btn_events = 0;
        for (int i = 1; i <= 20; i++) {
            tpp_event_batch_t b = tick_vsync_at(eng, t + (uint64_t)i * vsync_dt);
            btn_events += batch_count_type(&b, TPP_EVENT_BUTTON);
        }
        TPP_CHECK_EQ_I64(btn_events, 0);
        tpp_engine_destroy(eng);
    }

    /* 2. Contact 2 blooming past palm.max_size 1.85 suppresses any right-click when
     *    contact 1 lifts. A later tap by contact 3 emits BTN_LEFT while contact 2 rests.
     */
    {
        tpp_config_t cfg;
        tpp_config_default(&cfg);
        cfg.tap_drag = false;
        tpp_engine_t *eng = create_default_engine(true, &cfg);
        TPP_REQUIRE(eng != NULL);

        uint64_t t = 2000000000ULL;
        tpp_contact_t down2[2] = {
            tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 45.0, 40.0, 0.6),
            tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 63.0, 40.0, 0.8),
        };
        tpp_contact_t bloom2[2] = {
            tpp_make_contact(1, TPP_CONTACT_TOUCHING, 45.0, 40.0, 0.6),
            tpp_make_contact(2, TPP_CONTACT_TOUCHING, 63.0, 40.0, 2.2),
        };
        tpp_contact_t palm_only = tpp_make_contact(2, TPP_CONTACT_TOUCHING, 63.0, 40.0, 2.2);

        tpp_push_contacts(eng, t, t, down2, 2);
        tpp_push_contacts(eng, t + sensor_dt, t + sensor_dt, bloom2, 2);
        tpp_push_contacts(eng, t + 2ULL * sensor_dt, t + 2ULL * sensor_dt, &palm_only, 1);

        int btn_events = 0;
        uint64_t v = t + vsync_dt;
        for (int i = 0; i < 6; i++, v += vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v);
            btn_events += batch_count_type(&b, TPP_EVENT_BUTTON);
        }
        TPP_CHECK_EQ_I64(btn_events, 0);

        /* Deliberate 1-finger tap from contact 3 while palm contact 2 stays resting. */
        uint64_t t_tap = v;
        tpp_contact_t tap_down[2] = {
            tpp_make_contact(2, TPP_CONTACT_TOUCHING, 63.0, 40.0, 2.2),
            tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 45.0, 40.0, 0.6),
        };
        tpp_push_contacts(eng, t_tap, t_tap, tap_down, 2);
        tpp_push_contacts(eng, t_tap + 40000000ULL, t_tap + 40000000ULL, &palm_only, 1);

        int left_presses = 0;
        int left_releases = 0;
        int other_btns = 0;
        for (int i = 1; i <= 8; i++) {
            tpp_event_batch_t b = tick_vsync_at(eng, t_tap + (uint64_t)i * vsync_dt);
            for (uint32_t j = 0; j < b.count; j++) {
                if (b.events[j].type == TPP_EVENT_BUTTON) {
                    if (b.events[j].data.button.code == TPP_BTN_LEFT) {
                        if (b.events[j].data.button.pressed) left_presses++;
                        else left_releases++;
                    } else {
                        other_btns++;
                    }
                }
            }
        }
        TPP_CHECK_EQ_I64(left_presses, 1);
        TPP_CHECK_EQ_I64(left_releases, 1);
        TPP_CHECK_EQ_I64(other_btns, 0);
        tpp_engine_destroy(eng);
    }
}

static int run_coarse_vsync_glide(tpp_engine_t *eng,
                                  uint64_t t0,
                                  bool pointer_mode,
                                  double *total_out) {
    const uint64_t sensor_dt = 7142857ULL; /* 140 Hz */
    const uint64_t vsync_dt = 16666667ULL; /* 60 Hz */
    const double steps_per_mm = 12.0;
    const double speed_mm_s = 2.0;

    uint64_t next_s = t0;
    uint64_t next_v = t0 + 12000000ULL;
    int k = 0;
    int zero_frames = 0;
    double total = 0.0;

    /* 120 VSync frames (~2.0 s): first 60 unlock (1.0 s), last 60 measure steady output. */
    for (int f = 0; f < 120; f++) {
        while (next_s <= next_v) {
            double elapsed_s = (double)(next_s - t0) / 1e9;
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            if (pointer_mode) {
                double x_q = quantize_mm(30.0 + speed_mm_s * elapsed_s, steps_per_mm);
                double y_q = quantize_mm(36.0, steps_per_mm);
                tpp_contact_t c = tpp_make_contact(1, st, x_q, y_q, 0.0);
                tpp_push_contacts(eng, next_s, next_s, &c, 1);
            } else {
                double y_q = quantize_mm(15.0 + speed_mm_s * elapsed_s, steps_per_mm);
                double x0_q = quantize_mm(45.0, steps_per_mm);
                double x1_q = quantize_mm(63.0, steps_per_mm);
                tpp_contact_t cs[2] = {
                    tpp_make_contact(1, st, x0_q, y_q, 0.0),
                    tpp_make_contact(2, st, x1_q, y_q, 0.0),
                };
                tpp_push_contacts(eng, next_s, next_s, cs, 2);
            }
            k++;
            next_s += sensor_dt;
        }
        tpp_event_batch_t batch = tick_vsync_at(eng, next_v);
        double delta = 0.0;
        if (pointer_mode) {
            batch_sum_pointer(&batch, &delta, NULL);
        } else {
            batch_sum_scroll(&batch, NULL, &delta);
        }
        if (f >= 60) {
            if (delta == 0.0) zero_frames++;
            total += delta;
        }
        next_v += vsync_dt;
    }

    tpp_push_contacts(eng, next_s, next_s, NULL, 0);
    tick_vsync_at(eng, next_v);
    if (total_out) *total_out = total;
    return zero_frames;
}

static void test_coarse_sensor_vsync_continuity_and_reset(void) {
    tpp_device_info_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.width_mm = 111.42;
    dev.height_mm = 73.0;
    dev.is_clickpad = true;
    dev.x_steps = 1337;
    dev.y_steps = 876;

    tpp_engine_t *eng = tpp_engine_create(&dev, NULL);
    TPP_REQUIRE(eng != NULL);

    double total_before = 0.0;
    int zeros_before = run_coarse_vsync_glide(eng, 1000000000ULL, false, &total_before);
    TPP_CHECK_EQ_I64(zeros_before, 0);
    TPP_CHECK(total_before > 30.0);

    double ptr_before = 0.0;
    int ptr_zeros_before = run_coarse_vsync_glide(eng, 4000000000ULL, true, &ptr_before);
    TPP_CHECK_EQ_I64(ptr_zeros_before, 0);
    TPP_CHECK(ptr_before > 5.0);

    tpp_engine_reset(eng, NULL);

    double total_after = 0.0;
    int zeros_after = run_coarse_vsync_glide(eng, 8000000000ULL, false, &total_after);
    TPP_CHECK_EQ_I64(zeros_after, 0);
    TPP_CHECK_NEAR(total_after, total_before, 1e-6);

    double ptr_after = 0.0;
    int ptr_zeros_after = run_coarse_vsync_glide(eng, 11000000000ULL, true, &ptr_after);
    TPP_CHECK_EQ_I64(ptr_zeros_after, 0);
    TPP_CHECK_NEAR(ptr_after, ptr_before, 1e-6);

    tpp_engine_destroy(eng);
}

static void test_async_palm_telemetry_cancels_short_tap_and_manages_demand(void) {
    tpp_device_info_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.width_mm = 111.42;
    dev.height_mm = 73.0;
    dev.is_clickpad = true;

    /* 1. RED-to-GREEN: 22 ms lifted palm click in TPP_TAP_TAPPED cancelled retroactively at 51 ms. */
    tpp_engine_t *eng = tpp_engine_create(&dev, NULL);
    TPP_REQUIRE(eng != NULL);

    uint64_t t0 = 1000000000ULL;
    tpp_contact_t graze = tpp_make_contact(5049, TPP_CONTACT_MAKE_TOUCH, 80.0, 20.0, 0.0);
    /* Use a distinct hw_t_ns domain to prove demand timestamps stay in host monotonic t_ns. */
    tpp_push_contacts(eng, t0, 500000000ULL, &graze, 1);

    tpp_telemetry_demand_t demand;
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_REQUIRE(demand.count == 1);
    TPP_CHECK_EQ_I64(demand.targets[0].contact_id, 5049);
    TPP_CHECK_EQ_U64(demand.targets[0].reason, TPP_TELEMETRY_REASON_TAP_VERIFY);
    TPP_CHECK_EQ_U64(demand.targets[0].touchdown_ns, t0);
    TPP_CHECK(demand.targets[0].deadline_ns > t0);

    tpp_push_contacts(eng, t0 + 22000000ULL, 522000000ULL, NULL, 0);
    tpp_event_batch_t b = tick_vsync_at(eng, t0 + 36000000ULL);
    TPP_CHECK_EQ_U64(b.count, 0);
    TPP_CHECK(tpp_need_vsync_tick(eng)); /* Waiting in TPP_TAP_TAPPED */

    /* Lifted contact still appears in demand during TPP_TAP_TAPPED. */
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_REQUIRE(demand.count == 1);
    TPP_CHECK_EQ_I64(demand.targets[0].contact_id, 5049);
    TPP_CHECK_EQ_U64(demand.targets[0].reason, TPP_TELEMETRY_REASON_TAP_VERIFY);

    /* Palm telemetry arrives at t + 51 ms and silently cancels the pending tap. */
    tpp_contact_telemetry_t palm_tel = {
        .contact_id = 5049,
        .flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE,
        .sample_time_ns = t0 + 51000000ULL,
        .major_mm = 26.1,
        .minor_mm = 15.0,
        .orientation_rad = 0.0,
        .pressure = 0.14,
    };
    tpp_event_batch_t tel_batch;
    tpp_push_contact_telemetry(eng, &palm_tel, 1, &tel_batch);
    TPP_CHECK_EQ_U64(tel_batch.count, 0);
    TPP_CHECK(!tpp_need_vsync_tick(eng));

    /* Ticking past the 180 ms tap_drag_timeout_s emits zero buttons. */
    b = tick_vsync_at(eng, t0 + 300000000ULL);
    TPP_CHECK_EQ_U64(b.count, 0);

    /* 2. Latency-to-budget three-case boundary (52 ms, 72 ms, 110 ms vs 80 ms ceiling + set_params). */
    tpp_config_t cfg_nodrag;
    tpp_config_default(&cfg_nodrag);
    cfg_nodrag.tap_drag = false;
    tpp_engine_set_config(eng, &cfg_nodrag, NULL);

    /* Case A: tail 110 ms > 80 ms ceiling -> active budget 0 (emits immediately on lift). */
    tpp_engine_set_telemetry_latency(eng, 110000000ULL, 12000000ULL);
    uint64_t t1 = 2000000000ULL;
    tpp_contact_t tap_slow = tpp_make_contact(6001, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_push_contacts(eng, t1, t1, &tap_slow, 1);
    tpp_push_contacts(eng, t1 + 22000000ULL, t1 + 22000000ULL, NULL, 0);
    b = tick_vsync_at(eng, t1 + 40000000ULL);
    TPP_CHECK_EQ_U64(b.count, 2); /* Immediate press+release; no wasted 80 ms wait */

    /* Case B: tail 52 ms + 12 ms margin = 64 ms <= 80 ms ceiling -> holds & early-releases at 51 ms. */
    tpp_engine_set_telemetry_latency(eng, 52000000ULL, 12000000ULL);
    uint64_t t2 = 3000000000ULL;
    tpp_contact_t tap_fast = tpp_make_contact(6002, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_push_contacts(eng, t2, t2, &tap_fast, 1);
    tpp_push_contacts(eng, t2 + 22000000ULL, t2 + 22000000ULL, NULL, 0);
    b = tick_vsync_at(eng, t2 + 40000000ULL);
    TPP_CHECK_EQ_U64(b.count, 0); /* Held in VERIFY_WAIT */
    TPP_CHECK(tpp_need_vsync_tick(eng));
    tpp_contact_telemetry_t clean_tel = {
        .contact_id = 6002,
        .flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE,
        .sample_time_ns = t2 + 51000000ULL,
        .major_mm = 14.5,
        .minor_mm = 13.0,
        .pressure = 1.0,
    };
    tpp_push_contact_telemetry(eng, &clean_tel, 1, &tel_batch);
    TPP_REQUIRE(tel_batch.count == 2);
    TPP_CHECK_EQ_U64(tel_batch.events[0].type, TPP_EVENT_BUTTON);
    TPP_CHECK(tel_batch.events[0].data.button.pressed && !tel_batch.events[1].data.button.pressed);

    /* Case C: tail 72 ms <= 80 ms ceiling < 84 ms clamps to 80 ms; lowering ceiling to 60 ms disables wait. */
    tpp_engine_set_telemetry_latency(eng, 72000000ULL, 12000000ULL);
    tpp_params_t params;
    TPP_REQUIRE(tpp_engine_get_params(eng, &params, sizeof(params)));
    params.telemetry.tap_verify_ceiling_s = 0.060;
    TPP_REQUIRE(tpp_engine_set_params(eng, &params, sizeof(params)));
    uint64_t t3 = 4000000000ULL;
    tpp_contact_t tap_reclamp = tpp_make_contact(6003, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_push_contacts(eng, t3, t3, &tap_reclamp, 1);
    tpp_push_contacts(eng, t3 + 22000000ULL, t3 + 22000000ULL, NULL, 0);
    b = tick_vsync_at(eng, t3 + 40000000ULL);
    TPP_CHECK_EQ_U64(b.count, 2); /* 72 ms > new 60 ms ceiling => 0 wait */

    /* 3. Demand omits native-ellipse, moving (>= 4 mm), and verified contacts; cache protects resting finger. */
    tpp_engine_reset(eng, NULL);
    uint64_t t4 = 5000000000ULL;
    tpp_contact_t rest = tpp_make_contact(7000, TPP_CONTACT_MAKE_TOUCH, 40.0, 40.0, 0.0);
    tpp_push_contacts(eng, t4, t4, &rest, 1);
    tick_vsync_at(eng, t4 + 16000000ULL);
    tpp_contact_telemetry_t rest_tel = {
        .contact_id = 7000,
        .flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE,
        .sample_time_ns = t4 + 20000000ULL,
        .major_mm = 15.0,
        .minor_mm = 13.0,
        .pressure = 0.95,
    };
    tpp_push_contact_telemetry(eng, &rest_tel, 1, NULL);

    /* Push 25 sequential second-finger touches; resting contact 7000 must remain verified. */
    for (int i = 0; i < 25; i++) {
        uint64_t ts = t4 + 50000000ULL + (uint64_t)i * 20000000ULL;
        tpp_contact_t pair[2] = {
            tpp_make_contact(7000, TPP_CONTACT_TOUCHING, 40.0, 40.0, 0.0),
            tpp_make_contact(7100 + i, TPP_CONTACT_MAKE_TOUCH, 70.0, 40.0, 0.0),
        };
        tpp_push_contacts(eng, ts, ts, pair, 2);
        tick_vsync_at(eng, ts + 16000000ULL);
    }
    tpp_contact_t rest_only = tpp_make_contact(7000, TPP_CONTACT_TOUCHING, 40.0, 40.0, 0.0);
    tpp_push_contacts(eng, t4 + 700000000ULL, t4 + 700000000ULL, &rest_only, 1);
    tick_vsync_at(eng, t4 + 720000000ULL);
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 0);

    /* Moving >= 4 mm omits contact from demand; native HAS_ELLIPSE omits immediately. */
    tpp_contact_t native_el = tpp_make_contact(8001, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 1.0);
    native_el.flags |= TPP_CONTACT_HAS_ELLIPSE;
    native_el.major_mm = 14.0;
    native_el.minor_mm = 12.0;
    tpp_push_contacts(eng, t4 + 800000000ULL, t4 + 800000000ULL, &native_el, 1);
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 0);

    tpp_contact_t mover = tpp_make_contact(8002, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_push_contacts(eng, t4 + 900000000ULL, t4 + 900000000ULL, &mover, 1);
    tick_vsync_at(eng, t4 + 916000000ULL);
    mover.state = TPP_CONTACT_TOUCHING;
    mover.x_mm = 55.0; /* 5 mm >= 4 mm */
    tpp_push_contacts(eng, t4 + 924000000ULL, t4 + 924000000ULL, &mover, 1);
    tick_vsync_at(eng, t4 + 940000000ULL);
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 0);

    /* 4. Malformed telemetry (HAS_SIZE or non-finite/non-positive metrics) is stripped on ingress
     *    without prematurely verifying a pending tap or blocking valid follow-up palm cancellation.
     */
    tpp_engine_reset(eng, NULL);
    TPP_REQUIRE(tpp_params_default(&params, sizeof(params)));
    TPP_REQUIRE(tpp_engine_set_params(eng, &params, sizeof(params)));
    tpp_engine_set_telemetry_latency(eng, 52000000ULL, 12000000ULL);
    uint64_t t5 = 7000000000ULL;
    tpp_contact_t graze_bad = tpp_make_contact(9001, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_push_contacts(eng, t5, t5, &graze_bad, 1);
    tpp_push_contacts(eng, t5 + 22000000ULL, t5 + 22000000ULL, NULL, 0);
    b = tick_vsync_at(eng, t5 + 40000000ULL);
    TPP_CHECK_EQ_U64(b.count, 0); /* Held in VERIFY_WAIT */
    TPP_CHECK(tpp_need_vsync_tick(eng));

    tpp_contact_telemetry_t malformed[4] = {
        { .contact_id = 9001, .flags = TPP_CONTACT_HAS_SIZE, .sample_time_ns = t5 + 42000000ULL },
        { .contact_id = 9001, .flags = TPP_CONTACT_HAS_ELLIPSE, .sample_time_ns = t5 + 43000000ULL,
          .major_mm = NAN, .minor_mm = 10.0 },
        { .contact_id = 9001, .flags = TPP_CONTACT_HAS_ELLIPSE, .sample_time_ns = t5 + 44000000ULL,
          .major_mm = 12.0, .minor_mm = 0.0 },
        { .contact_id = 9001, .flags = TPP_CONTACT_HAS_ORIENTATION | TPP_CONTACT_HAS_PRESSURE,
          .sample_time_ns = t5 + 45000000ULL, .orientation_rad = NAN, .pressure = -0.5 },
    };
    tpp_push_contact_telemetry(eng, malformed, 4, &tel_batch);
    TPP_CHECK_EQ_U64(tel_batch.count, 0);
    TPP_CHECK(tpp_need_vsync_tick(eng));
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_REQUIRE(demand.count == 1);
    TPP_CHECK_EQ_I64(demand.targets[0].contact_id, 9001);

    tpp_contact_telemetry_t real_palm = {
        .contact_id = 9001,
        .flags = TPP_CONTACT_HAS_SIZE | TPP_CONTACT_HAS_PRESSURE,
        .sample_time_ns = t5 + 50000000ULL,
        .pressure = 0.12,
    };
    tpp_push_contact_telemetry(eng, &real_palm, 1, &tel_batch);
    TPP_CHECK_EQ_U64(tel_batch.count, 0);
    TPP_CHECK(!tpp_need_vsync_tick(eng));
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 0);

    /* 5. Pre-VSync and in-flight stale palm telemetry must not palm-lock a contact that has
     *    already moved >= palm_verify_max_travel_mm (4.0 mm), even if it circles back; reusing
     *    the same ID on a fresh MAKE_TOUCH resets travel so a stationary palm still locks.
     */
    tpp_engine_reset(eng, NULL);
    tpp_engine_set_log_filter(eng, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ALL);
    tpp_log_record_t log_recs[TPP_LOG_RING_CAPACITY];
    (void)tpp_engine_drain_logs(eng, log_recs, TPP_LOG_RING_CAPACITY, NULL);

    /* 5a. Pre-VSync movement >= 4 mm omits demand and ignores stale pre-VSync pressure=0.0. */
    uint64_t t6 = 8000000000ULL;
    tpp_contact_t fast_c = tpp_make_contact(9501, TPP_CONTACT_MAKE_TOUCH, 40.0, 40.0, 0.0);
    tpp_push_contacts(eng, t6, t6, &fast_c, 1);
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 1);

    fast_c.state = TPP_CONTACT_TOUCHING;
    fast_c.x_mm = 46.0; /* 6 mm >= 4 mm before first VSync tick */
    tpp_push_contacts(eng, t6 + 7000000ULL, t6 + 7000000ULL, &fast_c, 1);
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 0);

    /* Circle back within 4 mm of touchdown; high-water max_travel_mm stays >= 4 mm. */
    fast_c.x_mm = 42.0;
    tpp_push_contacts(eng, t6 + 14000000ULL, t6 + 14000000ULL, &fast_c, 1);

    tpp_contact_telemetry_t stale_empty_glass = {
        .contact_id = 9501,
        .flags = TPP_CONTACT_HAS_PRESSURE,
        .sample_time_ns = t6 + 18000000ULL,
        .pressure = 0.0,
    };
    tpp_push_contact_telemetry(eng, &stale_empty_glass, 1, &tel_batch);

    /* First VSync + continued swipe must still emit normal pointer motion (not palm-locked). */
    b = tick_vsync_at(eng, t6 + 24000000ULL);
    fast_c.x_mm = 50.0;
    tpp_push_contacts(eng, t6 + 28000000ULL, t6 + 28000000ULL, &fast_c, 1);
    tpp_event_batch_t b2 = tick_vsync_at(eng, t6 + 40000000ULL);
    /* Post-VSync stale arrival must also be ignored. */
    stale_empty_glass.sample_time_ns = t6 + 42000000ULL;
    tpp_push_contact_telemetry(eng, &stale_empty_glass, 1, &tel_batch);
    fast_c.x_mm = 56.0;
    tpp_push_contacts(eng, t6 + 46000000ULL, t6 + 46000000ULL, &fast_c, 1);
    tpp_event_batch_t b3 = tick_vsync_at(eng, t6 + 56000000ULL);

    double total_dx = 0.0;
    const tpp_event_batch_t *batches[3] = { &b, &b2, &b3 };
    for (int bi = 0; bi < 3; bi++) {
        double dx = 0.0;
        batch_sum_pointer(batches[bi], &dx, NULL);
        total_dx += fabs(dx);
    }
    TPP_CHECK(total_dx > 5.0);

    uint32_t n_logs = drain_engine_logs_no_drop(eng, log_recs);
    for (uint32_t i = 0U; i < n_logs; i++) {
        TPP_CHECK(log_recs[i].kind != TPP_LOG_PALM_LOCKED);
    }

    /* 5b. Lift and reuse the same ID 9501 on a fresh stationary MAKE_TOUCH: palm lock works. */
    tpp_push_contacts(eng, t6 + 64000000ULL, t6 + 64000000ULL, NULL, 0);
    tick_vsync_at(eng, t6 + 76000000ULL);

    uint64_t t7 = t6 + 120000000ULL;
    tpp_contact_t reused_palm = tpp_make_contact(9501, TPP_CONTACT_MAKE_TOUCH, 40.0, 40.0, 0.0);
    tpp_push_contacts(eng, t7, t7, &reused_palm, 1);
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 1);

    tpp_contact_telemetry_t stationary_palm = {
        .contact_id = 9501,
        .flags = TPP_CONTACT_HAS_PRESSURE,
        .sample_time_ns = t7 + 10000000ULL,
        .pressure = 0.0,
    };
    tpp_push_contact_telemetry(eng, &stationary_palm, 1, &tel_batch);
    tick_vsync_at(eng, t7 + 20000000ULL);
    reused_palm.state = TPP_CONTACT_TOUCHING;
    reused_palm.x_mm = 50.0;
    tpp_push_contacts(eng, t7 + 28000000ULL, t7 + 28000000ULL, &reused_palm, 1);
    tpp_event_batch_t b_palm = tick_vsync_at(eng, t7 + 40000000ULL);
    TPP_CHECK_EQ_I64(batch_count_type(&b_palm, TPP_EVENT_POINTER_MOTION), 0);

    int reused_palm_logs = 0;
    n_logs = drain_engine_logs_no_drop(eng, log_recs);
    for (uint32_t i = 0U; i < n_logs; i++) {
        if (log_recs[i].kind == TPP_LOG_PALM_LOCKED && log_recs[i].contact_id == 9501) {
            reused_palm_logs++;
        }
    }
    TPP_CHECK_EQ_I64(reused_palm_logs, 1);

    /* 5c. palm_verify_max_travel_mm == 0.0 disables the travel bypass (0.0 = disabled). */
    tpp_params_t zero_travel_params;
    TPP_REQUIRE(tpp_engine_get_params(eng, &zero_travel_params, sizeof(zero_travel_params)));
    zero_travel_params.telemetry.palm_verify_max_travel_mm = 0.0;
    TPP_REQUIRE(tpp_engine_set_params(eng, &zero_travel_params, sizeof(zero_travel_params)));
    tpp_engine_reset(eng, NULL);
    (void)tpp_engine_drain_logs(eng, log_recs, TPP_LOG_RING_CAPACITY, NULL);

    uint64_t t8 = t7 + 200000000ULL;
    tpp_contact_t far_palm = tpp_make_contact(9502, TPP_CONTACT_MAKE_TOUCH, 40.0, 40.0, 0.0);
    tpp_push_contacts(eng, t8, t8, &far_palm, 1);
    far_palm.state = TPP_CONTACT_TOUCHING;
    far_palm.x_mm = 46.0; /* 6 mm travel before VSync, still in demand when limit == 0.0 */
    tpp_push_contacts(eng, t8 + 7000000ULL, t8 + 7000000ULL, &far_palm, 1);
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 1);
    TPP_CHECK_EQ_I64(demand.targets[0].contact_id, 9502);

    tpp_contact_telemetry_t far_palm_tel = {
        .contact_id = 9502,
        .flags = TPP_CONTACT_HAS_PRESSURE,
        .sample_time_ns = t8 + 10000000ULL,
        .pressure = 0.0,
    };
    tpp_push_contact_telemetry(eng, &far_palm_tel, 1, &tel_batch);
    tick_vsync_at(eng, t8 + 20000000ULL);
    far_palm.x_mm = 54.0;
    tpp_push_contacts(eng, t8 + 28000000ULL, t8 + 28000000ULL, &far_palm, 1);
    tpp_event_batch_t b_far_palm = tick_vsync_at(eng, t8 + 40000000ULL);
    TPP_CHECK_EQ_I64(batch_count_type(&b_far_palm, TPP_EVENT_POINTER_MOTION), 0);

    int far_palm_logs = 0;
    n_logs = drain_engine_logs_no_drop(eng, log_recs);
    for (uint32_t i = 0U; i < n_logs; i++) {
        if (log_recs[i].kind == TPP_LOG_PALM_LOCKED && log_recs[i].contact_id == 9502) {
            TPP_CHECK(log_recs[i].data.palm.from_async_telemetry);
            far_palm_logs++;
        }
    }
    TPP_CHECK_EQ_I64(far_palm_logs, 1);

    tpp_engine_destroy(eng);
}

static void test_pinch_lifecycle_coalescing_and_cancellation(void) {
    const uint64_t dt = 8000000ULL;
    const uint64_t t0 = 1000000000ULL;
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    TPP_CHECK(cfg.pinch_enabled);

    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    /* 1. Touchdown and expand past 2.0 mm -> PINCH_BEGIN(2), no redundant update on begin frame. */
    tpp_contact_t cs[2] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 45.0, 36.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 65.0, 36.0, 0.6),
    };
    tpp_push_contacts(eng, t0, t0, cs, 2);
    tpp_event_batch_t b = tick_vsync_at(eng, t0 + 16000000ULL);
    TPP_CHECK_EQ_I64(batch_find_event(&b, TPP_EVENT_GESTURE_PINCH_BEGIN), -1);

    cs[0].state = TPP_CONTACT_TOUCHING;
    cs[1].state = TPP_CONTACT_TOUCHING;
    cs[0].x_mm = 43.5;
    cs[1].x_mm = 66.5; /* span 23 mm -> unlocks pinch */
    tpp_push_contacts(eng, t0 + 3ULL * dt, t0 + 3ULL * dt, cs, 2);
    b = tick_vsync_at(eng, t0 + 3ULL * dt + 16000000ULL);
    int begin_idx = batch_find_event(&b, TPP_EVENT_GESTURE_PINCH_BEGIN);
    TPP_REQUIRE(begin_idx >= 0);
    TPP_CHECK_EQ_I64(b.events[begin_idx].data.gesture_pinch_begin.fingers, 2);
    TPP_CHECK_EQ_I64(batch_find_event(&b, TPP_EVENT_GESTURE_PINCH_UPDATE), -1);

    /* Two movement frames coalesced in one VSync tick sum dx/dy/rotation and keep latest scale. */
    cs[0].x_mm = 42.5;
    cs[0].y_mm = 37.0;
    cs[1].x_mm = 68.5;
    cs[1].y_mm = 37.0; /* centroid dx=+0.5, dy=-1.0, span=26 */
    tpp_push_contacts(eng, t0 + 4ULL * dt, t0 + 4ULL * dt, cs, 2);
    cs[0].x_mm = 41.5;
    cs[0].y_mm = 39.0;
    cs[1].x_mm = 70.5;
    cs[1].y_mm = 39.0; /* centroid dx=+0.5 (total +1.0), dy=-2.0 (total -3.0), span=29 */
    tpp_push_contacts(eng, t0 + 5ULL * dt, t0 + 5ULL * dt, cs, 2);
    b = tick_vsync_at(eng, t0 + 5ULL * dt + 16000000ULL);
    int upd_idx = batch_find_event(&b, TPP_EVENT_GESTURE_PINCH_UPDATE);
    TPP_REQUIRE(upd_idx >= 0);
    TPP_CHECK_NEAR(b.events[upd_idx].data.gesture_pinch_update.dx_mm, 1.0, 0.05);
    TPP_CHECK_NEAR(b.events[upd_idx].data.gesture_pinch_update.dy_mm, -3.0, 0.05);
    TPP_CHECK_NEAR(b.events[upd_idx].data.gesture_pinch_update.scale, 29.0 / 23.0, 0.02);

    /* Stationary frame while active emits no redundant PINCH_UPDATE, and DWT does not kill it. */
    tpp_notify_typing_activity(eng, t0 + 6ULL * dt);
    tpp_push_contacts(eng, t0 + 6ULL * dt, t0 + 6ULL * dt, cs, 2);
    b = tick_vsync_at(eng, t0 + 6ULL * dt + 16000000ULL);
    TPP_CHECK_EQ_I64(batch_find_event(&b, TPP_EVENT_GESTURE_PINCH_UPDATE), -1);
    TPP_CHECK_EQ_I64(batch_find_event(&b, TPP_EVENT_GESTURE_PINCH_END), -1);

    /* 2-to-3 transition emits PINCH_END(cancelled=false) strictly before SWIPE_BEGIN(3). */
    tpp_contact_t cs3[3] = {
        cs[0],
        cs[1],
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 56.0, 50.0, 0.6),
    };
    tpp_push_contacts(eng, t0 + 7ULL * dt, t0 + 7ULL * dt, cs3, 3);
    b = tick_vsync_at(eng, t0 + 7ULL * dt + 16000000ULL);
    int pinch_end_idx = batch_find_event(&b, TPP_EVENT_GESTURE_PINCH_END);
    int swipe_begin_idx = batch_find_event(&b, TPP_EVENT_GESTURE_SWIPE_BEGIN);
    TPP_REQUIRE(pinch_end_idx >= 0);
    TPP_REQUIRE(swipe_begin_idx >= 0);
    TPP_CHECK(pinch_end_idx < swipe_begin_idx);
    TPP_CHECK(!b.events[pinch_end_idx].data.gesture_pinch_end.cancelled);

    /* Lift all to clear. */
    uint64_t t1 = t0 + 20ULL * dt;
    tpp_push_contacts(eng, t1, t1, NULL, 0);
    tick_vsync_at(eng, t1 + 16000000ULL);

    /* 2. Quick pinch disqualifies 2-finger tap (no BTN_RIGHT) and cancels on config disable. */
    uint64_t t2 = t1 + 200000000ULL;
    tpp_contact_t qp[2] = {
        tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 45.0, 36.0, 0.6),
        tpp_make_contact(11, TPP_CONTACT_MAKE_TOUCH, 65.0, 36.0, 0.6),
    };
    tpp_push_contacts(eng, t2, t2, qp, 2);
    tick_vsync_at(eng, t2 + 16000000ULL);
    qp[0].state = TPP_CONTACT_TOUCHING;
    qp[1].state = TPP_CONTACT_TOUCHING;
    qp[0].x_mm = 43.8;
    qp[1].x_mm = 66.2;
    tpp_push_contacts(eng, t2 + 3ULL * dt, t2 + 3ULL * dt, qp, 2);
    b = tick_vsync_at(eng, t2 + 3ULL * dt + 16000000ULL);
    TPP_REQUIRE(batch_find_event(&b, TPP_EVENT_GESTURE_PINCH_BEGIN) >= 0);

    /* Lift within tap window -> PINCH_END(cancelled=false), zero BTN_RIGHT. */
    tpp_push_contacts(eng, t2 + 5ULL * dt, t2 + 5ULL * dt, NULL, 0);
    b = tick_vsync_at(eng, t2 + 5ULL * dt + 16000000ULL);
    TPP_REQUIRE(batch_find_event(&b, TPP_EVENT_GESTURE_PINCH_END) >= 0);
    TPP_CHECK_EQ_I64(batch_find_event(&b, TPP_EVENT_BUTTON), -1);
    b = tick_vsync_at(eng, t2 + 300000000ULL);
    TPP_CHECK_EQ_I64(batch_find_event(&b, TPP_EVENT_BUTTON), -1);

    /* 3. Mid-pinch cancellation on physical click, config disable, and reset. */
    uint64_t t3 = t2 + 500000000ULL;
    tpp_contact_t c3[2] = {
        tpp_make_contact(20, TPP_CONTACT_MAKE_TOUCH, 45.0, 36.0, 0.6),
        tpp_make_contact(21, TPP_CONTACT_MAKE_TOUCH, 65.0, 36.0, 0.6),
    };
    tpp_push_contacts(eng, t3, t3, c3, 2);
    tick_vsync_at(eng, t3 + 16000000ULL);
    c3[0].state = TPP_CONTACT_TOUCHING;
    c3[1].state = TPP_CONTACT_TOUCHING;
    c3[0].x_mm = 43.0;
    c3[1].x_mm = 67.0;
    tpp_push_contacts(eng, t3 + 3ULL * dt, t3 + 3ULL * dt, c3, 2);
    tick_vsync_at(eng, t3 + 3ULL * dt + 16000000ULL);

    tpp_event_batch_t click_b = push_btn_at(eng, t3 + 4ULL * dt, TPP_BTN_LEFT, true);
    int clk_end = batch_find_event(&click_b, TPP_EVENT_GESTURE_PINCH_END);
    int clk_btn = batch_find_event(&click_b, TPP_EVENT_BUTTON);
    TPP_REQUIRE(clk_end >= 0);
    TPP_REQUIRE(clk_btn >= 0);
    TPP_CHECK(clk_end < clk_btn);
    TPP_CHECK(click_b.events[clk_end].data.gesture_pinch_end.cancelled);
    push_btn_at(eng, t3 + 5ULL * dt, TPP_BTN_LEFT, false);
    tpp_push_contacts(eng, t3 + 6ULL * dt, t3 + 6ULL * dt, NULL, 0);
    tick_vsync_at(eng, t3 + 6ULL * dt + 16000000ULL);

    /* Config disable cancels active pinch with cancelled = true. */
    uint64_t t4 = t3 + 200000000ULL;
    tpp_contact_t c4[2] = {
        tpp_make_contact(30, TPP_CONTACT_MAKE_TOUCH, 45.0, 36.0, 0.6),
        tpp_make_contact(31, TPP_CONTACT_MAKE_TOUCH, 65.0, 36.0, 0.6),
    };
    tpp_push_contacts(eng, t4, t4, c4, 2);
    tick_vsync_at(eng, t4 + 16000000ULL);
    c4[0].state = TPP_CONTACT_TOUCHING;
    c4[1].state = TPP_CONTACT_TOUCHING;
    c4[0].x_mm = 43.0;
    c4[1].x_mm = 67.0;
    tpp_push_contacts(eng, t4 + 3ULL * dt, t4 + 3ULL * dt, c4, 2);
    tick_vsync_at(eng, t4 + 3ULL * dt + 16000000ULL);

    cfg.pinch_enabled = false;
    tpp_event_batch_t dis_b;
    tpp_engine_set_config(eng, &cfg, &dis_b);
    int dis_end = batch_find_event(&dis_b, TPP_EVENT_GESTURE_PINCH_END);
    TPP_REQUIRE(dis_end >= 0);
    TPP_CHECK(dis_b.events[dis_end].data.gesture_pinch_end.cancelled);

    /* Re-enable, start pinch, and verify tpp_engine_reset() cancels with cancelled = true. */
    tpp_push_contacts(eng, t4 + 5ULL * dt, t4 + 5ULL * dt, NULL, 0);
    tick_vsync_at(eng, t4 + 5ULL * dt + 16000000ULL);
    cfg.pinch_enabled = true;
    tpp_engine_set_config(eng, &cfg, NULL);
    uint64_t t5 = t4 + 200000000ULL;
    tpp_contact_t c5[2] = {
        tpp_make_contact(40, TPP_CONTACT_MAKE_TOUCH, 45.0, 36.0, 0.6),
        tpp_make_contact(41, TPP_CONTACT_MAKE_TOUCH, 65.0, 36.0, 0.6),
    };
    tpp_push_contacts(eng, t5, t5, c5, 2);
    tick_vsync_at(eng, t5 + 16000000ULL);
    c5[0].state = TPP_CONTACT_TOUCHING;
    c5[1].state = TPP_CONTACT_TOUCHING;
    c5[0].x_mm = 43.0;
    c5[1].x_mm = 67.0;
    tpp_push_contacts(eng, t5 + 3ULL * dt, t5 + 3ULL * dt, c5, 2);
    tick_vsync_at(eng, t5 + 3ULL * dt + 16000000ULL);

    tpp_event_batch_t rst_b;
    tpp_engine_reset(eng, &rst_b);
    int rst_end = batch_find_event(&rst_b, TPP_EVENT_GESTURE_PINCH_END);
    TPP_REQUIRE(rst_end >= 0);
    TPP_CHECK(rst_b.events[rst_end].data.gesture_pinch_end.cancelled);

    tpp_engine_destroy(eng);
}

static void test_dwt_config_unknown_button_and_extreme_timeouts(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1a. Disabling disable_while_typing mid-suppression immediately unblocks demand and motion
     * without requiring a lift, and lifting does not emit a phantom tap.
     */
    tpp_engine_t *eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);

    uint64_t t0 = 1000000000ULL;
    tpp_notify_typing_activity(eng, t0);
    uint64_t t_land = t0 + 50000000ULL;
    tpp_contact_t c0 = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_push_contacts(eng, t_land, t_land, &c0, 1);
    tpp_event_batch_t b_sup = tick_vsync_at(eng, t_land + vsync_dt);
    double px = 0.0;
    batch_sum_pointer(&b_sup, &px, NULL);
    TPP_CHECK(px == 0.0);

    tpp_telemetry_demand_t demand;
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 0);

    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.disable_while_typing = false;
    tpp_event_batch_t b_cfg;
    TPP_CHECK(tpp_engine_set_config(eng, &cfg, &b_cfg));

    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 1);
    if (demand.count == 1) {
        TPP_CHECK_EQ_I64(demand.targets[0].contact_id, 1);
    }

    uint64_t v = t_land + 2ULL * vsync_dt;
    double moved_after_disable = 0.0;
    for (int k = 1; k <= 12; k++) {
        uint64_t ts = t_land + (uint64_t)k * sensor_dt + vsync_dt;
        tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 50.0 + k * 1.5, 40.0, 0.0);
        tpp_push_contacts(eng, ts, ts, &c, 1);
        while (v <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v);
            double dx = 0.0;
            batch_sum_pointer(&b, &dx, NULL);
            moved_after_disable += fabs(dx);
            v += vsync_dt;
        }
    }
    TPP_CHECK(moved_after_disable > 10.0);

    uint64_t t_lift = v;
    tpp_push_contacts(eng, t_lift, t_lift, NULL, 0);
    int phantom_btns = 0;
    for (int i = 1; i <= 20; i++) {
        tpp_event_batch_t b = tick_vsync_at(eng, t_lift + (uint64_t)i * vsync_dt);
        phantom_btns += batch_count_type(&b, TPP_EVENT_BUTTON);
    }
    TPP_CHECK_EQ_I64(phantom_btns, 0);

    /* 1b. Setting dwt_timeout_s = 0.0 mid-suppression also clears DWT immediately. */
    tpp_config_default(&cfg);
    TPP_CHECK(tpp_engine_set_config(eng, &cfg, NULL));
    uint64_t t1 = 3000000000ULL;
    tpp_notify_typing_activity(eng, t1);
    uint64_t t1_land = t1 + 50000000ULL;
    tpp_contact_t c1 = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_push_contacts(eng, t1_land, t1_land, &c1, 1);
    tick_vsync_at(eng, t1_land + vsync_dt);
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 0);

    cfg.dwt_timeout_s = 0.0;
    TPP_CHECK(tpp_engine_set_config(eng, &cfg, NULL));
    tpp_engine_telemetry_demand(eng, &demand);
    TPP_CHECK_EQ_U64(demand.count, 1);

    uint64_t v1 = t1_land + 2ULL * vsync_dt;
    double moved_zero_timeout = 0.0;
    for (int k = 1; k <= 12; k++) {
        uint64_t ts = t1_land + (uint64_t)k * sensor_dt + vsync_dt;
        tpp_contact_t c = tpp_make_contact(2, TPP_CONTACT_TOUCHING, 50.0 + k * 1.5, 40.0, 0.0);
        tpp_push_contacts(eng, ts, ts, &c, 1);
        while (v1 <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng, v1);
            double dx = 0.0;
            batch_sum_pointer(&b, &dx, NULL);
            moved_zero_timeout += fabs(dx);
            v1 += vsync_dt;
        }
    }
    TPP_CHECK(moved_zero_timeout > 10.0);
    tpp_engine_destroy(eng);

    /* 2a. Unknown physical button press during DWT neither clears DWT nor emits events. */
    tpp_engine_t *eng_unk = create_default_engine(true, NULL);
    TPP_REQUIRE(eng_unk != NULL);
    uint64_t t2 = 5000000000ULL;
    tpp_notify_typing_activity(eng_unk, t2);
    uint64_t t2_land = t2 + 50000000ULL;
    tpp_contact_t c2 = tpp_make_contact(20, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_push_contacts(eng_unk, t2_land, t2_land, &c2, 1);
    tick_vsync_at(eng_unk, t2_land + vsync_dt);

    tpp_event_batch_t b_unk = push_btn_at(eng_unk, t2_land + 20000000ULL, 0x9999U, true);
    TPP_CHECK_EQ_U64(b_unk.count, 0);

    uint64_t v2 = t2_land + 2ULL * vsync_dt;
    double moved_unk = 0.0;
    for (int k = 1; k <= 10; k++) {
        uint64_t ts = t2_land + (uint64_t)k * sensor_dt + vsync_dt;
        tpp_contact_t c = tpp_make_contact(20, TPP_CONTACT_TOUCHING, 50.0 + k * 1.5, 40.0, 0.0);
        tpp_push_contacts(eng_unk, ts, ts, &c, 1);
        while (v2 <= ts + vsync_dt) {
            tpp_event_batch_t b = tick_vsync_at(eng_unk, v2);
            double dx = 0.0;
            batch_sum_pointer(&b, &dx, NULL);
            moved_unk += fabs(dx);
            v2 += vsync_dt;
        }
    }
    TPP_CHECK(moved_unk == 0.0);
    tpp_engine_destroy(eng_unk);

    /* 2b. Outside DWT, an unknown physical button press does not flush unfed contacts early. */
    tpp_engine_t *eng_flush = create_default_engine(true, NULL);
    TPP_REQUIRE(eng_flush != NULL);
    uint64_t t3 = 6000000000ULL;
    tpp_contact_t cs3[3] = {
        tpp_make_contact(30, TPP_CONTACT_MAKE_TOUCH, 40.0, 40.0, 0.6),
        tpp_make_contact(31, TPP_CONTACT_MAKE_TOUCH, 58.0, 40.0, 0.6),
        tpp_make_contact(32, TPP_CONTACT_MAKE_TOUCH, 76.0, 40.0, 0.6),
    };
    tpp_push_contacts(eng_flush, t3, t3, cs3, 3);
    tpp_event_batch_t b_no_flush = push_btn_at(eng_flush, t3 + 1000000ULL, 0x9999U, true);
    TPP_CHECK_EQ_U64(b_no_flush.count, 0);
    tpp_event_batch_t b_swipe = tick_vsync_at(eng_flush, t3 + 16000000ULL);
    TPP_CHECK(batch_find_event(&b_swipe, TPP_EVENT_GESTURE_SWIPE_BEGIN) >= 0);
    tpp_engine_destroy(eng_flush);

    /* 3. Extreme finite timeouts (1e10 s in (LLONG_MAX, UINT64_MAX) ns and 1e300 s) stay
     * UB-free and produce exact / saturated uint64_t deadlines.
     */
    tpp_config_t cfg_notap;
    tpp_config_default(&cfg_notap);
    cfg_notap.tap_to_click = false;
    tpp_engine_t *eng_palm = create_default_engine(true, &cfg_notap);
    TPP_REQUIRE(eng_palm != NULL);

    tpp_params_t params;
    TPP_REQUIRE(tpp_engine_get_params(eng_palm, &params, sizeof(params)));
    params.telemetry.palm_verify_deadline_s = 1e10;
    params.telemetry.tap_verify_ceiling_s = 1e10;
    TPP_REQUIRE(tpp_engine_set_params(eng_palm, &params, sizeof(params)));
    tpp_engine_set_telemetry_latency(eng_palm, 30000000ULL, 12000000ULL);

    uint64_t td_palm = 1000000000ULL;
    tpp_contact_t c_palm = tpp_make_contact(50, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_push_contacts(eng_palm, td_palm, td_palm, &c_palm, 1);
    tpp_engine_telemetry_demand(eng_palm, &demand);
    TPP_REQUIRE(demand.count == 1);
    TPP_CHECK_EQ_U64(demand.targets[0].reason, TPP_TELEMETRY_REASON_PALM_VERIFY);
    TPP_CHECK_EQ_U64(demand.targets[0].deadline_ns, td_palm + 10000000000000000000ULL);

    params.telemetry.palm_verify_deadline_s = 1e300;
    params.telemetry.tap_verify_ceiling_s = 1e300;
    TPP_REQUIRE(tpp_engine_set_params(eng_palm, &params, sizeof(params)));
    tpp_engine_telemetry_demand(eng_palm, &demand);
    TPP_REQUIRE(demand.count == 1);
    TPP_CHECK_EQ_U64(demand.targets[0].deadline_ns, UINT64_MAX);
    tpp_engine_destroy(eng_palm);

    tpp_config_t cfg_tap_big;
    tpp_config_default(&cfg_tap_big);
    cfg_tap_big.tap_drag_timeout_s = 1e10;
    tpp_engine_t *eng_tap = create_default_engine(true, &cfg_tap_big);
    TPP_REQUIRE(eng_tap != NULL);

    uint64_t t_tap = 2000000000ULL;
    uint64_t t_tap_lift = t_tap + 20000000ULL;
    tpp_contact_t c_tap = tpp_make_contact(60, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_push_contacts(eng_tap, t_tap, t_tap, &c_tap, 1);
    tpp_push_contacts(eng_tap, t_tap_lift, t_tap_lift, NULL, 0);
    tick_vsync_at(eng_tap, t_tap_lift + 16000000ULL);

    tpp_engine_telemetry_demand(eng_tap, &demand);
    TPP_REQUIRE(demand.count == 1);
    TPP_CHECK_EQ_U64(demand.targets[0].reason, TPP_TELEMETRY_REASON_TAP_VERIFY);
    TPP_CHECK_EQ_U64(demand.targets[0].deadline_ns, t_tap_lift + 10000000000000000000ULL);

    cfg_tap_big.tap_drag_timeout_s = 1e300;
    TPP_REQUIRE(tpp_engine_set_config(eng_tap, &cfg_tap_big, NULL));
    tpp_engine_telemetry_demand(eng_tap, &demand);
    TPP_REQUIRE(demand.count == 1);
    TPP_CHECK_EQ_U64(demand.targets[0].deadline_ns, UINT64_MAX);
    tpp_engine_destroy(eng_tap);
}

static void test_scroll_friction_hot_reload(void) {
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    uint64_t t = 1000000000ULL;
    const uint64_t dt = 7000000ULL;
    double y = 15.0;
    for (int i = 0; i < 20; i++) {
        tpp_contact_state_t st = (i == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 45.0, y, 0.6),
            tpp_make_contact(2, st, 63.0, y, 0.6),
        };
        tpp_push_contacts(eng, t, t, cs, 2);
        tick_vsync_at(eng, t + dt);
        y += 0.20;
        t += dt;
    }

    /* Changing an unrelated field mid-scroll keeps active scroll continuous without emitting stop. */
    cfg.pointer_scale = 1.25;
    tpp_event_batch_t cfg_batch;
    TPP_REQUIRE(tpp_engine_set_config(eng, &cfg, &cfg_batch));
    TPP_CHECK_EQ_U64(cfg_batch.count, 0);

    /* Toggling scroll_friction_smooth_tau_s to 0.0 mid-scroll resets cleanly without a backward jump. */
    cfg.scroll_friction_smooth_tau_s = 0.0;
    TPP_REQUIRE(tpp_engine_set_config(eng, &cfg, &cfg_batch));
    TPP_CHECK_EQ_U64(cfg_batch.count, 0);

    tpp_contact_t cs[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 45.0, y, 0.6),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 63.0, y, 0.6),
    };
    tpp_push_contacts(eng, t, t, cs, 2);
    tpp_event_batch_t next = tick_vsync_at(eng, t + dt);
    for (uint32_t i = 0; i < next.count; i++) {
        if (next.events[i].type == TPP_EVENT_SCROLL) {
            TPP_CHECK(next.events[i].data.scroll.dy >= -1e-9);
        }
    }

    tpp_engine_destroy(eng);
}

static void test_log_ring_filter_overflow_reset_and_formatter(void) {
    /* Static name lookups never return NULL. */
    TPP_CHECK(strcmp(tpp_log_level_name(TPP_LOG_OFF), "OFF") == 0);
    TPP_CHECK(strcmp(tpp_log_level_name(TPP_LOG_WARN), "WARN") == 0);
    TPP_CHECK(strcmp(tpp_log_level_name(99U), "UNKNOWN") == 0);
    TPP_CHECK(strcmp(tpp_log_subsystem_name(TPP_LOG_SUBSYS_ENGINE), "engine") == 0);
    TPP_CHECK(strcmp(tpp_log_subsystem_name(TPP_LOG_SUBSYS_ASSIST), "assist") == 0);
    TPP_CHECK(strcmp(tpp_log_subsystem_name(0U), "unknown") == 0);
    TPP_CHECK(strcmp(tpp_log_kind_name(TPP_LOG_CONFIG_REJECTED), "config_rejected") == 0);
    TPP_CHECK(strcmp(tpp_log_kind_name(TPP_LOG_ASSIST_REPROBE), "assist_reprobe") == 0);
    TPP_CHECK(strcmp(tpp_log_kind_name(0U), "unknown") == 0);

    /* Null engine handling. */
    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];
    uint32_t dropped = 123U;
    tpp_engine_set_log_filter(NULL, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ALL);
    TPP_CHECK_EQ_U64(tpp_engine_drain_logs(NULL, recs, 8U, &dropped), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);

    tpp_config_t cfg;
    tpp_config_default(&cfg);
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    /* Default TPP_LOG_OFF emits nothing. */
    tpp_config_t bad_cfg = cfg;
    bad_cfg.pointer_scale = -1.0;
    TPP_CHECK(!tpp_engine_set_config(eng, &bad_cfg, NULL));
    tpp_engine_set_telemetry_latency(eng, 30000000ULL, 12000000ULL);
    TPP_CHECK_EQ_U64(tpp_engine_drain_logs(eng, recs, 8U, &dropped), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);

    /* Invalid level (> TRACE) disables logging cleanly. */
    tpp_engine_set_log_filter(eng, 99U, TPP_LOG_SUBSYS_ALL);
    TPP_CHECK(!tpp_engine_set_config(eng, &bad_cfg, NULL));
    TPP_CHECK_EQ_U64(tpp_engine_drain_logs(eng, recs, 8U, &dropped), 0U);

    /* Subsystem bitmask filtering: CONTACTS-only skips ENGINE records. */
    tpp_engine_set_log_filter(eng, TPP_LOG_TRACE, TPP_LOG_SUBSYS_CONTACTS);
    TPP_CHECK(!tpp_engine_set_config(eng, &bad_cfg, NULL));
    TPP_CHECK_EQ_U64(tpp_engine_drain_logs(eng, recs, 8U, &dropped), 0U);

    /* Enable DEBUG on ENGINE and verify CONFIG_REJECTED, TELEMETRY_WINDOW_CHANGED, and RESET. */
    tpp_engine_set_log_filter(eng, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ENGINE);
    TPP_CHECK(!tpp_engine_set_config(eng, &bad_cfg, NULL));
    /* Fail-open tail (> 80 ms ceiling) triggers TELEMETRY_WINDOW_CHANGED with failed_open = true. */
    tpp_engine_set_telemetry_latency(eng, 95000000ULL, 12000000ULL);
    /* Reset preserves unread logs and appends ENGINE_RESET. */
    tpp_engine_reset(eng, NULL);

    /* Zero-capacity or NULL out buffer leaves ring untouched and reports 0 dropped. */
    dropped = 99U;
    TPP_CHECK_EQ_U64(tpp_engine_drain_logs(eng, NULL, 8U, &dropped), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    dropped = 99U;
    TPP_CHECK_EQ_U64(tpp_engine_drain_logs(eng, recs, 0U, &dropped), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);

    uint32_t n = tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, &dropped);
    TPP_REQUIRE(n == 3U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK_EQ_U64(recs[0].t_ns, 0ULL);
    TPP_CHECK_EQ_U64(recs[0].level, TPP_LOG_WARN);
    TPP_CHECK_EQ_U64(recs[0].subsystem, TPP_LOG_SUBSYS_ENGINE);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_CONFIG_REJECTED);
    TPP_CHECK_EQ_I64(recs[0].contact_id, TPP_LOG_CONTACT_ID_NONE);

    TPP_CHECK_EQ_U64(recs[1].t_ns, 0ULL);
    TPP_CHECK_EQ_U64(recs[1].kind, TPP_LOG_TELEMETRY_WINDOW_CHANGED);
    TPP_CHECK_EQ_U64(recs[1].data.telemetry_window.observed_tail_ns, 95000000ULL);
    TPP_CHECK_EQ_U64(recs[1].data.telemetry_window.verify_window_ns, 0ULL);
    TPP_CHECK(recs[1].data.telemetry_window.failed_open);

    TPP_CHECK_EQ_U64(recs[2].t_ns, 0ULL);
    TPP_CHECK_EQ_U64(recs[2].kind, TPP_LOG_ENGINE_RESET);

    /* Verify header-only C formatter produces non-empty output and handles invalid args. */
    char fmt_buf[256];
    TPP_CHECK_EQ_I64(tpp_log_record_format(NULL, fmt_buf, sizeof(fmt_buf)), -1);
    TPP_CHECK_EQ_I64(tpp_log_record_format(&recs[0], NULL, sizeof(fmt_buf)), -1);
    TPP_CHECK_EQ_I64(tpp_log_record_format(&recs[0], fmt_buf, 0U), -1);
    for (uint32_t i = 0U; i < n; i++) {
        int len = tpp_log_record_format(&recs[i], fmt_buf, sizeof(fmt_buf));
        TPP_CHECK(len > 0);
        TPP_CHECK(strstr(fmt_buf, tpp_log_kind_name(recs[i].kind)) != NULL);
    }

    /* Formatter parity checks: THUMB_SUPPRESSED (no async=), SCROLL_MOMENTUM_CANCEL names,
     * and large finite dt_since_key_s without fixed-buffer truncation.
     */
    {
        tpp_log_record_t thumb;
        memset(&thumb, 0, sizeof(thumb));
        thumb.level = TPP_LOG_DEBUG;
        thumb.subsystem = TPP_LOG_SUBSYS_CONTACTS;
        thumb.kind = TPP_LOG_THUMB_SUPPRESSED;
        thumb.contact_id = 4;
        thumb.data.palm.x_mm = 60.0;
        thumb.data.palm.y_mm = 5.0;
        thumb.data.palm.major_mm = 14.0;
        thumb.data.palm.pressure = 0.42;
        thumb.data.palm.flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
        thumb.data.palm.reason = TPP_LOG_PALM_REASON_THUMB_RESTING;
        int len = tpp_log_record_format(&thumb, fmt_buf, sizeof(fmt_buf));
        TPP_CHECK(len > 0);
        TPP_CHECK(strstr(fmt_buf, "thumb_suppressed") != NULL);
        TPP_CHECK(strstr(fmt_buf, "async=") == NULL);
        TPP_CHECK(strstr(fmt_buf, "major=14.00 pressure=0.420") != NULL);

        /* Body formatter matches Rust LogRecord::Display (`cid=<id> <kind> ... true/false`). */
        int body_len = tpp_log_record_format_body(&thumb, fmt_buf, sizeof(fmt_buf));
        TPP_CHECK(body_len > 0);
        TPP_CHECK(strncmp(fmt_buf, "cid=4 thumb_suppressed ", 23U) == 0);
        TPP_CHECK(strstr(fmt_buf, "[DEBUG]") == NULL);

        tpp_log_record_t palm_async = thumb;
        palm_async.kind = TPP_LOG_PALM_LOCKED;
        palm_async.data.palm.from_async_telemetry = true;
        body_len = tpp_log_record_format_body(&palm_async, fmt_buf, sizeof(fmt_buf));
        TPP_CHECK(body_len > 0);
        TPP_CHECK(strstr(fmt_buf, "async=true") != NULL);
        len = tpp_log_record_format(&palm_async, fmt_buf, sizeof(fmt_buf));
        TPP_CHECK(len > 0);
        TPP_CHECK(strstr(fmt_buf, "[DEBUG][contacts] palm_locked cid=4") != NULL);
        TPP_CHECK(strstr(fmt_buf, "async=1") != NULL);

        const uint32_t stop_reasons[4] = {
            TPP_SCROLL_STOP_NATURAL,
            TPP_SCROLL_STOP_TOUCH_CAUGHT,
            TPP_SCROLL_STOP_CANCELLED,
            99U,
        };
        const char *stop_names[4] = {
            "reason=natural",
            "reason=touch_caught",
            "reason=cancelled",
            "reason=unknown",
        };
        for (int r = 0; r < 4; r++) {
            tpp_log_record_t mom;
            memset(&mom, 0, sizeof(mom));
            mom.level = TPP_LOG_DEBUG;
            mom.subsystem = TPP_LOG_SUBSYS_SCROLL;
            mom.kind = TPP_LOG_SCROLL_MOMENTUM_CANCEL;
            mom.contact_id = TPP_LOG_CONTACT_ID_NONE;
            mom.data.momentum.reason = stop_reasons[r];
            mom.data.momentum.speed_pt_s = 123.4;
            len = tpp_log_record_format(&mom, fmt_buf, sizeof(fmt_buf));
            TPP_CHECK(len > 0);
            TPP_CHECK(strstr(fmt_buf, stop_names[r]) != NULL);
        }

        tpp_log_record_t big_dt;
        memset(&big_dt, 0, sizeof(big_dt));
        big_dt.level = TPP_LOG_DEBUG;
        big_dt.subsystem = TPP_LOG_SUBSYS_TAP;
        big_dt.kind = TPP_LOG_TAP_COMMITTED;
        big_dt.contact_id = 7;
        big_dt.data.tap_commit.commit_path = TPP_LOG_TAP_COMMIT_IMMEDIATE;
        big_dt.data.tap_commit.button_code = TPP_BTN_LEFT;
        big_dt.data.tap_commit.fingers = 1U;
        big_dt.data.tap_commit.has_last_key = true;
        big_dt.data.tap_commit.dt_since_key_s = 1e35f;
        big_dt.data.tap_commit.flags = TPP_CONTACT_HAS_ELLIPSE;
        char full_buf[512];
        int full_len = tpp_log_record_format(&big_dt, full_buf, sizeof(full_buf));
        TPP_CHECK(full_len > 0 && (size_t)full_len < sizeof(full_buf));
        TPP_CHECK(strstr(full_buf, "flags=0x2") != NULL);
        char tiny_buf[16];
        memset(tiny_buf, 'X', sizeof(tiny_buf));
        int tiny_len = tpp_log_record_format(&big_dt, tiny_buf, sizeof(tiny_buf));
        TPP_CHECK_EQ_I64(tiny_len, full_len);
        TPP_CHECK_EQ_I64(tiny_buf[sizeof(tiny_buf) - 1U], '\0');
        TPP_CHECK_EQ_I64(memcmp(tiny_buf, full_buf, sizeof(tiny_buf) - 1U), 0);
    }

    /* Ring overflow overwrites oldest entries and reports exact dropped count on drain. */
    for (uint32_t i = 0U; i < TPP_LOG_RING_CAPACITY + 5U; i++) {
        TPP_CHECK(!tpp_engine_set_config(eng, &bad_cfg, NULL));
    }
    n = tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, &dropped);
    TPP_CHECK_EQ_U64(n, TPP_LOG_RING_CAPACITY);
    TPP_CHECK_EQ_U64(dropped, 5U);
    /* Subsequent drain resets dropped count. */
    n = tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, &dropped);
    TPP_CHECK_EQ_U64(n, 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);

    /* First overflow in a saturated batch logs TPP_LOG_EVENT_BATCH_OVERFLOW once. */
    tpp_engine_set_log_filter(eng, TPP_LOG_WARN, TPP_LOG_SUBSYS_ENGINE);
    uint64_t t = 5000000000ULL;
    tpp_contact_t cs3[3] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 30.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 48.0, 40.0, 0.6),
        tpp_make_contact(3, TPP_CONTACT_TOUCHING, 66.0, 40.0, 0.6),
    };
    tpp_contact_t cs4[4] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 30.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 48.0, 40.0, 0.6),
        tpp_make_contact(3, TPP_CONTACT_TOUCHING, 66.0, 40.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_TOUCHING, 84.0, 40.0, 0.6),
    };
    for (int k = 0; k < 10; k++) {
        uint64_t ts = t + (uint64_t)k * 1000000ULL;
        if ((k % 2) == 0) {
            tpp_push_contacts(eng, ts, ts, cs3, 3);
        } else {
            tpp_push_contacts(eng, ts, ts, cs4, 4);
        }
    }
    tpp_event_batch_t ov;
    tpp_tick_vsync(eng, t + 30000000ULL, t + 30000000ULL, &ov);
    TPP_CHECK(ov.overflow);
    n = drain_engine_logs_no_drop(eng, recs);
    TPP_REQUIRE(n == 1U);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_EVENT_BATCH_OVERFLOW);
    TPP_CHECK(recs[0].data.overflow.dropped_event_type == TPP_EVENT_GESTURE_SWIPE_BEGIN ||
              recs[0].data.overflow.dropped_event_type == TPP_EVENT_GESTURE_SWIPE_END);

    tpp_engine_destroy(eng);
}

static void test_core_fsm_structured_log_events(void) {
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.tap_drag = false;
    cfg.multifinger_drag = TPP_MULTIFINGER_DRAG_3_FINGERS;
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    tpp_engine_set_log_filter(eng, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ALL);

    /* 1. DWT suppression logs TPP_LOG_DWT_SUPPRESSED with dt_since_key_s. */
    uint64_t t = 1000000000ULL;
    tpp_notify_typing_activity(eng, t);
    tpp_contact_t dwt_c = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.6);
    tpp_push_contacts(eng, t + 50000000ULL, t + 50000000ULL, &dwt_c, 1);
    tick_vsync_at(eng, t + 70000000ULL);
    tpp_push_contacts(eng, t + 80000000ULL, t + 80000000ULL, NULL, 0);
    tick_vsync_at(eng, t + 100000000ULL);

    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];
    uint32_t n = drain_engine_logs_no_drop(eng, recs);
    int dwt_logs = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_DWT_SUPPRESSED) {
            dwt_logs++;
            TPP_CHECK_EQ_I64(recs[i].contact_id, 1);
            TPP_CHECK_NEAR(recs[i].data.dwt.dt_since_key_s, 0.050, 0.010);
        }
    }
    TPP_CHECK_EQ_I64(dwt_logs, 1);

    /* 2. Pre-VSync async palm rejection logs PALM_LOCKED once (real physical reason, no dup FW_PALM). */
    t = 2000000000ULL;
    tpp_contact_t graze = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.0);
    tpp_push_contacts(eng, t, t, &graze, 1);
    tpp_contact_telemetry_t tel;
    memset(&tel, 0, sizeof(tel));
    tel.contact_id = 2;
    tel.flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    tel.sample_time_ns = t + 3000000ULL;
    tel.major_mm = 25.0;
    tel.minor_mm = 16.0;
    tel.pressure = 0.15;
    tpp_push_contact_telemetry(eng, &tel, 1, NULL);
    /* First VSync tick enriches contact with FW_PALM; must NOT emit a second PALM_LOCKED. */
    tick_vsync_at(eng, t + 16000000ULL);
    tpp_push_contacts(eng, t + 25000000ULL, t + 25000000ULL, NULL, 0);
    tick_vsync_at(eng, t + 40000000ULL);

    n = drain_engine_logs_no_drop(eng, recs);
    int palm_logs = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_PALM_LOCKED && recs[i].contact_id == 2) {
            palm_logs++;
            TPP_CHECK_EQ_U64(recs[i].t_ns, t + 3000000ULL);
            TPP_CHECK_EQ_U64(recs[i].data.palm.reason, TPP_LOG_PALM_REASON_ELLIPSE);
            TPP_CHECK(recs[i].data.palm.from_async_telemetry);
        }
    }
    TPP_CHECK_EQ_I64(palm_logs, 1);

    /* 3. Two-finger flick launches momentum, then modifier cancels it. */
    t = 3000000000ULL;
    const uint64_t dt = 7000000ULL;
    for (int k = 0; k < 14; k++) {
        uint64_t ts = t + (uint64_t)k * dt;
        double y = 12.0 + 180.0 * ((double)(ts - t) / 1e9);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(30, st, 50.0, y, 0.6),
            tpp_make_contact(31, st, 68.0, y, 0.6),
        };
        tpp_push_contacts(eng, ts, ts, cs, 2);
        tick_vsync_at(eng, ts + 12000000ULL);
    }
    uint64_t t_lift = t + 14ULL * dt;
    tpp_push_contacts(eng, t_lift, t_lift, NULL, 0);
    tick_vsync_at(eng, t_lift + 15000000ULL);
    tpp_set_physics_flags(eng, TPP_PHYSICS_FLAG_MOMENTUM_BRAKE, NULL);

    n = drain_engine_logs_no_drop(eng, recs);
    int pinch_classified = 0;
    int mom_launch = 0;
    int mom_cancel = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_PINCH_CLASSIFIED && !recs[i].data.pinch.is_pinch) {
            pinch_classified++;
        } else if (recs[i].kind == TPP_LOG_SCROLL_MOMENTUM_LAUNCH) {
            mom_launch++;
            TPP_CHECK(recs[i].data.momentum.speed_pt_s > 0.0);
        } else if (recs[i].kind == TPP_LOG_SCROLL_MOMENTUM_CANCEL) {
            mom_cancel++;
            TPP_CHECK_EQ_U64(recs[i].t_ns, 0ULL);
            TPP_CHECK_EQ_U64(recs[i].data.momentum.reason, TPP_SCROLL_STOP_CANCELLED);
        }
    }
    TPP_CHECK(pinch_classified >= 1);
    TPP_CHECK_EQ_I64(mom_launch, 1);
    TPP_CHECK_EQ_I64(mom_cancel, 1);

    /* 4. Three-finger drag logs ARMED -> ACTIVE transitions. */
    tpp_set_physics_flags(eng, TPP_PHYSICS_FLAG_NONE, NULL);
    t = 4000000000ULL;
    for (int k = 0; k < 8; k++) {
        uint64_t ts = t + (uint64_t)k * 8000000ULL;
        double x = 35.0 + (double)k * 1.0;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[3] = {
            tpp_make_contact(40, st, x, 40.0, 0.6),
            tpp_make_contact(41, st, x + 16.0, 40.0, 0.6),
            tpp_make_contact(42, st, x + 32.0, 40.0, 0.6),
        };
        tpp_push_contacts(eng, ts, ts, cs, 3);
        tick_vsync_at(eng, ts + 12000000ULL);
    }
    n = drain_engine_logs_no_drop(eng, recs);
    int mf_armed = 0;
    int mf_active = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_MULTIFINGER_DRAG_STATE) {
            if (recs[i].data.state_change.to_state == TPP_LOG_MF_DRAG_ARMED) mf_armed++;
            if (recs[i].data.state_change.to_state == TPP_LOG_MF_DRAG_ACTIVE) mf_active++;
        }
    }
    TPP_CHECK_EQ_I64(mf_armed, 1);
    TPP_CHECK_EQ_I64(mf_active, 1);

    /* 5. Clean pre-VSync telemetry logs TELEMETRY_CLEARED with accurate age_ns from latest->t_ns. */
    tpp_engine_reset(eng, NULL);
    (void)tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, NULL);
    t = 5000000000ULL;
    tpp_contact_t pre_c = tpp_make_contact(50, TPP_CONTACT_MAKE_TOUCH, 55.0, 38.0, 0.0);
    tpp_push_contacts(eng, t, t, &pre_c, 1);
    tpp_contact_telemetry_t pre_tel;
    memset(&pre_tel, 0, sizeof(pre_tel));
    pre_tel.contact_id = 50;
    pre_tel.flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    pre_tel.sample_time_ns = t + 12000000ULL;
    pre_tel.major_mm = 8.2;
    pre_tel.minor_mm = 5.4;
    pre_tel.pressure = 0.65;
    tpp_push_contact_telemetry(eng, &pre_tel, 1, NULL);
    n = drain_engine_logs_no_drop(eng, recs);
    TPP_REQUIRE(n == 1U);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TELEMETRY_CLEARED);
    TPP_CHECK_EQ_I64(recs[0].contact_id, 50);
    TPP_CHECK_EQ_U64(recs[0].data.telemetry_cleared.age_ns, 12000000ULL);
    TPP_CHECK_NEAR(recs[0].data.telemetry_cleared.major_mm, 8.2, 1e-4);
    TPP_CHECK_NEAR(recs[0].data.telemetry_cleared.minor_mm, 5.4, 1e-4);
    TPP_CHECK_NEAR(recs[0].data.telemetry_cleared.pressure, 0.65, 1e-4);
    TPP_CHECK_NEAR(recs[0].data.telemetry_cleared.x_mm, 55.0, 1e-4);
    TPP_CHECK_NEAR(recs[0].data.telemetry_cleared.y_mm, 38.0, 1e-4);
    TPP_CHECK(!recs[0].data.telemetry_cleared.has_tap_anchor);

    /* 6. In-window clearance logs TELEMETRY_CLEARED (anchor=1) + TAP_COMMITTED (early_release),
     *    and late arrival after timeout logs TAP_COMMITTED (verify_timeout) then TELEMETRY_CLEARED (anchor=0).
     */
    tpp_engine_reset(eng, NULL);
    tpp_engine_set_telemetry_latency(eng, 40000000ULL, 10000000ULL);
    tpp_notify_typing_activity(eng, 6000000000ULL);
    (void)tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, NULL);

    t = 6500000000ULL;
    tpp_contact_t tap_ok = tpp_make_contact(51, TPP_CONTACT_MAKE_TOUCH, 60.0, 42.0, 0.0);
    tpp_push_contacts(eng, t, t, &tap_ok, 1);
    tick_vsync_at(eng, t + 10000000ULL);
    tpp_push_contacts(eng, t + 20000000ULL, t + 20000000ULL, NULL, 0);
    tick_vsync_at(eng, t + 30000000ULL);
    tpp_contact_telemetry_t ok_tel;
    memset(&ok_tel, 0, sizeof(ok_tel));
    ok_tel.contact_id = 51;
    ok_tel.flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    ok_tel.sample_time_ns = t + 35000000ULL;
    ok_tel.major_mm = 7.4;
    ok_tel.minor_mm = 4.9;
    ok_tel.pressure = 0.55;
    tpp_push_contact_telemetry(eng, &ok_tel, 1, NULL);

    n = drain_engine_logs_no_drop(eng, recs);
    int cleared_anchored = 0;
    int committed_early = 0;
    int cleared_early_idx = -1;
    int committed_early_idx = -1;
    char fmt_buf[256];
    for (uint32_t i = 0U; i < n; i++) {
        int flen = tpp_log_record_format(&recs[i], fmt_buf, sizeof(fmt_buf));
        TPP_CHECK(flen > 0);
        if (recs[i].kind == TPP_LOG_TELEMETRY_CLEARED && recs[i].contact_id == 51) {
            cleared_anchored++;
            cleared_early_idx = (int)i;
            TPP_CHECK(recs[i].data.telemetry_cleared.has_tap_anchor);
            TPP_CHECK_NEAR(recs[i].data.telemetry_cleared.x_mm, 60.0, 1e-4);
            TPP_CHECK_NEAR(recs[i].data.telemetry_cleared.y_mm, 42.0, 1e-4);
            TPP_CHECK(strstr(fmt_buf, "telemetry_cleared") != NULL);
            TPP_CHECK(strstr(fmt_buf, "anchor=1") != NULL);
        } else if (recs[i].kind == TPP_LOG_TAP_COMMITTED && recs[i].contact_id == 51) {
            committed_early++;
            committed_early_idx = (int)i;
            TPP_CHECK_EQ_U64(recs[i].data.tap_commit.commit_path, TPP_LOG_TAP_COMMIT_EARLY_RELEASE);
            TPP_CHECK(recs[i].data.tap_commit.verified);
            TPP_CHECK(recs[i].data.tap_commit.has_last_key);
            TPP_CHECK_NEAR(recs[i].data.tap_commit.dt_since_key_s, 0.510, 0.020);
            TPP_CHECK(strstr(fmt_buf, "tap_committed") != NULL);
            TPP_CHECK(strstr(fmt_buf, "path=early_release") != NULL);
        }
    }
    TPP_CHECK_EQ_I64(cleared_anchored, 1);
    TPP_CHECK_EQ_I64(committed_early, 1);
    TPP_CHECK(cleared_early_idx >= 0 && committed_early_idx > cleared_early_idx);

    /* Late arrival after verify timeout: TAP_COMMITTED (verify_timeout, verified=0) then TELEMETRY_CLEARED (anchor=0). */
    t = 7500000000ULL;
    tpp_contact_t tap_late = tpp_make_contact(52, TPP_CONTACT_MAKE_TOUCH, 64.0, 44.0, 0.0);
    tpp_push_contacts(eng, t, t, &tap_late, 1);
    tick_vsync_at(eng, t + 10000000ULL);
    tpp_push_contacts(eng, t + 20000000ULL, t + 20000000ULL, NULL, 0);
    tick_vsync_at(eng, t + 30000000ULL);
    tick_vsync_at(eng, t + 80000000ULL);
    tpp_contact_telemetry_t late_tel = ok_tel;
    late_tel.contact_id = 52;
    late_tel.sample_time_ns = t + 90000000ULL;
    tpp_push_contact_telemetry(eng, &late_tel, 1, NULL);

    n = drain_engine_logs_no_drop(eng, recs);
    int committed_timeout = 0;
    int cleared_late = 0;
    int committed_timeout_idx = -1;
    int cleared_late_idx = -1;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_TAP_COMMITTED && recs[i].contact_id == 52) {
            committed_timeout++;
            committed_timeout_idx = (int)i;
            TPP_CHECK_EQ_U64(recs[i].data.tap_commit.commit_path, TPP_LOG_TAP_COMMIT_VERIFY_TIMEOUT);
            TPP_CHECK(!recs[i].data.tap_commit.verified);
        } else if (recs[i].kind == TPP_LOG_TELEMETRY_CLEARED && recs[i].contact_id == 52) {
            cleared_late++;
            cleared_late_idx = (int)i;
            TPP_CHECK(!recs[i].data.telemetry_cleared.has_tap_anchor);
            TPP_CHECK_NEAR(recs[i].data.telemetry_cleared.x_mm, 64.0, 1e-4);
            TPP_CHECK_NEAR(recs[i].data.telemetry_cleared.y_mm, 44.0, 1e-4);
            TPP_CHECK(recs[i].data.telemetry_cleared.age_ns >= 70000000ULL);
        }
    }
    TPP_CHECK_EQ_I64(committed_timeout, 1);
    TPP_CHECK_EQ_I64(cleared_late, 1);
    TPP_CHECK(committed_timeout_idx >= 0 && cleared_late_idx > committed_timeout_idx);

    /* Verify C formatter for CONTACT_PROMOTED, TAP_COMMITTED without key, and ASSIST_READ_OK/ERR targets. */
    tpp_log_record_t synth;
    memset(&synth, 0, sizeof(synth));
    synth.level = TPP_LOG_DEBUG;
    synth.subsystem = TPP_LOG_SUBSYS_CONTACTS;
    synth.kind = TPP_LOG_CONTACT_PROMOTED;
    synth.contact_id = 60;
    synth.data.contact_promoted.reason = TPP_LOG_PROMOTE_EDGE_PAIRED;
    synth.data.contact_promoted.x_mm = 6.0;
    synth.data.contact_promoted.y_mm = 40.0;
    TPP_CHECK(tpp_log_record_format(&synth, fmt_buf, sizeof(fmt_buf)) > 0);
    TPP_CHECK(strstr(fmt_buf, "contact_promoted") != NULL);
    TPP_CHECK(strstr(fmt_buf, "reason=edge_paired") != NULL);

    memset(&synth, 0, sizeof(synth));
    synth.level = TPP_LOG_DEBUG;
    synth.subsystem = TPP_LOG_SUBSYS_TAP;
    synth.kind = TPP_LOG_TAP_COMMITTED;
    synth.contact_id = 61;
    synth.data.tap_commit.commit_path = TPP_LOG_TAP_COMMIT_IMMEDIATE;
    synth.data.tap_commit.has_last_key = false;
    TPP_CHECK(tpp_log_record_format(&synth, fmt_buf, sizeof(fmt_buf)) > 0);
    TPP_CHECK(strstr(fmt_buf, "dt_since_key=none") != NULL);

    memset(&synth, 0, sizeof(synth));
    synth.level = TPP_LOG_DEBUG;
    synth.subsystem = TPP_LOG_SUBSYS_ASSIST;
    synth.kind = TPP_LOG_ASSIST_READ_OK;
    synth.contact_id = TPP_LOG_CONTACT_ID_NONE;
    synth.data.assist_read.n_targets = 2U;
    synth.data.assist_read.n_blobs = 1U;
    synth.data.assist_read.n_matched = 1U;
    TPP_CHECK(tpp_log_record_format(&synth, fmt_buf, sizeof(fmt_buf)) > 0);
    TPP_CHECK(strstr(fmt_buf, "targets=2") != NULL);

    memset(&synth, 0, sizeof(synth));
    synth.level = TPP_LOG_WARN;
    synth.subsystem = TPP_LOG_SUBSYS_ASSIST;
    synth.kind = TPP_LOG_ASSIST_READ_ERR;
    synth.contact_id = TPP_LOG_CONTACT_ID_NONE;
    synth.data.assist_read.reason = TPP_LOG_ASSIST_ERR_IOCTL_FAIL;
    synth.data.assist_read.os_errno = 5;
    synth.data.assist_read.duration_ns = 123456ULL;
    synth.data.assist_read.n_targets = 2U;
    synth.data.assist_read.consecutive_errors = 3U;
    TPP_CHECK(tpp_log_record_format(&synth, fmt_buf, sizeof(fmt_buf)) > 0);
    TPP_CHECK(strstr(fmt_buf, "assist_read_err") != NULL);
    TPP_CHECK(strstr(fmt_buf, "reason=ioctl_fail") != NULL);
    TPP_CHECK(strstr(fmt_buf, "errno=5") != NULL);
    TPP_CHECK(strstr(fmt_buf, "dur_ns=123456") != NULL);
    TPP_CHECK(strstr(fmt_buf, "targets=2") != NULL);
    TPP_CHECK(strstr(fmt_buf, "errors=3") != NULL);

    tpp_engine_destroy(eng);
}

static void test_lifted_async_palms_never_saturate_dedup_or_suppress_reused_id(void) {
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.tap_drag = false;
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);
    tpp_engine_set_telemetry_latency(eng, 40000000ULL, 10000000ULL);
    tpp_engine_set_log_filter(eng, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS);

    /* 1. Trigger 15 lifted-contact async palms (> TPP_MAX_CONTACTS == 10). */
    uint64_t t = 1000000000ULL;
    tpp_event_batch_t batch;
    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];
    for (int32_t cid = 1; cid <= 15; cid++) {
        tpp_contact_t c = tpp_make_contact(cid, TPP_CONTACT_MAKE_TOUCH, 50.0, 35.0, 0.5);
        c.flags = 0U;
        tpp_push_contacts(eng, t, t, &c, 1);
        tpp_push_contacts(eng, t + 10000000ULL, t + 10000000ULL, NULL, 0);
        tick_vsync_at(eng, t + 25000000ULL);

        tpp_contact_telemetry_t tel;
        memset(&tel, 0, sizeof(tel));
        tel.contact_id = cid;
        tel.sample_time_ns = t + 30000000ULL;
        tel.flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
        tel.major_mm = 26.0;
        tel.minor_mm = 18.0;
        tel.pressure = 0.4;
        tpp_push_contact_telemetry(eng, &tel, 1, &batch);
        (void)tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, NULL);
        t += 100000000ULL;
    }

    /* 2. A 16th contact rejected pre-VSync must still emit exactly 1 PALM_LOCKED (no duplicate). */
    tpp_contact_t live = tpp_make_contact(16, TPP_CONTACT_MAKE_TOUCH, 52.0, 35.0, 0.5);
    live.flags = 0U;
    tpp_push_contacts(eng, t, t, &live, 1);

    tpp_contact_telemetry_t tel16;
    memset(&tel16, 0, sizeof(tel16));
    tel16.contact_id = 16;
    tel16.sample_time_ns = t + 3000000ULL;
    tel16.flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    tel16.major_mm = 28.0;
    tel16.minor_mm = 19.0;
    tel16.pressure = 0.5;
    tpp_push_contact_telemetry(eng, &tel16, 1, &batch);
    tick_vsync_at(eng, t + 16000000ULL);

    uint32_t n = drain_engine_logs_no_drop(eng, recs);
    int palm_logs = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_PALM_LOCKED && recs[i].contact_id == 16) {
            palm_logs++;
            TPP_CHECK(recs[i].data.palm.from_async_telemetry);
        }
    }
    TPP_CHECK_EQ_I64(palm_logs, 1);

    /* Lift cid=16, then reuse cid=1 with native FW_PALM -> must still emit PALM_LOCKED. */
    t += 50000000ULL;
    tpp_push_contacts(eng, t, t, NULL, 0);
    tick_vsync_at(eng, t + 16000000ULL);
    (void)tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, NULL);

    t += 50000000ULL;
    tpp_contact_t reused = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 35.0, 0.5);
    reused.flags = TPP_CONTACT_FW_PALM;
    tpp_push_contacts(eng, t, t, &reused, 1);
    tick_vsync_at(eng, t + 16000000ULL);

    n = drain_engine_logs_no_drop(eng, recs);
    int reused_logs = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_PALM_LOCKED && recs[i].contact_id == 1) {
            reused_logs++;
            TPP_CHECK(!recs[i].data.palm.from_async_telemetry);
            TPP_CHECK_EQ_U64(recs[i].data.palm.reason, TPP_LOG_PALM_REASON_FW_PALM);
        }
    }
    TPP_CHECK_EQ_I64(reused_logs, 1);

    tpp_engine_destroy(eng);
}

static void test_resampler_lookback_future_key_does_not_log_zero_dt(void) {
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.tap_drag = false;
    cfg.disable_while_typing = false;
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);
    tpp_engine_set_log_filter(eng, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP);

    /* Touchdown at t0, typing event at t0 + 5 ms, lift at t0 + 12 ms, VSync drains at t0 + 25 ms.
     * The resampler evaluates touchdown at t0 < last_key_ns, so has_last_key must be false. */
    uint64_t t0 = 1000000000ULL;
    tpp_contact_t down = tpp_make_contact(50, TPP_CONTACT_MAKE_TOUCH, 50.0, 35.0, 0.5);
    tpp_push_contacts(eng, t0, t0, &down, 1);
    tpp_notify_typing_activity(eng, t0 + 5000000ULL);
    tpp_push_contacts(eng, t0 + 12000000ULL, t0 + 12000000ULL, NULL, 0);
    tpp_event_batch_t b = tick_vsync_at(eng, t0 + 25000000ULL);
    TPP_CHECK_EQ_I64(batch_count_type(&b, TPP_EVENT_BUTTON), 2);

    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];
    uint32_t n = drain_engine_logs_no_drop(eng, recs);
    int commit_logs = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_TAP_COMMITTED && recs[i].contact_id == 50) {
            commit_logs++;
            TPP_CHECK(!recs[i].data.tap_commit.has_last_key);
            TPP_CHECK_NEAR(recs[i].data.tap_commit.dt_since_key_s, 0.0, 1e-9);
        }
    }
    TPP_CHECK_EQ_I64(commit_logs, 1);

    tpp_engine_destroy(eng);
}

static void test_momentum_gating_timestamps_and_subsystem_filter(void) {
    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];

    /* 1. momentum_enabled = false flick emits NATURAL scroll_stop and zero LAUNCH/CANCEL logs. */
    {
        tpp_config_t cfg;
        tpp_config_default(&cfg);
        cfg.momentum_enabled = false;
        tpp_engine_t *eng = create_default_engine(true, &cfg);
        TPP_REQUIRE(eng != NULL);
        tpp_engine_set_log_filter(eng, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_SCROLL);

        uint64_t t = 1000000000ULL;
        const uint64_t dt = 8000000ULL;
        for (int k = 0; k < 10; k++) {
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, st, 50.0, 20.0 + (double)k * 2.5, 0.6),
                tpp_make_contact(2, st, 68.0, 20.0 + (double)k * 2.5, 0.6),
            };
            tpp_push_contacts(eng, t, t, cs, 2);
            tick_vsync_at(eng, t + 4000000ULL);
            t += dt;
        }
        tpp_push_contacts(eng, t, t, NULL, 0);
        tpp_event_batch_t b_lift = tick_vsync_at(eng, t + 16000000ULL);
        const tpp_event_scroll_stop_t *stop = batch_find_scroll_stop(&b_lift);
        TPP_REQUIRE(stop != NULL);
        TPP_CHECK_EQ_U64(stop->reason, TPP_SCROLL_STOP_NATURAL);

        uint32_t n = drain_engine_logs_no_drop(eng, recs);
        for (uint32_t i = 0U; i < n; i++) {
            TPP_CHECK(recs[i].kind != TPP_LOG_SCROLL_MOMENTUM_LAUNCH);
            TPP_CHECK(recs[i].kind != TPP_LOG_SCROLL_MOMENTUM_CANCEL);
        }
        tpp_engine_destroy(eng);
    }

    /* 2. MOMENTUM_BRAKE-held flick emits CANCELLED scroll_stop and zero LAUNCH/CANCEL logs. */
    {
        tpp_engine_t *eng = create_default_engine(true, NULL);
        TPP_REQUIRE(eng != NULL);
        tpp_engine_set_log_filter(eng, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_SCROLL);
        tpp_event_batch_t mod_b;
        tpp_set_physics_flags(eng, TPP_PHYSICS_FLAG_MOMENTUM_BRAKE, &mod_b);

        uint64_t t = 2000000000ULL;
        const uint64_t dt = 8000000ULL;
        for (int k = 0; k < 10; k++) {
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, st, 50.0, 20.0 + (double)k * 2.5, 0.6),
                tpp_make_contact(2, st, 68.0, 20.0 + (double)k * 2.5, 0.6),
            };
            tpp_push_contacts(eng, t, t, cs, 2);
            tick_vsync_at(eng, t + 4000000ULL);
            t += dt;
        }
        tpp_push_contacts(eng, t, t, NULL, 0);
        tpp_event_batch_t b_lift = tick_vsync_at(eng, t + 16000000ULL);
        const tpp_event_scroll_stop_t *stop = batch_find_scroll_stop(&b_lift);
        TPP_REQUIRE(stop != NULL);
        TPP_CHECK_EQ_U64(stop->reason, TPP_SCROLL_STOP_CANCELLED);

        uint32_t n = drain_engine_logs_no_drop(eng, recs);
        for (uint32_t i = 0U; i < n; i++) {
            TPP_CHECK(recs[i].kind != TPP_LOG_SCROLL_MOMENTUM_LAUNCH);
            TPP_CHECK(recs[i].kind != TPP_LOG_SCROLL_MOMENTUM_CANCEL);
        }

        /* Resetting while CTRL is held must restore model.momentum_enabled to cfg.momentum_enabled. */
        tpp_engine_reset(eng, NULL);
        (void)tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, NULL);
        t = 2500000000ULL;
        for (int k = 0; k < 10; k++) {
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, st, 50.0, 20.0 + (double)k * 2.5, 0.6),
                tpp_make_contact(2, st, 68.0, 20.0 + (double)k * 2.5, 0.6),
            };
            tpp_push_contacts(eng, t, t, cs, 2);
            tick_vsync_at(eng, t + 4000000ULL);
            t += dt;
        }
        tpp_push_contacts(eng, t, t, NULL, 0);
        tpp_event_batch_t b_after_reset = tick_vsync_at(eng, t + 16000000ULL);
        TPP_CHECK(b_after_reset.need_vsync_tick);
        TPP_CHECK(batch_find_scroll_stop(&b_after_reset) == NULL);
        tpp_engine_destroy(eng);
    }

    /* 3. tpp_push_button preserves t_ns on pinch cancel and multifinger-drag cancel logs. */
    {
        tpp_config_t cfg;
        tpp_config_default(&cfg);
        cfg.multifinger_drag = TPP_MULTIFINGER_DRAG_3_FINGERS;
        tpp_engine_t *eng = create_default_engine(true, &cfg);
        TPP_REQUIRE(eng != NULL);
        tpp_engine_set_log_filter(eng, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ALL);

        uint64_t t = 3000000000ULL;
        const uint64_t dt = 8000000ULL;
        for (int k = 0; k < 6; k++) {
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, st, 45.0 - (double)k * 1.5, 40.0, 0.6),
                tpp_make_contact(2, st, 65.0 + (double)k * 1.5, 40.0, 0.6),
            };
            tpp_push_contacts(eng, t, t, cs, 2);
            tick_vsync_at(eng, t + 16000000ULL);
            t += dt;
        }
        (void)tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, NULL);

        uint64_t t_btn_pinch = t + 20000000ULL;
        (void)push_btn_at(eng, t_btn_pinch, TPP_BTN_LEFT, true);
        (void)push_btn_at(eng, t_btn_pinch + 10000000ULL, TPP_BTN_LEFT, false);

        uint32_t n = drain_engine_logs_no_drop(eng, recs);
        int pinch_mode_ok = 0;
        for (uint32_t i = 0U; i < n; i++) {
            if (recs[i].kind == TPP_LOG_MODE_CHANGED &&
                recs[i].data.state_change.from_state == TPP_LOG_MODE_TWO_FINGER &&
                recs[i].data.state_change.to_state == TPP_LOG_MODE_IDLE) {
                TPP_CHECK_EQ_U64(recs[i].t_ns, t_btn_pinch);
                pinch_mode_ok++;
            }
        }
        TPP_CHECK_EQ_I64(pinch_mode_ok, 1);

        /* Lift, enter 3-finger drag, then cancel with physical button. */
        t = t_btn_pinch + 40000000ULL;
        tpp_push_contacts(eng, t, t, NULL, 0);
        tick_vsync_at(eng, t + 16000000ULL);
        t += 40000000ULL;
        for (int k = 0; k < 6; k++) {
            tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[3] = {
                tpp_make_contact(10, st, 40.0 + (double)k * 1.0, 40.0, 0.6),
                tpp_make_contact(11, st, 55.0 + (double)k * 1.0, 40.0, 0.6),
                tpp_make_contact(12, st, 70.0 + (double)k * 1.0, 40.0, 0.6),
            };
            tpp_push_contacts(eng, t, t, cs, 3);
            tick_vsync_at(eng, t + 16000000ULL);
            t += dt;
        }
        (void)tpp_engine_drain_logs(eng, recs, TPP_LOG_RING_CAPACITY, NULL);

        uint64_t t_btn_drag = t + 20000000ULL;
        (void)push_btn_at(eng, t_btn_drag, TPP_BTN_LEFT, true);
        (void)push_btn_at(eng, t_btn_drag + 10000000ULL, TPP_BTN_LEFT, false);

        n = drain_engine_logs_no_drop(eng, recs);
        int mf_cancel_ok = 0;
        int mf_mode_ok = 0;
        for (uint32_t i = 0U; i < n; i++) {
            if (recs[i].kind == TPP_LOG_MULTIFINGER_DRAG_STATE &&
                recs[i].data.state_change.from_state == TPP_LOG_MF_DRAG_ACTIVE) {
                TPP_CHECK_EQ_U64(recs[i].t_ns, t_btn_drag);
                mf_cancel_ok++;
            } else if (recs[i].kind == TPP_LOG_MODE_CHANGED &&
                       recs[i].data.state_change.from_state == TPP_LOG_MODE_MULTIFINGER_DRAG &&
                       recs[i].data.state_change.to_state == TPP_LOG_MODE_IDLE) {
                TPP_CHECK_EQ_U64(recs[i].t_ns, t_btn_drag);
                mf_mode_ok++;
            }
        }
        TPP_CHECK_EQ_I64(mf_cancel_ok, 1);
        TPP_CHECK_EQ_I64(mf_mode_ok, 1);
        tpp_engine_destroy(eng);
    }

    /* 4. Batch overflow inside tpp_tick_vsync logs the overflowing sample's non-zero t_ns. */
    {
        tpp_engine_t *eng = create_default_engine(true, NULL);
        TPP_REQUIRE(eng != NULL);
        tpp_engine_set_log_filter(eng, TPP_LOG_WARN, TPP_LOG_SUBSYS_ENGINE);

        const uint64_t t_ovf = 4000000000ULL;
        tpp_contact_t cs3[3] = {
            tpp_make_contact(1, TPP_CONTACT_TOUCHING, 30.0, 40.0, 0.6),
            tpp_make_contact(2, TPP_CONTACT_TOUCHING, 48.0, 40.0, 0.6),
            tpp_make_contact(3, TPP_CONTACT_TOUCHING, 66.0, 40.0, 0.6),
        };
        tpp_contact_t cs4[4] = {
            tpp_make_contact(1, TPP_CONTACT_TOUCHING, 30.0, 40.0, 0.6),
            tpp_make_contact(2, TPP_CONTACT_TOUCHING, 48.0, 40.0, 0.6),
            tpp_make_contact(3, TPP_CONTACT_TOUCHING, 66.0, 40.0, 0.6),
            tpp_make_contact(4, TPP_CONTACT_TOUCHING, 84.0, 40.0, 0.6),
        };
        for (int k = 0; k < 10; k++) {
            uint64_t ts = t_ovf + (uint64_t)k * 1000000ULL;
            if ((k % 2) == 0) tpp_push_contacts(eng, ts, ts, cs3, 3);
            else tpp_push_contacts(eng, ts, ts, cs4, 4);
        }
        tpp_event_batch_t b_ovf;
        tpp_tick_vsync(eng, t_ovf + 30000000ULL, t_ovf + 30000000ULL, &b_ovf);
        TPP_CHECK(b_ovf.overflow);

        uint32_t n = drain_engine_logs_no_drop(eng, recs);
        TPP_REQUIRE(n == 1U);
        TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_EVENT_BATCH_OVERFLOW);
        TPP_CHECK(recs[0].t_ns >= t_ovf && recs[0].t_ns <= t_ovf + 9000000ULL);
        tpp_engine_destroy(eng);
    }

    /* 5. TAP-only subsystem filter logs TAP events while suppressing model subsystems. */
    {
        tpp_config_t cfg;
        tpp_config_default(&cfg);
        cfg.tap_drag = false;
        tpp_engine_t *eng = create_default_engine(true, &cfg);
        TPP_REQUIRE(eng != NULL);
        tpp_engine_set_log_filter(eng, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP);

        uint64_t t = 5000000000ULL;
        tpp_contact_t palm = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.5);
        palm.flags = TPP_CONTACT_FW_PALM;
        tpp_push_contacts(eng, t, t, &palm, 1);
        tick_vsync_at(eng, t + 10000000ULL);
        tpp_push_contacts(eng, t + 20000000ULL, t + 20000000ULL, NULL, 0);
        tick_vsync_at(eng, t + 30000000ULL);

        tpp_contact_t tap = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.5);
        tpp_push_contacts(eng, t + 50000000ULL, t + 50000000ULL, &tap, 1);
        tpp_push_contacts(eng, t + 65000000ULL, t + 65000000ULL, NULL, 0);
        tick_vsync_at(eng, t + 80000000ULL);

        uint32_t n = drain_engine_logs_no_drop(eng, recs);
        int tap_commits = 0;
        for (uint32_t i = 0U; i < n; i++) {
            TPP_CHECK_EQ_U64(recs[i].subsystem, TPP_LOG_SUBSYS_TAP);
            if (recs[i].kind == TPP_LOG_TAP_COMMITTED) tap_commits++;
        }
        TPP_CHECK_EQ_I64(tap_commits, 1);
        tpp_engine_destroy(eng);
    }
}

static void test_log_filter_parse_effective_and_allows(void) {
    tpp_log_filter_t def;
    tpp_log_filter_default(&def);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&def, TPP_LOG_SUBSYS_ENGINE), TPP_LOG_WARN);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&def, TPP_LOG_SUBSYS_ASSIST), TPP_LOG_WARN);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&def, 0U), TPP_LOG_OFF);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(NULL, TPP_LOG_SUBSYS_TAP), TPP_LOG_OFF);

    /* NULL, empty, whitespace, and bogus strings all fall back to default WARN. */
    tpp_log_filter_t f;
    const char *fallback_inputs[] = {NULL, "", "   \t\n ", "nonsense=bogus", "foo=debug"};
    for (size_t i = 0U; i < sizeof(fallback_inputs) / sizeof(fallback_inputs[0]); i++) {
        tpp_log_filter_parse(fallback_inputs[i], &f);
        TPP_CHECK(memcmp(&f, &def, sizeof(f)) == 0);
    }

    /* Uniform levels and out-of-range clamping. */
    tpp_log_filter_uniform(99U, &f);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_TAP), TPP_LOG_OFF);

    tpp_log_filter_parse("off", &f);
    uint32_t lvl = 99U;
    uint32_t mask = 99U;
    tpp_log_filter_effective(&f, TPP_LOG_OFF, &lvl, &mask);
    TPP_CHECK_EQ_U64(lvl, TPP_LOG_OFF);
    TPP_CHECK_EQ_U64(mask, 0U);
    tpp_log_filter_effective(&f, TPP_LOG_DEBUG, &lvl, &mask);
    TPP_CHECK_EQ_U64(lvl, TPP_LOG_DEBUG);
    TPP_CHECK_EQ_U64(mask, TPP_LOG_SUBSYS_ALL);
    tpp_log_filter_effective(&f, 99U, &lvl, &mask);
    TPP_CHECK_EQ_U64(lvl, TPP_LOG_OFF);
    TPP_CHECK_EQ_U64(mask, 0U);

    tpp_log_filter_parse("  DEBUG ", &f);
    tpp_log_filter_effective(&f, TPP_LOG_OFF, &lvl, &mask);
    TPP_CHECK_EQ_U64(lvl, TPP_LOG_DEBUG);
    TPP_CHECK_EQ_U64(mask, TPP_LOG_SUBSYS_ALL);

    /* Per-subsystem spec leaves unspecified subsystems OFF. */
    tpp_log_filter_parse("contacts=debug, tap=debug, assist=trace", &f);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_CONTACTS), TPP_LOG_DEBUG);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_TAP), TPP_LOG_DEBUG);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_ASSIST), TPP_LOG_TRACE);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_ENGINE), TPP_LOG_OFF);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_SCROLL), TPP_LOG_OFF);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_GESTURE), TPP_LOG_OFF);
    tpp_log_filter_effective(&f, TPP_LOG_OFF, &lvl, &mask);
    TPP_CHECK_EQ_U64(lvl, TPP_LOG_TRACE);
    TPP_CHECK_EQ_U64(mask, TPP_LOG_SUBSYS_CONTACTS | TPP_LOG_SUBSYS_TAP | TPP_LOG_SUBSYS_ASSIST);

    /* Mixed default + overrides + wildcard/all. */
    tpp_log_filter_parse("warn,tap=debug,assist=off", &f);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_ENGINE), TPP_LOG_WARN);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_TAP), TPP_LOG_DEBUG);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_ASSIST), TPP_LOG_OFF);
    tpp_log_filter_effective(&f, TPP_LOG_OFF, &lvl, &mask);
    TPP_CHECK_EQ_U64(lvl, TPP_LOG_DEBUG);
    TPP_CHECK_EQ_U64(mask, TPP_LOG_SUBSYS_ALL & ~TPP_LOG_SUBSYS_ASSIST);

    tpp_log_filter_parse("*=error,scroll=info", &f);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_ENGINE), TPP_LOG_ERROR);
    TPP_CHECK_EQ_U64(tpp_log_filter_level_for(&f, TPP_LOG_SUBSYS_SCROLL), TPP_LOG_INFO);
    tpp_log_filter_effective(&f, TPP_LOG_DEBUG, &lvl, NULL);
    TPP_CHECK_EQ_U64(lvl, TPP_LOG_DEBUG);
    tpp_log_filter_effective(NULL, TPP_LOG_OFF, &lvl, &mask);
    TPP_CHECK_EQ_U64(lvl, TPP_LOG_OFF);
    TPP_CHECK_EQ_U64(mask, 0U);

    /* allows() checks bounds, OFF, unknown subsystems, and per-subsystem thresholds. */
    TPP_CHECK(tpp_log_filter_allows(&f, TPP_LOG_ERROR, TPP_LOG_SUBSYS_ENGINE));
    TPP_CHECK(!tpp_log_filter_allows(&f, TPP_LOG_WARN, TPP_LOG_SUBSYS_ENGINE));
    TPP_CHECK(tpp_log_filter_allows(&f, TPP_LOG_INFO, TPP_LOG_SUBSYS_SCROLL));
    TPP_CHECK(!tpp_log_filter_allows(&f, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_SCROLL));
    TPP_CHECK(!tpp_log_filter_allows(&f, TPP_LOG_OFF, TPP_LOG_SUBSYS_SCROLL));
    TPP_CHECK(!tpp_log_filter_allows(&f, 99U, TPP_LOG_SUBSYS_SCROLL));
    TPP_CHECK(!tpp_log_filter_allows(&f, TPP_LOG_ERROR, 0U));
    TPP_CHECK(!tpp_log_filter_allows(NULL, TPP_LOG_ERROR, TPP_LOG_SUBSYS_ENGINE));
}

static void test_scroll_stop_suppress_client_fling_contract(void) {
    const uint64_t sensor_dt = 7080000ULL;
    const uint64_t vsync_dt = 16682000ULL;

    /* 1. Active lift with momentum disabled emits NATURAL with suppress_client_fling == true. */
    tpp_config_t cfg;
    tpp_config_default(&cfg);
    cfg.momentum_enabled = false;
    tpp_engine_t *eng = create_default_engine(true, &cfg);
    TPP_REQUIRE(eng != NULL);

    uint64_t t = 1000000000ULL;
    uint64_t v = t + vsync_dt;
    double y = 40.0;
    for (int f = 0; f < 10; f++) {
        uint32_t st = (f == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        y += 0.8;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 50.0, y, 0.5),
            tpp_make_contact(2, st, 68.0, y, 0.5),
        };
        tpp_push_contacts(eng, t, t, cs, 2);
        if (t >= v) {
            (void)tick_vsync_at(eng, v);
            v += vsync_dt;
        }
        t += sensor_dt;
    }
    tpp_contact_t lift[2] = {
        tpp_make_contact(1, TPP_CONTACT_BREAK_TOUCH, 50.0, y, 0.5),
        tpp_make_contact(2, TPP_CONTACT_BREAK_TOUCH, 68.0, y, 0.5),
    };
    tpp_push_contacts(eng, t, t, lift, 2);
    tpp_event_batch_t lift_stop = tick_vsync_at(eng, v + vsync_dt);
    const tpp_event_scroll_stop_t *ss_lift = batch_find_scroll_stop(&lift_stop);
    TPP_REQUIRE(ss_lift != NULL);
    TPP_CHECK_EQ_U64(ss_lift->reason, TPP_SCROLL_STOP_NATURAL);
    TPP_CHECK(ss_lift->suppress_client_fling);
    tpp_engine_destroy(eng);

    /* 2. Touch-caught and external cancel both set suppress_client_fling == true. */
    eng = create_default_engine(true, NULL);
    TPP_REQUIRE(eng != NULL);
    uint64_t v2 = start_momentum_flick(eng, 2000000000ULL, false);
    (void)tick_vsync_at(eng, v2);
    tpp_event_batch_t cancel_batch;
    tpp_notify_focus_changed(eng, &cancel_batch);
    const tpp_event_scroll_stop_t *ss_cancel = batch_find_scroll_stop(&cancel_batch);
    TPP_REQUIRE(ss_cancel != NULL);
    TPP_CHECK_EQ_U64(ss_cancel->reason, TPP_SCROLL_STOP_CANCELLED);
    TPP_CHECK(ss_cancel->suppress_client_fling);

    uint64_t v3 = start_momentum_flick(eng, 4000000000ULL, false);
    (void)tick_vsync_at(eng, v3);
    tpp_contact_t catch_c[1] = {tpp_make_contact(99, TPP_CONTACT_MAKE_TOUCH, 55.0, 40.0, 0.5)};
    tpp_push_contacts(eng, v3 + sensor_dt, v3 + sensor_dt, catch_c, 1);
    tpp_event_batch_t catch_batch = tick_vsync_at(eng, v3 + 2ULL * vsync_dt);
    const tpp_event_scroll_stop_t *ss_catch = batch_find_scroll_stop(&catch_batch);
    TPP_REQUIRE(ss_catch != NULL);
    TPP_CHECK_EQ_U64(ss_catch->reason, TPP_SCROLL_STOP_TOUCH_CAUGHT);
    TPP_CHECK(ss_catch->suppress_client_fling);
    tpp_engine_destroy(eng);
}

static void test_config_apply_overrides(void) {
    /* NULL cfg, NULL spec, empty spec, and pre-invalid cfg are safe no-ops. */
    tpp_config_override_result_t r = tpp_config_apply_overrides(NULL, "pointer_scale=1.5");
    TPP_CHECK_EQ_U64(r.applied, 0U);
    TPP_CHECK_EQ_U64(r.rejected, 0U);

    tpp_config_t invalid_cfg;
    memset(&invalid_cfg, 0, sizeof(invalid_cfg)); /* pointer_scale == 0.0 is invalid */
    r = tpp_config_apply_overrides(&invalid_cfg, "pointer_scale=1.5,scroll_scale=1.5");
    TPP_CHECK_EQ_U64(r.applied, 0U);
    TPP_CHECK_EQ_U64(r.rejected, 0U);
    TPP_CHECK_NEAR(invalid_cfg.pointer_scale, 0.0, 1e-12);

    tpp_config_t cfg;
    tpp_config_default(&cfg);
    r = tpp_config_apply_overrides(&cfg, NULL);
    TPP_CHECK_EQ_U64(r.applied, 0U);
    TPP_CHECK_EQ_U64(r.rejected, 0U);

    r = tpp_config_apply_overrides(&cfg, "   ,  ,  ");
    TPP_CHECK_EQ_U64(r.applied, 0U);
    TPP_CHECK_EQ_U64(r.rejected, 0U);

    /* Exercise all 26 tpp_config_t fields with whitespace and mixed case. */
    r = tpp_config_apply_overrides(
        &cfg,
        "pointer_scale=1.5, scroll_scale=1.25, fine_pointer_scale=0.35, fine_scroll_scale=0.5, "
        "dwt_timeout_s=0.45, tap_drag_timeout_s=0.22, tap_drag_lock_timeout_s=0.65, "
        "multifinger_drag_timeout_s=0.3, pointer_touchdown_mm=0.45, scroll_touchdown_mm=0.8, "
        "reversal_cushion_mm=0.25, scroll_friction_smooth_tau_s=0.025, "
        "tap_drag_lock=sticky, tap_button_map=LMR, click_method=button_areas, "
        "accel_profile=flat, scroll_method=edge, multifinger_drag=3_fingers, "
        "natural_scroll=false, tap_to_click=no, tap_drag=0, momentum_enabled=off, "
        "disable_while_typing=false, left_handed=yes, middle_button_emulation=on, "
        "pinch_enabled=0");
    TPP_CHECK_EQ_U64(r.applied, 26U);
    TPP_CHECK_EQ_U64(r.rejected, 0U);
    TPP_CHECK(tpp_config_validate(&cfg));
    TPP_CHECK_NEAR(cfg.pointer_scale, 1.5, 1e-9);
    TPP_CHECK_NEAR(cfg.scroll_scale, 1.25, 1e-9);
    TPP_CHECK_NEAR(cfg.fine_pointer_scale, 0.35, 1e-9);
    TPP_CHECK_NEAR(cfg.fine_scroll_scale, 0.5, 1e-9);
    TPP_CHECK_NEAR(cfg.dwt_timeout_s, 0.45, 1e-9);
    TPP_CHECK_NEAR(cfg.tap_drag_timeout_s, 0.22, 1e-9);
    TPP_CHECK_NEAR(cfg.tap_drag_lock_timeout_s, 0.65, 1e-9);
    TPP_CHECK_NEAR(cfg.multifinger_drag_timeout_s, 0.3, 1e-9);
    TPP_CHECK_NEAR(cfg.pointer_touchdown_mm, 0.45, 1e-9);
    TPP_CHECK_NEAR(cfg.scroll_touchdown_mm, 0.8, 1e-9);
    TPP_CHECK_NEAR(cfg.reversal_cushion_mm, 0.25, 1e-9);
    TPP_CHECK_NEAR(cfg.scroll_friction_smooth_tau_s, 0.025, 1e-9);
    TPP_CHECK_EQ_U64(cfg.tap_drag_lock, TPP_DRAG_LOCK_STICKY);
    TPP_CHECK_EQ_U64(cfg.tap_button_map, TPP_TAP_MAP_LMR);
    TPP_CHECK_EQ_U64(cfg.click_method, TPP_CLICK_METHOD_BUTTON_AREAS);
    TPP_CHECK_EQ_U64(cfg.accel_profile, TPP_ACCEL_FLAT);
    TPP_CHECK_EQ_U64(cfg.scroll_method, TPP_SCROLL_EDGE);
    TPP_CHECK_EQ_U64(cfg.multifinger_drag, TPP_MULTIFINGER_DRAG_3_FINGERS);
    TPP_CHECK(!cfg.natural_scroll);
    TPP_CHECK(!cfg.tap_to_click);
    TPP_CHECK(!cfg.tap_drag);
    TPP_CHECK(!cfg.momentum_enabled);
    TPP_CHECK(!cfg.disable_while_typing);
    TPP_CHECK(cfg.left_handed);
    TPP_CHECK(cfg.middle_button_emulation);
    TPP_CHECK(!cfg.pinch_enabled);

    /* Alternate symbolic aliases and numeric finger counts (3, 4, 0) work; 1 and 2 are rejected. */
    r = tpp_config_apply_overrides(
        &cfg,
        "multifinger_drag=4, multifinger_drag=1, multifinger_drag=2, "
        "scroll_method=2fg, tap_button_map=left_right_middle, tap_drag_lock=timeout, "
        "click_method=none, accel_profile=adaptive");
    TPP_CHECK_EQ_U64(r.applied, 6U);
    TPP_CHECK_EQ_U64(r.rejected, 2U);
    TPP_CHECK_EQ_U64(cfg.multifinger_drag, TPP_MULTIFINGER_DRAG_4_FINGERS);
    TPP_CHECK_EQ_U64(cfg.scroll_method, TPP_SCROLL_TWO_FINGER);
    TPP_CHECK_EQ_U64(cfg.tap_button_map, TPP_TAP_MAP_LRM);
    TPP_CHECK_EQ_U64(cfg.tap_drag_lock, TPP_DRAG_LOCK_TIMEOUT);
    TPP_CHECK_EQ_U64(cfg.click_method, TPP_CLICK_METHOD_NONE);
    TPP_CHECK_EQ_U64(cfg.accel_profile, TPP_ACCEL_ADAPTIVE);

    /* Out-of-range, malformed, missing '=', and unknown keys are rejected without poisoning *cfg. */
    r = tpp_config_apply_overrides(
        &cfg,
        "pointer_scale=-1, pointer_scale=1.2x, pointer_touchdown_mm=99, "
        "fine_pointer_scale=0.01, unknown_key=1, no_equals, pinch_enabled=maybe, "
        "pointer_touchdown_mm=.5, multifinger_drag=0");
    TPP_CHECK_EQ_U64(r.applied, 2U);
    TPP_CHECK_EQ_U64(r.rejected, 7U);
    TPP_CHECK(tpp_config_validate(&cfg));
    TPP_CHECK_NEAR(cfg.pointer_scale, 1.5, 1e-9);
    TPP_CHECK_NEAR(cfg.pointer_touchdown_mm, 0.5, 1e-9);
    TPP_CHECK_EQ_U64(cfg.multifinger_drag, TPP_MULTIFINGER_DRAG_NONE);
}

int main(void) {
    TPP_RUN_TEST(test_create_validation_and_defaults);
    TPP_RUN_TEST(test_config_validation_and_version_macros);
    TPP_RUN_TEST(test_config_apply_overrides);
    TPP_RUN_TEST(test_log_ring_filter_overflow_reset_and_formatter);
    TPP_RUN_TEST(test_log_filter_parse_effective_and_allows);
    TPP_RUN_TEST(test_core_fsm_structured_log_events);
    TPP_RUN_TEST(test_lifted_async_palms_never_saturate_dedup_or_suppress_reused_id);
    TPP_RUN_TEST(test_resampler_lookback_future_key_does_not_log_zero_dt);
    TPP_RUN_TEST(test_momentum_gating_timestamps_and_subsystem_filter);
    TPP_RUN_TEST(test_scroll_friction_hot_reload);
    TPP_RUN_TEST(test_pinch_lifecycle_coalescing_and_cancellation);
    TPP_RUN_TEST(test_click_methods_left_handed_and_middle_emulation);
    TPP_RUN_TEST(test_flat_accel_scroll_methods_and_resting_thumb);
    TPP_RUN_TEST(test_edge_scroll_and_thumb_interaction_contracts);
    TPP_RUN_TEST(test_multifinger_drag_wayland_lifecycle_and_clutching);
    TPP_RUN_TEST(test_wayland_2d_scroll_signs_and_natural_toggle);
    TPP_RUN_TEST(test_per_axis_scroll_stop_and_momentum_coast);
    TPP_RUN_TEST(test_momentum_caught_and_modifier_and_focus_cancel);
    TPP_RUN_TEST(test_three_finger_gesture_retains_count_on_end);
    TPP_RUN_TEST(test_immediate_clickfinger_flush);
    TPP_RUN_TEST(test_vsync_resampling_smoothness_141_to_60);
    TPP_RUN_TEST(test_tap_to_click_and_tap_drag);
    TPP_RUN_TEST(test_disable_while_typing);
    TPP_RUN_TEST(test_physical_click_overrides_dwt_for_clickfinger_and_drag);
    TPP_RUN_TEST(test_delta_before_stop_ordering);
    TPP_RUN_TEST(test_scroll_stop_suppress_client_fling_contract);
    TPP_RUN_TEST(test_tail_coalescing_and_batch_overflow);
    TPP_RUN_TEST(test_single_tick_three_finger_gesture);
    TPP_RUN_TEST(test_config_disable_and_reset_cleanup);
    TPP_RUN_TEST(test_physics_flags_momentum_brake_and_typing_isolation);
    TPP_RUN_TEST(test_fine_pointer_and_fine_scroll_physics_flags);
    TPP_RUN_TEST(test_out_null_contract);
    TPP_RUN_TEST(test_tuning_params_validation_and_isolation);
    TPP_RUN_TEST(test_late_palm_lock_suppresses_tap_clicks);
    TPP_RUN_TEST(test_coarse_sensor_vsync_continuity_and_reset);
    TPP_RUN_TEST(test_async_palm_telemetry_cancels_short_tap_and_manages_demand);
    TPP_RUN_TEST(test_dwt_config_unknown_button_and_extreme_timeouts);
    return tpp_test_finish();
}
