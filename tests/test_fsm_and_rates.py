#!/usr/bin/env python3
"""Conformance suite for src/physics_model.c:
1. All 9 state-machine unit tests covering FSMs 1 through 5 and edge guards.
2. Synthetic 40 to 240 Hz sensor-rate and 60 to 240 Hz / VRR display-rate invariance checks.
3. Optional replay of recorded macOS telemetry traces via --traces-dir.
"""

import argparse
import ctypes
import enum
import json
import math
import random
import statistics
from pathlib import Path


class ContactState(enum.IntEnum):
    NOT_TOUCHING = 0
    START_IN_RANGE = 1
    HOVER = 2
    MAKE_TOUCH = 3
    TOUCHING = 4
    BREAK_TOUCH = 5


class Phase(enum.IntEnum):
    NONE = 0
    MAY_BEGIN = 1
    BEGAN = 2
    CHANGED = 3
    ENDED = 4
    CANCELLED = 5


class Contact(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_int32),
        ("state", ctypes.c_int32),
        ("x_mm", ctypes.c_double),
        ("y_mm", ctypes.c_double),
        ("size", ctypes.c_double),
    ]


class ModelOutput(ctypes.Structure):
    _fields_ = [
        ("ptr_dx_pt", ctypes.c_double),
        ("ptr_dy_pt", ctypes.c_double),
        ("scroll_dx_pt", ctypes.c_double),
        ("scroll_dy_pt", ctypes.c_double),
        ("in_momentum", ctypes.c_bool),
        ("momentum_speed_pt_s", ctypes.c_double),
        ("gesture_fingers", ctypes.c_int32),
        ("gesture_dx_mm", ctypes.c_double),
        ("gesture_dy_mm", ctypes.c_double),
        ("scroll_phase", ctypes.c_int32),
        ("momentum_phase", ctypes.c_int32),
    ]


def load_model_lib(lib_path: str) -> ctypes.CDLL:
    lib = ctypes.CDLL(lib_path)
    lib.tpp_model_sizeof.restype = ctypes.c_size_t
    lib.tpp_model_in_momentum.restype = ctypes.c_bool
    return lib


def create_model_buffer(lib: ctypes.CDLL):
    buf = ctypes.create_string_buffer(lib.tpp_model_sizeof())
    lib.tpp_model_init(buf, None)
    return buf


def make_contact_array(contacts: list):
    arr = (Contact * max(1, len(contacts)))()
    for i, c in enumerate(contacts):
        arr[i].id = c["id"]
        arr[i].state = c["state"]
        arr[i].x_mm = c["x_mm"]
        arr[i].y_mm = c["y_mm"]
        arr[i].size = c.get("size", 0.0)
    return arr, len(contacts)


def feed(lib, buf, t_ns, hw_ns, contacts):
    out = ModelOutput()
    arr, n = make_contact_array(contacts)
    lib.tpp_model_feed_frame_hw(buf, ctypes.c_uint64(t_ns), ctypes.c_uint64(hw_ns), arr, n, ctypes.byref(out))
    return out


def step_mom(lib, buf, now_ns):
    out = ModelOutput()
    lib.tpp_model_step_momentum(buf, ctypes.c_uint64(now_ns), ctypes.byref(out))
    return out


def notify_click(lib, buf, t_ns, down):
    lib.tpp_model_notify_click(buf, ctypes.c_uint64(t_ns), ctypes.c_bool(down))


# ============================================================================
# Part 1: State-machine unit tests
# ============================================================================

def test_contact_palm_and_inward_escape(lib):
    buf = create_model_buffer(lib)
    dt = 8_000_000
    t = 100_000_000

    out = feed(lib, buf, t, t, [{"id": 1, "state": ContactState.MAKE_TOUCH, "x_mm": 70.0, "y_mm": 50.0, "size": 2.2}])
    assert out.ptr_dx_pt == 0.0 and out.ptr_dy_pt == 0.0
    for k in range(1, 10):
        out = feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 1, "state": ContactState.TOUCHING, "x_mm": 70.0 + k * 2.0, "y_mm": 50.0, "size": 0.8}
        ])
        assert out.ptr_dx_pt == 0.0, f"PALM_LOCKED leaked pointer on frame {k}"

    feed(lib, buf, t + 10 * dt, t + 10 * dt, [])

    t2 = t + 20 * dt
    for k in range(5):
        out = feed(lib, buf, t2 + k * dt, t2 + k * dt, [
            {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 5.0 + k * 1.2, "y_mm": 50.0, "size": 0.7}
        ])
        assert out.ptr_dx_pt == 0.0, f"PALM_EDGE leaked pointer while in margin at x={5.0 + k*1.2}"
    moved = 0.0
    for k in range(5, 16):
        out = feed(lib, buf, t2 + k * dt, t2 + k * dt, [
            {"id": 2, "state": ContactState.TOUCHING, "x_mm": 13.0 + (k - 5) * 1.5, "y_mm": 50.0, "size": 0.7}
        ])
        moved += abs(out.ptr_dx_pt)
    assert moved > 20.0, f"Inward-escaped contact failed to track pointer (moved={moved})"


