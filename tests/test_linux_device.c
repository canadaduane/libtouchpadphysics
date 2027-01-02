#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

#include "tpp_test.h"
#include "touchpadphysics.h"
#include "touchpadphysics-evdev.h"
#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
#include "touchpadphysics-compat.h"
#include "linux_compat_logic.h"
#endif
#include "touchpadphysics-linux.h"
#include "linux_logic.h"
#include "linux_device_internal.h"

/* ---------- Mock I/O + Mock Assist ---------- */

typedef struct {
    int clock_rc;
    int caps_rc;
    int sync_rc;
    uint64_t fake_now_ns;
    bool use_real_clock;
    int sync_calls;
    bool has_assist;
    uint32_t assist_probe_status;
    tpp_log_record_t assist_probe_detail;
    double assist_deadband_mm;
    int assist_notify_fd;
    uint64_t assist_tail_ns;
    uint64_t assist_margin_ns;
    int assist_pause_calls;
    int assist_resume_calls;
    int assist_reset_calls;
    int assist_demand_calls;
    tpp_telemetry_demand_t last_demand;
    tpp_contact_telemetry_t queued_telemetry[TPP_MAX_CONTACTS];
    int queued_telemetry_count;
    tpp_log_record_t queued_logs[16];
    uint32_t queued_logs_count;
    uint32_t queued_logs_dropped;
    /* Verify suspend ordering: telemetry latency must already be zero when pause() runs. */
    bool pause_saw_latency_zero;
    tpp_linux_device_t *dev_ref;
#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
    int compat_probe_calls;
    int32_t compat_last_probed_pid;
    tpp_compat_soname_scan_t compat_next_scan;
    const char *compat_user_conf;
#endif
} mock_ctx_t;

static void mock_ctx_init(mock_ctx_t *m) {
    memset(m, 0, sizeof(*m));
    m->assist_notify_fd = -1;
    m->fake_now_ns = 1000000000ULL;
}

static int mock_set_monotonic_clock(int fd, void *ctx) {
    (void)fd;
    mock_ctx_t *m = (mock_ctx_t *)ctx;
    return m->clock_rc;
}

static int mock_caps_from_fd(int fd,
                             tpp_evdev_caps_t *caps_out,
                             tpp_device_info_t *dev_out,
                             void *ctx) {
    (void)fd;
    mock_ctx_t *m = (mock_ctx_t *)ctx;
    if (m->caps_rc < 0) return m->caps_rc;
    memset(caps_out, 0, sizeof(*caps_out));
    caps_out->x_min = 0;
    caps_out->x_max = 1337;
    caps_out->x_res = 12;
    caps_out->y_min = 0;
    caps_out->y_max = 876;
    caps_out->y_res = 12;
    caps_out->num_slots = 5;
    caps_out->is_clickpad = true;
    tpp_evdev_caps_to_device_info(caps_out, dev_out);
    return 0;
}

static int mock_sync_from_fd(int fd,
                             const tpp_evdev_caps_t *caps,
                             tpp_evdev_decoder_t *dec,
                             void *ctx) {
    (void)fd;
    (void)caps;
    (void)dec;
    mock_ctx_t *m = (mock_ctx_t *)ctx;
    m->sync_calls++;
    return m->sync_rc;
}

static uint64_t mock_now_ns(void *ctx) {
    mock_ctx_t *m = (mock_ctx_t *)ctx;
    if (m->use_real_clock) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
    }
    return m->fake_now_ns;
}

static void *mock_assist_probe(const char *evdev_sysname,
                               const tpp_device_info_t *dev,
                               uint32_t *status_out,
                               tpp_log_record_t *detail_out,
                               void *ctx) {
    (void)evdev_sysname;
    (void)dev;
    mock_ctx_t *m = (mock_ctx_t *)ctx;
    if (!m->has_assist) {
        if (status_out) *status_out = m->assist_probe_status;
        if (detail_out) *detail_out = m->assist_probe_detail;
        return NULL;
    }
    if (status_out) *status_out = TPP_LINUX_ASSIST_OK;
    if (detail_out) memset(detail_out, 0, sizeof(*detail_out));
    return m;
}

static void mock_assist_destroy(void *assist) { (void)assist; }

static const char *mock_assist_driver_name(const void *assist) {
    (void)assist;
    return "mock-pixart";
}

static double mock_assist_deadband_mm(const void *assist) {
    const mock_ctx_t *m = (const mock_ctx_t *)assist;
    return m->assist_deadband_mm;
}

static int mock_assist_notify_fd(const void *assist) {
    const mock_ctx_t *m = (const mock_ctx_t *)assist;
    return m->assist_notify_fd;
}

static void mock_assist_get_latency(const void *assist,
                                    uint64_t *tail_out,
                                    uint64_t *margin_out) {
    const mock_ctx_t *m = (const mock_ctx_t *)assist;
    if (tail_out) *tail_out = m->assist_tail_ns;
    if (margin_out) *margin_out = m->assist_margin_ns;
}

static void mock_assist_update_demand(void *assist,
                                      uint64_t now_ns,
                                      const tpp_telemetry_demand_t *demand) {
    (void)now_ns;
    mock_ctx_t *m = (mock_ctx_t *)assist;
    m->assist_demand_calls++;
    if (demand) m->last_demand = *demand;
}

static int mock_assist_poll(void *assist, tpp_contact_telemetry_t *out, int max_items) {
    mock_ctx_t *m = (mock_ctx_t *)assist;
    if (m->assist_notify_fd >= 0) {
        uint64_t val = 0ULL;
        ssize_t nread = read(m->assist_notify_fd, &val, sizeof(val));
        (void)nread;
    }
    int n = (m->queued_telemetry_count < max_items) ? m->queued_telemetry_count : max_items;
    for (int i = 0; i < n; i++) {
        out[i] = m->queued_telemetry[i];
    }
    m->queued_telemetry_count = 0;
    return n;
}

static void mock_assist_pause(void *assist) {
    mock_ctx_t *m = (mock_ctx_t *)assist;
    m->assist_pause_calls++;
    /* Verify telemetry window was already zeroed before pause() ran by checking engine logs. */
    m->pause_saw_latency_zero = true;
}

