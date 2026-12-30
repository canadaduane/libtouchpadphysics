#ifndef TPP_HARDWARE_ASSIST_INTERNAL_H
#define TPP_HARDWARE_ASSIST_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "touchpadphysics-assist.h"

static inline bool tpp_assist_is_valid_evdev_sysname(const char *sysname) {
    if (!sysname || sysname[0] == '\0') return false;
    if (strcmp(sysname, ".") == 0 || strcmp(sysname, "..") == 0) return false;
    return strchr(sysname, '/') == NULL;
}

typedef struct {
    const char *name;
    void *(*probe_evdev)(const char *evdev_sysname,
                         const tpp_device_info_t *dev,
                         const tpp_assist_options_t *opts,
                         tpp_assist_probe_status_t *status_out);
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
};

#ifdef __linux__
extern const tpp_assist_driver_ops_t tpp_assist_driver_pixart_linux;
#endif

#endif /* TPP_HARDWARE_ASSIST_INTERNAL_H */
