#include <math.h>
#include <string.h>

#include "pixart_protocol.h"
#include "tpp_test.h"


static void test_pixart_frame_codec_and_hid_uevent_parsing(void) {
    /* 1. Report 0x42/0x43 register encoding and Part ID validation. */
    uint8_t pkt[TPP_PIXART_REG_REPORT_LEN];
    tpp_pixart_encode_reg_write(TPP_PIXART_REPORT_HW_REG, 0x06, 0x09, 0x05, pkt);
    TPP_CHECK_EQ_U64(pkt[0], 0x42U);
    TPP_CHECK_EQ_U64(pkt[1], 0x09U);
    TPP_CHECK_EQ_U64(pkt[2], 0x06U);
    TPP_CHECK_EQ_U64(pkt[3], 0x05U);

    tpp_pixart_encode_reg_read_cmd(TPP_PIXART_REPORT_USER_REG, 0x00, 0x6E, pkt);
    TPP_CHECK_EQ_U64(pkt[0], 0x43U);
    TPP_CHECK_EQ_U64(pkt[1], 0x6EU);
    TPP_CHECK_EQ_U64(pkt[2], 0x10U);
    TPP_CHECK_EQ_U64(pkt[3], 0x00U);

    TPP_CHECK_EQ_U64(tpp_pixart_decode_u16_le(0x74U, 0x02U), 0x0274U);
    TPP_CHECK(tpp_pixart_is_supported_part(0x0274U, 19U, 29U));
    TPP_CHECK(!tpp_pixart_is_supported_part(0x0275U, 19U, 29U));
    TPP_CHECK(!tpp_pixart_is_supported_part(0x0274U, 0U, 29U));
    TPP_CHECK(!tpp_pixart_is_supported_part(0x0274U, 100U, 100U));
    TPP_CHECK(!tpp_pixart_is_supported_part(0x0274U, 1U, 1024U));
    TPP_CHECK(!tpp_pixart_is_supported_part(0x0274U, 256U, 1U));

    /* 2. Little-endian signed int16_t SRAM unpack + zero-fill of unread trailing rows. */
    uint8_t raw[6] = { 0xE8U, 0x03U, 0xD8U, 0xFFU, 0x00U, 0x08U }; /* 1000, -40, 2048 */
    int16_t cells[8];
    for (int i = 0; i < 8; i++) cells[i] = 12345;
    uint32_t decoded = 0U;
    TPP_CHECK_EQ_U64(tpp_pixart_unpack_sram(raw, sizeof(raw), 2U, 4U, cells, &decoded), 8U);
    TPP_CHECK_EQ_U64(decoded, 3U);
    TPP_CHECK_EQ_I64(cells[0], 1000);
    TPP_CHECK_EQ_I64(cells[1], -40);
    TPP_CHECK_EQ_I64(cells[2], 2048);
    for (int i = 3; i < 8; i++) {
        TPP_CHECK_EQ_I64(cells[i], 0);
    }

    /* 3. HID_ID uevent parsing (matches Framework 13 PIXA3854 and rejects malformed/other). */
    const char *fw13_uevent =
        "DRIVER=hid-multitouch\n"
        "HID_ID=0018:0000093A:00000274\n"
        "HID_NAME=PIXA3854:00 093A:0274\n";
    uint32_t bus = 0U, vid = 0U, pid = 0U;
    TPP_CHECK(tpp_pixart_parse_hid_uevent(fw13_uevent, &bus, &vid, &pid));
    TPP_CHECK_EQ_U64(bus, 0x0018U);
    TPP_CHECK_EQ_U64(vid, TPP_PIXART_VID);
    TPP_CHECK_EQ_U64(pid, TPP_PIXART_PID_PJP274);

    TPP_CHECK(!tpp_pixart_parse_hid_uevent("DRIVER=hid-generic\nHID_NAME=foo\n", &bus, &vid, &pid));
    TPP_CHECK(!tpp_pixart_parse_hid_uevent("HID_ID=0018:ZZZZ:0274\n", &bus, &vid, &pid));
}

