# Engineering practices and design patterns

This document records the engineering principles, recurring patterns, and concrete lessons established while building and refining `libtouchpadphysics`. It is written for newcomers and future contributors so new modules, public APIs, and compositor integrations keep the same structural clarity and safety guarantees. For the library architecture, C11 API summary, and Wayland compositor integration guide, see [foundation.md](foundation.md).

---

## 1. Functional core, imperative shell

Keep the C11 library (`libtouchpadphysics.so`) strictly deterministic and zero-syscall, linking only `libm`. All OS interaction (`ioctl`, `evdev` reads, `libseat`/`logind`, `calloop`, DRM VBlank scheduling, Wayland dispatch) stays in thin outer shells such as [touchpadphysics-evdev-linux.h](../include/touchpadphysics-evdev-linux.h) and compositor backends.

Concrete rules:

- **Enforce zero syscalls automatically.** [check_zero_syscalls.py](../tests/check_zero_syscalls.py) verifies `nm -D -u` against an explicit allowlist of C11 allocator and `libm` symbols and checks that all exported dynamic symbols begin with `tpp_`.
- **Pass clocks explicitly and keep clock domains pure.** Never call `clock_gettime()` inside the core. Require `t_ns` only on functions that measure or integrate elapsed time (`tpp_push_contacts`, `tpp_push_button`, `tpp_tick_vsync`, `tpp_notify_typing_activity`, `tpp_tap_click_step_button`), and omit `t_ns` on instantaneous transitions (`tpp_set_modifiers`, `tpp_notify_focus_changed`, `tpp_engine_set_config`, `tpp_engine_reset`).
- **Enforce `CLOCK_MONOTONIC` on open and resume, and avoid raw `MSC_TIMESTAMP`.** Do not expose speculative dual timestamps or feed raw Linux `EV_MSC`/`MSC_TIMESTAMP` (whose 16-bit HID scan time wraps every `6.5536 s` and omits non-touch reports) into `hw_t_ns`. Pass kernel `CLOCK_MONOTONIC` `frame.ev_time_ns` for both `t_ns` and `hw_t_ns` so queued `SYN_REPORT`s keep distinct arrival times, and fail attach or resume if `EVIOCSCLOCKID(CLOCK_MONOTONIC)` fails.
- **Split OS `ioctl()` shells from pure parsers using raw kernel data.** In [touchpadphysics-evdev-linux.h](../include/touchpadphysics-evdev-linux.h), `tpp_evdev_linux_probe_t` holds only raw kernel bitmasks and `struct input_absinfo` (no redundant `has_*` booleans that can drift out of sync), letting `tpp_evdev_caps_from_fd()` exit early on non-touchpads while `tpp_evdev_caps_from_linux_probe()` is unit-tested under ASan+UBSan with zero fds.
- **Follow `gather -> override -> construct -> register` for hardware quirks and assists.** Do not duplicate `libinput` quirks or `60-evdev.hwdb` inside `libtouchpadphysics`. Let the shell gather raw kernel capabilities (`tpp_evdev_caps_from_fd`), apply higher-authority overrides (such as `libinput_device_get_size()` and `tpp_assist_firmware_deadband_mm()` from an early hardware assist probe), pass one resolved `tpp_device_info_t` into both `EvdevDecoder` and `Engine`, and register event-loop sources only after construction succeeds so early failures never leak sources.
- **Isolate optional hardware assists in `hardware/` behind public headers only.** Keep vendor `hidraw` I/O, `pthread` workers, and `eventfd` wakeups in `libtouchpadphysics-hardware` (`hardware/drivers/<vendor>/`), never inside `libtouchpadphysics.so`. Code under `hardware/` may include only `include/touchpadphysics.h` and `hardware/include/*.h` (never `src/*_internal.h`), and each vendor driver must separate pure packet framing and read planning (`gather -> plan -> execute`, as in `pixart_protocol.c`) from its thin OS shell (`pixart_hidraw_linux.c`).

---

## 2. Make state machines and invalid states explicit

Bugs repeatedly came from implicit state encoded across multiple booleans, raw integer literals, or silent fallbacks that left cursors pointing at stale data.

