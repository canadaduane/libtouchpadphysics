# libtouchpadphysics foundation

This document is the authoritative theory of `libtouchpadphysics`. It explains how the system fits together, why each architectural boundary sits where it does, what breaks if a boundary moves, and which invariants the codebase enforces.

Use the companion guides for task-specific details:

| If you want to... | Read |
| --- | --- |
| Wire `libtouchpadphysics` into a Wayland compositor (C11 or Rust) | [compositor-integration.md](compositor-integration.md) |
| Study the resampler, state machines, smoothing math, and tuning API | [physics-model.md](physics-model.md) |
| Understand why physics runs in the compositor instead of toolkits or `uinput` | [rationale.md](rationale.md) |
| Understand hardware assist internals or write a vendor driver | [hardware-assist.md](hardware-assist.md) |
| Set up Framework 13 / PixArt `PIXA3854` palm rejection and high-res tracking | [docs/hardware/pixart-pixa3854.md](hardware/pixart-pixa3854.md) |
| Read decision logs, diagnose false clicks, or record `.jsonl` traces | [logging-and-tracing.md](logging-and-tracing.md) |
| Follow C11/Rust coding patterns, ABI checks, and verification commands | [engineering-practices.md](engineering-practices.md) |
| Look up terms used across the project | [glossary.md](glossary.md) |

---

## 1. The five-layer Linux stack

Touchpad physics is continuous-time geometry and state arbitration. Real Linux touchpads also run into hardware, privilege, and licensing realities at three separate boundaries: below `evdev`, beside `evdev`, and above Wayland.

Pulling any of those realities into core `libtouchpadphysics.so` would break determinism, offline replay, compositor portability, or MIT licensing. Instead, five isolated layers each handle one OS, privilege, or toolkit constraint behind a narrow data contract:

![The five-layer Linux touchpad stack](images/five-layer-stack.svg)

| Layer | Owner and license | Responsibilities | Boundary contract |
| --- | --- | --- | --- |
| **1. Below `evdev`** (optional firmware unlock) | [contrib/hid-bpf/pixart-pixa3854-hires/](../contrib/hid-bpf/pixart-pixa3854-hires/README.md), `GPL-2.0`, root / `bpffs` | Unlocks native `96 steps/mm` (`10704 x 7016`) on PixArt `PIXA3854` through kernel HID-BPF `struct_ops` with zero extra I2C traffic. | Standard `evdev` axis spans (`x_steps`, `y_steps`). Core has no awareness of HID-BPF and bypasses coarse smoothing automatically once `step_mm <= 0.025 mm`. Coordinates shared `hidraw` access with hardware assist only via advisory `flock`. |
| **2. Core physics** (`libtouchpadphysics.so`) | `include/`, `src/`, `MIT`, `-lm` only, zero syscalls | VSync lookback resampling, 7-FSM pointer/scroll/pinch/drag/tap arbitration, pure `evdev` Type B decoding, and pull-based logging. | Plain C11 value types and explicit timestamps (`t_ns`, `hw_t_ns`, `target_present_ns`). Opens no files, spawns no threads, and never calls `clock_gettime()` or `stdio`. |
| **3. Beside `evdev`** (optional capacitive assist) | `hardware/`, `libtouchpadphysics-hardware`, `MIT`, `uaccess` + worker thread | Demand-driven capacitance heatmap reads over `hidraw`, 2D watershed and PCA segmentation, adaptive 20-sample p95 latency tracking, firmware deadband reporting, and opt-in raw heatmap capture. | Pull-driven telemetry contract (`tpp_telemetry_demand_t` -> `tpp_contact_telemetry_t`, observed p95 latency, `firmware_deadband_mm`, `eventfd`). Drivers report physical measurements, never vendor-local palm booleans. |
| **4. Runtime, compat, trace, and compositor** | `compat/`, `linux/`, `trace/`, `bindings/rust/`, Wayland compositor, `MIT` | `libtouchpadphysics-compat` is a zero-syscall (`-lm` only) client scroll rule table, soname classifier, and `wl_fixed_t`-safe scroll adapter. `libtouchpadphysics-linux` wraps `evdev`, `CLOCK_MONOTONIC`, `SYN_DROPPED`, optional assist, client scroll compatibility (with cached Wayland `/proc/<pid>/maps` probing), and the fallback tick pacer behind one `epoll` fd. `libtouchpadphysics-trace` owns the rolling trace ring and `schema_version: 1` `.jsonl` writer. The compositor owns seat fds (`logind`/`seatd`), `libinput` muting, DRM VBlank, pointer/keyboard focus, keyboard modifiers, and `WL_POINTER_AXIS_SOURCE_FINGER` delivery. | Ordered `tpp_event_batch_t` output, single-fd `epoll` dispatch, atomic `tpp_linux_device_notify_pointer_focus()`, semantic `tpp_physics_flags_t`, and zero-alloc `cc`-bundled Rust crates checked directly against C11 headers. |
| **5. Above Wayland** (toolkits) | Toolkits (GTK, Qt, Iced, Gecko, Blink, GPUI) | Content-aware rubber-banding, nested scroll chaining, and CSS `scroll-snap`. | Wayland `WL_POINTER_AXIS_SOURCE_FINGER`, per-axis `wl_pointer::axis_stop`, and `zwp_pointer_gesture_hold_v1` cancellation. |