static void test_pixart_read_planner_dedup_deadlines_and_partial_rows(void) {
    tpp_heatmap_geometry_t geom = {
        .rows = 19,
        .cols = 29,
        .width_mm = 111.42,
        .height_mm = 73.0,
        .origin_top_left = true,
    };
    tpp_assist_options_t opts;
    TPP_REQUIRE(tpp_assist_options_default(&opts, sizeof(opts)));

    tpp_assist_timing_t timing;
    tpp_assist_timing_init(&timing, &opts.timing, TPP_PIXART_DEFAULT_EST_NS);
    for (int i = 0; i < 5; i++) {
        tpp_assist_timing_observe_ok(&timing, TPP_MS(100 + i * 100), TPP_MS(50));
    }

    /* 1. Upper-pad contact (y = 66 mm -> row 1 + margin 3 = 5 rows = 290B -> 2 chunks = 512B = 8 complete rows). */
    tpp_telemetry_demand_t demand;
    memset(&demand, 0, sizeof(demand));
    demand.count = 2;
    demand.targets[0].contact_id = 10;
    demand.targets[0].x_mm = 50.0;
    demand.targets[0].y_mm = 66.0;
    demand.targets[0].deadline_ns = TPP_MS(1000);
    demand.targets[1].contact_id = 11;
    demand.targets[1].x_mm = 60.0;
    demand.targets[1].y_mm = 10.0; /* Bottom edge, but already fulfilled */
    demand.targets[1].deadline_ns = TPP_MS(1000);

    int32_t fulfilled[1] = { 11 };
    tpp_pixart_read_plan_t plan;
    tpp_pixart_plan_read(&demand, fulfilled, 1, &timing, TPP_MS(600), &geom, &opts, &plan);
    TPP_CHECK(plan.should_read);
    TPP_CHECK(!plan.is_reprobe);
    TPP_CHECK_EQ_U64(plan.reprobe_elapsed_ns, 0ULL);
    TPP_CHECK_EQ_U64(plan.n_targets, 1U);
    TPP_CHECK_EQ_I64(plan.targets[0].contact_id, 10);
    TPP_CHECK_EQ_U64(plan.rows_read, 8U);
    TPP_CHECK_EQ_U64(plan.n_chunks, 2U);
    TPP_CHECK_EQ_U64(plan.total_bytes, 512U);

    /* 2. Bottom-edge palm reads all 5 chunks (1102 bytes). */
    tpp_pixart_plan_read(&demand, NULL, 0, &timing, TPP_MS(600), &geom, &opts, &plan);
    TPP_CHECK(plan.should_read);
    TPP_CHECK(!plan.is_reprobe);
    TPP_CHECK_EQ_U64(plan.n_targets, 2U);
    TPP_CHECK_EQ_U64(plan.rows_read, 19U);
    TPP_CHECK_EQ_U64(plan.n_chunks, 5U);
    TPP_CHECK_EQ_U64(plan.total_bytes, 1102U);

    /* 3. Disabling allow_partial_reads forces all 5 chunks even for upper-pad targets. */
    tpp_assist_options_t full_opts = opts;
    full_opts.allow_partial_reads = false;
    tpp_pixart_plan_read(&demand, fulfilled, 1, &timing, TPP_MS(600), &geom, &full_opts, &plan);
    TPP_CHECK(plan.should_read);
    TPP_CHECK_EQ_U64(plan.rows_read, 19U);
    TPP_CHECK_EQ_U64(plan.n_chunks, 5U);
    TPP_CHECK_EQ_U64(plan.total_bytes, 1102U);

    /* 4. Tight deadline (< observed_min_ns = 50 ms) skips launching right after recent read,
     *    then launches as a periodic re-probe once reprobe_interval_ns (5000 ms) has elapsed.
     */
    demand.count = 1;
    demand.targets[0].deadline_ns = TPP_MS(540);
    tpp_pixart_plan_read(&demand, NULL, 0, &timing, TPP_MS(510), &geom, &opts, &plan);
    TPP_CHECK(!plan.should_read);
    TPP_CHECK(!plan.is_reprobe);
    TPP_CHECK_EQ_U64(plan.n_targets, 0U);

    demand.targets[0].deadline_ns = TPP_MS(5530);
    tpp_pixart_plan_read(&demand, NULL, 0, &timing, TPP_MS(5500), &geom, &opts, &plan);
    TPP_CHECK(plan.should_read);
    TPP_CHECK(plan.is_reprobe);
    TPP_CHECK_EQ_U64(plan.reprobe_elapsed_ns, TPP_MS(5000));

    /* 5. Invalid geometry (non-positive / NaN height, oversized grid) produces no read plan. */
    demand.targets[0].deadline_ns = TPP_MS(1000);
    tpp_heatmap_geometry_t bad_geom = geom;
    bad_geom.height_mm = 0.0;
    tpp_pixart_plan_read(&demand, NULL, 0, &timing, TPP_MS(600), &bad_geom, &opts, &plan);
    TPP_CHECK(!plan.should_read);
    bad_geom = geom;
    bad_geom.height_mm = NAN;
    tpp_pixart_plan_read(&demand, NULL, 0, &timing, TPP_MS(600), &bad_geom, &opts, &plan);
    TPP_CHECK(!plan.should_read);
    bad_geom = geom;
    bad_geom.rows = 64U;
    bad_geom.cols = 64U;
    tpp_pixart_plan_read(&demand, NULL, 0, &timing, TPP_MS(600), &bad_geom, &opts, &plan);
    TPP_CHECK(!plan.should_read);

    /* 6. Non-finite target coordinates are skipped instead of triggering I2C reads. */
    demand.count = 2;
    demand.targets[0].contact_id = 20;
    demand.targets[0].x_mm = NAN;
    demand.targets[0].y_mm = 40.0;
    demand.targets[0].deadline_ns = TPP_MS(1000);
    demand.targets[1].contact_id = 21;
    demand.targets[1].x_mm = 50.0;
    demand.targets[1].y_mm = INFINITY;
    demand.targets[1].deadline_ns = TPP_MS(1000);
    tpp_pixart_plan_read(&demand, NULL, 0, &timing, TPP_MS(600), &geom, &opts, &plan);
    TPP_CHECK(!plan.should_read);
    TPP_CHECK_EQ_U64(plan.n_targets, 0U);

    demand.targets[1].y_mm = 66.0; /* Make target 21 valid */
    tpp_pixart_plan_read(&demand, NULL, 0, &timing, TPP_MS(600), &geom, &opts, &plan);
    TPP_CHECK(plan.should_read);
    TPP_CHECK_EQ_U64(plan.n_targets, 1U);
    TPP_CHECK_EQ_I64(plan.targets[0].contact_id, 21);
}

