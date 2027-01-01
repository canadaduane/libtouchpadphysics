# libtouchpadphysics foundation

This document covers the internal architecture, public C11 API contract, complete C11 setup example, and Wayland compositor integration guide for `libtouchpadphysics`. Core `libtouchpadphysics.so` links only `libm`. It doesn't open any devices, spawn threads, or own an event loop.

---

## 1. Where it sits in the Linux stack

Touchpad interaction divides cleanly into three layers. `libtouchpadphysics` owns hardware and ergonomic physics inside the compositor, leaving content-aware scroll behavior to toolkits:

| Layer | Owner | Responsibilities |
| --- | --- | --- |
| **Hardware & ergonomic physics** | `libtouchpadphysics` (FSMs 1 to 5: contacts, routing, pointer, two-finger scroll/pinch, multi-finger drag) | Palm and edge rejection, tap-to-click, tap-and-drag, 3/4-finger drag, 1/2/3/4-finger arbitration, pointer acceleration curve, scroll start threshold, direction-reversal cushion, scroll speed scaling, and two-finger pinch, zoom, and rotation. |
| **VSync pacing, focus-safe momentum, transport** | Wayland compositor hosting `libtouchpadphysics` (resampler + FSM 4 momentum phase) | Display VBlank resampling, global modifier (`Ctrl`/`Alt`/`Super`) and focus-change cancellation, stopping momentum on finger touchdown, and `WL_POINTER_AXIS_SOURCE_FINGER` delivery. |
| **Content-aware scroll physics** | Toolkit / browser (GTK, Qt, Iced, Gecko, Blink, GPUI) | Elastic rubber-banding at document edges, nested scroll container chaining, CSS `scroll-snap`, widget-specific gestures. |

Only the compositor has simultaneous access to raw `evdev` contacts (via `logind`/`seatd`), the DRM VBlank clock, active window focus, global keyboard modifiers, and `WL_POINTER_AXIS_SOURCE_FINGER`. For the detailed architectural argument, empirical `uinput` findings, and why the core is C11, see [rationale.md](rationale.md). For plain-English definitions of touchpad physics terms used below, see [glossary.md](glossary.md). For contributor design rules and ABI guidelines, see [engineering-practices.md](engineering-practices.md).

### Repository and module layout

```text
libtouchpadphysics/
  include/
    touchpadphysics.h             # Pure C11 core API (zero syscalls, zero I/O, -lm only)
    touchpadphysics-log.h         # Structured pull-based log record ABI and static name lookups (zero syscalls)
    touchpadphysics-log-fmt.h     # Optional header-only snprintf log formatter for C/C++ shells
    touchpadphysics-tuning.h      # Advanced per-FSM physics tuning structs and validation API
    touchpadphysics-evdev.h       # Pure C11 evdev ABS_MT_* slot decoder (zero syscalls, OS-independent)
    touchpadphysics-evdev-linux.h # Header-only static inline Linux ioctl capability, sync, and monotonic-clock helpers
  src/
    physics_model.c               # FSMs 1 to 5 (contacts, router, pointer, scroll/momentum, multi-finger drag) and continuous-time math
    resampler.c                   # VSync lookback contact resampler
    tap_click.c                   # Single button arbiter: taps, verify window, tap-and-drag, drag-lock, clickpad buttons, and multi-finger drag hold
    engine.c                      # Public tpp_engine orchestration, telemetry demand, retroactive cancellation, and log ring
    evdev_decoder.c               # Pure input_event -> tpp_contact_t decoder (no <sys/ioctl.h>)
    log.c                         # Pure static string lookup helpers for log level, subsystem, and kind names
  hardware/
    include/
      touchpadphysics-heatmap.h   # Shared pure C11 2D capacitance heatmap segmentation and geometric matcher
      touchpadphysics-assist.h    # Shared hardware assist probe API, 20-sample latency tracker, and driver options
    src/
      assist_raw_ring.h           # Pure lazy 16-slot raw heatmap ring buffer
      heatmap.c                   # Peak clustering (steepest-ascent watershed + saddle merge) and weighted ellipse fit (zero syscalls)
      assist_timing.c             # 20-sample p95 window, periodic re-probe escape, and exponential error backoff
      assist_registry.c           # Vendor driver registry and generic probe dispatch
    drivers/
      pixart/
        pixart_protocol.h         # PixArt PJP274/PIXA3854 protocol codec and pure read planner
        pixart_protocol.c         # Zero-syscall 0x41/0x42/0x43 framing, HID_ID uevent parser, and row-capped read planner
        pixart_hidraw_linux.c     # Thin Linux sysfs + hidraw + pthread + eventfd driver shell
  bindings/
    rust/
      touchpadphysics-sys/        # Compiles bundled C11 core via cc crate (zero system deps)
      touchpadphysics/            # Safe, Smithay-free Rust API wrapping touchpadphysics-sys
      touchpadphysics-hardware/   # Optional safe Rust companion crate compiling hardware/ assists
  tests/
    tpp_test.h                    # Minimal dependency-free C11 test macros and contact helper
    test_evdev_decoder.c          # Slot tracking, Y-flip, SYN_DROPPED resync, Linux probe capability parsing
    test_physics_model.c          # FSMs 1 to 5 unit tests and synthetic 40 to 240 Hz / VRR invariance
    test_resampler.c              # VSync lookback resampling, ring recovery, max_out, zero/same-ts transitions
    test_tap_click.c              # Standalone button arbiter, verify window, tap-and-drag, drag-lock, click methods, middle-button emu
    test_engine.c                 # End-to-end engine API, VSync resampling, async telemetry, and Wayland event batch contracts
    test_heatmap.c                # Peak clustering (watershed + saddle merge), weighted ellipse fit, and top-left origin matching
    test_assist_timing.c          # 20-sample p95 outlier rejection, re-probe escape, error backoff, and raw ring bounds
    test_assist_internals.c       # Probe ranking, reprobe launch planning, log ring clamping, and eventfd wakeups
    test_pixart_protocol.c        # PixArt 0x41/0x42/0x43 framing, HID_ID parsing, and row-capped read planning
    check_zero_syscalls.py        # Verifies libtouchpadphysics.so has zero OS syscalls and only tpp_* exports
  tools/
    replay_traces.py              # Optional recorded macOS JSONL trace replay (-Dtrace_replay=true)
  contrib/
    gtk-scroll-shim/              # Optional standalone MIT LD_PRELOAD shim for WebKitGTK 4.x/6.0 and GTK 3
    hid-bpf/
      pixart-pixa3854-hires/      # Optional standalone GPL-2.0 kernel HID-BPF 96 cpi unlock + loader CLI
  meson.build                     # Primary build, pkg-config metadata, and test suite
  meson_options.txt               # Build options (-Dhardware_assist, -Dtrace_replay)
  Makefile                        # Minimal fallback bare-C build
  docs/
    foundation.md                 # Architecture, C11 contract, compositor integration guide
    hardware-assist.md            # Optional hardware assist, PixArt udev setup, vendor drivers
    logging-and-tracing.md        # Decision logging, rolling trace recording, false-click diagnosis, and Rust/C11 integration
    rationale.md                  # Ecosystem tradeoffs, empirical uinput/I2C evidence, language choice
    app-recommendations.md        # Per-app scroll settings for Chromium, Electron, Firefox/Gecko, and WebKitGTK/GTK 3
    glossary.md                   # Plain-English definitions of touchpad physics and Wayland terms
    engineering-practices.md      # Engineering principles, design patterns, and API hygiene rules
```

