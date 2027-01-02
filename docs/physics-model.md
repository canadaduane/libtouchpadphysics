# Inside the physics and signal-processing pipeline

This document explains how `libtouchpadphysics` turns raw multitouch frames into macOS-matched pointer motion, smooth scrolling, inertial momentum, gestures, and tap/click events. It is written for engineers curious about the algorithms, physics tuners using [touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h), and contributors editing `src/`.

For the system-level architecture, module boundaries, and invariants, read [foundation.md](foundation.md). For plain-English definitions of terms used below, see [glossary.md](glossary.md).

---

## 1. Lookback contact resampler (`src/resampler.c`)

Touchpad sensors report asynchronously at `40` to `240 Hz`, while Wayland compositors present on `60` to `240 Hz` or VRR display VBlanks. The resampler buffers up to `32` recent sensor frames and converts irregular hardware arrivals into a single monotonic `t_sample` timeline before any state machine runs.

### Idle-only VSync lead tracking

A compositor ticks `tpp_tick_vsync(target_present_ns, now_ns)` ahead of actual scanout. The resampler tracks that scheduling lead:

1. Compute `cur_lead = clamp(target_present_ns - now_ns, 0, 25 ms)`.
2. On the first tick, initialize `vsync_lead_ns = cur_lead`.
3. On subsequent ticks while **idle** (`last_n_contacts == 0`), raise `vsync_lead_ns` immediately to `cur_lead` whenever `cur_lead > vsync_lead_ns` and decay it downward slowly with an EMA (`alpha = 0.05`).
4. While fingers are touching, freeze `vsync_lead_ns` so `t_sample = target_present_ns - (vsync_lead_ns + lookback_ns)` stays uniform throughout a gesture.

Default `lookback_ns` is `8.5 ms` (`TPP_DEFAULT_LOOKBACK_NS`, configurable up to `100 ms`). In [src/engine.c](../src/engine.c), `tpp_tick_vsync()` feeds every resampled frame (each with `frame.t_ns <= t_sample`), then steps multi-finger drag timers, `tap_click` timers, and scroll momentum on that exact same `t_sample` timestamp so timers and contact transitions never cross out of order.

### Topology transitions and interpolation rules

The resampler never interpolates across finger landings, lift-offs, or contact-state transitions (`MAKE_TOUCH -> TOUCHING`, `TOUCHING -> BREAK_TOUCH`, hover changes):

* **1-to-1 `(id, state)` bijection:** Two adjacent frames share topology only when they have the same `n_contacts` and a 1-to-1 bijection matching both `id` and `state` (checked with a bitmask guarded by `_Static_assert(TPP_MAX_CONTACTS <= 32)`).
* **Interior frame elision:** Steady-motion interior frames strictly before the current interpolation bracket are skipped when their topology matches both neighbors. Topology boundaries pass through verbatim in arrival order.
* **Monotonic `hw_t_ns` gate:** Frames with non-increasing `hw_t_ns` are skipped, except `hw_t_ns == last_fed_hw_ns` is permitted on topology transitions so same-timestamp arrivals never drop `MAKE_TOUCH` or `BREAK_TOUCH`.
* **Buffer saturation safety:** If the output buffer (`max_out`) fills, `tpp_resampler_sample()` returns early before advancing `fed_seq` or `last_fed_hw_ns` so no transition is dropped.
* **Interpolation details:** Linear interpolation runs only when the bracketing gap is at most `25 ms` (`TPP_RESAMPLER_MAX_INTERP_GAP_NS`). Positions `(x_mm, y_mm)` and `hw_t_ns` interpolate linearly. Optional metrics (`size`, `major_mm`, `minor_mm`, `pressure`) interpolate only when both endpoints carry the corresponding presence flag. `orientation_rad` interpolates along the shortest arc on the mod-pi circle `(-pi/2, pi/2]`. `TPP_CONTACT_FW_PALM` is ORed from both endpoints so a firmware palm flag on either side is never lost.

---

## 2. FSM 1: Contact tracker and quantization-box smoother (`src/physics_model.c`)

FSM 1 runs on every frame ahead of routing and gestures. It separates raw-coordinate classification from coarse-sensor position smoothing.

### Eight contact roles and three-pass classification

Every tracked contact carries an explicit role (`tpp_contact_role_t`):

