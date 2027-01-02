#define _XOPEN_SOURCE 700

#include "linux_device_internal.h"
#include "capture_rings.h"
#include "linux_logic.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#include "touchpadphysics-evdev-linux.h"

#if defined(TPP_LINUX_HAS_HARDWARE_ASSIST) && TPP_LINUX_HAS_HARDWARE_ASSIST
#include "touchpadphysics-assist.h"
#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert((uint32_t)TPP_LINUX_ASSIST_OK == (uint32_t)TPP_ASSIST_PROBE_OK,
               "TPP_LINUX_ASSIST_OK must match TPP_ASSIST_PROBE_OK");
_Static_assert((uint32_t)TPP_LINUX_ASSIST_UNSUPPORTED == (uint32_t)TPP_ASSIST_PROBE_UNSUPPORTED,
               "TPP_LINUX_ASSIST_UNSUPPORTED must match TPP_ASSIST_PROBE_UNSUPPORTED");
_Static_assert((uint32_t)TPP_LINUX_ASSIST_NO_PERMISSION == (uint32_t)TPP_ASSIST_PROBE_NO_PERMISSION,
               "TPP_LINUX_ASSIST_NO_PERMISSION must match TPP_ASSIST_PROBE_NO_PERMISSION");
_Static_assert((uint32_t)TPP_LINUX_ASSIST_IO_ERROR == (uint32_t)TPP_ASSIST_PROBE_IO_ERROR,
               "TPP_LINUX_ASSIST_IO_ERROR must match TPP_ASSIST_PROBE_IO_ERROR");
_Static_assert((uint32_t)TPP_LINUX_ASSIST_INVALID_ARGS == (uint32_t)TPP_ASSIST_PROBE_INVALID_ARGS,
               "TPP_LINUX_ASSIST_INVALID_ARGS must match TPP_ASSIST_PROBE_INVALID_ARGS");
#endif
#endif

#define TPP_LINUX_READ_BUF_CAP 64U

typedef enum {
    TPP_LINUX_FD_ATTACHED  = 0,
    TPP_LINUX_FD_SUSPENDED = 1,
    TPP_LINUX_FD_REMOVED   = 2
} tpp_linux_fd_state_t;

typedef enum {
    TPP_EPOLL_TAG_EVDEV  = 1U,
    TPP_EPOLL_TAG_ASSIST = 2U,
    TPP_EPOLL_TAG_PACER  = 3U
} tpp_epoll_tag_t;

enum {
    TPP_PENDING_ASSIST    = 1U << 0,
    TPP_PENDING_EVDEV     = 1U << 1,
    TPP_PENDING_EVDEV_HUP = 1U << 2,
    TPP_PENDING_PACER     = 1U << 3
};

struct tpp_linux_device {
    tpp_linux_io_ops_t io_ops;
    tpp_linux_fd_state_t fd_state;
    int epoll_fd;
    int evdev_fd;
    int assist_fd;
    int timer_fd;

    tpp_evdev_caps_t caps;
    tpp_device_info_t dev_info;
    tpp_evdev_decoder_t *decoder;
    tpp_engine_t *engine;
    void *assist;

    uint32_t assist_probe_status;
    tpp_log_record_t assist_probe_detail;

    bool enabled;
    uint32_t cached_physics_flags;

    tpp_linux_pacer_t pacer;
    uint32_t pending_mask;
    struct input_event read_buf[TPP_LINUX_READ_BUF_CAP];
    size_t read_pos;
    size_t read_len;

    tpp_evdev_button_t pending_buttons[TPP_EVDEV_MAX_BUTTON_EVENTS];
    int32_t pending_btn_pos;
    int32_t pending_btn_len;

    tpp_linux_evdev_ring_t evdev_ring;
    tpp_linux_telemetry_ring_t telemetry_ring;

#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
    bool compat_enabled;
    tpp_compat_table_t *compat_table;
    tpp_compat_adapter_t compat_adapter;
    tpp_linux_pid_cache_t compat_pid_cache;
    bool has_last_compat_client;
    uint32_t last_compat_protocol;
    int32_t last_compat_pid;
    char last_compat_app_id[128];
    char last_compat_wm_instance[128];
#endif
};

static void set_error(tpp_linux_error_t *err_out, tpp_linux_error_kind_t kind, int32_t os_errno) {
    if (!err_out) return;
    err_out->kind = (uint32_t)kind;
    err_out->os_errno = (os_errno > 0) ? os_errno : 0;
}

static void init_empty_batch(tpp_event_batch_t *out, bool need_vsync) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->need_vsync_tick = need_vsync;
}

static int ensure_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return -errno;
    }
    if ((flags & O_NONBLOCK) == 0) {
        if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            return -errno;
        }
    }
    return 0;
}

static int default_set_monotonic_clock(int fd, void *ctx) {
    (void)ctx;
    return tpp_evdev_set_monotonic_clock(fd);
}

static int default_caps_from_fd(int fd,
                                tpp_evdev_caps_t *caps_out,
                                tpp_device_info_t *dev_out,
                                void *ctx) {
    (void)ctx;
    return tpp_evdev_caps_from_fd(fd, caps_out, dev_out);
}

static int default_sync_from_fd(int fd,
                                const tpp_evdev_caps_t *caps,
                                tpp_evdev_decoder_t *dec,
                                void *ctx) {
    (void)ctx;
    return tpp_evdev_sync_from_fd(fd, caps, dec);
}

static uint64_t default_now_ns(void *ctx) {
    (void)ctx;
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0ULL;
    }
    uint64_t sec = (ts.tv_sec > 0) ? (uint64_t)ts.tv_sec : 0ULL;
    uint64_t nsec = (ts.tv_nsec > 0) ? (uint64_t)ts.tv_nsec : 0ULL;
    return (sec > UINT64_MAX / 1000000000ULL) ? UINT64_MAX : (sec * 1000000000ULL + nsec);
}

#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
static void default_compat_load_configs(tpp_compat_table_t *table, void *ctx) {
    (void)ctx;
    tpp_linux_compat_load_default_configs(table);
}

static bool default_compat_probe_pid(int32_t pid,
                                     tpp_linux_pid_cache_t *cache,
                                     tpp_compat_soname_scan_t *scan_out,
                                     void *ctx) {
    (void)ctx;
    return tpp_linux_compat_probe_pid(pid, cache, scan_out);
}

static void apply_compat_to_batch(tpp_linux_device_t *dev, tpp_event_batch_t *batch) {
    if (!dev || !dev->compat_enabled || !batch) return;
    tpp_compat_adapter_apply_batch(&dev->compat_adapter, batch);
}

