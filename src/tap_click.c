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

void tpp_tap_click_step_contacts(tpp_tap_click_t *tc,
                                 const tpp_model_t *model,
                                 const tpp_config_t *cfg,
                                 uint64_t t_ns,
                                 const tpp_contact_t *contacts,
                                 int n_contacts,
                                 bool had_momentum_before,
                                 bool momentum_cancelled,
                                 uint32_t *btn_code_out,
                                 uint32_t *btn_action_out) {
    if (!tc || !model || !cfg || !btn_code_out || !btn_action_out) return;

    if (!cfg->tap_to_click) {
        if (tc->state == TPP_TAP_PENDING_DRAG || tc->state == TPP_TAP_DRAGGING) {
            *btn_code_out = TPP_BTN_LEFT;
            *btn_action_out = TPP_BTN_RELEASE;
        }
        tc->pending_double_tap = false;
        reset_tap_tracking(tc);
        return;
    }

    tpp_contact_t active[TPP_MAX_CONTACTS];
    int n_active = 0;
    for (int i = 0; i < n_contacts && n_active < TPP_MAX_CONTACTS; i++) {
        if ((contacts[i].state == 3 || contacts[i].state == 4) &&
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
                *btn_code_out = TPP_BTN_LEFT;
                *btn_action_out = TPP_BTN_RELEASE;
                reset_tap_tracking(tc);
            }
            return;
        }

        if (!expired && !disqualify && eff_fingers == 1) {
            tc->state = TPP_TAP_DRAGGING;
            tc->drag_start_ns = t_ns;
            tc->drag_moved = false;
            record_anchors(tc, active, n_active);
            return;
        }

        /* Expired, disqualified, or multi-finger landing: release pending BTN_LEFT immediately. */
        *btn_code_out = TPP_BTN_LEFT;
        *btn_action_out = TPP_BTN_RELEASE;
        reset_tap_tracking(tc);
        tc->state = TPP_TAP_DEAD;
        return;
    }

    if (tc->state == TPP_TAP_DRAGGING) {
        if (n_active == 0) {
            bool quick_double_tap = !tc->drag_moved &&
                                    ns_diff_s(t_ns, tc->drag_start_ns) <= TPP_TAP_MAX_DURATION_S;
            *btn_code_out = TPP_BTN_LEFT;
            *btn_action_out = TPP_BTN_RELEASE;
            reset_tap_tracking(tc);
            if (quick_double_tap) {
                tc->pending_double_tap = true;
            }
            return;
        }

        if (!cfg->tap_drag || eff_fingers > 1 || tc->held_virtual_btn != 0) {
            *btn_code_out = TPP_BTN_LEFT;
            *btn_action_out = TPP_BTN_RELEASE;
            reset_tap_tracking(tc);
            tc->state = TPP_TAP_DEAD;
            return;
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
        return;
    }

    if (n_active == 0) {
        if (tc->state == TPP_TAP_TOUCHING &&
            ns_diff_s(t_ns, tc->start_ns) <= TPP_TAP_MAX_DURATION_S) {
            if (tc->max_fingers == 1) {
                if (cfg->tap_drag && cfg->tap_drag_timeout_s > 0.0) {
                    *btn_code_out = TPP_BTN_LEFT;
                    *btn_action_out = TPP_BTN_PRESS;
                    reset_tap_tracking(tc);
                    tc->state = TPP_TAP_PENDING_DRAG;
                    tc->pending_lift_ns = t_ns;
                    return;
                }
                *btn_code_out = TPP_BTN_LEFT;
                *btn_action_out = TPP_BTN_TAP;
            } else if (tc->max_fingers == 2) {
                *btn_code_out = TPP_BTN_RIGHT;
                *btn_action_out = TPP_BTN_TAP;
            } else if (tc->max_fingers >= 3) {
                *btn_code_out = TPP_BTN_MIDDLE;
                *btn_action_out = TPP_BTN_TAP;
            }
        }
        reset_tap_tracking(tc);
        return;
    }

    if (tc->state == TPP_TAP_IDLE) {
        if (disqualify) {
            tc->state = TPP_TAP_DEAD;
            return;
        }
        tc->state = TPP_TAP_TOUCHING;
        tc->start_ns = t_ns;
        tc->max_fingers = eff_fingers;
        record_anchors(tc, active, n_active);
        return;
    }

    if (tc->state == TPP_TAP_DEAD) {
        return;
    }

    /* State == TPP_TAP_TOUCHING */
    if (disqualify || ns_diff_s(t_ns, tc->start_ns) > TPP_TAP_MAX_DURATION_S) {
        tc->state = TPP_TAP_DEAD;
        return;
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
                return;
            }
        }
    }
}

