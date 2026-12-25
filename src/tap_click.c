#include "tap_click_internal.h"

#include <math.h>
#include <string.h>

static double ns_diff_s(uint64_t later_ns, uint64_t earlier_ns) {
    return (later_ns > earlier_ns) ? ((double)(later_ns - earlier_ns) / 1e9) : 0.0;
}

static bool contact_is_non_palm(const tpp_model_t *m, int32_t id) {
    for (int i = 0; i < m->contacts.count; i++) {
        if (m->contacts.slots[i].id == id) {
            tpp_contact_role_t role = m->contacts.slots[i].role;
            return (role == TPP_ROLE_ACTIVE || role == TPP_ROLE_SCROLL_LOCKED_OUT);
        }
    }
    return false;
}

static int find_anchor(const tpp_tap_click_t *tc, int32_t id) {
    for (int i = 0; i < tc->n_anchors; i++) {
        if (tc->anchors[i].id == id) return i;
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

static void reset_tap_tracking(tpp_tap_click_t *tc) {
    tc->state = TPP_TAP_IDLE;
    tc->start_ns = 0;
    tc->pending_lift_ns = 0;
    tc->drag_start_ns = 0;
    tc->drag_moved = false;
    tc->max_fingers = 0;
    tc->n_anchors = 0;
}

static void record_anchors(tpp_tap_click_t *tc, const tpp_contact_t *active, int n_active) {
    tc->n_anchors = 0;
    for (int i = 0; i < n_active && tc->n_anchors < TPP_MAX_CONTACTS; i++) {
        tc->anchors[tc->n_anchors].id = active[i].id;
        tc->anchors[tc->n_anchors].start_x_mm = active[i].x_mm;
        tc->anchors[tc->n_anchors].start_y_mm = active[i].y_mm;
        tc->n_anchors++;
    }
}

void tpp_tap_click_init(tpp_tap_click_t *tc) {
    if (!tc) return;
    memset(tc, 0, sizeof(*tc));
}

int tpp_tap_click_step_contacts(tpp_tap_click_t *tc,
                                const tpp_model_t *model,
                                const tpp_config_t *cfg,
                                uint64_t t_ns,
                                const tpp_contact_t *contacts,
                                int n_contacts,
                                bool had_momentum_before,
                                bool momentum_cancelled,
                                tpp_event_button_t *out_btns,
                                int max_btns) {
    if (!tc || !model || !cfg) return 0;

    int n_out = 0;

    if (!cfg->tap_to_click) {
        if (tc->state == TPP_TAP_PENDING_DRAG || tc->state == TPP_TAP_DRAGGING) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
        }
        reset_tap_tracking(tc);
        return n_out;
    }

    tpp_contact_t active[TPP_MAX_CONTACTS];
    int n_active = 0;
    for (int i = 0; i < n_contacts && n_active < TPP_MAX_CONTACTS; i++) {
        if (tpp_contact_is_touching(contacts[i].state) &&
            isfinite(contacts[i].x_mm) && isfinite(contacts[i].y_mm) &&
            contact_is_non_palm(model, contacts[i].id)) {
            active[n_active++] = contacts[i];
        }
    }

    /* Cap effective finger count using the span-guarded mode so wide palm pairs do not read as 2-finger taps. */
    int eff_fingers = n_active;
    if (model->mode == TPP_MODE_POINTER && eff_fingers > 1) {
        eff_fingers = 1;
    } else if (model->mode == TPP_MODE_SCROLL && eff_fingers > 2) {
        eff_fingers = 2;
    }

    bool disqualify = had_momentum_before ||
                      momentum_cancelled ||
                      (tc->held_virtual_btn != 0) ||
                      (model->scroll.state == TPP_SCROLL_ACTIVE);

    if (tc->state == TPP_TAP_PENDING_DRAG) {
        double timeout_s = (cfg->tap_drag_timeout_s > 0.0) ? cfg->tap_drag_timeout_s : 0.200;
        bool expired = !cfg->tap_drag || (ns_diff_s(t_ns, tc->pending_lift_ns) > timeout_s);

        if (n_active == 0) {
            if (expired) {
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
                reset_tap_tracking(tc);
            }
            return n_out;
        }

        if (!expired && !disqualify && eff_fingers == 1) {
            tc->state = TPP_TAP_DRAGGING;
            tc->drag_start_ns = t_ns;
            tc->drag_moved = false;
            record_anchors(tc, active, n_active);
            return 0;
        }

        /* Expired, disqualified, or multi-finger landing: release pending BTN_LEFT immediately. */
        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
        reset_tap_tracking(tc);
        tc->state = TPP_TAP_DEAD;
        return n_out;
    }

    if (tc->state == TPP_TAP_DRAGGING) {
        if (n_active == 0) {
            bool quick_double_tap = !tc->drag_moved &&
                                    ns_diff_s(t_ns, tc->drag_start_ns) <= TPP_TAP_MAX_DURATION_S;
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            if (quick_double_tap) {
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, true);
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            }
            reset_tap_tracking(tc);
            return n_out;
        }

        if (!cfg->tap_drag || eff_fingers > 1 || tc->held_virtual_btn != 0) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tc);
            tc->state = TPP_TAP_DEAD;
            return n_out;
        }

        if (!tc->drag_moved) {
            if (ns_diff_s(t_ns, tc->drag_start_ns) > TPP_TAP_MAX_DURATION_S) {
                tc->drag_moved = true;
            } else {
                for (int i = 0; i < n_active; i++) {
                    int idx = find_anchor(tc, active[i].id);
                    if (idx >= 0) {
                        double dist = hypot(active[i].x_mm - tc->anchors[idx].start_x_mm,
                                            active[i].y_mm - tc->anchors[idx].start_y_mm);
                        if (dist > TPP_TAP_MAX_MOVE_MM) {
                            tc->drag_moved = true;
                            break;
                        }
                    }
                }
            }
        }
        return 0;
    }

    if (n_active == 0) {
        if (tc->state == TPP_TAP_TOUCHING &&
            ns_diff_s(t_ns, tc->start_ns) <= TPP_TAP_MAX_DURATION_S) {
            if (tc->max_fingers == 1) {
                if (cfg->tap_drag && cfg->tap_drag_timeout_s > 0.0) {
                    n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, true);
                    reset_tap_tracking(tc);
                    tc->state = TPP_TAP_PENDING_DRAG;
                    tc->pending_lift_ns = t_ns;
                    return n_out;
                }
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, true);
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            } else if (tc->max_fingers == 2) {
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_RIGHT, true);
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_RIGHT, false);
            } else if (tc->max_fingers >= 3) {
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_MIDDLE, true);
                n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_MIDDLE, false);
            }
        }
        reset_tap_tracking(tc);
        return n_out;
    }

    if (tc->state == TPP_TAP_IDLE) {
        if (disqualify) {
            tc->state = TPP_TAP_DEAD;
            return 0;
        }
        tc->state = TPP_TAP_TOUCHING;
        tc->start_ns = t_ns;
        tc->max_fingers = eff_fingers;
        record_anchors(tc, active, n_active);
        return 0;
    }

    if (tc->state == TPP_TAP_DEAD) {
        return 0;
    }

    /* State == TPP_TAP_TOUCHING */
    if (disqualify || ns_diff_s(t_ns, tc->start_ns) > TPP_TAP_MAX_DURATION_S) {
        tc->state = TPP_TAP_DEAD;
        return 0;
    }

    if (eff_fingers > tc->max_fingers) {
        tc->max_fingers = eff_fingers;
    }

    for (int i = 0; i < n_active; i++) {
        int idx = find_anchor(tc, active[i].id);
        if (idx < 0) {
            if (tc->n_anchors < TPP_MAX_CONTACTS) {
                tc->anchors[tc->n_anchors].id = active[i].id;
                tc->anchors[tc->n_anchors].start_x_mm = active[i].x_mm;
                tc->anchors[tc->n_anchors].start_y_mm = active[i].y_mm;
                tc->n_anchors++;
            }
        } else {
            double dist = hypot(active[i].x_mm - tc->anchors[idx].start_x_mm,
                                active[i].y_mm - tc->anchors[idx].start_y_mm);
            if (dist > TPP_TAP_MAX_MOVE_MM) {
                tc->state = TPP_TAP_DEAD;
                return 0;
            }
        }
    }
    return 0;
}