- **Name every state enum and lock FFI discriminants.** Replace raw numeric states (`1..5`) with `tpp_contact_state_t` in C and `#[repr(u32)] ContactState` / `#[repr(u32)] Phase` in Rust tied directly to the `sys::TPP_*` constants. Keep unreachable `*_NONE` sentinels out of public enums whose values only appear in `count`-bounded arrays (`tpp_event_type_t`, `tpp_telemetry_reason_t`), starting valid values at `1` so zeroed memory remains invalid while C `switch` statements and Rust `match` arms stay exhaustive.
- **Collapse interacting booleans and sibling FSMs into one explicit state enum.** Replace combinations of flags with tagged enums (and C11 anonymous unions for phase-specific payloads) so invalid states are unrepresentable:
  - [evdev_decoder.c](../src/evdev_decoder.c): `tpp_slot_phase_t` (`INACTIVE`, `NEW`, `HOVERING`, `TOUCHING`) replaces three interacting slot booleans.
  - [physics_model.c](../src/physics_model.c): `tpp_scroll_state_t` (10 states + `active`/`pinch`/`momentum` union) makes concurrent active scroll, active pinch, and momentum unrepresentable while keeping `cancel_memory` outside the union. `tpp_multifinger_drag_fsm_t` (7 states + phase-specific union, including `LOCKED_OUT`) blocks re-arming during active scroll or pinch, 4-finger swipe lifts, or physical clicks.
  - [tap_click.c](../src/tap_click.c): `tpp_tap_state_t` (including `TPP_TAP_VERIFY_WAIT` and `TPP_TAP_MULTIFINGER_DRAG`) keeps one button arbiter over `TPP_BTN_LEFT` with zero mirror booleans across modules, alongside an explicit 6-state `tpp_middle_emu_state_t`.
  - [engine.c](../src/engine.c): a 2-bit `open_scroll_axes` bitmask replaces separate active/X/Y booleans, and `tpp_active_gesture_kind_t` (`NONE`, `SWIPE`, `PINCH`) makes simultaneous Wayland swipe and pinch gestures unrepresentable.
- **Represent out-of-range cursors explicitly.** Ignoring an out-of-range `ABS_MT_SLOT` left `cur_slot` pointing at the previous valid slot, so events for an untracked slot overwrote a live finger. Routing all slot selection through `select_slot()` (which sets `cur_slot = -1` when out of range) and all slot writes through `current_slot()` (which returns `NULL` when out of range) makes corruption impossible.
- **Use exhaustive `switch` statements without `default:`.** Under `-Wall -Wextra -Werror`, omitting `default:` on state and enum switches across `engine.c`, `evdev_decoder.c`, `physics_model.c`, and `tap_click.c` forces the compiler to flag every call site whenever a new enum variant is added.
- **Never use `0` as an uninitialized timestamp sentinel.** Track an explicit `bool has_fed_hw` (as in [resampler.c](../src/resampler.c)) instead of assuming `last_fed_hw_ns == 0` means "uninitialized", so frames at `t == 0` are not dropped. Similarly, preserve same-timestamp topology transitions (`is_topology_change && cur->hw_t_ns == last_fed_hw_ns`) while keeping steady `alpha == 1.0` deduplication, and return early on output-buffer saturation (`n_out >= max_out`) *before* advancing `fed_seq` or `last_fed_hw_ns`.
- **Keep unreachable internal states out of public enums.** `physics_model.c` uses a 6-state `tpp_model_phase_t` (`NONE`, `MAY_BEGIN`, `BEGAN`, `CHANGED`, `ENDED`, `CANCELLED`) internally, while `TPP_EVENT_SCROLL` can only ever emit 4 states (`NONE`, `BEGAN`, `CHANGED`, `ENDED`). Keeping `tpp_model_phase_t` internal and mapping explicitly at the `engine.c` boundary spares every C and Rust caller from writing dead `switch`/`match` arms.

---

## 3. Prefer ordered event batches over flat output structs

A single flat output struct combining pointer deltas, scroll deltas, scroll-stop flags, button actions, and gesture phases (`tpp_actions_t`) caused four recurring defects:

