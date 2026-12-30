#include <math.h>
#include <string.h>

#include "touchpadphysics-heatmap.h"
#include "tpp_test.h"

static void add_gaussian_ellipse(int16_t *cells,
                                 const tpp_heatmap_geometry_t *geom,
                                 double cx_mm,
                                 double cy_mm,
                                 double peak,
                                 double sig_x_mm,
                                 double sig_y_mm) {
    double pitch_x = geom->width_mm / (double)geom->cols;
    double pitch_y = geom->height_mm / (double)geom->rows;
    for (uint32_t r = 0; r < geom->rows; r++) {
        double from_top = ((double)r + 0.5) * pitch_y;
        double y = geom->origin_top_left ? (geom->height_mm - from_top) : from_top;
        for (uint32_t c = 0; c < geom->cols; c++) {
            double x = ((double)c + 0.5) * pitch_x;
            double dx = (x - cx_mm) / sig_x_mm;
            double dy = (y - cy_mm) / sig_y_mm;
            double v = peak * exp(-0.5 * (dx * dx + dy * dy));
            double sum = (double)cells[r * geom->cols + c] + v;
            if (sum > 30000.0) sum = 30000.0;
            cells[r * geom->cols + c] = (int16_t)llround(sum);
        }
    }
}

static void test_watershed_separates_adjacent_fingers_and_merges_palm_ridge(void) {
    tpp_heatmap_geometry_t geom = {
        .rows = 19,
        .cols = 29,
        .width_mm = 111.42,
        .height_mm = 73.0,
        .origin_top_left = true,
    };
    tpp_heatmap_params_t params;
    tpp_heatmap_params_default(&params);
    TPP_CHECK(tpp_heatmap_params_validate(&params));

    /* 1. Two adjacent fingertips 18 mm apart stay separate (~14-16 mm major each). */
    int16_t cells[19 * 29];
    memset(cells, 0, sizeof(cells));
    add_gaussian_ellipse(cells, &geom, 45.0, 40.0, 2000.0, 3.6, 3.3);
    add_gaussian_ellipse(cells, &geom, 63.0, 40.0, 1950.0, 3.6, 3.3);

    tpp_heatmap_blob_t blobs[8];
    int n = tpp_heatmap_segment(cells, &geom, &params, blobs, 8);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(blobs[0].major_mm >= 12.0 && blobs[0].major_mm <= 18.0);
    TPP_CHECK(blobs[1].major_mm >= 12.0 && blobs[1].major_mm <= 18.0);
    TPP_CHECK(blobs[0].minor_mm >= 10.0 && blobs[0].minor_mm <= 16.0);
    TPP_CHECK(blobs[0].peak >= 1800.0);

    /* 2. Broad palm ridge with high saddle merges into one large blob (> 25 mm). */
    memset(cells, 0, sizeof(cells));
    add_gaussian_ellipse(cells, &geom, 45.0, 25.0, 1600.0, 8.0, 5.0);
    add_gaussian_ellipse(cells, &geom, 58.0, 25.0, 1550.0, 8.0, 5.0);
    n = tpp_heatmap_segment(cells, &geom, &params, blobs, 8);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(blobs[0].major_mm >= 25.0);
    TPP_CHECK(fabs(blobs[0].orientation_rad) < 0.25); /* Horizontal ridge near 0 rad */
}

