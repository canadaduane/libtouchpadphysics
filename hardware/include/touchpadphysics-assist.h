#ifndef TOUCHPADPHYSICS_ASSIST_H
#define TOUCHPADPHYSICS_ASSIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics.h"
#include "touchpadphysics-heatmap.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_ASSIST_TIMING_WINDOW 20
#define TPP_ASSIST_RAW_RING_CAPACITY 16U

typedef struct {
    uint64_t initial_estimate_ns;    /* 0 = let driver supply its default cold-start estimate */
    uint64_t budget_margin_ns;       /* headroom added above observed p95 tail (default 12 ms) */
    uint64_t backoff_base_ns;        /* initial error backoff duration (default 500 ms) */
    uint64_t backoff_max_ns;         /* max exponential error backoff duration (default 5000 ms) */
    uint64_t reprobe_interval_ns;    /* periodic re-probe escape after stall suppression (default 5000 ms) */
    uint32_t error_backoff_threshold; /* consecutive errors before entering backoff (default 3) */
    uint32_t reserved;               /* always 0 */
} tpp_assist_timing_params_t;

/* Pure zero-syscall runtime latency tracker (20-sample p95 window + error backoff). */
typedef struct {
    tpp_assist_timing_params_t params;
    uint64_t samples_ns[TPP_ASSIST_TIMING_WINDOW];
    uint64_t backoff_until_ns;
    uint64_t last_attempt_ns;
    uint32_t sample_count;
    uint32_t sample_head;
    uint32_t consecutive_errors;
    bool has_attempt;
    uint8_t reserved[3];
} tpp_assist_timing_t;

typedef struct {
    tpp_heatmap_params_t heatmap;
    tpp_assist_timing_params_t timing;
    uint32_t partial_row_margin;     /* extra rows read below lowest demanded target (default 3) */
    bool allow_partial_reads;        /* true enables row-capped SRAM bursts when supported (default true) */
    uint8_t reserved[3];             /* always 0 */
} tpp_assist_options_t;

typedef enum {
    TPP_ASSIST_PROBE_OK = 0,
    TPP_ASSIST_PROBE_UNSUPPORTED = 1,
    TPP_ASSIST_PROBE_NO_PERMISSION = 2,
    TPP_ASSIST_PROBE_IO_ERROR = 3,
    TPP_ASSIST_PROBE_INVALID_ARGS = 4
} tpp_assist_probe_status_t;

typedef struct {
    uint32_t status;         /* tpp_assist_probe_status_t */
    uint32_t reserved;       /* always 0 */
    tpp_log_record_t detail; /* detail.kind == 0 when absent; populated on probe failure */
} tpp_assist_probe_result_t;

typedef struct {
    uint64_t t_start_ns;                              /* host CLOCK_MONOTONIC read start */
    uint64_t t_end_ns;                                /* host CLOCK_MONOTONIC read end */
    tpp_heatmap_geometry_t geom;                      /* 32 bytes: rows, cols, width_mm, height_mm, origin_top_left */
    uint32_t rows_read;                               /* complete rows backed by burst bytes (<= geom.rows) */
    uint32_t decoded_cells;                           /* bytes-backed cells (trailing cells zero-filled) */
    uint32_t n_targets;                               /* demanded targets snapshotted for this read */
    uint32_t n_blobs;                                 /* segmented blobs */
    uint32_t n_matched;                               /* targets matched to segmented blobs */
    bool is_reprobe;                                  /* true when triggered by periodic stall-recovery reprobe */
    uint8_t reserved[3];                              /* always 0 */
    tpp_telemetry_target_t targets[TPP_MAX_CONTACTS]; /* 480 bytes: exact worker demand snapshot */
    int16_t cells[TPP_HEATMAP_MAX_CELLS];             /* 4096 bytes: row-major capacitance deltas */
} tpp_assist_heatmap_frame_t;

typedef struct tpp_assist tpp_assist_t;

/* Populate default timing tracker parameters. */
TPP_API void tpp_assist_timing_params_default(tpp_assist_timing_params_t *params);

