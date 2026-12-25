#include "tap_click_internal.h"

#include <math.h>
#include <string.h>

static double ns_diff_s(uint64_t later_ns, uint64_t earlier_ns) {
    return (later_ns > earlier_ns) ? ((double)(later_ns - earlier_ns) / 1e9) : 0.0;
}

static bool tap_drag_enabled(const tpp_config_t *cfg) {
    return cfg->tap_to_click && cfg->tap_drag && cfg->tap_drag_timeout_s > 0.0;
}

static bool tap_drag_expired(const tpp_tap_click_t *tap,
                             const tpp_config_t *cfg,
                             uint64_t t_ns) {
    return !tap_drag_enabled(cfg) ||
           (ns_diff_s(t_ns, tap->pending_lift_ns) >= cfg->tap_drag_timeout_s);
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

static void reset_tap_tracking(tpp_tap_click_t *tap) {
    tap->state = TPP_TAP_IDLE;
    tap->start_ns = 0;
    tap->pending_lift_ns = 0;
    tap->drag_start_ns = 0;
    tap->drag_moved = false;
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

    if (!cfg->tap_to_click) {
        return tpp_tap_click_on_config_change(tap, cfg, out_btns, max_btns);
    }

    if (!non_palm_contacts || n_non_palm < 0) n_non_palm = 0;
    if (n_non_palm > TPP_MAX_CONTACTS) n_non_palm = TPP_MAX_CONTACTS;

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
        tap->state = TPP_TAP_TOUCHING;
        tap->start_ns = t_ns;
        tap->max_fingers = effective_fingers;
        record_anchors(tap, non_palm_contacts, n_non_palm);
        return 0;

    case TPP_TAP_TOUCHING:
        if (n_non_palm == 0) {
            if (ns_diff_s(t_ns, tap->start_ns) <= TPP_TAP_MAX_DURATION_S) {
                if (tap->max_fingers == 1) {
                    if (tap_drag_enabled(cfg)) {
                        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, true);
                        reset_tap_tracking(tap);
                        tap->state = TPP_TAP_PENDING_DRAG;
                        tap->pending_lift_ns = t_ns;
                        return n_out;
                    }
                    n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, true);
                    n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
                } else if (tap->max_fingers == 2) {
                    n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_RIGHT, true);
                    n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_RIGHT, false);
                } else if (tap->max_fingers >= 3) {
                    n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_MIDDLE, true);
                    n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_MIDDLE, false);
                }
            }
            reset_tap_tracking(tap);
            return n_out;
        }

        if (disqualify || ns_diff_s(t_ns, tap->start_ns) > TPP_TAP_MAX_DURATION_S) {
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

    case TPP_TAP_PENDING_DRAG: {
        bool expired = tap_drag_expired(tap, cfg, t_ns);

        if (n_non_palm == 0) {
            if (expired) {
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
                reset_tap_tracking(tap);
            }
            return n_out;
        }

        if (!expired && !disqualify && effective_fingers == 1) {
            tap->state = TPP_TAP_DRAGGING;
            tap->drag_start_ns = t_ns;
            tap->drag_moved = false;
            record_anchors(tap, non_palm_contacts, n_non_palm);
            return 0;
        }

        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
        reset_tap_tracking(tap);
        tap->state = TPP_TAP_DEAD;
        return n_out;
    }

    case TPP_TAP_DRAGGING:
        if (n_non_palm == 0) {
            bool quick_double_tap = !tap->drag_moved &&
                                    ns_diff_s(t_ns, tap->drag_start_ns) <= TPP_TAP_MAX_DURATION_S;
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            if (quick_double_tap) {
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, true);
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            }
            reset_tap_tracking(tap);
            return n_out;
        }

        if (!tap_drag_enabled(cfg) || effective_fingers > 1 || tap->held_virtual_btn != 0) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tap);
            tap->state = TPP_TAP_DEAD;
            return n_out;
        }

        if (!tap->drag_moved) {
            if (ns_diff_s(t_ns, tap->drag_start_ns) > TPP_TAP_MAX_DURATION_S ||
                contacts_exceeded_tap_move(tap, non_palm_contacts, n_non_palm, false)) {
                tap->drag_moved = true;
            }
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
        if (tap->state == TPP_TAP_PENDING_DRAG || tap->state == TPP_TAP_DRAGGING) {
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
    if (tap->state == TPP_TAP_PENDING_DRAG) {
        if (tap_drag_expired(tap, cfg, t_ns)) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tap);
        }
    } else if (tap->state == TPP_TAP_DRAGGING && !tap_drag_enabled(cfg)) {
        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
        reset_tap_tracking(tap);
        tap->state = TPP_TAP_DEAD;
    }
    return n_out;
}

int tpp_tap_click_on_config_change(tpp_tap_click_t *tap,
                                   const tpp_config_t *cfg,
                                   tpp_event_button_t *out_btns,
                                   int max_btns) {
    if (!tap || !cfg) return 0;

    int n_out = 0;
    if (!cfg->tap_to_click) {
        if (tap->state == TPP_TAP_PENDING_DRAG || tap->state == TPP_TAP_DRAGGING) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
        }
        reset_tap_tracking(tap);
    } else if (!tap_drag_enabled(cfg)) {
        if (tap->state == TPP_TAP_PENDING_DRAG) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tap);
        } else if (tap->state == TPP_TAP_DRAGGING) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tap);
            tap->state = TPP_TAP_DEAD;
        }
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
    if (tap->state == TPP_TAP_PENDING_DRAG || tap->state == TPP_TAP_DRAGGING) {
        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
    }
    reset_tap_tracking(tap);
    return n_out;
}

bool tpp_tap_click_needs_tick(const tpp_tap_click_t *tap) {
    return tap != NULL && tap->state == TPP_TAP_PENDING_DRAG;
}

bool tpp_tap_click_is_dragging(const tpp_tap_click_t *tap) {
    if (!tap) return false;
    return (tap->state == TPP_TAP_DRAGGING) || (tap->held_virtual_btn != 0);
}