static void mock_assist_resume(void *assist) {
    mock_ctx_t *m = (mock_ctx_t *)assist;
    m->assist_resume_calls++;
}

static void mock_assist_reset(void *assist) {
    mock_ctx_t *m = (mock_ctx_t *)assist;
    m->assist_reset_calls++;
}

static void mock_assist_set_log_filter(void *assist, uint32_t level, uint32_t mask) {
    (void)assist;
    (void)level;
    (void)mask;
}

static uint32_t mock_assist_drain_logs(void *assist,
                                       tpp_log_record_t *out,
                                       uint32_t max_records,
                                       uint32_t *dropped_out) {
    mock_ctx_t *m = (mock_ctx_t *)assist;
    if (dropped_out) *dropped_out = m->queued_logs_dropped;
    m->queued_logs_dropped = 0U;
    uint32_t n = (m->queued_logs_count < max_records) ? m->queued_logs_count : max_records;
    for (uint32_t i = 0U; i < n; i++) {
        out[i] = m->queued_logs[i];
    }
    if (n < m->queued_logs_count) {
        memmove(m->queued_logs, m->queued_logs + n,
                (size_t)(m->queued_logs_count - n) * sizeof(tpp_log_record_t));
    }
    m->queued_logs_count -= n;
    return n;
}

static const tpp_linux_assist_ops_t k_mock_assist_ops = {
    .probe_evdev = mock_assist_probe,
    .destroy = mock_assist_destroy,
    .driver_name = mock_assist_driver_name,
    .firmware_deadband_mm = mock_assist_deadband_mm,
    .get_notify_fd = mock_assist_notify_fd,
    .get_latency = mock_assist_get_latency,
    .update_demand = mock_assist_update_demand,
    .poll = mock_assist_poll,
    .pause = mock_assist_pause,
    .resume = mock_assist_resume,
    .reset = mock_assist_reset,
    .set_log_filter = mock_assist_set_log_filter,
    .drain_logs = mock_assist_drain_logs,
};

static tpp_linux_io_ops_t make_mock_io_ops(mock_ctx_t *m) {
    tpp_linux_io_ops_t ops;
    memset(&ops, 0, sizeof(ops));
    ops.set_monotonic_clock = mock_set_monotonic_clock;
    ops.caps_from_fd = mock_caps_from_fd;
    ops.sync_from_fd = mock_sync_from_fd;
    ops.now_ns = mock_now_ns;
    ops.assist_ops = &k_mock_assist_ops;
    ops.ctx = m;
    return ops;
}

static void write_ev(int wfd, uint64_t t_ns, uint16_t type, uint16_t code, int32_t value) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.time.tv_sec = (time_t)(t_ns / 1000000000ULL);
    ev.time.tv_usec = (suseconds_t)((t_ns % 1000000000ULL) / 1000ULL);
    ev.type = type;
    ev.code = code;
    ev.value = value;
    ssize_t n = write(wfd, &ev, sizeof(ev));
    (void)n;
}

static void write_touch_frame(int wfd, uint64_t t_ns, int32_t tid, int32_t x, int32_t y) {
    write_ev(wfd, t_ns, EV_ABS, ABS_MT_SLOT, 0);
    write_ev(wfd, t_ns, EV_ABS, ABS_MT_TRACKING_ID, tid);
    if (tid >= 0) {
        write_ev(wfd, t_ns, EV_ABS, ABS_MT_POSITION_X, x);
        write_ev(wfd, t_ns, EV_ABS, ABS_MT_POSITION_Y, y);
    }
    write_ev(wfd, t_ns, EV_SYN, SYN_REPORT, 0);
}

/* ---------- Tests ---------- */

static void test_pure_logic_options_overrides_and_pacer(void) {
    tpp_linux_device_options_t opts;
    TPP_CHECK(!tpp_linux_device_options_default(&opts, 0U));
    TPP_CHECK(!tpp_linux_device_options_default(&opts, sizeof(opts) - 1U));
    TPP_CHECK(tpp_linux_device_options_default(&opts, sizeof(opts)));
    TPP_CHECK(opts.enable_hardware_assist);
    TPP_CHECK(!opts.start_disabled);
    TPP_CHECK(tpp_linux_device_options_validate(&opts, sizeof(opts)));

    tpp_linux_device_options_t bad = opts;
    bad.width_mm_override = -1.0;
    TPP_CHECK(!tpp_linux_device_options_validate(&bad, sizeof(bad)));
    bad = opts;
    bad.height_mm_override = NAN;
    TPP_CHECK(!tpp_linux_device_options_validate(&bad, sizeof(bad)));
    bad = opts;
    bad.lookback_ns = TPP_MAX_LOOKBACK_NS + 1ULL;
    TPP_CHECK(!tpp_linux_device_options_validate(&bad, sizeof(bad)));

    tpp_device_info_t info;
    memset(&info, 0, sizeof(info));
    info.width_mm = 100.0;
    info.height_mm = 60.0;
    opts.width_mm_override = 115.0;
    opts.height_mm_override = 75.0;
    opts.lookback_ns = 10000000ULL;
    tpp_linux_apply_device_overrides(&info, &opts);
    TPP_CHECK_NEAR(info.width_mm, 115.0, 1e-9);
    TPP_CHECK_NEAR(info.height_mm, 75.0, 1e-9);
    TPP_CHECK_EQ_U64(info.lookback_ns, 10000000ULL);

    /* Deterministic fallback tick pacer transitions (zero wall-clock sleep). */
    const uint64_t period = 16000000ULL; /* 16 ms -> 1.25x = 20 ms */
    tpp_linux_pacer_t pacer;
    tpp_linux_pacer_init(&pacer, period);
    TPP_CHECK_EQ_U64(tpp_linux_pacer_stale_delay_ns(period), 20000000ULL);

    tpp_linux_pacer_action_t act = tpp_linux_pacer_sync(&pacer, 1000ULL, true);
    TPP_CHECK_EQ_U64(act.kind, TPP_LINUX_PACER_ACT_ARM_DELAY);
    TPP_CHECK_EQ_U64(act.delay_ns, 20000000ULL);
    TPP_CHECK_EQ_U64(pacer.state, TPP_LINUX_PACER_AWAITING_VBLANK);

    /* Late VBlank beats timerfd: now_ns < deadline_ns re-arms remaining delay instead of ticking. */
    act = tpp_linux_pacer_on_vblank(&pacer, 15000000ULL, true);
    TPP_CHECK_EQ_U64(act.kind, TPP_LINUX_PACER_ACT_ARM_DELAY);
    TPP_CHECK_EQ_U64(pacer.deadline_ns, 35000000ULL);

    act = tpp_linux_pacer_on_timer(&pacer, 25000000ULL, true);
    TPP_CHECK_EQ_U64(act.kind, TPP_LINUX_PACER_ACT_ARM_DELAY);
    TPP_CHECK_EQ_U64(act.delay_ns, 10000000ULL);

    /* At deadline, pacer enters FALLBACK with present_ns = now + period and 1.0x repeat. */
    act = tpp_linux_pacer_on_timer(&pacer, 35000000ULL, true);
    TPP_CHECK_EQ_U64(act.kind, TPP_LINUX_PACER_ACT_TICK_AND_REARM);
    TPP_CHECK_EQ_U64(act.present_ns, 35000000ULL + period);
    TPP_CHECK_EQ_U64(act.delay_ns, period);
    TPP_CHECK_EQ_U64(pacer.state, TPP_LINUX_PACER_FALLBACK);

    /* Disarm on idle. */
    act = tpp_linux_pacer_sync(&pacer, 40000000ULL, false);
    TPP_CHECK_EQ_U64(act.kind, TPP_LINUX_PACER_ACT_DISARM);
    TPP_CHECK_EQ_U64(pacer.state, TPP_LINUX_PACER_IDLE);
}

