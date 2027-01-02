#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "tpp_test.h"
#include "touchpadphysics-trace.h"

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    int fail_after;
    int calls;
} str_sink_t;

static bool str_sink_write(const char *chunk, size_t len, void *user_data) {
    str_sink_t *s = (str_sink_t *)user_data;
    s->calls++;
    if (s->fail_after > 0 && s->calls >= s->fail_after) {
        return false;
    }
    if (s->len + len + 1U > s->cap) {
        size_t new_cap = (s->cap == 0U) ? 4096U : (s->cap * 2U);
        while (new_cap < s->len + len + 1U) new_cap *= 2U;
        char *nb = (char *)realloc(s->data, new_cap);
        if (!nb) return false;
        s->data = nb;
        s->cap = new_cap;
    }
    memcpy(s->data + s->len, chunk, len);
    s->len += len;
    s->data[s->len] = '\0';
    return true;
}

static void str_sink_free(str_sink_t *s) {
    free(s->data);
    memset(s, 0, sizeof(*s));
}

static void test_sanitize_note_and_eviction(void) {
    char out[128];
    size_t n = tpp_trace_sanitize_note("  thumb\t\tgraze! @#$ 1.2_a-b  ", out, sizeof(out));
    TPP_CHECK_EQ_U64(n, 19U);
    TPP_CHECK(strcmp(out, "thumb graze 1.2_a-b") == 0);

    TPP_CHECK_EQ_U64(tpp_trace_sanitize_note("!!!   ", out, sizeof(out)), 0U);
    TPP_CHECK(out[0] == '\0');

    char long_in[120];
    memset(long_in, 'a', sizeof(long_in) - 1U);
    long_in[sizeof(long_in) - 1U] = '\0';
    size_t ln = tpp_trace_sanitize_note(long_in, out, sizeof(out));
    TPP_CHECK_EQ_U64(ln, TPP_TRACE_MAX_NOTE_LEN);

    /* Time-window and byte-cap eviction (always keeps at least 1 newest entry). */
    tpp_trace_recorder_t *rec = tpp_trace_recorder_create(10ULL, 1024U);
    TPP_REQUIRE(rec != NULL);

    tpp_trace_record_typing(rec, 1000000000ULL);
    tpp_trace_record_typing(rec, 2000000000ULL);
    tpp_trace_record_typing(rec, 20000000000ULL); /* 19 s later > 10 s window -> evicts first two */

    tpp_trace_stats_t st;
    TPP_CHECK(tpp_trace_recorder_stats(rec, &st));
    TPP_CHECK_EQ_U64(st.entry_count, 1U);
    TPP_CHECK_EQ_U64(st.evicted_count, 2U);

    /* Byte-cap eviction: flood typing entries. */
    for (uint64_t i = 0U; i < 64U; i++) {
        tpp_trace_record_typing(rec, 20000000000ULL + i * 1000000ULL);
    }
    TPP_CHECK(tpp_trace_recorder_stats(rec, &st));
    TPP_CHECK(st.entry_count >= 1U);
    TPP_CHECK(st.approx_bytes <= 1024U || st.entry_count == 1U);
    TPP_CHECK(st.evicted_count > 2U);

    tpp_trace_recorder_clear(rec);
    TPP_CHECK(tpp_trace_recorder_stats(rec, &st));
    TPP_CHECK_EQ_U64(st.entry_count, 0U);
    TPP_CHECK_EQ_U64(st.evicted_count, 0U);
    tpp_trace_recorder_destroy(rec);
}

