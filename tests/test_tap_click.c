/* Standalone unit tests for src/tap_click.c verifying the 10-state tap/drag/drag-lock
 * FSM, timeout boundaries, LRM/LMR tap mapping, off-to-on tap_to_click toggle safety,
 * late palm-lock cancellation, clickfinger/button-areas/none click methods, left-handed
 * mapping, 50 ms middle-button emulation chord FSM, physical handoff, and multi-button
 * tracking without physics_model.c.
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "tap_click_internal.h"
#include "tpp_test.h"

static uint32_t drain_ring_no_drop_at(tpp_log_ring_t *ring,
                                      tpp_log_record_t recs[TPP_LOG_RING_CAPACITY],
                                      const char *file,
                                      int line) {
    uint32_t dropped = 99U;
    uint32_t n = tpp_log_ring_drain(ring, recs, TPP_LOG_RING_CAPACITY, &dropped);
    if (dropped != 0U) {
        fprintf(stderr, "%s:%d: FAIL: dropped == %" PRIu32 ", expected 0\n",
                file, line, dropped);
        tpp_test_current_fails++;
    }
    return n;
}
#define drain_ring_no_drop(ring, recs) \
    drain_ring_no_drop_at((ring), (recs), __FILE__, __LINE__)

static tpp_config_t make_cfg(bool tap_drag) {
    tpp_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.pointer_scale = 1.0;
    cfg.scroll_scale = 1.0;
    cfg.dwt_timeout_s = 0.300;
    cfg.tap_drag_timeout_s = 0.180;
    cfg.tap_drag_lock_timeout_s = 0.500;
    cfg.tap_drag_lock = TPP_DRAG_LOCK_NONE;
    cfg.tap_button_map = TPP_TAP_MAP_LRM;
    cfg.click_method = TPP_CLICK_METHOD_CLICKFINGER;
    cfg.natural_scroll = true;
    cfg.tap_to_click = true;
    cfg.tap_drag = tap_drag;
    cfg.momentum_enabled = true;
    cfg.disable_while_typing = true;
    cfg.left_handed = false;
    cfg.middle_button_emulation = false;
    return cfg;
}

static tpp_tap_frame_ctx_t make_ctx(int eligible_fingers) {
    tpp_tap_frame_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.eligible_fingers = eligible_fingers;
    return ctx;
}

static tpp_tap_button_ctx_t make_btn_ctx(int eligible_fingers,
                                         bool is_clickpad,
                                         const tpp_contact_t *contacts,
                                         int n_contacts) {
    tpp_tap_button_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.eligible_fingers = eligible_fingers;
    ctx.contacts = contacts;
    ctx.n_contacts = n_contacts;
    ctx.pad_width_mm = 120.0;
    ctx.pad_height_mm = 80.0;
    ctx.is_clickpad = is_clickpad;
    return ctx;
}

static void enter_tapped(tpp_tap_click_t *tap,
                         const tpp_config_t *cfg,
                         uint64_t t_down,
                         uint64_t t_lift) {
    tpp_tap_click_init(tap);
    tpp_event_button_t btns[4];
    tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);
    tpp_tap_frame_ctx_t ctx_0f = make_ctx(0);

    int n = tpp_tap_click_step_contacts(tap, cfg, t_down, &c, 1, &ctx_1f, btns, 4);
    TPP_CHECK_EQ_I64(n, 0);

    n = tpp_tap_click_step_contacts(tap, cfg, t_lift, NULL, 0, &ctx_0f, btns, 4);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(tap->state, TPP_TAP_TAPPED);
    TPP_CHECK(tpp_tap_click_needs_tick(tap, cfg));
    TPP_CHECK(!tpp_tap_click_is_dragging(tap));
}

static void enter_dragging_or_doubletap(tpp_tap_click_t *tap,
                                        const tpp_config_t *cfg,
                                        uint64_t t_down,
                                        uint64_t t_lift,
                                        uint64_t t_retouch) {
    enter_tapped(tap, cfg, t_down, t_lift);
    tpp_event_button_t btns[4];
    tpp_contact_t c = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 52.0, 40.0, 0.6);
    tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);

    int n = tpp_tap_click_step_contacts(tap, cfg, t_retouch, &c, 1, &ctx_1f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(tap->state, TPP_TAP_DRAGGING_OR_DOUBLETAP);
    TPP_CHECK(tpp_tap_click_needs_tick(tap, cfg));
    TPP_CHECK(tpp_tap_click_is_dragging(tap));
}

static void enter_confirmed_dragging(tpp_tap_click_t *tap,
                                     const tpp_config_t *cfg,
                                     uint64_t t_down,
                                     uint64_t t_lift,
                                     uint64_t t_retouch,
                                     uint64_t t_move) {
    enter_dragging_or_doubletap(tap, cfg, t_down, t_lift, t_retouch);
    tpp_event_button_t btns[4];
    tpp_contact_t c_moved = tpp_make_contact(2, TPP_CONTACT_TOUCHING, 56.0, 40.0, 0.6);
    tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);

    int n = tpp_tap_click_step_contacts(tap, cfg, t_move, &c_moved, 1, &ctx_1f, btns, 4);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(tap->state, TPP_TAP_DRAGGING);
    TPP_CHECK(!tpp_tap_click_needs_tick(tap, cfg));
    TPP_CHECK(tpp_tap_click_is_dragging(tap));
}

static void test_tap_thresholds_mapping_and_disqualification(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(false);
    tpp_event_button_t btns[4];
    tpp_tap_frame_ctx_t ctx_0f = make_ctx(0);
    tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);
    tpp_tap_frame_ctx_t ctx_2f = make_ctx(2);
    tpp_tap_frame_ctx_t ctx_3f = make_ctx(3);

    /* 1-finger tap right at 220 ms duration and 2.0 mm motion boundaries emits BTN_LEFT. */
    tpp_tap_click_init(&tap);
    tpp_contact_t c1_down = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    tpp_contact_t c1_edge = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 52.0, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(100), &c1_down, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(200), &c1_edge, 1, &ctx_1f, btns, 4), 0);
    int n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(320), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* LRM mapping: 2-finger tap emits BTN_RIGHT, 3-finger tap emits BTN_MIDDLE. */
    tpp_contact_t c2[2] = {
        tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 40.0, 40.0, 0.6),
        tpp_make_contact(11, TPP_CONTACT_MAKE_TOUCH, 58.0, 40.0, 0.6),
    };
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(400), c2, 2, &ctx_2f, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(450), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[1].pressed);

    tpp_contact_t c3[3] = {
        tpp_make_contact(20, TPP_CONTACT_MAKE_TOUCH, 30.0, 40.0, 0.6),
        tpp_make_contact(21, TPP_CONTACT_MAKE_TOUCH, 48.0, 40.0, 0.6),
        tpp_make_contact(22, TPP_CONTACT_MAKE_TOUCH, 66.0, 40.0, 0.6),
    };
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(500), c3, 3, &ctx_3f, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(560), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[1].pressed);

    /* LMR mapping: 2-finger tap emits BTN_MIDDLE, 3-finger tap emits BTN_RIGHT. */
    tpp_config_t cfg_lmr = cfg;
    cfg_lmr.tap_button_map = TPP_TAP_MAP_LMR;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lmr, TPP_MS(570), c2, 2, &ctx_2f, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg_lmr, TPP_MS(580), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK(!btns[1].pressed);

    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lmr, TPP_MS(585), c3, 3, &ctx_3f, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg_lmr, TPP_MS(595), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK(!btns[1].pressed);

    /* Output buffer limit max_btns caps emitted events without writing past the buffer. */
    tpp_event_button_t tiny[2] = { { 0, false }, { 0xdeadbeefU, true } };
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(600), &c1_down, 1, &ctx_1f, tiny, 1), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(650), NULL, 0, &ctx_0f, tiny, 1);
    TPP_CHECK_EQ_I64(n, 1);
    TPP_CHECK_EQ_U64(tiny[0].code, TPP_BTN_LEFT);
    TPP_CHECK(tiny[0].pressed);
    TPP_CHECK_EQ_U64(tiny[1].code, 0xdeadbeefU);

    /* Reject tap past 220 ms duration. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1000), &c1_down, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1221), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Reject tap past 2.0 mm movement; lift recovers from TPP_TAP_DEAD to TPP_TAP_IDLE. */
    tpp_contact_t c1_far = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 52.05, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1400), &c1_down, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1430), &c1_far, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1460), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Disqualify during active scroll and momentum, then recover cleanly on lift. */
    tpp_tap_frame_ctx_t ctx_scrolling = make_ctx(2);
    ctx_scrolling.scroll_active = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1600), c2, 2, &ctx_scrolling, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1650), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    tpp_tap_frame_ctx_t ctx_mom = make_ctx(1);
    ctx_mom.had_momentum_before = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1800), &c1_down, 1, &ctx_mom, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1840), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Span-guarded eligible_fingers caps wide-span pairs without relying on tpp_mode_t. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(2000), c2, 2, &ctx_1f, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(2050), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);

    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(2100), c3, 3, &ctx_2f, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(2150), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
}

