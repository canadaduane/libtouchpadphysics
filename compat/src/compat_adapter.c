#include "compat_internal.h"

#include <math.h>
#include <string.h>

#define TPP_COMPAT_MAX_EMIT_PX 100000.0

static bool policy_equal(const tpp_compat_policy_t *a, const tpp_compat_policy_t *b) {
    return a->scale == b->scale &&
           a->scale_mode == b->scale_mode &&
           a->client_int_multiplier == b->client_int_multiplier &&
           a->stop_mode == b->stop_mode;
}

void tpp_compat_adapter_init(tpp_compat_adapter_t *adapter) {
    if (!adapter) return;
    memset(adapter, 0, sizeof(*adapter));
    adapter->policy = tpp_compat_policy_flat();
}

bool tpp_compat_adapter_set_policy(tpp_compat_adapter_t *adapter,
                                   const tpp_compat_policy_t *policy) {
    if (!adapter) return false;

    tpp_compat_policy_t next = tpp_compat_policy_flat();
    bool valid = true;
    if (policy) {
        if (tpp_compat_policy_validate(policy)) {
            next = *policy;
        } else {
            valid = false;
        }
    }

    if (!policy_equal(&adapter->policy, &next)) {
        adapter->policy = next;
        adapter->accum_x = 0.0;
        adapter->accum_y = 0.0;
    }
    return valid;
}

void tpp_compat_adapter_reset(tpp_compat_adapter_t *adapter) {
    if (!adapter) return;
    adapter->accum_x = 0.0;
    adapter->accum_y = 0.0;
}

static double step_axis_quantized(double delta,
                                  double scale,
                                  uint32_t mult,
                                  double *accum) {
    if (!isfinite(delta) || delta == 0.0) {
        return 0.0;
    }

    double next_accum = *accum + (delta * scale);
    if (!isfinite(next_accum)) {
        *accum = 0.0;
        return 0.0;
    }

    double emit_px = trunc(next_accum);
    if (emit_px == 0.0) {
        *accum = next_accum;
        return 0.0;
    }

    *accum = next_accum - emit_px;

    double abs_px = (emit_px < 0.0) ? -emit_px : emit_px;
    if (abs_px > TPP_COMPAT_MAX_EMIT_PX) {
        abs_px = TPP_COMPAT_MAX_EMIT_PX;
    }

    /* Emit floor(n * 256 / M) + 1 wl_fixed_t units so (fixed / 256.0) * M lies strictly
     * inside (n, n + M/256]. With M <= 128, this stays > n against XWayland (/10 -> FP3232)
     * downward rounding on exact multiples while remaining strictly < n + 1 under truncation.
     */
    uint64_t n = (uint64_t)abs_px;
    uint64_t fixed_steps = (n * 256ULL) / (uint64_t)mult + 1ULL;
    double out_val = (double)fixed_steps / 256.0;
    return (emit_px < 0.0) ? -out_val : out_val;
}

bool tpp_compat_adapter_step_scroll(tpp_compat_adapter_t *adapter,
                                    double dx,
                                    double dy,
                                    double *out_dx,
                                    double *out_dy) {
    double res_x = 0.0;
    double res_y = 0.0;

    if (!adapter || !tpp_compat_policy_validate(&adapter->policy)) {
        res_x = isfinite(dx) ? dx : 0.0;
        res_y = isfinite(dy) ? dy : 0.0;
    } else if (adapter->policy.scale_mode == (uint32_t)TPP_COMPAT_SCALE_QUANTIZED_INT) {
        res_x = step_axis_quantized(dx,
                                    adapter->policy.scale,
                                    adapter->policy.client_int_multiplier,
                                    &adapter->accum_x);
        res_y = step_axis_quantized(dy,
                                    adapter->policy.scale,
                                    adapter->policy.client_int_multiplier,
                                    &adapter->accum_y);
    } else {
        double sx = isfinite(dx) ? (dx * adapter->policy.scale) : 0.0;
        double sy = isfinite(dy) ? (dy * adapter->policy.scale) : 0.0;
        res_x = isfinite(sx) ? sx : 0.0;
        res_y = isfinite(sy) ? sy : 0.0;
    }

    if (out_dx) *out_dx = res_x;
    if (out_dy) *out_dy = res_y;
    return (res_x != 0.0) || (res_y != 0.0);
}