int tpp_tap_click_step_button(tpp_tap_click_t *tc,
                              tpp_model_t *model,
                              bool is_buttonpad,
                              uint64_t t_ns,
                              uint32_t phys_btn_code,
                              bool is_down,
                              tpp_event_button_t *out_btns,
                              int max_btns) {
    if (!tc || !model) return 0;
    if (phys_btn_code != TPP_BTN_LEFT &&
        phys_btn_code != TPP_BTN_RIGHT &&
        phys_btn_code != TPP_BTN_MIDDLE) {
        return 0;
    }

    int n_out = 0;

    if (is_down) {
        /* Keep BTN_LEFT pressed under physical button tracking when a click arrives mid-tap-drag. */
        if (tc->state == TPP_TAP_PENDING_DRAG || tc->state == TPP_TAP_DRAGGING) {
            reset_tap_tracking(tc);
            tc->state = TPP_TAP_DEAD;
            tc->held_virtual_btn = TPP_BTN_LEFT;
            tpp_model_notify_click(model, t_ns, true);
            return 0;
        }
        tc->state = TPP_TAP_DEAD;

        if (tc->held_virtual_btn == 0) {
            uint32_t vbtn = phys_btn_code;
            if (is_buttonpad && phys_btn_code == TPP_BTN_LEFT) {
                if (model->mode == TPP_MODE_SCROLL) {
                    vbtn = TPP_BTN_RIGHT;
                } else if (model->mode == TPP_MODE_GESTURE) {
                    vbtn = TPP_BTN_MIDDLE;
                } else {
                    vbtn = TPP_BTN_LEFT;
                }
            }
            tc->held_virtual_btn = vbtn;
            n_out = push_btn(out_btns, max_btns, n_out, vbtn, true);
            if (vbtn == TPP_BTN_LEFT) {
                tpp_model_notify_click(model, t_ns, true);
            }
        }
    } else {
        if (tc->held_virtual_btn != 0) {
            uint32_t vbtn = tc->held_virtual_btn;
            tc->held_virtual_btn = 0;
            n_out = push_btn(out_btns, max_btns, n_out, vbtn, false);
            if (vbtn == TPP_BTN_LEFT) {
                tpp_model_notify_click(model, t_ns, false);
            }
        }
    }
    return n_out;
}

