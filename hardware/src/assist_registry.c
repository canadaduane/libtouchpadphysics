#define _POSIX_C_SOURCE 200809L

#include "assist_internal.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef __linux__
#include <unistd.h>
#endif

#define TPP_ASSIST_DEFAULT_PARTIAL_ROW_MARGIN 3U

static const tpp_assist_driver_ops_t *const k_registered_drivers[] = {
#ifdef __linux__
    &tpp_assist_driver_pixart_linux,
#endif
    NULL
};

static void signal_log_notify_fd(int notify_fd) {
#ifdef __linux__
    if (notify_fd < 0) return;
    uint64_t one = 1ULL;
    while (write(notify_fd, &one, sizeof(one)) < 0 && errno == EINTR) {
    }
#else
    (void)notify_fd;
#endif
}

static bool assist_log_init(tpp_assist_log_t *log) {
    memset(log, 0, sizeof(*log));
    log->notify_fd = -1;
    log->level = TPP_LOG_OFF;
    log->subsystem_mask = TPP_LOG_SUBSYS_ALL;
#ifndef _WIN32
    if (pthread_mutex_init(&log->mu, NULL) != 0) {
        return false;
    }
    log->mu_init = true;
#endif
    return true;
}

static void assist_log_destroy(tpp_assist_log_t *log) {
    if (!log) return;
#ifndef _WIN32
    if (log->mu_init) {
        pthread_mutex_destroy(&log->mu);
        log->mu_init = false;
    }
#endif
}

void tpp_assist_log_set_notify_fd(tpp_assist_log_t *log, int notify_fd) {
    if (!log) return;
#ifndef _WIN32
    pthread_mutex_lock(&log->mu);
#endif
    log->notify_fd = notify_fd;
#ifndef _WIN32
    pthread_mutex_unlock(&log->mu);
#endif
}

void tpp_assist_log_push(tpp_assist_log_t *log, const tpp_log_record_t *rec) {
    if (!log || !rec) return;
    int notify_fd = -1;
    bool pushed = false;

#ifndef _WIN32
    pthread_mutex_lock(&log->mu);
#endif
    if (rec->level != TPP_LOG_OFF &&
        rec->level <= log->level &&
        (log->subsystem_mask & rec->subsystem) != 0U) {
        if (log->count == TPP_LOG_RING_CAPACITY) {
            log->records[log->head] = *rec;
            log->head = (log->head + 1U) % TPP_LOG_RING_CAPACITY;
            if (log->dropped < UINT32_MAX) {
                log->dropped++;
            }
        } else {
            uint32_t tail = (log->head + log->count) % TPP_LOG_RING_CAPACITY;
            log->records[tail] = *rec;
            log->count++;
        }
        notify_fd = log->notify_fd;
        pushed = true;
    }
#ifndef _WIN32
    pthread_mutex_unlock(&log->mu);
#endif

    if (pushed && notify_fd >= 0) {
        signal_log_notify_fd(notify_fd);
    }
}

bool tpp_assist_options_default(tpp_assist_options_t *opts, size_t opts_size) {
    if (!opts || opts_size != sizeof(tpp_assist_options_t)) return false;
    memset(opts, 0, sizeof(*opts));
    tpp_heatmap_params_default(&opts->heatmap);
    tpp_assist_timing_params_default(&opts->timing);
    opts->partial_row_margin = TPP_ASSIST_DEFAULT_PARTIAL_ROW_MARGIN;
    opts->allow_partial_reads = true;
    return true;
}

bool tpp_assist_options_validate(const tpp_assist_options_t *opts, size_t opts_size) {
    if (!opts || opts_size != sizeof(tpp_assist_options_t)) return false;
    if (!tpp_heatmap_params_validate(&opts->heatmap)) return false;
    if (!tpp_assist_timing_params_validate(&opts->timing)) return false;
    return true;
}