`ABSENT`, `PRE_TOUCH`, `PALM_EDGE`, `PALM_LOCKED`, `THUMB`, `EDGE_SCROLL`, `ACTIVE`, `TWO_FINGER_LOCKED_OUT`.

Classification runs in three passes using **raw** (unsmoothed) coordinates so smoothing lag never delays palm or edge decisions:

1. **Gather and slot pack:** Touching contacts (`MAKE_TOUCH`, `TOUCHING`, `BREAK_TOUCH`) are packed ahead of hovering contacts (`START_IN_RANGE`, `HOVER`) so hover chatter cannot evict live fingers at `TPP_MAX_CONTACTS`.
2. **Classify metric palms, pairs, and resting thumbs:**
   * **Metric palm priority (`tpp_model_classify_palm_metrics`):** Checks `TPP_CONTACT_FW_PALM` first, then `TPP_CONTACT_HAS_ELLIPSE` (`major_mm >= 22.0 mm`), then legacy `TPP_CONTACT_HAS_SIZE` (`size > 1.85`, suppressed whenever `HAS_ELLIPSE` is present), and finally `TPP_CONTACT_HAS_PRESSURE` (`pressure < 0.26`).
   * **Resting thumb detection:** A stationary contact in the bottom strip (`min(15% of pad height, 10 mm)`) is classified as `THUMB` when another finger is active above (`> strip_h + 10 mm`), or whenever `TPP_CLICK_METHOD_BUTTON_AREAS` is active on a clickpad. New resting-thumb classification is suppressed while multi-finger drag is holding or pinch is active.
3. **Apply explicit role transitions:**
   * `PALM_LOCKED` is irreversible for the contact's lifetime.
   * `PALM_EDGE -> ACTIVE` if the contact escapes inward past `palm.edge_x_mm` (`12 mm`) or pairs with another finger within `palm.pair_exempt_mm` (`45 mm`).
   * `THUMB -> ACTIVE` if the contact moves more than `4 mm` from its touchdown origin or leaves the bottom strip.
   * `EDGE_SCROLL -> ACTIVE` if the contact escapes `3 mm` leftward out of the right edge strip (`min(15% of pad width, 7 mm)`) while scroll is not yet active, or if `scroll_method` changes away from `TPP_SCROLL_EDGE`.
   * `ACTIVE -> THUMB` if a stationary contact in the bottom strip is joined by an upper finger.
   * Across brief hover bounces (`START_IN_RANGE` / `HOVER`), `PALM_LOCKED`, `TWO_FINGER_LOCKED_OUT`, and `THUMB` persist.

### Per-contact quantization-box constant-velocity observer

![Quantization-box smoothing on coarse sensors](images/quantization-box.svg)

Coarse I2C sensors such as `12 counts/mm` touchpads (`0.083 mm` step size) report slow finger travel as alternating zero-motion frames and discrete integer jumps. An earlier design placed a One-Euro filter on the two-finger scroll centroid in FSM 4, which left single-finger pointer gain pumping, multi-finger drag jitter, and swipe jitter unaddressed. Moving the smoother into FSM 1 solved all four modes at once.

* **Activation:** Enabled independently per axis whenever `step_mm = dim_mm / counts > smooth.min_step_mm` (`0.025 mm`) and `smooth.min_cutoff_hz > 0.0`. Fine sensors (`100 counts/mm` macOS pads or `96 cpi` HID-BPF-unlocked PixArt pads) bypass the smoother bit-for-bit.
* **Phase-locked 2D cutoff:** Both axes share one `50 ms` 2D speed EMA that sets `cutoff_hz = min_cutoff_hz + cutoff_slope * speed_ema` (`3.0 Hz + 0.35 Hz/(mm/s)`), preventing X/Y phase skew on diagonal motion.
* **Quantization-box dynamics:** Each raw coordinate defines the rounding interval `[raw - 0.5 * step_mm, raw + 0.5 * step_mm]`:
  * **Outside the box:** Runs an exact zero-order-hold (ZOH) step of a critically damped constant-velocity observer (`de/dt = -2 * omega * e + v`, `dv/dt = -omega^2 * e`), clamped within `±step_mm` of the raw coordinate.
  * **Inside the box:** Advances monotonically along the estimated velocity while braking exponentially against the far wall (`headroom * exp(-travel / headroom)`) and decaying velocity (`0.6 * 55 ms`). When the finger stops, output settles cleanly to `0.0 pt` with zero backward rebound.

