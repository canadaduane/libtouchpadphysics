/* Standalone unit tests for src/tap_click.c verifying the 8-state tap/drag/drag-lock
 * FSM, timeout boundaries, LRM/LMR tap mapping, off-to-on tap_to_click toggle safety,
 * clickfinger routing, physical handoff, and multi-button tracking without physics_model.c.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "tap_click_internal.h"
#include "tpp_test.h"

#define MS(x) ((uint64_t)(x) * 1000000ULL)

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
    cfg.natural_scroll = true;
    cfg.tap_to_click = true;
    cfg.tap_drag = tap_drag;
    cfg.momentum_enabled = true;
    cfg.disable_while_typing = true;
    return cfg;
}

static tpp_tap_frame_ctx_t make_ctx(tpp_mode_t mode) {
    tpp_tap_frame_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.mode = mode;
    return ctx;
}

static void enter_tapped(tpp_tap_click_t *tap,
                         const tpp_config_t *cfg,
                         uint64_t t_down,
                         uint64_t t_lift) {
    tpp_tap_click_init(tap);
    tpp_event_button_t btns[4];
    tpp_contact_t c = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    tpp_tap_frame_ctx_t ctx_ptr = make_ctx(TPP_MODE_POINTER);
    tpp_tap_frame_ctx_t ctx_idle = make_ctx(TPP_MODE_IDLE);

    int n = tpp_tap_click_step_contacts(tap, cfg, t_down, &c, 1, &ctx_ptr, btns, 4);
    TPP_CHECK_EQ_I64(n, 0);

    n = tpp_tap_click_step_contacts(tap, cfg, t_lift, NULL, 0, &ctx_idle, btns, 4);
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
    tpp_tap_frame_ctx_t ctx_ptr = make_ctx(TPP_MODE_POINTER);

    int n = tpp_tap_click_step_contacts(tap, cfg, t_retouch, &c, 1, &ctx_ptr, btns, 4);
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
    tpp_tap_frame_ctx_t ctx_ptr = make_ctx(TPP_MODE_POINTER);

    int n = tpp_tap_click_step_contacts(tap, cfg, t_move, &c_moved, 1, &ctx_ptr, btns, 4);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(tap->state, TPP_TAP_DRAGGING);
    TPP_CHECK(!tpp_tap_click_needs_tick(tap, cfg));
    TPP_CHECK(tpp_tap_click_is_dragging(tap));
}

static void test_tap_thresholds_mapping_and_disqualification(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(false);
    tpp_event_button_t btns[4];
    tpp_tap_frame_ctx_t ctx_idle = make_ctx(TPP_MODE_IDLE);
    tpp_tap_frame_ctx_t ctx_ptr = make_ctx(TPP_MODE_POINTER);
    tpp_tap_frame_ctx_t ctx_scroll = make_ctx(TPP_MODE_SCROLL);
    tpp_tap_frame_ctx_t ctx_gesture = make_ctx(TPP_MODE_GESTURE);

    /* 1-finger tap right at 220 ms duration and 2.0 mm motion boundaries emits BTN_LEFT. */
    tpp_tap_click_init(&tap);
    tpp_contact_t c1_down = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    tpp_contact_t c1_edge = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 52.0, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(100), &c1_down, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(200), &c1_edge, 1, &ctx_ptr, btns, 4), 0);
    int n = tpp_tap_click_step_contacts(&tap, &cfg, MS(320), NULL, 0, &ctx_idle, btns, 4);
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
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(400), c2, 2, &ctx_scroll, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(450), NULL, 0, &ctx_idle, btns, 4);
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
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(500), c3, 3, &ctx_gesture, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(560), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[1].pressed);

    /* LMR mapping: 2-finger tap emits BTN_MIDDLE, 3-finger tap emits BTN_RIGHT. */
    tpp_config_t cfg_lmr = cfg;
    cfg_lmr.tap_button_map = TPP_TAP_MAP_LMR;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lmr, MS(570), c2, 2, &ctx_scroll, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg_lmr, MS(580), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK(!btns[1].pressed);

    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_lmr, MS(585), c3, 3, &ctx_gesture, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg_lmr, MS(595), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK(!btns[1].pressed);

    /* Output buffer limit max_btns caps emitted events without writing past the buffer. */
    tpp_event_button_t tiny[2] = { { 0, false }, { 0xdeadbeefU, true } };
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(600), &c1_down, 1, &ctx_ptr, tiny, 1), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(650), NULL, 0, &ctx_idle, tiny, 1);
    TPP_CHECK_EQ_I64(n, 1);
    TPP_CHECK_EQ_U64(tiny[0].code, TPP_BTN_LEFT);
    TPP_CHECK(tiny[0].pressed);
    TPP_CHECK_EQ_U64(tiny[1].code, 0xdeadbeefU);

    /* Reject tap past 220 ms duration. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1000), &c1_down, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1221), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Reject tap past 2.0 mm movement; lift recovers from TPP_TAP_DEAD to TPP_TAP_IDLE. */
    tpp_contact_t c1_far = tpp_make_contact(1, TPP_CONTACT_TOUCHING, 52.05, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1400), &c1_down, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1430), &c1_far, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1460), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Disqualify during active scroll and momentum, then recover cleanly on lift. */
    tpp_tap_frame_ctx_t ctx_scrolling = make_ctx(TPP_MODE_SCROLL);
    ctx_scrolling.scroll_active = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1600), c2, 2, &ctx_scrolling, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1650), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    tpp_tap_frame_ctx_t ctx_mom = make_ctx(TPP_MODE_POINTER);
    ctx_mom.had_momentum_before = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1800), &c1_down, 1, &ctx_mom, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1840), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Mode finger-count capping: POINTER caps 2 contacts to 1F, SCROLL caps 3 contacts to 2F. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(2000), c2, 2, &ctx_ptr, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(2050), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);

    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(2100), c3, 3, &ctx_scroll, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(2150), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
}

