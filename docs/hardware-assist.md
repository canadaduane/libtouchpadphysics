# Optional hardware assist (`libtouchpadphysics-hardware`)

Many Linux I2C touchpads report only `(x, y)` coordinates and a binary firmware palm bit (`MT_TOOL_PALM`), omitting `ABS_MT_TOUCH_MAJOR`, `ABS_MT_TOUCH_MINOR`, `ABS_MT_ORIENTATION`, and pressure. While typing, a brief `6` to `44 ms` palm or thumb-heel graze looks indistinguishable from an intentional finger tap to an `(x, y)`-only driver, and firmware palm flags often fire too late (`15` to `255 ms` after touchdown) or miss the graze completely.

`libtouchpadphysics-hardware` is an optional companion library (`-ltouchpadphysics-hardware`, Rust crate `touchpadphysics-hardware`) that reads raw capacitance heatmaps (the touchpad's 2D electrode grid) from supported touchpads on demand, measures physical contact geometry, and feeds ellipse and calibrated pressure measurements back into the core engine. Core `libtouchpadphysics.so` remains strictly zero-syscall, and compositors fall back cleanly to standard `evdev` whenever no hardware assist attaches.

---

## 1. How it works

### Demand-driven sampling and retroactive tap cancellation

Polling a touchpad's capacitance SRAM continuously over I2C competes with the `140 Hz` touch stream and adds frame jitter. Instead, `libtouchpadphysics` uses a pull-driven temporal contract between core and driver:

1. **Zero idle traffic.** While no fingers are touching the pad, or once active contacts are already verified, `tpp_engine_telemetry_demand()` reports `0` targets and the driver sends zero bus traffic.
2. **Touchdown-triggered reads.** On a new contact landing (or while a short tap is pending verification), the engine publishes `tpp_telemetry_demand_t` carrying each unverified contact's `(x_mm, y_mm)` and a host monotonic `deadline_ns`.
3. **Row-capped partial bursts.** When `allow_partial_reads` is enabled (default), the PixArt read planner stops reading SRAM right below the lowest demanded contact row plus `partial_row_margin` (`3` rows), cutting read time from `~52 ms` to `~23` to `35 ms` for upper-pad touches.
4. **Shared zero-syscall heatmap segmentation (`hardware/src/heatmap.c`).** Each capacitance heatmap is segmented on the stack using peak clustering (steepest-ascent 8-neighbor watershed with saddle merging when the ridge between two neighboring peaks meets `0.70 * min(peak_a, peak_b)`) and a weighted ellipse fit (weighted PCA with a cell-width Sheppard correction). Adjacent fingertips stay separated during two-finger scrolling, while broad multi-bump palms merge into one wide ellipse (`major_mm`, `minor_mm`, `orientation_rad`, and calibrated `pressure = peak / 1900.0`). Contacts too faint to cross `cell_threshold` (`70`) emit calibrated local 3×3 peak pressure so light grazes are still caught.
5. **Retroactive tap cancellation.** When `tap_drag` is enabled, single taps already wait `tap_drag_timeout_s` (`180 ms`) in `TPP_TAP_TAPPED`; when `tap_drag` is disabled, unverified taps wait up to a bounded verify window (`min(observed_p95 + 12 ms, tap_verify_ceiling_s)`, default verify ceiling `80 ms` from touchdown). If telemetry classifies the anchored contact as a palm (`major_mm >= 22.0 mm` or `pressure < 0.26`), `tpp_push_contact_telemetry()` locks the contact as palm and cancels the pending tap silently before `BTN_LEFT` is emitted. If telemetry confirms a normal fingertip, a tap waiting in `TPP_TAP_VERIFY_WAIT` fires immediately without waiting out the rest of the deadline.

### Adaptive runtime latency tracking

Every driver embeds `tpp_assist_timing_t` (`hardware/src/assist_timing.c`), which tracks a 20-sample ring buffer of actual read durations:

- **Outlier-resistant p95 tail.** Once `>= 4` samples exist, `tpp_assist_timing_observed_tail_ns()` returns the 2nd-largest sample in the 20-sample window so one transient bus stall does not inflate future verify windows.
- **Fail-open verify ceiling.** When the compositor passes `(observed_tail_ns, margin_ns)` to `tpp_engine_set_telemetry_latency()`, the core engine sets `active_verify_window_ns = 0` whenever `observed_tail_ns > tap_verify_ceiling_s` (`80 ms`) or the driver is in error backoff. Slow hardware never adds unbounded click lag.
- **Periodic re-probe escape and exponential backoff.** If reads fail `3` times in a row, the driver enters exponential backoff (`500 ms` up to `5 s`) and reports `0` tail latency so taps emit without waiting. When bus latency temporarily exceeds a deadline, a `5 s` re-probe interval ensures the driver still takes one measurement later so it can recover when the bus speeds up.

### Firmware deadband reporting and `hidraw` hardening

In addition to capacitance heatmaps, `libtouchpadphysics-hardware` reports controller-specific spatial hysteresis and hardens shared `hidraw` access:

- **Firmware deadband reporting (`tpp_assist_firmware_deadband_mm()`).** PixArt `PIXA3854` (`093A:0274`) firmware absorbs roughly `0.40 mm` of physical finger movement from rest before updating `Report 0x01`. The PixArt driver reports `0.40 mm` via `tpp_assist_firmware_deadband_mm()` (`HardwareAssist::firmware_deadband_mm()` in Rust). Compositors copy this value into `tpp_device_info_t.firmware_deadband_mm` before calling `tpp_engine_create()` so core subtracts the hardware deadband from `tpp_config_t`'s portable physical targets (`pointer_touchdown_mm`, `scroll_touchdown_mm`, `reversal_cushion_mm`) instead of double-counting it.
- **Advisory `flock` serialization.** Because PixArt register reads (`Report 0x42`/`0x43`) and SRAM bursts (`Report 0x41`) share a stateful `NCS` latch (`Bank 6:0x0A`), concurrent `hidraw` readers can corrupt one another's frames. `pixart_hidraw_linux.c` wraps each transaction in non-blocking `flock(fd, LOCK_EX | LOCK_NB)`: real-time worker reads use zero retries so `tpp_assist_pause()` and `tpp_assist_destroy()` never stall on contention, while one-time attach and VT-resume probes retry up to `6 x 10 ms` (`60 ms` max).
- **Frame plausibility guard (`tpp_pixart_frame_is_plausible()`).** Before segmenting an unpacked SRAM frame, `pixart_protocol.c` rejects frames containing any cell outside `[-4000, 6000]`, more than `10%` of decoded cells below `-120`, or more than `75%` of the full pad grid above `80` (measured against full-pad cell count so a wide top-edge palm in a 4-row partial burst still passes). Rejected frames skip emission and record a normal read error in `tpp_assist_timing_t`.

### Measured results on Framework 13 (PixArt PIXA3854 `093A:0274`)

Replayed offline through the compiled C11 `libtouchpadphysics` + `libtouchpadphysics-hardware` libraries across three recorded everyday work sessions (typing, pointer movement, scrolling, and intentional tapping):

| Metric | Result |
| --- | --- |
| Accidental palm/thumb-heel typing clicks caught | `7 / 7` (`100%`) |
| Firmware-flagged palms caught | `8 / 8` (`100%`) |
| Intentional tap false positives | `0 / 24` (`0%`) |
| Single-finger pointer false positives | `0 / 139` (`0%`) |

Because physical palm and graze detection no longer depends on keyboard lockout timers, you can turn off Disable While Typing on supported hardware and use keyboard and touchpad simultaneously (for example, while playing games).

---

## 2. Enabling PixArt PIXA3854 on Linux (Framework laptops)

By default, `/dev/hidraw*` devices (`hidraw`, pronounced HID-raw) are root-only (`0600`), so `tpp_assist_probe_evdev()` returns `TPP_ASSIST_PROBE_NO_PERMISSION` and the compositor falls back cleanly to standard `evdev`.

To grant the active desktop seat user read/write access to only the PixArt PJP274 / PIXA3854 touchpad (`bustype 0x0018` I2C, vendor `093a`, product `0274`), create `/etc/udev/rules.d/70-pixart-touchpad-assist.rules`:

```udev
# Grant active seat user access to PixArt PJP274 / PIXA3854 touchpad hidraw (093A:0274)
# for optional libtouchpadphysics hardware assist.
KERNEL=="hidraw*", SUBSYSTEM=="hidraw", SUBSYSTEMS=="hid", ATTRS{id/bustype}=="0018", ATTRS{id/vendor}=="093a", ATTRS{id/product}=="0274", TAG+="uaccess"
```

Reload `udev` and trigger `hidraw`:

```bash
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=hidraw
```

Verify that your user has an ACL on the touchpad's `hidraw` node (replace `hidraw1` with whichever node corresponds to `PIXA3854` under `/sys/class/hidraw/*/device/uevent`):

```bash
getfacl /dev/hidraw1
```

You should see `user:<your-username>:rw-`. The rule applies `TAG+="uaccess"` (managed by `systemd-logind` for the active physical seat only) and never touches other HID devices such as keyboards, mice, or security keys.

### Optional native `96 cpi` (`8x`) HID-BPF unlock

By default, PixArt `PIXA3854` (`093A:0274`) downscales its native `96 counts/mm` tracking to `12 counts/mm` (`1338 x 877`) in RAM and advertises `1337 x 876` in its HID report descriptor. `libtouchpadphysics` already smooths `12 cpi` quantization in software via its per-contact quantization-box smoother, so no kernel tweaks are required.

On Linux `6.12+` with `CONFIG_HID_BPF=y`, an optional standalone GPL-2.0 HID-BPF package in [contrib/hid-bpf/pixart-pixa3854-hires/](../contrib/hid-bpf/pixart-pixa3854-hires/README.md) unlocks native `96 cpi` (`10704 x 7016`, `0.0104 mm/count`) system-wide while keeping full `141.7 Hz` reporting and zero extra I2C bus traffic. Once `evdev` reports `10703 x 7015`, core `libtouchpadphysics` bypasses its coarse-sensor smoother automatically while `Report 0x41` capacitance palm assist and `0.40 mm` firmware deadband compensation continue working unchanged.

---

## 3. Compositor event-loop wiring

Compositors integrate `libtouchpadphysics-hardware` through five narrow calls on the same main loop that reads `evdev`:

1. **Probe on touchpad attach before creating `tpp_engine_t`.** Call `tpp_assist_probe_evdev(sysname, &dev, NULL, 0, &result, sizeof(result))` (or `HardwareAssist::probe_evdev(sysname, dev, None)` in Rust). On success, copy `tpp_assist_firmware_deadband_mm(assist)` into `dev.firmware_deadband_mm`, construct `tpp_evdev_decoder_t` and `tpp_engine_t`, pass the initial latency `(tail_ns, margin_ns)` from `tpp_assist_get_latency()` to `tpp_engine_set_telemetry_latency()`, configure `tpp_assist_set_log_filter()` if diagnostics are enabled, and register `tpp_assist_get_notify_fd()` (`eventfd`) as a readable source on the compositor event loop after `evdev` registration succeeds. On failure (`UNSUPPORTED`, `NO_PERMISSION`, `IO_ERROR`, or `INVALID_ARGS`), `result.detail` (or `AssistProbeError::detail` in Rust, formatted automatically by `Display`) carries the failing probe step, `errno`, and controller metadata when available; log once and continue with pure `evdev`.
2. **Publish demand on `SYN_REPORT` and VSync.** After `tpp_push_contacts()` (and after `tpp_tick_vsync()`), query `tpp_engine_telemetry_demand(eng, &demand)` and forward it via `tpp_assist_update_demand(assist, now_ns, &demand)`.
3. **Drain telemetry, latency, logs, and optional raw heatmaps on `notify_fd` wakeup.** Follow the canonical wakeup order: call `tpp_assist_poll(assist, items, TPP_MAX_CONTACTS)`, sync the updated `(tail_ns, margin_ns)` via `tpp_engine_set_telemetry_latency()`, call `tpp_assist_drain_logs()` (or `hw.drain_logs()` in Rust), call `tpp_assist_drain_raw_frames()` (or `hw.drain_raw_frames()` in Rust) when trace capture is enabled, pass any polled `items` to `tpp_push_contact_telemetry(eng, items, n, &batch)`, and dispatch `batch` immediately (for example, releasing an early-verified tap). The worker signals `notify_fd` whenever telemetry arrives, a filtered log record or raw heatmap frame is enqueued, or consecutive read errors enter backoff (so the compositor drops the tap-verify window to `0` immediately even when logging is off). `tpp_assist_poll()` clears `notify_fd` and re-signals only if telemetry remains; `tpp_assist_drain_logs()` and `tpp_assist_drain_raw_frames()` each re-signal only if unread entries remain.
4. **Sync VT switch, suspend/resume, and resets.**
   - On VT switch away or suspend: call `tpp_engine_set_telemetry_latency(eng, 0, 0)` and `tpp_assist_pause(assist)` (waits for any in-flight read and closes the `hidraw` fd).
   - On VT resume or wake: call `tpp_assist_resume(assist)` (reopens `hidraw`, re-initializes SRAM dimensions, and clears error backoff), sync `tpp_assist_get_latency()` back to the engine, and drain any resume error logs.
   - On `SYN_DROPPED` or touchpad disable: call `tpp_assist_reset(assist)` alongside `tpp_engine_reset()` (unread logs stay preserved across reset).
5. **Destroy on detach.** Remove the `notify_fd` event-loop source before calling `tpp_assist_destroy(assist)` (which joins the worker thread and closes `notify_fd` and `hidraw`).

---

## 4. Diagnosing false-positive clicks

When a palm or thumb graze slips through and emits a tap click, run the compositor with:

```bash
RUST_LOG=info,libtouchpadphysics=debug
```

At `DEBUG`, `libtouchpadphysics` emits only discrete decision records (never per-VSync motion frames), so log volume stays small over an entire session. Add `libtouchpadphysics::assist=trace` only if you also want per-read timing on fully matched heatmap reads. Under `systemd`, capture a snapshot right after an accidental click with:

```bash
journalctl --user _COMM=cosmic-comp --since "5 minutes ago" -o short-precise > touchpad-incident.log
```

Read the records around the offending `tap_committed` line (`cid=<id>`) to pinpoint the cause:

| Observed log sequence | Meaning |
| --- | --- |
| `tap_verify_wait` -> `tap_committed path=verify_timeout verified=false` (optionally followed by `telemetry_cleared ... anchor=false` or `palm_locked async=true`) | Hardware assist did not answer before the verify deadline, so the tap failed open. Check `telemetry_window_changed` and `assist_read_err` / `assist_backoff_changed`. |
| `tap_verify_wait` -> `assist_read_ok ... targets=1 blobs=... matched=0` -> `tap_committed path=verify_timeout verified=false` | The heatmap read succeeded, but no segmented blob matched the contact's `(x, y)` coordinates (promoted to `DEBUG` automatically when `matched < targets`). |
| `telemetry_cleared major=... minor=... pressure=... anchor=true` -> `tap_committed path=early_release verified=true` | Hardware assist matched the contact, but its measured `major_mm` was below `palm.max_major_mm` (`22.0 mm`) and `pressure` was at least `palm.min_pressure` (`0.26`). Inspect those values to tune thresholds. |
| `palm_locked reason=edge` (or `thumb_suppressed`) -> `contact_promoted reason=edge_escaped\|edge_paired\|thumb_cleared` -> `tap_committed` | The touch initially triggered non-sticky edge or thumb suppression, then escaped inward, paired within `pair_exempt_mm`, or left the thumb zone before lifting. |
| `tap_committed ... dt_since_key=0.312s` or `dt_since_key=none` | The tap landed after `dwt_timeout_s` expired (`0.300 s` default), or the compositor did not forward typing activity via `tpp_notify_typing_activity()`. |

### Opt-in raw capacitance heatmap capture

Decision logs show why the current classifier accepted or rejected a touch, but improving palm and thumb classification across different hands and sensors also requires replaying the raw 2D capacitance grids offline. `libtouchpadphysics-hardware` exposes an opt-in pull ring on `tpp_assist_t` for compositor trace recorders:

- **Zero overhead when off.** Capture defaults to disabled (`false`). While disabled, `tpp_assist_t` allocates zero ring memory and the worker thread skips copying cell arrays.
- **Lazy 16-frame ring.** Calling `tpp_assist_set_raw_capture(assist, true)` (`HardwareAssist::set_raw_capture(true)` in Rust) allocates a `TPP_ASSIST_RAW_RING_CAPACITY` (`16`) slot ring and returns `false` if allocation fails. Calling it with `false` frees the ring immediately. The enabled setting stays intact across `tpp_assist_pause()`, `tpp_assist_resume()`, and `tpp_assist_reset()`.
- **Self-contained frame snapshots (`tpp_assist_heatmap_frame_t`).** Each drained `tpp_assist_heatmap_frame_t` (`HeatmapFrame` in Rust) records monotonic `t_start_ns` and `t_end_ns`, sensor `geom` (`rows`, `cols`, `width_mm`, `height_mm`, `origin_top_left`), `rows_read` and `decoded_cells` (for partial bursts, with unread trailing cells zero-filled), `n_blobs`, `n_matched`, `is_reprobe`, the exact `targets[0..n_targets]` demand snapshot the worker matched against, and the row-major `cells` array. Overflow drops the oldest raw frame and reports the count via `dropped_out` without affecting input events or telemetry delivery.

---

## 5. Adding another hardware driver

The `hardware/` directory separates shared code from vendor drivers:

```text
hardware/
  include/
    touchpadphysics-heatmap.h   # Shared pure C11 2D capacitance heatmap segmentation and geometric matcher
    touchpadphysics-assist.h    # Shared timing tracker, options, and generic probe/poll API
  src/
    assist_internal.h           # Internal tpp_assist_driver_ops_t vtable
    assist_raw_ring.h           # Pure lazy 16-slot raw heatmap ring buffer
    heatmap.c                   # Reusable across any capacitive heatmap touchpad
    assist_timing.c             # Reusable 20-sample p95 window, re-probe, and backoff
    assist_registry.c           # Driver table checked by tpp_assist_probe_evdev()
  drivers/
    pixart/
      pixart_protocol.h/.c      # Pure zero-syscall packet framing, uevent parser, read planner
      pixart_hidraw_linux.c     # Thin Linux sysfs + hidraw + pthread + eventfd shell
```

To add a new touchpad controller (for example Elan, Goodix, Synaptics, or Surface IPTS):

1. Create `hardware/drivers/<vendor>/` and split pure packet framing and read planning (`<vendor>_protocol.c`, zero syscalls, unit-tested directly) from the OS I/O shell (`<vendor>_hidraw_linux.c`).
2. Depend only on `include/touchpadphysics.h`, `hardware/include/touchpadphysics-*.h`, and `hardware/src/assist_internal.h`. Never include `src/*_internal.h` from core `libtouchpadphysics`.
3. Reuse `tpp_heatmap_segment()`, `tpp_heatmap_match_targets()`, and `tpp_assist_timing_*()` rather than writing a driver-local palm classifier or timeout heuristic. Emit real physical `major_mm`, `minor_mm`, `orientation_rad`, and calibrated `pressure` so all palm thresholds stay centralized in core `tpp_palm_params_t`.
4. Implement `tpp_assist_driver_ops_t` (including `get_firmware_deadband_mm` if the controller applies spatial hysteresis in firmware, frame plausibility checks, advisory `flock` around shared `hidraw` register sequences, structured logs via `tpp_assist_log_push()` plus probe-failure `diag_out`, and optional raw heatmap snapshots via `tpp_assist_raw_is_enabled()` and `tpp_assist_sinks_push()`), register the driver in `hardware/src/assist_registry.c`, add its source files to `meson.build` and `bindings/rust/touchpadphysics-hardware/build.rs`, and add protocol unit tests under `tests/`.