static void test_heatmap_matching_top_left_origin_and_faint_graze(void) {
    tpp_heatmap_geometry_t geom = {
        .rows = 19,
        .cols = 29,
        .width_mm = 111.42,
        .height_mm = 73.0,
        .origin_top_left = true,
    };
    tpp_heatmap_params_t params;
    tpp_heatmap_params_default(&params);

    /* Place a blob near row 1 (top edge -> y_mm ~ 67 mm in bottom-left coordinates). */
    int16_t cells[19 * 29];
    memset(cells, 0, sizeof(cells));
    double top_y_mm = geom.height_mm - 5.8;
    add_gaussian_ellipse(cells, &geom, 30.0, top_y_mm, 1900.0, 3.5, 3.5);

    /* Add a faint sub-threshold graze near (90, 20) with peak 55 (< 70 threshold). */
    add_gaussian_ellipse(cells, &geom, 90.0, 20.0, 55.0, 4.0, 4.0);

    tpp_heatmap_blob_t blobs[8];
    int n_blobs = tpp_heatmap_segment(cells, &geom, &params, blobs, 8);
    TPP_REQUIRE(n_blobs == 1);
    TPP_CHECK_NEAR(blobs[0].centroid_x_mm, 30.0, 2.5);
    TPP_CHECK_NEAR(blobs[0].centroid_y_mm, top_y_mm, 2.5);

    tpp_telemetry_target_t targets[3];
    memset(targets, 0, sizeof(targets));
    targets[0].contact_id = 10;
    targets[0].x_mm = 30.0;
    targets[0].y_mm = top_y_mm; /* Matches top-edge blob */
    targets[1].contact_id = 11;
    targets[1].x_mm = 30.0;
    targets[1].y_mm = 5.8;      /* Opposite bottom edge: must NOT match row 1 blob */
    targets[2].contact_id = 12;
    targets[2].x_mm = 90.0;
    targets[2].y_mm = 20.0;     /* Faint sub-threshold graze */

    tpp_contact_telemetry_t out[4];
    int n_out = tpp_heatmap_match_targets(cells, &geom, &params, blobs, n_blobs,
                                          targets, 3, 12345ULL, out, 4);
    TPP_REQUIRE(n_out == 3);

    TPP_CHECK_EQ_I64(out[0].contact_id, 10);
    TPP_CHECK((out[0].flags & TPP_CONTACT_HAS_ELLIPSE) != 0U);
    TPP_CHECK((out[0].flags & TPP_CONTACT_HAS_PRESSURE) != 0U);
    TPP_CHECK(out[0].pressure > 0.8);

    TPP_CHECK_EQ_I64(out[1].contact_id, 11);
    TPP_CHECK((out[1].flags & TPP_CONTACT_HAS_ELLIPSE) == 0U);
    TPP_CHECK((out[1].flags & TPP_CONTACT_HAS_PRESSURE) != 0U);
    TPP_CHECK_NEAR(out[1].pressure, 0.0, 1e-6);

    TPP_CHECK_EQ_I64(out[2].contact_id, 12);
    TPP_CHECK((out[2].flags & TPP_CONTACT_HAS_ELLIPSE) == 0U);
    TPP_CHECK((out[2].flags & TPP_CONTACT_HAS_PRESSURE) != 0U);
    TPP_CHECK(out[2].pressure > 0.01 && out[2].pressure < 0.05);
}