Only the Wayland compositor sees raw `evdev` contacts, the DRM VBlank clock, active window focus, global keyboard state, and `WL_POINTER_AXIS_SOURCE_FINGER` at the same time. For the empirical `uinput` and `axis_source` proof, see [rationale.md](rationale.md).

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
    ascii_internal.h              # Header-only ASCII decimal, uint32, and bool slice parsers (shared with compat/)
    log_internal.h                # Header-only 64-slot ring buffer (shared with hardware/src/assist_internal.h)
    lazy_ring_internal.h          # Header-only lazy SPSC ring macro (shared with hardware/ and linux/)
    resampler.c / _internal.h     # VSync lookback resampler and idle-only VSync lead tracker
    physics_model.c / _internal.h # FSMs 1 to 5 + gesture FSM in pure physical kinematics (macOS scroll signs)
    tap_click.c / _internal.h     # Sole button arbiter: 10-state tap/drag/verify + 6-state middle-button emu
    engine.c                      # Wayland orchestrator: batch coalescing, DWT, telemetry cache, log ring
    evdev_decoder.c               # Pure 4-state Type B slot machine (no <sys/ioctl.h>)
    log.c                         # Static zero-syscall log name lookups
  compat/
    include/
      touchpadphysics-compat.h    # Zero-syscall client scroll compat table, soname scan, and adapter ABI
    src/
      compat_internal.h           # Internal rule, profile, and table structs
      compat_builtin.c            # Built-in profiles (flat, chromium-x11, webkit2gtk-4, webkitgtk-6, gtk3, x11-toolkit) and Steam X11 rules
      compat_parser.c             # Zero-syscall compat.conf INI parser (reuses src/ascii_internal.h)
      compat_table.c              # Tiered rule matcher, linear-time globbing, and soname classifier
      compat_adapter.c            # Continuous and wl_fixed_t-safe quantized scroll/stop batch adapter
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
      touchpadphysics-linux.h     # Per-device Linux single-fd epoll reactor, compat focus hook, fallback tick pacer, capture rings
    src/
      linux_logic.h/.c            # Pure zero-syscall option validation, fallback tick pacer FSM, evdev time math
      linux_compat_logic.h/.c     # Pure zero-syscall /proc/pid/stat parser, chunked maps scanner, 64-entry (pid, starttime) LRU cache
      linux_compat_probe.c        # Thin EINTR-safe /proc/<pid>/stat and /proc/<pid>/maps reader for Wayland PIDs
      capture_rings.h             # Opt-in lazy 32-slot evdev and applied-telemetry rings (via src/lazy_ring_internal.h)
      linux_device_internal.h     # Internal epoll reactor state
      linux_device.c              # Thin Linux epoll + evdev + timerfd + optional assist and compat shell
  trace/
    include/
      touchpadphysics-trace.h     # OS-independent rolling binary trace ring and schema_version 1 JSONL writer
    src/
      trace_recorder.c            # Linked-list ring with time/byte eviction, note sanitizer, JSONL serializer
  bindings/rust/
    abi_check_common.h/.rs        # Shared C-vs-Rust compiled header layout and constant verification
    touchpadphysics-sys/          # #![no_std] cc-bundled core C11 + Linux ioctl wrapper (MSRV 1.79)
    touchpadphysics/              # Safe, Smithay-free, zero-alloc InlineBuf Rust wrapper
    touchpadphysics-compat/       # Optional safe Rust wrapper for libtouchpadphysics-compat
    touchpadphysics-hardware/     # Optional safe Rust companion crate with lazy full-ring raw_scratch
    touchpadphysics-linux/        # Recommended Linux single-fd LinuxDevice<F> wrapper (re-exports core and compat types)
    touchpadphysics-trace/        # Optional OS-independent Rust TraceRecorder wrapper
  contrib/
    hid-bpf/pixart-pixa3854-hires/# Optional standalone GPL-2.0 Linux 6.12+ HID-BPF 96 steps/mm unlock + CLI
  tests/                          # Native C11 unit/FSM/ABI tests + check_zero_syscalls.py + check_symbol_prefix.py
  tools/                          # Optional macOS JSONL trace replay (-Dtrace_replay=true)
