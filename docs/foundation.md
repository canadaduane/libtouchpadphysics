# libtouchpadphysics foundation

`libtouchpadphysics` is a zero-syscall C11 library (`-ltouchpadphysics`, linking only `libm`) that converts raw multitouch sensor frames into smooth, rate-independent pointer motion, two-finger scrolling, inertial scroll momentum, tap-to-click, clickfinger buttons, and multi-finger gestures for Wayland compositors.

Think of it as **`libxkbcommon` for touchpads**. It opens no devices, spawns no threads, and owns no event loop. A compositor feeds raw contacts, display VSync ticks, and keyboard/focus context in, and dispatches fractional pixel deltas and gesture events directly to Wayland clients using `WL_POINTER_AXIS_SOURCE_FINGER`.

---

## 1. Where it sits in the Linux stack

Touchpad interaction divides cleanly into three layers. `libtouchpadphysics` owns hardware and ergonomic physics inside the compositor, leaving content-aware scroll behavior to toolkits:

| Layer | Owner | Responsibilities |
| --- | --- | --- |
| **Hardware & ergonomic physics** | `libtouchpadphysics` (FSMs 1 to 4) | Palm and edge rejection, tap-to-click, tap-and-drag, 1/2/3-finger arbitration, pointer acceleration curve, scroll start threshold, direction-reversal wobble damping, and scroll speed scaling. |
| **VSync pacing, focus-safe momentum, transport** | Wayland compositor hosting `libtouchpadphysics` (resampler + FSM 5) | Display VBlank resampling, global modifier (`Ctrl`/`Alt`/`Super`) and focus-change cancellation, stopping momentum on finger touch-down, and `WL_POINTER_AXIS_SOURCE_FINGER` delivery. |
| **Content-aware scroll physics** | Toolkit / browser (GTK, Qt, Iced, Gecko, Blink, GPUI) | Elastic rubber-banding at document edges, nested scroll container chaining, CSS `scroll-snap`, widget-specific gestures. |

Only the compositor has simultaneous access to raw `evdev` contacts (via `logind`/`seatd`), the DRM VBlank clock, active window focus, global keyboard modifiers, and `WL_POINTER_AXIS_SOURCE_FINGER`. For the detailed architectural argument, empirical `uinput` findings, and why the core is C11, see [rationale.md](rationale.md). For plain-English definitions of touchpad physics terms used below, see [glossary.md](glossary.md).

### Repository and module layout

```text
libtouchpadphysics/
  include/
    touchpadphysics.h             # Pure C11 core API (zero syscalls, zero I/O, -lm only)
    touchpadphysics-evdev.h       # Pure C11 evdev ABS_MT_* slot decoder (zero syscalls, OS-independent)
    touchpadphysics-evdev-linux.h # Header-only static inline Linux ioctl capability gather helper
  src/
    physics_model.c               # FSMs 1-5 and continuous-time math
    resampler.c                   # VSync lookback contact resampler
    tap_click.c                   # 1/2/3-finger tap-to-click and clickfinger routing
    engine.c                      # Public tpp_engine orchestration
    evdev_decoder.c               # Pure input_event -> tpp_contact_t decoder (no <sys/ioctl.h>)
  bindings/
    rust/
      touchpadphysics-sys/        # Compiles bundled C11 sources via cc crate (zero system deps)
      touchpadphysics/            # Safe, Smithay-free Rust API wrapping touchpadphysics-sys
  tests/
    test_fsm_and_rates.py         # Self-contained FSM & 40-240 Hz / VRR invariance (+ optional --traces-dir)
    test_engine.py                # VSync resampling, tap/clickfinger, modifier/focus cancel, axis_stop
    test_evdev_decoder.c          # Slot tracking, Y-flip, SYN_DROPPED resync, ABI layout asserts
  docs/
    foundation.md                 # Architecture, C11 contract, compositor integration guide
    rationale.md                  # Ecosystem tradeoffs, empirical uinput evidence, language choice
    glossary.md                   # Plain-English definitions of touchpad physics and Wayland terms
```

---

## 2. How it works

### Internal physics pipeline

The library runs a lookback contact resampler ahead of five isolated state machines and a tap/clickfinger module (see [glossary.md](glossary.md) for definitions of the signal-processing and ergonomics terms):