void tpp_compat_adapter_step_stop(tpp_compat_adapter_t *adapter,
                                  bool horizontal,
                                  bool vertical,
                                  bool suppress_client_fling,
                                  tpp_compat_stop_result_t *out_stop) {
    if (adapter) {
        if (horizontal) adapter->accum_x = 0.0;
        if (vertical) adapter->accum_y = 0.0;
    }

    tpp_compat_stop_result_t res;
    memset(&res, 0, sizeof(res));

    uint32_t mode = adapter ? adapter->policy.stop_mode : (uint32_t)TPP_COMPAT_STOP_NORMAL;
    switch ((tpp_compat_stop_mode_t)mode) {
    case TPP_COMPAT_STOP_NORMAL:
        res.emit_horizontal = horizontal;
        res.emit_vertical = vertical;
        res.emit_hold_cancel = (horizontal || vertical) && suppress_client_fling;
        break;
    case TPP_COMPAT_STOP_NO_HOLD_CANCEL:
        res.emit_horizontal = horizontal;
        res.emit_vertical = vertical;
        res.emit_hold_cancel = false;
        break;
    case TPP_COMPAT_STOP_SUPPRESS:
        res.emit_horizontal = false;
        res.emit_vertical = false;
        res.emit_hold_cancel = false;
        break;
    default:
        res.emit_horizontal = horizontal;
        res.emit_vertical = vertical;
        res.emit_hold_cancel = (horizontal || vertical) && suppress_client_fling;
        break;
    }

    if (out_stop) *out_stop = res;
}

void tpp_compat_adapter_apply_batch(tpp_compat_adapter_t *adapter,
                                    tpp_event_batch_t *batch) {
    if (!adapter || !batch || batch->count == 0U) return;

    uint32_t n = batch->count;
    if (n > TPP_MAX_EVENTS) n = TPP_MAX_EVENTS;

    uint32_t write_idx = 0U;
    for (uint32_t i = 0U; i < n; i++) {
        tpp_event_t ev = batch->events[i];
        if (ev.type == (uint32_t)TPP_EVENT_SCROLL) {
            double out_dx = 0.0;
            double out_dy = 0.0;
            if (!tpp_compat_adapter_step_scroll(adapter,
                                                ev.data.scroll.dx,
                                                ev.data.scroll.dy,
                                                &out_dx,
                                                &out_dy)) {
                continue;
            }
            ev.data.scroll.dx = out_dx;
            ev.data.scroll.dy = out_dy;
            batch->events[write_idx++] = ev;
        } else if (ev.type == (uint32_t)TPP_EVENT_SCROLL_STOP) {
            tpp_compat_stop_result_t stop_res;
            tpp_compat_adapter_step_stop(adapter,
                                         ev.data.scroll_stop.horizontal,
                                         ev.data.scroll_stop.vertical,
                                         ev.data.scroll_stop.suppress_client_fling,
                                         &stop_res);
            if (!stop_res.emit_horizontal && !stop_res.emit_vertical) {
                continue;
            }
            ev.data.scroll_stop.horizontal = stop_res.emit_horizontal;
            ev.data.scroll_stop.vertical = stop_res.emit_vertical;
            ev.data.scroll_stop.suppress_client_fling = stop_res.emit_hold_cancel;
            batch->events[write_idx++] = ev;
        } else {
            batch->events[write_idx++] = ev;
        }
    }

    if (write_idx < n) {
        memset(&batch->events[write_idx], 0, (size_t)(n - write_idx) * sizeof(batch->events[0]));
    }
    batch->count = write_idx;
}