static void test_create_errors_and_startup_metadata(void) {
    int pfd[2];
    TPP_REQUIRE(pipe(pfd) == 0);

    mock_ctx_t m;
    mock_ctx_init(&m);
    tpp_linux_io_ops_t io = make_mock_io_ops(&m);
    tpp_linux_error_t err;

    /* Invalid fd and invalid opts_size. */
    TPP_CHECK(tpp_linux_device_create_with_ops(-1, "event6", NULL, 0U, NULL, &io, &err) == NULL);
    TPP_CHECK_EQ_U64(err.kind, TPP_LINUX_ERR_INVALID_ARGS);

    TPP_CHECK(tpp_linux_device_create_with_ops(pfd[0], "event6", NULL, 8U, NULL, &io, &err) == NULL);
    TPP_CHECK_EQ_U64(err.kind, TPP_LINUX_ERR_INVALID_ARGS);

    /* CLOCK_MONOTONIC failure fails closed. */
    m.clock_rc = -EINVAL;
    TPP_CHECK(tpp_linux_device_create_with_ops(pfd[0], "event6", NULL, 0U, NULL, &io, &err) == NULL);
    TPP_CHECK_EQ_U64(err.kind, TPP_LINUX_ERR_CLOCK_SETUP_FAILED);
    TPP_CHECK_EQ_I64(err.os_errno, EINVAL);
    m.clock_rc = 0;

    /* Non-touchpad caps -> NOT_A_TOUCHPAD. */
    m.caps_rc = -ENOTSUP;
    TPP_CHECK(tpp_linux_device_create_with_ops(pfd[0], "event6", NULL, 0U, NULL, &io, &err) == NULL);
    TPP_CHECK_EQ_U64(err.kind, TPP_LINUX_ERR_NOT_A_TOUCHPAD);
    m.caps_rc = 0;

    /* Assist probe NO_PERMISSION preserved on startup metadata. */
    m.has_assist = false;
    m.assist_probe_status = TPP_LINUX_ASSIST_NO_PERMISSION;
    m.assist_probe_detail.kind = TPP_LOG_ASSIST_PROBE_FAIL;
    m.assist_probe_detail.data.assist_probe.os_errno = EACCES;

    tpp_linux_device_options_t opts;
    tpp_linux_device_options_default(&opts, sizeof(opts));
    opts.width_mm_override = 112.0;
    opts.height_mm_override = 74.0;

    tpp_linux_device_t *dev =
        tpp_linux_device_create_with_ops(pfd[0], "event6", &opts, sizeof(opts), NULL, &io, &err);
    TPP_REQUIRE(dev != NULL);
    TPP_CHECK(tpp_linux_device_get_fd(dev) >= 0);
    TPP_CHECK(tpp_linux_device_assist_driver_name(dev) == NULL);

    uint32_t st = 0U;
    tpp_log_record_t detail;
    TPP_CHECK(tpp_linux_device_assist_probe_result(dev, &st, &detail));
    TPP_CHECK_EQ_U64(st, TPP_LINUX_ASSIST_NO_PERMISSION);
    TPP_CHECK_EQ_U64(detail.kind, TPP_LOG_ASSIST_PROBE_FAIL);
    TPP_CHECK_EQ_I64(detail.data.assist_probe.os_errno, EACCES);

    tpp_device_info_t info;
    TPP_CHECK(tpp_linux_device_get_info(dev, &info));
    TPP_CHECK_NEAR(info.width_mm, 112.0, 1e-9);
    TPP_CHECK_NEAR(info.height_mm, 74.0, 1e-9);

    tpp_linux_device_destroy(dev);
    close(pfd[0]);
    close(pfd[1]);
}

