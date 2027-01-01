# Logging and trace recording

`libtouchpadphysics` supports two separate diagnostic tools because investigating a bug and improving a touch classifier need different data:

| Tool | Question it answers | Data volume | Where output goes |
| --- | --- | --- | --- |
| **Decision logging** (`COSMIC_TOUCHPAD_LOG` / `drain_logs`) | "Why did the current engine accept, reject, or cancel this touch?" | Small (discrete state transitions only; zero lines during steady pointer movement) | Compositor log (`systemd-journald`) |
| **Raw trace recording** (`COSMIC_TOUCHPAD_TRACE` / `drain_raw_frames`) | "What did the touchpad and capacitance sensor actually report so we can replay and improve the algorithm?" | Rolling in-RAM buffer (default 5 minutes, capped at 16 MiB) | Atomic `.jsonl` file written on demand |

Both tools are pull-based and default to zero or minimal overhead: core `libtouchpadphysics.so` never opens files, formats strings, or makes OS syscalls. `libtouchpadphysics-linux` provides unified log draining and opt-in lazy capture rings for `evdev`, applied telemetry, and hardware-assist heatmaps. `libtouchpadphysics-trace` owns the OS-independent rolling binary trace ring and canonical `schema_version: 1` `.jsonl` serializer. The compositor shell owns only `journald` output, the trigger socket, rate limiting, and atomic file creation.

```mermaid
flowchart LR
    subgraph Core["libtouchpadphysics (zero syscalls)"]
        Eng["tpp_engine_t"] --> EngLog["64-slot log ring"]
    end

    subgraph Hw["libtouchpadphysics-hardware (worker thread)"]
        SRAM["Capacitance SRAM read"] --> HwLog["64-slot log ring"]
        SRAM -->|"when capture enabled"| HwRaw["16-slot raw heatmap ring"]
    end

    subgraph Linux["libtouchpadphysics-linux (1 epoll fd)"]
        EvIn["evdev + timerfd"] --> Eng
        EvIn -->|"when capture enabled"| EvRing["32-slot evdev + telemetry rings"]
        EngLog --> LogDrain["Unified drain_logs()"]
        HwLog --> LogDrain
        HwRaw --> RawDrain["drain_assist_raw_frames()"]
    end

    subgraph Trace["libtouchpadphysics-trace (OS-independent)"]
        LogDrain -->|"when trace enabled"| Buf["Rolling RAM ring (5 min / 16 MiB)"]
        EvRing --> Buf
        RawDrain --> Buf
        Buf --> Ser["schema_version: 1 JSONL serializer"]
    end

    subgraph Shell["Compositor shell (for example cosmic-comp)"]
        LogDrain --> Journal["tracing -> systemd-journald"]
        Sock["Unix socket: dump [note]"] --> File["Atomic .jsonl file"]
        Ser --> File
    end
```

---

## 1. Quick start for users and testers (COSMIC)

If you are running `cosmic-comp` with `COSMIC_TOUCHPAD_ENGINE=tpp`, export the variables in your login shell profile (such as `~/.zprofile` or `~/.profile`, or a session wrapper such as `/usr/local/bin/start-cosmic-tpp` from [installing.md](installing.md)), then log out and back in. `/usr/bin/start-cosmic` launches `cosmic-session` and `cosmic-comp` directly through `${SHELL} -l`, so `~/.config/environment.d/` does not reach `cosmic-comp`.

```sh
export COSMIC_TOUCHPAD_ENGINE=tpp

# Decision logs in systemd-journald (defaults to warn when unset)
export COSMIC_TOUCHPAD_LOG=debug

# Rolling in-RAM trace recorder in seconds (1/true/on = 300s, clamped to 10..3600)
export COSMIC_TOUCHPAD_TRACE=300

# Optional output directory for dumped trace files (defaults to ~/touchpad-traces)
# export COSMIC_TOUCHPAD_TRACE_DIR=/path/to/traces
```

### 1.1 Reading decision logs (`COSMIC_TOUCHPAD_LOG`)

Decision logging works in standard release builds of `cosmic-comp` without rebuilding in debug mode.

