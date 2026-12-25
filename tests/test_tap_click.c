/* Standalone unit tests for src/tap_click.c verifying the 5-state tap/drag FSM,
 * drag-timeout boundary agreement, clickfinger routing, physical handoff, and
 * multi-button release tracking without linking physics_model.c.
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
    cfg.tap_drag_timeout_s = 0.200;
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

static void enter_pending_drag(tpp_tap_click_t *tap,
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
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(tap->state, TPP_TAP_PENDING_DRAG);
    TPP_CHECK(tpp_tap_click_needs_tick(tap));
    TPP_CHECK(!tpp_tap_click_is_dragging(tap));
}

static void enter_dragging(tpp_tap_click_t *tap,
                           const tpp_config_t *cfg,
                           uint64_t t_down,
                           uint64_t t_lift,
                           uint64_t t_retouch) {
    enter_pending_drag(tap, cfg, t_down, t_lift);
    tpp_event_button_t btns[4];
    tpp_contact_t c = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 52.0, 40.0, 0.6);
    tpp_tap_frame_ctx_t ctx_ptr = make_ctx(TPP_MODE_POINTER);

    int n = tpp_tap_click_step_contacts(tap, cfg, t_retouch, &c, 1, &ctx_ptr, btns, 4);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(tap->state, TPP_TAP_DRAGGING);
    TPP_CHECK(!tpp_tap_click_needs_tick(tap));
    TPP_CHECK(tpp_tap_click_is_dragging(tap));
}

static void test_tap_thresholds_and_disqualification(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(false);
    tpp_event_button_t btns[4];
    tpp_tap_frame_ctx_t ctx_idle = make_ctx(TPP_MODE_IDLE);
    tpp_tap_frame_ctx_t ctx_ptr = make_ctx(TPP_MODE_POINTER);
    tpp_tap_frame_ctx_t ctx_scroll = make_ctx(TPP_MODE_SCROLL);
    tpp_tap_frame_ctx_t ctx_gesture = make_ctx(TPP_MODE_GESTURE);

    /* 1-finger tap right at the 220 ms duration and 2.0 mm motion boundaries emits BTN_LEFT. */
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

    /* 2-finger tap emits BTN_RIGHT; 3-finger tap emits BTN_MIDDLE. */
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

    /* Disqualify during active scroll, then recover cleanly on lift. */
    tpp_tap_frame_ctx_t ctx_scrolling = make_ctx(TPP_MODE_SCROLL);
    ctx_scrolling.scroll_active = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1600), c2, 2, &ctx_scrolling, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1650), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Disqualify when momentum was active before the contact frame, then recover on lift. */
    tpp_tap_frame_ctx_t ctx_mom = make_ctx(TPP_MODE_POINTER);
    ctx_mom.had_momentum_before = true;
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1800), &c1_down, 1, &ctx_mom, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1840), NULL, 0, &ctx_idle, btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* Verify recovery after TPP_TAP_DEAD allows the next valid tap. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(1900), &c1_down, 1, &ctx_ptr, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(1940), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK(!btns[1].pressed);

    /* Mode finger-count capping: TPP_MODE_POINTER caps 2 contacts to a 1-finger BTN_LEFT tap. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(2000), c2, 2, &ctx_ptr, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(2050), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK(!btns[1].pressed);

    /* TPP_MODE_SCROLL caps 3 contacts to a 2-finger BTN_RIGHT tap. */
    TPP_CHECK_EQ_I64(tpp_tap_click_step_contacts(&tap, &cfg, MS(2100), c3, 3, &ctx_scroll, btns, 4), 0);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(2150), NULL, 0, &ctx_idle, btns, 4);
    TPP_REQUIRE(n == 2);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK(!btns[1].pressed);
}

static void test_tap_drag_timeout_boundary_and_abort(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(true);
    tpp_event_button_t btns[4];
    tpp_tap_frame_ctx_t ctx_idle = make_ctx(TPP_MODE_IDLE);
    tpp_tap_frame_ctx_t ctx_ptr = make_ctx(TPP_MODE_POINTER);
    tpp_tap_frame_ctx_t ctx_scroll = make_ctx(TPP_MODE_SCROLL);

    /* 1. tick() expires PENDING_DRAG at exact dt == tap_drag_timeout_s (200 ms). */
    enter_pending_drag(&tap, &cfg, MS(100), MS(150));
    TPP_CHECK_EQ_I64(tpp_tap_click_tick(&tap, &cfg, MS(349), btns, 4), 0);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_PENDING_DRAG);
    int n = tpp_tap_click_tick(&tap, &cfg, MS(350), btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 2. step_contacts() with 0 contacts agrees with tick() at exact dt == 200 ms. */
    enter_pending_drag(&tap, &cfg, MS(500), MS(550));
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(750), NULL, 0, &ctx_idle, btns, 4);
    TPP_CHECK_EQ_I64(n, 1);
    if (n == 1) {
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[0].pressed);
    }
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    /* 3. step_contacts() with 1 finger landing at exact dt == 200 ms releases instead of dragging. */
    enter_pending_drag(&tap, &cfg, MS(1000), MS(1050));
    tpp_contact_t retouch = tpp_make_contact(2, TPP_CONTACT_MAKE_TOUCH, 50.0, 40.0, 0.6);
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(1250), &retouch, 1, &ctx_ptr, btns, 4);
    TPP_CHECK_EQ_I64(n, 1);
    if (n == 1) {
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[0].pressed);
    }
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    /* 4. Multi-finger landing during PENDING_DRAG releases BTN_LEFT immediately. */
    enter_pending_drag(&tap, &cfg, MS(1500), MS(1550));
    tpp_contact_t two[2] = {
        tpp_make_contact(3, TPP_CONTACT_MAKE_TOUCH, 45.0, 40.0, 0.6),
        tpp_make_contact(4, TPP_CONTACT_MAKE_TOUCH, 65.0, 40.0, 0.6),
    };
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(1620), two, 2, &ctx_scroll, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    /* 5. Multi-finger landing during DRAGGING releases BTN_LEFT immediately. */
    enter_dragging(&tap, &cfg, MS(2000), MS(2050), MS(2120));
    n = tpp_tap_click_step_contacts(&tap, &cfg, MS(2160), two, 2, &ctx_scroll, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_DEAD);

    /* 6. Disabling tap_to_click mid-drag releases BTN_LEFT via step_contacts() and on_config_change(). */
    enter_dragging(&tap, &cfg, MS(2500), MS(2550), MS(2620));
    tpp_config_t cfg_off = cfg;
    cfg_off.tap_to_click = false;
    n = tpp_tap_click_step_contacts(&tap, &cfg_off, MS(2660), &retouch, 1, &ctx_ptr, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);

    enter_pending_drag(&tap, &cfg, MS(3000), MS(3050));
    n = tpp_tap_click_on_config_change(&tap, &cfg_off, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(tap.state, TPP_TAP_IDLE);
}

