/* Conformance suite for src/physics_model.c:
 * 1. State-machine unit tests covering FSMs 1 through 5, curve continuity, and edge invariants.
 * 2. Synthetic 40 to 240 Hz sensor-rate and 60 to 240 Hz / VRR display-rate invariance checks.
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "physics_model_internal.h"
#include "tpp_test.h"

static void init_model_macos(tpp_model_t *m) {
    tpp_model_init_macos_default(m);
}

static tpp_model_output_t feed(tpp_model_t *m,
                               uint64_t t_ns,
                               uint64_t hw_ns,
                               const tpp_contact_t *cs,
                               int n) {
    tpp_model_output_t out;
    tpp_model_feed_frame_hw(m, t_ns, hw_ns, cs, n, &out);
    return out;
}

static tpp_model_output_t step_mom(tpp_model_t *m, uint64_t now_ns) {
    tpp_model_output_t out;
    tpp_model_step_momentum(m, now_ns, &out);
    return out;
}

static uint32_t drain_ring_no_drop_at(tpp_log_ring_t *ring,
                                      tpp_log_record_t recs[TPP_LOG_RING_CAPACITY],
                                      const char *file,
                                      int line) {
    uint32_t dropped = 99U;
    uint32_t n = tpp_log_ring_drain(ring, recs, TPP_LOG_RING_CAPACITY, &dropped);
    if (dropped != 0U) {
        fprintf(stderr, "%s:%d: FAIL: dropped == %" PRIu32 ", expected 0\n",
                file, line, dropped);
        tpp_test_record_fail();
    }
    return n;
}
#define drain_ring_no_drop(ring, recs) \
    drain_ring_no_drop_at((ring), (recs), __FILE__, __LINE__)

static double rng_uniform(uint64_t *state, double lo, double hi) {
    uint64_t z = (*state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    z = z ^ (z >> 31);
    double u = (double)(z >> 11) * (1.0 / 9007199254740992.0);
    return lo + u * (hi - lo);
}

/* ============================================================================
 * Part 1: State-machine unit tests
 * ============================================================================ */

static void test_contact_palm_and_inward_escape(void) {
    tpp_model_t m;
    init_model_macos(&m);
    const uint64_t dt = 8000000ULL;
    const uint64_t t = 100000000ULL;

    tpp_contact_t c0 = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 70.0, 50.0, 2.2);
    tpp_model_output_t out = feed(&m, t, t, &c0, 1);
    TPP_CHECK(out.ptr_dx_pt == 0.0 && out.ptr_dy_pt == 0.0);

    for (int k = 1; k < 10; k++) {
        tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 70.0 + k * 2.0, 50.0, 0.8);
        out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &c, 1);
        TPP_CHECK(out.ptr_dx_pt == 0.0);
    }

    feed(&m, t + 10ULL * dt, t + 10ULL * dt, NULL, 0);

    uint64_t t2 = t + 20ULL * dt;
    for (int k = 0; k < 5; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(2, st, 5.0 + k * 1.2, 50.0, 0.7);
        out = feed(&m, t2 + (uint64_t)k * dt, t2 + (uint64_t)k * dt, &c, 1);
        TPP_CHECK(out.ptr_dx_pt == 0.0);
    }

    double moved = 0.0;
    for (int k = 5; k < 16; k++) {
        tpp_contact_t c = tpp_make_contact(2, TPP_CONTACT_TOUCHING, 13.0 + (k - 5) * 1.5, 50.0, 0.7);
        out = feed(&m, t2 + (uint64_t)k * dt, t2 + (uint64_t)k * dt, &c, 1);
        moved += fabs(out.ptr_dx_pt);
    }
    TPP_CHECK(moved > 20.0);
}

static void test_scroll_lockout_and_reentry(void) {
    tpp_model_t m;
    init_model_macos(&m);
    const uint64_t dt = 8000000ULL;
    const uint64_t t = 1000000000ULL;

    bool saw_may_begin = false;
    bool saw_began = false;
    bool saw_changed = false;
    double tot_scroll = 0.0;

    for (int k = 0; k < 10; k++) {
        double y = 30.0 + k * 0.8;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(10, st, 60.0, y, 0.6),
            tpp_make_contact(11, st, 78.0, y, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        if (out.scroll_phase == TPP_MODEL_PHASE_MAY_BEGIN) saw_may_begin = true;
        if (out.scroll_phase == TPP_MODEL_PHASE_BEGAN) saw_began = true;
        if (out.scroll_phase == TPP_MODEL_PHASE_CHANGED) saw_changed = true;
        tot_scroll += fabs(out.scroll_dy_pt);
    }
    TPP_CHECK(saw_may_begin && saw_began && saw_changed);
    TPP_CHECK(tot_scroll > 10.0);

    tpp_contact_t c_end = tpp_make_contact(10, TPP_CONTACT_TOUCHING, 60.0, 40.0, 0.6);
    tpp_model_output_t out_end = feed(&m, t + 10ULL * dt, t + 10ULL * dt, &c_end, 1);
    TPP_CHECK_EQ_I64(out_end.scroll_phase, TPP_MODEL_PHASE_ENDED);
    TPP_CHECK(out_end.ptr_dx_pt == 0.0 && out_end.ptr_dy_pt == 0.0);

    for (int k = 11; k < 18; k++) {
        tpp_contact_t c = tpp_make_contact(10, TPP_CONTACT_TOUCHING, 60.0 + (k - 10) * 2.0, 40.0, 0.6);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &c, 1);
        TPP_CHECK(out.ptr_dx_pt == 0.0 && out.ptr_dy_pt == 0.0);
    }

    double reentry_scroll = 0.0;
    for (int k = 18; k < 28; k++) {
        double y = 40.0 + (k - 18) * 1.0;
        tpp_contact_state_t st2 = (k == 18) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(10, TPP_CONTACT_TOUCHING, 74.0, y, 0.6),
            tpp_make_contact(12, st2, 90.0, y, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        reentry_scroll += fabs(out.scroll_dy_pt);
    }
    TPP_CHECK(reentry_scroll > 10.0);
}

static void test_pointer_bloom_and_click_lock(void) {
    tpp_model_t m;
    init_model_macos(&m);
    const uint64_t dt = 8000000ULL;
    const uint64_t t = 2000000000ULL;

    for (int k = 0; k < 6; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, 70.0 + k * 0.22, 50.0, 0.30 + k * 0.08);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &c, 1);
        TPP_CHECK(out.ptr_dx_pt == 0.0);
    }

    uint64_t t_clk = t + 6ULL * dt;
    tpp_model_notify_click(&m, t_clk, true);
    for (int k = 1; k < 5; k++) {
        tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 71.1 + k * 0.45, 50.0, 0.70);
        tpp_model_output_t out = feed(&m, t_clk + (uint64_t)k * dt, t_clk + (uint64_t)k * dt, &c, 1);
        TPP_CHECK(out.ptr_dx_pt == 0.0);
    }

    double drag_moved = 0.0;
    for (int k = 5; k < 14; k++) {
        tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 71.1 + k * 0.60, 50.0, 0.70);
        tpp_model_output_t out = feed(&m, t_clk + (uint64_t)k * dt, t_clk + (uint64_t)k * dt, &c, 1);
        drag_moved += fabs(out.ptr_dx_pt);
    }
    TPP_CHECK(drag_moved > 5.0);
    tpp_model_notify_click(&m, t_clk + 14ULL * dt, false);
}

static void test_bezel_quarantine_and_momentum_lifecycle(void) {
    tpp_model_t m;
    init_model_macos(&m);
    const uint64_t dt = 8000000ULL;
    const uint64_t t = 3000000000ULL;

    for (int k = 0; k < 15; k++) {
        double y = 0.7 + k * 0.5;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(20, st, 60.0, y, 0.5),
            tpp_make_contact(21, st, 78.0, y, 0.5),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        TPP_CHECK(out.scroll_dy_pt == 0.0);
        TPP_CHECK_EQ_I64(out.scroll_phase, TPP_MODEL_PHASE_MAY_BEGIN);
    }

    tpp_contact_t cs_b[2] = {
        tpp_make_contact(20, TPP_CONTACT_TOUCHING, 60.0, 8.7, 0.5),
        tpp_make_contact(21, TPP_CONTACT_TOUCHING, 78.0, 8.7, 0.5),
    };
    tpp_model_output_t out_b = feed(&m, t + 16ULL * dt, t + 16ULL * dt, cs_b, 2);
    TPP_CHECK_EQ_I64(out_b.scroll_phase, TPP_MODEL_PHASE_BEGAN);
    TPP_CHECK(out_b.scroll_dy_pt == 0.0);

    for (int k = 17; k < 23; k++) {
        double y = 8.7 + (k - 16) * 2.0;
        tpp_contact_t cs[2] = {
            tpp_make_contact(20, TPP_CONTACT_TOUCHING, 60.0, y, 0.5),
            tpp_make_contact(21, TPP_CONTACT_TOUCHING, 78.0, y, 0.5),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        TPP_CHECK_EQ_I64(out.scroll_phase, TPP_MODEL_PHASE_CHANGED);
    }

    uint64_t t_lift = t + 23ULL * dt;
    tpp_model_output_t out_lift = feed(&m, t_lift, t_lift, NULL, 0);
    TPP_CHECK_EQ_I64(out_lift.scroll_phase, TPP_MODEL_PHASE_ENDED);
    TPP_CHECK(out_lift.in_momentum && out_lift.momentum_speed_pt_s > 1000.0);

    tpp_model_output_t out_m1 = step_mom(&m, t_lift + 8333333ULL);
    TPP_CHECK_EQ_I64(out_m1.momentum_phase, TPP_MODEL_PHASE_BEGAN);
    TPP_CHECK(out_m1.in_momentum);

    tpp_model_output_t out_m2 = step_mom(&m, t_lift + 16666666ULL);
    TPP_CHECK_EQ_I64(out_m2.momentum_phase, TPP_MODEL_PHASE_CHANGED);
    TPP_CHECK(out_m2.in_momentum);

    tpp_contact_t c_bounce = tpp_make_contact(25, TPP_CONTACT_MAKE_TOUCH, 70.0, 50.0, 0.5);
    tpp_model_output_t out_bounce = feed(&m, t_lift + 24000000ULL, t_lift + 24000000ULL, &c_bounce, 1);
    TPP_CHECK(out_bounce.in_momentum);

    tpp_contact_t c_cancel = tpp_make_contact(26, TPP_CONTACT_MAKE_TOUCH, 70.0, 50.0, 0.5);
    tpp_model_output_t out_cancel = feed(&m, t_lift + 80000000ULL, t_lift + 80000000ULL, &c_cancel, 1);
    TPP_CHECK(!out_cancel.in_momentum);
    TPP_CHECK_EQ_I64(out_cancel.momentum_phase, TPP_MODEL_PHASE_CANCELLED);

    feed(&m, t_lift + 100000000ULL, t_lift + 100000000ULL, NULL, 0);
    uint64_t t3 = t_lift + 200000000ULL;
    for (int k = 0; k < 10; k++) {
        double y = 30.0 + k * 1.2;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(30, st, 60.0, y, 0.5),
            tpp_make_contact(31, st, 78.0, y, 0.5),
        };
        feed(&m, t3 + (uint64_t)k * dt, t3 + (uint64_t)k * dt, cs, 2);
    }
    uint64_t t_l2 = t3 + 10ULL * dt;
    feed(&m, t_l2, t_l2, NULL, 0);

    bool saw_ended = false;
    for (int step = 1; step < 200; step++) {
        tpp_model_output_t out = step_mom(&m, t_l2 + (uint64_t)step * 8333333ULL);
        if (out.momentum_phase == TPP_MODEL_PHASE_ENDED) {
            saw_ended = true;
            TPP_CHECK(!out.in_momentum);
            break;
        }
    }
    TPP_CHECK(saw_ended);
}

static void test_three_finger_gesture_and_span_guard(void) {
    tpp_model_t m;
    init_model_macos(&m);
    const uint64_t dt = 8000000ULL;
    const uint64_t t = 5000000000ULL;

    double moved = 0.0;
    for (int k = 0; k < 10; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 8.0, 20.0, 0.8),
            tpp_make_contact(2, st, 103.0 + k * 1.2, 50.0, 0.7),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        TPP_CHECK(out.scroll_dy_pt == 0.0);
        moved += fabs(out.ptr_dx_pt);
    }
    TPP_CHECK(moved > 15.0);

    feed(&m, t + 12ULL * dt, t + 12ULL * dt, NULL, 0);
    uint64_t t2 = t + 20ULL * dt;
    tpp_contact_t g0[3] = {
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 68.0, 40.0, 0.6),
        tpp_make_contact(5, TPP_CONTACT_MAKE_TOUCH, 86.0, 40.0, 0.6),
    };
    feed(&m, t2, t2, g0, 3);

    tpp_contact_t g1[3] = {
        tpp_make_contact(3, TPP_CONTACT_TOUCHING, 52.0, 43.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_TOUCHING, 70.0, 43.0, 0.6),
        tpp_make_contact(5, TPP_CONTACT_TOUCHING, 88.0, 43.0, 0.6),
    };
    tpp_model_output_t out_g = feed(&m, t2 + dt, t2 + dt, g1, 3);
    TPP_CHECK_EQ_I64(out_g.gesture_fingers, 3);
    TPP_CHECK_NEAR(out_g.gesture_dx_mm, 2.0, 1e-6);
    TPP_CHECK_NEAR(out_g.gesture_dy_mm, -3.0, 1e-6);
    TPP_CHECK(out_g.ptr_dx_pt == 0.0 && out_g.scroll_dy_pt == 0.0);
}

typedef struct {
    double first_act;
    double launch_v;
} reversal_result_t;

static reversal_result_t run_reversal_pair(int second_dir, uint64_t pause_after_cancel_ms) {
    tpp_model_t m;
    init_model_macos(&m);
    const uint64_t dt = 8000000ULL;
    const uint64_t t = 1000000000ULL;

    for (int k = 0; k < 10; k++) {
        double y = 30.0 + k * 2.0;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, y, 0.6),
            tpp_make_contact(2, st, 78.0, y, 0.6),
        };
        feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
    }

    uint64_t t_lift1 = t + 10ULL * dt;
    tpp_model_output_t out_l1 = feed(&m, t_lift1, t_lift1, NULL, 0);
    TPP_CHECK(out_l1.in_momentum && out_l1.momentum_speed_pt_s > 1000.0);
    step_mom(&m, t_lift1 + 25000000ULL);

    uint64_t t2 = t_lift1 + 60000000ULL;
    if (pause_after_cancel_ms > 0) {
        tpp_contact_t cs_c[2] = {
            tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 60.0, 50.0, 0.6),
            tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 78.0, 50.0, 0.6),
        };
        feed(&m, t2, t2, cs_c, 2);
        feed(&m, t2 + dt, t2 + dt, NULL, 0);
        t2 += pause_after_cancel_ms * 1000000ULL;
    }

    double first_act = 0.0;
    for (int k = 0; k < 8; k++) {
        double y = 50.0 + (double)second_dir * k * 2.0;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(5, st, 60.0, y, 0.6),
            tpp_make_contact(6, st, 78.0, y, 0.6),
        };
        tpp_model_output_t out = feed(&m, t2 + (uint64_t)k * dt, t2 + (uint64_t)k * dt, cs, 2);
        if (first_act == 0.0 && out.scroll_dy_pt != 0.0) {
            first_act = fabs(out.scroll_dy_pt);
        }
    }
    uint64_t t_lift2 = t2 + 8ULL * dt;
    tpp_model_output_t out_l2 = feed(&m, t_lift2, t_lift2, NULL, 0);

    reversal_result_t r = { first_act, out_l2.momentum_speed_pt_s };
    return r;
}

static void test_scroll_reversal_damping(void) {
    reversal_result_t same = run_reversal_pair(+1, 0);
    reversal_result_t opp = run_reversal_pair(-1, 0);
    reversal_result_t expired = run_reversal_pair(-1, 600);

    TPP_CHECK(opp.first_act < same.first_act);
    TPP_CHECK_NEAR(opp.launch_v / same.launch_v, 0.93, 0.005);
    TPP_CHECK_NEAR(expired.launch_v / same.launch_v, 1.0, 0.005);
    TPP_CHECK_NEAR(expired.first_act, same.first_act, 1e-9);
}

typedef struct {
    double dur_s;
    double speed_mm_s;
} drag_segment_t;

static double run_drag_profile(double sensor_hz, const drag_segment_t *segs, int n_segs) {
    tpp_model_t m;
    init_model_macos(&m);
    uint64_t dt_ns = (uint64_t)llround(1e9 / sensor_hz);
    double dt_s = 1.0 / sensor_hz;
    uint64_t t = 1000000000ULL;
    double y = 15.0;
    uint64_t k = 0;

    tpp_contact_t c0[2] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 60.0, y, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 78.0, y, 0.6),
    };
    feed(&m, t, t, c0, 2);

    for (int s = 0; s < n_segs; s++) {
        int n_steps = (int)llround(segs[s].dur_s * sensor_hz);
        if (n_steps < 1) n_steps = 1;
        for (int i = 0; i < n_steps; i++) {
            k++;
            y += segs[s].speed_mm_s * dt_s;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, TPP_CONTACT_TOUCHING, 60.0, y, 0.6),
                tpp_make_contact(2, TPP_CONTACT_TOUCHING, 78.0, y, 0.6),
            };
            feed(&m, t + k * dt_ns, t + k * dt_ns, cs, 2);
        }
    }

    uint64_t t_lift = t + (k + 1) * dt_ns;
    tpp_model_output_t out_l = feed(&m, t_lift, t_lift, NULL, 0);
    return out_l.momentum_speed_pt_s;
}

static void test_sustained_drag_launch_blend(void) {
    const drag_segment_t quick[1] = { { 0.100, 160.0 } };
    const drag_segment_t steady[1] = { { 0.450, 160.0 } };
    const drag_segment_t surge[2] = { { 0.400, 25.0 }, { 0.050, 160.0 } };
    const drag_segment_t rest[2] = { { 0.450, 0.0 }, { 0.050, 160.0 } };

    double quick_v = run_drag_profile(120.0, quick, 1);
    double steady_v = run_drag_profile(120.0, steady, 1);
    TPP_CHECK(quick_v > 1000.0);
    TPP_CHECK_NEAR(steady_v / quick_v, 1.0, 0.01);

    double surge_v_120 = run_drag_profile(120.0, surge, 2);
    double rest_v_120 = run_drag_profile(120.0, rest, 2);
    TPP_CHECK((surge_v_120 / quick_v) > 0.45 && (surge_v_120 / quick_v) < 0.80);
    TPP_CHECK((rest_v_120 / quick_v) > 0.35 && (rest_v_120 / quick_v) < 0.75);

    const double rates[2] = { 60.0, 240.0 };
    for (int i = 0; i < 2; i++) {
        double steady_hz = run_drag_profile(rates[i], steady, 1);
        double surge_hz = run_drag_profile(rates[i], surge, 2);
        double rest_hz = run_drag_profile(rates[i], rest, 2);
        TPP_CHECK_NEAR(steady_hz / steady_v, 1.0, 0.005);
        TPP_CHECK_NEAR(surge_hz / surge_v_120, 1.0, 0.01);
        TPP_CHECK_NEAR(rest_hz / rest_v_120, 1.0, 0.01);
    }
}

static tpp_model_output_t run_breaktouch_exit(const tpp_contact_t *exit_cs, int n_exit) {
    tpp_model_t m;
    init_model_macos(&m);
    const uint64_t dt = 8000000ULL;
    const uint64_t ts = 2000000000ULL;

    for (int k = 0; k < 10; k++) {
        double yk = 30.0 + k * 1.5;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(10, st, 60.0, yk, 0.6),
            tpp_make_contact(11, st, 78.0, yk, 0.6),
        };
        feed(&m, ts + (uint64_t)k * dt, ts + (uint64_t)k * dt, cs, 2);
    }
    return feed(&m, ts + 10ULL * dt, ts + 10ULL * dt, exit_cs, n_exit);
}

static void test_scroll_deadband_and_breaktouch(void) {
    const uint64_t dt = 8000000ULL;

    tpp_model_t m;
    init_model_macos(&m);
    const uint64_t t = 1000000000ULL;
    double y = 30.0;

    for (int k = 0; k < 10; k++) {
        y = 30.0 + k * 0.8;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, y, 0.6),
            tpp_make_contact(2, st, 78.0, y, 0.6),
        };
        feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
    }

    for (int j = 1; j < 4; j++) {
        double y_rev = y - j * 0.10;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, TPP_CONTACT_TOUCHING, 60.0, y_rev, 0.6),
            tpp_make_contact(2, TPP_CONTACT_TOUCHING, 78.0, y_rev, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)(9 + j) * dt, t + (uint64_t)(9 + j) * dt, cs, 2);
        TPP_CHECK(out.scroll_dy_pt == 0.0);
    }

    double rev_out = 0.0;
    for (int j = 4; j < 9; j++) {
        double y_rev = y - j * 0.15;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, TPP_CONTACT_TOUCHING, 60.0, y_rev, 0.6),
            tpp_make_contact(2, TPP_CONTACT_TOUCHING, 78.0, y_rev, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)(9 + j) * dt, t + (uint64_t)(9 + j) * dt, cs, 2);
        rev_out += out.scroll_dy_pt;
    }
    TPP_CHECK(rev_out > 2.0);

    tpp_contact_t s5_ok[2] = {
        tpp_make_contact(10, TPP_CONTACT_TOUCHING, 60.0, 45.0, 0.25),
        tpp_make_contact(11, TPP_CONTACT_BREAK_TOUCH, 78.0, 45.0, 0.14),
    };
    tpp_contact_t s5_tiny[2] = {
        tpp_make_contact(10, TPP_CONTACT_TOUCHING, 60.0, 45.0, 0.25),
        tpp_make_contact(11, TPP_CONTACT_BREAK_TOUCH, 78.0, 45.0, 0.08),
    };
    tpp_contact_t s5_nosize[2] = {
        tpp_make_contact(10, TPP_CONTACT_TOUCHING, 60.0, 45.0, 0.0),
        tpp_make_contact(11, TPP_CONTACT_BREAK_TOUCH, 78.0, 45.0, 0.0),
    };

    tpp_model_output_t out_empty = run_breaktouch_exit(NULL, 0);
    tpp_model_output_t out_s5_ok = run_breaktouch_exit(s5_ok, 2);
    tpp_model_output_t out_s5_tiny = run_breaktouch_exit(s5_tiny, 2);
    tpp_model_output_t out_s5_nosize = run_breaktouch_exit(s5_nosize, 2);

    TPP_CHECK_EQ_I64(out_s5_ok.scroll_phase, TPP_MODEL_PHASE_ENDED);
    TPP_CHECK(fabs(out_s5_ok.scroll_dy_pt) >= 5.0);
    TPP_CHECK(out_s5_tiny.scroll_dy_pt == 0.0);
    TPP_CHECK(out_s5_nosize.scroll_dy_pt == 0.0);
    TPP_CHECK_NEAR(out_s5_ok.momentum_speed_pt_s, out_empty.momentum_speed_pt_s, 1e-6);
}

