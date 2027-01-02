# Glossary

Plain-English definitions for the touchpad ergonomics, capacitive hardware assist, signal-processing, and Linux/Wayland input terms used across `libtouchpadphysics`. For exact equations and state tables, see [physics-model.md](physics-model.md).

## Touchpad ergonomics and state machines

* **Bezel holdoff (bezel quarantine):** Extending two-finger scroll holdoff from `16 ms` to `122 ms` when fingers land in the top, side, or bottom bezel strips, or sweep sharply upward across the bottom edge. If fingers lift or stay still during that wait, no accidental scroll starts.

  ![Bezel holdoff (bezel quarantine)](images/bezel-holdoff.svg)

* **Button areas:** Dividing the bottom strip (`min(15% of height, 10 mm)`) of a clickpad into virtual left, center middle, and right click zones (`TPP_CLICK_METHOD_BUTTON_AREAS`). Clicking above the bottom strip always emits left click.

  ![Clickpad button areas](images/button-areas.svg)
* **Click breakout (`click_breakout_mm`):** Holding the cursor anchored right after a slow physical clickpad press until the finger moves past a small radius (`2.2 mm`). Stops the cursor from jittering off a button while still allowing click-and-drag.
* **Click-down gain ramp (`click_ramp_s`):** A `0.24 s` smoothstep gain ramp starting when a physical button presses down and applied while the button stays held, so click-and-drag accelerates smoothly instead of jumping. Releasing the button restores `1.0` gain immediately.
* **Clickfinger:** Mapping a physical clickpad switch press (`BTN_LEFT`) to left, right, or middle click based on how many non-palm fingers touch the pad (`1` left, `2` right, `3` middle). Default `click_method` on clickpads (`TPP_CLICK_METHOD_CLICKFINGER`).
* **Clickpad (`is_clickpad`):** A touchpad whose entire surface pivots on a single physical switch (`BTN_LEFT`), as opposed to older pads with separate physical left and right buttons. Linux `evdev` calls this `INPUT_PROP_BUTTONPAD`.
* **Clutching:** Lifting all fingers during a multi-finger drag and placing them back down before `multifinger_drag_timeout_s` (`0.500 s`) expires so you can reposition your hand without releasing `BTN_LEFT`. A quick single-finger tap drops the drag immediately without emitting an extra click.
* **Contact topology transition:** Any frame where fingers land, lift off, or change contact state (such as `1` finger becoming `2`, or hover becoming physical touch). The resampler always passes these frames through verbatim instead of interpolating across them.
* **Direction-reversal cushion (`reversal_cushion_mm`):** A small per-axis deadband (default `±0.1875 mm`) on X and Y independently. Continued motion in the same direction passes through `1:1`; reversing direction absorbs finger wobble before moving backward.
* **Disable-while-typing (DWT):** Temporarily suppressing new pointer movement and taps for `dwt_timeout_s` (`0.300 s`) after a non-modifier key press, while letting active drags, scrolls, and physical clicks continue.
* **Drag-lock:** Keeping `BTN_LEFT` held after lifting your finger during a tap-and-drag so you can reposition your finger and keep dragging. `TPP_DRAG_LOCK_TIMEOUT` holds the button for `0.500 s`; `TPP_DRAG_LOCK_STICKY` holds it until a quick tap or physical click releases it.
* **Edge scrolling:** Single-finger vertical scrolling along the right edge strip (`min(7 mm, 15% of width)`) enabled by `TPP_SCROLL_EDGE`. Shares the scroll curve and momentum pipeline with two-finger scroll while letting you slide left to escape into pointer mode.

  ![Right-edge vertical scrolling](images/edge-scroll.svg)
* **Fingertip landing bloom:** As a soft fingertip presses onto glass, its contact patch flattens and widens, shifting the reported center even though the finger did not move sideways. When hardware reports contact area (`contact.size`), the pointer model detects rapid area growth at low speed and re-anchors to absorb that drift.
* **Firmware deadband (`firmware_deadband_mm`) and compensation:** Spatial hysteresis inside a touchpad controller's firmware that suppresses initial movement from rest (for example `0.40 mm` on PixArt `PIXA3854`). Core subtracts it automatically from portable `tpp_config_t` breakout and reversal targets so hardware and software deadbands do not stack.
* **Middle-button emulation:** Synthesizing `BTN_MIDDLE` from simultaneous left and right clicks: a `50 ms` L+R chord on two-button pads, or clicking with one finger in each bottom half under `TPP_CLICK_METHOD_BUTTON_AREAS`.
* **Multi-finger drag:** Dragging with three fingers (`TPP_MULTIFINGER_DRAG_3_FINGERS`) or four fingers (`TPP_MULTIFINGER_DRAG_4_FINGERS`) to hold `BTN_LEFT` and move the pointer without clicking the switch. Keeps the unselected finger count free for swipes, survives one finger lifting mid-drag, and supports clutching.
* **Pair span guard:** Checking the distance between two contacts before entering two-finger scroll or pinch. Pairs wider than `65 mm` drop the contact closer to an edge (and never start scrolling); interior pairs up to `80 mm` can still start pinch when `pinch_enabled` is true, and once pinch is active the guard is bypassed.

  ![Pair span guard](images/pair-span-guard.svg)
