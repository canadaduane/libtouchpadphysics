#include "touchpadphysics.h"
#include "touchpadphysics-tuning.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "physics_model_internal.h"
#include "resampler_internal.h"
#include "tap_click_internal.h"

struct tpp_engine {
    tpp_device_info_t dev;
    tpp_config_t cfg;
    tpp_model_t model;
    tpp_resampler_t resampler;
    tpp_tap_click_t tap_click;

    int32_t last_n_contacts;
    int32_t prev_fed_n_contacts;
    int32_t active_gesture_fingers;

    uint32_t modifiers;
    bool has_last_key;
    uint64_t last_key_ns;
    bool dwt_suppressed;

    bool scroll_seq_active;
    bool scrolled_x;
    bool scrolled_y;
};

static bool has_cancel_modifiers(uint32_t modifiers) {
    return (modifiers & (TPP_MOD_CTRL | TPP_MOD_ALT | TPP_MOD_SUPER)) != 0U;
}

static bool momentum_allowed(const tpp_engine_t *eng) {
    return eng->cfg.momentum_enabled && !has_cancel_modifiers(eng->modifiers);
}

static double ns_diff_s(uint64_t later_ns, uint64_t earlier_ns) {
    return (later_ns > earlier_ns) ? ((double)(later_ns - earlier_ns) / 1e9) : 0.0;
}

static bool is_dwt_window_active(const tpp_engine_t *eng, uint64_t t_ns) {
    if (!eng->cfg.disable_while_typing || !eng->has_last_key || eng->cfg.dwt_timeout_s <= 0.0) {
        return false;
    }
    return (t_ns >= eng->last_key_ns) && (ns_diff_s(t_ns, eng->last_key_ns) < eng->cfg.dwt_timeout_s);
}

static bool has_active_interaction(const tpp_engine_t *eng) {
    return tpp_tap_click_is_dragging(&eng->tap_click) ||
           (eng->model.scroll.state == TPP_SCROLL_ACTIVE) ||
           (eng->model.ptr.state == TPP_PTR_TRACKING) ||
           (eng->active_gesture_fingers >= 3);
}

static void batch_init(tpp_event_batch_t *out) {
    if (out) {
        memset(out, 0, sizeof(*out));
    }
}

static bool batch_finish(const tpp_engine_t *eng, tpp_event_batch_t *out) {
    bool need = tpp_need_vsync_tick(eng);
    if (out) {
        out->need_vsync_tick = need;
    }
    return need;
}

static void batch_push(tpp_event_batch_t *out, const tpp_event_t *ev) {
    if (!out || !ev) return;
    if (out->count >= TPP_MAX_EVENTS) {
        out->overflow = true;
        return;
    }
    out->events[out->count++] = *ev;
}

static void batch_emit_pointer_motion(tpp_event_batch_t *out, double dx, double dy) {
    if (!out || (dx == 0.0 && dy == 0.0)) return;
    if (out->count > 0) {
        tpp_event_t *tail = &out->events[out->count - 1];
        if (tail->type == TPP_EVENT_POINTER_MOTION) {
            tail->data.pointer_motion.dx += dx;
            tail->data.pointer_motion.dy += dy;
            return;
        }
    }
    tpp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = TPP_EVENT_POINTER_MOTION;
    ev.data.pointer_motion.dx = dx;
    ev.data.pointer_motion.dy = dy;
    batch_push(out, &ev);
}

static tpp_phase_t map_model_phase(tpp_model_phase_t model_phase) {
    switch (model_phase) {
    case TPP_MODEL_PHASE_NONE:
    case TPP_MODEL_PHASE_MAY_BEGIN:
    case TPP_MODEL_PHASE_CANCELLED:
        return TPP_PHASE_NONE;
    case TPP_MODEL_PHASE_BEGAN:
        return TPP_PHASE_BEGAN;
    case TPP_MODEL_PHASE_CHANGED:
        return TPP_PHASE_CHANGED;
    case TPP_MODEL_PHASE_ENDED:
        return TPP_PHASE_ENDED;
    }
    return TPP_PHASE_NONE;
}

static tpp_phase_t merge_phase(tpp_phase_t prev, tpp_phase_t next) {
    if (next == TPP_PHASE_NONE) return prev;
    if (prev == TPP_PHASE_NONE) return next;
    if (next == TPP_PHASE_ENDED) return next;
    if (prev == TPP_PHASE_BEGAN) return TPP_PHASE_BEGAN;
    return next;
}

