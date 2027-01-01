# Optional WebKitGTK and GTK 3 scroll shim (`libtpp_gtk_scroll_shim.so`)

When a Wayland compositor running `libtouchpadphysics` emits `WL_POINTER_AXIS_SOURCE_FINGER` and `wl_pointer::axis_stop`, GTK 4, Qt, Iced, GPUI, and Firefox/Gecko receive 1:1 smooth scrolling. Three GTK-family layers still double up on the compositor scroll stream:

- **WebKit2GTK 4.x (GTK 3, used by Wails and Tauri apps such as Aerion and Nuclear):** `libgdk-3.so.0` divides `wl_pointer::axis` by `10.0`, then `libwebkit2gtk-4.1.so.0` multiplies touchpad smooth deltas by a hardcoded `40.0f` (`Scrollbar::pixelsPerLineStep()`), producing a `4x` speed multiplier. On `wl_pointer::axis_stop`, `gdk_event_is_scroll_stop_event` starts `ScrollAnimationKinetic`, which ignores `zwp_pointer_gesture_hold_v1` cancellation.
- **WebKitGTK 6.0 (GTK 4):** Already consumes `GDK_SCROLL_UNIT_SURFACE` at 1:1 (no `4x` scaling), but still launches `ScrollAnimationKinetic` on `gdk_scroll_event_is_stop`.
- **Plain GTK 3 (`GtkScrolledWindow`):** Launches un-cancellable deceleration on `gdk_event_is_scroll_stop_event`.

This standalone MIT-licensed `LD_PRELOAD` shim inspects loaded shared libraries via `dl_iterate_phdr()` and applies a per-toolkit policy automatically:

| Detected toolkit | Default active | Touchpad delta scale | Suppress scroll-stop fling |
| --- | --- | --- | --- |
| Gecko (`libxul.so`) | Guard (always pass-through) | `1.0` | No |
| WebKit2GTK 4.x (`libwebkit2gtk-4.*`) | Yes | `0.25` (cancels `4x`) | Yes |
| WebKitGTK 6.0 (`libwebkitgtk-6.0`) | Yes | `1.0` | Yes |
| Plain GTK 3 (`libgtk-3.so` / `libgdk-3.so`) | Opt-in (`TPP_GTK_SCROLL_PROFILE=gtk3`) | `1.0` | Yes (when opted in) |
| Plain GTK 4, Electron, Qt, other processes | No-op | `1.0` | No |

Plain GTK 3 is opt-in because non-GTK apps (Chromium, Electron, Java) often load `libgtk-3.so.0` for file dialogs and theming, and custom GTK 3 canvases may expect `gdk_event_is_scroll_stop_event`.

## Requirements

- Any C11 compiler (`cc`) and standard libc/`libdl` (zero GTK or WebKit `-dev` headers required).
- On x86_64 and aarch64 glibc hosts, `dlopen` and `dlsym` are pinned to baseline glibc versions (`GLIBC_2.2.5` / `GLIBC_2.17`) so one host-built binary loads cleanly inside older Flatpak runtimes.

## Build, test, and install

```bash
make
make test
make install PREFIX="$HOME/.local"
```

This installs `~/.local/lib/tpp-gtk-scroll-shim/libtpp_gtk_scroll_shim.so`. Use `sudo make install` to install under `/usr/local/lib/tpp-gtk-scroll-shim/` instead.

## Usage

### Native app

```bash
LD_PRELOAD="$HOME/.local/lib/tpp-gtk-scroll-shim/libtpp_gtk_scroll_shim.so" my-webkitgtk-app
```

For a plain GTK 3 app (such as Meld):

```bash
TPP_GTK_SCROLL_PROFILE=gtk3 \
  LD_PRELOAD="$HOME/.local/lib/tpp-gtk-scroll-shim/libtpp_gtk_scroll_shim.so" meld
```

### Flatpak app

Expose the read-only shim directory to the sandbox and set `LD_PRELOAD` (use an absolute path because `ld.so` does not expand `~`):

```bash
flatpak override --user \
  --filesystem="$HOME/.local/lib/tpp-gtk-scroll-shim:ro" \
  --env=LD_PRELOAD="$HOME/.local/lib/tpp-gtk-scroll-shim/libtpp_gtk_scroll_shim.so" \
  io.github.hkdb.Aerion
```

Quit any running instance (`flatpak kill io.github.hkdb.Aerion`) before relaunching.

## Environment variables

All three environment variables are snapshotted once at process startup.

- `TPP_GTK_SCROLL_PROFILE=<name>`: Explicitly select a policy (`webkit2gtk-4`, `webkitgtk-6`, `gtk3`, `gecko`, or `off` to disable the shim). Unknown or overlong (`>= 64`-byte) values fail closed and disable the shim. Gecko processes (`libxul.so` / `XRE_main`) always stay pass-through even when this variable is set.
- `TPP_GTK_SCROLL_SCALE=<float>`: Override the GTK 3 touchpad scroll multiplier using a plain dot-decimal number in `(0.0, 100.0]` (locale-independent, default `0.25` for `webkit2gtk-4`). Takes effect only when a non-Gecko policy is active (for example, on plain GTK 3 it requires `TPP_GTK_SCROLL_PROFILE=gtk3`). Never overrides Gecko.
- `TPP_GTK_SCROLL_KEEP_STOP=1`: Set to `1` or `true` to keep `gdk_event_is_scroll_stop_event` and `gdk_scroll_event_is_stop` enabled. Useful if a WebKitGTK browser relies on two-finger horizontal history swipe gestures, which also inspect scroll-stop events.
