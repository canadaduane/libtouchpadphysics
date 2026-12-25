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
    touchpadphysics-tuning.h      # Advanced per-FSM physics tuning structs and validation API
    touchpadphysics-evdev.h       # Pure C11 evdev ABS_MT_* slot decoder (zero syscalls, OS-independent)
    touchpadphysics-evdev-linux.h # Header-only static inline Linux ioctl capability, sync, and monotonic-clock helpers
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
    tpp_test.h                    # Minimal dependency-free C11 test macros and contact helper
    test_evdev_decoder.c          # Slot tracking, Y-flip, SYN_DROPPED resync, ABI layout asserts
    test_physics_model.c          # FSMs 1-5 unit tests and synthetic 40-240 Hz / VRR invariance
    test_resampler.c              # VSync lookback resampling, ring recovery, max_out, zero/same-ts transitions
    test_tap_click.c              # Standalone 5-state tap/drag FSM, timeout boundary, clickfinger, multi-button
    test_engine.c                 # VSync resampling, tap/tap-drag, DWT, modifier/focus cancel, axis_stop
    check_zero_syscalls.py        # Verifies libtouchpadphysics.so has zero OS syscalls and only tpp_* exports
  tools/
    replay_traces.py              # Optional recorded macOS JSONL trace replay (-Dtrace_replay=true)
  meson.build                     # Primary build, pkg-config metadata, and test suite
  meson_options.txt               # Opt-in build options (-Dtrace_replay)
  Makefile                        # Minimal fallback bare-C build
  docs/
    foundation.md                 # Architecture, C11 contract, compositor integration guide
    rationale.md                  # Ecosystem tradeoffs, empirical uinput evidence, language choice
    glossary.md                   # Plain-English definitions of touchpad physics and Wayland terms
    engineering-practices.md      # Engineering principles, design patterns, and API hygiene rules
```

---

## 2. How it works

### Internal physics pipeline

The library runs a lookback contact resampler ahead of five isolated state machines and a tap/clickfinger module (see [glossary.md](glossary.md) for definitions of the signal-processing and ergonomics terms):

```text
evdev SYN_REPORT (40..240 Hz, ev_time_ns)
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
* **Two clocks (sensor time vs. display time):** The library uses `hw_t_ns` to calculate finger speed, touch-down wait windows, and speed smoothing, so userspace scheduling jitter cannot distort flick velocity. Platforms with a dedicated monotonic hardware sensor clock (such as macOS traces) pass that clock for `hw_t_ns`. Linux `evdev` callers pass the kernel `CLOCK_MONOTONIC` timestamp `ev_time_ns` (recorded at interrupt time, avoiding userspace read-loop jitter) for both `t_ns` and `hw_t_ns`. The library uses the monotonic display clock (`t_ns`, `target_present_ns`) for VSync resampling, the short smooth recovery of cursor speed after a physical click releases (`post-click gain ramp`), and momentum coasting, so output matches the screen's actual refresh cadence.
* **Smooth three-segment acceleration curve:** Pointer movement, active scrolling, and momentum launch all use one curve built from three joined pieces (polynomial ramp for slow precision, straight tangent line for normal travel, and square-root taper at high speed) with matching slope at both joins so speed never jumps abruptly.
* **Rate independence:** All thresholds and time-based filters use physical units (`mm`, `s`, `pt`) with no frame-rate constants, keeping trajectories and scroll distances consistent across `40` to `240 Hz` sensors and `60` to `240 Hz` or VRR displays.

### Coordinates and units

