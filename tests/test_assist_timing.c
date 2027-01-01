#include <string.h>

#include "touchpadphysics-assist.h"
#include "assist_raw_ring.h"
#include "tpp_test.h"


static void test_timing_p95_window_ignores_single_stall_and_reprobes(void) {
    tpp_assist_timing_t timing;
    tpp_assist_timing_init(&timing, NULL, TPP_MS(52));

    /* Cold start returns driver default estimate and 0 min floor. */
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), TPP_MS(52));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_min_ns(&timing), 0ULL);

    /* First-read 600 ms stall must not lock out launches (< 3 samples). */
    tpp_assist_timing_observe_ok(&timing, TPP_MS(1000), TPP_MS(600));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_min_ns(&timing), 0ULL);
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, TPP_MS(1100), TPP_MS(1300)));

    /* Feed 19 normal 51 ms reads + one 2000 ms freak stall: p95 stays 51 ms. */
    uint64_t now = TPP_MS(2000);
    for (int i = 0; i < 19; i++) {
        tpp_assist_timing_observe_ok(&timing, now, TPP_MS(51));
        now += TPP_MS(100);
    }
    tpp_assist_timing_observe_ok(&timing, now, TPP_MS(2000));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), TPP_MS(51));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_min_ns(&timing), TPP_MS(51));

    /* Deadline tighter than observed_min_ns (30 ms < 51 ms) is skipped right after an attempt... */
    TPP_CHECK(!tpp_assist_timing_should_launch(&timing, now + TPP_MS(10), now + TPP_MS(40)));
    /* ...but after reprobe_interval_ns (5000 ms), one measurement read is still permitted. */
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, now + TPP_MS(5000), now + TPP_MS(5030)));
}

static void test_timing_error_backoff_and_resume_reset(void) {
    tpp_assist_timing_t timing;
    tpp_assist_timing_init(&timing, NULL, TPP_MS(52));

    for (int i = 0; i < 5; i++) {
        tpp_assist_timing_observe_ok(&timing, TPP_MS(1000 + i * 100), TPP_MS(48));
    }
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), TPP_MS(48));

    /* Errors 1 and 2 do not trigger backoff yet (threshold = 3). */
    TPP_CHECK(!tpp_assist_timing_in_backoff(NULL));
    TPP_CHECK(!tpp_assist_timing_in_backoff(&timing));
    tpp_assist_timing_observe_err(&timing, TPP_MS(2000));
    tpp_assist_timing_observe_err(&timing, TPP_MS(2100));
    TPP_CHECK(!tpp_assist_timing_in_backoff(&timing));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), TPP_MS(48));
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, TPP_MS(2150), TPP_MS(2400)));

    /* Error 3 triggers 500 ms backoff and reports 0 tail so engine disables grace waits. */
    tpp_assist_timing_observe_err(&timing, TPP_MS(2200));
    TPP_CHECK(tpp_assist_timing_in_backoff(&timing));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), 0ULL);
    TPP_CHECK(!tpp_assist_timing_should_launch(&timing, TPP_MS(2500), TPP_MS(3000)));
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, TPP_MS(2700), TPP_MS(3000)));

    /* Error 4 doubles backoff to 1000 ms. */
    tpp_assist_timing_observe_err(&timing, TPP_MS(2700));
    TPP_CHECK(tpp_assist_timing_in_backoff(&timing));
    TPP_CHECK(!tpp_assist_timing_should_launch(&timing, TPP_MS(3500), TPP_MS(4000)));
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, TPP_MS(3700), TPP_MS(4000)));

    /* Reset (e.g. suspend/resume) clears backoff while preserving learned 48 ms latency. */
    tpp_assist_timing_reset(&timing);
    TPP_CHECK(!tpp_assist_timing_in_backoff(&timing));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), TPP_MS(48));
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, TPP_MS(3710), TPP_MS(4000)));

    /* Options validation size_t guard check. */
    tpp_assist_options_t opts;
    TPP_CHECK(!tpp_assist_options_default(&opts, sizeof(opts) - 1));
    TPP_CHECK(tpp_assist_options_default(&opts, sizeof(opts)));
    TPP_CHECK(tpp_assist_options_validate(&opts, sizeof(opts)));
    tpp_assist_probe_result_t res;
    tpp_device_info_t dev = { .width_mm = 111.4, .height_mm = 73.0 };
    TPP_CHECK(tpp_assist_probe_evdev("event999", &dev, NULL, 0, &res, sizeof(res)) == NULL);
    TPP_CHECK_EQ_I64(res.status, TPP_ASSIST_PROBE_UNSUPPORTED);
    TPP_CHECK_EQ_U64(res.detail.kind, 0U);
    TPP_CHECK(tpp_assist_probe_evdev("event999", &dev, NULL, 0, NULL, 0) == NULL);
    TPP_CHECK_NEAR(tpp_assist_firmware_deadband_mm(NULL), 0.0, 1e-9);
}

