#include "touchpadphysics-assist.h"
#include "tpp_test.h"

#define MS(x) ((uint64_t)(x) * 1000000ULL)

static void test_timing_p95_window_ignores_single_stall_and_reprobes(void) {
    tpp_assist_timing_t timing;
    tpp_assist_timing_init(&timing, NULL, MS(52));

    /* Cold start returns driver default estimate and 0 min floor. */
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), MS(52));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_min_ns(&timing), 0ULL);

    /* First-read 600 ms stall must not lock out launches (< 3 samples). */
    tpp_assist_timing_observe_ok(&timing, MS(1000), MS(600));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_min_ns(&timing), 0ULL);
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, MS(1100), MS(1300)));

    /* Feed 19 normal 51 ms reads + one 2000 ms freak stall: p95 stays 51 ms. */
    uint64_t now = MS(2000);
    for (int i = 0; i < 19; i++) {
        tpp_assist_timing_observe_ok(&timing, now, MS(51));
        now += MS(100);
    }
    tpp_assist_timing_observe_ok(&timing, now, MS(2000));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), MS(51));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_min_ns(&timing), MS(51));

    /* Deadline tighter than observed_min_ns (30 ms < 51 ms) is skipped right after an attempt... */
    TPP_CHECK(!tpp_assist_timing_should_launch(&timing, now + MS(10), now + MS(40)));
    /* ...but after reprobe_interval_ns (5000 ms), one measurement read is still permitted. */
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, now + MS(5000), now + MS(5030)));
}

static void test_timing_error_backoff_and_resume_reset(void) {
    tpp_assist_timing_t timing;
    tpp_assist_timing_init(&timing, NULL, MS(52));

    for (int i = 0; i < 5; i++) {
        tpp_assist_timing_observe_ok(&timing, MS(1000 + i * 100), MS(48));
    }
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), MS(48));

    /* Errors 1 and 2 do not trigger backoff yet (threshold = 3). */
    tpp_assist_timing_observe_err(&timing, MS(2000));
    tpp_assist_timing_observe_err(&timing, MS(2100));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), MS(48));
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, MS(2150), MS(2400)));

    /* Error 3 triggers 500 ms backoff and reports 0 tail so engine disables grace waits. */
    tpp_assist_timing_observe_err(&timing, MS(2200));
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), 0ULL);
    TPP_CHECK(!tpp_assist_timing_should_launch(&timing, MS(2500), MS(3000)));
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, MS(2700), MS(3000)));

    /* Error 4 doubles backoff to 1000 ms. */
    tpp_assist_timing_observe_err(&timing, MS(2700));
    TPP_CHECK(!tpp_assist_timing_should_launch(&timing, MS(3500), MS(4000)));
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, MS(3700), MS(4000)));

    /* Reset (e.g. suspend/resume) clears backoff while preserving learned 48 ms latency. */
    tpp_assist_timing_reset(&timing);
    TPP_CHECK_EQ_U64(tpp_assist_timing_observed_tail_ns(&timing), MS(48));
    TPP_CHECK(tpp_assist_timing_should_launch(&timing, MS(3710), MS(4000)));

    /* Options validation size_t guard check. */
    tpp_assist_options_t opts;
    TPP_CHECK(!tpp_assist_options_default(&opts, sizeof(opts) - 1));
    TPP_CHECK(tpp_assist_options_default(&opts, sizeof(opts)));
    TPP_CHECK(tpp_assist_options_validate(&opts, sizeof(opts)));
    tpp_assist_probe_status_t st = TPP_ASSIST_PROBE_OK;
    tpp_device_info_t dev = { .width_mm = 111.4, .height_mm = 73.0 };
    TPP_CHECK(tpp_assist_probe_evdev("event999", &dev, NULL, 0, &st) == NULL);
    TPP_CHECK_EQ_I64(st, TPP_ASSIST_PROBE_UNSUPPORTED);
}

int main(void) {
    TPP_RUN_TEST(test_timing_p95_window_ignores_single_stall_and_reprobes);
    TPP_RUN_TEST(test_timing_error_backoff_and_resume_reset);
    return tpp_test_finish();
}