def test_scroll_lockout_and_reentry(lib):
    buf = create_model_buffer(lib)
    dt = 8_000_000
    t = 1_000_000_000

    phases = []
    tot_scroll = 0.0
    for k in range(10):
        y = 30.0 + k * 0.8
        cs = [
            {"id": 10, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
            {"id": 11, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
        ]
        out = feed(lib, buf, t + k * dt, t + k * dt, cs)
        phases.append(Phase(out.scroll_phase))
        tot_scroll += abs(out.scroll_dy_pt)
    assert Phase.MAY_BEGIN in phases and Phase.BEGAN in phases and Phase.CHANGED in phases
    assert tot_scroll > 10.0

    out_end = feed(lib, buf, t + 10 * dt, t + 10 * dt, [
        {"id": 10, "state": ContactState.TOUCHING, "x_mm": 60.0, "y_mm": 40.0, "size": 0.6}
    ])
    assert Phase(out_end.scroll_phase) == Phase.ENDED
    assert out_end.ptr_dx_pt == 0.0 and out_end.ptr_dy_pt == 0.0
    for k in range(11, 18):
        out = feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 10, "state": ContactState.TOUCHING, "x_mm": 60.0 + (k - 10) * 2.0, "y_mm": 40.0, "size": 0.6}
        ])
        assert out.ptr_dx_pt == 0.0 and out.ptr_dy_pt == 0.0

    reentry_scroll = 0.0
    for k in range(18, 28):
        y = 40.0 + (k - 18) * 1.0
        cs = [
            {"id": 10, "state": ContactState.TOUCHING, "x_mm": 74.0, "y_mm": y, "size": 0.6},
            {"id": 12, "state": ContactState.MAKE_TOUCH if k == 18 else ContactState.TOUCHING, "x_mm": 90.0, "y_mm": y, "size": 0.6},
        ]
        out = feed(lib, buf, t + k * dt, t + k * dt, cs)
        reentry_scroll += abs(out.scroll_dy_pt)
    assert reentry_scroll > 10.0


def test_pointer_bloom_and_click_lock(lib):
    buf = create_model_buffer(lib)
    dt = 8_000_000
    t = 2_000_000_000

    for k in range(6):
        out = feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 70.0 + k * 0.22, "y_mm": 50.0, "size": 0.30 + k * 0.08}
        ])
        assert out.ptr_dx_pt == 0.0

    t_clk = t + 6 * dt
    notify_click(lib, buf, t_clk, True)
    for k in range(1, 5):
        out = feed(lib, buf, t_clk + k * dt, t_clk + k * dt, [
            {"id": 1, "state": ContactState.TOUCHING, "x_mm": 71.1 + k * 0.45, "y_mm": 50.0, "size": 0.70}
        ])
        assert out.ptr_dx_pt == 0.0
    drag_moved = 0.0
    for k in range(5, 14):
        out = feed(lib, buf, t_clk + k * dt, t_clk + k * dt, [
            {"id": 1, "state": ContactState.TOUCHING, "x_mm": 71.1 + k * 0.60, "y_mm": 50.0, "size": 0.70}
        ])
        drag_moved += abs(out.ptr_dx_pt)
    assert drag_moved > 5.0
    notify_click(lib, buf, t_clk + 14 * dt, False)


def test_bezel_quarantine_and_momentum_lifecycle(lib):
    buf = create_model_buffer(lib)
    dt = 8_000_000
    t = 3_000_000_000

    for k in range(15):
        y = 0.7 + k * 0.5
        cs = [
            {"id": 20, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.5},
            {"id": 21, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.5},
        ]
        out = feed(lib, buf, t + k * dt, t + k * dt, cs)
        assert out.scroll_dy_pt == 0.0
        assert Phase(out.scroll_phase) == Phase.MAY_BEGIN

    out_b = feed(lib, buf, t + 16 * dt, t + 16 * dt, [
        {"id": 20, "state": ContactState.TOUCHING, "x_mm": 60.0, "y_mm": 8.7, "size": 0.5},
        {"id": 21, "state": ContactState.TOUCHING, "x_mm": 78.0, "y_mm": 8.7, "size": 0.5},
    ])
    assert Phase(out_b.scroll_phase) == Phase.BEGAN and out_b.scroll_dy_pt == 0.0

    for k in range(17, 23):
        y = 8.7 + (k - 16) * 2.0
        out = feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 20, "state": ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.5},
            {"id": 21, "state": ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.5},
        ])
        assert Phase(out.scroll_phase) == Phase.CHANGED

    t_lift = t + 23 * dt
    out_lift = feed(lib, buf, t_lift, t_lift, [])
    assert Phase(out_lift.scroll_phase) == Phase.ENDED
    assert out_lift.in_momentum and out_lift.momentum_speed_pt_s > 1000.0

    out_m1 = step_mom(lib, buf, t_lift + 8_333_333)
    assert Phase(out_m1.momentum_phase) == Phase.BEGAN and out_m1.in_momentum
    out_m2 = step_mom(lib, buf, t_lift + 16_666_666)
    assert Phase(out_m2.momentum_phase) == Phase.CHANGED and out_m2.in_momentum

    out_bounce = feed(lib, buf, t_lift + 24_000_000, t_lift + 24_000_000, [
        {"id": 25, "state": ContactState.MAKE_TOUCH, "x_mm": 70.0, "y_mm": 50.0, "size": 0.5}
    ])
    assert out_bounce.in_momentum

    out_cancel = feed(lib, buf, t_lift + 80_000_000, t_lift + 80_000_000, [
        {"id": 26, "state": ContactState.MAKE_TOUCH, "x_mm": 70.0, "y_mm": 50.0, "size": 0.5}
    ])
    assert not out_cancel.in_momentum and Phase(out_cancel.momentum_phase) == Phase.CANCELLED

    feed(lib, buf, t_lift + 100_000_000, t_lift + 100_000_000, [])
    t3 = t_lift + 200_000_000
    for k in range(10):
        y = 30.0 + k * 1.2
        feed(lib, buf, t3 + k * dt, t3 + k * dt, [
            {"id": 30, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.5},
            {"id": 31, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.5},
        ])
    t_l2 = t3 + 10 * dt
    feed(lib, buf, t_l2, t_l2, [])
    saw_ended = False
    for step in range(1, 200):
        out = step_mom(lib, buf, t_l2 + step * 8_333_333)
        if Phase(out.momentum_phase) == Phase.ENDED:
            saw_ended = True
            assert not out.in_momentum
            break
    assert saw_ended