```text
evdev SYN_REPORT (40..240 Hz, hw_t_ns)
  └─> Lookback Contact Resampler (32-slot ring, default 8.5 ms lookback)
        │  Passes finger landings, lift-offs, and finger-count changes through verbatim,
        │  and linearly interpolates steady contact motion onto the display VSync timeline.
        ▼
Display VSync tick (60..240 Hz / VRR, target_present_ns)
  ├─> FSM 1: Contact tracker (edge palm rejection, oversized palm lock, resting-thumb lockout)
  ├─> FSM 2: Mode router (IDLE / POINTER / SCROLL / 3+ GESTURE, two-finger span check)
  ├─> FSM 3: Single-finger pointer (touch-down breakout, click stability lock, landing-bloom
  │          re-anchor, ±0.1875 mm wobble cushion, smooth 3-segment acceleration curve)
  ├─> FSM 4: Two-finger active scroll (1.62 mm start threshold, edge-start wait window,
  │          ±0.1875 mm wobble cushion, slow-scroll floor, launch-speed smoothing filter)
  ├─> Tap & clickfinger FSM (1L / 2R / 3M taps, tap-and-drag, palm-safe physical clicks)
  └─> FSM 5: Inertial momentum (50 ms launch transition, tau = 0.204 s exponential coast,
             deceleration cap, <= 2 ms sub-stepped integration, touch/modifier/focus cancel)
```

Key design properties:
* **Two clocks (sensor time vs. display time):** The library uses hardware sensor timestamps (`hw_t_ns`) to calculate finger speed, touch-down wait windows, and speed smoothing, so userspace scheduling jitter cannot distort flick velocity. It uses the monotonic display clock (`t_ns`, `target_present_ns`) for VSync resampling, the short smooth recovery of cursor speed after a physical click releases (`post-click gain ramp`), and momentum coasting, so output matches the screen's actual refresh cadence.
* **Smooth three-segment acceleration curve:** Pointer movement, active scrolling, and momentum launch all use one curve built from three joined pieces (polynomial ramp for slow precision, straight tangent line for normal travel, and square-root taper at high speed) with matching slope at both joins so speed never jumps abruptly.
* **Rate independence:** All thresholds and time-based filters use physical units (`mm`, `s`, `pt`) with no frame-rate constants, keeping trajectories and scroll distances consistent across `40` to `240 Hz` sensors and `60` to `240 Hz` or VRR displays.

### Coordinates and units

* **Input positions (`x_mm`, `y_mm`):** Physical millimeters with `(0, 0)` at the **bottom-left** corner of the touchpad (`+x` right, `+y` toward the keyboard). On Linux `evdev`, invert Y: `y_mm = pad_height_mm - (raw_y - min_y) / res_y`.
* **Timestamps (`t_ns`, `hw_t_ns`, `target_present_ns`):** Nanoseconds on `CLOCK_MONOTONIC` (configure Linux `evdev` with `EVIOCSCLOCKID = CLOCK_MONOTONIC`).
* **Output deltas:** Fractional `double` Wayland logical pixels (`pt` at 1x scale):
  * `ptr_dx`, `ptr_dy`: `+x` right, `+y` down.
  * `scroll_dx`, `scroll_dy`: Wayland `wl_pointer::axis` convention (`+y` scrolls down / reveals lower content, `+x` scrolls right). Setting `natural_scroll = false` negates both scroll axes.
  * `gesture_dx_mm`, `gesture_dy_mm`: `1:1` physical centroid motion in `mm` (`+x` right, `+y` down) for 3+ finger gestures.

### The `WL_POINTER_AXIS_SOURCE_FINGER` and per-axis `axis_stop` rule

Every scroll frame emitted by `libtouchpadphysics` uses `WL_POINTER_AXIS_SOURCE_FINGER`, so Wayland toolkits and browser engines (GTK, Qt, Gecko/Firefox, Blink/Chromium, Iced, GPUI, and native Wayland terminals) all interpret `scroll_dx` and `scroll_dy` consistently as `1:1` logical pixels.

To deliver consistent inertia to clients without built-in kinetic scrolling while preventing double-coasting in toolkits that already implement it (such as Gecko/Firefox APZ and GTK4 `GtkScrolledWindow`):

