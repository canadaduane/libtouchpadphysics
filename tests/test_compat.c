#include "tpp_test.h"
#include "touchpadphysics-compat.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

static void test_policy_validation_and_invariants(void) {
    tpp_compat_policy_t flat = tpp_compat_policy_flat();
    TPP_CHECK(tpp_compat_policy_validate(&flat));
    TPP_CHECK_NEAR(flat.scale, 1.0, 1e-12);
    TPP_CHECK_EQ_U64(flat.scale_mode, TPP_COMPAT_SCALE_CONTINUOUS);
    TPP_CHECK_EQ_U64(flat.client_int_multiplier, 0U);
    TPP_CHECK_EQ_U64(flat.stop_mode, TPP_COMPAT_STOP_NORMAL);

    TPP_CHECK(!tpp_compat_policy_validate(NULL));

    tpp_compat_policy_t bad = flat;
    bad.scale = 0.0;
    TPP_CHECK(!tpp_compat_policy_validate(&bad));
    bad.scale = -1.0;
    TPP_CHECK(!tpp_compat_policy_validate(&bad));
    bad.scale = NAN;
    TPP_CHECK(!tpp_compat_policy_validate(&bad));
    bad.scale = INFINITY;
    TPP_CHECK(!tpp_compat_policy_validate(&bad));
    bad.scale = TPP_COMPAT_MAX_SCALE + 0.01;
    TPP_CHECK(!tpp_compat_policy_validate(&bad));

    /* CONTINUOUS requires client_int_multiplier == 0. */
    bad = flat;
    bad.client_int_multiplier = 12U;
    TPP_CHECK(!tpp_compat_policy_validate(&bad));

    /* QUANTIZED_INT requires client_int_multiplier in [2, 128]. */
    tpp_compat_policy_t quant = flat;
    quant.scale_mode = (uint32_t)TPP_COMPAT_SCALE_QUANTIZED_INT;
    quant.client_int_multiplier = 0U;
    TPP_CHECK(!tpp_compat_policy_validate(&quant));
    quant.client_int_multiplier = 1U;
    TPP_CHECK(!tpp_compat_policy_validate(&quant));
    quant.client_int_multiplier = 129U;
    TPP_CHECK(!tpp_compat_policy_validate(&quant));
    quant.client_int_multiplier = 12U;
    TPP_CHECK(tpp_compat_policy_validate(&quant));
    quant.client_int_multiplier = 2U;
    TPP_CHECK(tpp_compat_policy_validate(&quant));
    quant.client_int_multiplier = 128U;
    TPP_CHECK(tpp_compat_policy_validate(&quant));

    /* Invalid enum values and non-zero reserved fail closed. */
    bad = flat;
    bad.scale_mode = 99U;
    TPP_CHECK(!tpp_compat_policy_validate(&bad));
    bad = flat;
    bad.stop_mode = 99U;
    TPP_CHECK(!tpp_compat_policy_validate(&bad));
    bad = flat;
    bad.reserved = 1U;
    TPP_CHECK(!tpp_compat_policy_validate(&bad));
}

static void test_builtin_steam_and_games_rules(void) {
    tpp_compat_table_t *table = tpp_compat_table_create(true);
    TPP_REQUIRE(table != NULL);

    tpp_compat_policy_t policy;
    tpp_compat_match_info_t info;

    /* Steam XWayland UI matches chromium-x11 (case-insensitive). */
    tpp_compat_client_t steam_ui = {
        .protocol = (uint32_t)TPP_COMPAT_PROTO_X11,
        .pid = 0,
        .app_id = "Steam",
        .wm_instance = "steamwebhelper",
    };
    TPP_CHECK(tpp_compat_table_resolve(table, &steam_ui, &policy, &info));
    TPP_CHECK_EQ_U64(policy.scale_mode, TPP_COMPAT_SCALE_QUANTIZED_INT);
    TPP_CHECK_EQ_U64(policy.client_int_multiplier, 12U);
    TPP_CHECK_NEAR(policy.scale, 1.0, 1e-12);
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_BUILTIN);
    TPP_CHECK(strcmp(info.profile_name, "chromium-x11") == 0);

    /* Steam games stay flat even on X11. */
    tpp_compat_client_t steam_game = {
        .protocol = (uint32_t)TPP_COMPAT_PROTO_X11,
        .pid = 0,
        .app_id = "steam_app_1145360",
        .wm_instance = "steam_app_1145360",
    };
    TPP_CHECK(tpp_compat_table_resolve(table, &steam_game, &policy, &info));
    TPP_CHECK_EQ_U64(policy.scale_mode, TPP_COMPAT_SCALE_CONTINUOUS);
    TPP_CHECK_NEAR(policy.scale, 1.0, 1e-12);
    TPP_CHECK(strcmp(info.profile_name, "flat") == 0);

    /* Wayland Chromium is NOT matched by built-ins (user may have native Wayland flags). */
    tpp_compat_client_t wl_chromium = {
        .protocol = (uint32_t)TPP_COMPAT_PROTO_WAYLAND,
        .pid = 1234,
        .app_id = "org.chromium.Chromium",
        .wm_instance = NULL,
    };
    TPP_CHECK(!tpp_compat_table_resolve(table, &wl_chromium, &policy, &info));
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_DEFAULT);
    TPP_CHECK(strcmp(info.profile_name, "flat") == 0);

    tpp_compat_table_destroy(table);
}

