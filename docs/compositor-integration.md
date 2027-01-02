# Wayland compositor integration and API guide

`libtouchpadphysics` runs alongside `libinput` inside your Wayland compositor. You keep `libinput` for mice, keyboards, trackpoints, and tablets, and route only touchpads through `libtouchpadphysics`. With the companion `libtouchpadphysics-linux` runtime (`touchpadphysics-linux` in Rust), you hand it a seat-opened touchpad `evdev` file descriptor, add its single `epoll` file descriptor to your event loop, and tick it once per display VBlank. It returns an ordered list of Wayland pointer, button, scroll, and gesture events.

For the deeper system theory and invariants behind these contracts, see [foundation.md](foundation.md). For internal physics algorithms, see [physics-model.md](physics-model.md).

---

## 1. The big picture

![How libtouchpadphysics fits inside a Wayland compositor](images/compositor-architecture.svg)

Integrating `libtouchpadphysics` does not require replacing `libinput` or modifying Wayland clients. Four properties keep the integration localized to one module in your compositor:

* **Side-by-side with `libinput`.** When a touchpad appears, you mute that single device in `libinput` and open its `evdev` device node through `logind` or `seatd`. Mice, keyboards, trackpoints, and tablets continue flowing through `libinput` unchanged.
* **Single-fd Linux runtime (`libtouchpadphysics-linux`).** For Linux Wayland compositors, `tpp_linux_device_t` (`LinuxDevice<F>` in Rust) owns `evdev` reading, `CLOCK_MONOTONIC` enforcement, `SYN_DROPPED` recovery, optional `libtouchpadphysics-hardware` assist wiring, optional `libtouchpadphysics-compat` client scroll compatibility (enabled by default), and the fallback tick pacer (`timerfd`) behind one pollable `epoll` file descriptor.
* **Zero-syscall core underneath.** Core `libtouchpadphysics.so` still links only `libm`, with no files, threads, or ambient clocks. Compositors with custom threading models and offline replay tools can drive `tpp_evdev_decoder_t` and `tpp_engine_t` directly without `libtouchpadphysics-linux`.
* **One ordered event stream.** Every mutating call writes tagged events into a stack-allocated `tpp_event_batch_t`. You loop through the batch in order and emit standard Wayland pointer and gesture events.

---

## 2. How a frame moves through your compositor

Touchpad hardware reports at its own rate (`40` to `240 Hz`), independent of your display (`60` to `240 Hz` or variable refresh rate). Without resampling, one display frame receives two touch packets and the next receives three, so even a steady finger drag surges and judders on screen. Resampling the touch stream to each VBlank removes that frame-pacing stutter.

![Life of a touchpad frame inside a Wayland compositor](images/compositor-frame-timeline.svg)

Every input event takes one of three paths:

1. **Touchpad motion and scrolling wait for VBlank.** Each `evdev` `SYN_REPORT` calls `tpp_push_contacts()`, which buffers the frame in a 32-slot lookback ring. Once per VBlank, right before sending `wl_surface::frame` callbacks, you call `tpp_tick_vsync()`. The resampler samples `8.5 ms` in the past so every frame interpolates cleanly, advances momentum and timers, and hands back one ordered batch for clients in the same socket flush.
2. **Physical clicks dispatch immediately.** When a clickpad switch or physical button changes state, call `tpp_push_button()`. It flushes any buffered contacts so clickfinger and button areas see live fingers, then returns the button event immediately without waiting for VBlank.
3. **Focus and physics-flag hooks split state from Wayland emission.** When window focus changes or a held modifier changes, call `tpp_notify_focus_changed()` or `tpp_set_physics_flags()` right away to stop momentum in the C engine. Defer dispatching the returned `axis_stop` batch to an idle callback so your hook never re-enters pointer dispatch while seat or keyboard locks are held.

---

## 3. Four steps to wire it in (`libtouchpadphysics-linux`)

### Step 1. Claim touchpads without replacing `libinput`