static void batch_emit_scroll(tpp_event_batch_t *out,
                              double dx,
                              double dy,
                              tpp_phase_t scroll_phase,
                              tpp_phase_t momentum_phase) {
    if (!out) return;
    if (dx == 0.0 && dy == 0.0) {
        if (scroll_phase == TPP_PHASE_ENDED && out->count > 0) {
            tpp_event_t *tail = &out->events[out->count - 1];
            if (tail->type == TPP_EVENT_SCROLL &&
                (tail->data.scroll.scroll_phase == TPP_PHASE_BEGAN ||
                 tail->data.scroll.scroll_phase == TPP_PHASE_CHANGED)) {
                tail->data.scroll.scroll_phase = TPP_PHASE_ENDED;
            }
        }
        return;
    }

    if (out->count > 0) {
        tpp_event_t *tail = &out->events[out->count - 1];
        if (tail->type == TPP_EVENT_SCROLL) {
            tail->data.scroll.dx += dx;
            tail->data.scroll.dy += dy;
            tail->data.scroll.scroll_phase =
                (uint32_t)merge_phase((tpp_phase_t)tail->data.scroll.scroll_phase, scroll_phase);
            tail->data.scroll.momentum_phase =
                (uint32_t)merge_phase((tpp_phase_t)tail->data.scroll.momentum_phase, momentum_phase);
            return;
        }
    }

    tpp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = TPP_EVENT_SCROLL;
    ev.data.scroll.dx = dx;
    ev.data.scroll.dy = dy;
    ev.data.scroll.scroll_phase = (uint32_t)scroll_phase;
    ev.data.scroll.momentum_phase = (uint32_t)momentum_phase;
    batch_push(out, &ev);
}

static void batch_emit_scroll_stop(tpp_event_batch_t *out,
                                   bool horizontal,
                                   bool vertical,
                                   tpp_scroll_stop_reason_t reason) {
    if (!out || (!horizontal && !vertical)) return;
    tpp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = TPP_EVENT_SCROLL_STOP;
    ev.data.scroll_stop.reason = (uint32_t)reason;
    ev.data.scroll_stop.horizontal = horizontal;
    ev.data.scroll_stop.vertical = vertical;
    batch_push(out, &ev);
}

static void batch_emit_buttons(tpp_event_batch_t *out,
                               const tpp_event_button_t *btns,
                               int n_btns) {
    if (!out || !btns || n_btns <= 0) return;
    for (int i = 0; i < n_btns; i++) {
        if (btns[i].code == 0) continue;
        tpp_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = TPP_EVENT_BUTTON;
        ev.data.button = btns[i];
        batch_push(out, &ev);
    }
}

static void batch_emit_gesture_swipe_begin(tpp_event_batch_t *out, int32_t fingers) {
    if (!out || fingers < 3) return;
    tpp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = TPP_EVENT_GESTURE_SWIPE_BEGIN;
    ev.data.gesture_swipe_begin.fingers = fingers;
    batch_push(out, &ev);
}

static void batch_emit_gesture_swipe_update(tpp_event_batch_t *out,
                                            int32_t fingers,
                                            double dx_mm,
                                            double dy_mm) {
    if (!out || fingers < 3 || (dx_mm == 0.0 && dy_mm == 0.0)) return;
    if (out->count > 0) {
        tpp_event_t *tail = &out->events[out->count - 1];
        if (tail->type == TPP_EVENT_GESTURE_SWIPE_UPDATE &&
            tail->data.gesture_swipe_update.fingers == fingers) {
            tail->data.gesture_swipe_update.dx_mm += dx_mm;
            tail->data.gesture_swipe_update.dy_mm += dy_mm;
            return;
        }
    }
    tpp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = TPP_EVENT_GESTURE_SWIPE_UPDATE;
    ev.data.gesture_swipe_update.dx_mm = dx_mm;
    ev.data.gesture_swipe_update.dy_mm = dy_mm;
    ev.data.gesture_swipe_update.fingers = fingers;
    batch_push(out, &ev);
}

static void batch_emit_gesture_swipe_end(tpp_event_batch_t *out,
                                         int32_t fingers,
                                         bool cancelled) {
    if (!out || fingers < 3) return;
    tpp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = TPP_EVENT_GESTURE_SWIPE_END;
    ev.data.gesture_swipe_end.fingers = fingers;
    ev.data.gesture_swipe_end.cancelled = cancelled;
    batch_push(out, &ev);
}