static void copy_cstr_bounded(char *dst, size_t dst_cap, const char *src) {
    if (!dst || dst_cap == 0U) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0U;
    while (i + 1U < dst_cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void resolve_and_apply_compat_client(tpp_linux_device_t *dev,
                                            const tpp_compat_client_t *client,
                                            tpp_compat_match_info_t *match_info_out) {
    tpp_compat_policy_t pol = tpp_compat_policy_flat();
    tpp_compat_match_info_t info;
    memset(&info, 0, sizeof(info));
    info.policy = pol;
    info.tier = (uint32_t)TPP_COMPAT_TIER_DEFAULT;
    copy_cstr_bounded(info.profile_name, sizeof(info.profile_name), "flat");

    if (dev->compat_enabled && dev->compat_table && client) {
        bool matched = tpp_compat_table_resolve(dev->compat_table, client, &pol, &info);
        if (!matched &&
            client->protocol == (uint32_t)TPP_COMPAT_PROTO_WAYLAND &&
            client->pid > 0 &&
            dev->io_ops.compat_probe_pid) {
            tpp_compat_soname_scan_t scan;
            tpp_compat_soname_scan_init(&scan);
            if (dev->io_ops.compat_probe_pid(
                    client->pid, &dev->compat_pid_cache, &scan, dev->io_ops.ctx)) {
                (void)tpp_compat_soname_scan_resolve(&scan, dev->compat_table, &pol, &info);
            }
        }
    }

    (void)tpp_compat_adapter_set_policy(&dev->compat_adapter, &pol);
    if (match_info_out) {
        *match_info_out = info;
    }
}
#else
static void apply_compat_to_batch(tpp_linux_device_t *dev, tpp_event_batch_t *batch) {
    (void)dev;
    (void)batch;
}
#endif

#if defined(TPP_LINUX_HAS_HARDWARE_ASSIST) && TPP_LINUX_HAS_HARDWARE_ASSIST
static void *hw_probe_evdev(const char *evdev_sysname,
                            const tpp_device_info_t *dev,
                            uint32_t *status_out,
                            tpp_log_record_t *detail_out,
                            void *ctx) {
    (void)ctx;
    tpp_assist_probe_result_t res;
    memset(&res, 0, sizeof(res));
    tpp_assist_t *hw = tpp_assist_probe_evdev(evdev_sysname, dev, NULL, 0U, &res, sizeof(res));
    if (status_out) *status_out = res.status;
    if (detail_out) *detail_out = res.detail;
    return hw;
}

static void hw_destroy(void *assist) {
    tpp_assist_destroy((tpp_assist_t *)assist);
}

static const char *hw_driver_name(const void *assist) {
    return tpp_assist_driver_name((const tpp_assist_t *)assist);
}

static double hw_firmware_deadband_mm(const void *assist) {
    return tpp_assist_firmware_deadband_mm((const tpp_assist_t *)assist);
}

static int hw_get_notify_fd(const void *assist) {
    return tpp_assist_get_notify_fd((const tpp_assist_t *)assist);
}

static void hw_get_latency(const void *assist,
                           uint64_t *observed_tail_ns_out,
                           uint64_t *margin_ns_out) {
    tpp_assist_get_latency((const tpp_assist_t *)assist, observed_tail_ns_out, margin_ns_out);
}

static void hw_update_demand(void *assist, uint64_t now_ns, const tpp_telemetry_demand_t *demand) {
    tpp_assist_update_demand((tpp_assist_t *)assist, now_ns, demand);
}

static int hw_poll(void *assist, tpp_contact_telemetry_t *out_items, int max_items) {
    return tpp_assist_poll((tpp_assist_t *)assist, out_items, max_items);
}

static void hw_pause(void *assist) {
    tpp_assist_pause((tpp_assist_t *)assist);
}

static void hw_resume(void *assist) {
    tpp_assist_resume((tpp_assist_t *)assist);
}

static void hw_reset(void *assist) {
    tpp_assist_reset((tpp_assist_t *)assist);
}

static void hw_set_log_filter(void *assist, uint32_t level, uint32_t subsystem_mask) {
    tpp_assist_set_log_filter((tpp_assist_t *)assist, level, subsystem_mask);
}

static uint32_t hw_drain_logs(void *assist,
                              tpp_log_record_t *out_records,
                              uint32_t max_records,
                              uint32_t *dropped_out) {
    return tpp_assist_drain_logs((tpp_assist_t *)assist, out_records, max_records, dropped_out);
}

static bool hw_set_raw_capture(void *assist, bool enabled) {
    return tpp_assist_set_raw_capture((tpp_assist_t *)assist, enabled);
}

static uint32_t hw_drain_raw_frames(void *assist,
                                    void *out_frames,
                                    uint32_t max_frames,
                                    uint32_t *dropped_out) {
    return tpp_assist_drain_raw_frames(
        (tpp_assist_t *)assist, (tpp_assist_heatmap_frame_t *)out_frames, max_frames, dropped_out);
}

static const tpp_linux_assist_ops_t k_default_assist_ops = {
    .probe_evdev = hw_probe_evdev,
    .destroy = hw_destroy,
    .driver_name = hw_driver_name,
    .firmware_deadband_mm = hw_firmware_deadband_mm,
    .get_notify_fd = hw_get_notify_fd,
    .get_latency = hw_get_latency,
    .update_demand = hw_update_demand,
    .poll = hw_poll,
    .pause = hw_pause,
    .resume = hw_resume,
    .reset = hw_reset,
    .set_log_filter = hw_set_log_filter,
    .drain_logs = hw_drain_logs,
    .set_raw_capture = hw_set_raw_capture,
    .drain_raw_frames = hw_drain_raw_frames,
};
#endif

static int epoll_add_tag(int epoll_fd, int fd, uint32_t tag) {
    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.u32 = tag;
    if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, fd, &ev) < 0) {
        return -errno;
    }
    return 0;
}

static void epoll_del_quiet(int epoll_fd, int fd) {
    if (epoll_fd >= 0 && fd >= 0) {
        (void)epoll_ctl(epoll_fd, EPOLL_CTL_DEL, fd, NULL);
    }
}

static void timerfd_apply_delay(int timer_fd, uint64_t delay_ns) {
    if (timer_fd < 0) return;
    struct itimerspec spec;
    memset(&spec, 0, sizeof(spec));
    if (delay_ns > 0ULL) {
        spec.it_value.tv_sec = (time_t)(delay_ns / 1000000000ULL);
        spec.it_value.tv_nsec = (long)(delay_ns % 1000000000ULL);
        if (spec.it_value.tv_sec == 0 && spec.it_value.tv_nsec == 0) {
            spec.it_value.tv_nsec = 1;
        }
    }
    (void)timerfd_settime(timer_fd, 0, &spec, NULL);
}

static void apply_pacer_action(tpp_linux_device_t *dev, tpp_linux_pacer_action_t act) {
    if (!dev || dev->timer_fd < 0) return;
    switch (act.kind) {
    case TPP_LINUX_PACER_ACT_NONE:
        break;
    case TPP_LINUX_PACER_ACT_DISARM:
        timerfd_apply_delay(dev->timer_fd, 0ULL);
        break;
    case TPP_LINUX_PACER_ACT_ARM_DELAY:
    case TPP_LINUX_PACER_ACT_TICK_AND_REARM:
        timerfd_apply_delay(dev->timer_fd, act.delay_ns);
        break;
    }
}

static bool device_active_needs_tick(const tpp_linux_device_t *dev) {
    return dev && dev->fd_state == TPP_LINUX_FD_ATTACHED && dev->enabled &&
           tpp_need_vsync_tick(dev->engine);
}

static void sync_pacer_now(tpp_linux_device_t *dev) {
    if (!dev || dev->timer_fd < 0) return;
    bool need = device_active_needs_tick(dev);
    uint64_t now_ns = dev->io_ops.now_ns(dev->io_ops.ctx);
    apply_pacer_action(dev, tpp_linux_pacer_sync(&dev->pacer, now_ns, need));
}

static void pump_assist_demand(tpp_linux_device_t *dev, uint64_t now_ns) {
    if (!dev || !dev->assist || !dev->io_ops.assist_ops || !dev->io_ops.assist_ops->update_demand) {
        return;
    }
    tpp_telemetry_demand_t demand;
    tpp_engine_telemetry_demand(dev->engine, &demand);
    dev->io_ops.assist_ops->update_demand(dev->assist, now_ns, &demand);
}

static void sync_assist_latency_to_engine(tpp_linux_device_t *dev) {
    if (!dev || !dev->assist || !dev->io_ops.assist_ops || !dev->io_ops.assist_ops->get_latency) {
        return;
    }
    uint64_t tail_ns = 0ULL;
    uint64_t margin_ns = 0ULL;
    dev->io_ops.assist_ops->get_latency(dev->assist, &tail_ns, &margin_ns);
    tpp_engine_set_telemetry_latency(dev->engine, tail_ns, margin_ns);
}

