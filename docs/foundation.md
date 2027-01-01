# libtouchpadphysics foundation

This document is the authoritative theory of `libtouchpadphysics`: how the whole system fits together, why each boundary sits where it does, what breaks if a boundary moves, and which invariants the codebase enforces.

Use the companion guides for deeper task-specific work:

* **Integrating into a Wayland compositor (C11 or Rust):** [compositor-integration.md](compositor-integration.md)
* **Inside the physics algorithms, FSMs, and tuning API:** [physics-model.md](physics-model.md)
* **Why these ecosystem choices were made:** [rationale.md](rationale.md)
* **Hardware assist architecture and adding drivers:** [hardware-assist.md](hardware-assist.md) (and [docs/hardware/pixart-pixa3854.md](hardware/pixart-pixa3854.md) for Framework 13 / PixArt setup)
* **Decision logging, false-click forensics, and trace capture:** [logging-and-tracing.md](logging-and-tracing.md)
* **Coding patterns, ABI hygiene, and verification:** [engineering-practices.md](engineering-practices.md)
* **Plain-English term definitions:** [glossary.md](glossary.md)

---

## 1. The five-layer Linux stack and boundary-isolation thesis

Touchpad physics is continuous-time geometry and state arbitration. Real Linux touchpads fail at three separate privilege, lifecycle, and licensing boundaries: below `evdev`, beside `evdev`, and above Wayland. Pulling any of those realities into core `libtouchpadphysics.so` would break determinism, offline replay, portability across compositors, or MIT licensing.

Each layer therefore isolates one OS, privilege, or toolkit constraint behind a narrow, data-only contract:

| Layer | Owner and license | Responsibilities | Boundary contract |
| --- | --- | --- | --- |
| **1. Below `evdev` (optional firmware fix)** | [contrib/hid-bpf/pixart-pixa3854-hires/](../contrib/hid-bpf/pixart-pixa3854-hires/README.md) (`GPL-2.0`, root / `bpffs`) | Unlocks native `96 cpi` (`10704 x 7016`) on PixArt `PIXA3854` via kernel HID-BPF `struct_ops` with zero extra I2C traffic. | Pure `evdev` axis spans (`x_counts`, `y_counts`). Core has zero awareness of HID-BPF; when `step_mm <= 0.025 mm`, FSM 1 bypasses coarse smoothing automatically. Shares `hidraw` MCU registers with hardware assist solely via advisory `flock`. |
| **2. Core physics (`libtouchpadphysics.so`)** | `include/`, `src/` (`MIT`, `-lm` only, zero syscalls) | Deterministic VSync lookback resampling, 7-FSM contact/pointer/scroll/pinch/drag/tap arbitration, pure `evdev` Type B decoding, and pull-based logging. | Pure C11 value types and explicit clocks (`t_ns`, `hw_t_ns`, `target_present_ns`). Opens no files, spawns no threads, never calls `clock_gettime()` or `stdio`. |
| **3. Beside `evdev` (optional capacitive assist)** | `hardware/`, `libtouchpadphysics-hardware` (`MIT`, `uaccess` + worker thread) | Demand-driven capacitance heatmap reads over `hidraw`, 2D watershed/PCA segmentation, adaptive 20-sample p95 latency tracking, firmware deadband reporting, and opt-in raw heatmap capture. | Pull-driven temporal contract (`tpp_telemetry_demand_t` -> `tpp_contact_telemetry_t`, observed p95 latency, `firmware_deadband_mm`, `eventfd`). Drivers report physical measurements, never driver-local palm booleans. |
| **4. Runtime, trace, and compositor shells** | `linux/`, `trace/`, `bindings/rust/`, Wayland compositor (`MIT`) | `libtouchpadphysics-linux` wraps `evdev` reads, `CLOCK_MONOTONIC`, `SYN_DROPPED`, optional assist multiplexing, and the fallback tick pacer (`timerfd`) behind one `epoll` fd; `libtouchpadphysics-trace` owns the OS-independent rolling binary ring and `schema_version: 1` `.jsonl` serializer; the compositor owns seat fd lifecycle (`logind`/`seatd`), `libinput` muting, DRM VBlank pacing, focus and keyboard mapping onto `tpp_physics_flags_t`, and `WL_POINTER_AXIS_SOURCE_FINGER` delivery. | `tpp_event_batch_t` ordered output batches, single-fd `epoll` dispatch, semantic physics flags, and zero-alloc `cc`-bundled Rust crates verified directly against C11 headers. |
| **5. Above Wayland (toolkits and optional shim)** | Toolkits (GTK, Qt, Iced, Gecko, Blink, GPUI) + [contrib/gtk-scroll-shim/](../contrib/gtk-scroll-shim/README.md) (`MIT`) | Content-aware rubber-banding, nested scroll chaining, and CSS `scroll-snap`. Optional 3-symbol `LD_PRELOAD` shim normalizes WebKit2GTK 4.x (`4x` speed + un-cancellable kinetic fling), WebKitGTK 6.0, and opt-in GTK 3 while unconditionally bypassing Gecko (`libxul.so`). | Wayland `WL_POINTER_AXIS_SOURCE_FINGER`, per-axis `wl_pointer::axis_stop`, and `zwp_pointer_gesture_hold_v1` cancellation. Keeps per-app quirks out of core and compositors. |