---

## 3. FSM 2: Mode router and two-finger span guard

![Pair span guard](images/pair-span-guard.svg)

FSM 2 routes eligible contacts into `IDLE`, `POINTER`, `TWO_FINGER`, `EDGE_SCROLL`, `GESTURE` (3+ fingers), or `MULTIFINGER_DRAG`. Two ordering dependencies govern routing:

1. **FSM 5 transitions run before FSM 2.** If multi-finger drag owns the contacts (`ARMED`, `ACTIVE`, `LIFT_DEBOUNCE`), FSM 2 routes directly to `MULTIFINGER_DRAG`, letting `3 -> 2` finger drag continuity bypass the two-finger span guard.
2. **Two-finger span guard runs inside FSM 2, before momentum touch-catch.** When two eligible contacts land farther apart than `palm.scroll_max_span_mm` (`65 mm`):
   * If either contact sits in the side palm margin or bottom strip, FSM 2 drops the contact closer to the edge and routes the remaining finger as `POINTER` (preventing a wide palm+finger pair from cancelling coasting momentum or starting scroll).
   * If both contacts are interior and `pinch_enabled` is true, touchdown accepts spans up to `pinch.max_touchdown_span_mm` (`80 mm`) in `HOLD_TWO_FINGER_PINCH_ONLY`.
   * Once pinch is already active (`TPP_SCROLL_ACTIVE_PINCH`), the span guard is bypassed completely so wide zoom-in gestures never abort.

---

## 4. FSM 3: Single-finger pointer

FSM 3 has four explicit states (`IDLE`, `TOUCHDOWN_LOCKED`, `CLICK_LOCKED`, `TRACKING`):

* **Second-finger hover pre-freeze:** When `scroll_method == TPP_SCROLL_TWO_FINGER` and a second non-palm, non-thumb contact within span is hovering, FSM 3 freezes cursor output and re-anchors `anchor_mm` so placing a second finger to scroll does not nudge the pointer.
* **Landing-bloom re-anchor:** In `TOUCHDOWN_LOCKED`, if hardware reports `HAS_SIZE` and area grows faster than `ptr.bloom_rate` (`4.5 /s`) while instantaneous speed stays below `ptr.bloom_max_mm_s` (`35 mm/s`), FSM 3 re-anchors `anchor_mm` to absorb fingertip flattening shift.
* **Speed-adaptive touchdown breakout:** Unlock travel blends linearly from effective `pointer_touchdown_mm` (`0.90 mm` before firmware compensation) down to `ptr.touchdown_fast_mm` (`0.25 mm`) across `15` to `80 mm/s`, gated by `ptr.holdoff_s` (`14 ms`).
* **Click stability lock:** On physical press (`tpp_model_notify_click(pressed = true)`), FSM 3 enters `CLICK_LOCKED` (holding cursor movement until travel exceeds `ptr.click_breakout_mm = 2.2 mm`) only if `mode == POINTER` and the pointer is in `TOUCHDOWN_LOCKED`, has no speed estimate yet, or is moving slower than `10.0 mm/s`. Fast click-and-drag movements skip the lock.
* **Click-down gain ramp:** `click_down_ns` is recorded on button **press** and cleared to `0` on **release**. While `button_down` is held in `TRACKING`, pointer gain multiplies by `smoothstep(0.0, click_ramp_s, t_ns - click_down_ns)` (`click_ramp_s = 0.24 s`), easing smoothly into click-and-drag. Releasing the button restores `1.0` gain immediately and unlocks `CLICK_LOCKED` back to `TRACKING`.
* **Sub-ms burst accumulation:** Frames separated by `dt_s < 1 ms` return early without advancing `prev_hw_ns` or `prev_pos_mm`, preventing noise spikes from back-to-back timestamps.
* **Acceleration curve (`tpp_curve_t`) vs. flat gain:** `TPP_ACCEL_ADAPTIVE` evaluates one `C^1`-continuous three-segment curve (cubic/quadratic/linear polynomial for low speed, matched tangent line for medium travel, and matched square-root taper at high speed, capped at `max_gain`). `TPP_ACCEL_FLAT` applies a constant speed-independent gain. Both profiles share the per-axis direction-reversal cushion (`reversal_cushion_mm`).

![Smooth three-segment acceleration curve vs flat linear gain](images/accel-curve.svg)

---

