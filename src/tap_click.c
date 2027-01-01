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

static bool tap_is_holding_tap_drag_left(tpp_tap_state_t state) {
    return state == TPP_TAP_DRAGGING_OR_DOUBLETAP ||
           state == TPP_TAP_DRAGGING ||
           state == TPP_TAP_DRAGGING_WAIT ||
           state == TPP_TAP_DRAGGING_OR_RELEASE;
}

static bool tap_is_holding_left(tpp_tap_state_t state) {
    return tap_is_holding_tap_drag_left(state) || state == TPP_TAP_MULTIFINGER_DRAG;
}

static int phys_btn_slot(uint32_t phys_btn_code) {
    if (phys_btn_code == TPP_BTN_LEFT) return TPP_PHYS_BTN_LEFT;
    if (phys_btn_code == TPP_BTN_RIGHT) return TPP_PHYS_BTN_RIGHT;
    if (phys_btn_code == TPP_BTN_MIDDLE) return TPP_PHYS_BTN_MIDDLE;
    return -1;
}

static bool tap_has_held_physical_btn(const tpp_tap_click_t *tap) {
    for (int i = 0; i < TPP_PHYS_BTN_COUNT; i++) {
        if (tap->held_virtual_for_phys[i] != 0U) return true;
    }
    return false;
}

static bool tap_is_holding_physical_left(const tpp_tap_click_t *tap) {
    for (int i = 0; i < TPP_PHYS_BTN_COUNT; i++) {
        if (tap->held_virtual_for_phys[i] == TPP_BTN_LEFT) return true;
    }
    return false;
}

static bool tap_middle_emu_waiting(const tpp_tap_click_t *tap) {
    return tap->middle_emu_state == TPP_MIDDLE_LEFT_MAYBE ||
           tap->middle_emu_state == TPP_MIDDLE_RIGHT_MAYBE;
}

static bool tap_middle_emu_holding(const tpp_tap_click_t *tap) {
    return tap_middle_emu_waiting(tap) || tap->middle_emu_state == TPP_MIDDLE_BOTH;
}

static bool tap_middle_emu_expired(const tpp_tap_click_t *tap, uint64_t t_ns) {
    return tpp_ns_diff_s(t_ns, tap->middle_emu_down_ns) >= TPP_MIDDLE_EMU_TIMEOUT_S;
}

static bool tap_exceeded_duration(const tpp_tap_click_t *tap, uint64_t t_ns) {
    return tpp_ns_diff_s(t_ns, tap->touchdown_ns) > TPP_TAP_MAX_DURATION_S;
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
        memset(&out_btns[count], 0, sizeof(out_btns[count]));
        out_btns[count].code = code;
        out_btns[count].pressed = pressed;
        return count + 1;
    }
    return count;
}

static bool tap_has_unverified_anchor(const tpp_tap_click_t *tap) {
    for (int i = 0; i < tap->n_anchors; i++) {
        if (!tap->anchors[i].verified) return true;
    }
    return false;
}

static double tap_anchors_max_travel_mm(const tpp_tap_click_t *tap) {
    double max_mm = 0.0;
    for (int i = 0; i < tap->n_anchors; i++) {
        if (tap->anchors[i].max_travel_mm > max_mm) {
            max_mm = tap->anchors[i].max_travel_mm;
        }
    }
    return max_mm;
}

static int32_t tap_primary_anchor_id(const tpp_tap_click_t *tap) {
    return (tap->n_anchors > 0) ? tap->anchors[0].id : TPP_LOG_CONTACT_ID_NONE;
}

