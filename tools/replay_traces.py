#!/usr/bin/env python3
"""Optional recorded macOS telemetry trace replay against src/physics_model.c.

Build the trace replay shared library first:
    meson configure build -Dtrace_replay=true
    meson compile -C build
    python3 tools/replay_traces.py --lib build/libtpp_model_test.so --traces-dir ../touchpad-quest/data
"""

import argparse
import ctypes
import enum
import json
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


TPP_CONTACT_HAS_SIZE = 1 << 0


class Contact(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_int32),
        ("state", ctypes.c_uint32),
        ("flags", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
        ("x_mm", ctypes.c_double),
        ("y_mm", ctypes.c_double),
        ("size", ctypes.c_double),
        ("major_mm", ctypes.c_double),
        ("minor_mm", ctypes.c_double),
        ("orientation_rad", ctypes.c_double),
        ("pressure", ctypes.c_double),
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
        ("pinch_fingers", ctypes.c_int32),
        ("pinch_dx_mm", ctypes.c_double),
        ("pinch_dy_mm", ctypes.c_double),
        ("pinch_scale", ctypes.c_double),
        ("pinch_rotation_deg", ctypes.c_double),
        ("scroll_phase", ctypes.c_int32),
        ("momentum_phase", ctypes.c_int32),
        ("multifinger_drag_event", ctypes.c_int32),
    ]


def check(cond: bool, msg: str) -> None:
    if not cond:
        raise SystemExit(f"FAIL: {msg}")


def load_model_lib(lib_path: str) -> ctypes.CDLL:
    lib = ctypes.CDLL(lib_path)
    lib.tpp_model_sizeof.argtypes = []
    lib.tpp_model_sizeof.restype = ctypes.c_size_t
    lib.tpp_model_output_sizeof.argtypes = []
    lib.tpp_model_output_sizeof.restype = ctypes.c_size_t
    lib.tpp_model_init_macos_default.argtypes = [ctypes.c_void_p]
    lib.tpp_model_init_macos_default.restype = None
    lib.tpp_model_notify_click.argtypes = [ctypes.c_void_p, ctypes.c_uint64, ctypes.c_bool]
    lib.tpp_model_notify_click.restype = None
    lib.tpp_model_feed_frame_hw.argtypes = [
        ctypes.c_void_p,
        ctypes.c_uint64,
        ctypes.c_uint64,
        ctypes.POINTER(Contact),
        ctypes.c_int,
        ctypes.POINTER(ModelOutput),
    ]
    lib.tpp_model_feed_frame_hw.restype = None
    lib.tpp_model_step_momentum.argtypes = [
        ctypes.c_void_p,
        ctypes.c_uint64,
        ctypes.POINTER(ModelOutput),
    ]
    lib.tpp_model_step_momentum.restype = None

    check(ctypes.sizeof(Contact) == 72, f"Contact size mismatch: {ctypes.sizeof(Contact)}")
    c_out_size = lib.tpp_model_output_sizeof()
    py_out_size = ctypes.sizeof(ModelOutput)
    check(
        py_out_size == c_out_size,
        f"ModelOutput size mismatch: python={py_out_size} != C={c_out_size}; "
        "update ModelOutput in tools/replay_traces.py to match src/physics_model_internal.h",
    )
    return lib


def create_model_buffer(lib: ctypes.CDLL):
    buf = ctypes.create_string_buffer(lib.tpp_model_sizeof())
    lib.tpp_model_init_macos_default(buf)
    return buf


def make_contact_array(contacts: list):
    arr = (Contact * max(1, len(contacts)))()
    for i, c in enumerate(contacts):
        arr[i].id = c["id"]
        arr[i].state = c["state"]
        size = c.get("size", 0.0)
        arr[i].flags = TPP_CONTACT_HAS_SIZE if size > 0.0 else 0
        arr[i].reserved = 0
        arr[i].x_mm = c["x_mm"]
        arr[i].y_mm = c["y_mm"]
        arr[i].size = size
    return arr, len(contacts)


def load_trace_events(path: Path) -> list:
    return [json.loads(line) for line in path.open(encoding="utf-8") if line.strip()]