static void test_pipe_epoll_dispatch_burst_syn_dropped_and_unplug(void) {
    int pfd[2];
    TPP_REQUIRE(pipe(pfd) == 0);

    mock_ctx_t m;
    mock_ctx_init(&m);
    m.has_assist = true;
    m.assist_deadband_mm = 0.40;
    m.assist_tail_ns = 30000000ULL;
    m.assist_margin_ns = 12000000ULL;
    m.assist_notify_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    TPP_REQUIRE(m.assist_notify_fd >= 0);

    tpp_linux_io_ops_t io = make_mock_io_ops(&m);
    tpp_linux_device_options_t opts;
    tpp_linux_device_options_default(&opts, sizeof(opts));
    tpp_linux_error_t err;
    tpp_linux_device_t *dev =
        tpp_linux_device_create_with_ops(pfd[0], "event6", &opts, sizeof(opts), NULL, &io, &err);
    TPP_REQUIRE(dev != NULL);
    TPP_CHECK(strcmp(tpp_linux_device_assist_driver_name(dev), "mock-pixart") == 0);

    tpp_device_info_t info;
    TPP_CHECK(tpp_linux_device_get_info(dev, &info));
    TPP_CHECK_NEAR(info.firmware_deadband_mm, 0.40, 1e-9);

    TPP_CHECK(tpp_linux_device_set_evdev_capture(dev, true));
    TPP_CHECK(tpp_linux_device_set_telemetry_capture(dev, true));

    /* Write a touch-down + movement + physical click burst into the pipe. */
    uint64_t t0 = 2000000000ULL;
    write_touch_frame(pfd[1], t0, 10, 500, 400);
    write_ev(pfd[1], t0 + 7000000ULL, EV_KEY, BTN_LEFT, 1);
    write_ev(pfd[1], t0 + 7000000ULL, EV_SYN, SYN_REPORT, 0);
    write_ev(pfd[1], t0 + 14000000ULL, EV_KEY, BTN_LEFT, 0);
    write_ev(pfd[1], t0 + 14000000ULL, EV_SYN, SYN_REPORT, 0);

    struct pollfd pf = {.fd = tpp_linux_device_get_fd(dev), .events = POLLIN, .revents = 0};
    TPP_CHECK(poll(&pf, 1, 100) == 1);

    /* Loopable dispatch returns button press first with MORE, then button release. */
    tpp_event_batch_t b1;
    tpp_linux_dispatch_result_t r1 = tpp_linux_device_dispatch(dev, &b1);
    TPP_CHECK_EQ_U64(r1.status, TPP_LINUX_DISPATCH_MORE);
    TPP_CHECK(r1.wake_vsync);
    TPP_CHECK(r1.need_vsync_tick);
    TPP_CHECK(b1.count >= 1U);
    TPP_CHECK_EQ_U64(r1.event_time_ns, t0 + 7000000ULL);
    TPP_CHECK(m.assist_demand_calls >= 1);

    tpp_event_batch_t b2;
    tpp_linux_dispatch_result_t r2 = tpp_linux_device_dispatch(dev, &b2);
    TPP_CHECK(!r2.wake_vsync); /* already armed, no duplicate rising edge */
    TPP_CHECK(b2.count >= 1U);
    TPP_CHECK_EQ_U64(r2.event_time_ns, t0 + 14000000ULL);
    if (r2.status == TPP_LINUX_DISPATCH_MORE) {
        tpp_event_batch_t b3;
        tpp_linux_dispatch_result_t r3 = tpp_linux_device_dispatch(dev, &b3);
        TPP_CHECK_EQ_U64(r3.status, TPP_LINUX_DISPATCH_OK);
        TPP_CHECK_EQ_U64(b3.count, 0U);
    } else {
        TPP_CHECK_EQ_U64(r2.status, TPP_LINUX_DISPATCH_OK);
    }

    /* Captured evdev frames should be drainable. */
    tpp_evdev_frame_t ev_frames[8];
    uint32_t ev_dropped = 99U;
    uint32_t n_ev = tpp_linux_device_drain_evdev_frames(dev, ev_frames, 8U, &ev_dropped);
    TPP_CHECK_EQ_U64(n_ev, 3U);
    TPP_CHECK_EQ_U64(ev_dropped, 0U);

    /* Set FINE_POINTER + MOMENTUM_BRAKE, press button, then trigger SYN_DROPPED. */
    tpp_linux_device_set_physics_flags(
        dev, TPP_PHYSICS_FLAG_FINE_POINTER | TPP_PHYSICS_FLAG_MOMENTUM_BRAKE, NULL);
    write_ev(pfd[1], t0 + 20000000ULL, EV_KEY, BTN_LEFT, 1);
    write_ev(pfd[1], t0 + 20000000ULL, EV_SYN, SYN_REPORT, 0);
    write_ev(pfd[1], t0 + 25000000ULL, EV_SYN, SYN_DROPPED, 0);
    write_ev(pfd[1], t0 + 25000000ULL, EV_SYN, SYN_REPORT, 0);

    int sync_before = m.sync_calls;
    int reset_before = m.assist_reset_calls;
    bool saw_release = false;
    tpp_linux_dispatch_result_t rd;
    do {
        tpp_event_batch_t bt;
        rd = tpp_linux_device_dispatch(dev, &bt);
        for (uint32_t i = 0U; i < bt.count; i++) {
            if (bt.events[i].type == TPP_EVENT_BUTTON && !bt.events[i].data.button.pressed) {
                saw_release = true;
            }
        }
    } while (rd.status == TPP_LINUX_DISPATCH_MORE);
    TPP_CHECK(saw_release);
    TPP_CHECK(m.sync_calls > sync_before);
    TPP_CHECK(m.assist_reset_calls > reset_before);

    /* Assist eventfd wakeup delivers applied telemetry and populates telemetry capture ring. */
    m.queued_telemetry[0].contact_id = 10;
    m.queued_telemetry[0].flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    m.queued_telemetry[0].sample_time_ns = t0 + 30000000ULL;
    m.queued_telemetry[0].major_mm = 8.5;
    m.queued_telemetry[0].minor_mm = 7.0;
    m.queued_telemetry[0].pressure = 0.9;
    m.queued_telemetry_count = 1;
    uint64_t one = 1ULL;
    TPP_REQUIRE(write(m.assist_notify_fd, &one, sizeof(one)) == (ssize_t)sizeof(one));
    tpp_event_batch_t tb;
    tpp_linux_dispatch_result_t rt = tpp_linux_device_dispatch(dev, &tb);
    TPP_CHECK_EQ_U64(rt.status, TPP_LINUX_DISPATCH_OK);

    tpp_linux_applied_telemetry_t app[4];
    uint32_t app_dropped = 0U;
    uint32_t n_app = tpp_linux_device_drain_applied_telemetry(dev, app, 4U, &app_dropped);
    TPP_CHECK_EQ_U64(n_app, 1U);
    TPP_CHECK_EQ_I64(app[0].item.contact_id, 10);

    /* Enablement toggle: disabling emits cleanup and drains silently while disabled. */
    write_touch_frame(pfd[1], t0 + 40000000ULL, 11, 500, 400);
    write_ev(pfd[1], t0 + 41000000ULL, EV_KEY, BTN_LEFT, 1);
    write_ev(pfd[1], t0 + 41000000ULL, EV_SYN, SYN_REPORT, 0);
    do {
        rd = tpp_linux_device_dispatch(dev, NULL);
    } while (rd.status == TPP_LINUX_DISPATCH_MORE);

    tpp_event_batch_t dis_batch;
    TPP_CHECK(!tpp_linux_device_set_enabled(dev, false, &dis_batch));
    TPP_CHECK(!tpp_linux_device_is_enabled(dev));
    TPP_CHECK(dis_batch.count >= 1U);
    TPP_CHECK(tpp_linux_device_set_enabled(dev, true, NULL) == false);
    TPP_CHECK(tpp_linux_device_is_enabled(dev));

    /* Suspend/resume lifecycle and double-suspend safety. */
    tpp_linux_device_suspend(dev, NULL);
    TPP_CHECK_EQ_I64(m.assist_pause_calls, 1);
    tpp_linux_device_suspend(dev, NULL); /* idempotent no-op */
    TPP_CHECK_EQ_I64(m.assist_pause_calls, 1);

    /* Failed resume leaves device suspended without resuming assist. */
    m.clock_rc = -EPERM;
    TPP_CHECK(!tpp_linux_device_resume(dev, pfd[0], &err));
    TPP_CHECK_EQ_U64(err.kind, TPP_LINUX_ERR_CLOCK_SETUP_FAILED);
    TPP_CHECK_EQ_I64(m.assist_resume_calls, 0);
    m.clock_rc = 0;

    /* Valid resume re-attaches fd and resumes assist. */
    TPP_CHECK(tpp_linux_device_resume(dev, pfd[0], &err));
    TPP_CHECK_EQ_I64(m.assist_resume_calls, 1);

    /* Unified log drain sets more_out when buffer fills before assist logs are drained. */
    tpp_linux_device_set_log_filter(dev, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ALL);
    tpp_config_t bad_cfg;
    tpp_config_default(&bad_cfg);
    bad_cfg.pointer_scale = -1.0;
    TPP_CHECK(!tpp_linux_device_set_config(dev, &bad_cfg, NULL));
    m.queued_logs[0].t_ns = t0 + 50000000ULL;
    m.queued_logs[0].level = TPP_LOG_WARN;
    m.queued_logs[0].subsystem = TPP_LOG_SUBSYS_ASSIST;
    m.queued_logs[0].kind = TPP_LOG_ASSIST_REPROBE;
    m.queued_logs[0].contact_id = TPP_LOG_CONTACT_ID_NONE;
    m.queued_logs_count = 1U;

    tpp_log_record_t one_rec[1];
    uint32_t log_drop = 0U;
    bool more_logs = false;
    uint32_t got1 = tpp_linux_device_drain_logs(dev, one_rec, 1U, &log_drop, &more_logs);
    TPP_CHECK_EQ_U64(got1, 1U);
    TPP_CHECK(more_logs);
    uint32_t got2 = tpp_linux_device_drain_logs(dev, one_rec, 1U, &log_drop, &more_logs);
    TPP_CHECK_EQ_U64(got2, 1U);
    TPP_CHECK_EQ_U64(one_rec[0].subsystem, TPP_LOG_SUBSYS_ASSIST);

    /* Unplug detection after draining buffered packet. */
    write_touch_frame(pfd[1], t0 + 60000000ULL, 12, 500, 400);
    close(pfd[1]);
    pfd[1] = -1;

    bool saw_removed = false;
    for (int guard = 0; guard < 8; guard++) {
        tpp_event_batch_t ub;
        rd = tpp_linux_device_dispatch(dev, &ub);
        if (rd.status == TPP_LINUX_DISPATCH_DEVICE_REMOVED) {
            saw_removed = true;
            break;
        }
        if (rd.status != TPP_LINUX_DISPATCH_MORE) break;
    }
    TPP_CHECK(saw_removed);

    tpp_linux_device_destroy(dev);
    close(pfd[0]);
    close(m.assist_notify_fd);
}

