# Glossary

Plain-English definitions for the touchpad physics, signal processing, and Linux input terms used in `libtouchpadphysics`.

## Touchpad ergonomics and state machines

* **Bezel quarantine:** A brief wait period when two fingers land near the top, side, or bottom edges of the touchpad (such as grazing below the spacebar). If the fingers lift or stay still during the wait, no scroll starts.
* **Button areas (software buttons):** Dividing the bottom strip (`min(15% of height, 10 mm)`) of a single-switch clickpad into virtual left, center middle, and right click zones (`TPP_CLICK_METHOD_BUTTON_AREAS`). Clicking above the bottom strip always emits left click.
* **Click breakout:** Holding the cursor anchored right after a physical clickpad press until the finger moves past a small spatial radius. Prevents the cursor from jittering off a button during a click while still allowing click-and-drag.
* **Clickfinger:** Mapping a physical clickpad switch press (`BTN_LEFT`) to left, right, or middle click based on how many non-palm fingers are touching the pad (`1` left, `2` right, `3` middle). Default `click_method` on clickpads (`TPP_CLICK_METHOD_CLICKFINGER`).
* **Contact topology transition:** A frame where fingers land, lift off, or change contact state (for example, `1` finger becoming `2` fingers, or hover becoming physical touch). The VSync resampler always passes these frames through unchanged instead of interpolating across them.
* **Disable-while-typing (DWT):** Temporarily suppressing new pointer movement and taps for a short window (`dwt_timeout_s`, default `0.300 s`) after a non-modifier keyboard key is pressed, while allowing already active drags or scrolls to finish.
* **Drag-lock:** Keeping `BTN_LEFT` held after lifting your finger during a tap-and-drag so you can reposition your finger on the touchpad and continue dragging. `TPP_DRAG_LOCK_TIMEOUT` holds the button for `tap_drag_lock_timeout_s` (`0.500 s`) unless you tap or resume dragging; `TPP_DRAG_LOCK_STICKY` holds it until a quick tap or physical click releases it.
* **Edge scrolling:** Single-finger vertical scrolling along the right edge strip (`min(7 mm, 15% of width)`) enabled by `TPP_SCROLL_EDGE`. Shares the deadband, scroll acceleration curve, and inertial momentum pipeline with two-finger scroll while allowing leftward escape into pointer mode before scroll unlocks.
* **Fingertip landing bloom:** As a soft fingertip presses onto the touchpad, its contact patch flattens and widens, shifting the reported geometric center even though the finger has not moved sideways. When hardware reports contact area (`contact.size`), the pointer model detects rapid area growth at low speed and re-anchors the starting position to absorb that drift.
* **Middle-button emulation:** Synthesizing `BTN_MIDDLE` from simultaneous left and right clicks. On two-button non-clickpad touchpads, pressing physical left and right within `50 ms` emits `BTN_MIDDLE`; on clickpads in `TPP_CLICK_METHOD_BUTTON_AREAS` mode, it replaces the bottom-center middle zone with two halves where clicking with one finger in each half emits `BTN_MIDDLE`.
* **Pair span guard:** Checking the physical distance between two contacts before entering two-finger scroll. If two contacts are farther apart than a realistic two-finger span (for example, an index finger and a resting palm), the edge-closer contact is ignored.
* **Per-axis deadband (box hysteresis):** A small `±0.1875 mm` cushion around the last anchor position on X and Y independently. Continued motion in the same direction passes through `1:1`; reversing direction absorbs `0.375 mm` of finger wobble before moving backward.
* **Post-click gain ramp:** A short S-curve recovery (smoothstep from `0` to `1`) applied to pointer motion immediately after click breakout unlocks, so drag movement accelerates smoothly instead of jumping.
* **Resting-thumb suppression:** Classifying a stationary finger resting in the bottom strip (`min(15% of height, 10 mm)`) as `TPP_ROLE_THUMB` when another finger is active above (or whenever `TPP_CLICK_METHOD_BUTTON_AREAS` is enabled on a clickpad) so a parked thumb does not trigger two-finger scroll, abort tap-and-drag, or jitter the cursor while still allowing bottom softbutton clicks.
* **Scroll lockout:** Ignoring additional resting contacts (such as a thumb parked near the edge) while an intentional pointer or scroll gesture is already underway.
* **Tap-and-drag:** Tapping once with one finger and touching back down within `tap_drag_timeout_s` (`0.180 s`) to press and hold `BTN_LEFT` on the second touchdown for dragging windows or selecting text. Lifting releases `BTN_LEFT` immediately unless drag-lock is enabled.
* **Touch-down holdoff:** A short minimum time window after a finger lands before pointer tracking or scrolling unlocks, giving multi-finger touches and accidental grazes a moment to settle.
* **Touch-to-catch:** Resting a finger on the touchpad during inertial scroll momentum to stop the coast immediately without triggering a tap-to-click.

## Math and timing

* **Lookback contact resampler:** A small ring buffer that samples the sensor stream slightly in the past (default `8.5 ms`, roughly `1.2x` a typical `140 Hz` touchpad period). Looking back guarantees the resampler has a sensor packet on both sides of each display VSync timestamp so it can linearly interpolate finger positions without beat stutter.
* **Sub-stepped midpoint integration (RK2):** Advancing scroll momentum in slices no longer than `2 ms`, evaluating deceleration halfway through each slice, and averaging start and end speed to compute distance. Keeps total scroll distance consistent across `60 Hz`, `120 Hz`, `240 Hz`, and variable refresh rate (VRR) displays.
* **Three-segment `C¹` acceleration curve:** A single smooth gain curve made of three joined pieces (polynomial ramp for slow precision, straight tangent line for medium travel, and square-root taper at high speed) whose value and slope match at both joins so pointer or scroll speed never jumps abruptly.
* **Zero-order-hold (ZOH) exponential smoothing:** A time-based running average of finger speed whose blend factor (`1 - e^(-dt/tau)`) adapts to the exact elapsed hardware interval `dt`, assuming speed stayed constant across that packet interval. Chaining two identical stages (a 2-stage ZOH filter) smooths single-frame lift-off noise identically across `40` to `240 Hz` sensors.

## Linux and Wayland input

* **`ABS_MT_*` slots:** Linux `evdev` Type B multitouch protocol where the kernel assigns each active finger a numbered slot (`ABS_MT_SLOT`), a unique lifetime ID (`ABS_MT_TRACKING_ID`), and millimeter-scaled coordinates (`ABS_MT_POSITION_X` / `Y`).
* **`SYN_REPORT` and `SYN_DROPPED`:** `SYN_REPORT` marks the end of one complete `evdev` hardware packet. `SYN_DROPPED` warns userspace that the kernel event queue overflowed and slot states must be resynchronized.
* **`WL_POINTER_AXIS_SOURCE_FINGER` and `wl_pointer::axis_stop`:** Wayland pointer events telling clients that a scroll stream comes from fingers on a touchpad (interpreted `1:1` as logical pixels across both native Wayland apps and Firefox/Gecko) and signaling when the scroll stream has finished.