int tpp_tap_click_tick(tpp_tap_click_t *tc,
                       const tpp_config_t *cfg,
                       uint64_t t_ns,
                       tpp_event_button_t *out_btns,
                       int max_btns) {
    if (!tc || !cfg) return 0;

    int n_out = 0;
    if (tc->state == TPP_TAP_PENDING_DRAG) {
        double timeout_s = (cfg->tap_drag_timeout_s > 0.0) ? cfg->tap_drag_timeout_s : 0.200;
        if (!cfg->tap_to_click || !cfg->tap_drag || ns_diff_s(t_ns, tc->pending_lift_ns) >= timeout_s) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tc);
        }
    } else if (tc->state == TPP_TAP_DRAGGING && (!cfg->tap_to_click || !cfg->tap_drag)) {
        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
        reset_tap_tracking(tc);
        tc->state = TPP_TAP_DEAD;
    }
    return n_out;
}

int tpp_tap_click_on_config_change(tpp_tap_click_t *tc,
                                   const tpp_config_t *cfg,
                                   tpp_event_button_t *out_btns,
                                   int max_btns) {
    if (!tc || !cfg) return 0;

    int n_out = 0;
    if (!cfg->tap_to_click) {
        if (tc->state == TPP_TAP_PENDING_DRAG || tc->state == TPP_TAP_DRAGGING) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
        }
        reset_tap_tracking(tc);
    } else if (!cfg->tap_drag) {
        if (tc->state == TPP_TAP_PENDING_DRAG) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tc);
        } else if (tc->state == TPP_TAP_DRAGGING) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            reset_tap_tracking(tc);
            tc->state = TPP_TAP_DEAD;
        }
    }
    return n_out;
}

int tpp_tap_click_cancel_all(tpp_tap_click_t *tc,
                             tpp_event_button_t *out_btns,
                             int max_btns) {
    if (!tc) return 0;

    int n_out = 0;
    if (tc->held_virtual_btn != 0) {
        n_out = push_btn(out_btns, max_btns, n_out, tc->held_virtual_btn, false);
        tc->held_virtual_btn = 0;
    }
    if (tc->state == TPP_TAP_PENDING_DRAG || tc->state == TPP_TAP_DRAGGING) {
        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
    }
    reset_tap_tracking(tc);
    return n_out;
}

bool tpp_tap_click_needs_tick(const tpp_tap_click_t *tc) {
    return tc != NULL && tc->state == TPP_TAP_PENDING_DRAG;
}

bool tpp_tap_click_is_dragging(const tpp_tap_click_t *tc) {
    if (!tc) return false;
    return (tc->state == TPP_TAP_DRAGGING) || (tc->held_virtual_btn != 0);
}