1. Callers had to know undocumented intra-tick dispatch ordering (emit final scroll delta before `axis_stop`, emit final swipe delta before `swipe_end`).
2. Multiple transitions in one VSync tick overwrote earlier phases or dropped second button transitions.
3. Special-case workarounds leaked into the core (`TPP_BTN_TAP` and `pending_double_tap` in `tap_click.c`, adding a full VSync frame of delay on double-tap).
4. Compositors had to maintain shadow state (such as `gesture_active`) to avoid emitting unpaired Wayland end events.

Using a stack-allocated, fixed-capacity ordered `tpp_event_batch_t` holding tagged-union `tpp_event_t` entries fixes all four by construction:

- **Emit events in exact temporal order.** Deltas always precede `SCROLL_STOP` or `GESTURE_SWIPE_END`; single taps are `[BUTTON(true), BUTTON(false)]`; a non-left physical click during a pending tap flushes `[LEFT(true), LEFT(false)]` ahead of the physical button press in one batch.
- **Coalesce only continuous motion tails.** Consecutive `POINTER_MOTION`, `SCROLL`, same-finger `GESTURE_SWIPE_UPDATE`, and same-finger `GESTURE_PINCH_UPDATE` (summing `dx_mm`, `dy_mm`, and `rotation_deg`, and replacing cumulative `scale`) events coalesce into the tail entry when no state boundary sits between them, preserving single-event-per-VSync delivery (`1ev`). On an active-to-momentum handoff in the same tick, update the tail `TPP_EVENT_SCROLL`'s `scroll_phase` to `TPP_PHASE_ENDED` so phase metadata stays accurate without splitting into two scroll events.
- **Emit cleanup events on config change and reset.** Passing an optional `tpp_event_batch_t *out` to `tpp_engine_set_config()` and `tpp_engine_reset()` lets disabling momentum, tap-and-drag, or pinch, recovering from `SYN_DROPPED`, or unplugging a touchpad emit matching `BUTTON(false)`, `SCROLL_STOP(CANCELLED)`, and `GESTURE_SWIPE_END` / `GESTURE_PINCH_END(cancelled = true)` events so clients are never stranded.

---

## 4. Single source of truth and compile-time isolation

Whenever two structs hold the same fact, callers eventually update one and forget the other.

- **One owner per category of data:**
  - `tpp_device_info_t` owns touchpad geometry and hardware characteristics (`width_mm`, `height_mm`, `x_counts`, `y_counts`, `firmware_deadband_mm`) for both `EvdevDecoder` and `Engine`. Keeping logical counts separate from physical dimensions means overriding `width_mm` and `height_mm` from `libinput_device_get_size()` leaves `x_counts` and `y_counts` exact without rescaling.
  - `tpp_config_t` owns runtime user settings (`natural_scroll`, scales, timeouts, portable deadband targets `pointer_touchdown_mm` / `scroll_touchdown_mm` / `reversal_cushion_mm`, and feature toggles).
  - `tpp_params_t` in [touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h) owns only hardware-independent low-level physics curves and internal FSM constants. Keeping `pad_width_mm`, `pad_height_mm`, `scroll_natural_sign`, and portable deadband targets out of `tpp_params_t` prevents `tpp_params_default()` + `tpp_engine_set_params()` from silently overwriting device geometry or user settings.
- **Narrow FSM parameter arguments and decouple sibling FSMs.**
  - In [physics_model.c](../src/physics_model.c), grouping `tpp_params_t` into eight sub-structs (`palm`, `smooth`, `ptr`, `scroll`, `friction`, `momentum`, `pinch`, and `telemetry`) lets each FSM accept only the sub-structs it reads, turning unintended cross-FSM coupling into a compile error.
  - [engine.c](../src/engine.c) reads model state only through narrow predicates (`tpp_model_scroll_active()`, `tpp_model_pinch_active()`, `tpp_model_in_momentum()`, `tpp_model_multifinger_drag_needs_tick()`, `tpp_model_pointer_tracking()`, contact role queries), forwards `tpp_model_output_t.multifinger_drag_event` transitions to [tap_click.c](../src/tap_click.c), and syncs `tpp_tap_click_has_held_physical_button()` back via `tpp_model_set_phys_button_held()`.
  - [tap_click.c](../src/tap_click.c) takes filtered contacts, `tpp_tap_frame_ctx_t`, and `tpp_tap_button_ctx_t` instead of `tpp_model_t *`, and returns `tpp_click_notify_t` for `engine.c` to forward, so `tap_click.c` compiles and tests standalone.
