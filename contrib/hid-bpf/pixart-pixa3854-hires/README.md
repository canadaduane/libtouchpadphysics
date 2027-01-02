# Optional PIXA3854 native 96 steps/mm (8x) HID-BPF unlock

PixArt `PIXA3854` (`PJP274`, `093A:0274`, Framework 13) touchpads report `12 steps/mm` (`1338 x 877` over `111.4 x 73.0 mm`) by default even though the controller tracks natively at `96 steps/mm` (`10704 x 7016`, `0.0104 mm/step`) at the full `141.7 Hz` scan rate with zero extra I2C traffic.

This standalone package unlocks native `96 steps/mm` system-wide (greeter, `libinput`, and `libtouchpadphysics` sessions alike) using one kernel HID-BPF `struct_ops` program and one small loader binary:

- `pixart_pixa3854_hires.bpf.o` (GPL-2.0):
  1. Validates the `687`-byte `PIXA3854` report descriptor signature before patching all five finger X/Y Logical Maximum items in place (`1337` to `10703`, `876` to `7015`), keeping Physical Maximum (`111.4 x 73.0 mm`) unchanged.
  2. Hooks kernel-originated (`source == 0`) Feature Report `0x06` (`mt_set_input_mode`, Windows Precision Touchpad mode `0x03`) on probe, reconnect, and `s2idle` resume to write User Bank 2 `WIDTH=10704, HEIGHT=7016` with read-back verification. No background daemon or `systemd-sleep` script is required.
- `tpp-pixart-hires`: small C11 CLI and `udev` helper that loads and pins the BPF link via `dlopen("libbpf.so.1")` (zero `libbpf-dev`, `bpftool`, or kernel header build dependencies), checks descriptor/RAM sync (`status`), and cleanly unpins and restores `1338 x 877` (`unload` / `uninstall`).

Once `evdev` advertises `10703 x 7015` (`0.0104 mm/step <= 0.025 mm`), `libtouchpadphysics`'s per-contact coarse-sensor smoother bypasses itself automatically while PixArt `0.40 mm` firmware deadband compensation and `Report 0x41` capacitance palm assist keep working unchanged.

## Requirements

- Linux kernel `>= 6.12` with `CONFIG_HID_BPF=y`, `CONFIG_BPF_SYSCALL=y`, `/sys/kernel/btf/vmlinux`, and `/sys/fs/bpf` mounted (`bpffs`)
- `clang` and a C11 compiler (`cc`) to build
- Runtime `libbpf.so.1` (present by default on Pop!_OS / Ubuntu 24.04, Fedora, and Arch)

## Build and test (no root required)

```bash
make
make test
```

## Try temporarily before installing

Attach without installing the `udev` rule (the touchpad pauses ~0.2 s while `hid-multitouch` reconnects):

```bash
sudo ./tpp-pixart-hires attach --obj ./pixart_pixa3854_hires.bpf.o
sudo ./tpp-pixart-hires status
```

Expected output:

```text
HID device: 0018:093A:0274.0002 (hid_id=2)
BPF link:   pinned (/sys/fs/bpf/hid/tpp_pixart_pixa3854_hires_0002)
evdev max:  10703 x 7015
RAM dims:   10704 x 7016
Status:     OK: 8x (96 steps/mm)
```

Verify across sleep/wake (`systemctl suspend`, then re-run `sudo ./tpp-pixart-hires status`). To revert cleanly to stock `12 steps/mm`:

```bash
sudo ./tpp-pixart-hires unload
sudo ./tpp-pixart-hires status
```

## Persistent install and uninstall

```bash
sudo make install
tpp-pixart-hires status
```

To remove the `udev` rule, BPF object, binary, and restore stock `1338 x 877`:

```bash
sudo tpp-pixart-hires uninstall
```

(Or `sudo make uninstall` from this directory.)

## Safety and license note

- Core `libtouchpadphysics` and `libtouchpadphysics-hardware` are MIT-licensed and never link or depend on this directory. Because Linux BPF `struct_ops` programs calling kernel kfuncs (`hid_bpf_hw_request`) must declare `GPL`, this directory is licensed under `GPL-2.0`.
- If a firmware revision has a different report descriptor length or Physical/Logical Maximum signature, `hid_rdesc_fixup` leaves the descriptor untouched and `attach` rolls back cleanly to stock `1x`.
- On Framework 13, PixArt RAM preserves `10704 x 7016` across warm reboot and `s2idle` suspend/resume (and the controller generates `10703 x 7015` in its own boot descriptor on warm reboot); full cold power-off resets RAM to `1338 x 877`, where the `udev` rule re-attaches BPF automatically. `unload` and `uninstall` restore both RAM (`1338 x 877`) and `evdev` (`1337 x 876`) cleanly in both cold-boot and warm-reboot states.