* **Input positions (`x_mm`, `y_mm`):** Physical millimeters with `(0, 0)` at the **bottom-left** corner of the touchpad (`+x` right, `+y` toward the keyboard). On Linux `evdev`, invert Y: `y_mm = pad_height_mm - (raw_y - min_y) / res_y`.
* **Timestamps (`t_ns`, `hw_t_ns`, `target_present_ns`):** Nanoseconds on `CLOCK_MONOTONIC` (configure Linux `evdev` with `EVIOCSCLOCKID = CLOCK_MONOTONIC`).
* **Output deltas (in `tpp_event_t` payloads):** Fractional `double` Wayland logical pixels (`pt` at 1x scale):
  * `pointer_motion.dx`, `pointer_motion.dy`: `+x` right, `+y` down.
  * `scroll.dx`, `scroll.dy`: Wayland `wl_pointer::axis` convention (`+y` scrolls down / reveals lower content, `+x` scrolls right). Setting `natural_scroll = false` negates both scroll axes.
  * `gesture_swipe_update.dx_mm`, `gesture_swipe_update.dy_mm`: `1:1` physical centroid motion in `mm` (`+x` right, `+y` down) for 3+ finger gestures.

### The `WL_POINTER_AXIS_SOURCE_FINGER` and per-axis `axis_stop` rule

Every `TPP_EVENT_SCROLL` emitted by `libtouchpadphysics` uses `WL_POINTER_AXIS_SOURCE_FINGER`, so Wayland toolkits and browser engines (GTK, Qt, Gecko/Firefox, Blink/Chromium, Iced, GPUI, and native Wayland terminals) all interpret `scroll.dx` and `scroll.dy` consistently as `1:1` logical pixels.

To deliver consistent inertia to clients without built-in kinetic scrolling while preventing double-coasting in toolkits that already implement it (such as Gecko/Firefox APZ and GTK4 `GtkScrolledWindow`):

1. While active fingers move, `TPP_EVENT_SCROLL` carries `scroll_phase` = `BEGAN`/`CHANGED` and no `TPP_EVENT_SCROLL_STOP` is emitted. The engine tracks which axes actually emitted non-zero scroll deltas during the gesture.
2. When fingers lift fast enough to launch momentum, `scroll_phase` transitions to `ENDED`, `momentum_phase` becomes `BEGAN`, and **no `TPP_EVENT_SCROLL_STOP` is emitted yet**.
3. On subsequent VSync ticks, `libtouchpadphysics` streams decaying `SOURCE_FINGER` `TPP_EVENT_SCROLL` deltas (`momentum_phase = CHANGED`) until speed falls below `momentum_stop_pt_s` or a cancel arrives (finger touchdown, modifier press, focus change, config disable, or engine reset).
4. On the final frame (`momentum_phase = ENDED`, or active scroll ending with no momentum, or a cancel), the engine emits `TPP_EVENT_SCROLL_STOP` carrying `reason` (`TPP_SCROLL_STOP_NATURAL`, `TPP_SCROLL_STOP_TOUCH_CAUGHT`, or `TPP_SCROLL_STOP_CANCELLED`) and `horizontal`/`vertical` flags set **only for the axes that actually scrolled**. When a final momentum frame carries a non-zero partial delta, `TPP_EVENT_SCROLL` always precedes `TPP_EVENT_SCROLL_STOP` in `tpp_event_batch_t`, so a single sequential dispatch loop naturally emits the delta before `wl_pointer::axis_stop`. Because velocity has decayed near zero by the time `axis_stop` arrives on a natural stop, Firefox and GTK4 do not double-coast, and vertical-only scrolls never emit spurious horizontal stop events.
5. When momentum stops at high velocity (such as two-finger braking mid-glide, pressing `Ctrl`, changing focus, or lifting below `momentum_min_raw_mm_s`), sending `wl_pointer::axis_stop` alone causes clients with rolling velocity trackers (Firefox APZ and GTK4) to interpret the stop as a fast finger lift-off and launch their own kinetic fling. Following `axis_stop` with a cancelled `zwp_pointer_gesture_hold_v1` (`begin` + `end(cancelled = true)`) aborts that toolkit fling on unmodified Firefox and GTK4 today; see Section 6 for the trade-offs.
6. `scroll_phase` and `momentum_phase` are exposed separately on `tpp_event_scroll_t` so compositors can forward them directly if Wayland adopts an explicit `wl_pointer` momentum-phase extension in the future.

