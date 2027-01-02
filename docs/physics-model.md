# Inside the physics and signal-processing pipeline

This guide explains how `libtouchpadphysics` turns raw multitouch frames into macOS-matched pointer motion, smooth scrolling, inertial momentum, gestures, and tap/click events. It is written for engineers studying the algorithms, tuning parameters through [touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h), or editing `src/`.

For system-level boundaries and invariants, see [foundation.md](foundation.md). For plain-English definitions of terms used below, see [glossary.md](glossary.md).

---

## The big picture

Every time fingers touch the glass, `libtouchpadphysics` processes the frame in three plain steps: align time and clean the contacts, route the frame to one physical motion mode, and arbitrate every button click in one place.

![Physics and signal-processing pipeline overview](images/physics-pipeline-overview.svg)

1. **Align time and clean the contacts.** The lookback resampler projects irregular `40` to `240 Hz` sensor frames onto the display's VSync timeline (`t_sample`). The first finite state machine ("FSM 1") rejects palms, resting thumbs, and edge grazes on raw coordinates, then smooths stair-stepping on coarse touchpads.
2. **Route to one physical motion mode.** FSM 2 checks active finger count and the two-finger span guard, then sends the frame to exactly one mode: single-finger pointer (FSM 3), two-finger scroll/pinch/momentum or edge scroll (FSM 4), three- or four-finger swipe gestures, or multi-finger drag (FSM 5).
3. **Arbitrate every click in one place.** `tap_click.c` watches filtered contacts from FSM 1 alongside physical switch presses and `BTN_LEFT` holds from FSM 5, keeping every button press and release balanced inside the same ordered Wayland event batch.

| Stage | Source file | What it does |
| --- | --- | --- |
| **Lookback resampler** | `src/resampler.c` | Aligns irregular `40` to `240 Hz` sensor frames onto one monotonic VSync timeline (`t_sample`). |
| **FSM 1: Contacts** | `src/physics_model.c` | Classifies palms, thumbs, and edge contacts on raw coordinates, then smooths coarse sensors. |
| **FSM 2: Mode router** | `src/physics_model.c` | Applies the two-finger span guard and routes contacts to pointer, scroll, pinch, swipe, or drag. |
| **FSM 3: Pointer** | `src/physics_model.c` | Runs single-finger breakout, click lock, click-down ramp, and the `C^1` acceleration curve. |
| **FSM 4: Scroll & momentum** | `src/physics_model.c` | Handles two-finger scroll, edge scroll, pinch/rotate, stick-slip smoothing, and RK2 coasting. |
| **FSM 5: Multi-finger drag** | `src/physics_model.c` | Manages three- or four-finger drag arming, `3 -> 2` continuity, and clutch windows. |
| **Tap & button arbiter** | `src/tap_click.c` | Owns every `BTN_*` press and release across taps, tap-drag, clickfinger, button areas, and middle-emu. |

---

## 1. Lookback contact resampler (`src/resampler.c`)

Touchpad sensors report asynchronously at `40` to `240 Hz`, while displays scan out at `60` to `240 Hz` or variable refresh rate. The resampler buffers up to `32` recent sensor frames and projects them onto one monotonic `t_sample` timestamp before any state machine runs.

![Lookback contact resampler timeline](images/lookback-resampler.svg)

### Idle-only VSync lead tracking

A compositor calls `tpp_tick_vsync(target_present_ns, now_ns)` ahead of actual scanout. The resampler measures that scheduling lead without letting jitter distort active gestures:

1. Compute `cur_lead = clamp(target_present_ns - now_ns, 0, 25 ms)`.
2. On the first tick, initialize `vsync_lead_ns = cur_lead`.
3. While idle (`last_n_contacts == 0`), raise `vsync_lead_ns` immediately whenever `cur_lead > vsync_lead_ns`, and decay it downward slowly with an EMA (`alpha = 0.05`).
4. While fingers touch the pad, freeze `vsync_lead_ns` so `t_sample = target_present_ns - (vsync_lead_ns + lookback_ns)` advances smoothly at the display cadence.