/* Return true when timing parameters are internally consistent. */
TPP_API bool tpp_assist_timing_params_validate(const tpp_assist_timing_params_t *params);

/* Initialize a runtime latency tracker with params (or defaults if NULL) and a driver cold-start estimate. */
TPP_API void tpp_assist_timing_init(tpp_assist_timing_t *timing,
                                    const tpp_assist_timing_params_t *params,
                                    uint64_t driver_default_estimate_ns);

/* Record a completed read duration at monotonic timestamp now_ns. Clears error backoff. */
TPP_API void tpp_assist_timing_observe_ok(tpp_assist_timing_t *timing,
                                          uint64_t now_ns,
                                          uint64_t duration_ns);

/* Record a failed read at monotonic timestamp now_ns, advancing exponential error backoff. */
TPP_API void tpp_assist_timing_observe_err(tpp_assist_timing_t *timing, uint64_t now_ns);

/* Return true when consecutive errors have reached error_backoff_threshold. */
TPP_API bool tpp_assist_timing_in_backoff(const tpp_assist_timing_t *timing);

/* Return observed 95th-percentile read latency (or initial estimate when empty, or 0 in error backoff). */
TPP_API uint64_t tpp_assist_timing_observed_tail_ns(const tpp_assist_timing_t *timing);

/* Return observed minimum read latency once >= 3 samples exist (0 otherwise). */
TPP_API uint64_t tpp_assist_timing_observed_min_ns(const tpp_assist_timing_t *timing);

/* Return true if launching a read at now_ns can plausibly beat deadline_ns (or periodic re-probe is due). */
TPP_API bool tpp_assist_timing_should_launch(const tpp_assist_timing_t *timing,
                                             uint64_t now_ns,
                                             uint64_t deadline_ns);

/* Clear error backoff (for example on suspend/resume) while preserving learned hardware latency. */
TPP_API void tpp_assist_timing_reset(tpp_assist_timing_t *timing);

/* Populate default assist options. Pass opts_size == sizeof(tpp_assist_options_t). */
TPP_API bool tpp_assist_options_default(tpp_assist_options_t *opts, size_t opts_size);

/* Validate assist options. Pass opts_size == sizeof(tpp_assist_options_t). */
TPP_API bool tpp_assist_options_validate(const tpp_assist_options_t *opts, size_t opts_size);

/* Probe registered hardware assist drivers for a Linux evdev sysname (e.g. "event6").
 * Pass opts == NULL and opts_size == 0 to apply defaults.
 * Pass result_out == NULL and result_size == 0 if probe diagnostics are not needed, or pass
 * result_size == sizeof(tpp_assist_probe_result_t). Returns NULL when no driver attaches.
 */
TPP_API tpp_assist_t *tpp_assist_probe_evdev(const char *evdev_sysname,
                                             const tpp_device_info_t *dev,
                                             const tpp_assist_options_t *opts,
                                             size_t opts_size,
                                             tpp_assist_probe_result_t *result_out,
                                             size_t result_size);

TPP_API void tpp_assist_destroy(tpp_assist_t *assist);

/* Return the attached driver's short identifier (e.g. "pixart"), or NULL if assist is NULL. */
TPP_API const char *tpp_assist_driver_name(const tpp_assist_t *assist);

/* Return the attached hardware sensor's reported firmware deadband in mm, or 0.0 if none. */
TPP_API double tpp_assist_firmware_deadband_mm(const tpp_assist_t *assist);

/* Return a readable eventfd (or -1 if unavailable) signaled when new telemetry is ready,
 * consecutive read errors enter backoff, a filtered log record or raw heatmap frame is
 * enqueued, or a partial poll or drain leaves unread items.
 */
TPP_API int tpp_assist_get_notify_fd(const tpp_assist_t *assist);

/* Query the driver's current observed p95 latency and budget margin for tpp_engine_set_telemetry_latency(). */
TPP_API void tpp_assist_get_latency(const tpp_assist_t *assist,
                                    uint64_t *observed_tail_ns_out,
                                    uint64_t *margin_ns_out);

/* Publish the engine's latest telemetry demand at monotonic timestamp now_ns. */
TPP_API void tpp_assist_update_demand(tpp_assist_t *assist,
                                      uint64_t now_ns,
                                      const tpp_telemetry_demand_t *demand);

