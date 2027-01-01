#include <errno.h>
#include <string.h>

#ifdef __linux__
#include <sys/eventfd.h>
#include <unistd.h>
#endif

#include "assist_internal.h"
#include "touchpadphysics-log-fmt.h"
#include "tpp_test.h"

static void test_probe_pick_best_preserves_equal_priority_diag_and_ranks_correctly(void) {
    tpp_assist_probe_status_t best_status = TPP_ASSIST_PROBE_UNSUPPORTED;
    tpp_log_record_t best_diag;
    memset(&best_diag, 0, sizeof(best_diag));

    /* 1. Equal-priority UNSUPPORTED with empty diag leaves best_diag empty. */
    tpp_log_record_t empty_diag;
    memset(&empty_diag, 0, sizeof(empty_diag));
    tpp_assist_probe_pick_best(&best_status, &best_diag,
                               TPP_ASSIST_PROBE_UNSUPPORTED, &empty_diag);
    TPP_CHECK_EQ_U64(best_status, TPP_ASSIST_PROBE_UNSUPPORTED);
    TPP_CHECK_EQ_U64(best_diag.kind, 0U);

    /* 2. Equal-priority UNSUPPORTED with populated diag (e.g. UNSUPPORTED_PART) is kept. */
    tpp_log_record_t part_diag;
    tpp_assist_fill_probe_fail(&part_diag, TPP_LOG_ASSIST_PROBE_UNSUPPORTED_PART,
                               0, 0x0999U, 19U, 29U);
    tpp_assist_probe_pick_best(&best_status, &best_diag,
                               TPP_ASSIST_PROBE_UNSUPPORTED, &part_diag);
    TPP_CHECK_EQ_U64(best_status, TPP_ASSIST_PROBE_UNSUPPORTED);
    TPP_CHECK_EQ_U64(best_diag.kind, TPP_LOG_ASSIST_PROBE_FAIL);
    TPP_CHECK_EQ_U64(best_diag.data.assist_probe.step, TPP_LOG_ASSIST_PROBE_UNSUPPORTED_PART);
    TPP_CHECK_EQ_U64(best_diag.data.assist_probe.part_id, 0x0999U);

    /* 3. Second equal-priority UNSUPPORTED diag does not overwrite the first populated diag. */
    tpp_log_record_t other_part_diag;
    tpp_assist_fill_probe_fail(&other_part_diag, TPP_LOG_ASSIST_PROBE_UNSUPPORTED_PART,
                               0, 0x0888U, 10U, 10U);
    tpp_assist_probe_pick_best(&best_status, &best_diag,
                               TPP_ASSIST_PROBE_UNSUPPORTED, &other_part_diag);
    TPP_CHECK_EQ_U64(best_diag.data.assist_probe.part_id, 0x0999U);

    /* 4. Higher-priority IO_ERROR upgrades status and replaces diag. */
    tpp_log_record_t io_diag;
    tpp_assist_fill_probe_fail(&io_diag, TPP_LOG_ASSIST_PROBE_REG_READ,
                               EIO, 0x0274U, 0U, 0U);
    tpp_assist_probe_pick_best(&best_status, &best_diag,
                               TPP_ASSIST_PROBE_IO_ERROR, &io_diag);
    TPP_CHECK_EQ_U64(best_status, TPP_ASSIST_PROBE_IO_ERROR);
    TPP_CHECK_EQ_U64(best_diag.data.assist_probe.step, TPP_LOG_ASSIST_PROBE_REG_READ);
    TPP_CHECK_EQ_I64(best_diag.data.assist_probe.os_errno, EIO);

    /* 5. Higher-priority NO_PERMISSION upgrades status; lower-priority never downgrades. */
    tpp_log_record_t perm_diag;
    tpp_assist_fill_probe_fail(&perm_diag, TPP_LOG_ASSIST_PROBE_OPEN,
                               EACCES, 0U, 0U, 0U);
    tpp_assist_probe_pick_best(&best_status, &best_diag,
                               TPP_ASSIST_PROBE_NO_PERMISSION, &perm_diag);
    TPP_CHECK_EQ_U64(best_status, TPP_ASSIST_PROBE_NO_PERMISSION);
    TPP_CHECK_EQ_I64(best_diag.data.assist_probe.os_errno, EACCES);

    tpp_assist_probe_pick_best(&best_status, &best_diag,
                               TPP_ASSIST_PROBE_IO_ERROR, &io_diag);
    TPP_CHECK_EQ_U64(best_status, TPP_ASSIST_PROBE_NO_PERMISSION);
    TPP_CHECK_EQ_I64(best_diag.data.assist_probe.os_errno, EACCES);

    /* 6. ALLOC step formats cleanly as "alloc". */
    tpp_log_record_t alloc_diag;
    tpp_assist_fill_probe_fail(&alloc_diag, TPP_LOG_ASSIST_PROBE_ALLOC,
                               ENOMEM, 0x0274U, 19U, 29U);
    TPP_CHECK(strcmp(tpp_log_assist_probe_step_name(alloc_diag.data.assist_probe.step), "alloc") == 0);
    char formatted[256];
    int len = tpp_log_record_format(&alloc_diag, formatted, sizeof(formatted));
    TPP_CHECK(len > 0);
    TPP_CHECK(strstr(formatted, "step=alloc") != NULL);
    TPP_CHECK(strstr(formatted, "part=0x274") != NULL);
}

