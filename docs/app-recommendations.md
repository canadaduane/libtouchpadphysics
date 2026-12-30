# Application scroll recommendations

Wayland stops at `wl_pointer::axis_stop`, so several Linux apps added their own scroll scaling, easing curves, or client-side kinetic flings to compensate. When `libtouchpadphysics` provides 1:1 active scrolling and inertial momentum in the compositor, those app-level layers double up on the compositor stream.

This page collects per-app settings that restore flat 1:1 scrolling so compositor physics pass through unmodified.

## Chromium, Chrome, and Electron

On Wayland, Chromium's Ozone backend applies an extra multiplier to `WL_POINTER_AXIS_SOURCE_FINGER` deltas compared to GTK, Qt, and Firefox. Blink also layers a smooth-scrolling easing curve on top of incoming deltas.

Use these three flags together:

```text
--ozone-platform=wayland
--enable-features=WaylandUnscaledTouchpadScrolling
--disable-smooth-scrolling
```

- `--ozone-platform=wayland` runs Chromium natively on Wayland instead of XWayland. `WaylandUnscaledTouchpadScrolling` only takes effect on native Wayland.
- `--enable-features=WaylandUnscaledTouchpadScrolling` removes the extra Wayland touchpad delta multiplier so Chromium consumes raw pixel deltas 1:1.
- `--disable-smooth-scrolling` turns off Blink's easing curve so compositor inertia drives the scroll motion directly.

### Persistent setup

Choose the method that matches how you installed the browser or Electron app.

**Flatpak browsers.** Flathub browser wrappers read a flags file inside the app's sandbox config directory. Create or edit the matching file and add the three flags, one per line:

- Chromium: `~/.var/app/org.chromium.Chromium/config/chromium-flags.conf`
- Ungoogled Chromium: `~/.var/app/io.github.ungoogled_software.ungoogled_chromium/config/chromium-flags.conf`
- Google Chrome: `~/.var/app/com.google.Chrome/config/chrome-flags.conf`

**Flatpak Electron apps.** Electron and Flathub's `zypak` wrapper have no global `electron-flags.conf` or environment variable for arbitrary Chromium switches. Even wrappers that read a flags file can clobber `--enable-features=`: Obsidian's `obsidian.sh` reads `~/.var/app/md.obsidian.Obsidian/config/obsidian/user-flags.conf` first and appends `--enable-features=WaylandWindowDecorations` afterward, overwriting any `--enable-features=` in `user-flags.conf`. Use a local `.desktop` override for Flathub Electron apps including Vesktop, Obsidian, Signal, Bitwarden, Mattermost, Podman Desktop, VS Code, VSCodium, and Bruno.

Copy the exported desktop entry from `~/.local/share/flatpak/exports/share/applications/<app-id>.desktop` for user installs, or `/var/lib/flatpak/exports/share/applications/<app-id>.desktop` for system installs, into `~/.local/share/applications/`. Append the three flags to `Exec=` right before `@@u %U @@` or `%U`, then refresh the desktop database. Chromium honors only the last `--enable-features=` switch on `argv`, so merge any existing or wrapper-injected features, such as Obsidian's `WaylandWindowDecorations` or Mattermost's `WebRTCPipeWireCapturer`, into one comma-separated `--enable-features=` value. For example, for Vesktop (`dev.vencord.Vesktop`):

```ini
Exec=/usr/bin/flatpak run --branch=stable --arch=x86_64 --command=startvesktop --file-forwarding dev.vencord.Vesktop --ozone-platform=wayland --enable-features=WaylandUnscaledTouchpadScrolling --disable-smooth-scrolling @@u %U @@
```

```bash
update-desktop-database ~/.local/share/applications
```

The host desktop launcher reads `~/.local/share/applications/` outside the Flatpak sandbox, so no extra Flatpak filesystem permission is needed even if the `.desktop` file is a symlink.

**Arch and derivatives.** Put the same three lines in `~/.config/chromium-flags.conf`, `~/.config/chrome-flags.conf`, or `~/.config/electron-flags.conf`. `~/.config/electron-flags.conf` applies to apps using Arch's `/usr/bin/electron` wrapper, not bundled Electron apps.

**Debian, Ubuntu, Pop!_OS, and Fedora native packages.** Standard `.deb` and `.rpm` packages ignore `~/.config/*-flags.conf`. Copy the launcher to your user applications directory so package updates do not overwrite your edit:

```bash
cp /usr/share/applications/chromium.desktop ~/.local/share/applications/
```

Append the flags to every `Exec=` line in `~/.local/share/applications/chromium.desktop` right before `%U`. Most Chromium desktop files have three `Exec=` lines for the main window, new window, and incognito actions.

```ini
Exec=/usr/bin/chromium --ozone-platform=wayland --enable-features=WaylandUnscaledTouchpadScrolling --disable-smooth-scrolling %U
```

Refresh the desktop database:

```bash
update-desktop-database ~/.local/share/applications
```

For Debian's `chromium` package, you can instead configure flags system-wide by adding a snippet under `/etc/chromium.d/`:

```bash
export CHROMIUM_FLAGS="$CHROMIUM_FLAGS --ozone-platform=wayland --enable-features=WaylandUnscaledTouchpadScrolling --disable-smooth-scrolling"
```

**In-browser flags.** `chrome://flags/#ozone-platform-hint` set to `Wayland` and `chrome://flags/#smooth-scrolling` set to `Disabled` persist inside your browser profile. `WaylandUnscaledTouchpadScrolling` has no `chrome://flags` toggle, so you still need one of the launch configs above for it.

### Verification

Quit the app completely so no background or tray process stays running, then relaunch it. For tray-minimized Flatpak Electron apps such as Vesktop, closing the window leaves the main process alive and causes relaunches to reuse it without the new flags; run `flatpak kill <app-id>` or quit from the tray icon first.

In Chromium or Chrome, open `chrome://version` and confirm all three flags appear in the **Command Line** row, then open `chrome://gpu` and confirm **Ozone platform** reports `wayland`. In Electron apps, check the running process arguments with `ps -ef | grep -i <app>` and confirm `--ozone-platform=wayland`, `WaylandUnscaledTouchpadScrolling`, and `--disable-smooth-scrolling` appear on the process command line.

## Firefox, Zen, and Gecko browsers

Gecko already maps `WL_POINTER_AXIS_SOURCE_FINGER` to 1:1 CSS pixels on Wayland, so no scaling multiplier change is needed.

Gecko also runs its own GTK kinetic scroll fling by default. If compositor momentum and Gecko's client-side fling double up or fight during mid-glide braking, disable Gecko's kinetic layer in `about:config`:

- Set `apz.gtk.kinetic_scroll.enabled` to `false`.

See [rationale.md](rationale.md) for measured `WL_POINTER_AXIS_SOURCE_FINGER` and `axis_stop` behavior in Firefox APZ.

## WebKitGTK and GTK 3

GTK 4 apps consume `GDK_SCROLL_UNIT_SURFACE` at 1:1 pixels and cancel toolkit momentum on `zwp_pointer_gesture_hold_v1`. Older GTK 3 and WebKitGTK layers still double up on the compositor scroll stream:

- **WebKit2GTK 4.x (GTK 3, used by Wails and Tauri apps such as Aerion and Nuclear).** `libgdk-3.so.0` divides `wl_pointer::axis` by `10.0`, and `libwebkit2gtk-4.1.so.0` multiplies touchpad smooth deltas by a hardcoded `40.0f` line step, producing a `4x` speed multiplier. On `wl_pointer::axis_stop`, `gdk_event_is_scroll_stop_event` launches WebKit's `ScrollAnimationKinetic`, which does not listen to `zwp_pointer_gesture_hold_v1`.
- **WebKitGTK 6.0 (GTK 4).** Scrolls 1:1 via `GDK_SCROLL_UNIT_SURFACE`, but still launches `ScrollAnimationKinetic` on `gdk_scroll_event_is_stop`.
- **Plain GTK 3 (`GtkScrolledWindow`).** Launches un-cancellable deceleration on `gdk_event_is_scroll_stop_event`.

WebKit2GTK 4.x has no environment variable or CLI switch to change the hardcoded `40.0f` multiplier. Use the optional MIT-licensed `LD_PRELOAD` shim in [contrib/gtk-scroll-shim/](../contrib/gtk-scroll-shim/README.md):

```bash
make -C contrib/gtk-scroll-shim all test
make -C contrib/gtk-scroll-shim install PREFIX="$HOME/.local"
```

The shim detects loaded toolkits via `dl_iterate_phdr()`:
- Activates automatically for WebKit2GTK 4.x (`0.25x` touchpad scale and scroll-stop suppression) and WebKitGTK 6.0 (scroll-stop suppression only).
- Leaves Gecko (`libxul.so`), plain GTK 4, Electron, and non-GTK processes untouched.
- Supports plain GTK 3 apps (such as Meld) as an opt-in via `TPP_GTK_SCROLL_PROFILE=gtk3`.

Attach to a Flatpak app by exposing the read-only shim directory and setting `LD_PRELOAD` to the absolute path:

```bash
flatpak override --user \
  --filesystem="$HOME/.local/lib/tpp-gtk-scroll-shim:ro" \
  --env=LD_PRELOAD="$HOME/.local/lib/tpp-gtk-scroll-shim/libtpp_gtk_scroll_shim.so" \
  io.github.hkdb.Aerion
```

Quit any running instance (`flatpak kill io.github.hkdb.Aerion`) and relaunch. See [contrib/gtk-scroll-shim/README.md](../contrib/gtk-scroll-shim/README.md) for native usage and `TPP_GTK_SCROLL_*` environment options.
