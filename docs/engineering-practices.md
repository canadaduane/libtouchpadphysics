# Engineering practices and design patterns

This guide records the architectural boundaries, C11 and Rust FFI patterns, and verification rules used across `libtouchpadphysics`. Read the section matching the layer you are editing, or skim from top to bottom when onboarding. For the authoritative system theory and invariants, see [foundation.md](foundation.md). For the C11/Rust API and compositor integration guide, see [compositor-integration.md](compositor-integration.md). For design tradeoffs and empirical measurements, see [rationale.md](rationale.md).

## Layer map

| Layer | Location | Owns | Forbidden |
| --- | --- | --- | --- |
| **Core C11** | `include/touchpadphysics*.h`, `src/` | Deterministic physics, resampling, tap/click, evdev decoding | OS syscalls, I/O, threads, `clock_gettime()`, external libs beyond `libm` |
| **OS shells, runtime & trace** | `include/touchpadphysics-evdev-linux.h`, `hardware/`, `linux/`, `trace/`, `contrib/` | Linux `ioctl`/`epoll`/`timerfd`/`hidraw`/`bpffs` I/O, worker threads, vendor protocols, rolling trace serialization | Including core physics/FSM internals (companion libraries share only header-only `src/log_internal.h` and `src/lazy_ring_internal.h`) |
| **Rust FFI & compositors** | `bindings/rust/`, Wayland compositor backends | Safe Rust wrappers, ABI checks, session fd lifecycle, DRM VBlank, Wayland dispatch | Hardcoded C struct offsets, hot-path heap allocation, synchronous Wayland emission from seat hooks |
| **Build & tests** | `meson.build`, `Makefile`, `tests/`, `tools/` | Native C11 unit tests, ASan/UBSan, symbol audits, trace replay | Overriding caller build flags, bare `assert()` in tests or Python |

---

## 1. Architecture and data ownership

Keep `libtouchpadphysics.so` a pure functional core with zero OS syscalls, linking only `libm`. Push every syscall, device probe, timer, and display hook into thin imperative shells.

- **Enforce zero syscalls and symbol prefixes automatically.** [check_zero_syscalls.py](../tests/check_zero_syscalls.py) inspects `nm -D -u` on `libtouchpadphysics.so` against an explicit allowlist of C11 allocator and `libm` symbols and verifies that every exported dynamic symbol starts with `tpp_`. [check_symbol_prefix.py](../tests/check_symbol_prefix.py) enforces `tpp_linux_` on `libtouchpadphysics-linux.so` and `tpp_trace_` on `libtouchpadphysics-trace.so`.
- **Pass clocks explicitly and keep clock domains pure.** Never call `clock_gettime()` inside the core. Accept `t_ns` only on functions that measure or integrate elapsed time (`tpp_push_contacts`, `tpp_push_button`, `tpp_tick_vsync`, `tpp_notify_typing_activity`, `tpp_tap_click_step_button`), and omit `t_ns` on instantaneous transitions (`tpp_set_physics_flags`, `tpp_notify_focus_changed`, `tpp_engine_set_config`, `tpp_engine_reset`).
- **Enforce `CLOCK_MONOTONIC` and avoid raw `MSC_TIMESTAMP`.** Fail device attach or resume if `EVIOCSCLOCKID(CLOCK_MONOTONIC)` fails. Pass kernel `CLOCK_MONOTONIC` `frame.ev_time_ns` for both `t_ns` and `hw_t_ns` instead of raw `EV_MSC`/`MSC_TIMESTAMP`, whose 16-bit scan clock wraps every `6.5536 s` and omits non-touch reports.
- **Follow `gather -> override -> construct -> register`.** Do not duplicate `libinput` quirks or `60-evdev.hwdb` inside `libtouchpadphysics`. Gather raw kernel capabilities (`tpp_evdev_caps_from_fd`), apply higher-authority overrides (`libinput_device_get_size()` and `tpp_assist_firmware_deadband_mm()`), pass one resolved `tpp_device_info_t` into both `EvdevDecoder` and `Engine`, and register event-loop sources only after construction succeeds so early failures leak nothing.
- **Assign one owner per category of data.**
  - `tpp_device_info_t` owns touchpad geometry and hardware traits (`width_mm`, `height_mm`, `x_counts`, `y_counts`, `firmware_deadband_mm`). Keeping logical counts separate from physical size lets `libinput_device_get_size()` overrides update millimeters without rescaling counts.
  - `tpp_config_t` owns runtime user settings (`natural_scroll`, scales, timeouts, portable deadband targets, `scroll_friction_smooth_tau_s`, and feature toggles).
  - `tpp_params_t` in [touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h) owns hardware-independent physics curves and internal FSM constants. Keep geometry and user settings out of `tpp_params_t` so `tpp_params_default()` + `tpp_engine_set_params()` never overwrites device or user configuration.
