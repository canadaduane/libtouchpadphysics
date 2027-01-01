#include "touchpadphysics.h"
#include "touchpadphysics-tuning.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "log_internal.h"
#include "physics_model_internal.h"
#include "resampler_internal.h"
#include "tap_click_internal.h"
#include "tpp_internal.h"

#define TPP_ENGINE_MAX_STEP_BUTTONS  8
#define TPP_ENGINE_MAX_VSYNC_SAMPLES 16
#define TPP_SCROLL_AXIS_X            (1U << 0)
#define TPP_SCROLL_AXIS_Y            (1U << 1)
#define TPP_TELEMETRY_CACHE_CAP      (2 * TPP_MAX_CONTACTS)

typedef struct {
    uint64_t touchdown_t_ns;
    uint64_t last_seen_seq;
    double touchdown_x_mm;
    double touchdown_y_mm;
    double last_x_mm;
    double last_y_mm;
    double max_travel_mm;
    double major_mm;
    double minor_mm;
    double orientation_rad;
    double pressure;
    int32_t contact_id;
    uint32_t flags;
    bool occupied;
    bool has_touchdown_pos;
    bool verified;
    bool palm_rejected;
    bool palm_logged;
} tpp_telemetry_cache_entry_t;

typedef enum {
    TPP_ACTIVE_GESTURE_NONE = 0,
    TPP_ACTIVE_GESTURE_SWIPE,
    TPP_ACTIVE_GESTURE_PINCH
} tpp_active_gesture_kind_t;

struct tpp_engine {
    tpp_device_info_t dev;
    tpp_config_t cfg;
    tpp_model_t model;
    tpp_resampler_t resampler;
    tpp_tap_click_t tap_click;

    int32_t last_n_contacts;
    int32_t prev_fed_n_contacts;
    tpp_active_gesture_kind_t active_gesture_kind;
    int32_t active_gesture_fingers;
    double last_pinch_scale;

    uint32_t physics_flags;
    bool has_last_key;
    uint64_t last_key_ns;
    bool dwt_suppressed;

    uint8_t open_scroll_axes;

    uint64_t telemetry_observed_tail_ns;
    uint64_t telemetry_margin_ns;
    uint64_t active_verify_window_ns;
    bool telemetry_failed_open;
    uint64_t telemetry_seq;
    tpp_telemetry_cache_entry_t telemetry_cache[TPP_TELEMETRY_CACHE_CAP];

    uint64_t batch_t_ns;
    tpp_log_ring_t log;
};

static uint64_t seconds_to_ns_clamped(double seconds) {
    if (!isfinite(seconds) || seconds <= 0.0) return 0ULL;
    double ns = seconds * 1e9;
    if (!isfinite(ns) || ns >= (double)UINT64_MAX) return UINT64_MAX;
    return (uint64_t)round(ns);
}

static uint64_t compute_tap_verify_window_ns(uint64_t tail_ns,
                                             uint64_t margin_ns,
                                             uint64_t ceiling_ns) {
    if (tail_ns == 0ULL || ceiling_ns == 0ULL || tail_ns > ceiling_ns) {
        return 0ULL;
    }
    uint64_t desired = tpp_add_ns_sat(tail_ns, margin_ns);
    return (desired < ceiling_ns) ? desired : ceiling_ns;
}

static void refresh_verify_window(tpp_engine_t *engine) {
    uint64_t ceiling_ns = seconds_to_ns_clamped(engine->model.params.telemetry.tap_verify_ceiling_s);
    uint64_t next_window_ns = compute_tap_verify_window_ns(
        engine->telemetry_observed_tail_ns, engine->telemetry_margin_ns, ceiling_ns);
    bool next_failed_open = (ceiling_ns > 0ULL && engine->telemetry_observed_tail_ns > ceiling_ns);
    bool changed = (next_window_ns != engine->active_verify_window_ns) ||
                   (next_failed_open != engine->telemetry_failed_open);
    engine->active_verify_window_ns = next_window_ns;
    engine->telemetry_failed_open = next_failed_open;

    if (changed && tpp_log_ring_enabled(&engine->log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ENGINE)) {
        tpp_log_record_t rec = tpp_log_make_record(
            0ULL, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ENGINE,
            TPP_LOG_TELEMETRY_WINDOW_CHANGED, TPP_LOG_CONTACT_ID_NONE);
        rec.data.telemetry_window.observed_tail_ns = engine->telemetry_observed_tail_ns;
        rec.data.telemetry_window.margin_ns = engine->telemetry_margin_ns;
        rec.data.telemetry_window.verify_window_ns = next_window_ns;
        rec.data.telemetry_window.ceiling_ns = ceiling_ns;
        rec.data.telemetry_window.failed_open = next_failed_open;
        tpp_log_ring_push(&engine->log, &rec);
    }
}

static const tpp_contact_t *find_live_contact_in_latest(const tpp_engine_t *engine,
                                                        int32_t contact_id) {
    const tpp_resampler_slot_t *latest = tpp_resampler_latest(&engine->resampler);
    if (!latest) return NULL;
    for (int i = 0; i < latest->n_contacts; i++) {
        if (latest->contacts[i].id == contact_id &&
            tpp_contact_is_valid_touch(&latest->contacts[i])) {
            return &latest->contacts[i];
        }
    }
    return NULL;
}

static bool contact_has_native_verify(const tpp_contact_t *contact) {
    return (contact->flags & (TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_FW_PALM)) != 0U;
}

static int telemetry_cache_find_idx(const tpp_engine_t *engine, int32_t contact_id) {
    for (int i = 0; i < TPP_TELEMETRY_CACHE_CAP; i++) {
        if (engine->telemetry_cache[i].occupied &&
            engine->telemetry_cache[i].contact_id == contact_id) {
            return i;
        }
    }
    return -1;
}

static const tpp_telemetry_cache_entry_t *telemetry_cache_find_const(const tpp_engine_t *engine,
                                                                     int32_t contact_id) {
    int idx = telemetry_cache_find_idx(engine, contact_id);
    return (idx >= 0) ? &engine->telemetry_cache[idx] : NULL;
}

static void telemetry_cache_init_entry(tpp_telemetry_cache_entry_t *entry,
                                       int32_t contact_id,
                                       uint64_t touchdown_t_ns,
                                       uint64_t seq) {
    memset(entry, 0, sizeof(*entry));
    entry->occupied = true;
    entry->contact_id = contact_id;
    entry->touchdown_t_ns = touchdown_t_ns;
    entry->last_seen_seq = seq;
}

static tpp_telemetry_cache_entry_t *telemetry_cache_get_or_alloc(tpp_engine_t *engine,
                                                                 int32_t contact_id,
                                                                 uint64_t touchdown_t_ns) {
    int existing_idx = telemetry_cache_find_idx(engine, contact_id);
    if (existing_idx >= 0) {
        tpp_telemetry_cache_entry_t *existing = &engine->telemetry_cache[existing_idx];
        existing->last_seen_seq = ++engine->telemetry_seq;
        return existing;
    }

    int free_idx = -1;
    int evict_unprotected = -1;
    int evict_any = 0;
    for (int i = 0; i < TPP_TELEMETRY_CACHE_CAP; i++) {
        if (!engine->telemetry_cache[i].occupied) {
            free_idx = i;
            break;
        }
        int32_t cid = engine->telemetry_cache[i].contact_id;
        bool protected_id = tpp_tap_click_has_anchor(&engine->tap_click, cid) ||
                            tpp_model_has_contact(&engine->model, cid) ||
                            find_live_contact_in_latest(engine, cid) != NULL;
        if (!protected_id &&
            (evict_unprotected < 0 ||
             engine->telemetry_cache[i].last_seen_seq <
                 engine->telemetry_cache[evict_unprotected].last_seen_seq)) {
            evict_unprotected = i;
        }
        if (engine->telemetry_cache[i].last_seen_seq <
            engine->telemetry_cache[evict_any].last_seen_seq) {
            evict_any = i;
        }
    }

    int slot = (free_idx >= 0) ? free_idx
             : (evict_unprotected >= 0) ? evict_unprotected : evict_any;
    tpp_telemetry_cache_entry_t *entry = &engine->telemetry_cache[slot];
    telemetry_cache_init_entry(entry, contact_id, touchdown_t_ns, ++engine->telemetry_seq);
    return entry;
}

static bool has_momentum_brake(uint32_t flags) {
    return (flags & TPP_PHYSICS_FLAG_MOMENTUM_BRAKE) != 0U;
}

static bool has_fine_pointer(uint32_t flags) {
    return (flags & TPP_PHYSICS_FLAG_FINE_POINTER) != 0U;
}

static bool has_fine_scroll(uint32_t flags) {
    return (flags & TPP_PHYSICS_FLAG_FINE_SCROLL) != 0U;
}