static void test_contact_and_pointer_edge_invariants(void) {
    const uint64_t dt = 8000000ULL;
    tpp_model_t m;

    /* Releasing click while click-locked keeps anchor so cursor does not jump. */
    init_model_macos(&m);
    uint64_t t = 1000000000ULL;
    tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 70.0, 50.0, 0.6);
    feed(&m, t, t, &c, 1);
    tpp_model_notify_click(&m, t + dt, true);
    c = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 71.8, 50.0, 0.6);
    feed(&m, t + 2ULL * dt, t + 2ULL * dt, &c, 1);
    tpp_model_notify_click(&m, t + 3ULL * dt, false);
    tpp_model_output_t out_up = feed(&m, t + 4ULL * dt, t + 4ULL * dt, &c, 1);
    TPP_CHECK(out_up.ptr_dx_pt == 0.0 && out_up.ptr_dy_pt == 0.0);

    /* Sub-millisecond bursts accumulate to >= 1 ms instead of stalling pointer. */
    init_model_macos(&m);
    t = 2000000000ULL;
    double moved = 0.0;
    for (int k = 0; k < 120; k++) {
        uint64_t tk = t + (uint64_t)k * 400000ULL;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        c = tpp_make_contact(1, st, 40.0 + k * 0.1, 50.0, 0.6);
        tpp_model_output_t out = feed(&m, tk, tk, &c, 1);
        moved += fabs(out.ptr_dx_pt);
    }
    TPP_CHECK(moved > 20.0);

    /* Hover contacts cannot crowd out an active touch past TPP_MAX_CONTACTS. */
    init_model_macos(&m);
    t = 5000000000ULL;
    moved = 0.0;
    for (int k = 0; k < 10; k++) {
        tpp_contact_t cs[11];
        for (int h = 0; h < 10; h++) {
            cs[h] = tpp_make_contact(100 + h, TPP_CONTACT_HOVER, 5.0, 10.0 + h * 5.0, 0.5);
        }
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        cs[10] = tpp_make_contact(200, st, 110.0 + k * 1.5, 60.0, 0.6);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 11);
        moved += fabs(out.ptr_dx_pt);
    }
    TPP_CHECK(moved > 20.0);

    /* Palm-locked contact does not pair-exempt an edge finger or freeze pointer on hover. */
    init_model_macos(&m);
    t = 6000000000ULL;
    c = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 20.0, 50.0, 2.2);
    feed(&m, t, t, &c, 1);
    for (int k = 1; k < 8; k++) {
        tpp_contact_state_t st = (k == 1) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, TPP_CONTACT_TOUCHING, 20.0, 50.0, 0.8),
            tpp_make_contact(2, st, 5.0, 50.0 + k * 2.0, 0.7),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        TPP_CHECK(out.ptr_dx_pt == 0.0 && out.ptr_dy_pt == 0.0);
    }
    moved = 0.0;
    for (int k = 8; k < 18; k++) {
        tpp_contact_state_t st = (k == 8) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, TPP_CONTACT_HOVER, 50.0, 50.0, 0.8),
            tpp_make_contact(3, st, 70.0 + (k - 8) * 1.5, 50.0, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        moved += fabs(out.ptr_dx_pt);
    }
    TPP_CHECK(moved > 15.0);

    /* NaN / Inf contact coordinates and sizes are sanitized without poisoning outputs. */
    init_model_macos(&m);
    t = 10000000000ULL;
    moved = 0.0;
    for (int k = 0; k < 10; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(99, TPP_CONTACT_TOUCHING, NAN, INFINITY, NAN),
            tpp_make_contact(1, st, 70.0 + k * 1.5, 50.0, NAN),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        TPP_CHECK(isfinite(out.ptr_dx_pt) && isfinite(out.ptr_dy_pt));
        moved += fabs(out.ptr_dx_pt);
    }
    TPP_CHECK(moved > 15.0);
}

static void test_scroll_and_momentum_edge_invariants(void) {
    const uint64_t dt = 8000000ULL;
    tpp_model_t m;

    /* Stationary pause (> 80 ms) before lift suppresses momentum launch. */
    init_model_macos(&m);
    uint64_t t = 3000000000ULL;
    for (int k = 0; k < 10; k++) {
        double y = 30.0 + k * 1.5;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, y, 0.6),
            tpp_make_contact(2, st, 78.0, y, 0.6),
        };
        feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
    }
    uint64_t t_pause_lift = t + 9ULL * dt + 200000000ULL;
    tpp_model_output_t out_pl = feed(&m, t_pause_lift, t_pause_lift, NULL, 0);
    TPP_CHECK(!out_pl.in_momentum);

    /* Lifting during scroll holdoff emits TPP_MODEL_PHASE_CANCELLED. */
    init_model_macos(&m);
    t = 4000000000ULL;
    tpp_contact_t cs_mb[2] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 78.0, 40.0, 0.6),
    };
    tpp_model_output_t out_mb = feed(&m, t, t, cs_mb, 2);
    TPP_CHECK_EQ_I64(out_mb.scroll_phase, TPP_MODEL_PHASE_MAY_BEGIN);
    tpp_model_output_t out_hc = feed(&m, t + dt, t + dt, NULL, 0);
    TPP_CHECK_EQ_I64(out_hc.scroll_phase, TPP_MODEL_PHASE_CANCELLED);

    /* Scroll lockout persists across a brief hover bounce. */
    init_model_macos(&m);
    t = 7000000000ULL;
    for (int k = 0; k < 8; k++) {
        double y = 30.0 + k * 1.0;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(10, st, 60.0, y, 0.6),
            tpp_make_contact(11, st, 78.0, y, 0.6),
        };
        feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
    }
    tpp_contact_t c = tpp_make_contact(10, TPP_CONTACT_HOVER, 60.0, 38.0, 0.6);
    feed(&m, t + 8ULL * dt, t + 8ULL * dt, &c, 1);
    for (int k = 9; k < 15; k++) {
        c = tpp_make_contact(10, TPP_CONTACT_TOUCHING, 60.0 + (k - 8) * 2.0, 38.0, 0.6);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &c, 1);
        TPP_CHECK(out.ptr_dx_pt == 0.0);
    }

    /* Swapping one scroll contact ID mid-scroll re-anchors without a jump. */
    init_model_macos(&m);
    t = 8000000000ULL;
    for (int k = 0; k < 8; k++) {
        double y = 30.0 + k * 0.8;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, y, 0.6),
            tpp_make_contact(2, st, 78.0, y, 0.6),
        };
        feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
    }
    tpp_contact_t cs_swap[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 60.0, 36.4, 0.6),
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 78.0, 66.4, 0.6),
    };
    tpp_model_output_t out_swap = feed(&m, t + 8ULL * dt, t + 8ULL * dt, cs_swap, 2);
    TPP_CHECK(out_swap.scroll_dy_pt == 0.0 && out_swap.scroll_dx_pt == 0.0);

    /* Cancelling momentum before BEGAN emits TPP_MODEL_PHASE_NONE. */
    init_model_macos(&m);
    t = 9000000000ULL;
    for (int k = 0; k < 10; k++) {
        double y = 30.0 + k * 2.0;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, y, 0.6),
            tpp_make_contact(2, st, 78.0, y, 0.6),
        };
        feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
    }
    tpp_model_output_t out_launch = feed(&m, t + 10ULL * dt, t + 10ULL * dt, NULL, 0);
    TPP_CHECK(out_launch.in_momentum);
    tpp_contact_t cs_ec[2] = {
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 78.0, 40.0, 0.6),
    };
    tpp_model_output_t out_ec = feed(&m, t + 11ULL * dt, t + 11ULL * dt, cs_ec, 2);
    TPP_CHECK(!out_ec.in_momentum);
    TPP_CHECK_EQ_I64(out_ec.momentum_phase, TPP_MODEL_PHASE_NONE);

    /* Explicit tpp_model_cancel_momentum stops coasting and emits CANCELLED. */
    init_model_macos(&m);
    t = 11000000000ULL;
    TPP_CHECK(!tpp_model_in_momentum(&m));
    for (int k = 0; k < 10; k++) {
        double y = 30.0 + k * 2.0;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, y, 0.6),
            tpp_make_contact(2, st, 78.0, y, 0.6),
        };
        feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
    }
    uint64_t t_lift = t + 10ULL * dt;
    feed(&m, t_lift, t_lift, NULL, 0);
    TPP_CHECK(tpp_model_in_momentum(&m));
    tpp_model_output_t out_m = step_mom(&m, t_lift + 8333333ULL);
    TPP_CHECK_EQ_I64(out_m.momentum_phase, TPP_MODEL_PHASE_BEGAN);
    tpp_model_output_t out_c;
    tpp_model_cancel_momentum(&m, t_lift + 8333333ULL, TPP_SCROLL_STOP_CANCELLED, &out_c);
    TPP_CHECK(!tpp_model_in_momentum(&m));
    TPP_CHECK_EQ_I64(out_c.momentum_phase, TPP_MODEL_PHASE_CANCELLED);
    tpp_model_output_t out_after = step_mom(&m, t_lift + 16666666ULL);
    TPP_CHECK(!out_after.in_momentum && out_after.scroll_dy_pt == 0.0);
}

static void measure_pointer_steady(const tpp_params_t *params,
                                   double speed_mm_s,
                                   double *out_speed_pt_s,
                                   double *eff_gain) {
    tpp_model_t m;
    tpp_model_init(&m, 156.0, 96.0, true, params);

    const uint64_t dt_ns = 2000000ULL;
    const double dt_s = 0.002;
    const uint64_t t0 = 1000000000ULL;
    int nonzero_frames = 0;
    double last_dx = 0.0;

    for (int k = 0; k < 200; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        double x = 20.0 + (double)k * speed_mm_s * dt_s;
        tpp_contact_t c = tpp_make_contact(1, st, x, 50.0, 0.6);
        tpp_model_output_t out = feed(&m, t0 + (uint64_t)k * dt_ns, t0 + (uint64_t)k * dt_ns, &c, 1);
        if (out.ptr_dx_pt > 0.0) {
            last_dx = out.ptr_dx_pt;
            nonzero_frames++;
            if (nonzero_frames >= 5) break;
        }
    }

    TPP_CHECK(nonzero_frames >= 5);
    *out_speed_pt_s = last_dx / dt_s;
    *eff_gain = last_dx / (speed_mm_s * dt_s);
}

static void test_curve_continuity_and_caps(void) {
    tpp_params_t unmasked;
    TPP_CHECK(tpp_params_default(&unmasked, sizeof(unmasked)));
    /* Disable side palm margin so high-speed strokes can run past pad width cleanly. */
    unmasked.palm.edge_x_mm = 0.0;
    unmasked.ptr.curve.max_gain = 200.0;

    double speed_tlin = (unmasked.ptr.curve.tlin * 25.4) / unmasked.ptr.curve.x_scale;
    double speed_troot = (unmasked.ptr.curve.troot * 25.4) / unmasked.ptr.curve.x_scale;
    const double eps = 0.05;

    const double speeds[15] = {
        20.0,
        100.0,
        250.0,
        400.0,
        speed_tlin - eps,
        speed_tlin,
        speed_tlin + eps,
        650.0,
        900.0,
        speed_troot - eps,
        speed_troot,
        speed_troot + eps,
        1500.0,
        2000.0,
        3000.0,
    };

    double out_speeds[15];
    double gains[15];
    for (int i = 0; i < 15; i++) {
        measure_pointer_steady(&unmasked, speeds[i], &out_speeds[i], &gains[i]);
        TPP_CHECK(isfinite(out_speeds[i]) && isfinite(gains[i]));
        if (i > 0) {
            TPP_CHECK(out_speeds[i] > out_speeds[i - 1]);
        }
    }

    /* C^0 continuity across tlin and troot joins. */
    TPP_CHECK_NEAR(gains[6], gains[4], 0.02);
    TPP_CHECK_NEAR(gains[11], gains[9], 0.02);

    /* Sub-linear sqrt taper above troot lowers incremental slope and decays gain at high speed. */
    double linear_slope = (out_speeds[9] - out_speeds[7]) / (speeds[9] - speeds[7]);
    double root_slope = (out_speeds[12] - out_speeds[10]) / (speeds[12] - speeds[10]);
    TPP_CHECK(root_slope < linear_slope);
    TPP_CHECK(gains[13] < gains[12]);
    TPP_CHECK(gains[14] < gains[13]);
    TPP_CHECK(gains[13] < gains[10]);

    /* Default max_gain = 40.0 keeps gain finite and bounded within [base, max_gain]. */
    tpp_params_t clamped;
    TPP_CHECK(tpp_params_default(&clamped, sizeof(clamped)));
    clamped.palm.edge_x_mm = 0.0;
    double base_gain = (clamped.ptr.curve.out_dpi / 25.4) * clamped.ptr.curve.lin;
    for (int i = 0; i < 15; i++) {
        double out_v = 0.0;
        double gain = 0.0;
        measure_pointer_steady(&clamped, speeds[i], &out_v, &gain);
        TPP_CHECK(isfinite(out_v) && isfinite(gain));
        TPP_CHECK(gain >= base_gain - 1e-6);
        TPP_CHECK(gain <= clamped.ptr.curve.max_gain + 1e-6);
        if (speeds[i] >= 1500.0) {
            TPP_CHECK_NEAR(gain, clamped.ptr.curve.max_gain, 1e-6);
        }
    }
}

static tpp_model_output_t run_angled_flick(double vx_mm_s, double vy_mm_s, tpp_model_output_t *first_step_out) {
    tpp_model_t m;
    init_model_macos(&m);
    const uint64_t dt = 8000000ULL;
    const double dt_s = 0.008;
    const uint64_t t0 = 1000000000ULL;

    for (int k = 0; k < 10; k++) {
        double x = 50.0 + (double)k * vx_mm_s * dt_s;
        double y = 25.0 + (double)k * vy_mm_s * dt_s;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, x, y, 0.6),
            tpp_make_contact(2, st, x + 18.0, y, 0.6),
        };
        feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cs, 2);
    }

    uint64_t t_lift = t0 + 10ULL * dt;
    tpp_model_output_t out_lift = feed(&m, t_lift, t_lift, NULL, 0);
    if (first_step_out) {
        *first_step_out = step_mom(&m, t_lift + 16000000ULL);
    }
    return out_lift;
}

static double run_peel_flick(bool add_tail_frame, double tail_size, double tail_dy_mm) {
    tpp_model_t m;
    init_model_macos(&m);
    const uint64_t dt = 8000000ULL;
    const uint64_t t0 = 2000000000ULL;
    double y = 20.0;

    for (int k = 0; k < 12; k++) {
        y = 20.0 + (double)k * 1.5;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, y, 0.6),
            tpp_make_contact(2, st, 78.0, y, 0.6),
        };
        feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cs, 2);
    }

    int lift_k = 12;
    if (add_tail_frame) {
        tpp_contact_t cs_tail[2] = {
            tpp_make_contact(1, TPP_CONTACT_TOUCHING, 60.0, y + tail_dy_mm, 0.6),
            tpp_make_contact(2, TPP_CONTACT_TOUCHING, 78.0, y + tail_dy_mm, tail_size),
        };
        feed(&m, t0 + 12ULL * dt, t0 + 12ULL * dt, cs_tail, 2);
        lift_k = 13;
    }

    tpp_model_output_t out_lift = feed(&m, t0 + (uint64_t)lift_k * dt,
                                       t0 + (uint64_t)lift_k * dt, NULL, 0);
    return out_lift.momentum_speed_pt_s;
}

static void run_decel_cap_coast(double decel_max_pt_s2,
                                double *launch_v_out,
                                double *speed_after_window_out,
                                double *coast_dist_out) {
    tpp_params_t params;
    TPP_CHECK(tpp_params_default(&params, sizeof(params)));
    params.momentum.decel_max_pt_s2 = decel_max_pt_s2;

    tpp_model_t m;
    tpp_model_init(&m, 156.0, 96.0, true, &params);
    const uint64_t dt = 8000000ULL;
    const uint64_t t0 = 3000000000ULL;

    for (int k = 0; k < 10; k++) {
        double y = 15.0 + (double)k * 4.0;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, y, 0.6),
            tpp_make_contact(2, st, 78.0, y, 0.6),
        };
        feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cs, 2);
    }

    uint64_t t_lift = t0 + 10ULL * dt;
    tpp_model_output_t out_lift = feed(&m, t_lift, t_lift, NULL, 0);
    *launch_v_out = out_lift.momentum_speed_pt_s;

    double total_dist = 0.0;
    double speed_after = 0.0;
    /* Step past the 50 ms launch ramp, then measure a 50 ms coast window and full distance. */
    uint64_t now_ns = t_lift;
    const uint64_t step_ns = 10000000ULL;
    for (int step = 1; step <= 400; step++) {
        now_ns += step_ns;
        tpp_model_output_t out = step_mom(&m, now_ns);
        total_dist += fabs(out.scroll_dy_pt);
        if (step == 10) {
            speed_after = out.momentum_speed_pt_s;
        }
        if (!out.in_momentum) break;
    }

    *speed_after_window_out = speed_after;
    *coast_dist_out = total_dist;
}

static void test_momentum_axis_lock_peel_and_caps(void) {
    /* Axis lock: near-vertical flick zeroes horizontal momentum; steeper diagonal keeps both axes. */
    tpp_model_output_t step_locked;
    tpp_model_output_t lift_locked = run_angled_flick(30.0, 180.0, &step_locked);
    TPP_CHECK(lift_locked.in_momentum);
    TPP_CHECK(step_locked.scroll_dx_pt == 0.0);
    TPP_CHECK(fabs(step_locked.scroll_dy_pt) > 0.0);

    tpp_model_output_t step_diag;
    tpp_model_output_t lift_diag = run_angled_flick(100.0, 180.0, &step_diag);
    TPP_CHECK(lift_diag.in_momentum);
    TPP_CHECK(fabs(step_diag.scroll_dx_pt) > 0.0);
    TPP_CHECK(fabs(step_diag.scroll_dy_pt) > 0.0);

    /* Peel-off guard: shrinking a finger below peel_min_size (0.18) preserves pre-peel speed. */
    double base_v = run_peel_flick(false, 0.6, 0.0);
    double peel_back_v = run_peel_flick(true, 0.12, -1.0);
    double normal_back_v = run_peel_flick(true, 0.60, -1.0);
    double peel_slow_v = run_peel_flick(true, 0.12, 0.2);
    double normal_slow_v = run_peel_flick(true, 0.60, 0.2);

    TPP_CHECK(base_v > 1000.0);
    TPP_CHECK_NEAR(peel_back_v, base_v, 1e-6);
    TPP_CHECK_NEAR(peel_slow_v, base_v, 1e-6);
    TPP_CHECK(normal_back_v < peel_back_v * 0.80);
    TPP_CHECK(normal_slow_v < peel_slow_v * 0.90);

    /* Speed cap: extreme flick clamps momentum_speed_pt_s to momentum.max_speed_pt_s. */
    tpp_params_t default_params;
    TPP_CHECK(tpp_params_default(&default_params, sizeof(default_params)));
    tpp_model_t m;
    tpp_model_init(&m, 156.0, 96.0, true, &default_params);
    const uint64_t dt = 8000000ULL;
    const uint64_t t0 = 4000000000ULL;
    for (int k = 0; k < 10; k++) {
        double y = 30.0 + (double)k * 32.0;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, y, 0.6),
            tpp_make_contact(2, st, 78.0, y, 0.6),
        };
        feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cs, 2);
    }
    tpp_model_output_t out_fast_lift = feed(&m, t0 + 10ULL * dt, t0 + 10ULL * dt, NULL, 0);
    TPP_CHECK(out_fast_lift.in_momentum);
    TPP_CHECK(out_fast_lift.momentum_speed_pt_s <= default_params.momentum.max_speed_pt_s + 1e-9);
    TPP_CHECK_NEAR(out_fast_lift.momentum_speed_pt_s, default_params.momentum.max_speed_pt_s, 1e-6);

    /* Deceleration cap: lower decel_max_pt_s2 slows initial speed drop and extends coast distance. */
    double launch_default = 0.0, speed_default = 0.0, dist_default = 0.0;
    double launch_capped = 0.0, speed_capped = 0.0, dist_capped = 0.0;
    run_decel_cap_coast(default_params.momentum.decel_max_pt_s2,
                        &launch_default, &speed_default, &dist_default);
    run_decel_cap_coast(5000.0,
                        &launch_capped, &speed_capped, &dist_capped);

    TPP_CHECK(launch_default > 4000.0);
    TPP_CHECK_NEAR(launch_capped, launch_default, 1e-6);
    TPP_CHECK(speed_capped > speed_default);
    TPP_CHECK((launch_capped - speed_capped) / 0.050 <= 5000.0 + 1.0);
    TPP_CHECK(dist_capped > dist_default * 1.3);
}

/* ============================================================================
 * Part 2: Synthetic multi-rate invariance checks
 * ============================================================================ */

typedef struct {
    double active_scroll;
    double launch_v;
    double mom_scroll;
} synth_flick_result_t;

static synth_flick_result_t synth_flick(double sensor_hz, double display_hz, bool vrr) {
    uint64_t rng = 7ULL;
    tpp_model_t m;
    init_model_macos(&m);

    const double dur_s = 0.120;
    const double v_mm_s = 180.0;
    uint64_t dt_ns = (uint64_t)llround(1e9 / sensor_hz);
    uint64_t t = 1000000000ULL;
    int n_steps = (int)llround(dur_s * sensor_hz);
    double act = 0.0;

    for (int k = 0; k <= n_steps; k++) {
        double y = 20.0 + v_mm_s * ((double)k / sensor_hz);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, y, 0.6),
            tpp_make_contact(2, st, 78.0, y, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt_ns, t + (uint64_t)k * dt_ns, cs, 2);
        act += fabs(out.scroll_dy_pt);
    }

    uint64_t t_lift = t + (uint64_t)(n_steps + 1) * dt_ns;
    tpp_model_output_t out_l = feed(&m, t_lift, t_lift, NULL, 0);

    double mom = 0.0;
    uint64_t now_ns = t_lift;
    for (int step = 0; step < 1000; step++) {
        uint64_t dt_d = vrr
            ? (uint64_t)(1e9 / rng_uniform(&rng, 48.0, 144.0))
            : (uint64_t)llround(1e9 / display_hz);
        now_ns += dt_d;
        tpp_model_output_t out = step_mom(&m, now_ns);
        mom += fabs(out.scroll_dy_pt);
        if (!out.in_momentum) break;
    }

    synth_flick_result_t r = { act, out_l.momentum_speed_pt_s, mom };
    return r;
}

static double synth_pointer(double sensor_hz) {
    tpp_model_t m;
    init_model_macos(&m);

    const double dur_s = 0.200;
    const double v_mm_s = 120.0;
    uint64_t dt_ns = (uint64_t)llround(1e9 / sensor_hz);
    uint64_t t = 1000000000ULL;
    int n_steps = (int)llround(dur_s * sensor_hz);
    double tot = 0.0;

    for (int k = 0; k <= n_steps; k++) {
        double x = 40.0 + v_mm_s * ((double)k / sensor_hz);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, x, 50.0, 0.6);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt_ns, t + (uint64_t)k * dt_ns, &c, 1);
        tot += fabs(out.ptr_dx_pt);
    }
    return tot;
}