Default `lookback_ns` is `8.5 ms` (`TPP_DEFAULT_LOOKBACK_NS`, configurable up to `100 ms`). In [src/engine.c](../src/engine.c), `tpp_tick_vsync()` feeds all resampled frames up to `t_sample`, then steps multi-finger drag timers, `tap_click` timers, and scroll momentum on that exact same `t_sample` so frames and timers never cross out of order.

### Topology transitions and interpolation rules

The resampler never interpolates across finger landings, lift-offs, or contact-state transitions (`MAKE_TOUCH -> TOUCHING`, `TOUCHING -> BREAK_TOUCH`, or hover changes):

* **1-to-1 `(id, state)` bijection:** Adjacent frames share topology only when they have the same `n_contacts` and a 1-to-1 match on both `id` and `state` (checked with a bitmask guarded by `_Static_assert(TPP_MAX_CONTACTS <= 32)`).
* **Interior frame elision:** Steady-motion frames strictly before the current interpolation bracket are skipped when their topology matches both neighbors. Topology boundaries pass through verbatim in arrival order.
* **Monotonic `hw_t_ns` gate:** Non-increasing `hw_t_ns` frames are dropped, except `hw_t_ns == last_fed_hw_ns` is allowed on topology transitions so same-timestamp landings or lifts are preserved.
* **Buffer saturation safety:** When the output buffer (`max_out`) fills, `tpp_resampler_sample()` returns early before advancing `fed_seq` or `last_fed_hw_ns` so no transition is lost.
* **Position and timestamp interpolation:** Linear interpolation runs only when the bracketing gap is at most `25 ms` (`TPP_RESAMPLER_MAX_INTERP_GAP_NS`). Coordinates `(x_mm, y_mm)` and `hw_t_ns` interpolate linearly.
* **Optional metric interpolation:** `size`, `major_mm`, `minor_mm`, and `pressure` interpolate only when both endpoints carry the corresponding presence flag. `orientation_rad` interpolates along the shortest arc on `(-pi/2, pi/2]`. `TPP_CONTACT_FW_PALM` is ORed from both endpoints so firmware palm flags are never lost.

---

## 2. FSM 1: Contact tracker and quantization-box smoother (`src/physics_model.c`)

FSM 1 runs on every frame before mode routing. It classifies palms, thumbs, and edge contacts on **raw** (unsmoothed) coordinates so smoothing lag never delays rejection, then smooths coarse sensors per contact.

### Eight contact roles

| Role (`tpp_contact_role_t`) | Meaning and exit rule |
| --- | --- |
| `ABSENT` | Unused tracking slot. |
| `PRE_TOUCH` | Hovering contact (`START_IN_RANGE` or `HOVER`) before physical touchdown. |
| `PALM_EDGE` | Contact landed inside the side palm margin (`palm.edge_x_mm`, `12 mm`). Promotes to `ACTIVE` if it moves inward past the margin or pairs within `palm.pair_exempt_mm` (`45 mm`). |
| `PALM_LOCKED` | Confirmed palm from firmware flag, ellipse size, low pressure, or async telemetry. Irreversible for the contact's lifetime. |
| `THUMB` | Stationary contact resting in the bottom strip. Promotes to `ACTIVE` if it moves more than `4 mm` from touchdown or leaves the bottom strip. |
| `EDGE_SCROLL` | Contact landed in the right edge strip (`min(15% width, 7 mm)`) when `scroll_method == TPP_SCROLL_EDGE`. Promotes to `ACTIVE` if it escapes `3 mm` leftward before scroll starts, or if `scroll_method` changes. |
| `ACTIVE` | Normal eligible finger. Demotes to `THUMB` if stationary in the bottom strip when an upper finger lands. |
| `TWO_FINGER_LOCKED_OUT` | Finger that participated in a two-finger interaction. Stays locked out of single-finger pointer motion after staggered lift-off. |

Across brief hover bounces (`START_IN_RANGE` or `HOVER`), `PALM_LOCKED`, `TWO_FINGER_LOCKED_OUT`, and `THUMB` persist.

### Three-pass raw classification