static void test_deferred_tap_drag_multitap_and_config_guards(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(true);
    tpp_event_button_t btns[4];
    tpp_tap_frame_ctx_t ctx_idle = make_ctx(TPP_MODE_IDLE);
    tpp_tap_frame_ctx_t ctx_ptr = make_ctx(TPP_MODE_POINTER);
    tpp_tap_frame_ctx_t ctx_scroll = make_ctx(TPP_MODE_SCROLL);

    /* 1. tick() expires TPP_TAP_TAPPED at exact dt == 180 ms and emits [PRESS, RELEASE]. */
    enter_tapped(&tap, &cfg, MS(100), MS(150));
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, MS(329), btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TAPPED);
    int n = tpp_tap_click_tick(&tap, &cfg, MS(330), btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
    TPP_CHECK(!tpp_tap_click_needs_tick(&tap, &cfg));

    /* 2. step_contacts(n=0) agrees with tick() at exact dt == 180 ms. */
    enter_tapped(&tap, &cfg, MS(500), MS(550));
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(730), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 3. Finger landing at exact dt == 180 ms flushes first tap and starts fresh TPP_TAP_TOUCHING. */
    enter_tapped(&tap, &cfg, MS(1000), MS(1050));
    tpp_contact_t retouch = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(1230), &retouch, 1, &ctx_ptr, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TOUCHING);
    /* Lifting that fresh touch quickly enters TPP_TAP_TAPPED rather than being swallowed. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1270), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TAPPED);

    /* 4. Multi-finger landing during TAPPED flushes first tap and enters DEAD. */
    enter_tapped(&tap, &cfg, MS(1500), MS(1550));
    tpp_contact_t two[2] = {
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 45.0, 40.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 65.0, 40.0, 0.6),
    };
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(1620), two, 2, &ctx_scroll, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    /* 5. Double-tap, triple-tap, and tap-tap-drag via DRAGGING_OR_DOUBLETAP -> TAPPED. */
    enter_dragging_or_doubletap(&tap, &cfg, MS(2000), MS(2040), MS(2110));
    /* Lift tap 2 quickly -> releases click #1 and re-enters TAPPED. */
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(2150), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TAPPED);
    /* Tap 3 lands within 180 ms -> presses click #2. */
    tpp_contact_t tap3 = tpp_make_contact(5, TPP_CONTACT_MAKE_TOUCH, 52.0, 40.0, 0.6);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(2220), &tap3, 1, &ctx_ptr, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_DOUBLETAP);
    /* Lift tap 3 quickly -> releases click #2, then timeout fires click #3 (triple-click). */
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(2260), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TAPPED);
    n = tpp_tap_click_tick(&tap, &cfg, MS(2440), btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 6. Stationary hold in DRAGGING_OR_DOUBLETAP promotes to DRAGGING on tick() past 220 ms. */
    enter_dragging_or_doubletap(&tap, &cfg, MS(3000), MS(3040), MS(3100));
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, MS(3320), btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_DOUBLETAP);
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, MS(3321), btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING);
    TPP_CHECK(!tpp_tap_click_needs_tick(&tap, &cfg));
    /* Lift after hold promotion releases BTN_LEFT directly to IDLE (no extra tap). */
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(3400), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 7. Multi-finger landing during DRAGGING releases BTN_LEFT immediately. */
    enter_confirmed_dragging(&tap, &cfg, MS(4000), MS(4040), MS(4100), MS(4130));
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(4160), two, 2, &ctx_scroll, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    /* 8. Config changes: disabling tap_to_click vs tap_drag mid-TAPPED / mid-TOUCHING / mid-DRAG. */
    tpp_config_t cfg_tap_off = cfg;
    cfg_tap_off.tap_to_click = false;
    tpp_config_t cfg_drag_off = cfg;
    cfg_drag_off.tap_drag = false;

    /* Disabling tap_to_click mid-TAPPED discards without clicking. */
    enter_tapped(&tap, &cfg, MS(4500), MS(4540));
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_tap_off, false, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Disabling tap_drag (with tap_to_click still on) mid-TAPPED flushes [PRESS, RELEASE]. */
    enter_tapped(&tap, &cfg, MS(4700), MS(4740));
    n = tpp_tap_click_on_config_change(&tap, &cfg_drag_off, false, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Disabling tap_drag mid-TPP_TAP_TOUCHING preserves the active normal tap. */
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(5000), &retouch, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TOUCHING);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_drag_off, true, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_TOUCHING);
    n = tpp_tap_click_step_contacts(&tap, &cfg_drag_off, MS(5040), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);

    /* Disabling tap_to_click mid-DRAGGING releases BTN_LEFT and keeps DEAD while touching. */
    enter_confirmed_dragging(&tap, &cfg, MS(5200), MS(5240), MS(5300), MS(5330));
    n = tpp_tap_click_step_contacts(&tap, &cfg_tap_off, MS(5360), &retouch, 1, &ctx_ptr, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
}

