# Wayland compositor integration and API guide

`libtouchpadphysics` runs alongside `libinput` inside your Wayland compositor. You keep `libinput` for mice, keyboards, trackpoints, and tablets, and route only touchpads through `libtouchpadphysics`. Your main loop feeds it raw `evdev` packets and ticks it once per display VBlank; it returns an ordered list of Wayland pointer, button, scroll, and gesture events.

For the deeper system theory and invariants behind these contracts, see [foundation.md](foundation.md). For internal physics algorithms, see [physics-model.md](physics-model.md).

---

## 1. The big picture

![How libtouchpadphysics fits inside a Wayland compositor](images/compositor-architecture.svg)

Integrating `libtouchpadphysics` does not require replacing `libinput` or modifying Wayland clients. Three properties keep the integration localized to one module in your compositor:

* **Side-by-side with `libinput`.** When a touchpad appears, you mute that single device in `libinput` and open its `evdev` device node yourself. Mice, keyboards, trackpoints, and tablets continue flowing through `libinput` unchanged.
* **Zero I/O, zero threads, zero ambient clocks.** Core `libtouchpadphysics.so` links only `libm`. Your compositor stays in full control of `logind` or `seatd` file descriptors, `CLOCK_MONOTONIC` timestamps, DRM VBlanks, and Wayland sockets.
* **One ordered event stream.** Every mutating engine call writes tagged events into a stack-allocated `tpp_event_batch_t`. You loop through the batch in order and emit standard Wayland pointer and gesture events.

---

## 2. How a frame moves through your compositor

Touchpad hardware fires asynchronously at `40` to `240 Hz`, while your display scans out at `60` to `240 Hz` or variable refresh rate. Aligning those two clocks is what removes beat stutter from scrolling and pointer movement.

![Life of a touchpad frame inside a Wayland compositor](images/compositor-frame-timeline.svg)

Every input event takes one of three paths:

1. **Touchpad motion and scrolling wait for VBlank.** Each `evdev` `SYN_REPORT` calls `tpp_push_contacts()`, which buffers the frame in a 32-slot lookback ring. Once per VBlank, right before sending `wl_surface::frame` callbacks, you call `tpp_tick_vsync()`. The resampler samples `8.5 ms` in the past so every frame interpolates cleanly, advances momentum and timers, and hands back one ordered batch for clients in the same socket flush.
2. **Physical clicks dispatch immediately.** When a clickpad switch or physical button changes state, call `tpp_push_button()`. It flushes any buffered contacts so clickfinger and button areas see live fingers, then returns the button event immediately without waiting for VBlank.
3. **Focus and physics-flag hooks split state from Wayland emission.** When window focus changes or a held modifier changes, call `tpp_notify_focus_changed()` or `tpp_set_physics_flags()` right away to stop momentum in the C engine. Defer dispatching the returned `axis_stop` batch to an idle callback so your hook never re-enters pointer dispatch while seat or keyboard locks are held.

---

## 3. Four steps to wire it in

### Step 1. Claim touchpads without replacing `libinput`

Follow the sequence `gather -> override -> construct -> register` when a touchpad attaches:

1. Read `libinput_device_get_size()` if you want to honor `libinput` physical size quirks.
2. Mute the touchpad in `libinput` with `SendEventsMode::DISABLED` **before** opening `/dev/input/<sysname>` through `logind` or `seatd`. `systemd-logind`'s `TakeDevice` allows only one active handle per session, so `libinput` must close its file descriptor first. If opening or probing fails, re-enable `SendEventsMode::ENABLED` to fall back to `libinput`.
3. Call `tpp_evdev_set_monotonic_clock(fd)` to enforce `EVIOCSCLOCKID(CLOCK_MONOTONIC)`. Fail attach if this fails; never fall back to `EV_MSC` / `MSC_TIMESTAMP`.
4. Read kernel capabilities with `tpp_evdev_caps_from_fd(fd, &caps, &dev)` and apply any size quirk override onto `dev`. If you support optional hardware assist, probe `tpp_assist_probe_evdev()` now and copy `tpp_assist_firmware_deadband_mm(assist)` into `dev.firmware_deadband_mm`.
5. Pass that single resolved `tpp_device_info_t` into both `tpp_evdev_decoder_create(&caps, &dev)` and `tpp_engine_create(&dev, &cfg)`. Register your event-loop file descriptor only after both succeed.

