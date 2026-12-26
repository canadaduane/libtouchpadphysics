#include "tap_click_internal.h"

#include <math.h>
#include <string.h>

static bool tap_drag_enabled(const tpp_config_t *cfg) {
    return cfg->tap_to_click && cfg->tap_drag && cfg->tap_drag_timeout_s > 0.0;
}

static bool tap_drag_lock_timeout_active(const tpp_config_t *cfg) {
    return tap_drag_enabled(cfg) &&
           cfg->tap_drag_lock == TPP_DRAG_LOCK_TIMEOUT &&
           cfg->tap_drag_lock_timeout_s > 0.0;
}

static bool tap_drag_lock_sticky_active(const tpp_config_t *cfg) {
    return tap_drag_enabled(cfg) &&
           cfg->tap_drag_lock == TPP_DRAG_LOCK_STICKY;
}

static bool tap_drag_lock_enabled(const tpp_config_t *cfg) {
    return tap_drag_lock_timeout_active(cfg) || tap_drag_lock_sticky_active(cfg);
}

static bool tap_is_holding_left(tpp_tap_state_t state) {
    return state == TPP_TAP_DRAGGING_OR_DOUBLETAP ||
           state == TPP_TAP_DRAGGING ||
           state == TPP_TAP_DRAGGING_WAIT ||
           state == TPP_TAP_DRAGGING_OR_RELEASE;
}

static bool tap_exceeded_duration(const tpp_tap_click_t *tap, uint64_t t_ns) {
    return tpp_ns_diff_s(t_ns, tap->touch_down_ns) > TPP_TAP_MAX_DURATION_S;
}

static bool tap_tapped_expired(const tpp_tap_click_t *tap,
                               const tpp_config_t *cfg,
                               uint64_t t_ns) {
    return !tap_drag_enabled(cfg) ||
           (tpp_ns_diff_s(t_ns, tap->lift_ns) >= cfg->tap_drag_timeout_s);
}

static bool tap_drag_wait_expired(const tpp_tap_click_t *tap,
                                  const tpp_config_t *cfg,
                                  uint64_t t_ns) {
    if (!tap_drag_lock_enabled(cfg)) return true;
    if (tap_drag_lock_sticky_active(cfg)) return false;
    return tpp_ns_diff_s(t_ns, tap->lift_ns) >= cfg->tap_drag_lock_timeout_s;
}

static int find_anchor(const tpp_tap_click_t *tap, int32_t id) {
    for (int i = 0; i < tap->n_anchors; i++) {
        if (tap->anchors[i].id == id) return i;
    }
    return -1;
}

static int push_btn(tpp_event_button_t *out_btns,
                    int max_btns,
                    int count,
                    uint32_t code,
                    bool pressed) {
    if (out_btns && count < max_btns) {
        out_btns[count].code = code;
        out_btns[count].pressed = pressed;
        return count + 1;
    }
    return count;
}

static int push_click(tpp_event_button_t *out_btns,
                      int max_btns,
                      int count,
                      uint32_t code) {
    count = push_btn(out_btns, max_btns, count, code, true);
    return push_btn(out_btns, max_btns, count, code, false);
}

static void reset_tap_tracking(tpp_tap_click_t *tap) {
    tap->state = TPP_TAP_IDLE;
    tap->touch_down_ns = 0;
    tap->lift_ns = 0;
    tap->max_fingers = 0;
    tap->n_anchors = 0;
}

static void record_anchors(tpp_tap_click_t *tap, const tpp_contact_t *contacts, int n_contacts) {
    tap->n_anchors = 0;
    for (int i = 0; i < n_contacts && tap->n_anchors < TPP_MAX_CONTACTS; i++) {
        tap->anchors[tap->n_anchors].id = contacts[i].id;
        tap->anchors[tap->n_anchors].start_x_mm = contacts[i].x_mm;
        tap->anchors[tap->n_anchors].start_y_mm = contacts[i].y_mm;
        tap->n_anchors++;
    }
}

static void begin_touch_tracking(tpp_tap_click_t *tap,
                                 tpp_tap_state_t state,
                                 uint64_t t_ns,
                                 int fingers,
                                 const tpp_contact_t *contacts,
                                 int n_contacts) {
    tap->state = state;
    tap->touch_down_ns = t_ns;
    tap->lift_ns = 0;
    tap->max_fingers = fingers;
    record_anchors(tap, contacts, n_contacts);
}