def test_three_finger_gesture_and_span_guard(lib):
    buf = create_model_buffer(lib)
    dt = 8_000_000
    t = 5_000_000_000

    moved = 0.0
    for k in range(10):
        cs = [
            {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 8.0, "y_mm": 20.0, "size": 0.8},
            {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 103.0 + k * 1.2, "y_mm": 50.0, "size": 0.7},
        ]
        out = feed(lib, buf, t + k * dt, t + k * dt, cs)
        assert out.scroll_dy_pt == 0.0
        moved += abs(out.ptr_dx_pt)
    assert moved > 15.0

    feed(lib, buf, t + 12 * dt, t + 12 * dt, [])
    t2 = t + 20 * dt
    feed(lib, buf, t2, t2, [
        {"id": 3, "state": ContactState.MAKE_TOUCH, "x_mm": 50.0, "y_mm": 40.0, "size": 0.6},
        {"id": 4, "state": ContactState.MAKE_TOUCH, "x_mm": 68.0, "y_mm": 40.0, "size": 0.6},
        {"id": 5, "state": ContactState.MAKE_TOUCH, "x_mm": 86.0, "y_mm": 40.0, "size": 0.6},
    ])
    out_g = feed(lib, buf, t2 + dt, t2 + dt, [
        {"id": 3, "state": ContactState.TOUCHING, "x_mm": 52.0, "y_mm": 43.0, "size": 0.6},
        {"id": 4, "state": ContactState.TOUCHING, "x_mm": 70.0, "y_mm": 43.0, "size": 0.6},
        {"id": 5, "state": ContactState.TOUCHING, "x_mm": 88.0, "y_mm": 43.0, "size": 0.6},
    ])
    assert out_g.gesture_fingers == 3
    assert abs(out_g.gesture_dx_mm - 2.0) < 1e-6
    assert abs(out_g.gesture_dy_mm - (-3.0)) < 1e-6
    assert out_g.ptr_dx_pt == 0.0 and out_g.scroll_dy_pt == 0.0