```

**Header-sharing boundary.** Companion libraries share only three header-only utilities from `src/`: [src/log_internal.h](../src/log_internal.h) (used by `hardware/src/assist_internal.h`), [src/lazy_ring_internal.h](../src/lazy_ring_internal.h) (used by `hardware/src/assist_raw_ring.h` and `linux/src/capture_rings.h`), and [src/ascii_internal.h](../src/ascii_internal.h) (used by `compat/src/compat_parser.c`). Companion code never includes core physics, resampler, or tap-click internals and links only public `TPP_API` exports.

---

## 3. Core runtime architecture: the seven-FSM sequential pipeline

The core library is not a parallel fan-out of independent gesture detectors. It is a strictly ordered sequential pipeline across seven coupled state machines: FSMs 1 through 5, the multi-finger swipe gesture FSM, the tap/drag arbiter, and the middle-button-emulation FSM.

![Core runtime seven-FSM sequential pipeline](images/seven-fsm-pipeline.svg)

### Why each module owns its boundary (and what breaks if it moves)

* **`resampler.c` owns the clock boundary.** Every VSync-driven timer (multi-finger drag, tap/verify/middle-emu, and momentum coast) steps on the resampler's `t_sample`, never on raw `now_ns` or `target_present_ns`. Stepping timers on `now_ns` breaks monotonic ordering with the resampled contact frame that launched momentum or lifted a tap, causing negative `dt`, skipped first momentum steps, or premature timer expiry.
* **`physics_model.c` owns pure physical kinematics in macOS scroll signs.** Keeping macOS signs inside `physics_model.c` and flipping scroll signs at `engine.c` lets offline macOS trace replay (`tools/replay_traces.py`) test `physics_model.c` directly without sign shims.
* **`tap_click.c` is the sole button arbiter.** Routing multi-finger drag `BTN_LEFT` presses and releases through `tap_click.c` keeps physical clickpad handoff atomic. Emitting `BTN_LEFT` directly from `physics_model.c` would risk duplicate presses or orphaned releases when a user clicks mid-drag.
* **Three stage-order dependencies cannot be rearranged safely:**
  * Running FSM 2 before FSM 5 lets the two-finger span guard collapse a `3 -> 2` finger drag frame into `POINTER` and drop the drag.
  * Running momentum touch-catch before FSM 2 lets a wide-span palm+finger touch cancel coasting momentum before the span guard rejects the palm.
  * Feeding stick-slip smoothed scroll positions into momentum launch adds filter lag and feedforward overshoot to flick speed. Active scroll uses the friction smoother while momentum launch reads raw instantaneous velocity (`inst_vel`).
* **Keyboard policy stays in the compositor shell.** Core accepts semantic `tpp_physics_flags_t` (`MOMENTUM_BRAKE`, `FINE_POINTER`, `FINE_SCROLL`) rather than key names like `Ctrl` or `Alt`, keeping keybinding policy out of the C ABI. `FINE_SCROLL` applies only to active scroll in `engine.c` so toggling a modifier mid-coast never causes a sudden velocity jump.

See [physics-model.md](physics-model.md) for the exact state machines, thresholds, and equations inside every stage.

---

## 4. Dual clocks, coordinates, and signal conditioning

### Two clock domains and physical units

| Clock domain | What uses it | Source and rule |
| --- | --- | --- |
| **Sensor clock (`hw_t_ns`)** | Contact smoother `dt`, entry velocity, touchdown holdoffs, instantaneous finger speed, speed EMAs, `80 ms` stationary-pause detection, and momentum launch velocity. | Shields flick speed from userspace read-loop jitter. macOS traces supply a dedicated sensor clock. Linux `evdev` callers pass kernel interrupt-time `CLOCK_MONOTONIC` (`frame.ev_time_ns`) for both `t_ns` and `hw_t_ns`, never raw 16-bit `EV_MSC`/`MSC_TIMESTAMP` (which wraps every `6.5536 s` and omits non-touch packets). |
| **Display and host monotonic clock (`t_ns`, `t_sample`, `target_present_ns`, `now_ns`)** | Resampler lookback, idle-only VSync lead tracking, DWT windows, click-down gain ramps, momentum integration and cancel memory, tap/drag/middle-emu timers, telemetry deadlines, and log timestamps. | Keeps all output pacing, timers, and timeouts locked to one host monotonic timeline. |

* **Coordinates:** Input contacts use physical millimeters with `(0, 0)` at the bottom-left corner (`+x` right, `+y` toward the keyboard; Linux `evdev` Y is inverted on decode). Output deltas use fractional `double` Wayland logical pixels (`pt` at 1x scale, `+x` right, `+y` down). Three- and four-finger swipes and two-finger pinch pan report `1:1` physical centroid motion in `mm` (`+x` right, `+y` down).
* **Rate independence:** Every threshold and filter uses physical units (`mm`, `s`, `pt`) with zero frame-rate constants, keeping pointer trajectories and scroll distances invariant across `40` to `240 Hz` sensors and `60` to `240 Hz` or VRR displays.

### One signal-conditioning mechanism per physical defect

Each real-world touchpad defect has one dedicated filter placed where it cannot distort adjacent stages:

| Physical defect | Owning layer and mechanism | Why it sits here |
| --- | --- | --- |
| **Coarse quantization stair-stepping** (`> 0.025 mm/step`, such as `12 steps/mm` I2C pads) | FSM 1 per-contact quantization-box constant-velocity observer (`smooth.*`) | Fixes slow-pointer gain pumping, scroll stepping, drag jitter, and swipe jitter at once while staying inside the `±0.5`-step rounding interval with zero stop rebound. Fine (`100 steps/mm`) and HID-BPF-unlocked (`96 steps/mm`) pads bypass it bit-for-bit. |
| **Sensor MCU spatial hysteresis** (such as `0.40 mm` on PixArt `PIXA3854`) | `tpp_device_info_t.firmware_deadband_mm` subtracted from `tpp_config_t` portable targets | Stops hardware and software deadbands from stacking. Non-zero touchdown targets clamp at a `min(0.05 mm, target_mm)` tap-safety floor so stationary taps still click. |
| **High-friction glass stick-slip chatter** (`5` to `15 Hz` catch-release during scroll) | FSM 4 velocity-feedforward 2-pole filter (`scroll_friction_smooth_tau_s = 0.035 s`) | Cancels steady-state low-pass lag while per-axis `bias_mm` clamping guarantees zero backward recoil on stops, even when `firmware_deadband_mm` drives effective `reversal_cushion_mm` to `0.0`. Momentum launch stays unfiltered. |
| **Fingertip landing flatten** (contact center shifts as skin compresses) | FSM 3 landing-bloom re-anchor (`bloom_rate > 4.5 /s` below `35 mm/s`) | Re-anchors `TOUCHDOWN_LOCKED` before cursor unlock without adding lag to intentional motion. |
| **Two-finger lift-off distortion** (staggered lift, rolling fingertip, bounce) | FSM 1 `TWO_FINGER_LOCKED_OUT`, FSM 4 peel-off velocity freeze (`min_size < 0.18`), `BREAK_TOUCH` final delta, and `50 ms` + `saw_full_lift` catch debounce | Stops `2 -> 1` pointer jumps, corrupted flick speeds, and accidental self-braking on lift-off. |
| **Clickpad mechanical switch wobble** | FSM 3 `CLICK_LOCKED` (`2.2 mm` breakout below `10 mm/s`) and click-down `0.24 s` smoothstep gain ramp | Keeps stationary clicks steady while easing into click-and-drag, without slowing fast moving drags or post-release pointer motion. |

---

## 5. Data ownership, async sensing, and state discipline

### Single owner per data category

| Struct | Size / header | Owns | Isolation rule |
| --- | --- | --- | --- |
| `tpp_device_info_t` | `48` B, [touchpadphysics.h](../include/touchpadphysics.h) | Physical pad geometry and hardware traits (`width_mm`, `height_mm`, `lookback_ns`, `is_clickpad`, `x_steps`, `y_steps`, `firmware_deadband_mm`). | Keeping discrete steps separate from millimeters lets `libinput_device_get_size()` overrides adjust size without rescaling steps. |
| `tpp_config_t` | `128` B, [touchpadphysics.h](../include/touchpadphysics.h) | User settings, fine precision scales, portable deadband targets, and `scroll_friction_smooth_tau_s`. | Updated safely at runtime via `tpp_engine_set_config()`. |
| `tpp_params_t` | `sizeof`-guarded, [touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h) | Hardware-independent curves and internal FSM constants. | Replacing `tpp_params_t` never overwrites device geometry or `tpp_config_t`. |

### Pull-based async sensing and diagnostics

Both hardware assist and diagnostic logging avoid blocking I/O and cross-thread callbacks by exchanging plain value types through ring buffers:

* **Demand-driven capacitive telemetry.** Core publishes unverified contact coordinates and a host monotonic deadline via `tpp_engine_telemetry_demand()`, prioritizing pending tap anchors (even after lift) ahead of resting live contacts. The assist worker runs row-capped SRAM reads only on demand, segments heatmaps with stack-allocated watershed and weighted PCA, and signals `notify_fd` (`eventfd`).
* **Bounded tap verification that fails open.** Core derives its tap-verify wait from the driver's outlier-resistant 20-sample p95 tail (`min(p95 + margin, 80 ms)`). Whenever latency exceeds `80 ms` or error backoff activates, core drops the wait to `0 ms` so taps never stall.
* **Stale-read travel guard.** Under bus load, a touchdown-triggered capacitance read can finish after a fast finger has moved away and sample empty glass. Core skips async palm rejection for non-tap contacts once travel from touchdown reaches `palm_verify_max_travel_mm` (`4.0 mm`), while still rejecting stationary palms and light grazes.
* **Pull-based diagnostic rings.** Both `tpp_engine_t` and `tpp_assist_t` write fixed `64`-byte `tpp_log_record_t` entries into inline `64`-entry rings (`TPP_LOG_OFF` by default, leaving FSM log pointers `NULL`). `tpp_assist_t` also provides an opt-in lazy `16`-slot raw heatmap ring (`4648` B per frame, zero memory allocated while off) for `.jsonl` trace recorders.

### Unrepresentable states and ABI discipline

* **Discriminated unions and explicit enums.** FSM 4 (`tpp_scroll_payload_t`) and FSM 5 store phase-specific fields inside tagged unions wiped atomically on transition. Every subsystem replaces interacting booleans with explicit enums, and public enums in `count`-bounded arrays start at `1` so zeroed memory is invalid.
* **Header-owned C11 ABI and Rust FFI verification.** Every public header owns its `_Static_assert` layout suite, and [touchpadphysics-evdev-linux.h](../include/touchpadphysics-evdev-linux.h) locks mirrored Linux UAPI constants at compile time. `bindings/rust/` bundles the C11 core via `cc` (`touchpadphysics-sys` is `#![no_std]`), uses zero-alloc stack `InlineBuf<T, N>` batches, marks raw C union decoders `unsafe`, and checks struct layouts, alignments, field offsets, enum sizes, and constants directly against the compiled C11 headers during `cargo test`.