static void test_deferred_tap_drag_multitap_and_config_guards(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(true);
    tpp_event_button_t btns[4];
    tpp_tap_frame_ctx_t ctx_0f = make_ctx(0);
    tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);
    tpp_tap_frame_ctx_t ctx_2f = make_ctx(2);

    /* 1. tick() expires TPP_TAP_TAPPED at exact dt == 180 ms and emits [PRESS, RELEASE]. */
    enter_tapped(&tap, &cfg, TPP_MS(100), TPP_MS(150));
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, TPP_MS(329), btns, 4, NULL), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TAPPED);
    int n = tpp_tap_click_tick(&tap, &cfg, TPP_MS(330), btns, 4, NULL);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
    TPP_CHECK(!tpp_tap_click_needs_tick(&tap, &cfg));

    /* 2. step_contacts(n=0) agrees with tick() at exact dt == 180 ms. */
    enter_tapped(&tap, &cfg, TPP_MS(500), TPP_MS(550));
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(730), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 3. Finger landing at exact dt == 180 ms flushes first tap and starts fresh TPP_TAP_TOUCHING. */
    enter_tapped(&tap, &cfg, TPP_MS(1000), TPP_MS(1050));
    tpp_contact_t retouch = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1230), &retouch, 1, &ctx_1f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TOUCHING);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1270), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TAPPED);

    /* 4. Multi-finger landing during TAPPED flushes first tap and enters DEAD. */
    enter_tapped(&tap, &cfg, TPP_MS(1500), TPP_MS(1550));
    tpp_contact_t two[2] = {
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 45.0, 40.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 65.0, 40.0, 0.6),
    };
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1620), two, 2, &ctx_2f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    /* 5. Double-tap, triple-tap, and tap-tap-drag via DRAGGING_OR_DOUBLETAP -> TAPPED. */
    enter_dragging_or_doubletap(&tap, &cfg, TPP_MS(2000), TPP_MS(2040), TPP_MS(2110));
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(2150), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TAPPED);
    tpp_contact_t tap3 = tpp_make_contact(5, TPP_CONTACT_MAKE_TOUCH, 52.0, 40.0, 0.6);
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(2220), &tap3, 1, &ctx_1f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_DOUBLETAP);
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(2260), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TAPPED);
    n = tpp_tap_click_tick(&tap, &cfg, TPP_MS(2440), btns, 4, NULL);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 6. Stationary hold in DRAGGING_OR_DOUBLETAP promotes to DRAGGING on tick() past 220 ms. */
    enter_dragging_or_doubletap(&tap, &cfg, TPP_MS(3000), TPP_MS(3040), TPP_MS(3100));
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, TPP_MS(3320), btns, 4, NULL), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_DOUBLETAP);
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, TPP_MS(3321), btns, 4, NULL), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING);
    TPP_CHECK(!tpp_tap_click_needs_tick(&tap, &cfg));
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(3400), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 7. Multi-finger landing during DRAGGING releases BTN_LEFT immediately. */
    enter_confirmed_dragging(&tap, &cfg, TPP_MS(4000), TPP_MS(4040), TPP_MS(4100), TPP_MS(4130));
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(4160), two, 2, &ctx_2f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    /* 8. Config changes: disabling tap_to_click vs tap_drag mid-TAPPED / mid-TOUCHING / mid-DRAG. */
    tpp_config_t cfg_tap_off = cfg;
    cfg_tap_off.tap_to_click = false;
    tpp_config_t cfg_drag_off = cfg;
    cfg_drag_off.tap_drag = false;

    enter_tapped(&tap, &cfg, TPP_MS(4500), TPP_MS(4540));
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_tap_off, false, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    enter_tapped(&tap, &cfg, TPP_MS(4700), TPP_MS(4740));
    n = tpp_tap_click_on_config_change(&tap, &cfg_drag_off, false, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(5000), &retouch, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TOUCHING);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_drag_off, true, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TOUCHING);
    n = tpp_tap_click_step_contacts(&tap, &cfg_drag_off, TPP_MS(5040), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);

    enter_confirmed_dragging(&tap, &cfg, TPP_MS(5200), TPP_MS(5240), TPP_MS(5300), TPP_MS(5330));
    n = tpp_tap_click_step_contacts(&tap, &cfg_tap_off, TPP_MS(5360), &retouch, 1, &ctx_1f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
}

static void test_drag_lock_timeout_and_sticky(void) {
    tpp_tap_click_t tap;
    tpp_event_button_t btns[4];
    tpp_tap_frame_ctx_t ctx_0f = make_ctx(0);
    tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);

    /* 1. TIMEOUT drag-lock: lift keeps BTN_LEFT held, reposition resumes drag, expiry releases. */
    tpp_config_t cfg_to = make_cfg(true);
    cfg_to.tap_drag_lock = TPP_DRAG_LOCK_TIMEOUT;
    cfg_to.tap_drag_lock_timeout_s = 0.500;

    enter_confirmed_dragging(&tap, &cfg_to, TPP_MS(100), TPP_MS(140), TPP_MS(200), TPP_MS(230));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, TPP_MS(300), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
    TPP_CHECK(tpp_tap_click_needs_tick(&tap, &cfg_to));
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));

    tpp_contact_t repo_down = tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 20.0, 40.0, 0.6);
    tpp_contact_t repo_move = tpp_make_contact(10, TPP_CONTACT_TOUCHING, 25.0, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, TPP_MS(600), &repo_down, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_RELEASE);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, TPP_MS(630), &repo_move, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING);

    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, TPP_MS(700), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg_to, TPP_MS(1199), btns, 4, NULL), 0);
    int n = tpp_tap_click_tick(&tap, &cfg_to, TPP_MS(1200), btns, 4, NULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 2. Quick tap during TIMEOUT DRAGGING_WAIT releases immediately without waiting 500 ms. */
    enter_confirmed_dragging(&tap, &cfg_to, TPP_MS(2000), TPP_MS(2040), TPP_MS(2100), TPP_MS(2130));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, TPP_MS(2200), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, TPP_MS(2300), &repo_down, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_RELEASE);
    n = tpp_tap_click_step_contacts(&tap, &cfg_to, TPP_MS(2350), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 3. tap_drag_lock_timeout_s == 0.0 disables TIMEOUT drag-lock. */
    tpp_config_t cfg_zero_lock = cfg_to;
    cfg_zero_lock.tap_drag_lock_timeout_s = 0.0;
    enter_confirmed_dragging(&tap, &cfg_zero_lock, TPP_MS(3000), TPP_MS(3040), TPP_MS(3100), TPP_MS(3130));
    n = tpp_tap_click_step_contacts(&tap, &cfg_zero_lock, TPP_MS(3200), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 4. STICKY drag-lock: indefinite hold with needs_tick == false, quick tap releases. */
    tpp_config_t cfg_sticky = make_cfg(true);
    cfg_sticky.tap_drag_lock = TPP_DRAG_LOCK_STICKY;

    enter_confirmed_dragging(&tap, &cfg_sticky, TPP_MS(4000), TPP_MS(4040), TPP_MS(4100), TPP_MS(4130));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, TPP_MS(4200), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
    TPP_CHECK(!tpp_tap_click_needs_tick(&tap, &cfg_sticky));
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg_sticky, TPP_MS(14200), btns, 4, NULL), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, TPP_MS(14300), &repo_down, 1, &ctx_1f, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg_sticky, TPP_MS(14350), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 5. Disabling drag-lock mid-DRAGGING_WAIT releases; mid-DRAGGING_OR_RELEASE promotes to DRAGGING. */
    tpp_config_t cfg_no_lock = make_cfg(true);
    enter_confirmed_dragging(&tap, &cfg_sticky, TPP_MS(20000), TPP_MS(20040), TPP_MS(20100), TPP_MS(20130));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, TPP_MS(20200), NULL, 0, &ctx_0f, btns, 4), 0);
    n = tpp_tap_click_on_config_change(&tap, &cfg_no_lock, false, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    enter_confirmed_dragging(&tap, &cfg_sticky, TPP_MS(21000), TPP_MS(21040), TPP_MS(21100), TPP_MS(21130));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, TPP_MS(21200), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, TPP_MS(21300), &repo_down, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_RELEASE);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_no_lock, true, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING);
    n = tpp_tap_click_step_contacts(&tap, &cfg_no_lock, TPP_MS(21340), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
}