static void record_and_emit_scroll(tpp_engine_t *eng,
                                   double model_dx_pt,
                                   double model_dy_pt,
                                   tpp_phase_t scroll_phase,
                                   tpp_phase_t momentum_phase,
                                   tpp_event_batch_t *out) {
    /* Wayland wl_pointer::axis uses +y = scroll down and +x = scroll right.
     * physics_model outputs +dy_pt for scroll up and +dx_pt for content right (viewport left).
     */
    double wx = -model_dx_pt * eng->cfg.scroll_scale;
    double wy = -model_dy_pt * eng->cfg.scroll_scale;
    if (wx != 0.0) {
        eng->scrolled_x = true;
        eng->scroll_seq_active = true;
    }
    if (wy != 0.0) {
        eng->scrolled_y = true;
        eng->scroll_seq_active = true;
    }
    batch_emit_scroll(out, wx, wy, scroll_phase, momentum_phase);
}

static void emit_scroll_stop_if_ended(tpp_engine_t *eng,
                                      tpp_event_batch_t *out,
                                      tpp_scroll_stop_reason_t reason) {
    bool still_scrolling = (eng->model.scroll.state == TPP_SCROLL_ACTIVE) ||
                           tpp_model_in_momentum(&eng->model);
    if (!still_scrolling && eng->scroll_seq_active) {
        batch_emit_scroll_stop(out, eng->scrolled_x, eng->scrolled_y, reason);
        eng->scrolled_x = false;
        eng->scrolled_y = false;
        eng->scroll_seq_active = false;
    }
}

static void cancel_momentum_external(tpp_engine_t *eng, tpp_event_batch_t *out) {
    if (tpp_model_in_momentum(&eng->model)) {
        tpp_model_cancel_momentum(&eng->model, NULL);
        emit_scroll_stop_if_ended(eng, out, TPP_SCROLL_STOP_CANCELLED);
    }
}

static void update_gesture_actions(tpp_engine_t *eng,
                                   const tpp_model_output_t *mout,
                                   tpp_event_batch_t *out) {
    if (mout->gesture_fingers >= 3) {
        if (eng->active_gesture_fingers == 0) {
            eng->active_gesture_fingers = mout->gesture_fingers;
            batch_emit_gesture_swipe_begin(out, mout->gesture_fingers);
        } else if (eng->active_gesture_fingers != mout->gesture_fingers) {
            batch_emit_gesture_swipe_end(out, eng->active_gesture_fingers, false);
            eng->active_gesture_fingers = mout->gesture_fingers;
            batch_emit_gesture_swipe_begin(out, mout->gesture_fingers);
        }
        batch_emit_gesture_swipe_update(out,
                                        mout->gesture_fingers,
                                        mout->gesture_dx_mm,
                                        mout->gesture_dy_mm);
    } else if (eng->active_gesture_fingers >= 3) {
        batch_emit_gesture_swipe_end(out, eng->active_gesture_fingers, false);
        eng->active_gesture_fingers = 0;
    }
}