1. While active fingers move, `scroll_phase` is `BEGAN`/`CHANGED` and `scroll_stop_x` / `scroll_stop_y` are `false`. The engine tracks which axes actually emitted non-zero scroll deltas during the gesture.
2. When fingers lift fast enough to launch momentum, `scroll_phase` becomes `ENDED`, `momentum_phase` becomes `BEGAN`, and **`scroll_stop_x` / `scroll_stop_y` stay `false`**.
3. On subsequent VSync ticks, `libtouchpadphysics` streams decaying `SOURCE_FINGER` deltas (`momentum_phase = CHANGED`) until speed falls below `momentum_stop_pt_s` or a cancel arrives (finger touchdown, modifier press, or focus change).
4. On the final frame (`momentum_phase = ENDED` or `CANCELLED`, or active scroll ending with no momentum), **`scroll_stop_x` and/or `scroll_stop_y` become `true` only for the axes that actually scrolled**. Because velocity has decayed near zero by the time `wl_pointer::axis_stop` arrives, Firefox and GTK4 do not double-coast, and vertical-only scrolls never emit spurious horizontal stop events.
5. `scroll_phase` and `momentum_phase` are exposed separately in `tpp_actions_t` so compositors can forward them directly if Wayland adopts an explicit `wl_pointer` momentum-phase extension in the future.

---

## 3. Public C11 contract

All ABI struct fields use fixed-width integer types (`int32_t`, `uint32_t`, `uint64_t`) so C, Rust, and Python FFI layouts stay identical across compilers.

### Core header (`<touchpadphysics.h>`)

```c
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TPP_MAX_CONTACTS 10

typedef struct tpp_engine tpp_engine_t;

typedef struct {
    double width_mm;             // Must be > 0
    double height_mm;            // Must be > 0
    uint64_t lookback_ns;        // 0 uses the default 8.5 ms interpolation delay
    bool is_buttonpad;           // True on single-switch clickpads; enables 1/2/3-finger click routing
} tpp_device_info_t;

typedef struct {
    double pointer_scale;        // Default 1.0
    double scroll_scale;         // Default 1.0
    double dwt_timeout_s;        // Quiet window after a non-modifier key press (default 0.300)
    double tap_drag_timeout_s;   // Max gap after tap lift to hold BTN_LEFT on re-touch (default 0.200)
    bool natural_scroll;         // Default true (content follows fingers); false reverses scroll axes
    bool tap_to_click;           // Default true; maps 1, 2, and 3-finger taps to left, right, and middle clicks
    bool tap_drag;               // Default true; requires tap_to_click
    bool momentum_enabled;       // Default true
    bool disable_while_typing;   // Default true; suppresses new touches while typing without interrupting active drags
} tpp_config_t;

typedef struct {
    int32_t id;                  // Unique per finger touch until lift-off
    int32_t state;               // 1=StartInRange, 2=Hover, 3=MakeTouch, 4=Touching, 5=BreakTouch
    double x_mm;                 // Distance from left edge
    double y_mm;                 // Distance from bottom edge
    double size;                 // Normalized contact area; pass 0.0 when hardware does not report size
} tpp_contact_t;

typedef enum {
    TPP_PHASE_NONE = 0,
    TPP_PHASE_MAY_BEGIN,         // Fingers landed without starting a scroll yet
    TPP_PHASE_BEGAN,
    TPP_PHASE_CHANGED,
    TPP_PHASE_ENDED,
    TPP_PHASE_CANCELLED
} tpp_phase_t;

typedef enum {
    TPP_BTN_NONE = 0,
    TPP_BTN_PRESS,
    TPP_BTN_RELEASE,
    TPP_BTN_TAP                  // Emit press followed immediately by release
} tpp_btn_action_t;

typedef struct {
    // Pointer motion in Wayland logical pixels
    double ptr_dx;
    double ptr_dy;

    // Scroll deltas in Wayland logical pixels; emit with WL_POINTER_AXIS_SOURCE_FINGER
    double scroll_dx;
    double scroll_dy;

    // Centroid motion for 3+ finger gestures (zwp_pointer_gesture_swipe_v1)
    double gesture_dx_mm;
    double gesture_dy_mm;

    // Click and tap output
    uint32_t btn_code;           // Linux input-event-codes value (BTN_LEFT, BTN_RIGHT, BTN_MIDDLE), or 0
    uint32_t btn_action;         // tpp_btn_action_t value

    // Independent scroll, momentum, and gesture phases
    uint32_t scroll_phase;       // tpp_phase_t value for active fingers
    uint32_t momentum_phase;     // tpp_phase_t value for inertial coasting
    uint32_t gesture_phase;      // tpp_phase_t value
    int32_t gesture_fingers;     // Retained on TPP_PHASE_ENDED; 0 when inactive

    // Per-axis stop flags and VSync scheduling
    bool scroll_stop_x;          // Emit wl_pointer::axis_stop(HORIZONTAL)
    bool scroll_stop_y;          // Emit wl_pointer::axis_stop(VERTICAL)
    bool momentum_caught;        // True when finger touchdown cancelled active momentum
    bool need_vsync_tick;        // Keep calling tpp_tick_vsync() on each VBlank while true
} tpp_actions_t;

// Lifecycle and configuration
void tpp_config_default(tpp_config_t *cfg);

// Returns NULL if dev is NULL or width_mm/height_mm <= 0.
// Passing cfg == NULL applies tpp_config_default().
tpp_engine_t *tpp_engine_create(const tpp_device_info_t *dev, const tpp_config_t *cfg);
void tpp_engine_destroy(tpp_engine_t *eng);
void tpp_engine_set_config(tpp_engine_t *eng, const tpp_config_t *cfg);

// Clears active contacts and momentum; call on VT switch, suspend, or SYN_DROPPED.
void tpp_engine_reset(tpp_engine_t *eng);

// Records one raw sensor frame (call on every evdev SYN_REPORT).
// Returns true while the compositor must schedule tpp_tick_vsync() on each VBlank.
// Call this before tpp_push_button() when a SYN_REPORT carries both contacts and a button event.
bool tpp_push_contacts(tpp_engine_t *eng,
                       uint64_t t_ns,
                       uint64_t hw_t_ns,
                       const tpp_contact_t *contacts,
                       int n_contacts);

// Processes a physical clickpad button press or release immediately, without waiting for VBlank.
// Flushes the latest pushed contacts so clickfinger routing sees current fingers.
void tpp_push_button(tpp_engine_t *eng,
                     uint64_t t_ns,
                     uint32_t phys_btn_code,
                     bool is_down,
                     tpp_actions_t *out);

// Updates keyboard state; holding Ctrl, Alt, or Super cancels momentum and sets stop flags in out.
void tpp_notify_keyboard(tpp_engine_t *eng,
                         uint64_t t_ns,
                         bool is_modifier,
                         bool modifiers_held,
                         tpp_actions_t *out);

// Cancels active momentum when pointer focus changes or a surface unmaps; dispatch stop flags in out.
void tpp_notify_focus_changed(tpp_engine_t *eng,
                              uint64_t t_ns,
                              tpp_actions_t *out);

// Samples buffered contacts at target_present_ns and advances momentum by one display frame.
// Call once per VBlank right before sending Wayland frame callbacks while tpp_need_vsync_tick() is true.
void tpp_tick_vsync(tpp_engine_t *eng,
                    uint64_t target_present_ns,
                    uint64_t now_ns,
                    tpp_actions_t *out);

// Returns true while contacts are buffered or momentum is coasting.
bool tpp_need_vsync_tick(const tpp_engine_t *eng);
```