1. **Gather and pack slots.** Touching contacts (`MAKE_TOUCH`, `TOUCHING`, `BREAK_TOUCH`) pack ahead of hovering contacts so hover chatter cannot evict live fingers at `TPP_MAX_CONTACTS`.
2. **Evaluate metric palms in priority order (`tpp_model_classify_palm_metrics`).** Checks `TPP_CONTACT_FW_PALM` first, then `TPP_CONTACT_HAS_ELLIPSE` (`major_mm >= 22.0 mm`), then legacy `TPP_CONTACT_HAS_SIZE` (`size > 1.85`, ignored whenever `HAS_ELLIPSE` is present), and finally `TPP_CONTACT_HAS_PRESSURE` (`pressure < 0.26`).
3. **Detect resting thumbs and apply transitions.** A stationary contact in the bottom strip (`min(15% height, 10 mm)`) becomes `THUMB` when another finger is active above (`> strip_h + 10 mm`), or whenever `TPP_CLICK_METHOD_BUTTON_AREAS` is enabled on a clickpad. New resting-thumb classification pauses while pinch is active or multi-finger drag is holding.

### Per-contact quantization-box constant-velocity observer

![Quantization-box smoothing on coarse sensors](images/quantization-box.svg)

Coarse I2C sensors such as `12 counts/mm` touchpads (`0.083 mm` per count) report slow motion as alternating zero-delta frames and discrete jumps. Filtering each contact inside FSM 1 eliminates slow-pointer gain pumping, scroll stepping, drag jitter, and swipe jitter at once.

* **Automatic activation:** Runs independently per axis whenever `step_mm = dim_mm / counts > smooth.min_step_mm` (`0.025 mm`) and `smooth.min_cutoff_hz > 0.0`. Fine `100 cpi` pads and HID-BPF-unlocked `96 cpi` pads bypass it bit-for-bit.
* **Phase-locked 2D cutoff:** Both axes share one `50 ms` 2D speed EMA that sets `cutoff_hz = min_cutoff_hz + cutoff_slope * speed_ema` (`3.0 Hz + 0.35 Hz/(mm/s)`), preventing X/Y phase skew on diagonal drags.
* **Outside the rounding box:** Each raw coordinate defines the rounding interval `[raw - 0.5 * step_mm, raw + 0.5 * step_mm]`. Outside that box, the observer steps an exact zero-order-hold (ZOH) critically damped constant-velocity filter (`de/dt = -2 * omega * e + v`, `dv/dt = -omega^2 * e`), clamped within `±step_mm` of raw.
* **Inside the rounding box:** Output advances monotonically along estimated velocity while braking exponentially against the far wall (`headroom * exp(-travel / headroom)`) and decaying velocity (`0.6 * 55 ms`), settling cleanly to `0.0 pt` with zero stop rebound.

---

## 3. FSM 2: Mode router and two-finger span guard

![Pair span guard](images/pair-span-guard.svg)

FSM 2 routes eligible contacts into `IDLE`, `POINTER`, `TWO_FINGER`, `EDGE_SCROLL`, `GESTURE` (three or more fingers), or `MULTIFINGER_DRAG`. Two pipeline ordering rules govern routing:

* **FSM 5 transitions run before FSM 2.** While multi-finger drag owns the contacts (`ARMED`, `ACTIVE`, `LIFT_DEBOUNCE`), FSM 2 routes straight to `MULTIFINGER_DRAG`. That lets `3 -> 2` finger drag continuity bypass the two-finger span guard.
* **The two-finger span guard runs inside FSM 2, before momentum touch-catch.** When two eligible contacts land farther apart than `palm.scroll_max_span_mm` (`65 mm`), three rules apply:
  * **Edge or bottom contact present:** FSM 2 drops the contact closer to the edge and routes the remaining finger as `POINTER`, so a wide palm+finger pair cannot start scroll or cancel coasting momentum.
  * **Both interior and `pinch_enabled`:** Touchdown accepts spans up to `pinch.max_touchdown_span_mm` (`80 mm`) in `HOLD_TWO_FINGER_PINCH_ONLY`.
  * **Pinch already active (`TPP_SCROLL_ACTIVE_PINCH`):** The span guard is bypassed completely so wide zoom-in gestures never abort.

---

## 4. FSM 3: Single-finger pointer

