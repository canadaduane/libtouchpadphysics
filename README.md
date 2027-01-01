# libtouchpadphysics

Think of it as **`libxkbcommon` for touchpads**. `libtouchpadphysics` is an MIT-licensed, zero-syscall C11 library (with bundled Rust crates) that brings macOS-matched pointer curves, VSync-aligned smooth scrolling, focus-aware inertial momentum, and optional capacitive palm sensing to Linux Wayland compositors without replacing `libinput`.

## What it delivers

- **macOS-matched feel, clean-room modeled.** Derived from black-box multitouch telemetry sessions (zero proprietary code or binaries inspected): about `0.1%` active scroll and pointer scale error.
- **Focus- and modifier-aware inertial scrolling across every Wayland toolkit.** Emits `WL_POINTER_AXIS_SOURCE_FINGER` and per-axis `wl_pointer::axis_stop` so GTK, Qt/KDE, Firefox, Chromium/Electron, Iced, Zed/GPUI, and Wayland terminals share one `1:1` smooth scroll stream. Changing pointer focus, holding `Ctrl`/`Alt`/`Super`, or resting a finger mid-glide stops momentum cleanly, with no accidental `Ctrl+scroll` zoom or coasting into a newly focused window.
- **Raw capacitive palm and graze detection (currently for PixArt touchpads on Framework laptops).** The optional `libtouchpadphysics-hardware` companion library is built to augment touchpad data provided by the kernel. It reads the raw 19×29 capacitance heatmap (electrode grid) on PixArt PIXA3854 (`093A:0274`) touchpads over `hidraw` (pronounced HID-raw), measures real contact ellipse, orientation, and calibrated pressure, and cancels short accidental grazes retroactively before a click fires. On hardware with real contact geometry, Disable While Typing becomes optional rather than a crutch, which also lets you use keyboard and touchpad together in games. See [docs/hardware-assist.md](docs/hardware-assist.md).
- **Smooth slow pointer, scrolling, and gestures on coarse I2C sensors.** Automatically detects coarse sensors (`> 0.025 mm/count`, such as `12 counts/mm` I2C pads) and tracks each contact with a per-contact quantization-box constant-velocity smoother inside its `±0.5`-count rounding interval. Slow pointer motion, two-finger scrolling, pinch/rotate, 3-finger drag, and swipes stay continuous without stop-start stepping, slow-speed acceleration pumping, or stop rebound, while fine `100 counts/mm` trackpads bypass the smoother bit-for-bit. Portable touchdown and reversal deadband targets on `tpp_config_t` automatically subtract sensor firmware hysteresis reported on `tpp_device_info_t.firmware_deadband_mm` (such as `0.40 mm` from PixArt hardware assist) so one config produces consistent physical break-out travel across different touchpads. On Framework 13 / PixArt `PIXA3854` touchpads running Linux `6.12+`, an optional standalone HID-BPF package in [contrib/hid-bpf/pixart-pixa3854-hires/](contrib/hid-bpf/pixart-pixa3854-hires/README.md) can also unlock native `96 counts/mm` hardware resolution system-wide.
- **Lag-compensated scroll smoothing on high-friction touchpads.** Smooths out 5 to 10 Hz fingertip stick-slip chatter on grippy touchpads while canceling steady-state filter lag from your average scroll speed, with forward lead clamping, zero backward recoil on stops, and continuous reversal snaps (`scroll_friction_smooth_tau_s = 0.035 s` by default; `0.0` bypasses bit-for-bit).
- **macOS-style 3-finger (and 4-finger) drag.** Drag windows and select text with three fingers without clicking the physical switch, with clutching across lifts and automatic handoff to physical clicks.
- **Full desktop touchpad settings parity.** Honors speed, adaptive or flat acceleration, disable while typing, clickfinger (two-finger right-click) and software button areas, left-handed mode, middle-button emulation, tap-to-click, tap-and-drag, timeout and sticky drag-lock, two-finger inertial scroll, two-finger pinch/zoom/rotate gestures, single-finger right-edge scroll, scroll speed, natural scrolling, 3/4-finger swipes, and disable-on-external-mouse.

## Where it works today