---

## 6. System invariants

### Clock, resampling, and VSync pacing

* **Unified `t_sample` timeline.** `tpp_tick_vsync()` steps resampled frames, multi-finger drag timers, `tap_click` timers, and momentum on the same monotonic `t_sample`.
* **Mandatory monotonic `evdev` clock.** `EVIOCSCLOCKID(CLOCK_MONOTONIC)` must succeed; `EV_MSC`/`MSC_TIMESTAMP` is never used.
* **Transition and bijection preservation.** `tpp_resampler_sample()` returns early on `max_out` before advancing `fed_seq` or `last_fed_hw_ns`, preserves same-timestamp topology changes, and matches frame pairs by a 1-to-1 `(id, state)` bijection (`_Static_assert(TPP_MAX_CONTACTS <= 32)`).
* **Lookback vs. future keystroke guard.** DWT and `dt_since_key` comparisons require `t_ns >= last_key_ns` so keystrokes arriving during the `8.5 ms` lookback window do not trigger false zero-delta suppression or logs.
* **Damage-driven pacing.** Compositors wake outputs only on the `false -> true` edge of `tpp_need_vsync_tick()` (exposed as `res.wake_vsync` in `libtouchpadphysics-linux`). When VBlanks are suppressed, the fallback tick pacer passes `target_present_ns = now_ns + refresh_period_ns` so fallback ticks stay aligned with the VBlank timeline.

