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

void tpp_assist_notify_signal(int notify_fd) {
#ifdef __linux__
    if (notify_fd < 0) return;
    uint64_t one = 1ULL;
    while (write(notify_fd, &one, sizeof(one)) < 0 && errno == EINTR) {
    }
#else
    (void)notify_fd;
#endif
}

int tpp_assist_sinks_init(tpp_assist_sinks_t *sinks) {
    if (!sinks) return EINVAL;
    memset(sinks, 0, sizeof(*sinks));
    sinks->notify_fd = -1;
    sinks->log_level = TPP_LOG_OFF;
    sinks->log_subsystem_mask = TPP_LOG_SUBSYS_ALL;
#ifdef TPP_ASSIST_HAVE_ATOMICS
    atomic_init(&sinks->fast_log_level, TPP_LOG_OFF);
    atomic_init(&sinks->fast_log_subsys_mask, TPP_LOG_SUBSYS_ALL);
    atomic_init(&sinks->fast_raw_enabled, false);
#endif
    tpp_assist_raw_ring_init(&sinks->raw_ring);
#ifndef _WIN32
    int rc = pthread_mutex_init(&sinks->mu, NULL);
    if (rc != 0) {
        return rc;
    }
    sinks->mu_init = true;
#endif
    return 0;
}

void tpp_assist_sinks_destroy(tpp_assist_sinks_t *sinks) {
    if (!sinks) return;
#ifdef TPP_ASSIST_HAVE_ATOMICS
    atomic_store_explicit(&sinks->fast_log_level, TPP_LOG_OFF, memory_order_relaxed);
    atomic_store_explicit(&sinks->fast_raw_enabled, false, memory_order_relaxed);
#endif
    tpp_assist_raw_ring_destroy(&sinks->raw_ring);
#ifndef _WIN32
    if (sinks->mu_init) {
        pthread_mutex_destroy(&sinks->mu);
        sinks->mu_init = false;
    }
#endif
}

void tpp_assist_sinks_set_notify_fd(tpp_assist_sinks_t *sinks, int notify_fd) {
    if (!sinks) return;
#ifndef _WIN32
    pthread_mutex_lock(&sinks->mu);
#endif
    sinks->notify_fd = notify_fd;
#ifndef _WIN32
    pthread_mutex_unlock(&sinks->mu);
#endif
}

bool tpp_assist_raw_is_enabled(tpp_assist_sinks_t *sinks) {
    if (!sinks) return false;
#ifdef TPP_ASSIST_HAVE_ATOMICS
    return atomic_load_explicit(&sinks->fast_raw_enabled, memory_order_relaxed);
#else
#ifndef _WIN32
    pthread_mutex_lock(&sinks->mu);
#endif
    bool enabled = sinks->raw_ring.enabled;
#ifndef _WIN32
    pthread_mutex_unlock(&sinks->mu);
#endif
    return enabled;
#endif
}

bool tpp_assist_log_accepts(tpp_assist_sinks_t *sinks, uint32_t level, uint32_t subsystem) {
    if (!sinks || level == TPP_LOG_OFF) return false;
#ifdef TPP_ASSIST_HAVE_ATOMICS
    uint32_t max_level = atomic_load_explicit(&sinks->fast_log_level, memory_order_relaxed);
    if (level > max_level) return false;
    uint32_t mask = atomic_load_explicit(&sinks->fast_log_subsys_mask, memory_order_relaxed);
    return (mask & subsystem) != 0U;
#else
#ifndef _WIN32
    pthread_mutex_lock(&sinks->mu);
#endif
    bool ok = (level <= sinks->log_level) && ((sinks->log_subsystem_mask & subsystem) != 0U);
#ifndef _WIN32
    pthread_mutex_unlock(&sinks->mu);
#endif
    return ok;
#endif
}

