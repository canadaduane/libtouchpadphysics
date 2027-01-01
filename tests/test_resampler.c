/* Unit tests for src/resampler.c VSync lookback resampling, ring-buffer recovery,
 * max_out preservation, and zero/same-timestamp transition handling.
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "resampler_internal.h"
#include "tpp_test.h"


static const tpp_contact_t *find_contact_by_id(const tpp_resampled_frame_t *frame, int32_t id) {
    for (int i = 0; i < frame->n_contacts; i++) {
        if (frame->contacts[i].id == id) {
            return &frame->contacts[i];
        }
    }
    return NULL;
}

static void test_sample_time_lead_ema_and_guards(void) {
    tpp_resampler_t resampler;

    /* lookback_ns == 0 falls back to TPP_DEFAULT_LOOKBACK_NS. */
    tpp_resampler_init(&resampler, 0);
    uint64_t t_default = tpp_resampler_update_sample_time(&resampler, TPP_MS(100), TPP_MS(96), true);
    TPP_CHECK_EQ_U64(t_default, TPP_MS(100) - TPP_MS(4) - TPP_DEFAULT_LOOKBACK_NS);

    /* Excessive lookback_ns clamps to TPP_MAX_LOOKBACK_NS so uint64 addition cannot overflow. */
    tpp_resampler_init(&resampler, UINT64_MAX);
    uint64_t t_capped = tpp_resampler_update_sample_time(&resampler, TPP_MS(200), TPP_MS(196), true);
    TPP_CHECK_EQ_U64(t_capped, TPP_MS(200) - TPP_MS(4) - TPP_MAX_LOOKBACK_NS);

    const uint64_t lookback = TPP_MS(8);
    tpp_resampler_init(&resampler, lookback);

    /* Initial call captures vsync lead regardless of idle state. */
    uint64_t t0 = tpp_resampler_update_sample_time(&resampler, TPP_MS(100), TPP_MS(96), false);
    TPP_CHECK_EQ_U64(t0, TPP_MS(88));

    /* Active touch freezes the tracked lead against both higher and lower probes. */
    uint64_t t_active_hi = tpp_resampler_update_sample_time(&resampler, TPP_MS(200), TPP_MS(185), false);
    TPP_CHECK_EQ_U64(t_active_hi, TPP_MS(188));
    uint64_t t_active_lo = tpp_resampler_update_sample_time(&resampler, TPP_MS(300), TPP_MS(299), false);
    TPP_CHECK_EQ_U64(t_active_lo, TPP_MS(288));

    /* Idle upward jump updates lead immediately. */
    uint64_t t_jump = tpp_resampler_update_sample_time(&resampler, TPP_MS(400), TPP_MS(388), true);
    TPP_CHECK_EQ_U64(t_jump, TPP_MS(380));

    /* Excessive lead clamps at 25 ms. */
    uint64_t t_clamp = tpp_resampler_update_sample_time(&resampler, TPP_MS(500), TPP_MS(450), true);
    TPP_CHECK_EQ_U64(t_clamp, TPP_MS(500) - TPP_MS(25) - lookback);

    /* Idle smaller lead decays monotonically toward the target without stepping instantly. */
    uint64_t prev_lead = TPP_MS(25);
    const uint64_t target_lead = TPP_MS(5);
    for (int i = 0; i < 60; i++) {
        uint64_t vsync = TPP_MS(600) + (uint64_t)i * TPP_MS(16);
        uint64_t now = vsync - target_lead;
        uint64_t t_sample = tpp_resampler_update_sample_time(&resampler, vsync, now, true);
        uint64_t lead = vsync - lookback - t_sample;
        if (i == 0) {
            TPP_CHECK(lead < prev_lead);
            TPP_CHECK(lead > target_lead);
        } else {
            TPP_CHECK(lead <= prev_lead);
            TPP_CHECK(lead >= target_lead);
        }
        prev_lead = lead;
    }
    TPP_CHECK(prev_lead < TPP_MS(7));

    /* Underflow guard clamps t_sample to 0 when vsync_ns < vsync_lead_ns + lookback_ns. */
    uint64_t t_underflow = tpp_resampler_update_sample_time(&resampler, TPP_MS(10), TPP_MS(10), false);
    TPP_CHECK_EQ_U64(t_underflow, 0ULL);

    tpp_resampler_init(&resampler, lookback);
    uint64_t t_small_vsync = tpp_resampler_update_sample_time(&resampler, TPP_MS(2), 0ULL, true);
    TPP_CHECK_EQ_U64(t_small_vsync, 0ULL);
}