def test_scroll_reversal_damping(lib):
    dt = 8_000_000

    def run_pair(second_dir, pause_after_cancel_ms=0):
        buf = create_model_buffer(lib)
        t = 1_000_000_000
        for k in range(10):
            y = 30.0 + k * 2.0
            feed(lib, buf, t + k * dt, t + k * dt, [
                {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
                {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
            ])
        t_lift1 = t + 10 * dt
        out_l1 = feed(lib, buf, t_lift1, t_lift1, [])
        assert out_l1.in_momentum and out_l1.momentum_speed_pt_s > 1000.0
        step_mom(lib, buf, t_lift1 + 25_000_000)

        t2 = t_lift1 + 60_000_000
        if pause_after_cancel_ms > 0:
            feed(lib, buf, t2, t2, [
                {"id": 3, "state": ContactState.MAKE_TOUCH, "x_mm": 60.0, "y_mm": 50.0, "size": 0.6},
                {"id": 4, "state": ContactState.MAKE_TOUCH, "x_mm": 78.0, "y_mm": 50.0, "size": 0.6},
            ])
            feed(lib, buf, t2 + dt, t2 + dt, [])
            t2 += pause_after_cancel_ms * 1_000_000

        first_act = 0.0
        for k in range(8):
            y = 50.0 + second_dir * k * 2.0
            out = feed(lib, buf, t2 + k * dt, t2 + k * dt, [
                {"id": 5, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
                {"id": 6, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
            ])
            if first_act == 0.0 and out.scroll_dy_pt != 0.0:
                first_act = abs(out.scroll_dy_pt)
        t_lift2 = t2 + 8 * dt
        out_l2 = feed(lib, buf, t_lift2, t_lift2, [])
        return first_act, out_l2.momentum_speed_pt_s

    same_first_act, same_v = run_pair(+1)
    opp_first_act, opp_v = run_pair(-1)
    expired_first_act, expired_v = run_pair(-1, pause_after_cancel_ms=600)

    assert opp_first_act < same_first_act
    assert abs((opp_v / same_v) - 0.93) < 0.005
    assert abs((expired_v / same_v) - 1.0) < 0.005
    assert expired_first_act == same_first_act


def test_sustained_drag_launch_blend(lib):
    def run_profile(sensor_hz, segments):
        buf = create_model_buffer(lib)
        dt_ns = int(round(1e9 / sensor_hz))
        dt_s = 1.0 / sensor_hz
        t = 1_000_000_000
        y = 15.0
        k = 0
        feed(lib, buf, t, t, [
            {"id": 1, "state": ContactState.MAKE_TOUCH, "x_mm": 60.0, "y_mm": y, "size": 0.6},
            {"id": 2, "state": ContactState.MAKE_TOUCH, "x_mm": 78.0, "y_mm": y, "size": 0.6},
        ])
        for dur_s, speed_mm_s in segments:
            n_steps = max(1, int(round(dur_s * sensor_hz)))
            for _ in range(n_steps):
                k += 1
                y += speed_mm_s * dt_s
                feed(lib, buf, t + k * dt_ns, t + k * dt_ns, [
                    {"id": 1, "state": ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
                    {"id": 2, "state": ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
                ])
        t_lift = t + (k + 1) * dt_ns
        out_l = feed(lib, buf, t_lift, t_lift, [])
        return out_l.momentum_speed_pt_s

    quick_v = run_profile(120.0, [(0.100, 160.0)])
    steady_v = run_profile(120.0, [(0.450, 160.0)])
    assert quick_v > 1000.0
    assert abs(steady_v / quick_v - 1.0) < 0.01

    surge_v_120 = run_profile(120.0, [(0.400, 25.0), (0.050, 160.0)])
    rest_v_120 = run_profile(120.0, [(0.450, 0.0), (0.050, 160.0)])
    assert 0.45 < (surge_v_120 / quick_v) < 0.80
    assert 0.35 < (rest_v_120 / quick_v) < 0.75

    for hz in (60.0, 240.0):
        steady_hz = run_profile(hz, [(0.450, 160.0)])
        surge_hz = run_profile(hz, [(0.400, 25.0), (0.050, 160.0)])
        rest_hz = run_profile(hz, [(0.450, 0.0), (0.050, 160.0)])
        assert abs(steady_hz / steady_v - 1.0) < 0.005
        assert abs(surge_hz / surge_v_120 - 1.0) < 0.01
        assert abs(rest_hz / rest_v_120 - 1.0) < 0.01


def test_scroll_deadband_and_breaktouch(lib):
    dt = 8_000_000

    buf = create_model_buffer(lib)
    t = 1_000_000_000
    y = 30.0
    for k in range(10):
        y = 30.0 + k * 0.8
        feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
            {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
        ])
    for j in range(1, 4):
        y_rev = y - j * 0.10
        out = feed(lib, buf, t + (9 + j) * dt, t + (9 + j) * dt, [
            {"id": 1, "state": ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y_rev, "size": 0.6},
            {"id": 2, "state": ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y_rev, "size": 0.6},
        ])
        assert out.scroll_dy_pt == 0.0
    rev_out = 0.0
    for j in range(4, 9):
        y_rev = y - j * 0.15
        out = feed(lib, buf, t + (9 + j) * dt, t + (9 + j) * dt, [
            {"id": 1, "state": ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y_rev, "size": 0.6},
            {"id": 2, "state": ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y_rev, "size": 0.6},
        ])
        rev_out += out.scroll_dy_pt
    assert rev_out > 2.0

    def run_exit(exit_contacts):
        b = create_model_buffer(lib)
        ts = 2_000_000_000
        for k in range(10):
            yk = 30.0 + k * 1.5
            feed(lib, b, ts + k * dt, ts + k * dt, [
                {"id": 10, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": yk, "size": 0.6},
                {"id": 11, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": yk, "size": 0.6},
            ])
        return feed(lib, b, ts + 10 * dt, ts + 10 * dt, exit_contacts)

    out_empty = run_exit([])
    out_s5_ok = run_exit([
        {"id": 10, "state": ContactState.TOUCHING, "x_mm": 60.0, "y_mm": 45.0, "size": 0.25},
        {"id": 11, "state": ContactState.BREAK_TOUCH, "x_mm": 78.0, "y_mm": 45.0, "size": 0.14},
    ])
    out_s5_tiny = run_exit([
        {"id": 10, "state": ContactState.TOUCHING, "x_mm": 60.0, "y_mm": 45.0, "size": 0.25},
        {"id": 11, "state": ContactState.BREAK_TOUCH, "x_mm": 78.0, "y_mm": 45.0, "size": 0.08},
    ])
    out_s5_nosize = run_exit([
        {"id": 10, "state": ContactState.TOUCHING, "x_mm": 60.0, "y_mm": 45.0, "size": 0.0},
        {"id": 11, "state": ContactState.BREAK_TOUCH, "x_mm": 78.0, "y_mm": 45.0, "size": 0.0},
    ])

    assert Phase(out_s5_ok.scroll_phase) == Phase.ENDED
    assert abs(out_s5_ok.scroll_dy_pt) >= 5.0
    assert out_s5_tiny.scroll_dy_pt == 0.0
    assert out_s5_nosize.scroll_dy_pt == 0.0
    assert abs(out_s5_ok.momentum_speed_pt_s - out_empty.momentum_speed_pt_s) < 1e-6


def test_review_bug_regressions(lib):
    dt = 8_000_000

    buf = create_model_buffer(lib)
    t = 1_000_000_000
    feed(lib, buf, t, t, [{"id": 1, "state": ContactState.MAKE_TOUCH, "x_mm": 70.0, "y_mm": 50.0, "size": 0.6}])
    notify_click(lib, buf, t + dt, True)
    feed(lib, buf, t + 2 * dt, t + 2 * dt, [{"id": 1, "state": ContactState.TOUCHING, "x_mm": 71.8, "y_mm": 50.0, "size": 0.6}])
    notify_click(lib, buf, t + 3 * dt, False)
    out_up = feed(lib, buf, t + 4 * dt, t + 4 * dt, [{"id": 1, "state": ContactState.TOUCHING, "x_mm": 71.8, "y_mm": 50.0, "size": 0.6}])
    assert out_up.ptr_dx_pt == 0.0 and out_up.ptr_dy_pt == 0.0

    buf = create_model_buffer(lib)
    t = 2_000_000_000
    moved = 0.0
    for k in range(120):
        tk = t + k * 400_000
        out = feed(lib, buf, tk, tk, [
            {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 40.0 + k * 0.1, "y_mm": 50.0, "size": 0.6}
        ])
        moved += abs(out.ptr_dx_pt)
    assert moved > 20.0

    buf = create_model_buffer(lib)
    t = 3_000_000_000
    for k in range(10):
        y = 30.0 + k * 1.5
        feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
            {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
        ])
    t_pause_lift = t + 9 * dt + 200_000_000
    out_pl = feed(lib, buf, t_pause_lift, t_pause_lift, [])
    assert not out_pl.in_momentum

    buf = create_model_buffer(lib)
    t = 4_000_000_000
    out_mb = feed(lib, buf, t, t, [
        {"id": 1, "state": ContactState.MAKE_TOUCH, "x_mm": 60.0, "y_mm": 40.0, "size": 0.6},
        {"id": 2, "state": ContactState.MAKE_TOUCH, "x_mm": 78.0, "y_mm": 40.0, "size": 0.6},
    ])
    assert Phase(out_mb.scroll_phase) == Phase.MAY_BEGIN
    out_hc = feed(lib, buf, t + dt, t + dt, [])
    assert Phase(out_hc.scroll_phase) == Phase.CANCELLED

    buf = create_model_buffer(lib)
    t = 5_000_000_000
    moved = 0.0
    for k in range(10):
        cs = [{"id": 100 + h, "state": ContactState.HOVER, "x_mm": 5.0, "y_mm": 10.0 + h * 5.0, "size": 0.5} for h in range(10)]
        cs.append({"id": 200, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 110.0 + k * 1.5, "y_mm": 60.0, "size": 0.6})
        out = feed(lib, buf, t + k * dt, t + k * dt, cs)
        moved += abs(out.ptr_dx_pt)
    assert moved > 20.0

    buf = create_model_buffer(lib)
    t = 6_000_000_000
    feed(lib, buf, t, t, [{"id": 1, "state": ContactState.MAKE_TOUCH, "x_mm": 20.0, "y_mm": 50.0, "size": 2.2}])
    for k in range(1, 8):
        out = feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 1, "state": ContactState.TOUCHING, "x_mm": 20.0, "y_mm": 50.0, "size": 0.8},
            {"id": 2, "state": ContactState.MAKE_TOUCH if k == 1 else ContactState.TOUCHING, "x_mm": 5.0, "y_mm": 50.0 + k * 2.0, "size": 0.7},
        ])
        assert out.ptr_dx_pt == 0.0 and out.ptr_dy_pt == 0.0
    moved = 0.0
    for k in range(8, 18):
        out = feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 1, "state": ContactState.HOVER, "x_mm": 50.0, "y_mm": 50.0, "size": 0.8},
            {"id": 3, "state": ContactState.MAKE_TOUCH if k == 8 else ContactState.TOUCHING, "x_mm": 70.0 + (k - 8) * 1.5, "y_mm": 50.0, "size": 0.6},
        ])
        moved += abs(out.ptr_dx_pt)
    assert moved > 15.0

    buf = create_model_buffer(lib)
    t = 7_000_000_000
    for k in range(8):
        y = 30.0 + k * 1.0
        feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 10, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
            {"id": 11, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
        ])
    feed(lib, buf, t + 8 * dt, t + 8 * dt, [{"id": 10, "state": ContactState.HOVER, "x_mm": 60.0, "y_mm": 38.0, "size": 0.6}])
    for k in range(9, 15):
        out = feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 10, "state": ContactState.TOUCHING, "x_mm": 60.0 + (k - 8) * 2.0, "y_mm": 38.0, "size": 0.6}
        ])
        assert out.ptr_dx_pt == 0.0

    buf = create_model_buffer(lib)
    t = 8_000_000_000
    for k in range(8):
        y = 30.0 + k * 0.8
        feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
            {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
        ])
    out_swap = feed(lib, buf, t + 8 * dt, t + 8 * dt, [
        {"id": 1, "state": ContactState.TOUCHING, "x_mm": 60.0, "y_mm": 36.4, "size": 0.6},
        {"id": 3, "state": ContactState.MAKE_TOUCH, "x_mm": 78.0, "y_mm": 66.4, "size": 0.6},
    ])
    assert out_swap.scroll_dy_pt == 0.0 and out_swap.scroll_dx_pt == 0.0

    buf = create_model_buffer(lib)
    t = 9_000_000_000
    for k in range(10):
        y = 30.0 + k * 2.0
        feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
            {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
        ])
    out_launch = feed(lib, buf, t + 10 * dt, t + 10 * dt, [])
    assert out_launch.in_momentum
    out_early_cancel = feed(lib, buf, t + 11 * dt, t + 11 * dt, [
        {"id": 3, "state": ContactState.MAKE_TOUCH, "x_mm": 60.0, "y_mm": 40.0, "size": 0.6},
        {"id": 4, "state": ContactState.MAKE_TOUCH, "x_mm": 78.0, "y_mm": 40.0, "size": 0.6},
    ])
    assert not out_early_cancel.in_momentum and Phase(out_early_cancel.momentum_phase) == Phase.NONE

    buf = create_model_buffer(lib)
    t = 10_000_000_000
    moved = 0.0
    for k in range(10):
        out = feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 99, "state": ContactState.TOUCHING, "x_mm": float("nan"), "y_mm": float("inf"), "size": float("nan")},
            {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 70.0 + k * 1.5, "y_mm": 50.0, "size": float("nan")},
        ])
        assert math.isfinite(out.ptr_dx_pt) and math.isfinite(out.ptr_dy_pt)
        moved += abs(out.ptr_dx_pt)
    assert moved > 15.0

    buf = create_model_buffer(lib)
    t = 11_000_000_000
    assert not lib.tpp_model_in_momentum(buf)
    for k in range(10):
        y = 30.0 + k * 2.0
        feed(lib, buf, t + k * dt, t + k * dt, [
            {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
            {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
        ])
    t_lift = t + 10 * dt
    feed(lib, buf, t_lift, t_lift, [])
    assert lib.tpp_model_in_momentum(buf)
    out_m = step_mom(lib, buf, t_lift + 8_333_333)
    assert Phase(out_m.momentum_phase) == Phase.BEGAN
    out_c = ModelOutput()
    lib.tpp_model_cancel_momentum(buf, ctypes.byref(out_c))
    assert not lib.tpp_model_in_momentum(buf)
    assert Phase(out_c.momentum_phase) == Phase.CANCELLED
    out_after = step_mom(lib, buf, t_lift + 16_666_666)
    assert not out_after.in_momentum and out_after.scroll_dy_pt == 0.0


# ============================================================================
# Part 2: Synthetic & optional recorded multi-rate invariance checks
# ============================================================================

def run_synthetic_rate_checks(lib):
    def synth_flick(sensor_hz, display_hz=120.0, vrr=False, dur_s=0.120, v_mm_s=180.0):
        rng = random.Random(7)
        buf = create_model_buffer(lib)
        dt_ns = int(round(1e9 / sensor_hz))
        t = 1_000_000_000
        n_steps = int(round(dur_s * sensor_hz))
        act = 0.0
        for k in range(n_steps + 1):
            y = 20.0 + v_mm_s * (k / sensor_hz)
            out = feed(lib, buf, t + k * dt_ns, t + k * dt_ns, [
                {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": y, "size": 0.6},
                {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 78.0, "y_mm": y, "size": 0.6},
            ])
            act += abs(out.scroll_dy_pt)
        t_lift = t + (n_steps + 1) * dt_ns
        out_l = feed(lib, buf, t_lift, t_lift, [])
        mom = 0.0
        now_ns = t_lift
        for _ in range(1000):
            dt_d = int(1e9 / rng.uniform(48.0, 144.0)) if vrr else int(round(1e9 / display_hz))
            now_ns += dt_d
            out = step_mom(lib, buf, now_ns)
            mom += abs(out.scroll_dy_pt)
            if not out.in_momentum:
                break
        return act, out_l.momentum_speed_pt_s, mom

    def synth_pointer(sensor_hz, dur_s=0.200, v_mm_s=120.0):
        buf = create_model_buffer(lib)
        dt_ns = int(round(1e9 / sensor_hz))
        t = 1_000_000_000
        n_steps = int(round(dur_s * sensor_hz))
        tot = 0.0
        for k in range(n_steps + 1):
            x = 40.0 + v_mm_s * (k / sensor_hz)
            out = feed(lib, buf, t + k * dt_ns, t + k * dt_ns, [
                {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": x, "y_mm": 50.0, "size": 0.6}
            ])
            tot += abs(out.ptr_dx_pt)
        return tot

    _, bv125, bm125 = synth_flick(125.0, display_hz=120.0)
    bp = synth_pointer(125.0)
    for hz in (40.0, 60.0, 90.0, 125.0, 144.0, 240.0):
        _, v, m = synth_flick(hz, display_hz=120.0)
        p = synth_pointer(hz)
        assert abs(v / bv125 - 1.0) < 0.005, f"v_launch drifted at {hz} Hz: {v/bv125}"
        assert abs(m / bm125 - 1.0) < 0.005, f"mom drifted at {hz} Hz: {m/bm125}"
        assert abs(p / bp - 1.0) < 0.055, f"pointer drifted at {hz} Hz: {p/bp}"

    for label, dhz, vrr in [
        ("60 Hz", 60.0, False),
        ("90 Hz", 90.0, False),
        ("120 Hz", 120.0, False),
        ("144 Hz", 144.0, False),
        ("240 Hz", 240.0, False),
        ("VRR", 120.0, True),
    ]:
        _, _, m = synth_flick(125.0, display_hz=dhz, vrr=vrr)
        drift_pct = abs(m / bm125 - 1.0) * 100.0
        assert drift_pct < 0.5, f"Synthetic display-rate drift on {label}: {drift_pct:.3f}%"


def load_trace_events(path: Path) -> list:
    return [json.loads(line) for line in path.open(encoding="utf-8") if line.strip()]


def replay_at_rates(lib, evs, sensor_stride=1, display_hz=120.0, vrr=False, sensor_jitter_ns=0):
    rng = random.Random(42)
    t_max = max((e.get("t_ns", 0) for e in evs), default=0)
    buf = create_model_buffer(lib)
    out = ModelOutput()

    def next_display_dt():
        if vrr:
            return int(1e9 / rng.uniform(48.0, 144.0))
        return int(round(1e9 / display_hz))

    raw_evs = [e for e in evs if e.get("type") == "raw_touch"]
    raw_keep = set()
    for i, e in enumerate(raw_evs):
        n_cur = sum(1 for c in e.get("contacts", []) if c.get("state") in (ContactState.MAKE_TOUCH, ContactState.TOUCHING))
        n_prev = sum(1 for c in raw_evs[i - 1].get("contacts", []) if c.get("state") in (ContactState.MAKE_TOUCH, ContactState.TOUCHING)) if i > 0 else 0
        n_next = sum(1 for c in raw_evs[i + 1].get("contacts", []) if c.get("state") in (ContactState.MAKE_TOUCH, ContactState.TOUCHING)) if i + 1 < len(raw_evs) else 0
        if sensor_stride == 1 or n_cur == 0 or n_cur != n_prev or n_cur != n_next or (i % sensor_stride == 0):
            raw_keep.add(i)

    raw_idx = 0
    next_mom_ns = None
    ptr_x = ptr_y = act_y = mom_y = 0.0

    for ev in evs:
        t = ev.get("type")
        if t == "button":
            lib.tpp_model_notify_click(buf, ctypes.c_uint64(ev["t_ns"]), ctypes.c_bool(ev.get("down", False)))
        elif t == "raw_touch":
            keep = raw_idx in raw_keep
            raw_idx += 1
            if not keep:
                continue

            cs = ev.get("contacts", [])
            t_ns = ev["t_ns"]
            hw_ts_s = ev.get("hw_ts_s", 0.0)
            hw_ns = int(hw_ts_s * 1e9) if hw_ts_s > 0 else t_ns
            if sensor_jitter_ns > 0:
                t_ns = max(1, t_ns + rng.randint(-sensor_jitter_ns, sensor_jitter_ns))

            if next_mom_ns is None:
                next_mom_ns = t_ns + next_display_dt()
            else:
                while next_mom_ns <= t_ns:
                    lib.tpp_model_step_momentum(buf, ctypes.c_uint64(next_mom_ns), ctypes.byref(out))
                    mom_y += abs(out.scroll_dy_pt)
                    next_mom_ns += next_display_dt()

            arr, n_cs = make_contact_array(cs)
            lib.tpp_model_feed_frame_hw(buf, ctypes.c_uint64(t_ns), ctypes.c_uint64(hw_ns), arr, n_cs, ctypes.byref(out))
            ptr_x += abs(out.ptr_dx_pt)
            ptr_y += abs(out.ptr_dy_pt)
            act_y += abs(out.scroll_dy_pt)

    if next_mom_ns is not None:
        while next_mom_ns <= t_max:
            lib.tpp_model_step_momentum(buf, ctypes.c_uint64(next_mom_ns), ctypes.byref(out))
            mom_y += abs(out.scroll_dy_pt)
            next_mom_ns += next_display_dt()

    return {"ptr_x": ptr_x, "ptr_y": ptr_y, "act_y": act_y, "mom_y": mom_y}


def run_trace_replay_checks(lib, traces_dir: Path):
    scroll_files = [traces_dir / f"sim-trace-{n}.jsonl" for n in (38, 39, 40, 41, 42, 43) if (traces_dir / f"sim-trace-{n}.jsonl").exists()]
    ptr_files = [traces_dir / f"sim-trace-{n:02d}.jsonl" for n in (4, 6, 8, 12, 23, 24) if (traces_dir / f"sim-trace-{n:02d}.jsonl").exists()]
    if not scroll_files or not ptr_files:
        print(f"[SKIP] Recorded traces not found in {traces_dir}.")
        return

    scroll_evs = {p.name: load_trace_events(p) for p in scroll_files}
    ptr_evs = {p.name: load_trace_events(p) for p in ptr_files}

    base_mom = {name: replay_at_rates(lib, evs, 1, 120.0)["mom_y"] for name, evs in scroll_evs.items()}
    max_disp_drift = 0.0
    for label, hz, vrr in [
        ("60 Hz", 60.0, False),
        ("90 Hz", 90.0, False),
        ("120 Hz", 120.0, False),
        ("144 Hz", 144.0, False),
        ("240 Hz", 240.0, False),
        ("VRR 48-144 Hz", 120.0, True),
    ]:
        ratios = [replay_at_rates(lib, evs, 1, hz, vrr=vrr)["mom_y"] / max(1.0, base_mom[name]) for name, evs in scroll_evs.items()]
        worst = max(abs(r - 1.0) for r in ratios) * 100.0
        max_disp_drift = max(max_disp_drift, worst)
        print(f"  [TRACE] {label:<14}: mean={statistics.mean(ratios):.4f}x max_drift={worst:.2f}%")
    assert max_disp_drift < 0.5, f"Recorded trace display-rate drift exceeded 0.5%: {max_disp_drift:.2f}%"

    base_ptr = {name: replay_at_rates(lib, evs, 1, 120.0) for name, evs in ptr_evs.items()}
    base_scr = {name: replay_at_rates(lib, evs, 1, 120.0) for name, evs in scroll_evs.items()}
    for label, stride, jitter_ns in [
        ("125 Hz + +-2ms jitter", 1, 2_000_000),
        ("62.5 Hz sensor", 2, 0),
    ]:
        pr = [
            (replay_at_rates(lib, evs, stride, 120.0, sensor_jitter_ns=jitter_ns)["ptr_x"] +
             replay_at_rates(lib, evs, stride, 120.0, sensor_jitter_ns=jitter_ns)["ptr_y"]) /
            max(1.0, base_ptr[name]["ptr_x"] + base_ptr[name]["ptr_y"])
            for name, evs in ptr_evs.items()
        ]
        sr_a, sr_m = [], []
        for name, evs in scroll_evs.items():
            res = replay_at_rates(lib, evs, stride, 120.0, sensor_jitter_ns=jitter_ns)
            sr_a.append(res["act_y"] / max(1.0, base_scr[name]["act_y"]))
            sr_m.append(res["mom_y"] / max(1.0, base_scr[name]["mom_y"]))
        print(f"  [TRACE] {label:<22}: Ptr={statistics.mean(pr):.4f}x ActScr={statistics.mean(sr_a):.4f}x MomScr={statistics.mean(sr_m):.4f}x")
        if jitter_ns > 0:
            assert max(abs(r - 1.0) for r in pr) < 1e-6
            assert max(abs(r - 1.0) for r in sr_a) < 1e-6
        if stride == 2:
            assert abs(statistics.mean(pr) - 1.0) < 0.03
            assert abs(statistics.mean(sr_a) - 1.0) < 0.08
            assert abs(statistics.mean(sr_m) - 1.0) < 0.05


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--lib", required=True, help="Path to libtpp_model_test.so")
    ap.add_argument("--traces-dir", type=Path, default=None, help="Optional directory containing sim-trace-*.jsonl files")
    args = ap.parse_args()

    lib = load_model_lib(args.lib)
    tests = [
        test_contact_palm_and_inward_escape,
        test_scroll_lockout_and_reentry,
        test_pointer_bloom_and_click_lock,
        test_bezel_quarantine_and_momentum_lifecycle,
        test_three_finger_gesture_and_span_guard,
        test_scroll_reversal_damping,
        test_sustained_drag_launch_blend,
        test_scroll_deadband_and_breaktouch,
        test_review_bug_regressions,
    ]
    for fn in tests:
        fn(lib)
        print(f"[PASS] {fn.__name__}")

    run_synthetic_rate_checks(lib)
    print("[PASS] synthetic_rate_invariance")

    if args.traces_dir is not None:
        run_trace_replay_checks(lib, args.traces_dir)
        print("[PASS] recorded_trace_replay")


if __name__ == "__main__":
    main()
