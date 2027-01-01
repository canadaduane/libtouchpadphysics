#ifndef TOUCHPADPHYSICS_TRACE_H
#define TOUCHPADPHYSICS_TRACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics.h"
#include "touchpadphysics-evdev.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_TRACE_SCHEMA_VERSION      1U
#define TPP_TRACE_DEFAULT_WINDOW_SECS 300ULL
#define TPP_TRACE_MIN_WINDOW_SECS     10ULL
#define TPP_TRACE_MAX_WINDOW_SECS     3600ULL
#define TPP_TRACE_DEFAULT_MAX_BYTES   (16U * 1024U * 1024U)
#define TPP_TRACE_MIN_MAX_BYTES       1024U
#define TPP_TRACE_MAX_NOTE_LEN        80U

typedef struct tpp_trace_recorder tpp_trace_recorder_t;

typedef bool (*tpp_trace_write_fn)(const char *data, size_t len, void *user_data);

typedef struct {
    uint32_t rows;
    uint32_t cols;
    double width_mm;
    double height_mm;
    bool origin_top_left;
    uint8_t reserved[7]; /* always 0 */
} tpp_trace_heatmap_geom_t;

/* Lightweight borrowed view of a raw heatmap frame passed to tpp_trace_record_heatmap_frame(). */
typedef struct {
    uint64_t t_start_ns;
    uint64_t t_end_ns;
    tpp_trace_heatmap_geom_t geom;
    uint32_t rows_read;
    uint32_t decoded_cells;
    uint32_t n_blobs;
    uint32_t n_matched;
    uint32_t n_targets;
    uint32_t n_cells;
    bool is_reprobe;
    uint8_t reserved[7]; /* always 0 */
    const tpp_telemetry_target_t *targets;
    const int16_t *cells;
} tpp_trace_heatmap_frame_t;

/* Borrowed per-device metadata included in the leading session_meta JSONL line. */
typedef struct {
    const char *sysname;
    const char *name;
    const char *assist_driver; /* optional; NULL serializes as JSON null */
    tpp_device_info_t dev_info;
    tpp_config_t config;
    tpp_trace_heatmap_geom_t heatmap_geom;
    bool has_heatmap_geom;
    uint8_t reserved[7]; /* always 0 */
} tpp_trace_device_meta_t;

typedef struct {
    uint64_t entry_count;
    uint64_t approx_bytes;
    uint64_t evicted_count;
} tpp_trace_stats_t;

/* Create a rolling binary trace recorder bounded by window_secs (0 => default 300 s) and
 * max_bytes (0 => default 16 MiB, clamped >= TPP_TRACE_MIN_MAX_BYTES).
 */
TPP_API tpp_trace_recorder_t *tpp_trace_recorder_create(uint64_t window_secs, size_t max_bytes);
TPP_API void tpp_trace_recorder_destroy(tpp_trace_recorder_t *rec);
TPP_API void tpp_trace_recorder_clear(tpp_trace_recorder_t *rec);
TPP_API bool tpp_trace_recorder_stats(const tpp_trace_recorder_t *rec, tpp_trace_stats_t *out);

TPP_API void tpp_trace_record_evdev_frame(tpp_trace_recorder_t *rec,
                                          uint64_t t_ns,
                                          const char *device_sysname,
                                          bool syn_dropped,
                                          const tpp_contact_t *contacts,
                                          int32_t n_contacts,
                                          const tpp_evdev_button_t *buttons,
                                          int32_t n_buttons);

TPP_API void tpp_trace_record_typing(tpp_trace_recorder_t *rec, uint64_t t_ns);
TPP_API void tpp_trace_record_physics_flags(tpp_trace_recorder_t *rec,
                                            uint64_t t_ns,
                                            uint32_t flags);
TPP_API void tpp_trace_record_focus_changed(tpp_trace_recorder_t *rec, uint64_t t_ns);
TPP_API void tpp_trace_record_vsync_tick(tpp_trace_recorder_t *rec,
                                         uint64_t present_ns,
                                         uint64_t now_ns);

TPP_API void tpp_trace_record_heatmap_frame(tpp_trace_recorder_t *rec,
                                            const char *device_sysname,
                                            const tpp_trace_heatmap_frame_t *frame);

TPP_API void tpp_trace_record_telemetry_applied(tpp_trace_recorder_t *rec,
                                                uint64_t t_ns,
                                                const char *device_sysname,
                                                const tpp_contact_telemetry_t *items,
                                                int32_t n_items);

TPP_API void tpp_trace_record_tpp_events(tpp_trace_recorder_t *rec,
                                         uint64_t t_ns,
                                         const char *device_sysname,
                                         const tpp_event_batch_t *batch);

TPP_API void tpp_trace_record_log(tpp_trace_recorder_t *rec,
                                  const char *device_sysname,
                                  const tpp_log_record_t *record,
                                  uint64_t fallback_t_ns);

