#include <errno.h>
#include <string.h>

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
    const uint64_t ms = 1000000ULL;
    tpp_assist_timing_t timing;
    tpp_assist_timing_init(&timing, NULL, 52ULL * ms);

    for (int i = 0; i < 4; i++) {
        tpp_assist_timing_observe_ok(&timing, (uint64_t)(100 + i * 100) * ms, 50ULL * ms);
    }

    bool is_reprobe = true;
    uint64_t elapsed_ns = 999ULL;

    /* Normal launch with enough remaining budget clears reprobe flags. */
    TPP_CHECK(tpp_assist_timing_plan_launch(&timing, 500ULL * ms, 600ULL * ms,
                                            &is_reprobe, &elapsed_ns));
    TPP_CHECK(!is_reprobe);
    TPP_CHECK_EQ_U64(elapsed_ns, 0ULL);

    /* Tight deadline before reprobe_interval_ns skips launch. */
    TPP_CHECK(!tpp_assist_timing_plan_launch(&timing, 450ULL * ms, 480ULL * ms,
                                             &is_reprobe, &elapsed_ns));
    TPP_CHECK(!is_reprobe);
    TPP_CHECK_EQ_U64(elapsed_ns, 0ULL);

    /* Tight deadline after reprobe_interval_ns (5000 ms since 400 ms) flags reprobe. */
    TPP_CHECK(tpp_assist_timing_plan_launch(&timing, 5400ULL * ms, 5430ULL * ms,
                                            &is_reprobe, &elapsed_ns));
    TPP_CHECK(is_reprobe);
    TPP_CHECK_EQ_U64(elapsed_ns, 5000ULL * ms);
}

int main(void) {
    TPP_RUN_TEST(test_probe_pick_best_preserves_equal_priority_diag_and_ranks_correctly);
    TPP_RUN_TEST(test_timing_plan_launch_reports_reprobe_and_elapsed);
    return tpp_test_finish();
}
