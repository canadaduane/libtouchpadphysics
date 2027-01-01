#define _POSIX_C_SOURCE 200809L

#include <linux/input.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tpp_test.h"
#include "touchpadphysics.h"
#include "touchpadphysics-evdev.h"
#if defined(TPP_LINUX_HAS_HARDWARE_ASSIST) && TPP_LINUX_HAS_HARDWARE_ASSIST
#include "touchpadphysics-assist.h"
#endif
#include "touchpadphysics-linux.h"
#include "touchpadphysics-trace.h"
#include "touchpadphysics-linux-trace.h"
#include "linux_device_internal.h"

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} str_sink_t;

static bool str_sink_write(const char *data, size_t len, void *user_data) {
    str_sink_t *s = (str_sink_t *)user_data;
    if (s->len + len + 1U > s->cap) {
        size_t new_cap = s->cap ? (s->cap * 2U) : 4096U;
        while (new_cap < s->len + len + 1U) new_cap *= 2U;
        char *next = (char *)realloc(s->data, new_cap);
        if (!next) return false;
        s->data = next;
        s->cap = new_cap;
    }
    memcpy(s->data + s->len, data, len);
    s->len += len;
    s->data[s->len] = '\0';
    return true;
}

typedef struct {
    uint64_t fake_now_ns;
} mock_io_ctx_t;

static int mock_set_clock(int fd, void *ctx) {
    (void)fd;
    (void)ctx;
    return 0;
}

static int mock_caps(int fd, tpp_evdev_caps_t *caps, tpp_device_info_t *dev, void *ctx) {
    (void)fd;
    (void)ctx;
    memset(caps, 0, sizeof(*caps));
    caps->x_min = 0;
    caps->x_max = 1337;
    caps->x_res = 12;
    caps->y_min = 0;
    caps->y_max = 876;
    caps->y_res = 12;
    caps->num_slots = 5;
    caps->is_clickpad = true;
    tpp_evdev_caps_to_device_info(caps, dev);
    return 0;
}

static int mock_sync(int fd, const tpp_evdev_caps_t *caps, tpp_evdev_decoder_t *dec, void *ctx) {
    (void)fd;
    (void)caps;
    (void)dec;
    (void)ctx;
    return 0;
}

static uint64_t mock_now_ns(void *ctx) {
    return ((mock_io_ctx_t *)ctx)->fake_now_ns;
}

static void write_ev(int fd, uint64_t t_ns, uint16_t type, uint16_t code, int32_t value) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.input_event_sec = (time_t)(t_ns / 1000000000ULL);
    ev.input_event_usec = (suseconds_t)((t_ns % 1000000000ULL) / 1000ULL);
    ev.type = type;
    ev.code = code;
    ev.value = value;
    ssize_t n = write(fd, &ev, sizeof(ev));
    TPP_REQUIRE(n == (ssize_t)sizeof(ev));
}

static void test_linux_trace_bridge_records_dispatch_and_jsonl(void) {
    int pfd[2];
    TPP_REQUIRE(pipe(pfd) == 0);

    mock_io_ctx_t m = {.fake_now_ns = 2000000000ULL};
    tpp_linux_io_ops_t io;
    memset(&io, 0, sizeof(io));
    io.set_monotonic_clock = mock_set_clock;
    io.caps_from_fd = mock_caps;
    io.sync_from_fd = mock_sync;
    io.now_ns = mock_now_ns;
    io.ctx = &m;

    tpp_linux_device_options_t opts;
    tpp_linux_device_options_default(&opts, sizeof(opts));
    opts.enable_hardware_assist = false;
    opts.vsync_refresh_period_ns = 0ULL;

    tpp_linux_device_t *dev =
        tpp_linux_device_create_with_ops(pfd[0], "event6", &opts, sizeof(opts), NULL, &io, NULL);
    TPP_REQUIRE(dev != NULL);
    TPP_REQUIRE(tpp_linux_device_set_evdev_capture(dev, true));
    TPP_REQUIRE(tpp_linux_device_set_telemetry_capture(dev, true));

    tpp_trace_recorder_t *rec =
        tpp_trace_recorder_create(TPP_TRACE_DEFAULT_WINDOW_SECS, TPP_TRACE_DEFAULT_MAX_BYTES);
    TPP_REQUIRE(rec != NULL);

    /* Push one touch + physical click SYN_REPORT so dispatch returns a button batch. */
    const uint64_t t0 = 2000000000ULL;
    write_ev(pfd[1], t0, EV_ABS, ABS_MT_SLOT, 0);
    write_ev(pfd[1], t0, EV_ABS, ABS_MT_TRACKING_ID, 42);
    write_ev(pfd[1], t0, EV_ABS, ABS_MT_POSITION_X, 600);
    write_ev(pfd[1], t0, EV_ABS, ABS_MT_POSITION_Y, 400);
    write_ev(pfd[1], t0, EV_KEY, BTN_LEFT, 1);
    write_ev(pfd[1], t0, EV_SYN, SYN_REPORT, 0);

    tpp_event_batch_t batch;
    tpp_linux_dispatch_result_t res = tpp_linux_device_dispatch(dev, &batch);
    TPP_CHECK(batch.count > 0U);

    tpp_linux_trace_drain_stats_t stats;
    tpp_linux_trace_record_dispatch(rec, dev, "event6", &res, &batch, &stats);
    TPP_CHECK_EQ_U64(stats.dropped_evdev, 0U);
    TPP_CHECK_EQ_U64(stats.dropped_telemetry, 0U);
    TPP_CHECK(!stats.has_heatmap_geom);

    /* Synthetic fallback result records vsync_tick too. */
    tpp_linux_dispatch_result_t fb_res;
    memset(&fb_res, 0, sizeof(fb_res));
    fb_res.event_time_ns = t0 + 16000000ULL;
    fb_res.fallback_present_ns = t0 + 32000000ULL;
    fb_res.from_fallback = true;
    tpp_event_batch_t empty_batch;
    memset(&empty_batch, 0, sizeof(empty_batch));
    tpp_linux_trace_record_dispatch(rec, dev, "event6", &fb_res, &empty_batch, NULL);

    tpp_trace_device_meta_t meta;
    memset(&meta, 0, sizeof(meta));
    meta.sysname = "event6";
    meta.name = "Mock Touchpad";
    TPP_REQUIRE(tpp_linux_device_get_info(dev, &meta.dev_info));
    tpp_config_default(&meta.config);

    str_sink_t sink = {NULL, 0U, 0U};
    TPP_REQUIRE(tpp_trace_dump_jsonl(
        rec, &meta, 1U, 1798711512000LL, t0 + 50000000ULL, "bridge_test", str_sink_write, &sink));
    TPP_REQUIRE(sink.data != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"evdev_frame\"") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"tpp_events\"") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"vsync_tick\",\"present_ns\":2032000000") != NULL);
    TPP_CHECK(strstr(sink.data, "\"note\":\"bridge_test\"") != NULL);

    free(sink.data);
    tpp_trace_recorder_destroy(rec);
    tpp_linux_device_destroy(dev);
    close(pfd[0]);
    close(pfd[1]);
}

int main(void) {
    TPP_RUN_TEST(test_linux_trace_bridge_records_dispatch_and_jsonl);
    return tpp_test_finish();
}