static void test_clickfinger_handoff_and_multibutton(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(true);
    tpp_event_button_t btns[4];
    tpp_click_notify_t notify = TPP_CLICK_NOTIFY_NONE;
    tpp_tap_frame_ctx_t ctx_0f = make_ctx(0);
    tpp_tap_button_ctx_t pad_1f = make_btn_ctx(1, true, NULL, 0);
    tpp_tap_button_ctx_t pad_2f = make_btn_ctx(2, true, NULL, 0);
    tpp_tap_button_ctx_t pad_3f = make_btn_ctx(3, true, NULL, 0);
    tpp_tap_button_ctx_t nonpad_1f = make_btn_ctx(1, false, NULL, 0);

    /* 1. Buttonpad 1/2/3-finger clickfinger routing and release tracking. */
    tpp_tap_click_init(&tap);
    int n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(10), &pad_1f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(20), &pad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_UP);

    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(30), &pad_2f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(40), &pad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);

    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(50), &pad_3f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(60), &pad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[0].pressed);

    /* Non-buttonpad passes BTN_MIDDLE through directly and accepts NULL click_notify_out. */
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(70), &nonpad_1f, TPP_BTN_MIDDLE, true, btns, 4, NULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(80), &nonpad_1f, TPP_BTN_MIDDLE, false, btns, 4, NULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[0].pressed);

    /* 2. Physical BTN_LEFT during TAPPED cancels pending tap and emits one press (no double-click). */
    enter_tapped(&tap, &cfg, TPP_MS(100), TPP_MS(140));
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(160), &pad_1f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(180), &pad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_UP);

    /* 3. Non-left physical click during TAPPED flushes [LEFT_PRESS, LEFT_RELEASE] then presses RIGHT. */
    enter_tapped(&tap, &cfg, TPP_MS(300), TPP_MS(340));
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(360), &pad_2f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 3);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[1].pressed);
    TPP_CHECK_EQ_U64(btns[2].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[2].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(380), &pad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);

    /* 4. Seamless BTN_LEFT handoff across DRAGGING_OR_DOUBLETAP, DRAGGING, and DRAGGING_WAIT. */
    enter_dragging_or_doubletap(&tap, &cfg, TPP_MS(500), TPP_MS(540), TPP_MS(600));
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(620), &pad_1f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(640), &pad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);

    tpp_config_t cfg_sticky = make_cfg(true);
    cfg_sticky.tap_drag_lock = TPP_DRAG_LOCK_STICKY;
    enter_confirmed_dragging(&tap, &cfg_sticky, TPP_MS(800), TPP_MS(840), TPP_MS(900), TPP_MS(930));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, TPP_MS(960), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
    n = tpp_tap_click_step_button(&tap, &cfg_sticky, TPP_MS(980), &pad_1f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    n = tpp_tap_click_step_button(&tap, &cfg_sticky, TPP_MS(1000), &pad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);

    /* 5. Non-left press mid-DRAGGING releases LEFT and presses RIGHT. */
    enter_confirmed_dragging(&tap, &cfg, TPP_MS(1500), TPP_MS(1540), TPP_MS(1600), TPP_MS(1630));
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1650), &pad_2f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[1].pressed);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1670), &pad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);

    /* 6. Multi-button non-buttonpad: independent BTN_LEFT and BTN_RIGHT press/release tracking. */
    tpp_tap_click_init(&tap);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1700), &nonpad_1f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1710), &nonpad_1f, TPP_BTN_RIGHT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[0].pressed);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1720), &nonpad_1f, TPP_BTN_RIGHT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1730), &nonpad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK(!tpp_tap_click_is_dragging(&tap));

    /* 7. cancel_all() emits nothing in TAPPED, and releases all held physical buttons. */
    enter_tapped(&tap, &cfg, TPP_MS(2000), TPP_MS(2040));
    TPP_CHECK_EQ_I64(tpp_tap_click_cancel_all(&tap, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(2100), &nonpad_1f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(2110), &nonpad_1f, TPP_BTN_RIGHT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    n = tpp_tap_click_cancel_all(&tap, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[1].pressed);
    TPP_CHECK(!tpp_tap_click_is_dragging(&tap));
}

static void test_button_areas_click_none_and_left_handed(void) {
    tpp_tap_click_t tap;
    tpp_event_button_t btns[4];
    tpp_click_notify_t notify = TPP_CLICK_NOTIFY_NONE;

    /* 1. BUTTON_AREAS (default 3-zone: left, middle [37.5%..62.5%], right, and main body). */
    tpp_config_t cfg_areas = make_cfg(false);
    cfg_areas.click_method = TPP_CLICK_METHOD_BUTTON_AREAS;

    tpp_tap_click_init(&tap);
    tpp_contact_t c_bl = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 20.0, 5.0, 0.6);
    tpp_contact_t c_bm = tpp_make_contact(2, TPP_CONTACT_TOUCHING, 60.0, 5.0, 0.6);
    tpp_contact_t c_br = tpp_make_contact(3, TPP_CONTACT_TOUCHING, 115.0, 3.0, 0.6);
    tpp_contact_t c_main = tpp_make_contact(4, TPP_CONTACT_TOUCHING, 100.0, 30.0, 0.6);

    tpp_tap_button_ctx_t ctx_bl = make_btn_ctx(1, true, &c_bl, 1);
    int n = tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(10), &ctx_bl, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(20), &ctx_bl, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    tpp_tap_button_ctx_t ctx_bm = make_btn_ctx(1, true, &c_bm, 1);
    n = tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(30), &ctx_bm, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(40), &ctx_bm, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    tpp_tap_button_ctx_t ctx_br = make_btn_ctx(1, true, &c_br, 1);
    n = tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(50), &ctx_br, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(60), &ctx_br, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    tpp_tap_button_ctx_t ctx_main = make_btn_ctx(1, true, &c_main, 1);
    n = tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(70), &ctx_main, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(80), &ctx_main, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    /* Lowest-Y contact in bottom strip wins when an upper finger is also down. */
    tpp_contact_t upper_and_br[2] = { c_main, c_br };
    tpp_tap_button_ctx_t ctx_two = make_btn_ctx(2, true, upper_and_br, 2);
    n = tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(90), &ctx_two, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(100), &ctx_two, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    /* Short pad (height = 50 mm -> strip_h = 7.5 mm): y = 8.5 mm is main body (LEFT). */
    tpp_contact_t c_short_main = tpp_make_contact(5, TPP_CONTACT_TOUCHING, 100.0, 8.5, 0.6);
    tpp_tap_button_ctx_t ctx_short = make_btn_ctx(1, true, &c_short_main, 1);
    ctx_short.pad_height_mm = 50.0;
    n = tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(110), &ctx_short, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(120), &ctx_short, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    /* 2. BUTTON_AREAS + left_handed: swaps bottom-left/bottom-right, keeps middle & main body. */
    tpp_config_t cfg_areas_lh = cfg_areas;
    cfg_areas_lh.left_handed = true;

    n = tpp_tap_click_step_button(&tap, &cfg_areas_lh, TPP_MS(130), &ctx_bl, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas_lh, TPP_MS(140), &ctx_bl, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    n = tpp_tap_click_step_button(&tap, &cfg_areas_lh, TPP_MS(150), &ctx_br, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas_lh, TPP_MS(160), &ctx_br, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    n = tpp_tap_click_step_button(&tap, &cfg_areas_lh, TPP_MS(170), &ctx_bm, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas_lh, TPP_MS(180), &ctx_bm, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    n = tpp_tap_click_step_button(&tap, &cfg_areas_lh, TPP_MS(190), &ctx_main, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas_lh, TPP_MS(200), &ctx_main, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    /* 3. BUTTON_AREAS + middle_button_emulation: center zone disappears, L+R halves emit MIDDLE. */
    tpp_config_t cfg_areas_mid = cfg_areas;
    cfg_areas_mid.middle_button_emulation = true;

    tpp_contact_t c_mid_left = tpp_make_contact(6, TPP_CONTACT_TOUCHING, 55.0, 5.0, 0.6);
    tpp_contact_t c_mid_right = tpp_make_contact(7, TPP_CONTACT_TOUCHING, 65.0, 5.0, 0.6);
    tpp_tap_button_ctx_t ctx_ml = make_btn_ctx(1, true, &c_mid_left, 1);
    n = tpp_tap_click_step_button(&tap, &cfg_areas_mid, TPP_MS(210), &ctx_ml, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas_mid, TPP_MS(220), &ctx_ml, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    tpp_tap_button_ctx_t ctx_mr = make_btn_ctx(1, true, &c_mid_right, 1);
    n = tpp_tap_click_step_button(&tap, &cfg_areas_mid, TPP_MS(230), &ctx_mr, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas_mid, TPP_MS(240), &ctx_mr, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    tpp_contact_t both_halves[2] = { c_bl, c_br };
    tpp_tap_button_ctx_t ctx_both = make_btn_ctx(2, true, both_halves, 2);
    n = tpp_tap_click_step_button(&tap, &cfg_areas_mid, TPP_MS(250), &ctx_both, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_areas_mid, TPP_MS(260), &ctx_both, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    /* 4. TPP_CLICK_METHOD_NONE always emits BTN_LEFT on clickpad regardless of fingers or area. */
    tpp_config_t cfg_none = make_cfg(false);
    cfg_none.click_method = TPP_CLICK_METHOD_NONE;
    cfg_none.left_handed = true;
    n = tpp_tap_click_step_button(&tap, &cfg_none, TPP_MS(270), &ctx_two, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_none, TPP_MS(280), &ctx_two, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    /* 5. left_handed does NOT swap clickfinger or tap-to-click, but DOES swap non-buttonpad switches. */
    tpp_config_t cfg_lh = make_cfg(false);
    cfg_lh.left_handed = true;
    tpp_tap_button_ctx_t pad_2f = make_btn_ctx(2, true, NULL, 0);
    n = tpp_tap_click_step_button(&tap, &cfg_lh, TPP_MS(300), &pad_2f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_lh, TPP_MS(310), &pad_2f, TPP_BTN_LEFT, false, btns, 4, &notify), 1);

    tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);
    tpp_tap_frame_ctx_t ctx_0f = make_ctx(0);
    /* Lift after the physical click so TPP_TAP_DEAD clears to TPP_TAP_IDLE before tapping. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lh, TPP_MS(315), NULL, 0, &ctx_0f, btns, 4), 0);
    tpp_contact_t tap1 = tpp_make_contact(9, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lh, TPP_MS(320), &tap1, 1, &ctx_1f, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg_lh, TPP_MS(360), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);

    tpp_tap_button_ctx_t nonpad = make_btn_ctx(1, false, NULL, 0);
    n = tpp_tap_click_step_button(&tap, &cfg_lh, TPP_MS(400), &nonpad, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);
    /* Toggling left_handed off mid-hold still releases the pressed virtual BTN_RIGHT. */
    tpp_config_t cfg_rh = make_cfg(false);
    n = tpp_tap_click_step_button(&tap, &cfg_rh, TPP_MS(420), &nonpad, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);

    n = tpp_tap_click_step_button(&tap, &cfg_lh, TPP_MS(440), &nonpad, TPP_BTN_RIGHT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    n = tpp_tap_click_step_button(&tap, &cfg_lh, TPP_MS(460), &nonpad, TPP_BTN_RIGHT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_UP);
}

static void test_middle_button_emulation_fsm(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(true);
    cfg.middle_button_emulation = true;
    tpp_event_button_t btns[8];
    tpp_click_notify_t notify = TPP_CLICK_NOTIFY_NONE;
    tpp_tap_button_ctx_t nonpad = make_btn_ctx(1, false, NULL, 0);

    /* 1. L then R within 50 ms (49 ms) emits BTN_MIDDLE; first lift releases, second lift is silent. */
    tpp_tap_click_init(&tap);
    int n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(100), &nonpad, TPP_BTN_LEFT, true, btns, 8, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_LEFT_MAYBE);
    TPP_CHECK(tpp_tap_click_needs_tick(&tap, &cfg));
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));

    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(149), &nonpad, TPP_BTN_RIGHT, true, btns, 8, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_BOTH);
    TPP_CHECK(!tpp_tap_click_needs_tick(&tap, &cfg));

    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(200), &nonpad, TPP_BTN_LEFT, false, btns, 8, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_LEFT_UP);

    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(210), &nonpad, TPP_BTN_RIGHT, false, btns, 8, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_IDLE);
    TPP_CHECK(!tpp_tap_click_is_dragging(&tap));

    /* 2. R then L within 50 ms, R lifts (RIGHT_UP), re-pressing R works while L stays absorbed. */
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(300), &nonpad, TPP_BTN_RIGHT, true, btns, 8, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_RIGHT_MAYBE);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(320), &nonpad, TPP_BTN_LEFT, true, btns, 8, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(350), &nonpad, TPP_BTN_RIGHT, false, btns, 8, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_RIGHT_UP);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(360), &nonpad, TPP_BTN_RIGHT, true, btns, 8, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[0].pressed);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(370), &nonpad, TPP_BTN_LEFT, false, btns, 8, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_IDLE);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(380), &nonpad, TPP_BTN_RIGHT, false, btns, 8, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);

    /* 3. Quick single click (< 50 ms) emits [PRESS, RELEASE] immediately on lift (and honors left_handed). */
    tpp_config_t cfg_lh = cfg;
    cfg_lh.left_handed = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_lh, TPP_MS(500), &nonpad, TPP_BTN_RIGHT, true, btns, 8, &notify), 0);
    n = tpp_tap_click_step_button(&tap, &cfg_lh, TPP_MS(530), &nonpad, TPP_BTN_RIGHT, false, btns, 8, &notify);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_IDLE);

    /* 4. Exact 50 ms timeout in tick() flushes pending press with click_notify == DOWN. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg, TPP_MS(700), &nonpad, TPP_BTN_LEFT, true, btns, 8, &notify), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, TPP_MS(749), btns, 8, &notify), 0);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_LEFT_MAYBE);
    n = tpp_tap_click_tick(&tap, &cfg, TPP_MS(750), btns, 8, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_IDLE);
    TPP_CHECK(!tpp_tap_click_needs_tick(&tap, &cfg));
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(800), &nonpad, TPP_BTN_LEFT, false, btns, 8, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_UP);

    /* 5. Exact 50 ms boundary in step_button() agrees with tick(): flushes LEFT and presses RIGHT. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg, TPP_MS(900), &nonpad, TPP_BTN_LEFT, true, btns, 8, &notify), 0);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(950), &nonpad, TPP_BTN_RIGHT, true, btns, 8, &notify);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.middle_emu_state, TPP_MIDDLE_IDLE);
    TPP_CHECK_EQ_I64(tpp_tap_click_cancel_all(&tap, btns, 8), 2);

    /* 6. Disabling middle_button_emulation mid-MAYBE flushes; mid-BOTH keeps MIDDLE until release. */
    tpp_config_t cfg_off = cfg;
    cfg_off.middle_button_emulation = false;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1100), &nonpad, TPP_BTN_LEFT, true, btns, 8, &notify), 0);
    n = tpp_tap_click_on_config_change(&tap, &cfg_off, false, btns, 8);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_off, TPP_MS(1120), &nonpad, TPP_BTN_LEFT, false, btns, 8, &notify), 1);

    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1200), &nonpad, TPP_BTN_LEFT, true, btns, 8, &notify), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1210), &nonpad, TPP_BTN_RIGHT, true, btns, 8, &notify), 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_off, false, btns, 8), 0);
    n = tpp_tap_click_cancel_all(&tap, btns, 8);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[0].pressed);

    /* 7. Mid-DRAGGING handoff (timeout flushes LEFT silently) vs chord abort (L+R releases LEFT, presses MIDDLE). */
    enter_confirmed_dragging(&tap, &cfg, TPP_MS(1400), TPP_MS(1440), TPP_MS(1500), TPP_MS(1530));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1560), &nonpad, TPP_BTN_LEFT, true, btns, 8, &notify), 0);
    n = tpp_tap_click_tick(&tap, &cfg, TPP_MS(1610), btns, 8, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1650), &nonpad, TPP_BTN_LEFT, false, btns, 8, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);

    enter_confirmed_dragging(&tap, &cfg, TPP_MS(1800), TPP_MS(1840), TPP_MS(1900), TPP_MS(1930));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1960), &nonpad, TPP_BTN_LEFT, true, btns, 8, &notify), 0);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(1980), &nonpad, TPP_BTN_RIGHT, true, btns, 8, &notify);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[1].pressed);
}