static int probe_status_priority(tpp_assist_probe_status_t status) {
    switch (status) {
    case TPP_ASSIST_PROBE_NO_PERMISSION:
        return 3;
    case TPP_ASSIST_PROBE_IO_ERROR:
        return 2;
    case TPP_ASSIST_PROBE_INVALID_ARGS:
        return 1;
    case TPP_ASSIST_PROBE_UNSUPPORTED:
    case TPP_ASSIST_PROBE_OK:
        return 0;
    }
    return 0;
}

tpp_assist_t *tpp_assist_probe_evdev(const char *evdev_sysname,
                                     const tpp_device_info_t *dev,
                                     const tpp_assist_options_t *opts,
                                     size_t opts_size,
                                     tpp_assist_probe_result_t *result_out,
                                     size_t result_size) {
    if (result_out) {
        if (result_size != sizeof(tpp_assist_probe_result_t)) {
            return NULL;
        }
        memset(result_out, 0, sizeof(*result_out));
        result_out->status = TPP_ASSIST_PROBE_INVALID_ARGS;
    } else if (result_size != 0U) {
        return NULL;
    }

    if (!tpp_assist_is_valid_evdev_sysname(evdev_sysname) || !tpp_device_info_validate(dev)) {
        return NULL;
    }

    tpp_assist_options_t resolved;
    if (opts) {
        if (!tpp_assist_options_validate(opts, opts_size)) {
            return NULL;
        }
        resolved = *opts;
    } else {
        if (opts_size != 0U) return NULL;
        tpp_assist_options_default(&resolved, sizeof(resolved));
    }

    tpp_assist_t *assist = (tpp_assist_t *)calloc(1, sizeof(*assist));
    if (!assist) {
        if (result_out) result_out->status = TPP_ASSIST_PROBE_IO_ERROR;
        return NULL;
    }
    if (!assist_log_init(&assist->log)) {
        free(assist);
        if (result_out) result_out->status = TPP_ASSIST_PROBE_IO_ERROR;
        return NULL;
    }

    tpp_assist_probe_status_t best_status = TPP_ASSIST_PROBE_UNSUPPORTED;
    tpp_log_record_t best_diag;
    memset(&best_diag, 0, sizeof(best_diag));

    for (size_t i = 0; k_registered_drivers[i] != NULL; i++) {
        const tpp_assist_driver_ops_t *ops = k_registered_drivers[i];
        tpp_assist_probe_status_t st = TPP_ASSIST_PROBE_UNSUPPORTED;
        tpp_log_record_t diag;
        memset(&diag, 0, sizeof(diag));
        tpp_assist_log_set_notify_fd(&assist->log, -1);

        void *impl = ops->probe_evdev(evdev_sysname, dev, &resolved, &assist->log, &st, &diag);
        if (impl) {
            assist->ops = ops;
            assist->impl = impl;
            if (result_out) {
                result_out->status = TPP_ASSIST_PROBE_OK;
                memset(&result_out->detail, 0, sizeof(result_out->detail));
            }
            return assist;
        }
        if (probe_status_priority(st) > probe_status_priority(best_status)) {
            best_status = st;
            best_diag = diag;
        }
    }

    assist_log_destroy(&assist->log);
    free(assist);
    if (result_out) {
        result_out->status = (uint32_t)best_status;
        result_out->detail = best_diag;
    }
    return NULL;
}

void tpp_assist_destroy(tpp_assist_t *assist) {
    if (!assist) return;
    if (assist->ops && assist->ops->destroy) {
        assist->ops->destroy(assist->impl);
    }
    assist_log_destroy(&assist->log);
    free(assist);
}

const char *tpp_assist_driver_name(const tpp_assist_t *assist) {
    if (!assist || !assist->ops) return NULL;
    return assist->ops->name;
}

double tpp_assist_firmware_deadband_mm(const tpp_assist_t *assist) {
    if (!assist || !assist->ops || !assist->ops->get_firmware_deadband_mm) return 0.0;
    double mm = assist->ops->get_firmware_deadband_mm(assist->impl);
    if (!isfinite(mm) || mm < 0.0) return 0.0;
    return (mm > TPP_MAX_FIRMWARE_DEADBAND_MM) ? TPP_MAX_FIRMWARE_DEADBAND_MM : mm;
}