- **Separate edge-triggered events from level-triggered state, and keep keyboard policy in the compositor shell.** Keep typing activity (`tpp_notify_typing_activity(eng, t_ns)`) separate from held semantic physics flags (`tpp_set_physics_flags(eng, flags, out)` with `tpp_physics_flags_t` bitmasks). Core implements only the semantic behaviors (`MOMENTUM_BRAKE`, `FINE_POINTER`, `FINE_SCROLL`), while each compositor maps its own keyboard modifiers (such as `Ctrl | Alt | Super -> MOMENTUM_BRAKE`, excluding `Shift`) and seat states onto those flags.
- **Emit ordered event batches instead of flat output structs.** Every mutating engine call writes tagged-union `tpp_event_t` entries into a fixed-capacity, stack-allocated `tpp_event_batch_t`:
  - Deltas always precede `SCROLL_STOP` or `GESTURE_*_END`, and multi-step transitions in one tick (`[BUTTON(true), BUTTON(false)]`) stay in temporal order without dropping events or inventing shadow state in compositors.
  - Coalesce only consecutive motion tails (`POINTER_MOTION`, `SCROLL`, same-finger `GESTURE_SWIPE_UPDATE`, same-finger `GESTURE_PINCH_UPDATE`) when no state boundary sits between them, updating the tail `SCROLL` entry's `scroll_phase` to `TPP_PHASE_ENDED` on same-tick active-to-momentum handoffs.
  - Pass an optional `tpp_event_batch_t *out` to `tpp_engine_set_config()` and `tpp_engine_reset()` so disabling features, recovering from `SYN_DROPPED`, or unplugging a device emits matching release, stop, and cancel events.

---

## 2. Explicit state machines (C11 core)

Make invalid states unrepresentable with tagged enums and named payload unions, and let `-Wall -Wextra -Werror` catch missing transitions at compile time.

### Tagged state + named payload union + exhaustive switch

```c
typedef union {
    tpp_scroll_active_t active;
    tpp_scroll_pinch_t pinch;
    tpp_scroll_momentum_t momentum;
} tpp_scroll_payload_t;

static void scroll_fsm_clear_payload(tpp_scroll_fsm_t *scroll) {
    memset(&scroll->payload, 0, sizeof(scroll->payload));
}

/* Omit `default:` so adding an enum value breaks the build at every switch. */
switch (scroll->state) {
    case TPP_SCROLL_IDLE: ...
    case TPP_SCROLL_ACTIVE: ...
    ...
}
```