static bool contacts_exceeded_tap_move(tpp_tap_click_t *tap,
                                       const tpp_contact_t *contacts,
                                       int n_contacts,
                                       bool record_new_anchors) {
    for (int i = 0; i < n_contacts; i++) {
        int anchor_idx = find_anchor(tap, contacts[i].id);
        if (anchor_idx < 0) {
            if (record_new_anchors && tap->n_anchors < TPP_MAX_CONTACTS) {
                tap->anchors[tap->n_anchors].id = contacts[i].id;
                tap->anchors[tap->n_anchors].start_x_mm = contacts[i].x_mm;
                tap->anchors[tap->n_anchors].start_y_mm = contacts[i].y_mm;
                tap->n_anchors++;
            }
        } else {
            double dist_mm = hypot(contacts[i].x_mm - tap->anchors[anchor_idx].start_x_mm,
                                   contacts[i].y_mm - tap->anchors[anchor_idx].start_y_mm);
            if (dist_mm > TPP_TAP_MAX_MOVE_MM) {
                return true;
            }
        }
    }
    return false;
}

static bool should_promote_to_dragging(tpp_tap_click_t *tap,
                                       uint64_t t_ns,
                                       const tpp_contact_t *contacts,
                                       int n_contacts) {
    return tap_exceeded_duration(tap, t_ns) ||
           contacts_exceeded_tap_move(tap, contacts, n_contacts, false);
}

static int finish_drag_lift(tpp_tap_click_t *tap,
                            const tpp_config_t *cfg,
                            uint64_t t_ns,
                            tpp_event_button_t *out_btns,
                            int max_btns) {
    if (tap_drag_lock_enabled(cfg)) {
        reset_tap_tracking(tap);
        tap->state = TPP_TAP_DRAGGING_WAIT;
        tap->lift_ns = t_ns;
        return 0;
    }
    int n_out = push_btn(out_btns, max_btns, 0, TPP_BTN_LEFT, false);
    reset_tap_tracking(tap);
    return n_out;
}

static int abort_held_drag(tpp_tap_click_t *tap,
                           tpp_event_button_t *out_btns,
                           int max_btns) {
    int n_out = push_btn(out_btns, max_btns, 0, TPP_BTN_LEFT, false);
    reset_tap_tracking(tap);
    tap->state = TPP_TAP_DEAD;
    return n_out;
}

static uint32_t resolve_tap_button(int max_fingers, uint32_t tap_button_map) {
    if (max_fingers == 1) {
        return TPP_BTN_LEFT;
    }
    if (max_fingers == 2) {
        return (tap_button_map == TPP_TAP_MAP_LMR) ? TPP_BTN_MIDDLE : TPP_BTN_RIGHT;
    }
    if (max_fingers >= 3) {
        return (tap_button_map == TPP_TAP_MAP_LMR) ? TPP_BTN_RIGHT : TPP_BTN_MIDDLE;
    }
    return 0;
}

static uint32_t resolve_virtual_button(tpp_mode_t mode,
                                       bool is_buttonpad,
                                       uint32_t phys_btn_code) {
    if (!is_buttonpad || phys_btn_code != TPP_BTN_LEFT) {
        return phys_btn_code;
    }
    switch (mode) {
    case TPP_MODE_SCROLL:
        return TPP_BTN_RIGHT;
    case TPP_MODE_GESTURE:
        return TPP_BTN_MIDDLE;
    case TPP_MODE_IDLE:
    case TPP_MODE_POINTER:
        return TPP_BTN_LEFT;
    }
    return TPP_BTN_LEFT;
}

void tpp_tap_click_init(tpp_tap_click_t *tap) {
    if (!tap) return;
    memset(tap, 0, sizeof(*tap));
}