### Cross-FSM arbitration, tap, and Wayland ordering

* **Ordered batch barriers.** Adjacent `POINTER_MOTION`, `SCROLL` (merging phases with `ENDED` dominant), same-finger `SWIPE_UPDATE`, and same-finger `PINCH_UPDATE` coalesce. `BUTTON`, `SCROLL_STOP`, `*_BEGIN`, and `*_END` never coalesce and preserve exact temporal order.
* **Strict lifecycle pairing.** Every button press has a matching release. `SWIPE` and `PINCH` are mutually exclusive and always emit balanced `BEGIN`/`END` pairs. `SCROLL_STOP` carries only axes that actually scrolled and always follows any final `SCROLL` delta in the same batch.
* **Push-button flush ordering.** `tpp_push_button()` cancels `ARMED` multi-finger drag and active/held pinch before flushing unfed contacts (`allow_tap = false`), then hands off `BTN_LEFT` through `tap_click.c` without duplicate presses or `PINCH_BEGIN+END` flickers.
* **Tap safety and DWT precedence.** Enabling `tap_to_click` while contacts are down holds `TPP_TAP_DEAD` until full lift. Late `PALM_LOCKED` cancels anchored taps and active tap-drags. Physical switch presses clear active DWT. Tap recognition sees `ACTIVE | TWO_FINGER_LOCKED_OUT`, while button areas accept every non-`PALM_LOCKED` contact.
* **Model-level momentum launch gating.** Disabling momentum or holding `MOMENTUM_BRAKE` prevents launch inside `physics_model.c` without emitting phantom launch+cancel pairs.