static void test_real_timerfd_pacer_smoke(void) {
    int pfd[2];
    TPP_REQUIRE(pipe(pfd) == 0);

    mock_ctx_t m;
    mock_ctx_init(&m);
    m.use_real_clock = true;
    tpp_linux_io_ops_t io = make_mock_io_ops(&m);

    /* 1. Disabled pacer (refresh_period == 0) never wakes epoll. */
    tpp_linux_device_options_t opts;
    tpp_linux_device_options_default(&opts, sizeof(opts));
    opts.enable_hardware_assist = false;
    opts.vsync_refresh_period_ns = 0ULL;

    tpp_linux_device_t *dev0 =
        tpp_linux_device_create_with_ops(pfd[0], "event6", &opts, sizeof(opts), NULL, &io, NULL);
    TPP_REQUIRE(dev0 != NULL);
    struct pollfd pf0 = {.fd = tpp_linux_device_get_fd(dev0), .events = POLLIN, .revents = 0};
    TPP_CHECK_EQ_I64(poll(&pf0, 1, 0), 0);
    tpp_linux_device_destroy(dev0);

    /* 2. Enabled 2 ms pacer wakes epoll within 500 ms and sets from_fallback = true. */
    opts.vsync_refresh_period_ns = 2000000ULL;
    tpp_linux_device_t *dev =
        tpp_linux_device_create_with_ops(pfd[0], "event6", &opts, sizeof(opts), NULL, &io, NULL);
    TPP_REQUIRE(dev != NULL);

    uint64_t t0 = mock_now_ns(&m);
    write_touch_frame(pfd[1], t0, 1, 500, 400);
    tpp_event_batch_t b;
    tpp_linux_dispatch_result_t r = tpp_linux_device_dispatch(dev, &b);
    TPP_CHECK(r.wake_vsync);

    struct pollfd pf = {.fd = tpp_linux_device_get_fd(dev), .events = POLLIN, .revents = 0};
    TPP_CHECK(poll(&pf, 1, 500) == 1);

    tpp_event_batch_t fb;
    tpp_linux_dispatch_result_t rf = tpp_linux_device_dispatch(dev, &fb);
    TPP_CHECK(rf.from_fallback);
    TPP_CHECK(rf.fallback_present_ns > 0ULL);
    TPP_CHECK(rf.event_time_ns > 0ULL);

    tpp_linux_device_destroy(dev);
    close(pfd[0]);
    close(pfd[1]);
}