- **Separate edge-triggered events from level-triggered state.** Mixing non-modifier keypresses (DWT timer) and held modifiers (momentum cancel) into one double-boolean `tpp_notify_keyboard()` forced callers to invert booleans on key release (`is_modifier = !is_press || bare_modifier`). Splitting into `tpp_notify_typing_activity(eng, t_ns)` and `tpp_set_modifiers(eng, modifiers, out)` with a `tpp_modifier_t` bitmask removes the ambiguity and keeps the `CTRL | ALT | SUPER` (excluding `SHIFT`) policy in one place.
- **Share boundary predicates and use self-evident internal names.** Put shared boundary checks in one helper (`tap_tapped_expired()`, `tap_drag_wait_expired()`, and `tap_exceeded_duration()` in [tap_click.c](../src/tap_click.c), `can_interpolate_pair()` in [resampler.c](../src/resampler.c)) so two branches never disagree (`>` vs. `>=`). Replace cryptic 1 to 3 letter internal names (`tr`, `sc_p`, `yo_pair`, `rem_dt`, `el`, `h`) with domain-clear names (`tracker`, `scroll_params`, `projected_origin_y_mm`, `remaining_dt_s`, `elapsed_s`, `substep_s`), keeping standard loop/coordinate names (`i`, `j`, `x`, `y`, `dx`, `dy`, `dt_s`, `tau_s`).
- **Use one vocabulary across sibling headers.** Use `pressed` consistently across `tpp_event_button_t`, `tpp_evdev_button_t`, and `tpp_push_button()` instead of mixing `pressed`, `down`, and `is_down`.

---

## 5. Never diverge on `out == NULL`

Every function that mutates state and writes to an optional output pointer (`tpp_event_batch_t *out` or `tpp_evdev_frame_t *frame_out`) must execute one unified state-transition path whether `out` is `NULL` or non-`NULL`, guarding only the output writes.

Concrete examples:

- In [engine.c](../src/engine.c), `batch_init()`, `batch_push()`, and `batch_finish()` accept `out == NULL` safely, so every mutating function runs identical state transitions and populates `out->need_vsync_tick` when `out != NULL` (with `tpp_engine_reset()` returning `void`, `tpp_engine_set_config()` returning `bool applied` so invalid configs are never silently ignored, and all other batch functions returning `bool need_vsync_tick`).
- In [evdev_decoder.c](../src/evdev_decoder.c), `commit_syn_report()` loops over all `0..num_slots - 1` unconditionally so every active slot advances through `step_slot_phase()` regardless of `out == NULL` or `TPP_MAX_CONTACTS`, guarding only the projection into `out->contacts`.

---

## 6. Validate at the boundary, keep the hot path clean