---

## 3. Public C11 contract

All ABI struct fields use fixed-width integer types (`int32_t`, `uint32_t`, `uint64_t`) so C, Rust, and Python FFI layouts stay identical across compilers.

### Core header (`<touchpadphysics.h>`)

```c
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TPP_VERSION_MAJOR 0
#define TPP_VERSION_MINOR 1
#define TPP_VERSION_PATCH 0

#define TPP_MAX_CONTACTS 10
#define TPP_MAX_EVENTS 16

typedef struct tpp_engine tpp_engine_t;

// Zero-initialize (= {0}) before setting width_mm and height_mm for forward compatibility.
typedef struct {
    double width_mm;             // Must be > 0
    double height_mm;            // Must be > 0
    uint64_t lookback_ns;        // 0 uses the default 8.5 ms interpolation delay
    bool is_buttonpad;           // True on single-switch clickpads; enables 1/2/3-finger click routing
} tpp_device_info_t;

typedef struct {
    double pointer_scale;        // Default 1.0; must be finite and > 0.0
    double scroll_scale;         // Default 1.0; must be finite and > 0.0
    double dwt_timeout_s;        // Quiet window after a non-modifier key press (default 0.300; finite >= 0.0, 0.0 disables)
    double tap_drag_timeout_s;   // Max gap after tap lift to hold BTN_LEFT on re-touch (default 0.200; finite >= 0.0, 0.0 disables)
    bool natural_scroll;         // Default true (content follows fingers); false reverses scroll axes
    bool tap_to_click;           // Default true; maps 1, 2, and 3-finger taps to left, right, and middle clicks
    bool tap_drag;               // Default true; requires tap_to_click
    bool momentum_enabled;       // Default true
    bool disable_while_typing;   // Default true; suppresses new touches while typing without interrupting active drags
} tpp_config_t;

typedef enum {
    TPP_CONTACT_NOT_TOUCHING = 0,
    TPP_CONTACT_START_IN_RANGE = 1,
    TPP_CONTACT_HOVER = 2,
    TPP_CONTACT_MAKE_TOUCH = 3,
    TPP_CONTACT_TOUCHING = 4,
    TPP_CONTACT_BREAK_TOUCH = 5
} tpp_contact_state_t;

typedef struct {
    int32_t id;                  // Unique per finger touch until lift-off
    int32_t state;               // tpp_contact_state_t value; emit MAKE_TOUCH on first touch frame, then TOUCHING
    double x_mm;                 // Distance from left edge
    double y_mm;                 // Distance from bottom edge
    double size;                 // Normalized contact area; pass 0.0 when hardware does not report size
} tpp_contact_t;

typedef enum {
    TPP_PHASE_NONE = 0,
    TPP_PHASE_BEGAN = 1,
    TPP_PHASE_CHANGED = 2,
    TPP_PHASE_ENDED = 3
} tpp_phase_t;

typedef enum {
    TPP_EVENT_NONE = 0,
    TPP_EVENT_POINTER_MOTION = 1,
    TPP_EVENT_BUTTON = 2,
    TPP_EVENT_SCROLL = 3,
    TPP_EVENT_SCROLL_STOP = 4,
    TPP_EVENT_GESTURE_SWIPE_BEGIN = 5,
    TPP_EVENT_GESTURE_SWIPE_UPDATE = 6,
    TPP_EVENT_GESTURE_SWIPE_END = 7
} tpp_event_type_t;

typedef enum {
    TPP_SCROLL_STOP_NATURAL = 0,      // Lift below launch threshold or momentum decayed to rest
    TPP_SCROLL_STOP_TOUCH_CAUGHT = 1, // Finger touchdown stopped active momentum
    TPP_SCROLL_STOP_CANCELLED = 2     // Modifier press, focus change, config disable, or engine reset
} tpp_scroll_stop_reason_t;

typedef enum {
    TPP_MOD_NONE  = 0,
    TPP_MOD_CTRL  = 1U << 0,
    TPP_MOD_ALT   = 1U << 1,
    TPP_MOD_SUPER = 1U << 2,
    TPP_MOD_SHIFT = 1U << 3
} tpp_modifier_t;

typedef struct { double dx; double dy; } tpp_event_pointer_motion_t;
typedef struct { uint32_t code; bool pressed; } tpp_event_button_t;
typedef struct { double dx; double dy; uint32_t scroll_phase; uint32_t momentum_phase; } tpp_event_scroll_t;
typedef struct { uint32_t reason; bool horizontal; bool vertical; } tpp_event_scroll_stop_t;
typedef struct { int32_t fingers; } tpp_event_gesture_swipe_begin_t;
typedef struct { double dx_mm; double dy_mm; int32_t fingers; } tpp_event_gesture_swipe_update_t;
typedef struct { int32_t fingers; bool cancelled; } tpp_event_gesture_swipe_end_t;

typedef union {
    tpp_event_pointer_motion_t pointer_motion;
    tpp_event_button_t button;
    tpp_event_scroll_t scroll;
    tpp_event_scroll_stop_t scroll_stop;
    tpp_event_gesture_swipe_begin_t gesture_swipe_begin;
    tpp_event_gesture_swipe_update_t gesture_swipe_update;
    tpp_event_gesture_swipe_end_t gesture_swipe_end;
} tpp_event_data_t;

typedef struct {
    uint32_t type;               // tpp_event_type_t
    uint32_t reserved;           // Always 0
    tpp_event_data_t data;
} tpp_event_t;                   // 32 bytes

typedef struct {
    uint32_t count;              // Populated entries in events[0..count-1]
    bool overflow;               // True if more than TPP_MAX_EVENTS occurred in one call
    bool need_vsync_tick;        // Keep calling tpp_tick_vsync() on each VBlank while true
    uint16_t reserved;           // Always 0; aligns events to offset 8
    tpp_event_t events[TPP_MAX_EVENTS];
} tpp_event_batch_t;             // 520 bytes

// Lifecycle and configuration (all mutating functions accept out == NULL and return need_vsync_tick,
// except tpp_engine_reset(), which returns void and sets out->need_vsync_tick = false when out != NULL).
void tpp_config_default(tpp_config_t *cfg);
bool tpp_config_validate(const tpp_config_t *cfg);

// Returns NULL if dev is NULL, width_mm/height_mm <= 0 (or non-finite), or non-NULL cfg fails tpp_config_validate().
// Passing cfg == NULL applies tpp_config_default().
tpp_engine_t *tpp_engine_create(const tpp_device_info_t *dev, const tpp_config_t *cfg);
void tpp_engine_destroy(tpp_engine_t *eng);

// Ignores NULL or invalid cfg (keeping the prior valid config); emits cleanup events into out if needed.
bool tpp_engine_set_config(tpp_engine_t *eng, const tpp_config_t *cfg, tpp_event_batch_t *out);

// Clears active contacts and momentum; emits cleanup release/stop/end events into out.
// Call on VT switch, suspend, or SYN_DROPPED.
void tpp_engine_reset(tpp_engine_t *eng, tpp_event_batch_t *out);

// Records one raw sensor frame (call on every evdev SYN_REPORT).
// Returns true while the compositor must schedule tpp_tick_vsync() on each VBlank.
// Call this before tpp_push_button() when a SYN_REPORT carries both contacts and a button event.
bool tpp_push_contacts(tpp_engine_t *eng,
                       uint64_t t_ns,
                       uint64_t hw_t_ns,
                       const tpp_contact_t *contacts,
                       int32_t n_contacts);

// Processes a physical clickpad button press or release immediately, without waiting for VBlank.
// Flushes the latest pushed contacts so clickfinger routing sees current fingers.
bool tpp_push_button(tpp_engine_t *eng,
                     uint64_t t_ns,
                     uint32_t phys_btn_code,
                     bool pressed,
                     tpp_event_batch_t *out);

// Records a non-modifier key press to arm disable-while-typing (DWT) for dwt_timeout_s. Emits no events.
void tpp_notify_typing_activity(tpp_engine_t *eng, uint64_t t_ns);

// Updates held keyboard modifiers (tpp_modifier_t bitmask); holding Ctrl, Alt, or Super cancels
// momentum and emits SCROLL_STOP(CANCELLED). Shift does not cancel momentum.
bool tpp_set_modifiers(tpp_engine_t *eng,
                       uint32_t modifiers,
                       tpp_event_batch_t *out);

// Cancels active momentum when pointer focus changes or a surface unmaps; emits SCROLL_STOP(CANCELLED).
bool tpp_notify_focus_changed(tpp_engine_t *eng,
                              tpp_event_batch_t *out);

// Samples buffered contacts at target_present_ns and advances momentum by one display frame.
// Call once per VBlank right before sending Wayland frame callbacks while tpp_need_vsync_tick() is true.
bool tpp_tick_vsync(tpp_engine_t *eng,
                    uint64_t target_present_ns,
                    uint64_t now_ns,
                    tpp_event_batch_t *out);

// Returns true while contacts are buffered or momentum is coasting.
bool tpp_need_vsync_tick(const tpp_engine_t *eng);
```