static bool ensure_timerfd_created(tpp_linux_device_t *dev) {
    if (dev->timer_fd >= 0) return true;
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (tfd < 0) return false;
    if (epoll_add_tag(dev->epoll_fd, tfd, TPP_EPOLL_TAG_PACER) < 0) {
        close(tfd);
        return false;
    }
    dev->timer_fd = tfd;
    return true;
}

static void reset_engine_and_assist(tpp_linux_device_t *dev, tpp_event_batch_t *out) {
    tpp_event_batch_t scratch;
    tpp_event_batch_t *target = out ? out : &scratch;
    tpp_engine_reset(dev->engine, target);
    apply_compat_to_batch(dev, target);
#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
    tpp_compat_adapter_reset(&dev->compat_adapter);
#endif
    if (dev->assist && dev->io_ops.assist_ops && dev->io_ops.assist_ops->reset) {
        dev->io_ops.assist_ops->reset(dev->assist);
    }
}

static bool has_more_buffered_work(const tpp_linux_device_t *dev) {
    return (dev->pending_btn_pos < dev->pending_btn_len) ||
           (dev->read_pos < dev->read_len) ||
           (dev->pending_mask != 0U);
}

tpp_linux_device_t *tpp_linux_device_create_with_ops(int evdev_fd,
                                                     const char *evdev_sysname,
                                                     const tpp_linux_device_options_t *opts,
                                                     size_t opts_size,
                                                     const tpp_config_t *cfg,
                                                     const tpp_linux_io_ops_t *io_ops,
                                                     tpp_linux_error_t *err_out) {
    set_error(err_out, TPP_LINUX_ERR_NONE, 0);

    if (evdev_fd < 0) {
        set_error(err_out, TPP_LINUX_ERR_INVALID_ARGS, EINVAL);
        return NULL;
    }

    tpp_linux_device_options_t resolved_opts;
    if (opts) {
        if (!tpp_linux_device_options_validate(opts, opts_size)) {
            set_error(err_out, TPP_LINUX_ERR_INVALID_ARGS, EINVAL);
            return NULL;
        }
        resolved_opts = *opts;
    } else {
        if (opts_size != 0U) {
            set_error(err_out, TPP_LINUX_ERR_INVALID_ARGS, EINVAL);
            return NULL;
        }
        tpp_linux_device_options_default(&resolved_opts, sizeof(resolved_opts));
    }

    if (cfg && !tpp_config_validate(cfg)) {
        set_error(err_out, TPP_LINUX_ERR_INVALID_CONFIG, EINVAL);
        return NULL;
    }

    tpp_linux_io_ops_t ops;
    memset(&ops, 0, sizeof(ops));
    ops.set_monotonic_clock = (io_ops && io_ops->set_monotonic_clock)
                                  ? io_ops->set_monotonic_clock
                                  : default_set_monotonic_clock;
    ops.caps_from_fd =
        (io_ops && io_ops->caps_from_fd) ? io_ops->caps_from_fd : default_caps_from_fd;
    ops.sync_from_fd =
        (io_ops && io_ops->sync_from_fd) ? io_ops->sync_from_fd : default_sync_from_fd;
    ops.now_ns = (io_ops && io_ops->now_ns) ? io_ops->now_ns : default_now_ns;
    if (io_ops && io_ops->assist_ops) {
        ops.assist_ops = io_ops->assist_ops;
    } else {
#if defined(TPP_LINUX_HAS_HARDWARE_ASSIST) && TPP_LINUX_HAS_HARDWARE_ASSIST
        ops.assist_ops = &k_default_assist_ops;
#else
        ops.assist_ops = NULL;
#endif
    }
#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
    ops.compat_load_configs = (io_ops && io_ops->compat_load_configs)
                                  ? io_ops->compat_load_configs
                                  : default_compat_load_configs;
    ops.compat_probe_pid = (io_ops && io_ops->compat_probe_pid)
                               ? io_ops->compat_probe_pid
                               : default_compat_probe_pid;
#endif
    ops.ctx = io_ops ? io_ops->ctx : NULL;

    int rc = ensure_nonblock(evdev_fd);
    if (rc < 0) {
        set_error(err_out, TPP_LINUX_ERR_IO, -rc);
        return NULL;
    }

    rc = ops.set_monotonic_clock(evdev_fd, ops.ctx);
    if (rc < 0) {
        set_error(err_out, TPP_LINUX_ERR_CLOCK_SETUP_FAILED, -rc);
        return NULL;
    }

    tpp_evdev_caps_t caps;
    tpp_device_info_t dev_info;
    memset(&caps, 0, sizeof(caps));
    memset(&dev_info, 0, sizeof(dev_info));
    rc = ops.caps_from_fd(evdev_fd, &caps, &dev_info, ops.ctx);
    if (rc < 0) {
        tpp_linux_error_kind_t kind =
            (-rc == ENOTSUP) ? TPP_LINUX_ERR_NOT_A_TOUCHPAD : TPP_LINUX_ERR_IO;
        set_error(err_out, kind, -rc);
        return NULL;
    }

    tpp_linux_apply_device_overrides(&dev_info, &resolved_opts);

    tpp_linux_device_t *dev = (tpp_linux_device_t *)calloc(1U, sizeof(*dev));
    if (!dev) {
        set_error(err_out, TPP_LINUX_ERR_ALLOC, ENOMEM);
        return NULL;
    }
    dev->io_ops = ops;
    dev->fd_state = TPP_LINUX_FD_ATTACHED;
    dev->epoll_fd = -1;
    dev->evdev_fd = evdev_fd;
    dev->assist_fd = -1;
    dev->timer_fd = -1;
    dev->caps = caps;
    dev->dev_info = dev_info;
    dev->enabled = !resolved_opts.start_disabled;
    dev->assist_probe_status = TPP_LINUX_ASSIST_DISABLED;
    tpp_linux_pacer_init(&dev->pacer, resolved_opts.vsync_refresh_period_ns);
    tpp_linux_evdev_ring_init(&dev->evdev_ring);
    tpp_linux_telemetry_ring_init(&dev->telemetry_ring);
#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
    dev->compat_enabled = resolved_opts.enable_compat;
    tpp_compat_adapter_init(&dev->compat_adapter);
    tpp_linux_pid_cache_init(&dev->compat_pid_cache);
    if (dev->compat_enabled) {
        dev->compat_table = tpp_compat_table_create(true);
        if (!dev->compat_table) {
            set_error(err_out, TPP_LINUX_ERR_ALLOC, ENOMEM);
            tpp_linux_device_destroy(dev);
            return NULL;
        }
        if (ops.compat_load_configs) {
            ops.compat_load_configs(dev->compat_table, ops.ctx);
        }
    }
#endif

    if (resolved_opts.enable_hardware_assist && ops.assist_ops && ops.assist_ops->probe_evdev &&
        evdev_sysname && evdev_sysname[0] != '\0') {
        uint32_t st = TPP_LINUX_ASSIST_UNSUPPORTED;
        tpp_log_record_t detail;
        memset(&detail, 0, sizeof(detail));
        void *hw = ops.assist_ops->probe_evdev(evdev_sysname, &dev->dev_info, &st, &detail, ops.ctx);
        dev->assist_probe_status = st;
        dev->assist_probe_detail = detail;
        if (hw) {
            dev->assist = hw;
            if (ops.assist_ops->firmware_deadband_mm) {
                double db = ops.assist_ops->firmware_deadband_mm(hw);
                if (isfinite(db) && db >= 0.0) {
                    dev->dev_info.firmware_deadband_mm =
                        (db > TPP_MAX_FIRMWARE_DEADBAND_MM) ? TPP_MAX_FIRMWARE_DEADBAND_MM : db;
                }
            }
            if (ops.assist_ops->get_notify_fd) {
                dev->assist_fd = ops.assist_ops->get_notify_fd(hw);
            }
        }
    }

    dev->decoder = tpp_evdev_decoder_create(&dev->caps, &dev->dev_info);
    if (!dev->decoder) {
        set_error(err_out, TPP_LINUX_ERR_ALLOC, ENOMEM);
        tpp_linux_device_destroy(dev);
        return NULL;
    }
    (void)ops.sync_from_fd(evdev_fd, &dev->caps, dev->decoder, ops.ctx);

    dev->engine = tpp_engine_create(&dev->dev_info, cfg);
    if (!dev->engine) {
        set_error(err_out, TPP_LINUX_ERR_INVALID_CONFIG, EINVAL);
        tpp_linux_device_destroy(dev);
        return NULL;
    }
    sync_assist_latency_to_engine(dev);

    dev->epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (dev->epoll_fd < 0) {
        set_error(err_out, TPP_LINUX_ERR_EPOLL, errno);
        tpp_linux_device_destroy(dev);
        return NULL;
    }

    rc = epoll_add_tag(dev->epoll_fd, dev->evdev_fd, TPP_EPOLL_TAG_EVDEV);
    if (rc < 0) {
        set_error(err_out, TPP_LINUX_ERR_EPOLL, -rc);
        tpp_linux_device_destroy(dev);
        return NULL;
    }

    if (dev->assist_fd >= 0) {
        rc = epoll_add_tag(dev->epoll_fd, dev->assist_fd, TPP_EPOLL_TAG_ASSIST);
        if (rc < 0) {
            set_error(err_out, TPP_LINUX_ERR_EPOLL, -rc);
            tpp_linux_device_destroy(dev);
            return NULL;
        }
    }

    if (resolved_opts.vsync_refresh_period_ns > 0ULL) {
        if (!ensure_timerfd_created(dev)) {
            set_error(err_out, TPP_LINUX_ERR_EPOLL, errno);
            tpp_linux_device_destroy(dev);
            return NULL;
        }
    }

    return dev;
}