static void feed_contact_frame(tpp_engine_t *eng,
                               uint64_t t_ns,
                               uint64_t hw_t_ns,
                               const tpp_contact_t *contacts,
                               int n_contacts,
                               bool allow_tap,
                               tpp_event_batch_t *out) {
    /* Evaluate DWT on new touch arrivals without cancelling an already active drag or scroll. */
    if (n_contacts == 0) {
        eng->dwt_suppressed = false;
    } else if (eng->prev_fed_n_contacts == 0 &&
               !has_active_interaction(eng) &&
               is_dwt_window_active(eng, t_ns)) {
        eng->dwt_suppressed = true;
    }
    eng->prev_fed_n_contacts = n_contacts;

    const tpp_contact_t *use_contacts = eng->dwt_suppressed ? NULL : contacts;
    int use_n = eng->dwt_suppressed ? 0 : n_contacts;

    bool had_momentum_before = tpp_model_in_momentum(&eng->model);
    tpp_model_output_t mout;
    tpp_model_feed_frame_hw(&eng->model, t_ns, hw_t_ns, use_contacts, use_n, &mout);

    bool touch_caught = had_momentum_before && !tpp_model_in_momentum(&eng->model);
    bool cancelled_by_gate = false;
    if (!momentum_allowed(eng) && tpp_model_in_momentum(&eng->model)) {
        tpp_model_cancel_momentum(&eng->model, NULL);
        mout.in_momentum = false;
        cancelled_by_gate = true;
    }

    bool momentum_caught = touch_caught || (mout.momentum_phase == TPP_MODEL_PHASE_CANCELLED);
    if (touch_caught && eng->scroll_seq_active) {
        batch_emit_scroll_stop(out, eng->scrolled_x, eng->scrolled_y, TPP_SCROLL_STOP_TOUCH_CAUGHT);
        eng->scrolled_x = false;
        eng->scrolled_y = false;
        eng->scroll_seq_active = false;
    }

    if (mout.scroll_phase == TPP_MODEL_PHASE_BEGAN) {
        eng->scroll_seq_active = true;
    }

    batch_emit_pointer_motion(out,
                              mout.ptr_dx_pt * eng->cfg.pointer_scale,
                              mout.ptr_dy_pt * eng->cfg.pointer_scale);

    record_and_emit_scroll(eng,
                           mout.scroll_dx_pt,
                           mout.scroll_dy_pt,
                           map_model_phase((tpp_model_phase_t)mout.scroll_phase),
                           touch_caught ? TPP_PHASE_NONE
                                        : map_model_phase((tpp_model_phase_t)mout.momentum_phase),
                           out);

    if (eng->scroll_seq_active) {
        tpp_scroll_stop_reason_t reason =
            (cancelled_by_gate && had_momentum_before) ? TPP_SCROLL_STOP_CANCELLED
                                                       : TPP_SCROLL_STOP_NATURAL;
        emit_scroll_stop_if_ended(eng, out, reason);
    }

    update_gesture_actions(eng, &mout, out);

    if (allow_tap && !eng->dwt_suppressed) {
        tpp_contact_t active_contacts[TPP_MAX_CONTACTS];
        int n_active = 0;
        if (use_contacts) {
            for (int i = 0; i < use_n && n_active < TPP_MAX_CONTACTS; i++) {
                if (tpp_contact_is_touching(use_contacts[i].state) &&
                    isfinite(use_contacts[i].x_mm) && isfinite(use_contacts[i].y_mm) &&
                    tpp_model_contact_is_non_palm(&eng->model, use_contacts[i].id)) {
                    active_contacts[n_active++] = use_contacts[i];
                }
            }
        }
        tpp_tap_frame_ctx_t tap_ctx = {
            .mode = eng->model.mode,
            .scroll_active = (eng->model.scroll.state == TPP_SCROLL_ACTIVE),
            .had_momentum_before = had_momentum_before,
            .momentum_cancelled = momentum_caught,
        };
        tpp_event_button_t btns[4];
        int n_btns = tpp_tap_click_step_contacts(&eng->tap_click,
                                                 &eng->cfg,
                                                 t_ns,
                                                 active_contacts,
                                                 n_active,
                                                 &tap_ctx,
                                                 btns,
                                                 4);
        batch_emit_buttons(out, btns, n_btns);
    }
}

void tpp_config_default(tpp_config_t *cfg) {
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->pointer_scale = 1.0;
    cfg->scroll_scale = 1.0;
    cfg->dwt_timeout_s = 0.300;
    cfg->tap_drag_timeout_s = 0.200;
    cfg->natural_scroll = true;
    cfg->tap_to_click = true;
    cfg->tap_drag = true;
    cfg->momentum_enabled = true;
    cfg->disable_while_typing = true;
}

bool tpp_config_validate(const tpp_config_t *cfg) {
    if (!cfg) return false;
    if (!isfinite(cfg->pointer_scale) || cfg->pointer_scale <= 0.0) return false;
    if (!isfinite(cfg->scroll_scale) || cfg->scroll_scale <= 0.0) return false;
    if (!isfinite(cfg->dwt_timeout_s) || cfg->dwt_timeout_s < 0.0) return false;
    if (!isfinite(cfg->tap_drag_timeout_s) || cfg->tap_drag_timeout_s < 0.0) return false;
    return true;
}