static void test_synthetic_rate_invariance(void) {
    synth_flick_result_t base = synth_flick(125.0, 120.0, false);
    double bp = synth_pointer(125.0);

    const double sensor_rates[6] = { 40.0, 60.0, 90.0, 125.0, 144.0, 240.0 };
    for (int i = 0; i < 6; i++) {
        synth_flick_result_t r = synth_flick(sensor_rates[i], 120.0, false);
        double p = synth_pointer(sensor_rates[i]);
        TPP_CHECK_NEAR(r.launch_v / base.launch_v, 1.0, 0.005);
        TPP_CHECK_NEAR(r.mom_scroll / base.mom_scroll, 1.0, 0.005);
        TPP_CHECK_NEAR(p / bp, 1.0, 0.055);
    }

    const struct {
        double hz;
        bool vrr;
    } display_modes[6] = {
        { 60.0, false },
        { 90.0, false },
        { 120.0, false },
        { 144.0, false },
        { 240.0, false },
        { 120.0, true },
    };
    for (int i = 0; i < 6; i++) {
        synth_flick_result_t r = synth_flick(125.0, display_modes[i].hz, display_modes[i].vrr);
        double drift_pct = fabs(r.mom_scroll / base.mom_scroll - 1.0) * 100.0;
        TPP_CHECK(drift_pct < 0.5);
    }
}

static void test_params_validate(void) {
    tpp_params_t p;
    memset(&p, 0xA5, sizeof(p));
    TPP_CHECK(!tpp_params_default(NULL, sizeof(p)));
    TPP_CHECK(!tpp_params_default(&p, 0));
    TPP_CHECK(!tpp_params_default(&p, sizeof(p) - 1));
    TPP_CHECK(((const unsigned char *)&p)[0] == 0xA5);

    TPP_CHECK(tpp_params_default(&p, sizeof(p)));
    TPP_CHECK(!p.scroll.quantize_integers);
    TPP_CHECK(tpp_params_validate(&p, sizeof(p)));
    TPP_CHECK(!tpp_params_validate(NULL, sizeof(p)));
    TPP_CHECK(!tpp_params_validate(&p, 0));
    TPP_CHECK(!tpp_params_validate(&p, sizeof(p) - 1));

    /* Disable sentinels are valid. */
    tpp_params_t ok = p;
    ok.momentum.tau_tail_s = 0.0;
    ok.momentum.decel_max_pt_s2 = 0.0;
    ok.momentum.ramp_start_max = 0.0;
    ok.momentum.stop_pt_s = 0.0;
    ok.palm.edge_x_mm = 0.0;
    ok.smooth.min_step_mm = 0.0;
    ok.smooth.min_cutoff_hz = 0.0;
    ok.smooth.cutoff_slope = 0.0;
    TPP_CHECK(tpp_params_validate(&ok, sizeof(ok)));

    /* NaN / Inf rejected. */
    tpp_params_t bad = p;
    bad.palm.edge_x_mm = NAN;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.ptr.click_breakout_mm = INFINITY;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    /* Strictly positive bounds. */
    bad = p;
    bad.momentum.tau_s = 0.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.momentum.tau_s = -0.1;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.momentum.max_speed_pt_s = 0.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    /* Curve bounds. */
    bad = p;
    bad.ptr.curve.x_scale = 0.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.scroll.curve.out_dpi = -1.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.momentum.curve.lin = -0.1;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.ptr.curve.troot = bad.ptr.curve.tlin - 0.1;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.ptr.curve.max_gain = ((bad.ptr.curve.out_dpi / 25.4) * bad.ptr.curve.lin) - 0.01;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    /* Inverted speed / time / cap ranges and negative margins. */
    bad = p;
    bad.ptr.touchdown_speed_hi_mm_s = bad.ptr.touchdown_speed_lo_mm_s - 1.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.momentum.launch_slow_t_hi_s = bad.momentum.launch_slow_t_lo_s - 0.01;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.momentum.tau_speed_hi_pt_s = bad.momentum.tau_speed_lo_pt_s - 1.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.momentum.ramp_start_max = bad.momentum.ramp_start - 0.05;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.scroll.holdoff_s = -0.001;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    /* Per-contact quantization smoothing parameters must be finite and non-negative. */
    const double invalid_vals[3] = { -0.001, NAN, INFINITY };
    for (int i = 0; i < 3; i++) {
        bad = p;
        bad.smooth.min_step_mm = invalid_vals[i];
        TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

        bad = p;
        bad.smooth.min_cutoff_hz = invalid_vals[i];
        TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

        bad = p;
        bad.smooth.cutoff_slope = invalid_vals[i];
        TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));
    }

    /* Pinch parameters require positive thresholds and non-negative max_touchdown_span_mm. */
    bad = p;
    bad.pinch.min_span_mm = 0.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.pinch.max_touchdown_span_mm = -1.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.pinch.distance_mm = 0.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.pinch.rotate_deg = 0.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.pinch.rotate_arc_mm = 0.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    bad = p;
    bad.pinch.scroll_rel_ratio = 0.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    /* Friction parameters require positive velocity_ema_s, gain in [0, 1], and non-negative mm bounds. */
    tpp_params_t zero_bounds = p;
    zero_bounds.friction.feedforward_gain = 0.0;
    zero_bounds.friction.max_lead_mm = 0.0;
    zero_bounds.friction.reversal_snap_mm = 0.0;
    TPP_CHECK(tpp_params_validate(&zero_bounds, sizeof(zero_bounds)));

    bad = p;
    bad.friction.velocity_ema_s = 0.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    for (int i = 0; i < 3; i++) {
        bad = p;
        bad.friction.velocity_ema_s = invalid_vals[i];
        TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

        bad = p;
        bad.friction.feedforward_gain = invalid_vals[i];
        TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

        bad = p;
        bad.friction.max_lead_mm = invalid_vals[i];
        TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

        bad = p;
        bad.friction.reversal_snap_mm = invalid_vals[i];
        TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));
    }
    bad = p;
    bad.friction.feedforward_gain = 1.001;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));
}

static double run_pointer_sweep(tpp_accel_profile_t profile, double speed_mm_s) {
    tpp_model_t m;
    init_model_macos(&m);
    tpp_model_set_accel_profile(&m, profile);

    const uint64_t dt_ns = 8000000ULL;
    const double dt_s = 0.008;
    const double travel_mm = 30.0;
    uint64_t t = 100000000ULL;

    /* Unlock pointer tracking cleanly before measuring fixed-distance travel. */
    double x = 40.0;
    for (int k = 0; k < 5; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        x += 0.4;
        tpp_contact_t c = tpp_make_contact(1, st, x, 45.0, 0.6);
        feed(&m, t, t, &c, 1);
        t += dt_ns;
    }

    int steps = (int)llround(travel_mm / (speed_mm_s * dt_s));
    double step_mm = travel_mm / (double)steps;
    double total_dx = 0.0;
    for (int k = 0; k < steps; k++) {
        x += step_mm;
        tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_TOUCHING, x, 45.0, 0.6);
        tpp_model_output_t out = feed(&m, t, t, &c, 1);
        total_dx += out.ptr_dx_pt;
        t += dt_ns;
    }
    return total_dx;
}

static void test_flat_pointer_acceleration(void) {
    double adapt_slow = run_pointer_sweep(TPP_ACCEL_ADAPTIVE, 40.0);
    double adapt_fast = run_pointer_sweep(TPP_ACCEL_ADAPTIVE, 240.0);
    TPP_CHECK(adapt_fast > adapt_slow * 1.8);

    double flat_slow = run_pointer_sweep(TPP_ACCEL_FLAT, 40.0);
    double flat_fast = run_pointer_sweep(TPP_ACCEL_FLAT, 240.0);
    double expected_pt = 30.0 * (95.5 / 25.4) * 0.94;
    TPP_CHECK_NEAR(flat_slow, expected_pt, 1.5);
    TPP_CHECK_NEAR(flat_fast, expected_pt, 1.5);
    TPP_CHECK_NEAR(flat_slow, flat_fast, 0.5);
}

static double run_edge_scroll_flick(double sensor_hz) {
    tpp_model_t m;
    init_model_macos(&m);
    m.params.scroll.quantize_integers = false;
    tpp_model_set_scroll_method(&m, TPP_SCROLL_EDGE);

    const uint64_t dt_ns = (uint64_t)llround(1e9 / sensor_hz);
    const double dur_s = 0.14;
    const double v_mm_s = 180.0;
    int steps = (int)llround(dur_s * sensor_hz);
    uint64_t t = 500000000ULL;
    double active_dy = 0.0;

    for (int k = 0; k <= steps; k++) {
        double y = 20.0 + v_mm_s * ((double)k / sensor_hz);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        /* x = 152 mm on 156 mm pad is inside both right-edge scroll (7 mm) and palm.edge_x_mm (12 mm). */
        tpp_contact_t c = tpp_make_contact(1, st, 152.0, y, 0.6);
        tpp_model_output_t out = feed(&m, t, t, &c, 1);
        TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);
        TPP_CHECK_NEAR(out.ptr_dy_pt, 0.0, 1e-9);
        TPP_CHECK_NEAR(out.scroll_dx_pt, 0.0, 1e-9);
        active_dy += fabs(out.scroll_dy_pt);
        t += dt_ns;
    }

    tpp_model_output_t lift = feed(&m, t, t, NULL, 0);
    TPP_CHECK(lift.in_momentum);

    double mom_dy = 0.0;
    for (int f = 0; f < 180; f++) {
        t += 8333333ULL;
        tpp_model_output_t mout = step_mom(&m, t);
        TPP_CHECK_NEAR(mout.scroll_dx_pt, 0.0, 1e-9);
        mom_dy += fabs(mout.scroll_dy_pt);
        if (!mout.in_momentum) break;
    }
    TPP_CHECK(active_dy > 30.0);
    TPP_CHECK(mom_dy > 30.0);
    return active_dy + mom_dy;
}

static void test_scroll_methods_edge_and_none_and_rate_invariance(void) {
    /* 1. TPP_SCROLL_NONE suppresses 2-finger scroll while preserving eligible_fingers == 2. */
    tpp_model_t m;
    init_model_macos(&m);
    tpp_model_set_scroll_method(&m, TPP_SCROLL_NONE);
    uint64_t t = 1000000000ULL;
    const uint64_t dt = 8000000ULL;
    for (int k = 0; k < 12; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, 30.0 + k * 1.2, 0.6),
            tpp_make_contact(2, st, 78.0, 30.0 + k * 1.2, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        TPP_CHECK_NEAR(out.scroll_dx_pt, 0.0, 1e-9);
        TPP_CHECK_NEAR(out.scroll_dy_pt, 0.0, 1e-9);
        TPP_CHECK_EQ_I64(m.eligible_fingers, 2);
    }

    /* 2. TPP_SCROLL_EDGE: 60 Hz vs 240 Hz edge-scroll distance invariance within 3%. */
    double total_60 = run_edge_scroll_flick(60.0);
    double total_240 = run_edge_scroll_flick(240.0);
    double ratio = total_60 / total_240;
    TPP_CHECK(ratio > 0.97 && ratio < 1.03);

    /* 3. TPP_SCROLL_EDGE inward escape before unlocking scroll becomes normal pointer tracking. */
    init_model_macos(&m);
    tpp_model_set_scroll_method(&m, TPP_SCROLL_EDGE);
    double ptr_moved = 0.0;
    for (int k = 0; k < 16; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(5, st, 152.0 - k * 1.6, 45.0, 0.6);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &c, 1);
        TPP_CHECK_NEAR(out.scroll_dy_pt, 0.0, 1e-9);
        ptr_moved += fabs(out.ptr_dx_pt);
    }
    TPP_CHECK(ptr_moved > 20.0);

    /* 4. Two-finger drag under TPP_SCROLL_EDGE produces zero scroll and keeps eligible_fingers == 2. */
    init_model_macos(&m);
    tpp_model_set_scroll_method(&m, TPP_SCROLL_EDGE);
    for (int k = 0; k < 10; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(7, st, 60.0, 30.0 + k * 1.2, 0.6),
            tpp_make_contact(8, st, 78.0, 30.0 + k * 1.2, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        TPP_CHECK_NEAR(out.scroll_dy_pt, 0.0, 1e-9);
        TPP_CHECK_EQ_I64(m.eligible_fingers, 2);
    }

    /* 5. Edge-scroll BreakTouch emits a vertical-only final step, and a 15 ms lift bounce
     *    preserves coasting momentum.
     */
    init_model_macos(&m);
    m.params.scroll.quantize_integers = false;
    tpp_model_set_scroll_method(&m, TPP_SCROLL_EDGE);
    uint64_t t_edge = 1500000000ULL;
    double last_y = 20.0;
    for (int k = 0; k < 14; k++) {
        last_y = 20.0 + k * 1.6;
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(9, st, 152.0, last_y, 0.6);
        feed(&m, t_edge + (uint64_t)k * dt, t_edge + (uint64_t)k * dt, &c, 1);
    }
    uint64_t t_break = t_edge + 14ULL * dt;
    tpp_contact_t c_break = tpp_make_contact(9, TPP_CONTACT_BREAK_TOUCH, 152.0, last_y + 2.0, 0.6);
    tpp_model_output_t out_break = feed(&m, t_break, t_break, &c_break, 1);
    TPP_CHECK_EQ_I64(out_break.scroll_phase, TPP_MODEL_PHASE_ENDED);
    TPP_CHECK_NEAR(out_break.scroll_dx_pt, 0.0, 1e-9);
    TPP_CHECK(fabs(out_break.scroll_dy_pt) > 0.5);
    TPP_CHECK(out_break.in_momentum);

    tpp_contact_t bounce = tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 152.0, 42.0, 0.6);
    tpp_model_output_t out_bounce = feed(&m, t_break + 15000000ULL, t_break + 15000000ULL, &bounce, 1);
    TPP_CHECK(out_bounce.in_momentum);
    tpp_model_output_t out_bounce_lift = feed(&m, t_break + 23000000ULL, t_break + 23000000ULL, NULL, 0);
    TPP_CHECK(out_bounce_lift.in_momentum);
    tpp_model_output_t out_mom = step_mom(&m, t_break + 33000000ULL);
    TPP_CHECK(out_mom.in_momentum);
    TPP_CHECK_NEAR(out_mom.scroll_dx_pt, 0.0, 1e-9);
    TPP_CHECK(fabs(out_mom.scroll_dy_pt) > 0.5);

    /* 6. Unpaired right-edge contact 52 mm from an active finger does not freeze pointer tracking. */
    init_model_macos(&m);
    tpp_model_set_scroll_method(&m, TPP_SCROLL_EDGE);
    double unpaired_ptr_dx = 0.0;
    for (int k = 0; k < 14; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(11, st, 152.0, 45.0, 0.6),
            tpp_make_contact(12, st, 100.0 - k * 1.4, 45.0, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        unpaired_ptr_dx += fabs(out.ptr_dx_pt);
    }
    TPP_CHECK(unpaired_ptr_dx > 20.0);
}

static void test_resting_thumb_and_bottom_button_areas(void) {
    tpp_model_t m;
    const uint64_t dt = 8000000ULL;
    uint64_t t = 2000000000ULL;

    /* 1. Resting thumb lands before upper index finger, promotes to THUMB once index lands,
     *    prevents 2-finger scroll, and stays THUMB after index lifts.
     */
    init_model_macos(&m);
    for (int k = 0; k < 2; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t thumb_first = tpp_make_contact(1, st, 50.0, 5.0, 0.8);
        feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &thumb_first, 1);
    }
    double ptr_dx = 0.0;
    for (int k = 2; k < 16; k++) {
        tpp_contact_state_t idx_st = (k == 2) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, TPP_CONTACT_TOUCHING, 50.0, 5.0, 0.8),
            tpp_make_contact(2, idx_st, 70.0 + (k - 2) * 1.4, 45.0, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        TPP_CHECK_EQ_I64(m.eligible_fingers, 1);
        TPP_CHECK(!tpp_model_contact_is_tap_eligible(&m, 1));
        TPP_CHECK(tpp_model_contact_is_not_palm_locked(&m, 1));
        TPP_CHECK(tpp_model_contact_is_tap_eligible(&m, 2));
        TPP_CHECK_NEAR(out.scroll_dy_pt, 0.0, 1e-9);
        ptr_dx += out.ptr_dx_pt;
    }
    TPP_CHECK(ptr_dx > 30.0);

    /* Lifting index finger while thumb stays resting at bottom does not jump pointer. */
    for (int k = 16; k < 20; k++) {
        tpp_contact_t thumb = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 50.5, 5.0, 0.8);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &thumb, 1);
        TPP_CHECK_EQ_I64(m.eligible_fingers, 0);
        TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);
    }

    /* 2. Bottom softbutton suppression (BUTTON_AREAS): jiggling in bottom strip emits zero motion,
     *    moving upward escapes to pointer tracking, and dragging back down stays active.
     */
    init_model_macos(&m);
    tpp_model_set_bottom_button_areas(&m, true);
    for (int k = 0; k < 8; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(10, st, 100.0 + k * 0.8, 5.0, 0.6);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &c, 1);
        TPP_CHECK_EQ_I64(m.eligible_fingers, 0);
        TPP_CHECK(tpp_model_contact_is_not_palm_locked(&m, 10));
        TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);
    }

    double escaped_dy = 0.0;
    for (int k = 8; k < 22; k++) {
        tpp_contact_t c = tpp_make_contact(10, TPP_CONTACT_TOUCHING, 106.0, 11.0 + (k - 8) * 1.4, 0.6);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &c, 1);
        escaped_dy += fabs(out.ptr_dy_pt);
    }
    TPP_CHECK(escaped_dy > 20.0);

    double return_in_strip_dy = 0.0;
    for (int k = 22; k < 36; k++) {
        double y = 27.8 - (k - 22) * 1.8;
        tpp_contact_t c = tpp_make_contact(10, TPP_CONTACT_TOUCHING, 106.0, y, 0.6);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &c, 1);
        TPP_CHECK_EQ_I64(m.eligible_fingers, 1);
        if (y <= 10.0) {
            return_in_strip_dy += fabs(out.ptr_dy_pt);
        }
    }
    TPP_CHECK(return_in_strip_dy > 5.0);

    /* 3. Bottom-strip hover does not freeze pointer tracking (including y = 15 mm under BUTTON_AREAS),
     *    and hover positions above the strip or drifting > 4 mm do not bypass touchdown origin.
     */
    init_model_macos(&m);
    tpp_model_set_bottom_button_areas(&m, true);
    double hover_ptr_dx = 0.0;
    for (int k = 0; k < 12; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(20, st, 60.0 + k * 1.4, 15.0, 0.6),
            tpp_make_contact(21, TPP_CONTACT_HOVER, 65.0, 5.0, 0.7),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        hover_ptr_dx += out.ptr_dx_pt;
    }
    TPP_CHECK(hover_ptr_dx > 20.0);

    init_model_macos(&m);
    tpp_model_set_bottom_button_areas(&m, true);
    tpp_contact_t hover_high = tpp_make_contact(22, TPP_CONTACT_START_IN_RANGE, 60.0, 25.0, 0.6);
    feed(&m, t, t, &hover_high, 1);
    for (int k = 1; k < 8; k++) {
        tpp_contact_state_t st = (k == 1) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(22, st, 60.0 + k * 0.8, 5.0, 0.6);
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, &c, 1);
        TPP_CHECK_EQ_I64(m.eligible_fingers, 0);
        TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);
    }

    init_model_macos(&m);
    tpp_contact_t hover_drift[2] = {
        tpp_make_contact(23, TPP_CONTACT_START_IN_RANGE, 42.0, 5.0, 0.8),
        tpp_make_contact(24, TPP_CONTACT_MAKE_TOUCH, 70.0, 45.0, 0.6),
    };
    feed(&m, t, t, hover_drift, 2);
    for (int k = 1; k < 8; k++) {
        tpp_contact_state_t st = (k == 1) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(23, st, 49.0, 5.0, 0.8),
            tpp_make_contact(24, TPP_CONTACT_TOUCHING, 70.0 + k * 1.4, 45.0, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        TPP_CHECK_EQ_I64(m.eligible_fingers, 1);
        TPP_CHECK_NEAR(out.scroll_dy_pt, 0.0, 1e-9);
    }

    /* 4. Resting thumb within pair_exempt_mm does not block right-edge scroll. */
    init_model_macos(&m);
    tpp_model_set_scroll_method(&m, TPP_SCROLL_EDGE);
    double thumb_edge_scroll = 0.0;
    for (int k = 0; k < 14; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(30, st, 152.0, 25.0 + k * 1.4, 0.6),
            tpp_make_contact(31, st, 130.0, 5.0, 0.8),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        thumb_edge_scroll += fabs(out.scroll_dy_pt);
    }
    TPP_CHECK(thumb_edge_scroll > 20.0);

    /* 5. Left-bezel palm does not trigger resting-thumb suppression on a bottom finger. */
    init_model_macos(&m);
    double bottom_with_palm_dx = 0.0;
    for (int k = 0; k < 12; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(40, st, 3.0, 45.0, 0.8),
            tpp_make_contact(41, st, 60.0 + k * 1.4, 5.0, 0.6),
        };
        tpp_model_output_t out = feed(&m, t + (uint64_t)k * dt, t + (uint64_t)k * dt, cs, 2);
        TPP_CHECK_EQ_I64(m.eligible_fingers, 1);
        bottom_with_palm_dx += out.ptr_dx_pt;
    }
    TPP_CHECK(bottom_with_palm_dx > 20.0);
}

static double run_multifinger_drag_stroke(double sensor_hz,
                                          tpp_accel_profile_t profile,
                                          tpp_multifinger_drag_t mode) {
    tpp_model_t m;
    init_model_macos(&m);
    tpp_model_set_accel_profile(&m, profile);
    tpp_model_set_multifinger_drag(&m, mode, 0.500, false);

    uint64_t dt_ns = (uint64_t)llround(1e9 / sensor_hz);
    uint64_t t0 = 1000000000ULL;
    int n_fingers = (mode == TPP_MULTIFINGER_DRAG_4_FINGERS) ? 4 : 3;
    int arm_steps = (int)llround(0.050 * sensor_hz);
    int track_steps = (int)llround(0.250 * sensor_hz);
    double total_dx = 0.0;
    bool saw_begin = false;

    /* Arm phase (50 ms, 3 mm) brings both 60 Hz and 240 Hz cleanly into ACTIVE, then measure
     * 250 ms of steady 120 mm/s tracking to isolate tracking rate invariance from arming jitter.
     */
    for (int k = 0; k <= arm_steps + track_steps; k++) {
        uint64_t ts = t0 + (uint64_t)k * dt_ns;
        double elapsed_s = (double)k / sensor_hz;
        double shift_x = (k <= arm_steps)
            ? (60.0 * elapsed_s)
            : (60.0 * ((double)arm_steps / sensor_hz) +
               120.0 * ((double)(k - arm_steps) / sensor_hz));
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[4];
        for (int f = 0; f < n_fingers; f++) {
            cs[f] = tpp_make_contact(10 + f, st, 25.0 + f * 15.0 + shift_x, 45.0, 0.6);
        }
        tpp_model_output_t out = feed(&m, ts, ts, cs, n_fingers);
        if (out.multifinger_drag_event == TPP_MULTIFINGER_DRAG_EVENT_BEGIN) {
            saw_begin = true;
        }
        TPP_CHECK_EQ_I64(out.gesture_fingers, 0);
        TPP_CHECK_NEAR(out.scroll_dy_pt, 0.0, 1e-9);
        if (k > arm_steps) {
            total_dx += out.ptr_dx_pt;
        }
    }
    TPP_CHECK(saw_begin);
    return total_dx;
}