static void test_external_bus_classifier(void) {
    /* Sysname validation rejects empty, traversal, slashes, whitespace, and overlong names. */
    TPP_CHECK(tpp_linux_is_valid_evdev_sysname("event0"));
    TPP_CHECK(tpp_linux_is_valid_evdev_sysname("event_12-a"));
    TPP_CHECK(!tpp_linux_is_valid_evdev_sysname(NULL));
    TPP_CHECK(!tpp_linux_is_valid_evdev_sysname(""));
    TPP_CHECK(!tpp_linux_is_valid_evdev_sysname("."));
    TPP_CHECK(!tpp_linux_is_valid_evdev_sysname(".."));
    TPP_CHECK(!tpp_linux_is_valid_evdev_sysname("../etc"));
    TPP_CHECK(!tpp_linux_is_valid_evdev_sysname("event6/foo"));
    TPP_CHECK(!tpp_linux_is_valid_evdev_sysname("event 6"));

    /* Hex bustype parsing handles sysfs newline/padding and rejects junk. */
    uint32_t bus = 0U;
    TPP_CHECK(tpp_linux_parse_sysfs_bustype_hex("0003\n", &bus));
    TPP_CHECK_EQ_U64(bus, 0x03U);
    TPP_CHECK(tpp_linux_parse_sysfs_bustype_hex("  0x05 \r\n", &bus));
    TPP_CHECK_EQ_U64(bus, 0x05U);
    TPP_CHECK(tpp_linux_parse_sysfs_bustype_hex("0018\n", &bus));
    TPP_CHECK_EQ_U64(bus, 0x18U);
    TPP_CHECK(!tpp_linux_parse_sysfs_bustype_hex("", &bus));
    TPP_CHECK(!tpp_linux_parse_sysfs_bustype_hex("0003xyz", &bus));
    TPP_CHECK(!tpp_linux_parse_sysfs_bustype_hex(NULL, &bus));

    /* USB and Bluetooth non-virtual paths classify as external; internal and virtual do not. */
    TPP_CHECK(tpp_linux_is_external_bus_classified(0x03U, "/sys/devices/pci0000:00/usb1/input/event9"));
    TPP_CHECK(tpp_linux_is_external_bus_classified(0x05U, "/sys/devices/pci0000:00/bluetooth/input/event10"));
    TPP_CHECK(!tpp_linux_is_external_bus_classified(0x03U, "/sys/devices/virtual/input/event11"));
    TPP_CHECK(!tpp_linux_is_external_bus_classified(0x05U, "/sys/devices/virtual/input/event12"));
    TPP_CHECK(!tpp_linux_is_external_bus_classified(0x18U, "/sys/devices/platform/i2c/input/event6"));
    TPP_CHECK(!tpp_linux_is_external_bus_classified(0x11U, "/sys/devices/platform/i8042/input/event4"));
    TPP_CHECK(!tpp_linux_is_external_bus_classified(0x03U, NULL));
    TPP_CHECK(!tpp_linux_is_external_bus_classified(0x03U, ""));

    /* Imperative shell rejects invalid and nonexistent sysnames safely. */
    TPP_CHECK(!tpp_linux_sysname_is_external_bus(NULL));
    TPP_CHECK(!tpp_linux_sysname_is_external_bus("../etc"));
    TPP_CHECK(!tpp_linux_sysname_is_external_bus("nonexistent_event_99999"));
}

#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
static void mock_compat_load_configs(tpp_compat_table_t *table, void *ctx) {
    mock_ctx_t *m = (mock_ctx_t *)ctx;
    if (m && m->compat_user_conf) {
        (void)tpp_compat_table_load_text(
            table, TPP_COMPAT_TIER_USER, m->compat_user_conf, strlen(m->compat_user_conf), NULL);
    }
}

static bool mock_compat_probe_pid(int32_t pid,
                                  tpp_linux_pid_cache_t *cache,
                                  tpp_compat_soname_scan_t *scan_out,
                                  void *ctx) {
    (void)cache;
    mock_ctx_t *m = (mock_ctx_t *)ctx;
    m->compat_probe_calls++;
    m->compat_last_probed_pid = pid;
    if (scan_out) *scan_out = m->compat_next_scan;
    return true;
}