### Advanced physics tuning (`<touchpadphysics-tuning.h>`)

Callers that tune low-level physics parameters or run conformance checks can include `<touchpadphysics-tuning.h>`, which defines `tpp_curve_t`, the four per-FSM parameter sub-structs (`tpp_palm_params_t`, `tpp_pointer_params_t`, `tpp_scroll_params_t`, `tpp_momentum_params_t`), `tpp_params_t`, and explicit `sizeof`-checked, validated accessors:
* `bool tpp_params_default(tpp_params_t *params, size_t params_size)`
* `bool tpp_params_validate(const tpp_params_t *params)`
* `bool tpp_engine_get_params(const tpp_engine_t *eng, tpp_params_t *out, size_t out_size)`
* `bool tpp_engine_set_params(tpp_engine_t *eng, const tpp_params_t *params, size_t params_size)`

Device geometry (`width_mm`, `height_mm`) and `natural_scroll` stay owned by `tpp_device_info_t` and `tpp_config_t`, so applying tuned or default `tpp_params_t` never overwrites them.

### Pure `evdev` decoder (`<touchpadphysics-evdev.h>` + `<touchpadphysics-evdev-linux.h>`)

Compositors that do not already decode raw `ABS_MT_*` streams can use the companion decoder without pulling in `libevdev`:
* `<touchpadphysics-evdev.h>` (`src/evdev_decoder.c`): pure, OS-independent state machine (`tpp_evdev_decoder_create`, `tpp_evdev_decoder_feed`, `tpp_evdev_decoder_sync_slot`, `tpp_evdev_decoder_set_current_slot`, `tpp_evdev_caps_to_device_info`) that handles MT slot tracking, Y-axis inversion, hover-to-touch transitions, and `MT_TOOL_PALM` detection with zero syscalls. `tpp_evdev_frame_t` reports `ev_time_ns` on `CLOCK_MONOTONIC` (without decoding `EV_MSC` / `MSC_TIMESTAMP`), which callers pass for both `t_ns` and `hw_t_ns` in `tpp_push_contacts()`. Passing the resolved `tpp_device_info_t` to `tpp_evdev_decoder_create(&caps, &dev)` keeps decoder coordinate scaling synchronized with `tpp_engine_create(&dev, &cfg)` when applying `libinput_device_get_size()` overrides; passing `dev == NULL` derives dimensions from `caps`.
* `<touchpadphysics-evdev-linux.h>`: header-only `static inline` helpers (`tpp_evdev_caps_from_fd`, `tpp_evdev_sync_from_fd`, `tpp_evdev_set_monotonic_clock`) that read `EVIOCGABS` / `EVIOCGBIT` / `EVIOCGPROP` / `EVIOCGMTSLOTS` and set `CLOCK_MONOTONIC` on an fd the compositor opened via `logind`/`seatd`, keeping `libtouchpadphysics.so` strictly syscall-free.

