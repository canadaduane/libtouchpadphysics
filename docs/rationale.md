# Design rationale and empirical evidence

This document explains why `libtouchpadphysics` sits inside the Wayland compositor as a zero-syscall C11 library rather than inside individual toolkits, `libinput`, or a userspace `uinput` daemon. For the system theory and invariants, see [foundation.md](foundation.md). For the C11/Rust API and compositor integration steps, see [compositor-integration.md](compositor-integration.md).

---

## 1. Why not implement touchpad physics in each toolkit?

Linux input discussions often conclude that touchpad feel belongs in each toolkit (GTK, Qt, Iced, Gecko, Blink, GPUI). That argument is right about **content-aware scroll physics** and wrong about **hardware and ergonomic physics**.

Toolkits genuinely own:
* **Elastic rubber-banding:** knowing where a document or inner `<div>` edge sits.
* **Nested scroll chaining:** handing leftover momentum from a sidebar to the outer page.
* **Snap points and pagination:** projecting where a flick will land against CSS `scroll-snap` or page boundaries.
* **Semantic interpretation:** choosing between scrolling text, panning a canvas, or scrubbing a timeline.

Toolkits cannot own hardware and ergonomic physics for three concrete reasons:

1. **Toolkits never see raw contacts.** On Wayland, clients only receive processed `wl_pointer` deltas, never `ABS_MT_*` finger coordinates, pad dimensions, edge zones, finger spans, or clickpad switches. Palm rejection, bezel holdoff, tap-to-click, multi-finger arbitration, direction-reversal cushion, and pointer ballistics cannot live in GTK, Qt, Gecko, or Iced.
2. **Toolkits cannot pace raw sensors to VBlank or detect touchdown without motion.** An asynchronous `141 Hz` touchpad feeding a `59.94 Hz` display delivers uneven packet counts per frame (two packets on one frame, three on the next), creating visible frame-pacing stutter unless resampled against the display clock. And because `wl_pointer` sends no finger-down event when a finger rests still to catch momentum, Wayland had to add a separate `pointer-gesture-hold` protocol extension just so toolkits could stop their own kinetic scroll on touchdown.
3. **Per-toolkit kinetic scrolling fragments the desktop.** Because Wayland stops at `wl_pointer::axis_stop`, toolkits that implement kinetic scrolling (GTK, Qt, Gecko, Iced) diverge in velocity windows, friction curves, and stop thresholds, while other runtimes (Chromium/Electron on Ozone Wayland, GPUI, SDL, JetBrains, and most terminals) either lack kinetic scrolling or behave inconsistently.

macOS avoids this split by computing hardware hygiene, active scroll, and a default inertial momentum stream inside `IOHIDSystem` and `WindowServer`, tagging `CGEvent` deltas with separate `scrollPhase` and `momentumPhase`. Simple apps get uniform inertia automatically; rich toolkits inspect `momentumPhase` to handle rubber-banding and snap points.

---

## 2. Why not put inertial momentum inside `libinput`?

`libinput` maintainers decline inertial scrolling for sound architectural reasons:
* `libinput` does not know window focus or surface unmaps, so momentum can leak into a newly focused window.
* `libinput` does not own global keyboard modifier state, so pressing `Ctrl` mid-glide can turn leftover scroll inertia into browser zoom.
* `libinput` does not own the display DRM VBlank clock, so it cannot align `141 Hz` sensor frames or momentum ticks to a `59.94 Hz` or `144 Hz` output presentation schedule.

Hosting `libtouchpadphysics` in the compositor gives the physics engine focus notifications, semantic physics flags (`tpp_physics_flags_t`, mapped by the compositor from global modifiers such as `Ctrl`/`Alt`/`Super`), and exact per-output VBlank timestamps while leaving `libinput` untouched for mice, keyboards, trackpoints, and tablets. Because `libtouchpadphysics` is pure C11 with zero external dependencies, `libinput` could also link it later for the non-momentum layers (pointer ballistics, palm rejection, active scroll) if upstream ever adopts it.