### Step 2. Feed raw `evdev` frames on the main input loop

Feed every `input_event` into `tpp_evdev_decoder_feed()`. When it returns `true` on `SYN_REPORT`:

* **Handle `SYN_DROPPED` first.** If `frame.syn_dropped` is true, resync slots with `tpp_evdev_sync_from_fd()`, call `tpp_engine_reset()` and dispatch its cleanup batch, reset any attached hardware assist, re-push your current seat flags via `tpp_set_physics_flags()`, and skip pushing the stale pre-resync `frame`.
* **Push contacts before buttons.** Call `tpp_push_contacts(eng, frame.ev_time_ns, frame.ev_time_ns, frame.contacts, frame.n_contacts)` first, then loop over `frame.buttons` calling `tpp_push_button()`.
* **Wake the output only on the rising edge.** Check `was_armed = tpp_need_vsync_tick(eng)` before pushing and wake the output holding the pointer only when `need_vsync_tick` transitions from `false` to `true`. Requesting a redraw on every active `evdev` report can starve estimated-VBlank callbacks on damage-driven compositors before the first tick emits motion.

### Step 3. Wire keyboard, physics flags, and focus hooks

* **Typing activity:** On every non-modifier key press, call `tpp_notify_typing_activity(eng, t_ns)`. This arms disable-while-typing without interrupting active drags or scrolls, and emits no events.
* **Semantic physics flags:** Map compositor keyboard modifiers, bindings, or seat states onto `tpp_physics_flags_t` and call `tpp_set_physics_flags(eng, flags, &batch)`. The recommended default sets `TPP_PHYSICS_FLAG_MOMENTUM_BRAKE` whenever `Ctrl`, `Alt`, or `Super` is held while excluding `Shift` so `Shift+scroll` keeps inertial coasting. `FINE_POINTER` and `FINE_SCROLL` are opt-in precision modes for compositor bindings.
* **Focus changes and surface unmaps:** Call `tpp_notify_focus_changed(eng, &batch)` synchronously to stop momentum, then dispatch `batch` on an idle turn. Active drags remain held across focus changes so dragging windows or text across surfaces keeps `BTN_LEFT` pressed.

### Step 4. Tick once per VBlank right before `wl_surface::frame`

On the output currently holding the pointer, call `tpp_tick_vsync(eng, target_present_ns, now_ns, &batch)` while `tpp_need_vsync_tick(eng)` is true. Dispatch every event in `batch` before sending `wl_surface::frame` callbacks to clients.

Add a fallback watchdog timer in case DPMS, output mirroring, or empty-frame throttling suppresses VBlank callbacks. Arm it at roughly `1.25x` the output refresh period and step at `1.0x` once active. Always pass `target_present_ns = now_ns + refresh_period_ns` on fallback ticks; passing `now_ns` shifts the lookback timeline and causes half-speed cursor movement.

---

## 4. Wayland scrolling, `axis_stop`, and gestures

Every `TPP_EVENT_SCROLL` uses `WL_POINTER_AXIS_SOURCE_FINGER`. Toolkits and browsers including GTK, Qt, Gecko/Firefox, Blink/Chromium, Iced, GPUI, and native Wayland terminals all interpret `SOURCE_FINGER` deltas as `1:1` logical pixels.

While fingers move, `TPP_EVENT_SCROLL` carries `scroll_phase` = `BEGAN` or `CHANGED`. When fingers lift fast enough to launch momentum, `scroll_phase` ends, `momentum_phase` begins, and decaying `SOURCE_FINGER` deltas continue streaming on each VBlank with no `TPP_EVENT_SCROLL_STOP` yet.

When scrolling or momentum finally stops, the engine emits `TPP_EVENT_SCROLL_STOP`. How you forward it to Wayland depends on whether velocity already decayed naturally to rest:

![Wayland axis_stop and hold cancellation decision flow](images/wayland-scroll-stop-flow.svg)