## 5. FSM 4: Unified scroll, pinch/rotate, edge scroll, and momentum

Active scroll, pinch/rotate, edge scroll, and inertial momentum live in one 10-state FSM (`tpp_scroll_state_t`) sharing a tagged union (`tpp_scroll_payload_t` with arms `active`, `pinch`, and `momentum`) plus external `cancel_memory`:

`IDLE`, `HOLD_TWO_FINGER_NORMAL`, `HOLD_TWO_FINGER_BEZEL`, `HOLD_TWO_FINGER_PINCH_ONLY`, `HOLD_EDGE`, `ACTIVE_TWO_FINGER`, `ACTIVE_EDGE`, `ACTIVE_PINCH`, `MOMENTUM_RAMP`, `MOMENTUM_COAST`.

Making these states mutually exclusive in a single tagged union guarantees that stale scroll, pinch, or momentum fields cannot leak across transitions.

### Hold classification and bezel quarantine

![Bezel holdoff (bezel quarantine)](images/bezel-holdoff.svg)

* **Bezel quarantine (`classify_bezel_quarantine`):** Extends the two-finger holdoff from `16 ms` to `bezel_holdoff_s` (`122 ms`) when either finger lands inside the top (`1.9 mm`) or side (`0.8 mm`) bezel strip, when both fingers land inside the bottom (`1.0 mm`) strip, or when a fast upward entry sweeps onto the pad from across the bottom bezel (`min_birth_y_mm <= 1.4 mm`, back-projected origin `<= 1.35 mm` over `14 ms`, upward entry speed `>= 21 mm/s`).
* **Parallel vs. pinch/rotate classification (`classify_two_finger_hold`):** Compares centroid translation `trans_mm` against relative finger deformation `rel_mm = |dp1 - dp0|`:
  * **Pinch unlocks** when `(!scroll_allowed || rel_mm > 1.5 * trans_mm)`, finger separation is at least `5.0 mm`, and either radial distance changes by at least `2.0 mm` or chord angle rotates by at least `12 deg` with `>= 3.5 mm` arc travel (and opposing or anchored vectors `dp0 . dp1 <= 0` when scroll is also allowed).
  * **Scroll unlocks** when `scroll_allowed`, `trans_mm >= eff_scroll_touchdown_mm`, and `rel_mm <= 1.5 * trans_mm`.
  * Parallel two-finger scrolls pay zero extra hold delay when `pinch_enabled` is true.
  * When two fingers enter `TWO_FINGER`, FSM 4 marks both contact IDs `TWO_FINGER_LOCKED_OUT` in FSM 1 so lifting one finger slightly before the other never jumps the cursor.

### Active scroll smoothing and gain

![Lag-compensated scroll smoothing for stick-slip friction](images/stick-slip-smoothing.svg)

* **Velocity-feedforward stick-slip smoother (`scroll_friction_step`, `scroll_friction_smooth_tau_s = 0.035 s`):**
  * Setting `scroll_friction_smooth_tau_s = 0.0` bypasses the filter bit-for-bit.
  * Runs a critically damped 2-pole ZOH position filter (`tau_eff`) paired with a smoothed velocity feedforward term (`k_ff * 2 * tau_eff * v_slow`, `k_ff = 0.90`, `v_slow` EMA at `120 ms`) to cancel steady-state ramp lag.
  * Bounds forward lead to `max_lead_mm = 0.25 mm`, snaps residual lag cleanly on intentional direction reversals (`reversal_snap_mm = 0.15 mm`), tightens time constants during stillness (`|v_fast| < 1.2 mm/s` for `70 ms`), and absorbs any backward retreat into a per-axis `bias_mm` offset so abrupt stops produce zero backward recoil even when `firmware_deadband_mm` reduces effective `reversal_cushion_mm` to `0.0`.
  * Feeds active scroll speed and deadband calculation, while **momentum launch velocity continues reading raw `inst_vel`** so flick calibration stays untouched.
* **Slow-scroll floor (`eval_scroll_gain`):** Blends a linear slow-scroll floor (`210 pt/s * clamp(v / 9 mm/s, 0, 1)`) with `scroll.curve(v) * v` using a smooth `L3`-norm `(floor_rate^3 + base_rate^3)^(1/3)`.

### Lift-off velocity estimation and momentum integration