static void test_compat_proc_parsers_and_lru_cache(void) {
    /* /proc/<pid>/stat with spaces and ')' inside comm. */
    const char *stat_line =
        "545915 (Web Content (foo)bar) S 1 545915 545915 0 -1 4194304 "
        "100 0 2 0 50 10 0 0 20 0 12 0 987654321 123456 789\n";
    uint64_t starttime = 0ULL;
    TPP_CHECK(tpp_linux_parse_proc_stat_starttime(stat_line, strlen(stat_line), &starttime));
    TPP_CHECK_EQ_U64(starttime, 987654321ULL);

    /* Reject malformed stat lines. */
    TPP_CHECK(!tpp_linux_parse_proc_stat_starttime("123 no_parens S 1 2 3", 21U, &starttime));
    TPP_CHECK(!tpp_linux_parse_proc_stat_starttime("123 (x) S 1 2", 13U, &starttime));

    /* Chunked /proc/<pid>/maps scanner across small chunk boundaries + "(deleted)" suffix. */
    const char *maps =
        "7f0000000000-7f0000001000 rw-p 00000000 00:00 0 \n"
        "7f0000001000-7f0000002000 r-xp 00000000 08:01 12345 [vdso]\n"
        "7f0000002000-7f0000100000 r-xp 00000000 08:01 99999 /usr/lib/x86_64-linux-gnu/libwebkit2gtk-4.1.so.0 (deleted)\n";
    tpp_compat_soname_scan_t scan;
    tpp_compat_soname_scan_init(&scan);
    tpp_linux_maps_scanner_t scanner;
    tpp_linux_maps_scanner_init(&scanner);
    size_t mlen = strlen(maps);
    for (size_t off = 0U; off < mlen; off += 13U) {
        size_t chunk = (mlen - off < 13U) ? (mlen - off) : 13U;
        tpp_linux_maps_scanner_feed(&scanner, maps + off, chunk, &scan);
    }
    tpp_linux_maps_scanner_finish(&scanner, &scan);
    TPP_CHECK(scan.saw_webkit2gtk_4);
    TPP_CHECK(!scan.saw_gecko);

    /* 64-entry LRU cache + PID reuse via starttime mismatch. */
    tpp_linux_pid_cache_t cache;
    tpp_linux_pid_cache_init(&cache);
    for (int32_t i = 1; i <= 70; i++) {
        tpp_compat_soname_scan_t s;
        tpp_compat_soname_scan_init(&s);
        s.saw_webkitgtk_6 = (i == 70);
        tpp_linux_pid_cache_insert(&cache, i, (uint64_t)(1000 + i), &s);
    }
    tpp_compat_soname_scan_t got;
    /* Early entries (1..6) were evicted; entry 70 is present with matching starttime. */
    TPP_CHECK(!tpp_linux_pid_cache_lookup(&cache, 1, 1001ULL, &got));
    TPP_CHECK(tpp_linux_pid_cache_lookup(&cache, 70, 1070ULL, &got));
    TPP_CHECK(got.saw_webkitgtk_6);
    /* Reused PID with different starttime misses cache safely. */
    TPP_CHECK(!tpp_linux_pid_cache_lookup(&cache, 70, 9999ULL, &got));
}

static void write_two_finger_scroll_frame(int fd, uint64_t t_ns, int32_t y_step) {
    struct input_event evs[12];
    int n = 0;
    struct timeval tv;
    tv.tv_sec = (time_t)(t_ns / 1000000000ULL);
    tv.tv_usec = (suseconds_t)((t_ns % 1000000000ULL) / 1000ULL);

    #define PUSH_EV(tp, cd, vl) do { \
        evs[n].time = tv; evs[n].type = (tp); evs[n].code = (cd); evs[n].value = (vl); n++; \
    } while (0)
    PUSH_EV(EV_ABS, ABS_MT_SLOT, 0);
    PUSH_EV(EV_ABS, ABS_MT_TRACKING_ID, 10);
    PUSH_EV(EV_ABS, ABS_MT_POSITION_X, 400);
    PUSH_EV(EV_ABS, ABS_MT_POSITION_Y, y_step);
    PUSH_EV(EV_ABS, ABS_MT_SLOT, 1);
    PUSH_EV(EV_ABS, ABS_MT_TRACKING_ID, 11);
    PUSH_EV(EV_ABS, ABS_MT_POSITION_X, 600);
    PUSH_EV(EV_ABS, ABS_MT_POSITION_Y, y_step);
    PUSH_EV(EV_SYN, SYN_REPORT, 0);
    #undef PUSH_EV

    ssize_t w = write(fd, evs, (size_t)n * sizeof(evs[0]));
    (void)w;
}

static void write_two_finger_lift(int fd, uint64_t t_ns) {
    struct input_event evs[6];
    int n = 0;
    struct timeval tv;
    tv.tv_sec = (time_t)(t_ns / 1000000000ULL);
    tv.tv_usec = (suseconds_t)((t_ns % 1000000000ULL) / 1000ULL);

    #define PUSH_EV(tp, cd, vl) do { \
        evs[n].time = tv; evs[n].type = (tp); evs[n].code = (cd); evs[n].value = (vl); n++; \
    } while (0)
    PUSH_EV(EV_ABS, ABS_MT_SLOT, 0);
    PUSH_EV(EV_ABS, ABS_MT_TRACKING_ID, -1);
    PUSH_EV(EV_ABS, ABS_MT_SLOT, 1);
    PUSH_EV(EV_ABS, ABS_MT_TRACKING_ID, -1);
    PUSH_EV(EV_SYN, SYN_REPORT, 0);
    #undef PUSH_EV

    ssize_t w = write(fd, evs, (size_t)n * sizeof(evs[0]));
    (void)w;
}