static void test_multifinger_drag_physics_and_rate_invariance(void) {
    const uint64_t dt = 8000000ULL;
    const uint64_t t0 = 1000000000ULL;
    tpp_model_t m;

    /* 1. Arming requires both 20 ms holdoff and 1.8 mm travel, then 3 -> 2 with span > 65 mm
     *    continues dragging with zero centroid-jump velocity spike, and 3 -> 4 stays in drag.
     */
    init_model_macos(&m);
    tpp_model_set_multifinger_drag(&m, TPP_MULTIFINGER_DRAG_3_FINGERS, 0.500, false);

    /* Fast jump > 2 mm before 20 ms holdoff does not emit BEGIN yet. */
    tpp_contact_t wide3[3] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 25.0, 45.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 65.0, 45.0, 0.6),
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 105.0, 45.0, 0.6),
    };
    tpp_model_output_t out = feed(&m, t0, t0, wide3, 3);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
    TPP_CHECK_EQ_I64(out.gesture_fingers, 0);

    for (int f = 0; f < 3; f++) {
        wide3[f].state = TPP_CONTACT_TOUCHING;
        wide3[f].x_mm += 2.5;
    }
    out = feed(&m, t0 + 10000000ULL, t0 + 10000000ULL, wide3, 3);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
    TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);

    /* Past 20 ms holdoff with >= 1.8 mm travel emits BEGIN. */
    out = feed(&m, t0 + 24000000ULL, t0 + 24000000ULL, wide3, 3);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_BEGIN);
    TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);

    /* Drag 3 frames with 3 fingers. */
    double drag3_dx = 0.0;
    for (int k = 4; k <= 7; k++) {
        for (int f = 0; f < 3; f++) wide3[f].x_mm += 1.0;
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, wide3, 3);
        TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
        drag3_dx += out.ptr_dx_pt;
    }
    TPP_CHECK(drag3_dx > 5.0);

    /* Drop middle finger: remaining pair has 80 mm span (> 65 mm scroll_max_span_mm).
     * Re-anchor frame emits zero spike, and subsequent frames keep dragging without scrolling.
     */
    tpp_contact_t wide2[2] = { wide3[0], wide3[2] };
    wide2[1].x_mm += 20.0; /* force asymmetric centroid shift on finger-set change */
    out = feed(&m, t0 + 8ULL * dt, t0 + 8ULL * dt, wide2, 2);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
    TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);
    TPP_CHECK_NEAR(out.scroll_dy_pt, 0.0, 1e-9);

    double drag2_dx = 0.0;
    for (int k = 9; k <= 14; k++) {
        wide2[0].x_mm += 1.0;
        wide2[1].x_mm += 1.0;
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, wide2, 2);
        TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
        TPP_CHECK_NEAR(out.scroll_dy_pt, 0.0, 1e-9);
        drag2_dx += out.ptr_dx_pt;
    }
    TPP_CHECK(drag2_dx > 10.0);

    /* Adding 2 more fingers while ACTIVE (2 -> 4) stays in drag and emits zero GESTURE. */
    tpp_contact_t four_active[4] = {
        wide2[0],
        wide2[1],
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 50.0, 50.0, 0.6),
        tpp_make_contact(5, TPP_CONTACT_MAKE_TOUCH, 70.0, 50.0, 0.6),
    };
    out = feed(&m, t0 + 15ULL * dt, t0 + 15ULL * dt, four_active, 4);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
    TPP_CHECK_EQ_I64(out.gesture_fingers, 0);
    TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);

    four_active[2].state = TPP_CONTACT_TOUCHING;
    four_active[3].state = TPP_CONTACT_TOUCHING;
    double drag4_dx = 0.0;
    for (int k = 16; k <= 20; k++) {
        for (int f = 0; f < 4; f++) four_active[f].x_mm += 1.0;
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, four_active, 4);
        TPP_CHECK_EQ_I64(out.gesture_fingers, 0);
        drag4_dx += out.ptr_dx_pt;
    }
    TPP_CHECK(drag4_dx > 5.0);

    /* 2. 4th finger landing while ARMED hands off to 4-finger GESTURE, and lifting 4 -> 3
     *    stays locked out until full lift.
     */
    init_model_macos(&m);
    tpp_model_set_multifinger_drag(&m, TPP_MULTIFINGER_DRAG_3_FINGERS, 0.500, false);

    tpp_contact_t swipe4[4] = {
        tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 40.0, 45.0, 0.6),
        tpp_make_contact(11, TPP_CONTACT_MAKE_TOUCH, 55.0, 45.0, 0.6),
        tpp_make_contact(12, TPP_CONTACT_MAKE_TOUCH, 70.0, 45.0, 0.6),
        tpp_make_contact(13, TPP_CONTACT_MAKE_TOUCH, 85.0, 45.0, 0.6),
    };
    out = feed(&m, t0, t0, swipe4, 3);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);

    for (int f = 0; f < 3; f++) swipe4[f].state = TPP_CONTACT_TOUCHING;
    out = feed(&m, t0 + dt, t0 + dt, swipe4, 4);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
    TPP_CHECK_EQ_I64(out.gesture_fingers, 4);

    swipe4[3].state = TPP_CONTACT_TOUCHING;
    double gesture_dx = 0.0;
    for (int k = 2; k <= 6; k++) {
        for (int f = 0; f < 4; f++) swipe4[f].x_mm += 2.0;
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, swipe4, 4);
        TPP_CHECK_EQ_I64(out.gesture_fingers, 4);
        TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
        gesture_dx += out.gesture_dx_mm;
    }
    TPP_CHECK(gesture_dx > 8.0);

    /* Drop 4 -> 3 and move well past 20 ms and 1.8 mm: must NOT arm or emit BEGIN. */
    for (int k = 7; k <= 14; k++) {
        for (int f = 0; f < 3; f++) swipe4[f].x_mm += 2.0;
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, swipe4, 3);
        TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
        TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);
    }

    /* 3. Active 2-finger scroll + 3rd finger locks out drag until all fingers lift. */
    init_model_macos(&m);
    tpp_model_set_multifinger_drag(&m, TPP_MULTIFINGER_DRAG_3_FINGERS, 0.500, false);

    double scrolled = 0.0;
    for (int k = 0; k < 8; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(20, st, 50.0, 25.0 + k * 1.4, 0.6),
            tpp_make_contact(21, st, 68.0, 25.0 + k * 1.4, 0.6),
        };
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cs, 2);
        scrolled += fabs(out.scroll_dy_pt);
    }
    TPP_CHECK(scrolled > 5.0);

    for (int k = 8; k < 16; k++) {
        tpp_contact_t cs[3] = {
            tpp_make_contact(20, TPP_CONTACT_TOUCHING, 50.0 + (k - 8) * 1.5, 36.0, 0.6),
            tpp_make_contact(21, TPP_CONTACT_TOUCHING, 68.0 + (k - 8) * 1.5, 36.0, 0.6),
            tpp_make_contact(22, (k == 8) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING,
                             86.0 + (k - 8) * 1.5, 36.0, 0.6),
        };
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cs, 3);
        TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
        TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);
    }

    /* 4. Staggered 1 -> 2 -> 3 landing (marking contacts SCROLL_LOCKED_OUT during 2-finger hold),
     *    activating drag, then dropping 3 -> 1 clears SCROLL_LOCKED_OUT and hands off to pointer.
     */
    init_model_macos(&m);
    tpp_model_set_multifinger_drag(&m, TPP_MULTIFINGER_DRAG_3_FINGERS, 0.500, false);

    tpp_contact_t stag[3] = {
        tpp_make_contact(30, TPP_CONTACT_MAKE_TOUCH, 45.0, 45.0, 0.6),
        tpp_make_contact(31, TPP_CONTACT_MAKE_TOUCH, 62.0, 45.0, 0.6),
        tpp_make_contact(32, TPP_CONTACT_MAKE_TOUCH, 79.0, 45.0, 0.6),
    };
    feed(&m, t0, t0, stag, 1);
    stag[0].state = TPP_CONTACT_TOUCHING;
    feed(&m, t0 + dt, t0 + dt, stag, 2);
    stag[1].state = TPP_CONTACT_TOUCHING;
    feed(&m, t0 + 2ULL * dt, t0 + 2ULL * dt, stag, 3);
    stag[2].state = TPP_CONTACT_TOUCHING;

    bool saw_stag_begin = false;
    for (int k = 3; k <= 10; k++) {
        for (int f = 0; f < 3; f++) stag[f].x_mm += 1.0;
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, stag, 3);
        if (out.multifinger_drag_event == TPP_MULTIFINGER_DRAG_EVENT_BEGIN) {
            saw_stag_begin = true;
        }
    }
    TPP_CHECK(saw_stag_begin);

    /* Drop to finger 30 (which visited 2-finger scroll hold): moving past 2 mm / 40 ms ends
     * drag with END_CONSUME_TOUCH and immediately allows normal 1-finger pointer motion.
     */
    bool saw_handoff_end = false;
    double post_handoff_dx = 0.0;
    for (int k = 11; k <= 26; k++) {
        stag[0].x_mm += 1.2;
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, stag, 1);
        if (out.multifinger_drag_event == TPP_MULTIFINGER_DRAG_EVENT_END_CONSUME_TOUCH) {
            saw_handoff_end = true;
        } else if (saw_handoff_end) {
            post_handoff_dx += out.ptr_dx_pt;
        }
    }
    TPP_CHECK(saw_handoff_end);
    TPP_CHECK(post_handoff_dx > 10.0);

    /* 5. Rate invariance (60 Hz vs. 240 Hz within 3%) and TPP_ACCEL_FLAT parity. */
    double dx_60 = run_multifinger_drag_stroke(60.0, TPP_ACCEL_ADAPTIVE, TPP_MULTIFINGER_DRAG_3_FINGERS);
    double dx_240 = run_multifinger_drag_stroke(240.0, TPP_ACCEL_ADAPTIVE, TPP_MULTIFINGER_DRAG_3_FINGERS);
    TPP_CHECK(dx_60 > 150.0);
    TPP_CHECK(fabs(dx_60 - dx_240) / dx_240 < 0.03);

    double flat_dx_240 = run_multifinger_drag_stroke(240.0, TPP_ACCEL_FLAT, TPP_MULTIFINGER_DRAG_3_FINGERS);
    TPP_CHECK(flat_dx_240 > 50.0 && flat_dx_240 < dx_240 * 0.75);

    /* 6. TPP_MULTIFINGER_DRAG_4_FINGERS: 3-finger motion stays GESTURE, 4-finger drags and
     *    keeps dragging on 4 -> 3.
     */
    init_model_macos(&m);
    tpp_model_set_multifinger_drag(&m, TPP_MULTIFINGER_DRAG_4_FINGERS, 0.500, false);

    double swipe3_dx = 0.0;
    for (int k = 0; k < 8; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[3] = {
            tpp_make_contact(40, st, 40.0 + k * 1.5, 45.0, 0.6),
            tpp_make_contact(41, st, 55.0 + k * 1.5, 45.0, 0.6),
            tpp_make_contact(42, st, 70.0 + k * 1.5, 45.0, 0.6),
        };
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cs, 3);
        TPP_CHECK_EQ_I64(out.gesture_fingers, 3);
        TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
        swipe3_dx += out.gesture_dx_mm;
    }
    TPP_CHECK(swipe3_dx > 8.0);

    init_model_macos(&m);
    tpp_model_set_multifinger_drag(&m, TPP_MULTIFINGER_DRAG_4_FINGERS, 0.500, false);
    tpp_contact_t cs4[4] = {
        tpp_make_contact(50, TPP_CONTACT_MAKE_TOUCH, 30.0, 45.0, 0.6),
        tpp_make_contact(51, TPP_CONTACT_MAKE_TOUCH, 50.0, 45.0, 0.6),
        tpp_make_contact(52, TPP_CONTACT_MAKE_TOUCH, 70.0, 45.0, 0.6),
        tpp_make_contact(53, TPP_CONTACT_MAKE_TOUCH, 90.0, 45.0, 0.6),
    };
    bool saw_4fg_begin = false;
    for (int k = 0; k < 8; k++) {
        for (int f = 0; f < 4; f++) {
            cs4[f].state = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            cs4[f].x_mm += 0.8;
        }
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cs4, 4);
        if (out.multifinger_drag_event == TPP_MULTIFINGER_DRAG_EVENT_BEGIN) saw_4fg_begin = true;
    }
    TPP_CHECK(saw_4fg_begin);
    double cont3_dx = 0.0;
    for (int k = 8; k < 14; k++) {
        for (int f = 0; f < 3; f++) cs4[f].x_mm += 1.0;
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cs4, 3);
        TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
        TPP_CHECK_EQ_I64(out.gesture_fingers, 0);
        cont3_dx += out.ptr_dx_pt;
    }
    TPP_CHECK(cont3_dx > 5.0);

    /* 7. Staggered clutch resume over 60 ms and bottom-strip clutch resume (one finger at
     *    y = 8.5 mm dragging horizontally) both keep the drag held without dropping.
     */
    init_model_macos(&m);
    tpp_model_set_multifinger_drag(&m, TPP_MULTIFINGER_DRAG_3_FINGERS, 0.500, false);

    tpp_contact_t cl_init[3] = {
        tpp_make_contact(60, TPP_CONTACT_MAKE_TOUCH, 40.0, 45.0, 0.6),
        tpp_make_contact(61, TPP_CONTACT_MAKE_TOUCH, 60.0, 45.0, 0.6),
        tpp_make_contact(62, TPP_CONTACT_MAKE_TOUCH, 80.0, 45.0, 0.6),
    };
    bool saw_cl_begin = false;
    for (int k = 0; k < 8; k++) {
        for (int f = 0; f < 3; f++) {
            cl_init[f].state = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            cl_init[f].x_mm += 0.8;
        }
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cl_init, 3);
        if (out.multifinger_drag_event == TPP_MULTIFINGER_DRAG_EVENT_BEGIN) saw_cl_begin = true;
    }
    TPP_CHECK(saw_cl_begin);

    /* Lift into WAIT_RELEASE, then re-land 1 -> 2 -> 3 staggered across 60 ms. */
    uint64_t t_cl = t0 + 8ULL * dt;
    out = feed(&m, t_cl, t_cl, NULL, 0);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);

    tpp_contact_t slow_land[3] = {
        tpp_make_contact(63, TPP_CONTACT_MAKE_TOUCH, 45.0, 40.0, 0.6),
        tpp_make_contact(64, TPP_CONTACT_MAKE_TOUCH, 65.0, 45.0, 0.6),
        tpp_make_contact(65, TPP_CONTACT_MAKE_TOUCH, 85.0, 48.0, 0.6),
    };
    uint64_t t_f1 = t_cl + 150000000ULL;
    out = feed(&m, t_f1, t_f1, slow_land, 1);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
    slow_land[0].state = TPP_CONTACT_TOUCHING;
    out = feed(&m, t_f1 + 35000000ULL, t_f1 + 35000000ULL, slow_land, 2);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
    slow_land[1].state = TPP_CONTACT_TOUCHING;
    out = feed(&m, t_f1 + 60000000ULL, t_f1 + 60000000ULL, slow_land, 3);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
    slow_land[2].state = TPP_CONTACT_TOUCHING;

    double slow_resume_dx = 0.0;
    for (int k = 1; k <= 6; k++) {
        uint64_t ts = t_f1 + 60000000ULL + (uint64_t)k * dt;
        for (int f = 0; f < 3; f++) slow_land[f].x_mm += 1.0;
        out = feed(&m, ts, ts, slow_land, 3);
        TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
        slow_resume_dx += out.ptr_dx_pt;
    }
    TPP_CHECK(slow_resume_dx > 5.0);

    /* Lift again, then clutch-resume with lowest finger at y = 8.5 mm (bottom strip) and
     * drag horizontally so it stays below 10 mm; must resume without thumb-suppression drop.
     */
    uint64_t t_cl2 = t_f1 + 120000000ULL;
    out = feed(&m, t_cl2, t_cl2, NULL, 0);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);

    tpp_contact_t low_land[3] = {
        tpp_make_contact(66, TPP_CONTACT_MAKE_TOUCH, 50.0, 8.5, 0.6),
        tpp_make_contact(67, TPP_CONTACT_MAKE_TOUCH, 65.0, 22.0, 0.6),
        tpp_make_contact(68, TPP_CONTACT_MAKE_TOUCH, 84.0, 28.0, 0.6),
    };
    uint64_t t_low = t_cl2 + 150000000ULL;
    out = feed(&m, t_low, t_low, low_land, 1);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
    low_land[0].state = TPP_CONTACT_TOUCHING;
    out = feed(&m, t_low + 10000000ULL, t_low + 10000000ULL, low_land, 3);
    TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
    low_land[1].state = TPP_CONTACT_TOUCHING;
    low_land[2].state = TPP_CONTACT_TOUCHING;

    double low_resume_dx = 0.0;
    for (int k = 1; k <= 8; k++) {
        uint64_t ts = t_low + 10000000ULL + (uint64_t)k * dt;
        for (int f = 0; f < 3; f++) low_land[f].x_mm += 0.9;
        out = feed(&m, ts, ts, low_land, 3);
        TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
        low_resume_dx += out.ptr_dx_pt;
    }
    TPP_CHECK(low_resume_dx > 5.0);

    /* From IDLE under 3_FINGERS, a parked bottom thumb + 2 upper fingers still scrolls
     * instead of arming 3-finger drag.
     */
    init_model_macos(&m);
    tpp_model_set_multifinger_drag(&m, TPP_MULTIFINGER_DRAG_3_FINGERS, 0.500, false);
    double idle_thumb_scroll = 0.0;
    for (int k = 0; k < 10; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[3] = {
            tpp_make_contact(70, st, 50.0, 5.0, 0.8),
            tpp_make_contact(71, st, 55.0, 30.0 + k * 1.4, 0.6),
            tpp_make_contact(72, st, 73.0, 30.0 + k * 1.4, 0.6),
        };
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, cs, 3);
        TPP_CHECK_EQ_I64(out.multifinger_drag_event, TPP_MULTIFINGER_DRAG_EVENT_NONE);
        TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);
        idle_thumb_scroll += fabs(out.scroll_dy_pt);
    }
    TPP_CHECK(idle_thumb_scroll > 5.0);
}

typedef enum {
    COARSE_GLIDE_SCROLL = 0,
    COARSE_GLIDE_POINTER,
    COARSE_GLIDE_DRAG_3F,
    COARSE_GLIDE_SWIPE_3F
} coarse_glide_mode_t;

typedef struct {
    int active_frames;
    int zero_frames;
    double total_out;
    double mean_jitter;
} coarse_glide_metrics_t;

static double quantize_mm(double v_mm, double steps_per_mm) {
    return floor(v_mm * steps_per_mm + 0.5) / steps_per_mm;
}

static coarse_glide_metrics_t run_coarse_glide(coarse_glide_mode_t mode,
                                               double rate_hz,
                                               double steps_per_mm,
                                               bool enable_smooth) {
    tpp_params_t params;
    TPP_CHECK(tpp_params_default(&params, sizeof(params)));
    if (!enable_smooth) {
        params.smooth.min_cutoff_hz = 0.0;
    }

    tpp_model_t m;
    tpp_model_init(&m, 111.42, 73.0, true, &params);
    tpp_model_set_step_mm(&m, 1.0 / steps_per_mm, 1.0 / steps_per_mm);
    if (mode == COARSE_GLIDE_DRAG_3F) {
        tpp_model_set_multifinger_drag(&m, TPP_MULTIFINGER_DRAG_3_FINGERS, 0.500, false);
    }

    const uint64_t dt_ns = (uint64_t)llround(1e9 / rate_hz);
    const double speed_mm_s = 2.0;
    const uint64_t t0 = 1000000000ULL;
    const double unlock_s = (mode == COARSE_GLIDE_DRAG_3F) ? 1.2
                          : (mode == COARSE_GLIDE_SWIPE_3F) ? 0.2 : 1.0;
    const int unlock_steps = (int)llround(unlock_s * rate_hz);
    const int measure_steps = (int)llround(1.5 * rate_hz);

    coarse_glide_metrics_t res;
    memset(&res, 0, sizeof(res));
    bool have_prev = false;
    double prev_val = 0.0;
    double jitter_sum = 0.0;
    int jitter_count = 0;

    for (int k = 0; k <= unlock_steps + measure_steps; k++) {
        uint64_t ts = t0 + (uint64_t)k * dt_ns;
        double shift = speed_mm_s * ((double)k / rate_hz);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[3];
        int n_contacts = 0;
        if (mode == COARSE_GLIDE_SCROLL) {
            double y_q = quantize_mm(20.0 + shift, steps_per_mm);
            cs[0] = tpp_make_contact(1, st, quantize_mm(45.0, steps_per_mm), y_q, 0.0);
            cs[1] = tpp_make_contact(2, st, quantize_mm(63.0, steps_per_mm), y_q, 0.0);
            n_contacts = 2;
        } else if (mode == COARSE_GLIDE_POINTER) {
            cs[0] = tpp_make_contact(1, st, quantize_mm(35.0 + shift, steps_per_mm), quantize_mm(36.0, steps_per_mm), 0.0);
            n_contacts = 1;
        } else {
            double y_q = quantize_mm(36.0, steps_per_mm);
            cs[0] = tpp_make_contact(1, st, quantize_mm(30.0 + shift, steps_per_mm), y_q, 0.0);
            cs[1] = tpp_make_contact(2, st, quantize_mm(46.0 + shift, steps_per_mm), y_q, 0.0);
            cs[2] = tpp_make_contact(3, st, quantize_mm(62.0 + shift, steps_per_mm), y_q, 0.0);
            n_contacts = 3;
        }
        tpp_model_output_t out = feed(&m, ts, ts, cs, n_contacts);
        if (k > unlock_steps) {
            double val = (mode == COARSE_GLIDE_SCROLL) ? out.scroll_dy_pt
                       : (mode == COARSE_GLIDE_SWIPE_3F) ? out.gesture_dx_mm
                       : out.ptr_dx_pt;
            res.active_frames++;
            if (val == 0.0) {
                res.zero_frames++;
            }
            res.total_out += fabs(val);
            if (have_prev) {
                jitter_sum += fabs(val - prev_val);
                jitter_count++;
            }
            prev_val = val;
            have_prev = true;
        }
    }
    res.mean_jitter = (jitter_count > 0) ? (jitter_sum / (double)jitter_count) : 0.0;
    return res;
}

