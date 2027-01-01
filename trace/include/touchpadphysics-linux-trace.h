#ifndef TOUCHPADPHYSICS_LINUX_TRACE_H
#define TOUCHPADPHYSICS_LINUX_TRACE_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "touchpadphysics-linux.h"
#include "touchpadphysics-trace.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Summary of capture-ring drops and latest heatmap geometry observed during one
 * tpp_linux_trace_record_dispatch() call.
 */
typedef struct {
    uint32_t dropped_evdev;
    uint32_t dropped_telemetry;
    uint32_t dropped_assist_raw;
    bool has_heatmap_geom;
    tpp_trace_heatmap_geom_t last_heatmap_geom;
} tpp_linux_trace_drain_stats_t;

static inline uint32_t tpp_linux_trace_add_u32_sat(uint32_t a, uint32_t b) {
    return (b > UINT32_MAX - a) ? UINT32_MAX : (a + b);
}

/* Drain a single tpp_linux_device_dispatch() cycle's capture rings (decoded evdev frames,
 * timestamp-grouped applied telemetry, and optional hardware-assist raw heatmap frames),
 * fallback tick metadata, and emitted event batch into rec.
 *
 * Intentionally does NOT drain diagnostic logs: compositors should drain logs separately
 * via tpp_linux_device_drain_logs() so each record can be filtered for system logging
 * (journald/syslog) and passed to tpp_trace_record_log() in one pass.
 */
static inline void tpp_linux_trace_record_dispatch(
    tpp_trace_recorder_t *rec,
    tpp_linux_device_t *dev,
    const char *device_sysname,
    const tpp_linux_dispatch_result_t *res,
    const tpp_event_batch_t *batch,
    tpp_linux_trace_drain_stats_t *stats_out) {
    tpp_linux_trace_drain_stats_t stats;
    memset(&stats, 0, sizeof(stats));

    if (!rec || !dev) {
        if (stats_out) *stats_out = stats;
        return;
    }

    /* 1. Drain decoded evdev frames in bounded stack chunks. */
    for (;;) {
        tpp_evdev_frame_t frames[4];
        uint32_t dropped = 0U;
        uint32_t n = tpp_linux_device_drain_evdev_frames(dev, frames, 4U, &dropped);
        stats.dropped_evdev = tpp_linux_trace_add_u32_sat(stats.dropped_evdev, dropped);
        for (uint32_t i = 0U; i < n; i++) {
            tpp_trace_record_evdev_frame(rec,
                                         frames[i].ev_time_ns,
                                         device_sysname,
                                         frames[i].syn_dropped,
                                         frames[i].contacts,
                                         frames[i].n_contacts,
                                         frames[i].buttons,
                                         frames[i].n_buttons);
        }
        if (n < 4U) break;
    }

    /* 2. Drain full applied-telemetry ring capacity (32 entries = 1,792 B) in one call
     * so consecutive entries sharing applied_t_ns never split across chunk boundaries. */
    {
        tpp_linux_applied_telemetry_t items[TPP_LINUX_APPLIED_TELEMETRY_RING_CAPACITY];
        uint32_t dropped = 0U;
        uint32_t n = tpp_linux_device_drain_applied_telemetry(
            dev, items, TPP_LINUX_APPLIED_TELEMETRY_RING_CAPACITY, &dropped);
        stats.dropped_telemetry = dropped;

        uint32_t idx = 0U;
        while (idx < n) {
            uint64_t applied_t_ns = items[idx].applied_t_ns;
            tpp_contact_telemetry_t grouped[TPP_MAX_CONTACTS];
            int32_t n_grouped = 0;
            while (idx < n && items[idx].applied_t_ns == applied_t_ns &&
                   n_grouped < TPP_MAX_CONTACTS) {
                grouped[n_grouped++] = items[idx].item;
                idx++;
            }
            if (n_grouped > 0) {
                tpp_trace_record_telemetry_applied(
                    rec, applied_t_ns, device_sysname, grouped, n_grouped);
            }
        }
    }

#ifdef TOUCHPADPHYSICS_ASSIST_H
    /* 3. Drain optional raw hardware-assist heatmap frames one frame at a time to keep stack small. */
    for (;;) {
        tpp_assist_heatmap_frame_t raw;
        uint32_t dropped = 0U;
        uint32_t n = tpp_linux_device_drain_assist_raw_frames(dev, &raw, 1U, &dropped);
        stats.dropped_assist_raw = tpp_linux_trace_add_u32_sat(stats.dropped_assist_raw, dropped);
        if (n == 0U) break;

        tpp_trace_heatmap_geom_t geom;
        memset(&geom, 0, sizeof(geom));
        geom.rows = raw.geom.rows;
        geom.cols = raw.geom.cols;
        geom.width_mm = raw.geom.width_mm;
        geom.height_mm = raw.geom.height_mm;
        geom.origin_top_left = raw.geom.origin_top_left;
        stats.last_heatmap_geom = geom;
        stats.has_heatmap_geom = true;

        tpp_trace_heatmap_frame_t view;
        memset(&view, 0, sizeof(view));
        view.t_start_ns = raw.t_start_ns;
        view.t_end_ns = raw.t_end_ns;
        view.geom = geom;
        view.rows_read = raw.rows_read;
        view.decoded_cells = raw.decoded_cells;
        view.n_blobs = raw.n_blobs;
        view.n_matched = raw.n_matched;
        view.n_targets = raw.n_targets;
        view.n_cells = (raw.geom.rows <= TPP_HEATMAP_MAX_CELLS &&
                        raw.geom.cols <= TPP_HEATMAP_MAX_CELLS &&
                        (uint64_t)raw.geom.rows * (uint64_t)raw.geom.cols <= TPP_HEATMAP_MAX_CELLS)
                           ? (raw.geom.rows * raw.geom.cols)
                           : TPP_HEATMAP_MAX_CELLS;
        view.is_reprobe = raw.is_reprobe;
        view.targets = (raw.n_targets > 0U) ? raw.targets : NULL;
        view.cells = (view.n_cells > 0U) ? raw.cells : NULL;
        tpp_trace_record_heatmap_frame(rec, device_sysname, &view);
    }
#endif

    /* 4. Record fallback tick metadata and emitted event batch. */
    uint64_t event_ns = res ? res->event_time_ns : 0ULL;
    if (res && res->from_fallback) {
        tpp_trace_record_vsync_tick(rec, res->fallback_present_ns, event_ns);
    }
    if (batch && (batch->count > 0U || batch->overflow)) {
        tpp_trace_record_tpp_events(rec, event_ns, device_sysname, batch);
    }

    if (stats_out) *stats_out = stats;
}

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_LINUX_TRACE_H */