---

## 3. Why a userspace `uinput` daemon cannot replace compositor integration

Before committing to compositor integration, we built and measured two userspace `evdev` + `uinput` bridges (`tpq-daemon` in `touchpad-quest`) on a Framework laptop running Pop!_OS 24.04 COSMIC (`PIXA3854` `141.2 Hz` I2C touchpad, `libinput 1.25.0`, `59.94 Hz` `eDP-1` display) using a zero-overhead Wayland VSync oscilloscope (`vsync-watch`).

### Finding A: Unaligned sensor and timer clocks cause frame-pacing stutter

Streaming `141.2 Hz` `evdev` active scroll frames and a `120 Hz` `timerfd` momentum timer into a `59.94 Hz` compositor caused `90.1%` of VSync frames to receive `2` to `4` scroll events (`43.1%` P75 frame-to-frame delta jitter and 50% mid-glide dips). Adding DRM VBlank locking with an `8.5 ms` lookback resampler and half-frame phase shift brought single-event VSync delivery to `98.0%`, proving VSync resampling is required for smooth Linux touchpad scrolling.

### Finding B: `uinput` hits a Wayland `axis_source` protocol ceiling

Even with clean VSync resampling, a `uinput` virtual device can only emit `WL_POINTER_AXIS_SOURCE_WHEEL` or `WL_POINTER_AXIS_SOURCE_CONTINUOUS` (via `INPUT_PROP_POINTING_STICK` + `ON_BUTTON_DOWN`). It cannot emit `WL_POINTER_AXIS_SOURCE_FINGER` without creating a virtual `ABS_MT_*` touchpad that feeds right back into `libinput`'s own touchpad driver.

Live measurements across `vsync-watch`, Zed (GPUI), and Firefox (Gecko + GTK3) exposed the ceiling of each transport:

| Wayland `axis_source` | Wayland units per `10 pt` | Pixel-direct Wayland clients (Zed, `vsync-watch`) | GTK3 + Gecko (Firefox) | Observed limitation |
| --- | --- | --- | --- | --- |
| `WHEEL` (`REL_WHEEL_HI_RES`, `2.0 hires/pt`) | `2.5` (`20/120` notch) | `~10 px` (`1:1`) | `~10 to 15 CSS px` (`1:1`) | `libinput 1.25.0` `evdev-wheel.c` enforces `ACC_V120_THRESHOLD = 60` (`~4.5 mm` / `8.5 px` standstill and reversal lurch) and resets its shared `V`/`H` state machine whenever horizontal and vertical wheel deltas arrive together (`30/30` frames with `dx != 0` froze until `|dy| >= 7.5 px`, breaking 2D panning). Also triggers Firefox `general.smoothScroll.mouseWheel` spring lag. |
| `CONTINUOUS` (`INPUT_PROP_POINTING_STICK`, `BTN_MIDDLE` held, `1.0 REL/pt`) | `10.0` (exact integers) | **`10 px` (`1:1`, zero dead-zone, 2D panning)** | **`60 to 90 CSS px` (`6x` to `10x` too fast)** | GTK3 Wayland maps `SOURCE_CONTINUOUS` to `GDK_SOURCE_TRACKPOINT` and divides `wl_pointer::axis` by `10.0`. Gecko (`widget/gtk/nsWindow.cpp`) only routes `GDK_SOURCE_TOUCHPAD` and `GDK_SOURCE_TOUCHSCREEN` to pixel-exact `PanGestureInput`. `GDK_SOURCE_TRACKPOINT` falls through into line-based `WidgetWheelEvent` (`3` lines per `1.0` GDK unit). Confirmed in Firefox by setting `mousewheel.default.delta_multiplier_x/y` from `100` to `15`, which restored `1:1` speed. |
| `FINGER` (compositor-native) | `10.0` (raw pixels) | **`10 px` (`1:1`)** | **`10 CSS px` (`1:1`)** | Only reachable cleanly by emitting `WL_POINTER_AXIS_SOURCE_FINGER` directly from the compositor. |