* **Resting-thumb suppression:** Marking a stationary finger parked in the bottom strip as `TPP_ROLE_THUMB` when another finger is active above (or under `BUTTON_AREAS`). Prevents a resting thumb from triggering two-finger scroll or pointer jitter while still allowing button-area clicks.
* **Semantic physics flags (`tpp_physics_flags_t`):** Held behavior bitmask (`MOMENTUM_BRAKE`, `FINE_POINTER`, `FINE_SCROLL`) sent by the compositor via `tpp_set_physics_flags()`. Keeps keyboard keybinding policy in the compositor instead of hardcoding key names inside the physics core.
* **Stale-palm travel guard (`palm_verify_max_travel_mm`):** Default `4.0 mm` travel threshold beyond which core skips async capacitive palm rejection for non-tap contacts, preventing a delayed heatmap read at the old landing spot from falsely palm-locking a moving finger.
* **Tap-and-drag (`tap_drag`):** Tapping once and touching back down within `tap_drag_timeout_s` (`0.180 s`) to press and hold `BTN_LEFT` for dragging windows or selecting text.
* **Touch-catch:** Resting a finger on the touchpad during scroll momentum to stop the coast immediately without triggering a tap-to-click.
* **Touchdown holdoff:** A brief wait after a finger lands before pointer tracking or scrolling unlocks, giving multi-finger touches and accidental grazes time to settle.
* **Two-finger lockout:** Marking contacts that entered two-finger scroll or pinch as `TPP_ROLE_TWO_FINGER_LOCKED_OUT` so lifting one finger slightly before the other does not jump the cursor. Clears on lift or on handoff from multi-finger drag.
* **Two-finger pinch and rotate (`zwp_pointer_gesture_pinch_v1`):** Separating parallel two-finger scrolling from spreading, pinching, or rotating motion inside the hold window. Parallel drags start scrolling with zero added delay; spreading or rotating starts pinch at `scale = 1.0` with cumulative scale, clockwise rotation, and centroid pan.

## Hardware assist and capacitive sensing

* **Adaptive latency tracker (p95 tail):** Tracks the last 20 hardware-assist read durations and uses the 2nd-largest sample (roughly the 95th percentile) so one freak bus stall does not inflate click waits. Enters exponential backoff after 3 consecutive errors and retries once every `5 s` to recover automatically.
* **Calibrated pressure (`pressure`):** Peak capacitance signal normalized against a typical fingertip (`1.0`), not a mechanical force gauge like Force Touch. Faint palm or thumb-heel grazes couple weakly and read below `0.26`.
* **Capacitance heatmap (mutual-capacitance grid):** The 2D grid of sensing electrodes beneath the touchpad glass (for example `19 x 29` on PixArt `PIXA3854`). Each cell reports a signed integer showing how strongly skin is coupled above that square.
* **Contact ellipse (`major_mm`, `minor_mm`, `orientation_rad`):** Physical length, width, and rotation angle of a touch patch on the glass in millimeters, distinct from legacy dimensionless `size`.
* **Fail-open verify ceiling (`tap_verify_ceiling_s`):** Upper limit (`80 ms` default) on how long an unverified tap waits for async hardware telemetry when `tap_drag` is disabled. If hardware latency exceeds the ceiling or enters error backoff, wait drops to `0 ms` so intentional clicks never stall.
* **Hardware assist (`libtouchpadphysics-hardware`):** Optional companion library that reads raw capacitance grids on supported touchpads whose kernel driver omits contact size and pressure, keeping core `libtouchpadphysics.so` strictly zero-syscall. See [hardware-assist.md](hardware-assist.md).
* **Retroactive tap cancellation:** Holding a lifted tap's contact anchors during `TPP_TAP_TAPPED` (`180 ms` under `tap_drag`) or `TPP_TAP_VERIFY_WAIT` (`<= 80 ms`) so delayed capacitive telemetry can silently cancel an accidental palm click before `BTN_LEFT` fires.
* **Row-capped partial SRAM burst:** Stopping a sequential capacitance read a few rows below the lowest demanded finger instead of reading the whole grid. Cuts PixArt I2C read time for upper-pad touches from `~52 ms` to `~23` to `35 ms`.
* **Telemetry demand (`tpp_telemetry_demand_t`):** Pull-driven list of unverified contact positions and host deadlines published by core so hardware-assist drivers send zero bus traffic while idle.
* **Watershed peak clustering:** Fixed-memory grid segmentation in `hardware/src/heatmap.c`. Active cells climb to local peaks; neighboring peaks merge only if the ridge between them (like a mountain pass) stays high (`>= 0.70` of the smaller peak), keeping two fingertips separate while merging broad palms into one blob.

  ![Watershed peak clustering with saddle merging](images/watershed-clustering.svg)