Only the Wayland compositor has simultaneous access to raw `evdev` contacts, the DRM VBlank clock, active window focus, global keyboard state, and `WL_POINTER_AXIS_SOURCE_FINGER`. For the empirical `uinput` and `axis_source` proof, see [rationale.md](rationale.md).

---

## 2. Repository and module ownership map

```text
libtouchpadphysics/
  include/
    touchpadphysics.h             # Core C11 ABI (zero syscalls, -lm only, header-owned _Static_asserts)
    touchpadphysics-log.h         # Pull-based 64-byte log record ABI and static enum name lookups
    touchpadphysics-log-fmt.h     # Optional header-only snprintf formatter for C/C++ shells
    touchpadphysics-tuning.h      # sizeof-guarded per-FSM tpp_params_t tuning API
    touchpadphysics-evdev.h       # Pure OS-independent evdev Type B ABS_MT_* slot decoder
    touchpadphysics-evdev-linux.h # Optional header-only Linux ioctl capability, sync, and clock helpers
  src/
    tpp_internal.h                # Shared core math, pi constants, saturating ns helpers, contact predicates
    log_internal.h                # Header-only 64-slot ring buffer (shared with hardware/src/assist_internal.h)
    lazy_ring_internal.h          # Header-only lazy SPSC ring macro (shared with hardware/ and linux/)
    resampler.c / _internal.h     # VSync lookback resampler and idle-only VSync lead tracker
    physics_model.c / _internal.h # FSMs 1 to 5 + gesture FSM in pure physical kinematics (macOS scroll signs)
    tap_click.c / _internal.h     # Sole button arbiter: 10-state tap/drag/verify + 6-state middle-button emu
    engine.c                      # Wayland orchestrator: batch coalescing, DWT, telemetry cache, log ring
    evdev_decoder.c               # Pure 4-state Type B slot machine (no <sys/ioctl.h>)
    log.c                         # Static zero-syscall log name lookups
  hardware/
    include/
      touchpadphysics-heatmap.h   # Pure C11 2D capacitance watershed/PCA segmentation and geometric matcher
      touchpadphysics-assist.h    # Adaptive 20-sample p95 timing tracker, options, raw frame, probe/poll API
    src/
      assist_internal.h           # Driver vtable, shared tpp_assist_sinks_t (atomic guards + src/log_internal.h)
      assist_raw_ring.h           # Lazy 16-slot 4648-byte raw heatmap ring buffer (via src/lazy_ring_internal.h)
      heatmap_internal.h          # Pure grid-index clamping helpers
      heatmap.c                   # Zero-syscall stack-allocated watershed + weighted PCA
      assist_timing.c             # 20-sample p95 window, 5 s reprobe escape, exponential error backoff
      assist_registry.c           # Driver dispatch, probe status ranking, deadband clamping, sink drains
    drivers/
      pixart/
        pixart_protocol.h/.c      # Zero-syscall 0x41/0x42/0x43 codec, uevent parser, row-capped read planner
        pixart_hidraw_linux.c     # Thin Linux sysfs + hidraw + flock + pthread + eventfd worker shell
  linux/
    include/
      touchpadphysics-linux.h     # Per-device Linux single-fd epoll reactor, fallback tick pacer, capture rings
    src/
      linux_logic.h/.c            # Pure zero-syscall option validation, fallback tick pacer FSM, evdev time math
      capture_rings.h             # Opt-in lazy 32-slot evdev and applied-telemetry rings (via src/lazy_ring_internal.h)
      linux_device_internal.h     # Internal epoll reactor state
      linux_device.c              # Thin Linux epoll + evdev + timerfd + optional assist shell
  trace/
    include/
      touchpadphysics-trace.h     # OS-independent rolling binary trace ring and schema_version 1 JSONL writer
    src/
      trace_recorder.c            # Linked-list ring with time/byte eviction, note sanitizer, JSONL serializer
  bindings/rust/
    abi_check_common.h/.rs        # Shared C-vs-Rust compiled header layout and constant verification
    touchpadphysics-sys/          # #![no_std] cc-bundled core C11 + Linux ioctl wrapper (MSRV 1.79)
    touchpadphysics/              # Safe, Smithay-free, zero-alloc InlineBuf Rust wrapper
    touchpadphysics-hardware/     # Optional safe Rust companion crate with lazy full-ring raw_scratch
    touchpadphysics-linux/        # Recommended Linux single-fd LinuxDevice<F> wrapper (re-exports core types)
    touchpadphysics-trace/        # Optional OS-independent Rust TraceRecorder wrapper
  contrib/
    gtk-scroll-shim/              # Optional standalone MIT LD_PRELOAD shim for WebKitGTK 4.x/6.0 and GTK 3
    hid-bpf/pixart-pixa3854-hires/# Optional standalone GPL-2.0 Linux 6.12+ HID-BPF 96 cpi unlock + CLI
  tests/                          # Native C11 unit/FSM/ABI tests + check_zero_syscalls.py + check_symbol_prefix.py
  tools/                          # Optional macOS JSONL trace replay (-Dtrace_replay=true)
```

