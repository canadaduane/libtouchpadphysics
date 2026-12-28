# libtouchpadphysics

Think of it as **`libxkbcommon` for touchpads**. `libtouchpadphysics` brings macOS-matched pointer ballistics, VSync-aligned two-finger scrolling, and focus-aware inertial momentum to Linux Wayland compositors without replacing `libinput`.

- **Clean-room modeled from macOS multitouch trackpad telemetry.** Derived from black-box measurements across 52 synchronized sessions (zero proprietary code or binaries inspected): `< 0.1%` active scroll scale error (`0.9991x`), `0.12%` to `0.17%` pointer scale error, and `< 0.28%` distance drift across `60` to `240 Hz` and VRR displays.
- **Inertial smooth scrolling and macOS pointer curves.** Adaptive three-segment or flat pointer acceleration, two-finger or right-edge scrolling, VSync lookback resampling, palm and resting-thumb rejection, tap-to-click, tap-and-drag with drag-lock, 3/4-finger drag, clickfinger and software button areas, middle-button emulation, and 3/4-finger swipes.
- **Focus- and modifier-aware.** Because it runs inside the compositor, changing pointer focus, holding `Ctrl`/`Alt`/`Super`, or resting a finger mid-glide stops momentum cleanly (no accidental `Ctrl+scroll` zoom or coasting into a newly focused window).

## Where it works

- **Wayland compositors.** Working today in [COSMIC (`cosmic-comp`)](#try-it-with-cosmic-cosmic-comp), and designed for integration into `mutter`, `kwin`, `wlroots`, or any Smithay compositor.
- **Works alongside `libinput`, does not replace it.** Claims only the touchpad while mice, keyboards, trackpoints, and tablets stay on `libinput`.
- **Works across Wayland apps and toolkits.** Emits `WL_POINTER_AXIS_SOURCE_FINGER` and per-axis `wl_pointer::axis_stop` for `1:1` pixel scrolling and shared inertia across GTK, Qt/KDE, Firefox, Chromium/Electron, Iced, Zed/GPUI, and Wayland terminals. See [docs/app-recommendations.md](docs/app-recommendations.md) for recommended Chromium/Electron launch flags and Gecko `about:config` settings.
- **Zero-syscall C11 core plus bundled Rust crate.** Links only `libm`, opens no devices, spawns no threads, and owns no event loop.

## Build and install (Meson)

```bash
meson setup build
meson compile -C build
meson test -C build
sudo meson install -C build
```

This builds `libtouchpadphysics.so` and `libtouchpadphysics.a` (`-std=c11 -Wall -Wextra -Werror -fvisibility=hidden`), installs `<touchpadphysics.h>`, `<touchpadphysics-tuning.h>`, `<touchpadphysics-evdev.h>`, and `<touchpadphysics-evdev-linux.h>`, and generates `touchpadphysics.pc` for `pkg-config`. With `-Dhardware_assist=true` (default), it also builds the optional companion library `libtouchpadphysics-hardware` (`<touchpadphysics-heatmap.h>`, `<touchpadphysics-assist.h>`, `touchpadphysics-hardware.pc`) while keeping core `libtouchpadphysics.so` strictly zero-syscall.

For environments without Meson, a fallback `Makefile` builds the shared and static libraries directly:

```bash
make
```

## Run tests

```bash
# Run all Meson C11 unit, ABI, FSM conformance, engine contract, and zero-syscall tests
meson test -C build -v

# Run C11 tests under AddressSanitizer and UndefinedBehaviorSanitizer
meson setup build-san -Db_sanitize=address,undefined
meson test -C build-san -v

# Optional: replay recorded macOS telemetry traces against src/physics_model.c
meson configure build -Dtrace_replay=true
meson compile -C build
python3 tools/replay_traces.py --lib build/libtpp_model_test.so --traces-dir ../touchpad-quest/data

# Run Rust workspace tests (compiles bundled C11 sources via cc)
cargo test --manifest-path bindings/rust/Cargo.toml --workspace
```

## Minimal C11 usage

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
    bool arm_vsync = tpp_push_contacts(eng, frame.ev_time_ns, frame.ev_time_ns, frame.contacts, frame.n_contacts);
    for (int i = 0; i < frame.n_buttons; i++) {
        tpp_event_batch_t batch;
        arm_vsync |= tpp_push_button(eng, frame.buttons[i].t_ns, frame.buttons[i].code, frame.buttons[i].pressed, &batch);
        /* Dispatch batch.events[0..batch.count-1] in order immediately. */
    }
    if (arm_vsync) {
        /* Schedule next output VBlank tick. */
    }
}