int tpp_assist_get_notify_fd(const tpp_assist_t *assist) {
    if (!assist || !assist->ops || !assist->ops->get_notify_fd) return -1;
    return assist->ops->get_notify_fd(assist->impl);
}

void tpp_assist_get_latency(const tpp_assist_t *assist,
                            uint64_t *observed_tail_ns_out,
                            uint64_t *margin_ns_out) {
    if (observed_tail_ns_out) *observed_tail_ns_out = 0ULL;
    if (margin_ns_out) *margin_ns_out = 0ULL;
    if (!assist || !assist->ops || !assist->ops->get_latency) return;
    assist->ops->get_latency(assist->impl, observed_tail_ns_out, margin_ns_out);
}

void tpp_assist_update_demand(tpp_assist_t *assist,
                              uint64_t now_ns,
                              const tpp_telemetry_demand_t *demand) {
    if (!assist || !assist->ops || !assist->ops->update_demand || !demand) return;
    assist->ops->update_demand(assist->impl, now_ns, demand);
}

int tpp_assist_poll(tpp_assist_t *assist,
                    tpp_contact_telemetry_t *out_items,
                    int max_items) {
    if (!assist || !assist->ops || !assist->ops->poll || !out_items || max_items <= 0) {
        return 0;
    }
    return assist->ops->poll(assist->impl, out_items, max_items);
}

void tpp_assist_pause(tpp_assist_t *assist) {
    if (!assist || !assist->ops || !assist->ops->pause) return;
    assist->ops->pause(assist->impl);
}

void tpp_assist_resume(tpp_assist_t *assist) {
    if (!assist || !assist->ops || !assist->ops->resume) return;
    assist->ops->resume(assist->impl);
}

void tpp_assist_reset(tpp_assist_t *assist) {
    if (!assist || !assist->ops || !assist->ops->reset) return;
    assist->ops->reset(assist->impl);
}

void tpp_assist_set_log_filter(tpp_assist_t *assist,
                               uint32_t level,
                               uint32_t subsystem_mask) {
    if (!assist) return;
#ifndef _WIN32
    pthread_mutex_lock(&assist->log.mu);
#endif
    assist->log.level = (level <= TPP_LOG_TRACE) ? level : TPP_LOG_OFF;
    assist->log.subsystem_mask = subsystem_mask & TPP_LOG_SUBSYS_ALL;
#ifndef _WIN32
    pthread_mutex_unlock(&assist->log.mu);
#endif
}

uint32_t tpp_assist_drain_logs(tpp_assist_t *assist,
                               tpp_log_record_t *out_records,
                               uint32_t max_records,
                               uint32_t *dropped_out) {
    if (dropped_out) *dropped_out = 0U;
    if (!assist || !out_records || max_records == 0U) {
        return 0U;
    }

    uint32_t take = 0U;
    uint32_t dropped = 0U;
    bool more_remaining = false;
    int notify_fd = -1;

#ifndef _WIN32
    pthread_mutex_lock(&assist->log.mu);
#endif
    take = (assist->log.count < max_records) ? assist->log.count : max_records;
    for (uint32_t i = 0U; i < take; i++) {
        out_records[i] = assist->log.records[(assist->log.head + i) % TPP_LOG_RING_CAPACITY];
    }
    assist->log.head = (assist->log.head + take) % TPP_LOG_RING_CAPACITY;
    assist->log.count -= take;
    dropped = assist->log.dropped;
    assist->log.dropped = 0U;
    more_remaining = (assist->log.count > 0U);
    notify_fd = assist->log.notify_fd;
#ifndef _WIN32
    pthread_mutex_unlock(&assist->log.mu);
#endif

    if (dropped_out) {
        *dropped_out = dropped;
    }
    if (more_remaining && notify_fd >= 0) {
        signal_log_notify_fd(notify_fd);
    }
    return take;
}