- **Unset (default):** `warn` across all subsystems. Healthy sessions emit zero lines; real failures (`hidraw` read errors, backoff, ring overflows, or rejected config) appear automatically.
- **Disabled:** `COSMIC_TOUCHPAD_LOG=off`
- **Uniform level:** `error`, `warn`, `info`, `debug`, or `trace`
- **Per-subsystem filter:** comma-separated `subsystem=level` entries using `engine`, `contacts`, `scroll`, `tap`, `gesture`, `assist`, or `all`. Examples:
  - `COSMIC_TOUCHPAD_LOG=contacts=debug,tap=debug,assist=debug`
  - `COSMIC_TOUCHPAD_LOG=warn,tap=debug,assist=trace`

View recent decision logs from the last 5 minutes:

```bash
journalctl --user _COMM=cosmic-comp --since "5 minutes ago" -o short-precise
```

`tracing-journald` stores `libtouchpadphysics::*` in the structured `TARGET` field rather than inside the message text, so filter by subsystem natively with `TARGET=` (do not pipe through `grep libtouchpadphysics`):

```bash
journalctl --user _COMM=cosmic-comp --since "5 minutes ago" -o short-precise \
  TARGET=libtouchpadphysics::tap + TARGET=libtouchpadphysics::contacts + TARGET=libtouchpadphysics::assist
```

Watch decision logs live in a terminal while reproducing an issue:

```bash
journalctl --user -f _COMM=cosmic-comp -o short-precise
```

### 1.2 Capturing a raw trace on demand (`COSMIC_TOUCHPAD_TRACE`)

When `COSMIC_TOUCHPAD_TRACE` is unset, `0`, `false`, or `off`, `cosmic-comp` allocates zero trace memory, skips raw heatmap copies, and opens no socket.

When enabled (for example `COSMIC_TOUCHPAD_TRACE=300`), `cosmic-comp` keeps a rolling in-RAM buffer of the last 5 minutes (capped at 16 MiB), turns on raw capacitance heatmap capture in `libtouchpadphysics-hardware`, and listens on a private `0600` Unix socket at `$XDG_RUNTIME_DIR/cosmic-touchpad-trace.sock` (falling back to `cosmic-touchpad-trace-<pid>.sock` if another live compositor owns the default path). Saved traces automatically include `debug`-level decision logs even if `COSMIC_TOUCHPAD_LOG` stays at its quiet `warn` default.

Right after an unwanted click or missed gesture happens, save the buffer to `~/touchpad-traces/`:

```bash
printf 'dump\n' | nc -U "$XDG_RUNTIME_DIR/cosmic-touchpad-trace.sock"
```

You can add any short free-form note after `dump ` to remind yourself what happened (sanitized to ASCII letters, digits, `_`, `-`, `.`, and spaces, up to 80 characters):

```bash
printf 'dump thumb graze while typing\n' | nc -U "$XDG_RUNTIME_DIR/cosmic-touchpad-trace.sock"
```

The socket replies with the exact saved path:

```text
OK /home/<user>/touchpad-traces/tpp-trace-20261231-094512.jsonl
```

Triggering two dumps within 2 seconds returns `ERR rate_limited`. Back-to-back dumps never overwrite an existing file.

To save traces with a single keypress and see a desktop notification, bind a COSMIC custom keyboard shortcut to:

```bash
sh -c 'res=$(printf "dump\n" | nc -U "$XDG_RUNTIME_DIR/cosmic-touchpad-trace.sock"); notify-send "Touchpad trace" "$res"'
```

To confirm the running compositor picked up your variables and opened the socket after logging back in:

```bash
pid=$(pgrep -x cosmic-comp | head -n1)
tr '\0' '\n' < "/proc/$pid/environ" | grep '^COSMIC_TOUCHPAD_'
ls -l "$XDG_RUNTIME_DIR/cosmic-touchpad-trace.sock"
```

### 1.3 Privacy boundary

Trace files are designed to be safe to share on issue trackers.