- **Collapse interacting booleans into one state enum.** Use explicit enums across every subsystem: `tpp_slot_phase_t` in [evdev_decoder.c](../src/evdev_decoder.c), `tpp_scroll_state_t` and `tpp_multifinger_drag_fsm_t` in [physics_model.c](../src/physics_model.c), `tpp_tap_state_t` and `tpp_middle_emu_state_t` in [tap_click.c](../src/tap_click.c), and `open_scroll_axes` plus `tpp_active_gesture_kind_t` in [engine.c](../src/engine.c).
- **Zero full union payloads and dead-state fields through one helper.** Name the payload union and wipe it atomically on phase transitions (`scroll_fsm_clear_payload()`, `enter_dead_state()`) so sibling union arms and dead taps never retain stale anchors, timers, or verify codes.
- **Keep unreachable states out of public enums.** Start valid values at `1` on enums that only appear in `count`-bounded arrays (`tpp_event_type_t`, `tpp_telemetry_reason_t`) so zeroed memory is invalid while C `switch` and Rust `match` stay exhaustive without dead `*_NONE` arms. Keep internal-only phases such as `tpp_model_phase_t` inside `src/` and map them explicitly at the `engine.c` boundary.
- **Represent out-of-range cursors and uninitialized timestamps explicitly.** Route slot selection through `select_slot()` (setting `cur_slot = -1` when out of range) and slot writes through `current_slot()` (returning `NULL`). Track initialization with an explicit `bool has_fed_hw` instead of treating `timestamp == 0` as uninitialized.
- **Enforce 1-to-1 contact ID bijections, not set containment.** Checking only that every ID in frame A appears in frame B accepts duplicate IDs (`[1, 1]` vs `[1, 2]`). Use a bitmask bounded at compile time (used in [resampler.c](../src/resampler.c) and [physics_model.c](../src/physics_model.c)):

```c
_Static_assert(TPP_MAX_CONTACTS <= 32, "matched_mask assumes <= 32 contacts");

uint32_t matched_mask = 0U;
for (int i = 0; i < count; i++) {
    bool found = false;
    for (int j = 0; j < count; j++) {
        uint32_t bit = 1U << (unsigned)j;
        if ((matched_mask & bit) != 0U) continue;
        if (b[j].id == a[i].id) {
            matched_mask |= bit;
            found = true;
            break;
        }
    }
    if (!found) return false;
}
```

- **Narrow FSM arguments and decouple sibling modules.** Group `tpp_params_t` into sub-structs (`palm`, `smooth`, `ptr`, `scroll`, `friction`, `momentum`, `pinch`, `telemetry`) so each FSM accepts only what it reads. Keep [tap_click.c](../src/tap_click.c) independent of `tpp_model_t *` by passing filtered contacts and narrow context structs, and read model state in [engine.c](../src/engine.c) through query predicates.

---

## 3. Boundary validation, numeric safety, and `out == NULL` discipline

Validate once at the API boundary so the hot path stays clean, total, and free of undefined behavior.

### Numeric safety pattern

Never rely on IEEE comparisons to catch `NaN` (`NaN < 0.0` is false), never wrap periodic angles with `while` loops (which hang on huge or non-finite inputs), never cast unbounded floats to signed integers via `llround()` or `(int)`, and always saturate nanosecond additions:

```c
static double wrap_orientation_mod_pi(double rad) {
    if (!isfinite(rad)) return 0.0;
    double k = trunc(rad / TPP_PI);
    rad -= k * TPP_PI;
    if (rad > TPP_HALF_PI) rad -= TPP_PI;
    if (rad <= -TPP_HALF_PI) rad += TPP_PI;
    return rad;
}

static int clamp_grid_index(double scaled, int limit) {
    if (!isfinite(scaled) || scaled <= 0.0) return 0;
    if (scaled >= (double)(limit - 1)) return limit - 1;
    return (int)scaled;
}

static inline uint64_t tpp_add_ns_sat(uint64_t base_ns, uint64_t delta_ns) {
    return (delta_ns > UINT64_MAX - base_ns) ? UINT64_MAX : base_ns + delta_ns;
}
```