static void test_drag_lock_timeout_and_sticky(void) {
    tpp_tap_click_t tap;
    tpp_event_button_t btns[4];
    tpp_tap_frame_ctx_t ctx_idle = make_ctx(TPP_MODE_IDLE);
    tpp_tap_frame_ctx_t ctx_ptr = make_ctx(TPP_MODE_POINTER);

    /* 1. TIMEOUT drag-lock: lift keeps BTN_LEFT held, reposition resumes drag, expiry releases. */
    tpp_config_t cfg_to = make_cfg(true);
    cfg_to.tap_drag_lock = TPP_DRAG_LOCK_TIMEOUT;
    cfg_to.tap_drag_lock_timeout_s = 0.500;

    enter_confirmed_dragging(&tap, &cfg_to, MS(100), MS(140), MS(200), MS(230));
    /* Lift enters DRAGGING_WAIT without releasing BTN_LEFT. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, MS(300), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
    TPP_CHECK(tpp_tap_click_needs_tick(&tap, &cfg_to));
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));

    /* Re-touch within 500 ms enters DRAGGING_OR_RELEASE, then moving resumes DRAGGING. */
    tpp_contact_t repo_down = tpp_make_contact(10, TPP_CONTACT_MAKE_TOUCH, 20.0, 40.0, 0.6);
    tpp_contact_t repo_move = tpp_make_contact(10, TPP_CONTACT_TOUCHING, 25.0, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, MS(600), &repo_down, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_RELEASE);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, MS(630), &repo_move, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING);

    /* Lift again -> DRAGGING_WAIT -> exact 500 ms timeout releases BTN_LEFT. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, MS(700), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg_to, MS(1199), btns, 4), 0);
    int n = tpp_tap_click_tick(&tap, &cfg_to, MS(1200), btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 2. Quick tap during TIMEOUT DRAGGING_WAIT releases immediately without waiting 500 ms. */
    enter_confirmed_dragging(&tap, &cfg_to, MS(2000), MS(2040), MS(2100), MS(2130));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, MS(2200), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_to, MS(2300), &repo_down, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_RELEASE);
    n = tpp_tap_click_step_contacts(&tap, &cfg_to, MS(2350), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 3. tap_drag_lock_timeout_s == 0.0 disables TIMEOUT drag-lock. */
    tpp_config_t cfg_zero_lock = cfg_to;
    cfg_zero_lock.tap_drag_lock_timeout_s = 0.0;
    enter_confirmed_dragging(&tap, &cfg_zero_lock, MS(3000), MS(3040), MS(3100), MS(3130));
    n = tpp_tap_click_step_contacts(&tap, &cfg_zero_lock, MS(3200), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 4. STICKY drag-lock: indefinite hold with needs_tick == false, quick tap releases. */
    tpp_config_t cfg_sticky = make_cfg(true);
    cfg_sticky.tap_drag_lock = TPP_DRAG_LOCK_STICKY;

    enter_confirmed_dragging(&tap, &cfg_sticky, MS(4000), MS(4040), MS(4100), MS(4130));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, MS(4200), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
    TPP_CHECK(!tpp_tap_click_needs_tick(&tap, &cfg_sticky));
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));
    /* Even 10 seconds later, sticky drag-lock stays held. */
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg_sticky, MS(14200), btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
    /* Quick tap releases sticky lock. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, MS(14300), &repo_down, 1, &ctx_ptr, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg_sticky, MS(14350), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 5. Disabling drag-lock mid-DRAGGING_WAIT releases; mid-DRAGGING_OR_RELEASE promotes to DRAGGING. */
    tpp_config_t cfg_no_lock = make_cfg(true);
    enter_confirmed_dragging(&tap, &cfg_sticky, MS(20000), MS(20040), MS(20100), MS(20130));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, MS(20200), NULL, 0, &ctx_idle, btns, 4), 0);
    n = tpp_tap_click_on_config_change(&tap, &cfg_no_lock, false, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    enter_confirmed_dragging(&tap, &cfg_sticky, MS(21000), MS(21040), MS(21100), MS(21130));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, MS(21200), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, MS(21300), &repo_down, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_OR_RELEASE);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_no_lock, true, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING);
    n = tpp_tap_click_step_contacts(&tap, &cfg_no_lock, MS(21340), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
}