int tpp_tap_click_step_contacts(tpp_tap_click_t *tap,
                                const tpp_config_t *cfg,
                                uint64_t t_ns,
                                const tpp_contact_t *non_palm_contacts,
                                int n_non_palm,
                                const tpp_tap_frame_ctx_t *ctx,
                                tpp_event_button_t *out_btns,
                                int max_btns) {
    if (!tap || !cfg || !ctx) return 0;

    if (!non_palm_contacts || n_non_palm < 0) n_non_palm = 0;
    if (n_non_palm > TPP_MAX_CONTACTS) n_non_palm = TPP_MAX_CONTACTS;

    if (!cfg->tap_to_click) {
        return tpp_tap_click_on_config_change(tap, cfg, n_non_palm > 0, out_btns, max_btns);
    }

    /* Cap effective finger count using the span-guarded mode so wide palm pairs do not read as 2-finger taps. */
    int effective_fingers = n_non_palm;
    if (ctx->mode == TPP_MODE_POINTER && effective_fingers > 1) {
        effective_fingers = 1;
    } else if (ctx->mode == TPP_MODE_SCROLL && effective_fingers > 2) {
        effective_fingers = 2;
    }

    bool disqualify = ctx->had_momentum_before ||
                      ctx->momentum_cancelled ||
                      (tap->held_virtual_btn != 0) ||
                      ctx->scroll_active;

    int n_out = 0;

    switch (tap->state) {
    case TPP_TAP_IDLE:
        if (n_non_palm == 0) {
            return 0;
        }
        if (disqualify) {
            tap->state = TPP_TAP_DEAD;
            return 0;
        }
        begin_touch_tracking(tap, TPP_TAP_TOUCHING, t_ns, effective_fingers,
                             non_palm_contacts, n_non_palm);
        return 0;

    case TPP_TAP_TOUCHING:
        if (n_non_palm == 0) {
            if (!tap_exceeded_duration(tap, t_ns)) {
                if (tap->max_fingers == 1 && tap_drag_enabled(cfg)) {
                    reset_tap_tracking(tap);
                    tap->state = TPP_TAP_TAPPED;
                    tap->lift_ns = t_ns;
                    return 0;
                }
                uint32_t btn = resolve_tap_button(tap->max_fingers, cfg->tap_button_map);
                if (btn != 0) {
                    n_out = push_click(out_btns, max_btns, n_out, btn);
                }
            }
            reset_tap_tracking(tap);
            return n_out;
        }

        if (disqualify || tap_exceeded_duration(tap, t_ns)) {
            tap->state = TPP_TAP_DEAD;
            return 0;
        }

        if (effective_fingers > tap->max_fingers) {
            tap->max_fingers = effective_fingers;
        }

        if (contacts_exceeded_tap_move(tap, non_palm_contacts, n_non_palm, true)) {
            tap->state = TPP_TAP_DEAD;
        }
        return 0;

    case TPP_TAP_DEAD:
        if (n_non_palm == 0) {
            reset_tap_tracking(tap);
        }
        return 0;

    case TPP_TAP_TAPPED: {
        bool expired = tap_tapped_expired(tap, cfg, t_ns);

        if (n_non_palm == 0) {
            if (expired) {
                n_out = push_click(out_btns, max_btns, n_out, TPP_BTN_LEFT);
                reset_tap_tracking(tap);
            }
            return n_out;
        }

        if (!expired && !disqualify && effective_fingers == 1) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, true);
            begin_touch_tracking(tap, TPP_TAP_DRAGGING_OR_DOUBLETAP, t_ns, 1,
                                 non_palm_contacts, n_non_palm);
            return n_out;
        }

        n_out = push_click(out_btns, max_btns, n_out, TPP_BTN_LEFT);
        reset_tap_tracking(tap);
        if (expired && !disqualify) {
            begin_touch_tracking(tap, TPP_TAP_TOUCHING, t_ns, effective_fingers,
                                 non_palm_contacts, n_non_palm);
        } else {
            tap->state = TPP_TAP_DEAD;
        }
        return n_out;
    }

    case TPP_TAP_DRAGGING_OR_DOUBLETAP:
        if (n_non_palm == 0) {
            if (tap_exceeded_duration(tap, t_ns)) {
                return finish_drag_lift(tap, cfg, t_ns, out_btns, max_btns);
            }
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tap);
            if (tap_drag_enabled(cfg)) {
                tap->state = TPP_TAP_TAPPED;
                tap->lift_ns = t_ns;
            }
            return n_out;
        }

        if (!tap_drag_enabled(cfg) || effective_fingers > 1 || tap->held_virtual_btn != 0) {
            return abort_held_drag(tap, out_btns, max_btns);
        }

        if (should_promote_to_dragging(tap, t_ns, non_palm_contacts, n_non_palm)) {
            tap->state = TPP_TAP_DRAGGING;
        }
        return 0;

    case TPP_TAP_DRAGGING:
        if (n_non_palm == 0) {
            return finish_drag_lift(tap, cfg, t_ns, out_btns, max_btns);
        }

        if (!tap_drag_enabled(cfg) || effective_fingers > 1 || tap->held_virtual_btn != 0) {
            return abort_held_drag(tap, out_btns, max_btns);
        }
        return 0;

    case TPP_TAP_DRAGGING_WAIT: {
        bool expired = tap_drag_wait_expired(tap, cfg, t_ns);

        if (n_non_palm == 0) {
            if (expired) {
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
                reset_tap_tracking(tap);
            }
            return n_out;
        }

        if (!expired && !disqualify && effective_fingers == 1) {
            begin_touch_tracking(tap, TPP_TAP_DRAGGING_OR_RELEASE, t_ns, 1,
                                 non_palm_contacts, n_non_palm);
            return 0;
        }

        return abort_held_drag(tap, out_btns, max_btns);
    }

    case TPP_TAP_DRAGGING_OR_RELEASE:
        if (n_non_palm == 0) {
            if (tap_exceeded_duration(tap, t_ns)) {
                return finish_drag_lift(tap, cfg, t_ns, out_btns, max_btns);
            }
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tap);
            return n_out;
        }

        if (!tap_drag_enabled(cfg) || effective_fingers > 1 || tap->held_virtual_btn != 0) {
            return abort_held_drag(tap, out_btns, max_btns);
        }

        if (should_promote_to_dragging(tap, t_ns, non_palm_contacts, n_non_palm)) {
            tap->state = TPP_TAP_DRAGGING;
        }
        return 0;
    }

    return n_out;
}