tpp_linux_device_t *tpp_linux_device_create(int evdev_fd,
                                            const char *evdev_sysname,
                                            const tpp_linux_device_options_t *opts,
                                            size_t opts_size,
                                            const tpp_config_t *cfg,
                                            tpp_linux_error_t *err_out) {
    return tpp_linux_device_create_with_ops(
        evdev_fd, evdev_sysname, opts, opts_size, cfg, NULL, err_out);
}

void tpp_linux_device_destroy(tpp_linux_device_t *dev) {
    if (!dev) return;

    if (dev->epoll_fd >= 0) {
        if (dev->fd_state == TPP_LINUX_FD_ATTACHED && dev->evdev_fd >= 0) {
            epoll_del_quiet(dev->epoll_fd, dev->evdev_fd);
        }
        if (dev->assist_fd >= 0) {
            epoll_del_quiet(dev->epoll_fd, dev->assist_fd);
        }
        if (dev->timer_fd >= 0) {
            epoll_del_quiet(dev->epoll_fd, dev->timer_fd);
        }
    }

    if (dev->assist && dev->io_ops.assist_ops && dev->io_ops.assist_ops->destroy) {
        dev->io_ops.assist_ops->destroy(dev->assist);
        dev->assist = NULL;
    }
    if (dev->engine) {
        tpp_engine_destroy(dev->engine);
        dev->engine = NULL;
    }
    if (dev->decoder) {
        tpp_evdev_decoder_destroy(dev->decoder);
        dev->decoder = NULL;
    }

    tpp_linux_evdev_ring_destroy(&dev->evdev_ring);
    tpp_linux_telemetry_ring_destroy(&dev->telemetry_ring);
#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
    if (dev->compat_table) {
        tpp_compat_table_destroy(dev->compat_table);
        dev->compat_table = NULL;
    }
#endif

    if (dev->timer_fd >= 0) {
        close(dev->timer_fd);
        dev->timer_fd = -1;
    }
    if (dev->epoll_fd >= 0) {
        close(dev->epoll_fd);
        dev->epoll_fd = -1;
    }
    free(dev);
}

int tpp_linux_device_get_fd(const tpp_linux_device_t *dev) {
    return dev ? dev->epoll_fd : -1;
}

void tpp_linux_device_suspend(tpp_linux_device_t *dev, tpp_event_batch_t *out) {
    if (!dev) {
        init_empty_batch(out, false);
        return;
    }
    switch (dev->fd_state) {
    case TPP_LINUX_FD_ATTACHED:
        epoll_del_quiet(dev->epoll_fd, dev->evdev_fd);
        dev->evdev_fd = -1;
        dev->fd_state = TPP_LINUX_FD_SUSPENDED;
        break;
    case TPP_LINUX_FD_REMOVED:
        dev->evdev_fd = -1;
        dev->fd_state = TPP_LINUX_FD_SUSPENDED;
        break;
    case TPP_LINUX_FD_SUSPENDED:
        init_empty_batch(out, false);
        return;
    }

    apply_pacer_action(dev, tpp_linux_pacer_disarm(&dev->pacer));
    dev->pending_mask &= ~(TPP_PENDING_EVDEV | TPP_PENDING_EVDEV_HUP | TPP_PENDING_PACER);
    dev->read_pos = 0U;
    dev->read_len = 0U;
    dev->pending_btn_pos = 0;
    dev->pending_btn_len = 0;
    dev->cached_physics_flags = TPP_PHYSICS_FLAG_NONE;

    tpp_evdev_decoder_reset(dev->decoder);
    {
        tpp_event_batch_t scratch;
        tpp_event_batch_t *target = out ? out : &scratch;
        tpp_engine_reset(dev->engine, target);
        apply_compat_to_batch(dev, target);
#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
        tpp_compat_adapter_reset(&dev->compat_adapter);
#endif
    }
    /* Ordering invariant: zero engine telemetry latency strictly before pausing assist. */
    tpp_engine_set_telemetry_latency(dev->engine, 0ULL, 0ULL);
    if (dev->assist && dev->io_ops.assist_ops && dev->io_ops.assist_ops->pause) {
        dev->io_ops.assist_ops->pause(dev->assist);
    }
}

bool tpp_linux_device_resume(tpp_linux_device_t *dev,
                             int new_evdev_fd,
                             tpp_linux_error_t *err_out) {
    set_error(err_out, TPP_LINUX_ERR_NONE, 0);
    if (!dev || new_evdev_fd < 0) {
        set_error(err_out, TPP_LINUX_ERR_INVALID_ARGS, EINVAL);
        return false;
    }
    switch (dev->fd_state) {
    case TPP_LINUX_FD_SUSPENDED:
        break;
    case TPP_LINUX_FD_ATTACHED:
    case TPP_LINUX_FD_REMOVED:
        set_error(err_out, TPP_LINUX_ERR_INVALID_ARGS, EINVAL);
        return false;
    }

    int rc = ensure_nonblock(new_evdev_fd);
    if (rc < 0) {
        set_error(err_out, TPP_LINUX_ERR_IO, -rc);
        return false;
    }
    rc = dev->io_ops.set_monotonic_clock(new_evdev_fd, dev->io_ops.ctx);
    if (rc < 0) {
        set_error(err_out, TPP_LINUX_ERR_CLOCK_SETUP_FAILED, -rc);
        return false;
    }

    tpp_evdev_decoder_reset(dev->decoder);
    rc = dev->io_ops.sync_from_fd(new_evdev_fd, &dev->caps, dev->decoder, dev->io_ops.ctx);
    if (rc < 0) {
        set_error(err_out, TPP_LINUX_ERR_IO, -rc);
        return false;
    }

    rc = epoll_add_tag(dev->epoll_fd, new_evdev_fd, TPP_EPOLL_TAG_EVDEV);
    if (rc < 0) {
        set_error(err_out, TPP_LINUX_ERR_EPOLL, -rc);
        return false;
    }

    dev->evdev_fd = new_evdev_fd;
    dev->fd_state = TPP_LINUX_FD_ATTACHED;
    dev->read_pos = 0U;
    dev->read_len = 0U;
    dev->pending_btn_pos = 0;
    dev->pending_btn_len = 0;

    tpp_engine_reset(dev->engine, NULL);
    if (dev->assist && dev->io_ops.assist_ops && dev->io_ops.assist_ops->resume) {
        dev->io_ops.assist_ops->resume(dev->assist);
        sync_assist_latency_to_engine(dev);
    }
    return true;
}