* **Weighted ellipse fit:** Fitting an oval's center, length, width, and angle to a segmented heatmap blob using intensity weights, adjusted for electrode width (Sheppard correction) so a small single-cell touch does not shrink to `0 mm`.

  ![Weighted ellipse fit](images/weighted-ellipse-fit.svg)
* **Zero-syscall core (`nm -D -u` audit):** Core `libtouchpadphysics.so` links only `libm` and invokes no OS syscalls (no `open`, `read`, `ioctl`, threads, or `clock_gettime`). `tests/check_zero_syscalls.py` enforces this automatically on every test run.

## Math and signal processing

* **Clean-room modeling (black-box telemetry):** Deriving physics curves and thresholds purely by measuring physical finger motion against observable screen output, without inspecting proprietary source code or binaries.
* **Clock aliasing (frame-pacing stutter):** Visible surging or judder when an asynchronous touchpad (such as `141 Hz`) feeds a `60 Hz` display directly, causing one display frame to receive two touch packets and the next frame to receive three.
* **Coarse sensor quantization and quantization-box smoothing:** Low-resolution touchpads (such as `12 steps/mm` I2C pads) report slow motion as discrete integer jumps. When a pad's step exceeds `0.025 mm`, FSM 1 tracks each finger smoothly inside its `±0.5`-step rounding corridor so slow pointer motion, scrolling, drags, and swipes stay continuous with zero stop rebound, while fine sensors (`100 steps/mm` or `96 steps/mm`) bypass it bit-for-bit. See [physics-model.md](physics-model.md#2-fsm-1-contact-tracker-and-quantization-box-smoother-srcphysics_modelc).

  ![Quantization-box smoothing on coarse sensors](images/quantization-box.svg)