static void test_parser_tiers_precedence_and_globs(void) {
    tpp_compat_table_t *table = tpp_compat_table_create(true);
    TPP_REQUIRE(table != NULL);

    /* Non-file tiers are rejected. */
    const char *dummy = "[match]\nprotocol = x11\napp_id = foo\nprofile = flat\n";
    TPP_CHECK(!tpp_compat_table_load_text(table, TPP_COMPAT_TIER_DEFAULT, dummy, strlen(dummy), NULL));
    TPP_CHECK(!tpp_compat_table_load_text(table, TPP_COMPAT_TIER_PROBE, dummy, strlen(dummy), NULL));
    TPP_CHECK(!tpp_compat_table_load_text(table, TPP_COMPAT_TIER_BUILTIN, dummy, strlen(dummy), NULL));

    const char *system_conf =
        "# System overrides\n"
        "[profile custom-slow]\n"
        "scale = 0.5\n"
        "stop_mode = no_hold_cancel\n"
        "\n"
        "[match]\n"
        "protocol = x11\n"
        "app_id = jetbrains-*\n"
        "profile = x11-toolkit\n"
        "\n"
        "[match]\n"
        "protocol = x11\n"
        "app_id = jetbrains-idea\n"
        "profile = custom-slow\n";

    tpp_compat_parse_result_t pres;
    TPP_CHECK(tpp_compat_table_load_text(
        table, TPP_COMPAT_TIER_SYSTEM, system_conf, strlen(system_conf), &pres));
    TPP_CHECK_EQ_U64(pres.rejected_lines, 0U);
    TPP_CHECK_EQ_U64(pres.line_number, 0U);

    /* Exact match beats glob within same tier. */
    tpp_compat_client_t idea = {TPP_COMPAT_PROTO_X11, 0, "jetbrains-idea", NULL};
    tpp_compat_client_t clion = {TPP_COMPAT_PROTO_X11, 0, "jetbrains-clion", NULL};
    tpp_compat_policy_t pol;
    tpp_compat_match_info_t info;

    TPP_CHECK(tpp_compat_table_resolve(table, &idea, &pol, &info));
    TPP_CHECK_NEAR(pol.scale, 0.5, 1e-12);
    TPP_CHECK_EQ_U64(pol.stop_mode, TPP_COMPAT_STOP_NO_HOLD_CANCEL);
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_SYSTEM);

    TPP_CHECK(tpp_compat_table_resolve(table, &clion, &pol, &info));
    TPP_CHECK_NEAR(pol.scale, 1.0 / 5.3, 1e-12);
    TPP_CHECK(strcmp(info.profile_name, "x11-toolkit") == 0);

    /* User tier overrides built-in Steam rule and allows inline overrides + skips bad blocks. */
    const char *user_conf =
        "orphan = bad\n"
        "[match]\n"
        "protocol = x11\n"
        "app_id = steam\n"
        "wm_instance = steamwebhelper\n"
        "profile = chromium-x11\n"
        "scale = 0.75\n"
        "\n"
        "[match]\n"
        "protocol = wayland\n"
        "app_id = org.gnome.Meld\n"
        "profile = nonexistent\n"
        "\n"
        "[match]\n"
        "protocol = wayland\n"
        "app_id = org.gnome.Meld\n"
        "profile = gtk3\n";

    TPP_CHECK(tpp_compat_table_load_text(
        table, TPP_COMPAT_TIER_USER, user_conf, strlen(user_conf), &pres));
    TPP_CHECK_EQ_U64(pres.line_number, 1U);
    TPP_CHECK_EQ_U64(pres.rejected_lines, 2U); /* orphan line + nonexistent profile block */

    tpp_compat_client_t steam = {TPP_COMPAT_PROTO_X11, 0, "steam", "steamwebhelper"};
    TPP_CHECK(tpp_compat_table_resolve(table, &steam, &pol, &info));
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_USER);
    TPP_CHECK_EQ_U64(pol.scale_mode, TPP_COMPAT_SCALE_QUANTIZED_INT);
    TPP_CHECK_EQ_U64(pol.client_int_multiplier, 12U);
    TPP_CHECK_NEAR(pol.scale, 0.75, 1e-12);

    tpp_compat_client_t meld = {TPP_COMPAT_PROTO_WAYLAND, 99, "org.gnome.Meld", NULL};
    TPP_CHECK(tpp_compat_table_resolve(table, &meld, &pol, &info));
    TPP_CHECK_EQ_U64(pol.stop_mode, TPP_COMPAT_STOP_SUPPRESS);
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_USER);

    tpp_compat_table_destroy(table);
}