`scroll_phase` and `momentum_phase` remain exposed separately on `tpp_event_scroll_t` so compositors can drop the cancelled-hold workaround once Wayland adds a native `momentum_phase` protocol event.

### Gesture pairing and batch coalescing

* **Strict gesture pairing:** `GESTURE_SWIPE_*` and `GESTURE_PINCH_*` are mutually exclusive and always emit balanced `BEGIN` and `END` pairs across resets, config changes, finger-count changes, and physical clicks. Your compositor does not need a shadow `gesture_active` boolean.
* **Automatic coalescing with ordering barriers:** Within one `tpp_event_batch_t`, consecutive `POINTER_MOTION`, `SCROLL`, same-finger `GESTURE_SWIPE_UPDATE`, and same-finger `GESTURE_PINCH_UPDATE` events coalesce automatically. `BUTTON`, `SCROLL_STOP`, `*_BEGIN`, and `*_END` act as strict ordering barriers, so one sequential dispatch loop always emits events in exact temporal order.

---

## 5. Who owns which setting

`libtouchpadphysics` owns hardware and ergonomic touchpad behavior shared across Wayland desktops. Seat policy, UI slider scaling, and desktop shortcuts stay in your compositor shell.

| Setting domain | Owned by `libtouchpadphysics` (`tpp_config_t`) | Owned by compositor shell |
| --- | --- | --- |
| **Pointer** | `pointer_scale`, `fine_pointer_scale`, `accel_profile` (`ADAPTIVE` or `FLAT`) | Mapping desktop UI slider ranges onto `pointer_scale` |
| **Scrolling and momentum** | `scroll_scale`, `fine_scroll_scale`, `scroll_method` (`TWO_FINGER`, `EDGE`, or `NONE`), `natural_scroll`, `momentum_enabled`, `scroll_friction_smooth_tau_s` | Per-app scroll workarounds stay outside both (see [app-recommendations.md](app-recommendations.md)) |
| **Gestures** | `pinch_enabled` (two-finger pinch, zoom, rotation, and pan); emits raw three- and four-finger swipe deltas | Interpreting three- and four-finger swipes as workspace or overview actions |
| **Breakout and deadbands** | Portable targets `pointer_touchdown_mm`, `scroll_touchdown_mm`, `reversal_cushion_mm` (automatically offset by `dev.firmware_deadband_mm`) | Hardware size quirks (`libinput_device_get_size()`) and copying `tpp_assist_firmware_deadband_mm()` into `dev` |
| **Taps and drags** | `tap_to_click`, `tap_drag`, `tap_drag_timeout_s`, `tap_drag_lock` (`NONE`, `TIMEOUT`, `STICKY`), `tap_drag_lock_timeout_s`, `tap_button_map` (`LRM`, `LMR`), `multifinger_drag` (`NONE`, `3_FINGERS`, `4_FINGERS`), `multifinger_drag_timeout_s` | Exposing desktop toggles and defaults |
| **Physical buttons** | `click_method` (`CLICKFINGER`, `BUTTON_AREAS`, `NONE`), `left_handed`, `middle_button_emulation` | Nothing extra required |
| **Keyboard and seat policy** | `disable_while_typing`, `dwt_timeout_s`; implements semantic `tpp_physics_flags_t` (`MOMENTUM_BRAKE`, `FINE_POINTER`, `FINE_SCROLL`) | Mapping keyboard modifiers and bindings onto `tpp_physics_flags_t`; disabling the touchpad on Fn-key or external mouse (`tpp_engine_reset()` on disable) |

---

## 6. C11 API reference and Rust bindings

### Public C11 headers

The public headers are the single source of truth for exact struct definitions, byte sizes, `_Static_assert` checks, constants, and validation bounds:

* [include/touchpadphysics.h](../include/touchpadphysics.h): Core engine, `tpp_device_info_t` (`48` B), `tpp_config_t` (`128` B), `tpp_contact_t` (`72` B), `tpp_telemetry_demand_t` (`488` B), `tpp_contact_telemetry_t` (`48` B), `tpp_physics_flags_t`, and `tpp_event_batch_t` (`776` B, up to `16` tagged `48`-byte events).
* [include/touchpadphysics-evdev.h](../include/touchpadphysics-evdev.h) and [include/touchpadphysics-evdev-linux.h](../include/touchpadphysics-evdev-linux.h): Zero-syscall Type B `evdev` slot decoder plus header-only `static inline` Linux `ioctl` helpers.
* [include/touchpadphysics-log.h](../include/touchpadphysics-log.h) and [include/touchpadphysics-log-fmt.h](../include/touchpadphysics-log-fmt.h): Fixed `64`-byte `tpp_log_record_t`, zero-syscall enum name lookups, and optional header-only `snprintf` formatter.
* [include/touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h): `sizeof`-guarded low-level `tpp_params_t` tuning API (see [physics-model.md](physics-model.md#8-portable-deadband-compensation-and-low-level-tuning)).

### Core function contracts

Every mutating call taking `tpp_event_batch_t *out` accepts `out == NULL` without changing state transitions, and sets `out->need_vsync_tick` whenever `out != NULL`. All batch-producing calls return `need_vsync_tick` directly except `tpp_engine_reset()` (returns `void` and sets `out->need_vsync_tick = false`) and `tpp_engine_set_config()` (returns `true` if applied and `false` on invalid or `NULL` config without mutating state; inspect `out->need_vsync_tick` or `tpp_need_vsync_tick(eng)`).

| Function group | Key contract rules |
| --- | --- |
| `tpp_device_info_validate`, `tpp_config_default`, `tpp_config_validate` | Zero-initialize `tpp_device_info_t` (`= {0}`) before setting fields. `tap_drag` requires `tap_to_click == true`. Three-finger drag preserves four-finger swipes and vice versa. |
| `tpp_engine_create`, `tpp_engine_destroy`, `tpp_engine_set_config`, `tpp_engine_reset` | `create` returns `NULL` on invalid `dev` or invalid non-`NULL` `cfg`. `set_config` emits cleanup events if changing settings stops an active interaction. `reset` emits release, stop, and cancel events, clears `physics_flags` to `NONE`, and preserves `params`, log ring, and assist latency. |
| `tpp_push_contacts`, `tpp_push_button` | Call `tpp_push_contacts` before `tpp_push_button` when both arrive in one `SYN_REPORT`. `tpp_push_button` flushes unfed contacts with `allow_tap = false`. |
| `tpp_notify_typing_activity`, `tpp_set_physics_flags`, `tpp_notify_focus_changed` | Typing activity emits no events. `tpp_set_physics_flags` masks against `TPP_PHYSICS_FLAGS_MASK`. `FINE_POINTER` scales pointer and multi-finger drag; `FINE_SCROLL` scales active scroll only. |
| `tpp_tick_vsync`, `tpp_need_vsync_tick` | Advances resampled contacts, drag/tap/middle-emu timers, and momentum on unified `t_sample`. |
| `tpp_engine_telemetry_demand`, `tpp_engine_set_telemetry_latency`, `tpp_push_contact_telemetry` | Demand carries host monotonic `touchdown_ns` and `deadline_ns`. Ingress masks flags against `TPP_CONTACT_TELEMETRY_FLAGS_MASK` (ignoring `TPP_CONTACT_HAS_SIZE`), strips non-finite metrics, and skips async palm rejection once a non-tap contact has moved `>= 4.0 mm`. |
| `tpp_engine_set_log_filter`, `tpp_engine_drain_logs` | Default `TPP_LOG_OFF`. Levels above `TPP_LOG_TRACE` clamp to `TPP_LOG_OFF`. Passing `out_records == NULL` or `max_records == 0` is a non-destructive no-op. |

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
/* Optional: apply libinput_device_get_size() and tpp_assist_firmware_deadband_mm() to dev here. */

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
    if (frame.syn_dropped) {
        tpp_event_batch_t cleanup;
        tpp_evdev_sync_from_fd(fd, &caps, dec);
        tpp_engine_reset(eng, &cleanup);
        /* Dispatch cleanup events immediately, then re-push seat flags and skip this stale frame. */
        tpp_set_physics_flags(eng, current_seat_physics_flags, NULL);
        continue;
    }

    bool was_armed = tpp_need_vsync_tick(eng);
    bool arm_vsync = tpp_push_contacts(eng, frame.ev_time_ns, frame.ev_time_ns,
                                       frame.contacts, frame.n_contacts);
    for (int i = 0; i < frame.n_buttons; i++) {
        tpp_event_batch_t batch;
        arm_vsync = tpp_push_button(eng, frame.buttons[i].t_ns,
                                    frame.buttons[i].code, frame.buttons[i].pressed, &batch);
        /* Dispatch batch.events[0..batch.count-1] in order immediately. */
    }
    if (!was_armed && arm_vsync) {
        /* Wake the cursor's output once on the false -> true transition. */
    }
}

/* 3. Keyboard and focus context hooks:
 * - Non-modifier key press: tpp_notify_typing_activity(eng, key_time_ns);
 * - Modifier / precision flag change: tpp_set_physics_flags(eng, flags, &batch); (defer dispatch)
 * - Focus change / surface unmap: tpp_notify_focus_changed(eng, &batch); (defer dispatch via idle)
 */

/* 4. Once per VBlank right before sending wl_surface::frame callbacks: */
if (tpp_need_vsync_tick(eng)) {
    tpp_event_batch_t batch;
    bool keep_ticking = tpp_tick_vsync(eng, target_present_ns, now_ns, &batch);
    bool prev_momentum_ended = false;
    for (uint32_t i = 0; i < batch.count; i++) {
        const tpp_event_t *e = &batch.events[i];
        switch ((tpp_event_type_t)e->type) {
            case TPP_EVENT_POINTER_MOTION: /* e->data.pointer_motion.dx / dy */ break;
            case TPP_EVENT_BUTTON: /* e->data.button.code / pressed */ break;
            case TPP_EVENT_SCROLL: /* WL_POINTER_AXIS_SOURCE_FINGER: e->data.scroll.dx / dy */ break;
            case TPP_EVENT_SCROLL_STOP: {
                /* Emit wl_pointer::axis_stop for horizontal/vertical flags.
                 * Emit cancelled zwp_pointer_gesture_hold_v1 unless reason == NATURAL
                 * and prev_momentum_ended is true.
                 */
                break;
            }
            case TPP_EVENT_GESTURE_SWIPE_BEGIN: /* e->data.gesture_swipe_begin.fingers */ break;
            case TPP_EVENT_GESTURE_SWIPE_UPDATE: /* e->data.gesture_swipe_update.dx_mm / dy_mm */ break;
            case TPP_EVENT_GESTURE_SWIPE_END: /* e->data.gesture_swipe_end.fingers / cancelled */ break;
            case TPP_EVENT_GESTURE_PINCH_BEGIN: /* e->data.gesture_pinch_begin.fingers */ break;
            case TPP_EVENT_GESTURE_PINCH_UPDATE: /* dx_mm / dy_mm / scale / rotation_deg */ break;
            case TPP_EVENT_GESTURE_PINCH_END: /* e->data.gesture_pinch_end.fingers / cancelled */ break;
        }
        prev_momentum_ended = (e->type == TPP_EVENT_SCROLL &&
                               e->data.scroll.momentum_phase == TPP_PHASE_ENDED);
    }
    if (keep_ticking) {
        /* Keep scheduling the next output VBlank tick. */
    }
}
```

### Rust bindings (`bindings/rust/`)

Three Cargo crates compile the bundled C11 sources via `cc` with zero external system dependencies (MSRV `1.79`):

* **`touchpadphysics-sys` (`#![no_std]`):** Builds the core C11 sources with `-std=c11 -Wall -Wextra -Werror`, links `-lm`, and on Linux compiles `c/linux_evdev_helper.c` for the `ioctl` helpers. Intentionally omits `tpp_params_t`.
* **`touchpadphysics`:** Safe, Smithay-free Rust wrapper (`Send`, `!Sync`). `EventBatch`, `LogBatch`, and `EvdevFrame` live on the stack via `InlineBuf<T, N>` for zero heap allocations on hot paths. `Contact`, `TelemetryTarget`, `TelemetryDemand`, and `ContactTelemetry` are `#[repr(transparent)]` FFI wrappers, and raw C tagged-union decoders (`from_raw`) are `unsafe fn`. Linux `evdev_*` helpers take `BorrowedFd` and return `std::io::Result`.
* **`touchpadphysics-hardware`:** Optional companion crate building `hardware/` with `-pthread`. `HardwareAssist` keeps a lazy `raw_scratch` buffer of exact ring capacity (`16`) only while raw capture is enabled, avoiding `74 KB` stack frames and partial-drain wakeups.
* **Header-verified ABI:** `cargo test` compiles `abi_check.c` against the live C11 headers to check every struct size, alignment, field offset, enum size, and constant value.

---

## 7. Optional hardware assist and structured logs

### Wiring optional hardware assist

When linking `libtouchpadphysics-hardware` (or `touchpadphysics-hardware` in Rust), add five hook points on your main loop (see [hardware-assist.md](hardware-assist.md) for driver architecture and `udev` rules):

1. **Attach before `tpp_engine_create()`.** Call `tpp_assist_probe_evdev(sysname, &dev, NULL, 0, &result, sizeof(result))`. On success, copy `tpp_assist_firmware_deadband_mm(assist)` into `dev.firmware_deadband_mm`, build the decoder and engine, push initial latency from `tpp_assist_get_latency()` into `tpp_engine_set_telemetry_latency()`, configure logging or raw capture if enabled, and register `tpp_assist_get_notify_fd()` (`eventfd`) after `evdev` registration succeeds. On failure (`UNSUPPORTED`, `NO_PERMISSION`, `IO_ERROR`, or `INVALID_ARGS`), inspect `result.detail`, log once, and continue with pure `evdev`.
2. **Publish demand.** After `tpp_push_contacts()` and `tpp_tick_vsync()`, query `tpp_engine_telemetry_demand()` and call `tpp_assist_update_demand(assist, now_ns, &demand)`.
3. **Drain `notify_fd` in canonical order.** `tpp_assist_poll()` is the sole disarmer of `notify_fd`, and partial drains re-signal if unread items remain. Always run these five calls in order:
   1. `tpp_assist_poll(assist, items, TPP_MAX_CONTACTS)`
   2. `tpp_assist_get_latency(assist, &tail_ns, &margin_ns)` -> `tpp_engine_set_telemetry_latency(eng, tail_ns, margin_ns)`
   3. `tpp_assist_drain_logs()`
   4. `tpp_assist_drain_raw_frames()` when trace capture is enabled
   5. If `n > 0`: `tpp_push_contact_telemetry(eng, items, n, &batch)` and dispatch `batch` immediately
4. **Sync VT switch, suspend, and resets.**
   * On VT pause or suspend, call `tpp_engine_set_telemetry_latency(eng, 0, 0)` **before** `tpp_assist_pause(assist)` so taps never wait on a paused worker.
   * On VT resume or wake, call `tpp_assist_resume(assist)`, sync `tpp_assist_get_latency()` back to the engine, and drain any resume error logs.
   * On `SYN_DROPPED` or touchpad disable, call `tpp_assist_reset(assist)` alongside `tpp_engine_reset()`.
5. **Detach cleanly.** Remove `notify_fd` from your event loop before calling `tpp_assist_destroy(assist)`.

### Structured logging and trace recording

Both `tpp_engine_t` and `tpp_assist_t` write `64`-byte `tpp_log_record_t` entries into inline `64`-entry rings, defaulting to `TPP_LOG_OFF`. C/C++ shells format drained records with header-only [touchpadphysics-log-fmt.h](../include/touchpadphysics-log-fmt.h); Rust shells drain `LogBatch` and format via `Display`. If your Rust compositor compiles with `tracing`'s `release_max_level_info` feature, forward drained `Info`, `Debug`, and `Trace` records through `tracing::info!` with a `level` field so runtime filtering still works in release builds. See [logging-and-tracing.md](logging-and-tracing.md) for complete C11 and Rust snippets.

---

## 8. Concrete walkthrough: `cosmic-comp` and other compositors

`cosmic-comp` (Smithay) dispatches input through a generic `State::process_input_event<B: InputBackend>` method and already runs a second backend (`EiInput`) alongside `libinput`. Adding `libtouchpadphysics` takes one module plus four small hooks:

1. **Claim touchpads (`src/backend/kms/mod.rs` inside `init_libinput`):**
   ```rust
   if let InputEvent::DeviceAdded { device } = &mut event {
       if state.attach_tpp_device(device) {
           return; // claimed under COSMIC_TOUCHPAD_ENGINE=tpp; muted libinput handle stays off the seat
       }
   }
   ```
   Guard `src/config/mod.rs::update_input()` so reloading COSMIC Settings updates `Engine::set_config()` instead of unmuting `libinput`. Mute with `SendEventsMode::DISABLED` before opening the devnode via `SessionFd::open_monotonic()`, and remove any prior `calloop` token for that `sysname` if `libinput.resume()` re-emits `DeviceAdded` after a VT switch.

2. **Tick once per VBlank right before `send_frames` (`src/backend/kms/surface/mod.rs`):**
   Extend `SurfaceCommand::SendFrames` to include `present_time: Time<Monotonic>` from `surface_thread`'s `self.timings`. Because `SurfaceThreadState` sends `SendFrames` twice per refresh with the same `sequence` (after `redraw()` and again on `on_vblank()`), `tick_touchpad_physics_for_output()` deduplicates by `sequence`:
   ```rust
   Event::Msg(SurfaceCommand::SendFrames { sequence, present_time }) => {
       if output_clone.mirroring().is_some() {
           return;
       }
       state.tick_touchpad_physics_for_output(&output_clone, sequence, present_time);
       state.common.send_frames(&output_clone, Some(sequence));
   }
   ```

3. **Dispatch through `InputEvent<TppBackend>` (`src/backend/kms/touchpad_physics.rs`, `src/input/mod.rs`, `src/wayland/handlers/seat.rs`):**
   * Implementing Smithay's `InputBackend` inside `cosmic-comp` keeps `touchpadphysics` decoupled from pinned Smithay versions while reusing existing pointer, button, axis, swipe, pinch, and hold handlers unchanged.
   * `PointerAxisEvent::source()` returns `AxisSource::Finger`. Separate `Event::Scroll` and `Event::ScrollStop` events dispatch in exact emitted order, and `Event::ScrollStop` follows the hold-cancellation flow in Section 4.
   * `InputEvent::Keyboard` maps held modifiers onto `PhysicsFlags` (`Ctrl | Alt | Super` sets `MOMENTUM_BRAKE`, excluding `Shift`), updates `Engine::set_physics_flags()` synchronously, and defers Wayland dispatch via `event_loop_handle.insert_idle(...)` alongside `SeatHandler::focus_changed` to avoid deadlocking Smithay's non-reentrant `KeyboardInternal` mutex.
   * `COSMIC_TOUCHPAD_LOG` (default `warn`) bridges drained logs onto `tracing-journald`, and `COSMIC_TOUCHPAD_TRACE` writes on-demand `.jsonl` traces over `$XDG_RUNTIME_DIR/cosmic-touchpad-trace.sock`.

### Mapping to other Wayland compositors

| Compositor | Device open and mute | VSync tick point | Wayland emission API |
| --- | --- | --- | --- |
| **COSMIC (`cosmic-comp` / Smithay)** | `LibSeatSession::open()` + `SendEventsMode::DISABLED` | Main-thread `SurfaceCommand::SendFrames` | `State::process_input_event<TppBackend>` into `PointerHandle` |
| **GNOME (`mutter`)** | `MetaBackendNative` / `libseat` + mute in `MetaSeatImpl` | `ClutterFrameClock` dispatch (`meta-kms`) | `ClutterEvent` (`CLUTTER_SCROLL_SOURCE_FINGER`) |
| **KDE (`kwin`)** | `Session::openRestricted()` + mute in `LibInput::Connection` | `OutputFrame` / DRM VBlank on active output | `PointerInputRedirection::processAxis(PointerAxisSource::Finger)` |
| **Sway / labwc (`wlroots`)** | `wlr_session_open_file()` + mute `wlr_libinput_get_device_handle()` | `wlr_output.events.frame` on cursor's output | `wlr_seat_pointer_notify_axis(..., WL_POINTER_AXIS_SOURCE_FINGER)` |