| Recorded in `.jsonl` traces | Never recorded |
| --- | --- |
| Touchpad contact coordinates, states, ellipses, and button transitions (`evdev_frame`) | Keyboard keycodes, keysyms, or typed characters |
| Raw 2D capacitance grids and demanded target coordinates (`heatmap_frame`) | Window titles, application names, or Wayland surface IDs |
| Monotonic timestamps of typing bursts (`typing`) and focus changes (`focus_changed`) | Clipboard contents or screen contents |
| Semantic physics flags bitmask (`momentum_brake`, `fine_pointer`, `fine_scroll`) | File paths from socket input |
| Device dimensions, active `tpp_config_t`, emitted Wayland deltas, and decision logs | Network or user account data |

---

## 2. Reading the output

### 2.1 Anatomy of a decision log line

In `cosmic-comp` (and Rust's `LogRecord::Display`), each message formats as:

```text
cid=<contact_id> <kind> key=value ...
```

- **`cid=<id>`**: per-touch tracking ID (omitted for global records such as `mode_changed`, `engine_reset`, or `assist_backoff_changed`).
- **`<kind>`**: discrete event name such as `tap_committed`, `palm_locked`, `telemetry_cleared`, `contact_promoted`, `dwt_suppressed`, or `assist_read_err`.
- **`TARGET`, `LEVEL`, `DEVICE`, `T_NS`**: attached as structured `journald` fields (and as top-level JSON fields on `tpp_log` entries inside `.jsonl` traces), where `TARGET` is `libtouchpadphysics::<subsystem>` and `T_NS` is host `CLOCK_MONOTONIC` time in nanoseconds.

All 23 non-zero payload kinds emit identical field names, enum strings, hex prefixes, and float precisions in C and Rust. In [touchpadphysics-log-fmt.h](../include/touchpadphysics-log-fmt.h), `tpp_log_record_format_body()` matches Rust's `LogRecord::Display` byte-for-byte (`cid=<id> <kind> ... true/false`) and powers `libtouchpadphysics-trace`'s `tpp_log.message` field. The prefixed `tpp_log_record_format()` helper differs in three ways for standalone C log lines: it prepends `[LEVEL][subsystem] `, places `cid=<id>` after `<kind>` (`[LEVEL][subsystem] <kind> cid=<id> ...`), and prints booleans as `1`/`0`.

Example sequence from a live `cosmic-comp` session showing an intentional tap cleared by PixArt hardware assist:

```text
mode_changed IDLE->POINTER fingers=1
cid=24 telemetry_cleared major=15.37 minor=13.55 pressure=1.023 x=55.91 y=33.57 flags=0xe age_ns=40217396 anchor=true
mode_changed POINTER->IDLE fingers=0
cid=24 tap_committed path=tapped_timeout btn=0x110 fingers=1 verified=true x=55.91 y=33.57 major=15.37 pressure=1.023 travel=0.11 duration=0.108s dt_since_key=26.663s flags=0xe
```

### 2.2 Diagnosing false-positive clicks and assist failures

Start at the unwanted `tap_committed` line (`cid=<id>`) and read the 2 to 5 lines immediately before and after it:

| Observed log sequence | Cause and what to inspect |
| --- | --- |
| `tap_verify_wait` -> `tap_committed path=verify_timeout verified=false` (optionally followed by `telemetry_cleared ... anchor=false` or `palm_locked async=true`) | Hardware assist did not answer before the verify deadline, so the tap failed open. Check `telemetry_window_changed`, `assist_read_err`, and `assist_backoff_changed`. |
| `tap_verify_wait` -> `assist_read_ok ... targets=1 blobs=0 matched=0` -> `tap_committed path=verify_timeout verified=false` | The capacitance read succeeded, but no segmented blob matched the contact's `(x, y)` coordinates (`assist_read_ok` automatically promotes from `TRACE` to `DEBUG` whenever `matched < targets`). Capture a raw trace to inspect the 2D grid. |
| `telemetry_cleared major=18.20 minor=11.40 pressure=0.310 ... anchor=true` -> `tap_committed path=early_release verified=true` | Hardware assist matched the contact, but its `major_mm` was below `palm.max_major_mm` (`22.0 mm`) and `pressure` was at least `palm.min_pressure` (`0.26`). Capture a raw trace to compare against real finger taps. |
| `palm_locked reason=edge` (or `thumb_suppressed`) -> `contact_promoted reason=edge_escaped\|edge_paired\|thumb_cleared` -> `tap_committed` | The touch initially triggered non-sticky edge or thumb suppression, then escaped inward, paired within `pair_exempt_mm`, or left the thumb zone before lifting. |
| `tap_committed ... dt_since_key=0.312s` or `dt_since_key=none` | The tap landed after `dwt_timeout_s` (`0.300 s` default) expired, a keystroke arrived *after* the `8.5 ms` lookback touchdown timestamp (`t_ns < last_key_ns` logs `none`), or typing activity was not forwarded via `tpp_notify_typing_activity()`. |
| `assist_probe_fail step=open errno=13` on attach | The user lacks read/write access to `/dev/hidraw*` (`EACCES`). Follow the `udev` setup in [docs/hardware/pixart-pixa3854.md](hardware/pixart-pixa3854.md#1-enable-hidraw-access-udev-rule). |
| `assist_read_err reason=flock_busy` or `assist_backoff_changed in_backoff=true` | Another process holds the `hidraw` advisory lock or I2C feature reports are failing; the engine drops the tap-verify window to `0` until reads recover. |

### 2.3 Inside a saved `.jsonl` trace file

Each line in `~/touchpad-traces/tpp-trace-*.jsonl` is one self-contained JSON object:

```json
{"type":"session_meta","schema_version":1,"wall_unix_ms":1798711512000,"dump_t_ns":482200000000,"window_secs":300,"entry_count":412,"evicted_count":0,"devices":[{"sysname":"event6","name":"PIXA3854:00 093A:0274 Touchpad","dev_info":{"width_mm":111.4,"height_mm":73.0,"lookback_ns":0,"is_clickpad":true,"x_counts":1337,"y_counts":876,"firmware_deadband_mm":0.4},"config":{...},"assist_driver":"pixart","heatmap_geom":{"rows":19,"cols":29,"width_mm":111.4,"height_mm":73.0,"origin_top_left":true}}]}
{"type":"typing","t_ns":482180000000}
{"type":"evdev_frame","t_ns":482191000000,"device":"event6","syn_dropped":false,"contacts":[{"id":14,"state":"make_touch","flags":0,"x_mm":54.2,"y_mm":39.1,"fw_palm":false}],"buttons":[]}
{"type":"heatmap_frame","t_start_ns":482191500000,"t_end_ns":482219900000,"device":"event6","geom":{"rows":19,"cols":29,"width_mm":111.4,"height_mm":73.0,"origin_top_left":true},"rows_read":13,"decoded_cells":377,"is_reprobe":false,"n_blobs":1,"n_matched":1,"targets":[{"contact_id":14,"reason":"tap_verify","wanted_flags":14,"x_mm":54.2,"y_mm":39.1,"touchdown_ns":482191000000,"deadline_ns":482271000000}],"cells":[0,2,5,...]}
{"type":"telemetry_applied","t_ns":482220100000,"device":"event6","items":[{"contact_id":14,"sample_time_ns":482219900000,"flags":14,"major_mm":9.4,"minor_mm":6.8,"orientation_rad":0.12,"pressure":0.612,"fw_palm":false}]}
{"type":"tpp_events","t_ns":482220100000,"device":"event6","overflow":false,"events":[{"kind":"button","code":272,"pressed":true},{"kind":"button","code":272,"pressed":false}]}
{"type":"tpp_log","t_ns":482220100000,"device":"event6","level":"DEBUG","subsystem":"tap","contact_id":14,"message":"cid=14 tap_committed path=early_release btn=0x110 ..."}
{"type":"marker","t_ns":482250000000,"event":"incident_dump","note":"thumb graze while typing"}
```

Each `heatmap_frame` stores the exact `targets` list the worker matched against alongside the row-major `cells` array (`rows * cols`, with unread rows in a partial burst zero-filled), so offline replay reproduces the exact segmentation and matching step.

---

## 3. Integrating into a Wayland compositor

### 3.1 Why pull-based rings instead of `printf` or callbacks

- **Zero syscalls in the core library.** `libtouchpadphysics.so` never imports `stdio`, `vsnprintf`, or locale glue; formatting happens in Rust (`Display`, `no_std`) or optional C header `touchpadphysics-log-fmt.h`.
- **No re-entrancy or cross-thread callbacks.** Draining happens on the compositor's main loop after engine calls and on `notify_fd` wakeups, never mid-transition and never from the hardware assist worker thread.
- **Zero cost when off.** `TPP_LOG_OFF` skips log writes with one branch check, and raw heatmap capture defaults to `false` with zero allocated ring memory and zero cell copies.

### 3.2 Rust compositor example (`touchpadphysics-linux` + `touchpadphysics-trace`)

Enable the `linux` feature on `touchpadphysics-trace`. Parse per-subsystem log filters with `LogFilter::parse()` and trace window settings with `parse_window_secs()`, configure filters on attach, enable capture rings only when tracing is active, and drain capture rings with one `recorder.record_linux_dispatch()` call inside your `LinuxDevice::dispatch()` loop. Drain diagnostic logs separately via `dev.drain_logs_all()` so each record can be filtered for `tracing`/`journald` and forwarded to `recorder.record_log()` in one pass:

```rust
use touchpadphysics_linux::{LinuxDevice, LinuxDispatchStatus, LogFilter};
use touchpadphysics_trace::{DEFAULT_MAX_BYTES, TraceRecorder, parse_window_secs};

// 1. On touchpad attach:
let log_filter = LogFilter::parse(std::env::var("COSMIC_TOUCHPAD_LOG").ok().as_deref());
let window_secs = parse_window_secs(std::env::var("COSMIC_TOUCHPAD_TRACE").ok().as_deref());
let trace_enabled = window_secs.is_some();
let (c_level, c_mask) = log_filter.effective_c_filter(trace_enabled);
dev.set_log_filter(c_level, c_mask);
if trace_enabled {
    let _ = dev.set_evdev_capture(true);
    let _ = dev.set_telemetry_capture(true);
    let _ = dev.set_assist_raw_capture(true);
}
let mut recorder = window_secs.and_then(|s| TraceRecorder::new(s, DEFAULT_MAX_BYTES));

// 2. When dev.as_fd() is readable:
loop {
    let (res, batch) = dev.dispatch();
    if let Some(recorder) = recorder.as_mut() {
        let stats = recorder.record_linux_dispatch("event6", &mut dev, &res, &batch);
        if stats.dropped_assist_raw > 0 {
            eprintln!("dropped {} heatmap frames", stats.dropped_assist_raw);
        }
    }
    // `record_linux_dispatch` intentionally leaves log draining to the caller so logs can
    // feed both system logging (`tracing`/`journald`) and `recorder.record_log()` in one pass.
    dev.drain_logs_all(|log_batch| {
        for rec in &log_batch {
            if log_filter.allows(rec) {
                eprintln!("{rec}");
            }
            if let Some(recorder) = recorder.as_mut() {
                recorder.record_log("event6", rec, res.event_time_ns);
            }
        }
    });
    dispatch_events(batch);
    if res.status != LinuxDispatchStatus::More {
        break;
    }
}
```

**Release-build note for `tracing` users:** If your compositor builds with `tracing`'s `release_max_level_info` feature (as `cosmic-comp` does), `tracing::debug!` and `tracing::trace!` are stripped at compile time in release builds. Keep `release_max_level_info` intact for compositor performance, gate emission in the engine via `set_log_filter()`, and emit drained `Info`/`Debug`/`Trace` records through `tracing::info!` with a `level = %rec.level` field under the `libtouchpadphysics` target.

### 3.3 C11 compositor example (`libtouchpadphysics-linux` + `libtouchpadphysics-trace`)

Parse per-subsystem log filters with `tpp_log_filter_parse()` and trace windows with `tpp_trace_parse_window_secs()`, include `touchpadphysics-log-fmt.h` in your C/C++ compositor shell (never inside `libtouchpadphysics.so`) to format drained records, and use `tpp_trace_recorder_t` to buffer and stream `schema_version: 1` `.jsonl` dumps:

```c
#include "touchpadphysics-assist.h"      /* optional: include before linux/linux-trace for raw heatmaps */
#include "touchpadphysics-linux.h"
#include "touchpadphysics-log-fmt.h"
#include "touchpadphysics-trace.h"
#include "touchpadphysics-linux-trace.h" /* header-only bridge: tpp_linux_trace_record_dispatch() */

static void configure_diagnostics(tpp_linux_device_t *dev,
                                  const char *log_spec,
                                  const char *trace_spec,
                                  tpp_log_filter_t *filter_out,
                                  tpp_trace_recorder_t **trace_out) {
    tpp_log_filter_parse(log_spec, filter_out);
    uint64_t window_secs = tpp_trace_parse_window_secs(trace_spec);
    *trace_out = (window_secs > 0ULL)
        ? tpp_trace_recorder_create(window_secs, TPP_TRACE_DEFAULT_MAX_BYTES)
        : NULL;

    uint32_t level = TPP_LOG_OFF;
    uint32_t mask = 0U;
    tpp_log_filter_effective(filter_out,
                             (*trace_out != NULL) ? TPP_LOG_DEBUG : TPP_LOG_OFF,
                             &level, &mask);
    tpp_linux_device_set_log_filter(dev, level, mask);
}

static void flush_logs(tpp_linux_device_t *dev,
                       const tpp_log_filter_t *filter,
                       tpp_trace_recorder_t *trace,
                       uint64_t fallback_t_ns) {
    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];
    uint32_t dropped = 0U;
    bool more = false;
    char line[256];

    do {
        uint32_t n = tpp_linux_device_drain_logs(
            dev, recs, TPP_LOG_RING_CAPACITY, &dropped, &more);
        for (uint32_t i = 0U; i < n; i++) {
            if (tpp_log_filter_allows(filter, recs[i].level, recs[i].subsystem) &&
                tpp_log_record_format(&recs[i], line, sizeof(line)) > 0) {
                fprintf(stderr, "%s\n", line);
            }
            if (trace) {
                tpp_trace_record_log(trace, "event6", &recs[i], fallback_t_ns);
            }
        }
    } while (more);
}
```

On attach, inspect `tpp_linux_device_assist_probe_result(dev, &status, &detail)` (or `tpp_assist_probe_evdev()` when using core directly) and format `detail` when `detail.kind != 0` to see the failing step (`open`, `flock`, `reg_read`, `unsupported_part`, `sram_init`, `eventfd`, `thread`, or `alloc`) and `errno`. When trace capture is enabled, enable `tpp_linux_device_set_evdev_capture()`, `tpp_linux_device_set_telemetry_capture()`, and `tpp_linux_device_set_assist_raw_capture()` on attach, call `tpp_linux_trace_record_dispatch(trace, dev, sysname, &res, &batch, &stats)` on each `dispatch()` turn (keeping `flush_logs()` separate so logs feed both system logging and `tpp_trace_record_log()`), and stream the `.jsonl` file on demand via `tpp_trace_dump_jsonl()`.

---

## 4. Related documentation

- [docs/foundation.md](foundation.md): Authoritative system theory, five-layer stack, invariants, and empirical basis.
- [docs/compositor-integration.md](compositor-integration.md): Wayland compositor recipe, C11/Rust event loops, and `cosmic-comp` walkthrough.
- [docs/physics-model.md](physics-model.md): Internal resampler, FSMs 1 through 5, tap/button arbiter, and tuning API.
- [docs/hardware-assist.md](hardware-assist.md): Shared heatmap segmentation, adaptive timing, and how to add new hardware assist drivers.
- [docs/hardware/pixart-pixa3854.md](hardware/pixart-pixa3854.md): Framework 13 / PixArt `PIXA3854` `udev` setup and controller notes.
- [docs/engineering-practices.md](engineering-practices.md): Zero-syscall enforcement, sanitizer verification, and ABI checking rules.