- **Validate atomically in core; clamp user inputs in compositor shells.** Pure validators (`tpp_device_info_validate()`, `tpp_config_validate()`, `tpp_params_validate()`, `tpp_heatmap_geometry_validate()`, `tpp_evdev_caps_from_linux_probe()`) verify finiteness, explicit bounds, and `max > min` before mutating state. Compute axis spans in `int64_t` (`(int64_t)max - (int64_t)min`) to prevent 32-bit signed overflow. Compositor shells clamp env vars and slider values into valid bounds before calling `tpp_engine_set_config()`.
- **Sanitize contact telemetry on ingress.** Mask incoming flags against `TPP_CONTACT_TELEMETRY_FLAGS_MASK`, strip any flag whose payload is non-finite or out of range, and skip empty items so malformed telemetry never verifies a tap or blocks valid follow-up data.
- **Guard evolving C structs with explicit `size_t` parameters.** Functions touching `tpp_params_t`, `tpp_assist_options_t`, or `tpp_assist_probe_result_t` (`tpp_params_default`, `tpp_params_validate`, `tpp_engine_get_params`, `tpp_engine_set_params`, `tpp_assist_options_default`, `tpp_assist_options_validate`, `tpp_assist_probe_evdev`) take an explicit byte size and reject mismatches before touching caller memory.
- **Treat `0.0 = disabled` consistently.** Check one shared predicate everywhere (`tap_drag_enabled()`, `tau_s <= 0.0`) rather than substituting fallback defaults in one branch while treating `0.0` as disabled in another.
- **Avoid fake metric sentinels.** Use `TPP_CONTACT_FW_PALM` for firmware palm flags instead of overwriting `size` with a magic number. When `TPP_CONTACT_HAS_ELLIPSE` provides physical `major_mm`, evaluate `palm.max_major_mm` without letting dimensionless `palm.max_size` override it.
- **Never diverge on `out == NULL`.** Every function taking an optional `tpp_event_batch_t *out` or `tpp_evdev_frame_t *frame_out` executes one unified state-transition path and guards only writes to `*out`. In [resampler.c](../src/resampler.c), return early on output-buffer saturation *before* advancing `fed_seq` or `last_fed_hw_ns`.
- **Precompute immutable scale factors and share boundary predicates.** Compute `x_scale` and `y_scale` once at decoder creation instead of re-checking `isfinite()` per frame. Share timeout comparisons (`tap_tapped_expired()`, `can_interpolate_pair()`) so two branches never disagree on `>` vs `>=`.
- **Use domain-clear names and one shared vocabulary.** Prefer `tracker`, `scroll_params`, `remaining_dt_s`, and `substep_s` over 1-to-3-letter abbreviations (keeping standard `i`, `j`, `x`, `y`, `dx`, `dy`, `dt_s`, `tau_s`), and use `pressed` consistently across button structs and functions instead of mixing `pressed`, `down`, and `is_down`.

---

## 4. ABI hygiene and Rust FFI

Make C layouts explicit and verify Rust bindings directly against the compiled C11 headers instead of duplicating numeric constants by hand.

### Opaque types, `#[repr(u32)]` enums, and safe defaults

```rust
// bindings/rust/touchpadphysics-sys/src/lib.rs (#![no_std])
#[repr(C)]
pub struct tpp_engine_t {
    _data: [u8; 0],
    _marker: core::marker::PhantomData<(*mut u8, core::marker::PhantomPinned)>,
}

// Safe wrapper: lock discriminants directly to C constants.
#[repr(u32)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ContactState {
    Touching = sys::TPP_CONTACT_TOUCHING,
    ...
}

// Never #[derive(Default)] when zero is an invalid or active domain value.
impl EvdevSlotSync {
    pub const fn inactive() -> Self {
        Self {
            tracking_id: -1,
            tool_type: sys::TPP_MT_TOOL_FINGER as i32,
            /* remaining axis fields: 0 */
        }
    }
}
```

```c
/* In abi_check.c: lock every #[repr(u32)] C enum against uint32_t. */
_Static_assert(sizeof(tpp_assist_probe_status_t) == sizeof(uint32_t),
               "C enum must match Rust #[repr(u32)] size");
_Static_assert(_Alignof(tpp_assist_probe_status_t) == _Alignof(uint32_t),
               "C enum must match Rust #[repr(u32)] alignment");
```