static void test_timing_plan_launch_reports_reprobe_and_elapsed(void) {
    tpp_assist_timing_t timing;
    tpp_assist_timing_init(&timing, NULL, TPP_MS(52));

    for (int i = 0; i < 4; i++) {
        tpp_assist_timing_observe_ok(&timing, TPP_MS(100 + i * 100), TPP_MS(50));
    }

    bool is_reprobe = true;
    uint64_t elapsed_ns = 999ULL;

    /* Normal launch with enough remaining budget clears reprobe flags. */
    TPP_CHECK(tpp_assist_timing_plan_launch(&timing, TPP_MS(500), TPP_MS(600),
                                            &is_reprobe, &elapsed_ns));
    TPP_CHECK(!is_reprobe);
    TPP_CHECK_EQ_U64(elapsed_ns, 0ULL);

    /* Tight deadline before reprobe_interval_ns skips launch. */
    TPP_CHECK(!tpp_assist_timing_plan_launch(&timing, TPP_MS(450), TPP_MS(480),
                                             &is_reprobe, &elapsed_ns));
    TPP_CHECK(!is_reprobe);
    TPP_CHECK_EQ_U64(elapsed_ns, 0ULL);

    /* Tight deadline after reprobe_interval_ns (5000 ms since 400 ms) flags reprobe. */
    TPP_CHECK(tpp_assist_timing_plan_launch(&timing, TPP_MS(5400), TPP_MS(5430),
                                            &is_reprobe, &elapsed_ns));
    TPP_CHECK(is_reprobe);
    TPP_CHECK_EQ_U64(elapsed_ns, TPP_MS(5000));
}