1. Read `libinput_device_get_size()` if you want to honor `libinput` physical size quirks, and copy those dimensions into `tpp_linux_device_options_t` (`width_mm_override`, `height_mm_override`). Set `vsync_refresh_period_ns` to your active output refresh period to enable the built-in fallback tick pacer.
2. Mute the touchpad in `libinput` with `SendEventsMode::DISABLED` **before** opening `/dev/input/<sysname>` through `logind` or `seatd`. `systemd-logind`'s `TakeDevice` allows only one active handle per session, so `libinput` must close its file descriptor first. If opening or device creation fails, close the seat file descriptor and re-enable `SendEventsMode::ENABLED` to fall back to `libinput`.
3. Call `tpp_linux_device_create(evdev_fd, sysname, &opts, sizeof(opts), &cfg, &err)` (`LinuxDevice::new(session_fd, sysname, opts, Some(cfg))` in Rust). Internally this enforces `EVIOCSCLOCKID(CLOCK_MONOTONIC)`, probes `evdev` capabilities, applies your size override, probes optional `libtouchpadphysics-hardware` assist and copies `firmware_deadband_mm`, syncs initial `ABS_MT_*` slots, creates the `Engine`, and registers `evdev_fd`, optional `assist_fd`, and optional fallback `timerfd` inside one internal `epoll` instance.
4. Register `tpp_linux_device_get_fd(dev)` in your compositor event loop. In Rust, `LinuxDevice<F>` owns your `AsFd` wrapper `F` (such as `SessionFd`) so `tpp_linux_device_destroy()` removes `evdev_fd` from internal `epoll` strictly before `F` drops and closes the handle through `libseat`.

### Step 2. Dispatch the single `epoll` fd when readable

Whenever `tpp_linux_device_get_fd(dev)` becomes readable, loop `tpp_linux_device_dispatch(dev, &batch)` while `res.status == TPP_LINUX_DISPATCH_MORE`:

* Each call returns at most one ordered `tpp_event_batch_t` with its exact `res.event_time_ns` (button transitions, `SYN_DROPPED` cleanup, hardware-assist cancellation, or a fallback tick).
* Wake the cursor's output whenever `res.wake_vsync` is true (which fires only on the `false -> true` edge of `need_vsync_tick` so damage-driven compositors do not starve VBlank callbacks).
* If `res.status` is `TPP_LINUX_DISPATCH_DEVICE_REMOVED` or `TPP_LINUX_DISPATCH_IO_ERROR`, dispatch any returned cleanup batch and disable or remove the event-loop source.
* On VT switch or suspend, call `tpp_linux_device_suspend(dev, &batch)` before closing the seat `evdev_fd`; on resume, reopen the node and pass the new fd to `tpp_linux_device_resume(dev, new_fd, &err)`.

### Step 3. Wire keyboard, physics flags, and focus hooks

* **Typing activity:** On every non-modifier key press, call `tpp_linux_device_notify_typing(dev, t_ns)`. This arms disable-while-typing without interrupting active drags or scrolls, and emits no events.
* **Semantic physics flags:** Map compositor keyboard modifiers, bindings, or seat states onto `tpp_physics_flags_t` and call `tpp_linux_device_set_physics_flags(dev, flags, &batch)`. The recommended default sets `TPP_PHYSICS_FLAG_MOMENTUM_BRAKE` whenever `Ctrl`, `Alt`, or `Super` is held while excluding `Shift` so `Shift+scroll` keeps inertial coasting. `FINE_POINTER` and `FINE_SCROLL` are opt-in precision modes for compositor bindings.
* **Keyboard focus changes:** Call `tpp_linux_device_notify_focus_changed(dev, &batch)` synchronously from keyboard focus hooks to stop momentum under the current client policy, then dispatch `batch` on an idle turn. Active drags remain held across focus changes so dragging windows or text across surfaces keeps `BTN_LEFT` pressed.
* **Hovered pointer focus and client scroll compatibility (`libtouchpadphysics-compat`):** When `opts.enable_compat` is true (the default in `tpp_linux_device_options_default()`), `libtouchpadphysics-linux` loads built-in compatibility rules plus `/etc/touchpadphysics/compat.conf` and `$XDG_CONFIG_HOME/touchpadphysics/compat.conf` (falling back to `$HOME/.config/touchpadphysics/compat.conf`) on device creation. Whenever the pointer's hovered surface changes, call `tpp_linux_device_notify_pointer_focus(dev, client, &match_info, &batch)` before dispatching new scroll frames. That single call cancels active momentum and adapts any outgoing `SCROLL_STOP` under the **old** client policy first, then resolves the **new** client (`user > system > builtin > Wayland PID probe > flat`) and resets scroll quantization residuals. For native Wayland clients without an explicit rule match, passing the `SO_PEERCRED` host PID lets `libtouchpadphysics-linux` lazily scan `/proc/<pid>/maps` once per `(pid, starttime)` (cached in a 64-entry in-memory LRU table) to detect WebKit2GTK 4.x and WebKitGTK 6.0 while ignoring Gecko (`libxul.so`). Never pass X11 `_NET_WM_PID` for XWayland surfaces (`pid = 0` on X11). Call `tpp_linux_device_reload_compat(dev)` to reload `compat.conf` files and clear the PID cache at runtime.