static bool sinks_push_impl(tpp_assist_sinks_t *sinks,
                            const tpp_log_record_t *logs,
                            uint32_t n_logs,
                            const tpp_assist_heatmap_frame_t *raw_frame,
                            int *notify_fd_out) {
    if (notify_fd_out) *notify_fd_out = -1;
    if (!sinks || ((!logs || n_logs == 0U) && !raw_frame)) return false;
    bool pushed = false;

#ifndef _WIN32
    pthread_mutex_lock(&sinks->mu);
#endif
    if (logs && n_logs > 0U) {
        for (uint32_t i = 0U; i < n_logs; i++) {
            const tpp_log_record_t *rec = &logs[i];
            if (rec->level != TPP_LOG_OFF &&
                rec->level <= sinks->log_level &&
                (sinks->log_subsystem_mask & rec->subsystem) != 0U) {
                if (sinks->log_count == TPP_LOG_RING_CAPACITY) {
                    sinks->log_records[sinks->log_head] = *rec;
                    sinks->log_head = (sinks->log_head + 1U) % TPP_LOG_RING_CAPACITY;
                    if (sinks->log_dropped < UINT32_MAX) {
                        sinks->log_dropped++;
                    }
                } else {
                    uint32_t tail = (sinks->log_head + sinks->log_count) % TPP_LOG_RING_CAPACITY;
                    sinks->log_records[tail] = *rec;
                    sinks->log_count++;
                }
                pushed = true;
            }
        }
    }
    if (raw_frame && tpp_assist_raw_ring_push(&sinks->raw_ring, raw_frame)) {
        pushed = true;
    }
    if (pushed && notify_fd_out) {
        *notify_fd_out = sinks->notify_fd;
    }
#ifndef _WIN32
    pthread_mutex_unlock(&sinks->mu);
#endif
    return pushed;
}

bool tpp_assist_sinks_push_no_notify(tpp_assist_sinks_t *sinks,
                                     const tpp_log_record_t *logs,
                                     uint32_t n_logs,
                                     const tpp_assist_heatmap_frame_t *raw_frame) {
    return sinks_push_impl(sinks, logs, n_logs, raw_frame, NULL);
}