Because global scaling in `CONTINUOUS` mode cannot simultaneously satisfy Zed (`1x`) and Firefox (`6x` to `10x`), and `WHEEL` mode breaks standstill micro-scrolls and 2D circular panning inside `libinput`, native compositor emission of `WL_POINTER_AXIS_SOURCE_FINGER` is the only path that works across the whole desktop without per-app workarounds.

### Finding C: Live `cosmic-comp` KMS verification of `WL_POINTER_AXIS_SOURCE_FINGER`

Integrating `libtouchpadphysics` into `cosmic-comp` on the same `PIXA3854` (`141.2 Hz`) + `60 Hz` `eDP-1` hardware confirmed all three predictions:

* **VSync delivery (`vsync-watch`):** `92.9%` (`394/424`) single-event delivery on non-dropped `16.7 ms` frames (`0` discrete wheel events, `0` `4+ev` bursts), `293` simultaneous 2D panning frames with sub-pixel reversals down to `0.098 px`, and smooth per-VSync momentum decay (`8.4%` median relative delta matching `tau = 0.204 s` at `60 Hz`).
* **Cross-app parity:** Firefox (with default `about:config`), Zed, and WezTerm all received `1:1` pixel scrolling and shared inertial coasting with no per-app multipliers.
* **Mid-glide braking protocol gap:** Stopping high-speed OS momentum with two fingers and sending `wl_pointer::axis_stop` caused Firefox APZ to read `axis_stop` after high-velocity `SOURCE_FINGER` deltas as a fast lift-off and launch its own kinetic fling. Following `axis_stop` with a cancelled `zwp_pointer_gesture_hold_v1` (`begin` + `end(cancelled = true)`) restored instant two-finger braking in both Firefox and Zed, at the trade-off of emitting synthetic cancelled holds until Wayland adds an explicit `momentum_phase` event.

---

## 4. Why a strict C11 core with bundled Rust bindings?

The Linux Wayland compositor ecosystem spans three language build graphs:
* **Rust / Cargo:** `cosmic-comp` (Smithay), `niri` (Smithay)
* **C / Meson:** GNOME `mutter`, `wlroots` (`sway`, `labwc`, `wayfire`), `libinput`
* **C++ / CMake:** KDE `kwin`, `Hyprland`

The language tradeoff is asymmetric:

| Core language | Experience for Rust compositors (`cosmic-comp`, `niri`) | Experience for C/C++ compositors (`mutter`, `kwin`, `wlroots`, `libinput`) |
| --- | --- | --- |
| **Strict C11 core + `cc`-bundled Rust crate** | `cargo add touchpadphysics` compiles the C11 core with zero external system dependencies and exposes a safe, Smithay-free Rust API. | Zero Rust toolchain required. Under 100 KB shared library linking only `libm`, builds in under 0.2 seconds, trivial Meson/CMake and distro packaging on every architecture. |
| **Rust core + `cargo-c` C ABI** | Native Rust enums and zero FFI wrapper. | Adds `rustc`, `cargo`, `cargo-c`, and offline crate vendoring to C/C++ build graphs and distro specs, creating high adoption resistance in `wlroots`, `kwin`, and `libinput`. |

Choosing strict `-std=c11 -Wall -Wextra -Werror` for the math and state-machine core maximizes adoption across every compositor while still giving Rust compositors an idiomatic, zero-system-dependency crate.

---

## 5. Why keep `evdev` decoding syscall-free?

Linux compositors already manage `evdev` file descriptors through `logind` or `seatd` and handle VT pause/resume revocation. Putting device discovery or `read()` loops inside `libtouchpadphysics` would fight the compositor's session manager and pull OS syscalls into the core library.