tpp_engine_t *tpp_engine_create(const tpp_device_info_t *dev, const tpp_config_t *cfg) {
    if (!dev) return NULL;
    if (!isfinite(dev->width_mm) || !isfinite(dev->height_mm) ||
        dev->width_mm <= 0.0 || dev->height_mm <= 0.0) {
        return NULL;
    }
    if (cfg && !tpp_config_validate(cfg)) {
        return NULL;
    }

    tpp_engine_t *eng = (tpp_engine_t *)calloc(1, sizeof(*eng));
    if (!eng) return NULL;

    eng->dev = *dev;
    if (cfg) {
        eng->cfg = *cfg;
    } else {
        tpp_config_default(&eng->cfg);
    }

    tpp_model_init(&eng->model,
                   dev->width_mm,
                   dev->height_mm,
                   eng->cfg.natural_scroll,
                   NULL);
    tpp_resampler_init(&eng->resampler, dev->lookback_ns);
    tpp_tap_click_init(&eng->tap_click);
    return eng;
}

void tpp_engine_destroy(tpp_engine_t *eng) {
    free(eng);
}

bool tpp_engine_set_config(tpp_engine_t *eng,
                           const tpp_config_t *cfg,
                           tpp_event_batch_t *out) {
    batch_init(out);
    if (!eng) return false;
    if (!tpp_config_validate(cfg)) {
        return batch_finish(eng, out);
    }

    eng->cfg = *cfg;
    tpp_model_set_natural_scroll(&eng->model, eng->cfg.natural_scroll);

    if (!eng->cfg.momentum_enabled) {
        cancel_momentum_external(eng, out);
    }

    tpp_event_button_t btns[4];
    int n_btns = tpp_tap_click_on_config_change(&eng->tap_click, &eng->cfg, btns, 4);
    batch_emit_buttons(out, btns, n_btns);

    return batch_finish(eng, out);
}

bool tpp_engine_get_params(const tpp_engine_t *eng,
                           tpp_params_t *out,
                           size_t out_size) {
    if (!eng || !out || out_size != sizeof(tpp_params_t)) return false;
    *out = eng->model.params;
    return true;
}

bool tpp_engine_set_params(tpp_engine_t *eng,
                           const tpp_params_t *params,
                           size_t params_size) {
    if (!eng || !params || params_size != sizeof(tpp_params_t)) return false;
    if (!tpp_params_validate(params)) return false;
    eng->model.params = *params;
    return true;
}

void tpp_engine_reset(tpp_engine_t *eng, tpp_event_batch_t *out) {
    batch_init(out);
    if (!eng) return;

    tpp_event_button_t btns[4];
    int n_btns = tpp_tap_click_cancel_all(&eng->tap_click, btns, 4);
    batch_emit_buttons(out, btns, n_btns);

    if (eng->scroll_seq_active) {
        batch_emit_scroll_stop(out, eng->scrolled_x, eng->scrolled_y, TPP_SCROLL_STOP_CANCELLED);
    }

    if (eng->active_gesture_fingers >= 3) {
        batch_emit_gesture_swipe_end(out, eng->active_gesture_fingers, true);
    }

    tpp_params_t saved_params = eng->model.params;
    tpp_model_init(&eng->model,
                   eng->dev.width_mm,
                   eng->dev.height_mm,
                   eng->cfg.natural_scroll,
                   &saved_params);
    tpp_resampler_init(&eng->resampler, eng->dev.lookback_ns);
    tpp_tap_click_init(&eng->tap_click);

    eng->last_n_contacts = 0;
    eng->prev_fed_n_contacts = 0;
    eng->active_gesture_fingers = 0;
    eng->modifiers = TPP_MOD_NONE;
    eng->has_last_key = false;
    eng->last_key_ns = 0;
    eng->dwt_suppressed = false;
    eng->scroll_seq_active = false;
    eng->scrolled_x = false;
    eng->scrolled_y = false;

    if (out) {
        out->need_vsync_tick = false;
    }
}

bool tpp_push_contacts(tpp_engine_t *eng,
                       uint64_t t_ns,
                       uint64_t hw_t_ns,
                       const tpp_contact_t *contacts,
                       int32_t n_contacts) {
    if (!eng) return false;
    if (!contacts || n_contacts < 0) n_contacts = 0;
    if (n_contacts > TPP_MAX_CONTACTS) n_contacts = TPP_MAX_CONTACTS;

    eng->last_n_contacts = n_contacts;
    tpp_resampler_push(&eng->resampler, t_ns, hw_t_ns, contacts, (int)n_contacts);
    return tpp_need_vsync_tick(eng);
}