### Step 4. Tick once per VBlank right before `wl_surface::frame`

On the output currently holding the pointer, call `tpp_linux_device_tick_vsync(dev, target_present_ns, now_ns, &batch)` while `tpp_linux_device_need_vsync_tick(dev)` is true, and update `tpp_linux_device_set_refresh_period(dev, refresh_period_ns)` when the active output refresh rate changes. Dispatch every event in `batch` before sending `wl_surface::frame` callbacks to clients.

When `vsync_refresh_period_ns > 0`, `libtouchpadphysics-linux` runs its built-in fallback tick pacer (`timerfd`) automatically in case DPMS, output mirroring, or empty-frame throttling suppresses VBlank callbacks. It arms at `1.25x` the output refresh period while waiting for VBlank, steps at `1.0x` once fallback activates with `target_present_ns = now_ns + refresh_period_ns`, and sets `res.from_fallback = true` and `res.fallback_present_ns` on fallback batches. If you drive core `tpp_engine_t` directly without `libtouchpadphysics-linux`, implement this same fallback tick pacer on your compositor timer loop and always pass `target_present_ns = now_ns + refresh_period_ns` on fallback ticks (passing `now_ns` shifts the lookback timeline and causes half-speed cursor movement).

---

## 4. Wayland scrolling, `axis_stop`, and gestures

Every `TPP_EVENT_SCROLL` uses `WL_POINTER_AXIS_SOURCE_FINGER`. Toolkits and browsers including GTK, Qt, Gecko/Firefox, Blink/Chromium, Iced, GPUI, and native Wayland terminals all interpret `SOURCE_FINGER` deltas as `1:1` logical pixels.

While fingers move, `TPP_EVENT_SCROLL` carries `scroll_phase` = `BEGAN` or `CHANGED`. When fingers lift fast enough to launch momentum, `scroll_phase` ends, `momentum_phase` begins, and decaying `SOURCE_FINGER` deltas continue streaming on each VBlank with no `TPP_EVENT_SCROLL_STOP` yet.

When scrolling or momentum finally stops, the engine emits `TPP_EVENT_SCROLL_STOP` with an explicit `suppress_client_fling` flag:

![Wayland axis_stop and hold cancellation decision flow](images/wayland-scroll-stop-flow.svg)

`scroll_phase` and `momentum_phase` remain exposed separately on `tpp_event_scroll_t` so compositors can drop the cancelled-hold workaround once Wayland adds a native `momentum_phase` protocol event. For three- and four-finger swipes and two-finger pinch pan deltas, multiply `dx_mm` / `dy_mm` by `TPP_GESTURE_PX_PER_MM` (`10.0`) to match libinput's normalized Wayland gesture units.

### Gesture pairing and batch coalescing

* **Strict gesture pairing:** `GESTURE_SWIPE_*` and `GESTURE_PINCH_*` are mutually exclusive and always emit balanced `BEGIN` and `END` pairs across resets, config changes, finger-count changes, and physical clicks. Your compositor does not need a shadow `gesture_active` boolean.
* **Automatic coalescing with ordering barriers:** Within one `tpp_event_batch_t`, consecutive `POINTER_MOTION`, `SCROLL`, same-finger `GESTURE_SWIPE_UPDATE`, and same-finger `GESTURE_PINCH_UPDATE` events coalesce automatically. `BUTTON`, `SCROLL_STOP`, `*_BEGIN`, and `*_END` act as strict ordering barriers, so one sequential dispatch loop always emits events in exact temporal order.

---

## 5. Who owns which setting

`libtouchpadphysics` owns hardware and ergonomic touchpad behavior shared across Wayland desktops. Seat policy, UI slider scaling, and desktop shortcuts stay in your compositor shell.