static void test_interpolation_topology_passthrough_and_gaps(void) {
    tpp_resampler_t resampler;
    const uint64_t lookback = TPP_MS(10);
    tpp_resampler_init(&resampler, lookback);

    tpp_resampled_frame_t out[16];
    uint64_t t_sample = 0;

    /* MAKE_TOUCH passes through verbatim and steady TOUCHING motion interpolates linearly,
     * including ellipse axes, pressure, modulo-pi orientation wrap, and FW_PALM OR-preservation.
     */
    tpp_contact_t c1 = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 10.0, 20.0, 0.5);
    tpp_contact_t c2 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 20.0, 40.0, 1.0);
    c2.flags |= TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_ORIENTATION |
                TPP_CONTACT_HAS_PRESSURE | TPP_CONTACT_FW_PALM;
    c2.major_mm = 12.0;
    c2.minor_mm = 8.0;
    c2.orientation_rad = 1.4;
    c2.pressure = 0.4;
    tpp_contact_t c3 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 40.0, 80.0, 2.0);
    c3.flags |= TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_ORIENTATION | TPP_CONTACT_HAS_PRESSURE;
    c3.major_mm = 20.0;
    c3.minor_mm = 12.0;
    c3.orientation_rad = -1.4; /* shortest delta mod pi across pi/2 is +0.34159265 */
    c3.pressure = 0.8;
    tpp_resampler_push(&resampler, TPP_MS(100), TPP_MS(1000), &c1, 1);
    tpp_resampler_push(&resampler, TPP_MS(110), TPP_MS(1010), &c2, 1);
    tpp_resampler_push(&resampler, TPP_MS(120), TPP_MS(1020), &c3, 1);

    /* t_sample = 112.5 ms sits 25% between 110 ms and 120 ms. */
    uint64_t vsync = 122500000ULL;
    int n = tpp_resampler_sample(&resampler, vsync, vsync, false, out, 16, &t_sample);
    TPP_CHECK_EQ_U64(t_sample, 112500000ULL);
    TPP_REQUIRE(n == 2);

    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, TPP_MS(100));
    TPP_CHECK_EQ_U64(out[0].hw_t_ns, TPP_MS(1000));
    TPP_CHECK_EQ_I64(out[0].n_contacts, 1);
    TPP_CHECK_EQ_I64(out[0].contacts[0].state, TPP_CONTACT_MAKE_TOUCH);
    TPP_CHECK_NEAR(out[0].contacts[0].x_mm, 10.0, 1e-9);

    TPP_CHECK_EQ_I64(out[1].src, TPP_SAMPLE_VSYNC);
    TPP_CHECK_EQ_U64(out[1].t_ns, 112500000ULL);
    TPP_CHECK_EQ_U64(out[1].hw_t_ns, 1012500000ULL);
    TPP_CHECK_EQ_I64(out[1].n_contacts, 1);
    TPP_CHECK_EQ_I64(out[1].contacts[0].id, 1);
    TPP_CHECK_EQ_I64(out[1].contacts[0].state, TPP_CONTACT_TOUCHING);
    TPP_CHECK_NEAR(out[1].contacts[0].x_mm, 25.0, 1e-9);
    TPP_CHECK_NEAR(out[1].contacts[0].y_mm, 50.0, 1e-9);
    TPP_CHECK_NEAR(out[1].contacts[0].size, 1.25, 1e-9);
    TPP_CHECK_NEAR(out[1].contacts[0].major_mm, 14.0, 1e-9);
    TPP_CHECK_NEAR(out[1].contacts[0].minor_mm, 9.0, 1e-9);
    TPP_CHECK_NEAR(out[1].contacts[0].pressure, 0.5, 1e-9);
    TPP_CHECK_NEAR(out[1].contacts[0].orientation_rad, 1.4853981633974483, 1e-9);
    TPP_CHECK((out[1].contacts[0].flags & TPP_CONTACT_FW_PALM) != 0U);

    /* Steady interior raw frames before the interpolation bracket are skipped. */
    tpp_contact_t c4 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 60.0, 100.0, 2.0);
    tpp_contact_t c5 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 80.0, 120.0, 2.0);
    tpp_contact_t c6 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 100.0, 140.0, 2.0);
    tpp_resampler_push(&resampler, TPP_MS(130), TPP_MS(1030), &c4, 1);
    tpp_resampler_push(&resampler, TPP_MS(140), TPP_MS(1040), &c5, 1);
    tpp_resampler_push(&resampler, TPP_MS(150), TPP_MS(1050), &c6, 1);

    n = tpp_resampler_sample(&resampler, TPP_MS(155), TPP_MS(155), false, out, 16, &t_sample);
    TPP_CHECK_EQ_U64(t_sample, TPP_MS(145));
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_VSYNC);
    TPP_CHECK_EQ_U64(out[0].hw_t_ns, TPP_MS(1045));
    TPP_CHECK_NEAR(out[0].contacts[0].x_mm, 90.0, 1e-9);
    TPP_CHECK_NEAR(out[0].contacts[0].y_mm, 130.0, 1e-9);

    /* Finger-count change passes through raw, then 2-finger motion interpolates by contact ID. */
    tpp_contact_t f7[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 110.0, 150.0, 2.0),
        tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 60.0, 0.8),
    };
    tpp_contact_t f8[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 120.0, 160.0, 2.0),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 54.0, 68.0, 1.0),
    };
    /* Reverse contact array order to verify interpolation matches contacts by ID. */
    tpp_contact_t f9[2] = {
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 64.0, 88.0, 1.4),
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 140.0, 180.0, 2.4),
    };
    tpp_resampler_push(&resampler, TPP_MS(160), TPP_MS(1060), f7, 2);
    tpp_resampler_push(&resampler, TPP_MS(170), TPP_MS(1070), f8, 2);
    tpp_resampler_push(&resampler, TPP_MS(180), TPP_MS(1080), f9, 2);

    n = tpp_resampler_sample(&resampler, TPP_MS(185), TPP_MS(185), false, out, 16, &t_sample);
    TPP_REQUIRE(n == 3);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, TPP_MS(150));
    TPP_CHECK_EQ_I64(out[0].n_contacts, 1);

    TPP_CHECK_EQ_I64(out[1].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[1].t_ns, TPP_MS(160));
    TPP_CHECK_EQ_I64(out[1].n_contacts, 2);

    TPP_CHECK_EQ_I64(out[2].src, TPP_SAMPLE_VSYNC);
    TPP_CHECK_EQ_U64(out[2].t_ns, TPP_MS(175));
    TPP_CHECK_EQ_U64(out[2].hw_t_ns, TPP_MS(1075));
    TPP_CHECK_EQ_I64(out[2].n_contacts, 2);
    const tpp_contact_t *id1 = find_contact_by_id(&out[2], 1);
    const tpp_contact_t *id2 = find_contact_by_id(&out[2], 2);
    TPP_REQUIRE(id1 != NULL && id2 != NULL);
    TPP_CHECK_NEAR(id1->x_mm, 130.0, 1e-9);
    TPP_CHECK_NEAR(id1->y_mm, 170.0, 1e-9);
    TPP_CHECK_NEAR(id1->size, 2.2, 1e-9);
    TPP_CHECK_NEAR(id2->x_mm, 59.0, 1e-9);
    TPP_CHECK_NEAR(id2->y_mm, 78.0, 1e-9);
    TPP_CHECK_NEAR(id2->size, 1.2, 1e-9);

    /* Contact-ID swap with identical finger count blocks interpolation and passes raw. */
    tpp_contact_t f10[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 150.0, 190.0, 2.4),
        tpp_make_contact(3, TPP_CONTACT_TOUCHING, 30.0, 40.0, 0.9),
    };
    tpp_resampler_push(&resampler, TPP_MS(190), TPP_MS(1090), f10, 2);

    n = tpp_resampler_sample(&resampler, TPP_MS(195), TPP_MS(195), false, out, 16, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, TPP_MS(180));

    n = tpp_resampler_sample(&resampler, TPP_MS(200), TPP_MS(200), false, out, 16, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, TPP_MS(190));
    TPP_CHECK(find_contact_by_id(&out[0], 3) != NULL);

    /* Inter-frame gap above 25 ms blocks interpolation and emits raw frames instead. */
    tpp_contact_t g1 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 10.0, 10.0, 1.0);
    tpp_contact_t g2 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 50.0, 50.0, 1.0);
    tpp_resampler_push(&resampler, TPP_MS(200), TPP_MS(1100), &g1, 1);
    tpp_resampler_push(&resampler, TPP_MS(230), TPP_MS(1130), &g2, 1);

    n = tpp_resampler_sample(&resampler, TPP_MS(225), TPP_MS(225), false, out, 16, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, TPP_MS(200));
    TPP_CHECK_NEAR(out[0].contacts[0].x_mm, 10.0, 1e-9);

    n = tpp_resampler_sample(&resampler, TPP_MS(245), TPP_MS(245), false, out, 16, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, TPP_MS(230));
    TPP_CHECK_NEAR(out[0].contacts[0].x_mm, 50.0, 1e-9);

    /* Lift-off frames (n_contacts == 0) never interpolate and pass through raw. */
    tpp_resampler_push(&resampler, TPP_MS(240), TPP_MS(1140), NULL, 0);
    tpp_resampler_push(&resampler, TPP_MS(250), TPP_MS(1150), NULL, 0);

    n = tpp_resampler_sample(&resampler, TPP_MS(255), TPP_MS(255), true, out, 16, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, TPP_MS(240));
    TPP_CHECK_EQ_I64(out[0].n_contacts, 0);
}