static void test_enable_tap_to_click_mid_physical_click_no_double_click(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg_off = make_cfg(false);
    cfg_off.tap_to_click = false;
    tpp_config_t cfg_on = make_cfg(false);
    tpp_event_button_t btns[4];
    tpp_click_notify_t notify = TPP_CLICK_NOTIFY_NONE;
    tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);
    tpp_tap_frame_ctx_t ctx_0f = make_ctx(0);
    tpp_tap_button_ctx_t pad_1f = make_btn_ctx(1, true, NULL, 0);

    tpp_tap_click_init(&tap);
    tpp_contact_t finger = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);

    /* 1. Physical click on a toggle UI that re-enables tap_to_click before finger lift. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_off, TPP_MS(100), &finger, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    int n = tpp_tap_click_step_button(&tap, &cfg_off, TPP_MS(108), &pad_1f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(btns[0].pressed);

    finger.state = TPP_CONTACT_TOUCHING;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_off, TPP_MS(116), &finger, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    n = tpp_tap_click_step_button(&tap, &cfg_off, TPP_MS(124), &pad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_on, true, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_on, TPP_MS(132), &finger, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_on, TPP_MS(148), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Subsequent fresh tap works normally. */
    tpp_contact_t fresh = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_on, TPP_MS(200), &fresh, 1, &ctx_1f, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg_on, TPP_MS(240), NULL, 0, &ctx_0f, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);

    /* 2. Enabling tap_to_click while a finger is already down (before first VSync tick) enters DEAD. */
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_on, true, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_on, TPP_MS(400), &fresh, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_on, TPP_MS(440), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
}

static void test_multifinger_drag_arbitration_and_handoff(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(false);
    tpp_config_t cfg_no_tap = cfg;
    cfg_no_tap.tap_to_click = false;
    tpp_event_button_t btns[4];
    tpp_click_notify_t notify = TPP_CLICK_NOTIFY_NONE;
    tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);
    tpp_tap_frame_ctx_t ctx_0f = make_ctx(0);
    tpp_tap_button_ctx_t pad_1f = make_btn_ctx(1, true, NULL, 0);
    tpp_tap_button_ctx_t nonpad_1f = make_btn_ctx(1, false, NULL, 0);
    tpp_contact_t finger = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);

    /* 1. Begin emits BTN_LEFT(true), survives tap_to_click = false, and end(consume_touch)
     *    releases BTN_LEFT(false) while consuming the touching finger until lift.
     */
    tpp_tap_click_init(&tap);
    int n = tpp_tap_click_begin_multifinger_drag(&tap, TPP_MS(50), btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_MULTIFINGER_DRAG);
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));
    TPP_CHECK(!tpp_tap_click_needs_tick(&tap, &cfg));

    /* Disabling tap_to_click does not release multifinger drag. */
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_no_tap, true, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_MULTIFINGER_DRAG);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_no_tap, TPP_MS(100), &finger, 1, &ctx_1f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_MULTIFINGER_DRAG);

    /* End with consume_touch enters DEAD so lifting the finger emits no synthetic tap. */
    n = tpp_tap_click_end_multifinger_drag(&tap, true, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(130), NULL, 0, &ctx_0f, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* End without consume_touch returns directly to IDLE. */
    TPP_REQUIRE(tpp_tap_click_begin_multifinger_drag(&tap, TPP_MS(150), btns, 4) == 1);
    n = tpp_tap_click_end_multifinger_drag(&tap, false, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 2. Physical BTN_LEFT hands off with zero duplicate press; physical BTN_RIGHT releases
     *    BTN_LEFT ahead of BTN_RIGHT(true).
     */
    TPP_REQUIRE(tpp_tap_click_begin_multifinger_drag(&tap, TPP_MS(180), btns, 4) == 1);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(200), &pad_1f, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    TPP_CHECK(tpp_tap_click_has_held_physical_button(&tap));
    /* While physical button is held, begin_multifinger_drag is ignored. */
    TPP_CHECK_EQ_I64(tpp_tap_click_begin_multifinger_drag(&tap, TPP_MS(210), btns, 4), 0);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(230), &pad_1f, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK(!tpp_tap_click_has_held_physical_button(&tap));

    TPP_REQUIRE(tpp_tap_click_begin_multifinger_drag(&tap, TPP_MS(280), btns, 4) == 1);
    n = tpp_tap_click_step_button(&tap, &cfg, TPP_MS(300), &nonpad_1f, TPP_BTN_RIGHT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[1].pressed);
    TPP_CHECK(tpp_tap_click_has_held_physical_button(&tap));
    TPP_CHECK_EQ_I64(tpp_tap_click_begin_multifinger_drag(&tap, TPP_MS(310), btns, 4), 0);
    tpp_tap_click_step_button(&tap, &cfg, TPP_MS(320), &nonpad_1f, TPP_BTN_RIGHT, false, btns, 4, &notify);

    /* 3. Cancel-all releases held multifinger drag cleanly. */
    TPP_REQUIRE(tpp_tap_click_begin_multifinger_drag(&tap, TPP_MS(350), btns, 4) == 1);
    n = tpp_tap_click_cancel_all(&tap, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
}

static void test_late_palm_lock_cancels_anchored_tap_and_drag(void) {
    tpp_tap_click_t tap;
    tpp_event_button_t btns[4];

    /* 1. Single contact locking as palm cancels TPP_TAP_TOUCHING without clicking
     *    under both tap_drag modes. A subsequent tap still clicks while the palm rests.
     */
    const bool drag_modes[2] = { false, true };
    for (int m = 0; m < 2; m++) {
        tpp_config_t cfg = make_cfg(drag_modes[m]);
        tpp_tap_click_init(&tap);

        tpp_contact_t palm = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 60.0, 40.0, 0.0);
        tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);
        TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(100), &palm, 1, &ctx_1f, btns, 4), 0);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TOUCHING);

        const int32_t locked_1[1] = { 1 };
        tpp_tap_frame_ctx_t ctx_palm_0f = make_ctx(0);
        ctx_palm_0f.palm_locked_ids = locked_1;
        ctx_palm_0f.n_palm_locked = 1;
        TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(120), NULL, 0, &ctx_palm_0f, btns, 4), 0);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
        TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, TPP_MS(400), btns, 4, NULL), 0);

        /* Deliberate tap from contact 2 succeeds while contact 1 remains palm-locked. */
        tpp_contact_t finger = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 45.0, 40.0, 0.6);
        tpp_tap_frame_ctx_t ctx_palm_1f = make_ctx(1);
        ctx_palm_1f.palm_locked_ids = locked_1;
        ctx_palm_1f.n_palm_locked = 1;
        TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(450), &finger, 1, &ctx_palm_1f, btns, 4), 0);
        int n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(490), NULL, 0, &ctx_palm_0f, btns, 4);
        if (drag_modes[m]) {
            TPP_CHECK_EQ_I64(n, 0);
            TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TAPPED);
            n = tpp_tap_click_tick(&tap, &cfg, TPP_MS(670), btns, 4, NULL);
        }
        TPP_REQUIRE(n == 2);
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(btns[0].pressed);
        TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[1].pressed);
    }

    /* 2. Multi-finger tap where one anchored contact locks as palm enters TPP_TAP_DEAD
     *    and emits no false right-click when the remaining finger lifts.
     */
    {
        tpp_config_t cfg = make_cfg(false);
        tpp_tap_click_init(&tap);

        tpp_contact_t c2[2] = {
            tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 45.0, 40.0, 0.6),
            tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 63.0, 40.0, 0.8),
        };
        tpp_tap_frame_ctx_t ctx_2f = make_ctx(2);
        TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(100), c2, 2, &ctx_2f, btns, 4), 0);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TOUCHING);

        const int32_t locked_2[1] = { 2 };
        tpp_tap_frame_ctx_t ctx_1f_palm = make_ctx(1);
        ctx_1f_palm.palm_locked_ids = locked_2;
        ctx_1f_palm.n_palm_locked = 1;
        tpp_contact_t c1 = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 45.0, 40.0, 0.6);
        TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(120), &c1, 1, &ctx_1f_palm, btns, 4), 0);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

        tpp_tap_frame_ctx_t ctx_0f_palm = make_ctx(0);
        ctx_0f_palm.palm_locked_ids = locked_2;
        ctx_0f_palm.n_palm_locked = 1;
        TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(140), NULL, 0, &ctx_0f_palm, btns, 4), 0);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
    }

    /* 3. Late palm-lock releases held drag immediately across DRAGGING_OR_DOUBLETAP,
     *    DRAGGING under sticky drag-lock, and DRAGGING_OR_RELEASE.
     */
    {
        tpp_config_t cfg = make_cfg(true);
        const int32_t locked_2[1] = { 2 };
        tpp_tap_frame_ctx_t ctx_0f_palm = make_ctx(0);
        ctx_0f_palm.palm_locked_ids = locked_2;
        ctx_0f_palm.n_palm_locked = 1;

        enter_dragging_or_doubletap(&tap, &cfg, TPP_MS(100), TPP_MS(140), TPP_MS(200));
        int n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(220), NULL, 0, &ctx_0f_palm, btns, 4);
        TPP_REQUIRE(n == 1);
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[0].pressed);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
        TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, TPP_MS(500), btns, 4, NULL), 0);

        cfg.tap_drag_lock = TPP_DRAG_LOCK_STICKY;
        enter_confirmed_dragging(&tap, &cfg, TPP_MS(600), TPP_MS(640), TPP_MS(700), TPP_MS(740));
        n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(760), NULL, 0, &ctx_0f_palm, btns, 4);
        TPP_REQUIRE(n == 1);
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[0].pressed);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

        /* Aborting held drag while another contact remains down enters TPP_TAP_DEAD. */
        enter_confirmed_dragging(&tap, &cfg, TPP_MS(900), TPP_MS(940), TPP_MS(1000), TPP_MS(1040));
        tpp_contact_t other = tpp_make_contact(5, TPP_CONTACT_MAKE_TOUCH, 80.0, 40.0, 0.6);
        tpp_tap_frame_ctx_t ctx_1f_palm = make_ctx(1);
        ctx_1f_palm.palm_locked_ids = locked_2;
        ctx_1f_palm.n_palm_locked = 1;
        n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1060), &other, 1, &ctx_1f_palm, btns, 4);
        TPP_REQUIRE(n == 1);
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[0].pressed);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

        /* Late palm-lock in DRAGGING_OR_RELEASE releases BTN_LEFT and resets to IDLE. */
        enter_confirmed_dragging(&tap, &cfg, TPP_MS(1200), TPP_MS(1240), TPP_MS(1300), TPP_MS(1340));
        tpp_tap_frame_ctx_t ctx_0f = make_ctx(0);
        tpp_tap_frame_ctx_t ctx_1f = make_ctx(1);
        TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1380), NULL, 0, &ctx_0f, btns, 4), 0);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
        tpp_contact_t retouch = tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
        TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1420), &retouch, 1, &ctx_1f, btns, 4), 0);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_RELEASE);
        const int32_t locked_3[1] = { 3 };
        tpp_tap_frame_ctx_t ctx_0f_palm3 = make_ctx(0);
        ctx_0f_palm3.palm_locked_ids = locked_3;
        ctx_0f_palm3.n_palm_locked = 1;
        n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(1440), NULL, 0, &ctx_0f_palm3, btns, 4);
        TPP_REQUIRE(n == 1);
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[0].pressed);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
    }

    /* 4. An unrelated resting palm does not interfere with an active tap-and-drag. */
    {
        tpp_config_t cfg = make_cfg(true);
        const int32_t locked_99[1] = { 99 };
        tpp_tap_frame_ctx_t ctx_1f_rest = make_ctx(1);
        ctx_1f_rest.palm_locked_ids = locked_99;
        ctx_1f_rest.n_palm_locked = 1;
        tpp_tap_frame_ctx_t ctx_0f_rest = make_ctx(0);
        ctx_0f_rest.palm_locked_ids = locked_99;
        ctx_0f_rest.n_palm_locked = 1;

        enter_confirmed_dragging(&tap, &cfg, TPP_MS(100), TPP_MS(140), TPP_MS(200), TPP_MS(240));
        tpp_contact_t moving = tpp_make_contact(2, TPP_CONTACT_TOUCHING, 60.0, 40.0, 0.6);
        TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(260), &moving, 1, &ctx_1f_rest, btns, 4), 0);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING);
        int n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(300), NULL, 0, &ctx_0f_rest, btns, 4);
        TPP_REQUIRE(n == 1);
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[0].pressed);
        TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
    }
}