int tpp_tap_click_step_button(tpp_tap_click_t *tap,
                              tpp_mode_t mode,
                              bool is_buttonpad,
                              uint32_t phys_btn_code,
                              bool pressed,
                              tpp_event_button_t *out_btns,
                              int max_btns,
                              tpp_click_notify_t *click_notify_out) {
    if (click_notify_out) *click_notify_out = TPP_CLICK_NOTIFY_NONE;
    if (!tap) return 0;
    if (phys_btn_code != TPP_BTN_LEFT &&
        phys_btn_code != TPP_BTN_RIGHT &&
        phys_btn_code != TPP_BTN_MIDDLE) {
        return 0;
    }

    int n_out = 0;

    if (pressed) {
        uint32_t virtual_btn = resolve_virtual_button(mode, is_buttonpad, phys_btn_code);
        if (tap->state == TPP_TAP_TAPPED) {
            if (virtual_btn != TPP_BTN_LEFT) {
                n_out = push_click(out_btns, max_btns, n_out, TPP_BTN_LEFT);
            }
            reset_tap_tracking(tap);
        } else if (tap_is_holding_left(tap->state)) {
            if (virtual_btn == TPP_BTN_LEFT) {
                /* Hand off the held tap-drag BTN_LEFT to physical tracking without a duplicate press. */
                reset_tap_tracking(tap);
                tap->state = TPP_TAP_DEAD;
                tap->held_phys_btn = phys_btn_code;
                tap->held_virtual_btn = TPP_BTN_LEFT;
                if (click_notify_out) *click_notify_out = TPP_CLICK_NOTIFY_DOWN;
                return 0;
            }
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tap);
        }
        tap->state = TPP_TAP_DEAD;

        if (tap->held_virtual_btn == 0) {
            tap->held_phys_btn = phys_btn_code;
            tap->held_virtual_btn = virtual_btn;
            n_out = push_btn(out_btns, max_btns, n_out, virtual_btn, true);
            if (virtual_btn == TPP_BTN_LEFT && click_notify_out) {
                *click_notify_out = TPP_CLICK_NOTIFY_DOWN;
            }
        }
    } else {
        if (tap->held_virtual_btn != 0 && phys_btn_code == tap->held_phys_btn) {
            uint32_t virtual_btn = tap->held_virtual_btn;
            tap->held_virtual_btn = 0;
            tap->held_phys_btn = 0;
            n_out = push_btn(out_btns, max_btns, n_out, virtual_btn, false);
            if (virtual_btn == TPP_BTN_LEFT && click_notify_out) {
                *click_notify_out = TPP_CLICK_NOTIFY_UP;
            }
        }
    }
    return n_out;
}