static void poll_internal_epoll(tpp_linux_device_t *dev) {
    struct epoll_event evs[4];
    int n;
    do {
        n = epoll_wait(dev->epoll_fd, evs, 4, 0);
    } while (n < 0 && errno == EINTR);
    if (n <= 0) return;

    for (int i = 0; i < n; i++) {
        uint32_t tag = evs[i].data.u32;
        uint32_t mask = evs[i].events;
        if (tag == TPP_EPOLL_TAG_ASSIST) {
            dev->pending_mask |= TPP_PENDING_ASSIST;
        } else if (tag == TPP_EPOLL_TAG_EVDEV) {
            if ((mask & EPOLLIN) != 0U) {
                dev->pending_mask |= TPP_PENDING_EVDEV;
            }
            if ((mask & (EPOLLHUP | EPOLLERR)) != 0U) {
                dev->pending_mask |= TPP_PENDING_EVDEV_HUP;
            }
        } else if (tag == TPP_EPOLL_TAG_PACER) {
            dev->pending_mask |= TPP_PENDING_PACER;
        }
    }
}

static void handle_assist_ready(tpp_linux_device_t *dev,
                                tpp_event_batch_t *out,
                                uint64_t *event_time_ns_out) {
    dev->pending_mask &= ~TPP_PENDING_ASSIST;
    if (!dev->assist || !dev->io_ops.assist_ops || !dev->io_ops.assist_ops->poll) {
        return;
    }

    tpp_contact_telemetry_t items[TPP_MAX_CONTACTS];
    int n = dev->io_ops.assist_ops->poll(dev->assist, items, TPP_MAX_CONTACTS);
    sync_assist_latency_to_engine(dev);

    if (n > 0 && dev->fd_state == TPP_LINUX_FD_ATTACHED && dev->enabled) {
        uint64_t now_ns = dev->io_ops.now_ns(dev->io_ops.ctx);
        for (int i = 0; i < n; i++) {
            tpp_linux_applied_telemetry_t rec;
            rec.applied_t_ns = now_ns;
            rec.item = items[i];
            (void)tpp_linux_telemetry_ring_push(&dev->telemetry_ring, &rec);
        }
        (void)tpp_push_contact_telemetry(dev->engine, items, n, out);
        if (out && out->count > 0U && event_time_ns_out) {
            *event_time_ns_out = now_ns;
        }
    }
}

static void mark_device_removed(tpp_linux_device_t *dev,
                                tpp_event_batch_t *out,
                                uint64_t *event_time_ns_out) {
    if (dev->fd_state == TPP_LINUX_FD_ATTACHED && dev->evdev_fd >= 0) {
        epoll_del_quiet(dev->epoll_fd, dev->evdev_fd);
    }
    dev->evdev_fd = -1;
    dev->fd_state = TPP_LINUX_FD_REMOVED;
    dev->pending_mask &= ~(TPP_PENDING_EVDEV | TPP_PENDING_EVDEV_HUP | TPP_PENDING_PACER);
    dev->read_pos = 0U;
    dev->read_len = 0U;
    dev->pending_btn_pos = 0;
    dev->pending_btn_len = 0;
    apply_pacer_action(dev, tpp_linux_pacer_disarm(&dev->pacer));

    tpp_evdev_decoder_reset(dev->decoder);
    reset_engine_and_assist(dev, out);
    if (out && out->count > 0U && event_time_ns_out) {
        *event_time_ns_out = dev->io_ops.now_ns(dev->io_ops.ctx);
    }
}

static bool process_pending_button(tpp_linux_device_t *dev,
                                   tpp_event_batch_t *out,
                                   uint64_t *event_time_ns_out) {
    while (dev->pending_btn_pos < dev->pending_btn_len) {
        tpp_evdev_button_t btn = dev->pending_buttons[dev->pending_btn_pos++];
        (void)tpp_push_button(dev->engine, btn.t_ns, btn.code, btn.pressed, out);
        if (!out || out->count > 0U) {
            if (out && out->count > 0U && event_time_ns_out) {
                *event_time_ns_out = btn.t_ns;
            }
            return true;
        }
    }
    return false;
}

static bool process_read_buffer(tpp_linux_device_t *dev,
                                tpp_event_batch_t *out,
                                uint64_t *event_time_ns_out,
                                bool *already_adapted_out) {
    while (dev->read_pos < dev->read_len) {
        struct input_event ev = dev->read_buf[dev->read_pos++];
        uint64_t ev_ns = tpp_linux_timeval_to_ns((int64_t)ev.time.tv_sec, (int64_t)ev.time.tv_usec);

        if (ev.type == TPP_EV_SYN && ev.code == TPP_SYN_DROPPED) {
            (void)tpp_evdev_decoder_feed(dev->decoder, ev.type, ev.code, ev.value, ev_ns, NULL);
            (void)dev->io_ops.sync_from_fd(dev->evdev_fd, &dev->caps, dev->decoder, dev->io_ops.ctx);
            reset_engine_and_assist(dev, out);
            if (already_adapted_out) *already_adapted_out = true;
            if (dev->enabled) {
                (void)tpp_set_physics_flags(dev->engine, dev->cached_physics_flags, NULL);
            }
            if (dev->evdev_ring.enabled) {
                tpp_evdev_frame_t dropped_frame;
                memset(&dropped_frame, 0, sizeof(dropped_frame));
                dropped_frame.ev_time_ns = ev_ns;
                dropped_frame.syn_dropped = true;
                (void)tpp_linux_evdev_ring_push(&dev->evdev_ring, &dropped_frame);
            }
            if (out && out->count > 0U && event_time_ns_out) {
                *event_time_ns_out = ev_ns;
            }
            return true;
        }

        tpp_evdev_frame_t frame;
        if (!tpp_evdev_decoder_feed(dev->decoder, ev.type, ev.code, ev.value, ev_ns, &frame)) {
            continue;
        }

        if (frame.syn_dropped) {
            (void)dev->io_ops.sync_from_fd(dev->evdev_fd, &dev->caps, dev->decoder, dev->io_ops.ctx);
            reset_engine_and_assist(dev, out);
            if (already_adapted_out) *already_adapted_out = true;
            if (dev->enabled) {
                (void)tpp_set_physics_flags(dev->engine, dev->cached_physics_flags, NULL);
            }
            if (dev->evdev_ring.enabled) {
                tpp_evdev_frame_t dropped_frame;
                memset(&dropped_frame, 0, sizeof(dropped_frame));
                dropped_frame.ev_time_ns = frame.ev_time_ns;
                dropped_frame.syn_dropped = true;
                (void)tpp_linux_evdev_ring_push(&dev->evdev_ring, &dropped_frame);
            }
            if (out && out->count > 0U && event_time_ns_out) {
                *event_time_ns_out = frame.ev_time_ns;
            }
            return true;
        }

        if (!dev->enabled) {
            continue;
        }

        (void)tpp_linux_evdev_ring_push(&dev->evdev_ring, &frame);
        /* Ordering contract: push_contacts strictly before push_button. */
        (void)tpp_push_contacts(
            dev->engine, frame.ev_time_ns, frame.ev_time_ns, frame.contacts, frame.n_contacts);
        pump_assist_demand(dev, frame.ev_time_ns);

        if (frame.n_buttons > 0) {
            int32_t nb = (frame.n_buttons > TPP_EVDEV_MAX_BUTTON_EVENTS)
                             ? TPP_EVDEV_MAX_BUTTON_EVENTS
                             : frame.n_buttons;
            for (int32_t i = 0; i < nb; i++) {
                dev->pending_buttons[i] = frame.buttons[i];
            }
            dev->pending_btn_pos = 0;
            dev->pending_btn_len = nb;
            if (process_pending_button(dev, out, event_time_ns_out)) {
                return true;
            }
        }
    }
    return false;
}