void tpp_tap_click_step_button(tpp_tap_click_t *tc,
                               tpp_model_t *model,
                               bool is_buttonpad,
                               uint64_t t_ns,
                               uint32_t phys_btn_code,
                               bool is_down,
                               uint32_t *btn_code_out,
                               uint32_t *btn_action_out) {
    if (!tc || !model || !btn_code_out || !btn_action_out) return;
    if (phys_btn_code != TPP_BTN_LEFT &&
        phys_btn_code != TPP_BTN_RIGHT &&
        phys_btn_code != TPP_BTN_MIDDLE) {
        return;
    }

    tc->pending_double_tap = false;

    if (is_down) {
        /* Keep BTN_LEFT pressed under physical button tracking when a click arrives mid-tap-drag. */
        if (tc->state == TPP_TAP_PENDING_DRAG || tc->state == TPP_TAP_DRAGGING) {
            reset_tap_tracking(tc);
            tc->state = TPP_TAP_DEAD;
            tc->held_virtual_btn = TPP_BTN_LEFT;
            tpp_model_notify_click(model, t_ns, true);
            return;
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
            *btn_code_out = vbtn;
            *btn_action_out = TPP_BTN_PRESS;
            if (vbtn == TPP_BTN_LEFT) {
                tpp_model_notify_click(model, t_ns, true);
            }
        }
    } else {
        if (tc->held_virtual_btn != 0) {
            uint32_t vbtn = tc->held_virtual_btn;
            tc->held_virtual_btn = 0;
            *btn_code_out = vbtn;
            *btn_action_out = TPP_BTN_RELEASE;
            if (vbtn == TPP_BTN_LEFT) {
                tpp_model_notify_click(model, t_ns, false);
            }
        }
    }
}

void tpp_tap_click_tick(tpp_tap_click_t *tc,
                        const tpp_config_t *cfg,
                        uint64_t t_ns,
                        uint32_t *btn_code_out,
                        uint32_t *btn_action_out) {
    if (!tc || !cfg || !btn_code_out || !btn_action_out) return;
    if (*btn_action_out != TPP_BTN_NONE) return;

    if (tc->pending_double_tap) {
        tc->pending_double_tap = false;
        *btn_code_out = TPP_BTN_LEFT;
        *btn_action_out = TPP_BTN_TAP;
        return;
    }

    if (tc->state == TPP_TAP_PENDING_DRAG) {
        double timeout_s = (cfg->tap_drag_timeout_s > 0.0) ? cfg->tap_drag_timeout_s : 0.200;
        if (!cfg->tap_to_click || !cfg->tap_drag || ns_diff_s(t_ns, tc->pending_lift_ns) >= timeout_s) {
            *btn_code_out = TPP_BTN_LEFT;
            *btn_action_out = TPP_BTN_RELEASE;
            reset_tap_tracking(tc);
        }
    } else if (tc->state == TPP_TAP_DRAGGING && (!cfg->tap_to_click || !cfg->tap_drag)) {
        *btn_code_out = TPP_BTN_LEFT;
        *btn_action_out = TPP_BTN_RELEASE;
        reset_tap_tracking(tc);
        tc->state = TPP_TAP_DEAD;
    }
}

bool tpp_tap_click_needs_tick(const tpp_tap_click_t *tc) {
    if (!tc) return false;
    return (tc->state == TPP_TAP_PENDING_DRAG) || tc->pending_double_tap;
}

bool tpp_tap_click_is_dragging(const tpp_tap_click_t *tc) {
    if (!tc) return false;
    return (tc->state == TPP_TAP_DRAGGING) || (tc->held_virtual_btn != 0);
}