int tpp_tap_click_tick(tpp_tap_click_t *tap,
                       const tpp_config_t *cfg,
                       uint64_t t_ns,
                       tpp_event_button_t *out_btns,
                       int max_btns) {
    if (!tap || !cfg) return 0;

    int n_out = 0;
    switch (tap->state) {
    case TPP_TAP_IDLE:
    case TPP_TAP_TOUCHING:
    case TPP_TAP_DEAD:
        return 0;

    case TPP_TAP_TAPPED:
        if (tap_tapped_expired(tap, cfg, t_ns)) {
            n_out = push_click(out_btns, max_btns, n_out, TPP_BTN_LEFT);
            reset_tap_tracking(tap);
        }
        return n_out;

    case TPP_TAP_DRAGGING_OR_DOUBLETAP:
    case TPP_TAP_DRAGGING_OR_RELEASE:
        if (!tap_drag_enabled(cfg)) {
            return abort_held_drag(tap, out_btns, max_btns);
        }
        if (tap_exceeded_duration(tap, t_ns)) {
            tap->state = TPP_TAP_DRAGGING;
        }
        return 0;

    case TPP_TAP_DRAGGING:
        if (!tap_drag_enabled(cfg)) {
            return abort_held_drag(tap, out_btns, max_btns);
        }
        return 0;

    case TPP_TAP_DRAGGING_WAIT:
        if (tap_drag_wait_expired(tap, cfg, t_ns)) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tap);
        }
        return n_out;
    }

    return n_out;
}

int tpp_tap_click_on_config_change(tpp_tap_click_t *tap,
                                   const tpp_config_t *cfg,
                                   bool has_contacts,
                                   tpp_event_button_t *out_btns,
                                   int max_btns) {
    if (!tap || !cfg) return 0;

    int n_out = 0;
    if (!cfg->tap_to_click) {
        if (tap_is_holding_left(tap->state)) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
        }
        reset_tap_tracking(tap);
        if (has_contacts) {
            tap->state = TPP_TAP_DEAD;
        }
        return n_out;
    }

    if (!tap_drag_enabled(cfg)) {
        if (tap->state == TPP_TAP_TAPPED) {
            n_out = push_click(out_btns, max_btns, n_out, TPP_BTN_LEFT);
            reset_tap_tracking(tap);
            if (has_contacts) {
                tap->state = TPP_TAP_DEAD;
            }
        } else if (tap_is_holding_left(tap->state)) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tap);
            if (has_contacts) {
                tap->state = TPP_TAP_DEAD;
            }
        }
    } else if (!tap_drag_lock_enabled(cfg)) {
        if (tap->state == TPP_TAP_DRAGGING_WAIT) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tap);
            if (has_contacts) {
                tap->state = TPP_TAP_DEAD;
            }
        } else if (tap->state == TPP_TAP_DRAGGING_OR_RELEASE) {
            tap->state = TPP_TAP_DRAGGING;
        }
    }

    if (tap->state == TPP_TAP_IDLE && has_contacts) {
        tap->state = TPP_TAP_DEAD;
    }
    return n_out;
}

int tpp_tap_click_cancel_all(tpp_tap_click_t *tap,
                             tpp_event_button_t *out_btns,
                             int max_btns) {
    if (!tap) return 0;

    int n_out = 0;
    if (tap->held_virtual_btn != 0) {
        n_out = push_btn(out_btns, max_btns, n_out, tap->held_virtual_btn, false);
        tap->held_virtual_btn = 0;
        tap->held_phys_btn = 0;
    }
    if (tap_is_holding_left(tap->state)) {
        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
    }
    reset_tap_tracking(tap);
    return n_out;
}

bool tpp_tap_click_needs_tick(const tpp_tap_click_t *tap, const tpp_config_t *cfg) {
    if (!tap || !cfg) return false;
    switch (tap->state) {
    case TPP_TAP_TAPPED:
    case TPP_TAP_DRAGGING_OR_DOUBLETAP:
    case TPP_TAP_DRAGGING_OR_RELEASE:
        return true;
    case TPP_TAP_DRAGGING_WAIT:
        return tap_drag_lock_timeout_active(cfg);
    case TPP_TAP_IDLE:
    case TPP_TAP_TOUCHING:
    case TPP_TAP_DEAD:
    case TPP_TAP_DRAGGING:
        return false;
    }
    return false;
}

bool tpp_tap_click_is_dragging(const tpp_tap_click_t *tap) {
    if (!tap) return false;
    return tap_is_holding_left(tap->state) || (tap->held_virtual_btn != 0);
}