tpp_linux_dispatch_result_t tpp_linux_device_dispatch(tpp_linux_device_t *dev,
                                                      tpp_event_batch_t *out) {
    tpp_linux_dispatch_result_t res;
    memset(&res, 0, sizeof(res));
    if (!dev) {
        init_empty_batch(out, false);
        res.status = TPP_LINUX_DISPATCH_OK;
        return res;
    }

    bool was_armed = device_active_needs_tick(dev);
    tpp_event_batch_t scratch;
    tpp_event_batch_t *batch_target = out ? out : &scratch;
    init_empty_batch(batch_target, was_armed);

    if (dev->fd_state == TPP_LINUX_FD_REMOVED) {
        res.status = TPP_LINUX_DISPATCH_DEVICE_REMOVED;
        return res;
    }

    if (!has_more_buffered_work(dev)) {
        poll_internal_epoll(dev);
    }

    bool produced_step = false;
    bool already_adapted = false;
    uint64_t event_t_ns = 0ULL;

    /* Priority 1: hardware assist notify_fd (runs even while suspended to keep logs/backoff synced). */
    if ((dev->pending_mask & TPP_PENDING_ASSIST) != 0U) {
        handle_assist_ready(dev, batch_target, &event_t_ns);
        if (batch_target->count > 0U) {
            produced_step = true;
        }
    }

    /* Priority 2: pending buttons or buffered evdev packets from previous read(). */
    if (!produced_step && dev->fd_state == TPP_LINUX_FD_ATTACHED) {
        if (dev->pending_btn_pos < dev->pending_btn_len) {
            produced_step = process_pending_button(dev, batch_target, &event_t_ns);
        }
    }
    if (!produced_step && dev->fd_state == TPP_LINUX_FD_ATTACHED && dev->read_pos < dev->read_len) {
        produced_step = process_read_buffer(dev, batch_target, &event_t_ns, &already_adapted);
    }

    /* Priority 3: read fresh evdev packets until EAGAIN or a batch-producing event. */
    while (!produced_step && dev->fd_state == TPP_LINUX_FD_ATTACHED &&
           (dev->pending_mask & TPP_PENDING_EVDEV) != 0U) {
        ssize_t nbytes;
        do {
            nbytes = read(dev->evdev_fd, dev->read_buf, sizeof(dev->read_buf));
        } while (nbytes < 0 && errno == EINTR);

        if (nbytes < 0) {
            int err = errno;
            if (err == EAGAIN || err == EWOULDBLOCK) {
                dev->pending_mask &= ~TPP_PENDING_EVDEV;
                break;
            }
            if (err == ENODEV) {
                mark_device_removed(dev, batch_target, &event_t_ns);
                res.status = TPP_LINUX_DISPATCH_DEVICE_REMOVED;
                res.event_time_ns = (out && out->count > 0U) ? event_t_ns : 0ULL;
                return res;
            }
            mark_device_removed(dev, batch_target, &event_t_ns);
            res.status = TPP_LINUX_DISPATCH_IO_ERROR;
            res.os_errno = err;
            res.event_time_ns = (out && out->count > 0U) ? event_t_ns : 0ULL;
            return res;
        }

        if (nbytes == 0) {
            dev->pending_mask &= ~TPP_PENDING_EVDEV;
            dev->pending_mask |= TPP_PENDING_EVDEV_HUP;
            break;
        }

        dev->read_pos = 0U;
        dev->read_len = (size_t)nbytes / sizeof(struct input_event);
        if (dev->read_len == 0U) {
            dev->pending_mask &= ~TPP_PENDING_EVDEV;
            break;
        }
        produced_step = process_read_buffer(dev, batch_target, &event_t_ns, &already_adapted);
    }

    /* Priority 4: EPOLLHUP / EOF once all buffered evdev packets have been drained. */
    if (!produced_step && dev->fd_state == TPP_LINUX_FD_ATTACHED &&
        dev->read_pos >= dev->read_len && dev->pending_btn_pos >= dev->pending_btn_len &&
        (dev->pending_mask & TPP_PENDING_EVDEV_HUP) != 0U) {
        mark_device_removed(dev, batch_target, &event_t_ns);
        res.status = TPP_LINUX_DISPATCH_DEVICE_REMOVED;
        res.event_time_ns = (out && out->count > 0U) ? event_t_ns : 0ULL;
        return res;
    }

    /* Priority 5: opt-in fallback tick pacer timerfd. */
    if (!produced_step && (dev->pending_mask & TPP_PENDING_PACER) != 0U) {
        dev->pending_mask &= ~TPP_PENDING_PACER;
        if (dev->timer_fd >= 0) {
            uint64_t expirations = 0ULL;
            ssize_t r;
            do {
                r = read(dev->timer_fd, &expirations, sizeof(expirations));
            } while (r < 0 && errno == EINTR);

            if (r == (ssize_t)sizeof(expirations) && expirations > 0ULL) {
                uint64_t now_ns = dev->io_ops.now_ns(dev->io_ops.ctx);
                bool need = device_active_needs_tick(dev);
                tpp_linux_pacer_action_t act =
                    tpp_linux_pacer_on_timer(&dev->pacer, now_ns, need);
                if (act.kind == TPP_LINUX_PACER_ACT_TICK_AND_REARM) {
                    bool keep = tpp_tick_vsync(dev->engine, act.present_ns, now_ns, batch_target);
                    pump_assist_demand(dev, now_ns);
                    res.from_fallback = true;
                    res.fallback_present_ns = act.present_ns;
                    event_t_ns = now_ns;
                    if (keep) {
                        timerfd_apply_delay(dev->timer_fd, act.delay_ns);
                    } else {
                        apply_pacer_action(dev, tpp_linux_pacer_disarm(&dev->pacer));
                    }
                } else {
                    apply_pacer_action(dev, act);
                }
            }
        }
    }

    if (!already_adapted) {
        apply_compat_to_batch(dev, batch_target);
    }

    bool now_armed = device_active_needs_tick(dev);
    if (!res.from_fallback) {
        sync_pacer_now(dev);
    }

    res.event_time_ns = (res.from_fallback || (out && out->count > 0U)) ? event_t_ns : 0ULL;
    res.wake_vsync = (!was_armed && now_armed);
    res.need_vsync_tick = now_armed;
    if (out) {
        out->need_vsync_tick = now_armed;
    }
    res.status = has_more_buffered_work(dev) ? TPP_LINUX_DISPATCH_MORE : TPP_LINUX_DISPATCH_OK;
    return res;
}