static void test_sinks_fast_path_and_eventfd_single_signal(void) {
    struct tpp_assist assist;
    memset(&assist, 0, sizeof(assist));
    TPP_REQUIRE(tpp_assist_sinks_init(&assist.sinks) == 0);

    /* Defaults: logging OFF, raw capture false. */
    TPP_CHECK(!tpp_assist_raw_is_enabled(&assist.sinks));
    TPP_CHECK(!tpp_assist_log_accepts(&assist.sinks, TPP_LOG_WARN, TPP_LOG_SUBSYS_ASSIST));
    TPP_CHECK(!tpp_assist_log_accepts(&assist.sinks, TPP_LOG_OFF, TPP_LOG_SUBSYS_ASSIST));

    /* Public filter / raw capture setters update atomic fast paths immediately. */
    tpp_assist_set_log_filter(&assist, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ASSIST);
    TPP_CHECK(tpp_assist_log_accepts(&assist.sinks, TPP_LOG_WARN, TPP_LOG_SUBSYS_ASSIST));
    TPP_CHECK(tpp_assist_log_accepts(&assist.sinks, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ASSIST));
    TPP_CHECK(!tpp_assist_log_accepts(&assist.sinks, TPP_LOG_TRACE, TPP_LOG_SUBSYS_ASSIST));
    TPP_CHECK(!tpp_assist_log_accepts(&assist.sinks, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ENGINE));

    TPP_REQUIRE(tpp_assist_set_raw_capture(&assist, true));
    TPP_CHECK(tpp_assist_raw_is_enabled(&assist.sinks));

    tpp_log_record_t dbg_rec = tpp_assist_make_log(100ULL, TPP_LOG_DEBUG, TPP_LOG_ASSIST_READ_OK);
    tpp_log_record_t trace_rec = tpp_assist_make_log(200ULL, TPP_LOG_TRACE, TPP_LOG_ASSIST_READ_OK);
    tpp_assist_heatmap_frame_t raw_in;
    memset(&raw_in, 0, sizeof(raw_in));
    raw_in.t_start_ns = 100ULL;
    raw_in.t_end_ns = 150ULL;
    raw_in.geom.rows = 19U;
    raw_in.geom.cols = 29U;
    raw_in.geom.width_mm = 111.42;
    raw_in.geom.height_mm = 73.0;

#ifdef __linux__
    int efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    TPP_REQUIRE(efd >= 0);
    tpp_assist_sinks_set_notify_fd(&assist.sinks, efd);

    /* 1. tpp_assist_sinks_push() with log + raw frame writes exactly 1 to eventfd. */
    tpp_assist_sinks_push(&assist.sinks, &dbg_rec, 1U, &raw_in);
    uint64_t ev_val = 0ULL;
    TPP_CHECK_EQ_I64((int64_t)read(efd, &ev_val, sizeof(ev_val)), (int64_t)sizeof(ev_val));
    TPP_CHECK_EQ_U64(ev_val, 1ULL);

    /* 2. tpp_assist_sinks_push_no_notify() stores records without signaling eventfd. */
    TPP_CHECK(tpp_assist_sinks_push_no_notify(&assist.sinks, &dbg_rec, 1U, &raw_in));
    errno = 0;
    TPP_CHECK_EQ_I64((int64_t)read(efd, &ev_val, sizeof(ev_val)), -1);
    TPP_CHECK_EQ_I64(errno, EAGAIN);

    /* 3. Filtered-out record returns false and writes nothing to eventfd. */
    TPP_CHECK(!tpp_assist_sinks_push_no_notify(&assist.sinks, &trace_rec, 1U, NULL));
    tpp_assist_sinks_push(&assist.sinks, &trace_rec, 1U, NULL);
    errno = 0;
    TPP_CHECK_EQ_I64((int64_t)read(efd, &ev_val, sizeof(ev_val)), -1);
    TPP_CHECK_EQ_I64(errno, EAGAIN);

    /* Drain both buffered logs and raw frames cleanly. */
    tpp_log_record_t out_logs[4];
    uint32_t dropped = 99U;
    TPP_CHECK_EQ_U64(tpp_assist_drain_logs(&assist, out_logs, 4U, &dropped), 2U);
    TPP_CHECK_EQ_U64(dropped, 0U);

    tpp_assist_heatmap_frame_t out_frames[4];
    dropped = 99U;
    TPP_CHECK_EQ_U64(tpp_assist_drain_raw_frames(&assist, out_frames, 4U, &dropped), 2U);
    TPP_CHECK_EQ_U64(dropped, 0U);

    tpp_assist_sinks_set_notify_fd(&assist.sinks, -1);
    close(efd);
#else
    TPP_CHECK(tpp_assist_sinks_push_no_notify(&assist.sinks, &dbg_rec, 1U, &raw_in));
    TPP_CHECK(!tpp_assist_sinks_push_no_notify(&assist.sinks, &trace_rec, 1U, NULL));
#endif

    TPP_CHECK(tpp_assist_set_raw_capture(&assist, false));
    TPP_CHECK(!tpp_assist_raw_is_enabled(&assist.sinks));
    tpp_assist_set_log_filter(&assist, TPP_LOG_OFF, TPP_LOG_SUBSYS_ALL);
    TPP_CHECK(!tpp_assist_log_accepts(&assist.sinks, TPP_LOG_ERROR, TPP_LOG_SUBSYS_ASSIST));

    tpp_assist_sinks_destroy(&assist.sinks);
}