static void test_ring_wraparound_overflow_and_max_out_preservation(void) {
    tpp_resampler_t resampler;
    const uint64_t lookback = TPP_MS(10);
    tpp_resampler_init(&resampler, lookback);

    /* Push more than TPP_RESAMPLER_RING_CAP frames without sampling to force wraparound
     * and overflow recovery (fed_seq + 1 < oldest).
     */
    const int total_pushes = TPP_RESAMPLER_RING_CAP + 8;
    for (int k = 1; k <= total_pushes; k++) {
        tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_TOUCHING, (double)k, 20.0, 0.8);
        uint64_t t = (uint64_t)k * TPP_MS(5);
        tpp_resampler_push(&resampler, t, t, &c, 1);
    }

    const tpp_resampler_slot_t *latest = tpp_resampler_latest(&resampler);
    TPP_REQUIRE(latest != NULL);
    TPP_CHECK_EQ_U64(latest->t_ns, (uint64_t)total_pushes * TPP_MS(5));
    TPP_CHECK_NEAR(latest->contacts[0].x_mm, (double)total_pushes, 1e-9);
    TPP_CHECK(tpp_resampler_has_unfed(&resampler));

    /* Sample halfway between the last two frames after ring overflow. */
    tpp_resampled_frame_t out[16];
    uint64_t t_sample = 0;
    uint64_t last_t = (uint64_t)total_pushes * TPP_MS(5);
    uint64_t target_t = last_t - 2500000ULL;
    uint64_t vsync = target_t + lookback;
    int n = tpp_resampler_sample(&resampler, vsync, vsync, false, out, 16, &t_sample);
    TPP_CHECK_EQ_U64(t_sample, target_t);
    TPP_REQUIRE(n == 2);

    /* Oldest surviving slot (seq 9) emits raw, interior steady slots skip, and tail interpolates. */
    uint64_t oldest_seq = (uint64_t)(total_pushes - TPP_RESAMPLER_RING_CAP + 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, oldest_seq * TPP_MS(5));
    TPP_CHECK_NEAR(out[0].contacts[0].x_mm, (double)oldest_seq, 1e-9);

    TPP_CHECK_EQ_I64(out[1].src, TPP_SAMPLE_VSYNC);
    TPP_CHECK_EQ_U64(out[1].t_ns, target_t);
    TPP_CHECK_NEAR(out[1].contacts[0].x_mm, (double)total_pushes - 0.5, 1e-9);

    tpp_resampler_mark_all_fed(&resampler);
    TPP_CHECK(!tpp_resampler_has_unfed(&resampler));

    /* Verify max_out == 1 preserves every pending transition and the interpolated tail. */
    tpp_resampler_init(&resampler, lookback);
    tpp_contact_t land1 = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 10.0, 20.0, 0.5);
    tpp_contact_t land2 = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 30.0, 40.0, 0.6);
    tpp_contact_t move1 = tpp_make_contact(2, TPP_CONTACT_TOUCHING, 40.0, 50.0, 0.8);
    tpp_contact_t move2 = tpp_make_contact(2, TPP_CONTACT_TOUCHING, 60.0, 70.0, 1.0);

    tpp_resampler_push(&resampler, TPP_MS(100), TPP_MS(100), &land1, 1);
    tpp_resampler_push(&resampler, TPP_MS(110), TPP_MS(110), NULL, 0);
    tpp_resampler_push(&resampler, TPP_MS(120), TPP_MS(120), &land2, 1);
    tpp_resampler_push(&resampler, TPP_MS(130), TPP_MS(130), &move1, 1);
    tpp_resampler_push(&resampler, TPP_MS(140), TPP_MS(140), &move2, 1);

    tpp_resampled_frame_t single;
    uint64_t drain_vsync = TPP_MS(145);

    n = tpp_resampler_sample(&resampler, drain_vsync, drain_vsync, false, &single, 1, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(single.src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(single.t_ns, TPP_MS(100));
    TPP_CHECK_EQ_I64(single.n_contacts, 1);
    TPP_CHECK_EQ_I64(single.contacts[0].id, 1);
    TPP_CHECK_EQ_I64(single.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);

    n = tpp_resampler_sample(&resampler, drain_vsync, drain_vsync, false, &single, 1, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(single.src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(single.t_ns, TPP_MS(110));
    TPP_CHECK_EQ_I64(single.n_contacts, 0);

    n = tpp_resampler_sample(&resampler, drain_vsync, drain_vsync, false, &single, 1, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(single.src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(single.t_ns, TPP_MS(120));
    TPP_CHECK_EQ_I64(single.n_contacts, 1);
    TPP_CHECK_EQ_I64(single.contacts[0].id, 2);
    TPP_CHECK_EQ_I64(single.contacts[0].state, TPP_CONTACT_MAKE_TOUCH);

    n = tpp_resampler_sample(&resampler, drain_vsync, drain_vsync, false, &single, 1, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(single.src, TPP_SAMPLE_VSYNC);
    TPP_CHECK_EQ_U64(single.t_ns, TPP_MS(135));
    TPP_CHECK_EQ_U64(single.hw_t_ns, TPP_MS(135));
    TPP_CHECK_EQ_I64(single.n_contacts, 1);
    TPP_CHECK_EQ_I64(single.contacts[0].id, 2);
    TPP_CHECK_NEAR(single.contacts[0].x_mm, 50.0, 1e-9);
    TPP_CHECK_NEAR(single.contacts[0].y_mm, 60.0, 1e-9);
    TPP_CHECK_NEAR(single.contacts[0].size, 0.9, 1e-9);

    n = tpp_resampler_sample(&resampler, drain_vsync, drain_vsync, false, &single, 1, &t_sample);
    TPP_CHECK_EQ_I64(n, 0);
}

static void test_zero_and_same_timestamp_transitions_vs_f1_dedup(void) {
    tpp_resampler_t resampler;
    const uint64_t lookback = TPP_MS(10);
    tpp_resampled_frame_t out[8];
    uint64_t t_sample = 0;

    /* First frame at hw_t_ns == 0 must emit rather than failing a > 0 check. */
    tpp_resampler_init(&resampler, lookback);
    tpp_contact_t zero_touch = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 50.0, 0.7);
    tpp_resampler_push(&resampler, 0ULL, 0ULL, &zero_touch, 1);

    int n = tpp_resampler_sample(&resampler, TPP_MS(10), TPP_MS(10), false, out, 8, &t_sample);
    TPP_CHECK_EQ_U64(t_sample, 0ULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, 0ULL);
    TPP_CHECK_EQ_U64(out[0].hw_t_ns, 0ULL);
    TPP_CHECK_EQ_I64(out[0].n_contacts, 1);

    /* Lift-off and subsequent landing sharing the exact hw_t_ns of the prior frame must emit. */
    tpp_resampler_init(&resampler, lookback);
    tpp_contact_t active = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 50.0, 50.0, 0.7);
    tpp_resampler_push(&resampler, TPP_MS(100), TPP_MS(500), &active, 1);

    n = tpp_resampler_sample(&resampler, TPP_MS(110), TPP_MS(110), false, out, 8, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].n_contacts, 1);
    TPP_CHECK_EQ_U64(out[0].hw_t_ns, TPP_MS(500));

    tpp_resampler_push(&resampler, TPP_MS(105), TPP_MS(500), NULL, 0);
    n = tpp_resampler_sample(&resampler, TPP_MS(115), TPP_MS(115), true, out, 8, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, TPP_MS(105));
    TPP_CHECK_EQ_U64(out[0].hw_t_ns, TPP_MS(500));
    TPP_CHECK_EQ_I64(out[0].n_contacts, 0);

    tpp_contact_t reland = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 60.0, 60.0, 0.7);
    tpp_resampler_push(&resampler, TPP_MS(108), TPP_MS(500), &reland, 1);
    n = tpp_resampler_sample(&resampler, TPP_MS(118), TPP_MS(118), false, out, 8, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, TPP_MS(108));
    TPP_CHECK_EQ_U64(out[0].hw_t_ns, TPP_MS(500));
    TPP_CHECK_EQ_I64(out[0].n_contacts, 1);
    TPP_CHECK_EQ_I64(out[0].contacts[0].id, 2);

    /* Steady interpolated sample rounding to b->hw_t_ns still deduplicates the matching raw frame. */
    tpp_resampler_init(&resampler, lookback);
    tpp_contact_t s1 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 10.0, 10.0, 0.8);
    tpp_contact_t s2 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 20.0, 20.0, 0.8);
    tpp_resampler_push(&resampler, TPP_MS(100), TPP_MS(100), &s1, 1);
    tpp_resampler_push(&resampler, TPP_MS(110), TPP_MS(104), &s2, 1);

    /* t_sample = 109,999,999 ns gives alpha = 0.9999999 and llround(alpha * 4 ms) == 4 ms. */
    uint64_t near_end_vsync = TPP_MS(120) - 1ULL;
    n = tpp_resampler_sample(&resampler, near_end_vsync, near_end_vsync, false, out, 8, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_VSYNC);
    TPP_CHECK_EQ_U64(out[0].hw_t_ns, TPP_MS(104));

    /* Next tick past seq 2 must not re-emit seq 2 raw because topology and hw_t_ns match. */
    n = tpp_resampler_sample(&resampler, TPP_MS(125), TPP_MS(125), false, out, 8, &t_sample);
    TPP_CHECK_EQ_I64(n, 0);

    /* mark_all_fed on a hw_t_ns == 0 frame deduplicates steady duplicates but passes lift-off. */
    tpp_resampler_init(&resampler, lookback);
    tpp_contact_t m0 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 10.0, 10.0, 0.8);
    tpp_contact_t m1 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 11.0, 11.0, 0.8);
    tpp_resampler_push(&resampler, 0ULL, 0ULL, &m0, 1);
    tpp_resampler_mark_all_fed(&resampler);

    tpp_resampler_push(&resampler, TPP_MS(5), 0ULL, &m1, 1);
    n = tpp_resampler_sample(&resampler, TPP_MS(15), TPP_MS(15), false, out, 8, &t_sample);
    TPP_CHECK_EQ_I64(n, 0);

    tpp_resampler_push(&resampler, TPP_MS(8), 0ULL, NULL, 0);
    n = tpp_resampler_sample(&resampler, TPP_MS(18), TPP_MS(18), true, out, 8, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].hw_t_ns, 0ULL);
    TPP_CHECK_EQ_I64(out[0].n_contacts, 0);
}