| State | Role |
| --- | --- |
| `IDLE` | No active single-finger contact. |
| `TOUCHDOWN_LOCKED` | Holds cursor still until breakout travel and holdoff pass. |
| `CLICK_LOCKED` | Holds cursor still during a stationary physical clickpad press (`2.2 mm` breakout). |
| `TRACKING` | Emits scaled pointer deltas through the active acceleration profile. |

Key behaviors inside FSM 3:

* **Second-finger hover pre-freeze:** Under `TPP_SCROLL_TWO_FINGER`, if a second non-palm, non-thumb contact hovers within span, FSM 3 freezes cursor output and re-anchors `anchor_mm` so placing a second finger to scroll does not nudge the cursor.
* **Landing-bloom re-anchor:** In `TOUCHDOWN_LOCKED`, if hardware reports `HAS_SIZE` and area grows faster than `ptr.bloom_rate` (`4.5 /s`) while speed stays below `ptr.bloom_max_mm_s` (`35 mm/s`), FSM 3 re-anchors `anchor_mm` to absorb fingertip flattening.
* **Speed-adaptive touchdown breakout:** Unlock travel blends linearly from effective `pointer_touchdown_mm` (`0.90 mm` before firmware compensation) down to `ptr.touchdown_fast_mm` (`0.25 mm`) across `15` to `80 mm/s`, gated by `ptr.holdoff_s` (`14 ms`).
* **Click stability lock:** On physical press (`tpp_model_notify_click(pressed = true)`), FSM 3 enters `CLICK_LOCKED` (`ptr.click_breakout_mm = 2.2 mm`) only when `mode == POINTER` and the contact is in `TOUCHDOWN_LOCKED`, has no speed estimate yet, or is moving slower than `10.0 mm/s`. Fast moving drags skip the lock.
* **Click-down gain ramp:** Button press records `click_down_ns`; release clears it to `0`. While `button_down` is held in `TRACKING`, pointer gain multiplies by `smoothstep(0.0, click_ramp_s, t_ns - click_down_ns)` (`0.24 s`), easing into click-and-drag. Release restores `1.0` gain immediately and unlocks `CLICK_LOCKED` back to `TRACKING`.
* **Sub-ms burst guard:** Frames separated by `dt_s < 1 ms` return early without advancing `prev_hw_ns` or `prev_pos_mm`, preventing speed spikes from back-to-back timestamps.
* **Acceleration curve vs. flat gain:** `TPP_ACCEL_ADAPTIVE` evaluates a `C^1`-continuous three-segment curve (low-speed polynomial, matched tangent line, and high-speed square-root taper capped at `max_gain`). `TPP_ACCEL_FLAT` applies constant gain. Both share the per-axis `reversal_cushion_mm`.

![Smooth three-segment acceleration curve vs flat linear gain](images/accel-curve.svg)

---

## 5. FSM 4: Unified scroll, pinch/rotate, edge scroll, and momentum

Active scroll, pinch/rotate, edge scroll, and inertial momentum share one 10-state FSM (`tpp_scroll_state_t`) and one tagged payload union (`tpp_scroll_payload_t` with arms `active`, `pinch`, and `momentum`) plus external `cancel_memory`. Keeping them mutually exclusive in one union ensures stale scroll, pinch, or momentum fields cannot leak across transitions.

| Phase group | States | Purpose |
| --- | --- | --- |
| **Idle** | `IDLE` | No active scroll, pinch, or momentum. |
| **Hold** | `HOLD_TWO_FINGER_NORMAL`, `HOLD_TWO_FINGER_BEZEL`, `HOLD_TWO_FINGER_PINCH_ONLY`, `HOLD_EDGE` | Classifies touchdown intent before emitting deltas. |
| **Active** | `ACTIVE_TWO_FINGER`, `ACTIVE_EDGE`, `ACTIVE_PINCH` | Tracks live fingers, updates friction smoother and launch velocity. |
| **Momentum** | `MOMENTUM_RAMP`, `MOMENTUM_COAST` | Integrates post-lift inertial glide on `t_sample`. |

### Hold classification and bezel quarantine

![Bezel holdoff (bezel quarantine)](images/bezel-holdoff.svg)