static void test_pixart_frame_plausibility_guard(void) {
    const uint32_t total_cells = 19U * 29U; /* 551 */
    const uint32_t partial_cells = 128U;    /* 1 chunk = 4.4 rows */
    int16_t cells[19U * 29U];
    memset(cells, 0, sizeof(cells));

    /* 1. Wide top-edge palm in a 4-row partial burst (100/128 active) passes because active
     *    fraction is measured against full-pad total_cells (100/551 = 18.1% <= 75%).
     */
    for (uint32_t i = 0U; i < 100U; i++) {
        cells[i] = 250;
    }
    TPP_CHECK(tpp_pixart_frame_is_plausible(cells, partial_cells, total_cells));

    /* 2. Single out-of-range spike outside [-4000, 6000] fails. */
    cells[10] = 6001;
    TPP_CHECK(!tpp_pixart_frame_is_plausible(cells, partial_cells, total_cells));
    cells[10] = -4001;
    TPP_CHECK(!tpp_pixart_frame_is_plausible(cells, partial_cells, total_cells));
    cells[10] = 250;

    /* 3. > 10% deep-negative (< -120) in a partial burst (13/128 = 10.2%) fails. */
    memset(cells, 0, sizeof(cells));
    for (uint32_t i = 0U; i < 13U; i++) {
        cells[i] = -150;
    }
    TPP_CHECK(!tpp_pixart_frame_is_plausible(cells, partial_cells, total_cells));

    /* 4. > 75% full-pad active flood (420/551 = 76.2%) fails. */
    memset(cells, 0, sizeof(cells));
    for (uint32_t i = 0U; i < 420U; i++) {
        cells[i] = 120;
    }
    TPP_CHECK(!tpp_pixart_frame_is_plausible(cells, total_cells, total_cells));

    /* 5. Degenerate arguments fail cleanly. */
    TPP_CHECK(!tpp_pixart_frame_is_plausible(NULL, partial_cells, total_cells));
    TPP_CHECK(!tpp_pixart_frame_is_plausible(cells, 0U, total_cells));
    TPP_CHECK(!tpp_pixart_frame_is_plausible(cells, total_cells + 1U, total_cells));
}