bool tpp_linux_device_tick_vsync(tpp_linux_device_t *dev,
                                 uint64_t target_present_ns,
                                 uint64_t now_ns,
                                 tpp_event_batch_t *out) {
    if (!dev || dev->fd_state != TPP_LINUX_FD_ATTACHED || !dev->enabled) {
        init_empty_batch(out, false);
        return false;
    }
    tpp_event_batch_t scratch;
    tpp_event_batch_t *target = out ? out : &scratch;
    bool keep = tpp_tick_vsync(dev->engine, target_present_ns, now_ns, target);
    apply_compat_to_batch(dev, target);
    pump_assist_demand(dev, now_ns);
    if (dev->timer_fd >= 0) {
        apply_pacer_action(dev, tpp_linux_pacer_on_vblank(&dev->pacer, now_ns, keep));
    }
    return keep;
}

bool tpp_linux_device_need_vsync_tick(const tpp_linux_device_t *dev) {
    return device_active_needs_tick(dev);
}

bool tpp_linux_device_set_refresh_period(tpp_linux_device_t *dev, uint64_t refresh_period_ns) {
    if (!dev) return false;
    if (refresh_period_ns > 0ULL && !ensure_timerfd_created(dev)) {
        return false;
    }
    uint64_t now_ns = dev->io_ops.now_ns(dev->io_ops.ctx);
    bool need = device_active_needs_tick(dev);
    apply_pacer_action(
        dev, tpp_linux_pacer_set_refresh_period(&dev->pacer, refresh_period_ns, now_ns, need));
    return true;
}

bool tpp_linux_device_set_config(tpp_linux_device_t *dev,
                                 const tpp_config_t *cfg,
                                 tpp_event_batch_t *out) {
    if (!dev) {
        init_empty_batch(out, false);
        return false;
    }
    tpp_event_batch_t scratch;
    tpp_event_batch_t *target = out ? out : &scratch;
    bool applied = tpp_engine_set_config(dev->engine, cfg, target);
    apply_compat_to_batch(dev, target);
    if (out) {
        out->need_vsync_tick = device_active_needs_tick(dev);
    }
    sync_pacer_now(dev);
    return applied;
}

bool tpp_linux_device_set_enabled(tpp_linux_device_t *dev, bool enabled, tpp_event_batch_t *out) {
    if (!dev) {
        init_empty_batch(out, false);
        return false;
    }
    if (dev->enabled == enabled) {
        bool need = device_active_needs_tick(dev);
        init_empty_batch(out, need);
        return need;
    }

    dev->enabled = enabled;
    if (!enabled) {
        reset_engine_and_assist(dev, out);
        apply_pacer_action(dev, tpp_linux_pacer_disarm(&dev->pacer));
        if (out) out->need_vsync_tick = false;
        return false;
    }

    init_empty_batch(out, false);
    if (dev->fd_state == TPP_LINUX_FD_ATTACHED) {
        (void)tpp_set_physics_flags(dev->engine, dev->cached_physics_flags, NULL);
    }
    bool need = device_active_needs_tick(dev);
    if (out) out->need_vsync_tick = need;
    sync_pacer_now(dev);
    return need;
}

bool tpp_linux_device_is_enabled(const tpp_linux_device_t *dev) {
    return dev ? dev->enabled : false;
}

void tpp_linux_device_notify_typing(tpp_linux_device_t *dev, uint64_t t_ns) {
    if (!dev || dev->fd_state != TPP_LINUX_FD_ATTACHED || !dev->enabled) return;
    tpp_notify_typing_activity(dev->engine, t_ns);
}

bool tpp_linux_device_set_physics_flags(tpp_linux_device_t *dev,
                                        uint32_t flags,
                                        tpp_event_batch_t *out) {
    if (!dev) {
        init_empty_batch(out, false);
        return false;
    }
    uint32_t masked = flags & TPP_PHYSICS_FLAGS_MASK;
    dev->cached_physics_flags = masked;
    if (dev->fd_state != TPP_LINUX_FD_ATTACHED || !dev->enabled) {
        init_empty_batch(out, false);
        return false;
    }
    tpp_event_batch_t scratch;
    tpp_event_batch_t *target = out ? out : &scratch;
    bool need = tpp_set_physics_flags(dev->engine, masked, target);
    apply_compat_to_batch(dev, target);
    sync_pacer_now(dev);
    return need;
}

bool tpp_linux_device_notify_focus_changed(tpp_linux_device_t *dev, tpp_event_batch_t *out) {
    if (!dev || dev->fd_state != TPP_LINUX_FD_ATTACHED || !dev->enabled) {
        init_empty_batch(out, false);
        return false;
    }
    tpp_event_batch_t scratch;
    tpp_event_batch_t *target = out ? out : &scratch;
    bool need = tpp_notify_focus_changed(dev->engine, target);
    apply_compat_to_batch(dev, target);
    sync_pacer_now(dev);
    return need;
}

#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
bool tpp_linux_device_notify_pointer_focus(tpp_linux_device_t *dev,
                                           const tpp_compat_client_t *client,
                                           tpp_compat_match_info_t *match_info_out,
                                           tpp_event_batch_t *out) {
    if (!dev) {
        init_empty_batch(out, false);
        if (match_info_out) {
            memset(match_info_out, 0, sizeof(*match_info_out));
            match_info_out->policy = tpp_compat_policy_flat();
            match_info_out->tier = (uint32_t)TPP_COMPAT_TIER_DEFAULT;
            copy_cstr_bounded(match_info_out->profile_name,
                              sizeof(match_info_out->profile_name),
                              "flat");
        }
        return false;
    }

    /* Step 1: cancel active momentum and adapt outgoing SCROLL_STOP under the OLD policy. */
    bool need = false;
    if (dev->fd_state == TPP_LINUX_FD_ATTACHED && dev->enabled) {
        tpp_event_batch_t scratch;
        tpp_event_batch_t *target = out ? out : &scratch;
        need = tpp_notify_focus_changed(dev->engine, target);
        apply_compat_to_batch(dev, target);
        sync_pacer_now(dev);
    } else {
        init_empty_batch(out, false);
    }

    /* Step 2: snapshot client identity (for reload_compat) and switch adapter to NEW policy. */
    if (client) {
        dev->has_last_compat_client = true;
        dev->last_compat_protocol = client->protocol;
        dev->last_compat_pid = client->pid;
        copy_cstr_bounded(dev->last_compat_app_id, sizeof(dev->last_compat_app_id), client->app_id);
        copy_cstr_bounded(dev->last_compat_wm_instance,
                          sizeof(dev->last_compat_wm_instance),
                          client->wm_instance);
    } else {
        dev->has_last_compat_client = false;
        dev->last_compat_protocol = (uint32_t)TPP_COMPAT_PROTO_ANY;
        dev->last_compat_pid = 0;
        dev->last_compat_app_id[0] = '\0';
        dev->last_compat_wm_instance[0] = '\0';
    }

    resolve_and_apply_compat_client(dev, client, match_info_out);
    tpp_compat_adapter_reset(&dev->compat_adapter);
    return need;
}