* **Bezel quarantine (`classify_bezel_quarantine`):** Extends the two-finger holdoff from `16 ms` to `bezel_holdoff_s` (`122 ms`) when either finger lands inside the top (`1.9 mm`) or side (`0.8 mm`) bezel strip, when both land inside the bottom (`1.0 mm`) strip, or when a fast upward entry sweeps across the bottom bezel (`min_birth_y_mm <= 1.4 mm`, back-projected origin `<= 1.35 mm` over `14 ms`, upward speed `>= 21 mm/s`).
* **Pinch vs. scroll classification (`classify_two_finger_hold`):** Compares centroid translation `trans_mm` against relative finger deformation `rel_mm = |dp1 - dp0|`:
  * **Pinch unlocks** when `(!scroll_allowed || rel_mm > 1.5 * trans_mm)`, finger separation is at least `5.0 mm`, and either radial distance changes by at least `2.0 mm` or chord angle rotates by at least `12 deg` with `>= 3.5 mm` arc travel (requiring opposing or anchored motion `dp0 . dp1 <= 0` when scroll is also allowed).
  * **Scroll unlocks** when `scroll_allowed`, `trans_mm >= eff_scroll_touchdown_mm`, and `rel_mm <= 1.5 * trans_mm`. Parallel scrolls pay zero extra hold delay when `pinch_enabled` is true.
* **Lift-off pointer lockout:** Entering `TWO_FINGER` marks both contact IDs `TWO_FINGER_LOCKED_OUT` in FSM 1 so lifting one finger slightly before the other never jumps the cursor.

### Active scroll smoothing and gain

![Lag-compensated scroll smoothing for stick-slip friction](images/stick-slip-smoothing.svg)

* **Stick-slip friction smoother (`scroll_friction_step`):** Controlled by `scroll_friction_smooth_tau_s` (`0.035 s` default; `0.0` bypasses the filter bit-for-bit).
* **Lag-compensated feedforward:** Runs a critically damped 2-pole ZOH position filter (`tau_eff`) plus a smoothed velocity feedforward term (`k_ff * 2 * tau_eff * v_slow`, `k_ff = 0.90`, `120 ms` `v_slow` EMA) so filtered scroll tracks steady fingers with near-zero phase lag.
* **Zero backward recoil on stops:** Bounds forward lead to `max_lead_mm = 0.25 mm`, snaps residual lag on intentional reversals (`reversal_snap_mm = 0.15 mm`), tightens time constants during stillness (`|v_fast| < 1.2 mm/s` for `70 ms`), and absorbs backward retreat into a per-axis `bias_mm` offset. Even when `firmware_deadband_mm` drives effective `reversal_cushion_mm` to `0.0`, stops never recoil backward.
* **Unfiltered momentum launch:** The friction smoother feeds active scroll speed and deadband calculation, while momentum launch reads raw instantaneous velocity (`inst_vel`) so flick calibration stays unchanged.
* **Slow-scroll floor (`eval_scroll_gain`):** Combines a linear slow-scroll floor (`210 pt/s * clamp(v / 9 mm/s, 0, 1)`) with `scroll.curve(v) * v` via an `L3`-norm `(floor_rate^3 + base_rate^3)^(1/3)`.

### Lift-off velocity estimation and momentum integration

