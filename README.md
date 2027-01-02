# libtouchpadphysics

Think of it as **`libxkbcommon` for touchpads**. `libtouchpadphysics` is an MIT-licensed C11 library (with bundled Rust crates) that brings MacBook-grade pointer curves, VSync-aligned inertial scrolling, three-finger drag, and optional capacitive palm rejection to Linux Wayland compositors without replacing `libinput`.

![How libtouchpadphysics fits into a Wayland desktop](docs/images/overview.svg)

## Highlights

- **macOS trackpad feel on Linux, clean-room modeled (`< 0.1%` error).** Built from 52 black-box multitouch sessions with zero proprietary code or binaries inspected (pointer and scroll physics only, not Force Touch).
- **One smooth inertial scroll across every Wayland app.** Works across GTK, Qt/KDE, Firefox, Chromium/Electron, Iced, Zed, and terminals. Touch down to catch a glide, hold `Ctrl` without accidental zoom explosions, or switch windows without momentum leaking across.
- **Retire "Disable While Typing" aka DWT (play games with keyboard and touchpad together).** On Framework laptops (PixArt `PIXA3854`), optional hardware assist reads the touchpad's raw 2D capacitance grid over `hidraw` (pronounced HID-raw) and reliably cancels accidental palm grazes before a click ever fires. See [docs/hardware/pixart-pixa3854.md](docs/hardware/pixart-pixa3854.md).
- **Three-finger (and four-finger) drag, plus full desktop settings parity.** Drag windows and select text with three fingers (clutching across lifts), alongside pinch/zoom/rotate, tap-to-click, tap-and-drag, drag-lock, clickfinger, button areas, edge scroll, and every standard COSMIC touchpad setting.
- **Smooth on real Linux laptop hardware (plus `8x` resolution unlock on Framework 13).** Eliminates stop-start jitter on coarse `12 steps/mm` touchpads and stick-slip chatter on grippy glass automatically. An optional zero-kernel-patch HID-BPF unlock also enables native `96 steps/mm` on Framework 13 with zero extra bus traffic ([contrib/hid-bpf/](contrib/hid-bpf/pixart-pixa3854-hires/README.md)).
- **Drop-in for Wayland compositors.** Claims only the touchpad behind one pollable `epoll` file descriptor (`libtouchpadphysics-linux`) while leaving mice, keyboards, trackpoints, and tablets untouched on `libinput`.

## Where to start

| If you are... | Start here |
| --- | --- |
| **Trying it on Linux (COSMIC / Framework)** | [Installation guide](docs/installing.md) |
| **Integrating into a Wayland compositor** | [Compositor integration guide](docs/compositor-integration.md) |
| **Curious how macOS-like feel is achieved** | [Design rationale](docs/rationale.md) |
| **Contributing to core, Rust, or tests** | [Foundation (program theory)](docs/foundation.md) |
| **Adding a hardware assist or HID-BPF driver** | [Hardware assist guide](docs/hardware-assist.md) |

## Status at a glance