static void test_pixart_read_ok_log_level_promotion(void) {
    /* Idle reprobe (0 targets) and fully matched reads stay at TRACE. */
    TPP_CHECK_EQ_U64(tpp_pixart_read_ok_log_level(0U, 0U), TPP_LOG_TRACE);
    TPP_CHECK_EQ_U64(tpp_pixart_read_ok_log_level(1U, 1U), TPP_LOG_TRACE);
    TPP_CHECK_EQ_U64(tpp_pixart_read_ok_log_level(2U, 2U), TPP_LOG_TRACE);
    /* Zero-match and partial-match reads promote to DEBUG. */
    TPP_CHECK_EQ_U64(tpp_pixart_read_ok_log_level(1U, 0U), TPP_LOG_DEBUG);
    TPP_CHECK_EQ_U64(tpp_pixart_read_ok_log_level(2U, 0U), TPP_LOG_DEBUG);
    TPP_CHECK_EQ_U64(tpp_pixart_read_ok_log_level(2U, 1U), TPP_LOG_DEBUG);
}

static void encode_sram_cell_le(uint8_t *raw, uint32_t idx, int16_t val) {
    uint16_t u = (uint16_t)val;
    raw[2U * idx] = (uint8_t)(u & 0xFFU);
    raw[2U * idx + 1U] = (uint8_t)(u >> 8);
}