static void tap_log_committed(tpp_tap_click_t *tap,
                              uint64_t t_ns,
                              tpp_log_tap_commit_path_t commit_path,
                              uint32_t button_code) {
    if (!tpp_log_ring_enabled(tap->log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP)) return;
    tpp_log_record_t rec = tpp_log_make_record(
        t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP, TPP_LOG_TAP_COMMITTED,
        tap_primary_anchor_id(tap));
    if (tap->n_anchors > 0) {
        const tpp_tap_anchor_t *a = &tap->anchors[0];
        rec.data.tap_commit.x_mm = (float)a->start_x_mm;
        rec.data.tap_commit.y_mm = (float)a->start_y_mm;
        if ((a->seen_flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) {
            rec.data.tap_commit.major_mm = (float)a->peak_major_mm;
        } else if ((a->seen_flags & TPP_CONTACT_HAS_SIZE) != 0U) {
            rec.data.tap_commit.major_mm = (float)a->peak_size;
        }
        rec.data.tap_commit.pressure = (float)a->peak_pressure;
        rec.data.tap_commit.flags = a->seen_flags;
    }
    rec.data.tap_commit.travel_mm = (float)tap_anchors_max_travel_mm(tap);
    rec.data.tap_commit.duration_s = (tap->lift_ns >= tap->touchdown_ns)
        ? (float)tpp_ns_diff_s(tap->lift_ns, tap->touchdown_ns)
        : 0.0f;
    rec.data.tap_commit.dt_since_key_s =
        tap->touchdown_has_last_key ? (float)tap->touchdown_dt_since_key_s : 0.0f;
    rec.data.tap_commit.button_code = button_code;
    rec.data.tap_commit.commit_path = (uint8_t)commit_path;
    rec.data.tap_commit.fingers = (tap->max_fingers <= 0)
        ? 0U
        : ((tap->max_fingers > 255) ? 255U : (uint8_t)tap->max_fingers);
    rec.data.tap_commit.verified = (tap->n_anchors > 0) && !tap_has_unverified_anchor(tap);
    rec.data.tap_commit.has_last_key = tap->touchdown_has_last_key;
    tpp_log_ring_push(tap->log, &rec);
}

static int emit_tap_click(tpp_tap_click_t *tap,
                          uint64_t t_ns,
                          tpp_log_tap_commit_path_t commit_path,
                          uint32_t code,
                          tpp_event_button_t *out_btns,
                          int max_btns,
                          int count) {
    tap_log_committed(tap, t_ns, commit_path, code);
    count = push_btn(out_btns, max_btns, count, code, true);
    return push_btn(out_btns, max_btns, count, code, false);
}

static void reset_tap_tracking(tpp_tap_click_t *tap) {
    tap->state = TPP_TAP_IDLE;
    tap->touchdown_ns = 0;
    tap->lift_ns = 0;
    tap->verify_deadline_ns = 0;
    tap->verify_button_code = 0;
    tap->max_fingers = 0;
    tap->n_anchors = 0;
    tap->touchdown_has_last_key = false;
    tap->touchdown_dt_since_key_s = 0.0;
}

static void enter_dead_state(tpp_tap_click_t *tap) {
    reset_tap_tracking(tap);
    tap->state = TPP_TAP_DEAD;
}

static void enter_tapped_state(tpp_tap_click_t *tap, uint64_t t_ns) {
    tap->state = TPP_TAP_TAPPED;
    tap->lift_ns = t_ns;
    tap->verify_deadline_ns = 0ULL;
    tap->verify_button_code = 0U;
}

static uint32_t pending_click_button(const tpp_tap_click_t *tap) {
    if (tap->state == TPP_TAP_TAPPED) return TPP_BTN_LEFT;
    if (tap->state == TPP_TAP_VERIFY_WAIT) return tap->verify_button_code;
    return 0U;
}

static int flush_pending_click(tpp_tap_click_t *tap,
                               uint64_t t_ns,
                               tpp_log_tap_commit_path_t commit_path,
                               tpp_event_button_t *out_btns,
                               int max_btns,
                               int n_out) {
    uint32_t btn = pending_click_button(tap);
    if (btn != 0U) {
        n_out = emit_tap_click(tap, t_ns, commit_path, btn, out_btns, max_btns, n_out);
    }
    reset_tap_tracking(tap);
    return n_out;
}

static bool tap_verify_wait_expired(const tpp_tap_click_t *tap, uint64_t t_ns) {
    return t_ns >= tap->verify_deadline_ns;
}

static void merge_anchor_metrics(tpp_tap_anchor_t *anchor,
                                 uint32_t flags,
                                 double major_mm,
                                 double size,
                                 double pressure) {
    anchor->seen_flags |= flags;
    if ((flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) {
        anchor->verified = true;
        if (isfinite(major_mm) && major_mm > anchor->peak_major_mm) {
            anchor->peak_major_mm = major_mm;
        }
    }
    if ((flags & TPP_CONTACT_HAS_SIZE) != 0U &&
        isfinite(size) && size > anchor->peak_size) {
        anchor->peak_size = size;
    }
    if ((flags & TPP_CONTACT_HAS_PRESSURE) != 0U &&
        isfinite(pressure) && pressure > anchor->peak_pressure) {
        anchor->peak_pressure = pressure;
    }
}

static void update_anchor_metrics(tpp_tap_anchor_t *anchor, const tpp_contact_t *contact) {
    merge_anchor_metrics(anchor, contact->flags, contact->major_mm, contact->size,
                         contact->pressure);
}

static void append_anchor(tpp_tap_click_t *tap, const tpp_contact_t *contact) {
    if (tap->n_anchors >= TPP_MAX_CONTACTS) return;
    tpp_tap_anchor_t *anchor = &tap->anchors[tap->n_anchors++];
    memset(anchor, 0, sizeof(*anchor));
    anchor->id = contact->id;
    anchor->start_x_mm = contact->x_mm;
    anchor->start_y_mm = contact->y_mm;
    update_anchor_metrics(anchor, contact);
}

static void record_anchors(tpp_tap_click_t *tap, const tpp_contact_t *contacts, int n_contacts) {
    tap->n_anchors = 0;
    for (int i = 0; i < n_contacts && tap->n_anchors < TPP_MAX_CONTACTS; i++) {
        append_anchor(tap, &contacts[i]);
    }
}

static void begin_touch_tracking(tpp_tap_click_t *tap,
                                 tpp_tap_state_t state,
                                 uint64_t t_ns,
                                 int fingers,
                                 const tpp_tap_frame_ctx_t *ctx,
                                 const tpp_contact_t *contacts,
                                 int n_contacts) {
    tap->state = state;
    tap->touchdown_ns = t_ns;
    tap->lift_ns = 0;
    tap->verify_deadline_ns = 0;
    tap->verify_button_code = 0;
    tap->max_fingers = fingers;
    if (ctx && ctx->has_last_key && isfinite(ctx->dt_since_key_s) && ctx->dt_since_key_s >= 0.0) {
        tap->touchdown_has_last_key = true;
        tap->touchdown_dt_since_key_s = ctx->dt_since_key_s;
    } else {
        tap->touchdown_has_last_key = false;
        tap->touchdown_dt_since_key_s = 0.0;
    }
    record_anchors(tap, contacts, n_contacts);
}

static bool update_tap_anchors(tpp_tap_click_t *tap,
                               const tpp_contact_t *contacts,
                               int n_contacts,
                               bool record_new_anchors) {
    bool exceeded = false;
    for (int i = 0; i < n_contacts; i++) {
        int anchor_idx = find_anchor(tap, contacts[i].id);
        if (anchor_idx < 0) {
            if (record_new_anchors) {
                append_anchor(tap, &contacts[i]);
            }
        } else {
            tpp_tap_anchor_t *anchor = &tap->anchors[anchor_idx];
            update_anchor_metrics(anchor, &contacts[i]);
            double dist_mm = hypot(contacts[i].x_mm - anchor->start_x_mm,
                                   contacts[i].y_mm - anchor->start_y_mm);
            if (!isfinite(dist_mm)) {
                exceeded = true;
            } else {
                if (dist_mm > anchor->max_travel_mm) {
                    anchor->max_travel_mm = dist_mm;
                }
                if (dist_mm > TPP_TAP_MAX_MOVE_MM) {
                    exceeded = true;
                }
            }
        }
    }
    return exceeded;
}

static void reset_middle_emu(tpp_tap_click_t *tap) {
    tap->middle_emu_state = TPP_MIDDLE_IDLE;
    tap->middle_emu_down_ns = 0;
    tap->middle_emu_pending_virtual = 0;
}

static bool should_promote_to_dragging(tpp_tap_click_t *tap,
                                       uint64_t t_ns,
                                       const tpp_contact_t *contacts,
                                       int n_contacts) {
    bool moved = update_tap_anchors(tap, contacts, n_contacts, false);
    return tap_exceeded_duration(tap, t_ns) || moved;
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
                           bool consume_touch,
                           tpp_event_button_t *out_btns,
                           int max_btns,
                           int n_out) {
    n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
    if (consume_touch) {
        enter_dead_state(tap);
    } else {
        reset_tap_tracking(tap);
    }
    return n_out;
}

static void tap_log_cancel(tpp_tap_click_t *tap,
                           uint64_t t_ns,
                           int32_t contact_id,
                           tpp_log_tap_cancel_reason_t reason) {
    if (!tpp_log_ring_enabled(tap->log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP)) return;
    double dur_s = (t_ns > 0ULL && tap->touchdown_ns > 0ULL && t_ns >= tap->touchdown_ns)
        ? tpp_ns_diff_s(t_ns, tap->touchdown_ns) : 0.0;
    uint32_t fingers = (tap->max_fingers > 0) ? (uint32_t)tap->max_fingers : 0U;
    tpp_log_record_t rec = tpp_log_make_record(
        t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP, TPP_LOG_TAP_CANCELLED, contact_id);
    rec.data.tap_cancel.travel_mm = tap_anchors_max_travel_mm(tap);
    rec.data.tap_cancel.duration_s = dur_s;
    rec.data.tap_cancel.reason = (uint32_t)reason;
    rec.data.tap_cancel.fingers = fingers;
    tpp_log_ring_push(tap->log, &rec);
}

static int tap_cancel_to_state(tpp_tap_click_t *tap,
                               uint64_t t_ns,
                               int32_t contact_id,
                               tpp_log_tap_cancel_reason_t reason,
                               bool consume_touch,
                               tpp_event_button_t *out_btns,
                               int max_btns,
                               int n_out) {
    bool release_left = tap_is_holding_tap_drag_left(tap->state);
    tap_log_cancel(tap, t_ns, contact_id, reason);
    if (release_left) {
        return abort_held_drag(tap, consume_touch, out_btns, max_btns, n_out);
    }
    if (consume_touch) {
        enter_dead_state(tap);
    } else {
        reset_tap_tracking(tap);
    }
    return n_out;
}

static void tap_log_verify_wait(tpp_tap_click_t *tap,
                                uint64_t t_ns,
                                int32_t contact_id,
                                uint64_t deadline_ns,
                                uint32_t button_code) {
    if (!tpp_log_ring_enabled(tap->log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP)) return;
    tpp_log_record_t rec = tpp_log_make_record(
        t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP, TPP_LOG_TAP_VERIFY_WAIT, contact_id);
    rec.data.tap_verify.deadline_ns = deadline_ns;
    rec.data.tap_verify.button_code = button_code;
    tpp_log_ring_push(tap->log, &rec);
}

static int32_t find_palm_locked_anchor_id(const tpp_tap_click_t *tap,
                                          const tpp_tap_frame_ctx_t *ctx) {
    if (!ctx->palm_locked_ids || ctx->n_palm_locked <= 0 || tap->n_anchors <= 0) {
        return TPP_LOG_CONTACT_ID_NONE;
    }
    for (int i = 0; i < ctx->n_palm_locked; i++) {
        if (find_anchor(tap, ctx->palm_locked_ids[i]) >= 0) {
            return ctx->palm_locked_ids[i];
        }
    }
    return TPP_LOG_CONTACT_ID_NONE;
}

static int cancel_anchored_tap_state(tpp_tap_click_t *tap,
                                     uint64_t t_ns,
                                     int32_t contact_id,
                                     tpp_log_tap_cancel_reason_t reason,
                                     bool has_live_non_palm,
                                     tpp_event_button_t *out_btns,
                                     int max_btns,
                                     bool *handled) {
    if (handled) *handled = false;
    switch (tap->state) {
    case TPP_TAP_TOUCHING:
    case TPP_TAP_TAPPED:
    case TPP_TAP_VERIFY_WAIT:
    case TPP_TAP_DRAGGING_OR_DOUBLETAP:
    case TPP_TAP_DRAGGING:
    case TPP_TAP_DRAGGING_OR_RELEASE:
        if (handled) *handled = true;
        return tap_cancel_to_state(tap, t_ns, contact_id, reason, has_live_non_palm,
                                   out_btns, max_btns, 0);

    case TPP_TAP_IDLE:
    case TPP_TAP_DEAD:
    case TPP_TAP_DRAGGING_WAIT:
    case TPP_TAP_MULTIFINGER_DRAG:
        return 0;
    }

    return 0;
}

static int cancel_if_anchored_palm_locked(tpp_tap_click_t *tap,
                                          uint64_t t_ns,
                                          int n_non_palm,
                                          const tpp_tap_frame_ctx_t *ctx,
                                          tpp_event_button_t *out_btns,
                                          int max_btns,
                                          bool *handled) {
    *handled = false;
    int32_t palm_id = find_palm_locked_anchor_id(tap, ctx);
    if (palm_id == TPP_LOG_CONTACT_ID_NONE) {
        return 0;
    }
    return cancel_anchored_tap_state(tap, t_ns, palm_id, TPP_LOG_TAP_CANCEL_PALM,
                                     n_non_palm > 0, out_btns, max_btns, handled);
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

static uint32_t map_physical_button(uint32_t phys_btn_code, bool left_handed) {
    if (!left_handed) {
        return phys_btn_code;
    }
    if (phys_btn_code == TPP_BTN_LEFT) return TPP_BTN_RIGHT;
    if (phys_btn_code == TPP_BTN_RIGHT) return TPP_BTN_LEFT;
    return phys_btn_code;
}

static uint32_t resolve_button_area(const tpp_config_t *cfg,
                                    const tpp_tap_button_ctx_t *btn_ctx) {
    if (!isfinite(btn_ctx->pad_width_mm) || btn_ctx->pad_width_mm <= 0.0 ||
        !isfinite(btn_ctx->pad_height_mm) || btn_ctx->pad_height_mm <= 0.0 ||
        !btn_ctx->contacts || btn_ctx->n_contacts <= 0) {
        return TPP_BTN_LEFT;
    }

    double strip_h = tpp_bottom_strip_height_mm(btn_ctx->pad_height_mm);

    if (cfg->middle_button_emulation) {
        bool has_left = false;
        bool has_right = false;
        double mid_x = 0.5 * btn_ctx->pad_width_mm;
        for (int i = 0; i < btn_ctx->n_contacts; i++) {
            const tpp_contact_t *contact = &btn_ctx->contacts[i];
            if (!tpp_contact_coords_valid(contact) || contact->y_mm > strip_h) continue;
            if (contact->x_mm < mid_x) {
                has_left = true;
            } else {
                has_right = true;
            }
        }
        if (has_left && has_right) return TPP_BTN_MIDDLE;
        if (has_right) return map_physical_button(TPP_BTN_RIGHT, cfg->left_handed);
        if (has_left) return map_physical_button(TPP_BTN_LEFT, cfg->left_handed);
        return TPP_BTN_LEFT;
    }

    const tpp_contact_t *lowest = NULL;
    for (int i = 0; i < btn_ctx->n_contacts; i++) {
        const tpp_contact_t *contact = &btn_ctx->contacts[i];
        if (!tpp_contact_coords_valid(contact) || contact->y_mm > strip_h) continue;
        if (!lowest || contact->y_mm < lowest->y_mm) {
            lowest = contact;
        }
    }
    if (!lowest) {
        return TPP_BTN_LEFT;
    }

    double x_ratio = lowest->x_mm / btn_ctx->pad_width_mm;
    if (x_ratio >= TPP_BUTTON_AREA_MIDDLE_MIN_X && x_ratio <= TPP_BUTTON_AREA_MIDDLE_MAX_X) {
        return TPP_BTN_MIDDLE;
    }
    if (x_ratio > TPP_BUTTON_AREA_MIDDLE_MAX_X) {
        return map_physical_button(TPP_BTN_RIGHT, cfg->left_handed);
    }
    return map_physical_button(TPP_BTN_LEFT, cfg->left_handed);
}

static uint32_t resolve_virtual_button(const tpp_config_t *cfg,
                                       const tpp_tap_button_ctx_t *btn_ctx,
                                       uint32_t phys_btn_code) {
    if (!btn_ctx->is_clickpad || phys_btn_code != TPP_BTN_LEFT) {
        return map_physical_button(phys_btn_code, cfg->left_handed);
    }

    switch ((tpp_click_method_t)cfg->click_method) {
    case TPP_CLICK_METHOD_CLICKFINGER:
        if (btn_ctx->eligible_fingers == 2) return TPP_BTN_RIGHT;
        if (btn_ctx->eligible_fingers >= 3) return TPP_BTN_MIDDLE;
        return TPP_BTN_LEFT;

    case TPP_CLICK_METHOD_BUTTON_AREAS:
        return resolve_button_area(cfg, btn_ctx);

    case TPP_CLICK_METHOD_NONE:
        return TPP_BTN_LEFT;
    }
    return TPP_BTN_LEFT;
}

static int apply_resolved_press(tpp_tap_click_t *tap,
                                uint64_t t_ns,
                                int phys_slot,
                                uint32_t virtual_btn,
                                tpp_event_button_t *out_btns,
                                int max_btns,
                                int n_out,
                                tpp_click_notify_t *click_notify_out) {
    if (phys_slot >= 0 && tap->held_virtual_for_phys[phys_slot] != 0U) {
        return n_out;
    }

    if (tap->state == TPP_TAP_TOUCHING) {
        tap_log_cancel(tap, t_ns, tap_primary_anchor_id(tap), TPP_LOG_TAP_CANCEL_BUTTON);
    } else if (tap->state == TPP_TAP_TAPPED || tap->state == TPP_TAP_VERIFY_WAIT) {
        uint32_t pending_btn = pending_click_button(tap);
        if (pending_btn == TPP_BTN_LEFT && virtual_btn == TPP_BTN_LEFT) {
            tap_log_cancel(tap, t_ns, tap_primary_anchor_id(tap), TPP_LOG_TAP_CANCEL_BUTTON);
        } else if (pending_btn != 0U) {
            n_out = emit_tap_click(tap, t_ns, TPP_LOG_TAP_COMMIT_FLUSHED, pending_btn,
                                   out_btns, max_btns, n_out);
        }
    } else if (tap_is_holding_left(tap->state)) {
        if (virtual_btn == TPP_BTN_LEFT) {
            /* Hand off the held tap-drag BTN_LEFT to physical tracking without a duplicate press. */
            enter_dead_state(tap);
            if (phys_slot >= 0) {
                tap->held_virtual_for_phys[phys_slot] = TPP_BTN_LEFT;
            }
            if (click_notify_out) *click_notify_out = TPP_CLICK_NOTIFY_DOWN;
            return n_out;
        }
        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
    }

    enter_dead_state(tap);
    if (phys_slot >= 0) {
        tap->held_virtual_for_phys[phys_slot] = virtual_btn;
    }
    n_out = push_btn(out_btns, max_btns, n_out, virtual_btn, true);
    if (virtual_btn == TPP_BTN_LEFT && click_notify_out) {
        *click_notify_out = TPP_CLICK_NOTIFY_DOWN;
    }
    return n_out;
}

static int flush_middle_emu_maybe(tpp_tap_click_t *tap,
                                  uint64_t t_ns,
                                  tpp_event_button_t *out_btns,
                                  int max_btns,
                                  int n_out,
                                  tpp_click_notify_t *click_notify_out) {
    int slot = (tap->middle_emu_state == TPP_MIDDLE_LEFT_MAYBE)
                   ? TPP_PHYS_BTN_LEFT : TPP_PHYS_BTN_RIGHT;
    uint32_t virtual_btn = tap->middle_emu_pending_virtual;
    reset_middle_emu(tap);
    return apply_resolved_press(tap, t_ns, slot, virtual_btn, out_btns, max_btns, n_out,
                                click_notify_out);
}

void tpp_tap_click_init(tpp_tap_click_t *tap) {
    if (!tap) return;
    memset(tap, 0, sizeof(*tap));
}

void tpp_tap_click_set_log(tpp_tap_click_t *tap, tpp_log_ring_t *log) {
    if (!tap) return;
    tap->log = log;
}

static tpp_log_tap_cancel_reason_t disqualify_reason(const tpp_tap_frame_ctx_t *ctx) {
    if (ctx->had_momentum_before || ctx->momentum_cancelled) return TPP_LOG_TAP_CANCEL_MOMENTUM;
    if (ctx->scroll_active) return TPP_LOG_TAP_CANCEL_SCROLL;
    if (ctx->pinch_active) return TPP_LOG_TAP_CANCEL_PINCH;
    return TPP_LOG_TAP_CANCEL_BUTTON;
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

    bool palm_cancelled = false;
    int n_palm_out = cancel_if_anchored_palm_locked(
        tap, t_ns, n_non_palm, ctx, out_btns, max_btns, &palm_cancelled);
    if (palm_cancelled) {
        return n_palm_out;
    }

    int effective_fingers = ctx->eligible_fingers;
    if (effective_fingers < 0) effective_fingers = 0;
    if (effective_fingers > n_non_palm) effective_fingers = n_non_palm;

    bool phys_held = tap_has_held_physical_btn(tap) || (tap->middle_emu_state == TPP_MIDDLE_BOTH);
    bool disqualify = ctx->had_momentum_before ||
                      ctx->momentum_cancelled ||
                      phys_held ||
                      tap_middle_emu_waiting(tap) ||
                      ctx->scroll_active ||
                      ctx->pinch_active;

    int n_out = 0;

    switch (tap->state) {
    case TPP_TAP_IDLE:
        if (n_non_palm == 0) {
            return 0;
        }
        if (disqualify || effective_fingers == 0) {
            enter_dead_state(tap);
            return 0;
        }
        begin_touch_tracking(tap, TPP_TAP_TOUCHING, t_ns, effective_fingers, ctx,
                             non_palm_contacts, n_non_palm);
        return 0;

    case TPP_TAP_TOUCHING:
        if (n_non_palm == 0) {
            if (tap_exceeded_duration(tap, t_ns)) {
                return tap_cancel_to_state(tap, t_ns, tap_primary_anchor_id(tap),
                                           TPP_LOG_TAP_CANCEL_DURATION, false,
                                           out_btns, max_btns, n_out);
            }
            if (tap->max_fingers == 1 && tap_drag_enabled(cfg)) {
                /* Preserve anchors and touchdown_ns so async telemetry can still cancel. */
                enter_tapped_state(tap, t_ns);
                return 0;
            }
            uint32_t btn = resolve_tap_button(tap->max_fingers, cfg->tap_button_map);
            if (btn != 0U) {
                uint64_t deadline = tpp_add_ns_sat(tap->touchdown_ns, ctx->verify_window_ns);
                if (ctx->verify_window_ns > 0ULL &&
                    tap_has_unverified_anchor(tap) &&
                    t_ns < deadline) {
                    tap->state = TPP_TAP_VERIFY_WAIT;
                    tap->lift_ns = t_ns;
                    tap->verify_deadline_ns = deadline;
                    tap->verify_button_code = btn;
                    tap_log_verify_wait(tap, t_ns, tap_primary_anchor_id(tap), deadline, btn);
                    return 0;
                }
                tap->lift_ns = t_ns;
                n_out = emit_tap_click(tap, t_ns, TPP_LOG_TAP_COMMIT_IMMEDIATE, btn,
                                       out_btns, max_btns, n_out);
            }
            reset_tap_tracking(tap);
            return n_out;
        }

        if (disqualify || tap_exceeded_duration(tap, t_ns)) {
            tpp_log_tap_cancel_reason_t reason = disqualify
                ? disqualify_reason(ctx)
                : TPP_LOG_TAP_CANCEL_DURATION;
            return tap_cancel_to_state(tap, t_ns, tap_primary_anchor_id(tap), reason, true,
                                       out_btns, max_btns, n_out);
        }

        if (effective_fingers > tap->max_fingers) {
            tap->max_fingers = effective_fingers;
        }

        if (update_tap_anchors(tap, non_palm_contacts, n_non_palm, true)) {
            return tap_cancel_to_state(tap, t_ns, tap_primary_anchor_id(tap),
                                       TPP_LOG_TAP_CANCEL_MOVE, true,
                                       out_btns, max_btns, n_out);
        }
        return 0;

    case TPP_TAP_VERIFY_WAIT:
        if (n_non_palm == 0) {
            if (tap_verify_wait_expired(tap, t_ns)) {
                return flush_pending_click(tap, t_ns, TPP_LOG_TAP_COMMIT_VERIFY_TIMEOUT,
                                           out_btns, max_btns, n_out);
            }
            return n_out;
        }
        /* Fail open on a new landing while waiting, then track the fresh touch. */
        n_out = flush_pending_click(tap, t_ns, TPP_LOG_TAP_COMMIT_FLUSHED,
                                    out_btns, max_btns, n_out);
        if (!disqualify && effective_fingers > 0) {
            begin_touch_tracking(tap, TPP_TAP_TOUCHING, t_ns, effective_fingers, ctx,
                                 non_palm_contacts, n_non_palm);
        } else {
            enter_dead_state(tap);
        }
        return n_out;

    case TPP_TAP_DEAD:
        if (n_non_palm == 0) {
            reset_tap_tracking(tap);
        }
        return 0;

    case TPP_TAP_TAPPED: {
        bool expired = tap_tapped_expired(tap, cfg, t_ns);

        if (n_non_palm == 0) {
            if (expired) {
                return flush_pending_click(tap, t_ns, TPP_LOG_TAP_COMMIT_TAPPED_TIMEOUT,
                                           out_btns, max_btns, n_out);
            }
            return n_out;
        }

        if (!expired && !disqualify && effective_fingers == 1) {
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, true);
            begin_touch_tracking(tap, TPP_TAP_DRAGGING_OR_DOUBLETAP, t_ns, 1, ctx,
                                 non_palm_contacts, n_non_palm);
            return n_out;
        }

        n_out = flush_pending_click(tap, t_ns, TPP_LOG_TAP_COMMIT_FLUSHED,
                                    out_btns, max_btns, n_out);
        if (expired && !disqualify && effective_fingers > 0) {
            begin_touch_tracking(tap, TPP_TAP_TOUCHING, t_ns, effective_fingers, ctx,
                                 non_palm_contacts, n_non_palm);
        } else {
            enter_dead_state(tap);
        }
        return n_out;
    }

    case TPP_TAP_DRAGGING_OR_DOUBLETAP:
        if (n_non_palm == 0) {
            if (tap_exceeded_duration(tap, t_ns)) {
                return finish_drag_lift(tap, cfg, t_ns, out_btns, max_btns);
            }
            n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
            if (tap_drag_enabled(cfg)) {
                enter_tapped_state(tap, t_ns);
            } else {
                reset_tap_tracking(tap);
            }
            return n_out;
        }

        if (!tap_drag_enabled(cfg) || effective_fingers > 1 || phys_held) {
            return abort_held_drag(tap, true, out_btns, max_btns, n_out);
        }

        if (should_promote_to_dragging(tap, t_ns, non_palm_contacts, n_non_palm)) {
            tap->state = TPP_TAP_DRAGGING;
        }
        return 0;

    case TPP_TAP_DRAGGING:
        if (n_non_palm == 0) {
            return finish_drag_lift(tap, cfg, t_ns, out_btns, max_btns);
        }

        if (!tap_drag_enabled(cfg) || effective_fingers > 1 || phys_held) {
            return abort_held_drag(tap, true, out_btns, max_btns, n_out);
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
            begin_touch_tracking(tap, TPP_TAP_DRAGGING_OR_RELEASE, t_ns, 1, ctx,
                                 non_palm_contacts, n_non_palm);
            return 0;
        }

        return abort_held_drag(tap, true, out_btns, max_btns, n_out);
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

        if (!tap_drag_enabled(cfg) || effective_fingers > 1 || phys_held) {
            return abort_held_drag(tap, true, out_btns, max_btns, n_out);
        }

        if (should_promote_to_dragging(tap, t_ns, non_palm_contacts, n_non_palm)) {
            tap->state = TPP_TAP_DRAGGING;
        }
        return 0;

    case TPP_TAP_MULTIFINGER_DRAG:
        return 0;
    }

    return n_out;
}

int tpp_tap_click_step_button(tpp_tap_click_t *tap,
                              const tpp_config_t *cfg,
                              uint64_t t_ns,
                              const tpp_tap_button_ctx_t *btn_ctx,
                              uint32_t phys_btn_code,
                              bool pressed,
                              tpp_event_button_t *out_btns,
                              int max_btns,
                              tpp_click_notify_t *click_notify_out) {
    if (click_notify_out) *click_notify_out = TPP_CLICK_NOTIFY_NONE;
    if (!tap || !cfg || !btn_ctx) return 0;

    int phys_slot = phys_btn_slot(phys_btn_code);
    if (phys_slot < 0) return 0;

    int n_out = 0;

    if (tap_middle_emu_waiting(tap) && tap_middle_emu_expired(tap, t_ns)) {
        n_out = flush_middle_emu_maybe(tap, t_ns, out_btns, max_btns, n_out, click_notify_out);
    }

    if (!btn_ctx->is_clickpad &&
        (phys_btn_code == TPP_BTN_LEFT || phys_btn_code == TPP_BTN_RIGHT)) {
        switch (tap->middle_emu_state) {
        case TPP_MIDDLE_IDLE:
            if (cfg->middle_button_emulation &&
                pressed &&
                tap->held_virtual_for_phys[TPP_PHYS_BTN_LEFT] == 0U &&
                tap->held_virtual_for_phys[TPP_PHYS_BTN_RIGHT] == 0U) {
                tap->middle_emu_state =
                    (phys_btn_code == TPP_BTN_LEFT) ? TPP_MIDDLE_LEFT_MAYBE : TPP_MIDDLE_RIGHT_MAYBE;
                tap->middle_emu_down_ns = t_ns;
                tap->middle_emu_pending_virtual =
                    map_physical_button(phys_btn_code, cfg->left_handed);
                if (tap->state == TPP_TAP_TOUCHING) {
                    n_out = tap_cancel_to_state(tap, t_ns, tap_primary_anchor_id(tap),
                                                TPP_LOG_TAP_CANCEL_BUTTON, true,
                                                out_btns, max_btns, n_out);
                }
                return n_out;
            }
            break;

        case TPP_MIDDLE_LEFT_MAYBE:
        case TPP_MIDDLE_RIGHT_MAYBE: {
            uint32_t first_btn =
                (tap->middle_emu_state == TPP_MIDDLE_LEFT_MAYBE) ? TPP_BTN_LEFT : TPP_BTN_RIGHT;
            if (phys_btn_code != first_btn && pressed) {
                reset_middle_emu(tap);
                tap->middle_emu_state = TPP_MIDDLE_BOTH;
                return apply_resolved_press(tap, t_ns, -1, TPP_BTN_MIDDLE, out_btns, max_btns,
                                            n_out, click_notify_out);
            }
            if (phys_btn_code == first_btn && !pressed) {
                uint32_t virtual_btn = tap->middle_emu_pending_virtual;
                reset_middle_emu(tap);
                n_out = apply_resolved_press(tap, t_ns, -1, virtual_btn, out_btns, max_btns, n_out, NULL);
                return push_btn(out_btns, max_btns, n_out, virtual_btn, false);
            }
            return n_out;
        }

        case TPP_MIDDLE_BOTH:
            if (!pressed) {
                tap->middle_emu_state =
                    (phys_btn_code == TPP_BTN_LEFT) ? TPP_MIDDLE_LEFT_UP : TPP_MIDDLE_RIGHT_UP;
                return push_btn(out_btns, max_btns, n_out, TPP_BTN_MIDDLE, false);
            }
            return n_out;

        case TPP_MIDDLE_LEFT_UP:
        case TPP_MIDDLE_RIGHT_UP: {
            uint32_t absorbed_btn =
                (tap->middle_emu_state == TPP_MIDDLE_LEFT_UP) ? TPP_BTN_RIGHT : TPP_BTN_LEFT;
            if (phys_btn_code == absorbed_btn) {
                if (!pressed) {
                    reset_middle_emu(tap);
                }
                return n_out;
            }
            break;
        }
        }
    }

    if (pressed) {
        uint32_t virtual_btn = resolve_virtual_button(cfg, btn_ctx, phys_btn_code);
        return apply_resolved_press(tap, t_ns, phys_slot, virtual_btn, out_btns, max_btns,
                                    n_out, click_notify_out);
    }

    if (tap->held_virtual_for_phys[phys_slot] != 0U) {
        uint32_t virtual_btn = tap->held_virtual_for_phys[phys_slot];
        tap->held_virtual_for_phys[phys_slot] = 0U;
        n_out = push_btn(out_btns, max_btns, n_out, virtual_btn, false);
        if (virtual_btn == TPP_BTN_LEFT && !tap_is_holding_physical_left(tap) && click_notify_out) {
            *click_notify_out = TPP_CLICK_NOTIFY_UP;
        }
    }
    return n_out;
}

int tpp_tap_click_tick(tpp_tap_click_t *tap,
                       const tpp_config_t *cfg,
                       uint64_t t_ns,
                       tpp_event_button_t *out_btns,
                       int max_btns,
                       tpp_click_notify_t *click_notify_out) {
    if (click_notify_out) *click_notify_out = TPP_CLICK_NOTIFY_NONE;
    if (!tap || !cfg) return 0;

    int n_out = 0;

    if (tap_middle_emu_waiting(tap) && tap_middle_emu_expired(tap, t_ns)) {
        n_out = flush_middle_emu_maybe(tap, t_ns, out_btns, max_btns, n_out, click_notify_out);
    }

    switch (tap->state) {
    case TPP_TAP_IDLE:
    case TPP_TAP_TOUCHING:
    case TPP_TAP_DEAD:
    case TPP_TAP_MULTIFINGER_DRAG:
        return n_out;

    case TPP_TAP_TAPPED:
        if (tap_tapped_expired(tap, cfg, t_ns)) {
            return flush_pending_click(tap, t_ns, TPP_LOG_TAP_COMMIT_TAPPED_TIMEOUT,
                                       out_btns, max_btns, n_out);
        }
        return n_out;

    case TPP_TAP_VERIFY_WAIT:
        if (tap_verify_wait_expired(tap, t_ns)) {
            return flush_pending_click(tap, t_ns, TPP_LOG_TAP_COMMIT_VERIFY_TIMEOUT,
                                       out_btns, max_btns, n_out);
        }
        return n_out;

    case TPP_TAP_DRAGGING_OR_DOUBLETAP:
    case TPP_TAP_DRAGGING_OR_RELEASE:
        if (!tap_drag_enabled(cfg)) {
            return abort_held_drag(tap, true, out_btns, max_btns, n_out);
        }
        if (tap_exceeded_duration(tap, t_ns)) {
            tap->state = TPP_TAP_DRAGGING;
        }
        return n_out;

    case TPP_TAP_DRAGGING:
        if (!tap_drag_enabled(cfg)) {
            return abort_held_drag(tap, true, out_btns, max_btns, n_out);
        }
        return n_out;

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

    if (!cfg->middle_button_emulation && tap_middle_emu_waiting(tap)) {
        n_out = flush_middle_emu_maybe(tap, 0ULL, out_btns, max_btns, n_out, NULL);
    }

    if (tap->state != TPP_TAP_MULTIFINGER_DRAG) {
        if (!cfg->tap_to_click) {
            if (tap->state == TPP_TAP_TOUCHING ||
                tap->state == TPP_TAP_TAPPED ||
                tap->state == TPP_TAP_VERIFY_WAIT ||
                tap_is_holding_tap_drag_left(tap->state)) {
                n_out = tap_cancel_to_state(tap, 0ULL, tap_primary_anchor_id(tap),
                                            TPP_LOG_TAP_CANCEL_CONFIG, false,
                                            out_btns, max_btns, n_out);
            } else {
                reset_tap_tracking(tap);
            }
        } else if (!tap_drag_enabled(cfg)) {
            if (tap->state == TPP_TAP_TAPPED) {
                n_out = flush_pending_click(tap, 0ULL, TPP_LOG_TAP_COMMIT_FLUSHED,
                                            out_btns, max_btns, n_out);
            } else if (tap_is_holding_tap_drag_left(tap->state)) {
                n_out = tap_cancel_to_state(tap, 0ULL, tap_primary_anchor_id(tap),
                                            TPP_LOG_TAP_CANCEL_CONFIG, false,
                                            out_btns, max_btns, n_out);
            }
        } else if (!tap_drag_lock_enabled(cfg)) {
            if (tap->state == TPP_TAP_DRAGGING_WAIT) {
                n_out = tap_cancel_to_state(tap, 0ULL, tap_primary_anchor_id(tap),
                                            TPP_LOG_TAP_CANCEL_CONFIG, false,
                                            out_btns, max_btns, n_out);
            } else if (tap->state == TPP_TAP_DRAGGING_OR_RELEASE) {
                tap->state = TPP_TAP_DRAGGING;
            }
        }
    }

    if (tap->state == TPP_TAP_IDLE && has_contacts) {
        enter_dead_state(tap);
    }
    return n_out;
}

int tpp_tap_click_begin_multifinger_drag(tpp_tap_click_t *tap,
                                         uint64_t t_ns,
                                         tpp_event_button_t *out_btns,
                                         int max_btns) {
    if (!tap) return 0;
    if (tap->state == TPP_TAP_MULTIFINGER_DRAG) return 0;
    if (tpp_tap_click_has_held_physical_button(tap)) return 0;

    int n_out = 0;
    if (tap->state == TPP_TAP_TAPPED || tap->state == TPP_TAP_VERIFY_WAIT) {
        n_out = flush_pending_click(tap, t_ns, TPP_LOG_TAP_COMMIT_FLUSHED,
                                    out_btns, max_btns, n_out);
    } else if (tap_is_holding_tap_drag_left(tap->state)) {
        reset_tap_tracking(tap);
        tap->state = TPP_TAP_MULTIFINGER_DRAG;
        return n_out;
    }

    reset_tap_tracking(tap);
    tap->state = TPP_TAP_MULTIFINGER_DRAG;
    return push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, true);
}

int tpp_tap_click_end_multifinger_drag(tpp_tap_click_t *tap,
                                       bool consume_touch,
                                       tpp_event_button_t *out_btns,
                                       int max_btns) {
    if (!tap || tap->state != TPP_TAP_MULTIFINGER_DRAG) return 0;
    int n_out = push_btn(out_btns, max_btns, 0, TPP_BTN_LEFT, false);
    if (consume_touch) {
        enter_dead_state(tap);
    } else {
        reset_tap_tracking(tap);
    }
    return n_out;
}

bool tpp_tap_click_has_held_physical_button(const tpp_tap_click_t *tap) {
    if (!tap) return false;
    return tap_has_held_physical_btn(tap) || tap_middle_emu_holding(tap);
}

int tpp_tap_click_cancel_all(tpp_tap_click_t *tap,
                             tpp_event_button_t *out_btns,
                             int max_btns) {
    if (!tap) return 0;

    int n_out = 0;
    for (int i = 0; i < TPP_PHYS_BTN_COUNT; i++) {
        if (tap->held_virtual_for_phys[i] != 0U) {
            n_out = push_btn(out_btns, max_btns, n_out, tap->held_virtual_for_phys[i], false);
            tap->held_virtual_for_phys[i] = 0U;
        }
    }
    if (tap->middle_emu_state == TPP_MIDDLE_BOTH) {
        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_MIDDLE, false);
    }
    reset_middle_emu(tap);

    if (tap_is_holding_left(tap->state)) {
        n_out = push_btn(out_btns, max_btns, n_out, TPP_BTN_LEFT, false);
    }
    reset_tap_tracking(tap);
    return n_out;
}

bool tpp_tap_click_needs_tick(const tpp_tap_click_t *tap, const tpp_config_t *cfg) {
    if (!tap || !cfg) return false;
    if (tap_middle_emu_waiting(tap)) return true;

    switch (tap->state) {
    case TPP_TAP_TAPPED:
    case TPP_TAP_VERIFY_WAIT:
    case TPP_TAP_DRAGGING_OR_DOUBLETAP:
    case TPP_TAP_DRAGGING_OR_RELEASE:
        return true;
    case TPP_TAP_DRAGGING_WAIT:
        return tap_drag_lock_timeout_active(cfg);
    case TPP_TAP_IDLE:
    case TPP_TAP_TOUCHING:
    case TPP_TAP_DEAD:
    case TPP_TAP_DRAGGING:
    case TPP_TAP_MULTIFINGER_DRAG:
        return false;
    }
    return false;
}

int tpp_tap_click_on_telemetry(tpp_tap_click_t *tap,
                               uint64_t sample_time_ns,
                               int32_t contact_id,
                               bool is_palm,
                               bool has_live_non_palm,
                               const tpp_contact_telemetry_t *telemetry,
                               tpp_event_button_t *out_btns,
                               int max_btns) {
    if (!tap) return 0;
    int anchor_idx = find_anchor(tap, contact_id);
    if (anchor_idx < 0) return 0;

    if (is_palm) {
        return cancel_anchored_tap_state(tap, sample_time_ns, contact_id,
                                         TPP_LOG_TAP_CANCEL_ASYNC_PALM,
                                         has_live_non_palm, out_btns, max_btns, NULL);
    }

    tpp_tap_anchor_t *anchor = &tap->anchors[anchor_idx];
    anchor->verified = true;
    if (telemetry) {
        merge_anchor_metrics(anchor, telemetry->flags, telemetry->major_mm, 0.0,
                             telemetry->pressure);
    }
    if (tap->state == TPP_TAP_VERIFY_WAIT && !tap_has_unverified_anchor(tap)) {
        return flush_pending_click(tap, sample_time_ns, TPP_LOG_TAP_COMMIT_EARLY_RELEASE,
                                   out_btns, max_btns, 0);
    }
    return 0;
}

bool tpp_tap_click_has_anchor(const tpp_tap_click_t *tap, int32_t contact_id) {
    if (!tap) return false;
    return find_anchor(tap, contact_id) >= 0;
}

bool tpp_tap_click_is_dragging(const tpp_tap_click_t *tap) {
    if (!tap) return false;
    return tap_is_holding_left(tap->state) ||
           tap_has_held_physical_btn(tap) ||
           tap_middle_emu_holding(tap);
}

bool tpp_tap_click_tap_drag_enabled(const tpp_config_t *cfg) {
    return cfg && tap_drag_enabled(cfg);
}

bool tpp_tap_click_is_idle(const tpp_tap_click_t *tap) {
    return tap && tap->state == TPP_TAP_IDLE;
}

bool tpp_tap_click_pending_verify_info(const tpp_tap_click_t *tap,
                                       uint64_t tap_touching_window_ns,
                                       uint64_t tap_drag_ns,
                                       tpp_tap_verify_info_t *out) {
    if (!tap || !out) return false;

    uint64_t deadline_ns = 0ULL;
    switch (tap->state) {
    case TPP_TAP_TOUCHING:
        deadline_ns = tpp_add_ns_sat(tap->touchdown_ns, tap_touching_window_ns);
        break;
    case TPP_TAP_TAPPED:
        deadline_ns = tpp_add_ns_sat(tap->lift_ns, tap_drag_ns);
        break;
    case TPP_TAP_VERIFY_WAIT:
        deadline_ns = tap->verify_deadline_ns;
        break;
    case TPP_TAP_IDLE:
    case TPP_TAP_DEAD:
    case TPP_TAP_DRAGGING_OR_DOUBLETAP:
    case TPP_TAP_DRAGGING:
    case TPP_TAP_DRAGGING_WAIT:
    case TPP_TAP_DRAGGING_OR_RELEASE:
    case TPP_TAP_MULTIFINGER_DRAG:
        return false;
    }

    out->touchdown_ns = tap->touchdown_ns;
    out->deadline_ns = deadline_ns;
    out->anchors = tap->anchors;
    out->n_anchors = tap->n_anchors;
    return true;
}