static void test_malformed_orientation_duplicate_ids_and_extreme_hw_span(void) {
    tpp_resampler_t resampler;
    const uint64_t lookback = TPP_MS(10);
    tpp_resampled_frame_t out[8];
    uint64_t t_sample = 0;

    /* 1. Non-finite and huge orientation_rad values wrap in O(1) without hanging. */
    const double bad_orient_a[3] = { INFINITY, NAN, 1e18 };
    const double bad_orient_b[3] = { -INFINITY, 0.5, 1e18 + 0.1 };
    for (int k = 0; k < 3; k++) {
        tpp_resampler_init(&resampler, lookback);
        tpp_contact_t a = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 10.0, 20.0, 0.8);
        tpp_contact_t b = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 20.0, 30.0, 0.8);
        a.flags |= TPP_CONTACT_HAS_ORIENTATION;
        b.flags |= TPP_CONTACT_HAS_ORIENTATION;
        a.orientation_rad = bad_orient_a[k];
        b.orientation_rad = bad_orient_b[k];
        tpp_resampler_push(&resampler, TPP_MS(100), TPP_MS(100), &a, 1);
        tpp_resampler_push(&resampler, TPP_MS(110), TPP_MS(110), &b, 1);

        int n = tpp_resampler_sample(&resampler, TPP_MS(115), TPP_MS(115), false, out, 8, &t_sample);
        TPP_REQUIRE(n == 1);
        TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_VSYNC);
        double ori = out[0].contacts[0].orientation_rad;
        TPP_CHECK(isfinite(ori));
        TPP_CHECK(ori > -1.5707963267948966 - 1e-12 && ori <= 1.5707963267948966 + 1e-12);
        if (k == 0) TPP_CHECK_NEAR(ori, 0.0, 1e-12);
        if (k == 1) TPP_CHECK_NEAR(ori, 0.5, 1e-12);
    }

    /* 2. Duplicate contact IDs in frame_before cannot falsely match distinct IDs in frame_after. */
    tpp_resampler_init(&resampler, lookback);
    tpp_contact_t dup_before[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 10.0, 10.0, 0.8),
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 12.0, 12.0, 0.8),
    };
    tpp_contact_t distinct_after[2] = {
        tpp_make_contact(1, TPP_CONTACT_TOUCHING, 20.0, 20.0, 0.8),
        tpp_make_contact(2, TPP_CONTACT_TOUCHING, 30.0, 30.0, 0.8),
    };
    tpp_resampler_push(&resampler, TPP_MS(100), TPP_MS(100), dup_before, 2);
    tpp_resampler_push(&resampler, TPP_MS(110), TPP_MS(110), distinct_after, 2);

    int n = tpp_resampler_sample(&resampler, TPP_MS(115), TPP_MS(115), false, out, 8, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_RAW);
    TPP_CHECK_EQ_U64(out[0].t_ns, TPP_MS(100));

    /* 3. Extreme hw_t_ns span [0, UINT64_MAX] interpolates without signed overflow or wraparound. */
    tpp_resampler_init(&resampler, lookback);
    tpp_contact_t h0 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 10.0, 10.0, 0.8);
    tpp_contact_t h1 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 30.0, 30.0, 0.8);
    tpp_resampler_push(&resampler, TPP_MS(100), 0ULL, &h0, 1);
    tpp_resampler_push(&resampler, TPP_MS(110), UINT64_MAX, &h1, 1);

    n = tpp_resampler_sample(&resampler, TPP_MS(115), TPP_MS(115), false, out, 8, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_VSYNC);
    TPP_CHECK_EQ_U64(out[0].hw_t_ns, 1ULL << 63);
    TPP_CHECK_NEAR(out[0].contacts[0].x_mm, 20.0, 1e-9);

    /* Near alpha == 1.0 stays strictly within [0, UINT64_MAX] and advances hw_t_ns. */
    n = tpp_resampler_sample(&resampler, TPP_MS(120) - 1ULL, TPP_MS(120) - 1ULL, false, out, 8, &t_sample);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(out[0].src, TPP_SAMPLE_VSYNC);
    TPP_CHECK(out[0].hw_t_ns > (1ULL << 63));
}

int main(void) {
    TPP_RUN_TEST(test_sample_time_lead_ema_and_guards);
    TPP_RUN_TEST(test_interpolation_topology_passthrough_and_gaps);
    TPP_RUN_TEST(test_ring_wraparound_overflow_and_max_out_preservation);
    TPP_RUN_TEST(test_zero_and_same_timestamp_transitions_vs_f1_dedup);
    TPP_RUN_TEST(test_malformed_orientation_duplicate_ids_and_extreme_hw_span);

    int rc = tpp_test_finish();
    if (rc == 0) {
        printf("\nALL %d RESAMPLER TESTS PASSED!\n", tpp_test_total_runs);
    }
    return rc;
}