bool tpp_push_button(tpp_engine_t *eng,
                     uint64_t t_ns,
                     uint32_t phys_btn_code,
                     bool pressed,
                     tpp_event_batch_t *out) {
    batch_init(out);
    if (!eng) return false;

    /* A physical switch press overrides any active DWT suppression. */
    if (pressed) {
        eng->dwt_suppressed = false;
    }

    /* Flush the latest pushed contact frame so clickfinger routing sees live non-palm fingers. */
    if (tpp_resampler_has_unfed(&eng->resampler)) {
        const tpp_resampler_slot_t *latest = tpp_resampler_latest(&eng->resampler);
        if (latest) {
            feed_contact_frame(eng, latest->t_ns, latest->hw_t_ns,
                               latest->contacts, latest->n_contacts, false, out);
        }
        tpp_resampler_mark_all_fed(&eng->resampler);
    }

    tpp_event_button_t btns[4];
    tpp_click_notify_t click_notify = TPP_CLICK_NOTIFY_NONE;
    int n_btns = tpp_tap_click_step_button(&eng->tap_click,
                                           eng->model.mode,
                                           eng->dev.is_buttonpad,
                                           phys_btn_code,
                                           pressed,
                                           btns,
                                           4,
                                           &click_notify);
    if (click_notify != TPP_CLICK_NOTIFY_NONE) {
        tpp_model_notify_click(&eng->model, t_ns, click_notify == TPP_CLICK_NOTIFY_DOWN);
    }
    batch_emit_buttons(out, btns, n_btns);

    return batch_finish(eng, out);
}

void tpp_notify_typing_activity(tpp_engine_t *eng, uint64_t t_ns) {
    if (!eng) return;
    eng->has_last_key = true;
    eng->last_key_ns = t_ns;
}

bool tpp_set_modifiers(tpp_engine_t *eng,
                       uint32_t modifiers,
                       tpp_event_batch_t *out) {
    batch_init(out);
    if (!eng) return false;

    eng->modifiers = modifiers;
    if (has_cancel_modifiers(modifiers)) {
        cancel_momentum_external(eng, out);
    }

    return batch_finish(eng, out);
}

bool tpp_notify_focus_changed(tpp_engine_t *eng,
                              tpp_event_batch_t *out) {
    batch_init(out);
    if (!eng) return false;

    cancel_momentum_external(eng, out);

    return batch_finish(eng, out);
}

bool tpp_tick_vsync(tpp_engine_t *eng,
                    uint64_t target_present_ns,
                    uint64_t now_ns,
                    tpp_event_batch_t *out) {
    batch_init(out);
    if (!eng) return false;

    tpp_resampled_frame_t samples[16];
    uint64_t t_sample = target_present_ns;
    int n_samples = tpp_resampler_sample(&eng->resampler,
                                         target_present_ns,
                                         now_ns,
                                         eng->last_n_contacts == 0,
                                         samples,
                                         16,
                                         &t_sample);

    for (int i = 0; i < n_samples; i++) {
        feed_contact_frame(eng,
                           samples[i].t_ns,
                           samples[i].hw_t_ns,
                           samples[i].contacts,
                           samples[i].n_contacts,
                           true,
                           out);
    }

    /* Resolve pending tap-drag timeout releases. */
    tpp_event_button_t btns[4];
    int n_btns = tpp_tap_click_tick(&eng->tap_click, &eng->cfg, t_sample, btns, 4);
    batch_emit_buttons(out, btns, n_btns);

    /* Advance momentum on the same unified monotonic t_sample timeline. */
    if (!momentum_allowed(eng)) {
        cancel_momentum_external(eng, out);
    } else if (tpp_model_in_momentum(&eng->model)) {
        tpp_model_output_t mout;
        tpp_model_step_momentum(&eng->model, t_sample, &mout);
        record_and_emit_scroll(eng,
                               mout.scroll_dx_pt,
                               mout.scroll_dy_pt,
                               TPP_PHASE_NONE,
                               map_model_phase((tpp_model_phase_t)mout.momentum_phase),
                               out);
        emit_scroll_stop_if_ended(eng, out, TPP_SCROLL_STOP_NATURAL);
    }

    return batch_finish(eng, out);
}

bool tpp_need_vsync_tick(const tpp_engine_t *eng) {
    if (!eng) return false;
    return (eng->last_n_contacts > 0) ||
           tpp_resampler_has_unfed(&eng->resampler) ||
           tpp_model_in_momentum(&eng->model) ||
           tpp_tap_click_needs_tick(&eng->tap_click);
}