static void test_all_entry_types_jsonl_dump_and_failure(void) {
    tpp_trace_recorder_t *rec = tpp_trace_recorder_create(300ULL, 0U);
    TPP_REQUIRE(rec != NULL);

    tpp_contact_t c = tpp_make_contact(14, TPP_CONTACT_MAKE_TOUCH, 54.2, 39.1, 0.0);
    c.flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    c.major_mm = 9.4;
    c.minor_mm = 6.8;
    c.pressure = 0.612;
    tpp_evdev_button_t btn = {.t_ns = 1000ULL, .code = TPP_BTN_LEFT, .pressed = true};
    tpp_trace_record_evdev_frame(rec, 1000ULL, "event6", false, &c, 1, &btn, 1);

    tpp_trace_record_typing(rec, 1100ULL);
    tpp_trace_record_physics_flags(rec, 1200ULL, TPP_PHYSICS_FLAG_MOMENTUM_BRAKE);
    tpp_trace_record_focus_changed(rec, 1300ULL);
    tpp_trace_record_vsync_tick(rec, 1416ULL, 1400ULL);

    tpp_telemetry_target_t tgt;
    memset(&tgt, 0, sizeof(tgt));
    tgt.contact_id = 14;
    tgt.reason = TPP_TELEMETRY_REASON_TAP_VERIFY;
    tgt.wanted_flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    tgt.x_mm = 54.2;
    tgt.y_mm = 39.1;
    tgt.touchdown_ns = 1000ULL;
    tgt.deadline_ns = 81000ULL;
    int16_t cells[4] = {0, 12, -3, 250};
    tpp_trace_heatmap_frame_t hm;
    memset(&hm, 0, sizeof(hm));
    hm.t_start_ns = 1450ULL;
    hm.t_end_ns = 1500ULL;
    hm.geom.rows = 2U;
    hm.geom.cols = 2U;
    hm.geom.width_mm = 111.4;
    hm.geom.height_mm = 73.0;
    hm.geom.origin_top_left = true;
    hm.rows_read = 2U;
    hm.decoded_cells = 4U;
    hm.n_blobs = 1U;
    hm.n_matched = 1U;
    hm.n_targets = 1U;
    hm.n_cells = 4U;
    hm.targets = &tgt;
    hm.cells = cells;
    tpp_trace_record_heatmap_frame(rec, "event6", &hm);

    tpp_contact_telemetry_t tel;
    memset(&tel, 0, sizeof(tel));
    tel.contact_id = 14;
    tel.flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    tel.sample_time_ns = 1500ULL;
    tel.major_mm = 9.4;
    tel.minor_mm = 6.8;
    tel.pressure = 0.612;
    tpp_trace_record_telemetry_applied(rec, 1550ULL, "event6", &tel, 1);

    tpp_event_batch_t batch;
    memset(&batch, 0, sizeof(batch));
    batch.count = 2U;
    batch.events[0].type = TPP_EVENT_BUTTON;
    batch.events[0].data.button.code = TPP_BTN_LEFT;
    batch.events[0].data.button.pressed = true;
    batch.events[1].type = TPP_EVENT_SCROLL_STOP;
    batch.events[1].data.scroll_stop.reason = TPP_SCROLL_STOP_CANCELLED;
    batch.events[1].data.scroll_stop.vertical = true;
    batch.events[1].data.scroll_stop.suppress_client_fling = true;
    tpp_trace_record_tpp_events(rec, 1600ULL, "event6", &batch);

    tpp_log_record_t log_rec;
    memset(&log_rec, 0, sizeof(log_rec));
    log_rec.t_ns = 0ULL; /* exercises fallback_t_ns */
    log_rec.level = TPP_LOG_DEBUG;
    log_rec.subsystem = TPP_LOG_SUBSYS_TAP;
    log_rec.kind = TPP_LOG_TAP_COMMITTED;
    log_rec.contact_id = 14;
    log_rec.data.tap_commit.commit_path = TPP_LOG_TAP_COMMIT_EARLY_RELEASE;
    log_rec.data.tap_commit.button_code = TPP_BTN_LEFT;
    log_rec.data.tap_commit.fingers = 1U;
    log_rec.data.tap_commit.verified = true;
    tpp_trace_record_log(rec, "event6", &log_rec, 1650ULL);

    tpp_trace_device_meta_t meta;
    memset(&meta, 0, sizeof(meta));
    meta.sysname = "event6";
    meta.name = "PIXA \"Quoted\" \\ Touchpad";
    meta.assist_driver = "pixart";
    meta.dev_info.width_mm = 111.4;
    meta.dev_info.height_mm = 73.0;
    meta.dev_info.is_clickpad = true;
    meta.dev_info.x_steps = 1337U;
    meta.dev_info.y_steps = 876U;
    meta.dev_info.firmware_deadband_mm = 0.4;
    tpp_config_default(&meta.config);
    meta.has_heatmap_geom = true;
    meta.heatmap_geom = hm.geom;

    str_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    TPP_REQUIRE(tpp_trace_dump_jsonl(
        rec, &meta, 1U, 1798711512000LL, 2000ULL, "thumb graze!", str_sink_write, &sink));
    TPP_REQUIRE(sink.data != NULL);

    /* Verify expected schema_version 1 lines and exact Rust-parity tpp_log.message. */
    TPP_CHECK(strstr(sink.data, "\"type\":\"session_meta\",\"schema_version\":1") != NULL);
    TPP_CHECK(strstr(sink.data, "\"x_steps\":1337,\"y_steps\":876") != NULL);
    TPP_CHECK(strstr(sink.data, "PIXA \\\"Quoted\\\" \\\\ Touchpad") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"evdev_frame\"") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"typing\"") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"physics_flags\",\"t_ns\":1200,\"bits\":1") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"focus_changed\"") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"vsync_tick\"") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"heatmap_frame\"") != NULL);
    TPP_CHECK(strstr(sink.data, "\"cells\":[0,12,-3,250]") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"telemetry_applied\"") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"tpp_events\"") != NULL);
    TPP_CHECK(strstr(sink.data, "\"suppress_client_fling\":true") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"tpp_log\",\"t_ns\":1650") != NULL);
    TPP_CHECK(strstr(sink.data, "\"message\":\"cid=14 tap_committed path=early_release ") != NULL);
    TPP_CHECK(strstr(sink.data, "verified=true") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"marker\",\"t_ns\":2000,\"event\":\"incident_dump\",\"note\":\"thumb graze\"") != NULL);
    str_sink_free(&sink);

    /* Write callback failure aborts cleanly with false. */
    str_sink_t fail_sink;
    memset(&fail_sink, 0, sizeof(fail_sink));
    fail_sink.fail_after = 1;
    TPP_CHECK(!tpp_trace_dump_jsonl(
        rec, &meta, 1U, 1798711512000LL, 2000ULL, NULL, str_sink_write, &fail_sink));
    str_sink_free(&fail_sink);

    tpp_trace_recorder_destroy(rec);
}