- **Make C ABI layouts explicit and header-owned.** Use fixed-width integer fields (`int32_t`, `uint32_t`, `uint64_t`) and explicit `reserved` padding fields so struct sizes match on 32-bit and 64-bit targets. Keep each header's C11 `_Static_assert` layout suite at the bottom of the header itself ([touchpadphysics.h](../include/touchpadphysics.h), [touchpadphysics-log.h](../include/touchpadphysics-log.h), [touchpadphysics-evdev.h](../include/touchpadphysics-evdev.h), [touchpadphysics-heatmap.h](../hardware/include/touchpadphysics-heatmap.h), [touchpadphysics-assist.h](../hardware/include/touchpadphysics-assist.h), [touchpadphysics-linux.h](../linux/include/touchpadphysics-linux.h), [touchpadphysics-trace.h](../trace/include/touchpadphysics-trace.h), and [pixart_hires_rdesc.h](../contrib/hid-bpf/pixart-pixa3854-hires/pixart_hires_rdesc.h)). Keep `stdio`-based formatting isolated in the optional header-only [touchpadphysics-log-fmt.h](../include/touchpadphysics-log-fmt.h) so core `libtouchpadphysics.so` stays free of `snprintf` imports.
- **Verify Rust FFI layouts directly against C headers.** `touchpadphysics-sys`, `touchpadphysics-hardware`, `touchpadphysics-linux`, and `touchpadphysics-trace` each compile `abi_check.c` against the real C11 headers using [abi_check_common.h](../bindings/rust/abi_check_common.h) and [abi_check_common.rs](../bindings/rust/abi_check_common.rs) to verify every struct size, alignment, field offset, field size, and `TPP_*` constant (bitwise `to_bits()` for `f64`). Never hardcode numeric offsets in Rust tests.
- **Keep FFI crates lean and track headers in `build.rs`.** Keep `touchpadphysics-sys` `#![no_std]`, do not mirror unused C structs such as `tpp_params_t` without callers, and emit `cargo:rerun-if-changed` for every included C header in `build.rs`.
- **Keep Rust hot paths allocation-free and `unsafe` localized.** Back `EventBatch`, `LogBatch`, and `EvdevFrame` with one private, unit-tested `InlineBuf<T, N>` (using safe `[const { MaybeUninit::uninit() }; N]` under MSRV `1.79`) so `141 Hz` `SYN_REPORT`s and `60` to `240 Hz` VSync ticks do zero heap allocations. Never pass `-1` to `BorrowedFd::borrow_raw()` in tests; use a real non-evdev fd such as `/dev/null`.
- **Enforce idiomatic Rust API safety.** Mask `from_bits` and `!` on `u32` bitflags (`bitflags_u32!`), clear flags and zero payload fields when a builder receives invalid inputs, mark `EventBatch` and `HardwareAssist::poll_into()` as `#[must_use]`, and implement `Display` and `std::error::Error` on public error enums such as `AssistProbeError`.

---

## 5. OS shells, worker threads, and compositor integration

Keep all OS-facing code behind narrow, testable boundaries and protect asynchronous hardware I/O against lifecycle races and interrupted syscalls.

### Worker lifecycle and generation-guarded I/O (`hardware/`)

Never pair loose `bool stopping` / `bool paused` flags or allow an in-flight I/O completion to write back after reset or pause. Use an explicit lifecycle enum (`RUNNING`, `PAUSED`, `STOPPING`) and a monotonic `session_gen` bumped on every session clear:

```c
pthread_mutex_lock(&px->mu);
if (px->state != PIXART_STATE_RUNNING) { ... }
int fd = px->fd;
uint64_t gen = px->session_gen;
tpp_heatmap_geometry_t geom = px->geom;
pthread_mutex_unlock(&px->mu);

/* Perform blocking hidraw I/O unlocked using only snapshotted values. */
bool ok = pixart_read_sram_chunks(fd, ...);

pthread_mutex_lock(&px->mu);
if (ok && px->state == PIXART_STATE_RUNNING && px->session_gen == gen) {
    /* Enqueue result, mark contact fulfilled, and signal notify_fd. */
}
pthread_mutex_unlock(&px->mu);
```