---

## 4. Wayland compositor integration guide

Any Wayland compositor integrates `libtouchpadphysics` in four localized steps without patching `libinput` or modifying Wayland clients.

### Four-step recipe

1. **Claim touchpads without replacing `libinput`.** When `libinput` (or `udev`) discovers a touchpad, read `libinput_device_get_size()` if applying `libinput` size quirks, then mute that device inside `libinput` (`SendEventsMode::DISABLED`) **before** calling `logind`/`seatd` `open()` on `/dev/input/<sysname>`. `systemd-logind`'s `TakeDevice(major, minor)` allows only one active handle per session, so `libinput` must close its fd via `close_restricted()` before the compositor opens the same devnode; if opening or probing fails, re-enable `SendEventsMode::ENABLED` to fall back to `libinput`. Pass the single resolved `tpp_device_info_t` (with any `libinput_device_get_size()` override applied) to both `tpp_evdev_decoder_create(&caps, &dev)` and `tpp_engine_create(&dev, &cfg)` so decoder coordinates and engine geometry stay synchronized. Mice, keyboards, trackpoints, and tablets remain on `libinput`.
2. **Feed raw `evdev` frames on the main input loop.** On `SYN_REPORT`, decode `ABS_MT_*` slots into `tpp_contact_t[]` and call `tpp_push_contacts()` (before `tpp_push_button()` when both arrive in the same `SYN_REPORT`). If `need_vsync_tick` turns `true`, schedule a frame tick on the output currently holding the pointer cursor. Physical `BTN_LEFT`/`BTN_RIGHT`/`BTN_MIDDLE` events dispatch immediately via `tpp_push_button()`.
3. **Wire keyboard and focus context hooks (and avoid re-entrant lock dispatch).**
   * Non-modifier key press: call `tpp_notify_typing_activity(eng, t_ns)` to arm disable-while-typing (DWT); this emits no events and needs no deferred dispatch.
   * Modifier state change: call `tpp_set_modifiers(eng, modifiers, out)` with the held `tpp_modifier_t` bitmask (`TPP_MOD_CTRL`, `TPP_MOD_ALT`, `TPP_MOD_SUPER`, `TPP_MOD_SHIFT`). Holding `Ctrl`, `Alt`, or `Super` cancels active momentum and emits `TPP_EVENT_SCROLL_STOP` (`TPP_SCROLL_STOP_CANCELLED`), while `Shift` leaves momentum intact for `Shift+scroll`. If `out` is non-empty, schedule dispatch so momentum never enters `Ctrl+scroll` zoom.
   * Pointer/keyboard focus change or surface unmap: call `tpp_notify_focus_changed(eng, out)` synchronously to cancel C engine momentum, then defer Wayland `axis_stop` dispatch to the next event-loop turn (for example an idle callback) so the hook never re-enters compositor pointer dispatch while seat or keyboard locks are held.
