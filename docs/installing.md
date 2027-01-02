# Installing and trying `libtouchpadphysics`

`libtouchpadphysics` runs inside a Wayland compositor rather than as a standalone background daemon. To try it on your desktop today, run a compositor that integrates it.

---

## 1. Compositor support

* **COSMIC (`cosmic-comp`):** Working today on the `touchpadphysics` branch of [canadaduane/cosmic-comp](https://github.com/canadaduane/cosmic-comp/tree/touchpadphysics) (requires building from source; walkthrough below).
* **[RediWM](https://rediwm.redios.org/):** Integration is currently in progress.

---

## 2. Example walkthrough: COSMIC (`cosmic-comp`)

The `touchpadphysics` branch keeps stock `libinput` untouched by default and turns `libtouchpadphysics` on only when `COSMIC_TOUCHPAD_ENGINE=tpp` is set. You can switch between the two at any time to compare them side by side.

### Step 1. Clone and build

Cargo fetches and compiles the bundled C11 libraries automatically:

```bash
git clone --branch touchpadphysics https://github.com/canadaduane/cosmic-comp.git
cd cosmic-comp
cargo build --release
```

### Step 2. Test safely from a spare TTY

Switch to an unused virtual terminal (for example `Ctrl+Alt+F3`), log in, and launch a single terminal under the new build without touching your main desktop session:

```bash
COSMIC_TOUCHPAD_ENGINE=tpp ./target/release/cosmic-comp /usr/bin/cosmic-term
```

To also try macOS-style three-finger drag (or `4` for four-finger drag):

```bash
COSMIC_TOUCHPAD_ENGINE=tpp COSMIC_TOUCHPAD_MULTIFINGER_DRAG=3 ./target/release/cosmic-comp /usr/bin/cosmic-term
```

Exit `cosmic-term` to return to the TTY, then switch back to your normal desktop session.

### Step 3. Install as a separate login greeter session (optional)

Once you are happy with the TTY test, you can install this build alongside stock COSMIC so you can pick **COSMIC** or **COSMIC (libtouchpadphysics)** at your login screen without overwriting `/usr/bin/cosmic-comp`.

1. Install the compiled binary into `/usr/local/libexec/cosmic-comp-tpp/`:

   ```bash
   sudo install -Dm755 ./target/release/cosmic-comp /usr/local/libexec/cosmic-comp-tpp/cosmic-comp
   ```

2. Create a launcher wrapper at `/usr/local/bin/start-cosmic-tpp` that puts the new binary first on `PATH` and enables `libtouchpadphysics`:

   ```bash
   sudo tee /usr/local/bin/start-cosmic-tpp >/dev/null <<'EOF'
   #!/bin/sh
   export PATH="/usr/local/libexec/cosmic-comp-tpp:$PATH"
   export COSMIC_TOUCHPAD_ENGINE=tpp
   # Optional: enable three-finger drag (or 4 for four-finger drag)
   # export COSMIC_TOUCHPAD_MULTIFINGER_DRAG=3
   exec /usr/bin/start-cosmic "$@"
   EOF
   sudo chmod 755 /usr/local/bin/start-cosmic-tpp
   ```

3. Register a separate Wayland session entry for your login greeter:

   ```bash
   sudo tee /usr/share/wayland-sessions/cosmic-tpp.desktop >/dev/null <<'EOF'
   [Desktop Entry]
   Name=COSMIC (libtouchpadphysics)
   Comment=COSMIC desktop session using libtouchpadphysics
   Exec=/usr/local/bin/start-cosmic-tpp
   Type=Application
   DesktopNames=COSMIC
   EOF
   ```

4. Log out and select **COSMIC (libtouchpadphysics)** in your display manager.

To remove the separate session later without affecting stock COSMIC:

```bash
sudo rm -f \
  /usr/share/wayland-sessions/cosmic-tpp.desktop \
  /usr/local/bin/start-cosmic-tpp \
  /usr/local/libexec/cosmic-comp-tpp/cosmic-comp
```

---

## 3. Optional desktop and hardware polish

* **Framework 13 / PixArt `PIXA3854` palm rejection:** Follow [docs/hardware/pixart-pixa3854.md](hardware/pixart-pixa3854.md) for the copy-paste `udev` rule to enable raw capacitive palm and graze detection (which lets you turn off Disable While Typing).
* **Framework 13 native `96 steps/mm` (`8x`) resolution unlock:** On Linux `6.12+`, install the optional standalone HID-BPF package in [contrib/hid-bpf/pixart-pixa3854-hires/](../contrib/hid-bpf/pixart-pixa3854-hires/README.md).
* **Browsers, Electron, Steam, and WebKitGTK apps:** `libtouchpadphysics-compat` (enabled by default in `libtouchpadphysics-linux`) handles Steam/XWayland CEF and Wayland WebKitGTK 4.x/6.0 automatically. See [app-recommendations.md](app-recommendations.md) for Chromium/Electron launch flags, Firefox settings, and custom `~/.config/touchpadphysics/compat.conf` rules.
* **Logs and bug-report traces:** See [logging-and-tracing.md](logging-and-tracing.md) for `COSMIC_TOUCHPAD_LOG` and on-demand rolling `.jsonl` trace dumps.

---

## 4. Building and installing the C11 libraries

If you are building `libtouchpadphysics` itself for C/C++ compositors or packaging:

```bash
meson setup build
meson compile -C build
meson test -C build
sudo meson install -C build
```

This installs `libtouchpadphysics` (core), `libtouchpadphysics-compat`, `libtouchpadphysics-linux`, `libtouchpadphysics-hardware`, `libtouchpadphysics-trace`, public headers, and `pkg-config` files. Pass `-Dclient_compat=false`, `-Dhardware_assist=false`, `-Dlinux_runtime=false`, or `-Dtrace_recorder=false` to build only the pieces you need, or run `make` in the repository root for a Meson-free build of the core library.

Rust compositors do not need a system install: the crates under `bindings/rust/` compile the bundled C11 sources directly via `cc`. See [compositor-integration.md](compositor-integration.md) for integration details.