static void test_backoff_edge_cases_ring_bounds_and_probe_invalid_args(void) {
    /* 1. Odd backoff_max_ns doubles 1 -> 2 -> 3 without jumping straight to 3. */
    tpp_assist_timing_params_t odd_params;
    tpp_assist_timing_params_default(&odd_params);
    odd_params.error_backoff_threshold = 1U;
    odd_params.backoff_base_ns = 1ULL;
    odd_params.backoff_max_ns = 3ULL;
    TPP_CHECK(tpp_assist_timing_params_validate(&odd_params));

    tpp_assist_timing_t timing;
    tpp_assist_timing_init(&timing, &odd_params, TPP_MS(50));
    tpp_assist_timing_observe_err(&timing, 100ULL);
    TPP_CHECK_EQ_U64(timing.backoff_until_ns, 101ULL);
    tpp_assist_timing_observe_err(&timing, 200ULL);
    TPP_CHECK_EQ_U64(timing.backoff_until_ns, 202ULL);
    tpp_assist_timing_observe_err(&timing, 300ULL);
    TPP_CHECK_EQ_U64(timing.backoff_until_ns, 303ULL);

    /* 2. Large span reaches backoff_max_ns past 16 doublings (no 16-shift plateau). */
    tpp_assist_timing_params_t wide_params = odd_params;
    wide_params.backoff_base_ns = 1ULL;
    wide_params.backoff_max_ns = (1ULL << 25);
    tpp_assist_timing_init(&timing, &wide_params, TPP_MS(50));
    for (int i = 0; i < 26; i++) {
        tpp_assist_timing_observe_err(&timing, 1000ULL);
    }
    TPP_CHECK_EQ_U64(timing.backoff_until_ns, 1000ULL + (1ULL << 25));

    /* 3. Saturation near UINT64_MAX does not wrap. */
    tpp_assist_timing_observe_err(&timing, UINT64_MAX - 10ULL);
    TPP_CHECK_EQ_U64(timing.backoff_until_ns, UINT64_MAX);

    /* 4. Corrupted out-of-range sample_head / sample_count stay memory-safe and self-heal. */
    tpp_assist_timing_init(&timing, NULL, TPP_MS(50));
    timing.sample_head = 999U;
    timing.sample_count = 999U;
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), 0ULL);
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_min_ns(&timing), 0ULL);
    tpp_assist_timing_observe_ok(&timing, TPP_MS(100), TPP_MS(42));
    TPP_CHECK_EQ_U64(timing.sample_count, TPP_ASSIST_TIMING_WINDOW);
    TPP_CHECK(timing.sample_head < TPP_ASSIST_TIMING_WINDOW);

    /* 5. Probe reports TPP_ASSIST_PROBE_INVALID_ARGS on bad inputs vs UNSUPPORTED on unknown dev. */
    tpp_assist_options_t opts;
    TPP_REQUIRE(tpp_assist_options_default(&opts, sizeof(opts)));
    tpp_device_info_t valid_dev = { .width_mm = 111.4, .height_mm = 73.0 };
    tpp_device_info_t bad_dev = { .width_mm = 0.0, .height_mm = 73.0 };
    tpp_assist_options_t bad_opts = opts;
    bad_opts.heatmap.saddle_ratio = 2.0;

    tpp_assist_probe_result_t res;
    memset(&res, 0, sizeof(res));
    res.status = TPP_ASSIST_PROBE_OK;
    /* Mismatched result_size rejects without mutating caller memory. */
    TPP_CHECK(tpp_assist_probe_evdev("event999", &valid_dev, NULL, 0, &res, sizeof(res) - 1) == NULL);
    TPP_CHECK_EQ_I64(res.status, TPP_ASSIST_PROBE_OK);
    TPP_CHECK(tpp_assist_probe_evdev("event999", &valid_dev, NULL, 0, NULL, sizeof(res)) == NULL);

    TPP_CHECK(tpp_assist_probe_evdev(NULL, &valid_dev, NULL, 0, &res, sizeof(res)) == NULL);
    TPP_CHECK_EQ_I64(res.status, TPP_ASSIST_PROBE_INVALID_ARGS);

    TPP_CHECK(tpp_assist_probe_evdev("", &valid_dev, NULL, 0, &res, sizeof(res)) == NULL);
    TPP_CHECK_EQ_I64(res.status, TPP_ASSIST_PROBE_INVALID_ARGS);

    const char *bad_sysnames[4] = { ".", "..", "../passwd", "input/event0" };
    for (int i = 0; i < 4; i++) {
        TPP_CHECK(tpp_assist_probe_evdev(bad_sysnames[i], &valid_dev, NULL, 0, &res, sizeof(res)) == NULL);
        TPP_CHECK_EQ_I64(res.status, TPP_ASSIST_PROBE_INVALID_ARGS);
    }

    TPP_CHECK(tpp_assist_probe_evdev("event999", &bad_dev, NULL, 0, &res, sizeof(res)) == NULL);
    TPP_CHECK_EQ_I64(res.status, TPP_ASSIST_PROBE_INVALID_ARGS);

    TPP_CHECK(tpp_assist_probe_evdev("event999", &valid_dev, &bad_opts, sizeof(bad_opts), &res, sizeof(res)) == NULL);
    TPP_CHECK_EQ_I64(res.status, TPP_ASSIST_PROBE_INVALID_ARGS);

    TPP_CHECK(tpp_assist_probe_evdev("event999", &valid_dev, &opts, sizeof(opts) - 1, &res, sizeof(res)) == NULL);
    TPP_CHECK_EQ_I64(res.status, TPP_ASSIST_PROBE_INVALID_ARGS);

    TPP_CHECK(tpp_assist_probe_evdev("event999", &valid_dev, NULL, sizeof(opts), &res, sizeof(res)) == NULL);
    TPP_CHECK_EQ_I64(res.status, TPP_ASSIST_PROBE_INVALID_ARGS);

    TPP_CHECK(tpp_assist_probe_evdev("event999", &valid_dev, &opts, sizeof(opts), &res, sizeof(res)) == NULL);
    TPP_CHECK_EQ_I64(res.status, TPP_ASSIST_PROBE_UNSUPPORTED);
    TPP_CHECK_EQ_U64(res.detail.kind, 0U);

    /* Null-safe assist log and raw capture APIs. */
    tpp_log_record_t log_recs[4];
    uint32_t dropped = 77U;
    tpp_assist_set_log_filter(NULL, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ALL);
    TPP_CHECK_EQ_U64(tpp_assist_drain_logs(NULL, log_recs, 4U, &dropped), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);

    tpp_assist_heatmap_frame_t raw_frame;
    dropped = 55U;
    TPP_CHECK(!tpp_assist_set_raw_capture(NULL, true));
    TPP_CHECK(!tpp_assist_set_raw_capture(NULL, false));
    TPP_CHECK_EQ_U64(tpp_assist_drain_raw_frames(NULL, &raw_frame, 1U, &dropped), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);
}