/* 3. Once per VBlank right before sending wl_surface::frame callbacks: */
if (tpp_need_vsync_tick(eng)) {
    tpp_event_batch_t batch;
    tpp_tick_vsync(eng, target_present_ns, now_ns, &batch);
    for (uint32_t i = 0; i < batch.count; i++) {
        const tpp_event_t *e = &batch.events[i];
        switch (e->type) {
            case TPP_EVENT_POINTER_MOTION: /* e->data.pointer_motion.dx / dy */ break;
            case TPP_EVENT_BUTTON: /* e->data.button.code / pressed */ break;
            case TPP_EVENT_SCROLL: /* WL_POINTER_AXIS_SOURCE_FINGER: e->data.scroll.dx / dy */ break;
            case TPP_EVENT_SCROLL_STOP: /* e->data.scroll_stop.horizontal / vertical / reason */ break;
            case TPP_EVENT_GESTURE_SWIPE_BEGIN: /* e->data.gesture_swipe_begin.fingers */ break;
            case TPP_EVENT_GESTURE_SWIPE_UPDATE: /* e->data.gesture_swipe_update.dx_mm / dy_mm */ break;
            case TPP_EVENT_GESTURE_SWIPE_END: /* e->data.gesture_swipe_end.fingers / cancelled */ break;
            default: break;
        }
    }
    if (batch.need_vsync_tick) {
        /* Keep scheduling the next output VBlank tick. */
    }
}
```

## Rust crate usage

`bindings/rust/touchpadphysics` compiles the bundled C11 core via the `cc` crate with no external system library or Smithay dependencies, and `bindings/rust/touchpadphysics-hardware` provides optional sensor assist bindings (such as PixArt PJP274/PIXA3854 raw capacitance palm rejection over Linux `hidraw`):

```toml
[dependencies]
touchpadphysics = { git = "https://github.com/canadaduane/libtouchpadphysics" }
# Optional companion crate for hardware sensor assist:
touchpadphysics-hardware = { git = "https://github.com/canadaduane/libtouchpadphysics" }
```

```rust
use touchpadphysics::{
    Config, Engine, EvdevDecoder, evdev_caps_from_fd, evdev_set_monotonic_clock,
    evdev_sync_from_fd,
};

evdev_set_monotonic_clock(fd)?;
let (caps, dev) = evdev_caps_from_fd(fd)?;
let mut decoder = EvdevDecoder::new(caps, Some(dev)).expect("valid evdev caps");
let _ = evdev_sync_from_fd(fd, &caps, &mut decoder);
let mut engine = Engine::new(dev, Some(Config::default())).expect("valid device info");
```

## Try it with COSMIC (`cosmic-comp`)

A working Wayland compositor integration lives on the `touchpadphysics` branch of [canadaduane/cosmic-comp](https://github.com/canadaduane/cosmic-comp/tree/touchpadphysics), gated behind `COSMIC_TOUCHPAD_ENGINE=tpp` so default `libinput` behavior stays untouched unless enabled.

1. Clone and build the branch (Cargo fetches `libtouchpadphysics` automatically):

   ```bash
   git clone --branch touchpadphysics https://github.com/canadaduane/cosmic-comp.git
   cd cosmic-comp
   cargo build --release
   ```

2. Test from a spare TTY (for example `Ctrl+Alt+F3`) without replacing your system compositor:

   ```bash
   COSMIC_TOUCHPAD_ENGINE=tpp ./target/release/cosmic-comp -- cosmic-term
   ```

3. To add it as an optional greeter session alongside stock COSMIC without touching `/usr/bin/cosmic-comp`, install `./target/release/cosmic-comp` to `/usr/local/libexec/cosmic-comp-tpp/cosmic-comp`, add a wrapper script that prepends `/usr/local/libexec/cosmic-comp-tpp` to `PATH` and exports `COSMIC_TOUCHPAD_ENGINE=tpp` before calling `/usr/bin/start-cosmic`, and register a `.desktop` entry in `/usr/share/wayland-sessions/`.

## Documentation

* [docs/foundation.md](docs/foundation.md): Architecture, C11 API contract, and Wayland compositor integration guide.
* [docs/rationale.md](docs/rationale.md): Ecosystem tradeoffs, empirical `uinput` findings, and language selection.
* [docs/app-recommendations.md](docs/app-recommendations.md): Per-app scroll settings for Chromium, Electron, and Gecko browsers.
* [docs/glossary.md](docs/glossary.md): Plain-English definitions for touchpad physics and Linux input terms.
* [docs/engineering-practices.md](docs/engineering-practices.md): Engineering principles, recurring design patterns, and API hygiene guidelines.

## License

MIT. See [LICENSE](LICENSE).