bool tpp_linux_device_reload_compat(tpp_linux_device_t *dev) {
    if (!dev || !dev->compat_enabled) return false;

    tpp_compat_table_t *next_table = tpp_compat_table_create(true);
    if (!next_table) return false;
    if (dev->io_ops.compat_load_configs) {
        dev->io_ops.compat_load_configs(next_table, dev->io_ops.ctx);
    }

    tpp_compat_table_destroy(dev->compat_table);
    dev->compat_table = next_table;
    tpp_linux_pid_cache_clear(&dev->compat_pid_cache);

    if (dev->has_last_compat_client) {
        tpp_compat_client_t client = {
            .protocol = dev->last_compat_protocol,
            .pid = dev->last_compat_pid,
            .app_id = dev->last_compat_app_id[0] != '\0' ? dev->last_compat_app_id : NULL,
            .wm_instance =
                dev->last_compat_wm_instance[0] != '\0' ? dev->last_compat_wm_instance : NULL,
        };
        resolve_and_apply_compat_client(dev, &client, NULL);
    } else {
        resolve_and_apply_compat_client(dev, NULL, NULL);
    }
    return true;
}
#endif

bool tpp_linux_device_get_info(const tpp_linux_device_t *dev, tpp_device_info_t *out) {
    if (!dev || !out) return false;
    *out = dev->dev_info;
    return true;
}

const char *tpp_linux_device_assist_driver_name(const tpp_linux_device_t *dev) {
    if (!dev || !dev->assist || !dev->io_ops.assist_ops || !dev->io_ops.assist_ops->driver_name) {
        return NULL;
    }
    return dev->io_ops.assist_ops->driver_name(dev->assist);
}

bool tpp_linux_device_assist_probe_result(const tpp_linux_device_t *dev,
                                          uint32_t *status_out,
                                          tpp_log_record_t *detail_out) {
    if (!dev) return false;
    if (status_out) *status_out = dev->assist_probe_status;
    if (detail_out) *detail_out = dev->assist_probe_detail;
    return true;
}

void tpp_linux_device_set_log_filter(tpp_linux_device_t *dev,
                                     uint32_t level,
                                     uint32_t subsystem_mask) {
    if (!dev) return;
    tpp_engine_set_log_filter(dev->engine, level, subsystem_mask);
    if (dev->assist && dev->io_ops.assist_ops && dev->io_ops.assist_ops->set_log_filter) {
        dev->io_ops.assist_ops->set_log_filter(dev->assist, level, subsystem_mask);
    }
}

uint32_t tpp_linux_device_drain_logs(tpp_linux_device_t *dev,
                                     tpp_log_record_t *out_records,
                                     uint32_t max_records,
                                     uint32_t *dropped_out,
                                     bool *more_out) {
    if (dropped_out) *dropped_out = 0U;
    if (more_out) *more_out = false;
    if (!dev || !out_records || max_records == 0U) return 0U;

    uint32_t eng_dropped = 0U;
    uint32_t n_eng = tpp_engine_drain_logs(dev->engine, out_records, max_records, &eng_dropped);
    uint32_t total = n_eng;
    uint32_t total_dropped = eng_dropped;
    bool more = false;

    if (dev->assist && dev->io_ops.assist_ops && dev->io_ops.assist_ops->drain_logs) {
        if (total < max_records) {
            uint32_t ast_dropped = 0U;
            uint32_t rem = max_records - total;
            uint32_t n_ast = dev->io_ops.assist_ops->drain_logs(
                dev->assist, out_records + total, rem, &ast_dropped);
            total += n_ast;
            total_dropped = (ast_dropped > UINT32_MAX - total_dropped)
                                ? UINT32_MAX
                                : (total_dropped + ast_dropped);
            if (n_ast == rem) {
                more = true;
            }
        } else {
            /* Engine filled the entire caller buffer; tell caller to loop so assist logs are drained. */
            more = true;
        }
    } else if (n_eng == max_records) {
        more = true;
    }

    if (dropped_out) *dropped_out = total_dropped;
    if (more_out) *more_out = more;
    return total;
}

bool tpp_linux_device_set_evdev_capture(tpp_linux_device_t *dev, bool enabled) {
    if (!dev) return false;
    return tpp_linux_evdev_ring_set_enabled(&dev->evdev_ring, enabled);
}

uint32_t tpp_linux_device_drain_evdev_frames(tpp_linux_device_t *dev,
                                             tpp_evdev_frame_t *out_frames,
                                             uint32_t max_frames,
                                             uint32_t *dropped_out) {
    if (dropped_out) *dropped_out = 0U;
    if (!dev || !out_frames || max_frames == 0U || !dev->evdev_ring.enabled) return 0U;
    return tpp_linux_evdev_ring_drain(&dev->evdev_ring, out_frames, max_frames, dropped_out, NULL);
}

bool tpp_linux_device_set_telemetry_capture(tpp_linux_device_t *dev, bool enabled) {
    if (!dev) return false;
    return tpp_linux_telemetry_ring_set_enabled(&dev->telemetry_ring, enabled);
}

uint32_t tpp_linux_device_drain_applied_telemetry(tpp_linux_device_t *dev,
                                                  tpp_linux_applied_telemetry_t *out_records,
                                                  uint32_t max_records,
                                                  uint32_t *dropped_out) {
    if (dropped_out) *dropped_out = 0U;
    if (!dev || !out_records || max_records == 0U || !dev->telemetry_ring.enabled) return 0U;
    return tpp_linux_telemetry_ring_drain(
        &dev->telemetry_ring, out_records, max_records, dropped_out, NULL);
}

#if defined(TPP_LINUX_HAS_HARDWARE_ASSIST) && TPP_LINUX_HAS_HARDWARE_ASSIST
bool tpp_linux_device_set_assist_raw_capture(tpp_linux_device_t *dev, bool enabled) {
    if (!dev || !dev->assist || !dev->io_ops.assist_ops || !dev->io_ops.assist_ops->set_raw_capture) {
        return false;
    }
    return dev->io_ops.assist_ops->set_raw_capture(dev->assist, enabled);
}

uint32_t tpp_linux_device_drain_assist_raw_frames(tpp_linux_device_t *dev,
                                                  tpp_assist_heatmap_frame_t *out_frames,
                                                  uint32_t max_frames,
                                                  uint32_t *dropped_out) {
    if (dropped_out) *dropped_out = 0U;
    if (!dev || !dev->assist || !dev->io_ops.assist_ops ||
        !dev->io_ops.assist_ops->drain_raw_frames || !out_frames || max_frames == 0U) {
        return 0U;
    }
    return dev->io_ops.assist_ops->drain_raw_frames(dev->assist, out_frames, max_frames, dropped_out);
}
#endif

bool tpp_linux_sysname_is_external_bus(const char *evdev_sysname) {
    if (!tpp_linux_is_valid_evdev_sysname(evdev_sysname)) {
        return false;
    }

    char bustype_path[128];
    int n_bus = snprintf(bustype_path, sizeof(bustype_path),
                         "/sys/class/input/%s/device/id/bustype", evdev_sysname);
    if (n_bus <= 0 || (size_t)n_bus >= sizeof(bustype_path)) {
        return false;
    }

    int fd = -1;
    do {
        fd = open(bustype_path, O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return false;
    }

    char buf[32];
    size_t total = 0U;
    while (total + 1U < sizeof(buf)) {
        ssize_t r;
        do {
            r = read(fd, buf + total, sizeof(buf) - 1U - total);
        } while (r < 0 && errno == EINTR);
        if (r <= 0) break;
        total += (size_t)r;
    }
    close(fd);
    buf[total] = '\0';

    uint32_t bustype = 0U;
    if (!tpp_linux_parse_sysfs_bustype_hex(buf, &bustype)) {
        return false;
    }

    char sys_path[96];
    int n_sys = snprintf(sys_path, sizeof(sys_path), "/sys/class/input/%s", evdev_sysname);
    if (n_sys <= 0 || (size_t)n_sys >= sizeof(sys_path)) {
        return false;
    }

    char resolved[PATH_MAX];
    if (!realpath(sys_path, resolved)) {
        return false;
    }

    return tpp_linux_is_external_bus_classified(bustype, resolved);
}