static void test_soname_classifier_and_gecko_guard(void) {
    tpp_compat_table_t *table = tpp_compat_table_create(true);
    TPP_REQUIRE(table != NULL);

    tpp_compat_soname_scan_t scan;
    tpp_compat_policy_t pol;
    tpp_compat_match_info_t info;

    /* WebKit2GTK 4.x detected from full path. */
    tpp_compat_soname_scan_init(&scan);
    const char *wk4 = "/usr/lib/x86_64-linux-gnu/libwebkit2gtk-4.1.so.0.17.2";
    const char *gtk3 = "/usr/lib/x86_64-linux-gnu/libgtk-3.so.0.2404.20";
    tpp_compat_soname_scan_feed_path(&scan, gtk3, strlen(gtk3));
    tpp_compat_soname_scan_feed_path(&scan, wk4, strlen(wk4));
    TPP_CHECK(tpp_compat_soname_scan_resolve(&scan, table, &pol, &info));
    TPP_CHECK_NEAR(pol.scale, 0.25, 1e-12);
    TPP_CHECK_EQ_U64(pol.stop_mode, TPP_COMPAT_STOP_SUPPRESS);
    TPP_CHECK_EQ_U64(info.tier, TPP_COMPAT_TIER_PROBE);
    TPP_CHECK(strcmp(info.profile_name, "webkit2gtk-4") == 0);

    /* Gecko (libxul.so) unconditionally overrides WebKit2GTK and stays flat. */
    const char *xul = "/usr/lib/firefox/libxul.so";
    tpp_compat_soname_scan_feed_path(&scan, xul, strlen(xul));
    TPP_CHECK(!tpp_compat_soname_scan_resolve(&scan, table, &pol, &info));
    TPP_CHECK_NEAR(pol.scale, 1.0, 1e-12);
    TPP_CHECK_EQ_U64(pol.stop_mode, TPP_COMPAT_STOP_NORMAL);

    /* WebKitGTK 6.0 detected at 1.0x with stop suppression. */
    tpp_compat_soname_scan_init(&scan);
    const char *wk6 = "/usr/lib/x86_64-linux-gnu/libwebkitgtk-6.0.so.4";
    tpp_compat_soname_scan_feed_path(&scan, wk6, strlen(wk6));
    TPP_CHECK(tpp_compat_soname_scan_resolve(&scan, table, &pol, &info));
    TPP_CHECK_NEAR(pol.scale, 1.0, 1e-12);
    TPP_CHECK_EQ_U64(pol.stop_mode, TPP_COMPAT_STOP_SUPPRESS);
    TPP_CHECK(strcmp(info.profile_name, "webkitgtk-6") == 0);

    /* Plain GTK 3 without WebKit is NOT auto-matched. */
    tpp_compat_soname_scan_init(&scan);
    tpp_compat_soname_scan_feed_path(&scan, gtk3, strlen(gtk3));
    TPP_CHECK(!tpp_compat_soname_scan_resolve(&scan, table, &pol, &info));

    tpp_compat_table_destroy(table);
}