static void test_pixart_blob_match_counting_and_debug_promotion(void) {
    tpp_heatmap_geometry_t geom = {
        .rows = 19,
        .cols = 29,
        .width_mm = 111.42,
        .height_mm = 73.0,
        .origin_top_left = true,
    };
    tpp_heatmap_params_t params;
    tpp_heatmap_params_default(&params);

    uint8_t raw[19U * 29U * 2U];
    int16_t cells[TPP_HEATMAP_MAX_CELLS];
    tpp_heatmap_blob_t blobs[TPP_HEATMAP_MAX_BLOBS];
    tpp_contact_telemetry_t items[TPP_MAX_CONTACTS];
    uint32_t decoded = 0U;

    tpp_telemetry_target_t targets[2];
    memset(targets, 0, sizeof(targets));
    /* Row 4, col 8 -> x ~ 32.7 mm, y ~ 55.7 mm. */
    targets[0].contact_id = 101;
    targets[0].x_mm = 32.7;
    targets[0].y_mm = 55.7;
    /* Row 12, col 20 -> x ~ 78.8 mm, y ~ 25.0 mm. */
    targets[1].contact_id = 102;
    targets[1].x_mm = 78.8;
    targets[1].y_mm = 25.0;

    /* 1. Blank heatmap + 1 target: 3x3 fallback emits 1 pressure-only item, 0 blob matches -> DEBUG. */
    memset(raw, 0, sizeof(raw));
    TPP_REQUIRE(tpp_pixart_unpack_sram(raw, sizeof(raw), geom.rows, geom.cols, cells, &decoded) == 551U);
    int n_blobs = tpp_heatmap_segment(cells, &geom, &params, blobs, TPP_HEATMAP_MAX_BLOBS);
    int n_items = tpp_heatmap_match_targets(cells, &geom, &params, blobs, n_blobs,
                                            targets, 1, TPP_MS(100), items, TPP_MAX_CONTACTS);
    TPP_CHECK_EQ_I64(n_blobs, 0);
    TPP_CHECK_EQ_I64(n_items, 1);
    TPP_CHECK_EQ_U64(items[0].flags, TPP_CONTACT_HAS_PRESSURE);
    uint32_t matched = tpp_pixart_count_blob_matches(items, n_items);
    TPP_CHECK_EQ_U64(matched, 0U);
    TPP_CHECK_EQ_U64(tpp_pixart_read_ok_log_level(1U, matched), TPP_LOG_DEBUG);

    /* 2. 1 real finger blob + 1 faint sub-threshold graze (40 < 70): 2 items, 1 match -> DEBUG. */
    encode_sram_cell_le(raw, 4U * 29U + 8U, 1900);
    encode_sram_cell_le(raw, 12U * 29U + 20U, 40);
    TPP_REQUIRE(tpp_pixart_unpack_sram(raw, sizeof(raw), geom.rows, geom.cols, cells, &decoded) == 551U);
    n_blobs = tpp_heatmap_segment(cells, &geom, &params, blobs, TPP_HEATMAP_MAX_BLOBS);
    n_items = tpp_heatmap_match_targets(cells, &geom, &params, blobs, n_blobs,
                                        targets, 2, TPP_MS(200), items, TPP_MAX_CONTACTS);
    TPP_CHECK_EQ_I64(n_blobs, 1);
    TPP_CHECK_EQ_I64(n_items, 2);
    matched = tpp_pixart_count_blob_matches(items, n_items);
    TPP_CHECK_EQ_U64(matched, 1U);
    TPP_CHECK_EQ_U64(tpp_pixart_read_ok_log_level(2U, matched), TPP_LOG_DEBUG);

    /* 3. 2 matched blobs: 2 items, 2 matches -> TRACE. */
    encode_sram_cell_le(raw, 12U * 29U + 20U, 1850);
    TPP_REQUIRE(tpp_pixart_unpack_sram(raw, sizeof(raw), geom.rows, geom.cols, cells, &decoded) == 551U);
    n_blobs = tpp_heatmap_segment(cells, &geom, &params, blobs, TPP_HEATMAP_MAX_BLOBS);
    n_items = tpp_heatmap_match_targets(cells, &geom, &params, blobs, n_blobs,
                                        targets, 2, TPP_MS(300), items, TPP_MAX_CONTACTS);
    TPP_CHECK_EQ_I64(n_blobs, 2);
    TPP_CHECK_EQ_I64(n_items, 2);
    matched = tpp_pixart_count_blob_matches(items, n_items);
    TPP_CHECK_EQ_U64(matched, 2U);
    TPP_CHECK_EQ_U64(tpp_pixart_read_ok_log_level(2U, matched), TPP_LOG_TRACE);
}

int main(void) {
    TPP_RUN_TEST(test_pixart_frame_codec_and_hid_uevent_parsing);
    TPP_RUN_TEST(test_pixart_read_planner_dedup_deadlines_and_partial_rows);
    TPP_RUN_TEST(test_pixart_frame_plausibility_guard);
    TPP_RUN_TEST(test_pixart_read_ok_log_level_promotion);
    TPP_RUN_TEST(test_pixart_blob_match_counting_and_debug_promotion);
    return tpp_test_finish();
}