static void test_coarse_scroll_smoothing_and_settle(void) {
    /* 1. 12 steps/mm 2.0 mm/s glide at 60 Hz and 120 Hz emits zero drop frames,
     *    reduces frame-to-frame delta jitter vs unsmoothed, and preserves total travel.
     */
    coarse_glide_metrics_t raw60 = run_coarse_glide(COARSE_GLIDE_SCROLL, 60.0, 12.0, false);
    coarse_glide_metrics_t sm60 = run_coarse_glide(COARSE_GLIDE_SCROLL, 60.0, 12.0, true);
    coarse_glide_metrics_t sm120 = run_coarse_glide(COARSE_GLIDE_SCROLL, 120.0, 12.0, true);

    TPP_CHECK(raw60.zero_frames > raw60.active_frames / 3);
    TPP_CHECK_EQ_I64(sm60.zero_frames, 0);
    TPP_CHECK_EQ_I64(sm120.zero_frames, 0);
    TPP_CHECK(sm60.mean_jitter < raw60.mean_jitter * 0.35);
    TPP_CHECK_NEAR(sm60.total_out / raw60.total_out, 1.0, 0.05);
    TPP_CHECK_NEAR(sm120.total_out / sm60.total_out, 1.0, 0.05);

    /* 2. Halting fingers settles to exact 0.0 pt within <= 250 ms without overshoot. */
    tpp_model_t m;
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_step_mm(&m, 1.0 / 12.0, 1.0 / 12.0);
    const uint64_t dt_ns = 16666667ULL;
    const uint64_t t0 = 2000000000ULL;
    double y_stop = 20.0;
    int step = 0;

    for (; step <= 90; step++) {
        uint64_t ts = t0 + (uint64_t)step * dt_ns;
        y_stop = quantize_mm(20.0 + 2.0 * ((double)step / 60.0), 12.0);
        tpp_contact_state_t st = (step == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, quantize_mm(45.0, 12.0), y_stop, 0.0),
            tpp_make_contact(2, st, quantize_mm(63.0, 12.0), y_stop, 0.0),
        };
        feed(&m, ts, ts, cs, 2);
    }

    int settle_frame = -1;
    for (int hold = 1; hold <= 30; hold++) {
        uint64_t ts = t0 + (uint64_t)(step + hold) * dt_ns;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, TPP_CONTACT_TOUCHING, quantize_mm(45.0, 12.0), y_stop, 0.0),
            tpp_make_contact(2, TPP_CONTACT_TOUCHING, quantize_mm(63.0, 12.0), y_stop, 0.0),
        };
        tpp_model_output_t out = feed(&m, ts, ts, cs, 2);
        /* Moving +y with natural_scroll=true emits <= 0.0 scroll_dy_pt; > 0.0 would be overshoot. */
        TPP_CHECK(out.scroll_dy_pt <= 0.0);
        if (settle_frame < 0 && out.scroll_dy_pt == 0.0) {
            settle_frame = hold;
        }
        if (settle_frame >= 0) {
            TPP_CHECK(out.scroll_dy_pt == 0.0);
        }
    }
    TPP_CHECK(settle_frame > 0 && settle_frame <= 15);

    /* 3. > 100 ms gap re-anchors contact smoother with zero jump. */
    uint64_t t_gap = t0 + (uint64_t)(step + 30) * dt_ns + 150000000ULL;
    double y_after_gap = quantize_mm(y_stop + 4.0, 12.0);
    tpp_contact_t cs_gap[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, quantize_mm(45.0, 12.0), y_after_gap, 0.0),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, quantize_mm(63.0, 12.0), y_after_gap, 0.0),
    };
    tpp_model_output_t out_gap = feed(&m, t_gap, t_gap, cs_gap, 2);
    TPP_CHECK(out_gap.scroll_dy_pt == 0.0 && out_gap.scroll_dx_pt == 0.0);
    tpp_model_output_t out_gap_next = feed(&m, t_gap + dt_ns, t_gap + dt_ns, cs_gap, 2);
    TPP_CHECK(out_gap_next.scroll_dy_pt == 0.0 && out_gap_next.scroll_dx_pt == 0.0);

    /* 4. Contact-pair swap re-anchors contact smoother with zero jump. */
    uint64_t t_swap = t_gap + 2ULL * dt_ns;
    tpp_contact_t cs_swap[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, quantize_mm(45.0, 12.0), y_after_gap, 0.0),
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, quantize_mm(63.0, 12.0), quantize_mm(y_after_gap + 10.0, 12.0), 0.0),
    };
    tpp_model_output_t out_swap = feed(&m, t_swap, t_swap, cs_swap, 2);
    TPP_CHECK(out_swap.scroll_dy_pt == 0.0 && out_swap.scroll_dx_pt == 0.0);
    tpp_model_output_t out_swap_next = feed(&m, t_swap + dt_ns, t_swap + dt_ns, cs_swap, 2);
    TPP_CHECK(out_swap_next.scroll_dy_pt == 0.0 && out_swap_next.scroll_dx_pt == 0.0);

    /* 5. Hover bounce on a SCROLL_LOCKED_OUT contact (first_touch == false on re-landing)
     *    re-anchors the contact smoother with zero jump.
     */
    uint64_t t_hov = t_swap + 2ULL * dt_ns;
    tpp_contact_t cs_hov[2] = {
        tpp_make_contact(1, TPP_CONTACT_HOVER, quantize_mm(45.0, 12.0), quantize_mm(y_after_gap + 5.0, 12.0), 0.0),
        tpp_make_contact(3, TPP_CONTACT_HOVER, quantize_mm(63.0, 12.0), quantize_mm(y_after_gap + 15.0, 12.0), 0.0),
    };
    feed(&m, t_hov, t_hov, cs_hov, 2);
    uint64_t t_reland = t_hov + dt_ns;
    tpp_contact_t cs_reland[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, quantize_mm(45.0, 12.0), quantize_mm(y_after_gap + 8.0, 12.0), 0.0),
        tpp_make_contact(3, TPP_CONTACT_TOUCHING, quantize_mm(63.0, 12.0), quantize_mm(y_after_gap + 18.0, 12.0), 0.0),
    };
    tpp_model_output_t out_reland = feed(&m, t_reland, t_reland, cs_reland, 2);
    TPP_CHECK(out_reland.scroll_dy_pt == 0.0 && out_reland.scroll_dx_pt == 0.0);
    tpp_model_output_t out_reland_next = feed(&m, t_reland + dt_ns, t_reland + dt_ns, cs_reland, 2);
    TPP_CHECK(out_reland_next.scroll_dy_pt == 0.0 && out_reland_next.scroll_dx_pt == 0.0);
}

static void test_coarse_scroll_smoothing_gating_and_flick_invariance(void) {
    /* 1. 100 steps/mm (0.010 mm), 0.0 mm step, and smooth.min_cutoff_hz == 0.0 are bit-for-bit identical. */
    tpp_params_t p_default;
    tpp_params_t p_off;
    TPP_CHECK(tpp_params_default(&p_default, sizeof(p_default)));
    p_off = p_default;
    p_off.smooth.min_cutoff_hz = 0.0;

    tpp_model_t m_zero, m_fine, m_off, m_aniso;
    tpp_model_init(&m_zero, 111.42, 73.0, true, &p_default);
    tpp_model_init(&m_fine, 111.42, 73.0, true, &p_default);
    tpp_model_init(&m_off, 111.42, 73.0, true, &p_off);
    tpp_model_init(&m_aniso, 111.42, 73.0, true, &p_default);

    tpp_model_set_step_mm(&m_zero, 0.0, 0.0);
    tpp_model_set_step_mm(&m_fine, 0.010, 0.010);
    tpp_model_set_step_mm(&m_off, 1.0 / 12.0, 1.0 / 12.0);
    tpp_model_set_step_mm(&m_aniso, 0.010, 1.0 / 12.0);

    const uint64_t dt_ns = 16666667ULL;
    const uint64_t t0 = 3000000000ULL;
    int aniso_y_diff = 0;
    int aniso_y_zeros = 0;

    for (int k = 0; k <= 120; k++) {
        uint64_t ts = t0 + (uint64_t)k * dt_ns;
        double x_q = quantize_mm(35.0 + 2.0 * ((double)k / 60.0), 12.0);
        double y_q = quantize_mm(20.0 + 2.0 * ((double)k / 60.0), 12.0);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, x_q, y_q, 0.0),
            tpp_make_contact(2, st, x_q + 18.0, y_q, 0.0),
        };
        tpp_model_output_t o_zero = feed(&m_zero, ts, ts, cs, 2);
        tpp_model_output_t o_fine = feed(&m_fine, ts, ts, cs, 2);
        tpp_model_output_t o_off = feed(&m_off, ts, ts, cs, 2);
        tpp_model_output_t o_aniso = feed(&m_aniso, ts, ts, cs, 2);

        TPP_CHECK(o_fine.scroll_dx_pt == o_zero.scroll_dx_pt);
        TPP_CHECK(o_fine.scroll_dy_pt == o_zero.scroll_dy_pt);
        TPP_CHECK(o_off.scroll_dx_pt == o_zero.scroll_dx_pt);
        TPP_CHECK(o_off.scroll_dy_pt == o_zero.scroll_dy_pt);

        /* Anisotropic pad (fine X, coarse Y): fine X coordinate stays bit-for-bit equal to raw while Y smooths. */
        TPP_CHECK(m_aniso.contacts.slots[0].smoother.x.pos_mm == x_q);
        TPP_CHECK(m_aniso.contacts.slots[1].smoother.x.pos_mm == x_q + 18.0);
        if (k > 60) {
            if (o_aniso.scroll_dy_pt != o_zero.scroll_dy_pt) aniso_y_diff++;
            if (o_aniso.scroll_dy_pt == 0.0) aniso_y_zeros++;
        }
    }
    TPP_CHECK(aniso_y_diff > 20);
    TPP_CHECK_EQ_I64(aniso_y_zeros, 0);

    /* Anisotropic pad sub-ms (0.3 ms) burst: disabled fine X passes raw_pos verbatim. */
    tpp_model_t m_aniso_sub;
    tpp_model_t m_zero_sub;
    tpp_model_init(&m_aniso_sub, 111.42, 73.0, true, &p_default);
    tpp_model_init(&m_zero_sub, 111.42, 73.0, true, &p_default);
    tpp_model_set_step_mm(&m_aniso_sub, 0.010, 1.0 / 12.0);
    tpp_model_set_step_mm(&m_zero_sub, 0.0, 0.0);
    tpp_contact_t p0 = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 40.0, 35.0, 0.0);
    tpp_contact_t p1 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 42.5, 35.0, 0.0);
    tpp_contact_t p2 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 45.0, 35.0, 0.0);
    feed(&m_aniso_sub, t0, t0, &p0, 1);
    feed(&m_zero_sub, t0, t0, &p0, 1);
    feed(&m_aniso_sub, t0 + 20000000ULL, t0 + 20000000ULL, &p1, 1);
    feed(&m_zero_sub, t0 + 20000000ULL, t0 + 20000000ULL, &p1, 1);
    /* Sub-ms (0.3 ms) frame where raw X moves further, followed by a 16 ms frame. */
    tpp_contact_t p_sub = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 43.7, 35.0, 0.0);
    tpp_model_output_t o_sub_a = feed(&m_aniso_sub, t0 + 20300000ULL, t0 + 20300000ULL, &p_sub, 1);
    tpp_model_output_t o_sub_z = feed(&m_zero_sub, t0 + 20300000ULL, t0 + 20300000ULL, &p_sub, 1);
    TPP_CHECK(o_sub_a.ptr_dx_pt == o_sub_z.ptr_dx_pt);
    tpp_model_output_t o_next_a = feed(&m_aniso_sub, t0 + 36000000ULL, t0 + 36000000ULL, &p2, 1);
    tpp_model_output_t o_next_z = feed(&m_zero_sub, t0 + 36000000ULL, t0 + 36000000ULL, &p2, 1);
    TPP_CHECK(o_next_a.ptr_dx_pt == o_next_z.ptr_dx_pt);

    /* 2. Fast 60 mm/s flick: 100 steps/mm is bit-for-bit identical, 12 steps/mm stays within 2%. */
    tpp_model_t m_flick_raw, m_flick_fine, m_flick_sm;
    tpp_model_init(&m_flick_raw, 111.42, 73.0, true, &p_default);
    tpp_model_init(&m_flick_fine, 111.42, 73.0, true, &p_default);
    tpp_model_init(&m_flick_sm, 111.42, 73.0, true, &p_default);
    tpp_model_set_step_mm(&m_flick_raw, 0.0, 0.0);
    tpp_model_set_step_mm(&m_flick_fine, 0.010, 0.010);
    tpp_model_set_step_mm(&m_flick_sm, 1.0 / 12.0, 1.0 / 12.0);

    const uint64_t flick_dt = 8000000ULL;
    const uint64_t t_f0 = 4000000000ULL;
    for (int k = 0; k < 20; k++) {
        uint64_t ts = t_f0 + (uint64_t)k * flick_dt;
        double y_q = quantize_mm(15.0 + 60.0 * ((double)k * 0.008), 12.0);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, quantize_mm(45.0, 12.0), y_q, 0.0),
            tpp_make_contact(2, st, quantize_mm(63.0, 12.0), y_q, 0.0),
        };
        feed(&m_flick_raw, ts, ts, cs, 2);
        feed(&m_flick_fine, ts, ts, cs, 2);
        feed(&m_flick_sm, ts, ts, cs, 2);
    }
    tpp_model_output_t lift_raw = feed(&m_flick_raw, t_f0 + 20ULL * flick_dt,
                                       t_f0 + 20ULL * flick_dt, NULL, 0);
    tpp_model_output_t lift_fine = feed(&m_flick_fine, t_f0 + 20ULL * flick_dt,
                                        t_f0 + 20ULL * flick_dt, NULL, 0);
    tpp_model_output_t lift_sm = feed(&m_flick_sm, t_f0 + 20ULL * flick_dt,
                                      t_f0 + 20ULL * flick_dt, NULL, 0);
    TPP_CHECK(lift_raw.in_momentum && lift_raw.momentum_speed_pt_s > 100.0);
    TPP_CHECK(lift_fine.in_momentum);
    TPP_CHECK(lift_fine.momentum_speed_pt_s == lift_raw.momentum_speed_pt_s);
    TPP_CHECK(lift_sm.in_momentum);
    TPP_CHECK_NEAR(lift_sm.momentum_speed_pt_s / lift_raw.momentum_speed_pt_s, 1.0, 0.02);
}

static void test_coarse_pointer_and_multifinger_smoothing(void) {
    /* 1. 12 steps/mm 2.0 mm/s 1-finger pointer glide eliminates zero frames and gain pumping. */
    coarse_glide_metrics_t ptr_raw60 = run_coarse_glide(COARSE_GLIDE_POINTER, 60.0, 12.0, false);
    coarse_glide_metrics_t ptr_sm60 = run_coarse_glide(COARSE_GLIDE_POINTER, 60.0, 12.0, true);
    coarse_glide_metrics_t ptr_sm120 = run_coarse_glide(COARSE_GLIDE_POINTER, 120.0, 12.0, true);

    TPP_CHECK(ptr_raw60.zero_frames > ptr_raw60.active_frames / 3);
    TPP_CHECK_EQ_I64(ptr_sm60.zero_frames, 0);
    TPP_CHECK_EQ_I64(ptr_sm120.zero_frames, 0);
    TPP_CHECK(ptr_sm60.mean_jitter < ptr_raw60.mean_jitter * 0.5);
    TPP_CHECK(ptr_sm60.total_out > 5.0);
    TPP_CHECK_NEAR(ptr_sm120.total_out / ptr_sm60.total_out, 1.0, 0.10);

    /* 2. Abrupt 1-finger stop settles monotonically to exact 0.0 pt within <= 250 ms without rebound. */
    tpp_model_t m;
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_step_mm(&m, 1.0 / 12.0, 1.0 / 12.0);
    const uint64_t dt_ns = 16666667ULL;
    const uint64_t t0 = 2000000000ULL;
    double x_stop = 35.0;
    int step = 0;

    for (; step <= 90; step++) {
        uint64_t ts = t0 + (uint64_t)step * dt_ns;
        x_stop = quantize_mm(35.0 + 2.0 * ((double)step / 60.0), 12.0);
        tpp_contact_state_t st = (step == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, x_stop, quantize_mm(36.0, 12.0), 0.0);
        feed(&m, ts, ts, &c, 1);
    }

    int settle_frame = -1;
    for (int hold = 1; hold <= 30; hold++) {
        uint64_t ts = t0 + (uint64_t)(step + hold) * dt_ns;
        tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_TOUCHING, x_stop, quantize_mm(36.0, 12.0), 0.0);
        tpp_model_output_t out = feed(&m, ts, ts, &c, 1);
        TPP_CHECK(out.ptr_dx_pt >= 0.0);
        if (settle_frame < 0 && out.ptr_dx_pt == 0.0) {
            settle_frame = hold;
        }
        if (settle_frame >= 0) {
            TPP_CHECK(out.ptr_dx_pt == 0.0);
        }
    }
    TPP_CHECK(settle_frame > 0 && settle_frame <= 15);

    /* 3. Fine 100 steps/mm (0.010 mm) and smooth.min_cutoff_hz == 0.0 match step_mm == 0.0 bit-for-bit. */
    tpp_params_t p_off;
    TPP_CHECK(tpp_params_default(&p_off, sizeof(p_off)));
    p_off.smooth.min_cutoff_hz = 0.0;

    tpp_model_t m_zero, m_fine, m_off;
    tpp_model_init(&m_zero, 111.42, 73.0, true, NULL);
    tpp_model_init(&m_fine, 111.42, 73.0, true, NULL);
    tpp_model_init(&m_off, 111.42, 73.0, true, &p_off);
    tpp_model_set_step_mm(&m_zero, 0.0, 0.0);
    tpp_model_set_step_mm(&m_fine, 0.010, 0.010);
    tpp_model_set_step_mm(&m_off, 1.0 / 12.0, 1.0 / 12.0);
    for (int k = 0; k <= 120; k++) {
        uint64_t ts = t0 + (uint64_t)k * dt_ns;
        double x_q = quantize_mm(35.0 + 2.0 * ((double)k / 60.0), 12.0);
        double y_q = quantize_mm(20.0 + 2.0 * ((double)k / 60.0), 12.0);
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t c = tpp_make_contact(1, st, x_q, y_q, 0.0);
        tpp_model_output_t o_zero = feed(&m_zero, ts, ts, &c, 1);
        tpp_model_output_t o_fine = feed(&m_fine, ts, ts, &c, 1);
        tpp_model_output_t o_off = feed(&m_off, ts, ts, &c, 1);
        TPP_CHECK(o_fine.ptr_dx_pt == o_zero.ptr_dx_pt);
        TPP_CHECK(o_fine.ptr_dy_pt == o_zero.ptr_dy_pt);
        TPP_CHECK(o_off.ptr_dx_pt == o_zero.ptr_dx_pt);
        TPP_CHECK(o_off.ptr_dy_pt == o_zero.ptr_dy_pt);
    }

    /* 4. 3-finger drag and 3-finger swipe receive per-contact smoothing from FSM 1. */
    coarse_glide_metrics_t drag_raw = run_coarse_glide(COARSE_GLIDE_DRAG_3F, 60.0, 12.0, false);
    coarse_glide_metrics_t drag_sm = run_coarse_glide(COARSE_GLIDE_DRAG_3F, 60.0, 12.0, true);
    TPP_CHECK(drag_raw.zero_frames > drag_raw.active_frames / 3);
    TPP_CHECK_EQ_I64(drag_sm.zero_frames, 0);
    TPP_CHECK(drag_sm.mean_jitter < drag_raw.mean_jitter * 0.5);

    coarse_glide_metrics_t swipe_raw = run_coarse_glide(COARSE_GLIDE_SWIPE_3F, 60.0, 12.0, false);
    coarse_glide_metrics_t swipe_sm = run_coarse_glide(COARSE_GLIDE_SWIPE_3F, 60.0, 12.0, true);
    TPP_CHECK(swipe_raw.zero_frames > swipe_raw.active_frames / 3);
    TPP_CHECK_EQ_I64(swipe_sm.zero_frames, 0);
    TPP_CHECK(swipe_sm.mean_jitter < swipe_raw.mean_jitter * 0.5);
    TPP_CHECK_NEAR(swipe_sm.total_out / swipe_raw.total_out, 1.0, 0.05);
}

static void test_physical_ellipse_pressure_and_fw_palm_rejection(void) {
    tpp_params_t p;
    TPP_REQUIRE(tpp_params_default(&p, sizeof(p)));
    TPP_CHECK_NEAR(p.palm.max_major_mm, 22.0, 1e-9);
    TPP_CHECK_NEAR(p.palm.min_pressure, 0.26, 1e-9);

    tpp_params_t bad = p;
    bad.palm.max_major_mm = -1.0;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));
    bad = p;
    bad.palm.min_pressure = NAN;
    TPP_CHECK(!tpp_params_validate(&bad, sizeof(bad)));

    /* 1. FW_PALM locks out regardless of normal size or ellipse. */
    tpp_model_t m;
    tpp_model_init(&m, 120.0, 80.0, true, &p);
    tpp_contact_t fw_palm = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.8);
    fw_palm.flags |= TPP_CONTACT_FW_PALM | TPP_CONTACT_HAS_ELLIPSE;
    fw_palm.major_mm = 14.0;
    fw_palm.minor_mm = 12.0;
    feed(&m, 10000000ULL, 10000000ULL, &fw_palm, 1);
    TPP_CHECK(!tpp_model_contact_is_not_palm_locked(&m, 1));
    TPP_CHECK(!tpp_model_contact_is_tap_eligible(&m, 1));

    /* 2. When HAS_ELLIPSE is set, max_major_mm governs and max_size does not override it. */
    tpp_params_t p_wide = p;
    p_wide.palm.max_major_mm = 26.0;
    tpp_model_init(&m, 120.0, 80.0, true, &p_wide);
    tpp_contact_t c_wide = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 2.4);
    c_wide.flags |= TPP_CONTACT_HAS_ELLIPSE;
    c_wide.major_mm = 24.0; /* < 26.0 max_major_mm, even though size 2.4 > 1.85 max_size */
    c_wide.minor_mm = 15.0;
    feed(&m, 20000000ULL, 20000000ULL, &c_wide, 1);
    TPP_CHECK(tpp_model_contact_is_tap_eligible(&m, 2));

    c_wide.state = TPP_CONTACT_TOUCHING;
    c_wide.major_mm = 26.0;
    feed(&m, 28000000ULL, 28000000ULL, &c_wide, 1);
    TPP_CHECK(!tpp_model_contact_is_not_palm_locked(&m, 2));

    /* 3. When only HAS_SIZE is set (no HAS_ELLIPSE), max_size still governs. */
    tpp_model_init(&m, 120.0, 80.0, true, &p_wide);
    tpp_contact_t c_size_only = tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 2.0);
    feed(&m, 30000000ULL, 30000000ULL, &c_size_only, 1);
    TPP_CHECK(!tpp_model_contact_is_not_palm_locked(&m, 3));

    /* 4. Calibrated pressure < min_pressure rejects only when HAS_PRESSURE is set. */
    tpp_model_init(&m, 120.0, 80.0, true, &p);
    tpp_contact_t c_no_press = tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.0);
    c_no_press.pressure = 0.0; /* HAS_PRESSURE not set => not rejected */
    feed(&m, 40000000ULL, 40000000ULL, &c_no_press, 1);
    TPP_CHECK(tpp_model_contact_is_tap_eligible(&m, 4));

    tpp_contact_t c_faint = tpp_make_contact(5, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.0);
    c_faint.flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    c_faint.major_mm = 15.0;
    c_faint.minor_mm = 13.0;
    c_faint.pressure = 0.14; /* < 0.26 */
    feed(&m, 50000000ULL, 50000000ULL, &c_faint, 1);
    TPP_CHECK(!tpp_model_contact_is_not_palm_locked(&m, 5));

    /* 5. Bloom suppression ignores size jumps when HAS_SIZE is absent. */
    tpp_model_init(&m, 120.0, 80.0, true, &p);
    tpp_contact_t b0 = { .id = 6, .state = TPP_CONTACT_MAKE_TOUCH, .flags = TPP_CONTACT_HAS_ELLIPSE,
                         .x_mm = 60.0, .y_mm = 40.0, .size = 0.2, .major_mm = 14.0, .minor_mm = 12.0 };
    feed(&m, 100000000ULL, 100000000ULL, &b0, 1);
    tpp_contact_t b1 = b0;
    b1.state = TPP_CONTACT_TOUCHING;
    b1.x_mm = 61.5;
    b1.size = 1.5; /* huge bogus size jump without HAS_SIZE */
    feed(&m, 120000000ULL, 120000000ULL, &b1, 1);
    TPP_CHECK(tpp_model_pointer_tracking(&m));
}