**Header-sharing boundary between `src/` and companion libraries:** `hardware/src/assist_internal.h` includes core's zero-syscall, header-only [src/log_internal.h](../src/log_internal.h), and both `hardware/src/assist_raw_ring.h` and `linux/src/capture_rings.h` include header-only [src/lazy_ring_internal.h](../src/lazy_ring_internal.h) so all lazy capture rings share one implementation. `hardware/`, `linux/`, and `trace/` never include core physics, resampler, or tap-click internals (`src/tpp_internal.h`, `src/physics_model_internal.h`, `src/resampler_internal.h`, `src/tap_click_internal.h`) and link only public `TPP_API` exports.

---

## 3. Core runtime architecture: the seven-FSM sequential pipeline

The core library is not a flat fan-out of independent state machines. It is a **strictly ordered sequential pipeline** spanning seven coupled state machines (FSMs 1 through 5, `tpp_gesture_fsm_t`, the 10-state tap/drag FSM, and the 6-state middle-button-emulation FSM) with deliberate cross-FSM feedback:

```text
evdev SYN_REPORT (40 to 240 Hz, ev_time_ns)
  └─> Lookback Contact Resampler (32-slot ring, idle-only VSync lead, unified t_sample)
        │  Passes (id, state) topology changes verbatim; interpolates steady motion.
        ▼
tpp_tick_vsync() / tpp_push_button() flush -> feed_contact_frame()
  1. DWT gate                  (latches on 0->N arrival when idle; physical click clears it)
  2. Telemetry cache overlay   (20-slot LRU cache merges async ellipse, pressure, fw_palm)
  3. FSM 1: Contact tracker    (8 roles classified on raw coords; coarse-sensor box smoother)
  4. FSM 5 transitions         (runs BEFORE FSM 2 so 3->2 drag preempts span guard;
                                clears FSM 1 TWO_FINGER_LOCKED_OUT on entry/exit)
  5. FSM 2: Mode router        (two-finger 65 mm / 80 mm pinch-only span guard; picks mode)
  6. Momentum touch-catch      (runs AFTER FSM 2 so dropped wide-span palms cannot kill coast)
  7. Mode exit & launch gate   (BREAK_TOUCH final delta; model-level momentum launch gating)
  8. Active mode dispatch      (FSM 3 pointer | FSM 4 scroll/pinch/edge/momentum [marks FSM 1
                                TWO_FINGER_LOCKED_OUT] | gesture FSM | FSM 5 drag tracking)
  9. Ordered batch emission    (Wayland sign flip, FINE_POINTER / FINE_SCROLL scaling,
                                gesture BEGIN/END pairing, coalescing barriers)
 10. Tap & button arbiter      (sole BTN_* owner: 10-state tap/drag/verify + 6-state middle-emu;
                                skipped on push_button flushes and while DWT-suppressed)
        │
        ▼ (remaining VSync work stepped on the same unified t_sample timeline)
  11. FSM 5 drag timers -> tap_click timers -> FSM 4 sub-stepped momentum coast
```