static void test_zero_timestamp_anchors_to_latest_t_ns(void) {
    /* 10 s rolling window. Advance latest_t_ns to 20 s, then push zero-timestamp
     * entries (from a caller without a live clock). With anchoring, they take
     * latest_t_ns (20 s) instead of 0, so they serialize at 20 s and are not
     * immediately evicted when an older head entry ages out. */
    tpp_trace_recorder_t *rec = tpp_trace_recorder_create(10ULL, TPP_TRACE_DEFAULT_MAX_BYTES);
    TPP_REQUIRE(rec != NULL);

    tpp_trace_record_typing(rec, 15000000000ULL);
    tpp_trace_record_typing(rec, 20000000000ULL);
    tpp_trace_record_focus_changed(rec, 0ULL);
    tpp_trace_record_vsync_tick(rec, 20016000000ULL, 0ULL);
    tpp_trace_record_typing(rec, 26000000000ULL); /* 15 s ages out; 20 s and anchored entries survive */

    tpp_trace_stats_t st;
    TPP_REQUIRE(tpp_trace_recorder_stats(rec, &st));
    TPP_CHECK(st.entry_count == 4U);
    TPP_CHECK(st.evicted_count == 1U);

    str_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    TPP_REQUIRE(tpp_trace_dump_jsonl(rec, NULL, 0U, 0LL, 26000000000ULL, NULL, str_sink_write, &sink));
    TPP_REQUIRE(sink.data != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"focus_changed\",\"t_ns\":20000000000") != NULL);
    TPP_CHECK(strstr(sink.data, "\"type\":\"vsync_tick\",\"present_ns\":20016000000,\"now_ns\":20000000000") != NULL);
    str_sink_free(&sink);

    /* Also verify an un-anchored t_ns == 0 entry at the head is NOT immediately evicted
     * after latest_t_ns > window_ns when the preceding entry was pushed at the same time
     * and evicted by a tight byte cap. */
    tpp_trace_recorder_t *rec2 = tpp_trace_recorder_create(10ULL, 1024U);
    TPP_REQUIRE(rec2 != NULL);
    tpp_trace_record_typing(rec2, 20000000000ULL);
    /* Push enough zero-timestamp entries to push the initial 20 s node off the front;
     * if zero-timestamp entries stay at 0, evict_old() drains down to 1 entry immediately. */
    for (int i = 0; i < 6; i++) {
        tpp_trace_record_focus_changed(rec2, 0ULL);
    }
    TPP_REQUIRE(tpp_trace_recorder_stats(rec2, &st));
    TPP_CHECK(st.entry_count >= 2U);

    tpp_trace_recorder_destroy(rec2);
    tpp_trace_recorder_destroy(rec);
}

static void test_parse_window_secs(void) {
    TPP_CHECK(tpp_trace_parse_window_secs(NULL) == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("") == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("   \t ") == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("0") == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("0000") == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("off") == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("FALSE") == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs(" none ") == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("1") == TPP_TRACE_DEFAULT_WINDOW_SECS);
    TPP_CHECK(tpp_trace_parse_window_secs("true") == TPP_TRACE_DEFAULT_WINDOW_SECS);
    TPP_CHECK(tpp_trace_parse_window_secs(" ON ") == TPP_TRACE_DEFAULT_WINDOW_SECS);
    TPP_CHECK(tpp_trace_parse_window_secs("5") == TPP_TRACE_MIN_WINDOW_SECS);
    TPP_CHECK(tpp_trace_parse_window_secs("000010") == 10ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("180") == 180ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("99999") == TPP_TRACE_MAX_WINDOW_SECS);
    TPP_CHECK(tpp_trace_parse_window_secs("99999999999999999999999999999") ==
              TPP_TRACE_MAX_WINDOW_SECS);
    TPP_CHECK(tpp_trace_parse_window_secs("+300") == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("-5") == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("10s") == 0ULL);
    TPP_CHECK(tpp_trace_parse_window_secs("bogus") == 0ULL);
}

int main(void) {
    TPP_RUN_TEST(test_sanitize_note_and_eviction);
    TPP_RUN_TEST(test_all_entry_types_jsonl_dump_and_failure);
    TPP_RUN_TEST(test_zero_timestamp_anchors_to_latest_t_ns);
    TPP_RUN_TEST(test_parse_window_secs);
    return tpp_test_finish();
}