static void test_log_ring_filter_clamp_overflow_and_partial_drain(void) {
    tpp_log_ring_t ring;
    tpp_log_ring_init(&ring);

    /* Defaults: level OFF, all subsystems enabled, nothing pending. */
    TPP_CHECK_EQ_U64(ring.level, TPP_LOG_OFF);
    TPP_CHECK_EQ_U64(ring.subsystem_mask, TPP_LOG_SUBSYS_ALL);
    TPP_CHECK(!tpp_log_ring_has_pending(&ring));
    TPP_CHECK(!tpp_log_ring_has_pending(NULL));

    tpp_log_record_t rec = tpp_assist_make_log(TPP_MS(1), TPP_LOG_WARN, TPP_LOG_ASSIST_READ_ERR);
    TPP_CHECK(!tpp_log_ring_push(&ring, &rec));
    TPP_CHECK(!tpp_log_ring_push(NULL, &rec));
    TPP_CHECK(!tpp_log_ring_push(&ring, NULL));

    /* Out-of-range level clamps to TPP_LOG_OFF; subsystem mask strips unknown bits. */
    tpp_log_ring_set_filter(&ring, TPP_LOG_TRACE + 1U, 0xFFFFFFFFU);
    TPP_CHECK_EQ_U64(ring.level, TPP_LOG_OFF);
    TPP_CHECK_EQ_U64(ring.subsystem_mask, TPP_LOG_SUBSYS_ALL);
    TPP_CHECK(!tpp_log_ring_push(&ring, &rec));

    tpp_log_ring_set_filter(&ring, UINT32_MAX, TPP_LOG_SUBSYS_ASSIST | 0x80000000U);
    TPP_CHECK_EQ_U64(ring.level, TPP_LOG_OFF);
    TPP_CHECK_EQ_U64(ring.subsystem_mask, TPP_LOG_SUBSYS_ASSIST);

    /* Valid filter accepts matching level/subsystem and still rejects TPP_LOG_OFF records. */
    tpp_log_ring_set_filter(&ring, TPP_LOG_TRACE, TPP_LOG_SUBSYS_ASSIST);
    tpp_log_record_t off_rec = tpp_assist_make_log(TPP_MS(2), TPP_LOG_OFF, TPP_LOG_ASSIST_READ_OK);
    TPP_CHECK(!tpp_log_ring_push(&ring, &off_rec));
    tpp_log_record_t wrong_sub = tpp_log_make_record(
        TPP_MS(3), TPP_LOG_WARN, TPP_LOG_SUBSYS_ENGINE, TPP_LOG_ENGINE_RESET,
        TPP_LOG_CONTACT_ID_NONE);
    TPP_CHECK(!tpp_log_ring_push(&ring, &wrong_sub));

    /* Overflow by 5 records, verify NULL/zero drains leave ring untouched, then partial drain. */
    const uint32_t total = TPP_LOG_RING_CAPACITY + 5U;
    for (uint32_t i = 0U; i < total; i++) {
        tpp_log_record_t item =
            tpp_assist_make_log(TPP_MS(100 + i), TPP_LOG_DEBUG, TPP_LOG_ASSIST_READ_OK);
        TPP_CHECK(tpp_log_ring_push(&ring, &item));
    }
    TPP_CHECK(tpp_log_ring_has_pending(&ring));

    tpp_log_record_t drained[TPP_LOG_RING_CAPACITY];
    uint32_t dropped = 77U;
    TPP_CHECK_EQ_U64(tpp_log_ring_drain(NULL, drained, TPP_LOG_RING_CAPACITY, &dropped), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    dropped = 77U;
    TPP_CHECK_EQ_U64(tpp_log_ring_drain(&ring, NULL, TPP_LOG_RING_CAPACITY, &dropped), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    dropped = 77U;
    TPP_CHECK_EQ_U64(tpp_log_ring_drain(&ring, drained, 0U, &dropped), 0U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK(tpp_log_ring_has_pending(&ring));

    const uint32_t first_chunk = 10U;
    const uint32_t rest_chunk = TPP_LOG_RING_CAPACITY - first_chunk;
    TPP_CHECK_EQ_U64(tpp_log_ring_drain(&ring, drained, first_chunk, &dropped), first_chunk);
    TPP_CHECK_EQ_U64(dropped, 5U);
    TPP_CHECK(tpp_log_ring_has_pending(&ring));
    for (uint32_t i = 0U; i < first_chunk; i++) {
        TPP_CHECK_EQ_U64(drained[i].t_ns, TPP_MS(105 + i));
    }

    TPP_CHECK_EQ_U64(
        tpp_log_ring_drain(&ring, &drained[first_chunk], TPP_LOG_RING_CAPACITY, &dropped),
        rest_chunk);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK(!tpp_log_ring_has_pending(&ring));
    for (uint32_t i = first_chunk; i < TPP_LOG_RING_CAPACITY; i++) {
        TPP_CHECK_EQ_U64(drained[i].t_ns, TPP_MS(105 + i));
    }
}

static void test_sinks_filter_clamping_overflow_and_partial_drain_resignal(void) {
    struct tpp_assist assist;
    memset(&assist, 0, sizeof(assist));
    TPP_REQUIRE(tpp_assist_sinks_init(&assist.sinks) == 0);

    /* Out-of-range level clamps to TPP_LOG_OFF on both ring and atomic fast path. */
    tpp_assist_set_log_filter(&assist, TPP_LOG_TRACE + 1U, TPP_LOG_SUBSYS_ALL);
    TPP_CHECK(!tpp_assist_log_accepts(&assist.sinks, TPP_LOG_ERROR, TPP_LOG_SUBSYS_ASSIST));
    tpp_log_record_t err_rec =
        tpp_assist_make_log(TPP_MS(1), TPP_LOG_ERROR, TPP_LOG_ASSIST_READ_ERR);
    TPP_CHECK(!tpp_assist_sinks_push_no_notify(&assist.sinks, &err_rec, 1U, NULL));

    /* Enable DEBUG for ASSIST and overflow the log ring by 3 records without signaling yet. */
    tpp_assist_set_log_filter(&assist, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ASSIST);
    TPP_CHECK(tpp_assist_log_accepts(&assist.sinks, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ASSIST));

#ifdef __linux__
    int efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    TPP_REQUIRE(efd >= 0);
    tpp_assist_sinks_set_notify_fd(&assist.sinks, efd);
#endif

    const uint32_t total_logs = TPP_LOG_RING_CAPACITY + 3U;
    for (uint32_t i = 0U; i < total_logs; i++) {
        tpp_log_record_t rec =
            tpp_assist_make_log(TPP_MS(200 + i), TPP_LOG_DEBUG, TPP_LOG_ASSIST_READ_OK);
        TPP_CHECK(tpp_assist_sinks_push_no_notify(&assist.sinks, &rec, 1U, NULL));
    }

    tpp_log_record_t out_logs[TPP_LOG_RING_CAPACITY];
    uint32_t dropped = 99U;
    const uint32_t first_logs = 8U;
    TPP_CHECK_EQ_U64(tpp_assist_drain_logs(&assist, out_logs, first_logs, &dropped), first_logs);
    TPP_CHECK_EQ_U64(dropped, 3U);
    for (uint32_t i = 0U; i < first_logs; i++) {
        TPP_CHECK_EQ_U64(out_logs[i].t_ns, TPP_MS(203 + i));
    }

#ifdef __linux__
    /* Partial log drain must re-signal eventfd so epoll wakes again for remaining records. */
    uint64_t ev_val = 0ULL;
    TPP_CHECK_EQ_I64((int64_t)read(efd, &ev_val, sizeof(ev_val)), (int64_t)sizeof(ev_val));
    TPP_CHECK_EQ_U64(ev_val, 1ULL);
#endif

    dropped = 99U;
    TPP_CHECK_EQ_U64(
        tpp_assist_drain_logs(&assist, out_logs, TPP_LOG_RING_CAPACITY, &dropped),
        TPP_LOG_RING_CAPACITY - first_logs);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK_EQ_U64(out_logs[0].t_ns, TPP_MS(203 + first_logs));

#ifdef __linux__
    /* Emptying the ring must not re-signal eventfd. */
    errno = 0;
    TPP_CHECK_EQ_I64((int64_t)read(efd, &ev_val, sizeof(ev_val)), -1);
    TPP_CHECK_EQ_I64(errno, EAGAIN);
#endif

    /* Repeat partial-drain eventfd re-signaling check for raw heatmap frames. */
    TPP_REQUIRE(tpp_assist_set_raw_capture(&assist, true));
    tpp_assist_heatmap_frame_t raw_in;
    memset(&raw_in, 0, sizeof(raw_in));
    raw_in.geom.rows = 19U;
    raw_in.geom.cols = 29U;
    raw_in.geom.width_mm = 111.42;
    raw_in.geom.height_mm = 73.0;
    for (uint32_t i = 0U; i < 4U; i++) {
        raw_in.t_start_ns = TPP_MS(500 + i);
        raw_in.t_end_ns = TPP_MS(505 + i);
        TPP_CHECK(tpp_assist_sinks_push_no_notify(&assist.sinks, NULL, 0U, &raw_in));
    }

    tpp_assist_heatmap_frame_t out_frames[4];
    dropped = 99U;
    TPP_CHECK_EQ_U64(tpp_assist_drain_raw_frames(&assist, out_frames, 2U, &dropped), 2U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK_EQ_U64(out_frames[0].t_start_ns, TPP_MS(500));
    TPP_CHECK_EQ_U64(out_frames[1].t_start_ns, TPP_MS(501));

#ifdef __linux__
    TPP_CHECK_EQ_I64((int64_t)read(efd, &ev_val, sizeof(ev_val)), (int64_t)sizeof(ev_val));
    TPP_CHECK_EQ_U64(ev_val, 1ULL);
#endif

    dropped = 99U;
    TPP_CHECK_EQ_U64(tpp_assist_drain_raw_frames(&assist, out_frames, 4U, &dropped), 2U);
    TPP_CHECK_EQ_U64(dropped, 0U);
    TPP_CHECK_EQ_U64(out_frames[0].t_start_ns, TPP_MS(502));
    TPP_CHECK_EQ_U64(out_frames[1].t_start_ns, TPP_MS(503));

#ifdef __linux__
    errno = 0;
    TPP_CHECK_EQ_I64((int64_t)read(efd, &ev_val, sizeof(ev_val)), -1);
    TPP_CHECK_EQ_I64(errno, EAGAIN);
    tpp_assist_sinks_set_notify_fd(&assist.sinks, -1);
    close(efd);
#endif

    tpp_assist_sinks_destroy(&assist.sinks);
}

int main(void) {
    TPP_RUN_TEST(test_probe_pick_best_preserves_equal_priority_diag_and_ranks_correctly);
    TPP_RUN_TEST(test_timing_plan_launch_reports_reprobe_and_elapsed);
    TPP_RUN_TEST(test_sinks_fast_path_and_eventfd_single_signal);
    TPP_RUN_TEST(test_log_ring_filter_clamp_overflow_and_partial_drain);
    TPP_RUN_TEST(test_sinks_filter_clamping_overflow_and_partial_drain_resignal);
    return tpp_test_finish();
}