static void test_clickfinger_handoff_and_multibutton(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(true);
    tpp_event_button_t btns[4];
    tpp_click_notify_t notify = TPP_CLICK_NOTIFY_NONE;
    tpp_tap_frame_ctx_t ctx_idle = make_ctx(TPP_MODE_IDLE);

    /* 1. Buttonpad 1/2/3-finger clickfinger routing and release tracking. */
    tpp_tap_click_init(&tap);
    int n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_UP);

    n = tpp_tap_click_step_button(&tap, TPP_MODE_SCROLL, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);

    n = tpp_tap_click_step_button(&tap, TPP_MODE_GESTURE, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_IDLE, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[0].pressed);

    /* Non-buttonpad passes BTN_MIDDLE through directly and accepts NULL click_notify_out. */
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_MIDDLE, true, btns, 4, NULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_MIDDLE, false, btns, 4, NULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[0].pressed);

    /* 2. Physical BTN_LEFT during TAPPED cancels pending tap and emits one press (no double-click). */
    enter_tapped(&tap, &cfg, MS(100), MS(140));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_UP);

    /* 3. Non-left physical click during TAPPED flushes [LEFT_PRESS, LEFT_RELEASE] then presses RIGHT. */
    enter_tapped(&tap, &cfg, MS(300), MS(340));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_SCROLL, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 3);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[1].pressed);
    TPP_CHECK_EQ_U64(btns[2].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[2].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);

    /* 4. Seamless BTN_LEFT handoff across DRAGGING_OR_DOUBLETAP, DRAGGING, and DRAGGING_WAIT. */
    enter_dragging_or_doubletap(&tap, &cfg, MS(500), MS(540), MS(600));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);

    tpp_config_t cfg_sticky = make_cfg(true);
    cfg_sticky.tap_drag_lock = TPP_DRAG_LOCK_STICKY;
    enter_confirmed_dragging(&tap, &cfg_sticky, MS(800), MS(840), MS(900), MS(930));
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_sticky, MS(960), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DRAGGING_WAIT);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);

    /* 5. Non-left press mid-DRAGGING releases LEFT and presses RIGHT. */
    enter_confirmed_dragging(&tap, &cfg, MS(1500), MS(1540), MS(1600), MS(1630));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_SCROLL, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[1].pressed);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);

    /* 6. Multi-button non-buttonpad: pressing and releasing BTN_RIGHT does not drop held BTN_LEFT. */
    tpp_tap_click_init(&tap);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_RIGHT, true, btns, 4, &notify), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_RIGHT, false, btns, 4, &notify), 0);
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK(!tpp_tap_click_is_dragging(&tap));

    /* 7. cancel_all() emits nothing in TAPPED, and releases held physical/drag buttons. */
    enter_tapped(&tap, &cfg, MS(2000), MS(2040));
    TPP_CHECK_EQ_I64(tpp_tap_click_cancel_all(&tap, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_RIGHT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    n = tpp_tap_click_cancel_all(&tap, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_U64(tap.held_virtual_btn, 0ULL);
    TPP_CHECK_EQ_U64(tap.held_phys_btn, 0ULL);
}

static void test_enable_tap_to_click_mid_physical_click_no_double_click(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg_off = make_cfg(false);
    cfg_off.tap_to_click = false;
    tpp_config_t cfg_on = make_cfg(false);
    tpp_event_button_t btns[4];
    tpp_click_notify_t notify = TPP_CLICK_NOTIFY_NONE;
    tpp_tap_frame_ctx_t ctx_ptr = make_ctx(TPP_MODE_POINTER);
    tpp_tap_frame_ctx_t ctx_idle = make_ctx(TPP_MODE_IDLE);

    tpp_tap_click_init(&tap);
    tpp_contact_t finger = tpp_make_contact(1, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);

    /* 1. Physical click on a toggle UI that re-enables tap_to_click before finger lift. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_off, MS(100), &finger, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    int n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(btns[0].pressed);

    finger.state = TPP_CONTACT_TOUCHING;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_off, MS(116), &finger, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_on, true, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_on, MS(132), &finger, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_on, MS(148), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Subsequent fresh tap works normally. */
    tpp_contact_t fresh = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_on, MS(200), &fresh, 1, &ctx_ptr, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg_on, MS(240), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK(btns[0].pressed && !btns[1].pressed);

    /* 2. Enabling tap_to_click while a finger is already down (before first VSync tick) enters DEAD. */
    tpp_tap_click_init(&tap);
    TPP_CHECK_EQ_I64(tpp_tap_click_on_config_change(&tap, &cfg_on, true, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_on, MS(400), &fresh, 1, &ctx_ptr, btns, 4), 0);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg_on, MS(440), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
}

int main(void) {
    TPP_RUN_TEST(test_tap_thresholds_mapping_and_disqualification);
    TPP_RUN_TEST(test_deferred_tap_drag_multitap_and_config_guards);
    TPP_RUN_TEST(test_drag_lock_timeout_and_sticky);
    TPP_RUN_TEST(test_clickfinger_handoff_and_multibutton);
    TPP_RUN_TEST(test_enable_tap_to_click_mid_physical_click_no_double_click);

    int rc = tpp_test_finish();
    if (rc == 0) {
        printf("\nALL %d TAP CLICK TESTS PASSED!\n", tpp_test_total_runs);
    }
    return rc;
}