* **Peel-off suppression and `BREAK_TOUCH`:** When `min_size < 0.18` during a fast lift with speed drop `< 75%` or direction reversal, launch filters freeze to ignore rolling-fingertip distortion. On `BREAK_TOUCH` exit, one final scroll delta emits if contact size `>= 0.115` without altering launch velocity.
* **Adaptive launch averaging:** Blends a fast 2-pole ZOH filter (`6 ms`) toward a slower 1-pole EMA (`45 ms`) as active scroll duration grows from `260 ms` to `420 ms`. A stationary pause longer than `80 ms` before lift zeroes launch velocity.
* **Launch gating and cancel memory:** Model-level launch gating requires `momentum_enabled`, no held `MOMENTUM_BRAKE`, `n_eligible <= 1` for two-finger scroll (so staggered `2 -> 1` lifts launch immediately) or `0` for edge scroll, and raw lift speed `>= 33.5 mm/s`. Cross-axis drift below `axis_lock_ratio = 0.32` is suppressed. Touch-catching active momentum stores the normalized direction in `cancel_memory` for `0.50 s`; reversing against it resets active scroll speed EMA on unlock and scales the next launch by `0.93`.
* **Single-finger catch debounce:** Two eligible fingers stop momentum immediately (`TPP_SCROLL_STOP_TOUCH_CAUGHT`). A single finger stops momentum only after `saw_full_lift` and `> 50 ms` since launch so lift-off bounce does not cancel a flick.
* **Sub-stepped RK2 midpoint integration (`tpp_model_step_momentum`):** Advances in sub-steps of at most `2 ms`, splitting exactly at `ramp_s = 50 ms`:
  * **`MOMENTUM_RAMP` (`0` to `50 ms`):** Velocity stays constant at launch speed while displacement scales by a trapezoidal ramp starting at `0.72` (boosting linearly above `4000 pt/s` up to `1.60` for high-speed flicks).
  * **`MOMENTUM_COAST` (`> 50 ms`):** Integrates deceleration with the 2nd-order midpoint rule using speed-blended `tau(v)` (`0.134 s` at `<= 55 pt/s`, blending to `0.204 s` at `>= 260 pt/s`), capped at `19500 pt/s^2`, with exact linear sub-step truncation when speed crosses `stop_pt_s = 11.0 pt/s`.

---

## 6. FSM 5: Multi-finger drag

FSM 5 (`TPP_MULTIFINGER_DRAG_3_FINGERS` or `4_FINGERS`) keeps the unselected finger count available for Wayland swipes. It uses seven explicit states:

1. **`IDLE` / `LOCKED_OUT`:** Waits for the exact configured finger count without locking out on lower counts.
2. **`ARMED`:** Holds for `20 ms` and `1.8 mm` of centroid travel so multi-finger taps, clickfinger presses, and higher-finger transitions work normally.
3. **`ACTIVE`:** Emits `BTN_LEFT(Pressed)` through `tap_click.c`, clears `TWO_FINGER_LOCKED_OUT` in FSM 1, and tracks centroid deltas through the shared `pointer_track_step()` ballistics (including `FINE_POINTER` scaling). Continues dragging down to `required - 1` fingers (`3 -> 2` or `4 -> 3`) without span-guard collapse.
4. **`LIFT_DEBOUNCE`:** Holds for `40 ms` (or `2.0 mm` of single-finger movement, which transitions cleanly to pointer handoff) when fingers drop below `required - 1`.
5. **`WAIT_RELEASE`:** Holds `BTN_LEFT` across a full lift for `multifinger_drag_timeout_s` (`0.500 s` default; `0.0` releases immediately) to allow hand clutching.
6. **`WAIT_RESUME`:** Allows `90 ms` for staggered re-landing of fingers back onto the pad while protecting against a resting thumb in the bottom strip aborting resume. A quick single-finger tap during the clutch window drops the drag cleanly without emitting an extra click.

---

## 7. Tap and button arbiter (`src/tap_click.c`)

`tap_click.c` is the **sole owner of `TPP_EVENT_BUTTON`** across taps, tap-and-drag, drag-lock, multi-finger drag, clickfinger, software button areas, left-handed swapping, and middle-button emulation. It takes narrow filtered contact views rather than `tpp_model_t *`:

* **Distinct contact filters (`src/engine.c`):** Tap recognition sees only `ACTIVE | TWO_FINGER_LOCKED_OUT` contacts (excluding `THUMB`, `PALM_EDGE`, and `EDGE_SCROLL`), whereas button-area click resolution sees every contact except `PALM_LOCKED` so a thumb resting in the bottom strip still selects softbutton zones.
* **Ten tap states:** `IDLE`, `TOUCHING`, `DEAD`, `TAPPED`, `VERIFY_WAIT`, `DRAGGING_OR_DOUBLETAP`, `DRAGGING`, `DRAGGING_WAIT`, `DRAGGING_OR_RELEASE`, and `MULTIFINGER_DRAG`.
  * Single-finger taps with `tap_drag` enabled enter `TAPPED` (`180 ms`), keeping contact anchors alive for async hardware-assist palm cancellation (never early-releasing, because `tap_drag` needs the second-touch window).
  * Multi-finger taps, or single-finger taps with `tap_drag` disabled, enter `VERIFY_WAIT` bounded by `touchdown_ns + active_verify_window_ns` (`<= 80 ms`). Confirmed fingertip telemetry releases the click early; a new finger landing flushes the tap open so fast typing/tapping never loses clicks.
  * Enabling `tap_to_click` while contacts are already down holds `TPP_TAP_DEAD` until all fingers lift, preventing spurious clicks on toggle.
  * Synchronous or asynchronous `PALM_LOCKED` classification cancels anchored contacts in `TOUCHING`, `TAPPED`, `VERIFY_WAIT`, and active tap-drag states (`DRAGGING_OR_DOUBLETAP`, `DRAGGING`, `DRAGGING_OR_RELEASE`, emitting `BTN_LEFT(Released)`).
* **Physical click handoff:** Clicking the physical switch during tap-drag or `MULTIFINGER_DRAG` transfers the held `BTN_LEFT` cleanly without emitting a duplicate press, or releases `BTN_LEFT` ahead of `BTN_RIGHT`/`BTN_MIDDLE`.
* **Six middle-button-emulation states:** `IDLE`, `LEFT_MAYBE`, `RIGHT_MAYBE`, `BOTH`, `LEFT_UP`, and `RIGHT_UP` implement a `50 ms` L+R chord on dedicated two-button pads (`LEFT_UP`/`RIGHT_UP` absorb the trailing release) and a two-zone L+R chord on `BUTTON_AREAS` clickpads.
* **Config-change reconciliation:** Disabling `tap_to_click` cancels pending `TAPPED`/`VERIFY_WAIT`; disabling `tap_drag` alone flushes a pending `TAPPED` click; disabling `tap_drag_lock` during `DRAGGING_OR_RELEASE` promotes to `DRAGGING` until lift.

---

## 8. Portable deadband compensation and low-level tuning

Touchpad controllers apply different amounts of firmware hysteresis before reporting motion (for example, `0.40 mm` on PixArt `PIXA3854`). `tpp_config_t` stores portable physical targets:

* `pointer_touchdown_mm = 0.90 mm`
* `scroll_touchdown_mm = 1.62 mm`
* `reversal_cushion_mm = 0.1875 mm`

Core subtracts `tpp_device_info_t.firmware_deadband_mm` from each target in `resolve_effective_deadbands()`. For non-zero touchdown targets, effective breakout clamps to a `min(0.05 mm, target_mm)` tap-safety floor so compensated sensors unlock on the first reported movement without turning stationary taps into cursor drift. `reversal_cushion_mm` clamps at `0.0`.

### Tuning API (`touchpadphysics-tuning.h`) and trace replay

[include/touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h) exposes `tpp_curve_t`, eight per-FSM parameter sub-structs (`palm`, `smooth`, `ptr`, `scroll`, `friction`, `momentum`, `pinch`, `telemetry`), and `sizeof`-guarded accessors:

* `tpp_params_default(params, sizeof(*params))`
* `tpp_params_validate(params, sizeof(*params))`
* `tpp_engine_get_params(eng, out, sizeof(*out))`
* `tpp_engine_set_params(eng, params, sizeof(*params))`

Device geometry, `firmware_deadband_mm`, `natural_scroll`, and portable deadband targets stay owned by `tpp_device_info_t` and `tpp_config_t`, so replacing `tpp_params_t` never overwrites them.

To verify changes against the 52 recorded macOS sessions, build with `-Dtrace_replay=true` and run [tools/replay_traces.py](../tools/replay_traces.py) (see [engineering-practices.md](engineering-practices.md#6-build-system-testing-and-verification)).
