#ifndef TPP_HARDWARE_ASSIST_INTERNAL_H
#define TPP_HARDWARE_ASSIST_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifndef _WIN32
#include <pthread.h>
#if !defined(__STDC_NO_ATOMICS__)
#include <stdatomic.h>
#define TPP_ASSIST_HAVE_ATOMICS 1
#endif
#endif

#include "touchpadphysics-assist.h"
#include "assist_raw_ring.h"

static inline bool tpp_assist_is_valid_evdev_sysname(const char *sysname) {
    if (!sysname || sysname[0] == '\0') return false;
    if (strcmp(sysname, ".") == 0 || strcmp(sysname, "..") == 0) return false;
    return strchr(sysname, '/') == NULL;
}

typedef struct {
#ifndef _WIN32
    pthread_mutex_t mu;
    bool mu_init;
#endif
#ifdef TPP_ASSIST_HAVE_ATOMICS
    _Atomic(uint32_t) fast_log_level;
    _Atomic(uint32_t) fast_log_subsys_mask;
    _Atomic(bool) fast_raw_enabled;
#endif
    int notify_fd;
    uint32_t log_level;
    uint32_t log_subsystem_mask;
    uint32_t log_head;
    uint32_t log_count;
    uint32_t log_dropped;
    tpp_log_record_t log_records[TPP_LOG_RING_CAPACITY];
    tpp_assist_raw_ring_t raw_ring;
} tpp_assist_sinks_t;

static inline tpp_log_record_t tpp_assist_make_log(uint64_t t_ns, uint32_t level, uint32_t kind) {
    tpp_log_record_t rec;
    memset(&rec, 0, sizeof(rec));
    rec.t_ns = t_ns;
    rec.level = level;
    rec.subsystem = TPP_LOG_SUBSYS_ASSIST;
    rec.kind = kind;
    rec.contact_id = TPP_LOG_CONTACT_ID_NONE;
    return rec;
}

static inline void tpp_assist_fill_probe_fail(tpp_log_record_t *diag_out,
                                              tpp_log_assist_probe_step_t step,
                                              int os_errno,
                                              uint32_t part_id,
                                              uint32_t rows,
                                              uint32_t cols) {
    if (!diag_out) return;
    *diag_out = tpp_assist_make_log(0ULL, TPP_LOG_WARN, TPP_LOG_ASSIST_PROBE_FAIL);
    diag_out->data.assist_probe.step = (uint32_t)step;
    diag_out->data.assist_probe.os_errno = (int32_t)os_errno;
    diag_out->data.assist_probe.part_id = part_id;
    diag_out->data.assist_probe.rows = rows;
    diag_out->data.assist_probe.cols = cols;
}

int tpp_assist_sinks_init(tpp_assist_sinks_t *sinks);
void tpp_assist_sinks_destroy(tpp_assist_sinks_t *sinks);
void tpp_assist_sinks_set_notify_fd(tpp_assist_sinks_t *sinks, int notify_fd);
void tpp_assist_notify_signal(int notify_fd);
bool tpp_assist_raw_is_enabled(tpp_assist_sinks_t *sinks);
bool tpp_assist_log_accepts(tpp_assist_sinks_t *sinks, uint32_t level, uint32_t subsystem);
bool tpp_assist_sinks_push_no_notify(tpp_assist_sinks_t *sinks,
                                     const tpp_log_record_t *logs,
                                     uint32_t n_logs,
                                     const tpp_assist_heatmap_frame_t *raw_frame);
void tpp_assist_sinks_push(tpp_assist_sinks_t *sinks,
                           const tpp_log_record_t *logs,
                           uint32_t n_logs,
                           const tpp_assist_heatmap_frame_t *raw_frame);
void tpp_assist_probe_pick_best(tpp_assist_probe_status_t *best_status,
                                tpp_log_record_t *best_diag,
                                tpp_assist_probe_status_t cand_status,
                                const tpp_log_record_t *cand_diag);
bool tpp_assist_timing_plan_launch(const tpp_assist_timing_t *timing,
                                   uint64_t now_ns,
                                   uint64_t deadline_ns,
                                   bool *is_reprobe_out,
                                   uint64_t *reprobe_elapsed_ns_out);

static inline void tpp_assist_log_push(tpp_assist_sinks_t *sinks, const tpp_log_record_t *rec) {
    if (rec) {
        tpp_assist_sinks_push(sinks, rec, 1U, NULL);
    }
}

typedef struct {
    const char *name;
    void *(*probe_evdev)(const char *evdev_sysname,
                         const tpp_device_info_t *dev,
                         const tpp_assist_options_t *opts,
                         tpp_assist_sinks_t *sinks,
                         tpp_assist_probe_status_t *status_out,
                         tpp_log_record_t *diag_out);
    void (*destroy)(void *impl);
    double (*get_firmware_deadband_mm)(const void *impl);
    int (*get_notify_fd)(const void *impl);
    void (*get_latency)(const void *impl,
                        uint64_t *observed_tail_ns_out,
                        uint64_t *margin_ns_out);
    void (*update_demand)(void *impl,
                          uint64_t now_ns,
                          const tpp_telemetry_demand_t *demand);
    int (*poll)(void *impl, tpp_contact_telemetry_t *out_items, int max_items);
    void (*pause)(void *impl);
    void (*resume)(void *impl);
    void (*reset)(void *impl);
} tpp_assist_driver_ops_t;

struct tpp_assist {
    const tpp_assist_driver_ops_t *ops;
    void *impl;
    tpp_assist_sinks_t sinks;
};

#ifdef __linux__
extern const tpp_assist_driver_ops_t tpp_assist_driver_pixart_linux;
#endif

#endif /* TPP_HARDWARE_ASSIST_INTERNAL_H */