* **Peel-off suppression and `BREAK_TOUCH`:** When `min_size < 0.18` during a fast lift with speed drop `< 75%` or direction reversal, launch filters freeze to ignore rolling-fingertip distortion. On `BREAK_TOUCH` exit, one final scroll delta emits if contact size is at least `0.115` without altering launch velocity.
* **Adaptive launch averaging:** Blends a fast 2-pole ZOH filter (`6 ms`) toward a slower 1-pole EMA (`45 ms`) as active scroll duration grows from `260 ms` to `420 ms`. A stationary pause longer than `80 ms` before lift zeroes launch velocity.
* **Launch gating:** Model-level gating requires `momentum_enabled`, no held `MOMENTUM_BRAKE`, `n_eligible <= 1` for two-finger scroll (so staggered `2 -> 1` lifts launch immediately) or `0` for edge scroll, and raw lift speed `>= 33.5 mm/s`. Cross-axis drift below `axis_lock_ratio = 0.32` is suppressed.
* **Cancel memory:** Touch-catching coasting momentum stores its direction in `cancel_memory` for `0.50 s`. Reversing against it resets active scroll speed EMA on unlock and scales the next launch by `0.93`.
* **Single-finger catch debounce:** Two eligible fingers stop momentum immediately (`TPP_SCROLL_STOP_TOUCH_CAUGHT`). A single finger stops momentum only after `saw_full_lift` and `> 50 ms` since launch so lift-off bounce cannot self-brake a flick.
* **Sub-stepped RK2 integration (`tpp_model_step_momentum`):** Advances in sub-steps of at most `2 ms`, splitting cleanly at `ramp_s = 50 ms`:
  * **`MOMENTUM_RAMP` (`0` to `50 ms`):** Velocity stays at launch speed while displacement scales by a trapezoidal ramp starting at `0.72` (boosting linearly above `4000 pt/s` up to `1.60` for fast flicks).
  * **`MOMENTUM_COAST` (`> 50 ms`):** Integrates deceleration with the 2nd-order midpoint rule using speed-blended `tau(v)` (`0.134 s` at `<= 55 pt/s`, blending to `0.204 s` at `>= 260 pt/s`), capped at `19500 pt/s^2`, truncating linearly when speed crosses `stop_pt_s = 11.0 pt/s`.

---

## 6. FSM 5: Multi-finger drag

FSM 5 (`TPP_MULTIFINGER_DRAG_3_FINGERS` or `4_FINGERS`) keeps the other finger count free for Wayland swipes. It uses seven explicit states:

| State | Behavior |
| --- | --- |
| `IDLE` / `LOCKED_OUT` | Waits for the exact configured finger count without locking out on lower counts. |
| `ARMED` | Holds for `20 ms` and `1.8 mm` of centroid travel so multi-finger taps, clickfinger presses, and higher-finger transitions work normally. |
| `ACTIVE` | Emits `BTN_LEFT(Pressed)` through `tap_click.c`, clears `TWO_FINGER_LOCKED_OUT` in FSM 1, and tracks centroid deltas through shared `pointer_track_step()` ballistics (including `FINE_POINTER`). Continues down to `required - 1` fingers (`3 -> 2` or `4 -> 3`) without span-guard collapse. |
| `LIFT_DEBOUNCE` | Holds for `40 ms` (or `2.0 mm` of single-finger motion, handing off smoothly to pointer) when fingers drop below `required - 1`. |
| `WAIT_RELEASE` | Holds `BTN_LEFT` across a full lift for `multifinger_drag_timeout_s` (`0.500 s` default; `0.0` releases immediately) so the user can clutch across the pad. |
| `WAIT_RESUME` | Allows `90 ms` for staggered re-landing while preventing a resting bottom-strip thumb from aborting resume. A quick single-finger tap during the clutch window drops the drag cleanly without an extra click. |

---

## 7. Tap and button arbiter (`src/tap_click.c`)

`tap_click.c` is the sole owner of `TPP_EVENT_BUTTON` across taps, tap-and-drag, drag-lock, multi-finger drag, clickfinger, software button areas, left-handed swapping, and middle-button emulation. It receives narrow filtered contact views rather than `tpp_model_t *`.

### Ten tap states

| Group | States (`tpp_tap_state_t`) | Role |
| --- | --- | --- |
| **Idle / suppressed** | `IDLE`, `DEAD` | Waiting for touchdown, or suppressed until all fingers lift. |
| **Touching** | `TOUCHING` | Counting fingers and monitoring travel and duration for a valid tap. |
| **Pending commit** | `TAPPED`, `VERIFY_WAIT` | Waiting for tap-drag second touch (`180 ms`) or async hardware-assist verification (`<= 80 ms`). |
| **Tap-and-drag** | `DRAGGING_OR_DOUBLETAP`, `DRAGGING`, `DRAGGING_WAIT`, `DRAGGING_OR_RELEASE` | Distinguishing double-tap from drag hold and optional drag-lock release. |
| **Multi-finger drag** | `MULTIFINGER_DRAG` | Owning `BTN_LEFT` on behalf of FSM 5 so physical clicks hand off cleanly. |

### Arbitration rules