static void test_deadband_config_and_firmware_compensation(void) {
    const uint64_t t0 = 1000000000ULL;
    const uint64_t hold_t = 30000000ULL; /* > 14 ms pointer and 16 ms scroll holdoffs */

    /* 1. 0.40 mm firmware compensation on macOS defaults:
     *    pointer 0.90 -> 0.50 mm, scroll 1.62 -> 1.22 mm, reversal cushion 0.1875 -> 0.0 mm.
     */
    tpp_model_t m;
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_firmware_deadband_mm(&m, 0.40);

    tpp_contact_t p = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 35.0, 0.0);
    feed(&m, t0, t0, &p, 1);
    p.state = TPP_CONTACT_TOUCHING;
    p.x_mm = 50.45; /* < 0.50 mm: stays locked */
    feed(&m, t0 + hold_t, t0 + hold_t, &p, 1);
    TPP_CHECK(!tpp_model_pointer_tracking(&m));

    p.x_mm = 50.52; /* >= 0.50 mm: unlocks */
    feed(&m, t0 + hold_t + 8000000ULL, t0 + hold_t + 8000000ULL, &p, 1);
    TPP_CHECK(tpp_model_pointer_tracking(&m));

    /* Reversal cushion compensated to 0.0 mm: immediate reverse emits motion without 0.1875 mm hold. */
    p.x_mm = 51.02;
    tpp_model_output_t fwd = feed(&m, t0 + hold_t + 16000000ULL, t0 + hold_t + 16000000ULL, &p, 1);
    TPP_CHECK(fwd.ptr_dx_pt > 0.0);
    p.x_mm = 50.94; /* -0.08 mm reversal (< 2 * 0.1875 mm, > 0.0 mm) */
    tpp_model_output_t rev = feed(&m, t0 + hold_t + 24000000ULL, t0 + hold_t + 24000000ULL, &p, 1);
    TPP_CHECK(rev.ptr_dx_pt < 0.0);

    /* Scroll 1.62 - 0.40 = 1.22 mm. */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_firmware_deadband_mm(&m, 0.40);
    tpp_contact_t s[2] = {
        tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 45.0, 30.0, 0.0),
        tpp_make_contact(11, TPP_CONTACT_MAKE_TOUCH, 63.0, 30.0, 0.0),
    };
    feed(&m, t0, t0, s, 2);
    s[0].state = TPP_CONTACT_TOUCHING;
    s[1].state = TPP_CONTACT_TOUCHING;
    s[0].y_mm = 31.18; /* 1.18 mm < 1.22 mm */
    s[1].y_mm = 31.18;
    feed(&m, t0 + hold_t, t0 + hold_t, s, 2);
    TPP_CHECK(!tpp_model_scroll_active(&m));

    s[0].y_mm = 31.25; /* 1.25 mm >= 1.22 mm */
    s[1].y_mm = 31.25;
    tpp_model_output_t s_out = feed(&m, t0 + hold_t + 8000000ULL, t0 + hold_t + 8000000ULL, s, 2);
    TPP_CHECK(tpp_model_scroll_active(&m));
    TPP_CHECK_EQ_I64(s_out.scroll_phase, TPP_MODEL_PHASE_BEGAN);

    /* 2. Fast-swipe cap: touchdown_fast_mm (0.25) never widens a smaller pointer_touchdown_mm (0.15). */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_deadbands(&m, 0.15, 1.62, 0.1875);
    p = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 35.0, 0.0);
    feed(&m, t0, t0, &p, 1);
    p.state = TPP_CONTACT_TOUCHING;
    p.x_mm = 50.18; /* 0.18 mm in 2 ms => 90 mm/s (> touchdown_speed_hi_mm_s), > 0.15 mm but < 0.25 mm */
    feed(&m, t0 + 16000000ULL, t0 + 16000000ULL, &p, 1);
    p.x_mm = 50.20; /* still < 0.25 mm, >= 0.15 mm, high speed in last step */
    feed(&m, t0 + 18000000ULL, t0 + 18000000ULL, &p, 1);
    TPP_CHECK(tpp_model_pointer_tracking(&m));

    /* 3. Tap-safety floor: firmware_deadband_mm >= target_mm > 0 clamps to min(0.05, target_mm). */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_firmware_deadband_mm(&m, 0.40);
    tpp_model_set_deadbands(&m, 0.40, 0.40, 0.0);
    s[0] = tpp_make_contact(20, TPP_CONTACT_MAKE_TOUCH, 45.0, 30.0, 0.0);
    s[1] = tpp_make_contact(21, TPP_CONTACT_MAKE_TOUCH, 63.0, 30.0, 0.0);
    feed(&m, t0, t0, s, 2);
    s[0].state = TPP_CONTACT_TOUCHING;
    s[1].state = TPP_CONTACT_TOUCHING;
    feed(&m, t0 + hold_t, t0 + hold_t, s, 2);
    TPP_CHECK(!tpp_model_scroll_active(&m)); /* 0.0 mm stays locked */
    s[0].y_mm = 30.083; /* 1 step at 12 steps/mm >= 0.05 mm floor */
    s[1].y_mm = 30.083;
    feed(&m, t0 + hold_t + 8000000ULL, t0 + hold_t + 8000000ULL, s, 2);
    TPP_CHECK(tpp_model_scroll_active(&m));

    /* target_mm < 0.05 mm uses target_mm as floor rather than inflating to 0.05 mm. */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_firmware_deadband_mm(&m, 0.40);
    tpp_model_set_deadbands(&m, 0.03, 0.03, 0.0);
    s[0] = tpp_make_contact(22, TPP_CONTACT_MAKE_TOUCH, 45.0, 30.0, 0.0);
    s[1] = tpp_make_contact(23, TPP_CONTACT_MAKE_TOUCH, 63.0, 30.0, 0.0);
    feed(&m, t0, t0, s, 2);
    s[0].state = TPP_CONTACT_TOUCHING;
    s[1].state = TPP_CONTACT_TOUCHING;
    s[0].y_mm = 30.02;
    s[1].y_mm = 30.02;
    feed(&m, t0 + hold_t, t0 + hold_t, s, 2);
    TPP_CHECK(!tpp_model_scroll_active(&m));
    s[0].y_mm = 30.04;
    s[1].y_mm = 30.04;
    feed(&m, t0 + hold_t + 8000000ULL, t0 + hold_t + 8000000ULL, s, 2);
    TPP_CHECK(tpp_model_scroll_active(&m));

    /* 4. Explicit target_mm == 0.0 unlocks stationary when pinch is disabled, and waits for
     *    first non-zero parallel motion when pinch is enabled so stationary landings can pinch.
     */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_firmware_deadband_mm(&m, 0.40);
    tpp_model_set_deadbands(&m, 0.0, 0.0, 0.0);
    s[0] = tpp_make_contact(24, TPP_CONTACT_MAKE_TOUCH, 45.0, 30.0, 0.0);
    s[1] = tpp_make_contact(25, TPP_CONTACT_MAKE_TOUCH, 63.0, 30.0, 0.0);
    feed(&m, t0, t0, s, 2);
    s[0].state = TPP_CONTACT_TOUCHING;
    s[1].state = TPP_CONTACT_TOUCHING;
    feed(&m, t0 + hold_t, t0 + hold_t, s, 2);
    TPP_CHECK(!tpp_model_scroll_active(&m));
    s[0].y_mm += 0.02;
    s[1].y_mm += 0.02;
    feed(&m, t0 + hold_t + 8000000ULL, t0 + hold_t + 8000000ULL, s, 2);
    TPP_CHECK(tpp_model_scroll_active(&m));

    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_firmware_deadband_mm(&m, 0.40);
    tpp_model_set_deadbands(&m, 0.0, 0.0, 0.0);
    tpp_model_set_pinch_enabled(&m, false);
    s[0] = tpp_make_contact(26, TPP_CONTACT_MAKE_TOUCH, 45.0, 30.0, 0.0);
    s[1] = tpp_make_contact(27, TPP_CONTACT_MAKE_TOUCH, 63.0, 30.0, 0.0);
    feed(&m, t0, t0, s, 2);
    s[0].state = TPP_CONTACT_TOUCHING;
    s[1].state = TPP_CONTACT_TOUCHING;
    feed(&m, t0 + hold_t, t0 + hold_t, s, 2);
    TPP_CHECK(tpp_model_scroll_active(&m));
}

static void test_pinch_classification_rotation_and_stability(void) {
    const uint64_t dt = 8000000ULL;
    const uint64_t t0 = 1000000000ULL;
    tpp_model_t m;
    tpp_model_output_t out;

    /* 1. Symmetric pinch-out unlocks cleanly at scale = 1.0, then zooms, rotates clockwise,
     *    pans (+x right, +y down), survives slot-order swap, survives > 100 ms pause,
     *    and holds rotation at 0.0 when fingers close below 0.5 * min_span_mm.
     */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_contact_t cs[2] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 45.0, 36.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 65.0, 36.0, 0.6),
    };
    out = feed(&m, t0, t0, cs, 2);
    TPP_CHECK_EQ_I64(out.pinch_fingers, 0);

    /* Expand from 20 mm to 22.4 mm after holdoff -> unlocks pinch at scale = 1.0, zero scroll. */
    cs[0].state = TPP_CONTACT_TOUCHING;
    cs[1].state = TPP_CONTACT_TOUCHING;
    cs[0].x_mm = 43.8;
    cs[1].x_mm = 66.2;
    out = feed(&m, t0 + 3ULL * dt, t0 + 3ULL * dt, cs, 2);
    TPP_CHECK_EQ_I64(out.pinch_fingers, 2);
    TPP_CHECK_NEAR(out.pinch_scale, 1.0, 1e-9);
    TPP_CHECK_NEAR(out.pinch_dx_mm, 0.0, 1e-9);
    TPP_CHECK_NEAR(out.pinch_dy_mm, 0.0, 1e-9);
    TPP_CHECK_NEAR(out.pinch_rotation_deg, 0.0, 1e-9);
    TPP_CHECK(!tpp_model_scroll_active(&m));
    TPP_CHECK(tpp_model_pinch_active(&m));

    /* Expand further to 44.8 mm (2x begin distance) while translating (+2 mm right, +3 mm up -> dy = -3). */
    cs[0].x_mm = 34.6;
    cs[0].y_mm = 39.0;
    cs[1].x_mm = 79.4;
    cs[1].y_mm = 39.0;
    out = feed(&m, t0 + 4ULL * dt, t0 + 4ULL * dt, cs, 2);
    TPP_CHECK_EQ_I64(out.pinch_fingers, 2);
    TPP_CHECK_NEAR(out.pinch_scale, 2.0, 1e-6);
    TPP_CHECK_NEAR(out.pinch_dx_mm, 2.0, 1e-6);
    TPP_CHECK_NEAR(out.pinch_dy_mm, -3.0, 1e-6);
    TPP_CHECK_NEAR(out.pinch_rotation_deg, 0.0, 1e-6);

    /* Transition into 90-degree clockwise rotation (right finger moves down, left moves up)
     * with reversed contact array order to verify slot-swap invariance.
     */
    tpp_contact_t swapped[2] = {
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 57.0, 39.0 - 22.4, 0.6),
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 57.0, 39.0 + 22.4, 0.6),
    };
    out = feed(&m, t0 + 5ULL * dt, t0 + 5ULL * dt, swapped, 2);
    TPP_CHECK_EQ_I64(out.pinch_fingers, 2);
    TPP_CHECK_NEAR(out.pinch_scale, 2.0, 1e-6);
    TPP_CHECK_NEAR(out.pinch_rotation_deg, 90.0, 1e-5);

    /* Pause > 100 ms mid-pinch: scale must stay intact rather than resetting. */
    out = feed(&m, t0 + 5ULL * dt + 200000000ULL, t0 + 5ULL * dt + 200000000ULL, swapped, 2);
    TPP_CHECK_EQ_I64(out.pinch_fingers, 2);
    TPP_CHECK_NEAR(out.pinch_scale, 2.0, 1e-6);
    TPP_CHECK_NEAR(out.pinch_rotation_deg, 0.0, 1e-9);

    /* Pinch fingers nearly coincident (< 2.5 mm): scale stays positive and rotation holds 0.0. */
    swapped[0].x_mm = 57.0 + 0.5;
    swapped[0].y_mm = 39.0;
    swapped[1].x_mm = 57.0 - 0.5;
    swapped[1].y_mm = 39.0;
    out = feed(&m, t0 + 5ULL * dt + 208000000ULL, t0 + 5ULL * dt + 208000000ULL, swapped, 2);
    TPP_CHECK_EQ_I64(out.pinch_fingers, 2);
    TPP_CHECK(out.pinch_scale > 0.0 && out.pinch_scale < 0.1);
    TPP_CHECK_NEAR(out.pinch_rotation_deg, 0.0, 1e-9);

    /* 2. Thumb-anchored radial pinch with PixArt 0.40 mm deadband (effective scroll threshold 1.22 mm):
     *    centroid moves 1.25 mm when index moves 2.5 mm radially, yet pinch must win over scroll.
     */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_firmware_deadband_mm(&m, 0.40);
    tpp_contact_t ta[2] = {
        tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 45.0, 30.0, 0.6),
        tpp_make_contact(11, TPP_CONTACT_MAKE_TOUCH, 65.0, 30.0, 0.6),
    };
    feed(&m, t0, t0, ta, 2);
    ta[0].state = TPP_CONTACT_TOUCHING;
    ta[1].state = TPP_CONTACT_TOUCHING;
    for (int k = 1; k <= 6; k++) {
        ta[1].x_mm = 65.0 + 0.45 * (double)k; /* reaches +2.70 mm radially while thumb stays at 45.0 */
        out = feed(&m, t0 + (uint64_t)(k + 2) * dt, t0 + (uint64_t)(k + 2) * dt, ta, 2);
        TPP_CHECK(!tpp_model_scroll_active(&m));
    }
    TPP_CHECK(tpp_model_pinch_active(&m));
    TPP_CHECK_EQ_I64(out.pinch_fingers, 2);

    /* 3. Pure rotation unlocks once both rotate_deg (>= 8 deg) and rotate_arc_mm (>= 2.2 mm) pass,
     *    while close-finger jitter (10 mm span, 1 mm tangent = 5.7 deg and 1.0 mm arc) stays held.
     */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_contact_t close_rot[2] = {
        tpp_make_contact(20, TPP_CONTACT_MAKE_TOUCH, 50.0, 36.0, 0.6),
        tpp_make_contact(21, TPP_CONTACT_MAKE_TOUCH, 60.0, 36.0, 0.6),
    };
    feed(&m, t0, t0, close_rot, 2);
    close_rot[0].state = TPP_CONTACT_TOUCHING;
    close_rot[1].state = TPP_CONTACT_TOUCHING;
    close_rot[1].y_mm = 35.0; /* 1 mm tangent -> 5.7 deg, 1.0 mm arc -> must not unlock */
    out = feed(&m, t0 + 3ULL * dt, t0 + 3ULL * dt, close_rot, 2);
    TPP_CHECK(!tpp_model_pinch_active(&m));
    TPP_CHECK(!tpp_model_scroll_active(&m));

    /* Constant-distance 15-degree clockwise twist on a 25 mm span (arc ~6.5 mm) unlocks pinch. */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    const double r = 12.5;
    tpp_contact_t rot[2] = {
        tpp_make_contact(22, TPP_CONTACT_MAKE_TOUCH, 55.0 - r, 36.0, 0.6),
        tpp_make_contact(23, TPP_CONTACT_MAKE_TOUCH, 55.0 + r, 36.0, 0.6),
    };
    feed(&m, t0, t0, rot, 2);
    rot[0].state = TPP_CONTACT_TOUCHING;
    rot[1].state = TPP_CONTACT_TOUCHING;
    double a1 = -15.0 * (3.14159265358979323846 / 180.0); /* clockwise in +y-up */
    rot[0].x_mm = 55.0 - r * cos(a1);
    rot[0].y_mm = 36.0 - r * sin(a1);
    rot[1].x_mm = 55.0 + r * cos(a1);
    rot[1].y_mm = 36.0 + r * sin(a1);
    out = feed(&m, t0 + 3ULL * dt, t0 + 3ULL * dt, rot, 2);
    TPP_CHECK(tpp_model_pinch_active(&m));
    TPP_CHECK_NEAR(out.pinch_scale, 1.0, 1e-6);

    double a2 = -25.0 * (3.14159265358979323846 / 180.0);
    rot[0].x_mm = 55.0 - r * cos(a2);
    rot[0].y_mm = 36.0 - r * sin(a2);
    rot[1].x_mm = 55.0 + r * cos(a2);
    rot[1].y_mm = 36.0 + r * sin(a2);
    out = feed(&m, t0 + 4ULL * dt, t0 + 4ULL * dt, rot, 2);
    TPP_CHECK_NEAR(out.pinch_rotation_deg, 10.0, 1e-4);

    /* 4. Parallel / fast-flick / lagging-finger scrolls unlock scroll with zero false pinch,
     *    even when splay reaches >= 2.0 mm during a fast flick or one finger lags vertically.
     */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_firmware_deadband_mm(&m, 0.40);
    tpp_contact_t sc[2] = {
        tpp_make_contact(30, TPP_CONTACT_MAKE_TOUCH, 45.0, 30.0, 0.6),
        tpp_make_contact(31, TPP_CONTACT_MAKE_TOUCH, 65.0, 30.0, 0.6),
    };
    feed(&m, t0, t0, sc, 2);
    sc[0].state = TPP_CONTACT_TOUCHING;
    sc[1].state = TPP_CONTACT_TOUCHING;
    sc[0].y_mm = 31.10; /* +1.10 mm */
    sc[1].y_mm = 31.50; /* +1.50 mm -> trans=1.30 >= 1.22, rel=0.40 <= 1.5 * 1.30 */
    out = feed(&m, t0 + 3ULL * dt, t0 + 3ULL * dt, sc, 2);
    TPP_CHECK(tpp_model_scroll_active(&m));
    TPP_CHECK(!tpp_model_pinch_active(&m));

    /* Fast parallel flick with 2.4 mm finger splay (trans=10.5 mm >> rel=2.4 mm): scroll wins. */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_contact_t flick[2] = {
        tpp_make_contact(32, TPP_CONTACT_MAKE_TOUCH, 45.0, 20.0, 0.6),
        tpp_make_contact(33, TPP_CONTACT_MAKE_TOUCH, 65.0, 20.0, 0.6),
    };
    feed(&m, t0, t0, flick, 2);
    flick[0].state = TPP_CONTACT_TOUCHING;
    flick[1].state = TPP_CONTACT_TOUCHING;
    flick[0].x_mm = 43.8;
    flick[0].y_mm = 30.5;
    flick[1].x_mm = 66.2;
    flick[1].y_mm = 30.5;
    out = feed(&m, t0 + 3ULL * dt, t0 + 3ULL * dt, flick, 2);
    TPP_CHECK(tpp_model_scroll_active(&m));
    TPP_CHECK(!tpp_model_pinch_active(&m));

    /* Same-direction lagging vertical slide (dp0=(0,+0.5), dp1=(0,+4.8), dot > 0): no false rotate. */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_contact_t lag[2] = {
        tpp_make_contact(34, TPP_CONTACT_MAKE_TOUCH, 45.0, 20.0, 0.6),
        tpp_make_contact(35, TPP_CONTACT_MAKE_TOUCH, 63.0, 20.0, 0.6),
    };
    feed(&m, t0, t0, lag, 2);
    lag[0].state = TPP_CONTACT_TOUCHING;
    lag[1].state = TPP_CONTACT_TOUCHING;
    lag[0].y_mm = 20.5;
    lag[1].y_mm = 24.8;
    out = feed(&m, t0 + 3ULL * dt, t0 + 3ULL * dt, lag, 2);
    TPP_CHECK(!tpp_model_pinch_active(&m));
}