---

## 2. How it works

### Internal physics pipeline

The library runs a lookback contact resampler ahead of five isolated state machines and a tap/clickfinger module (see [glossary.md](glossary.md) for definitions of the signal-processing and ergonomics terms):

```text
evdev SYN_REPORT (40 to 240 Hz, ev_time_ns)
  └─> Lookback Contact Resampler (32-slot ring, default 8.5 ms lookback)
        │  Passes finger landings, lift-offs, and finger-count changes through verbatim,
        │  and linearly interpolates steady contact motion onto the display VSync timeline.
        ▼
Display VSync tick (60 to 240 Hz / VRR, target_present_ns)
  ├─> FSM 1: Contact tracker (edge palm rejection, oversized palm lock, resting-thumb suppression,
  │          right-edge scroll zone, two-finger lockout, per-contact quantization-box smoothing on
  │          coarse sensors (> 0.025 mm/count))
  ├─> FSM 2: Mode router (IDLE / POINTER / TWO_FINGER / EDGE_SCROLL / 3+ GESTURE / MULTIFINGER_DRAG,
  │          two-finger touchdown span guard with active-pinch bypass)
  ├─> FSM 3: Single-finger pointer (firmware-compensated touchdown breakout, click stability lock,
  │          landing-bloom re-anchor, firmware-compensated direction-reversal cushion, adaptive
  │          3-segment curve or flat gain)
  ├─> FSM 4: Two-finger scroll, pinch/rotate, edge scroll & inertial momentum (mutually exclusive
  │          hold, active scroll, active pinch, and momentum states; parallel vs. radial/rotational
  │          two-finger classification; two-finger 2D or single-finger right-edge vertical scroll;
  │          firmware-compensated start threshold, bezel holdoff, velocity-feedforward stick-slip
  │          smoothing, firmware-compensated direction-reversal cushion, slow-scroll floor,
  │          launch-speed averaging; 50 ms launch transition, tau = 0.204 s exponential coast,
  │          integration, touch/modifier/focus cancel)
  ├─> FSM 5: Multi-finger drag (3-finger or 4-finger drag; 20 ms / 1.8 mm arming holdoff,
  │          3->2 continuity without span collapse, 40 ms lift debounce, clutching wait-release
  │          and 90 ms staggered wait-resume, shared pointer ballistics)
  └─> Tap & button FSM (LRM/LMR 1/2/3-finger taps, verify window, deferred tap-and-drag,
                        timeout/sticky drag-lock, multi-finger drag BTN_LEFT arbitration and
                        physical click handoff, clickfinger/button-areas/none, left-handed,
                        50 ms middle-button emulation)
```

Key design properties:
* **Two clocks (sensor time vs. display time):** The library uses `hw_t_ns` to calculate finger speed, touchdown holdoff windows, and speed averaging, so userspace scheduling jitter cannot distort flick velocity. Platforms with a dedicated monotonic hardware sensor clock (such as macOS traces) pass that clock for `hw_t_ns`. Linux `evdev` callers pass the kernel `CLOCK_MONOTONIC` timestamp `ev_time_ns` (recorded at interrupt time, avoiding userspace read-loop jitter) for both `t_ns` and `hw_t_ns`. The library uses the monotonic display clock (`t_ns`, `target_present_ns`) for VSync resampling, the short smooth recovery of cursor speed after a physical click releases (`post-click gain ramp`), and momentum coasting, so output matches the screen's actual refresh cadence.
* **Smooth three-segment acceleration curve:** Pointer movement, active scrolling, and momentum launch all use one curve built from three joined pieces (polynomial ramp for slow precision, straight tangent line for normal travel, and square-root taper at high speed) with matching slope at both joins so speed never jumps abruptly.
* **Rate independence:** All thresholds and time-based filters use physical units (`mm`, `s`, `pt`) with no frame-rate constants, keeping trajectories and scroll distances consistent across `40` to `240 Hz` sensors and `60` to `240 Hz` or VRR displays.

### Coordinates and units

* **Input positions (`x_mm`, `y_mm`):** Physical millimeters with `(0, 0)` at the **bottom-left** corner of the touchpad (`+x` right, `+y` toward the keyboard). On Linux `evdev`, invert Y: `y_mm = pad_height_mm - (raw_y - min_y) / res_y`.
* **Timestamps (`t_ns`, `hw_t_ns`, `target_present_ns`):** Nanoseconds on `CLOCK_MONOTONIC` (configure Linux `evdev` with `EVIOCSCLOCKID = CLOCK_MONOTONIC`).
* **Output deltas (in `tpp_event_t` payloads):** Fractional `double` Wayland logical pixels (`pt` at 1x scale):
  * `pointer_motion.dx`, `pointer_motion.dy`: `+x` right, `+y` down.
  * `scroll.dx`, `scroll.dy`: Wayland `wl_pointer::axis` convention (`+y` scrolls down / reveals lower content, `+x` scrolls right). Setting `natural_scroll = false` negates both scroll axes.
  * `gesture_swipe_update.dx_mm`, `gesture_swipe_update.dy_mm`: `1:1` physical centroid motion in `mm` (`+x` right, `+y` down) for 3+ finger gestures.
  * `gesture_pinch_update`: `dx_mm` / `dy_mm` (`1:1` physical centroid motion in `mm`, `+x` right, `+y` down), cumulative `scale` relative to `pinch_begin` (`> 0.0`, starts at `1.0`), and incremental clockwise `rotation_deg` in degrees.

### The `WL_POINTER_AXIS_SOURCE_FINGER` and per-axis `axis_stop` rule

Every `TPP_EVENT_SCROLL` emitted by `libtouchpadphysics` uses `WL_POINTER_AXIS_SOURCE_FINGER`, so Wayland toolkits and browser engines (GTK, Qt, Gecko/Firefox, Blink/Chromium, Iced, GPUI, and native Wayland terminals) all interpret `scroll.dx` and `scroll.dy` consistently as `1:1` logical pixels.

To deliver consistent inertia to clients without built-in kinetic scrolling while preventing double-coasting in toolkits that already implement it (such as Gecko/Firefox APZ and GTK4 `GtkScrolledWindow`):