static void test_clickfinger_handoff_and_multibutton(void) {
    tpp_tap_click_t tap;
    tpp_config_t cfg = make_cfg(true);
    tpp_event_button_t btns[4];
    tpp_click_notify_t notify = TPP_CLICK_NOTIFY_NONE;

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
    /* Lifting a finger before switch release still releases BTN_RIGHT. */
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);

    n = tpp_tap_click_step_button(&tap, TPP_MODE_GESTURE, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_IDLE, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);

    /* Non-buttonpad passes BTN_MIDDLE through directly and accepts NULL click_notify_out. */
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_MIDDLE, true, btns, 4, NULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(btns[0].pressed);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_MIDDLE, false, btns, 4, NULL);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_MIDDLE);
    TPP_CHECK(!btns[0].pressed);

    /* 2. Seamless BTN_LEFT handoff mid-PENDING_DRAG and mid-DRAGGING emits no duplicate press. */
    enter_pending_drag(&tap, &cfg, MS(100), MS(150));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_UP);

    enter_dragging(&tap, &cfg, MS(500), MS(550), MS(620));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_UP);

    /* 3. Non-left press mid-PENDING_DRAG (non-buttonpad BTN_RIGHT) releases LEFT and presses RIGHT. */
    enter_pending_drag(&tap, &cfg, MS(1000), MS(1050));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_RIGHT, true, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 2);
    if (n == 2) {
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[0].pressed);
        TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_RIGHT);
        TPP_CHECK(btns[1].pressed);
    }
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_RIGHT, false, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 1);
    if (n == 1) {
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
        TPP_CHECK(!btns[0].pressed);
    }
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);

    /* 4. Non-left press mid-DRAGGING (buttonpad 2-finger clickfinger) releases LEFT and presses RIGHT. */
    enter_dragging(&tap, &cfg, MS(1500), MS(1550), MS(1620));
    n = tpp_tap_click_step_button(&tap, TPP_MODE_SCROLL, true, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 2);
    if (n == 2) {
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[0].pressed);
        TPP_CHECK_EQ_U64(btns[1].code, TPP_BTN_RIGHT);
        TPP_CHECK(btns[1].pressed);
    }
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, true, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 1);
    if (n == 1) {
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
        TPP_CHECK(!btns[0].pressed);
    }
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);

    /* 5. Multi-button non-buttonpad: pressing and releasing BTN_RIGHT does not drop held BTN_LEFT. */
    tpp_tap_click_init(&tap);
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_LEFT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
    TPP_CHECK(btns[0].pressed);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_DOWN);

    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_RIGHT, true, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);

    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_RIGHT, false, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 0);
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_NONE);
    TPP_CHECK(tpp_tap_click_is_dragging(&tap));

    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_LEFT, false, btns, 4, &notify);
    TPP_CHECK_EQ_I64(n, 1);
    if (n == 1) {
        TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_LEFT);
        TPP_CHECK(!btns[0].pressed);
    }
    TPP_CHECK_EQ_I64(notify, TPP_CLICK_NOTIFY_UP);
    TPP_CHECK(!tpp_tap_click_is_dragging(&tap));

    /* 6. cancel_all() releases a held physical button and clears held tracking. */
    n = tpp_tap_click_step_button(&tap, TPP_MODE_POINTER, false, TPP_BTN_RIGHT, true, btns, 4, &notify);
    TPP_REQUIRE(n == 1);
    n = tpp_tap_click_cancel_all(&tap, btns, 4);
    TPP_REQUIRE(n == 1);
    TPP_CHECK_EQ_U64(btns[0].code, TPP_BTN_RIGHT);
    TPP_CHECK(!btns[0].pressed);
    TPP_CHECK_EQ_U64(tap.held_virtual_btn, 0ULL);
    TPP_CHECK_EQ_U64(tap.held_phys_btn, 0ULL);
}

int main(void) {
    TPP_RUN_TEST(test_tap_thresholds_and_disqualification);
    TPP_RUN_TEST(test_tap_drag_timeout_boundary_and_abort);
    TPP_RUN_TEST(test_clickfinger_handoff_and_multibutton);

    int rc = tpp_test_finish();
    if (rc == 0) {
        printf("\nALL %d TAP CLICK TESTS PASSED!\n", tpp_test_total_runs);
    }
    return rc;
}