### Why each module owns its boundary (and what breaks if altered)

* **`resampler.c` owns the clock boundary.** Every VSync-driven timer (multi-finger drag, tap/verify/middle-emu, and momentum coast) steps on `t_sample`, never on raw `now_ns` or `target_present_ns`. Stepping momentum or tap timers on `now_ns` breaks monotonic ordering with the resampled contact frame that launched momentum or lifted a tap, causing negative `dt`, skipped first momentum steps, or premature timer expiration.
* **`physics_model.c` owns pure physical kinematics in macOS scroll sign convention.** Keeping macOS signs inside `physics_model.c` and negating scroll deltas in `engine.c` allows offline macOS trace replay (`tools/replay_traces.py`) to test `physics_model.c` directly without sign shims.
* **`tap_click.c` is the sole button arbiter.** Routing multi-finger drag `BTN_LEFT` presses and releases through `tap_click.c` (rather than emitting `BTN_LEFT` directly from `physics_model.c`) keeps physical clickpad handoff atomic, preventing duplicate presses or orphaned releases when a user clicks mid-drag.
* **Cross-FSM order cannot be rearranged safely:**
  * Running FSM 2 before FSM 5 transitions lets the two-finger span guard collapse a `3 -> 2` finger drag frame into `POINTER` and drop the drag.
  * Running momentum touch-catch before FSM 2 lets a wide-span palm+finger touch cancel coasting momentum before the span guard rejects the palm.
  * Feeding stick-slip smoothed positions into momentum launch velocity introduces filter lag and feedforward overshoot into flick speed; keeping active scroll on the friction smoother while momentum launch reads raw `inst_vel` preserves calibrated flick inertia.
* **Keyboard policy stays in the compositor shell.** Core implements semantic `tpp_physics_flags_t` (`MOMENTUM_BRAKE`, `FINE_POINTER`, `FINE_SCROLL`) rather than keyboard modifier names (`Ctrl`/`Alt`/`Super`/`Shift`), keeping compositor keybinding policy out of the C ABI. `FINE_SCROLL` applies only to active scroll in `engine.c` so toggling a key mid-coast never causes an abrupt velocity jump.

See [physics-model.md](physics-model.md) for the exact state machines, thresholds, and equations inside every stage.

---

## 4. Dual clocks, coordinates, and the signal-conditioning taxonomy

### Two clock domains and physical units

* **Sensor clock (`hw_t_ns`):** Used exclusively for contact smoother `dt`, entry velocity, touchdown holdoffs, instantaneous finger speed, EMAs, stationary-pause detection (`80 ms`), and momentum launch velocity. Userspace read-loop jitter cannot distort flick speed. Platforms with a dedicated sensor clock (macOS traces) pass it as `hw_t_ns`; Linux `evdev` callers pass kernel interrupt-time `CLOCK_MONOTONIC` `frame.ev_time_ns` for both `t_ns` and `hw_t_ns` (never raw 16-bit `EV_MSC`/`MSC_TIMESTAMP`, which wraps every `6.5536 s` and omits non-touch packets).
* **Display and host monotonic clock (`t_ns`, `t_sample`, `target_present_ns`, `now_ns`):** Used for resampler lookback and idle-only VSync lead tracking, DWT windows, click-down gain ramps, momentum integration and cancel memory, tap/drag/verify/middle-emu timers, telemetry deadlines, and log timestamps.
* **Coordinates:** Input contacts use physical millimeters with `(0, 0)` at the **bottom-left** corner (`+x` right, `+y` toward the keyboard; invert Linux `evdev` Y). Output deltas use fractional `double` Wayland logical pixels (`pt` at 1x scale, `+x` right, `+y` down), except 3+ finger swipes and 2-finger pinch pan which report `1:1` physical centroid motion in `mm` (`+x` right, `+y` down).
* **Rate independence:** All thresholds and filters use physical units (`mm`, `s`, `pt`) with zero frame-rate constants, keeping pointer trajectories and scroll distances invariant across `40` to `240 Hz` sensors and `60` to `240 Hz` or VRR displays.

