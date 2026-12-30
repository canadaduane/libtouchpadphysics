#include "assist_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TPP_ASSIST_DEFAULT_PARTIAL_ROW_MARGIN 3U

static const tpp_assist_driver_ops_t *const k_registered_drivers[] = {
#ifdef __linux__
    &tpp_assist_driver_pixart_linux,
#endif
    NULL
};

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
                                     tpp_assist_probe_status_t *status_out) {
    if (status_out) *status_out = TPP_ASSIST_PROBE_INVALID_ARGS;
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

    tpp_assist_probe_status_t best_status = TPP_ASSIST_PROBE_UNSUPPORTED;
    for (size_t i = 0; k_registered_drivers[i] != NULL; i++) {
        const tpp_assist_driver_ops_t *ops = k_registered_drivers[i];
        tpp_assist_probe_status_t st = TPP_ASSIST_PROBE_UNSUPPORTED;
        void *impl = ops->probe_evdev(evdev_sysname, dev, &resolved, &st);
        if (impl) {
            tpp_assist_t *assist = (tpp_assist_t *)calloc(1, sizeof(*assist));
            if (!assist) {
                ops->destroy(impl);
                if (status_out) *status_out = TPP_ASSIST_PROBE_IO_ERROR;
                return NULL;
            }
            assist->ops = ops;
            assist->impl = impl;
            if (status_out) *status_out = TPP_ASSIST_PROBE_OK;
            return assist;
        }
        if (probe_status_priority(st) > probe_status_priority(best_status)) {
            best_status = st;
        }
    }

    if (status_out) *status_out = best_status;
    return NULL;
}

void tpp_assist_destroy(tpp_assist_t *assist) {
    if (!assist) return;
    if (assist->ops && assist->ops->destroy) {
        assist->ops->destroy(assist->impl);
    }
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