- **Validate atomically in core; clamp user inputs in compositor shells.** Pure predicates (`tpp_device_info_validate()`, `tpp_config_validate()`, `tpp_params_validate()`, `tpp_evdev_caps_from_linux_probe()`) check finiteness (`isfinite()`), explicit domain bounds (such as `[0, TPP_MAX_LOOKBACK_NS]`, `[0.0, TPP_MAX_TOUCHDOWN_MM]`, `[0.0, TPP_MAX_REVERSAL_CUSHION_MM]`, `[0.0, TPP_MAX_FRICTION_SMOOTH_TAU_S]`, and `[0.0, TPP_MAX_FIRMWARE_DEADBAND_MM]`), and degenerate axis ranges (`max <= min`) before mutating engine state or writing output structs. Compositor shells parsing env vars or UI sliders clamp user inputs into those bounds before calling `tpp_engine_set_config()`. `tpp_push_contact_telemetry()` masks incoming flags against `TPP_CONTACT_TELEMETRY_FLAGS_MASK` and strips metric flags whose payloads are non-finite or out of range so malformed telemetry cannot poison the cache. Multi-`ioctl` helpers like `tpp_evdev_sync_from_fd()` check every `ioctl()` return before mutating decoder state. Compute axis and slot spans in `int64_t` (`(int64_t)max - (int64_t)min`) to avoid signed 32-bit overflow UB under malformed driver inputs.
- **Respect `0.0 = disabled` sentinels consistently.** Where `0.0` disables a feature or wait timeout (`dwt_timeout_s`, `tap_drag_timeout_s`, `tap_drag_lock_timeout_s`, `multifinger_drag_timeout_s`, `scroll_friction_smooth_tau_s`, `momentum.tau_tail_s`, `momentum.decel_max_pt_s2`), check one shared predicate everywhere (such as `tap_drag_enabled()` in [tap_click.c](../src/tap_click.c)) instead of substituting fallback defaults in some branches and treating `0.0` as disabled in others.
- **Drop hot-path defensive checks and precompute constants.** Once inputs are validated at creation or update, remove redundant per-frame `isfinite()` checks in `engine.c` and precompute immutable scale factors (`x_scale`, `y_scale` in `evdev_decoder.c`) once at creation time.
- **Guard evolving C structs with explicit `size_t` parameters.** In [touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h) and [touchpadphysics-assist.h](../hardware/include/touchpadphysics-assist.h), `tpp_params_default()`, `tpp_params_validate()`, `tpp_engine_get_params()`, `tpp_engine_set_params()`, `tpp_assist_options_default()`, `tpp_assist_options_validate()`, and `tpp_assist_probe_evdev()` all take an explicit `size_t` guard and reject mismatches before touching caller memory, preventing stack buffer overflows across header/library version mismatches.
- **Avoid fake metric sentinels and keep one threshold per physical quantity.** Represent firmware palm classification with `TPP_CONTACT_FW_PALM` instead of overwriting `size` with a magic number (`10.0`). When `TPP_CONTACT_HAS_ELLIPSE` provides physical `major_mm`, evaluate `palm.max_major_mm` without letting the dimensionless `palm.max_size` fallback override it, and pass `(observed_tail_ns, margin_ns)` into `tpp_engine_set_telemetry_latency()` so the engine computes its verify window directly against `tap_verify_ceiling_s` (returning `0` whenever `observed_tail_ns > ceiling_ns`).

---

## 7. ABI hygiene, FFI discipline, and native C11 testing

- **Make ABI layouts explicit and checked directly across C and Rust.** Use fixed-width integer fields (`int32_t`, `uint32_t`, `uint64_t`) and explicit `reserved` padding fields (`tpp_event_t.reserved`, `tpp_event_batch_t.reserved`, `tpp_event_gesture_swipe_update_t.reserved`, `tpp_event_gesture_pinch_update_t.reserved`, `tpp_evdev_button_t.reserved`) so sizes match on both 32-bit and 64-bit targets. Keep each public header's C11 `_Static_assert` layout suite in the header itself ([touchpadphysics.h](../include/touchpadphysics.h), [touchpadphysics-evdev.h](../include/touchpadphysics-evdev.h), [touchpadphysics-heatmap.h](../hardware/include/touchpadphysics-heatmap.h), and [touchpadphysics-assist.h](../hardware/include/touchpadphysics-assist.h)). In `touchpadphysics-sys` and `touchpadphysics-hardware`, verify Rust struct sizes, alignments, field offsets, field sizes, and `TPP_*` constants directly against the compiled C11 headers via `abi_check.c` and [abi_check_common.h](../bindings/rust/abi_check_common.h) / [abi_check_common.rs](../bindings/rust/abi_check_common.rs) rather than duplicating hardcoded numbers in Rust.
- **Do not mirror unused C APIs in FFI crates.** Mirroring `tpp_params_t` in `touchpadphysics-sys` with zero Rust callers created dead maintenance burden and drift risk; removing it eliminated the drift completely. Always register every included C header in `bindings/rust/touchpadphysics-sys/build.rs` and `bindings/rust/touchpadphysics-hardware/build.rs` via `cargo:rerun-if-changed`.
- **Isolate Rust `unsafe` and avoid hot-path allocations.** In `bindings/rust/touchpadphysics`, back `EventBatch` and `EvdevFrame` with one private, unit-tested `InlineBuf<T, N>` so `SYN_REPORT` (`141 Hz`) and VSync ticks (`60` to `240 Hz`) do zero heap allocations, both types are `Copy`, and buffer `unsafe` lives in one small module. Never pass `-1` to `BorrowedFd::borrow_raw()` in tests (use a real non-evdev fd such as `/dev/null`).
- **Keep unit tests parsimonious, behavior-focused, and red-to-green.** Test physics and hardware invariants once in C11 ([test_evdev_decoder.c](../tests/test_evdev_decoder.c), [test_physics_model.c](../tests/test_physics_model.c), [test_resampler.c](../tests/test_resampler.c), [test_tap_click.c](../tests/test_tap_click.c), [test_engine.c](../tests/test_engine.c), [test_heatmap.c](../tests/test_heatmap.c), [test_assist_timing.c](../tests/test_assist_timing.c), and [test_pixart_protocol.c](../tests/test_pixart_protocol.c)), test FFI boundary contracts in Rust (`touchpadphysics-sys`, `touchpadphysics`, and `touchpadphysics-hardware`), and test pure Wayland translation and policy in `cosmic-comp`. Name tests by behavioral contract rather than review history, and confirm bug fixes fail before applying the fix.
- **Run C11 suites under ASan/UBSan and optional trace replay.** Run `-Db_sanitize=address,undefined` across all C11 test binaries (gating `zero_syscalls` on `b_sanitize == 'none'`) to catch out-of-bounds accesses, signed overflow, and memory leaks, and replay recorded macOS telemetry traces whenever physics math changes:

  ```bash
  meson setup build-san -Db_sanitize=address,undefined
  meson test -C build-san -v

  meson configure build -Dtrace_replay=true
  meson compile -C build
  python3 tools/replay_traces.py --lib build/libtpp_model_test.so --traces-dir ../touchpad-quest/data
  ```