### Signal-conditioning taxonomy: one failure mode per layer

Each real-world touchpad defect has one dedicated mechanism positioned so it does not distort adjacent stages:

| Physical failure mode | Owning layer and mechanism | Why it sits here |
| --- | --- | --- |
| **Coarse quantization stair-stepping** (`> 0.025 mm/count`, e.g. `12 cpi` I2C pads) | FSM 1 per-contact quantization-box constant-velocity observer (`smooth.*`) | Running per contact in FSM 1 eliminates slow-pointer gain pumping, scroll stepping, drag jitter, and swipe jitter at once while staying strictly inside the `±0.5`-count rounding interval with zero stop rebound. Fine (`100 cpi`) or HID-BPF-unlocked (`96 cpi`) pads bypass it bit-for-bit. |
| **Sensor MCU spatial hysteresis** (e.g. `0.40 mm` on PixArt `PIXA3854`) | `tpp_device_info_t.firmware_deadband_mm` subtracted from `tpp_config_t` portable targets | Prevents hardware and software deadbands from stacking while clamping non-zero touchdown targets to a `min(0.05 mm, target_mm)` tap-safety floor so stationary taps still click. |
| **High-friction glass stick-slip chatter** (`5` to `15 Hz` catch-release during scroll) | FSM 4 velocity-feedforward 2-pole filter (`scroll_friction_smooth_tau_s = 0.035 s`, `friction.*`) | Cancels steady-state low-pass lag while per-axis `bias_mm` clamping guarantees zero backward recoil on stops even when `firmware_deadband_mm` drives effective `reversal_cushion_mm` to `0.0`. Momentum launch stays unfiltered. |
| **Fingertip landing flatten** (contact center shifts as skin compresses) | FSM 3 landing-bloom re-anchor (`bloom_rate > 4.5 /s` at `< 35 mm/s`) | Re-anchors `TOUCHDOWN_LOCKED` before cursor unlock without adding lag to intentional motion. |
| **Two-finger lift-off distortion** (staggered lift, rolling fingertip, bounce) | FSM 1 `TWO_FINGER_LOCKED_OUT`, FSM 4 peel-off velocity freeze (`min_size < 0.18`), `BREAK_TOUCH` final delta, and `50 ms` + `saw_full_lift` catch debounce | Prevents `2 -> 1` pointer jumps, corrupted flick velocities, and accidental self-braking on lift-off. |
| **Clickpad mechanical switch wobble** | FSM 3 `CLICK_LOCKED` (`2.2 mm` breakout below `10 mm/s`) and click-down `0.24 s` smoothstep gain ramp | Holds stationary clicks steady while easing smoothly into click-and-drag, without slowing fast moving drags or post-release pointer motion. |

---

## 5. Data ownership, pull-based async contracts, and state discipline

### Single owner per data category

* **`tpp_device_info_t` (`48` B):** Owns physical pad geometry and hardware traits (`width_mm`, `height_mm`, `lookback_ns`, `is_clickpad`, `x_counts`, `y_counts`, `firmware_deadband_mm`). Separating logical counts from physical millimeters lets `libinput_device_get_size()` overrides adjust dimensions without rescaling counts.
* **`tpp_config_t` (`128` B):** Owns runtime user settings, fine precision scales, portable deadband targets, and `scroll_friction_smooth_tau_s`.
* **`tpp_params_t` (`touchpadphysics-tuning.h`):** Owns hardware-independent curves and internal FSM constants behind `size_t`-guarded accessors. Replacing `tpp_params_t` never overwrites device geometry or `tpp_config_t`.

### Pull-based async sensing and diagnostics

Both hardware assist and diagnostic logging avoid blocking I/O and cross-thread callbacks by using pull-based value types and ring buffers:

* **Async capacitive telemetry:** Core publishes unverified contact positions and host monotonic `deadline_ns` via `tpp_engine_telemetry_demand()`, prioritizing pending tap anchors (even after lift) before resting live contacts. The assist worker performs demand-driven row-capped SRAM reads (zero idle traffic), segments heatmaps with stack-allocated watershed + weighted PCA, and signals `notify_fd` (`eventfd`). Core derives its bounded tap-verify wait from the driver's outlier-resistant 20-sample p95 tail (`min(p95 + margin, 80 ms)`) and **fails open (`0 ms`)** whenever latency exceeds `80 ms` or error backoff activates.
* **Stale-read travel guard:** Under bus load, a touchdown-triggered capacitance read can complete after a fast finger has moved away and sample empty glass. Core skips async palm rejection for non-tap contacts once travel from touchdown reaches `palm_verify_max_travel_mm` (`4.0 mm`), while still rejecting stationary palms and light grazes.
* **Pull-based diagnostic rings:** Both `tpp_engine_t` and `tpp_assist_t` write fixed `64`-byte `tpp_log_record_t` entries into inline `64`-entry rings (`TPP_LOG_OFF` by default, leaving FSM log pointers `NULL`). `tpp_assist_t` also provides an opt-in lazy `16`-slot raw heatmap ring (`4648` B per frame, zero memory allocated while off) for compositor `.jsonl` trace recorders.

### Unrepresentable-state and ABI discipline

* **Discriminated unions and explicit enums:** FSM 4 (`tpp_scroll_payload_t`) and FSM 5 place phase-specific state inside tagged unions wiped atomically on transition. Every subsystem replaces interacting booleans with explicit enums (`tpp_slot_phase_t`, `tpp_contact_role_t`, `tpp_scroll_state_t`, `tpp_tap_state_t`, `tpp_middle_emu_state_t`, `pixart_worker_state_t`, `tpp_active_gesture_kind_t`). Public enums in `count`-bounded arrays start at `1` so zeroed memory is invalid.
* **C11 ABI and Rust FFI verification:** Every public header owns its `_Static_assert` layout suite (`include/touchpadphysics*.h`, `hardware/include/*.h`), and `touchpadphysics-evdev-linux.h` locks mirrored Linux UAPI constants at compile time. `bindings/rust/` bundles the C11 core via `cc` (`touchpadphysics-sys` is `#![no_std]`), backs batches with zero-alloc stack `InlineBuf<T, N>`, marks raw C union decoders `unsafe`, and verifies struct layouts, alignments, field offsets, enum sizes, and constants directly against the compiled C11 headers during `cargo test`.

---

## 6. System invariants

### Clock, resampling, and VSync pacing
* **Unified `t_sample` timeline:** `tpp_tick_vsync()` steps resampled frames, multi-finger drag timers, `tap_click` timers, and momentum on the same monotonic `t_sample`.
* **Mandatory monotonic `evdev` clock:** `EVIOCSCLOCKID(CLOCK_MONOTONIC)` must succeed; `EV_MSC`/`MSC_TIMESTAMP` is never used.
* **Transition and bijection preservation:** `tpp_resampler_sample()` returns early on `max_out` before advancing `fed_seq` or `last_fed_hw_ns`, preserves same-timestamp topology changes, and matches frame pairs by a 1-to-1 `(id, state)` bijection (`_Static_assert(TPP_MAX_CONTACTS <= 32)`).
* **Lookback vs. future keystroke guard:** DWT and `dt_since_key` comparisons require `t_ns >= last_key_ns` so keystrokes arriving during the `8.5 ms` lookback window do not fabricate zero-delta suppression or logs.
* **Damage-driven pacing:** Compositors wake outputs only on the `false -> true` edge of `tpp_need_vsync_tick()` (surfaced as `res.wake_vsync` in `libtouchpadphysics-linux`) and run a fallback tick pacer passing `target_present_ns = now_ns + refresh_period_ns` when VBlanks are suppressed so fallback ticks stay on the VBlank timeline.

### Cross-FSM arbitration, tap, and Wayland ordering
* **Ordered batch barriers:** Adjacent `POINTER_MOTION`, `SCROLL` (merging phases with `ENDED` dominant), same-finger `SWIPE_UPDATE`, and same-finger `PINCH_UPDATE` coalesce; `BUTTON`, `SCROLL_STOP`, `*_BEGIN`, and `*_END` never coalesce and preserve exact temporal order.
* **Strict lifecycle pairing:** Every button press has a matching release; `SWIPE` and `PINCH` are mutually exclusive and always emit balanced `BEGIN`/`END` pairs; `SCROLL_STOP` carries only axes that actually scrolled and always follows any final `SCROLL` delta in the same batch.
* **Push-button flush ordering:** `tpp_push_button()` cancels `ARMED` multi-finger drag and active/held pinch before flushing unfed contacts (`allow_tap = false`), then hands off `BTN_LEFT` through `tap_click.c` without duplicate presses or `PINCH_BEGIN+END` flickers.
* **Tap safety and DWT precedence:** Enabling `tap_to_click` while contacts are down holds `TPP_TAP_DEAD` until full lift; late `PALM_LOCKED` cancels anchored taps and active tap-drags; physical switch presses clear active DWT; tap recognition filters `ACTIVE | TWO_FINGER_LOCKED_OUT` while button areas accept all non-`PALM_LOCKED` contacts.
* **Model-level momentum launch gating:** Disabling momentum or holding `MOMENTUM_BRAKE` prevents launch inside `physics_model.c` without emitting phantom launch+cancel pairs.