def active_contact_count(ev: dict) -> int:
    return sum(
        1 for c in ev.get("contacts", [])
        if c.get("state") in (ContactState.MAKE_TOUCH, ContactState.TOUCHING)
    )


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
        n_cur = active_contact_count(e)
        n_prev = active_contact_count(raw_evs[i - 1]) if i > 0 else 0
        n_next = active_contact_count(raw_evs[i + 1]) if i + 1 < len(raw_evs) else 0
        if sensor_stride == 1 or n_cur == 0 or n_cur != n_prev or n_cur != n_next or (i % sensor_stride == 0):
            raw_keep.add(i)

    raw_idx = 0
    next_mom_ns = None
    ptr_x = ptr_y = act_y = mom_y = 0.0

    for ev in evs:
        t = ev.get("type")
        if t == "button":
            lib.tpp_model_notify_click(buf, ev["t_ns"], bool(ev.get("down", False)))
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
                    lib.tpp_model_step_momentum(buf, next_mom_ns, ctypes.byref(out))
                    mom_y += abs(out.scroll_dy_pt)
                    next_mom_ns += next_display_dt()

            arr, n_cs = make_contact_array(cs)
            lib.tpp_model_feed_frame_hw(buf, t_ns, hw_ns, arr, n_cs, ctypes.byref(out))
            ptr_x += abs(out.ptr_dx_pt)
            ptr_y += abs(out.ptr_dy_pt)
            act_y += abs(out.scroll_dy_pt)

    if next_mom_ns is not None:
        while next_mom_ns <= t_max:
            lib.tpp_model_step_momentum(buf, next_mom_ns, ctypes.byref(out))
            mom_y += abs(out.scroll_dy_pt)
            next_mom_ns += next_display_dt()

    return {"ptr_x": ptr_x, "ptr_y": ptr_y, "act_y": act_y, "mom_y": mom_y}


def run_trace_replay_checks(lib, traces_dir: Path):
    scroll_files = [
        traces_dir / f"sim-trace-{n}.jsonl"
        for n in (38, 39, 40, 41, 42, 43)
        if (traces_dir / f"sim-trace-{n}.jsonl").exists()
    ]
    ptr_files = [
        traces_dir / f"sim-trace-{n:02d}.jsonl"
        for n in (4, 6, 8, 12, 23, 24)
        if (traces_dir / f"sim-trace-{n:02d}.jsonl").exists()
    ]
    if not scroll_files or not ptr_files:
        raise SystemExit(f"Recorded traces not found in {traces_dir}")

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
        ratios = [
            replay_at_rates(lib, evs, 1, hz, vrr=vrr)["mom_y"] / max(1.0, base_mom[name])
            for name, evs in scroll_evs.items()
        ]
        worst = max(abs(r - 1.0) for r in ratios) * 100.0
        max_disp_drift = max(max_disp_drift, worst)
        print(f"  [TRACE] {label:<14}: mean={statistics.mean(ratios):.4f}x max_drift={worst:.2f}%")
    check(
        max_disp_drift < 0.5,
        f"Recorded trace display-rate drift exceeded 0.5%: {max_disp_drift:.2f}%",
    )

    base_ptr = {name: replay_at_rates(lib, evs, 1, 120.0) for name, evs in ptr_evs.items()}
    base_scr = {name: replay_at_rates(lib, evs, 1, 120.0) for name, evs in scroll_evs.items()}
    for label, stride, jitter_ns in [
        ("125 Hz + +-2ms jitter", 1, 2_000_000),
        ("62.5 Hz sensor", 2, 0),
    ]:
        pr = []
        for name, evs in ptr_evs.items():
            res = replay_at_rates(lib, evs, stride, 120.0, sensor_jitter_ns=jitter_ns)
            pr.append(
                (res["ptr_x"] + res["ptr_y"])
                / max(1.0, base_ptr[name]["ptr_x"] + base_ptr[name]["ptr_y"])
            )
        sr_a, sr_m = [], []
        for name, evs in scroll_evs.items():
            res = replay_at_rates(lib, evs, stride, 120.0, sensor_jitter_ns=jitter_ns)
            sr_a.append(res["act_y"] / max(1.0, base_scr[name]["act_y"]))
            sr_m.append(res["mom_y"] / max(1.0, base_scr[name]["mom_y"]))
        print(
            f"  [TRACE] {label:<22}: Ptr={statistics.mean(pr):.4f}x "
            f"ActScr={statistics.mean(sr_a):.4f}x MomScr={statistics.mean(sr_m):.4f}x"
        )
        if jitter_ns > 0:
            check(max(abs(r - 1.0) for r in pr) < 1e-6, "Pointer jitter drift exceeded 1e-6")
            check(max(abs(r - 1.0) for r in sr_a) < 1e-6, "Active scroll jitter drift exceeded 1e-6")
        if stride == 2:
            check(abs(statistics.mean(pr) - 1.0) < 0.03, "62.5 Hz pointer drift exceeded 3%")
            check(abs(statistics.mean(sr_a) - 1.0) < 0.08, "62.5 Hz active scroll drift exceeded 8%")
            check(abs(statistics.mean(sr_m) - 1.0) < 0.05, "62.5 Hz momentum drift exceeded 5%")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--lib", required=True, help="Path to libtpp_model_test.so (-Dtrace_replay=true)")
    ap.add_argument("--traces-dir", type=Path, required=True, help="Directory containing sim-trace-*.jsonl files")
    args = ap.parse_args()

    lib = load_model_lib(args.lib)
    run_trace_replay_checks(lib, args.traces_dir)
    print("[PASS] recorded_trace_replay")


if __name__ == "__main__":
    main()