static void test_tap_verify_wait_early_release_cancel_and_fail_open(void) {
    tpp_tap_click_t tap;
    tpp_event_button_t btns[4];
    tpp_config_t cfg = make_cfg(false); /* tap_drag disabled */

    /* 1. verify_window_ns == 0 emits immediately on lift (never enters VERIFY_WAIT). */
    tpp_tap_click_init(&tap);
    tpp_contact_t c1 = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_tap_frame_ctx_t ctx1 = make_ctx(1);
    tpp_tap_frame_ctx_t ctx0 = make_ctx(0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(100), &c1, 1, &ctx1, btns, 4), 0);
    int n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(122), NULL, 0, &ctx0, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 2. With verify_window_ns = 65 ms, a 22 ms lift enters VERIFY_WAIT and early-releases on clean telemetry. */
    tpp_tap_click_init(&tap);
    ctx1.verify_window_ns = TPP_MS(65);
    ctx0.verify_window_ns = TPP_MS(65);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(200), &c1, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(222), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_VERIFY_WAIT);
    TPP_CHECK(tpp_tap_click_needs_tick(&tap, &cfg));
    n = tpp_tap_click_on_telemetry(&tap, TPP_MS(240), 1, false, false, NULL, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 3. Palm telemetry during VERIFY_WAIT cancels silently with zero button events. */
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(300), &c1, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(322), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_VERIFY_WAIT);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_telemetry(&tap, TPP_MS(340), 1, true, false, NULL, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, TPP_MS(500), btns, 4, NULL), 0);

    /* 4. Deadline expiry fails open and emits the pending click. */
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(400), &c1, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(422), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, TPP_MS(464), btns, 4, NULL), 0);
    n = tpp_tap_click_tick(&tap, &cfg, TPP_MS(465), btns, 4, NULL);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 5. Second landing, physical click, or multifinger drag flushes; disable/reset drops silently. */
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(500), &c1, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(522), NULL, 0, &ctx0, btns, 4), 0);
    tpp_contact_t c2 = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(535), &c2, 1, &ctx1, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TOUCHING);

    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(555), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_VERIFY_WAIT);
    tpp_config_t cfg_off = cfg;
    cfg_off.tap_to_click = false;
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_off, false, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(700), &c1, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(722), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_cancel_all(&tap, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 6. Multifinger drag begin flushes pending VERIFY_WAIT click ahead of drag BTN_LEFT press
     *    and preserves the supplied t_ns on the flushed TAP_COMMITTED record.
     */
    tpp_log_ring_t mf_ring;
    tpp_log_ring_init(&mf_ring);
    tpp_log_ring_set_filter(&mf_ring, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP);
    tpp_tap_click_init(&tap);
    tpp_tap_click_set_log(&tap, &mf_ring);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(800), &c1, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(822), NULL, 0, &ctx0, btns, 4), 0);
    n = tpp_tap_click_begin_multifinger_drag(&tap, TPP_MS(840), btns, 4);
    TPP_REQUIRE(n == 3);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed && btns[2].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_MULTIFINGER_DRAG);
    tpp_log_record_t mf_recs[TPP_LOG_RING_CAPACITY];
    uint32_t mf_n = drain_ring_no_drop(&mf_ring, mf_recs);
    TPP_REQUIRE(mf_n == 2U);
    TPP_CHECK_EQ_U64(mf_recs[1].kind, TPP_LOG_TAP_COMMITTED);
    TPP_CHECK_EQ_U64(mf_recs[1].t_ns, TPP_MS(840));
    TPP_CHECK_EQ_U64(mf_recs[1].data.tap_commit.commit_path, TPP_LOG_TAP_COMMIT_FLUSHED);
}