1. While active fingers move, `TPP_EVENT_SCROLL` carries `scroll_phase` = `BEGAN`/`CHANGED` and no `TPP_EVENT_SCROLL_STOP` is emitted. The engine tracks which axes actually emitted non-zero scroll deltas during the gesture.
2. When fingers lift fast enough to launch momentum, `scroll_phase` transitions to `ENDED`, `momentum_phase` becomes `BEGAN`, and **no `TPP_EVENT_SCROLL_STOP` is emitted yet**.
3. On subsequent VSync ticks, `libtouchpadphysics` streams decaying `SOURCE_FINGER` `TPP_EVENT_SCROLL` deltas (`momentum_phase = CHANGED`) until speed falls below `momentum.stop_pt_s` or a cancel arrives (finger touchdown, modifier press, focus change, config disable, or engine reset).
4. On the final frame (`momentum_phase = ENDED`, or active scroll ending with no momentum, or a cancel), the engine emits `TPP_EVENT_SCROLL_STOP` carrying `reason` (`TPP_SCROLL_STOP_NATURAL`, `TPP_SCROLL_STOP_TOUCH_CAUGHT`, or `TPP_SCROLL_STOP_CANCELLED`) and `horizontal`/`vertical` flags set **only for the axes that actually scrolled**. When a final momentum frame carries a non-zero partial delta, `TPP_EVENT_SCROLL` always precedes `TPP_EVENT_SCROLL_STOP` in `tpp_event_batch_t`, so a single sequential dispatch loop naturally emits the delta before `wl_pointer::axis_stop`. Because velocity has decayed near zero by the time `axis_stop` arrives on a natural stop, Firefox and GTK4 do not double-coast, and vertical-only scrolls never emit spurious horizontal stop events.
5. When momentum stops at high velocity (such as two-finger braking mid-glide, pressing `Ctrl`, changing focus, or lifting below `momentum.min_raw_mm_s`), sending `wl_pointer::axis_stop` alone causes clients with rolling velocity trackers (Firefox APZ and GTK4) to interpret the stop as a fast finger lift-off and launch their own kinetic fling. Following `axis_stop` with a cancelled `zwp_pointer_gesture_hold_v1` (`begin` + `end(cancelled = true)`) aborts that toolkit fling on unmodified Firefox and GTK4 today; see Section 6 for the trade-offs.
6. `scroll_phase` and `momentum_phase` are exposed separately on `tpp_event_scroll_t` so compositors can forward them directly if Wayland adopts an explicit `wl_pointer` momentum-phase extension in the future.

---

## 3. Public C11 contract

All ABI struct fields use fixed-width integer types (`int32_t`, `uint32_t`, `uint64_t`) with compile-time `_Static_assert` checks so C, Rust, and Python FFI layouts stay identical across compilers.

### Core header ([include/touchpadphysics.h](../include/touchpadphysics.h))

[include/touchpadphysics.h](../include/touchpadphysics.h) is the single source of truth for exact struct definitions, version macros (`TPP_VERSION_MAJOR/MINOR/PATCH`), capacities (`TPP_MAX_CONTACTS = 10`, `TPP_MAX_EVENTS = 16`, `TPP_DEFAULT_LOOKBACK_NS = 8500000ULL`), button codes (`TPP_BTN_LEFT/RIGHT/MIDDLE`), and field comments.

#### Core data types

| Type | Role and key invariants |
| --- | --- |
| `tpp_device_info_t` | Pad dimensions (`width_mm`, `height_mm > 0`), optional `lookback_ns` (`0` uses `8.5 ms`, valid `[0, TPP_MAX_LOOKBACK_NS]` where `TPP_MAX_LOOKBACK_NS = 100 ms`), `is_clickpad`, logical axis spans (`x_counts`, `y_counts`; `0` disables coarse-sensor quantization smoothing on that axis), and `firmware_deadband_mm` (`0.0` default, valid `[0.0, 2.0]`, sensor MCU hysteresis reported by hardware assist; `48` bytes; validated by `tpp_device_info_validate()`). Zero-initialize (`= {0}`) before setting required fields. |
| `tpp_config_t` | Runtime user settings (`128` bytes; validated by `tpp_config_validate()`). Grouped below by domain. |
| `tpp_contact_t` / `tpp_contact_state_t` / `tpp_contact_flags_t` | One multitouch contact (`id`, `state`, `flags`, `x_mm`, `y_mm`, `size`, `major_mm`, `minor_mm`, `orientation_rad`, `pressure`; `72` bytes). Presence flags (`HAS_SIZE`, `HAS_ELLIPSE`, `HAS_ORIENTATION`, `HAS_PRESSURE`, `FW_PALM`) mark which fields carry real measurements without fake sentinels. Emit `TPP_CONTACT_MAKE_TOUCH` on first touch frame, then `TPP_CONTACT_TOUCHING`. |
| `tpp_telemetry_demand_t` / `tpp_contact_telemetry_t` | Pure temporal contract between the zero-syscall core and optional async hardware assist drivers (`488` bytes and `48` bytes). Demand targets carry host monotonic `touchdown_ns` and `deadline_ns` ceilings (`TPP_TELEMETRY_REASON_TAP_VERIFY` or `TPP_TELEMETRY_REASON_PALM_VERIFY`); telemetry items deliver `major_mm`, `minor_mm`, `orientation_rad`, and calibrated `pressure` gated by `TPP_CONTACT_TELEMETRY_FLAGS_MASK`. |
| `tpp_physics_flags_t` | Held semantic physics flags bitmask (`TPP_PHYSICS_FLAG_MOMENTUM_BRAKE`, `FINE_POINTER`, `FINE_SCROLL`; masked against `TPP_PHYSICS_FLAGS_MASK`). Compositors map their own keyboard modifiers, preferences, or seat states onto these flags. |
| `tpp_event_batch_t` / `tpp_event_t` | Stack-allocated ordered output batch (`776` bytes, up to `16` tagged `48`-byte events, `overflow`, and `need_vsync_tick`). Event types cover `POINTER_MOTION`, `BUTTON`, `SCROLL` (with 4-state `tpp_phase_t`), `SCROLL_STOP` (with `NATURAL`, `TOUCH_CAUGHT`, or `CANCELLED` reason and per-axis flags), `GESTURE_SWIPE_BEGIN/UPDATE/END`, and `GESTURE_PINCH_BEGIN/UPDATE/END`. |

#### `tpp_config_t` settings groups