* **Exponential decay time constant (`tau`):** Characteristic slowdown time (`tau = 0.204 s`) during scroll momentum coasting: after one `tau`, scroll speed decays to roughly `37%` (`1/e`) of its starting speed.
* **Lag-compensated scroll smoothing (`scroll_friction_smooth_tau_s`):** Active-scroll filter in FSM 4 (`0.035 s` default; `0.0` bypasses bit-for-bit) that removes `5` to `15 Hz` fingertip stick-slip chatter on high-friction touchpads while canceling steady-state filter lag and preventing backward recoil on stops. Momentum launch stays unfiltered. See [physics-model.md](physics-model.md#5-fsm-4-unified-scroll-pinchrotate-edge-scroll-and-momentum).

  ![Lag-compensated scroll smoothing for stick-slip friction](images/stick-slip-smoothing.svg)

* **Lookback contact resampler:** Buffers recent sensor frames in a 32-slot ring and samples slightly in the past (`8.5 ms` default) so every display VSync tick has a hardware packet on both sides for clean linear interpolation. See [compositor-frame-timeline.svg](images/compositor-frame-timeline.svg).
* **Rate-independent speed averaging:** Time-based exponential smoothing whose blend weight adapts automatically to the exact elapsed interval between packets, keeping launch velocities consistent across `40` to `240 Hz` sensors.
* **Sensor resolution (`steps/mm`):** Number of discrete integer coordinate steps a touchpad controller reports per millimeter of finger travel over HID and Linux `evdev` (where `input_absinfo.resolution` calls the same metric "units per millimeter"). On a `111.4 mm`-wide pad, `12 steps/mm` spans `1338` integer positions (`0.083 mm/step`), while `96 steps/mm` spans `10704` (`0.0104 mm/step`). Steps are interpolated coordinate increments, not physical capacitive electrode spacing (which is a few millimeters) and not mouse counts per inch (CPI).
* **Smooth three-segment acceleration curve:** One gain curve built from three joined pieces (polynomial precision ramp, straight tangent line, and square-root high-speed taper) with matching value and slope (`C^1`-continuous) at both joins so speed never jumps abruptly.

  ![Smooth three-segment acceleration curve vs flat linear gain](images/accel-curve.svg)
* **Sub-stepped momentum integration:** Advancing scroll momentum in slices no longer than `2 ms` (RK2 midpoint rule) so total coast distance stays within `0.28%` across `60`, `120`, `240 Hz`, and VRR displays.
* **VSync lead tracking:** Measuring how far ahead of display scanout a compositor calls `tpp_tick_vsync()` while idle, then freezing that offset mid-gesture so resampled timestamps stay evenly spaced.

## Linux and Wayland input

* **`ABS_MT_*` slots:** Linux `evdev` Type B multitouch protocol where the kernel assigns each active finger a numbered slot (`ABS_MT_SLOT`), lifetime tracking ID (`ABS_MT_TRACKING_ID`), and coordinates (`ABS_MT_POSITION_X` / `Y`).
* **Client scroll compatibility (`libtouchpadphysics-compat`):** Optional zero-syscall companion library (enabled by default inside `libtouchpadphysics-linux`) providing tiered scroll rule matching, `wl_fixed_t`-safe integer quantization for truncating XWayland CEF clients such as Steam (`steamwebhelper`), and cached Wayland `/proc/<pid>/maps` soname detection for WebKit2GTK 4.x and WebKitGTK 6.0 while skipping Gecko (`libxul.so`) and leaving physical mice untouched. User overrides live in `~/.config/touchpadphysics/compat.conf`.
* **`CLOCK_MONOTONIC` vs. `MSC_TIMESTAMP`:** `CLOCK_MONOTONIC` is a steady kernel clock immune to wall-clock jumps, enabled via `EVIOCSCLOCKID`. Raw `EV_MSC`/`MSC_TIMESTAMP` comes from a 16-bit scan counter that wraps every `6.5536 s` and omits non-touch reports, so `libtouchpadphysics` always uses `CLOCK_MONOTONIC`.
* **`evdev` vs. `libinput`:** `evdev` (`/dev/input/event*`) is the Linux kernel raw input interface; `libinput` is the userspace driver turning `evdev` into desktop events. `libtouchpadphysics` claims only touchpads from `evdev` while leaving mice, keyboards, trackpoints, and tablets on `libinput`.
* **`eventfd`:** Lightweight Linux notification file descriptor used by background hardware-assist threads to wake the compositor event loop without polling.
* **Fallback tick pacer:** `timerfd`-backed watchdog inside `libtouchpadphysics-linux` that keeps touchpad motion and momentum advancing if DPMS, mirroring, or empty-frame throttling suppresses DRM VBlank callbacks, returning seamlessly to VBlank once callbacks resume.
* **Firefox APZ (Async Pan-Zoom):** Firefox's compositor-side scroll engine, which runs its own rolling velocity tracker and kinetic fling unless aborted on high-velocity `wl_pointer::axis_stop` events.
* **HID-BPF resolution unlock (`contrib/hid-bpf/`):** Optional standalone GPL-2.0 Linux `6.12+` BPF `struct_ops` program (`pixart-pixa3854-hires`) that unlocks native `96 steps/mm` (`10704 x 7016`) on PixArt `PIXA3854` touchpads system-wide with zero extra I2C traffic.
* **I2C-HID and `hidraw` (pronounced HID-raw):** Most modern laptop touchpads connect over I2C using the HID protocol. Linux routes standard multitouch packets to `/dev/input/event*` (`evdev`) and raw vendor HID reports (such as PixArt capacitance SRAM bursts) to `/dev/hidraw*`.
* **`libxkbcommon`:** Standalone C library embedded by Wayland compositors to turn raw keycodes into keyboard layouts without owning devices or daemons. `libtouchpadphysics` follows the same design pattern for touchpads.
* **`SYN_REPORT` and `SYN_DROPPED`:** `SYN_REPORT` marks the end of one complete `evdev` hardware packet; `SYN_DROPPED` signals kernel queue overflow requiring slot resynchronization and engine reset.
* **`udev` and `TAG+="uaccess"` (`systemd-logind` / `seatd`):** Session managers let Wayland compositors open `/dev/input/*` without root. A `udev` rule with `TAG+="uaccess"` grants `/dev/hidraw*` read/write access exclusively to the active physical desktop seat for one matching device ID.
* **`uinput`:** Linux kernel virtual input device interface; [rationale.md](rationale.md) explains why a userspace `uinput` daemon cannot emit `WL_POINTER_AXIS_SOURCE_FINGER` directly.
* **VSync, VBlank, and VRR (Variable Refresh Rate):** VBlank is the vertical blanking interval right before scanout; VSync aligns input delivery and `wl_surface::frame` callbacks to that cadence. VRR displays vary the interval between VBlanks dynamically.
* **`WL_POINTER_AXIS_SOURCE_FINGER`, `wl_pointer::axis_stop`, and `suppress_client_fling`:** Wayland marks touchpad scroll deltas as `SOURCE_FINGER` (`1:1` logical pixels across apps) and ends gestures with `axis_stop`. Because Wayland has no `momentum_phase` yet, `tpp_event_scroll_stop_t.suppress_client_fling` tells compositors when to follow `axis_stop` with a cancelled `zwp_pointer_gesture_hold_v1` so Firefox APZ and GTK 4 do not launch a duplicate kinetic fling.