/* Simulate the exact XWayland 24.1.13 + libcef.so Chrome 126 X11 scroll path:
 * 1. Wayland wl_fixed_t quantization (1/256)
 * 2. XWayland dispatch_scroll_motion: wl_fixed_to_double(v) / 10.0 -> FP3232 valuator delta
 * 3. libcef.so DeviceDataManagerX11::GetScrollClassOffsets: (cur - prev) / 1.0
 * 4. libcef.so GetScrollOffsetsFromXEvent: * 120.0 -> float -> cvttss2si (trunc to int)
 */
static int32_t simulate_xwayland_libcef_px(double wl_axis_val, int64_t *fp3232_state) {
    /* 1. wl_fixed_t round-trip (24.8 signed fixed point). */
    int32_t wl_fixed = (int32_t)round(wl_axis_val * 256.0);
    double xwl_in = (double)wl_fixed / 256.0;

    /* 2. XWayland divides by 10.0 and accumulates into FP3232 valuator. */
    double val_delta = xwl_in / 10.0;
    double prev_d = (double)(*fp3232_state) * (1.0 / 4294967296.0);
    int64_t next_fp = (int64_t)floor((prev_d + val_delta) * 4294967296.0);
    double cur_d = (double)next_fp * (1.0 / 4294967296.0);
    *fp3232_state = next_fp;

    /* 3 & 4. libcef.so computes (cur - prev) * 120.0, casts to float, truncates via cvttss2si. */
    float offset_f = (float)((cur_d - prev_d) * 120.0);
    return (int32_t)offset_f;
}

static void test_quantized_xwayland_libcef_exact_roundtrip(void) {
    tpp_compat_adapter_t adapter;
    tpp_compat_adapter_init(&adapter);

    tpp_compat_policy_t pol = {
        .scale = 1.0,
        .scale_mode = (uint32_t)TPP_COMPAT_SCALE_QUANTIZED_INT,
        .client_int_multiplier = 12U,
        .stop_mode = (uint32_t)TPP_COMPAT_STOP_NORMAL,
        .reserved = 0U,
    };
    TPP_CHECK(tpp_compat_adapter_set_policy(&adapter, &pol));

    int64_t fp3232 = 0;

    /* Exhaustively verify every integer pixel step n = 1..1000 (positive and negative),
     * specifically catching multiples of 3 where exact ceil would lose 1 px to FP3232 rounding.
     */
    for (int32_t n = 1; n <= 1000; n++) {
        double out_x = 0.0, out_y = 0.0;
        TPP_CHECK(tpp_compat_adapter_step_scroll(&adapter, 0.0, (double)n, &out_x, &out_y));
        int32_t got_pos = simulate_xwayland_libcef_px(out_y, &fp3232);
        TPP_CHECK_EQ_I64(got_pos, n);

        TPP_CHECK(tpp_compat_adapter_step_scroll(&adapter, 0.0, -(double)n, &out_x, &out_y));
        int32_t got_neg = simulate_xwayland_libcef_px(out_y, &fp3232);
        TPP_CHECK_EQ_I64(got_neg, -n);
    }

    /* Verify slow sub-pixel accumulation:
     * - 100 frames of 0.35 px: binary 0.35 sums to 34.99999999999998, so 34 px emit and
     *   ~1.0 px remains in accum_y (total_px + accum_y == 35.0 with zero lost travel).
     * - 100 frames of exact binary 0.25 px: exactly 25 px emit with 0.0 remainder.
     */
    tpp_compat_adapter_reset(&adapter);
    fp3232 = 0;
    int64_t total_px = 0;
    int held_frames = 0;
    for (int i = 0; i < 100; i++) {
        double out_x = 0.0, out_y = 0.0;
        if (tpp_compat_adapter_step_scroll(&adapter, 0.0, 0.35, &out_x, &out_y)) {
            total_px += simulate_xwayland_libcef_px(out_y, &fp3232);
        } else {
            held_frames++;
        }
    }
    TPP_CHECK(held_frames > 50);
    TPP_CHECK_NEAR((double)total_px + adapter.accum_y, 35.0, 1e-9);

    tpp_compat_adapter_reset(&adapter);
    fp3232 = 0;
    total_px = 0;
    held_frames = 0;
    for (int i = 0; i < 100; i++) {
        double out_x = 0.0, out_y = 0.0;
        if (tpp_compat_adapter_step_scroll(&adapter, 0.0, 0.25, &out_x, &out_y)) {
            total_px += simulate_xwayland_libcef_px(out_y, &fp3232);
        } else {
            held_frames++;
        }
    }
    TPP_CHECK_EQ_I64(held_frames, 75);
    TPP_CHECK_EQ_I64(total_px, 25);
    TPP_CHECK_NEAR(adapter.accum_y, 0.0, 1e-12);

    /* Non-finite and huge deltas stay finite and bounded. */
    double out_x = 0.0, out_y = 0.0;
    TPP_CHECK(!tpp_compat_adapter_step_scroll(&adapter, NAN, INFINITY, &out_x, &out_y));
    TPP_CHECK(tpp_compat_adapter_step_scroll(&adapter, 0.0, 1e12, &out_x, &out_y));
    TPP_CHECK(isfinite(out_y) && out_y > 0.0 && out_y < 10000.0);
}

