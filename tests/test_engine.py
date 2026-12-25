#!/usr/bin/env python3
"""Public C11 API and Wayland contract tests against libtouchpadphysics.so."""

import argparse
import ctypes
import enum
import math


TPP_BTN_LEFT = 0x110
TPP_BTN_RIGHT = 0x111
TPP_BTN_MIDDLE = 0x112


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


class BtnAction(enum.IntEnum):
    NONE = 0
    PRESS = 1
    RELEASE = 2
    TAP = 3


class DeviceInfo(ctypes.Structure):
    _fields_ = [
        ("width_mm", ctypes.c_double),
        ("height_mm", ctypes.c_double),
        ("lookback_ns", ctypes.c_uint64),
        ("is_buttonpad", ctypes.c_bool),
    ]


class Config(ctypes.Structure):
    _fields_ = [
        ("pointer_scale", ctypes.c_double),
        ("scroll_scale", ctypes.c_double),
        ("dwt_timeout_s", ctypes.c_double),
        ("tap_drag_timeout_s", ctypes.c_double),
        ("natural_scroll", ctypes.c_bool),
        ("tap_to_click", ctypes.c_bool),
        ("tap_drag", ctypes.c_bool),
        ("momentum_enabled", ctypes.c_bool),
        ("disable_while_typing", ctypes.c_bool),
    ]


class Contact(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_int32),
        ("state", ctypes.c_int32),
        ("x_mm", ctypes.c_double),
        ("y_mm", ctypes.c_double),
        ("size", ctypes.c_double),
    ]


class Actions(ctypes.Structure):
    _fields_ = [
        ("ptr_dx", ctypes.c_double),
        ("ptr_dy", ctypes.c_double),
        ("scroll_dx", ctypes.c_double),
        ("scroll_dy", ctypes.c_double),
        ("gesture_dx_mm", ctypes.c_double),
        ("gesture_dy_mm", ctypes.c_double),
        ("btn_code", ctypes.c_uint32),
        ("btn_action", ctypes.c_uint32),
        ("scroll_phase", ctypes.c_uint32),
        ("momentum_phase", ctypes.c_uint32),
        ("gesture_phase", ctypes.c_uint32),
        ("gesture_fingers", ctypes.c_int32),
        ("scroll_stop_x", ctypes.c_bool),
        ("scroll_stop_y", ctypes.c_bool),
        ("momentum_caught", ctypes.c_bool),
        ("need_vsync_tick", ctypes.c_bool),
    ]


def load_lib(path: str) -> ctypes.CDLL:
    lib = ctypes.CDLL(path)
    lib.tpp_engine_create.argtypes = [ctypes.POINTER(DeviceInfo), ctypes.POINTER(Config)]
    lib.tpp_engine_create.restype = ctypes.c_void_p
    lib.tpp_engine_destroy.argtypes = [ctypes.c_void_p]
    lib.tpp_engine_set_config.argtypes = [ctypes.c_void_p, ctypes.POINTER(Config)]
    lib.tpp_engine_reset.argtypes = [ctypes.c_void_p]
    lib.tpp_push_contacts.argtypes = [
        ctypes.c_void_p, ctypes.c_uint64, ctypes.c_uint64, ctypes.POINTER(Contact), ctypes.c_int32
    ]
    lib.tpp_push_contacts.restype = ctypes.c_bool
    lib.tpp_push_button.argtypes = [
        ctypes.c_void_p, ctypes.c_uint64, ctypes.c_uint32, ctypes.c_bool, ctypes.POINTER(Actions)
    ]
    lib.tpp_notify_keyboard.argtypes = [
        ctypes.c_void_p, ctypes.c_uint64, ctypes.c_bool, ctypes.c_bool, ctypes.POINTER(Actions)
    ]
    lib.tpp_notify_focus_changed.argtypes = [
        ctypes.c_void_p, ctypes.c_uint64, ctypes.POINTER(Actions)
    ]
    lib.tpp_tick_vsync.argtypes = [
        ctypes.c_void_p, ctypes.c_uint64, ctypes.c_uint64, ctypes.POINTER(Actions)
    ]
    lib.tpp_need_vsync_tick.argtypes = [ctypes.c_void_p]
    lib.tpp_need_vsync_tick.restype = ctypes.c_bool
    return lib


