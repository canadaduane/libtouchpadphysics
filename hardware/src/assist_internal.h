#ifndef TPP_HARDWARE_ASSIST_INTERNAL_H
#define TPP_HARDWARE_ASSIST_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifndef _WIN32
#include <pthread.h>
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
    int notify_fd;
    uint32_t log_level;
    uint32_t log_subsystem_mask;
    uint32_t log_head;
    uint32_t log_count;
    uint32_t log_dropped;
    tpp_log_record_t log_records[TPP_LOG_RING_CAPACITY];
    tpp_assist_raw_ring_t raw_ring;
} tpp_assist_sinks_t;

void tpp_assist_sinks_set_notify_fd(tpp_assist_sinks_t *sinks, int notify_fd);
bool tpp_assist_raw_is_enabled(tpp_assist_sinks_t *sinks);
void tpp_assist_sinks_push(tpp_assist_sinks_t *sinks,
                           const tpp_log_record_t *logs,
                           uint32_t n_logs,
                           const tpp_assist_heatmap_frame_t *raw_frame);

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