| Group | Fields | Defaults and validation |
| --- | --- | --- |
| **Pointer** | `pointer_scale`, `fine_pointer_scale`, `accel_profile` | `1.0` (finite `> 0.0`), `0.25` (`TPP_DEFAULT_FINE_SCALE`, valid `[0.1, 10.0]` applied while `TPP_PHYSICS_FLAG_FINE_POINTER` is set), `TPP_ACCEL_ADAPTIVE` (`ADAPTIVE`/`FLAT`). |
| **Scroll & momentum** | `scroll_scale`, `fine_scroll_scale`, `scroll_method`, `natural_scroll`, `momentum_enabled`, `scroll_friction_smooth_tau_s` | `1.0` (finite `> 0.0`), `0.25` (`TPP_DEFAULT_FINE_SCALE`, valid `[0.1, 10.0]` applied to active scroll while `TPP_PHYSICS_FLAG_FINE_SCROLL` is set), `TPP_SCROLL_TWO_FINGER` (`TWO_FINGER`/`EDGE`/`NONE`), `true`, `true`, `0.035 s` (`TPP_DEFAULT_FRICTION_SMOOTH_TAU_S`, valid `[0.0, 0.100]`, `0.0` disables the velocity-feedforward stick-slip smoother). |
| **Gestures** | `pinch_enabled` | `true`; enables 2-finger pinch, zoom, rotation, and in-pinch pan regardless of `scroll_method`. |
| **Breakout & deadbands** | `pointer_touchdown_mm`, `scroll_touchdown_mm`, `reversal_cushion_mm` | Portable physical targets: `0.90 mm` (`[0.0, 5.0]`), `1.62 mm` (`[0.0, 5.0]`), `0.1875 mm` (`[0.0, 1.0]`). Automatically reduced by `dev.firmware_deadband_mm` with a `min(0.05 mm, target_mm)` tap-safety floor for non-zero targets. |
| **Tap & drag** | `tap_to_click`, `tap_drag`, `tap_drag_timeout_s`, `tap_drag_lock`, `tap_drag_lock_timeout_s`, `tap_button_map` | `true`, `true`, `0.180 s` (`0.0` disables), `TPP_DRAG_LOCK_NONE` (`NONE`/`TIMEOUT`/`STICKY`), `0.500 s` (`0.0` disables `TIMEOUT`), `TPP_TAP_MAP_LRM` (`LRM`/`LMR`). |
| **Multi-finger drag** | `multifinger_drag`, `multifinger_drag_timeout_s` | `TPP_MULTIFINGER_DRAG_NONE` (`NONE`/`3_FINGERS`/`4_FINGERS`), `0.500 s` (finite `>= 0.0`, `0.0` releases `BTN_LEFT` immediately on lift). |
| **Buttons & clickpad** | `click_method`, `left_handed`, `middle_button_emulation` | `TPP_CLICK_METHOD_CLICKFINGER` (`CLICKFINGER`/`BUTTON_AREAS`/`NONE`), `false` (swaps physical and button-area left/right; leaves main-body click, clickfinger, and taps untouched), `false` (`50 ms` L+R chord on non-clickpads, or 2-zone L+R on `BUTTON_AREAS` clickpads). |
| **Typing hygiene** | `disable_while_typing`, `dwt_timeout_s` | `true`, `0.300 s` (finite `>= 0.0`, `0.0` disables). |

While the library is pre-1.0 (`0.x`), `tpp_config_t` may extend across minor versions as additional compositor-agnostic settings are added.

#### Core functions

Every mutating function taking `tpp_event_batch_t *out` accepts `out == NULL` (still mutating engine state) and populates `out->need_vsync_tick` when `out != NULL`. All batch-producing functions return `need_vsync_tick` directly except `tpp_engine_reset()` (which returns `void` and sets `out->need_vsync_tick = false`) and `tpp_engine_set_config()` (which returns `true` if applied and `false` if rejected, leaving callers to check `out->need_vsync_tick` or `tpp_need_vsync_tick(eng)` for VBlank scheduling).

| Function | Purpose and contract |
| --- | --- |
| `tpp_device_info_validate`, `tpp_config_default`, `tpp_config_validate` | Validate device geometry and bounds (`width_mm`, `height_mm`, `lookback_ns <= TPP_MAX_LOOKBACK_NS`, `firmware_deadband_mm`), populate default runtime settings, and validate config finiteness and bounds before creating or updating an engine. |
| `tpp_engine_create`, `tpp_engine_destroy` | Allocate or free an opaque `tpp_engine_t`. Creation returns `NULL` on invalid device info or invalid non-`NULL` config (`cfg == NULL` applies defaults). |
| `tpp_engine_set_config` | Atomically apply a valid config and return `true`, or return `false` without mutating state on `NULL` or invalid configs (still populating `out->need_vsync_tick` when `out != NULL`). Emits cleanup events if changing `scroll_method` or `multifinger_drag`, or disabling momentum, tap-and-drag, or pinch, stops an active interaction (switching to `TPP_SCROLL_NONE` also cancels coasting momentum). |
| `tpp_engine_reset` | Emit cleanup button-release, `SCROLL_STOP(CANCELLED)`, and active `GESTURE_SWIPE_END` / `GESTURE_PINCH_END(cancelled = true)` events, then clear all active state and held physics flags (`TPP_PHYSICS_FLAG_NONE`). Call on VT switch, suspend/resume, or `SYN_DROPPED`; after `SYN_DROPPED` recovery, re-push current seat flags via `tpp_set_physics_flags()`. |
| `tpp_push_contacts` | Record one raw sensor frame on `SYN_REPORT`. Call before `tpp_push_button()` when a frame carries both contacts and button transitions. |
| `tpp_push_button` | Flush buffered contacts and process a physical clickpad press or release immediately without waiting for VBlank. |
| `tpp_notify_typing_activity` | Record a non-modifier key press at monotonic `t_ns` to arm disable-while-typing without interrupting active drags or scrolls. Emits no events. |
| `tpp_set_physics_flags`, `tpp_notify_focus_changed` | Update held semantic physics flags (`MOMENTUM_BRAKE` cancels active momentum with `TPP_SCROLL_STOP_CANCELLED` and suppresses launch; `FINE_POINTER` scales pointer and 3/4-finger drag deltas; `FINE_SCROLL` scales active scroll deltas without affecting momentum) or cancel momentum on focus change. Focus changes leave active drags held so dragging across windows keeps `BTN_LEFT` pressed. |
| `tpp_tick_vsync`, `tpp_need_vsync_tick` | Sample buffered contacts at `target_present_ns`, expire pending tap, verify-window, button, and multi-finger drag timers, advance momentum by one display frame, and report whether the compositor must keep scheduling VBlank ticks. |
| `tpp_engine_telemetry_demand`, `tpp_engine_set_telemetry_latency`, `tpp_push_contact_telemetry` | Publish unverified active or pending-tap contacts with host monotonic deadlines, report the attached assist driver's observed p95 latency and margin so core derives its bounded verify window (`0` when `tail > ceiling`), and feed async geometry/pressure back to lock palms, silently cancel pending taps in `TPP_TAP_TAPPED` or `TPP_TAP_VERIFY_WAIT`, or early-release verified taps. |
| `tpp_engine_set_log_filter`, `tpp_engine_drain_logs` | Configure structured pull-based diagnostic logging (default `TPP_LOG_OFF`) by severity level and subsystem bitmask, and drain fixed 64-byte `tpp_log_record_t` entries from the inline 64-entry ring in FIFO order while reporting any overflow drops. |