Instead:
* `src/evdev_decoder.c` (`<touchpadphysics-evdev.h>`) is a pure, OS-independent state machine fed individual `(type, code, value, ev_time_ns)` tuples. It never includes `<sys/ioctl.h>`, keeping `libtouchpadphysics.so` auditable as zero-syscall (`nm -D -u`).
* `include/touchpadphysics-evdev-linux.h` provides optional, header-only `static inline` `ioctl` helpers (`tpp_evdev_caps_from_fd`, `tpp_evdev_sync_from_fd`, and `tpp_evdev_set_monotonic_clock`) so compositors holding a `libseat` fd do not need `libevdev` to query `ABS_MT_*` capabilities, synchronize slot state, or configure `CLOCK_MONOTONIC` timestamps.

---

## 6. Why put capacitive hardware assists in an optional companion library?

Many modern I2C touchpads (including the Framework 13's PixArt PIXA3854 `093A:0274`) expose only `(x, y)` coordinates and a binary firmware palm bit over standard `evdev`, omitting `ABS_MT_TOUCH_MAJOR` and pressure. Probing the PIXA3854 directly over `hidraw` (pronounced HID-raw) established three empirical constraints:

1. **Continuous polling disrupts the touch stream.** Reading the full 19×29 capacitance heatmap (`1102` bytes across five 256-byte `0x41` HID feature bursts) takes `~42` to `53 ms` over I2C (`~23` to `35 ms` when row-capped below the contact's Y row). Polling every `100 ms` while moving a finger dropped the host `evdev` rate from `141.8 Hz` to `120.8 Hz` and caused a `341 ms` stall.
2. **Demand-driven touchdown reads catch accidental typing clicks cleanly.** Triggering a single row-capped read only when an unverified contact lands produces zero idle bus traffic. Paired with retroactive tap cancellation, offline replay across three real everyday work sessions caught `7/7` accidental palm and thumb-heel typing clicks and `8/8` firmware palms with `0/24` intentional tap false positives and `0/139` single-finger pointer false positives.
3. **Vendor HID I/O cannot live inside core `libtouchpadphysics.so`.** Opening `/dev/hidraw*`, issuing vendor `HIDIOCSFEATURE`/`HIDIOCGFEATURE` ioctls, and running a worker thread with an `eventfd` would break the core library's zero-syscall contract and pull vendor-specific code into compositors that do not need it.

Putting shared 2D heatmap segmentation, adaptive 20-sample latency tracking, and vendor drivers into an optional companion library (`libtouchpadphysics-hardware`) solves all three constraints at once:

* Core `libtouchpadphysics.so` stays strictly zero-syscall and communicates with any assist driver only through pure data (`tpp_telemetry_demand_t` and `tpp_contact_telemetry_t`).
* Users on un-patched kernels get physical contact geometry today with a one-line `udev` `TAG+="uaccess"` rule instead of waiting for upstream kernel HID drivers (see [docs/hardware/pixart-pixa3854.md](hardware/pixart-pixa3854.md)).
* Whenever a kernel driver already provides native `ABS_MT_TOUCH_MAJOR` and `ABS_MT_TOUCH_MINOR` (or adds it in the future), `evdev_decoder.c` sets `TPP_CONTACT_HAS_ELLIPSE` directly on the contact and core `libtouchpadphysics` uses it with zero extra hardware polling.

---

## 7. Why add lag-compensated smoothing for stick-slip scroll friction?

High-resolution touchpads (`0.01 mm/step`, such as macOS glass or `PIXA3854` unlocked to `96 steps/mm`) eliminate quantization stair-stepping, yet dry or high-friction fingers still show `5` to `15 Hz` stick-slip judder during slow and medium two-finger scrolling. Skin catches on the pad surface for `1` to `2` VSync frames, then releases in a burst, producing frozen frames and visible velocity ripple even at exact `60 Hz` VSync pacing.

Two straightforward filtering designs fail on real fingers:
1. **Plain low-pass filter (steady-state phase lag).** A 1-pole or 2-pole filter with a `35 ms` time constant trails the finger by `35` to `70 ms`, making scrolling feel rubbery and causing visible coasting after fingers stop.
2. **Unconstrained velocity feedforward (backward recoil on stop).** Adding velocity feedforward cancels steady-state lag, but as fingers brake to a halt the estimated velocity drops faster than the filtered position catches up, pulling the scroll output backward by a fraction of a millimeter. On touchpads with a `0.40 mm` firmware deadband (which reduces the effective `reversal_cushion_mm` to `0.0`), that recoil shows up directly on screen.

`libtouchpadphysics` solves both in `scroll_friction_step()` (`scroll_friction_smooth_tau_s`, default `0.035 s` in `tpp_config_default()`, `0.0` to bypass bit-for-bit):

* **Critically damped 2-pole filter with clamped velocity feedforward** attenuates `5` to `15 Hz` stick-slip ripple while matching steady-speed finger position with near-zero lag.
* **Per-axis `bias_mm` no-recoil guard** prevents filtered output from moving opposite the raw delta (zero backward recoil on stop) and absorbs intentional direction reversals continuously via `reversal_snap_mm` without a forward lurch or speed-EMA spike.
* **Raw momentum launch.** Lift-off velocity stays unfiltered so flick inertia and macOS trace parity (`tau_s = 0.0`) remain untouched.

Offline replay on a recorded `PIXA3854` `96 steps/mm` friction session (`firmware_deadband_mm = 0.40 mm`, `tau_s = 0.035 s`) measured:
* **Frozen frames:** down from `5.8%` to `0.6%` (`free_scroll_2f`), `4.9%` to `0.0%` (`scroll_slow_2f`), and `3.7%` to `0.6%` (`scroll_med_2f`).
* **Velocity ripple (CV):** down from `0.438` to `0.371`, `0.604` to `0.471`, and `0.469` to `0.357` across continuous strokes.
* **Backward recoil on stops and stepped reversals:** `0` events across all strokes.

---

## 8. Why keep kernel HID-BPF in `contrib/` and client scroll compat in an optional library?

Two capabilities sit outside core `libtouchpadphysics.so` because they cross licensing, privilege, or client-policy boundaries that core physics must not cross:

* **Below `evdev` (`contrib/hid-bpf/pixart-pixa3854-hires/`, GPL-2.0).** Unlocking PixArt `PIXA3854`'s native `96 steps/mm` tracking requires a Linux `6.12+` HID-BPF `struct_ops` program calling kernel kfuncs (`hid_bpf_hw_request`), which requires root / `bpffs` privilege and a `GPL-2.0` license. Keeping it standalone preserves the MIT license and zero-privilege model of core and `libtouchpadphysics-hardware`. The two coordinate solely through standard `evdev` axis spans (`x_steps`, `y_steps`) and advisory `flock` on shared `hidraw` register writes.
* **Client scroll compatibility (`compat/`, `libtouchpadphysics-compat`, MIT).** Two classes of Linux desktop apps cannot be normalized cleanly with launch flags or `LD_PRELOAD` shims alone. First, XWayland Chromium/CEF clients such as Steam (`steamwebhelper`, Chrome 126 inside the Steam Runtime container) pass through XWayland's `/ 10.0` axis division and CEF's hardcoded `* 120.0` integer-truncating wheel conversion (`12x` speed with no runtime switch or native Wayland fallback). Second, WebKit2GTK 4.x apps (Tauri, Wails) apply a hardcoded `4x` touchpad multiplier and launch un-cancellable kinetic flings on `axis_stop`, and WebKitGTK 6.0 launches the same un-cancellable flings. Maintaining per-app Flatpak `LD_PRELOAD` overrides breaks inside hardened runtimes and cannot help XWayland CEF. Putting rule matching, soname classification, and `wl_fixed_t`-safe scroll quantization in an optional, zero-syscall `libtouchpadphysics-compat` library keeps core physics client-agnostic, leaves physical mice on `libinput` untouched, and lets `libtouchpadphysics-linux` enable automatic compatibility by default (with cached Wayland `/proc/<pid>/maps` probing and user overrides in `~/.config/touchpadphysics/compat.conf`).