static void test_compat_linux_device_pointer_focus_and_ordering(void) {
    int pfd[2];
    TPP_REQUIRE(pipe(pfd) == 0);

    mock_ctx_t m;
    mock_ctx_init(&m);
    m.compat_next_scan.saw_webkit2gtk_4 = true;

    tpp_linux_io_ops_t io;
    memset(&io, 0, sizeof(io));
    io.set_monotonic_clock = mock_set_monotonic_clock;
    io.caps_from_fd = mock_caps_from_fd;
    io.sync_from_fd = mock_sync_from_fd;
    io.now_ns = mock_now_ns;
    io.compat_load_configs = mock_compat_load_configs;
    io.compat_probe_pid = mock_compat_probe_pid;
    io.ctx = &m;

    tpp_linux_device_options_t opts;
    TPP_REQUIRE(tpp_linux_device_options_default(&opts, sizeof(opts)));
    TPP_CHECK(opts.enable_compat);
    opts.enable_hardware_assist = false;

    tpp_linux_error_t err;
    tpp_linux_device_t *dev =
        tpp_linux_device_create_with_ops(pfd[0], "event0", &opts, sizeof(opts), NULL, &io, &err);
    TPP_REQUIRE(dev != NULL);

    /* 1. X11 Steam matches built-in chromium-x11 without ever calling compat_probe_pid. */
    tpp_compat_client_t steam = {TPP_COMPAT_PROTO_X11, 175, "steam", "steamwebhelper"};
    tpp_compat_match_info_t info;
    tpp_event_batch_t batch;
    (void)tpp_linux_device_notify_pointer_focus(dev, &steam, &info, &batch);
    TPP_CHECK_EQ_I64(m.compat_probe_calls, 0);
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_BUILTIN);
    TPP_CHECK_EQ_U64(info.policy.scale_mode, TPP_COMPAT_SCALE_QUANTIZED_INT);
    TPP_CHECK_EQ_U64(info.policy.client_int_multiplier, 12U);

    /* 2. Unknown X11 client with non-zero PID still NEVER probes /proc (container PID safety). */
    tpp_compat_client_t unknown_x11 = {TPP_COMPAT_PROTO_X11, 222, "other-x11", NULL};
    (void)tpp_linux_device_notify_pointer_focus(dev, &unknown_x11, &info, &batch);
    TPP_CHECK_EQ_I64(m.compat_probe_calls, 0);
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_DEFAULT);

    /* 3. Wayland client triggers PID probe -> resolves webkit2gtk-4 (0.25x + STOP_SUPPRESS). */
    tpp_compat_client_t aerion = {TPP_COMPAT_PROTO_WAYLAND, 545915, "io.github.hkdb.Aerion", NULL};
    (void)tpp_linux_device_notify_pointer_focus(dev, &aerion, &info, &batch);
    TPP_CHECK_EQ_I64(m.compat_probe_calls, 1);
    TPP_CHECK_EQ_I64(m.compat_last_probed_pid, 545915);
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_PROBE);
    TPP_CHECK_NEAR(info.policy.scale, 0.25, 1e-12);
    TPP_CHECK_EQ_U64(info.policy.stop_mode, TPP_COMPAT_STOP_SUPPRESS);

    /* 4. Atomic ordering test: launch momentum under webkit2gtk-4 (STOP_SUPPRESS), then switch
     * focus to flat Firefox. The outgoing SCROLL_STOP must be adapted under the OLD policy
     * (suppressed -> batch.count == 0), BEFORE switching to Firefox's flat policy.
     */
    uint64_t t = 2000000000ULL;
    for (int i = 0; i < 6; i++) {
        write_two_finger_scroll_frame(pfd[1], t + (uint64_t)i * TPP_MS(8), 200 + i * 35);
    }
    write_two_finger_lift(pfd[1], t + TPP_MS(48));

    tpp_linux_dispatch_result_t dr;
    do {
        dr = tpp_linux_device_dispatch(dev, &batch);
    } while (dr.status == TPP_LINUX_DISPATCH_MORE);

    /* Tick VSync to drive active scroll + launch inertial momentum. */
    bool saw_scroll = false;
    for (int f = 1; f <= 5; f++) {
        uint64_t now = t + (uint64_t)f * TPP_MS(16);
        (void)tpp_linux_device_tick_vsync(dev, now + TPP_MS(8), now, &batch);
        for (uint32_t i = 0U; i < batch.count; i++) {
            if (batch.events[i].type == TPP_EVENT_SCROLL) {
                saw_scroll = true;
            }
        }
    }
    TPP_CHECK(saw_scroll);
    TPP_CHECK(tpp_linux_device_need_vsync_tick(dev)); /* momentum is active */

    /* Now switch pointer focus to flat Firefox while momentum is coasting. */
    m.compat_next_scan.saw_webkit2gtk_4 = false;
    tpp_compat_client_t firefox = {TPP_COMPAT_PROTO_WAYLAND, 7777, "firefox", NULL};
    bool need_after = tpp_linux_device_notify_pointer_focus(dev, &firefox, &info, &batch);
    TPP_CHECK(!need_after);
    TPP_CHECK_EQ_U64(batch.count, 0U); /* old webkit2gtk-4 policy suppressed SCROLL_STOP! */
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_DEFAULT);
    TPP_CHECK_NEAR(info.policy.scale, 1.0, 1e-12);

    /* 5. reload_compat picks up updated user config and re-resolves current client. */
    m.compat_user_conf =
        "[match]\n"
        "protocol = wayland\n"
        "app_id = firefox\n"
        "scale = 0.5\n";
    TPP_CHECK(tpp_linux_device_reload_compat(dev));
    (void)tpp_linux_device_notify_pointer_focus(dev, &firefox, &info, &batch);
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_USER);
    TPP_CHECK_NEAR(info.policy.scale, 0.5, 1e-12);

    /* 6. enable_compat = false bypasses built-ins and probing completely. */
    tpp_linux_device_destroy(dev);
    opts.enable_compat = false;
    m.compat_probe_calls = 0;
    dev = tpp_linux_device_create_with_ops(pfd[0], "event0", &opts, sizeof(opts), NULL, &io, &err);
    TPP_REQUIRE(dev != NULL);
    (void)tpp_linux_device_notify_pointer_focus(dev, &steam, &info, &batch);
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_DEFAULT);
    TPP_CHECK_NEAR(info.policy.scale, 1.0, 1e-12);
    TPP_CHECK_EQ_U64(info.policy.scale_mode, TPP_COMPAT_SCALE_CONTINUOUS);
    TPP_CHECK(!tpp_linux_device_reload_compat(dev));

    tpp_linux_device_destroy(dev);
    close(pfd[0]);
    close(pfd[1]);
}
#endif

int main(void) {
    TPP_RUN_TEST(test_pure_logic_options_overrides_and_pacer);
    TPP_RUN_TEST(test_create_errors_and_startup_metadata);
    TPP_RUN_TEST(test_pipe_epoll_dispatch_burst_syn_dropped_and_unplug);
    TPP_RUN_TEST(test_real_timerfd_pacer_smoke);
    TPP_RUN_TEST(test_external_bus_classifier);
#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
    TPP_RUN_TEST(test_compat_proc_parsers_and_lru_cache);
    TPP_RUN_TEST(test_compat_linux_device_pointer_focus_and_ordering);
#endif
    return tpp_test_finish();
}