### Pure `evdev` decoder (`<touchpadphysics-evdev.h>` + `<touchpadphysics-evdev-linux.h>`)

Compositors that do not already decode raw `ABS_MT_*` streams can use the companion decoder without pulling in `libevdev`:
* `<touchpadphysics-evdev.h>` (`src/evdev_decoder.c`): pure, OS-independent state machine (`tpp_evdev_decoder_feed`, `tpp_evdev_decoder_sync_slot` for `SYN_DROPPED` recovery) that handles MT slot tracking, Y-axis inversion, hover-to-touch transitions, and `MT_TOOL_PALM` detection with zero syscalls.
* `<touchpadphysics-evdev-linux.h>`: header-only `static inline int tpp_evdev_caps_from_fd(int fd, ...)` helper that reads `EVIOCGABS` / `EVIOCGBIT` / `EVIOCGPROP` from an fd the compositor opened via `logind`/`seatd`, keeping `libtouchpadphysics.so` strictly syscall-free.

---

## 4. Wayland compositor integration guide

Any Wayland compositor integrates `libtouchpadphysics` in four localized steps without patching `libinput` or modifying Wayland clients.

### Four-step recipe

1. **Claim touchpads without replacing `libinput`.** When `libinput` (or `udev`) discovers a touchpad, mute only that device inside `libinput` (`SendEventsMode::DISABLED`) and open `/dev/input/<sysname>` read-only via the compositor's existing `logind`/`seatd` session. Mice, keyboards, trackpoints, and tablets remain on `libinput`. Toggling the engine off in settings closes the `evdev` fd and re-enables `libinput` live.
2. **Feed raw `evdev` frames on the main input loop.** On `SYN_REPORT`, decode `ABS_MT_*` slots into `tpp_contact_t[]` and call `tpp_push_contacts()` (before `tpp_push_button()` when both arrive in the same `SYN_REPORT`). If `need_vsync_tick` turns `true`, schedule a frame tick on the output currently holding the pointer cursor. Physical `BTN_LEFT`/`BTN_RIGHT`/`BTN_MIDDLE` events dispatch immediately via `tpp_push_button()`.
3. **Wire two context hooks.**
   * Keyboard handler: call `tpp_notify_keyboard()` with modifier state (`Ctrl`/`Alt`/`Super`). If `out.scroll_stop_x` or `out.scroll_stop_y` is `true`, dispatch the per-axis stop event immediately so momentum never enters `Ctrl+scroll` zoom.
   * Pointer focus change / surface unmap: call `tpp_notify_focus_changed()` and emit `axis_stop` to the previous focused surface on any axis flagged `true`.