/* Drain ready telemetry items and clear notify_fd. Returns number of items written
 * (or 0 if assist or out_items is NULL, or max_items <= 0). Re-signals notify_fd if
 * unread telemetry items remain after a partial poll.
 */
TPP_API int tpp_assist_poll(tpp_assist_t *assist,
                            tpp_contact_telemetry_t *out_items,
                            int max_items);

/* Pause, resume, or reset the assist worker cleanly across VT switch, s2idle, or SYN_DROPPED. */
TPP_API void tpp_assist_pause(tpp_assist_t *assist);
TPP_API void tpp_assist_resume(tpp_assist_t *assist);
TPP_API void tpp_assist_reset(tpp_assist_t *assist);

/* Configure structured pull-based diagnostic logging on the assist worker (default: TPP_LOG_OFF).
 * Levels above TPP_LOG_TRACE clamp to TPP_LOG_OFF; subsystem_mask is masked to TPP_LOG_SUBSYS_ALL.
 */
TPP_API void tpp_assist_set_log_filter(tpp_assist_t *assist,
                                       uint32_t level,
                                       uint32_t subsystem_mask);

/* Drain up to max_records buffered assist log entries in FIFO order.
 * Canonical notify_fd wakeup order: tpp_assist_poll() -> tpp_assist_get_latency() ->
 * tpp_assist_drain_logs() -> tpp_assist_drain_raw_frames().
 * Re-signals notify_fd if unread log records remain after a partial drain.
 * Passing assist == NULL, out_records == NULL, or max_records == 0 is a no-op that returns 0
 * without mutating buffered entries and writes *dropped_out = 0 when dropped_out != NULL.
 */
TPP_API uint32_t tpp_assist_drain_logs(tpp_assist_t *assist,
                                       tpp_log_record_t *out_records,
                                       uint32_t max_records,
                                       uint32_t *dropped_out);

/* Enable or disable opt-in raw heatmap frame capture (default: false).
 * Ring storage is allocated lazily when enabled and freed when disabled or destroyed.
 * Returns false on NULL assist or allocation failure (leaving capture disabled).
 */
TPP_API bool tpp_assist_set_raw_capture(tpp_assist_t *assist, bool enabled);

/* Drain up to max_frames buffered raw heatmap frames in FIFO order.
 * Canonical notify_fd wakeup order: tpp_assist_poll() -> tpp_assist_get_latency() ->
 * tpp_assist_drain_logs() -> tpp_assist_drain_raw_frames().
 * Re-signals notify_fd if unread frames remain after a partial drain.
 * Passing assist == NULL, out_frames == NULL, or max_frames == 0 (or calling while capture
 * is disabled) is a no-op that returns 0 without mutating buffered frames and writes
 * *dropped_out = 0 when dropped_out != NULL.
 */
TPP_API uint32_t tpp_assist_drain_raw_frames(tpp_assist_t *assist,
                                             tpp_assist_heatmap_frame_t *out_frames,
                                             uint32_t max_frames,
                                             uint32_t *dropped_out);

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(tpp_assist_timing_params_t) == 48, "tpp_assist_timing_params_t size");
_Static_assert(offsetof(tpp_assist_timing_params_t, initial_estimate_ns) == 0, "tpp_assist_timing_params_t.initial_estimate_ns");
_Static_assert(offsetof(tpp_assist_timing_params_t, budget_margin_ns) == 8, "tpp_assist_timing_params_t.budget_margin_ns");
_Static_assert(offsetof(tpp_assist_timing_params_t, backoff_base_ns) == 16, "tpp_assist_timing_params_t.backoff_base_ns");
_Static_assert(offsetof(tpp_assist_timing_params_t, backoff_max_ns) == 24, "tpp_assist_timing_params_t.backoff_max_ns");
_Static_assert(offsetof(tpp_assist_timing_params_t, reprobe_interval_ns) == 32, "tpp_assist_timing_params_t.reprobe_interval_ns");
_Static_assert(offsetof(tpp_assist_timing_params_t, error_backoff_threshold) == 40, "tpp_assist_timing_params_t.error_backoff_threshold");
_Static_assert(offsetof(tpp_assist_timing_params_t, reserved) == 44, "tpp_assist_timing_params_t.reserved");