static void test_pinch_span_guard_scroll_methods_and_lockout(void) {
    const uint64_t dt = 8000000ULL;
    const uint64_t t0 = 2000000000ULL;
    tpp_model_t m;
    tpp_model_output_t out;

    /* 1. Active pinch spreading past scroll_max_span_mm (65 mm -> 86 mm) stays active,
     *    and 2-to-1 lift locks out the remaining finger with zero pointer jump or momentum.
     */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_contact_t cs[2] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 40.0, 36.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 60.0, 36.0, 0.6),
    };
    feed(&m, t0, t0, cs, 2);
    cs[0].state = TPP_CONTACT_TOUCHING;
    cs[1].state = TPP_CONTACT_TOUCHING;
    cs[0].x_mm = 38.5;
    cs[1].x_mm = 61.5; /* span 23 mm -> unlocks pinch */
    feed(&m, t0 + 3ULL * dt, t0 + 3ULL * dt, cs, 2);
    TPP_CHECK(tpp_model_pinch_active(&m));

    cs[0].x_mm = 13.0;
    cs[1].x_mm = 99.0; /* span 86 mm > 65 mm */
    out = feed(&m, t0 + 4ULL * dt, t0 + 4ULL * dt, cs, 2);
    TPP_CHECK_EQ_I64(out.pinch_fingers, 2);
    TPP_CHECK(out.pinch_scale > 3.5);

    /* Lift one finger, move the other rapidly -> locked out (zero pointer motion, zero momentum). */
    for (int k = 1; k <= 4; k++) {
        tpp_contact_t one = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 13.0 + 3.0 * k, 36.0, 0.6);
        out = feed(&m, t0 + (uint64_t)(4 + k) * dt, t0 + (uint64_t)(4 + k) * dt, &one, 1);
        TPP_CHECK_EQ_I64(out.pinch_fingers, 0);
        TPP_CHECK_NEAR(out.ptr_dx_pt, 0.0, 1e-9);
        TPP_CHECK(!out.in_momentum);
    }

    /* 2. Interior wide touchdown (75 mm, between 65 mm and 80 mm): pinch-in works,
     *    but parallel scroll is refused so scroll_max_span_mm = 65 mm stays strict.
     */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_contact_t wide_scroll[2] = {
        tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 18.0, 36.0, 0.6),
        tpp_make_contact(11, TPP_CONTACT_MAKE_TOUCH, 93.0, 36.0, 0.6), /* 75 mm, both interior */
    };
    feed(&m, t0, t0, wide_scroll, 2);
    wide_scroll[0].state = TPP_CONTACT_TOUCHING;
    wide_scroll[1].state = TPP_CONTACT_TOUCHING;
    for (int k = 1; k <= 6; k++) {
        wide_scroll[0].y_mm = 36.0 + 1.5 * k;
        wide_scroll[1].y_mm = 36.0 + 1.5 * k;
        out = feed(&m, t0 + (uint64_t)(k + 2) * dt, t0 + (uint64_t)(k + 2) * dt, wide_scroll, 2);
        TPP_CHECK(!tpp_model_scroll_active(&m));
        TPP_CHECK(!tpp_model_pinch_active(&m));
    }

    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_contact_t wide_pinch[2] = {
        tpp_make_contact(12, TPP_CONTACT_MAKE_TOUCH, 18.0, 36.0, 0.6),
        tpp_make_contact(13, TPP_CONTACT_MAKE_TOUCH, 93.0, 36.0, 0.6), /* 75 mm */
    };
    feed(&m, t0, t0, wide_pinch, 2);
    wide_pinch[0].state = TPP_CONTACT_TOUCHING;
    wide_pinch[1].state = TPP_CONTACT_TOUCHING;
    wide_pinch[0].x_mm = 20.0;
    wide_pinch[1].x_mm = 91.0; /* delta_d = 4 mm */
    out = feed(&m, t0 + 3ULL * dt, t0 + 3ULL * dt, wide_pinch, 2);
    TPP_CHECK(tpp_model_pinch_active(&m));
    TPP_CHECK_EQ_I64(out.pinch_fingers, 2);

    /* 3. Side-margin palm + finger at 75 mm still rejects the edge contact and tracks pointer. */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    double palm_ptr_dx = 0.0;
    for (int k = 0; k < 10; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t palm_pair[2] = {
            tpp_make_contact(20, st, 6.0, 36.0, 0.7), /* inside 12 mm side palm margin */
            tpp_make_contact(21, st, 81.0 + 1.2 * k, 36.0, 0.6),
        };
        out = feed(&m, t0 + (uint64_t)k * dt, t0 + (uint64_t)k * dt, palm_pair, 2);
        TPP_CHECK(!tpp_model_pinch_active(&m));
        palm_ptr_dx += fabs(out.ptr_dx_pt);
    }
    TPP_CHECK(palm_ptr_dx > 10.0);

    /* 4. Pinch still works when scroll_method == TPP_SCROLL_NONE. */
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_scroll_method(&m, TPP_SCROLL_NONE);
    tpp_contact_t ns[2] = {
        tpp_make_contact(30, TPP_CONTACT_MAKE_TOUCH, 45.0, 36.0, 0.6),
        tpp_make_contact(31, TPP_CONTACT_MAKE_TOUCH, 65.0, 36.0, 0.6),
    };
    feed(&m, t0, t0, ns, 2);
    ns[0].state = TPP_CONTACT_TOUCHING;
    ns[1].state = TPP_CONTACT_TOUCHING;
    ns[0].x_mm = 43.0;
    ns[1].x_mm = 67.0;
    out = feed(&m, t0 + 3ULL * dt, t0 + 3ULL * dt, ns, 2);
    TPP_CHECK(tpp_model_pinch_active(&m));
    TPP_CHECK(!tpp_model_scroll_active(&m));
}

static void test_bottom_strip_and_contact_predicates(void) {
    /* Bottom strip scales at 15% up to 10 mm and rejects non-positive / non-finite heights. */
    TPP_CHECK_NEAR(tpp_bottom_strip_height_mm(40.0), 6.0, 1e-12);
    TPP_CHECK_NEAR(tpp_bottom_strip_height_mm(100.0), TPP_BOTTOM_STRIP_MAX_HEIGHT_MM, 1e-12);
    TPP_CHECK_NEAR(tpp_bottom_strip_height_mm(0.0), 0.0, 1e-12);
    TPP_CHECK_NEAR(tpp_bottom_strip_height_mm(-20.0), 0.0, 1e-12);
    TPP_CHECK_NEAR(tpp_bottom_strip_height_mm(NAN), 0.0, 1e-12);
    TPP_CHECK_NEAR(tpp_bottom_strip_height_mm(INFINITY), 0.0, 1e-12);
    TPP_CHECK_NEAR(tpp_bottom_strip_height_mm(-INFINITY), 0.0, 1e-12);

    /* Contact coordinate and valid-touch predicates enforce NULL, state, and finiteness. */
    TPP_CHECK(!tpp_contact_coords_valid(NULL));
    TPP_CHECK(!tpp_contact_is_valid_touch(NULL));

    tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 25.0, 30.0, 0.5);
    TPP_CHECK(tpp_contact_coords_valid(&c));
    TPP_CHECK(tpp_contact_is_valid_touch(&c));

    c.state = TPP_CONTACT_TOUCHING;
    TPP_CHECK(tpp_contact_is_valid_touch(&c));

    c.state = TPP_CONTACT_HOVER;
    TPP_CHECK(tpp_contact_coords_valid(&c));
    TPP_CHECK(!tpp_contact_is_valid_touch(&c));

    c.state = TPP_CONTACT_BREAK_TOUCH;
    TPP_CHECK(tpp_contact_coords_valid(&c));
    TPP_CHECK(!tpp_contact_is_valid_touch(&c));

    c.state = TPP_CONTACT_TOUCHING;
    c.x_mm = NAN;
    TPP_CHECK(!tpp_contact_coords_valid(&c));
    TPP_CHECK(!tpp_contact_is_valid_touch(&c));

    c.x_mm = 25.0;
    c.y_mm = INFINITY;
    TPP_CHECK(!tpp_contact_coords_valid(&c));
    TPP_CHECK(!tpp_contact_is_valid_touch(&c));
}

static void test_model_init_invalid_params_and_duplicate_gesture_ids(void) {
    /* 1. Invalid params passed to tpp_model_init fall back cleanly to defaults. */
    tpp_params_t def_params;
    TPP_REQUIRE(tpp_params_default(&def_params, sizeof(def_params)));
    tpp_params_t bad = def_params;
    bad.momentum.tau_s = -1.0;

    tpp_model_t m;
    tpp_model_init(&m, 120.0, 80.0, true, &bad);
    TPP_CHECK(tpp_params_validate(&m.params, sizeof(m.params)));
    TPP_CHECK_NEAR(m.params.momentum.tau_s, def_params.momentum.tau_s, 1e-12);

    /* 2. tpp_model_eligible_fingers handles NULL and tracks active eligible count. */
    TPP_CHECK_EQ_I64(tpp_model_eligible_fingers(NULL), 0);
    TPP_CHECK_EQ_I64(tpp_model_eligible_fingers(&m), 0);

    /* 3. Duplicate contact IDs in a 3-finger gesture break ID-set continuity instead of jumping. */
    const uint64_t t0 = 1000000000ULL;
    const uint64_t dt = 8000000ULL;
    tpp_contact_t f1[3] = {
        tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 40.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 55.0, 40.0, 0.6),
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 70.0, 40.0, 0.6),
    };
    tpp_model_output_t out = feed(&m, t0, t0, f1, 3);
    TPP_CHECK_EQ_I64(tpp_model_eligible_fingers(&m), 3);
    TPP_CHECK_EQ_I64(out.gesture_fingers, 3);
    TPP_CHECK_NEAR(out.gesture_dx_mm, 0.0, 1e-12);
    TPP_CHECK_NEAR(out.gesture_dy_mm, 0.0, 1e-12);

    /* Replace contact 3 with a duplicate of contact 1 shifted right; bijection must reject match. */
    tpp_contact_t f2_dup[3] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 50.0, 40.0, 0.6),
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 65.0, 40.0, 0.6),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 80.0, 40.0, 0.6),
    };
    out = feed(&m, t0 + dt, t0 + dt, f2_dup, 3);
    TPP_CHECK_EQ_I64(out.gesture_fingers, 3);
    TPP_CHECK_NEAR(out.gesture_dx_mm, 0.0, 1e-12);
    TPP_CHECK_NEAR(out.gesture_dy_mm, 0.0, 1e-12);
}

static void run_chatter_scroll_sweep(double hz,
                                     double tau_s,
                                     double *total_pt_out,
                                     double *vel_std_out) {
    tpp_model_t m;
    tpp_model_init(&m, 111.42, 73.0, true, NULL);
    tpp_model_set_deadbands(&m, 0.90, 1.62, 0.0);
    tpp_model_set_scroll_friction_tau_s(&m, tau_s);

    const double dt_s = 1.0 / hz;
    const uint64_t dt_ns = (uint64_t)llround(1e9 / hz);
    const int n_steps = (int)llround(1.0 * hz);
    const double base_v = 12.0;
    const double freq_hz = 7.0;
    const double amp_mm = 0.18;

    double sum_v = 0.0;
    double sum_v2 = 0.0;
    int n_samples = 0;
    double total_pt = 0.0;

    for (int i = 0; i <= n_steps; i++) {
        double t_s = i * dt_s;
        uint64_t t_ns = 1000000000ULL + (uint64_t)i * dt_ns;
        double y = 10.0 + base_v * t_s + amp_mm * sin(TPP_TWO_PI * freq_hz * t_s);
        tpp_contact_state_t st = (i == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 45.0, y, 0.6),
            tpp_make_contact(2, st, 63.0, y, 0.6),
        };
        tpp_model_output_t out = feed(&m, t_ns, t_ns, cs, 2);
        if (t_s >= 0.30) {
            double v_pt_s = -out.scroll_dy_pt / dt_s;
            sum_v += v_pt_s;
            sum_v2 += v_pt_s * v_pt_s;
            n_samples++;
            total_pt += -out.scroll_dy_pt;
        }
    }

    double mean = (n_samples > 0) ? (sum_v / (double)n_samples) : 0.0;
    double var = (n_samples > 0) ? fmax(0.0, (sum_v2 / (double)n_samples) - mean * mean) : 0.0;
    *total_pt_out = total_pt;
    *vel_std_out = sqrt(var);
}

static void test_scroll_friction_smoothing_invariants(void) {
    /* 1. Bit-for-bit bypass when scroll_friction_smooth_tau_s == 0.0. */
    {
        tpp_model_t m_default;
        tpp_model_t m_explicit_zero;
        tpp_model_init(&m_default, 111.42, 73.0, true, NULL);
        tpp_model_init(&m_explicit_zero, 111.42, 73.0, true, NULL);
        tpp_model_set_scroll_friction_tau_s(&m_explicit_zero, 0.0);

        for (int i = 0; i < 60; i++) {
            uint64_t t_ns = 1000000000ULL + (uint64_t)i * 7000000ULL;
            double y = 10.0 + 0.12 * i + 0.15 * sin(0.35 * i);
            tpp_contact_state_t st = (i == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, st, 45.0, y, 0.6),
                tpp_make_contact(2, st, 63.0, y, 0.6),
            };
            tpp_model_output_t a = feed(&m_default, t_ns, t_ns, cs, 2);
            tpp_model_output_t b = feed(&m_explicit_zero, t_ns, t_ns, cs, 2);
            TPP_CHECK(a.scroll_dx_pt == b.scroll_dx_pt);
            TPP_CHECK(a.scroll_dy_pt == b.scroll_dy_pt);
        }
    }

    /* 2. Chatter attenuation and rate invariance across 60, 90, 142, and 240 Hz. */
    {
        const double rates[4] = { 60.0, 90.0, 142.0, 240.0 };
        double totals[4] = { 0 };
        for (int r = 0; r < 4; r++) {
            double raw_total = 0.0, raw_std = 0.0;
            double sm_total = 0.0, sm_std = 0.0;
            run_chatter_scroll_sweep(rates[r], 0.0, &raw_total, &raw_std);
            run_chatter_scroll_sweep(rates[r], TPP_DEFAULT_FRICTION_SMOOTH_TAU_S,
                                     &sm_total, &sm_std);
            TPP_CHECK(raw_std > 10.0);
            TPP_CHECK(sm_std < 0.65 * raw_std);
            TPP_CHECK(fabs(sm_total - raw_total) / fmax(raw_total, 1.0) < 0.12);
            totals[r] = sm_total;
        }
        for (int r = 1; r < 4; r++) {
            TPP_CHECK(fabs(totals[r] - totals[0]) / fmax(totals[0], 1.0) < 0.08);
        }
    }

    /* 3. Zero backward recoil on stop even with reversal_cushion_mm == 0 and fw deadband 0.40 mm,
     * plus BREAK_TOUCH lift after a stop emits no bogus -bias_mm jump.
     */
    {
        tpp_model_t m;
        tpp_model_init(&m, 111.42, 73.0, true, NULL);
        tpp_model_set_firmware_deadband_mm(&m, 0.40);
        tpp_model_set_deadbands(&m, 0.90, 1.62, 0.1875);
        tpp_model_set_scroll_friction_tau_s(&m, TPP_DEFAULT_FRICTION_SMOOTH_TAU_S);

        const uint64_t dt_ns = 7000000ULL;
        uint64_t t = 1000000000ULL;
        double y = 15.0;
        double forward_total = 0.0;
        for (int i = 0; i < 45; i++) {
            tpp_contact_state_t st = (i == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, st, 45.0, y, 0.6),
                tpp_make_contact(2, st, 63.0, y, 0.6),
            };
            tpp_model_output_t out = feed(&m, t, t, cs, 2);
            forward_total += -out.scroll_dy_pt;
            y += 25.0 * 0.007;
            t += dt_ns;
        }
        TPP_CHECK(forward_total > 20.0);

        /* Hold stationary for 210 ms: must emit zero backward scroll (+scroll_dy_pt). */
        double stop_y = y - 25.0 * 0.007;
        for (int i = 0; i < 30; i++) {
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, TPP_CONTACT_TOUCHING, 45.0, stop_y, 0.6),
                tpp_make_contact(2, TPP_CONTACT_TOUCHING, 63.0, stop_y, 0.6),
            };
            tpp_model_output_t out = feed(&m, t, t, cs, 2);
            TPP_CHECK(out.scroll_dy_pt <= 1e-9);
            t += dt_ns;
        }

        /* Lift with BREAK_TOUCH at the exact stationary stop_y: must not jump by -bias_mm. */
        tpp_contact_t lift_cs[2] = {
            tpp_make_contact(1, TPP_CONTACT_BREAK_TOUCH, 45.0, stop_y, 0.6),
            tpp_make_contact(2, TPP_CONTACT_BREAK_TOUCH, 63.0, stop_y, 0.6),
        };
        tpp_model_output_t lift_out = feed(&m, t, t, lift_cs, 2);
        TPP_CHECK_NEAR(lift_out.scroll_dy_pt, 0.0, 1e-9);
    }

    /* 4. Continuous reversal snap: no forward lurch and no single-frame spike on abrupt reversal. */
    {
        tpp_model_t m;
        tpp_model_init(&m, 111.42, 73.0, true, NULL);
        tpp_model_set_deadbands(&m, 0.90, 1.62, 0.0);
        tpp_model_set_scroll_friction_tau_s(&m, TPP_DEFAULT_FRICTION_SMOOTH_TAU_S);

        const uint64_t dt_ns = 7000000ULL;
        uint64_t t = 1000000000ULL;
        double y = 15.0;
        for (int i = 0; i < 40; i++) {
            tpp_contact_state_t st = (i == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, st, 45.0, y, 0.6),
                tpp_make_contact(2, st, 63.0, y, 0.6),
            };
            (void)feed(&m, t, t, cs, 2);
            y += 25.0 * 0.007;
            t += dt_ns;
        }

        double max_rev_step = 0.0;
        double steady_rev_sum = 0.0;
        int steady_rev_n = 0;
        for (int i = 0; i < 35; i++) {
            y -= 20.0 * 0.007;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, TPP_CONTACT_TOUCHING, 45.0, y, 0.6),
                tpp_make_contact(2, TPP_CONTACT_TOUCHING, 63.0, y, 0.6),
            };
            tpp_model_output_t out = feed(&m, t, t, cs, 2);
            if (out.scroll_dy_pt > max_rev_step) max_rev_step = out.scroll_dy_pt;
            if (i >= 15) {
                steady_rev_sum += out.scroll_dy_pt;
                steady_rev_n++;
            }
            t += dt_ns;
        }
        double steady_rev_mean = steady_rev_sum / (double)steady_rev_n;
        TPP_CHECK(steady_rev_mean > 1.0);
        TPP_CHECK(max_rev_step < 2.2 * steady_rev_mean);
    }

    /* 5. Raw momentum launch velocity is unchanged by friction smoothing. */
    {
        double launch_speeds[2] = { 0.0, 0.0 };
        const double taus[2] = { 0.0, TPP_DEFAULT_FRICTION_SMOOTH_TAU_S };
        for (int k = 0; k < 2; k++) {
            tpp_model_t m;
            tpp_model_init(&m, 111.42, 73.0, true, NULL);
            tpp_model_set_scroll_friction_tau_s(&m, taus[k]);
            uint64_t t = 1000000000ULL;
            for (int i = 0; i < 16; i++) {
                double y = 12.0 + 1.8 * i;
                tpp_contact_state_t st = (i == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
                tpp_contact_t cs[2] = {
                    tpp_make_contact(1, st, 45.0, y, 0.6),
                    tpp_make_contact(2, st, 63.0, y, 0.6),
                };
                (void)feed(&m, t, t, cs, 2);
                t += 7000000ULL;
            }
            tpp_model_output_t lift = feed(&m, t, t, NULL, 0);
            TPP_CHECK(lift.in_momentum);
            launch_speeds[k] = lift.momentum_speed_pt_s;
        }
        TPP_CHECK_NEAR(launch_speeds[0], launch_speeds[1], 1e-9);
    }

    /* 6. Diagonal 45-degree phase lock and edge scroll contact-swap reset. */
    {
        tpp_model_t m;
        tpp_model_init(&m, 111.42, 73.0, true, NULL);
        tpp_model_set_scroll_friction_tau_s(&m, TPP_DEFAULT_FRICTION_SMOOTH_TAU_S);
        uint64_t t = 1000000000ULL;
        for (int i = 0; i < 30; i++) {
            double d = 0.14 * i + 0.10 * sin(0.4 * i);
            tpp_contact_state_t st = (i == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t cs[2] = {
                tpp_make_contact(1, st, 35.0 + d, 20.0 + d, 0.6),
                tpp_make_contact(2, st, 53.0 + d, 20.0 + d, 0.6),
            };
            tpp_model_output_t out = feed(&m, t, t, cs, 2);
            if (out.scroll_phase == TPP_MODEL_PHASE_CHANGED) {
                TPP_CHECK_NEAR(fabs(out.scroll_dx_pt), fabs(out.scroll_dy_pt), 1e-9);
            }
            t += 7000000ULL;
        }

        /* Edge scroll active tracking + contact ID swap resets cleanly without jump. */
        tpp_model_init(&m, 111.42, 73.0, true, NULL);
        tpp_model_set_scroll_method(&m, TPP_SCROLL_EDGE);
        tpp_model_set_scroll_friction_tau_s(&m, TPP_DEFAULT_FRICTION_SMOOTH_TAU_S);
        t = 2000000000ULL;
        double edge_total = 0.0;
        for (int i = 0; i < 20; i++) {
            tpp_contact_state_t st = (i == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
            tpp_contact_t c = tpp_make_contact(5, st, 108.0, 20.0 + 0.25 * i, 0.6);
            tpp_model_output_t out = feed(&m, t, t, &c, 1);
            edge_total += -out.scroll_dy_pt;
            t += 7000000ULL;
        }
        TPP_CHECK(edge_total > 5.0);
        tpp_contact_t swapped = tpp_make_contact(6, TPP_CONTACT_TOUCHING, 108.0, 50.0, 0.6);
        tpp_model_output_t swap_out = feed(&m, t, t, &swapped, 1);
        TPP_CHECK_NEAR(swap_out.scroll_dy_pt, 0.0, 1e-9);
    }
}

static void test_physics_model_standalone_log_records(void) {
    tpp_model_t model;
    tpp_log_ring_t ring;
    tpp_log_ring_init(&ring);
    tpp_log_ring_set_filter(&ring, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ALL);

    tpp_model_init(&model, 120.0, 80.0, true, NULL);
    tpp_model_set_log(&model, &ring);

    /* 1. Large-ellipse palm emits PALM_LOCKED once with ELLIPSE reason and host t_ns. */
    tpp_contact_t palm = tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.0);
    palm.flags = TPP_CONTACT_HAS_ELLIPSE;
    palm.major_mm = 26.0;
    palm.minor_mm = 18.0;
    (void)feed(&model, 1000000000ULL, 10000000ULL, &palm, 1);
    palm.state = TPP_CONTACT_TOUCHING;
    (void)feed(&model, 1010000000ULL, 20000000ULL, &palm, 1);

    /* 2. Wide pair span (> 80 mm interior) drops edge-closer contact (id=20 at 12 mm vs id=21 at 20 mm). */
    tpp_contact_t wide[2] = {
        tpp_make_contact(20, TPP_CONTACT_MAKE_TOUCH, 12.0, 40.0, 0.6),
        tpp_make_contact(21, TPP_CONTACT_MAKE_TOUCH, 100.0, 40.0, 0.6),
    };
    (void)feed(&model, 1020000000ULL, 30000000ULL, wide, 2);

    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];
    uint32_t n = drain_ring_no_drop(&ring, recs);

    int palm_count = 0;
    int pair_drop_count = 0;
    int mode_change_count = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_PALM_LOCKED && recs[i].contact_id == 10) {
            palm_count++;
            TPP_CHECK_EQ_U64(recs[i].t_ns, 1000000000ULL);
            TPP_CHECK_EQ_U64(recs[i].data.palm.reason, TPP_LOG_PALM_REASON_ELLIPSE);
            TPP_CHECK(!recs[i].data.palm.from_async_telemetry);
        } else if (recs[i].kind == TPP_LOG_PAIR_SPAN_DROPPED) {
            pair_drop_count++;
            TPP_CHECK_EQ_U64(recs[i].t_ns, 1020000000ULL);
            TPP_CHECK_EQ_I64(recs[i].contact_id, 20);
            TPP_CHECK_EQ_I64(recs[i].data.pair_span.dropped_contact_id, 20);
            TPP_CHECK_EQ_I64(recs[i].data.pair_span.kept_contact_id, 21);
            TPP_CHECK(recs[i].data.pair_span.span_mm > recs[i].data.pair_span.max_span_mm);
        } else if (recs[i].kind == TPP_LOG_MODE_CHANGED) {
            mode_change_count++;
        }
    }
    TPP_CHECK_EQ_I64(palm_count, 1);
    TPP_CHECK_EQ_I64(pair_drop_count, 1);
    TPP_CHECK(mode_change_count >= 1);

    /* 3. Edge contact escaping inward logs CONTACT_PROMOTED with EDGE_ESCAPED. */
    (void)feed(&model, 1030000000ULL, 40000000ULL, NULL, 0);
    tpp_contact_t edge = tpp_make_contact(30, TPP_CONTACT_MAKE_TOUCH, 5.0, 40.0, 0.5);
    (void)feed(&model, 1040000000ULL, 50000000ULL, &edge, 1);
    edge.state = TPP_CONTACT_TOUCHING;
    edge.x_mm = 16.0;
    (void)feed(&model, 1050000000ULL, 60000000ULL, &edge, 1);
    (void)feed(&model, 1060000000ULL, 70000000ULL, NULL, 0);

    /* 4. Edge contact pairing with nearby finger logs CONTACT_PROMOTED with EDGE_PAIRED. */
    tpp_contact_t edge_p = tpp_make_contact(31, TPP_CONTACT_MAKE_TOUCH, 5.0, 40.0, 0.5);
    (void)feed(&model, 1070000000ULL, 80000000ULL, &edge_p, 1);
    tpp_contact_t paired_cs[2] = {
        tpp_make_contact(31, TPP_CONTACT_TOUCHING, 5.0, 40.0, 0.5),
        tpp_make_contact(32, TPP_CONTACT_MAKE_TOUCH, 22.0, 40.0, 0.5),
    };
    (void)feed(&model, 1080000000ULL, 90000000ULL, paired_cs, 2);
    (void)feed(&model, 1090000000ULL, 100000000ULL, NULL, 0);

    /* 5. Resting thumb in bottom strip clearing to ACTIVE logs CONTACT_PROMOTED with THUMB_CLEARED. */
    tpp_contact_t thumb_pair[2] = {
        tpp_make_contact(33, TPP_CONTACT_MAKE_TOUCH, 60.0, 50.0, 0.5),
        tpp_make_contact(34, TPP_CONTACT_MAKE_TOUCH, 62.0, 5.0, 0.5),
    };
    (void)feed(&model, 1100000000ULL, 110000000ULL, thumb_pair, 2);
    tpp_contact_t thumb_moved = tpp_make_contact(34, TPP_CONTACT_TOUCHING, 62.0, 35.0, 0.5);
    (void)feed(&model, 1110000000ULL, 120000000ULL, &thumb_moved, 1);

    n = drain_ring_no_drop(&ring, recs);
    int edge_escaped = 0;
    int edge_paired = 0;
    int thumb_cleared = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind != TPP_LOG_CONTACT_PROMOTED) continue;
        if (recs[i].contact_id == 30 &&
            recs[i].data.contact_promoted.reason == TPP_LOG_PROMOTE_EDGE_ESCAPED) {
            edge_escaped++;
            TPP_CHECK_NEAR(recs[i].data.contact_promoted.x_mm, 16.0, 1e-6);
        } else if (recs[i].contact_id == 31 &&
                   recs[i].data.contact_promoted.reason == TPP_LOG_PROMOTE_EDGE_PAIRED) {
            edge_paired++;
            TPP_CHECK_NEAR(recs[i].data.contact_promoted.x_mm, 5.0, 1e-6);
        } else if (recs[i].contact_id == 34 &&
                   recs[i].data.contact_promoted.reason == TPP_LOG_PROMOTE_THUMB_CLEARED) {
            thumb_cleared++;
            TPP_CHECK_NEAR(recs[i].data.contact_promoted.y_mm, 35.0, 1e-6);
        }
    }
    TPP_CHECK_EQ_I64(edge_escaped, 1);
    TPP_CHECK_EQ_I64(edge_paired, 1);
    TPP_CHECK_EQ_I64(thumb_cleared, 1);
}