### Async telemetry and hardware-assist concurrency
* **Ingress sanitization:** `tpp_push_contact_telemetry()` masks flags against `TPP_CONTACT_TELEMETRY_FLAGS_MASK` (ignoring `HAS_SIZE`), strips non-finite metrics, and skips async palm rejection past `4.0 mm` travel on non-tap contacts.
* **Worker quiescence and generation guard:** Blocking `hidraw` I/O runs unlocked on snapshotted values and commits only when `state == PIXART_STATE_RUNNING && session_gen == gen`. `px->mu` and `sinks->mu` never nest; `in_flight` stays `true` until after unlocked sink push and single `eventfd` signal so `tpp_assist_pause()` guarantees full quiescence.
* **Canonical `notify_fd` protocol:** `tpp_assist_poll()` is the sole disarmer of `notify_fd`; partial drains in `poll`, `drain_logs`, and `drain_raw_frames` each re-signal only if unread items remain. Entering error backoff unconditionally signals `notify_fd` even when logging is `OFF`, and `pause`/`resume`/`reset` preserve unread logs and raw frames.
* **Shared `hidraw` serialization:** Non-blocking `flock(LOCK_EX | LOCK_NB)` protects stateful PixArt `NCS` register latches (zero worker retries so `pause`/`destroy` never stall; `60 ms` max on attach/resume; `100 ms` max in `tpp-pixart-hires`); `HIDIOC*FEATURE` verifies full byte counts; frame plausibility measures high-cell ratio against full-pad cell count.

### ABI, safety, and audit guarantees
* **Atomic validation and `out == NULL` parity:** Validators reject invalid inputs before mutating state; `out == NULL` executes the identical state path; evolving structs (`tpp_params_t`, `tpp_assist_options_t`, `tpp_assist_probe_result_t`) enforce explicit `size_t` guards.
* **Fail-safe reset:** `tpp_engine_reset()` emits cleanup events and resets `physics_flags` to `TPP_PHYSICS_FLAG_NONE` while preserving `tpp_params_t`, unread logs, log filter, and assist latency estimates.
* **Automated zero-syscall and export audit:** [check_zero_syscalls.py](../tests/check_zero_syscalls.py) verifies `libtouchpadphysics.so` against an exact 21-symbol `nm -D -u` allowlist (C11 allocators, `libm`, ELF glue) and enforces the `tpp_` prefix on all exported dynamic symbols. [check_symbol_prefix.py](../tests/check_symbol_prefix.py) enforces `tpp_linux_` on `libtouchpadphysics-linux.so` and `tpp_trace_` on `libtouchpadphysics-trace.so`.

---

## 7. Origin and empirical basis