4. **Tick once per VBlank right before sending Wayland frame callbacks.** On the output containing the pointer, call `tpp_tick_vsync(target_present_ns, now_ns)` and dispatch `out` immediately before sending `wl_surface::frame` callbacks to clients. Clients receive one resampled `wl_pointer::frame` in the same socket flush as their frame callback, eliminating compositor boundary races across 60 Hz, 144 Hz, and VRR. Add a fallback timer at the output's refresh period in case DPMS or mirroring suppresses frame callbacks.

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
   Guard `src/config/mod.rs::update_input()` so reloading COSMIC Settings updates `Engine::set_config()` instead of unmuting the `libinput` handle. Mute via `SendEventsMode::DISABLED` before calling `LibSeatSession::open()`, close the fd via `LibSeatSession::close()` on `InputEvent::DeviceRemoved` or `pause_session()`, and remove any prior `calloop` token for that `sysname` if `libinput.resume()` re-emits `DeviceAdded` on VT switch.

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
   Implementing Smithay's `InputBackend` for `TppBackend` directly inside `cosmic-comp` keeps `touchpadphysics` decoupled from pinned Smithay revisions while letting `cosmic-comp`'s existing `PointerMotion`, `PointerButton`, `PointerAxis`, `GestureSwipe*`, and `GestureHold*` handlers run unchanged:
   * `dispatch_tpp_events()` iterates `for ev in batch` and matches each `touchpadphysics::Event` in order, requiring no shadow `gesture_active` flag because the engine guarantees strict `GestureSwipeBegin` / `GestureSwipeEnd` pairing (including on `reset()`).
   * `PointerAxisEvent::source()` returns `AxisSource::Finger`. Because `Event::Scroll` and `Event::ScrollStop` are distinct ordered events, non-zero scroll deltas and Smithay's `Some(0.0)` `axis_stop` sentinel naturally dispatch as separate `PointerAxis` events in the exact order emitted.
   * Each `Event::ScrollStop` is followed by `GestureHoldBegin` + `GestureHoldEnd(cancelled = true)` (`zwp_pointer_gesture_hold_v1`) so Firefox APZ and GTK4 abort toolkit flings when braking mid-glide.
   * `InputEvent::Keyboard`, pointer focus crossings, and `SeatHandler::focus_changed` cancel momentum synchronously in the C engine and defer `dispatch_tpp_events()` via `event_loop_handle.insert_idle(...)`, avoiding a self-deadlock on Smithay's non-reentrant `KeyboardInternal` mutex held during `SeatHandler::focus_changed`.
   * Cleanup batches returned by `set_config()` and `reset()` are dispatched on config changes, device detach, and `SYN_DROPPED` (and ignored across VT pause/resume).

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