/* Sanitize a free-form incident dump note to ASCII alnum, '_', '-', '.', and collapsed spaces
 * (up to TPP_TRACE_MAX_NOTE_LEN bytes). Writes a NUL-terminated string to out[0..out_cap-1]
 * and returns the sanitized length (0 if empty or invalid args).
 */
TPP_API size_t tpp_trace_sanitize_note(const char *raw, char *out, size_t out_cap);

/* Parse a trace window specification string (for example from an environment variable):
 * - NULL, empty, whitespace-only, "0", "off", "false", "none" -> 0 (disabled).
 * - "1", "true", "on" -> TPP_TRACE_DEFAULT_WINDOW_SECS (300).
 * - Positive ASCII decimal integer ('0'..'9' only) -> clamped to
 *   [TPP_TRACE_MIN_WINDOW_SECS, TPP_TRACE_MAX_WINDOW_SECS].
 * - Any other string (including signs or trailing characters) -> 0 (disabled).
 */
TPP_API uint64_t tpp_trace_parse_window_secs(const char *spec);

/* Stream schema_version 1 JSONL (session_meta, buffered entries, incident_dump marker) to write_fn.
 * Returns true on success, false on invalid arguments or if write_fn returns false.
 */
TPP_API bool tpp_trace_dump_jsonl(const tpp_trace_recorder_t *rec,
                                  const tpp_trace_device_meta_t *devices,
                                  uint32_t n_devices,
                                  int64_t wall_unix_ms,
                                  uint64_t dump_t_ns,
                                  const char *note,
                                  tpp_trace_write_fn write_fn,
                                  void *user_data);

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(tpp_trace_heatmap_geom_t) == 32, "tpp_trace_heatmap_geom_t size");
_Static_assert(offsetof(tpp_trace_heatmap_geom_t, rows) == 0, "tpp_trace_heatmap_geom_t.rows");
_Static_assert(offsetof(tpp_trace_heatmap_geom_t, cols) == 4, "tpp_trace_heatmap_geom_t.cols");
_Static_assert(offsetof(tpp_trace_heatmap_geom_t, width_mm) == 8,
               "tpp_trace_heatmap_geom_t.width_mm");
_Static_assert(offsetof(tpp_trace_heatmap_geom_t, height_mm) == 16,
               "tpp_trace_heatmap_geom_t.height_mm");
_Static_assert(offsetof(tpp_trace_heatmap_geom_t, origin_top_left) == 24,
               "tpp_trace_heatmap_geom_t.origin_top_left");
_Static_assert(offsetof(tpp_trace_heatmap_geom_t, reserved) == 25,
               "tpp_trace_heatmap_geom_t.reserved");

_Static_assert(offsetof(tpp_trace_heatmap_frame_t, t_start_ns) == 0,
               "tpp_trace_heatmap_frame_t.t_start_ns");
_Static_assert(offsetof(tpp_trace_heatmap_frame_t, t_end_ns) == 8,
               "tpp_trace_heatmap_frame_t.t_end_ns");
_Static_assert(offsetof(tpp_trace_heatmap_frame_t, geom) == 16,
               "tpp_trace_heatmap_frame_t.geom");
_Static_assert(offsetof(tpp_trace_heatmap_frame_t, rows_read) == 48,
               "tpp_trace_heatmap_frame_t.rows_read");
_Static_assert(offsetof(tpp_trace_heatmap_frame_t, decoded_cells) == 52,
               "tpp_trace_heatmap_frame_t.decoded_cells");
_Static_assert(offsetof(tpp_trace_heatmap_frame_t, n_blobs) == 56,
               "tpp_trace_heatmap_frame_t.n_blobs");
_Static_assert(offsetof(tpp_trace_heatmap_frame_t, n_matched) == 60,
               "tpp_trace_heatmap_frame_t.n_matched");
_Static_assert(offsetof(tpp_trace_heatmap_frame_t, n_targets) == 64,
               "tpp_trace_heatmap_frame_t.n_targets");
_Static_assert(offsetof(tpp_trace_heatmap_frame_t, n_cells) == 68,
               "tpp_trace_heatmap_frame_t.n_cells");
_Static_assert(offsetof(tpp_trace_heatmap_frame_t, is_reprobe) == 72,
               "tpp_trace_heatmap_frame_t.is_reprobe");
_Static_assert(offsetof(tpp_trace_heatmap_frame_t, reserved) == 73,
               "tpp_trace_heatmap_frame_t.reserved");

_Static_assert(sizeof(tpp_trace_stats_t) == 24, "tpp_trace_stats_t size");
_Static_assert(offsetof(tpp_trace_stats_t, entry_count) == 0, "tpp_trace_stats_t.entry_count");
_Static_assert(offsetof(tpp_trace_stats_t, approx_bytes) == 8, "tpp_trace_stats_t.approx_bytes");
_Static_assert(offsetof(tpp_trace_stats_t, evicted_count) == 16,
               "tpp_trace_stats_t.evicted_count");
#endif

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_TRACE_H */
