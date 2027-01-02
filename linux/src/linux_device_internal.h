#ifndef TPP_LINUX_DEVICE_INTERNAL_H
#define TPP_LINUX_DEVICE_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
#include "touchpadphysics-compat.h"
#include "linux_compat_logic.h"
#endif
#include "touchpadphysics-linux.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Internal assist ops vtable used both by real libtouchpadphysics-hardware and mock unit tests. */
typedef struct {
    void *(*probe_evdev)(const char *evdev_sysname,
                         const tpp_device_info_t *dev,
                         uint32_t *status_out,
                         tpp_log_record_t *detail_out,
                         void *ctx);
    void (*destroy)(void *assist);
    const char *(*driver_name)(const void *assist);
    double (*firmware_deadband_mm)(const void *assist);
    int (*get_notify_fd)(const void *assist);
    void (*get_latency)(const void *assist,
                        uint64_t *observed_tail_ns_out,
                        uint64_t *margin_ns_out);
    void (*update_demand)(void *assist,
                          uint64_t now_ns,
                          const tpp_telemetry_demand_t *demand);
    int (*poll)(void *assist, tpp_contact_telemetry_t *out_items, int max_items);
    void (*pause)(void *assist);
    void (*resume)(void *assist);
    void (*reset)(void *assist);
    void (*set_log_filter)(void *assist, uint32_t level, uint32_t subsystem_mask);
    uint32_t (*drain_logs)(void *assist,
                           tpp_log_record_t *out_records,
                           uint32_t max_records,
                           uint32_t *dropped_out);
    bool (*set_raw_capture)(void *assist, bool enabled);
    uint32_t (*drain_raw_frames)(void *assist,
                                 void *out_frames,
                                 uint32_t max_frames,
                                 uint32_t *dropped_out);
} tpp_linux_assist_ops_t;

typedef struct {
    int (*set_monotonic_clock)(int fd, void *ctx);
    int (*caps_from_fd)(int fd, tpp_evdev_caps_t *caps_out, tpp_device_info_t *dev_out, void *ctx);
    int (*sync_from_fd)(int fd, const tpp_evdev_caps_t *caps, tpp_evdev_decoder_t *dec, void *ctx);
    uint64_t (*now_ns)(void *ctx);
    const tpp_linux_assist_ops_t *assist_ops;
#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
    void (*compat_load_configs)(tpp_compat_table_t *table, void *ctx);
    bool (*compat_probe_pid)(int32_t pid,
                             tpp_linux_pid_cache_t *cache,
                             tpp_compat_soname_scan_t *scan_out,
                             void *ctx);
#endif
    void *ctx;
} tpp_linux_io_ops_t;

/* Internal constructor with injectable I/O ops for deterministic C11 unit tests. */
tpp_linux_device_t *tpp_linux_device_create_with_ops(int evdev_fd,
                                                     const char *evdev_sysname,
                                                     const tpp_linux_device_options_t *opts,
                                                     size_t opts_size,
                                                     const tpp_config_t *cfg,
                                                     const tpp_linux_io_ops_t *io_ops,
                                                     tpp_linux_error_t *err_out);

#ifdef __cplusplus
}
#endif

#endif /* TPP_LINUX_DEVICE_INTERNAL_H */