### Linux OS shells (`include/*-linux.h`, `hardware/`, `contrib/`)

- **Separate pure parsers and read planners from `ioctl`/`hidraw` I/O.** `tpp_evdev_linux_probe_t` holds only raw kernel bitmasks and `struct input_absinfo` (no drifting `has_*` booleans), and `pixart_protocol.c` frames packets and plans row-capped reads purely (`gather -> plan -> execute`), so both are unit-tested under ASan+UBSan with zero fds.
- **Lock mirrored Linux UAPI constants at compile time.** Verify every mirrored `TPP_EV_*`, `TPP_ABS_MT_*`, `TPP_BTN_*`, `TPP_SYN_*`, `TPP_MT_TOOL_*`, and `CLOCK_MONOTONIC` constant with `_Static_assert` against `<linux/input.h>` (see [touchpadphysics-evdev-linux.h](../include/touchpadphysics-evdev-linux.h)).
- **Handle `EINTR`, short reads, and `errno` hygiene uniformly.** Retry blocking `open`, `read`, `write`, `ioctl`, `flock`, and `nanosleep` loops on `EINTR`. Check full byte counts (`ret >= (int)len`) on `HID_REQ_GET_REPORT` and `HIDIOCGFEATURE` so short reads cannot masquerade as zero-filled register values. Save and restore `errno` across cleanup calls (`close`, `free`) when callers format error messages from `errno`.
- **Reject path traversal before building sysfs paths.** Validate sysfs device names (`tpp_assist_is_valid_evdev_sysname()`) to reject `""`, `"."`, `".."`, and `'/'` before interpolating into `/sys/...` paths.

### Linux `evdev` and Wayland compositor integration

- **Honor Linux Type B per-slot caching.** The kernel caches `ABS_MT_*` axes per slot across tracking IDs and omits unchanged values. On `TRACKING_ID` transitions, reset only slot phase (`INACTIVE`/`NEW`), and in `tpp_evdev_decoder_sync_slot()` copy synced axes unconditionally even for inactive slots (`tracking_id < 0`) so `SYN_DROPPED` recovery stays aligned with `EVIOCGMTSLOTS`.
- **Never dispatch Wayland events synchronously from seat or keyboard hooks.** Mutate C engine state synchronously to cancel momentum, then defer Wayland emission via an idle callback (`calloop::insert_idle`) so callbacks like `SeatHandler::focus_changed` never re-lock non-reentrant compositor mutexes.
- **Mute before opening under `logind` and deduplicate VSync ticks.** Mute the `libinput` device (`SendEventsMode::DISABLED`) before opening the devnode via `SessionFd::open()` and passing it into `LinuxDevice::new()` inside an inner scope so `EVIOCSCLOCKID(CLOCK_MONOTONIC)` is enforced and `LibSeatSession::close` always runs after `epoll` removal and before re-enabling `libinput` on error. Deduplicate frame notifications by VSync sequence number when a backend emits multiple ticks per VBlank.

---

## 6. Build system, testing, and verification