- **Wayland compositors.** Working today in [COSMIC (`cosmic-comp`)](#try-it-on-cosmic-cosmic-comp) (currently requires building the `touchpadphysics` branch from source), and designed to drop into `mutter`, `kwin`, `wlroots`, or any Smithay compositor.
- **Runs alongside `libinput`, never replaces it.** Claims only the touchpad while mice, keyboards, trackpoints, and tablets stay on `libinput`.
- **Works across Linux UI toolkits.** Native `1:1` pixel scrolling works out of the box across GTK 4, Qt, Iced, GPUI, and terminals. See [docs/app-recommendations.md](docs/app-recommendations.md) for Chromium/Electron launch flags, Firefox `about:config` settings, and the optional [contrib/gtk-scroll-shim/](contrib/gtk-scroll-shim/README.md) preload shim for WebKitGTK and GTK 3.
- **Strict zero-syscall C11 core plus modular companion libraries.** Core `libtouchpadphysics.so` links only `libm`, opens no devices, spawns no threads, and enforces zero OS syscalls via `nm -D -u` in `meson test`. Three optional companion libraries isolate Linux runtime plumbing (`libtouchpadphysics-linux`, single-fd `epoll` reactor), capacitive sensor drivers (`libtouchpadphysics-hardware`), and rolling `.jsonl` trace recording (`libtouchpadphysics-trace`).

## Try it on COSMIC (`cosmic-comp`)

A clean 3-commit integration lives on the `touchpadphysics` branch of [canadaduane/cosmic-comp](https://github.com/canadaduane/cosmic-comp/tree/touchpadphysics), gated behind `COSMIC_TOUCHPAD_ENGINE=tpp` so default `libinput` behavior stays untouched unless enabled.

1. Clone and build the branch (Cargo builds `touchpadphysics-linux` and `touchpadphysics-trace` automatically):

   ```bash
   git clone --branch touchpadphysics https://github.com/canadaduane/cosmic-comp.git
   cd cosmic-comp
   cargo build --release
   ```

2. Test from a spare TTY (for example `Ctrl+Alt+F3`) without replacing your system compositor:

   ```bash
   COSMIC_TOUCHPAD_ENGINE=tpp ./target/release/cosmic-comp /usr/bin/cosmic-term
   ```

   Pass `COSMIC_TOUCHPAD_MULTIFINGER_DRAG=3` (or `4`) to enable 3-finger or 4-finger drag. On a Framework laptop with a PixArt PIXA3854 touchpad, install the one-line `udev` rule in [docs/hardware-assist.md](docs/hardware-assist.md) to enable raw capacitive palm rejection.

3. To add it as an optional greeter session alongside stock COSMIC without touching `/usr/bin/cosmic-comp`, install `./target/release/cosmic-comp` to `/usr/local/libexec/cosmic-comp-tpp/cosmic-comp`, add a wrapper script that prepends `/usr/local/libexec/cosmic-comp-tpp` to `PATH` and exports `COSMIC_TOUCHPAD_ENGINE=tpp` before calling `/usr/bin/start-cosmic`, and register a `.desktop` entry in `/usr/share/wayland-sessions/`.

## Build and test

```bash
meson setup build
meson compile -C build
meson test -C build
sudo meson install -C build
```

This builds `libtouchpadphysics` (`-std=c11 -Wall -Wextra -Werror -fvisibility=hidden`), builds the optional companion libraries `libtouchpadphysics-hardware` (`-Dhardware_assist=true`), `libtouchpadphysics-linux` (`-Dlinux_runtime=true`), and `libtouchpadphysics-trace` (`-Dtrace_recorder=true`, all enabled by default), installs headers and `pkg-config` files, and runs all 14 C11 unit, ABI, FSM, hardware, Linux reactor, trace recorder, symbol-prefix, and zero-syscall checks. A fallback `Makefile` builds the core shared and static libraries (`make`) without Meson.

Run the bundled Rust workspace tests (which compile the C11 sources via `cc` with zero external system dependencies):

```bash
cargo test --manifest-path bindings/rust/Cargo.toml --workspace
```

For AddressSanitizer, UndefinedBehaviorSanitizer, and macOS trace-replay verification commands, see [docs/engineering-practices.md](docs/engineering-practices.md).

## Using the library

Most Linux Wayland compositors link `libtouchpadphysics-linux` (`touchpadphysics-linux` in Rust), which wraps `evdev` reading, `CLOCK_MONOTONIC` enforcement, `SYN_DROPPED` recovery, optional hardware assist, and the fallback tick pacer behind one pollable `epoll` file descriptor. Core `libtouchpadphysics` stays available directly for custom event loops and offline trace replay.

### Rust

```toml
[dependencies]
# Recommended Linux runtime crate (re-exports core touchpadphysics types and optional hardware assist):
touchpadphysics-linux = { git = "https://github.com/canadaduane/libtouchpadphysics" }
# Optional rolling .jsonl trace recorder:
touchpadphysics-trace = { git = "https://github.com/canadaduane/libtouchpadphysics" }
```

```rust
use touchpadphysics_linux::{
    Config, LinuxDevice, LinuxDeviceOptions, LinuxDispatchStatus,
};

let opts = LinuxDeviceOptions {
    vsync_refresh_period_ns: 16_666_667,
    ..LinuxDeviceOptions::default()
};
let mut dev = LinuxDevice::new(evdev_fd, "event6", opts, Some(Config::default()))
    .expect("valid touchpad");

// Register dev.as_fd() in your compositor event loop. When readable:
loop {
    let (res, batch) = dev.dispatch();
    dispatch_batch(&batch);
    if res.wake_vsync {
        schedule_next_vblank();
    }
    if res.status != LinuxDispatchStatus::More {
        break;
    }
}
```

### C11

Register `tpp_linux_device_get_fd(dev)` in your event loop, drain `tpp_linux_device_dispatch()` when readable, and tick once per output VBlank right before sending `wl_surface::frame` callbacks:

```c
#include <touchpadphysics-linux.h>

tpp_linux_device_options_t opts;
tpp_linux_device_options_default(&opts, sizeof(opts));
opts.vsync_refresh_period_ns = 16666667ULL;

tpp_linux_error_t err;
tpp_linux_device_t *dev =
    tpp_linux_device_create(fd, "event6", &opts, sizeof(opts), NULL, &err);

/* When tpp_linux_device_get_fd(dev) becomes readable: */
tpp_linux_dispatch_result_t res;
tpp_event_batch_t batch;
do {
    res = tpp_linux_device_dispatch(dev, &batch);
    dispatch_batch(&batch);
    if (res.wake_vsync) schedule_next_vblank();
} while (res.status == TPP_LINUX_DISPATCH_MORE);

/* Once per VBlank right before sending wl_surface::frame callbacks: */
if (tpp_linux_device_need_vsync_tick(dev)) {
    if (tpp_linux_device_tick_vsync(dev, target_present_ns, now_ns, &batch)) {
        schedule_next_vblank();
    }
    dispatch_batch(&batch);
}
```

See [docs/compositor-integration.md](docs/compositor-integration.md) for the complete `libtouchpadphysics-linux` and direct core API guide, Rust crates, and `cosmic-comp` walkthrough.

## Documentation

Choose a starting point based on what you are trying to do:

| If you are... | Start here |
| --- | --- |
| **Trying it on Linux (COSMIC / Framework)** | [docs/app-recommendations.md](docs/app-recommendations.md) -> [docs/hardware-assist.md](docs/hardware-assist.md) -> [docs/logging-and-tracing.md](docs/logging-and-tracing.md) |
| **Integrating into a Wayland compositor** | [docs/compositor-integration.md](docs/compositor-integration.md) -> [docs/foundation.md](docs/foundation.md) |
| **Curious how macOS-like feel is achieved** | [docs/rationale.md](docs/rationale.md) -> [docs/foundation.md](docs/foundation.md) -> [docs/physics-model.md](docs/physics-model.md) |
| **Contributing to core, Rust, or tests** | [docs/foundation.md](docs/foundation.md) -> [docs/physics-model.md](docs/physics-model.md) -> [docs/engineering-practices.md](docs/engineering-practices.md) |
| **Adding a hardware assist or HID-BPF driver** | [docs/foundation.md](docs/foundation.md) -> [docs/hardware-assist.md](docs/hardware-assist.md) -> [contrib/hid-bpf/pixart-pixa3854-hires/README.md](contrib/hid-bpf/pixart-pixa3854-hires/README.md) |

All guides:

* [docs/foundation.md](docs/foundation.md): Authoritative theory of the program, five-layer Linux stack, seven-FSM pipeline, invariants, and empirical basis.
* [docs/compositor-integration.md](docs/compositor-integration.md): Wayland compositor recipe, C11 API summary and event loop, Rust crates, hardware-assist/log wiring, and `cosmic-comp` walkthrough.
* [docs/physics-model.md](docs/physics-model.md): Inside the resampler, FSMs 1 through 5, tap/button arbiter, signal-conditioning algorithms, and low-level tuning API.
* [docs/rationale.md](docs/rationale.md): Empirical evidence (`uinput`, Wayland `axis_source`, I2C sensor timing, stick-slip smoothing) and design tradeoffs.
* [docs/hardware-assist.md](docs/hardware-assist.md): Capacitive hardware assist architecture, Framework/PixArt `udev` setup, and vendor driver authoring guide.
* [docs/logging-and-tracing.md](docs/logging-and-tracing.md): Decision logging (`COSMIC_TOUCHPAD_LOG`), rolling raw trace recording (`COSMIC_TOUCHPAD_TRACE`), false-positive click diagnosis, and Rust/C11 integration examples.
* [docs/app-recommendations.md](docs/app-recommendations.md): Per-app scroll settings for Chromium, Electron, Firefox/Gecko, and WebKitGTK/GTK 3.
* [docs/glossary.md](docs/glossary.md): Plain-English definitions for touchpad physics, signal processing, and Linux input terms.
* [docs/engineering-practices.md](docs/engineering-practices.md): Engineering invariants, state-machine patterns, ABI hygiene, and sanitizer/trace-replay verification.

## License

MIT. See [LICENSE](LICENSE). Optional standalone kernel HID-BPF programs under `contrib/hid-bpf/` are `GPL-2.0` as required by the Linux BPF verifier and are never linked into `libtouchpadphysics` or `libtouchpadphysics-hardware`.