def make_contacts(contacts: list):
    arr = (Contact * max(1, len(contacts)))()
    for i, c in enumerate(contacts):
        arr[i].id = c["id"]
        arr[i].state = c["state"]
        arr[i].x_mm = c["x_mm"]
        arr[i].y_mm = c["y_mm"]
        arr[i].size = c.get("size", 0.6)
    return arr, len(contacts)


def create_engine(lib, width=120.0, height=80.0, lookback_ns=0, is_buttonpad=True, cfg=None):
    dev = DeviceInfo(width_mm=width, height_mm=height, lookback_ns=lookback_ns, is_buttonpad=is_buttonpad)
    ptr = lib.tpp_engine_create(ctypes.byref(dev), ctypes.byref(cfg) if cfg is not None else None)
    assert ptr, "tpp_engine_create unexpectedly returned NULL"
    return ptr


def default_cfg(lib) -> Config:
    cfg = Config()
    lib.tpp_config_default(ctypes.byref(cfg))
    return cfg


def push_contacts(lib, eng, t_ns, contacts, hw_ns=None) -> bool:
    if hw_ns is None:
        hw_ns = t_ns
    arr, n = make_contacts(contacts)
    return bool(lib.tpp_push_contacts(eng, t_ns, hw_ns, arr, n))


def push_button(lib, eng, t_ns, code, down) -> Actions:
    out = Actions()
    lib.tpp_push_button(eng, t_ns, code, down, ctypes.byref(out))
    return out


def tick_vsync(lib, eng, present_ns, now_ns=None) -> Actions:
    if now_ns is None:
        now_ns = present_ns
    out = Actions()
    lib.tpp_tick_vsync(eng, present_ns, now_ns, ctypes.byref(out))
    return out


def notify_kbd(lib, eng, t_ns, is_modifier, modifiers_held) -> Actions:
    out = Actions()
    lib.tpp_notify_keyboard(eng, t_ns, is_modifier, modifiers_held, ctypes.byref(out))
    return out


def notify_focus(lib, eng, t_ns) -> Actions:
    out = Actions()
    lib.tpp_notify_focus_changed(eng, t_ns, ctypes.byref(out))
    return out


def test_create_validation_and_defaults(lib):
    assert lib.tpp_engine_create(None, None) is None
    for w, h in [(0.0, 80.0), (120.0, 0.0), (-5.0, 80.0), (float("nan"), 80.0)]:
        bad = DeviceInfo(width_mm=w, height_mm=h, lookback_ns=0, is_buttonpad=True)
        assert lib.tpp_engine_create(ctypes.byref(bad), None) is None

    cfg = default_cfg(lib)
    assert cfg.pointer_scale == 1.0
    assert cfg.scroll_scale == 1.0
    assert abs(cfg.dwt_timeout_s - 0.300) < 1e-9
    assert abs(cfg.tap_drag_timeout_s - 0.200) < 1e-9
    assert cfg.natural_scroll and cfg.tap_to_click and cfg.tap_drag
    assert cfg.momentum_enabled and cfg.disable_while_typing

    eng = create_engine(lib, cfg=None)
    assert not lib.tpp_need_vsync_tick(eng)
    lib.tpp_engine_destroy(eng)