- **Use a safe, dependency-free test header ([tpp_test.h](../tests/tpp_test.h)).** Bind macro arguments once into local `const` variables inside `do { ... } while (0)` to avoid double evaluation, provide fatal `TPP_REQUIRE` (returns early on `NULL` failures to avoid cascading crashes) alongside non-fatal `TPP_CHECK`, and never rely on `assert()` (which compiles out under `-DNDEBUG`).
- **Keep Python only for scripts that need it.** [check_zero_syscalls.py](../tests/check_zero_syscalls.py) parses `nm` output, and [replay_traces.py](../tools/replay_traces.py) parses macOS JSONL traces behind opt-in `-Dtrace_replay=true`, setting explicit `ctypes` `argtypes`/`restype`, using explicit checks instead of bare `assert`s (so verification holds under `python3 -O`), and verifying `ctypes.sizeof(ModelOutput) == lib.tpp_model_output_sizeof()` at startup so struct drift fails loudly.

---

## 8. Linux `evdev` and Wayland compositor integration specifics

- **Honor Linux Type B per-slot caching.** The kernel caches `ABS_MT_*` axis values (`POSITION_X`, `POSITION_Y`, `TOUCH_MAJOR`, `DISTANCE`, `TOOL_TYPE`) per slot across tracking IDs and omits unchanged events. On `TRACKING_ID` transitions, reset only slot phase (`INACTIVE`/`NEW`), and in `tpp_evdev_decoder_sync_slot()` copy synced kernel axes unconditionally even for inactive slots (`tracking_id < 0`) so `SYN_DROPPED` recovery stays aligned with `EVIOCGMTSLOTS`.
- **Never dispatch Wayland events synchronously from seat or keyboard hooks.** Mutate C engine state synchronously to cancel momentum, then defer Wayland emission through one shared idle helper (such as `run_touchpad_physics_deferred()` using `calloop::insert_idle` in `cosmic-comp`) so hooks like `SeatHandler::focus_changed` never re-lock non-reentrant compositor mutexes.
- **Mute before opening under `logind`, close via lexical RAII on fallback, and deduplicate VSync ticks by sequence.** Mute the `libinput` device (`SendEventsMode::DISABLED`) before opening the same devnode via `SessionFd::open_monotonic()` inside an inner scope so `EVIOCSCLOCKID(CLOCK_MONOTONIC)` is enforced and `LibSeatSession::close` always runs before re-enabling `libinput` on error. Deduplicate compositor frame notifications by sequence number when a backend emits multiple frame ticks per VBlank.