* **Toolkit kinetic scrolling and overscroll rubber-banding during OS momentum.** Today's Wayland `wl_pointer` has `axis_source(FINGER)` and `axis_stop` with no `momentum_phase`. Holding `axis_stop` until momentum decays prevents double-coasting on natural stops, and emitting a cancelled `zwp_pointer_gesture_hold_v1` after `axis_stop` prevents Firefox APZ and GTK4 from launching their own fling when braking mid-glide. That workaround carries two known trade-offs: clients that listen to 2-finger hold gestures for application UI see synthetic cancelled holds after scroll stops, and OS momentum coasting into a document edge still looks to Firefox and GTK4 like fingers pulling elastic overscroll rather than inertia bouncing back. `tpp_event_scroll_t` separates `scroll_phase` and `momentum_phase`, and `tpp_event_scroll_stop_t` carries `tpp_scroll_stop_reason_t`, so compositors can drop the `hold` workaround once Wayland adopts an explicit `momentum_phase` extension.
* **Multi-monitor mixed refresh rates.** When the pointer crosses between displays at different refresh rates (such as `60 Hz` and `144 Hz` / VRR), the compositor ticks `tpp_tick_vsync()` from whichever output currently holds the pointer. Because both the resampler and the sub-stepped midpoint momentum integrator are continuous-time, changing tick rates mid-session preserves scroll distance within `0.28%`.
* **2-finger pinch parity.** The initial core emits 3/4-finger swipe centroid deltas (`gesture_swipe_update.dx_mm`, `gesture_swipe_update.dy_mm`), and will add 2-finger pinch scale and rotation (`zwp_pointer_gesture_pinch_v1`) for full `libinput` gesture parity.
* **Touchpads without contact-size telemetry.** Many I2C touchpads omit `ABS_MT_TOUCH_MAJOR` and `ABS_MT_PRESSURE`. The core runs cleanly with `contact.size == 0.0` (relying on edge zones, pair span guards, and velocity rules), and uses normalized contact sizes automatically when hardware provides them.