### Advanced physics tuning ([include/touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h))

Callers that tune low-level physics parameters or run conformance checks can include [include/touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h), which defines `tpp_curve_t`, eight parameter sub-structs (`tpp_palm_params_t`, `tpp_smooth_params_t`, `tpp_pointer_params_t`, `tpp_scroll_params_t`, `tpp_friction_params_t`, `tpp_momentum_params_t`, `tpp_pinch_params_t`, `tpp_telemetry_params_t`), `tpp_params_t`, and explicit `sizeof`-checked, validated accessors:
* `bool tpp_params_default(tpp_params_t *params, size_t params_size)`
* `bool tpp_params_validate(const tpp_params_t *params, size_t params_size)`
* `bool tpp_engine_get_params(const tpp_engine_t *eng, tpp_params_t *out, size_t out_size)`
* `bool tpp_engine_set_params(tpp_engine_t *eng, const tpp_params_t *params, size_t params_size)`

Device geometry (`width_mm`, `height_mm`, `x_counts`, `y_counts`, `firmware_deadband_mm`), `natural_scroll`, and portable deadband targets (`pointer_touchdown_mm`, `scroll_touchdown_mm`, `reversal_cushion_mm`) stay owned by `tpp_device_info_t` and `tpp_config_t`, so applying tuned or default `tpp_params_t` never overwrites them.

### Pure `evdev` decoder ([include/touchpadphysics-evdev.h](../include/touchpadphysics-evdev.h) + [include/touchpadphysics-evdev-linux.h](../include/touchpadphysics-evdev-linux.h))

Compositors that do not already decode raw `ABS_MT_*` streams can use the companion decoder without pulling in `libevdev`:
* [include/touchpadphysics-evdev.h](../include/touchpadphysics-evdev.h) (`src/evdev_decoder.c`): pure, OS-independent state machine (`tpp_evdev_decoder_create`, `tpp_evdev_decoder_feed`, `tpp_evdev_decoder_sync_slot` with `tpp_evdev_slot_sync_t`, `tpp_evdev_decoder_set_current_slot`, `tpp_evdev_caps_to_device_info`) that handles MT slot tracking, Y-axis inversion, hover-to-touch transitions, `ABS_MT_TOUCH_MAJOR`/`MINOR`/`ORIENTATION` geometry, and `TPP_CONTACT_FW_PALM` (`MT_TOOL_PALM`) with zero syscalls. `tpp_evdev_frame_t` reports `ev_time_ns` on `CLOCK_MONOTONIC` (without decoding `EV_MSC` / `MSC_TIMESTAMP`), which callers pass for both `t_ns` and `hw_t_ns` in `tpp_push_contacts()`. `tpp_evdev_caps_to_device_info()` populates `x_counts` and `y_counts` from the logical `max - min` spans, so those fields remain valid without rescaling when a compositor overrides `width_mm` and `height_mm` from `libinput_device_get_size()`. Passing the resolved `tpp_device_info_t` to `tpp_evdev_decoder_create(&caps, &dev)` keeps decoder coordinate scaling synchronized with `tpp_engine_create(&dev, &cfg)`; passing `dev == NULL` derives dimensions from `caps`.
* [include/touchpadphysics-evdev-linux.h](../include/touchpadphysics-evdev-linux.h): header-only `static inline` helpers (`tpp_evdev_caps_from_fd`, `tpp_evdev_caps_from_linux_probe`, `tpp_evdev_sync_from_fd`, `tpp_evdev_set_monotonic_clock`) that read `EVIOCGABS` / `EVIOCGBIT` / `EVIOCGPROP` / `EVIOCGMTSLOTS` and set `CLOCK_MONOTONIC` on an fd the compositor opened via `logind`/`seatd`, keeping `libtouchpadphysics.so` strictly syscall-free.

### Structured pull-based logging ([include/touchpadphysics-log.h](../include/touchpadphysics-log.h) + [include/touchpadphysics-log-fmt.h](../include/touchpadphysics-log-fmt.h))