- **Test each invariant once at its owning layer.** Verify physics, decoding, heatmap, timing, and vendor wire protocols in C11 (`tests/test_*.c`), FFI layout and wrapper contracts in Rust (`bindings/rust/`), and Wayland translation and compositor policy in the compositor. Name tests by behavioral contract rather than review history, and confirm bug fixes fail before applying the fix.
- **Use a safe, dependency-free C11 test header ([tpp_test.h](../tests/tpp_test.h)).** Bind macro arguments once into local `const` variables inside `do { ... } while (0)`, reject negative or non-finite tolerances in `TPP_CHECK_NEAR`, use `TPP_REQUIRE` for fatal preconditions alongside non-fatal `TPP_CHECK`, and never rely on `assert()` (which compiles out under `-DNDEBUG`).
- **Keep build rules composable and packaging-safe.**
  - In `Makefile`s (root and `contrib/`), keep internal compiler flags separate from caller `CPPFLAGS`, `CFLAGS`, and `LDFLAGS` so overrides append cleanly, and guard `install` and `uninstall` with `$(DESTDIR)` so staged builds never touch live host paths or run `udevadm`.
  - In [meson.build](../meson.build), rely on Meson's built-in `warning_level` and `werror` options instead of duplicating `-Werror` in manual args (so `-Dwerror=false` works), and declare explicit `depends` on script tests that inspect built `.so` artifacts.
- **Keep Python scripts minimal and explicit.** [check_zero_syscalls.py](../tests/check_zero_syscalls.py) audits `nm -D -u` (which works on stripped `.so` files), and [replay_traces.py](../tools/replay_traces.py) sets explicit `ctypes` `argtypes`/`restype`, verifies `ctypes.sizeof(ModelOutput) == lib.tpp_model_output_sizeof()` at startup, and uses explicit error checks instead of bare `assert`s so verification still runs under `python3 -O`.
- **Keep `contrib/` packages audited and self-contained.**
  - `contrib/gtk-scroll-shim/Makefile` enforces an exact 3-symbol export set (`gdk_event_get_scroll_deltas`, `gdk_event_is_scroll_stop_event`, `gdk_scroll_event_is_stop`), rejects any `GLIBC_2.34+` undefined symbol versions on x86_64/aarch64 so host builds load inside older Flatpak runtimes, and runs 14 `LD_PRELOAD` integration scenarios verifying unconditional Gecko pass-through and multi-threaded reprobe safety.
  - `contrib/hid-bpf/pixart-pixa3854-hires/Makefile` tests the fail-closed 5-slot report descriptor patcher and ELF64 `hid_id` patcher against the compiled `.bpf.o` under ASan+UBSan, and keeps `GPL-2.0` code strictly unlinked from MIT libraries.
- **Keep documentation single-source-of-truth when changing code.** Update the owning document instead of duplicating facts across files:
  - Architecture, boundaries, invariants, or empirical datasets -> [foundation.md](foundation.md)
  - Resampler, FSM internals, smoothing math, or `tpp_params_t` -> [physics-model.md](physics-model.md)
  - Public C11/Rust APIs, compositor loop contracts, or Wayland dispatch -> [compositor-integration.md](compositor-integration.md)
  - Hardware assist architecture, `sinks`, or adding drivers -> [hardware-assist.md](hardware-assist.md); per-controller `udev` setup and quirks -> `docs/hardware/<controller>.md`
  - Log kinds, trace schema, or false-click diagnostics -> [logging-and-tracing.md](logging-and-tracing.md)
- **Run release, no-hardware-assist, ASan+UBSan, Rust, and trace-replay verification:**

```bash
meson setup build --wipe && meson compile -C build && meson test -C build -v

meson setup build-nohw --wipe -Dhardware_assist=false
meson compile -C build-nohw && meson test -C build-nohw -v

meson setup build-san --wipe -Db_sanitize=address,undefined
meson compile -C build-san && meson test -C build-san -v

cargo test --manifest-path bindings/rust/Cargo.toml --workspace
cargo test --manifest-path bindings/rust/Cargo.toml -p touchpadphysics-trace --features linux
cargo test --manifest-path bindings/rust/Cargo.toml -p touchpadphysics-linux --no-default-features
cargo test --manifest-path bindings/rust/Cargo.toml -p touchpadphysics-trace --no-default-features
cargo test --manifest-path bindings/rust/Cargo.toml -p touchpadphysics-trace --no-default-features

meson configure build -Dtrace_replay=true && meson compile -C build
python3 tools/replay_traces.py --lib build/libtpp_model_test.so --traces-dir ../touchpad-quest/data
```