static void test_dead_state_clears_anchors_and_nonfinite_guards(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(false);
    tpp_event_button_t btns[4];
    tpp_tap_frame_ctx_t ctx1 = make_ctx(1);
    tpp_tap_frame_ctx_t ctx0 = make_ctx(0);
    tpp_contact_t down = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);

    /* 1. Move-exceeded disqualification clears anchors immediately upon entering TPP_TAP_DEAD. */
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(100), &down, 1, &ctx1, btns, 4), 0);
    TPP_CHECK(tpp_tap_click_has_anchor(&tap, 1));
    tpp_contact_t moved = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 53.0, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(120), &moved, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK(!tpp_tap_click_has_anchor(&tap, 1));

    /* 2. Duration-exceeded disqualification clears anchors immediately upon entering TPP_TAP_DEAD. */
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(200), &down, 1, &ctx1, btns, 4), 0);
    TPP_CHECK(tpp_tap_click_has_anchor(&tap, 1));
    tpp_contact_t still = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 50.0, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(430), &still, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK(!tpp_tap_click_has_anchor(&tap, 1));

    /* 3. Physical click or middle-emu MAYBE during TOUCHING clears anchors in TPP_TAP_DEAD. */
    tpp_tap_button_ctx_t pad_1f = make_btn_ctx(1, true, &down, 1);
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(500), &down, 1, &ctx1, btns, 4), 0);
    TPP_CHECK(tpp_tap_click_has_anchor(&tap, 1));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg, TPP_MS(510), &pad_1f, TPP_BTN_LEFT, true, btns, 4, NULL), 1);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK(!tpp_tap_click_has_anchor(&tap, 1));

    tpp_config_t cfg_mid = cfg;
    cfg_mid.middle_button_emulation = true;
    tpp_tap_button_ctx_t nonpad_1f = make_btn_ctx(1, false, &down, 1);
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_mid, TPP_MS(600), &down, 1, &ctx1, btns, 4), 0);
    TPP_CHECK(tpp_tap_click_has_anchor(&tap, 1));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, &cfg_mid, TPP_MS(610), &nonpad_1f, TPP_BTN_LEFT, true, btns, 4, NULL), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK(!tpp_tap_click_has_anchor(&tap, 1));

    /* 4. NaN coordinates during TOUCHING disqualify to DEAD instead of passing move threshold. */
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(700), &down, 1, &ctx1, btns, 4), 0);
    tpp_contact_t bad_move = tpp_make_contact(1, TPP_CONTACT_TOUCHING, NAN, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(710), &bad_move, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(720), NULL, 0, &ctx0, btns, 4), 0);

    /* 5. Button areas reject non-finite pad dimensions and skip contacts with NaN coordinates. */
    tpp_config_t cfg_areas = make_cfg(false);
    cfg_areas.click_method = TPP_CLICK_METHOD_BUTTON_AREAS;
    tpp_contact_t br = tpp_make_contact(2, TPP_CONTACT_TOUCHING, 110.0, 3.0, 0.6);
    tpp_tap_button_ctx_t bad_pad = make_btn_ctx(1, true, &br, 1);
    bad_pad.pad_width_mm = NAN;
    tpp_tap_click_init(&tap);
    int n = tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(800), &bad_pad, TPP_BTN_LEFT, true, btns, 4, NULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(810), &bad_pad, TPP_BTN_LEFT, false, btns, 4, NULL);

    bad_pad.pad_width_mm = 120.0;
    bad_pad.pad_height_mm = INFINITY;
    n = tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(820), &bad_pad, TPP_BTN_LEFT, true, btns, 4, NULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(830), &bad_pad, TPP_BTN_LEFT, false, btns, 4, NULL);

    tpp_contact_t nan_and_br[2] = {
        tpp_make_contact(3, TPP_CONTACT_TOUCHING, NAN, 1.0, 0.6),
        br,
    };
    tpp_tap_button_ctx_t mixed = make_btn_ctx(2, true, nan_and_br, 2);
    n = tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(840), &mixed, TPP_BTN_LEFT, true, btns, 4, NULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    tpp_tap_click_step_button(&tap, &cfg_areas, TPP_MS(850), &mixed, TPP_BTN_LEFT, false, btns, 4, NULL);
}

static void test_pending_verify_info_and_query_helpers(void) {
    tpp_config_t cfg = make_cfg(true);
    TPP_CHECK(!tpp_tap_click_tap_drag_enabled(NULL));
    TPP_CHECK(tpp_tap_click_tap_drag_enabled(&cfg));
    cfg.tap_drag = false;
    TPP_CHECK(!tpp_tap_click_tap_drag_enabled(&cfg));
    cfg.tap_drag = true;
    cfg.tap_drag_timeout_s = 0.0;
    TPP_CHECK(!tpp_tap_click_tap_drag_enabled(&cfg));
    cfg.tap_drag_timeout_s = 0.180;

    tpp_tap_click_t tap;
    tpp_tap_click_init(&tap);
    TPP_CHECK(!tpp_tap_click_is_idle(NULL));
    TPP_CHECK(tpp_tap_click_is_idle(&tap));

    tpp_tap_verify_info_t info;
    TPP_CHECK(!tpp_tap_click_pending_verify_info(NULL, TPP_MS(400), TPP_MS(180), &info));
    TPP_CHECK(!tpp_tap_click_pending_verify_info(&tap, TPP_MS(400), TPP_MS(180), NULL));
    TPP_CHECK(!tpp_tap_click_pending_verify_info(&tap, TPP_MS(400), TPP_MS(180), &info));

    tpp_event_button_t btns[4];
    tpp_tap_frame_ctx_t ctx1 = make_ctx(1);
    tpp_tap_frame_ctx_t ctx0 = make_ctx(0);
    tpp_contact_t down = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);

    /* TOUCHING reports anchors, touchdown_ns, and saturating deadline. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(100), &down, 1, &ctx1, btns, 4), 0);
    TPP_CHECK(!tpp_tap_click_is_idle(&tap));
    TPP_REQUIRE(tpp_tap_click_pending_verify_info(&tap, TPP_MS(400), TPP_MS(180), &info));
    TPP_CHECK_EQ_U64(info.touchdown_ns, TPP_MS(100));
    TPP_CHECK_EQ_U64(info.deadline_ns, TPP_MS(500));
    TPP_CHECK_EQ_I64(info.n_anchors, 1);
    TPP_CHECK_EQ_I64(info.anchors[0].id, 1);
    TPP_REQUIRE(tpp_tap_click_pending_verify_info(&tap, UINT64_MAX - TPP_MS(50), TPP_MS(180), &info));
    TPP_CHECK_EQ_U64(info.deadline_ns, UINT64_MAX);

    /* TAPPED reports lift_ns + tap_drag_ns. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(130), NULL, 0, &ctx0, btns, 4), 0);
    TPP_REQUIRE(tpp_tap_click_pending_verify_info(&tap, TPP_MS(400), TPP_MS(180), &info));
    TPP_CHECK_EQ_U64(info.touchdown_ns, TPP_MS(100));
    TPP_CHECK_EQ_U64(info.deadline_ns, TPP_MS(310));
    TPP_CHECK_EQ_I64(info.n_anchors, 1);

    /* DRAGGING_OR_DOUBLETAP / DRAGGING return false. */
    tpp_contact_t re = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(200), &re, 1, &ctx1, btns, 4), 1);
    TPP_CHECK(!tpp_tap_click_pending_verify_info(&tap, TPP_MS(400), TPP_MS(180), &info));
    tpp_contact_t drag = tpp_make_contact(2, TPP_CONTACT_TOUCHING, 60.0, 40.0, 0.0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(220), &drag, 1, &ctx1, btns, 4), 0);
    TPP_CHECK(!tpp_tap_click_pending_verify_info(&tap, TPP_MS(400), TPP_MS(180), &info));

    /* VERIFY_WAIT reports verify_deadline_ns. */
    tpp_config_t cfg_nodrag = make_cfg(false);
    tpp_tap_click_init(&tap);
    ctx1.verify_window_ns = TPP_MS(70);
    ctx0.verify_window_ns = TPP_MS(70);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_nodrag, TPP_MS(500), &down, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_nodrag, TPP_MS(520), NULL, 0, &ctx0, btns, 4), 0);
    TPP_REQUIRE(tpp_tap_click_pending_verify_info(&tap, TPP_MS(400), 0ULL, &info));
    TPP_CHECK_EQ_U64(info.touchdown_ns, TPP_MS(500));
    TPP_CHECK_EQ_U64(info.deadline_ns, TPP_MS(570));

    /* DEAD returns false. */
    tpp_tap_click_init(&tap);
    tpp_tap_frame_ctx_t ctx_scroll = make_ctx(1);
    ctx_scroll.scroll_active = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(600), &down, 1, &ctx_scroll, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK(!tpp_tap_click_pending_verify_info(&tap, TPP_MS(400), TPP_MS(180), &info));
}