static void test_adapter_apply_batch_compaction_and_barriers(void) {
    tpp_compat_adapter_t adapter;
    tpp_compat_adapter_init(&adapter);

    /* 1. Held sub-pixel scroll frame is compacted while button barrier and need_vsync_tick stay. */
    tpp_compat_policy_t quant = {
        .scale = 1.0,
        .scale_mode = (uint32_t)TPP_COMPAT_SCALE_QUANTIZED_INT,
        .client_int_multiplier = 12U,
        .stop_mode = (uint32_t)TPP_COMPAT_STOP_NORMAL,
        .reserved = 0U,
    };
    TPP_CHECK(tpp_compat_adapter_set_policy(&adapter, &quant));

    tpp_event_batch_t batch;
    memset(&batch, 0, sizeof(batch));
    batch.need_vsync_tick = true;
    batch.count = 3U;
    batch.events[0].type = (uint32_t)TPP_EVENT_SCROLL;
    batch.events[0].data.scroll.dy = 0.4; /* held */
    batch.events[1].type = (uint32_t)TPP_EVENT_BUTTON;
    batch.events[1].data.button.code = TPP_BTN_LEFT;
    batch.events[1].data.button.pressed = true;
    batch.events[2].type = (uint32_t)TPP_EVENT_SCROLL;
    batch.events[2].data.scroll.dy = 0.7; /* total 1.1 -> emits 1 px */

    tpp_compat_adapter_apply_batch(&adapter, &batch);
    TPP_CHECK(batch.need_vsync_tick);
    TPP_CHECK_EQ_U64(batch.count, 2U);
    TPP_CHECK_EQ_U64(batch.events[0].type, TPP_EVENT_BUTTON);
    TPP_CHECK_EQ_U64(batch.events[1].type, TPP_EVENT_SCROLL);
    TPP_CHECK_NEAR(batch.events[1].data.scroll.dy, 22.0 / 256.0, 1e-12);

    /* 2. STOP_SUPPRESS drops SCROLL_STOP completely and clears residuals. */
    tpp_compat_policy_t wk4 = {
        .scale = 0.25,
        .scale_mode = (uint32_t)TPP_COMPAT_SCALE_CONTINUOUS,
        .client_int_multiplier = 0U,
        .stop_mode = (uint32_t)TPP_COMPAT_STOP_SUPPRESS,
        .reserved = 0U,
    };
    TPP_CHECK(tpp_compat_adapter_set_policy(&adapter, &wk4));

    memset(&batch, 0, sizeof(batch));
    batch.count = 2U;
    batch.events[0].type = (uint32_t)TPP_EVENT_SCROLL;
    batch.events[0].data.scroll.dy = 12.0;
    batch.events[1].type = (uint32_t)TPP_EVENT_SCROLL_STOP;
    batch.events[1].data.scroll_stop.vertical = true;
    batch.events[1].data.scroll_stop.suppress_client_fling = true;

    tpp_compat_adapter_apply_batch(&adapter, &batch);
    TPP_CHECK_EQ_U64(batch.count, 1U);
    TPP_CHECK_EQ_U64(batch.events[0].type, TPP_EVENT_SCROLL);
    TPP_CHECK_NEAR(batch.events[0].data.scroll.dy, 3.0, 1e-12);
}

int main(void) {
    TPP_RUN_TEST(test_policy_validation_and_invariants);
    TPP_RUN_TEST(test_builtin_steam_and_games_rules);
    TPP_RUN_TEST(test_parser_tiers_precedence_and_globs);
    TPP_RUN_TEST(test_soname_classifier_and_gecko_guard);
    TPP_RUN_TEST(test_quantized_xwayland_libcef_exact_roundtrip);
    TPP_RUN_TEST(test_adapter_apply_batch_compaction_and_barriers);
    return tpp_test_finish();
}