def test_wayland_2d_scroll_signs_and_natural_toggle(lib):
    sensor_dt = 7_080_000
    vsync_dt = 16_682_000

    def run_diagonal(natural: bool):
        cfg = default_cfg(lib)
        cfg.natural_scroll = natural
        eng = create_engine(lib, cfg=cfg)
        t0 = 1_000_000_000
        next_s = t0
        next_v = t0 + 11_000_000
        k = 0
        sum_x = 0.0
        sum_y = 0.0
        both_frames = 0
        for _ in range(25):
            while next_s <= next_v:
                x = 30.0 + k * 0.9
                y = 15.0 + k * 0.9
                push_contacts(lib, eng, next_s, [
                    {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": x, "y_mm": y},
                    {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": x + 16.0, "y_mm": y},
                ])
                k += 1
                next_s += sensor_dt
            act = tick_vsync(lib, eng, next_v)
            sum_x += act.scroll_dx
            sum_y += act.scroll_dy
            if act.scroll_dx != 0.0 and act.scroll_dy != 0.0:
                both_frames += 1
            next_v += vsync_dt
        lib.tpp_engine_destroy(eng)
        return sum_x, sum_y, both_frames

    nx, ny, n_both = run_diagonal(True)
    cx, cy, c_both = run_diagonal(False)

    # Natural scroll: dragging fingers UP (+y_mm) reveals lower content (+scroll_dy);
    # dragging fingers RIGHT (+x_mm) reveals left content (-scroll_dx).
    assert ny > 80.0 and nx < -80.0, f"Unexpected natural 2D scroll: dx={nx}, dy={ny}"
    assert n_both >= 8, f"Expected simultaneous 2D scroll frames, got {n_both}"
    assert cy < -80.0 and cx > 80.0, f"Unexpected classic 2D scroll: dx={cx}, dy={cy}"
    assert c_both >= 8
    assert abs(ny + cy) < 1e-6 and abs(nx + cx) < 1e-6


def test_per_axis_scroll_stop_and_momentum_coast(lib):
    """Vertical-only flick must hold scroll_stop_y=False through momentum and fire ONCE at end with scroll_stop_x=False."""
    eng = create_engine(lib)
    sensor_dt = 7_080_000
    vsync_dt = 16_682_000
    t0 = 1_000_000_000
    v_mm_s = 180.0

    events = []
    for k in range(16):
        ts = t0 + k * sensor_dt
        y = 10.0 + v_mm_s * ((ts - t0) / 1e9)
        events.append((ts, [
            {"id": 10, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 55.0, "y_mm": y},
            {"id": 11, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 73.0, "y_mm": y},
        ]))
    t_lift = t0 + 16 * sensor_dt
    events.append((t_lift, []))

    ev_i = 0
    next_v = t0 + 13_000_000
    stop_x_count = 0
    stop_y_count = 0
    saw_mom_began = False
    saw_mom_ended = False
    saw_idle = False

    for _ in range(100):
        while ev_i < len(events) and events[ev_i][0] <= next_v:
            push_contacts(lib, eng, events[ev_i][0], events[ev_i][1])
            ev_i += 1
        act = tick_vsync(lib, eng, next_v)
        if act.scroll_stop_x:
            stop_x_count += 1
        if act.scroll_stop_y:
            stop_y_count += 1

        if Phase(act.momentum_phase) == Phase.BEGAN:
            saw_mom_began = True
            assert not act.scroll_stop_x and not act.scroll_stop_y
        if Phase(act.momentum_phase) == Phase.CHANGED:
            assert not act.scroll_stop_x and not act.scroll_stop_y
        if Phase(act.momentum_phase) == Phase.ENDED:
            saw_mom_ended = True
            assert act.scroll_stop_y and not act.scroll_stop_x

        if ev_i >= len(events) and not act.need_vsync_tick:
            saw_idle = True
            break
        next_v += vsync_dt

    assert saw_mom_began and saw_mom_ended and saw_idle
    assert stop_y_count == 1, f"Expected exactly 1 vertical stop, got {stop_y_count}"
    assert stop_x_count == 0, f"Spurious horizontal stop on vertical scroll: {stop_x_count}"
    lib.tpp_engine_destroy(eng)


def test_momentum_caught_and_modifier_and_focus_cancel(lib):
    sensor_dt = 7_080_000
    vsync_dt = 16_682_000

    def start_flick(eng, t0, diagonal=False):
        events = []
        for k in range(15):
            ts = t0 + k * sensor_dt
            d = 180.0 * ((ts - t0) / 1e9)
            x = (30.0 + d) if diagonal else 55.0
            y = 10.0 + d
            events.append((ts, [
                {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": x, "y_mm": y},
                {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": x + 18.0, "y_mm": y},
            ]))
        t_lift = t0 + 15 * sensor_dt
        events.append((t_lift, []))
        ev_i = 0
        v = t0 + 12_000_000
        while ev_i < len(events) or v < t_lift + 40_000_000:
            while ev_i < len(events) and events[ev_i][0] <= v:
                push_contacts(lib, eng, events[ev_i][0], events[ev_i][1])
                ev_i += 1
            act = tick_vsync(lib, eng, v)
            v += vsync_dt
        assert act.need_vsync_tick and act.scroll_dy > 0.0
        return v

    # 1. Finger touch-down catches active momentum -> momentum_caught=True + single vertical stop.
    eng = create_engine(lib)
    v = start_flick(eng, 1_000_000_000, diagonal=False)
    t_catch = v + 60_000_000
    push_contacts(lib, eng, t_catch, [{"id": 9, "state": ContactState.MAKE_TOUCH, "x_mm": 60.0, "y_mm": 40.0}])
    act = tick_vsync(lib, eng, t_catch + 15_000_000)
    assert act.momentum_caught
    assert Phase(act.momentum_phase) == Phase.CANCELLED
    assert act.scroll_stop_y and not act.scroll_stop_x
    lib.tpp_engine_destroy(eng)

    # 2. Modifier press cancels active 2D momentum immediately with both stops.
    eng2 = create_engine(lib)
    v2 = start_flick(eng2, 2_000_000_000, diagonal=True)
    act_mod = notify_kbd(lib, eng2, v2, is_modifier=True, modifiers_held=True)
    assert Phase(act_mod.momentum_phase) == Phase.CANCELLED
    assert act_mod.scroll_stop_x and act_mod.scroll_stop_y
    assert not act_mod.need_vsync_tick
    lib.tpp_engine_destroy(eng2)

    # 3. Focus change cancels active vertical momentum immediately with scroll_stop_y.
    eng3 = create_engine(lib)
    v3 = start_flick(eng3, 3_000_000_000, diagonal=False)
    act_foc = notify_focus(lib, eng3, v3)
    assert Phase(act_foc.momentum_phase) == Phase.CANCELLED
    assert act_foc.scroll_stop_y and not act_foc.scroll_stop_x
    assert not act_foc.need_vsync_tick
    lib.tpp_engine_destroy(eng3)


def test_three_finger_gesture_retains_count_on_end(lib):
    eng = create_engine(lib)
    sensor_dt = 7_080_000
    vsync_dt = 16_682_000
    t0 = 1_000_000_000

    saw_began = False
    saw_changed = False
    saw_ended = False
    sum_dx = 0.0

    for k in range(12):
        ts = t0 + k * sensor_dt
        dx = k * 1.5
        cs = [
            {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 40.0 + dx, "y_mm": 40.0},
            {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 58.0 + dx, "y_mm": 40.0},
            {"id": 3, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 76.0 + dx, "y_mm": 40.0},
        ]
        push_contacts(lib, eng, ts, cs)
    t_end = t0 + 12 * sensor_dt
    push_contacts(lib, eng, t_end, [])

    v = t0 + 12_000_000
    for _ in range(12):
        act = tick_vsync(lib, eng, v)
        if Phase(act.gesture_phase) == Phase.BEGAN:
            saw_began = True
            assert act.gesture_fingers == 3
        elif Phase(act.gesture_phase) == Phase.CHANGED:
            saw_changed = True
            assert act.gesture_fingers == 3
        elif Phase(act.gesture_phase) == Phase.ENDED:
            saw_ended = True
            assert act.gesture_fingers == 3, f"Expected retained gesture_fingers=3 on ENDED, got {act.gesture_fingers}"
        sum_dx += act.gesture_dx_mm
        v += vsync_dt

    assert saw_began and saw_changed and saw_ended
    assert sum_dx > 10.0
    lib.tpp_engine_destroy(eng)


def test_immediate_clickfinger_flush(lib):
    eng = create_engine(lib, is_buttonpad=True)
    t0 = 1_000_000_000

    # Push 2 fingers then click BTN_LEFT immediately -> BTN_RIGHT with zero VSync tick needed.
    push_contacts(lib, eng, t0, [
        {"id": 1, "state": ContactState.MAKE_TOUCH, "x_mm": 50.0, "y_mm": 40.0},
        {"id": 2, "state": ContactState.MAKE_TOUCH, "x_mm": 68.0, "y_mm": 40.0},
    ])
    act_dn = push_button(lib, eng, t0, TPP_BTN_LEFT, True)
    assert act_dn.btn_code == TPP_BTN_RIGHT and BtnAction(act_dn.btn_action) == BtnAction.PRESS

    # Lift one finger before releasing switch -> still releases BTN_RIGHT.
    push_contacts(lib, eng, t0 + 20_000_000, [{"id": 1, "state": ContactState.TOUCHING, "x_mm": 50.0, "y_mm": 40.0}])
    act_up = push_button(lib, eng, t0 + 20_000_000, TPP_BTN_LEFT, False)
    assert act_up.btn_code == TPP_BTN_RIGHT and BtnAction(act_up.btn_action) == BtnAction.RELEASE

    # Wide palm pair (> 65 mm) + BTN_LEFT -> routes to BTN_LEFT, not BTN_RIGHT.
    t1 = 2_000_000_000
    push_contacts(lib, eng, t1, [
        {"id": 3, "state": ContactState.MAKE_TOUCH, "x_mm": 5.0, "y_mm": 25.0},
        {"id": 4, "state": ContactState.MAKE_TOUCH, "x_mm": 85.0, "y_mm": 45.0},
    ])
    act_palm = push_button(lib, eng, t1, TPP_BTN_LEFT, True)
    assert act_palm.btn_code == TPP_BTN_LEFT and BtnAction(act_palm.btn_action) == BtnAction.PRESS
    push_button(lib, eng, t1 + 10_000_000, TPP_BTN_LEFT, False)
    lib.tpp_engine_destroy(eng)


def test_vsync_resampling_smoothness_141_to_60(lib):
    eng = create_engine(lib)
    sensor_dt = 7_080_000   # 141.2 Hz
    vsync_dt = 16_682_000   # 59.94 Hz
    t0 = 1_000_000_000
    v_mm_s = 120.0

    next_s = t0
    next_v = t0 + 11_000_000
    k = 0
    deltas = []
    for _ in range(40):
        while next_s <= next_v:
            y = 10.0 + v_mm_s * ((next_s - t0) / 1e9)
            push_contacts(lib, eng, next_s, [
                {"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 55.0, "y_mm": y},
                {"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 73.0, "y_mm": y},
            ])
            k += 1
            next_s += sensor_dt
        act = tick_vsync(lib, eng, next_v)
        deltas.append(act.scroll_dy)
        next_v += vsync_dt

    steady = deltas[6:]
    assert all(d > 0.0 for d in steady), f"Dropped scroll frame in steady 141->60 Hz drag: {steady}"
    rel_diffs = [abs(steady[i] - steady[i - 1]) / max(1e-6, steady[i - 1]) * 100.0 for i in range(1, len(steady))]
    assert max(rel_diffs) < 6.0, f"Frame-to-frame beat stutter too high ({max(rel_diffs):.2f}%): {steady}"
    lib.tpp_engine_destroy(eng)


def test_tap_to_click_and_tap_drag(lib):
    sensor_dt = 7_080_000
    vsync_dt = 16_682_000

    # 1. With tap_drag=False: 1L, 2R, 3M all emit TPP_BTN_TAP cleanly.
    cfg = default_cfg(lib)
    cfg.tap_drag = False
    eng = create_engine(lib, cfg=cfg)

    def do_tap(t_base, n_fingers):
        for k in range(4):
            cs = [{"id": 100 + i, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 40.0 + i * 16.0, "y_mm": 40.0} for i in range(n_fingers)]
            push_contacts(lib, eng, t_base + k * sensor_dt, cs)
        push_contacts(lib, eng, t_base + 4 * sensor_dt, [])
        got = None
        for f in range(1, 6):
            act = tick_vsync(lib, eng, t_base + f * vsync_dt)
            if act.btn_action != BtnAction.NONE:
                got = (act.btn_code, BtnAction(act.btn_action))
        return got

    assert do_tap(1_000_000_000, 1) == (TPP_BTN_LEFT, BtnAction.TAP)
    assert do_tap(2_000_000_000, 2) == (TPP_BTN_RIGHT, BtnAction.TAP)
    assert do_tap(3_000_000_000, 3) == (TPP_BTN_MIDDLE, BtnAction.TAP)
    lib.tpp_engine_destroy(eng)

    # 2. With tap_drag=True: single 1-finger tap presses on lift and releases cleanly after timeout.
    eng2 = create_engine(lib)
    t0 = 1_000_000_000
    for k in range(3):
        push_contacts(lib, eng2, t0 + k * sensor_dt, [{"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 60.0, "y_mm": 40.0}])
    push_contacts(lib, eng2, t0 + 3 * sensor_dt, [])

    events = []
    disarmed = False
    for f in range(1, 25):
        act = tick_vsync(lib, eng2, t0 + f * vsync_dt)
        if act.btn_action != BtnAction.NONE:
            events.append((act.btn_code, BtnAction(act.btn_action)))
        if len(events) >= 2 and not act.need_vsync_tick:
            disarmed = True
            break
    assert events == [(TPP_BTN_LEFT, BtnAction.PRESS), (TPP_BTN_LEFT, BtnAction.RELEASE)], f"Unexpected tap timeout events: {events}"
    assert disarmed, "need_vsync_tick failed to disarm after tap_drag timeout release"

    # 3. Double-tap-and-hold: 1-finger tap, re-touch within 80 ms, drag across pad, lift -> holds BTN_LEFT during drag and releases on lift.
    t1 = 5_000_000_000
    for k in range(3):
        push_contacts(lib, eng2, t1 + k * sensor_dt, [{"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 50.0, "y_mm": 40.0}])
    push_contacts(lib, eng2, t1 + 3 * sensor_dt, [])

    v = t1 + vsync_dt
    saw_press = False
    for _ in range(4):
        act = tick_vsync(lib, eng2, v)
        if act.btn_code == TPP_BTN_LEFT and BtnAction(act.btn_action) == BtnAction.PRESS:
            saw_press = True
        v += vsync_dt
    assert saw_press

    # Re-touch 80 ms after lift and drag 15 mm right.
    t_retouch = t1 + 3 * sensor_dt + 80_000_000
    drag_ptr_x = 0.0
    saw_release = False
    for k in range(15):
        ts = t_retouch + k * sensor_dt
        push_contacts(lib, eng2, ts, [{"id": 3, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 50.0 + k * 1.2, "y_mm": 40.0}])
        while v <= ts + vsync_dt:
            act = tick_vsync(lib, eng2, v)
            assert act.btn_action == BtnAction.NONE, f"BTN_LEFT released early mid-drag: {act.btn_action}"
            drag_ptr_x += act.ptr_dx
            v += vsync_dt
    assert drag_ptr_x > 20.0, f"Tap-and-drag failed to move cursor while holding BTN_LEFT (dx={drag_ptr_x})"

    t_drag_lift = t_retouch + 15 * sensor_dt
    push_contacts(lib, eng2, t_drag_lift, [])
    for _ in range(5):
        act = tick_vsync(lib, eng2, v)
        if act.btn_code == TPP_BTN_LEFT and BtnAction(act.btn_action) == BtnAction.RELEASE:
            saw_release = True
        v += vsync_dt
    assert saw_release, "Tap-and-drag failed to release BTN_LEFT on lift-off"
    lib.tpp_engine_destroy(eng2)


def test_disable_while_typing(lib):
    eng = create_engine(lib)
    sensor_dt = 7_080_000
    vsync_dt = 16_682_000
    t0 = 1_000_000_000

    # Non-modifier keypress arms DWT for 300 ms.
    notify_kbd(lib, eng, t0, is_modifier=False, modifiers_held=False)

    # Touch arriving at +50 ms (inside 300 ms DWT window) must produce zero pointer motion and zero tap.
    t_brush = t0 + 50_000_000
    v = t_brush + vsync_dt
    moved = 0.0
    for k in range(12):
        ts = t_brush + k * sensor_dt
        push_contacts(lib, eng, ts, [{"id": 1, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 50.0 + k * 1.5, "y_mm": 40.0}])
        while v <= ts + vsync_dt:
            act = tick_vsync(lib, eng, v)
            moved += abs(act.ptr_dx) + abs(act.ptr_dy)
            assert act.btn_action == BtnAction.NONE
            v += vsync_dt
    push_contacts(lib, eng, t_brush + 12 * sensor_dt, [])
    for _ in range(3):
        act = tick_vsync(lib, eng, v)
        assert act.btn_action == BtnAction.NONE
        v += vsync_dt
    assert moved == 0.0, f"DWT leaked pointer motion ({moved})"

    # After 400 ms (> 300 ms DWT window), a new touch tracks normally.
    t_ok = t0 + 450_000_000
    v = t_ok + vsync_dt
    moved_after = 0.0
    for k in range(12):
        ts = t_ok + k * sensor_dt
        push_contacts(lib, eng, ts, [{"id": 2, "state": ContactState.MAKE_TOUCH if k == 0 else ContactState.TOUCHING, "x_mm": 50.0 + k * 1.5, "y_mm": 40.0}])
        # Pressing a non-modifier key mid-tracking must NOT cancel the active touch.
        if k == 6:
            notify_kbd(lib, eng, ts, is_modifier=False, modifiers_held=False)
        while v <= ts + vsync_dt:
            act = tick_vsync(lib, eng, v)
            moved_after += abs(act.ptr_dx)
            v += vsync_dt
    assert moved_after > 20.0, f"Pointer failed after DWT expired or was cancelled mid-tracking ({moved_after})"
    lib.tpp_engine_destroy(eng)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--lib", required=True, help="Path to libtouchpadphysics.so")
    args = ap.parse_args()

    lib = load_lib(args.lib)
    tests = [
        test_create_validation_and_defaults,
        test_wayland_2d_scroll_signs_and_natural_toggle,
        test_per_axis_scroll_stop_and_momentum_coast,
        test_momentum_caught_and_modifier_and_focus_cancel,
        test_three_finger_gesture_retains_count_on_end,
        test_immediate_clickfinger_flush,
        test_vsync_resampling_smoothness_141_to_60,
        test_tap_to_click_and_tap_drag,
        test_disable_while_typing,
    ]
    for fn in tests:
        fn(lib)
        print(f"[PASS] {fn.__name__}")


if __name__ == "__main__":
    main()
