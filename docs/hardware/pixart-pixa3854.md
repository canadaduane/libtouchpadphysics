# Framework 13 / PixArt `PIXA3854` (`093A:0274`) setup

PixArt `PIXA3854` (`PJP274`, I2C HID `093A:0274`) touchpads on Framework 13 laptops report only `(x, y)` coordinates and a late binary palm flag over standard Linux `evdev`. With `libtouchpadphysics-hardware`, your compositor can read the touchpad's 19x29 capacitance electrode grid on demand over `hidraw` (pronounced HID-raw) to measure real contact shape and pressure.

### What this unlocks

* **Cancel palm and thumb-heel grazes before a click fires.** Offline replay across three everyday work sessions caught `7/7` (`100%`) accidental typing clicks and `8/8` (`100%`) firmware palms with `0/24` intentional tap false positives and `0/139` single-finger pointer false positives.
* **Turn off Disable While Typing.** Because palm detection no longer relies on keyboard lockout timers, you can use keyboard and touchpad simultaneously (including in games).
* **Automatic firmware deadband compensation.** The driver reports PixArt's `0.40 mm` hardware hysteresis so core subtracts it from touchdown and reversal targets instead of double-counting it.

---

## 1. Enable `hidraw` access (`udev` rule)

By default, `/dev/hidraw*` nodes are root-only (`0600`), so `libtouchpadphysics-hardware` falls back quietly to standard `evdev`. The rule below uses `TAG+="uaccess"` (managed by `systemd-logind`) to grant read/write access exclusively to the active physical desktop seat and exclusively for the `093A:0274` touchpad. Keyboards, mice, and security keys are never touched.

1. Create `/etc/udev/rules.d/70-pixart-touchpad-assist.rules`:

   ```bash
   sudo tee /etc/udev/rules.d/70-pixart-touchpad-assist.rules >/dev/null <<'EOF'
   # Grant active seat user access to PixArt PJP274 / PIXA3854 touchpad hidraw (093A:0274)
   # for optional libtouchpadphysics hardware assist.
   KERNEL=="hidraw*", SUBSYSTEM=="hidraw", SUBSYSTEMS=="hid", ATTRS{id/bustype}=="0018", ATTRS{id/vendor}=="093a", ATTRS{id/product}=="0274", TAG+="uaccess"
   EOF
   ```

2. Reload `udev` and re-trigger `hidraw`:

   ```bash
   sudo udevadm control --reload-rules
   sudo udevadm trigger --subsystem-match=hidraw
   ```

3. Verify your user has an `rw-` ACL on the touchpad's `hidraw` node:

   ```bash
   for dev in /sys/class/hidraw/hidraw*; do
     if grep -qi 'HID_ID=0018:0000093A:00000274' "$dev/device/uevent" 2>/dev/null; then
       getfacl "/dev/$(basename "$dev")"
     fi
   done
   ```

   Look for `user:<your-username>:rw-` in the output, then restart your Wayland session.

---

## 2. Optional: unlock native `96 steps/mm` (`8x`) hardware resolution

Stock `PIXA3854` firmware downscales its native `96 steps/mm` tracking to `12 steps/mm` (`1338 x 877`). Core `libtouchpadphysics` already smooths `12 steps/mm` quantization automatically in software, so no kernel change is required.

If you run Linux `6.12+` with `CONFIG_HID_BPF=y`, the optional standalone GPL-2.0 package in [contrib/hid-bpf/pixart-pixa3854-hires/](../../contrib/hid-bpf/pixart-pixa3854-hires/README.md) unlocks native `96 steps/mm` (`10704 x 7016`, `0.0104 mm/step`) system-wide at full `141.7 Hz` with zero extra I2C traffic. Once active, core bypasses its coarse-sensor smoother automatically while `Report 0x41` capacitance palm assist and `0.40 mm` firmware deadband compensation continue working unchanged.

---

## 3. Controller notes (for contributors and debugging)

Driver implementation lives in `hardware/drivers/pixart/` (`pixart_protocol.c` for zero-syscall framing and read planning; `pixart_hidraw_linux.c` for sysfs, `hidraw`, `flock`, `pthread`, and `eventfd`):

* **Row-capped partial SRAM bursts (`Report 0x41`):** Stopping sequential SRAM reads `partial_row_margin` (`3`) rows below the lowest demanded contact cuts read time from `~52 ms` to `~23` to `35 ms` for upper-pad touches.
* **Firmware deadband (`0.40 mm`):** Reported via `tpp_assist_firmware_deadband_mm()`.
* **Advisory `flock` serialization:** Register reads (`Report 0x42`/`0x43`) and SRAM bursts (`Report 0x41`) share a stateful `NCS` latch (`Bank 6:0x0A`). Worker reads use zero-retry `flock(fd, LOCK_EX | LOCK_NB)` so `pause()` and `destroy()` never stall on contention, while attach and VT-resume probes retry up to `6 x 10 ms` (`60 ms` max).
* **Frame plausibility guard (`tpp_pixart_frame_is_plausible()`):** Rejects frames with any cell outside `[-4000, 6000]`, more than `10%` of decoded cells below `-120`, or more than `75%` of the full pad grid above `80` (measured against full-pad cell count so wide top-edge palms in short partial bursts still pass).

For the shared hardware-assist architecture and how to add another vendor driver, see [docs/hardware-assist.md](../hardware-assist.md). For diagnosing assist probe or read errors in logs, see [docs/logging-and-tracing.md](../logging-and-tracing.md#22-diagnosing-false-positive-clicks-and-assist-failures).