| Area | Current support |
| --- | --- |
| **Wayland compositors** | Working today on the [COSMIC (`cosmic-comp`)](#try-it-on-cosmic-cosmic-comp) `touchpadphysics` branch (requires compiling from source), with integration underway in [RediWM](https://rediwm.redios.org/). Designed to drop into `mutter`, `kwin`, `wlroots`, or any Smithay compositor. |
| **UI toolkits and browsers** | Native `1:1` scrolling on GTK 4, Qt, Iced, GPUI, and Wayland terminals. Built-in client scroll compatibility (`libtouchpadphysics-compat`, enabled by default in `libtouchpadphysics-linux`) automatically normalizes Steam/XWayland CEF and Wayland WebKitGTK 4.x/6.0 apps. See [docs/app-recommendations.md](docs/app-recommendations.md) for native Chromium/Electron flags, Firefox settings, and custom `~/.config/touchpadphysics/compat.conf` rules. |
| **Touchpad hardware** | Works with any standard Linux `evdev` touchpad. Raw capacitive palm rejection and optional `96 steps/mm` HID-BPF unlock currently support PixArt `PIXA3854` (`093A:0274`, Framework 13). |

## Try it on COSMIC (`cosmic-comp`)

A small integration lives on the `touchpadphysics` branch of [canadaduane/cosmic-comp](https://github.com/canadaduane/cosmic-comp/tree/touchpadphysics). Toggle it on and off with `COSMIC_TOUCHPAD_ENGINE=tpp` to compare stock `libinput` and `libtouchpadphysics` side by side without touching your default session.

1. Clone and build the branch (Cargo builds the bundled C11 libraries automatically):

   ```bash
   git clone --branch touchpadphysics https://github.com/canadaduane/cosmic-comp.git
   cd cosmic-comp
   cargo build --release
   ```

2. Test from a spare TTY (for example `Ctrl+Alt+F3`) without replacing your system compositor:

   ```bash
   COSMIC_TOUCHPAD_ENGINE=tpp ./target/release/cosmic-comp /usr/bin/cosmic-term
   ```

   To also try macOS-style three-finger drag (or `4` for four-finger drag):

   ```bash
   COSMIC_TOUCHPAD_ENGINE=tpp COSMIC_TOUCHPAD_MULTIFINGER_DRAG=3 ./target/release/cosmic-comp /usr/bin/cosmic-term
   ```

   On a Framework laptop with a PixArt `PIXA3854` touchpad, follow [docs/hardware/pixart-pixa3854.md](docs/hardware/pixart-pixa3854.md) to enable capacitive palm rejection.

Ready to install it as a separate login greeter session (or build the C11 libraries system-wide)? See [docs/installing.md](docs/installing.md).

## Libraries and building

| C11 library | Rust crate | Purpose |
| --- | --- | --- |
| `libtouchpadphysics` | `touchpadphysics` | Zero-syscall core physics, resampler, `evdev` decoder, and log ring (`-lm` only) |
| `libtouchpadphysics-compat` | `touchpadphysics-compat` | Zero-syscall client scroll compatibility rule table, toolkit classifier, and `wl_fixed_t`-safe adapter (`-lm` only) |
| `libtouchpadphysics-linux` | `touchpadphysics-linux` | Single-fd `epoll` Linux runtime (`evdev`, `SYN_DROPPED`, hardware assist, client scroll compat, fallback tick pacer) |
| `libtouchpadphysics-hardware` | `touchpadphysics-hardware` | Optional capacitive heatmap segmentation and vendor `hidraw` drivers |
| `libtouchpadphysics-trace` | `touchpadphysics-trace` | Optional rolling in-RAM `.jsonl` trace recorder for diagnostics and replay |

Build and run all 18 C11 tests (including the `nm -D -u` zero-syscall checks) plus the Rust workspace tests:

```bash
meson setup build && meson compile -C build && meson test -C build
cargo test --manifest-path bindings/rust/Cargo.toml --workspace
```

A fallback `Makefile` builds the core library without Meson. See [docs/compositor-integration.md](docs/compositor-integration.md) for C11 and Rust integration examples, and [docs/engineering-practices.md](docs/engineering-practices.md) for ASan/UBSan and trace-replay commands.

## Documentation

* [docs/installing.md](docs/installing.md): Installing and trying `libtouchpadphysics` (COSMIC TTY and login greeter setup, RediWM status, and system C11 install).
* [docs/foundation.md](docs/foundation.md): Authoritative theory of the program, system architecture, invariants, and empirical basis.
* [docs/compositor-integration.md](docs/compositor-integration.md): Wayland compositor integration guide, C11 and Rust API examples, and `cosmic-comp` walkthrough.
* [docs/physics-model.md](docs/physics-model.md): Inside the resampler, state machines, signal-conditioning filters, and tuning API.
* [docs/rationale.md](docs/rationale.md): Empirical evidence (`uinput`, Wayland `axis_source`, I2C sensor timing, stick-slip smoothing) and design tradeoffs.
* [docs/hardware-assist.md](docs/hardware-assist.md): Shared capacitive hardware-assist architecture and vendor driver authoring guide.
* [docs/hardware/pixart-pixa3854.md](docs/hardware/pixart-pixa3854.md): Framework 13 / PixArt `PIXA3854` `udev` setup, `96 steps/mm` unlock pointer, and controller notes.
* [docs/logging-and-tracing.md](docs/logging-and-tracing.md): Decision logging (`COSMIC_TOUCHPAD_LOG`), rolling raw trace capture (`COSMIC_TOUCHPAD_TRACE`), and false-click diagnosis.
* [docs/app-recommendations.md](docs/app-recommendations.md): Per-app scroll settings for Chromium, Electron, Firefox/Gecko, Steam/XWayland CEF, WebKitGTK/GTK 3, and `~/.config/touchpadphysics/compat.conf`.
* [docs/glossary.md](docs/glossary.md): Plain-English definitions for touchpad physics, signal processing, and Linux input terms.
* [docs/engineering-practices.md](docs/engineering-practices.md): Engineering invariants, state-machine patterns, ABI hygiene, and verification.

## License

MIT. See [LICENSE](LICENSE). Optional standalone kernel HID-BPF programs under `contrib/hid-bpf/` are `GPL-2.0` as required by the Linux BPF verifier and are never linked into `libtouchpadphysics` or its companion libraries.