| Setting domain | Owned by `libtouchpadphysics` (`tpp_config_t`) | Owned by compositor shell |
| --- | --- | --- |
| **Pointer** | `pointer_scale`, `fine_pointer_scale`, `accel_profile` (`ADAPTIVE` or `FLAT`) | Mapping desktop UI slider ranges onto `pointer_scale` |
| **Scrolling and momentum** | `scroll_scale`, `fine_scroll_scale`, `scroll_method` (`TWO_FINGER`, `EDGE`, or `NONE`), `natural_scroll`, `momentum_enabled`, `scroll_friction_smooth_tau_s` | Passing hovered pointer client metadata to `libtouchpadphysics-linux` (`libtouchpadphysics-compat`, user rules in `~/.config/touchpadphysics/compat.conf`); native app flags live in [app-recommendations.md](app-recommendations.md) |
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
* [include/touchpadphysics-log.h](../include/touchpadphysics-log.h) and [include/touchpadphysics-log-fmt.h](../include/touchpadphysics-log-fmt.h): Fixed `64`-byte `tpp_log_record_t`, zero-syscall enum name lookups, per-subsystem `tpp_log_filter_t` parser/matcher, and optional header-only `snprintf` formatters (`tpp_log_record_format()` and `tpp_log_record_format_body()`).
* [include/touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h): `sizeof`-guarded low-level `tpp_params_t` tuning API (see [physics-model.md](physics-model.md#8-portable-deadband-compensation-and-low-level-tuning)).
* [compat/include/touchpadphysics-compat.h](../compat/include/touchpadphysics-compat.h): Zero-syscall client scroll compatibility rule table (`tpp_compat_table_t`), `compat.conf` parser, soname classifier (`tpp_compat_soname_scan_t`), and per-seat stack-allocated `wl_fixed_t`-safe scroll adapter (`tpp_compat_adapter_t`).
* [linux/include/touchpadphysics-linux.h](../linux/include/touchpadphysics-linux.h): Per-device Linux single-fd `epoll` reactor (`tpp_linux_device_t`), `tpp_linux_device_options_t` (including `enable_compat`), `tpp_linux_device_notify_pointer_focus()`, `tpp_linux_device_reload_compat()`, `tpp_linux_dispatch_result_t`, fallback tick pacer, external-mouse bus classifier (`tpp_linux_sysname_is_external_bus()`), unified log drain, and opt-in capture rings for trace recording.
* [trace/include/touchpadphysics-trace.h](../trace/include/touchpadphysics-trace.h) and [trace/include/touchpadphysics-linux-trace.h](../trace/include/touchpadphysics-linux-trace.h): OS-independent rolling binary trace ring (`tpp_trace_recorder_t`), window parser (`tpp_trace_parse_window_secs()`), note sanitizer (`tpp_trace_sanitize_note()`), `schema_version: 1` JSONL streaming serializer (`tpp_trace_dump_jsonl()`), and optional header-only Linux dispatch-drain bridge (`tpp_linux_trace_record_dispatch()`).

### Core function contracts

Every mutating call taking `tpp_event_batch_t *out` accepts `out == NULL` without changing state transitions, and sets `out->need_vsync_tick` whenever `out != NULL`. All batch-producing calls return `need_vsync_tick` directly except `tpp_engine_reset()` (returns `void` and sets `out->need_vsync_tick = false`) and `tpp_engine_set_config()` (returns `true` if applied and `false` on invalid or `NULL` config without mutating state; inspect `out->need_vsync_tick` or `tpp_need_vsync_tick(eng)`).

| Function group | Key contract rules |
| --- | --- |
| `tpp_device_info_validate`, `tpp_config_default`, `tpp_config_validate`, `tpp_config_apply_overrides` | Zero-initialize `tpp_device_info_t` (`= {0}`) before setting fields. `tap_drag` requires `tap_to_click == true`. `tpp_config_apply_overrides()` applies comma-separated `field=value` overrides (using exact `tpp_config_t` field names) onto a valid config without syscalls or locale sensitivity, rejecting invalid tokens individually. |
| `tpp_engine_create`, `tpp_engine_destroy`, `tpp_engine_set_config`, `tpp_engine_reset` | `create` returns `NULL` on invalid `dev` or invalid non-`NULL` `cfg`. `set_config` emits cleanup events if changing settings stops an active interaction. `reset` emits release, stop, and cancel events, clears `physics_flags` to `NONE`, and preserves `params`, log ring, and assist latency. |
| `tpp_push_contacts`, `tpp_push_button` | Call `tpp_push_contacts` before `tpp_push_button` when both arrive in one `SYN_REPORT`. `tpp_push_button` flushes unfed contacts with `allow_tap = false`. |
| `tpp_notify_typing_activity`, `tpp_set_physics_flags`, `tpp_notify_focus_changed` | Typing activity emits no events. `tpp_set_physics_flags` masks against `TPP_PHYSICS_FLAGS_MASK`. `FINE_POINTER` scales pointer and multi-finger drag; `FINE_SCROLL` scales active scroll only. |
| `tpp_tick_vsync`, `tpp_need_vsync_tick` | Advances resampled contacts, drag/tap/middle-emu timers, and momentum on unified `t_sample`. |
| `tpp_engine_telemetry_demand`, `tpp_engine_set_telemetry_latency`, `tpp_push_contact_telemetry` | Demand carries host monotonic `touchdown_ns` and `deadline_ns`. Ingress masks flags against `TPP_CONTACT_TELEMETRY_FLAGS_MASK` (ignoring `TPP_CONTACT_HAS_SIZE`), strips non-finite metrics, and skips async palm rejection once a non-tap contact has moved `>= 4.0 mm`. |
| `tpp_engine_set_log_filter`, `tpp_engine_drain_logs` | Default `TPP_LOG_OFF`. Levels above `TPP_LOG_TRACE` clamp to `TPP_LOG_OFF`. Passing `out_records == NULL` or `max_records == 0` is a non-destructive no-op. |

### Complete C11 setup and event loop (`libtouchpadphysics-linux`)

```c
#include <touchpadphysics-linux.h>

/* 1. Create the per-device Linux runtime around a seat-opened, O_NONBLOCK evdev fd. */
tpp_linux_device_options_t opts;
tpp_linux_device_options_default(&opts, sizeof(opts));
opts.vsync_refresh_period_ns = active_output_refresh_ns;
/* Optional: set opts.width_mm_override / height_mm_override from libinput_device_get_size(). */

tpp_config_t cfg;
tpp_config_default(&cfg);
/* Optional escape hatch: apply comma-separated overrides (e.g. "multifinger_drag=3_fingers"). */
tpp_config_apply_overrides(&cfg, getenv("COMPOSITOR_TOUCHPAD_CONFIG"));

tpp_linux_error_t err;
tpp_linux_device_t *dev =
    tpp_linux_device_create(fd, sysname, &opts, sizeof(opts), &cfg, &err);
if (!dev) {
    /* Close fd through logind/seatd and re-enable libinput. */
    return;
}

/* Add tpp_linux_device_get_fd(dev) to your compositor event loop (level-triggered READ). */

/* 2. When tpp_linux_device_get_fd(dev) becomes readable: */
tpp_linux_dispatch_result_t res;
tpp_event_batch_t batch;
do {
    res = tpp_linux_device_dispatch(dev, &batch);
    dispatch_wayland_batch(&batch, res.event_time_ns);
    if (res.wake_vsync) {
        /* Wake the cursor's output once on the false -> true transition. */
    }
    if (res.status == TPP_LINUX_DISPATCH_DEVICE_REMOVED ||
        res.status == TPP_LINUX_DISPATCH_IO_ERROR) {
        /* Remove tpp_linux_device_get_fd(dev) from the event loop. */
        break;
    }
} while (res.status == TPP_LINUX_DISPATCH_MORE);

/* 3. Keyboard and focus context hooks:
 * - Non-modifier key press: tpp_linux_device_notify_typing(dev, key_time_ns);
 * - Modifier / precision flag change: tpp_linux_device_set_physics_flags(dev, flags, &batch); (defer dispatch)
 * - Keyboard focus change: tpp_linux_device_notify_focus_changed(dev, &batch); (defer dispatch via idle)
 * - Hovered pointer surface change (before dispatch/tick):
 *     tpp_linux_device_notify_pointer_focus(dev, &client, &match_info, &batch);
 */

/* 4. Once per VBlank right before sending wl_surface::frame callbacks: */
if (tpp_linux_device_need_vsync_tick(dev)) {
    bool keep_ticking =
        tpp_linux_device_tick_vsync(dev, target_present_ns, now_ns, &batch);
    for (uint32_t i = 0; i < batch.count; i++) {
        const tpp_event_t *e = &batch.events[i];
        switch ((tpp_event_type_t)e->type) {
            case TPP_EVENT_POINTER_MOTION: /* e->data.pointer_motion.dx / dy */ break;
            case TPP_EVENT_BUTTON: /* e->data.button.code / pressed */ break;
            case TPP_EVENT_SCROLL: /* WL_POINTER_AXIS_SOURCE_FINGER: e->data.scroll.dx / dy */ break;
            case TPP_EVENT_SCROLL_STOP: {
                /* Emit wl_pointer::axis_stop for horizontal/vertical flags.
                 * If e->data.scroll_stop.suppress_client_fling is true, follow with a
                 * cancelled 2-finger zwp_pointer_gesture_hold_v1.
                 */
                break;
            }
            case TPP_EVENT_GESTURE_SWIPE_BEGIN: /* e->data.gesture_swipe_begin.fingers */ break;
            case TPP_EVENT_GESTURE_SWIPE_UPDATE: /* dx_mm * TPP_GESTURE_PX_PER_MM, dy_mm * TPP_GESTURE_PX_PER_MM */ break;
            case TPP_EVENT_GESTURE_SWIPE_END: /* e->data.gesture_swipe_end.fingers / cancelled */ break;
            case TPP_EVENT_GESTURE_PINCH_BEGIN: /* e->data.gesture_pinch_begin.fingers */ break;
            case TPP_EVENT_GESTURE_PINCH_UPDATE: /* dx_mm / dy_mm (* TPP_GESTURE_PX_PER_MM), scale, rotation_deg */ break;
            case TPP_EVENT_GESTURE_PINCH_END: /* e->data.gesture_pinch_end.fingers / cancelled */ break;
        }
    }
    if (keep_ticking) {
        /* Keep scheduling the next output VBlank tick. */
    }
}
```

### Direct core API (custom event loops and offline replay)

Compositors with custom threading models (such as a dedicated input thread calling `tpp_push_contacts()` under a short lock while the render thread calls `tpp_tick_vsync()`) and offline replay tools can bypass `libtouchpadphysics-linux` and drive the zero-syscall core directly. Follow `gather -> override -> construct -> register`: call `tpp_evdev_set_monotonic_clock(fd)`, read capabilities via `tpp_evdev_caps_from_fd(fd, &caps, &dev)`, apply `libinput_device_get_size()` and `tpp_assist_firmware_deadband_mm()` overrides, construct `tpp_evdev_decoder_t` and `tpp_engine_t`, feed `input_event` records into `tpp_evdev_decoder_feed()` (pushing contacts before buttons, handling `SYN_DROPPED` via `tpp_evdev_sync_from_fd()` + `tpp_engine_reset()` + re-pushing seat flags), and tick `tpp_tick_vsync()` once per VBlank with a fallback tick pacer.

### Rust bindings (`bindings/rust/`)

Six Cargo crates compile the bundled C11 sources via `cc` with zero external system dependencies (edition `2021`, MSRV `1.79`):

* **`touchpadphysics-sys` (`#![no_std]`):** Builds the core C11 sources with `-std=c11 -Wall -Wextra -Werror`, links `-lm`, and on Linux compiles `c/linux_evdev_helper.c` for the `ioctl` helpers. Intentionally omits `tpp_params_t`.
* **`touchpadphysics`:** Safe, Smithay-free Rust wrapper (`Send`, `!Sync`) over the zero-syscall core. `EventBatch`, `LogBatch`, and `EvdevFrame` live on the stack via `InlineBuf<T, N>` for zero heap allocations on hot paths. `Contact`, `TelemetryTarget`, `TelemetryDemand`, and `ContactTelemetry` are `#[repr(transparent)]` FFI wrappers, and raw C tagged-union decoders (`from_raw`) are `unsafe fn`.
* **`touchpadphysics-compat`:** Optional zero-syscall companion crate wrapping `libtouchpadphysics-compat` (`CompatTable`, `CompatClient`, `CompatPolicy`, `CompatMatchInfo`, `CompatSonameScan`, `CompatAdapter`).
* **`touchpadphysics-hardware`:** Optional companion crate building `hardware/` with `-pthread`. `HardwareAssist` keeps a lazy `raw_scratch` buffer of exact ring capacity (`16`) only while raw capture is enabled.
* **`touchpadphysics-linux` (`default = ["hardware-assist", "compat"]`):** Recommended Linux compositor runtime crate. `LinuxDevice<F: AsFd>` owns your seat fd wrapper `F` so `tpp_linux_device_destroy()` unregisters `evdev_fd` from internal `epoll` strictly before `F` drops, exposes `notify_pointer_focus()` and `reload_compat()` under `compat`, provides `sysname_is_external_bus()` for `DisabledOnExternalMouse`, re-exports core `touchpadphysics` types (plus `HeatmapFrame`/`HeatmapGeometry` under `hardware-assist` and `Compat*` types under `compat`), and provides opt-in lazy capture ring drains for tracing.
* **`touchpadphysics-trace` (`default = ["hardware-assist"]`, optional `linux` feature):** OS-independent rolling binary trace ring, window parser, note sanitizer, and canonical `schema_version: 1` JSONL writer (`TraceRecorder`, `TraceDeviceMeta`, `parse_window_secs`, `sanitize_note`), plus `TraceRecorder::record_linux_dispatch()` under `features = ["linux"]` to drain `LinuxDevice` capture rings in one call.
* **Header-verified ABI:** `cargo test` compiles `abi_check.c` against the live C11 headers across all five C libraries to check every struct size, alignment, field offset, enum size, and constant value.

---

## 7. Optional hardware assist and structured logs

### Wiring optional hardware assist

When using `libtouchpadphysics-linux` (`-Dhardware_assist=true` by default in Meson and the `hardware-assist` feature enabled by default in Rust), hardware assist probing, `firmware_deadband_mm` propagation, `notify_fd` multiplexing, demand pumping, latency sync, and pause/resume/reset coordination happen automatically inside `tpp_linux_device_t`. Call `tpp_linux_device_assist_probe_result()` (`LinuxDevice::assist_probe_result()` in Rust) on attach for startup diagnostics, and `tpp_linux_device_set_assist_raw_capture()` / `tpp_linux_device_drain_assist_raw_frames()` when recording traces.

If you link `libtouchpadphysics-hardware` directly alongside core `tpp_engine_t` without `libtouchpadphysics-linux`, wire five hook points on your main loop (see [hardware-assist.md](hardware-assist.md) for driver architecture and `udev` rules):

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

Both `tpp_engine_t` and `tpp_assist_t` write `64`-byte `tpp_log_record_t` entries into inline `64`-entry rings, defaulting to `TPP_LOG_OFF`. `tpp_linux_device_drain_logs()` (`LinuxDevice::drain_logs_all()` in Rust) drains both rings in one call. C/C++ shells format drained records with header-only [touchpadphysics-log-fmt.h](../include/touchpadphysics-log-fmt.h); Rust shells drain `LogBatch` and format via `Display`. For rolling `.jsonl` trace dumps, `libtouchpadphysics-trace` (`touchpadphysics-trace` in Rust) provides the ring buffer and canonical `schema_version: 1` serializer so compositors only supply the trigger socket and atomic file write. See [logging-and-tracing.md](logging-and-tracing.md) for complete C11 and Rust snippets.

---

## 8. Concrete walkthrough: `cosmic-comp` and other compositors

`cosmic-comp` (Smithay) depends on `touchpadphysics-linux` and `touchpadphysics-trace` (with zero `unsafe` blocks in its touchpad module), dispatches input through its generic `State::process_input_event<B: InputBackend>` method, and runs alongside `libinput`. Adding `libtouchpadphysics` takes one module plus four small hooks:

1. **Claim touchpads (`src/backend/kms/mod.rs` inside `init_libinput`):**
   ```rust
   if let InputEvent::DeviceAdded { device } = &mut event {
       if state.attach_tpp_device(device) {
           return; // claimed under COSMIC_TOUCHPAD_ENGINE=tpp; muted libinput handle stays off the seat
       }
   }
   ```
   Store the claimed `input::Device` inside your touchpad device state (not in `kms.input_devices`) so reloading COSMIC Settings in `src/config/mod.rs::update_input()` updates `LinuxDevice::set_config()` without needing a skip guard to stop `libinput` from unmuting it. Use `touchpadphysics_linux::sysname_is_external_bus()` when tracking external mice for `DisabledOnExternalMouse`. Mute with `SendEventsMode::DISABLED` before opening the devnode via `SessionFd::open()` and passing it into `LinuxDevice::new(session_fd, &sysname, opts, Some(cfg))`, which enforces `CLOCK_MONOTONIC`, wires hardware assist, and owns `SessionFd` drop order. Remove any prior `calloop` token for that `sysname` if `libinput.resume()` re-emits `DeviceAdded` after a VT switch.

2. **Tick once per VBlank right before `send_frames` (`src/backend/kms/surface/mod.rs`):**
   Extend `SurfaceCommand::SendFrames` to include `present_time: Time<Monotonic>` from `surface_thread`'s `self.timings`. Because `SurfaceThreadState` sends `SendFrames` twice per refresh with the same `sequence` (after `redraw()` and again on `on_vblank()`), `tick_touchpad_physics_for_output()` deduplicates by `sequence` and updates `LinuxDevice::set_refresh_period()` when the active output refresh rate changes:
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
   * Implementing Smithay's `InputBackend` inside `cosmic-comp` keeps `touchpadphysics-linux` decoupled from pinned Smithay versions while reusing existing pointer, button, axis, swipe, pinch, and hold handlers unchanged.
   * `PointerAxisEvent::source()` returns `AxisSource::Finger`. Separate `Event::Scroll` and `Event::ScrollStop` events dispatch in exact emitted order, and `Event::ScrollStop` checks `suppress_client_fling` directly to emit the cancelled 2-finger hold flow in Section 4.
   * Dispatch touchpad events under `InputBackendId::Normal` so `Super + touchpad drag` and `Super + scroll zoom` clear the keyboard's `Super`-shortcut queue cleanly.
   * `InputEvent::Keyboard` maps held modifiers onto `PhysicsFlags` (`Ctrl | Alt | Super` sets `MOMENTUM_BRAKE`, excluding `Shift`), updates `LinuxDevice::set_physics_flags()` synchronously, and defers Wayland dispatch via `event_loop_handle.insert_idle(...)` alongside `SeatHandler::focus_changed` to avoid deadlocking Smithay's non-reentrant `KeyboardInternal` mutex.
   * Pointer-focus tracking runs at the top of both `handle_tpp_device_readable()` and `tick_touchpad_physics_for_output()`, keeping a cheap `ObjectId` fast path when the hovered surface is unchanged and calling `LinuxDevice::notify_pointer_focus()` on transitions (`PointerFocusTarget::X11Surface` supplies X11 `class` and `instance`; `PointerFocusTarget::WlSurface` supplies `SO_PEERCRED` PID and `app_id`). Set `COSMIC_TOUCHPAD_COMPAT=0` to disable client scroll compatibility for A/B comparison.
   * `COSMIC_TOUCHPAD_CONFIG` exposes `Config::apply_overrides()` in one call, `COSMIC_TOUCHPAD_LOG` (default `warn`) bridges drained logs onto `tracing-journald`, and `COSMIC_TOUCHPAD_TRACE` delegates rolling capture and `.jsonl` formatting to `touchpadphysics-trace::TraceRecorder` (`features = ["linux"]`) behind `$XDG_RUNTIME_DIR/cosmic-touchpad-trace.sock`.

### Mapping to other Wayland compositors

| Compositor | Device open and mute | VSync tick point | Wayland emission API |
| --- | --- | --- | --- |
| **COSMIC (`cosmic-comp` / Smithay)** | `LibSeatSession::open()` + `SendEventsMode::DISABLED` | Main-thread `SurfaceCommand::SendFrames` | `State::process_input_event<TppBackend>` into `PointerHandle` |
| **GNOME (`mutter`)** | `MetaBackendNative` / `libseat` + mute in `MetaSeatImpl` | `ClutterFrameClock` dispatch (`meta-kms`) | `ClutterEvent` (`CLUTTER_SCROLL_SOURCE_FINGER`) |
| **KDE (`kwin`)** | `Session::openRestricted()` + mute in `LibInput::Connection` | `OutputFrame` / DRM VBlank on active output | `PointerInputRedirection::processAxis(PointerAxisSource::Finger)` |
| **Sway / labwc (`wlroots`)** | `wlr_session_open_file()` + mute `wlr_libinput_get_device_handle()` | `wlr_output.events.frame` on cursor's output | `wlr_seat_pointer_notify_axis(..., WL_POINTER_AXIS_SOURCE_FINGER)` |