static void test_geometry_validation_top_k_orientation_and_match_guards(void) {
    /* 1. Geometry validation checks bounds, overflow, and finiteness. */
    tpp_heatmap_geometry_t valid_geom = {
        .rows = 19,
        .cols = 29,
        .width_mm = 111.42,
        .height_mm = 73.0,
        .origin_top_left = true,
    };
    TPP_CHECK(!tpp_heatmap_geometry_validate(NULL));
    TPP_CHECK(tpp_heatmap_geometry_validate(&valid_geom));

    tpp_heatmap_geometry_t bad = valid_geom;
    bad.rows = 0;
    TPP_CHECK(!tpp_heatmap_geometry_validate(&bad));
    bad = valid_geom;
    bad.cols = 0;
    TPP_CHECK(!tpp_heatmap_geometry_validate(&bad));
    bad = valid_geom;
    bad.rows = 64;
    bad.cols = 64; /* 4096 > TPP_HEATMAP_MAX_CELLS */
    TPP_CHECK(!tpp_heatmap_geometry_validate(&bad));
    bad = valid_geom;
    bad.rows = UINT32_MAX;
    bad.cols = 2; /* 32-bit product would wrap without uint64_t check */
    TPP_CHECK(!tpp_heatmap_geometry_validate(&bad));
    bad = valid_geom;
    bad.width_mm = 0.0;
    TPP_CHECK(!tpp_heatmap_geometry_validate(&bad));
    bad = valid_geom;
    bad.height_mm = NAN;
    TPP_CHECK(!tpp_heatmap_geometry_validate(&bad));

    /* 2. More than TPP_HEATMAP_MAX_BLOBS peaks: top-K selects by strength, not scan order. */
    int16_t cells[19 * 29];
    memset(cells, 0, sizeof(cells));
    int weak_count = 0;
    for (int r = 0; r < 10; r += 2) {
        for (int c = 0; c < 20; c += 2) {
            cells[r * 29 + c] = 200; /* 50 isolated weak peaks in top half */
            weak_count++;
        }
    }
    TPP_REQUIRE(weak_count > TPP_HEATMAP_MAX_BLOBS);
    cells[17 * 29 + 25] = 2000; /* Strong finger in bottom-right corner */

    tpp_heatmap_blob_t blobs[8];
    int n_blobs = tpp_heatmap_segment(cells, &valid_geom, NULL, blobs, 8);
    TPP_REQUIRE(n_blobs == 8);
    TPP_CHECK_NEAR(blobs[0].peak, 2000.0, 1e-6);
    TPP_CHECK_NEAR(blobs[1].peak, 200.0, 1e-6);

    /* 3. Vertical 1x3 bars and Gaussian stay strictly within (-pi/2, pi/2] (never -pi/2). */
    const double half_pi = 1.57079632679489661923;
    for (int c = 0; c < 29; c++) {
        memset(cells, 0, sizeof(cells));
        cells[6 * 29 + c] = 500;
        cells[7 * 29 + c] = 2000;
        cells[8 * 29 + c] = 1000;
        int n = tpp_heatmap_segment(cells, &valid_geom, NULL, blobs, 4);
        TPP_REQUIRE(n == 1);
        TPP_CHECK(blobs[0].orientation_rad > -half_pi);
        TPP_CHECK(blobs[0].orientation_rad <= half_pi);
        TPP_CHECK_NEAR(blobs[0].orientation_rad, half_pi, 1e-6);
    }

    memset(cells, 0, sizeof(cells));
    add_gaussian_ellipse(cells, &valid_geom, 55.0, 36.0, 2000.0, 3.0, 7.0);
    n_blobs = tpp_heatmap_segment(cells, &valid_geom, NULL, blobs, 4);
    TPP_REQUIRE(n_blobs == 1);
    TPP_CHECK(blobs[0].orientation_rad > -half_pi && blobs[0].orientation_rad <= half_pi);

    /* 4. Large flat plateau merges cleanly via memoized steepest-ascent climb. */
    memset(cells, 0, sizeof(cells));
    for (int r = 4; r < 12; r++) {
        for (int c = 6; c < 16; c++) {
            cells[r * 29 + c] = 500;
        }
    }
    n_blobs = tpp_heatmap_segment(cells, &valid_geom, NULL, blobs, 4);
    TPP_REQUIRE(n_blobs == 1);
    TPP_CHECK_EQ_U64(blobs[0].cell_count, 80);
    TPP_CHECK_NEAR(blobs[0].peak, 500.0, 1e-6);

    /* 5. Match target guards: non-finite skip, huge-coord clamp, cells==NULL skip, tie-break. */
    tpp_heatmap_blob_t tie_blobs[2];
    memset(tie_blobs, 0, sizeof(tie_blobs));
    tie_blobs[0].centroid_x_mm = 40.0;
    tie_blobs[0].centroid_y_mm = 30.0;
    tie_blobs[0].major_mm = 14.0;
    tie_blobs[0].minor_mm = 12.0;
    tie_blobs[0].peak = 1900.0; /* Higher peak (earlier) */
    tie_blobs[1].centroid_x_mm = 60.0;
    tie_blobs[1].centroid_y_mm = 30.0;
    tie_blobs[1].major_mm = 26.0;
    tie_blobs[1].minor_mm = 18.0;
    tie_blobs[1].peak = 950.0;  /* Lower peak (later) */

    tpp_telemetry_target_t targets[4];
    memset(targets, 0, sizeof(targets));
    targets[0].contact_id = 1;
    targets[0].x_mm = NAN;
    targets[0].y_mm = 30.0;     /* Non-finite: skipped */
    targets[1].contact_id = 2;
    targets[1].x_mm = 1e15;
    targets[1].y_mm = -1e15;    /* Huge finite: clamps safely when cells != NULL */
    targets[2].contact_id = 3;
    targets[2].x_mm = 50.0;
    targets[2].y_mm = 30.0;     /* Equidistant (10 mm) from both blobs: stronger blob 0 wins */
    targets[3].contact_id = 4;
    targets[3].x_mm = 5.0;
    targets[3].y_mm = 5.0;      /* Unmatched: skipped when cells == NULL */

    memset(cells, 0, sizeof(cells));
    cells[18 * 29 + 28] = 190; /* Bottom-right corner for clamped (1e15, -1e15) lookup */
    tpp_contact_telemetry_t out[4];
    int n_out = tpp_heatmap_match_targets(cells, &valid_geom, NULL, tie_blobs, 2,
                                          targets, 3, 999ULL, out, 4);
    TPP_REQUIRE(n_out == 2);
    TPP_CHECK_EQ_I64(out[0].contact_id, 2);
    TPP_CHECK_EQ_U64(out[0].flags, TPP_CONTACT_HAS_PRESSURE);
    TPP_CHECK_NEAR(out[0].pressure, 190.0 / 1900.0, 1e-6);

    TPP_CHECK_EQ_I64(out[1].contact_id, 3);
    TPP_CHECK_NEAR(out[1].major_mm, 14.0, 1e-6);
    TPP_CHECK_NEAR(out[1].pressure, 1.0, 1e-6);

    /* With cells == NULL, unmatched targets (and NaN) do not emit flags == 0 items. */
    tpp_telemetry_target_t null_targets[2] = { targets[3], targets[2] };
    n_out = tpp_heatmap_match_targets(NULL, &valid_geom, NULL, tie_blobs, 2,
                                      null_targets, 2, 1000ULL, out, 1);
    TPP_REQUIRE(n_out == 1);
    TPP_CHECK_EQ_I64(out[0].contact_id, 3);
    TPP_CHECK((out[0].flags & TPP_CONTACT_HAS_ELLIPSE) != 0U);
}

int main(void) {
    TPP_RUN_TEST(test_watershed_separates_adjacent_fingers_and_merges_palm_ridge);
    TPP_RUN_TEST(test_heatmap_matching_top_left_origin_and_faint_graze);
    TPP_RUN_TEST(test_geometry_validation_top_k_orientation_and_match_guards);
    return tpp_test_finish();
}