### Async telemetry and hardware-assist concurrency

* **Ingress sanitization.** `tpp_push_contact_telemetry()` masks flags against `TPP_CONTACT_TELEMETRY_FLAGS_MASK` (ignoring `HAS_SIZE`), strips non-finite metrics, and skips async palm rejection past `4.0 mm` travel on non-tap contacts.
* **Worker quiescence and session generation guard.** Blocking `hidraw` I/O runs unlocked on snapshotted values and commits only when the worker is still `RUNNING` and its monotonic session generation counter (`session_gen`, bumped on every pause, resume, or reset) still matches. Driver mutexes and `sinks->mu` never nest, and `in_flight` stays `true` until after unlocked sink push and a single `eventfd` signal so `tpp_assist_pause()` guarantees full quiescence.
* **Canonical `notify_fd` protocol.** `tpp_assist_poll()` is the sole disarmer of `notify_fd`; partial drains in `poll`, `drain_logs`, and `drain_raw_frames` each re-signal only when unread items remain. Entering error backoff signals `notify_fd` even when logging is `OFF`, and `pause`/`resume`/`reset` preserve unread logs and raw frames.
* **Shared `hidraw` serialization.** Non-blocking `flock(LOCK_EX | LOCK_NB)` protects stateful PixArt `NCS` register latches (zero worker retries so `pause` and `destroy` never stall; `60 ms` max on attach/resume; `100 ms` max in `tpp-pixart-hires`). `HIDIOC*FEATURE` checks full byte counts, and frame plausibility measures high-cell ratio against full-pad cell count.