_Static_assert(sizeof(tpp_assist_timing_t) == 240, "tpp_assist_timing_t size");
_Static_assert(offsetof(tpp_assist_timing_t, params) == 0, "tpp_assist_timing_t.params");
_Static_assert(offsetof(tpp_assist_timing_t, samples_ns) == 48, "tpp_assist_timing_t.samples_ns");
_Static_assert(offsetof(tpp_assist_timing_t, backoff_until_ns) == 208, "tpp_assist_timing_t.backoff_until_ns");
_Static_assert(offsetof(tpp_assist_timing_t, last_attempt_ns) == 216, "tpp_assist_timing_t.last_attempt_ns");
_Static_assert(offsetof(tpp_assist_timing_t, sample_count) == 224, "tpp_assist_timing_t.sample_count");
_Static_assert(offsetof(tpp_assist_timing_t, sample_head) == 228, "tpp_assist_timing_t.sample_head");
_Static_assert(offsetof(tpp_assist_timing_t, consecutive_errors) == 232, "tpp_assist_timing_t.consecutive_errors");
_Static_assert(offsetof(tpp_assist_timing_t, has_attempt) == 236, "tpp_assist_timing_t.has_attempt");
_Static_assert(offsetof(tpp_assist_timing_t, reserved) == 237, "tpp_assist_timing_t.reserved");

_Static_assert(sizeof(tpp_assist_options_t) == 88, "tpp_assist_options_t size");
_Static_assert(offsetof(tpp_assist_options_t, heatmap) == 0, "tpp_assist_options_t.heatmap");
_Static_assert(offsetof(tpp_assist_options_t, timing) == 32, "tpp_assist_options_t.timing");
_Static_assert(offsetof(tpp_assist_options_t, partial_row_margin) == 80, "tpp_assist_options_t.partial_row_margin");
_Static_assert(offsetof(tpp_assist_options_t, allow_partial_reads) == 84, "tpp_assist_options_t.allow_partial_reads");
_Static_assert(offsetof(tpp_assist_options_t, reserved) == 85, "tpp_assist_options_t.reserved");

_Static_assert(sizeof(tpp_assist_probe_result_t) == 72, "tpp_assist_probe_result_t size");
_Static_assert(offsetof(tpp_assist_probe_result_t, status) == 0, "tpp_assist_probe_result_t.status");
_Static_assert(offsetof(tpp_assist_probe_result_t, reserved) == 4, "tpp_assist_probe_result_t.reserved");
_Static_assert(offsetof(tpp_assist_probe_result_t, detail) == 8, "tpp_assist_probe_result_t.detail");

_Static_assert(sizeof(tpp_assist_heatmap_frame_t) == 4648, "tpp_assist_heatmap_frame_t size");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, t_start_ns) == 0, "tpp_assist_heatmap_frame_t.t_start_ns");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, t_end_ns) == 8, "tpp_assist_heatmap_frame_t.t_end_ns");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, geom) == 16, "tpp_assist_heatmap_frame_t.geom");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, rows_read) == 48, "tpp_assist_heatmap_frame_t.rows_read");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, decoded_cells) == 52, "tpp_assist_heatmap_frame_t.decoded_cells");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, n_targets) == 56, "tpp_assist_heatmap_frame_t.n_targets");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, n_blobs) == 60, "tpp_assist_heatmap_frame_t.n_blobs");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, n_matched) == 64, "tpp_assist_heatmap_frame_t.n_matched");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, is_reprobe) == 68, "tpp_assist_heatmap_frame_t.is_reprobe");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, reserved) == 69, "tpp_assist_heatmap_frame_t.reserved");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, targets) == 72, "tpp_assist_heatmap_frame_t.targets");
_Static_assert(offsetof(tpp_assist_heatmap_frame_t, cells) == 552, "tpp_assist_heatmap_frame_t.cells");
#endif

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_ASSIST_H */