static void test_tap_click_standalone_log_records(void) {
    tpp_config_t cfg = make_cfg(false);

    tpp_tap_click_t tap;
    tpp_log_ring_t ring;
    tpp_log_ring_init(&ring);
    tpp_log_ring_set_filter(&ring, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP);
    tpp_tap_click_init(&tap);
    tpp_tap_click_set_log(&tap, &ring);

    tpp_contact_t c1 = tpp_make_contact(7, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    tpp_tap_frame_ctx_t ctx1 = make_ctx(1);
    tpp_tap_frame_ctx_t ctx0 = make_ctx(0);
    ctx1.verify_window_ns = TPP_MS(65);
    ctx0.verify_window_ns = TPP_MS(65);
    tpp_event_button_t btns[4];

    /* 1. Enter VERIFY_WAIT then early-release via clean async telemetry with merged metrics. */
    tpp_contact_telemetry_t clean_tel;
    memset(&clean_tel, 0, sizeof(clean_tel));
    clean_tel.contact_id = 7;
    clean_tel.sample_time_ns = TPP_MS(135);
    clean_tel.flags = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    clean_tel.major_mm = 7.5;
    clean_tel.minor_mm = 5.0;
    clean_tel.pressure = 0.25;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(100), &c1, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(120), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_telemetry(&tap, TPP_MS(135), 7, false, false, &clean_tel, btns, 4), 2);

    /* 2. Next tap cancelled asynchronously as palm. */
    tpp_contact_t c2 = tpp_make_contact(8, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(200), &c2, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(215), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_telemetry(&tap, TPP_MS(230), 8, true, false, NULL, btns, 4), 0);

    /* 3. Verify-wait fail-open timeout logs TAP_COMMITTED with VERIFY_TIMEOUT and verified=false. */
    tpp_contact_t c3 = tpp_make_contact(9, TPP_CONTACT_MAKE_TOUCH, 32.0, 18.0, 0.45);
    ctx1.has_last_key = true;
    ctx1.dt_since_key_s = 0.420;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(300), &c3, 1, &ctx1, btns, 4), 0);
    tpp_contact_t c3_move = tpp_make_contact(9, TPP_CONTACT_TOUCHING, 32.5, 18.0, 0.55);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(310), &c3_move, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(320), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, TPP_MS(365), btns, 4, NULL), 2);

    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];
    uint32_t n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 6U);

    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TAP_VERIFY_WAIT);
    TPP_CHECK_EQ_I64(recs[0].contact_id, 7);
    TPP_CHECK_EQ_U64(recs[0].t_ns, TPP_MS(120));
    TPP_CHECK_EQ_U64(recs[0].data.tap_verify.button_code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_U64(recs[0].data.tap_verify.deadline_ns, TPP_MS(165));

    TPP_CHECK_EQ_U64(recs[1].kind, TPP_LOG_TAP_COMMITTED);
    TPP_CHECK_EQ_I64(recs[1].contact_id, 7);
    TPP_CHECK_EQ_U64(recs[1].t_ns, TPP_MS(135));
    TPP_CHECK_EQ_U64(recs[1].data.tap_commit.commit_path, TPP_LOG_TAP_COMMIT_EARLY_RELEASE);
    TPP_CHECK_EQ_U64(recs[1].data.tap_commit.button_code, TPP_BTN_LEFT);
    TPP_CHECK_EQ_U64(recs[1].data.tap_commit.fingers, 1U);
    TPP_CHECK(recs[1].data.tap_commit.verified);
    TPP_CHECK(!recs[1].data.tap_commit.has_last_key);
    TPP_CHECK_NEAR(recs[1].data.tap_commit.x_mm, 50.0, 1e-4);
    TPP_CHECK_NEAR(recs[1].data.tap_commit.y_mm, 40.0, 1e-4);
    TPP_CHECK_NEAR(recs[1].data.tap_commit.major_mm, 7.5, 1e-4);
    TPP_CHECK_NEAR(recs[1].data.tap_commit.pressure, 0.25, 1e-4);
    TPP_CHECK_NEAR(recs[1].data.tap_commit.duration_s, 0.020, 1e-4);
    TPP_CHECK_EQ_U64(recs[1].data.tap_commit.flags &
                         (TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE),
                     TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE);

    TPP_CHECK_EQ_U64(recs[2].kind, TPP_LOG_TAP_VERIFY_WAIT);
    TPP_CHECK_EQ_U64(recs[3].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_I64(recs[3].contact_id, 8);
    TPP_CHECK_EQ_U64(recs[3].t_ns, TPP_MS(230));
    TPP_CHECK_EQ_U64(recs[3].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_ASYNC_PALM);

    TPP_CHECK_EQ_U64(recs[4].kind, TPP_LOG_TAP_VERIFY_WAIT);
    TPP_CHECK_EQ_U64(recs[5].kind, TPP_LOG_TAP_COMMITTED);
    TPP_CHECK_EQ_I64(recs[5].contact_id, 9);
    TPP_CHECK_EQ_U64(recs[5].t_ns, TPP_MS(365));
    TPP_CHECK_EQ_U64(recs[5].data.tap_commit.commit_path, TPP_LOG_TAP_COMMIT_VERIFY_TIMEOUT);
    TPP_CHECK(!recs[5].data.tap_commit.verified);
    TPP_CHECK(recs[5].data.tap_commit.has_last_key);
    TPP_CHECK_NEAR(recs[5].data.tap_commit.dt_since_key_s, 0.420, 1e-4);
    TPP_CHECK_NEAR(recs[5].data.tap_commit.major_mm, 0.55, 1e-4);
    TPP_CHECK_NEAR(recs[5].data.tap_commit.travel_mm, 0.5, 1e-4);
    TPP_CHECK_NEAR(recs[5].data.tap_commit.duration_s, 0.020, 1e-4);

    /* 4. Immediate commit (verify_window_ns == 0). */
    ctx1.verify_window_ns = 0ULL;
    ctx0.verify_window_ns = 0ULL;
    ctx1.has_last_key = false;
    tpp_contact_t c4 = tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 60.0, 25.0, 0.4);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(500), &c4, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(515), NULL, 0, &ctx0, btns, 4), 2);
    n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 1U);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TAP_COMMITTED);
    TPP_CHECK_EQ_I64(recs[0].contact_id, 10);
    TPP_CHECK_EQ_U64(recs[0].data.tap_commit.commit_path, TPP_LOG_TAP_COMMIT_IMMEDIATE);
    TPP_CHECK_NEAR(recs[0].data.tap_commit.duration_s, 0.015, 1e-4);

    /* 5. Tap-drag enabled: double-tap preserves second tap anchor on TAPPED_TIMEOUT, and
     *    non-left physical press during TAPPED logs FLUSHED. */
    tpp_config_t cfg_drag = make_cfg(true);
    tpp_contact_t d1 = tpp_make_contact(11, TPP_CONTACT_MAKE_TOUCH, 40.0, 30.0, 0.4);
    tpp_contact_t d2 = tpp_make_contact(12, TPP_CONTACT_MAKE_TOUCH, 42.0, 31.0, 0.5);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_drag, TPP_MS(600), &d1, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_drag, TPP_MS(620), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_drag, TPP_MS(660), &d2, 1, &ctx1, btns, 4), 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_drag, TPP_MS(685), NULL, 0, &ctx0, btns, 4), 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg_drag, TPP_MS(865), btns, 4, NULL), 2);
    n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 1U);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TAP_COMMITTED);
    TPP_CHECK_EQ_I64(recs[0].contact_id, 12);
    TPP_CHECK_EQ_U64(recs[0].data.tap_commit.commit_path, TPP_LOG_TAP_COMMIT_TAPPED_TIMEOUT);
    TPP_CHECK_NEAR(recs[0].data.tap_commit.x_mm, 42.0, 1e-4);
    TPP_CHECK_NEAR(recs[0].data.tap_commit.y_mm, 31.0, 1e-4);
    TPP_CHECK_NEAR(recs[0].data.tap_commit.duration_s, 0.025, 1e-4);

    tpp_contact_t d3 = tpp_make_contact(13, TPP_CONTACT_MAKE_TOUCH, 45.0, 35.0, 0.4);
    tpp_tap_button_ctx_t nonpad = make_btn_ctx(0, false, NULL, 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_drag, TPP_MS(900), &d3, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_drag, TPP_MS(915), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(
        tpp_tap_click_step_button(&tap, &cfg_drag, TPP_MS(930), &nonpad, TPP_BTN_RIGHT, true, btns, 4, NULL),
        3);
    n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 1U);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TAP_COMMITTED);
    TPP_CHECK_EQ_I64(recs[0].contact_id, 13);
    TPP_CHECK_EQ_U64(recs[0].t_ns, TPP_MS(930));
    TPP_CHECK_EQ_U64(recs[0].data.tap_commit.commit_path, TPP_LOG_TAP_COMMIT_FLUSHED);
}

static void test_tap_cancel_logging_button_travel_and_config(void) {
    tpp_tap_click_t tap;
    tpp_log_ring_t ring;
    tpp_log_ring_init(&ring);
    tpp_log_ring_set_filter(&ring, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP);
    tpp_tap_click_init(&tap);
    tpp_tap_click_set_log(&tap, &ring);

    tpp_config_t cfg = make_cfg(false);
    tpp_tap_frame_ctx_t ctx1 = make_ctx(1);
    tpp_tap_frame_ctx_t ctx0 = make_ctx(0);
    tpp_event_button_t btns[4];
    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];

    /* 1. Physical click during TOUCHING logs CANCEL_BUTTON with real travel_mm and duration_s. */
    tpp_contact_t c1 = tpp_make_contact(20, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_contact_t c1_step = tpp_make_contact(20, TPP_CONTACT_TOUCHING, 50.8, 40.0, 0.5);
    tpp_tap_button_ctx_t pad_1f = make_btn_ctx(1, true, &c1_step, 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(100), &c1, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(120), &c1_step, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(
        tpp_tap_click_step_button(&tap, &cfg, TPP_MS(145), &pad_1f, TPP_BTN_LEFT, true, btns, 4, NULL), 1);
    TPP_CHECK_EQ_I64(
        tpp_tap_click_step_button(&tap, &cfg, TPP_MS(160), &pad_1f, TPP_BTN_LEFT, false, btns, 4, NULL), 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(170), NULL, 0, &ctx0, btns, 4), 0);

    uint32_t n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 1U);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_I64(recs[0].contact_id, 20);
    TPP_CHECK_EQ_U64(recs[0].t_ns, TPP_MS(145));
    TPP_CHECK_EQ_U64(recs[0].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_BUTTON);
    TPP_CHECK_NEAR(recs[0].data.tap_cancel.travel_mm, 0.8, 1e-6);
    TPP_CHECK_NEAR(recs[0].data.tap_cancel.duration_s, 0.045, 1e-6);

    /* 2. Absorbed physical left click during TAPPED logs CANCEL_BUTTON (not COMMITTED). */
    tpp_config_t cfg_drag = make_cfg(true);
    tpp_contact_t c2 = tpp_make_contact(21, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_tap_button_ctx_t nonpad = make_btn_ctx(0, false, NULL, 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_drag, TPP_MS(200), &c2, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_drag, TPP_MS(220), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(
        tpp_tap_click_step_button(&tap, &cfg_drag, TPP_MS(250), &nonpad, TPP_BTN_LEFT, true, btns, 4, NULL), 1);
    TPP_CHECK_EQ_I64(
        tpp_tap_click_step_button(&tap, &cfg_drag, TPP_MS(260), &nonpad, TPP_BTN_LEFT, false, btns, 4, NULL), 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_drag, TPP_MS(270), NULL, 0, &ctx0, btns, 4), 0);

    n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 1U);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_I64(recs[0].contact_id, 21);
    TPP_CHECK_EQ_U64(recs[0].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_BUTTON);

    /* 3. Absorbed physical left click during VERIFY_WAIT logs CANCEL_BUTTON. */
    ctx1.verify_window_ns = TPP_MS(65);
    ctx0.verify_window_ns = TPP_MS(65);
    tpp_contact_t c3 = tpp_make_contact(22, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(300), &c3, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(320), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(
        tpp_tap_click_step_button(&tap, &cfg, TPP_MS(335), &nonpad, TPP_BTN_LEFT, true, btns, 4, NULL), 1);
    TPP_CHECK_EQ_I64(
        tpp_tap_click_step_button(&tap, &cfg, TPP_MS(345), &nonpad, TPP_BTN_LEFT, false, btns, 4, NULL), 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(355), NULL, 0, &ctx0, btns, 4), 0);

    n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 2U);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TAP_VERIFY_WAIT);
    TPP_CHECK_EQ_U64(recs[1].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_I64(recs[1].contact_id, 22);
    TPP_CHECK_EQ_U64(recs[1].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_BUTTON);

    /* 4. Middle-button emulation MAYBE during TOUCHING logs CANCEL_BUTTON once. */
    ctx1.verify_window_ns = 0ULL;
    ctx0.verify_window_ns = 0ULL;
    tpp_config_t cfg_mid = cfg;
    cfg_mid.middle_button_emulation = true;
    tpp_contact_t c4 = tpp_make_contact(23, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_tap_button_ctx_t nonpad_1f = make_btn_ctx(1, false, &c4, 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_mid, TPP_MS(400), &c4, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(
        tpp_tap_click_step_button(&tap, &cfg_mid, TPP_MS(415), &nonpad_1f, TPP_BTN_LEFT, true, btns, 4, NULL), 0);
    /* Releasing flushes apply_resolved_press from DEAD and must not log a second cancel. */
    TPP_CHECK_EQ_I64(
        tpp_tap_click_step_button(&tap, &cfg_mid, TPP_MS(425), &nonpad_1f, TPP_BTN_LEFT, false, btns, 4, NULL), 2);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_mid, TPP_MS(435), NULL, 0, &ctx0, btns, 4), 0);

    n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 1U);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_I64(recs[0].contact_id, 23);
    TPP_CHECK_EQ_U64(recs[0].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_BUTTON);

    /* 5. Duration and palm cancels preserve real travel_mm from anchors. */
    tpp_contact_t c5 = tpp_make_contact(24, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_contact_t c5_move = tpp_make_contact(24, TPP_CONTACT_TOUCHING, 50.6, 40.0, 0.5);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(500), &c5, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(520), &c5_move, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(750), &c5_move, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(760), NULL, 0, &ctx0, btns, 4), 0);

    tpp_contact_t c6 = tpp_make_contact(25, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_contact_t c6_move = tpp_make_contact(25, TPP_CONTACT_TOUCHING, 50.9, 40.0, 0.5);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(800), &c6, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(820), &c6_move, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_telemetry(&tap, TPP_MS(830), 25, true, false, NULL, btns, 4), 0);

    n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 2U);
    TPP_CHECK_EQ_U64(recs[0].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_DURATION);
    TPP_CHECK_NEAR(recs[0].data.tap_cancel.travel_mm, 0.6, 1e-6);
    TPP_CHECK_EQ_U64(recs[1].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_ASYNC_PALM);
    TPP_CHECK_NEAR(recs[1].data.tap_cancel.travel_mm, 0.9, 1e-6);

    /* 6. Disabling tap_drag while dragging and tap_drag_lock during DRAGGING_WAIT log CANCEL_CONFIG. */
    tpp_config_t cfg_lock = make_cfg(true);
    cfg_lock.tap_drag_lock = TPP_DRAG_LOCK_TIMEOUT;
    cfg_lock.tap_drag_lock_timeout_s = 0.5;
    tpp_contact_t g1 = tpp_make_contact(26, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_contact_t g2 = tpp_make_contact(27, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_contact_t g2_drag = tpp_make_contact(27, TPP_CONTACT_TOUCHING, 56.0, 40.0, 0.5);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lock, TPP_MS(1000), &g1, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lock, TPP_MS(1020), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lock, TPP_MS(1060), &g2, 1, &ctx1, btns, 4), 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lock, TPP_MS(1080), &g2_drag, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING);

    tpp_config_t cfg_nodrag = cfg_lock;
    cfg_nodrag.tap_drag = false;
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_nodrag, true, btns, 4), 1);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lock, TPP_MS(1100), NULL, 0, &ctx0, btns, 4), 0);

    /* Re-enter DRAGGING then lift into DRAGGING_WAIT, then disable tap_drag_lock. */
    tpp_contact_t g3 = tpp_make_contact(28, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_contact_t g4 = tpp_make_contact(29, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_contact_t g4_drag = tpp_make_contact(29, TPP_CONTACT_TOUCHING, 56.0, 40.0, 0.5);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lock, TPP_MS(1200), &g3, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lock, TPP_MS(1220), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lock, TPP_MS(1260), &g4, 1, &ctx1, btns, 4), 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lock, TPP_MS(1280), &g4_drag, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lock, TPP_MS(1300), NULL, 0, &ctx0, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);

    tpp_config_t cfg_nolock = cfg_lock;
    cfg_nolock.tap_drag_lock = TPP_DRAG_LOCK_NONE;
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_nolock, false, btns, 4), 1);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Disabling tap_to_click while already IDLE must not log a spurious cancel. */
    tpp_config_t cfg_off = cfg_lock;
    cfg_off.tap_to_click = false;
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_off, false, btns, 4), 0);

    n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 2U);
    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_U64(recs[0].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_CONFIG);
    TPP_CHECK_EQ_U64(recs[1].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_U64(recs[1].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_CONFIG);
}