### ABI, safety, and audit guarantees

* **Atomic validation and `out == NULL` parity.** Validators reject invalid inputs before mutating state, and `out == NULL` runs the identical state path. Evolving structs (`tpp_params_t`, `tpp_assist_options_t`, `tpp_assist_probe_result_t`) enforce explicit `size_t` guards.
* **Fail-safe reset.** `tpp_engine_reset()` emits cleanup events and resets `physics_flags` to `TPP_PHYSICS_FLAG_NONE` while preserving `tpp_params_t`, unread logs, log filter, and assist latency estimates.
* **Automated zero-syscall and export audit.** [check_zero_syscalls.py](../tests/check_zero_syscalls.py) verifies both `libtouchpadphysics.so` and `libtouchpadphysics-compat.so` against an exact 21-symbol `nm -D -u` allowlist (C11 allocators, `libm`, ELF glue) and enforces the `tpp_` prefix on all exported symbols. [check_symbol_prefix.py](../tests/check_symbol_prefix.py) enforces `tpp_compat_` on `libtouchpadphysics-compat.so`, `tpp_linux_` on `libtouchpadphysics-linux.so`, and `tpp_trace_` on `libtouchpadphysics-trace.so`.

---

## 7. Origin and empirical basis

The core model originated in `touchpad-quest` (part of [linuxtouchpad.org](https://linuxtouchpad.org)), a clean-room black-box study of an Apple Silicon MacBook trackpad with zero proprietary source code or binaries inspected. Three Linux studies on a Framework 13 (`PIXA3854` `141.2 Hz` I2C touchpad, `59.94 Hz` `eDP-1` display) extended and verified the model on real Linux hardware:

| Study | Dataset and hardware | Key measurements | Details |
| --- | --- | --- | --- |
| **Clean-room macOS parity** | 52 recorded sessions (`441` pointer strokes, `30` two-finger scroll sessions) plus synthetic `40` to `240 Hz` sensors and `60` to `240 Hz` / VRR displays | `3.30 pt` RMSE (`+0.12%` / `+0.17%` scale) on pointer; `0.9991x` active, `0.9941x` coast, `0.9959x` combined scroll (`4.00%` RMSE); `1.0000x` launch invariance across sensor rates and `< 0.28%` drift across display rates. | [physics-model.md](physics-model.md) |
| **Live `cosmic-comp` KMS (`SOURCE_FINGER`)** | Framework 13 `PIXA3854` (`141.2 Hz`) on `59.94 Hz` `eDP-1` | `92.9%` (`394/424`) single-event delivery per `16.7 ms` VSync (`0` bursts, `0` discrete wheel events); `293` 2D panning frames down to `0.098 px`; `1:1` scroll parity across Firefox, Zed, and WezTerm. | [rationale.md](rationale.md#finding-c-live-cosmic-comp-kms-verification-of-wl_pointer_axis_source_finger) |
| **Capacitive palm replay** | 3 everyday work sessions on Framework 13 `PIXA3854` | `7/7` (`100%`) accidental palm/thumb-heel typing clicks caught; `8/8` (`100%`) firmware palms caught; `0/24` (`0%`) intentional tap false positives; `0/139` (`0%`) single-finger pointer false positives. | [docs/hardware/pixart-pixa3854.md](hardware/pixart-pixa3854.md) |
| **High-friction stick-slip scroll** | `PIXA3854` `96 steps/mm` (`firmware_deadband_mm = 0.40 mm`, `tau_s = 0.035 s`) | Frozen frames dropped from `5.8%` to `0.6%` (`free_scroll_2f`), `4.9%` to `0.0%` (`scroll_slow_2f`), and `3.7%` to `0.6%` (`scroll_med_2f`); velocity CV dropped across all continuous strokes with `0` backward recoil events. | [rationale.md](rationale.md#7-why-add-lag-compensated-smoothing-for-stick-slip-scroll-friction) |

---

## 8. Known tradeoffs and boundaries

* **Wayland `momentum_phase` protocol gap (Firefox APZ and GTK 4).** Because `wl_pointer` has no `momentum_phase` event yet, `TPP_EVENT_SCROLL_STOP` carries `suppress_client_fling` so compositors follow mid-glide and active-lift stops with a cancelled `zwp_pointer_gesture_hold_v1`, while natural decay stops emit `wl_pointer::axis_stop` alone (see [compositor-integration.md](compositor-integration.md#4-wayland-scrolling-axis_stop-and-gestures)).
  * Two limitations remain until Wayland adds native momentum phases: clients watching two-finger holds see synthetic cancelled holds on mid-glide stops, and OS momentum hitting a document edge looks like active fingers pulling elastic overscroll. `tpp_event_scroll_t` exposes `scroll_phase` and `momentum_phase` separately so compositors can drop the workaround once the protocol catches up.
* **Legacy XWayland and toolkit client scroll scaling (`libtouchpadphysics-compat`).** Legacy XWayland CEF apps such as Steam (`steamwebhelper`, `12x` integer-truncated wheel delta) and WebKitGTK 4.x (`4x` smooth scroll delta plus un-cancellable kinetic flings) cannot be normalized by core `1:1` Wayland delivery alone. Rather than adding client-specific branches to core physics or asking users to maintain per-app `LD_PRELOAD` overrides, `libtouchpadphysics-compat` provides a zero-syscall rule table, soname classifier, and `wl_fixed_t`-safe scroll adapter wired into `libtouchpadphysics-linux` by default (with user overrides in `~/.config/touchpadphysics/compat.conf`). See [app-recommendations.md](app-recommendations.md) and [rationale.md](rationale.md).
* **Deferred single-tap latency when `tap_drag` is enabled.** To avoid premature `BTN_LEFT(Pressed)` holds on the first tap lift (which trigger stray titlebar drags and break double/triple-tap separation), single taps wait `tap_drag_timeout_s` (`0.180 s`) whenever `tap_drag == true`, matching `libinput`. Setting `tap_drag = false` or `tap_drag_timeout_s = 0.0` emits single taps on lift, bounded only by the optional hardware-assist verify window.
* **Multi-monitor mixed refresh rates.** When the pointer crosses between displays with different refresh rates (such as `60 Hz` and `144 Hz` or VRR), the compositor ticks `tpp_tick_vsync()` from the output holding the pointer. Continuous-time resampling and sub-stepped RK2 integration keep scroll distance within `0.28%` across mid-session rate changes.
* **Touchpads without contact-size telemetry.** Core runs cleanly with `flags == 0` using edge zones, span guards, and velocity rules. It uses native kernel `ABS_MT_TOUCH_MAJOR`/`MINOR`/`ORIENTATION` automatically when present, and supports optional capacitive assist via `libtouchpadphysics-hardware`.