void tpp_assist_sinks_push(tpp_assist_sinks_t *sinks,
                           const tpp_log_record_t *logs,
                           uint32_t n_logs,
                           const tpp_assist_heatmap_frame_t *raw_frame) {
    int notify_fd = -1;
    if (sinks_push_impl(sinks, logs, n_logs, raw_frame, &notify_fd) && notify_fd >= 0) {
        tpp_assist_notify_signal(notify_fd);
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

void tpp_assist_probe_pick_best(tpp_assist_probe_status_t *best_status,
                                tpp_log_record_t *best_diag,
                                tpp_assist_probe_status_t cand_status,
                                const tpp_log_record_t *cand_diag) {
    if (!best_status || !best_diag) return;
    int cand_prio = probe_status_priority(cand_status);
    int best_prio = probe_status_priority(*best_status);
    if (cand_prio > best_prio ||
        (cand_prio == best_prio &&
         cand_status == *best_status &&
         best_diag->kind == 0U &&
         cand_diag && cand_diag->kind != 0U)) {
        *best_status = cand_status;
        if (cand_diag) {
            *best_diag = *cand_diag;
        } else {
            memset(best_diag, 0, sizeof(*best_diag));
        }
    }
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
        int saved_errno = (errno != 0) ? errno : ENOMEM;
        if (result_out) {
            result_out->status = TPP_ASSIST_PROBE_IO_ERROR;
            tpp_assist_fill_probe_fail(&result_out->detail, TPP_LOG_ASSIST_PROBE_ALLOC,
                                       saved_errno, 0U, 0U, 0U);
        }
        return NULL;
    }
    int init_rc = tpp_assist_sinks_init(&assist->sinks);
    if (init_rc != 0) {
        free(assist);
        if (result_out) {
            result_out->status = TPP_ASSIST_PROBE_IO_ERROR;
            tpp_assist_fill_probe_fail(&result_out->detail, TPP_LOG_ASSIST_PROBE_THREAD,
                                       init_rc, 0U, 0U, 0U);
        }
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
        tpp_assist_sinks_set_notify_fd(&assist->sinks, -1);

        void *impl = ops->probe_evdev(evdev_sysname, dev, &resolved, &assist->sinks, &st, &diag);
        if (impl) {
            assist->ops = ops;
            assist->impl = impl;
            if (result_out) {
                result_out->status = TPP_ASSIST_PROBE_OK;
                memset(&result_out->detail, 0, sizeof(result_out->detail));
            }
            return assist;
        }
        tpp_assist_probe_pick_best(&best_status, &best_diag, st, &diag);
    }

    tpp_assist_sinks_destroy(&assist->sinks);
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
    tpp_assist_sinks_destroy(&assist->sinks);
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
    uint32_t clamped_level = (level <= TPP_LOG_TRACE) ? level : TPP_LOG_OFF;
    uint32_t clamped_mask = subsystem_mask & TPP_LOG_SUBSYS_ALL;
#ifndef _WIN32
    pthread_mutex_lock(&assist->sinks.mu);
#endif
    assist->sinks.log_level = clamped_level;
    assist->sinks.log_subsystem_mask = clamped_mask;
#ifdef TPP_ASSIST_HAVE_ATOMICS
    atomic_store_explicit(&assist->sinks.fast_log_level, clamped_level, memory_order_release);
    atomic_store_explicit(&assist->sinks.fast_log_subsys_mask, clamped_mask, memory_order_release);
#endif
#ifndef _WIN32
    pthread_mutex_unlock(&assist->sinks.mu);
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
    pthread_mutex_lock(&assist->sinks.mu);
#endif
    take = (assist->sinks.log_count < max_records) ? assist->sinks.log_count : max_records;
    for (uint32_t i = 0U; i < take; i++) {
        out_records[i] =
            assist->sinks.log_records[(assist->sinks.log_head + i) % TPP_LOG_RING_CAPACITY];
    }
    assist->sinks.log_head = (assist->sinks.log_head + take) % TPP_LOG_RING_CAPACITY;
    assist->sinks.log_count -= take;
    dropped = assist->sinks.log_dropped;
    assist->sinks.log_dropped = 0U;
    more_remaining = (assist->sinks.log_count > 0U);
    notify_fd = assist->sinks.notify_fd;
#ifndef _WIN32
    pthread_mutex_unlock(&assist->sinks.mu);
#endif

    if (dropped_out) {
        *dropped_out = dropped;
    }
    if (more_remaining && notify_fd >= 0) {
        tpp_assist_notify_signal(notify_fd);
    }
    return take;
}

bool tpp_assist_set_raw_capture(tpp_assist_t *assist, bool enabled) {
    if (!assist) return false;
#ifndef _WIN32
    pthread_mutex_lock(&assist->sinks.mu);
#endif
    bool ok = tpp_assist_raw_ring_set_enabled(&assist->sinks.raw_ring, enabled);
#ifdef TPP_ASSIST_HAVE_ATOMICS
    atomic_store_explicit(&assist->sinks.fast_raw_enabled,
                          assist->sinks.raw_ring.enabled,
                          memory_order_release);
#endif
#ifndef _WIN32
    pthread_mutex_unlock(&assist->sinks.mu);
#endif
    return ok;
}

uint32_t tpp_assist_drain_raw_frames(tpp_assist_t *assist,
                                     tpp_assist_heatmap_frame_t *out_frames,
                                     uint32_t max_frames,
                                     uint32_t *dropped_out) {
    if (dropped_out) *dropped_out = 0U;
    if (!assist || !out_frames || max_frames == 0U ||
        !tpp_assist_raw_is_enabled(&assist->sinks)) {
        return 0U;
    }

    uint32_t dropped = 0U;
    bool more_remaining = false;
    int notify_fd = -1;

#ifndef _WIN32
    pthread_mutex_lock(&assist->sinks.mu);
#endif
    uint32_t take = tpp_assist_raw_ring_drain(&assist->sinks.raw_ring, out_frames, max_frames,
                                              &dropped, &more_remaining);
    notify_fd = assist->sinks.notify_fd;
#ifndef _WIN32
    pthread_mutex_unlock(&assist->sinks.mu);
#endif

    if (dropped_out) {
        *dropped_out = dropped;
    }
    if (more_remaining && notify_fd >= 0) {
        tpp_assist_notify_signal(notify_fd);
    }
    return take;
}