The core model originated in `touchpad-quest` (part of [linuxtouchpad.org](https://linuxtouchpad.org)), a clean-room black-box study of an Apple Silicon MacBook trackpad (zero proprietary source code or binaries inspected), and was extended with three Linux hardware studies on a Framework 13 (`PIXA3854` `141.2 Hz` I2C touchpad, `59.94 Hz` `eDP-1` display):

* **Clean-room macOS pointer and scroll parity (52 sessions):** `3.30 pt` RMSE and `+0.12%` / `+0.17%` aggregate scale across 441 single-finger strokes; `0.9991x` active scroll, `0.9941x` momentum coast, and `0.9959x` combined scroll distance (`4.00%` RMSE across 30 two-finger sessions); `1.0000x` momentum launch invariance across synthetic `40` to `240 Hz` sensors and `< 0.28%` distance drift across `60` to `240 Hz` and VRR displays.
* **Live `cosmic-comp` KMS verification (`WL_POINTER_AXIS_SOURCE_FINGER`):** `92.9%` (`394/424`) single-event delivery per `16.7 ms` VSync frame (`0` bursts, `0` discrete wheel events), `293` simultaneous 2D panning frames with sub-pixel reversals down to `0.098 px`, and `1:1` scroll parity across Firefox, Zed, and WezTerm (see [rationale.md](rationale.md#finding-c-live-cosmic-comp-kms-verification-of-wl_pointer_axis_source_finger)).
* **Framework 13 `PIXA3854` capacitive palm replay (3 everyday work sessions):** `7/7` (`100%`) accidental palm/thumb-heel typing clicks caught, `8/8` (`100%`) firmware palms caught, `0/24` (`0%`) intentional tap false positives, and `0/139` (`0%`) single-finger pointer false positives (see [docs/hardware/pixart-pixa3854.md](hardware/pixart-pixa3854.md)).
* **`PIXA3854` `96 cpi` high-friction scroll replay (`firmware_deadband_mm = 0.40 mm`, `tau_s = 0.035 s`):** Frozen frames dropped from `5.8%` to `0.6%` (`free_scroll_2f`), `4.9%` to `0.0%` (`scroll_slow_2f`), and `3.7%` to `0.6%` (`scroll_med_2f`); velocity CV dropped across all continuous strokes with `0` backward recoil events on stops or reversals (see [rationale.md](rationale.md#7-why-add-lag-compensated-smoothing-for-stick-slip-scroll-friction)).

---

## 8. Known tradeoffs and boundaries

* **Wayland `momentum_phase` protocol gap (Firefox APZ and GTK 4).** Because `wl_pointer` has no `momentum_phase` yet, compositors follow mid-glide stops (`TOUCH_CAUGHT`, `CANCELLED`) and active-lift `NATURAL` stops with a cancelled `zwp_pointer_gesture_hold_v1`, while natural momentum-decay stops (`NATURAL` immediately following `momentum_phase == TPP_PHASE_ENDED` in the same batch) emit `wl_pointer::axis_stop` alone (see [compositor-integration.md](compositor-integration.md#4-wayland-scrolling-axis_stop-and-gestures)). Two tradeoffs remain until Wayland adopts explicit momentum phases: clients listening to 2-finger hold gestures observe synthetic cancelled holds on mid-glide or active-lift stops, and OS momentum hitting a document edge still looks to Firefox and GTK 4 like active fingers pulling elastic overscroll. `tpp_event_scroll_t` exposes separate `scroll_phase` and `momentum_phase` fields so compositors can drop the workaround once Wayland adds native support.
* **WebKitGTK and GTK 3 client-side scaling and kinetic scrolling.** WebKit2GTK 4.x applies a hardcoded `4x` speed multiplier on `WL_POINTER_AXIS_SOURCE_FINGER`, and WebKit2GTK 4.x, WebKitGTK 6.0, and plain GTK 3 launch client-side kinetic flings on `axis_stop` while ignoring `zwp_pointer_gesture_hold_v1`. Rather than adding per-app hacks to the core or compositor, [app-recommendations.md](app-recommendations.md) documents Chromium/Electron and Firefox settings and [contrib/gtk-scroll-shim/](../contrib/gtk-scroll-shim/README.md) provides an opt-in MIT `LD_PRELOAD` shim.
* **Deferred single-tap latency when `tap_drag` is enabled.** To avoid premature `BTN_LEFT(Pressed)` holds on the first tap lift (which trigger spurious titlebar drags and break double/triple-tap separation), single taps wait `tap_drag_timeout_s` (`0.180 s`) whenever `tap_drag == true`, matching `libinput`. Setting `tap_drag = false` or `tap_drag_timeout_s = 0.0` emits single taps on lift (bounded only by the optional hardware-assist verify window).
* **Multi-monitor mixed refresh rates.** When the pointer crosses between displays with different refresh rates (such as `60 Hz` and `144 Hz` / VRR), the compositor ticks `tpp_tick_vsync()` from the output holding the pointer. Continuous-time resampling and sub-stepped RK2 integration keep scroll distance within `0.28%` across mid-session rate changes.
* **Touchpads without contact-size telemetry.** Core runs cleanly with `flags == 0` (using edge zones, span guards, and velocity rules), uses native kernel `ABS_MT_TOUCH_MAJOR`/`MINOR`/`ORIENTATION` automatically when available, and supports optional capacitive assist via `libtouchpadphysics-hardware`.
