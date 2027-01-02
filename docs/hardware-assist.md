# Hardware assist architecture (`libtouchpadphysics-hardware`)

Many Linux I2C touchpads report only `(x, y)` points over `evdev`, omitting contact size and pressure even though the hardware itself is much more capable. A brief palm graze while typing looks identical to a deliberate finger tap unless you can see the shape of the touch.

`libtouchpadphysics-hardware` is an optional companion library (`-ltouchpadphysics-hardware`, Rust crate `touchpadphysics-hardware`) that reads a touchpad's raw 2D capacitance grid on demand, measures real contact ellipse and calibrated pressure, and feeds those measurements back into core `libtouchpadphysics`. Core `libtouchpadphysics.so` stays strictly zero-syscall, and compositors fall back cleanly to standard `evdev` whenever no hardware assist attaches.

---

## Supported touchpads

Each supported controller has its own user setup and hardware-notes page under `docs/hardware/`:

| Touchpad / laptop | Status | Setup and discussion | Driver source |
| --- | --- | --- | --- |
| **PixArt `PIXA3854` (`093A:0274`, Framework 13)** | Supported | [docs/hardware/pixart-pixa3854.md](hardware/pixart-pixa3854.md) | `hardware/drivers/pixart/` |
| **ASUS `ASUF1303`** | In progress | [Discussion #15](https://github.com/linuxtouchpad/discussion/discussions/15) | Not yet implemented |

---

## 1. How demand-driven sensing works

Polling capacitance SRAM continuously over I2C competes with the `140 Hz` touch stream and stalls input. Instead, core and hardware assist communicate through a pull-driven contract with zero idle bus traffic:

![Demand-driven hardware assist and retroactive tap cancellation flow](images/hardware-assist-flow.svg)

1. **Zero idle traffic.** When no fingers touch the pad, or once live contacts are verified, `tpp_engine_telemetry_demand()` reports `0` targets and the worker sleeps.
2. **Touchdown-triggered reads.** On a new landing (or while a short tap is pending), core publishes each unverified contact's `(x_mm, y_mm)` and host monotonic `deadline_ns`.
3. **Shared zero-syscall segmentation (`hardware/src/heatmap.c`).** Each capacitance grid is segmented on the stack using steepest-ascent 8-neighbor watershed with saddle merging (`0.70 * min(peak_a, peak_b)`) and a Sheppard-corrected weighted PCA ellipse fit. Adjacent fingertips stay separate during scrolling while wide multi-bump palms merge into one ellipse (`major_mm`, `minor_mm`, `orientation_rad`, and `pressure = peak / 1900.0`). Faint grazes below `cell_threshold` (`70`) emit calibrated local 3x3 peak pressure.

![Watershed peak clustering with saddle merging](images/watershed-clustering.svg)

![Weighted ellipse fit](images/weighted-ellipse-fit.svg)
4. **Retroactive tap cancellation.** Under `tap_drag`, single taps already wait `180 ms` in `TPP_TAP_TAPPED`; without `tap_drag`, unverified taps wait up to `min(p95 + 12 ms, 80 ms)` in `TPP_TAP_VERIFY_WAIT`. If telemetry classifies the anchored contact as a palm (`major_mm >= 22.0 mm` or `pressure < 0.26`), core cancels the pending tap or active tap-drag before `BTN_LEFT` fires. Confirmed fingertips release waiting taps immediately.

---

## 2. Adaptive latency (`hardware/src/assist_timing.c`)

Every driver embeds `tpp_assist_timing_t`, which tracks the last 20 read durations:

* **Outlier-resistant p95 tail:** Once `>= 4` samples exist, `tpp_assist_timing_observed_tail_ns()` returns the 2nd-largest duration so one transient bus stall does not inflate future click waits.
* **Fail-open ceiling:** Core drops `active_verify_window_ns` to `0` whenever `observed_tail_ns > 80 ms` or error backoff activates, so slow hardware never stalls clicks.
* **Backoff and periodic re-probe:** Three consecutive read errors trigger exponential backoff (`500 ms` up to `5 s`) and report `0` latency. When a slow bus temporarily suppresses reads against tight deadlines, a `5 s` re-probe interval takes one fresh measurement so recovery is automatic.

---

## 3. Compositor wiring and opt-in raw capture

* **With `libtouchpadphysics-linux` (recommended):** Probing, `firmware_deadband_mm` propagation, `notify_fd` multiplexing inside the device `epoll` fd, demand pumping, latency sync, and pause/resume/reset happen automatically.
* **Direct core wiring:** See [compositor-integration.md](compositor-integration.md#7-optional-hardware-assist-and-structured-logs) for the 5-step direct integration contract and canonical `notify_fd` drain order.
* **Opt-in raw heatmap ring:** Calling `tpp_assist_set_raw_capture(assist, true)` lazily allocates a `16`-slot ring of `4648`-byte `tpp_assist_heatmap_frame_t` snapshots (zero memory allocated when off; setting persists across pause, resume, and reset). Each snapshot captures timestamps, sensor geometry, `rows_read`, exact demanded `targets`, and row-major `cells` for offline trace replay. See [logging-and-tracing.md](logging-and-tracing.md) for trace usage.

---

## 4. Adding a new vendor driver

The `hardware/` tree splits shared infrastructure from vendor-specific code so new drivers stay small:

| Shared framework (`hardware/src/`) | Vendor driver (`hardware/drivers/<vendor>/`) |
| --- | --- |
| Driver registry, probe error ranking, struct size checks, and deadband clamping (`assist_registry.c`) | Match `evdev` sysname to `/dev/hidraw*` and implement `tpp_assist_driver_ops_t` |
| Centralized `64`-slot log ring (reusing `src/log_internal.h`), lazy `16`-slot raw ring, and lock-free fast paths (`assist_internal.h`) | Push logs and optional raw heatmaps through `tpp_assist_sinks_push()` |
| 2D watershed peak clustering and Sheppard-corrected weighted ellipse fit (`heatmap.c`) | Pure zero-syscall packet codec, read planner, and frame plausibility check (`<vendor>_protocol.c`) |
| 20-sample p95 timing, backoff, and `5 s` re-probe escape (`assist_timing.c`) | Thin Linux `hidraw`, `flock`, `pthread`, and `eventfd` worker shell (`<vendor>_hidraw_linux.c`) |

### Worker I/O lifecycle and lock ordering

Vendor workers follow two concurrency rules (see the C pattern in [engineering-practices.md](engineering-practices.md#worker-lifecycle-and-generation-guarded-io-hardware)):

* **Never hold locks across I/O or nest locks.** Blocking `hidraw` reads run unlocked, and driver mutexes never nest with `sinks->mu`.
* **Guard commits with a session generation counter (`session_gen`).** Increment the counter on every `pause()`, `resume()`, or `reset()`; snapshot it before I/O and discard the result if it changed.

![Hardware assist worker thread lifecycle and lock ordering](images/assist-worker-lifecycle.svg)

### Driver checklist

To support a new controller (for example `ASUF1303`, Elan, Goodix, Synaptics, or Surface IPTS):

1. Create `hardware/drivers/<vendor>/` and split pure packet framing and read planning (`<vendor>_protocol.c`, zero syscalls, unit-tested under ASan+UBSan) from the OS I/O shell (`<vendor>_hidraw_linux.c`).
2. Depend only on `include/touchpadphysics.h`, `hardware/include/touchpadphysics-*.h`, and `hardware/src/assist_internal.h`. Never include core physics, resampler, or tap-click internals (`src/tpp_internal.h`, `src/physics_model_internal.h`, `src/resampler_internal.h`, `src/tap_click_internal.h`).
3. Reuse `tpp_heatmap_segment()`, `tpp_heatmap_match_targets()`, and `tpp_assist_timing_*()` rather than writing a driver-local palm classifier or timeout heuristic. Emit real physical `major_mm`, `minor_mm`, `orientation_rad`, and calibrated `pressure` so all palm thresholds stay centralized in core `tpp_palm_params_t`.
4. Return `NO_PERMISSION` or `IO_ERROR` (with `diag_out` populated) whenever you recognize the controller; the registry ranks specific failures (`NO_PERMISSION > IO_ERROR > INVALID_ARGS > UNSUPPORTED`) ahead of `UNSUPPORTED` from other drivers.
5. Implement `tpp_assist_driver_ops_t` (including `get_firmware_deadband_mm`, frame plausibility checks, advisory `flock` if register accesses are stateful, structured logs, and optional raw heatmap snapshots). Register the driver in `hardware/src/assist_registry.c`, wire it into `meson.build` and `bindings/rust/touchpadphysics-hardware/build.rs`, add protocol tests under `tests/`, and add a user setup page under `docs/hardware/`.