static bool momentum_allowed(const tpp_engine_t *engine) {
    return engine->cfg.momentum_enabled && !has_momentum_brake(engine->physics_flags);
}

static bool is_valid_fine_scale(double value) {
    return isfinite(value) &&
           value >= TPP_MIN_FINE_SCALE &&
           value <= TPP_MAX_FINE_SCALE;
}

static double effective_pointer_scale(const tpp_engine_t *engine) {
    return has_fine_pointer(engine->physics_flags)
        ? (engine->cfg.pointer_scale * engine->cfg.fine_pointer_scale)
        : engine->cfg.pointer_scale;
}

static double effective_active_scroll_scale(const tpp_engine_t *engine) {
    return has_fine_scroll(engine->physics_flags)
        ? (engine->cfg.scroll_scale * engine->cfg.fine_scroll_scale)
        : engine->cfg.scroll_scale;
}

static bool is_dwt_window_active(const tpp_engine_t *engine, uint64_t t_ns) {
    if (!engine->cfg.disable_while_typing || !engine->has_last_key || engine->cfg.dwt_timeout_s <= 0.0) {
        return false;
    }
    return (t_ns >= engine->last_key_ns) && (tpp_ns_diff_s(t_ns, engine->last_key_ns) < engine->cfg.dwt_timeout_s);
}

static bool engine_has_contacts(const tpp_engine_t *engine) {
    return (engine->last_n_contacts > 0) || (engine->prev_fed_n_contacts > 0);
}

static bool has_active_interaction(const tpp_engine_t *engine) {
    return tpp_tap_click_is_dragging(&engine->tap_click) ||
           tpp_model_scroll_active(&engine->model) ||
           tpp_model_pointer_tracking(&engine->model) ||
           (engine->active_gesture_kind != TPP_ACTIVE_GESTURE_NONE);
}

static void batch_begin(tpp_engine_t *engine, tpp_event_batch_t *out, uint64_t t_ns) {
    if (out) {
        memset(out, 0, sizeof(*out));
    }
    if (engine) {
        engine->batch_t_ns = t_ns;
    }
}

static bool batch_finish(tpp_engine_t *engine, tpp_event_batch_t *out) {
    if (engine) {
        engine->batch_t_ns = 0ULL;
    }
    bool need = tpp_need_vsync_tick(engine);
    if (out) {
        out->need_vsync_tick = need;
    }
    return need;
}

static void batch_push(tpp_engine_t *engine, tpp_event_batch_t *out, const tpp_event_t *event) {
    if (!out || !event) return;
    if (out->count >= TPP_MAX_EVENTS) {
        if (!out->overflow) {
            out->overflow = true;
            if (engine && tpp_log_ring_enabled(&engine->log, TPP_LOG_WARN, TPP_LOG_SUBSYS_ENGINE)) {
                tpp_log_record_t rec = tpp_log_make_record(
                    engine->batch_t_ns, TPP_LOG_WARN, TPP_LOG_SUBSYS_ENGINE,
                    TPP_LOG_EVENT_BATCH_OVERFLOW, TPP_LOG_CONTACT_ID_NONE);
                rec.data.overflow.dropped_event_type = event->type;
                tpp_log_ring_push(&engine->log, &rec);
            }
        }
        return;
    }
    out->events[out->count++] = *event;
}