4. **Tick once per VBlank right before sending Wayland frame callbacks.** On the output containing the pointer, call `tpp_tick_vsync(target_present_ns, now_ns)` and dispatch `out` immediately before sending `wl_surface::frame` callbacks to clients. Clients receive one resampled `wl_pointer::frame` in the same socket flush as their frame callback, eliminating compositor boundary races across 60 Hz, 144 Hz, and VRR. Add a fallback timer at the output's refresh period in case DPMS or mirroring suppresses frame callbacks.

### Concrete walkthrough: `cosmic-comp` (Smithay)

`cosmic-comp` dispatches all input through a generic `InputBackend` method (`State::process_input_event<B: InputBackend>` in `src/input/mod.rs`) and already runs a second backend (`EiInput` in `src/libei.rs`) alongside `libinput`. Integration requires one new module plus four small hooks:

1. **Device claim (`src/backend/kms/mod.rs` inside `init_libinput`):**
   ```rust
   if let InputEvent::DeviceAdded { device } = &mut event {
       if device.config_tap_finger_count() > 0 && state.common.config.use_touchpad_physics() {
           let _ = device.config_send_events_set_mode(SendEventsMode::DISABLED);
           let devnode = Path::new("/dev/input").join(device.sysname());
           state.attach_tpp_device(&devnode, &device); // opens via LibSeatSession::open()
           return; // do not register the muted libinput device on the seat
       }
   }
   ```
   Guard `src/config/input_config.rs::update_device()` so reloading COSMIC Settings updates `tpp_engine_set_config()` instead of unmuting the `libinput` handle. Cleanly detach the `calloop` source and close the fd on `InputEvent::DeviceRemoved`, and on `pause_session()` / `resume_session()` call `tpp_engine_reset()` and reopen the `evdev` fd alongside `libinput.resume()`.

2. **VSync tick right before `send_frames` (`src/backend/kms/surface/mod.rs`):**
   `cosmic-comp` renders on per-output threads and sends `SurfaceCommand::SendFrames` back to the main `calloop` thread right before flushing `wl_surface::frame` callbacks. Extending `SendFrames` to include `present_time: Time<Monotonic>` from `surface_thread`'s `self.timings` gives the main thread the real presentation timestamp:
   ```rust
   Event::Msg(SurfaceCommand::SendFrames { sequence, present_time }) => {
       if output_clone.mirroring().is_some() {
           return;
       }
       if state.active_pointer_output().as_ref() == Some(&output_clone) {
           state.tick_touchpad_physics(&output_clone, present_time); // emits InputEvent<TppBackend> if need_vsync_tick
       }
       state.common.send_frames(&output_clone, Some(sequence));
   }
   ```

3. **Dispatch via `InputEvent<TppBackend>` (`src/backend/kms/touchpad_physics.rs` and `src/input/mod.rs`):**
   Implementing Smithay's `InputBackend` for `TppBackend` directly inside `cosmic-comp` keeps `touchpadphysics` decoupled from pinned Smithay revisions while letting `cosmic-comp`'s existing `PointerMotion`, `PointerButton`, `PointerAxis`, and `GestureSwipe*` handlers run unchanged:
   * `PointerAxisEvent::source()` returns `AxisSource::Finger`.
   * `PointerAxisEvent::amount(Axis::Horizontal)` returns `Some(scroll_dx)` when non-zero, `Some(0.0)` when `scroll_stop_x == true` (which `src/input/mod.rs` already maps to `frame.stop(Axis::Horizontal)`), and `None` otherwise (and symmetrically for `Axis::Vertical` and `scroll_stop_y`).
   * `src/input/mod.rs`'s `InputEvent::Keyboard` and pointer focus updates call `tpp_notify_keyboard()` and `tpp_notify_focus_changed()`.