static void test_palm_edge_and_thumb_log_metrics_are_flag_gated(void) {
    tpp_model_t model;
    tpp_log_ring_t ring;
    tpp_log_ring_init(&ring);
    tpp_log_ring_set_filter(&ring, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ALL);

    tpp_model_init(&model, 120.0, 80.0, true, NULL);
    tpp_model_set_log(&model, &ring);

    /* 1. SIZE-only palm with NAN in unflagged major_mm and pressure logs size and 0.0 pressure. */
    tpp_contact_t size_palm = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 2.5);
    size_palm.flags = TPP_CONTACT_HAS_SIZE;
    size_palm.major_mm = NAN;
    size_palm.pressure = NAN;
    (void)feed(&model, 1000000000ULL, 10000000ULL, &size_palm, 1);
    (void)feed(&model, 1010000000ULL, 20000000ULL, NULL, 0);

    /* 2. Edge palm with no metric flags and NAN fields logs 0.0 major_mm and 0.0 pressure. */
    tpp_contact_t edge_noflags = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 4.0, 40.0, 0.5);
    edge_noflags.flags = 0U;
    edge_noflags.major_mm = NAN;
    edge_noflags.pressure = NAN;
    (void)feed(&model, 1020000000ULL, 30000000ULL, &edge_noflags, 1);
    (void)feed(&model, 1030000000ULL, 40000000ULL, NULL, 0);

    /* 3. Edge palm with HAS_SIZE only logs size into major_mm and 0.0 pressure. */
    tpp_contact_t edge_size = tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 4.0, 40.0, 0.75);
    edge_size.flags = TPP_CONTACT_HAS_SIZE;
    edge_size.major_mm = NAN;
    edge_size.pressure = NAN;
    (void)feed(&model, 1040000000ULL, 50000000ULL, &edge_size, 1);
    (void)feed(&model, 1050000000ULL, 60000000ULL, NULL, 0);

    /* 4. Resting thumb with ELLIPSE + PRESSURE logs both finite metrics. */
    tpp_contact_t thumb_flagged[2] = {
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 60.0, 50.0, 0.5),
        tpp_make_contact(5, TPP_CONTACT_MAKE_TOUCH, 62.0, 5.0, 0.5),
    };
    thumb_flagged[1].flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    thumb_flagged[1].major_mm = 14.0;
    thumb_flagged[1].minor_mm = 10.0;
    thumb_flagged[1].pressure = 0.42;
    (void)feed(&model, 1060000000ULL, 70000000ULL, thumb_flagged, 2);
    (void)feed(&model, 1070000000ULL, 80000000ULL, NULL, 0);

    /* 5. Resting thumb with no flags and NAN fields logs 0.0 for both metrics. */
    tpp_contact_t thumb_unflagged[2] = {
        tpp_make_contact(6, TPP_CONTACT_MAKE_TOUCH, 60.0, 50.0, 0.5),
        tpp_make_contact(7, TPP_CONTACT_MAKE_TOUCH, 62.0, 5.0, 0.5),
    };
    thumb_unflagged[1].flags = 0U;
    thumb_unflagged[1].major_mm = NAN;
    thumb_unflagged[1].pressure = NAN;
    (void)feed(&model, 1080000000ULL, 90000000ULL, thumb_unflagged, 2);

    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];
    uint32_t n = drain_ring_no_drop(&ring, recs);

    int saw_size_palm = 0;
    int saw_edge_noflags = 0;
    int saw_edge_size = 0;
    int saw_thumb_flagged = 0;
    int saw_thumb_unflagged = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_PALM_LOCKED && recs[i].contact_id == 1) {
            saw_size_palm++;
            TPP_CHECK_EQ_U64(recs[i].data.palm.reason, TPP_LOG_PALM_REASON_SIZE);
            TPP_CHECK(isfinite(recs[i].data.palm.major_mm));
            TPP_CHECK(isfinite(recs[i].data.palm.pressure));
            TPP_CHECK_NEAR(recs[i].data.palm.major_mm, 2.5, 1e-9);
            TPP_CHECK_NEAR(recs[i].data.palm.pressure, 0.0, 1e-9);
        } else if (recs[i].kind == TPP_LOG_PALM_LOCKED && recs[i].contact_id == 2) {
            saw_edge_noflags++;
            TPP_CHECK_EQ_U64(recs[i].data.palm.reason, TPP_LOG_PALM_REASON_EDGE);
            TPP_CHECK(isfinite(recs[i].data.palm.major_mm));
            TPP_CHECK(isfinite(recs[i].data.palm.pressure));
            TPP_CHECK_NEAR(recs[i].data.palm.major_mm, 0.0, 1e-9);
            TPP_CHECK_NEAR(recs[i].data.palm.pressure, 0.0, 1e-9);
        } else if (recs[i].kind == TPP_LOG_PALM_LOCKED && recs[i].contact_id == 3) {
            saw_edge_size++;
            TPP_CHECK_EQ_U64(recs[i].data.palm.reason, TPP_LOG_PALM_REASON_EDGE);
            TPP_CHECK_NEAR(recs[i].data.palm.major_mm, 0.75, 1e-9);
            TPP_CHECK_NEAR(recs[i].data.palm.pressure, 0.0, 1e-9);
        } else if (recs[i].kind == TPP_LOG_THUMB_SUPPRESSED && recs[i].contact_id == 5) {
            saw_thumb_flagged++;
            TPP_CHECK_NEAR(recs[i].data.palm.major_mm, 14.0, 1e-9);
            TPP_CHECK_NEAR(recs[i].data.palm.pressure, 0.42, 1e-9);
        } else if (recs[i].kind == TPP_LOG_THUMB_SUPPRESSED && recs[i].contact_id == 7) {
            saw_thumb_unflagged++;
            TPP_CHECK(isfinite(recs[i].data.palm.major_mm));
            TPP_CHECK(isfinite(recs[i].data.palm.pressure));
            TPP_CHECK_NEAR(recs[i].data.palm.major_mm, 0.0, 1e-9);
            TPP_CHECK_NEAR(recs[i].data.palm.pressure, 0.0, 1e-9);
        }
    }
    TPP_CHECK_EQ_I64(saw_size_palm, 1);
    TPP_CHECK_EQ_I64(saw_edge_noflags, 1);
    TPP_CHECK_EQ_I64(saw_edge_size, 1);
    TPP_CHECK_EQ_I64(saw_thumb_flagged, 1);
    TPP_CHECK_EQ_I64(saw_thumb_unflagged, 1);
}

static void test_mode_resets_emit_mode_changed(void) {
    tpp_model_t model;
    tpp_log_ring_t ring;
    tpp_log_ring_init(&ring);
    tpp_log_ring_set_filter(&ring, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ALL);

    tpp_model_init(&model, 120.0, 80.0, true, NULL);
    tpp_model_set_log(&model, &ring);

    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];

    /* 1. Cancel scroll emits MODE_CHANGED TWO_FINGER -> IDLE. */
    uint64_t t = 1000000000ULL;
    for (int k = 0; k < 6; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 45.0, 30.0 + (double)k * 1.5, 0.6),
            tpp_make_contact(2, st, 63.0, 30.0 + (double)k * 1.5, 0.6),
        };
        (void)feed(&model, t, t, cs, 2);
        t += 8000000ULL;
    }
    TPP_CHECK(tpp_model_scroll_active(&model));
    (void)tpp_log_ring_drain(&ring, recs, TPP_LOG_RING_CAPACITY, NULL);

    uint64_t t_cancel_scroll = t + 5000000ULL;
    tpp_model_cancel_scroll(&model, t_cancel_scroll);
    uint32_t n = drain_ring_no_drop(&ring, recs);
    int scroll_mode_reset = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_MODE_CHANGED &&
            recs[i].data.state_change.from_state == TPP_LOG_MODE_TWO_FINGER &&
            recs[i].data.state_change.to_state == TPP_LOG_MODE_IDLE) {
            TPP_CHECK_EQ_U64(recs[i].t_ns, t_cancel_scroll);
            scroll_mode_reset++;
        }
    }
    TPP_CHECK_EQ_I64(scroll_mode_reset, 1);

    /* 2. Cancel pinch emits MODE_CHANGED TWO_FINGER -> IDLE. */
    (void)feed(&model, t, t, NULL, 0);
    t += 8000000ULL;
    for (int k = 0; k < 6; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(3, st, 45.0 - (double)k * 1.5, 40.0, 0.6),
            tpp_make_contact(4, st, 65.0 + (double)k * 1.5, 40.0, 0.6),
        };
        (void)feed(&model, t, t, cs, 2);
        t += 8000000ULL;
    }
    TPP_CHECK(tpp_model_pinch_active(&model));
    (void)tpp_log_ring_drain(&ring, recs, TPP_LOG_RING_CAPACITY, NULL);

    uint64_t t_cancel_pinch = t + 5000000ULL;
    tpp_model_cancel_pinch(&model, t_cancel_pinch);
    n = drain_ring_no_drop(&ring, recs);
    int pinch_mode_reset = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_MODE_CHANGED &&
            recs[i].data.state_change.from_state == TPP_LOG_MODE_TWO_FINGER &&
            recs[i].data.state_change.to_state == TPP_LOG_MODE_IDLE) {
            TPP_CHECK_EQ_U64(recs[i].t_ns, t_cancel_pinch);
            pinch_mode_reset++;
        }
    }
    TPP_CHECK_EQ_I64(pinch_mode_reset, 1);

    /* 3. Multifinger drag lift-debounce timeout emits MF_DRAG_STATE before MODE_CHANGED -> IDLE. */
    (void)feed(&model, t, t, NULL, 0);
    t += 8000000ULL;
    tpp_model_set_multifinger_drag(&model, TPP_MULTIFINGER_DRAG_3_FINGERS, 0.0, false);
    for (int k = 0; k < 6; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[3] = {
            tpp_make_contact(10, st, 40.0 + (double)k * 1.0, 40.0, 0.6),
            tpp_make_contact(11, st, 55.0 + (double)k * 1.0, 40.0, 0.6),
            tpp_make_contact(12, st, 70.0 + (double)k * 1.0, 40.0, 0.6),
        };
        (void)feed(&model, t, t, cs, 3);
        t += 8000000ULL;
    }
    /* Drop to 1 finger -> enters LIFT_DEBOUNCE while still in MULTIFINGER_DRAG mode. */
    tpp_contact_t one = tpp_make_contact(10, TPP_CONTACT_TOUCHING, 45.0, 40.0, 0.6);
    (void)feed(&model, t, t, &one, 1);
    TPP_CHECK(tpp_model_multifinger_drag_needs_tick(&model));
    (void)tpp_log_ring_drain(&ring, recs, TPP_LOG_RING_CAPACITY, NULL);

    uint64_t t_timeout = t + 50000000ULL;
    tpp_multifinger_drag_event_t ev = tpp_model_step_multifinger_drag(&model, t_timeout);
    TPP_CHECK_EQ_I64(ev, TPP_MULTIFINGER_DRAG_EVENT_END_CONSUME_TOUCH);

    n = drain_ring_no_drop(&ring, recs);
    int mf_idx = -1;
    int mode_idx = -1;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_MULTIFINGER_DRAG_STATE &&
            recs[i].data.state_change.from_state == TPP_LOG_MF_DRAG_LIFT_DEBOUNCE &&
            recs[i].data.state_change.to_state == TPP_LOG_MF_DRAG_IDLE) {
            mf_idx = (int)i;
            TPP_CHECK_EQ_U64(recs[i].t_ns, t_timeout);
        } else if (recs[i].kind == TPP_LOG_MODE_CHANGED &&
                   recs[i].data.state_change.from_state == TPP_LOG_MODE_MULTIFINGER_DRAG &&
                   recs[i].data.state_change.to_state == TPP_LOG_MODE_IDLE) {
            mode_idx = (int)i;
            TPP_CHECK_EQ_U64(recs[i].t_ns, t_timeout);
        }
    }
    TPP_CHECK(mf_idx >= 0);
    TPP_CHECK(mode_idx > mf_idx);
}

static void test_momentum_gating_and_cancel_logs(void) {
    tpp_model_t model;
    tpp_log_ring_t ring;
    tpp_log_ring_init(&ring);
    tpp_log_ring_set_filter(&ring, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_SCROLL);
    init_model_macos(&model);
    tpp_model_set_log(&model, &ring);

    const uint64_t dt = 8000000ULL;
    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];

    /* 1. momentum_enabled = false skips launch and emits zero LAUNCH/CANCEL logs. */
    tpp_model_set_momentum_enabled(&model, false);
    uint64_t t = 1000000000ULL;
    for (int k = 0; k < 10; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(1, st, 60.0, 20.0 + (double)k * 2.5, 0.6),
            tpp_make_contact(2, st, 78.0, 20.0 + (double)k * 2.5, 0.6),
        };
        (void)feed(&model, t, t, cs, 2);
        t += dt;
    }
    tpp_model_output_t lift_disabled = feed(&model, t, t, NULL, 0);
    TPP_CHECK(!lift_disabled.in_momentum);
    TPP_CHECK(!tpp_model_in_momentum(&model));

    uint32_t n = drain_ring_no_drop(&ring, recs);
    for (uint32_t i = 0U; i < n; i++) {
        TPP_CHECK(recs[i].kind != TPP_LOG_SCROLL_MOMENTUM_LAUNCH);
        TPP_CHECK(recs[i].kind != TPP_LOG_SCROLL_MOMENTUM_CANCEL);
    }

    /* 2. Touch-caught momentum logs MOMENTUM_CANCEL with TOUCH_CAUGHT, real t_ns, and speed > 0. */
    tpp_model_set_momentum_enabled(&model, true);
    t = 2000000000ULL;
    for (int k = 0; k < 10; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(3, st, 60.0, 20.0 + (double)k * 2.5, 0.6),
            tpp_make_contact(4, st, 78.0, 20.0 + (double)k * 2.5, 0.6),
        };
        (void)feed(&model, t, t, cs, 2);
        t += dt;
    }
    (void)feed(&model, t, t, NULL, 0);
    TPP_CHECK(tpp_model_in_momentum(&model));
    uint64_t t_catch = t + 80000000ULL;
    tpp_contact_t catch_c = tpp_make_contact(5, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.6);
    (void)feed(&model, t_catch, t_catch, &catch_c, 1);
    TPP_CHECK(!tpp_model_in_momentum(&model));

    n = drain_ring_no_drop(&ring, recs);
    int launch_cnt = 0;
    int catch_cnt = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_SCROLL_MOMENTUM_LAUNCH) {
            launch_cnt++;
        } else if (recs[i].kind == TPP_LOG_SCROLL_MOMENTUM_CANCEL) {
            catch_cnt++;
            TPP_CHECK_EQ_U64(recs[i].t_ns, t_catch);
            TPP_CHECK_EQ_U64(recs[i].data.momentum.reason, TPP_SCROLL_STOP_TOUCH_CAUGHT);
            TPP_CHECK(recs[i].data.momentum.speed_pt_s > 0.0);
        }
    }
    TPP_CHECK_EQ_I64(launch_cnt, 1);
    TPP_CHECK_EQ_I64(catch_cnt, 1);

    /* 3. External cancel logs MOMENTUM_CANCEL with CANCELLED, real t_ns, and speed > 0. */
    (void)feed(&model, t_catch + dt, t_catch + dt, NULL, 0);
    t = 3000000000ULL;
    for (int k = 0; k < 10; k++) {
        tpp_contact_state_t st = (k == 0) ? TPP_CONTACT_MAKE_TOUCH : TPP_CONTACT_TOUCHING;
        tpp_contact_t cs[2] = {
            tpp_make_contact(6, st, 60.0, 20.0 + (double)k * 2.5, 0.6),
            tpp_make_contact(7, st, 78.0, 20.0 + (double)k * 2.5, 0.6),
        };
        (void)feed(&model, t, t, cs, 2);
        t += dt;
    }
    (void)feed(&model, t, t, NULL, 0);
    TPP_CHECK(tpp_model_in_momentum(&model));
    (void)tpp_log_ring_drain(&ring, recs, TPP_LOG_RING_CAPACITY, NULL);

    uint64_t t_ext = t + 30000000ULL;
    tpp_model_output_t out_ext;
    tpp_model_cancel_momentum(&model, t_ext, TPP_SCROLL_STOP_CANCELLED, &out_ext);
    n = drain_ring_no_drop(&ring, recs);
    int ext_cnt = 0;
    for (uint32_t i = 0U; i < n; i++) {
        if (recs[i].kind == TPP_LOG_SCROLL_MOMENTUM_CANCEL) {
            ext_cnt++;
            TPP_CHECK_EQ_U64(recs[i].t_ns, t_ext);
            TPP_CHECK_EQ_U64(recs[i].data.momentum.reason, TPP_SCROLL_STOP_CANCELLED);
            TPP_CHECK(recs[i].data.momentum.speed_pt_s > 0.0);
        }
    }
    TPP_CHECK_EQ_I64(ext_cnt, 1);
}

int main(void) {
    TPP_RUN_TEST(test_bottom_strip_and_contact_predicates);
    TPP_RUN_TEST(test_physics_model_standalone_log_records);
    TPP_RUN_TEST(test_palm_edge_and_thumb_log_metrics_are_flag_gated);
    TPP_RUN_TEST(test_mode_resets_emit_mode_changed);
    TPP_RUN_TEST(test_momentum_gating_and_cancel_logs);
    TPP_RUN_TEST(test_model_init_invalid_params_and_duplicate_gesture_ids);
    TPP_RUN_TEST(test_scroll_friction_smoothing_invariants);
    TPP_RUN_TEST(test_params_validate);
    TPP_RUN_TEST(test_deadband_config_and_firmware_compensation);
    TPP_RUN_TEST(test_pinch_classification_rotation_and_stability);
    TPP_RUN_TEST(test_pinch_span_guard_scroll_methods_and_lockout);
    TPP_RUN_TEST(test_contact_palm_and_inward_escape);
    TPP_RUN_TEST(test_physical_ellipse_pressure_and_fw_palm_rejection);
    TPP_RUN_TEST(test_scroll_lockout_and_reentry);
    TPP_RUN_TEST(test_pointer_bloom_and_click_lock);
    TPP_RUN_TEST(test_bezel_quarantine_and_momentum_lifecycle);
    TPP_RUN_TEST(test_three_finger_gesture_and_span_guard);
    TPP_RUN_TEST(test_scroll_reversal_damping);
    TPP_RUN_TEST(test_sustained_drag_launch_blend);
    TPP_RUN_TEST(test_scroll_deadband_and_breaktouch);
    TPP_RUN_TEST(test_contact_and_pointer_edge_invariants);
    TPP_RUN_TEST(test_scroll_and_momentum_edge_invariants);
    TPP_RUN_TEST(test_curve_continuity_and_caps);
    TPP_RUN_TEST(test_momentum_axis_lock_peel_and_caps);
    TPP_RUN_TEST(test_flat_pointer_acceleration);
    TPP_RUN_TEST(test_scroll_methods_edge_and_none_and_rate_invariance);
    TPP_RUN_TEST(test_resting_thumb_and_bottom_button_areas);
    TPP_RUN_TEST(test_multifinger_drag_physics_and_rate_invariance);
    TPP_RUN_TEST(test_coarse_scroll_smoothing_and_settle);
    TPP_RUN_TEST(test_coarse_scroll_smoothing_gating_and_flick_invariance);
    TPP_RUN_TEST(test_coarse_pointer_and_multifinger_smoothing);
    TPP_RUN_TEST(test_synthetic_rate_invariance);
    return tpp_test_finish();
}