static void batch_emit_pointer_motion(tpp_engine_t *engine, tpp_event_batch_t *out,
                                      double dx, double dy) {
    if (!out || (dx == 0.0 && dy == 0.0)) return;
    if (out->count > 0) {
        tpp_event_t *tail = &out->events[out->count - 1];
        if (tail->type == TPP_EVENT_POINTER_MOTION) {
            tail->data.pointer_motion.dx += dx;
            tail->data.pointer_motion.dy += dy;
            return;
        }
    }
    tpp_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = TPP_EVENT_POINTER_MOTION;
    event.data.pointer_motion.dx = dx;
    event.data.pointer_motion.dy = dy;
    batch_push(engine, out, &event);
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

static void batch_emit_scroll(tpp_engine_t *engine,
                              tpp_event_batch_t *out,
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

    tpp_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = TPP_EVENT_SCROLL;
    event.data.scroll.dx = dx;
    event.data.scroll.dy = dy;
    event.data.scroll.scroll_phase = (uint32_t)scroll_phase;
    event.data.scroll.momentum_phase = (uint32_t)momentum_phase;
    batch_push(engine, out, &event);
}

static void batch_emit_scroll_stop(tpp_engine_t *engine,
                                   tpp_event_batch_t *out,
                                   bool horizontal,
                                   bool vertical,
                                   tpp_scroll_stop_reason_t reason,
                                   bool suppress_client_fling) {
    if (!out || (!horizontal && !vertical)) return;
    tpp_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = TPP_EVENT_SCROLL_STOP;
    event.data.scroll_stop.reason = (uint32_t)reason;
    event.data.scroll_stop.horizontal = horizontal;
    event.data.scroll_stop.vertical = vertical;
    event.data.scroll_stop.suppress_client_fling = suppress_client_fling;
    batch_push(engine, out, &event);
}

static void batch_emit_buttons(tpp_engine_t *engine,
                               tpp_event_batch_t *out,
                               const tpp_event_button_t *btns,
                               int n_btns) {
    if (!out || !btns || n_btns <= 0) return;
    for (int i = 0; i < n_btns; i++) {
        if (btns[i].code == 0) continue;
        tpp_event_t event;
        memset(&event, 0, sizeof(event));
        event.type = TPP_EVENT_BUTTON;
        event.data.button = btns[i];
        batch_push(engine, out, &event);
    }
}

static void batch_emit_gesture_swipe_begin(tpp_engine_t *engine,
                                           tpp_event_batch_t *out,
                                           int32_t fingers) {
    if (!out || fingers < 3) return;
    tpp_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = TPP_EVENT_GESTURE_SWIPE_BEGIN;
    event.data.gesture_swipe_begin.fingers = fingers;
    batch_push(engine, out, &event);
}

static void batch_emit_gesture_swipe_update(tpp_engine_t *engine,
                                            tpp_event_batch_t *out,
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
    tpp_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = TPP_EVENT_GESTURE_SWIPE_UPDATE;
    event.data.gesture_swipe_update.dx_mm = dx_mm;
    event.data.gesture_swipe_update.dy_mm = dy_mm;
    event.data.gesture_swipe_update.fingers = fingers;
    batch_push(engine, out, &event);
}

static void batch_emit_gesture_swipe_end(tpp_engine_t *engine,
                                         tpp_event_batch_t *out,
                                         int32_t fingers,
                                         bool cancelled) {
    if (!out || fingers < 3) return;
    tpp_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = TPP_EVENT_GESTURE_SWIPE_END;
    event.data.gesture_swipe_end.fingers = fingers;
    event.data.gesture_swipe_end.cancelled = cancelled;
    batch_push(engine, out, &event);
}

static void batch_emit_gesture_pinch_begin(tpp_engine_t *engine,
                                           tpp_event_batch_t *out,
                                           int32_t fingers) {
    if (!out || fingers < 2) return;
    tpp_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = TPP_EVENT_GESTURE_PINCH_BEGIN;
    event.data.gesture_pinch_begin.fingers = fingers;
    batch_push(engine, out, &event);
}

static void batch_emit_gesture_pinch_update(tpp_engine_t *engine,
                                            tpp_event_batch_t *out,
                                            int32_t fingers,
                                            double dx_mm,
                                            double dy_mm,
                                            double scale,
                                            double rotation_deg) {
    if (!out || fingers < 2) return;
    if (out->count > 0) {
        tpp_event_t *tail = &out->events[out->count - 1];
        if (tail->type == TPP_EVENT_GESTURE_PINCH_UPDATE &&
            tail->data.gesture_pinch_update.fingers == fingers) {
            tail->data.gesture_pinch_update.dx_mm += dx_mm;
            tail->data.gesture_pinch_update.dy_mm += dy_mm;
            tail->data.gesture_pinch_update.scale = scale;
            tail->data.gesture_pinch_update.rotation_deg += rotation_deg;
            return;
        }
    }
    tpp_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = TPP_EVENT_GESTURE_PINCH_UPDATE;
    event.data.gesture_pinch_update.dx_mm = dx_mm;
    event.data.gesture_pinch_update.dy_mm = dy_mm;
    event.data.gesture_pinch_update.scale = scale;
    event.data.gesture_pinch_update.rotation_deg = rotation_deg;
    event.data.gesture_pinch_update.fingers = fingers;
    batch_push(engine, out, &event);
}

static void batch_emit_gesture_pinch_end(tpp_engine_t *engine,
                                         tpp_event_batch_t *out,
                                         int32_t fingers,
                                         bool cancelled) {
    if (!out || fingers < 2) return;
    tpp_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = TPP_EVENT_GESTURE_PINCH_END;
    event.data.gesture_pinch_end.fingers = fingers;
    event.data.gesture_pinch_end.cancelled = cancelled;
    batch_push(engine, out, &event);
}

static void end_active_gesture(tpp_engine_t *engine, bool cancelled, tpp_event_batch_t *out) {
    switch (engine->active_gesture_kind) {
    case TPP_ACTIVE_GESTURE_NONE:
        return;
    case TPP_ACTIVE_GESTURE_SWIPE:
        batch_emit_gesture_swipe_end(engine, out, engine->active_gesture_fingers, cancelled);
        break;
    case TPP_ACTIVE_GESTURE_PINCH:
        batch_emit_gesture_pinch_end(engine, out, engine->active_gesture_fingers, cancelled);
        break;
    }
    engine->active_gesture_kind = TPP_ACTIVE_GESTURE_NONE;
    engine->active_gesture_fingers = 0;
    engine->last_pinch_scale = 0.0;
}

static void record_and_emit_scroll(tpp_engine_t *engine,
                                   double model_dx_pt,
                                   double model_dy_pt,
                                   double scroll_scale,
                                   tpp_phase_t scroll_phase,
                                   tpp_phase_t momentum_phase,
                                   tpp_event_batch_t *out) {
    /* Wayland wl_pointer::axis uses +y = scroll down and +x = scroll right.
     * physics_model outputs +dy_pt for scroll up and +dx_pt for content right (viewport left).
     */
    double wayland_dx = -model_dx_pt * scroll_scale;
    double wayland_dy = -model_dy_pt * scroll_scale;
    if (wayland_dx != 0.0) {
        engine->open_scroll_axes |= TPP_SCROLL_AXIS_X;
    }
    if (wayland_dy != 0.0) {
        engine->open_scroll_axes |= TPP_SCROLL_AXIS_Y;
    }
    batch_emit_scroll(engine, out, wayland_dx, wayland_dy, scroll_phase, momentum_phase);
}

static void emit_and_clear_scroll_stop(tpp_engine_t *engine,
                                       tpp_event_batch_t *out,
                                       tpp_scroll_stop_reason_t reason,
                                       bool suppress_client_fling) {
    if (engine->open_scroll_axes == 0U) return;
    batch_emit_scroll_stop(engine, out,
                           (engine->open_scroll_axes & TPP_SCROLL_AXIS_X) != 0U,
                           (engine->open_scroll_axes & TPP_SCROLL_AXIS_Y) != 0U,
                           reason,
                           suppress_client_fling);
    engine->open_scroll_axes = 0U;
}

static void emit_scroll_stop_if_ended(tpp_engine_t *engine,
                                      tpp_event_batch_t *out,
                                      tpp_scroll_stop_reason_t reason,
                                      bool suppress_client_fling) {
    bool still_scrolling = tpp_model_scroll_active(&engine->model) ||
                           tpp_model_in_momentum(&engine->model);
    if (!still_scrolling) {
        emit_and_clear_scroll_stop(engine, out, reason, suppress_client_fling);
    }
}

static void cancel_momentum_external(tpp_engine_t *engine, uint64_t t_ns, tpp_event_batch_t *out) {
    if (tpp_model_in_momentum(&engine->model)) {
        tpp_model_cancel_momentum(&engine->model, t_ns, TPP_SCROLL_STOP_CANCELLED, NULL);
        emit_scroll_stop_if_ended(engine, out, TPP_SCROLL_STOP_CANCELLED, true);
    }
}

static void cancel_pinch_external(tpp_engine_t *engine, uint64_t t_ns, tpp_event_batch_t *out) {
    tpp_model_cancel_pinch(&engine->model, t_ns);
    if (engine->active_gesture_kind == TPP_ACTIVE_GESTURE_PINCH) {
        end_active_gesture(engine, true, out);
    }
}

static void update_gesture_actions(tpp_engine_t *engine,
                                   const tpp_model_output_t *model_out,
                                   tpp_event_batch_t *out) {
    if (model_out->gesture_fingers >= 3) {
        if (engine->active_gesture_kind != TPP_ACTIVE_GESTURE_SWIPE ||
            engine->active_gesture_fingers != model_out->gesture_fingers) {
            end_active_gesture(engine, false, out);
            engine->active_gesture_kind = TPP_ACTIVE_GESTURE_SWIPE;
            engine->active_gesture_fingers = model_out->gesture_fingers;
            batch_emit_gesture_swipe_begin(engine, out, model_out->gesture_fingers);
        }
        batch_emit_gesture_swipe_update(engine, out,
                                        model_out->gesture_fingers,
                                        model_out->gesture_dx_mm,
                                        model_out->gesture_dy_mm);
    } else if (model_out->pinch_fingers >= 2) {
        if (engine->active_gesture_kind != TPP_ACTIVE_GESTURE_PINCH ||
            engine->active_gesture_fingers != model_out->pinch_fingers) {
            end_active_gesture(engine, false, out);
            engine->active_gesture_kind = TPP_ACTIVE_GESTURE_PINCH;
            engine->active_gesture_fingers = model_out->pinch_fingers;
            engine->last_pinch_scale = 1.0;
            batch_emit_gesture_pinch_begin(engine, out, model_out->pinch_fingers);
        } else if (model_out->pinch_dx_mm != 0.0 ||
                   model_out->pinch_dy_mm != 0.0 ||
                   model_out->pinch_rotation_deg != 0.0 ||
                   model_out->pinch_scale != engine->last_pinch_scale) {
            engine->last_pinch_scale = model_out->pinch_scale;
            batch_emit_gesture_pinch_update(engine, out,
                                            model_out->pinch_fingers,
                                            model_out->pinch_dx_mm,
                                            model_out->pinch_dy_mm,
                                            model_out->pinch_scale,
                                            model_out->pinch_rotation_deg);
        }
    } else if (engine->active_gesture_kind != TPP_ACTIVE_GESTURE_NONE) {
        end_active_gesture(engine, false, out);
    }
}

static int collect_tap_contacts(const tpp_engine_t *engine,
                                const tpp_contact_t *contacts,
                                int n_contacts,
                                tpp_contact_t *out) {
    int count = 0;
    if (!contacts) return 0;
    for (int i = 0; i < n_contacts && count < TPP_MAX_CONTACTS; i++) {
        const tpp_contact_t *c = &contacts[i];
        if (!tpp_contact_is_valid_touch(c)) continue;
        if (tpp_model_contact_is_tap_eligible(&engine->model, c->id)) {
            out[count++] = *c;
        }
    }
    return count;
}

static int collect_button_area_contacts(const tpp_engine_t *engine,
                                        const tpp_contact_t *contacts,
                                        int n_contacts,
                                        tpp_contact_t *out) {
    int count = 0;
    if (!contacts) return 0;
    for (int i = 0; i < n_contacts && count < TPP_MAX_CONTACTS; i++) {
        const tpp_contact_t *c = &contacts[i];
        if (!tpp_contact_is_valid_touch(c)) continue;
        if (tpp_model_contact_is_not_palm_locked(&engine->model, c->id)) {
            out[count++] = *c;
        }
    }
    return count;
}

static void apply_multifinger_drag_event(tpp_engine_t *engine,
                                         uint64_t t_ns,
                                         tpp_multifinger_drag_event_t event,
                                         tpp_event_batch_t *out) {
    tpp_event_button_t btns[TPP_ENGINE_MAX_STEP_BUTTONS];
    int n_btns = 0;
    switch (event) {
    case TPP_MULTIFINGER_DRAG_EVENT_NONE:
        return;
    case TPP_MULTIFINGER_DRAG_EVENT_BEGIN:
        n_btns = tpp_tap_click_begin_multifinger_drag(&engine->tap_click, t_ns,
                                                      btns, TPP_ENGINE_MAX_STEP_BUTTONS);
        break;
    case TPP_MULTIFINGER_DRAG_EVENT_END:
        n_btns = tpp_tap_click_end_multifinger_drag(&engine->tap_click, false,
                                                    btns, TPP_ENGINE_MAX_STEP_BUTTONS);
        break;
    case TPP_MULTIFINGER_DRAG_EVENT_END_CONSUME_TOUCH:
        n_btns = tpp_tap_click_end_multifinger_drag(&engine->tap_click, true,
                                                    btns, TPP_ENGINE_MAX_STEP_BUTTONS);
        break;
    }
    batch_emit_buttons(engine, out, btns, n_btns);
}

static bool is_known_phys_btn(uint32_t phys_btn_code) {
    return phys_btn_code == TPP_BTN_LEFT ||
           phys_btn_code == TPP_BTN_RIGHT ||
           phys_btn_code == TPP_BTN_MIDDLE;
}

static void sync_phys_button_held(tpp_engine_t *engine) {
    tpp_model_set_phys_button_held(&engine->model,
                                   tpp_tap_click_has_held_physical_button(&engine->tap_click));
}

static void finish_tap_button_step(tpp_engine_t *engine,
                                   uint64_t t_ns,
                                   tpp_click_notify_t click_notify,
                                   const tpp_event_button_t *btns,
                                   int n_btns,
                                   tpp_event_batch_t *out) {
    if (click_notify != TPP_CLICK_NOTIFY_NONE) {
        tpp_model_notify_click(&engine->model, t_ns, click_notify == TPP_CLICK_NOTIFY_DOWN);
    }
    batch_emit_buttons(engine, out, btns, n_btns);
    sync_phys_button_held(engine);
}

static void step_tap_click_for_frame(tpp_engine_t *engine,
                                     uint64_t t_ns,
                                     const tpp_contact_t *contacts,
                                     int n_contacts,
                                     bool had_momentum_before,
                                     bool momentum_caught,
                                     tpp_event_batch_t *out) {
    tpp_contact_t tap_contacts[TPP_MAX_CONTACTS];
    int n_tap = collect_tap_contacts(engine, contacts, n_contacts, tap_contacts);
    int32_t palm_locked_ids[TPP_MAX_CONTACTS];
    int n_palm_locked = tpp_model_collect_palm_locked_ids(
        &engine->model, palm_locked_ids, TPP_MAX_CONTACTS);
    bool has_prior_key = engine->has_last_key && (t_ns >= engine->last_key_ns);
    tpp_tap_frame_ctx_t tap_ctx = {
        .eligible_fingers = tpp_model_eligible_fingers(&engine->model),
        .scroll_active = tpp_model_scroll_active(&engine->model),
        .pinch_active = tpp_model_pinch_active(&engine->model),
        .had_momentum_before = had_momentum_before,
        .momentum_cancelled = momentum_caught,
        .palm_locked_ids = palm_locked_ids,
        .n_palm_locked = n_palm_locked,
        .verify_window_ns = engine->active_verify_window_ns,
        .has_last_key = has_prior_key,
        .dt_since_key_s = has_prior_key ? tpp_ns_diff_s(t_ns, engine->last_key_ns) : 0.0,
    };
    tpp_event_button_t btns[TPP_ENGINE_MAX_STEP_BUTTONS];
    int n_btns = tpp_tap_click_step_contacts(&engine->tap_click,
                                             &engine->cfg,
                                             t_ns,
                                             tap_contacts,
                                             n_tap,
                                             &tap_ctx,
                                             btns,
                                             TPP_ENGINE_MAX_STEP_BUTTONS);
    batch_emit_buttons(engine, out, btns, n_btns);
}

static int enrich_contacts_from_telemetry(tpp_engine_t *engine,
                                          uint64_t t_ns,
                                          const tpp_contact_t *contacts,
                                          int n_contacts,
                                          tpp_contact_t *out_enriched,
                                          uint32_t *pre_logged_palm_mask_out) {
    _Static_assert(TPP_MAX_CONTACTS <= 32, "pre_logged_palm_mask assumes <= 32 contacts");
    if (pre_logged_palm_mask_out) *pre_logged_palm_mask_out = 0U;
    if (!contacts || n_contacts <= 0) return 0;
    if (n_contacts > TPP_MAX_CONTACTS) n_contacts = TPP_MAX_CONTACTS;

    uint32_t pre_logged_mask = 0U;
    for (int i = 0; i < n_contacts; i++) {
        out_enriched[i] = contacts[i];
        if (!tpp_contact_is_valid_touch(&out_enriched[i])) continue;
        tpp_telemetry_cache_entry_t *entry =
            telemetry_cache_get_or_alloc(engine, out_enriched[i].id, t_ns);
        if (entry->palm_logged) {
            if (!tpp_model_has_contact(&engine->model, out_enriched[i].id)) {
                pre_logged_mask |= (1U << (unsigned)i);
            }
            entry->palm_logged = false;
        }
        if (contact_has_native_verify(&out_enriched[i])) {
            entry->verified = true;
        }
        if (entry->verified) {
            if ((out_enriched[i].flags & TPP_CONTACT_HAS_ELLIPSE) == 0U &&
                (entry->flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) {
                out_enriched[i].flags |= TPP_CONTACT_HAS_ELLIPSE;
                out_enriched[i].major_mm = entry->major_mm;
                out_enriched[i].minor_mm = entry->minor_mm;
            }
            if ((out_enriched[i].flags & TPP_CONTACT_HAS_ORIENTATION) == 0U &&
                (entry->flags & TPP_CONTACT_HAS_ORIENTATION) != 0U) {
                out_enriched[i].flags |= TPP_CONTACT_HAS_ORIENTATION;
                out_enriched[i].orientation_rad = entry->orientation_rad;
            }
            if ((out_enriched[i].flags & TPP_CONTACT_HAS_PRESSURE) == 0U &&
                (entry->flags & TPP_CONTACT_HAS_PRESSURE) != 0U) {
                out_enriched[i].flags |= TPP_CONTACT_HAS_PRESSURE;
                out_enriched[i].pressure = entry->pressure;
            }
            if (entry->palm_rejected || (entry->flags & TPP_CONTACT_FW_PALM) != 0U) {
                out_enriched[i].flags |= TPP_CONTACT_FW_PALM;
            }
        }
    }
    if (pre_logged_palm_mask_out) *pre_logged_palm_mask_out = pre_logged_mask;
    return n_contacts;
}

static void feed_contact_frame(tpp_engine_t *engine,
                               uint64_t t_ns,
                               uint64_t hw_t_ns,
                               const tpp_contact_t *contacts,
                               int n_contacts,
                               bool allow_tap,
                               tpp_event_batch_t *out) {
    /* Evaluate DWT on new touch arrivals without cancelling an already active drag or scroll. */
    if (n_contacts == 0) {
        engine->dwt_suppressed = false;
    } else if (engine->prev_fed_n_contacts == 0 &&
               !has_active_interaction(engine) &&
               is_dwt_window_active(engine, t_ns)) {
        if (!engine->dwt_suppressed &&
            tpp_log_ring_enabled(&engine->log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP)) {
            int32_t cid = (contacts && n_contacts > 0) ? contacts[0].id : TPP_LOG_CONTACT_ID_NONE;
            tpp_log_record_t rec = tpp_log_make_record(
                t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_TAP, TPP_LOG_DWT_SUPPRESSED, cid);
            rec.data.dwt.dt_since_key_s = tpp_ns_diff_s(t_ns, engine->last_key_ns);
            tpp_log_ring_push(&engine->log, &rec);
        }
        engine->dwt_suppressed = true;
    }
    engine->prev_fed_n_contacts = n_contacts;

    tpp_contact_t enriched[TPP_MAX_CONTACTS];
    uint32_t pre_logged_palm_mask = 0U;
    int use_n = engine->dwt_suppressed
        ? 0
        : enrich_contacts_from_telemetry(engine, t_ns, contacts, n_contacts,
                                         enriched, &pre_logged_palm_mask);
    const tpp_contact_t *use_contacts = (use_n > 0) ? enriched : NULL;

    bool had_momentum_before = tpp_model_in_momentum(&engine->model);
    tpp_model_output_t model_out;
    tpp_model_feed_frame_hw_ex(&engine->model, t_ns, hw_t_ns, use_contacts, use_n,
                               pre_logged_palm_mask, &model_out);

    bool touch_caught = had_momentum_before && !tpp_model_in_momentum(&engine->model);
    bool momentum_caught = touch_caught || (model_out.momentum_phase == TPP_MODEL_PHASE_CANCELLED);
    if (touch_caught) {
        emit_and_clear_scroll_stop(engine, out, TPP_SCROLL_STOP_TOUCH_CAUGHT, true);
    }

    apply_multifinger_drag_event(
        engine, t_ns, (tpp_multifinger_drag_event_t)model_out.multifinger_drag_event, out);

    double ptr_scale = effective_pointer_scale(engine);
    batch_emit_pointer_motion(engine, out,
                              model_out.ptr_dx_pt * ptr_scale,
                              model_out.ptr_dy_pt * ptr_scale);

    record_and_emit_scroll(engine,
                           model_out.scroll_dx_pt,
                           model_out.scroll_dy_pt,
                           effective_active_scroll_scale(engine),
                           map_model_phase((tpp_model_phase_t)model_out.scroll_phase),
                           touch_caught ? TPP_PHASE_NONE
                                        : map_model_phase((tpp_model_phase_t)model_out.momentum_phase),
                           out);

    if (engine->open_scroll_axes != 0U) {
        tpp_scroll_stop_reason_t reason =
            has_momentum_brake(engine->physics_flags)
                ? TPP_SCROLL_STOP_CANCELLED
                : TPP_SCROLL_STOP_NATURAL;
        emit_scroll_stop_if_ended(engine, out, reason, true);
    }

    update_gesture_actions(engine, &model_out, out);

    if (allow_tap && !engine->dwt_suppressed) {
        step_tap_click_for_frame(engine, t_ns, use_contacts, use_n,
                                 had_momentum_before, momentum_caught, out);
    }
}

static void sync_model_geometry(tpp_engine_t *engine) {
    double x_step_mm = (engine->dev.x_counts > 0U)
        ? (engine->dev.width_mm / (double)engine->dev.x_counts) : 0.0;
    double y_step_mm = (engine->dev.y_counts > 0U)
        ? (engine->dev.height_mm / (double)engine->dev.y_counts) : 0.0;
    tpp_model_set_step_mm(&engine->model, x_step_mm, y_step_mm);
    tpp_model_set_firmware_deadband_mm(&engine->model, engine->dev.firmware_deadband_mm);
}

static tpp_multifinger_drag_event_t sync_model_config(tpp_engine_t *engine) {
    tpp_model_set_deadbands(&engine->model,
                            engine->cfg.pointer_touchdown_mm,
                            engine->cfg.scroll_touchdown_mm,
                            engine->cfg.reversal_cushion_mm);
    tpp_model_set_scroll_friction_tau_s(&engine->model, engine->cfg.scroll_friction_smooth_tau_s);
    tpp_model_set_natural_scroll(&engine->model, engine->cfg.natural_scroll);
    tpp_model_set_accel_profile(&engine->model, (tpp_accel_profile_t)engine->cfg.accel_profile);
    tpp_model_set_scroll_method(&engine->model, (tpp_scroll_method_t)engine->cfg.scroll_method);
    tpp_model_set_pinch_enabled(&engine->model, engine->cfg.pinch_enabled);
    tpp_model_set_momentum_enabled(&engine->model, momentum_allowed(engine));
    tpp_model_set_bottom_button_areas(&engine->model,
        engine->dev.is_clickpad && engine->cfg.click_method == TPP_CLICK_METHOD_BUTTON_AREAS);
    return tpp_model_set_multifinger_drag(&engine->model,
        (tpp_multifinger_drag_t)engine->cfg.multifinger_drag,
        engine->cfg.multifinger_drag_timeout_s,
        engine_has_contacts(engine));
}

static void sync_log_sinks(tpp_engine_t *engine) {
    bool enabled = (engine->log.level != TPP_LOG_OFF);
    uint32_t mask = engine->log.subsystem_mask;
    const uint32_t model_mask =
        TPP_LOG_SUBSYS_CONTACTS | TPP_LOG_SUBSYS_SCROLL | TPP_LOG_SUBSYS_GESTURE;
    tpp_model_set_log(&engine->model, (enabled && (mask & model_mask) != 0U) ? &engine->log : NULL);
    tpp_tap_click_set_log(&engine->tap_click,
                          (enabled && (mask & TPP_LOG_SUBSYS_TAP) != 0U) ? &engine->log : NULL);
}

static void init_engine_subsystems(tpp_engine_t *engine, const tpp_params_t *params) {
    tpp_model_init(&engine->model,
                   engine->dev.width_mm,
                   engine->dev.height_mm,
                   engine->cfg.natural_scroll,
                   params);
    sync_model_geometry(engine);
    sync_model_config(engine);
    tpp_resampler_init(&engine->resampler, engine->dev.lookback_ns);
    tpp_tap_click_init(&engine->tap_click);
    sync_log_sinks(engine);
}

bool tpp_device_info_validate(const tpp_device_info_t *dev) {
    return dev != NULL &&
           isfinite(dev->width_mm) && isfinite(dev->height_mm) &&
           dev->width_mm > 0.0 && dev->height_mm > 0.0 &&
           dev->lookback_ns <= TPP_MAX_LOOKBACK_NS &&
           isfinite(dev->firmware_deadband_mm) &&
           dev->firmware_deadband_mm >= 0.0 &&
           dev->firmware_deadband_mm <= TPP_MAX_FIRMWARE_DEADBAND_MM;
}

void tpp_config_default(tpp_config_t *cfg) {
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->pointer_scale = 1.0;
    cfg->scroll_scale = 1.0;
    cfg->fine_pointer_scale = TPP_DEFAULT_FINE_SCALE;
    cfg->fine_scroll_scale = TPP_DEFAULT_FINE_SCALE;
    cfg->dwt_timeout_s = 0.300;
    cfg->tap_drag_timeout_s = 0.180;
    cfg->tap_drag_lock_timeout_s = 0.500;
    cfg->multifinger_drag_timeout_s = 0.500;
    cfg->pointer_touchdown_mm = TPP_DEFAULT_POINTER_TOUCHDOWN_MM;
    cfg->scroll_touchdown_mm = TPP_DEFAULT_SCROLL_TOUCHDOWN_MM;
    cfg->reversal_cushion_mm = TPP_DEFAULT_REVERSAL_CUSHION_MM;
    cfg->scroll_friction_smooth_tau_s = TPP_DEFAULT_FRICTION_SMOOTH_TAU_S;
    cfg->tap_drag_lock = TPP_DRAG_LOCK_NONE;
    cfg->tap_button_map = TPP_TAP_MAP_LRM;
    cfg->click_method = TPP_CLICK_METHOD_CLICKFINGER;
    cfg->accel_profile = TPP_ACCEL_ADAPTIVE;
    cfg->scroll_method = TPP_SCROLL_TWO_FINGER;
    cfg->multifinger_drag = TPP_MULTIFINGER_DRAG_NONE;
    cfg->natural_scroll = true;
    cfg->tap_to_click = true;
    cfg->tap_drag = true;
    cfg->momentum_enabled = true;
    cfg->disable_while_typing = true;
    cfg->left_handed = false;
    cfg->middle_button_emulation = false;
    cfg->pinch_enabled = true;
}

bool tpp_config_validate(const tpp_config_t *cfg) {
    if (!cfg) return false;
    if (!isfinite(cfg->pointer_scale) || cfg->pointer_scale <= 0.0) return false;
    if (!isfinite(cfg->scroll_scale) || cfg->scroll_scale <= 0.0) return false;
    if (!is_valid_fine_scale(cfg->fine_pointer_scale)) return false;
    if (!is_valid_fine_scale(cfg->fine_scroll_scale)) return false;
    if (!isfinite(cfg->dwt_timeout_s) || cfg->dwt_timeout_s < 0.0) return false;
    if (!isfinite(cfg->tap_drag_timeout_s) || cfg->tap_drag_timeout_s < 0.0) return false;
    if (!isfinite(cfg->tap_drag_lock_timeout_s) || cfg->tap_drag_lock_timeout_s < 0.0) return false;
    if (!isfinite(cfg->multifinger_drag_timeout_s) || cfg->multifinger_drag_timeout_s < 0.0) return false;
    if (!isfinite(cfg->pointer_touchdown_mm) ||
        cfg->pointer_touchdown_mm < 0.0 || cfg->pointer_touchdown_mm > TPP_MAX_TOUCHDOWN_MM) {
        return false;
    }
    if (!isfinite(cfg->scroll_touchdown_mm) ||
        cfg->scroll_touchdown_mm < 0.0 || cfg->scroll_touchdown_mm > TPP_MAX_TOUCHDOWN_MM) {
        return false;
    }
    if (!isfinite(cfg->reversal_cushion_mm) ||
        cfg->reversal_cushion_mm < 0.0 || cfg->reversal_cushion_mm > TPP_MAX_REVERSAL_CUSHION_MM) {
        return false;
    }
    if (!isfinite(cfg->scroll_friction_smooth_tau_s) ||
        cfg->scroll_friction_smooth_tau_s < 0.0 ||
        cfg->scroll_friction_smooth_tau_s > TPP_MAX_FRICTION_SMOOTH_TAU_S) {
        return false;
    }
    if (cfg->tap_drag_lock > TPP_DRAG_LOCK_STICKY) return false;
    if (cfg->tap_button_map > TPP_TAP_MAP_LMR) return false;
    if (cfg->click_method > TPP_CLICK_METHOD_NONE) return false;
    if (cfg->accel_profile > TPP_ACCEL_FLAT) return false;
    if (cfg->scroll_method > TPP_SCROLL_NONE) return false;
    if (cfg->multifinger_drag > TPP_MULTIFINGER_DRAG_4_FINGERS) return false;
    return true;
}

tpp_engine_t *tpp_engine_create(const tpp_device_info_t *dev, const tpp_config_t *cfg) {
    if (!tpp_device_info_validate(dev)) return NULL;
    if (cfg && !tpp_config_validate(cfg)) {
        return NULL;
    }

    tpp_engine_t *engine = (tpp_engine_t *)calloc(1, sizeof(*engine));
    if (!engine) return NULL;

    engine->dev = *dev;
    if (cfg) {
        engine->cfg = *cfg;
    } else {
        tpp_config_default(&engine->cfg);
    }

    tpp_log_ring_init(&engine->log);
    init_engine_subsystems(engine, NULL);
    return engine;
}

void tpp_engine_destroy(tpp_engine_t *engine) {
    free(engine);
}

bool tpp_engine_set_config(tpp_engine_t *engine,
                           const tpp_config_t *cfg,
                           tpp_event_batch_t *out) {
    batch_begin(engine, out, 0ULL);
    if (!engine) return false;
    if (!tpp_config_validate(cfg)) {
        if (tpp_log_ring_enabled(&engine->log, TPP_LOG_WARN, TPP_LOG_SUBSYS_ENGINE)) {
            tpp_log_record_t rec = tpp_log_make_record(
                0ULL, TPP_LOG_WARN, TPP_LOG_SUBSYS_ENGINE,
                TPP_LOG_CONFIG_REJECTED, TPP_LOG_CONTACT_ID_NONE);
            tpp_log_ring_push(&engine->log, &rec);
        }
        (void)batch_finish(engine, out);
        return false;
    }

    uint32_t prev_scroll_method = engine->cfg.scroll_method;
    engine->cfg = *cfg;
    if (!engine->cfg.disable_while_typing || engine->cfg.dwt_timeout_s <= 0.0) {
        engine->dwt_suppressed = false;
    }
    tpp_multifinger_drag_event_t mf_ev = sync_model_config(engine);
    apply_multifinger_drag_event(engine, 0ULL, mf_ev, out);

    if (engine->cfg.scroll_method != prev_scroll_method) {
        tpp_model_cancel_scroll(&engine->model, 0ULL);
        if (engine->cfg.scroll_method == TPP_SCROLL_NONE) {
            cancel_momentum_external(engine, 0ULL, out);
        }
        emit_scroll_stop_if_ended(engine, out, TPP_SCROLL_STOP_CANCELLED, true);
    }
    if (!engine->cfg.momentum_enabled) {
        cancel_momentum_external(engine, 0ULL, out);
    }
    if (!engine->cfg.pinch_enabled) {
        cancel_pinch_external(engine, 0ULL, out);
    }

    tpp_event_button_t btns[TPP_ENGINE_MAX_STEP_BUTTONS];
    int n_btns = tpp_tap_click_on_config_change(&engine->tap_click,
                                                &engine->cfg,
                                                engine_has_contacts(engine),
                                                btns,
                                                TPP_ENGINE_MAX_STEP_BUTTONS);
    batch_emit_buttons(engine, out, btns, n_btns);
    sync_phys_button_held(engine);

    (void)batch_finish(engine, out);
    return true;
}

bool tpp_engine_get_params(const tpp_engine_t *engine,
                           tpp_params_t *out,
                           size_t out_size) {
    if (!engine || !out || out_size != sizeof(tpp_params_t)) return false;
    *out = engine->model.params;
    return true;
}

bool tpp_engine_set_params(tpp_engine_t *engine,
                           const tpp_params_t *params,
                           size_t params_size) {
    if (!engine || !tpp_params_validate(params, params_size)) return false;
    engine->model.params = *params;
    refresh_verify_window(engine);
    return true;
}

void tpp_engine_reset(tpp_engine_t *engine, tpp_event_batch_t *out) {
    batch_begin(engine, out, 0ULL);
    if (!engine) return;

    tpp_event_button_t btns[TPP_ENGINE_MAX_STEP_BUTTONS];
    int n_btns = tpp_tap_click_cancel_all(&engine->tap_click, btns, TPP_ENGINE_MAX_STEP_BUTTONS);
    batch_emit_buttons(engine, out, btns, n_btns);

    emit_and_clear_scroll_stop(engine, out, TPP_SCROLL_STOP_CANCELLED, true);

    end_active_gesture(engine, true, out);

    tpp_params_t saved_params = engine->model.params;
    engine->last_n_contacts = 0;
    engine->prev_fed_n_contacts = 0;
    engine->physics_flags = TPP_PHYSICS_FLAG_NONE;
    engine->has_last_key = false;
    engine->last_key_ns = 0;
    engine->dwt_suppressed = false;
    engine->open_scroll_axes = 0U;
    memset(engine->telemetry_cache, 0, sizeof(engine->telemetry_cache));
    engine->telemetry_seq = 0;

    init_engine_subsystems(engine, &saved_params);

    if (tpp_log_ring_enabled(&engine->log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ENGINE)) {
        tpp_log_record_t rec = tpp_log_make_record(
            0ULL, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ENGINE,
            TPP_LOG_ENGINE_RESET, TPP_LOG_CONTACT_ID_NONE);
        tpp_log_ring_push(&engine->log, &rec);
    }

    (void)batch_finish(engine, out);
}

bool tpp_push_contacts(tpp_engine_t *engine,
                       uint64_t t_ns,
                       uint64_t hw_t_ns,
                       const tpp_contact_t *contacts,
                       int32_t n_contacts) {
    if (!engine) return false;
    if (!contacts || n_contacts < 0) n_contacts = 0;
    if (n_contacts > TPP_MAX_CONTACTS) n_contacts = TPP_MAX_CONTACTS;

    /* Record host monotonic touchdown timestamps, touchdown positions, and high-water travel
     * immediately so pre-VSync demand queries, stale async palm guards, and logs stay accurate.
     */
    for (int i = 0; i < n_contacts; i++) {
        if (!tpp_contact_is_valid_touch(&contacts[i])) continue;
        bool is_fresh_make = (contacts[i].state == TPP_CONTACT_MAKE_TOUCH) &&
                             (find_live_contact_in_latest(engine, contacts[i].id) == NULL);
        tpp_telemetry_cache_entry_t *entry =
            telemetry_cache_get_or_alloc(engine, contacts[i].id, t_ns);
        if (is_fresh_make) {
            telemetry_cache_init_entry(entry, contacts[i].id, t_ns, entry->last_seen_seq);
        }
        if (!entry->has_touchdown_pos) {
            entry->touchdown_x_mm = contacts[i].x_mm;
            entry->touchdown_y_mm = contacts[i].y_mm;
            entry->has_touchdown_pos = true;
        }
        entry->last_x_mm = contacts[i].x_mm;
        entry->last_y_mm = contacts[i].y_mm;
        double travel_mm = hypot(contacts[i].x_mm - entry->touchdown_x_mm,
                                 contacts[i].y_mm - entry->touchdown_y_mm);
        if (travel_mm > entry->max_travel_mm) {
            entry->max_travel_mm = travel_mm;
        }
        if (contact_has_native_verify(&contacts[i])) {
            entry->verified = true;
        }
    }

    engine->last_n_contacts = n_contacts;
    tpp_resampler_push(&engine->resampler, t_ns, hw_t_ns, contacts, (int)n_contacts);
    return tpp_need_vsync_tick(engine);
}

bool tpp_push_button(tpp_engine_t *engine,
                     uint64_t t_ns,
                     uint32_t phys_btn_code,
                     bool pressed,
                     tpp_event_batch_t *out) {
    batch_begin(engine, out, t_ns);
    if (!engine) return false;
    if (!is_known_phys_btn(phys_btn_code)) {
        return batch_finish(engine, out);
    }

    /* Clear the active typing window so flushing contacts cannot re-arm DWT. */
    bool was_dwt_suppressed = engine->dwt_suppressed;
    if (pressed) {
        engine->dwt_suppressed = false;
        engine->has_last_key = false;
        /* Lock out an ARMED multifinger drag and cancel any active/held pinch before flushing
         * contacts so a clickfinger press with same-frame movement cannot emit a stray BTN_LEFT
         * or a spurious PINCH_BEGIN+PINCH_END flicker ahead of the physical button press.
         */
        tpp_model_cancel_multifinger_drag_if_armed(&engine->model, t_ns);
        cancel_pinch_external(engine, t_ns, out);
    }

    /* Flush the latest pushed contact frame so clickfinger and button-area routing see live fingers. */
    const tpp_resampler_slot_t *latest = tpp_resampler_latest(&engine->resampler);
    if (tpp_resampler_has_unfed(&engine->resampler) || (pressed && was_dwt_suppressed)) {
        if (latest) {
            feed_contact_frame(engine, latest->t_ns, latest->hw_t_ns,
                               latest->contacts, latest->n_contacts, false, out);
        }
        tpp_resampler_mark_all_fed(&engine->resampler);
    }

    if (pressed) {
        /* Cancel model-side drag without releasing tap_click so apply_resolved_press() can
         * hand off BTN_LEFT with zero duplicate press or release it ahead of RIGHT/MIDDLE.
         */
        tpp_model_cancel_multifinger_drag(&engine->model, t_ns, engine_has_contacts(engine));
        cancel_pinch_external(engine, t_ns, out);
    }

    tpp_contact_t button_contacts[TPP_MAX_CONTACTS];
    int n_button_contacts = latest
        ? collect_button_area_contacts(engine, latest->contacts, latest->n_contacts, button_contacts)
        : 0;

    tpp_tap_button_ctx_t btn_ctx = {
        .eligible_fingers = tpp_model_eligible_fingers(&engine->model),
        .contacts = button_contacts,
        .n_contacts = n_button_contacts,
        .pad_width_mm = engine->dev.width_mm,
        .pad_height_mm = engine->dev.height_mm,
        .is_clickpad = engine->dev.is_clickpad,
    };

    tpp_event_button_t btns[TPP_ENGINE_MAX_STEP_BUTTONS];
    tpp_click_notify_t click_notify = TPP_CLICK_NOTIFY_NONE;
    int n_btns = tpp_tap_click_step_button(&engine->tap_click,
                                           &engine->cfg,
                                           t_ns,
                                           &btn_ctx,
                                           phys_btn_code,
                                           pressed,
                                           btns,
                                           TPP_ENGINE_MAX_STEP_BUTTONS,
                                           &click_notify);
    finish_tap_button_step(engine, t_ns, click_notify, btns, n_btns, out);

    return batch_finish(engine, out);
}

void tpp_notify_typing_activity(tpp_engine_t *engine, uint64_t t_ns) {
    if (!engine) return;
    engine->has_last_key = true;
    engine->last_key_ns = t_ns;
}

bool tpp_set_physics_flags(tpp_engine_t *engine,
                           uint32_t flags,
                           tpp_event_batch_t *out) {
    batch_begin(engine, out, 0ULL);
    if (!engine) return false;

    uint32_t masked = flags & TPP_PHYSICS_FLAGS_MASK;
    engine->physics_flags = masked;
    tpp_model_set_momentum_enabled(&engine->model, momentum_allowed(engine));
    if (has_momentum_brake(masked)) {
        cancel_momentum_external(engine, 0ULL, out);
    }

    return batch_finish(engine, out);
}

bool tpp_notify_focus_changed(tpp_engine_t *engine,
                              tpp_event_batch_t *out) {
    batch_begin(engine, out, 0ULL);
    if (!engine) return false;

    cancel_momentum_external(engine, 0ULL, out);

    return batch_finish(engine, out);
}

bool tpp_tick_vsync(tpp_engine_t *engine,
                    uint64_t target_present_ns,
                    uint64_t now_ns,
                    tpp_event_batch_t *out) {
    batch_begin(engine, out, target_present_ns);
    if (!engine) return false;

    tpp_resampled_frame_t samples[TPP_ENGINE_MAX_VSYNC_SAMPLES];
    uint64_t t_sample = target_present_ns;
    int n_samples = tpp_resampler_sample(&engine->resampler,
                                         target_present_ns,
                                         now_ns,
                                         engine->last_n_contacts == 0,
                                         samples,
                                         TPP_ENGINE_MAX_VSYNC_SAMPLES,
                                         &t_sample);

    for (int i = 0; i < n_samples; i++) {
        engine->batch_t_ns = samples[i].t_ns;
        feed_contact_frame(engine,
                           samples[i].t_ns,
                           samples[i].hw_t_ns,
                           samples[i].contacts,
                           samples[i].n_contacts,
                           true,
                           out);
    }

    engine->batch_t_ns = t_sample;
    tpp_multifinger_drag_event_t mf_ev =
        tpp_model_step_multifinger_drag(&engine->model, t_sample);
    apply_multifinger_drag_event(engine, t_sample, mf_ev, out);

    /* Resolve pending tap-drag and middle-button-emulation timers. */
    tpp_event_button_t btns[TPP_ENGINE_MAX_STEP_BUTTONS];
    tpp_click_notify_t click_notify = TPP_CLICK_NOTIFY_NONE;
    int n_btns = tpp_tap_click_tick(&engine->tap_click,
                                    &engine->cfg,
                                    t_sample,
                                    btns,
                                    TPP_ENGINE_MAX_STEP_BUTTONS,
                                    &click_notify);
    finish_tap_button_step(engine, t_sample, click_notify, btns, n_btns, out);

    /* Advance momentum on the same unified monotonic t_sample timeline. */
    if (tpp_model_in_momentum(&engine->model)) {
        tpp_model_output_t model_out;
        tpp_model_step_momentum(&engine->model, t_sample, &model_out);
        record_and_emit_scroll(engine,
                               model_out.scroll_dx_pt,
                               model_out.scroll_dy_pt,
                               engine->cfg.scroll_scale,
                               TPP_PHASE_NONE,
                               map_model_phase((tpp_model_phase_t)model_out.momentum_phase),
                               out);
        emit_scroll_stop_if_ended(engine, out, TPP_SCROLL_STOP_NATURAL, false);
    }

    return batch_finish(engine, out);
}

bool tpp_need_vsync_tick(const tpp_engine_t *engine) {
    if (!engine) return false;
    return (engine->last_n_contacts > 0) ||
           tpp_resampler_has_unfed(&engine->resampler) ||
           tpp_model_in_momentum(&engine->model) ||
           tpp_model_multifinger_drag_needs_tick(&engine->model) ||
           tpp_tap_click_needs_tick(&engine->tap_click, &engine->cfg);
}

static bool contact_exceeded_palm_verify_travel(const tpp_engine_t *engine,
                                                const tpp_telemetry_cache_entry_t *entry) {
    double max_travel = engine->model.params.telemetry.palm_verify_max_travel_mm;
    return (max_travel > 0.0 &&
            entry != NULL &&
            entry->has_touchdown_pos &&
            entry->max_travel_mm >= max_travel);
}

static bool demand_contains_id(const tpp_telemetry_demand_t *demand, int32_t contact_id) {
    for (uint32_t i = 0; i < demand->count; i++) {
        if (demand->targets[i].contact_id == contact_id) return true;
    }
    return false;
}

void tpp_engine_telemetry_demand(const tpp_engine_t *engine,
                                 tpp_telemetry_demand_t *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!engine) return;

    const uint32_t wanted = TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_PRESSURE;
    const tpp_telemetry_params_t *telemetry_params = &engine->model.params.telemetry;
    uint64_t tap_drag_ns = tpp_tap_click_tap_drag_enabled(&engine->cfg)
        ? seconds_to_ns_clamped(engine->cfg.tap_drag_timeout_s)
        : 0ULL;
    uint64_t tap_verify_extra_ns =
        (tap_drag_ns > 0ULL) ? tap_drag_ns : engine->active_verify_window_ns;
    uint64_t tap_touching_window_ns =
        tpp_add_ns_sat(seconds_to_ns_clamped(TPP_TAP_MAX_DURATION_S), tap_verify_extra_ns);
    uint64_t palm_deadline_ns = seconds_to_ns_clamped(telemetry_params->palm_verify_deadline_s);

    /* 1. Unverified anchors in an active or pending tap (including recently lifted taps). */
    tpp_tap_verify_info_t verify_info;
    if (tpp_tap_click_pending_verify_info(&engine->tap_click,
                                          tap_touching_window_ns,
                                          tap_drag_ns,
                                          &verify_info)) {
        for (int i = 0; i < verify_info.n_anchors && out->count < TPP_MAX_CONTACTS; i++) {
            const tpp_tap_anchor_t *a = &verify_info.anchors[i];
            if (a->verified) continue;
            const tpp_telemetry_cache_entry_t *entry = telemetry_cache_find_const(engine, a->id);
            if (entry && (entry->verified || entry->palm_rejected)) continue;
            if (demand_contains_id(out, a->id)) continue;

            const tpp_contact_t *live = find_live_contact_in_latest(engine, a->id);
            tpp_telemetry_target_t *dst = &out->targets[out->count++];
            dst->contact_id = a->id;
            dst->reason = TPP_TELEMETRY_REASON_TAP_VERIFY;
            dst->wanted_flags = wanted;
            dst->reserved = 0U;
            dst->x_mm = live ? live->x_mm : a->start_x_mm;
            dst->y_mm = live ? live->y_mm : a->start_y_mm;
            dst->touchdown_ns = entry ? entry->touchdown_t_ns : verify_info.touchdown_ns;
            dst->deadline_ns = verify_info.deadline_ns;
        }
    }

    /* 2. Unverified live contacts (including brand-new landings before the next VSync tick). */
    const tpp_resampler_slot_t *latest = tpp_resampler_latest(&engine->resampler);
    if (!latest || engine->dwt_suppressed) return;

    bool tap_idle = tpp_tap_click_is_idle(&engine->tap_click);
    for (int i = 0; i < latest->n_contacts && out->count < TPP_MAX_CONTACTS; i++) {
        const tpp_contact_t *c = &latest->contacts[i];
        if (!tpp_contact_is_valid_touch(c)) continue;
        if (contact_has_native_verify(c)) continue;
        if (demand_contains_id(out, c->id)) continue;

        const tpp_telemetry_cache_entry_t *entry = telemetry_cache_find_const(engine, c->id);
        if (entry && (entry->verified || entry->palm_rejected)) continue;

        bool in_model = tpp_model_has_contact(&engine->model, c->id);
        if (in_model && !tpp_model_contact_is_not_palm_locked(&engine->model, c->id)) continue;
        if (contact_exceeded_palm_verify_travel(engine, entry)) continue;

        uint64_t td_ns = entry ? entry->touchdown_t_ns : latest->t_ns;
        bool likely_new_tap = (!in_model && engine->cfg.tap_to_click && tap_idle);
        tpp_telemetry_target_t *dst = &out->targets[out->count++];
        dst->contact_id = c->id;
        dst->reason = likely_new_tap ? TPP_TELEMETRY_REASON_TAP_VERIFY
                                     : TPP_TELEMETRY_REASON_PALM_VERIFY;
        dst->wanted_flags = wanted;
        dst->reserved = 0U;
        dst->x_mm = c->x_mm;
        dst->y_mm = c->y_mm;
        dst->touchdown_ns = td_ns;
        dst->deadline_ns = tpp_add_ns_sat(td_ns,
                                          likely_new_tap ? tap_touching_window_ns : palm_deadline_ns);
    }
}

void tpp_engine_set_telemetry_latency(tpp_engine_t *engine,
                                      uint64_t observed_tail_ns,
                                      uint64_t margin_ns) {
    if (!engine) return;
    engine->telemetry_observed_tail_ns = observed_tail_ns;
    engine->telemetry_margin_ns = margin_ns;
    refresh_verify_window(engine);
}

static uint32_t sanitize_telemetry_flags(const tpp_contact_telemetry_t *item) {
    uint32_t flags = item->flags & TPP_CONTACT_TELEMETRY_FLAGS_MASK;
    if ((flags & TPP_CONTACT_HAS_ELLIPSE) != 0U &&
        (!isfinite(item->major_mm) || item->major_mm <= 0.0 ||
         !isfinite(item->minor_mm) || item->minor_mm <= 0.0)) {
        flags &= ~TPP_CONTACT_HAS_ELLIPSE;
    }
    if ((flags & TPP_CONTACT_HAS_ORIENTATION) != 0U && !isfinite(item->orientation_rad)) {
        flags &= ~TPP_CONTACT_HAS_ORIENTATION;
    }
    if ((flags & TPP_CONTACT_HAS_PRESSURE) != 0U &&
        (!isfinite(item->pressure) || item->pressure < 0.0)) {
        flags &= ~TPP_CONTACT_HAS_PRESSURE;
    }
    return flags;
}

static bool has_other_live_non_palm_contact(const tpp_engine_t *engine, int32_t exclude_id) {
    const tpp_resampler_slot_t *latest = tpp_resampler_latest(&engine->resampler);
    if (!latest) return false;
    for (int i = 0; i < latest->n_contacts; i++) {
        const tpp_contact_t *c = &latest->contacts[i];
        if (!tpp_contact_is_valid_touch(c) || c->id == exclude_id) continue;
        if (tpp_model_contact_is_not_palm_locked(&engine->model, c->id)) {
            return true;
        }
    }
    return false;
}

bool tpp_push_contact_telemetry(tpp_engine_t *engine,
                                const tpp_contact_telemetry_t *items,
                                int32_t n_items,
                                tpp_event_batch_t *out) {
    batch_begin(engine, out, 0ULL);
    if (!engine) return false;
    if (!items || n_items <= 0) {
        return batch_finish(engine, out);
    }

    const tpp_palm_params_t *palm = &engine->model.params.palm;
    for (int32_t i = 0; i < n_items; i++) {
        const tpp_contact_telemetry_t *it = &items[i];
        engine->batch_t_ns = it->sample_time_ns;
        uint32_t flags = sanitize_telemetry_flags(it);
        if (flags == 0U) continue;

        uint32_t palm_reason = tpp_model_classify_palm_metrics(
            palm, flags, 0.0, it->major_mm, it->pressure);
        bool is_palm = (palm_reason != 0U);

        /* Discard stale in-flight palm rejections once a non-tap contact has moved past
         * palm_verify_max_travel_mm (for example when a fast swipe left the queried spot).
         */
        const tpp_telemetry_cache_entry_t *existing =
            telemetry_cache_find_const(engine, it->contact_id);
        if (is_palm &&
            !(existing && existing->palm_rejected) &&
            !tpp_tap_click_has_anchor(&engine->tap_click, it->contact_id) &&
            contact_exceeded_palm_verify_travel(engine, existing)) {
            continue;
        }

        tpp_telemetry_cache_entry_t *entry =
            telemetry_cache_get_or_alloc(engine, it->contact_id, it->sample_time_ns);
        bool was_verified = entry->verified;
        bool was_palm_rejected = entry->palm_rejected;
        entry->verified = true;
        if (is_palm) {
            entry->palm_rejected = true;
        }
        entry->flags |= flags;
        if ((flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) {
            entry->major_mm = it->major_mm;
            entry->minor_mm = it->minor_mm;
        }
        if ((flags & TPP_CONTACT_HAS_ORIENTATION) != 0U) {
            entry->orientation_rad = it->orientation_rad;
        }
        if ((flags & TPP_CONTACT_HAS_PRESSURE) != 0U) {
            entry->pressure = it->pressure;
        }

        if (is_palm) {
            if (!was_palm_rejected &&
                tpp_log_ring_enabled(&engine->log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS)) {
                tpp_log_record_t rec = tpp_log_make_record(
                    it->sample_time_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS,
                    TPP_LOG_PALM_LOCKED, it->contact_id);
                rec.data.palm.x_mm = entry->last_x_mm;
                rec.data.palm.y_mm = entry->last_y_mm;
                rec.data.palm.major_mm =
                    ((flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) ? it->major_mm : 0.0;
                rec.data.palm.pressure =
                    ((flags & TPP_CONTACT_HAS_PRESSURE) != 0U) ? it->pressure : 0.0;
                rec.data.palm.flags = flags;
                rec.data.palm.reason = (uint16_t)palm_reason;
                rec.data.palm.from_async_telemetry = true;
                tpp_log_ring_push(&engine->log, &rec);
                entry->palm_logged = true;
            }
            tpp_model_mark_contact_palm_locked(&engine->model, it->contact_id);
        } else if (!was_verified && !was_palm_rejected &&
                   tpp_log_ring_enabled(&engine->log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS)) {
            tpp_log_record_t rec = tpp_log_make_record(
                it->sample_time_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS,
                TPP_LOG_TELEMETRY_CLEARED, it->contact_id);
            rec.data.telemetry_cleared.age_ns = (it->sample_time_ns >= entry->touchdown_t_ns)
                ? (it->sample_time_ns - entry->touchdown_t_ns)
                : 0ULL;
            rec.data.telemetry_cleared.major_mm =
                ((flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) ? (float)it->major_mm : 0.0f;
            rec.data.telemetry_cleared.minor_mm =
                ((flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) ? (float)it->minor_mm : 0.0f;
            rec.data.telemetry_cleared.pressure =
                ((flags & TPP_CONTACT_HAS_PRESSURE) != 0U) ? (float)it->pressure : 0.0f;
            rec.data.telemetry_cleared.x_mm = (float)entry->last_x_mm;
            rec.data.telemetry_cleared.y_mm = (float)entry->last_y_mm;
            rec.data.telemetry_cleared.flags = flags;
            rec.data.telemetry_cleared.has_tap_anchor =
                tpp_tap_click_has_anchor(&engine->tap_click, it->contact_id);
            tpp_log_ring_push(&engine->log, &rec);
        }

        bool has_other_live_non_palm = has_other_live_non_palm_contact(engine, it->contact_id);
        tpp_contact_telemetry_t sanitized = *it;
        sanitized.flags = flags;
        tpp_event_button_t btns[TPP_ENGINE_MAX_STEP_BUTTONS];
        int n_btns = tpp_tap_click_on_telemetry(&engine->tap_click,
                                                it->sample_time_ns,
                                                it->contact_id,
                                                is_palm,
                                                has_other_live_non_palm,
                                                &sanitized,
                                                btns,
                                                TPP_ENGINE_MAX_STEP_BUTTONS);
        batch_emit_buttons(engine, out, btns, n_btns);
    }

    sync_phys_button_held(engine);
    return batch_finish(engine, out);
}

void tpp_engine_set_log_filter(tpp_engine_t *engine,
                               uint32_t level,
                               uint32_t subsystem_mask) {
    if (!engine) return;
    tpp_log_ring_set_filter(&engine->log, level, subsystem_mask);
    sync_log_sinks(engine);
}

uint32_t tpp_engine_drain_logs(tpp_engine_t *engine,
                               tpp_log_record_t *out_records,
                               uint32_t max_records,
                               uint32_t *dropped_out) {
    if (!engine) {
        if (dropped_out) *dropped_out = 0U;
        return 0U;
    }
    return tpp_log_ring_drain(&engine->log, out_records, max_records, dropped_out);
}