### Mapping to other Wayland compositors

| Compositor | Device open / mute | VSync tick point | Wayland emission API |
| --- | --- | --- | --- |
| **COSMIC (`cosmic-comp` / Smithay)** | `LibSeatSession::open()` + `SendEventsMode::DISABLED` | Main-thread `SurfaceCommand::SendFrames` | `State::process_input_event<TppBackend>` into `PointerHandle` |
| **GNOME (`mutter`)** | `MetaBackendNative` / `libseat` + mute in `MetaSeatImpl` | `ClutterFrameClock` dispatch (`meta-kms`) | `ClutterEvent` (`CLUTTER_SCROLL_SOURCE_FINGER`) |
| **KDE (`kwin`)** | `Session::openRestricted()` + mute in `LibInput::Connection` | `OutputFrame` / DRM VBlank on active output | `PointerInputRedirection::processAxis(PointerAxisSource::Finger)` |
| **Sway / labwc (`wlroots`)** | `wlr_session_open_file()` + mute `wlr_libinput_get_device_handle()` | `wlr_output.events.frame` on cursor's output | `wlr_seat_pointer_notify_axis(..., WL_POINTER_AXIS_SOURCE_FINGER)` |

---

## 5. Origin and empirical basis

The physics model and default parameters in `libtouchpadphysics` originate from `touchpad-quest` (part of [linuxtouchpad.org](https://linuxtouchpad.org)), a clean-room black-box study of an Apple Silicon Force Touch trackpad. No proprietary source code or binaries were inspected or used.

Across 52 synchronized telemetry sessions pairing raw physical millimeter finger coordinates and hardware timestamps against native macOS pointer and scroll output, the resulting model achieved:
* **Pointer fidelity:** `3.30 pt` RMSE and `+0.12%` / `+0.17%` aggregate scale across 441 single-finger strokes spanning slow micro-positioning, ballistic sweeps, click-and-drag, and fingertip landing flatten/shift ([fingertip landing bloom](glossary.md#touchpad-ergonomics-and-state-machines)).
* **Scroll and momentum fidelity:** `0.9991x` active scroll, `0.9941x` momentum coast, and `0.9959x` combined scroll distance (`4.00%` RMSE across 30 two-finger drag and flick sessions).
* **Multi-rate invariance:** `1.0000x` momentum launch invariance across synthetic `40` to `240 Hz` sensors, and `< 0.28%` distance drift across `60, 90, 120, 144, 240 Hz` and VRR displays.

---

## 6. Known tradeoffs and boundaries

* **Overscroll rubber-banding during OS momentum.** Holding `wl_pointer::axis_stop` until momentum ends prevents double-coasting on today's Wayland, but while OS momentum coasts into a document edge, GTK4 and Firefox treat incoming deltas as fingers still touching rather than inertia bouncing back. `tpp_actions_t` already separates `scroll_phase` and `momentum_phase` so compositors can forward an explicit `momentum_phase` event if Wayland adopts one later.
* **Multi-monitor mixed refresh rates.** When the pointer crosses between displays at different refresh rates (such as `60 Hz` and `144 Hz` / VRR), the compositor ticks `tpp_tick_vsync()` from whichever output currently holds the pointer. Because both the resampler and the sub-stepped midpoint momentum integrator are continuous-time, changing tick rates mid-session preserves scroll distance within `0.28%`.
* **2-finger pinch parity.** The initial core emits 3/4-finger swipe centroid deltas (`gesture_dx_mm`, `gesture_dy_mm`), and will add 2-finger pinch scale and rotation (`zwp_pointer_gesture_pinch_v1`) for full `libinput` gesture parity.
* **Touchpads without contact-size telemetry.** Many I2C touchpads omit `ABS_MT_TOUCH_MAJOR` and `ABS_MT_PRESSURE`. The core runs cleanly with `contact.size == 0.0` (relying on edge zones, pair span guards, and velocity rules), and uses normalized contact sizes automatically when hardware provides them.