static void test_tap_cancel_logging_palm_move_and_gesture_reasons(void) {
    tpp_tap_click_t tap;
    tpp_log_ring_t ring;
    tpp_log_ring_init(&ring);
    tpp_log_ring_set_filter(&ring, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP);
    tpp_tap_click_init(&tap);
    tpp_tap_click_set_log(&tap, &ring);

    tpp_config_t cfg = make_cfg(false);
    tpp_tap_frame_ctx_t ctx1 = make_ctx(1);
    tpp_tap_frame_ctx_t ctx0 = make_ctx(0);
    tpp_event_button_t btns[4];
    tpp_log_record_t recs[TPP_LOG_RING_CAPACITY];

    /* 1. Synchronous palm lock during TOUCHING logs TPP_LOG_TAP_CANCEL_PALM. */
    tpp_contact_t c_palm = tpp_make_contact(30, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    int32_t palm_id = 30;
    tpp_tap_frame_ctx_t ctx_palm = make_ctx(1);
    ctx_palm.palm_locked_ids = &palm_id;
    ctx_palm.n_palm_locked = 1;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(100), &c_palm, 1, &ctx1, btns, 4), 0);
    c_palm.state = TPP_CONTACT_TOUCHING;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(115), &c_palm, 1, &ctx_palm, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(125), NULL, 0, &ctx0, btns, 4), 0);

    /* 2. Travel > TPP_TAP_MAX_MOVE_MM logs TPP_LOG_TAP_CANCEL_MOVE with travel_mm. */
    tpp_contact_t c_move = tpp_make_contact(31, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(200), &c_move, 1, &ctx1, btns, 4), 0);
    c_move.state = TPP_CONTACT_TOUCHING;
    c_move.x_mm = 53.0;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(215), &c_move, 1, &ctx1, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(225), NULL, 0, &ctx0, btns, 4), 0);

    /* 3. Momentum cancellation during TOUCHING logs TPP_LOG_TAP_CANCEL_MOMENTUM. */
    tpp_contact_t c_mom = tpp_make_contact(32, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_tap_frame_ctx_t ctx_mom = make_ctx(1);
    ctx_mom.momentum_cancelled = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(300), &c_mom, 1, &ctx1, btns, 4), 0);
    c_mom.state = TPP_CONTACT_TOUCHING;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(315), &c_mom, 1, &ctx_mom, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(325), NULL, 0, &ctx0, btns, 4), 0);

    /* 4. Active scroll during TOUCHING logs TPP_LOG_TAP_CANCEL_SCROLL. */
    tpp_contact_t c_scroll = tpp_make_contact(33, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_tap_frame_ctx_t ctx_scroll = make_ctx(1);
    ctx_scroll.scroll_active = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(400), &c_scroll, 1, &ctx1, btns, 4), 0);
    c_scroll.state = TPP_CONTACT_TOUCHING;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(415), &c_scroll, 1, &ctx_scroll, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(425), NULL, 0, &ctx0, btns, 4), 0);

    /* 5. Active pinch during TOUCHING logs TPP_LOG_TAP_CANCEL_PINCH. */
    tpp_contact_t c_pinch = tpp_make_contact(34, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.5);
    tpp_tap_frame_ctx_t ctx_pinch = make_ctx(1);
    ctx_pinch.pinch_active = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(500), &c_pinch, 1, &ctx1, btns, 4), 0);
    c_pinch.state = TPP_CONTACT_TOUCHING;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(515), &c_pinch, 1, &ctx_pinch, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, TPP_MS(525), NULL, 0, &ctx0, btns, 4), 0);

    uint32_t n = drain_ring_no_drop(&ring, recs);
    TPP_REQUIRE(n == 5U);

    TPP_CHECK_EQ_U64(recs[0].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_I64(recs[0].contact_id, 30);
    TPP_CHECK_EQ_U64(recs[0].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_PALM);

    TPP_CHECK_EQ_U64(recs[1].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_I64(recs[1].contact_id, 31);
    TPP_CHECK_EQ_U64(recs[1].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_MOVE);
    TPP_CHECK_NEAR(recs[1].data.tap_cancel.travel_mm, 3.0, 1e-6);

    TPP_CHECK_EQ_U64(recs[2].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_I64(recs[2].contact_id, 32);
    TPP_CHECK_EQ_U64(recs[2].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_MOMENTUM);

    TPP_CHECK_EQ_U64(recs[3].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_I64(recs[3].contact_id, 33);
    TPP_CHECK_EQ_U64(recs[3].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_SCROLL);

    TPP_CHECK_EQ_U64(recs[4].kind, TPP_LOG_TAP_CANCELLED);
    TPP_CHECK_EQ_I64(recs[4].contact_id, 34);
    TPP_CHECK_EQ_U64(recs[4].data.tap_cancel.reason, TPP_LOG_TAP_CANCEL_PINCH);
}

int main(void) {
    TPP_RUN_TEST(test_tap_thresholds_mapping_and_disqualification);
    TPP_RUN_TEST(test_deferred_tap_drag_multitap_and_config_guards);
    TPP_RUN_TEST(test_drag_lock_timeout_and_sticky);
    TPP_RUN_TEST(test_clickfinger_handoff_and_multibutton);
    TPP_RUN_TEST(test_button_areas_click_none_and_left_handed);
    TPP_RUN_TEST(test_middle_button_emulation_fsm);
    TPP_RUN_TEST(test_enable_tap_to_click_mid_physical_click_no_double_click);
    TPP_RUN_TEST(test_multifinger_drag_arbitration_and_handoff);
    TPP_RUN_TEST(test_late_palm_lock_cancels_anchored_tap_and_drag);
    TPP_RUN_TEST(test_tap_verify_wait_early_release_cancel_and_fail_open);
    TPP_RUN_TEST(test_dead_state_clears_anchors_and_nonfinite_guards);
    TPP_RUN_TEST(test_pending_verify_info_and_query_helpers);
    TPP_RUN_TEST(test_tap_click_standalone_log_records);
    TPP_RUN_TEST(test_tap_cancel_logging_button_travel_and_config);
    TPP_RUN_TEST(test_tap_cancel_logging_palm_move_and_gesture_reasons);

    int rc = tpp_test_finish();
    if (rc == 0) {
        printf("\nALL %d TAP CLICK TESTS PASSED!\n", tpp_test_total_runs);
    }
    return rc;
}