* **Distinct contact filters (`src/engine.c`):** Tap recognition sees only `ACTIVE | TWO_FINGER_LOCKED_OUT` contacts (excluding `THUMB`, `PALM_EDGE`, and `EDGE_SCROLL`). Button-area click resolution sees every contact except `PALM_LOCKED`, so a resting thumb in the bottom strip still selects softbutton zones.
* **Single-finger `TAPPED` vs. `VERIFY_WAIT`:** Single-finger taps with `tap_drag` enabled enter `TAPPED` (`180 ms`), keeping contact anchors alive for async palm cancellation (never early-releasing because `tap_drag` needs the second-touch window). Multi-finger taps, or single-finger taps with `tap_drag` disabled, enter `VERIFY_WAIT` bounded by `touchdown_ns + active_verify_window_ns` (`<= 80 ms`). Confirmed fingertip telemetry releases early, and a new finger landing flushes the tap open so rapid tapping never drops clicks.
* **Toggle safety and late palm cancellation:** Enabling `tap_to_click` while contacts are down holds `TPP_TAP_DEAD` until full lift. Synchronous or async `PALM_LOCKED` cancels anchored contacts in `TOUCHING`, `TAPPED`, `VERIFY_WAIT`, and active tap-drag states (emitting `BTN_LEFT(Released)`).
* **Physical click handoff:** Pressing the physical switch during tap-drag or `MULTIFINGER_DRAG` transfers the held `BTN_LEFT` without emitting a duplicate press, or releases `BTN_LEFT` ahead of `BTN_RIGHT` or `BTN_MIDDLE`.
* **Middle-button emulation:** Six states (`IDLE`, `LEFT_MAYBE`, `RIGHT_MAYBE`, `BOTH`, `LEFT_UP`, `RIGHT_UP`) implement a `50 ms` L+R chord on dedicated two-button pads (`LEFT_UP`/`RIGHT_UP` absorb the trailing release) and a two-zone L+R chord on `BUTTON_AREAS` clickpads.
* **Config-change reconciliation:** Disabling `tap_to_click` cancels pending `TAPPED` or `VERIFY_WAIT`. Disabling `tap_drag` alone flushes a pending `TAPPED` click. Disabling `tap_drag_lock` during `DRAGGING_OR_RELEASE` promotes to `DRAGGING` until lift.

---

## 8. Portable deadband compensation and low-level tuning

Touchpad controllers apply different amounts of firmware hysteresis before reporting motion (for example, `0.40 mm` on PixArt `PIXA3854`). `tpp_config_t` stores portable physical targets, and `resolve_effective_deadbands()` subtracts `tpp_device_info_t.firmware_deadband_mm` automatically:

| Portable target (`tpp_config_t`) | Default | Minimum floor after firmware subtraction |
| --- | --- | --- |
| `pointer_touchdown_mm` | `0.90 mm` | `min(0.05 mm, target_mm)` tap-safety floor (when non-zero) |
| `scroll_touchdown_mm` | `1.62 mm` | `min(0.05 mm, target_mm)` tap-safety floor (when non-zero) |
| `reversal_cushion_mm` | `0.1875 mm` | `0.0 mm` |

### Tuning API (`touchpadphysics-tuning.h`) and trace replay

[include/touchpadphysics-tuning.h](../include/touchpadphysics-tuning.h) exposes `tpp_curve_t`, eight per-FSM sub-structs (`palm`, `smooth`, `ptr`, `scroll`, `friction`, `momentum`, `pinch`, `telemetry`), and `sizeof`-guarded accessors:

* `tpp_params_default(params, sizeof(*params))`
* `tpp_params_validate(params, sizeof(*params))`
* `tpp_engine_get_params(eng, out, sizeof(*out))`
* `tpp_engine_set_params(eng, params, sizeof(*params))`

Device geometry, `firmware_deadband_mm`, `natural_scroll`, and portable deadband targets stay owned by `tpp_device_info_t` and `tpp_config_t`, so replacing `tpp_params_t` never overwrites them.

To verify tuning edits against the 52 recorded macOS sessions, build with `-Dtrace_replay=true` and run [tools/replay_traces.py](../tools/replay_traces.py) (see [engineering-practices.md](engineering-practices.md#6-build-system-testing-and-verification)).