static void test_raw_heatmap_ring_lazy_fifo_overflow_and_cleanup(void) {
    tpp_assist_raw_ring_t ring;
    tpp_assist_raw_ring_init(&ring);

    /* Disabled by default: zero allocation, push ignored, drain empty. */
    TPP_CHECK(!ring.enabled);
    TPP_CHECK(ring.frames == NULL);

    tpp_assist_heatmap_frame_t in_frame;
    memset(&in_frame, 0, sizeof(in_frame));
    in_frame.t_start_ns = TPP_MS(10);
    in_frame.t_end_ns = TPP_MS(20);
    in_frame.geom.rows = 19U;
    in_frame.geom.cols = 29U;
    in_frame.geom.width_mm = 111.4;
    in_frame.geom.height_mm = 73.0;
    in_frame.geom.origin_top_left = true;
    in_frame.rows_read = 19U;
    in_frame.decoded_cells = 19U * 29U;
    in_frame.cells[0] = 420;
    TPP_CHECK(!tpp_assist_raw_ring_push(&ring, &in_frame));

    tpp_assist_heatmap_frame_t out[4];
    uint32_t dropped = 9U;
    bool more = true;
    TPP_CHECK_EQ_U64(tpp_assist_raw_ring_drain(&ring, out, 4U, &dropped, &more), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK(!more);

    /* Enable allocates lazily and preserves FIFO ordering across partial drains. */
    TPP_REQUIRE(tpp_assist_raw_ring_set_enabled(&ring, true));
    TPP_CHECK(ring.enabled);
    TPP_CHECK(ring.frames != NULL);
    tpp_assist_heatmap_frame_t *orig_frames = ring.frames;

    for (uint32_t i = 0U; i < 3U; i++) {
        in_frame.t_start_ns = TPP_MS(100 + i);
        in_frame.t_end_ns = TPP_MS(105 + i);
        in_frame.cells[0] = (int16_t)(100 + (int)i);
        TPP_CHECK(tpp_assist_raw_ring_push(&ring, &in_frame));
    }

    /* Idempotent double-enable preserves existing storage and queued frames. */
    TPP_CHECK(tpp_assist_raw_ring_set_enabled(&ring, true));
    TPP_CHECK(ring.enabled);
    TPP_CHECK(ring.frames == orig_frames);
    TPP_CHECK_EQ_U64(ring.count, 3U);

    /* NULL / zero-capacity drains leave queued frames untouched and clear out params. */
    dropped = 77U;
    more = true;
    TPP_CHECK_EQ_U64(tpp_assist_raw_ring_drain(NULL, out, 4U, &dropped, &more), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK(!more);
    dropped = 77U;
    more = true;
    TPP_CHECK_EQ_U64(tpp_assist_raw_ring_drain(&ring, NULL, 4U, &dropped, &more), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK(!more);
    dropped = 77U;
    more = true;
    TPP_CHECK_EQ_U64(tpp_assist_raw_ring_drain(&ring, out, 0U, &dropped, &more), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK(!more);
    TPP_CHECK_EQ_U64(ring.count, 3U);

    TPP_CHECK_EQ_U64(tpp_assist_raw_ring_drain(&ring, out, 2U, &dropped, &more), 2U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK(more);
    TPP_CHECK_EQ_U64(out[0].t_start_ns, TPP_MS(100));
    TPP_CHECK_EQ_I64(out[0].cells[0], 100);
    TPP_CHECK_EQ_U64(out[1].t_start_ns, TPP_MS(101));
    TPP_CHECK_EQ_I64(out[1].cells[0], 101);

    TPP_CHECK_EQ_U64(tpp_assist_raw_ring_drain(&ring, out, 4U, &dropped, &more), 1U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK(!more);
    TPP_CHECK_EQ_U64(out[0].t_start_ns, TPP_MS(102));
    TPP_CHECK_EQ_I64(out[0].cells[0], 102);

    /* Push TPP_ASSIST_RAW_RING_CAPACITY + 5 frames: oldest 5 dropped, partial drains stay FIFO. */
    uint32_t total = TPP_ASSIST_RAW_RING_CAPACITY + 5U;
    for (uint32_t i = 0U; i < total; i++) {
        in_frame.t_start_ns = TPP_MS(1000 + i);
        in_frame.cells[0] = (int16_t)(1000 + (int)i);
        TPP_CHECK(tpp_assist_raw_ring_push(&ring, &in_frame));
    }

    tpp_assist_heatmap_frame_t drained[TPP_ASSIST_RAW_RING_CAPACITY];
    const uint32_t first_chunk = 4U;
    const uint32_t rest_chunk = TPP_ASSIST_RAW_RING_CAPACITY - first_chunk;
    TPP_CHECK_EQ_U64(tpp_assist_raw_ring_drain(&ring, drained, first_chunk, &dropped, &more),
                     first_chunk);
    TPP_CHECK_EQ_U64(dropped, 5U);
    TPP_CHECK(more);
    for (uint32_t i = 0U; i < first_chunk; i++) {
        TPP_CHECK_EQ_U64(drained[i].t_start_ns, TPP_MS(1005 + i));
        TPP_CHECK_EQ_I64(drained[i].cells[0], (int64_t)(1005 + i));
    }

    TPP_CHECK_EQ_U64(tpp_assist_raw_ring_drain(&ring, &drained[first_chunk],
                                               TPP_ASSIST_RAW_RING_CAPACITY, &dropped, &more),
                     rest_chunk);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK(!more);
    for (uint32_t i = first_chunk; i < TPP_ASSIST_RAW_RING_CAPACITY; i++) {
        TPP_CHECK_EQ_U64(drained[i].t_start_ns, TPP_MS(1005 + i));
        TPP_CHECK_EQ_I64(drained[i].cells[0], (int64_t)(1005 + i));
    }

    /* Disabling frees ring storage and clears counters cleanly (verified under ASan). */
    TPP_CHECK(tpp_assist_raw_ring_set_enabled(&ring, false));
    TPP_CHECK(!ring.enabled);
    TPP_CHECK(ring.frames == NULL);
    TPP_CHECK(!tpp_assist_raw_ring_push(&ring, &in_frame));

    /* Re-enable, push one frame, and verify destroy frees without leaking. */
    TPP_REQUIRE(tpp_assist_raw_ring_set_enabled(&ring, true));
    TPP_CHECK(tpp_assist_raw_ring_push(&ring, &in_frame));
    tpp_assist_raw_ring_destroy(&ring);
    TPP_CHECK(!ring.enabled);
    TPP_CHECK(ring.frames == NULL);
}

int main(void) {
    TPP_RUN_TEST(test_timing_p95_window_ignores_single_stall_and_reprobes);
    TPP_RUN_TEST(test_timing_error_backoff_and_resume_reset);
    TPP_RUN_TEST(test_backoff_edge_cases_ring_bounds_and_probe_invalid_args);
    TPP_RUN_TEST(test_raw_heatmap_ring_lazy_fifo_overflow_and_cleanup);
    return tpp_test_finish();
}