To keep `libtouchpadphysics.so` free of `stdio` imports and avoid re-entrant or cross-thread callbacks, both `tpp_engine_t` and `tpp_assist_t` record diagnostics into inline 64-entry ring buffers of fixed 64-byte `tpp_log_record_t` structs:
* **Zero overhead when off:** Default level is `TPP_LOG_OFF`, leaving internal FSM log pointers `NULL`.
* **Per-subsystem filtering:** Call `tpp_engine_set_log_filter(eng, level, subsystem_mask)` (or `tpp_assist_set_log_filter()`) with a bitmask of `TPP_LOG_SUBSYS_ENGINE`, `CONTACTS`, `SCROLL`, `TAP`, `GESTURE`, and `ASSIST` (`TPP_LOG_SUBSYS_ALL` enables all six). Records carry host `CLOCK_MONOTONIC` `t_ns`, or `0` on instantaneous calls (`set_config`, `set_physics_flags`, `notify_focus_changed`, `reset`, `set_telemetry_latency`). `tpp_engine_reset()` preserves unread logs and appends `TPP_LOG_ENGINE_RESET`. At `DEBUG`, the engine logs discrete state transitions and click decisions (including every committed tap click, non-palm telemetry clearance, and edge/thumb promotion) without per-VSync pointer or scroll noise; see [logging-and-tracing.md](logging-and-tracing.md#22-diagnosing-false-positive-clicks-and-assist-failures) for a diagnostic guide.
* **Shell-side formatting:** Core `libtouchpadphysics.so` exports zero-syscall name lookups (`tpp_log_level_name`, `tpp_log_subsystem_name`, `tpp_log_kind_name`). C and C++ compositors can include the optional header-only [include/touchpadphysics-log-fmt.h](../include/touchpadphysics-log-fmt.h) (`tpp_log_record_format()`) to format records with `snprintf`. Rust compositors drain stack-allocated `LogBatch` values via `Engine::drain_logs()` and `HardwareAssist::drain_logs()` and format `LogRecord` via `core::fmt::Display` or match `LogPayload` fields directly.

### Complete C11 setup and event loop

```c
#include <touchpadphysics.h>
#include <touchpadphysics-evdev.h>
#include <touchpadphysics-evdev-linux.h>

/* 1. Configure monotonic timestamps and probe capabilities on a compositor-opened evdev fd. */
if (tpp_evdev_set_monotonic_clock(fd) < 0) {
    return;
}

tpp_evdev_caps_t caps;
tpp_device_info_t dev;
if (tpp_evdev_caps_from_fd(fd, &caps, &dev) < 0) {
    return;
}

tpp_evdev_decoder_t *dec = tpp_evdev_decoder_create(&caps, &dev);
if (!dec) {
    return;
}
tpp_evdev_sync_from_fd(fd, &caps, dec);

tpp_config_t cfg;
tpp_config_default(&cfg);
tpp_engine_t *eng = tpp_engine_create(&dev, &cfg);
if (!eng) {
    tpp_evdev_decoder_destroy(dec);
    return;
}

/* 2. On each input_event from the evdev fd: */
tpp_evdev_frame_t frame;
if (tpp_evdev_decoder_feed(dec, ev.type, ev.code, ev.value, ev_time_ns, &frame)) {
    bool was_armed = tpp_need_vsync_tick(eng);
    bool arm_vsync = tpp_push_contacts(eng, frame.ev_time_ns, frame.ev_time_ns,
                                       frame.contacts, frame.n_contacts);
    for (int i = 0; i < frame.n_buttons; i++) {
        tpp_event_batch_t batch;
        arm_vsync |= tpp_push_button(eng, frame.buttons[i].t_ns,
                                     frame.buttons[i].code, frame.buttons[i].pressed, &batch);
        /* Dispatch batch.events[0..batch.count-1] in order immediately. */
    }
    if (!was_armed && arm_vsync) {
        /* Wake the output once on the false -> true transition. */
    }
}

/* 3. Once per VBlank right before sending wl_surface::frame callbacks: */
if (tpp_need_vsync_tick(eng)) {
    tpp_event_batch_t batch;
    tpp_tick_vsync(eng, target_present_ns, now_ns, &batch);
    for (uint32_t i = 0; i < batch.count; i++) {
        const tpp_event_t *e = &batch.events[i];
        switch ((tpp_event_type_t)e->type) {
            case TPP_EVENT_POINTER_MOTION: /* e->data.pointer_motion.dx / dy */ break;
            case TPP_EVENT_BUTTON: /* e->data.button.code / pressed */ break;
            case TPP_EVENT_SCROLL: /* WL_POINTER_AXIS_SOURCE_FINGER: e->data.scroll.dx / dy */ break;
            case TPP_EVENT_SCROLL_STOP: /* e->data.scroll_stop.horizontal / vertical / reason */ break;
            case TPP_EVENT_GESTURE_SWIPE_BEGIN: /* e->data.gesture_swipe_begin.fingers */ break;
            case TPP_EVENT_GESTURE_SWIPE_UPDATE: /* e->data.gesture_swipe_update.dx_mm / dy_mm */ break;
            case TPP_EVENT_GESTURE_SWIPE_END: /* e->data.gesture_swipe_end.fingers / cancelled */ break;
            case TPP_EVENT_GESTURE_PINCH_BEGIN: /* e->data.gesture_pinch_begin.fingers */ break;
            case TPP_EVENT_GESTURE_PINCH_UPDATE: /* e->data.gesture_pinch_update.dx_mm / dy_mm / scale / rotation_deg */ break;
            case TPP_EVENT_GESTURE_PINCH_END: /* e->data.gesture_pinch_end.fingers / cancelled */ break;
        }
    }
    if (batch.need_vsync_tick) {
        /* Keep scheduling the next output VBlank tick. */
    }
}
```

### Optional hardware assist (`hardware/`, `-ltouchpadphysics-hardware`)

Touchpads whose kernel driver omits `ABS_MT_TOUCH_MAJOR` and calibrated pressure (such as the PixArt PJP274 / PIXA3854 `093A:0274`) can attach an optional companion driver through `libtouchpadphysics-hardware` without adding OS syscalls or vendor dependencies to core `libtouchpadphysics.so`.

* **Shared headers (`hardware/include/`):** [touchpadphysics-heatmap.h](../hardware/include/touchpadphysics-heatmap.h) provides zero-syscall 2D capacitance heatmap segmentation and geometric matching; [touchpadphysics-assist.h](../hardware/include/touchpadphysics-assist.h) provides the 20-sample p95 latency tracker, `size_t`-guarded `tpp_assist_options_t`, and generic probe/demand/poll/lifecycle API.
* **Isolated vendor drivers (`hardware/drivers/<vendor>/`):** Vendor drivers depend only on public `include/touchpadphysics.h` and `hardware/include/*.h`, and return `NULL` with `TPP_ASSIST_PROBE_UNSUPPORTED` or `TPP_ASSIST_PROBE_NO_PERMISSION` when unsupported or unprivileged so compositors fall back cleanly to pure `evdev`.

See [hardware-assist.md](hardware-assist.md) for the PixArt `udev` rule, compositor event-loop wiring, and vendor driver guide.

---

## 4. Wayland compositor integration guide

Any Wayland compositor integrates `libtouchpadphysics` in four localized steps without patching `libinput` or modifying Wayland clients.

### Four-step recipe

1. **Claim touchpads without replacing `libinput`.** When `libinput` (or `udev`) discovers a touchpad, read `libinput_device_get_size()` if applying `libinput` size quirks, then mute that device inside `libinput` (`SendEventsMode::DISABLED`) **before** calling `logind`/`seatd` `open()` on `/dev/input/<sysname>`. `systemd-logind`'s `TakeDevice(major, minor)` allows only one active handle per session, so `libinput` must close its fd via `close_restricted()` before the compositor opens the same devnode; if opening or probing fails, re-enable `SendEventsMode::ENABLED` to fall back to `libinput`. Pass the single resolved `tpp_device_info_t` (with any `libinput_device_get_size()` override applied) to both `tpp_evdev_decoder_create(&caps, &dev)` and `tpp_engine_create(&dev, &cfg)` so decoder coordinates and engine geometry stay synchronized. Mice, keyboards, trackpoints, and tablets remain on `libinput`.
2. **Feed raw `evdev` frames on the main input loop.** On `SYN_REPORT`, decode `ABS_MT_*` slots into `tpp_contact_t[]` and call `tpp_push_contacts()` (before `tpp_push_button()` when both arrive in the same `SYN_REPORT`). When `need_vsync_tick` transitions from `false` to `true`, wake the output currently holding the pointer cursor once rather than re-scheduling a render on every active `evdev` report (repeated zero-damage render requests can starve estimated-VBlank callbacks on damage-driven compositors before the first tick emits motion). Physical `BTN_LEFT`/`BTN_RIGHT`/`BTN_MIDDLE` events dispatch immediately via `tpp_push_button()`.
3. **Wire keyboard and focus context hooks (and avoid re-entrant lock dispatch).**
   * Non-modifier key press: call `tpp_notify_typing_activity(eng, t_ns)` to arm disable-while-typing (DWT); this emits no events and needs no deferred dispatch.
   * Modifier and seat physics flags: map compositor keyboard modifiers, user settings, or seat states onto `tpp_physics_flags_t` and call `tpp_set_physics_flags(eng, flags, out)`. The recommended default keyboard mapping sets `TPP_PHYSICS_FLAG_MOMENTUM_BRAKE` whenever `Ctrl`, `Alt`, or `Super` is held while excluding `Shift` so `Shift+scroll` keeps smooth inertial coasting, leaving `TPP_PHYSICS_FLAG_FINE_POINTER` and `TPP_PHYSICS_FLAG_FINE_SCROLL` opt-in for compositor bindings. If `out` is non-empty, schedule dispatch so momentum never enters `Ctrl+scroll` zoom. Because `tpp_engine_reset()` clears held flags to `TPP_PHYSICS_FLAG_NONE` (failing safe on VT switch), re-push current seat flags right after `tpp_engine_reset()` during `SYN_DROPPED` recovery.
   * Pointer/keyboard focus change or surface unmap: call `tpp_notify_focus_changed(eng, out)` synchronously to cancel C engine momentum, then defer Wayland `axis_stop` dispatch to the next event-loop turn (for example an idle callback) so the hook never re-enters compositor pointer dispatch while seat or keyboard locks are held.
4. **Tick once per VBlank right before sending Wayland frame callbacks.** On the output containing the pointer, call `tpp_tick_vsync(target_present_ns, now_ns)` and dispatch `out` immediately before sending `wl_surface::frame` callbacks to clients. Clients receive one resampled `wl_pointer::frame` in the same socket flush as their frame callback, eliminating compositor boundary races across 60 Hz, 144 Hz, and VRR. Add a fallback watchdog timer (armed at roughly `1.25x` the output's refresh period, stepping at `1.0x` once in fallback mode) in case DPMS, mirroring, or empty-frame throttling suppresses frame callbacks, passing `target_present_ns = now_ns + refresh_period_ns` so fallback ticks stay on the same presentation timeline as VBlank ticks.

**Optional hardware assist:** To add capacitive palm sensing and firmware deadband reporting through `libtouchpadphysics-hardware`, probe on attach via `tpp_assist_probe_evdev()` before creating `tpp_engine_t`, copy `tpp_assist_firmware_deadband_mm(assist)` into `dev.firmware_deadband_mm`, create the engine, then watch `notify_fd` on the main event loop. Publish `tpp_engine_telemetry_demand()` after contact and VSync updates, drain telemetry into `tpp_push_contact_telemetry()`, and forward VT pause/resume and `SYN_DROPPED` resets. See [hardware-assist.md](hardware-assist.md) for the exact lifecycle.

### Settings boundary: library vs. compositor shell

`libtouchpadphysics` owns hardware and ergonomic touchpad settings that are common across Wayland desktops (`tpp_config_t`). Seat-level policy and desktop bindings stay in each compositor shell:

* **Owned by `libtouchpadphysics` (`tpp_config_t`):** All hardware and ergonomic touchpad settings listed in Section 3 (pointer profile and scale, scroll method and momentum, two-finger pinch/rotate, portable touchdown and reversal deadbands, tap and drag-lock, multi-finger drag, clickpad methods, left-handed and middle-button emulation, and disable-while-typing).
* **Owned by the compositor shell:** Disabling the touchpad entirely or when an external mouse is attached (`DeviceState::DisabledOnExternalMouse`, Fn-key toggle), mapping desktop UI slider ranges onto `pointer_scale` / `scroll_scale`, interpreting 3/4-finger workspace swipes, and applying hardware size quirks (`libinput_device_get_size()`). When a compositor disables a touchpad at the seat layer, it stops feeding contacts and calls `tpp_engine_reset()` so held buttons or momentum release cleanly.

### Concrete walkthrough: `cosmic-comp` (Smithay)

`cosmic-comp` dispatches all input through a generic `InputBackend` method (`State::process_input_event<B: InputBackend>` in `src/input/mod.rs`) and already runs a second backend (`EiInput` in `src/libei.rs`) alongside `libinput`. Integration requires one new module plus four small hooks:

1. **Device claim (`src/backend/kms/mod.rs` inside `init_libinput`):**
   ```rust
   if let InputEvent::DeviceAdded { device } = &mut event {
       if state.attach_tpp_device(device) {
           return; // claimed under COSMIC_TOUCHPAD_ENGINE=tpp; muted libinput handle stays off the seat
       }
   }
   ```
   Guard `src/config/mod.rs::update_input()` so reloading COSMIC Settings updates `Engine::set_config()` instead of unmuting the `libinput` handle. Mute via `SendEventsMode::DISABLED` before opening the devnode through `SessionFd::open_monotonic()` (which enforces `EVIOCSCLOCKID(CLOCK_MONOTONIC)` and closes via `LibSeatSession::close()` automatically on drop), and remove any prior `calloop` token for that `sysname` if `libinput.resume()` re-emits `DeviceAdded` on VT switch.

2. **VSync tick right before `send_frames` (`src/backend/kms/surface/mod.rs`):**
   `cosmic-comp` renders on per-output threads and sends `SurfaceCommand::SendFrames` back to the main `calloop` thread right before flushing `wl_surface::frame` callbacks. Extending `SendFrames` to include `present_time: Time<Monotonic>` from `surface_thread`'s `self.timings` gives the main thread the real presentation timestamp. Because `SurfaceThreadState` intentionally sends `SendFrames` twice per refresh with the same `sequence` (after `redraw()` submission and again on `on_vblank()`), `tick_touchpad_physics_for_output()` deduplicates by `sequence` just like `Common::send_frames()`:
   ```rust
   Event::Msg(SurfaceCommand::SendFrames { sequence, present_time }) => {
       if output_clone.mirroring().is_some() {
           return;
       }
       state.tick_touchpad_physics_for_output(&output_clone, sequence, present_time);
       state.common.send_frames(&output_clone, Some(sequence));
   }
   ```

3. **Dispatch via `InputEvent<TppBackend>` (`src/backend/kms/touchpad_physics.rs`, `src/input/mod.rs`, `src/wayland/handlers/seat.rs`):**
   Implementing Smithay's `InputBackend` for `TppBackend` directly inside `cosmic-comp` keeps `touchpadphysics` decoupled from pinned Smithay revisions while letting `cosmic-comp`'s existing `PointerMotion`, `PointerButton`, `PointerAxis`, `GestureSwipe*`, `GesturePinch*`, and `GestureHold*` handlers run unchanged:
   * `dispatch_tpp_events()` passes `batch.as_slice()` into the pure `translate_tpp_events()` helper and forwards each translated `InputEvent<TppBackend>` in order, requiring no shadow `gesture_active` flag because the engine guarantees strict, mutually exclusive `GestureSwipeBegin`/`End` and `GesturePinchBegin`/`End` pairing (including on `reset()`, config disable, and physical clicks).
   * `PointerAxisEvent::source()` returns `AxisSource::Finger`. Because `Event::Scroll` and `Event::ScrollStop` are distinct ordered events, non-zero scroll deltas and Smithay's `Some(0.0)` `axis_stop` sentinel naturally dispatch as separate `PointerAxis` events in the exact order emitted.
   * `Event::ScrollStop` is followed by `GestureHoldBegin` + `GestureHoldEnd(cancelled = true)` (`zwp_pointer_gesture_hold_v1`) on mid-glide cancels (`TouchCaught`, `Cancelled`) and active-lift stops so Firefox APZ and GTK4 abort toolkit flings, while natural momentum-decay stops (`ScrollStopReason::Natural` immediately following a `momentum_phase = Ended` frame in the same batch) emit `wl_pointer::axis_stop` alone.
   * `InputEvent::Keyboard`, pointer focus crossings, and `SeatHandler::focus_changed` cancel momentum synchronously in the C engine and defer `dispatch_tpp_events()` via `event_loop_handle.insert_idle(...)`, avoiding a self-deadlock on Smithay's non-reentrant `KeyboardInternal` mutex held during `SeatHandler::focus_changed`.
   * Cleanup batches returned by `set_config()` and `reset()` are dispatched on config changes, device detach, and `SYN_DROPPED` (and ignored across VT pause/resume).
   * Optional hardware assist (`touchpadphysics-hardware`) probes via `HardwareAssist::probe_evdev()` before `Engine::new()` so `dev_info.firmware_deadband_mm` receives `hw.firmware_deadband_mm()`, registers `notify_fd` on `calloop` after `evdev` registration succeeds, publishes `engine.telemetry_demand()` on `SYN_REPORT` and VSync ticks, feeds polled telemetry into `engine.push_contact_telemetry()`, and forwards VT `pause()`/`resume()` and `SYN_DROPPED`/disable `reset()`.
   * Structured logging and opt-in rolling trace capture bridge cleanly onto `cosmic-comp`'s `tracing` subscriber and `calloop` event loop via `COSMIC_TOUCHPAD_LOG` (defaulting to `warn`, emitting `debug`/`trace` through `tracing::info!` with a `level` field so release builds keep `release_max_level_info` intact) and `COSMIC_TOUCHPAD_TRACE` (5-minute / 16 MiB rolling in-RAM `.jsonl` dump over `$XDG_RUNTIME_DIR/cosmic-touchpad-trace.sock`). See [logging-and-tracing.md](logging-and-tracing.md) for usage and integration examples.

### Mapping to other Wayland compositors

| Compositor | Device open / mute | VSync tick point | Wayland emission API |
| --- | --- | --- | --- |
| **COSMIC (`cosmic-comp` / Smithay)** | `LibSeatSession::open()` + `SendEventsMode::DISABLED` | Main-thread `SurfaceCommand::SendFrames` | `State::process_input_event<TppBackend>` into `PointerHandle` |
| **GNOME (`mutter`)** | `MetaBackendNative` / `libseat` + mute in `MetaSeatImpl` | `ClutterFrameClock` dispatch (`meta-kms`) | `ClutterEvent` (`CLUTTER_SCROLL_SOURCE_FINGER`) |
| **KDE (`kwin`)** | `Session::openRestricted()` + mute in `LibInput::Connection` | `OutputFrame` / DRM VBlank on active output | `PointerInputRedirection::processAxis(PointerAxisSource::Finger)` |
| **Sway / labwc (`wlroots`)** | `wlr_session_open_file()` + mute `wlr_libinput_get_device_handle()` | `wlr_output.events.frame` on cursor's output | `wlr_seat_pointer_notify_axis(..., WL_POINTER_AXIS_SOURCE_FINGER)` |

---

## 5. Origin and empirical basis

The physics model and default parameters in `libtouchpadphysics` originate from `touchpad-quest` (part of [linuxtouchpad.org](https://linuxtouchpad.org)), a clean-room black-box study of an Apple Silicon MacBook trackpad. No proprietary source code or binaries were inspected or used.

Across 52 synchronized telemetry sessions pairing raw physical millimeter finger coordinates and hardware timestamps against native macOS pointer and scroll output, the resulting model achieved:
* **Pointer fidelity:** `3.30 pt` RMSE and `+0.12%` / `+0.17%` aggregate scale across 441 single-finger strokes spanning slow micro-positioning, ballistic sweeps, click-and-drag, and fingertip landing flatten/shift ([fingertip landing bloom](glossary.md#touchpad-ergonomics-and-state-machines)).
* **Scroll and momentum fidelity:** `0.9991x` active scroll, `0.9941x` momentum coast, and `0.9959x` combined scroll distance (`4.00%` RMSE across 30 two-finger drag and flick sessions).
* **Multi-rate invariance:** `1.0000x` momentum launch invariance across synthetic `40` to `240 Hz` sensors, and `< 0.28%` distance drift across `60, 90, 120, 144, 240 Hz` and VRR displays.

---

## 6. Known tradeoffs and boundaries

* **Toolkit kinetic scrolling and overscroll rubber-banding during OS momentum.** Because `wl_pointer` has no `momentum_phase` yet, `cosmic-comp` follows mid-glide and active-lift `axis_stop` events with a cancelled `zwp_pointer_gesture_hold_v1` (see Section 2 item 5 and [rationale.md](rationale.md) Finding C), while natural momentum-decay stops emit `axis_stop` alone. That workaround carries two trade-offs: clients listening to 2-finger hold gestures see synthetic cancelled holds after mid-glide or active-lift scroll stops, and OS momentum reaching a document edge still looks to Firefox and GTK4 like fingers pulling elastic overscroll rather than inertia bouncing back. `tpp_event_scroll_t` separates `scroll_phase` and `momentum_phase`, and `tpp_event_scroll_stop_t` carries `tpp_scroll_stop_reason_t`, so compositors can drop the `hold` workaround once Wayland adds an explicit `momentum_phase` event.
* **Deferred single-tap latency when `tap_drag` is enabled.** To avoid emitting a premature `BTN_LEFT(Pressed)` hold on the first tap lift (which starts spurious drag grabs on window titlebars and breaks double/triple-tap separation), `libtouchpadphysics` defers single-tap `[PRESS, RELEASE]` emission for `tap_drag_timeout_s` (`0.180 s`) whenever `tap_drag == true`, matching `libinput`. Setting `tap_drag = false` or `tap_drag_timeout_s = 0.0` emits single taps immediately on lift with zero delay.
* **Multi-monitor mixed refresh rates.** When the pointer crosses between displays at different refresh rates (such as `60 Hz` and `144 Hz` / VRR), the compositor ticks `tpp_tick_vsync()` from whichever output currently holds the pointer. Because both the resampler and the sub-stepped midpoint momentum integrator are continuous-time, changing tick rates mid-session preserves scroll distance within `0.28%`.
* **Touchpads without contact-size telemetry.** Many I2C touchpads omit `ABS_MT_TOUCH_MAJOR` and `ABS_MT_PRESSURE`. The core runs cleanly with `flags == 0` (relying on edge zones, pair span guards, and velocity rules), uses native `ABS_MT_TOUCH_MAJOR`/`MINOR`/`ORIENTATION` automatically when kernel drivers provide them, and supports optional hardware-assist drivers via `libtouchpadphysics-hardware` (starting with PixArt PIXA3854 `093A:0274`) to measure capacitance heatmaps and cancel short accidental palm clicks retroactively.
