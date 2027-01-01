#include "physics_model_internal.h"

#include <math.h>
#include <string.h>

#define TPP_MM_PER_INCH                      25.4
#define TPP_MACOS_PAD_WIDTH_MM               156.0
#define TPP_MACOS_PAD_HEIGHT_MM              96.0
#define TPP_MODEL_MIN_DT_S                   0.001
#define TPP_MODEL_MAX_DT_S                   0.1
#define TPP_MODEL_RAD_TO_DEG                 (180.0 / TPP_PI)
#define TPP_MODEL_SMOOTH_HALF_BOX_STEPS      0.5
#define TPP_MODEL_SMOOTH_SPEED_EMA_S         0.050
#define TPP_MODEL_SMOOTH_V_DECAY_TAU_S       0.055
#define TPP_MODEL_SMOOTH_WALL_BRAKE_RATIO    0.6
#define TPP_MODEL_SMOOTH_STILL_WAIT_RATIO    0.85
#define TPP_MODEL_SMOOTH_WALL_EPS_MM         5e-4
#define TPP_MODEL_SMOOTH_STOP_VEL_MM_S       0.04
#define TPP_MODEL_SMOOTH_STOP_HOLD_S         0.060
#define TPP_MODEL_FRICTION_TAU_MIN_S         0.004
#define TPP_MODEL_FRICTION_V_FAST_EMA_S      0.012
#define TPP_MODEL_FRICTION_FF_EMA_S          0.030
#define TPP_MODEL_FRICTION_STILL_RELEASE_S   0.070
#define TPP_MODEL_FRICTION_STILL_SPEED_MM_S  1.2
#define TPP_MODEL_FRICTION_STILL_TAU_S       0.012
#define TPP_MODEL_FRICTION_STILL_V_DECAY_S   0.020
#define TPP_MODEL_FRICTION_REV_MIN_V_MM_S    1.5
#define TPP_MODEL_FRICTION_LEAD_MIN_V_MM_S   0.5
#define TPP_MODEL_DEADBAND_TAP_FLOOR_MM      0.05
#define TPP_MODEL_MIN_ENTRY_VY_DT_S          0.002
#define TPP_MODEL_MOMENTUM_MAX_SUBSTEP_S     0.002
#define TPP_MODEL_STATIONARY_PAUSE_S         0.080
#define TPP_MODEL_PEEL_SPEED_DROP_RATIO      0.75
#define TPP_MODEL_CANCEL_DEBOUNCE_NS         50000000ULL
#define TPP_MODEL_CLICK_LOCK_MAX_SPEED_MM_S  10.0
#define TPP_MODEL_EDGE_SCROLL_WIDTH_MM       7.0
#define TPP_MODEL_EDGE_SCROLL_MAX_RATIO      0.15
#define TPP_MODEL_EDGE_SCROLL_ESCAPE_MM      3.0
#define TPP_MODEL_THUMB_UPPER_CLEARANCE_MM   10.0
#define TPP_MODEL_THUMB_MAX_MOVE_MM          4.0
#define TPP_MODEL_MULTIFINGER_DRAG_HOLDOFF_S       0.020
#define TPP_MODEL_MULTIFINGER_DRAG_START_MM        1.8
#define TPP_MODEL_MULTIFINGER_DRAG_LIFT_DEBOUNCE_S 0.040
#define TPP_MODEL_MULTIFINGER_DRAG_CLUTCH_LAND_S   0.090
#define TPP_MODEL_MULTIFINGER_DRAG_CANCEL_MOVE_MM  2.0

_Static_assert(TPP_MAX_CONTACTS <= 32, "contact bitmask requires TPP_MAX_CONTACTS <= 32");

/* ============================================================================
 * Stateless math helpers
 * ============================================================================ */

static tpp_vec2_t scroll_vec_from_mm(double dx_mm, double dy_mm, double natural_sign) {
    tpp_vec2_t v = { dx_mm * natural_sign, -dy_mm * natural_sign };
    return v;
}

static double clamp_d(double v, double lo, double hi) {
    if (!isfinite(v) || v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static double smoothstep(double edge0, double edge1, double x) {
    if (edge1 <= edge0) return (x >= edge1) ? 1.0 : 0.0;
    double t = clamp_d((x - edge0) / (edge1 - edge0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

static double zoh_1pole(double cur, double target, double dt_s, double tau_s) {
    if (tau_s <= 1e-6) return target;
    double alpha = 1.0 - exp(-dt_s / tau_s);
    return cur + alpha * (target - cur);
}

static void update_speed_ema(bool *has_speed,
                             double *ema,
                             double inst_speed_mm_s,
                             double dt_s,
                             double tau_s) {
    if (!*has_speed) {
        *ema = inst_speed_mm_s;
        *has_speed = true;
    } else {
        *ema = zoh_1pole(*ema, inst_speed_mm_s, dt_s, tau_s);
    }
}

/* Exact step for two chained exponential filters with equal time constant tau_s.
 * Keeps momentum launch velocity independent of sensor polling rate.
 */
static void zoh_2pole_vec2(tpp_vec2_t *stage1,
                           tpp_vec2_t *stage2,
                           tpp_vec2_t target,
                           double dt_s,
                           double tau_s) {
    if (tau_s <= 1e-6) {
        *stage1 = target;
        *stage2 = target;
        return;
    }
    double dt_over_tau = dt_s / tau_s;
    double decay = exp(-dt_over_tau);
    tpp_vec2_t prev1 = *stage1;
    stage2->x = target.x + (stage2->x - target.x) * decay +
                (prev1.x - target.x) * dt_over_tau * decay;
    stage2->y = target.y + (stage2->y - target.y) * decay +
                (prev1.y - target.y) * dt_over_tau * decay;
    stage1->x = target.x + (prev1.x - target.x) * decay;
    stage1->y = target.y + (prev1.y - target.y) * decay;
}

static double eval_curve_base_gain(const tpp_curve_t *curve) {
    return (curve->out_dpi / TPP_MM_PER_INCH) * curve->lin;
}

static double eval_curve(const tpp_curve_t *curve, double speed_mm_s) {
    double base_gain = eval_curve_base_gain(curve);
    if (!isfinite(speed_mm_s) || speed_mm_s <= 0.0) return base_gain;
    double scaled_speed = (speed_mm_s / TPP_MM_PER_INCH) * curve->x_scale;
    if (scaled_speed < 1e-6) return base_gain;

    double out_speed;
    if (scaled_speed <= curve->tlin) {
        double par_x = curve->par * scaled_speed;
        double cub_x = curve->cub * scaled_speed;
        out_speed = curve->lin * scaled_speed + par_x * par_x + cub_x * cub_x * cub_x;
    } else {
        double par_tlin = curve->par * curve->tlin;
        double cub_tlin = curve->cub * curve->tlin;
        double y_tlin = curve->lin * curve->tlin +
                        par_tlin * par_tlin +
                        cub_tlin * cub_tlin * cub_tlin;
        double slope_tlin = curve->lin +
                            2.0 * curve->par * curve->par * curve->tlin +
                            3.0 * curve->cub * curve->cub * curve->cub * curve->tlin * curve->tlin;
        if (scaled_speed <= curve->troot) {
            out_speed = y_tlin + slope_tlin * (scaled_speed - curve->tlin);
        } else {
            double y_troot = y_tlin + slope_tlin * (curve->troot - curve->tlin);
            double radicand = y_troot * y_troot +
                              2.0 * slope_tlin * y_troot * (scaled_speed - curve->troot);
            out_speed = (radicand > 0.0) ? sqrt(radicand) : 0.0;
        }
    }
    double gain = (curve->out_dpi / TPP_MM_PER_INCH) * (out_speed / scaled_speed);
    return clamp_d(gain, base_gain, curve->max_gain);
}

/* Per-axis deadband box: forward motion passes 1:1 and reversals absorb 2 * half_width. */
static tpp_vec2_t apply_axis_deadband(tpp_vec2_t pos, tpp_vec2_t *anchor, double half_width_mm) {
    double half_width = (half_width_mm > 0.0) ? half_width_mm : 0.0;
    double offset_x = pos.x - anchor->x;
    double offset_y = pos.y - anchor->y;
    tpp_vec2_t step = { 0.0, 0.0 };
    if (offset_x > half_width) {
        step.x = offset_x - half_width;
        anchor->x += step.x;
    } else if (offset_x < -half_width) {
        step.x = offset_x + half_width;
        anchor->x += step.x;
    }
    if (offset_y > half_width) {
        step.y = offset_y - half_width;
        anchor->y += step.y;
    } else if (offset_y < -half_width) {
        step.y = offset_y + half_width;
        anchor->y += step.y;
    }
    return step;
}

static double eval_pointer_gain(const tpp_pointer_params_t *ptr_params,
                                tpp_accel_profile_t accel_profile,
                                double speed_mm_s) {
    switch (accel_profile) {
    case TPP_ACCEL_ADAPTIVE:
        return eval_curve(&ptr_params->curve, speed_mm_s);
    case TPP_ACCEL_FLAT:
        return eval_curve_base_gain(&ptr_params->curve);
    }
    return eval_curve_base_gain(&ptr_params->curve);
}

static double eval_scroll_gain(const tpp_scroll_params_t *scroll_params, double speed_mm_s) {
    double gain = eval_curve(&scroll_params->curve, speed_mm_s);
    if (scroll_params->low_rate_pt_s > 0.0 && isfinite(speed_mm_s) && speed_mm_s > 1e-4) {
        double ramp = (scroll_params->low_knee_mm_s > 1e-4)
            ? clamp_d(speed_mm_s / scroll_params->low_knee_mm_s, 0.0, 1.0)
            : 1.0;
        double floor_rate = scroll_params->low_rate_pt_s * ramp;
        double base_rate = gain * speed_mm_s;
        /* Smooth L_3 blend joins the low-speed rate floor to scroll.curve without a dip. */
        double max_rate = (floor_rate > base_rate) ? floor_rate : base_rate;
        double min_rate = (floor_rate > base_rate) ? base_rate : floor_rate;
        double blended_rate = (max_rate > 0.0)
            ? max_rate * pow(1.0 + pow(min_rate / max_rate, 3.0), 1.0 / 3.0)
            : 0.0;
        gain = fmin(blended_rate / speed_mm_s, scroll_params->curve.max_gain);
    }
    return gain;
}

static double momentum_decel_pt_s2(const tpp_momentum_params_t *mom_params, double speed_pt_s) {
    double tau_s = mom_params->tau_s;
    if (mom_params->tau_tail_s > 0.0 &&
        mom_params->tau_speed_hi_pt_s > mom_params->tau_speed_lo_pt_s) {
        double blend = smoothstep(mom_params->tau_speed_lo_pt_s,
                                  mom_params->tau_speed_hi_pt_s,
                                  speed_pt_s);
        tau_s = mom_params->tau_tail_s + blend * (tau_s - mom_params->tau_tail_s);
    }
    if (!(tau_s >= 1e-4)) tau_s = 1e-4;
    double decel = speed_pt_s / tau_s;
    if (mom_params->decel_max_pt_s2 > 0.0 && decel > mom_params->decel_max_pt_s2) {
        decel = mom_params->decel_max_pt_s2;
    }
    return decel;
}

static double momentum_ramp_scale(const tpp_momentum_params_t *mom_params,
                                  double launch_speed_pt_s,
                                  double elapsed_s) {
    if (mom_params->ramp_s <= 1e-6 || elapsed_s >= mom_params->ramp_s) {
        return 1.0;
    }
    double progress = clamp_d(elapsed_s / mom_params->ramp_s, 0.0, 1.0);
    double start_scale = mom_params->ramp_start;
    if (mom_params->ramp_speed_slope > 0.0 &&
        launch_speed_pt_s > mom_params->ramp_speed_knee_pt_s) {
        start_scale += mom_params->ramp_speed_slope *
                       (launch_speed_pt_s - mom_params->ramp_speed_knee_pt_s);
        if (mom_params->ramp_start_max > 0.0 && start_scale > mom_params->ramp_start_max) {
            start_scale = mom_params->ramp_start_max;
        }
    }
    return start_scale + (1.0 - start_scale) * progress;
}

static tpp_vec2_t emit_scroll_delta(bool quantize_integers,
                                    tpp_vec2_t *remainder_pt,
                                    tpp_vec2_t delta_pt) {
    if (!quantize_integers) {
        return delta_pt;
    }
    remainder_pt->x += delta_pt.x;
    remainder_pt->y += delta_pt.y;
    tpp_vec2_t emitted = { trunc(remainder_pt->x), trunc(remainder_pt->y) };
    remainder_pt->x -= emitted.x;
    remainder_pt->y -= emitted.y;
    return emitted;
}

/* ============================================================================
 * Defaults, validation, and initialization
 * ============================================================================ */

static bool is_nonneg(double v) {
    return isfinite(v) && v >= 0.0;
}

static bool is_pos(double v) {
    return isfinite(v) && v > 0.0;
}

static bool validate_curve(const tpp_curve_t *curve) {
    if (!is_pos(curve->x_scale) || !is_pos(curve->out_dpi)) return false;
    if (!is_nonneg(curve->lin) || !is_nonneg(curve->par) || !is_nonneg(curve->cub)) return false;
    if (!is_nonneg(curve->tlin) || !isfinite(curve->troot) || curve->troot < curve->tlin) {
        return false;
    }
    double base_gain = eval_curve_base_gain(curve);
    if (!isfinite(base_gain) || !isfinite(curve->max_gain) || curve->max_gain < base_gain) {
        return false;
    }
    return true;
}

bool tpp_params_default(tpp_params_t *params, size_t params_size) {
    if (!params || params_size != sizeof(tpp_params_t)) return false;
    memset(params, 0, sizeof(*params));

    params->palm.edge_x_mm = 12.0;
    params->palm.max_size = 1.85;
    params->palm.max_major_mm = 22.0;
    params->palm.min_pressure = 0.26;
    params->palm.pair_exempt_mm = 45.0;
    params->palm.scroll_max_span_mm = 65.0;

    params->smooth.min_step_mm = 0.025;
    params->smooth.min_cutoff_hz = 3.0;
    params->smooth.cutoff_slope = 0.35;

    params->ptr.touchdown_fast_mm = 0.25;
    params->ptr.touchdown_speed_lo_mm_s = 15.0;
    params->ptr.touchdown_speed_hi_mm_s = 80.0;
    params->ptr.holdoff_s = 0.014;
    params->ptr.click_breakout_mm = 2.2;
    params->ptr.click_ramp_s = 0.24;
    params->ptr.bloom_rate = 4.5;
    params->ptr.bloom_max_mm_s = 35.0;
    params->ptr.speed_ema_s = 0.00347; /* matches 0.90 per-frame weight at 125 Hz */
    params->ptr.curve.x_scale = 0.375;
    params->ptr.curve.out_dpi = 95.5;
    params->ptr.curve.lin = 0.94;
    params->ptr.curve.par = 1.00;
    params->ptr.curve.cub = 0.15;
    params->ptr.curve.tlin = 7.0;
    params->ptr.curve.troot = 17.0;
    params->ptr.curve.max_gain = 40.0;

    params->scroll.holdoff_s = 0.016;
    params->scroll.bezel_top_mm = 1.9;
    params->scroll.bezel_side_mm = 0.8;
    params->scroll.bezel_bottom_mm = 1.0;
    params->scroll.bezel_swipe_y_mm = 1.4;
    params->scroll.bezel_swipe_orig_mm = 1.35;
    params->scroll.bezel_swipe_dt_s = 0.014;
    params->scroll.bezel_swipe_speed_mm_s = 21.0;
    params->scroll.bezel_holdoff_s = 0.122;
    params->scroll.break_min_size = 0.115;
    params->scroll.peel_min_size = 0.18;
    params->scroll.speed_ema_s = 0.00837; /* matches 0.615 per-frame weight at 125 Hz */
    params->scroll.low_rate_pt_s = 210.0;
    params->scroll.low_knee_mm_s = 9.0;
    /* Continuous fractional Wayland logical pixels by default. */
    params->scroll.quantize_integers = false;
    params->scroll.curve.x_scale = 0.0245;
    params->scroll.curve.out_dpi = 186.0;
    params->scroll.curve.lin = 0.72;
    params->scroll.curve.par = 1.60;
    params->scroll.curve.cub = 0.0;
    params->scroll.curve.tlin = 7.0;
    params->scroll.curve.troot = 12.0;
    params->scroll.curve.max_gain = 40.0;

    params->friction.velocity_ema_s = 0.120;
    params->friction.feedforward_gain = 0.90;
    params->friction.max_lead_mm = 0.25;
    params->friction.reversal_snap_mm = 0.15;

    params->momentum.min_raw_mm_s = 33.5;
    params->momentum.axis_lock_ratio = 0.32;
    params->momentum.launch_ema_s = 0.0060;
    params->momentum.launch_slow_ema_s = 0.045;
    params->momentum.launch_slow_t_lo_s = 0.260;
    params->momentum.launch_slow_t_hi_s = 0.420;
    params->momentum.boost_high = 1.0;
    params->momentum.reversal_scale = 0.93;
    params->momentum.reversal_window_s = 0.50;
    params->momentum.max_speed_pt_s = 28000.0;
    params->momentum.ramp_s = 0.050;
    params->momentum.ramp_start = 0.72;
    params->momentum.ramp_speed_knee_pt_s = 4000.0;
    params->momentum.ramp_speed_slope = 0.00010;
    params->momentum.ramp_start_max = 1.60;
    params->momentum.tau_s = 0.204;
    params->momentum.tau_tail_s = 0.134;
    params->momentum.tau_speed_lo_pt_s = 55.0;
    params->momentum.tau_speed_hi_pt_s = 260.0;
    params->momentum.decel_max_pt_s2 = 19500.0;
    params->momentum.stop_pt_s = 11.0;
    params->momentum.curve.x_scale = 0.255;
    params->momentum.curve.out_dpi = 99.0;
    params->momentum.curve.lin = 1.180;
    params->momentum.curve.par = 1.46;
    params->momentum.curve.cub = 0.0;
    params->momentum.curve.tlin = 1.45;
    params->momentum.curve.troot = 2.12;
    params->momentum.curve.max_gain = 60.0;

    params->pinch.min_span_mm = 5.0;
    params->pinch.max_touchdown_span_mm = 80.0;
    params->pinch.distance_mm = 2.0;
    params->pinch.rotate_deg = 12.0;
    params->pinch.rotate_arc_mm = 3.5;
    params->pinch.scroll_rel_ratio = 1.5;

    params->telemetry.tap_verify_ceiling_s = 0.080;
    params->telemetry.palm_verify_max_travel_mm = 4.0;
    params->telemetry.palm_verify_deadline_s = 0.500;
    return true;
}

bool tpp_params_validate(const tpp_params_t *params, size_t params_size) {
    if (!params || params_size != sizeof(tpp_params_t)) return false;

    const tpp_palm_params_t *palm = &params->palm;
    if (!is_nonneg(palm->edge_x_mm) ||
        !is_nonneg(palm->max_size) ||
        !is_nonneg(palm->max_major_mm) ||
        !is_nonneg(palm->min_pressure) ||
        !is_nonneg(palm->pair_exempt_mm) ||
        !is_nonneg(palm->scroll_max_span_mm)) {
        return false;
    }

    const tpp_smooth_params_t *smooth = &params->smooth;
    if (!is_nonneg(smooth->min_step_mm) ||
        !is_nonneg(smooth->min_cutoff_hz) ||
        !is_nonneg(smooth->cutoff_slope)) {
        return false;
    }

    const tpp_pointer_params_t *ptr = &params->ptr;
    if (!is_nonneg(ptr->touchdown_fast_mm) ||
        !is_nonneg(ptr->touchdown_speed_lo_mm_s) ||
        !is_nonneg(ptr->touchdown_speed_hi_mm_s) ||
        ptr->touchdown_speed_hi_mm_s < ptr->touchdown_speed_lo_mm_s ||
        !is_nonneg(ptr->holdoff_s) ||
        !is_nonneg(ptr->click_breakout_mm) ||
        !is_nonneg(ptr->click_ramp_s) ||
        !is_nonneg(ptr->bloom_rate) ||
        !is_nonneg(ptr->bloom_max_mm_s) ||
        !is_nonneg(ptr->speed_ema_s) ||
        !validate_curve(&ptr->curve)) {
        return false;
    }

    const tpp_scroll_params_t *scroll = &params->scroll;
    if (!is_nonneg(scroll->holdoff_s) ||
        !is_nonneg(scroll->bezel_top_mm) ||
        !is_nonneg(scroll->bezel_side_mm) ||
        !is_nonneg(scroll->bezel_bottom_mm) ||
        !is_nonneg(scroll->bezel_swipe_y_mm) ||
        !is_nonneg(scroll->bezel_swipe_orig_mm) ||
        !is_nonneg(scroll->bezel_swipe_dt_s) ||
        !is_nonneg(scroll->bezel_swipe_speed_mm_s) ||
        !is_nonneg(scroll->bezel_holdoff_s) ||
        !is_nonneg(scroll->break_min_size) ||
        !is_nonneg(scroll->peel_min_size) ||
        !is_nonneg(scroll->speed_ema_s) ||
        !is_nonneg(scroll->low_rate_pt_s) ||
        !is_nonneg(scroll->low_knee_mm_s) ||
        !validate_curve(&scroll->curve)) {
        return false;
    }

    const tpp_friction_params_t *friction = &params->friction;
    if (!is_pos(friction->velocity_ema_s) ||
        !isfinite(friction->feedforward_gain) ||
        friction->feedforward_gain < 0.0 ||
        friction->feedforward_gain > 1.0 ||
        !is_nonneg(friction->max_lead_mm) ||
        !is_nonneg(friction->reversal_snap_mm)) {
        return false;
    }

    const tpp_momentum_params_t *momentum = &params->momentum;
    if (!is_nonneg(momentum->min_raw_mm_s) ||
        !is_nonneg(momentum->axis_lock_ratio) ||
        !is_nonneg(momentum->launch_ema_s) ||
        !is_nonneg(momentum->launch_slow_ema_s) ||
        !is_nonneg(momentum->launch_slow_t_lo_s) ||
        !is_nonneg(momentum->launch_slow_t_hi_s) ||
        momentum->launch_slow_t_hi_s < momentum->launch_slow_t_lo_s ||
        !is_nonneg(momentum->boost_high) ||
        !is_nonneg(momentum->reversal_scale) ||
        !is_nonneg(momentum->reversal_window_s) ||
        !is_pos(momentum->max_speed_pt_s) ||
        !is_nonneg(momentum->ramp_s) ||
        !is_nonneg(momentum->ramp_start) ||
        !is_nonneg(momentum->ramp_speed_knee_pt_s) ||
        !is_nonneg(momentum->ramp_speed_slope) ||
        !is_nonneg(momentum->ramp_start_max) ||
        (momentum->ramp_start_max > 0.0 && momentum->ramp_start_max < momentum->ramp_start) ||
        !is_pos(momentum->tau_s) ||
        !is_nonneg(momentum->tau_tail_s) ||
        !is_nonneg(momentum->tau_speed_lo_pt_s) ||
        !is_nonneg(momentum->tau_speed_hi_pt_s) ||
        momentum->tau_speed_hi_pt_s < momentum->tau_speed_lo_pt_s ||
        !is_nonneg(momentum->decel_max_pt_s2) ||
        !is_nonneg(momentum->stop_pt_s) ||
        !validate_curve(&momentum->curve)) {
        return false;
    }

    const tpp_pinch_params_t *pinch = &params->pinch;
    if (!is_pos(pinch->min_span_mm) ||
        !is_nonneg(pinch->max_touchdown_span_mm) ||
        !is_pos(pinch->distance_mm) ||
        !is_pos(pinch->rotate_deg) ||
        !is_pos(pinch->rotate_arc_mm) ||
        !is_pos(pinch->scroll_rel_ratio)) {
        return false;
    }

    const tpp_telemetry_params_t *telemetry = &params->telemetry;
    if (!is_nonneg(telemetry->tap_verify_ceiling_s) ||
        !is_nonneg(telemetry->palm_verify_max_travel_mm) ||
        !is_nonneg(telemetry->palm_verify_deadline_s)) {
        return false;
    }

    return true;
}

size_t tpp_model_sizeof(void) {
    return sizeof(tpp_model_t);
}

size_t tpp_model_output_sizeof(void) {
    return sizeof(tpp_model_output_t);
}

void tpp_model_init(tpp_model_t *model,
                    double pad_width_mm,
                    double pad_height_mm,
                    bool natural_scroll,
                    const tpp_params_t *params) {
    if (!model) return;
    memset(model, 0, sizeof(*model));
    model->geometry.width_mm = (isfinite(pad_width_mm) && pad_width_mm > 0.0) ? pad_width_mm : 0.0;
    model->geometry.height_mm = (isfinite(pad_height_mm) && pad_height_mm > 0.0) ? pad_height_mm : 0.0;
    model->pointer_touchdown_mm = TPP_DEFAULT_POINTER_TOUCHDOWN_MM;
    model->scroll_touchdown_mm = TPP_DEFAULT_SCROLL_TOUCHDOWN_MM;
    model->reversal_cushion_mm = TPP_DEFAULT_REVERSAL_CUSHION_MM;
    model->scroll_natural_sign = natural_scroll ? 1.0 : -1.0;
    model->pinch_enabled = true;
    if (params && tpp_params_validate(params, sizeof(*params))) {
        model->params = *params;
    } else {
        tpp_params_default(&model->params, sizeof(model->params));
    }
}

void tpp_model_init_macos_default(tpp_model_t *model) {
    if (!model) return;
    tpp_params_t params;
    tpp_params_default(&params, sizeof(params));
    params.scroll.quantize_integers = true;
    tpp_model_init(model, TPP_MACOS_PAD_WIDTH_MM, TPP_MACOS_PAD_HEIGHT_MM, true, &params);
}

void tpp_model_set_log(tpp_model_t *model, tpp_log_ring_t *log) {
    if (!model) return;
    model->log = log;
}

static uint32_t map_log_mode(tpp_mode_t mode) {
    switch (mode) {
    case TPP_MODE_IDLE:             return TPP_LOG_MODE_IDLE;
    case TPP_MODE_POINTER:          return TPP_LOG_MODE_POINTER;
    case TPP_MODE_TWO_FINGER:       return TPP_LOG_MODE_TWO_FINGER;
    case TPP_MODE_EDGE_SCROLL:      return TPP_LOG_MODE_EDGE_SCROLL;
    case TPP_MODE_GESTURE:          return TPP_LOG_MODE_GESTURE;
    case TPP_MODE_MULTIFINGER_DRAG: return TPP_LOG_MODE_MULTIFINGER_DRAG;
    }
    return TPP_LOG_MODE_IDLE;
}

static uint32_t map_log_multifinger_drag_state(tpp_multifinger_drag_state_t state) {
    switch (state) {
    case TPP_MULTIFINGER_DRAG_STATE_IDLE:          return TPP_LOG_MF_DRAG_IDLE;
    case TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT:    return TPP_LOG_MF_DRAG_LOCKED_OUT;
    case TPP_MULTIFINGER_DRAG_STATE_ARMED:         return TPP_LOG_MF_DRAG_ARMED;
    case TPP_MULTIFINGER_DRAG_STATE_ACTIVE:        return TPP_LOG_MF_DRAG_ACTIVE;
    case TPP_MULTIFINGER_DRAG_STATE_LIFT_DEBOUNCE: return TPP_LOG_MF_DRAG_LIFT_DEBOUNCE;
    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RELEASE:  return TPP_LOG_MF_DRAG_WAIT_RELEASE;
    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RESUME:   return TPP_LOG_MF_DRAG_WAIT_RESUME;
    }
    return TPP_LOG_MF_DRAG_IDLE;
}

void tpp_model_set_step_mm(tpp_model_t *model, double x_step_mm, double y_step_mm) {
    if (!model) return;
    model->geometry.x_step_mm = (isfinite(x_step_mm) && x_step_mm > 0.0) ? x_step_mm : 0.0;
    model->geometry.y_step_mm = (isfinite(y_step_mm) && y_step_mm > 0.0) ? y_step_mm : 0.0;
}

void tpp_model_set_firmware_deadband_mm(tpp_model_t *model, double firmware_deadband_mm) {
    if (!model) return;
    model->geometry.firmware_deadband_mm =
        clamp_d(firmware_deadband_mm, 0.0, TPP_MAX_FIRMWARE_DEADBAND_MM);
}

void tpp_model_set_deadbands(tpp_model_t *model,
                             double pointer_touchdown_mm,
                             double scroll_touchdown_mm,
                             double reversal_cushion_mm) {
    if (!model) return;
    model->pointer_touchdown_mm = clamp_d(pointer_touchdown_mm, 0.0, TPP_MAX_TOUCHDOWN_MM);
    model->scroll_touchdown_mm = clamp_d(scroll_touchdown_mm, 0.0, TPP_MAX_TOUCHDOWN_MM);
    model->reversal_cushion_mm = clamp_d(reversal_cushion_mm, 0.0, TPP_MAX_REVERSAL_CUSHION_MM);
}

typedef struct {
    double ptr_touchdown_mm;
    double ptr_touchdown_fast_mm;
    double scroll_touchdown_mm;
    double reversal_cushion_mm;
} tpp_effective_deadbands_t;

/* Keeps a non-zero tap-safety floor when firmware deadband meets or exceeds a non-zero target,
 * so stationary taps do not unlock scroll at holdoff_s while explicit 0.0 targets disable hold.
 */
static double effective_touchdown_mm(double target_mm, double firmware_deadband_mm) {
    if (target_mm <= 0.0) return 0.0;
    double floor_mm = (target_mm < TPP_MODEL_DEADBAND_TAP_FLOOR_MM)
        ? target_mm : TPP_MODEL_DEADBAND_TAP_FLOOR_MM;
    double compensated = target_mm - firmware_deadband_mm;
    return (compensated > floor_mm) ? compensated : floor_mm;
}

static double effective_reversal_cushion_mm(double target_mm, double firmware_deadband_mm) {
    double compensated = target_mm - firmware_deadband_mm;
    return (compensated > 0.0) ? compensated : 0.0;
}

static tpp_effective_deadbands_t resolve_effective_deadbands(const tpp_model_t *model) {
    double fw = model->geometry.firmware_deadband_mm;
    tpp_effective_deadbands_t eff;
    eff.ptr_touchdown_mm = effective_touchdown_mm(model->pointer_touchdown_mm, fw);
    eff.ptr_touchdown_fast_mm = fmin(
        effective_touchdown_mm(model->params.ptr.touchdown_fast_mm, fw),
        eff.ptr_touchdown_mm);
    eff.scroll_touchdown_mm = effective_touchdown_mm(model->scroll_touchdown_mm, fw);
    eff.reversal_cushion_mm = effective_reversal_cushion_mm(model->reversal_cushion_mm, fw);
    return eff;
}

void tpp_model_set_natural_scroll(tpp_model_t *model, bool natural_scroll) {
    if (!model) return;
    model->scroll_natural_sign = natural_scroll ? 1.0 : -1.0;
}

void tpp_model_set_accel_profile(tpp_model_t *model, tpp_accel_profile_t profile) {
    if (!model) return;
    model->accel_profile = profile;
}

void tpp_model_set_scroll_method(tpp_model_t *model, tpp_scroll_method_t method) {
    if (!model) return;
    model->scroll_method = method;
}

void tpp_model_set_pinch_enabled(tpp_model_t *model, bool enabled) {
    if (!model) return;
    model->pinch_enabled = enabled;
}

void tpp_model_set_bottom_button_areas(tpp_model_t *model, bool enabled) {
    if (!model) return;
    model->bottom_button_areas = enabled;
}

static bool multifinger_drag_is_holding(tpp_multifinger_drag_state_t state) {
    switch (state) {
    case TPP_MULTIFINGER_DRAG_STATE_ACTIVE:
    case TPP_MULTIFINGER_DRAG_STATE_LIFT_DEBOUNCE:
    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RELEASE:
    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RESUME:
        return true;
    case TPP_MULTIFINGER_DRAG_STATE_IDLE:
    case TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT:
    case TPP_MULTIFINGER_DRAG_STATE_ARMED:
        return false;
    }
    return false;
}

static bool multifinger_drag_owns_contacts(tpp_multifinger_drag_state_t state) {
    switch (state) {
    case TPP_MULTIFINGER_DRAG_STATE_ARMED:
    case TPP_MULTIFINGER_DRAG_STATE_ACTIVE:
    case TPP_MULTIFINGER_DRAG_STATE_LIFT_DEBOUNCE:
    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RESUME:
        return true;
    case TPP_MULTIFINGER_DRAG_STATE_IDLE:
    case TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT:
    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RELEASE:
        return false;
    }
    return false;
}

static void multifinger_drag_set_state(tpp_model_t *model,
                                       uint64_t t_ns,
                                       int32_t fingers,
                                       tpp_multifinger_drag_state_t next_state) {
    tpp_multifinger_drag_state_t prev_state = model->multifinger_drag.state;
    memset(&model->multifinger_drag, 0, sizeof(model->multifinger_drag));
    model->multifinger_drag.state = next_state;
    if (!multifinger_drag_owns_contacts(next_state) &&
        model->mode == TPP_MODE_MULTIFINGER_DRAG) {
        model->mode = TPP_MODE_IDLE;
    }
    if (prev_state != next_state &&
        tpp_log_ring_enabled(model->log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_GESTURE)) {
        tpp_log_record_t rec = tpp_log_make_record(
            t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_GESTURE,
            TPP_LOG_MULTIFINGER_DRAG_STATE, TPP_LOG_CONTACT_ID_NONE);
        rec.data.state_change.from_state = map_log_multifinger_drag_state(prev_state);
        rec.data.state_change.to_state = map_log_multifinger_drag_state(next_state);
        rec.data.state_change.fingers = fingers;
        tpp_log_ring_push(model->log, &rec);
    }
}

static bool multifinger_drag_debounce_expired(const tpp_model_t *model, uint64_t now_ns) {
    return tpp_ns_diff_s(now_ns, model->multifinger_drag.debounce.start_ns) >=
           TPP_MODEL_MULTIFINGER_DRAG_LIFT_DEBOUNCE_S;
}

static bool multifinger_drag_wait_release_expired(const tpp_model_t *model, uint64_t now_ns) {
    return model->multifinger_drag_timeout_s <= 0.0 ||
           tpp_ns_diff_s(now_ns, model->multifinger_drag.wait_release.wait_start_ns) >=
               model->multifinger_drag_timeout_s;
}

static bool multifinger_drag_wait_resume_expired(const tpp_model_t *model, uint64_t now_ns) {
    return tpp_ns_diff_s(now_ns, model->multifinger_drag.wait_resume.start_ns) >=
           TPP_MODEL_MULTIFINGER_DRAG_CLUTCH_LAND_S;
}

void tpp_model_set_phys_button_held(tpp_model_t *model, bool held) {
    if (!model) return;
    model->phys_button_held = held;
}

/* ============================================================================
 * State machine 1: Per-contact role tracker
 * ============================================================================ */

typedef struct {
    tpp_contact_t contact;
    tpp_contact_role_t role;
    double birth_y_mm;
    double entry_vy_mm_s;
} tpp_tracked_contact_t;

static int find_slot(const tpp_contact_tracker_t *tracker, int32_t id) {
    for (int i = 0; i < tracker->count; i++) {
        if (tracker->slots[i].id == id) return i;
    }
    return -1;
}

static tpp_contact_role_t prev_role_for(const tpp_contact_tracker_t *tracker, int32_t id) {
    int idx = find_slot(tracker, id);
    return (idx >= 0) ? tracker->slots[idx].role : TPP_ROLE_ABSENT;
}

static bool contact_is_hovering(uint32_t state) {
    return state == TPP_CONTACT_START_IN_RANGE || state == TPP_CONTACT_HOVER;
}

static double sanitize_contact_size(const tpp_contact_t *contact) {
    if ((contact->flags & TPP_CONTACT_HAS_SIZE) == 0U) return 0.0;
    return (isfinite(contact->size) && contact->size > 0.0) ? contact->size : 0.0;
}

uint32_t tpp_model_classify_palm_metrics(const tpp_palm_params_t *palm,
                                         uint32_t flags,
                                         double size,
                                         double major_mm,
                                         double pressure) {
    if (!palm) return 0U;
    if ((flags & TPP_CONTACT_FW_PALM) != 0U) return TPP_LOG_PALM_REASON_FW_PALM;
    if ((flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) {
        if (palm->max_major_mm > 0.0 && isfinite(major_mm) && major_mm >= palm->max_major_mm) {
            return TPP_LOG_PALM_REASON_ELLIPSE;
        }
    } else if ((flags & TPP_CONTACT_HAS_SIZE) != 0U) {
        if (palm->max_size > 0.0 && isfinite(size) && size > palm->max_size) {
            return TPP_LOG_PALM_REASON_SIZE;
        }
    }
    if ((flags & TPP_CONTACT_HAS_PRESSURE) != 0U) {
        if (palm->min_pressure > 0.0 && isfinite(pressure) && pressure < palm->min_pressure) {
            return TPP_LOG_PALM_REASON_PRESSURE;
        }
    }
    return 0U;
}

static bool is_contact_palm_locked(const tpp_contact_tracker_t *tracker,
                                   const tpp_palm_params_t *palm,
                                   const tpp_contact_t *contact) {
    if (prev_role_for(tracker, contact->id) == TPP_ROLE_PALM_LOCKED) return true;
    return tpp_model_classify_palm_metrics(palm, contact->flags, contact->size,
                                           contact->major_mm, contact->pressure) != 0U;
}

static bool is_in_side_palm_margin(const tpp_pad_geometry_t *geom,
                                   const tpp_palm_params_t *palm,
                                   const tpp_contact_t *contact) {
    if (geom->width_mm <= 0.0 || palm->edge_x_mm <= 0.0) return false;
    return (contact->x_mm < palm->edge_x_mm ||
            contact->x_mm > geom->width_mm - palm->edge_x_mm);
}

static double edge_scroll_width_mm(const tpp_pad_geometry_t *geom) {
    if (geom->width_mm <= 0.0) return 0.0;
    double max_w = geom->width_mm * TPP_MODEL_EDGE_SCROLL_MAX_RATIO;
    return (TPP_MODEL_EDGE_SCROLL_WIDTH_MM < max_w) ? TPP_MODEL_EDGE_SCROLL_WIDTH_MM : max_w;
}

static bool is_in_right_edge_scroll_zone(const tpp_pad_geometry_t *geom,
                                         const tpp_contact_t *contact) {
    double edge_w = edge_scroll_width_mm(geom);
    return (edge_w > 0.0) && (contact->x_mm >= geom->width_mm - edge_w);
}

static double edge_distance_mm(const tpp_pad_geometry_t *geom, const tpp_contact_t *contact) {
    double min_dist_mm = 1e9;
    if (geom->width_mm > 0.0) {
        if (contact->x_mm < min_dist_mm) min_dist_mm = contact->x_mm;
        if (geom->width_mm - contact->x_mm < min_dist_mm) {
            min_dist_mm = geom->width_mm - contact->x_mm;
        }
    }
    if (geom->height_mm > 0.0) {
        if (contact->y_mm < min_dist_mm) min_dist_mm = contact->y_mm;
        if (geom->height_mm - contact->y_mm < min_dist_mm) {
            min_dist_mm = geom->height_mm - contact->y_mm;
        }
    }
    return min_dist_mm;
}

static bool is_in_top_or_side_bezel(const tpp_pad_geometry_t *geom,
                                    const tpp_scroll_params_t *scroll_params,
                                    const tpp_contact_t *contact) {
    if (geom->height_mm > 0.0 && scroll_params->bezel_top_mm > 0.0) {
        if ((geom->height_mm - contact->y_mm) <= scroll_params->bezel_top_mm) return true;
    }
    if (geom->width_mm > 0.0 && scroll_params->bezel_side_mm > 0.0) {
        if (contact->x_mm <= scroll_params->bezel_side_mm ||
            (geom->width_mm - contact->x_mm) <= scroll_params->bezel_side_mm) {
            return true;
        }
    }
    return false;
}

static bool role_is_routing_eligible(tpp_contact_role_t role) {
    switch (role) {
    case TPP_ROLE_ACTIVE:
    case TPP_ROLE_TWO_FINGER_LOCKED_OUT:
    case TPP_ROLE_EDGE_SCROLL:
        return true;
    case TPP_ROLE_ABSENT:
    case TPP_ROLE_PRE_TOUCH:
    case TPP_ROLE_PALM_EDGE:
    case TPP_ROLE_PALM_LOCKED:
    case TPP_ROLE_THUMB:
        return false;
    }
    return false;
}

static bool role_is_tap_eligible(tpp_contact_role_t role) {
    switch (role) {
    case TPP_ROLE_ACTIVE:
    case TPP_ROLE_TWO_FINGER_LOCKED_OUT:
        return true;
    case TPP_ROLE_ABSENT:
    case TPP_ROLE_PRE_TOUCH:
    case TPP_ROLE_PALM_EDGE:
    case TPP_ROLE_PALM_LOCKED:
    case TPP_ROLE_THUMB:
    case TPP_ROLE_EDGE_SCROLL:
        return false;
    }
    return false;
}

static bool role_is_not_palm_locked(tpp_contact_role_t role) {
    switch (role) {
    case TPP_ROLE_PALM_LOCKED:
        return false;
    case TPP_ROLE_ABSENT:
    case TPP_ROLE_PRE_TOUCH:
    case TPP_ROLE_PALM_EDGE:
    case TPP_ROLE_THUMB:
    case TPP_ROLE_EDGE_SCROLL:
    case TPP_ROLE_ACTIVE:
    case TPP_ROLE_TWO_FINGER_LOCKED_OUT:
        return true;
    }
    return false;
}

typedef struct {
    tpp_contact_t contact;
    int prev_i;
    tpp_contact_role_t prev_role;
    bool first_touch;
    double touch_x_mm;
    double touch_y_mm;
    bool palm_locked;
    uint32_t palm_reason;
    bool in_side_margin;
    bool in_bottom_strip;
    bool in_right_scroll;
} tpp_touch_gather_t;

static void contact_axis_smoother_reset(tpp_contact_axis_smoother_t *axis, double raw_mm) {
    axis->pos_mm = raw_mm;
    axis->vel_mm_s = 0.0;
    axis->prev_raw_mm = raw_mm;
    axis->stationary_s = 0.0;
}

static void contact_smoother_reset(tpp_contact_smoother_t *smoother,
                                   uint64_t hw_t_ns,
                                   tpp_vec2_t raw_pos) {
    smoother->initialized = true;
    smoother->has_speed = false;
    smoother->prev_hw_ns = hw_t_ns;
    smoother->speed_ema_mm_s = 0.0;
    contact_axis_smoother_reset(&smoother->x, raw_pos.x);
    contact_axis_smoother_reset(&smoother->y, raw_pos.y);
}

/* Advance one axis using its rounding interval [raw - 0.5 * step_mm, raw + 0.5 * step_mm].
 * Outside the interval, a critically damped constant-velocity ZOH observer pulls pos_mm and
 * vel_mm_s toward the violated bound. Inside the interval, pos_mm advances monotonically and
 * brakes exponentially at the far bound so stops settle without rebound.
 */
static double contact_axis_smoother_step(tpp_contact_axis_smoother_t *axis,
                                         double raw_mm,
                                         double step_mm,
                                         double dt_s,
                                         double cutoff_hz) {
    if (fabs(raw_mm - axis->prev_raw_mm) > 1e-9) {
        axis->stationary_s = 0.0;
    } else {
        axis->stationary_s += dt_s;
    }

    if (axis->stationary_s * fabs(axis->vel_mm_s) > TPP_MODEL_SMOOTH_STILL_WAIT_RATIO * step_mm) {
        axis->vel_mm_s *= exp(-dt_s / TPP_MODEL_SMOOTH_V_DECAY_TAU_S);
    }

    double box_half_mm = TPP_MODEL_SMOOTH_HALF_BOX_STEPS * step_mm;
    double box_lo_mm = raw_mm - box_half_mm;
    double box_hi_mm = raw_mm + box_half_mm;

    if (axis->pos_mm < box_lo_mm || axis->pos_mm > box_hi_mm) {
        bool below_box = (axis->pos_mm < box_lo_mm);
        double wall_mm = below_box ? box_lo_mm : box_hi_mm;
        double omega_rad_s = TPP_TWO_PI * cutoff_hz;
        double omega_dt = omega_rad_s * dt_s;
        double decay = exp(-omega_dt);
        double err_mm = axis->pos_mm - wall_mm;
        double vel_mm_s = axis->vel_mm_s;

        /* Exact ZOH step for critically damped CV observer: de/dt = -2*w*e + v, dv/dt = -w^2*e. */
        axis->pos_mm = wall_mm + decay * ((1.0 - omega_dt) * err_mm + dt_s * vel_mm_s);
        axis->vel_mm_s =
            decay * (-(omega_rad_s * omega_dt) * err_mm + (1.0 + omega_dt) * vel_mm_s);

        double clamp_lo_mm = below_box ? (raw_mm - step_mm) : box_lo_mm;
        double clamp_hi_mm = below_box ? box_hi_mm : (raw_mm + step_mm);
        axis->pos_mm = clamp_d(axis->pos_mm, clamp_lo_mm, clamp_hi_mm);
    } else if (axis->vel_mm_s != 0.0) {
        bool moving_pos = (axis->vel_mm_s > 0.0);
        double wall_mm = moving_pos ? box_hi_mm : box_lo_mm;
        double dir = moving_pos ? 1.0 : -1.0;
        double headroom_mm = dir * (wall_mm - axis->pos_mm);
        double travel_mm = fabs(axis->vel_mm_s) * dt_s;

        if (travel_mm >= headroom_mm) {
            if (headroom_mm <= TPP_MODEL_SMOOTH_WALL_EPS_MM) {
                axis->pos_mm = wall_mm;
            } else {
                axis->pos_mm = wall_mm - dir * headroom_mm * exp(-travel_mm / headroom_mm);
            }
            axis->vel_mm_s *= exp(-dt_s / (TPP_MODEL_SMOOTH_WALL_BRAKE_RATIO *
                                           TPP_MODEL_SMOOTH_V_DECAY_TAU_S));
        } else {
            axis->pos_mm += axis->vel_mm_s * dt_s;
        }
    }

    if (fabs(axis->vel_mm_s) <= TPP_MODEL_SMOOTH_STOP_VEL_MM_S &&
        axis->stationary_s > TPP_MODEL_SMOOTH_STOP_HOLD_S) {
        axis->vel_mm_s = 0.0;
    }

    axis->prev_raw_mm = raw_mm;
    return axis->pos_mm;
}

/* Share the 2D speed EMA cutoff across X and Y so diagonal motion stays phase-locked. */
static tpp_vec2_t contact_smoother_step(const tpp_pad_geometry_t *geom,
                                        const tpp_smooth_params_t *smooth,
                                        tpp_contact_smoother_t *smoother,
                                        uint64_t hw_t_ns,
                                        tpp_vec2_t raw_pos) {
    bool smooth_x = (smooth->min_cutoff_hz > 0.0 && geom->x_step_mm > smooth->min_step_mm);
    bool smooth_y = (smooth->min_cutoff_hz > 0.0 && geom->y_step_mm > smooth->min_step_mm);
    if ((!smooth_x && !smooth_y) || !smoother->initialized) {
        contact_smoother_reset(smoother, hw_t_ns, raw_pos);
        return raw_pos;
    }

    double dt_s = tpp_ns_diff_s(hw_t_ns, smoother->prev_hw_ns);
    if (dt_s < TPP_MODEL_MIN_DT_S) {
        tpp_vec2_t held = {
            smooth_x ? smoother->x.pos_mm : raw_pos.x,
            smooth_y ? smoother->y.pos_mm : raw_pos.y
        };
        return held;
    }
    if (dt_s > TPP_MODEL_MAX_DT_S) {
        contact_smoother_reset(smoother, hw_t_ns, raw_pos);
        return raw_pos;
    }

    double inst_speed_mm_s =
        hypot(raw_pos.x - smoother->x.prev_raw_mm, raw_pos.y - smoother->y.prev_raw_mm) / dt_s;
    update_speed_ema(&smoother->has_speed, &smoother->speed_ema_mm_s,
                     inst_speed_mm_s, dt_s, TPP_MODEL_SMOOTH_SPEED_EMA_S);
    double cutoff_hz = smooth->min_cutoff_hz + smooth->cutoff_slope * smoother->speed_ema_mm_s;

    tpp_vec2_t out = raw_pos;
    if (smooth_x) {
        out.x = contact_axis_smoother_step(&smoother->x, raw_pos.x, geom->x_step_mm,
                                           dt_s, cutoff_hz);
    } else {
        contact_axis_smoother_reset(&smoother->x, raw_pos.x);
    }
    if (smooth_y) {
        out.y = contact_axis_smoother_step(&smoother->y, raw_pos.y, geom->y_step_mm,
                                           dt_s, cutoff_hz);
    } else {
        contact_axis_smoother_reset(&smoother->y, raw_pos.y);
    }
    smoother->prev_hw_ns = hw_t_ns;
    return out;
}

static bool consume_pre_logged_palm(int32_t *ids, int *n_ids, int32_t contact_id) {
    if (!ids || !n_ids || *n_ids <= 0) return false;
    for (int i = 0; i < *n_ids; i++) {
        if (ids[i] == contact_id) {
            for (int j = i + 1; j < *n_ids; j++) {
                ids[j - 1] = ids[j];
            }
            (*n_ids)--;
            return true;
        }
    }
    return false;
}

static void contact_tracker_update(const tpp_pad_geometry_t *geom,
                                   const tpp_palm_params_t *palm,
                                   const tpp_smooth_params_t *smooth,
                                   tpp_scroll_method_t scroll_method,
                                   bool bottom_button_areas,
                                   bool scroll_active,
                                   bool allow_new_resting_thumb,
                                   tpp_contact_tracker_t *tracker,
                                   uint64_t t_ns,
                                   uint64_t hw_t_ns,
                                   const tpp_contact_t *contacts,
                                   int n_contacts,
                                   tpp_log_ring_t *log,
                                   int32_t *pre_logged_palm_ids,
                                   int *n_pre_logged_palm_ids,
                                   tpp_tracked_contact_t *eligible_out,
                                   int *n_eligible_out) {
    double strip_h = tpp_bottom_strip_height_mm(geom->height_mm);
    double upper_threshold_mm = strip_h + TPP_MODEL_THUMB_UPPER_CLEARANCE_MM;
    double edge_scroll_w = edge_scroll_width_mm(geom);
    bool edge_scroll_enabled = (scroll_method == TPP_SCROLL_EDGE);

    /* Pass 1 (gather): resolve prior slot, touchdown origin, and zone flags once per contact. */
    tpp_touch_gather_t touch_ctx[TPP_MAX_CONTACTS];
    int n_touch = 0;
    for (int i = 0; i < n_contacts && n_touch < TPP_MAX_CONTACTS; i++) {
        if (!tpp_contact_is_valid_touch(&contacts[i])) {
            continue;
        }
        tpp_touch_gather_t *ctx = &touch_ctx[n_touch++];
        ctx->contact = contacts[i];
        ctx->contact.size = sanitize_contact_size(&contacts[i]);
        ctx->prev_i = find_slot(tracker, ctx->contact.id);
        ctx->prev_role = (ctx->prev_i >= 0) ? tracker->slots[ctx->prev_i].role : TPP_ROLE_ABSENT;
        ctx->first_touch =
            (ctx->prev_role == TPP_ROLE_ABSENT || ctx->prev_role == TPP_ROLE_PRE_TOUCH);
        ctx->touch_x_mm =
            ctx->first_touch ? ctx->contact.x_mm : tracker->slots[ctx->prev_i].touch_x_mm;
        ctx->touch_y_mm =
            ctx->first_touch ? ctx->contact.y_mm : tracker->slots[ctx->prev_i].touch_y_mm;
        ctx->palm_reason = tpp_model_classify_palm_metrics(palm, ctx->contact.flags,
                                                           ctx->contact.size,
                                                           ctx->contact.major_mm,
                                                           ctx->contact.pressure);
        ctx->palm_locked = (ctx->prev_role == TPP_ROLE_PALM_LOCKED) || (ctx->palm_reason != 0U);
        ctx->in_side_margin = is_in_side_palm_margin(geom, palm, &ctx->contact);
        ctx->in_bottom_strip = (strip_h > 0.0 && ctx->contact.y_mm <= strip_h);
        ctx->in_right_scroll = edge_scroll_enabled &&
                               !ctx->in_bottom_strip &&
                               is_in_right_edge_scroll_zone(geom, &ctx->contact);
    }

    /* Pass 2 (classify): determine upper active fingers, resting thumbs, and paired touches. */
    bool has_upper_contact = false;
    if (strip_h > 0.0) {
        for (int a = 0; a < n_touch; a++) {
            const tpp_touch_gather_t *ctx = &touch_ctx[a];
            if (ctx->palm_locked) continue;
            if (!ctx->in_right_scroll && ctx->in_side_margin &&
                (ctx->first_touch || ctx->prev_role == TPP_ROLE_PALM_EDGE)) {
                continue;
            }
            if (ctx->contact.y_mm > upper_threshold_mm) {
                has_upper_contact = true;
                break;
            }
        }
    }

    uint32_t thumb_reasons[TPP_MAX_CONTACTS];
    memset(thumb_reasons, 0, sizeof(thumb_reasons));
    if (strip_h > 0.0) {
        for (int a = 0; a < n_touch; a++) {
            const tpp_touch_gather_t *ctx = &touch_ctx[a];
            if (ctx->palm_locked || !ctx->in_bottom_strip) continue;
            if (ctx->prev_role == TPP_ROLE_TWO_FINGER_LOCKED_OUT) continue;
            if (ctx->touch_y_mm > strip_h) continue;
            bool softbutton_thumb =
                bottom_button_areas &&
                ((allow_new_resting_thumb && ctx->first_touch) || ctx->prev_role == TPP_ROLE_THUMB);
            double from_touch = hypot(ctx->contact.x_mm - ctx->touch_x_mm,
                                      ctx->contact.y_mm - ctx->touch_y_mm);
            bool resting_thumb = (from_touch <= TPP_MODEL_THUMB_MAX_MOVE_MM) &&
                                 ((allow_new_resting_thumb && has_upper_contact) ||
                                  ctx->prev_role == TPP_ROLE_THUMB);
            if (softbutton_thumb) {
                thumb_reasons[a] = TPP_LOG_PALM_REASON_THUMB_SOFTBUTTON;
            } else if (resting_thumb) {
                thumb_reasons[a] = TPP_LOG_PALM_REASON_THUMB_RESTING;
            }
        }
    }

    bool paired[TPP_MAX_CONTACTS];
    memset(paired, 0, sizeof(paired));
    if (palm->pair_exempt_mm > 0.0 && n_touch >= 2) {
        for (int a = 0; a < n_touch; a++) {
            if (thumb_reasons[a] != 0U || touch_ctx[a].palm_locked) continue;
            for (int b = a + 1; b < n_touch; b++) {
                if (thumb_reasons[b] != 0U || touch_ctx[b].palm_locked) continue;
                if (hypot(touch_ctx[a].contact.x_mm - touch_ctx[b].contact.x_mm,
                          touch_ctx[a].contact.y_mm - touch_ctx[b].contact.y_mm) <=
                    palm->pair_exempt_mm) {
                    paired[a] = true;
                    paired[b] = true;
                }
            }
        }
    }

    /* Pass 3 (transition): step each contact role via an exhaustive switch on prev_role. */
    tpp_contact_tracker_t next;
    memset(&next, 0, sizeof(next));
    int n_eligible = 0;

    /* Record touching contacts first so hover contacts cannot crowd them out. */
    for (int touch_i = 0; touch_i < n_touch && next.count < TPP_MAX_CONTACTS; touch_i++) {
        const tpp_touch_gather_t *ctx = &touch_ctx[touch_i];

        tpp_contact_slot_t slot;
        memset(&slot, 0, sizeof(slot));
        slot.id = ctx->contact.id;
        slot.birth_y_mm =
            (ctx->prev_i >= 0) ? tracker->slots[ctx->prev_i].birth_y_mm : ctx->contact.y_mm;
        slot.birth_hw_ns =
            (ctx->prev_i >= 0) ? tracker->slots[ctx->prev_i].birth_hw_ns : hw_t_ns;
        slot.touch_x_mm = ctx->touch_x_mm;
        slot.touch_y_mm = ctx->touch_y_mm;
        slot.entry_vy_mm_s =
            (ctx->prev_i >= 0) ? tracker->slots[ctx->prev_i].entry_vy_mm_s : 0.0;

        tpp_vec2_t raw_pos = { ctx->contact.x_mm, ctx->contact.y_mm };
        tpp_vec2_t smoothed_pos = raw_pos;
        if (ctx->first_touch || ctx->prev_i < 0 ||
            !tracker->slots[ctx->prev_i].smoother.initialized) {
            contact_smoother_reset(&slot.smoother, hw_t_ns, raw_pos);
        } else {
            slot.smoother = tracker->slots[ctx->prev_i].smoother;
            smoothed_pos = contact_smoother_step(geom, smooth, &slot.smoother, hw_t_ns, raw_pos);
        }

        if (ctx->first_touch) {
            double since_birth_s = tpp_ns_diff_s(hw_t_ns, slot.birth_hw_ns);
            slot.entry_vy_mm_s = (since_birth_s >= TPP_MODEL_MIN_ENTRY_VY_DT_S)
                ? ((ctx->contact.y_mm - slot.birth_y_mm) / since_birth_s)
                : 0.0;
        }

        if (ctx->palm_locked) {
            slot.role = TPP_ROLE_PALM_LOCKED;
        } else {
            switch (ctx->prev_role) {
            case TPP_ROLE_PALM_LOCKED:
                slot.role = TPP_ROLE_PALM_LOCKED;
                break;

            case TPP_ROLE_TWO_FINGER_LOCKED_OUT:
                slot.role = TPP_ROLE_TWO_FINGER_LOCKED_OUT;
                break;

            case TPP_ROLE_ABSENT:
            case TPP_ROLE_PRE_TOUCH:
            case TPP_ROLE_PALM_EDGE:
                if (thumb_reasons[touch_i] != 0U) {
                    slot.role = TPP_ROLE_THUMB;
                } else if (!paired[touch_i] && ctx->in_right_scroll) {
                    slot.role = TPP_ROLE_EDGE_SCROLL;
                } else if (!paired[touch_i] && ctx->in_side_margin) {
                    slot.role = TPP_ROLE_PALM_EDGE;
                } else {
                    slot.role = TPP_ROLE_ACTIVE;
                }
                break;

            case TPP_ROLE_THUMB:
                slot.role = (thumb_reasons[touch_i] != 0U) ? TPP_ROLE_THUMB : TPP_ROLE_ACTIVE;
                break;

            case TPP_ROLE_EDGE_SCROLL:
                if (!edge_scroll_enabled) {
                    slot.role = TPP_ROLE_ACTIVE;
                } else if (!scroll_active &&
                           ctx->contact.x_mm <
                               geom->width_mm - edge_scroll_w - TPP_MODEL_EDGE_SCROLL_ESCAPE_MM) {
                    slot.role = TPP_ROLE_ACTIVE;
                } else {
                    slot.role = TPP_ROLE_EDGE_SCROLL;
                }
                break;

            case TPP_ROLE_ACTIVE:
                slot.role = (thumb_reasons[touch_i] != 0U) ? TPP_ROLE_THUMB : TPP_ROLE_ACTIVE;
                break;
            }
        }

        if (slot.role == TPP_ROLE_PALM_LOCKED && ctx->prev_role != TPP_ROLE_PALM_LOCKED) {
            bool already_logged =
                consume_pre_logged_palm(pre_logged_palm_ids, n_pre_logged_palm_ids, slot.id);
            if (!already_logged &&
                tpp_log_ring_enabled(log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS)) {
                tpp_log_record_t rec = tpp_log_make_record(
                    t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS, TPP_LOG_PALM_LOCKED, slot.id);
                rec.data.palm.x_mm = ctx->contact.x_mm;
                rec.data.palm.y_mm = ctx->contact.y_mm;
                rec.data.palm.major_mm = (ctx->palm_reason == TPP_LOG_PALM_REASON_SIZE)
                    ? ctx->contact.size : ctx->contact.major_mm;
                rec.data.palm.pressure = ctx->contact.pressure;
                rec.data.palm.flags = ctx->contact.flags;
                rec.data.palm.reason = (uint16_t)ctx->palm_reason;
                rec.data.palm.from_async_telemetry = false;
                tpp_log_ring_push(log, &rec);
            }
        } else if (slot.role == TPP_ROLE_PALM_EDGE && ctx->prev_role != TPP_ROLE_PALM_EDGE) {
            if (tpp_log_ring_enabled(log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS)) {
                tpp_log_record_t rec = tpp_log_make_record(
                    t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS, TPP_LOG_PALM_LOCKED, slot.id);
                rec.data.palm.x_mm = ctx->contact.x_mm;
                rec.data.palm.y_mm = ctx->contact.y_mm;
                rec.data.palm.major_mm = ctx->contact.major_mm;
                rec.data.palm.pressure = ctx->contact.pressure;
                rec.data.palm.flags = ctx->contact.flags;
                rec.data.palm.reason = TPP_LOG_PALM_REASON_EDGE;
                rec.data.palm.from_async_telemetry = false;
                tpp_log_ring_push(log, &rec);
            }
        } else if (slot.role == TPP_ROLE_THUMB && ctx->prev_role != TPP_ROLE_THUMB) {
            if (tpp_log_ring_enabled(log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS)) {
                tpp_log_record_t rec = tpp_log_make_record(
                    t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS,
                    TPP_LOG_THUMB_SUPPRESSED, slot.id);
                rec.data.palm.x_mm = ctx->contact.x_mm;
                rec.data.palm.y_mm = ctx->contact.y_mm;
                rec.data.palm.flags = ctx->contact.flags;
                rec.data.palm.reason = (uint16_t)thumb_reasons[touch_i];
                tpp_log_ring_push(log, &rec);
            }
        } else if (slot.role == TPP_ROLE_ACTIVE &&
                   (ctx->prev_role == TPP_ROLE_PALM_EDGE || ctx->prev_role == TPP_ROLE_THUMB)) {
            if (tpp_log_ring_enabled(log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS)) {
                tpp_log_record_t rec = tpp_log_make_record(
                    t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS,
                    TPP_LOG_CONTACT_PROMOTED, slot.id);
                rec.data.contact_promoted.x_mm = ctx->contact.x_mm;
                rec.data.contact_promoted.y_mm = ctx->contact.y_mm;
                rec.data.contact_promoted.reason = (ctx->prev_role == TPP_ROLE_THUMB)
                    ? TPP_LOG_PROMOTE_THUMB_CLEARED
                    : (paired[touch_i] ? TPP_LOG_PROMOTE_EDGE_PAIRED : TPP_LOG_PROMOTE_EDGE_ESCAPED);
                rec.data.contact_promoted.flags = ctx->contact.flags;
                tpp_log_ring_push(log, &rec);
            }
        }

        next.slots[next.count++] = slot;

        if (role_is_routing_eligible(slot.role)) {
            eligible_out[n_eligible].contact = ctx->contact;
            eligible_out[n_eligible].contact.x_mm = smoothed_pos.x;
            eligible_out[n_eligible].contact.y_mm = smoothed_pos.y;
            eligible_out[n_eligible].role = slot.role;
            eligible_out[n_eligible].birth_y_mm = slot.birth_y_mm;
            eligible_out[n_eligible].entry_vy_mm_s = slot.entry_vy_mm_s;
            n_eligible++;
        }
    }

    for (int i = 0; i < n_contacts && next.count < TPP_MAX_CONTACTS; i++) {
        const tpp_contact_t *contact = &contacts[i];
        if (!contact_is_hovering(contact->state) || !tpp_contact_coords_valid(contact)) continue;

        int prev_i = find_slot(tracker, contact->id);
        tpp_contact_role_t prev_role = (prev_i >= 0) ? tracker->slots[prev_i].role : TPP_ROLE_ABSENT;

        tpp_contact_slot_t slot;
        memset(&slot, 0, sizeof(slot));
        slot.id = contact->id;
        slot.birth_y_mm = (prev_i >= 0) ? tracker->slots[prev_i].birth_y_mm : contact->y_mm;
        slot.birth_hw_ns = (prev_i >= 0) ? tracker->slots[prev_i].birth_hw_ns : hw_t_ns;
        slot.touch_x_mm = (prev_i >= 0) ? tracker->slots[prev_i].touch_x_mm : contact->x_mm;
        slot.touch_y_mm = (prev_i >= 0) ? tracker->slots[prev_i].touch_y_mm : contact->y_mm;
        slot.entry_vy_mm_s = (prev_i >= 0) ? tracker->slots[prev_i].entry_vy_mm_s : 0.0;

        /* Keep palm lock, two-finger lockout, and resting-thumb lock across brief hover bounces. */
        if (prev_role == TPP_ROLE_PALM_LOCKED ||
            prev_role == TPP_ROLE_TWO_FINGER_LOCKED_OUT ||
            prev_role == TPP_ROLE_THUMB) {
            slot.role = prev_role;
        } else {
            slot.role = TPP_ROLE_PRE_TOUCH;
        }
        next.slots[next.count++] = slot;
    }

    *tracker = next;
    *n_eligible_out = n_eligible;
}

static void contact_tracker_mark_two_finger_lockout(tpp_contact_tracker_t *tracker,
                                                    int32_t id0,
                                                    int32_t id1) {
    for (int i = 0; i < tracker->count; i++) {
        if ((tracker->slots[i].id == id0 || tracker->slots[i].id == id1) &&
            tracker->slots[i].role == TPP_ROLE_ACTIVE) {
            tracker->slots[i].role = TPP_ROLE_TWO_FINGER_LOCKED_OUT;
        }
    }
}

static void contact_tracker_clear_two_finger_lockout(tpp_contact_tracker_t *tracker,
                                                     tpp_tracked_contact_t *eligible,
                                                     int n_eligible) {
    for (int i = 0; i < tracker->count; i++) {
        if (tracker->slots[i].role == TPP_ROLE_TWO_FINGER_LOCKED_OUT) {
            tracker->slots[i].role = TPP_ROLE_ACTIVE;
        }
    }
    for (int i = 0; i < n_eligible; i++) {
        if (eligible[i].role == TPP_ROLE_TWO_FINGER_LOCKED_OUT) {
            eligible[i].role = TPP_ROLE_ACTIVE;
        }
    }
}

static bool has_second_finger_landing(const tpp_pad_geometry_t *geom,
                                      const tpp_palm_params_t *palm,
                                      bool bottom_button_areas,
                                      const tpp_contact_tracker_t *tracker,
                                      const tpp_contact_t *primary,
                                      const tpp_contact_t *contacts,
                                      int n_contacts) {
    double strip_h = tpp_bottom_strip_height_mm(geom->height_mm);
    for (int i = 0; i < n_contacts; i++) {
        if (contacts[i].id == primary->id) continue;
        if (!contact_is_hovering(contacts[i].state)) continue;
        if (!tpp_contact_coords_valid(&contacts[i])) continue;
        if (is_contact_palm_locked(tracker, palm, &contacts[i])) continue;
        if (prev_role_for(tracker, contacts[i].id) == TPP_ROLE_THUMB) continue;
        if (strip_h > 0.0 &&
            contacts[i].y_mm <= strip_h &&
            (bottom_button_areas ||
             primary->y_mm > strip_h + TPP_MODEL_THUMB_UPPER_CLEARANCE_MM)) {
            continue;
        }
        double span = hypot(contacts[i].x_mm - primary->x_mm, contacts[i].y_mm - primary->y_mm);
        if (palm->scroll_max_span_mm > 0.0 && span > palm->scroll_max_span_mm) continue;
        if (is_in_side_palm_margin(geom, palm, &contacts[i]) &&
            !(palm->pair_exempt_mm > 0.0 && span <= palm->pair_exempt_mm)) {
            continue;
        }
        return true;
    }
    return false;
}

/* ============================================================================
 * State machine 2: Mode router
 * ============================================================================ */

static void drop_unpaired_edge_scroll(tpp_tracked_contact_t *eligible, int *n_eligible) {
    if (*n_eligible < 2) return;
    bool has_non_edge = false;
    bool has_edge = false;
    for (int i = 0; i < *n_eligible; i++) {
        if (eligible[i].role == TPP_ROLE_EDGE_SCROLL) has_edge = true;
        else has_non_edge = true;
    }
    if (!has_edge || !has_non_edge) return;
    int kept = 0;
    for (int i = 0; i < *n_eligible; i++) {
        if (eligible[i].role != TPP_ROLE_EDGE_SCROLL) {
            eligible[kept++] = eligible[i];
        }
    }
    *n_eligible = kept;
}

static tpp_mode_t route_mode(const tpp_pad_geometry_t *geom,
                             const tpp_palm_params_t *palm,
                             const tpp_pinch_params_t *pinch_params,
                             tpp_scroll_method_t scroll_method,
                             bool pinch_enabled,
                             bool pinch_active,
                             tpp_multifinger_drag_state_t multifinger_drag_state,
                             tpp_log_ring_t *log,
                             uint64_t t_ns,
                             tpp_tracked_contact_t *eligible,
                             int *n_eligible) {
    if (multifinger_drag_owns_contacts(multifinger_drag_state)) {
        return TPP_MODE_MULTIFINGER_DRAG;
    }

    /* Drop the edge-closer contact when two touches exceed the active touchdown span limit.
     * Active pinch bypasses the guard so wide zoom-in gestures reaching pad edges never abort.
     */
    if (*n_eligible == 2 && !pinch_active && palm->scroll_max_span_mm > 0.0) {
        double span = hypot(eligible[0].contact.x_mm - eligible[1].contact.x_mm,
                            eligible[0].contact.y_mm - eligible[1].contact.y_mm);
        double max_span = palm->scroll_max_span_mm;
        if (pinch_enabled && pinch_params->max_touchdown_span_mm > max_span) {
            double strip_h = tpp_bottom_strip_height_mm(geom->height_mm);
            bool c0_interior = !is_in_side_palm_margin(geom, palm, &eligible[0].contact) &&
                               !(strip_h > 0.0 && eligible[0].contact.y_mm <= strip_h);
            bool c1_interior = !is_in_side_palm_margin(geom, palm, &eligible[1].contact) &&
                               !(strip_h > 0.0 && eligible[1].contact.y_mm <= strip_h);
            if (c0_interior && c1_interior) {
                max_span = pinch_params->max_touchdown_span_mm;
            }
        }
        if (span > max_span) {
            double edge_dist_0 = edge_distance_mm(geom, &eligible[0].contact);
            double edge_dist_1 = edge_distance_mm(geom, &eligible[1].contact);
            int32_t kept_id = (edge_dist_1 > edge_dist_0)
                ? eligible[1].contact.id : eligible[0].contact.id;
            int32_t dropped_id = (edge_dist_1 > edge_dist_0)
                ? eligible[0].contact.id : eligible[1].contact.id;
            if (tpp_log_ring_enabled(log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS)) {
                tpp_log_record_t rec = tpp_log_make_record(
                    t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_CONTACTS,
                    TPP_LOG_PAIR_SPAN_DROPPED, dropped_id);
                rec.data.pair_span.span_mm = span;
                rec.data.pair_span.max_span_mm = max_span;
                rec.data.pair_span.dropped_contact_id = dropped_id;
                rec.data.pair_span.kept_contact_id = kept_id;
                tpp_log_ring_push(log, &rec);
            }
            if (edge_dist_1 > edge_dist_0) eligible[0] = eligible[1];
            *n_eligible = 1;
        }
    }

    if (*n_eligible == 0) return TPP_MODE_IDLE;
    if (*n_eligible == 1) {
        if (eligible[0].role == TPP_ROLE_TWO_FINGER_LOCKED_OUT) return TPP_MODE_IDLE;
        switch (scroll_method) {
        case TPP_SCROLL_EDGE:
            return (eligible[0].role == TPP_ROLE_EDGE_SCROLL)
                ? TPP_MODE_EDGE_SCROLL : TPP_MODE_POINTER;
        case TPP_SCROLL_TWO_FINGER:
        case TPP_SCROLL_NONE:
            return TPP_MODE_POINTER;
        }
        return TPP_MODE_POINTER;
    }
    if (*n_eligible == 2) {
        if (scroll_method == TPP_SCROLL_TWO_FINGER || pinch_enabled) {
            return TPP_MODE_TWO_FINGER;
        }
        return TPP_MODE_IDLE;
    }
    return TPP_MODE_GESTURE;
}

/* ============================================================================
 * State machine 3: Single-finger pointer
 * ============================================================================ */

static void pointer_track_reset(tpp_pointer_track_t *track, uint64_t hw_t_ns, tpp_vec2_t pos) {
    track->has_speed = false;
    track->speed_ema_mm_s = 0.0;
    track->prev_hw_ns = hw_t_ns;
    track->prev_pos_mm = pos;
    track->anchor_mm = pos;
}

/* Advance deadband, speed EMA, and pointer gain; returns false if dt < MIN_DT_S. */
static bool pointer_track_step(const tpp_pointer_params_t *ptr_params,
                               tpp_accel_profile_t accel_profile,
                               double reversal_cushion_mm,
                               tpp_pointer_track_t *track,
                               uint64_t hw_t_ns,
                               tpp_vec2_t pos,
                               double gain_scale,
                               tpp_model_output_t *out) {
    double dt_s = tpp_ns_diff_s(hw_t_ns, track->prev_hw_ns);
    if (dt_s < TPP_MODEL_MIN_DT_S) {
        /* Keep prev_hw_ns and prev_pos_mm so sub-millisecond bursts accumulate to >= 1 ms. */
        return false;
    }

    if (dt_s > TPP_MODEL_MAX_DT_S) {
        track->has_speed = false;
        track->speed_ema_mm_s = 0.0;
        track->anchor_mm = pos;
    } else {
        double raw_dx = pos.x - track->prev_pos_mm.x;
        double raw_dy = pos.y - track->prev_pos_mm.y;
        double inst_speed_mm_s = hypot(raw_dx, raw_dy) / dt_s;
        tpp_vec2_t step = apply_axis_deadband(pos, &track->anchor_mm, reversal_cushion_mm);
        update_speed_ema(&track->has_speed, &track->speed_ema_mm_s,
                         inst_speed_mm_s, dt_s, ptr_params->speed_ema_s);

        if (step.x != 0.0 || step.y != 0.0) {
            double gain =
                eval_pointer_gain(ptr_params, accel_profile, track->speed_ema_mm_s) * gain_scale;
            out->ptr_dx_pt = step.x * gain;
            out->ptr_dy_pt = -step.y * gain;
        }
    }

    track->prev_hw_ns = hw_t_ns;
    track->prev_pos_mm = pos;
    return true;
}

static void pointer_fsm_reset(tpp_pointer_fsm_t *ptr) {
    ptr->state = TPP_PTR_IDLE;
    ptr->track.has_speed = false;
    ptr->track.speed_ema_mm_s = 0.0;
}

static void pointer_try_unlock(tpp_pointer_fsm_t *ptr,
                               uint64_t hw_t_ns,
                               tpp_vec2_t pos,
                               double holdoff_s,
                               double radius_mm) {
    double since_down_s = tpp_ns_diff_s(hw_t_ns, ptr->touchdown_hw_ns);
    double dist = hypot(pos.x - ptr->track.anchor_mm.x, pos.y - ptr->track.anchor_mm.y);
    if (since_down_s >= holdoff_s && dist >= radius_mm) {
        ptr->state = TPP_PTR_TRACKING;
        ptr->track.anchor_mm = pos;
    }
}

static void pointer_fsm_step(const tpp_pointer_params_t *ptr_params,
                             tpp_accel_profile_t accel_profile,
                             const tpp_effective_deadbands_t *deadband,
                             tpp_pointer_fsm_t *ptr,
                             uint64_t t_ns,
                             uint64_t hw_t_ns,
                             const tpp_contact_t *contact,
                             bool second_landing,
                             tpp_model_output_t *out) {
    tpp_vec2_t pos = { contact->x_mm, contact->y_mm };

    if (ptr->state == TPP_PTR_IDLE || ptr->contact_id != contact->id) {
        ptr->state = TPP_PTR_TOUCHDOWN_LOCKED;
        ptr->contact_id = contact->id;
        ptr->touchdown_hw_ns = hw_t_ns;
        pointer_track_reset(&ptr->track, hw_t_ns, pos);
        ptr->prev_size = contact->size;
        return;
    }

    if (second_landing) {
        ptr->track.anchor_mm = pos;
        ptr->track.prev_hw_ns = hw_t_ns;
        ptr->track.prev_pos_mm = pos;
        ptr->prev_size = contact->size;
        return;
    }

    switch (ptr->state) {
    case TPP_PTR_IDLE:
        return;

    case TPP_PTR_CLICK_LOCKED: {
        double dist = hypot(pos.x - ptr->track.anchor_mm.x, pos.y - ptr->track.anchor_mm.y);
        if (dist >= ptr_params->click_breakout_mm) {
            ptr->state = TPP_PTR_TRACKING;
            ptr->track.anchor_mm = pos;
        }
        break;
    }

    case TPP_PTR_TRACKING: {
        double gain_scale = 1.0;
        if (ptr->button_down && ptr_params->click_ramp_s > 0.0) {
            double ramp_t = tpp_ns_diff_s(t_ns, ptr->click_down_ns);
            if (ramp_t < ptr_params->click_ramp_s) {
                gain_scale = smoothstep(0.0, ptr_params->click_ramp_s, ramp_t);
            }
        }
        if (!pointer_track_step(ptr_params, accel_profile, deadband->reversal_cushion_mm,
                                &ptr->track, hw_t_ns, pos, gain_scale, out)) {
            return;
        }
        ptr->prev_size = contact->size;
        return;
    }

    case TPP_PTR_TOUCHDOWN_LOCKED: {
        double dt_s = tpp_ns_diff_s(hw_t_ns, ptr->track.prev_hw_ns);
        if (dt_s < TPP_MODEL_MIN_DT_S) {
            return;
        }

        if (dt_s > TPP_MODEL_MAX_DT_S) {
            ptr->track.has_speed = false;
            ptr->track.speed_ema_mm_s = 0.0;
            pointer_try_unlock(ptr, hw_t_ns, pos,
                               ptr_params->holdoff_s, deadband->ptr_touchdown_mm);
        } else {
            double raw_dx = pos.x - ptr->track.prev_pos_mm.x;
            double raw_dy = pos.y - ptr->track.prev_pos_mm.y;
            double inst_speed_mm_s = hypot(raw_dx, raw_dy) / dt_s;
            double size_rate = (contact->size > 0.0 && ptr->prev_size > 0.0)
                ? (contact->size - ptr->prev_size) / dt_s : 0.0;

            if (ptr_params->bloom_rate > 0.0 &&
                size_rate > ptr_params->bloom_rate &&
                inst_speed_mm_s < ptr_params->bloom_max_mm_s) {
                ptr->track.anchor_mm = pos;
            } else {
                double speed_span =
                    ptr_params->touchdown_speed_hi_mm_s - ptr_params->touchdown_speed_lo_mm_s;
                double speed_blend = (speed_span > 1e-6)
                    ? clamp_d((inst_speed_mm_s - ptr_params->touchdown_speed_lo_mm_s) / speed_span,
                              0.0, 1.0)
                    : 0.0;
                double touchdown_radius_mm = deadband->ptr_touchdown_mm +
                    speed_blend * (deadband->ptr_touchdown_fast_mm - deadband->ptr_touchdown_mm);
                pointer_try_unlock(ptr, hw_t_ns, pos,
                                   ptr_params->holdoff_s, touchdown_radius_mm);
            }
        }
        break;
    }
    }

    ptr->track.prev_hw_ns = hw_t_ns;
    ptr->track.prev_pos_mm = pos;
    ptr->prev_size = contact->size;
}

/* ============================================================================
 * State machine 4: Scroll and inertial momentum
 * ============================================================================ */

typedef struct {
    bool released;
    tpp_vec2_t raw_vel_mm_s;
} tpp_scroll_release_t;

static bool scroll_state_is_pinch_active(tpp_scroll_state_t state) {
    return state == TPP_SCROLL_ACTIVE_PINCH;
}

static bool scroll_state_is_active(tpp_scroll_state_t state) {
    switch (state) {
    case TPP_SCROLL_ACTIVE_TWO_FINGER:
    case TPP_SCROLL_ACTIVE_EDGE:
        return true;
    case TPP_SCROLL_IDLE:
    case TPP_SCROLL_HOLD_TWO_FINGER_NORMAL:
    case TPP_SCROLL_HOLD_TWO_FINGER_BEZEL:
    case TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY:
    case TPP_SCROLL_HOLD_EDGE:
    case TPP_SCROLL_ACTIVE_PINCH:
    case TPP_SCROLL_MOMENTUM_RAMP:
    case TPP_SCROLL_MOMENTUM_COAST:
        return false;
    }
    return false;
}

static bool scroll_state_is_momentum(tpp_scroll_state_t state) {
    switch (state) {
    case TPP_SCROLL_MOMENTUM_RAMP:
    case TPP_SCROLL_MOMENTUM_COAST:
        return true;
    case TPP_SCROLL_IDLE:
    case TPP_SCROLL_HOLD_TWO_FINGER_NORMAL:
    case TPP_SCROLL_HOLD_TWO_FINGER_BEZEL:
    case TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY:
    case TPP_SCROLL_HOLD_EDGE:
    case TPP_SCROLL_ACTIVE_TWO_FINGER:
    case TPP_SCROLL_ACTIVE_EDGE:
    case TPP_SCROLL_ACTIVE_PINCH:
        return false;
    }
    return false;
}

static void scroll_active_reset_velocity(tpp_scroll_active_t *active) {
    active->has_speed = false;
    active->speed_ema_mm_s = 0.0;
    active->launch_vel_stage1.x = 0.0;
    active->launch_vel_stage1.y = 0.0;
    active->launch_vel_stage2.x = 0.0;
    active->launch_vel_stage2.y = 0.0;
    active->launch_vel_slow.x = 0.0;
    active->launch_vel_slow.y = 0.0;
}

static void scroll_fsm_clear_payload(tpp_scroll_fsm_t *scroll) {
    memset(&scroll->payload, 0, sizeof(scroll->payload));
}

static void scroll_fsm_reset_to_idle(tpp_scroll_fsm_t *scroll) {
    scroll->state = TPP_SCROLL_IDLE;
    scroll_fsm_clear_payload(scroll);
}

static bool find_break_touch_point(tpp_scroll_state_t state,
                                   const tpp_scroll_active_t *active,
                                   double break_min_size,
                                   const tpp_contact_t *contacts,
                                   int n_contacts,
                                   tpp_vec2_t *point_out) {
    if (break_min_size <= 0.0 || !contacts || n_contacts <= 0) return false;

    switch (state) {
    case TPP_SCROLL_ACTIVE_TWO_FINGER: {
        const tpp_contact_t *break_c0 = NULL;
        const tpp_contact_t *break_c1 = NULL;
        for (int i = 0; i < n_contacts; i++) {
            uint32_t st = contacts[i].state;
            if ((st == TPP_CONTACT_TOUCHING || st == TPP_CONTACT_BREAK_TOUCH) &&
                tpp_contact_coords_valid(&contacts[i]) &&
                sanitize_contact_size(&contacts[i]) >= break_min_size) {
                if (contacts[i].id == active->contact_ids[0]) break_c0 = &contacts[i];
                else if (contacts[i].id == active->contact_ids[1]) break_c1 = &contacts[i];
            }
        }
        if (break_c0 && break_c1 &&
            (break_c0->state == TPP_CONTACT_BREAK_TOUCH ||
             break_c1->state == TPP_CONTACT_BREAK_TOUCH)) {
            point_out->x = 0.5 * (break_c0->x_mm + break_c1->x_mm);
            point_out->y = 0.5 * (break_c0->y_mm + break_c1->y_mm);
            return true;
        }
        return false;
    }

    case TPP_SCROLL_ACTIVE_EDGE:
        for (int i = 0; i < n_contacts; i++) {
            if (contacts[i].id == active->contact_ids[0] &&
                contacts[i].state == TPP_CONTACT_BREAK_TOUCH &&
                tpp_contact_coords_valid(&contacts[i]) &&
                sanitize_contact_size(&contacts[i]) >= break_min_size) {
                point_out->x = 0.0;
                point_out->y = contacts[i].y_mm;
                return true;
            }
        }
        return false;

    case TPP_SCROLL_IDLE:
    case TPP_SCROLL_HOLD_TWO_FINGER_NORMAL:
    case TPP_SCROLL_HOLD_TWO_FINGER_BEZEL:
    case TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY:
    case TPP_SCROLL_HOLD_EDGE:
    case TPP_SCROLL_ACTIVE_PINCH:
    case TPP_SCROLL_MOMENTUM_RAMP:
    case TPP_SCROLL_MOMENTUM_COAST:
        return false;
    }
    return false;
}

static void scroll_friction_reset(tpp_scroll_friction_state_t *f, tpp_vec2_t raw_pos) {
    memset(f, 0, sizeof(*f));
    f->initialized = true;
    f->p1_mm = raw_pos;
    f->p2_mm = raw_pos;
    f->prev_out_mm = raw_pos;
}

static void scroll_friction_seed_velocity(tpp_scroll_friction_state_t *f, tpp_vec2_t raw_vel_mm_s) {
    f->v_fast_mm_s = raw_vel_mm_s;
    f->v_slow_mm_s = raw_vel_mm_s;
    if (raw_vel_mm_s.x > 1e-6) f->last_dir_x = 1;
    else if (raw_vel_mm_s.x < -1e-6) f->last_dir_x = -1;
    if (raw_vel_mm_s.y > 1e-6) f->last_dir_y = 1;
    else if (raw_vel_mm_s.y < -1e-6) f->last_dir_y = -1;
}

static bool friction_axis_update_reversal(const tpp_friction_params_t *fp,
                                          double raw_delta,
                                          double raw_pos,
                                          double v_fast,
                                          double *v_slow,
                                          double *rev_accum,
                                          double *p1,
                                          double *p2,
                                          double *ff,
                                          double *bias,
                                          double *prev_out,
                                          int8_t *last_dir) {
    if (fabs(*v_slow) > TPP_MODEL_FRICTION_REV_MIN_V_MM_S && raw_delta * (*v_slow) < 0.0) {
        *rev_accum += fabs(raw_delta);
    } else if (raw_delta * (*v_slow) > 0.0) {
        *rev_accum = fmax(0.0, *rev_accum - fabs(raw_delta));
    }

    if (fp->reversal_snap_mm > 0.0 && *rev_accum >= fp->reversal_snap_mm) {
        double out = *prev_out + raw_delta;
        *p1 = raw_pos;
        *p2 = raw_pos;
        *ff = 0.0;
        *v_slow = v_fast;
        *rev_accum = 0.0;
        *bias = out - raw_pos;
        *prev_out = out;
        if (raw_delta > 0.0) *last_dir = 1;
        else if (raw_delta < 0.0) *last_dir = -1;
        return true;
    }
    return false;
}

static double friction_axis_finish(const tpp_friction_params_t *fp,
                                   double tau_eff,
                                   double dt_s,
                                   double raw_pos,
                                   double raw_delta,
                                   double p2,
                                   double v_slow,
                                   double *ff,
                                   double *bias,
                                   double *prev_out,
                                   int8_t *last_dir) {
    double target_ff = fp->feedforward_gain * (2.0 * tau_eff) * v_slow;
    *ff = zoh_1pole(*ff, target_ff, dt_s, TPP_MODEL_FRICTION_FF_EMA_S);
    double base_out = p2 + *ff;

    if (fabs(v_slow) > TPP_MODEL_FRICTION_LEAD_MIN_V_MM_S) {
        double dir = (v_slow > 0.0) ? 1.0 : -1.0;
        double lead = (base_out - raw_pos) * dir;
        if (lead > fp->max_lead_mm) {
            base_out = raw_pos + dir * fp->max_lead_mm;
            *ff = base_out - p2;
        }
    }

    double out = base_out + *bias;
    double step = out - *prev_out;

    /* No-recoil guard: never emit backward motion on stop or amplify tiny opposite jitters
     * while feedforward decays; absorb the retreat into bias so relative output stays monotonic.
     */
    if (*last_dir > 0) {
        double min_step = fmin(0.0, raw_delta);
        if (step < min_step) {
            double clamped = *prev_out + min_step;
            *bias += clamped - out;
            out = clamped;
        } else if (step > 1e-9) {
            *last_dir = 1;
        } else if (step < -1e-9) {
            *last_dir = -1;
        }
    } else if (*last_dir < 0) {
        double max_step = fmax(0.0, raw_delta);
        if (step > max_step) {
            double clamped = *prev_out + max_step;
            *bias += clamped - out;
            out = clamped;
        } else if (step > 1e-9) {
            *last_dir = 1;
        } else if (step < -1e-9) {
            *last_dir = -1;
        }
    } else {
        if (step > 1e-9) *last_dir = 1;
        else if (step < -1e-9) *last_dir = -1;
    }

    *prev_out = out;
    return out;
}

static tpp_vec2_t scroll_friction_step(const tpp_friction_params_t *fp,
                                       double tau_target_s,
                                       tpp_scroll_friction_state_t *f,
                                       double dt_s,
                                       tpp_vec2_t raw_pos,
                                       tpp_vec2_t raw_delta) {
    if (!f->initialized) {
        scroll_friction_reset(f, raw_pos);
        return raw_pos;
    }

    double v_raw_x = raw_delta.x / dt_s;
    double v_raw_y = raw_delta.y / dt_s;

    f->v_fast_mm_s.x = zoh_1pole(f->v_fast_mm_s.x, v_raw_x, dt_s, TPP_MODEL_FRICTION_V_FAST_EMA_S);
    f->v_fast_mm_s.y = zoh_1pole(f->v_fast_mm_s.y, v_raw_y, dt_s, TPP_MODEL_FRICTION_V_FAST_EMA_S);

    double v_fast_speed = hypot(f->v_fast_mm_s.x, f->v_fast_mm_s.y);
    f->still_s = (v_fast_speed < TPP_MODEL_FRICTION_STILL_SPEED_MM_S) ? (f->still_s + dt_s) : 0.0;
    bool still_released = (f->still_s >= TPP_MODEL_FRICTION_STILL_RELEASE_S);

    double v_slow_tau = still_released ? TPP_MODEL_FRICTION_STILL_V_DECAY_S : fp->velocity_ema_s;
    f->v_slow_mm_s.x = zoh_1pole(f->v_slow_mm_s.x, v_raw_x, dt_s, v_slow_tau);
    f->v_slow_mm_s.y = zoh_1pole(f->v_slow_mm_s.y, v_raw_y, dt_s, v_slow_tau);

    bool snap_x = friction_axis_update_reversal(fp, raw_delta.x, raw_pos.x, f->v_fast_mm_s.x,
                                                &f->v_slow_mm_s.x, &f->rev_accum_mm.x,
                                                &f->p1_mm.x, &f->p2_mm.x, &f->ff_mm.x,
                                                &f->bias_mm.x, &f->prev_out_mm.x, &f->last_dir_x);
    bool snap_y = friction_axis_update_reversal(fp, raw_delta.y, raw_pos.y, f->v_fast_mm_s.y,
                                                &f->v_slow_mm_s.y, &f->rev_accum_mm.y,
                                                &f->p1_mm.y, &f->p2_mm.y, &f->ff_mm.y,
                                                &f->bias_mm.y, &f->prev_out_mm.y, &f->last_dir_y);

    double tau_s = still_released ? fmin(tau_target_s, TPP_MODEL_FRICTION_STILL_TAU_S) : tau_target_s;
    double tau_eff = fmax(TPP_MODEL_FRICTION_TAU_MIN_S, tau_s);

    /* Any snapped axis already has p1 == p2 == raw_pos, so zoh_2pole_vec2 leaves it unchanged. */
    zoh_2pole_vec2(&f->p1_mm, &f->p2_mm, raw_pos, dt_s, tau_eff);

    tpp_vec2_t out;
    out.x = snap_x
        ? f->prev_out_mm.x
        : friction_axis_finish(fp, tau_eff, dt_s, raw_pos.x, raw_delta.x, f->p2_mm.x,
                               f->v_slow_mm_s.x, &f->ff_mm.x, &f->bias_mm.x,
                               &f->prev_out_mm.x, &f->last_dir_x);
    out.y = snap_y
        ? f->prev_out_mm.y
        : friction_axis_finish(fp, tau_eff, dt_s, raw_pos.y, raw_delta.y, f->p2_mm.y,
                               f->v_slow_mm_s.y, &f->ff_mm.y, &f->bias_mm.y,
                               &f->prev_out_mm.y, &f->last_dir_y);
    return out;
}

static tpp_scroll_release_t scroll_fsm_exit(const tpp_scroll_params_t *scroll_params,
                                            const tpp_friction_params_t *friction_params,
                                            const tpp_momentum_params_t *mom_params,
                                            double reversal_cushion_mm,
                                            double scroll_friction_tau_s,
                                            double natural_sign,
                                            tpp_scroll_fsm_t *scroll,
                                            uint64_t hw_t_ns,
                                            const tpp_contact_t *contacts,
                                            int n_contacts,
                                            tpp_model_output_t *out) {
    tpp_scroll_release_t release;
    memset(&release, 0, sizeof(release));

    switch (scroll->state) {
    case TPP_SCROLL_IDLE:
    case TPP_SCROLL_MOMENTUM_RAMP:
    case TPP_SCROLL_MOMENTUM_COAST:
        return release;

    case TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY:
    case TPP_SCROLL_ACTIVE_PINCH:
        scroll_fsm_reset_to_idle(scroll);
        return release;

    case TPP_SCROLL_HOLD_TWO_FINGER_NORMAL:
    case TPP_SCROLL_HOLD_TWO_FINGER_BEZEL:
    case TPP_SCROLL_HOLD_EDGE:
        out->scroll_phase = TPP_MODEL_PHASE_CANCELLED;
        scroll_fsm_reset_to_idle(scroll);
        return release;

    case TPP_SCROLL_ACTIVE_TWO_FINGER:
    case TPP_SCROLL_ACTIVE_EDGE: {
        tpp_scroll_active_t *active = &scroll->payload.active;
        release.released = true;
        /* Zero launch speed after a stationary pause (> 80 ms) on change-only sensors. */
        if (tpp_ns_diff_s(hw_t_ns, active->prev_hw_ns) <= TPP_MODEL_STATIONARY_PAUSE_S) {
            release.raw_vel_mm_s = active->launch_vel_stage2;
            if (mom_params->launch_slow_ema_s > 1e-6) {
                double gesture_dur_s = tpp_ns_diff_s(active->prev_hw_ns, active->touchdown_hw_ns);
                double slow_blend = smoothstep(mom_params->launch_slow_t_lo_s,
                                               mom_params->launch_slow_t_hi_s,
                                               gesture_dur_s);
                if (slow_blend > 0.0) {
                    release.raw_vel_mm_s.x +=
                        slow_blend * (active->launch_vel_slow.x - release.raw_vel_mm_s.x);
                    release.raw_vel_mm_s.y +=
                        slow_blend * (active->launch_vel_slow.y - release.raw_vel_mm_s.y);
                }
            }
        }

        /* Emit one final active scroll step on BreakTouch without altering launch velocity. */
        tpp_vec2_t break_point = { 0.0, 0.0 };
        if (find_break_touch_point(scroll->state, active, scroll_params->break_min_size,
                                   contacts, n_contacts, &break_point)) {
            double dt_s = tpp_ns_diff_s(hw_t_ns, active->prev_hw_ns);
            if (dt_s >= TPP_MODEL_MIN_DT_S && dt_s <= TPP_MODEL_MAX_DT_S) {
                tpp_vec2_t track_point = break_point;
                if (scroll_friction_tau_s > 0.0 && active->friction.initialized) {
                    tpp_vec2_t break_delta = {
                        break_point.x - active->prev_centroid_mm.x,
                        break_point.y - active->prev_centroid_mm.y
                    };
                    track_point = scroll_friction_step(friction_params, scroll_friction_tau_s,
                                                       &active->friction, dt_s,
                                                       break_point, break_delta);
                }
                tpp_vec2_t step = apply_axis_deadband(track_point, &active->anchor_mm,
                                                      reversal_cushion_mm);
                tpp_vec2_t signed_step = scroll_vec_from_mm(step.x, step.y, natural_sign);
                double gain = eval_scroll_gain(scroll_params, active->speed_ema_mm_s);
                tpp_vec2_t delta_pt = { signed_step.x * gain, signed_step.y * gain };
                tpp_vec2_t emitted = emit_scroll_delta(scroll_params->quantize_integers,
                                                       &active->remainder_pt,
                                                       delta_pt);
                out->scroll_dx_pt = emitted.x;
                out->scroll_dy_pt = emitted.y;
            }
        }

        out->scroll_phase = TPP_MODEL_PHASE_ENDED;
        scroll_fsm_reset_to_idle(scroll);
        return release;
    }
    }
    return release;
}

static bool classify_bezel_quarantine(const tpp_pad_geometry_t *geom,
                                      const tpp_scroll_params_t *scroll_params,
                                      const tpp_tracked_contact_t *c0,
                                      const tpp_tracked_contact_t *c1) {
    if (scroll_params->bezel_holdoff_s <= scroll_params->holdoff_s) return false;
    if (is_in_top_or_side_bezel(geom, scroll_params, &c0->contact) ||
        is_in_top_or_side_bezel(geom, scroll_params, &c1->contact)) {
        return true;
    }

    double max_touch_y_mm =
        (c0->contact.y_mm > c1->contact.y_mm) ? c0->contact.y_mm : c1->contact.y_mm;
    if (scroll_params->bezel_bottom_mm > 0.0 &&
        max_touch_y_mm <= scroll_params->bezel_bottom_mm) {
        return true;
    }

    double min_birth_y_mm = (c0->birth_y_mm < c1->birth_y_mm) ? c0->birth_y_mm : c1->birth_y_mm;
    double max_birth_y_mm = (c0->birth_y_mm > c1->birth_y_mm) ? c0->birth_y_mm : c1->birth_y_mm;
    double max_entry_vy_mm_s =
        (c0->entry_vy_mm_s > c1->entry_vy_mm_s) ? c0->entry_vy_mm_s : c1->entry_vy_mm_s;
    double avg_entry_vy_mm_s = 0.5 * (c0->entry_vy_mm_s + c1->entry_vy_mm_s);
    double projected_origin_y_mm =
        max_birth_y_mm - scroll_params->bezel_swipe_dt_s *
        ((avg_entry_vy_mm_s > 0.0) ? avg_entry_vy_mm_s : 0.0);

    return (scroll_params->bezel_swipe_speed_mm_s > 0.0 &&
            min_birth_y_mm <= scroll_params->bezel_swipe_y_mm &&
            projected_origin_y_mm <= scroll_params->bezel_swipe_orig_mm &&
            max_entry_vy_mm_s >= scroll_params->bezel_swipe_speed_mm_s);
}

static bool same_contact_pair(const int32_t a[2], int32_t id0, int32_t id1) {
    return (a[0] == id0 && a[1] == id1) || (a[0] == id1 && a[1] == id0);
}

static void scroll_fsm_unlock(const tpp_momentum_params_t *mom_params,
                              double reversal_cushion_mm,
                              double natural_sign,
                              tpp_scroll_fsm_t *scroll,
                              tpp_scroll_state_t active_state,
                              uint64_t hw_t_ns,
                              tpp_vec2_t centroid,
                              const tpp_vec2_t *cancel_dir,
                              tpp_model_output_t *out) {
    tpp_scroll_active_t *active = &scroll->payload.active;
    double unlock_dx_mm = centroid.x - active->anchor_mm.x;
    double unlock_dy_mm = centroid.y - active->anchor_mm.y;
    bool reversed_against_cancel = false;
    if (cancel_dir) {
        tpp_vec2_t scroll_mm = scroll_vec_from_mm(unlock_dx_mm, unlock_dy_mm, natural_sign);
        if (scroll_mm.x * cancel_dir->x + scroll_mm.y * cancel_dir->y < 0.0) {
            active->speed_ema_mm_s = 0.0;
            active->has_speed = true;
            reversed_against_cancel = true;
        }
    }
    scroll->state = active_state;
    active->anchor_mm = centroid;
    /* Offset anchor behind the unlock direction so the first forward move passes 1:1. */
    double deadband_mm = (reversal_cushion_mm > 0.0) ? reversal_cushion_mm : 0.0;
    if (unlock_dx_mm > 1e-6) active->anchor_mm.x -= deadband_mm;
    else if (unlock_dx_mm < -1e-6) active->anchor_mm.x += deadband_mm;
    if (unlock_dy_mm > 1e-6) active->anchor_mm.y -= deadband_mm;
    else if (unlock_dy_mm < -1e-6) active->anchor_mm.y += deadband_mm;
    scroll_friction_reset(&active->friction, centroid);
    if (!reversed_against_cancel) {
        double unlock_dt_s = tpp_ns_diff_s(hw_t_ns, active->touchdown_hw_ns);
        if (unlock_dt_s >= TPP_MODEL_MIN_DT_S && unlock_dt_s <= TPP_MODEL_MAX_DT_S) {
            tpp_vec2_t unlock_vel = { unlock_dx_mm / unlock_dt_s, unlock_dy_mm / unlock_dt_s };
            scroll_friction_seed_velocity(&active->friction, unlock_vel);
        } else if (mom_params->launch_slow_ema_s > 1e-6) {
            tpp_vec2_t raw_vel = {
                active->launch_vel_slow.x * natural_sign,
                -active->launch_vel_slow.y * natural_sign
            };
            scroll_friction_seed_velocity(&active->friction, raw_vel);
        }
    }
    out->scroll_phase = TPP_MODEL_PHASE_BEGAN;
}

static void scroll_try_unlock(const tpp_momentum_params_t *mom_params,
                              const tpp_effective_deadbands_t *deadband,
                              double natural_sign,
                              tpp_scroll_fsm_t *scroll,
                              tpp_scroll_state_t active_state,
                              uint64_t hw_t_ns,
                              tpp_vec2_t centroid,
                              const tpp_vec2_t *cancel_dir,
                              tpp_model_output_t *out) {
    const tpp_scroll_active_t *active = &scroll->payload.active;
    double dist = hypot(centroid.x - active->anchor_mm.x, centroid.y - active->anchor_mm.y);
    if (tpp_ns_diff_s(hw_t_ns, active->touchdown_hw_ns) >= active->hold_s &&
        dist >= deadband->scroll_touchdown_mm) {
        scroll_fsm_unlock(mom_params, deadband->reversal_cushion_mm, natural_sign, scroll,
                          active_state, hw_t_ns, centroid, cancel_dir, out);
    } else {
        out->scroll_phase = TPP_MODEL_PHASE_MAY_BEGIN;
    }
}

static double wrap_angle_pi(double rad) {
    if (!isfinite(rad)) return 0.0;
    if (rad > TPP_PI) rad -= TPP_TWO_PI;
    else if (rad <= -TPP_PI) rad += TPP_TWO_PI;
    return rad;
}

static bool resolve_pair_order(const int32_t ids[2],
                               const tpp_tracked_contact_t *c0,
                               const tpp_tracked_contact_t *c1,
                               tpp_vec2_t *p0_out,
                               tpp_vec2_t *p1_out) {
    if (c0->contact.id == ids[0] && c1->contact.id == ids[1]) {
        p0_out->x = c0->contact.x_mm;
        p0_out->y = c0->contact.y_mm;
        p1_out->x = c1->contact.x_mm;
        p1_out->y = c1->contact.y_mm;
        return true;
    }
    if (c0->contact.id == ids[1] && c1->contact.id == ids[0]) {
        p0_out->x = c1->contact.x_mm;
        p0_out->y = c1->contact.y_mm;
        p1_out->x = c0->contact.x_mm;
        p1_out->y = c0->contact.y_mm;
        return true;
    }
    return false;
}

static void pinch_init_hold_anchors(tpp_scroll_active_t *active,
                                    const tpp_tracked_contact_t *c0,
                                    const tpp_tracked_contact_t *c1) {
    active->anchor_p0_mm.x = c0->contact.x_mm;
    active->anchor_p0_mm.y = c0->contact.y_mm;
    active->anchor_p1_mm.x = c1->contact.x_mm;
    active->anchor_p1_mm.y = c1->contact.y_mm;
    double vx = active->anchor_p1_mm.x - active->anchor_p0_mm.x;
    double vy = active->anchor_p1_mm.y - active->anchor_p0_mm.y;
    active->anchor_dist_mm = hypot(vx, vy);
    active->anchor_angle_rad = atan2(vy, vx);
}

typedef enum {
    TPP_TWO_FINGER_DECISION_HOLD = 0,
    TPP_TWO_FINGER_DECISION_SCROLL,
    TPP_TWO_FINGER_DECISION_PINCH
} tpp_two_finger_decision_t;

static void log_pinch_classified(tpp_log_ring_t *log,
                                 uint64_t t_ns,
                                 double span_delta_mm,
                                 double angle_deg,
                                 double centroid_mm,
                                 double rel_mm,
                                 bool is_pinch) {
    if (!tpp_log_ring_enabled(log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_GESTURE)) return;
    tpp_log_record_t rec = tpp_log_make_record(
        t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_GESTURE,
        TPP_LOG_PINCH_CLASSIFIED, TPP_LOG_CONTACT_ID_NONE);
    rec.data.pinch.span_delta_mm = span_delta_mm;
    rec.data.pinch.angle_deg = angle_deg;
    rec.data.pinch.centroid_mm = centroid_mm;
    rec.data.pinch.rel_mm = rel_mm;
    rec.data.pinch.is_pinch = is_pinch;
    tpp_log_ring_push(log, &rec);
}

static tpp_two_finger_decision_t classify_two_finger_hold(
    const tpp_scroll_active_t *active,
    const tpp_effective_deadbands_t *deadband,
    const tpp_pinch_params_t *pinch_params,
    bool scroll_allowed,
    bool pinch_allowed,
    uint64_t t_ns,
    uint64_t hw_t_ns,
    tpp_vec2_t p0,
    tpp_vec2_t p1,
    tpp_log_ring_t *log) {
    if (tpp_ns_diff_s(hw_t_ns, active->touchdown_hw_ns) < active->hold_s) {
        return TPP_TWO_FINGER_DECISION_HOLD;
    }

    double dp0x = p0.x - active->anchor_p0_mm.x;
    double dp0y = p0.y - active->anchor_p0_mm.y;
    double dp1x = p1.x - active->anchor_p1_mm.x;
    double dp1y = p1.y - active->anchor_p1_mm.y;
    double trans_mm = 0.5 * hypot(dp0x + dp1x, dp0y + dp1y);

    if (!pinch_allowed) {
        if (!scroll_allowed) return TPP_TWO_FINGER_DECISION_HOLD;
        bool moved_enough = (deadband->scroll_touchdown_mm > 0.0)
            ? (trans_mm >= deadband->scroll_touchdown_mm)
            : true;
        return moved_enough ? TPP_TWO_FINGER_DECISION_SCROLL : TPP_TWO_FINGER_DECISION_HOLD;
    }

    double rel_mm = hypot(dp1x - dp0x, dp1y - dp0y);
    double vx = p1.x - p0.x;
    double vy = p1.y - p0.y;
    double dist_mm = hypot(vx, vy);
    double delta_d_mm = fabs(dist_mm - active->anchor_dist_mm);
    double dtheta_rad = wrap_angle_pi(atan2(vy, vx) - active->anchor_angle_rad);
    double abs_dtheta_deg = fabs(dtheta_rad) * TPP_MODEL_RAD_TO_DEG;

    if (!scroll_allowed || rel_mm > pinch_params->scroll_rel_ratio * trans_mm) {
        if (active->anchor_dist_mm >= pinch_params->min_span_mm &&
            dist_mm >= pinch_params->min_span_mm) {
            double arc_mm = 0.5 * (active->anchor_dist_mm + dist_mm) * fabs(dtheta_rad);
            double dot = dp0x * dp1x + dp0y * dp1y;
            bool radial_trigger = (delta_d_mm >= pinch_params->distance_mm);
            bool rotate_trigger = (abs_dtheta_deg >= pinch_params->rotate_deg &&
                                   arc_mm >= pinch_params->rotate_arc_mm &&
                                   (!scroll_allowed || dot <= 0.0));
            if (radial_trigger || rotate_trigger) {
                log_pinch_classified(log, t_ns, delta_d_mm, abs_dtheta_deg,
                                     trans_mm, rel_mm, true);
                return TPP_TWO_FINGER_DECISION_PINCH;
            }
        }
    }

    if (scroll_allowed) {
        bool moved_enough = (deadband->scroll_touchdown_mm > 0.0)
            ? (trans_mm >= deadband->scroll_touchdown_mm)
            : (trans_mm > 0.0);
        bool coherent = (rel_mm <= pinch_params->scroll_rel_ratio * trans_mm);
        if (moved_enough && coherent) {
            log_pinch_classified(log, t_ns, delta_d_mm, abs_dtheta_deg,
                                 trans_mm, rel_mm, false);
            return TPP_TWO_FINGER_DECISION_SCROLL;
        }
    }

    return TPP_TWO_FINGER_DECISION_HOLD;
}

static void pinch_enter_active(tpp_scroll_fsm_t *scroll,
                               tpp_vec2_t p0,
                               tpp_vec2_t p1,
                               tpp_model_output_t *out) {
    /* Copy pair IDs out before overwriting the shared scroll->payload union. */
    int32_t id0 = scroll->payload.active.contact_ids[0];
    int32_t id1 = scroll->payload.active.contact_ids[1];
    double vx = p1.x - p0.x;
    double vy = p1.y - p0.y;
    double dist_mm = hypot(vx, vy);
    tpp_vec2_t centroid = { 0.5 * (p0.x + p1.x), 0.5 * (p0.y + p1.y) };

    scroll_fsm_clear_payload(scroll);
    scroll->state = TPP_SCROLL_ACTIVE_PINCH;
    scroll->payload.pinch.contact_ids[0] = id0;
    scroll->payload.pinch.contact_ids[1] = id1;
    scroll->payload.pinch.begin_dist_mm = dist_mm;
    scroll->payload.pinch.prev_angle_rad = atan2(vy, vx);
    scroll->payload.pinch.prev_centroid_mm = centroid;

    out->scroll_phase = TPP_MODEL_PHASE_NONE;
    out->pinch_fingers = 2;
    out->pinch_scale = 1.0;
}

static void pinch_step_active(const tpp_pinch_params_t *pinch_params,
                              tpp_scroll_fsm_t *scroll,
                              const tpp_tracked_contact_t *c0,
                              const tpp_tracked_contact_t *c1,
                              tpp_model_output_t *out) {
    tpp_pinch_active_t *pinch = &scroll->payload.pinch;
    tpp_vec2_t p0;
    tpp_vec2_t p1;
    if (!resolve_pair_order(pinch->contact_ids, c0, c1, &p0, &p1)) {
        /* End current pinch cleanly so engine emits PINCH_END and next frame re-classifies. */
        scroll_fsm_reset_to_idle(scroll);
        return;
    }

    tpp_vec2_t centroid = { 0.5 * (p0.x + p1.x), 0.5 * (p0.y + p1.y) };
    double vx = p1.x - p0.x;
    double vy = p1.y - p0.y;
    double dist_mm = hypot(vx, vy);
    double safe_dist = (dist_mm > 1e-3) ? dist_mm : 1e-3;
    double scale = safe_dist / pinch->begin_dist_mm;
    double rotation_deg = 0.0;
    if (dist_mm >= 0.5 * pinch_params->min_span_mm) {
        double angle = atan2(vy, vx);
        double dtheta_rad = wrap_angle_pi(angle - pinch->prev_angle_rad);
        rotation_deg = -dtheta_rad * TPP_MODEL_RAD_TO_DEG;
        pinch->prev_angle_rad = angle;
    }

    out->pinch_fingers = 2;
    out->pinch_dx_mm = centroid.x - pinch->prev_centroid_mm.x;
    out->pinch_dy_mm = -(centroid.y - pinch->prev_centroid_mm.y);
    out->pinch_scale = scale;
    out->pinch_rotation_deg = rotation_deg;

    pinch->prev_centroid_mm = centroid;
}

static void scroll_active_track_point(const tpp_scroll_params_t *scroll_params,
                                      const tpp_friction_params_t *friction_params,
                                      const tpp_momentum_params_t *mom_params,
                                      const tpp_effective_deadbands_t *deadband,
                                      double scroll_friction_tau_s,
                                      double natural_sign,
                                      tpp_scroll_active_t *active,
                                      double dt_s,
                                      tpp_vec2_t centroid,
                                      double min_size,
                                      tpp_model_output_t *out) {
    if (dt_s > TPP_MODEL_MAX_DT_S) {
        scroll_active_reset_velocity(active);
        scroll_friction_reset(&active->friction, centroid);
        active->anchor_mm = centroid;
        out->scroll_phase = TPP_MODEL_PHASE_CHANGED;
        return;
    }

    double raw_dx = centroid.x - active->prev_centroid_mm.x;
    double raw_dy = centroid.y - active->prev_centroid_mm.y;
    tpp_vec2_t signed_raw = scroll_vec_from_mm(raw_dx, raw_dy, natural_sign);
    tpp_vec2_t inst_vel = { signed_raw.x / dt_s, signed_raw.y / dt_s };

    tpp_vec2_t track_pos = centroid;
    double speed_mm_s = hypot(raw_dx, raw_dy) / dt_s;
    if (scroll_friction_tau_s > 0.0) {
        tpp_vec2_t prev_out = active->friction.initialized ? active->friction.prev_out_mm : centroid;
        tpp_vec2_t raw_delta = { raw_dx, raw_dy };
        track_pos = scroll_friction_step(friction_params, scroll_friction_tau_s,
                                         &active->friction, dt_s, centroid, raw_delta);
        speed_mm_s = hypot(track_pos.x - prev_out.x, track_pos.y - prev_out.y) / dt_s;
    }

    update_speed_ema(&active->has_speed, &active->speed_ema_mm_s,
                     speed_mm_s, dt_s, scroll_params->speed_ema_s);

    tpp_vec2_t step =
        apply_axis_deadband(track_pos, &active->anchor_mm,
                            deadband->reversal_cushion_mm);
    tpp_vec2_t signed_step = scroll_vec_from_mm(step.x, step.y, natural_sign);

    double launch_speed_mm_s =
        hypot(active->launch_vel_stage2.x, active->launch_vel_stage2.y);
    double inst_speed_mm_s = hypot(inst_vel.x, inst_vel.y);
    double vel_dot = inst_vel.x * active->launch_vel_stage2.x +
                     inst_vel.y * active->launch_vel_stage2.y;
    bool peeling = (scroll_params->peel_min_size > 0.0 &&
                    min_size > 0.0 &&
                    min_size < scroll_params->peel_min_size &&
                    launch_speed_mm_s >= mom_params->min_raw_mm_s &&
                    (vel_dot < 0.0 ||
                     inst_speed_mm_s <
                         TPP_MODEL_PEEL_SPEED_DROP_RATIO * launch_speed_mm_s));
    if (!peeling) {
        zoh_2pole_vec2(&active->launch_vel_stage1, &active->launch_vel_stage2,
                       inst_vel, dt_s, mom_params->launch_ema_s);
        if (mom_params->launch_slow_ema_s > 1e-6) {
            active->launch_vel_slow.x =
                zoh_1pole(active->launch_vel_slow.x, inst_vel.x,
                          dt_s, mom_params->launch_slow_ema_s);
            active->launch_vel_slow.y =
                zoh_1pole(active->launch_vel_slow.y, inst_vel.y,
                          dt_s, mom_params->launch_slow_ema_s);
        }
    }

    double gain = eval_scroll_gain(scroll_params, active->speed_ema_mm_s);
    tpp_vec2_t delta_pt = { signed_step.x * gain, signed_step.y * gain };
    tpp_vec2_t emitted = emit_scroll_delta(scroll_params->quantize_integers,
                                           &active->remainder_pt,
                                           delta_pt);
    out->scroll_dx_pt = emitted.x;
    out->scroll_dy_pt = emitted.y;
    out->scroll_phase = TPP_MODEL_PHASE_CHANGED;
}

static void scroll_hold_update_velocity(const tpp_scroll_params_t *scroll_params,
                                        const tpp_momentum_params_t *mom_params,
                                        double natural_sign,
                                        tpp_scroll_active_t *active,
                                        double dt_s,
                                        tpp_vec2_t centroid) {
    if (dt_s > TPP_MODEL_MAX_DT_S) {
        scroll_active_reset_velocity(active);
        return;
    }
    double raw_dx = centroid.x - active->prev_centroid_mm.x;
    double raw_dy = centroid.y - active->prev_centroid_mm.y;
    double raw_speed_mm_s = hypot(raw_dx, raw_dy) / dt_s;
    tpp_vec2_t signed_raw = scroll_vec_from_mm(raw_dx, raw_dy, natural_sign);
    tpp_vec2_t inst_vel = { signed_raw.x / dt_s, signed_raw.y / dt_s };
    update_speed_ema(&active->has_speed, &active->speed_ema_mm_s,
                     raw_speed_mm_s, dt_s, scroll_params->speed_ema_s);
    if (mom_params->launch_slow_ema_s > 1e-6) {
        active->launch_vel_slow.x = zoh_1pole(active->launch_vel_slow.x, inst_vel.x,
                                              dt_s, mom_params->launch_slow_ema_s);
        active->launch_vel_slow.y = zoh_1pole(active->launch_vel_slow.y, inst_vel.y,
                                              dt_s, mom_params->launch_slow_ema_s);
    }
}

static void two_finger_fsm_step(const tpp_pad_geometry_t *geom,
                                const tpp_palm_params_t *palm,
                                const tpp_scroll_params_t *scroll_params,
                                const tpp_friction_params_t *friction_params,
                                const tpp_momentum_params_t *mom_params,
                                const tpp_pinch_params_t *pinch_params,
                                const tpp_effective_deadbands_t *deadband,
                                double scroll_friction_tau_s,
                                tpp_scroll_method_t scroll_method,
                                bool pinch_enabled,
                                double natural_sign,
                                tpp_scroll_fsm_t *scroll,
                                uint64_t t_ns,
                                uint64_t hw_t_ns,
                                const tpp_tracked_contact_t *c0,
                                const tpp_tracked_contact_t *c1,
                                const tpp_vec2_t *cancel_dir,
                                tpp_log_ring_t *log,
                                tpp_model_output_t *out) {
    tpp_vec2_t centroid = {
        0.5 * (c0->contact.x_mm + c1->contact.x_mm),
        0.5 * (c0->contact.y_mm + c1->contact.y_mm)
    };
    double min_size = (c0->contact.size < c1->contact.size) ? c0->contact.size : c1->contact.size;

    switch (scroll->state) {
    case TPP_SCROLL_ACTIVE_PINCH:
        pinch_step_active(pinch_params, scroll, c0, c1, out);
        return;

    case TPP_SCROLL_MOMENTUM_RAMP:
    case TPP_SCROLL_MOMENTUM_COAST:
        /* Keep momentum intact while lift-bounce debounce is active. */
        return;

    case TPP_SCROLL_IDLE: {
        double span = hypot(c1->contact.x_mm - c0->contact.x_mm,
                            c1->contact.y_mm - c0->contact.y_mm);
        bool pinch_only = (scroll_method != TPP_SCROLL_TWO_FINGER) ||
                          (palm->scroll_max_span_mm > 0.0 && span > palm->scroll_max_span_mm);
        bool in_bezel = classify_bezel_quarantine(geom, scroll_params, c0, c1);
        double hold_s = in_bezel ? scroll_params->bezel_holdoff_s : scroll_params->holdoff_s;
        bool needs_hold = pinch_only ||
                          pinch_enabled ||
                          deadband->scroll_touchdown_mm > 0.0 ||
                          scroll_params->holdoff_s > 0.0 ||
                          in_bezel;
        scroll_fsm_clear_payload(scroll);
        tpp_scroll_active_t *active = &scroll->payload.active;
        active->contact_ids[0] = c0->contact.id;
        active->contact_ids[1] = c1->contact.id;
        active->touchdown_hw_ns = hw_t_ns;
        active->hold_s = hold_s;
        active->anchor_mm = centroid;
        active->prev_hw_ns = hw_t_ns;
        active->prev_centroid_mm = centroid;
        pinch_init_hold_anchors(active, c0, c1);
        if (!needs_hold) {
            scroll->state = TPP_SCROLL_ACTIVE_TWO_FINGER;
            scroll_friction_reset(&active->friction, centroid);
            out->scroll_phase = TPP_MODEL_PHASE_BEGAN;
        } else if (pinch_only) {
            scroll->state = TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY;
            out->scroll_phase = TPP_MODEL_PHASE_NONE;
        } else {
            scroll->state = in_bezel ? TPP_SCROLL_HOLD_TWO_FINGER_BEZEL
                                     : TPP_SCROLL_HOLD_TWO_FINGER_NORMAL;
            out->scroll_phase = TPP_MODEL_PHASE_MAY_BEGIN;
        }
        return;
    }

    case TPP_SCROLL_HOLD_TWO_FINGER_NORMAL:
    case TPP_SCROLL_HOLD_TWO_FINGER_BEZEL:
    case TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY: {
        tpp_scroll_active_t *active = &scroll->payload.active;
        bool scroll_allowed = (scroll->state != TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY);
        tpp_vec2_t p0;
        tpp_vec2_t p1;
        if (!resolve_pair_order(active->contact_ids, c0, c1, &p0, &p1)) {
            active->contact_ids[0] = c0->contact.id;
            active->contact_ids[1] = c1->contact.id;
            active->touchdown_hw_ns = hw_t_ns;
            active->anchor_mm = centroid;
            pinch_init_hold_anchors(active, c0, c1);
            scroll_active_reset_velocity(active);
            active->prev_hw_ns = hw_t_ns;
            active->prev_centroid_mm = centroid;
            out->scroll_phase = scroll_allowed ? TPP_MODEL_PHASE_MAY_BEGIN : TPP_MODEL_PHASE_NONE;
            return;
        }

        double dt_s = tpp_ns_diff_s(hw_t_ns, active->prev_hw_ns);
        if (scroll_allowed && dt_s < TPP_MODEL_MIN_DT_S) {
            out->scroll_phase = TPP_MODEL_PHASE_MAY_BEGIN;
            return;
        }
        if (scroll_allowed) {
            scroll_hold_update_velocity(scroll_params, mom_params, natural_sign,
                                        active, dt_s, centroid);
        }

        tpp_two_finger_decision_t decision = classify_two_finger_hold(
            active, deadband, pinch_params, scroll_allowed, pinch_enabled, t_ns, hw_t_ns, p0, p1, log);
        if (decision == TPP_TWO_FINGER_DECISION_PINCH) {
            pinch_enter_active(scroll, p0, p1, out);
            return;
        }
        if (decision == TPP_TWO_FINGER_DECISION_SCROLL) {
            scroll_fsm_unlock(mom_params, deadband->reversal_cushion_mm, natural_sign, scroll,
                              TPP_SCROLL_ACTIVE_TWO_FINGER, hw_t_ns, centroid, cancel_dir, out);
        } else {
            out->scroll_phase = scroll_allowed ? TPP_MODEL_PHASE_MAY_BEGIN : TPP_MODEL_PHASE_NONE;
        }
        active->prev_hw_ns = hw_t_ns;
        active->prev_centroid_mm = centroid;
        return;
    }

    case TPP_SCROLL_ACTIVE_TWO_FINGER: {
        tpp_scroll_active_t *active = &scroll->payload.active;
        if (!same_contact_pair(active->contact_ids, c0->contact.id, c1->contact.id)) {
            active->contact_ids[0] = c0->contact.id;
            active->contact_ids[1] = c1->contact.id;
            active->anchor_mm = centroid;
            scroll_friction_reset(&active->friction, centroid);
            out->scroll_phase = TPP_MODEL_PHASE_CHANGED;
        } else {
            double dt_s = tpp_ns_diff_s(hw_t_ns, active->prev_hw_ns);
            if (dt_s < TPP_MODEL_MIN_DT_S) {
                out->scroll_phase = TPP_MODEL_PHASE_CHANGED;
                return;
            }
            scroll_active_track_point(scroll_params, friction_params, mom_params, deadband,
                                      scroll_friction_tau_s, natural_sign,
                                      active, dt_s, centroid, min_size, out);
        }
        active->prev_hw_ns = hw_t_ns;
        active->prev_centroid_mm = centroid;
        return;
    }

    case TPP_SCROLL_HOLD_EDGE:
    case TPP_SCROLL_ACTIVE_EDGE:
        return;
    }
}

static void edge_scroll_fsm_step(const tpp_scroll_params_t *scroll_params,
                                 const tpp_friction_params_t *friction_params,
                                 const tpp_momentum_params_t *mom_params,
                                 const tpp_effective_deadbands_t *deadband,
                                 double scroll_friction_tau_s,
                                 double natural_sign,
                                 tpp_scroll_fsm_t *scroll,
                                 uint64_t hw_t_ns,
                                 const tpp_tracked_contact_t *c0,
                                 const tpp_vec2_t *cancel_dir,
                                 tpp_model_output_t *out) {
    tpp_vec2_t point = { 0.0, c0->contact.y_mm };

    switch (scroll->state) {
    case TPP_SCROLL_MOMENTUM_RAMP:
    case TPP_SCROLL_MOMENTUM_COAST:
        return;

    case TPP_SCROLL_IDLE: {
        bool needs_hold = (deadband->scroll_touchdown_mm > 0.0 || scroll_params->holdoff_s > 0.0);
        scroll_fsm_clear_payload(scroll);
        tpp_scroll_active_t *active = &scroll->payload.active;
        active->contact_ids[0] = c0->contact.id;
        active->contact_ids[1] = c0->contact.id;
        active->touchdown_hw_ns = hw_t_ns;
        active->hold_s = scroll_params->holdoff_s;
        active->anchor_mm = point;
        active->prev_hw_ns = hw_t_ns;
        active->prev_centroid_mm = point;
        if (!needs_hold) {
            scroll->state = TPP_SCROLL_ACTIVE_EDGE;
            scroll_friction_reset(&active->friction, point);
            out->scroll_phase = TPP_MODEL_PHASE_BEGAN;
        } else {
            scroll->state = TPP_SCROLL_HOLD_EDGE;
            out->scroll_phase = TPP_MODEL_PHASE_MAY_BEGIN;
        }
        return;
    }

    case TPP_SCROLL_HOLD_EDGE:
    case TPP_SCROLL_ACTIVE_EDGE:
        break;

    case TPP_SCROLL_HOLD_TWO_FINGER_NORMAL:
    case TPP_SCROLL_HOLD_TWO_FINGER_BEZEL:
    case TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY:
    case TPP_SCROLL_ACTIVE_TWO_FINGER:
    case TPP_SCROLL_ACTIVE_PINCH:
        return;
    }

    tpp_scroll_active_t *active = &scroll->payload.active;
    bool is_active = (scroll->state == TPP_SCROLL_ACTIVE_EDGE);
    if (!same_contact_pair(active->contact_ids, c0->contact.id, c0->contact.id)) {
        active->contact_ids[0] = c0->contact.id;
        active->contact_ids[1] = c0->contact.id;
        active->anchor_mm = point;
        if (is_active) {
            scroll_friction_reset(&active->friction, point);
        }
        out->scroll_phase = is_active ? TPP_MODEL_PHASE_CHANGED : TPP_MODEL_PHASE_MAY_BEGIN;
    } else {
        double dt_s = tpp_ns_diff_s(hw_t_ns, active->prev_hw_ns);
        if (dt_s < TPP_MODEL_MIN_DT_S) {
            out->scroll_phase = is_active ? TPP_MODEL_PHASE_CHANGED : TPP_MODEL_PHASE_MAY_BEGIN;
            return;
        }
        if (!is_active) {
            scroll_hold_update_velocity(scroll_params, mom_params, natural_sign,
                                        active, dt_s, point);
            scroll_try_unlock(mom_params, deadband, natural_sign, scroll, TPP_SCROLL_ACTIVE_EDGE,
                              hw_t_ns, point, cancel_dir, out);
        } else {
            scroll_active_track_point(scroll_params, friction_params, mom_params, deadband,
                                      scroll_friction_tau_s, natural_sign,
                                      active, dt_s, point, c0->contact.size, out);
        }
    }

    active->prev_hw_ns = hw_t_ns;
    active->prev_centroid_mm = point;
}

/* ============================================================================
 * Multi-finger gesture tracker
 * ============================================================================ */

static void gesture_fsm_reset(tpp_gesture_fsm_t *gesture) {
    gesture->prev_fingers = 0;
}

static bool same_id_set(const int32_t *prev_ids, const tpp_tracked_contact_t *eligible, int n) {
    uint32_t matched_mask = 0U;
    for (int i = 0; i < n; i++) {
        bool found = false;
        for (int j = 0; j < n; j++) {
            uint32_t bit = 1U << (unsigned int)j;
            if ((matched_mask & bit) != 0U) continue;
            if (prev_ids[j] == eligible[i].contact.id) {
                matched_mask |= bit;
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

static void copy_eligible_ids(int32_t dst[TPP_MAX_CONTACTS],
                              const tpp_tracked_contact_t *eligible,
                              int n_eligible) {
    for (int i = 0; i < n_eligible && i < TPP_MAX_CONTACTS; i++) {
        dst[i] = eligible[i].contact.id;
    }
}

static tpp_vec2_t compute_centroid(const tpp_tracked_contact_t *eligible, int n_eligible) {
    tpp_vec2_t centroid = { 0.0, 0.0 };
    if (n_eligible <= 0) return centroid;
    for (int i = 0; i < n_eligible; i++) {
        centroid.x += eligible[i].contact.x_mm;
        centroid.y += eligible[i].contact.y_mm;
    }
    centroid.x /= (double)n_eligible;
    centroid.y /= (double)n_eligible;
    return centroid;
}

static void gesture_fsm_step(tpp_gesture_fsm_t *gesture,
                             const tpp_tracked_contact_t *eligible,
                             int n_eligible,
                             tpp_model_output_t *out) {
    tpp_vec2_t centroid = compute_centroid(eligible, n_eligible);

    out->gesture_fingers = n_eligible;
    if (gesture->prev_fingers == n_eligible &&
        same_id_set(gesture->prev_ids, eligible, n_eligible)) {
        out->gesture_dx_mm = centroid.x - gesture->prev_centroid_mm.x;
        out->gesture_dy_mm = -(centroid.y - gesture->prev_centroid_mm.y);
    }
    gesture->prev_fingers = n_eligible;
    copy_eligible_ids(gesture->prev_ids, eligible, n_eligible);
    gesture->prev_centroid_mm = centroid;
}

/* ============================================================================
 * State machine 5: Multi-finger drag (3-finger or 4-finger)
 * ============================================================================ */

static int multifinger_drag_required_fingers(tpp_multifinger_drag_t mode) {
    switch (mode) {
    case TPP_MULTIFINGER_DRAG_NONE:
        return 0;
    case TPP_MULTIFINGER_DRAG_3_FINGERS:
        return 3;
    case TPP_MULTIFINGER_DRAG_4_FINGERS:
        return 4;
    }
    return 0;
}

static void multifinger_drag_window_init(tpp_multifinger_drag_window_t *window,
                                         uint64_t t_ns,
                                         const tpp_tracked_contact_t *eligible,
                                         int n_eligible,
                                         tpp_vec2_t centroid) {
    window->start_ns = t_ns;
    window->prev_fingers = n_eligible;
    copy_eligible_ids(window->prev_ids, eligible, n_eligible);
    window->anchor_mm = centroid;
}

/* Return true if the same contact set moved past CANCEL_MOVE_MM; re-anchor on ID-set changes. */
static bool multifinger_drag_window_moved(tpp_multifinger_drag_window_t *window,
                                          const tpp_tracked_contact_t *eligible,
                                          int n_eligible,
                                          tpp_vec2_t centroid) {
    if (window->prev_fingers == n_eligible &&
        same_id_set(window->prev_ids, eligible, n_eligible)) {
        return hypot(centroid.x - window->anchor_mm.x, centroid.y - window->anchor_mm.y) >=
               TPP_MODEL_MULTIFINGER_DRAG_CANCEL_MOVE_MM;
    }
    window->prev_fingers = n_eligible;
    copy_eligible_ids(window->prev_ids, eligible, n_eligible);
    window->anchor_mm = centroid;
    return false;
}

static tpp_multifinger_drag_event_t multifinger_drag_on_full_lift(tpp_model_t *model,
                                                                  uint64_t t_ns) {
    if (model->multifinger_drag_timeout_s > 0.0) {
        multifinger_drag_set_state(model, t_ns, 0, TPP_MULTIFINGER_DRAG_STATE_WAIT_RELEASE);
        model->multifinger_drag.wait_release.wait_start_ns = t_ns;
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;
    }
    multifinger_drag_set_state(model, t_ns, 0, TPP_MULTIFINGER_DRAG_STATE_IDLE);
    return TPP_MULTIFINGER_DRAG_EVENT_END;
}

static void multifinger_drag_enter_active(tpp_model_t *model,
                                          uint64_t t_ns,
                                          uint64_t hw_t_ns,
                                          const tpp_tracked_contact_t *eligible,
                                          int n_eligible,
                                          tpp_vec2_t centroid) {
    tpp_multifinger_drag_fsm_t *drag = &model->multifinger_drag;
    multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_ACTIVE);
    drag->active.prev_fingers = n_eligible;
    copy_eligible_ids(drag->active.prev_ids, eligible, n_eligible);
    pointer_track_reset(&drag->active.track, hw_t_ns, centroid);
}

static tpp_multifinger_drag_event_t multifinger_drag_fsm_transition(
    tpp_model_t *model,
    uint64_t t_ns,
    uint64_t hw_t_ns,
    bool scroll_active,
    tpp_tracked_contact_t *eligible,
    int n_eligible) {
    int required_fingers = multifinger_drag_required_fingers(model->multifinger_drag_mode);
    if (required_fingers <= 0) {
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;
    }
    int min_active = required_fingers - 1;
    tpp_multifinger_drag_fsm_t *drag = &model->multifinger_drag;
    tpp_vec2_t centroid = compute_centroid(eligible, n_eligible);

    switch (drag->state) {
    case TPP_MULTIFINGER_DRAG_STATE_IDLE:
        if (n_eligible > required_fingers) {
            multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT);
        } else if (n_eligible == required_fingers) {
            if (scroll_active || model->phys_button_held) {
                multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT);
            } else {
                multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_ARMED);
                drag->armed.armed_hw_ns = hw_t_ns;
                copy_eligible_ids(drag->armed.prev_ids, eligible, n_eligible);
                drag->armed.anchor_mm = centroid;
            }
        }
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;

    case TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT:
        if (n_eligible == 0) {
            multifinger_drag_set_state(model, t_ns, 0, TPP_MULTIFINGER_DRAG_STATE_IDLE);
        }
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;

    case TPP_MULTIFINGER_DRAG_STATE_ARMED:
        if (n_eligible < required_fingers) {
            multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_IDLE);
            return TPP_MULTIFINGER_DRAG_EVENT_NONE;
        }
        if (n_eligible > required_fingers || scroll_active || model->phys_button_held) {
            multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT);
            return TPP_MULTIFINGER_DRAG_EVENT_NONE;
        }
        if (!same_id_set(drag->armed.prev_ids, eligible, n_eligible)) {
            drag->armed.armed_hw_ns = hw_t_ns;
            copy_eligible_ids(drag->armed.prev_ids, eligible, n_eligible);
            drag->armed.anchor_mm = centroid;
            return TPP_MULTIFINGER_DRAG_EVENT_NONE;
        }
        if (tpp_ns_diff_s(hw_t_ns, drag->armed.armed_hw_ns) >= TPP_MODEL_MULTIFINGER_DRAG_HOLDOFF_S &&
            hypot(centroid.x - drag->armed.anchor_mm.x, centroid.y - drag->armed.anchor_mm.y) >=
                TPP_MODEL_MULTIFINGER_DRAG_START_MM) {
            contact_tracker_clear_two_finger_lockout(&model->contacts, eligible, n_eligible);
            multifinger_drag_enter_active(model, t_ns, hw_t_ns, eligible, n_eligible, centroid);
            return TPP_MULTIFINGER_DRAG_EVENT_BEGIN;
        }
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;

    case TPP_MULTIFINGER_DRAG_STATE_ACTIVE:
        if (n_eligible == 0) {
            return multifinger_drag_on_full_lift(model, t_ns);
        }
        if (n_eligible < min_active) {
            multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_LIFT_DEBOUNCE);
            multifinger_drag_window_init(&drag->debounce, t_ns, eligible, n_eligible, centroid);
        }
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;

    case TPP_MULTIFINGER_DRAG_STATE_LIFT_DEBOUNCE:
        if (n_eligible == 0) {
            return multifinger_drag_on_full_lift(model, t_ns);
        }
        if (n_eligible >= min_active) {
            multifinger_drag_enter_active(model, t_ns, hw_t_ns, eligible, n_eligible, centroid);
            return TPP_MULTIFINGER_DRAG_EVENT_NONE;
        }
        if (multifinger_drag_debounce_expired(model, t_ns) ||
            multifinger_drag_window_moved(&drag->debounce, eligible, n_eligible, centroid)) {
            contact_tracker_clear_two_finger_lockout(&model->contacts, eligible, n_eligible);
            multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_IDLE);
            return TPP_MULTIFINGER_DRAG_EVENT_END_CONSUME_TOUCH;
        }
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;

    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RELEASE:
        if (multifinger_drag_wait_release_expired(model, t_ns)) {
            multifinger_drag_set_state(model, t_ns, n_eligible,
                                       (n_eligible > required_fingers)
                                           ? TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT
                                           : TPP_MULTIFINGER_DRAG_STATE_IDLE);
            return TPP_MULTIFINGER_DRAG_EVENT_END;
        }
        if (n_eligible == 0) {
            return TPP_MULTIFINGER_DRAG_EVENT_NONE;
        }
        if (n_eligible == required_fingers) {
            contact_tracker_clear_two_finger_lockout(&model->contacts, eligible, n_eligible);
            multifinger_drag_enter_active(model, t_ns, hw_t_ns, eligible, n_eligible, centroid);
            return TPP_MULTIFINGER_DRAG_EVENT_NONE;
        }
        if (n_eligible > required_fingers) {
            multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT);
            return TPP_MULTIFINGER_DRAG_EVENT_END;
        }
        multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_WAIT_RESUME);
        multifinger_drag_window_init(&drag->wait_resume, t_ns, eligible, n_eligible, centroid);
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;

    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RESUME:
        if (n_eligible == 0) {
            multifinger_drag_set_state(model, t_ns, 0, TPP_MULTIFINGER_DRAG_STATE_IDLE);
            return TPP_MULTIFINGER_DRAG_EVENT_END_CONSUME_TOUCH;
        }
        if (n_eligible > required_fingers) {
            multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT);
            return TPP_MULTIFINGER_DRAG_EVENT_END_CONSUME_TOUCH;
        }
        if (n_eligible == required_fingers) {
            contact_tracker_clear_two_finger_lockout(&model->contacts, eligible, n_eligible);
            multifinger_drag_enter_active(model, t_ns, hw_t_ns, eligible, n_eligible, centroid);
            return TPP_MULTIFINGER_DRAG_EVENT_NONE;
        }
        if (multifinger_drag_wait_resume_expired(model, t_ns) ||
            multifinger_drag_window_moved(&drag->wait_resume, eligible, n_eligible, centroid)) {
            multifinger_drag_set_state(model, t_ns, n_eligible, TPP_MULTIFINGER_DRAG_STATE_IDLE);
            return TPP_MULTIFINGER_DRAG_EVENT_END_CONSUME_TOUCH;
        }
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;
    }

    return TPP_MULTIFINGER_DRAG_EVENT_NONE;
}

static void multifinger_drag_fsm_track(const tpp_pointer_params_t *ptr_params,
                                       tpp_accel_profile_t accel_profile,
                                       double reversal_cushion_mm,
                                       tpp_multifinger_drag_fsm_t *drag,
                                       uint64_t hw_t_ns,
                                       const tpp_tracked_contact_t *eligible,
                                       int n_eligible,
                                       tpp_model_output_t *out) {
    if (drag->state != TPP_MULTIFINGER_DRAG_STATE_ACTIVE || n_eligible <= 0) {
        return;
    }
    tpp_vec2_t centroid = compute_centroid(eligible, n_eligible);
    tpp_multifinger_drag_active_t *active = &drag->active;
    if (active->prev_fingers != n_eligible ||
        !same_id_set(active->prev_ids, eligible, n_eligible)) {
        active->prev_fingers = n_eligible;
        copy_eligible_ids(active->prev_ids, eligible, n_eligible);
        pointer_track_reset(&active->track, hw_t_ns, centroid);
        return;
    }
    pointer_track_step(ptr_params, accel_profile, reversal_cushion_mm,
                       &active->track, hw_t_ns, centroid, 1.0, out);
}

/* ============================================================================
 * Scroll momentum launch and cancellation (part of state machine 4)
 * ============================================================================ */

static double momentum_stop_floor(const tpp_momentum_params_t *mom_params) {
    return (mom_params->stop_pt_s > 1e-6) ? mom_params->stop_pt_s : 1e-6;
}

static void scroll_fsm_stop_momentum(tpp_scroll_fsm_t *scroll) {
    scroll_fsm_reset_to_idle(scroll);
    scroll->cancel_memory.has_dir = false;
}

static bool scroll_cancel_memory_active(const tpp_momentum_params_t *mom_params,
                                        const tpp_scroll_cancel_memory_t *cancel_memory,
                                        uint64_t t_ns) {
    return cancel_memory->has_dir &&
           mom_params->reversal_window_s > 0.0 &&
           tpp_ns_diff_s(t_ns, cancel_memory->cancel_ns) <= mom_params->reversal_window_s;
}

static const tpp_vec2_t *scroll_active_cancel_dir(const tpp_momentum_params_t *mom_params,
                                                  const tpp_scroll_fsm_t *scroll,
                                                  uint64_t t_ns) {
    return scroll_cancel_memory_active(mom_params, &scroll->cancel_memory, t_ns)
        ? &scroll->cancel_memory.dir : NULL;
}

static void scroll_fsm_launch_momentum(const tpp_momentum_params_t *mom_params,
                                       tpp_scroll_fsm_t *scroll,
                                       uint64_t t_ns,
                                       tpp_vec2_t raw_vel_mm_s,
                                       bool full_lift,
                                       tpp_log_ring_t *log) {
    bool cancel_active = scroll_cancel_memory_active(mom_params, &scroll->cancel_memory, t_ns);
    tpp_vec2_t cancel_dir = scroll->cancel_memory.dir;
    scroll->cancel_memory.has_dir = false;

    double raw_speed = hypot(raw_vel_mm_s.x, raw_vel_mm_s.y);
    if (!isfinite(raw_speed) || raw_speed < mom_params->min_raw_mm_s) return;

    if (mom_params->axis_lock_ratio > 0.0) {
        double abs_vx = fabs(raw_vel_mm_s.x);
        double abs_vy = fabs(raw_vel_mm_s.y);
        if (abs_vx < mom_params->axis_lock_ratio * abs_vy) raw_vel_mm_s.x = 0.0;
        else if (abs_vy < mom_params->axis_lock_ratio * abs_vx) raw_vel_mm_s.y = 0.0;
        raw_speed = hypot(raw_vel_mm_s.x, raw_vel_mm_s.y);
        if (raw_speed < mom_params->min_raw_mm_s) return;
    }

    double launch_gain = eval_curve(&mom_params->curve, raw_speed) * mom_params->boost_high;
    if (cancel_active && mom_params->reversal_scale > 0.0) {
        if (raw_vel_mm_s.x * cancel_dir.x + raw_vel_mm_s.y * cancel_dir.y < 0.0) {
            launch_gain *= mom_params->reversal_scale;
        }
    }
    if (!isfinite(launch_gain) || launch_gain <= 0.0) return;

    tpp_vec2_t peak = { raw_vel_mm_s.x * launch_gain, raw_vel_mm_s.y * launch_gain };
    double peak_speed_pt_s = hypot(peak.x, peak.y);
    if (mom_params->max_speed_pt_s > 0.0 && peak_speed_pt_s > mom_params->max_speed_pt_s) {
        double clamp_scale = mom_params->max_speed_pt_s / peak_speed_pt_s;
        peak.x *= clamp_scale;
        peak.y *= clamp_scale;
        peak_speed_pt_s = mom_params->max_speed_pt_s;
    }

    double stop_speed_pt_s = momentum_stop_floor(mom_params);
    if (!isfinite(peak_speed_pt_s) || !(peak_speed_pt_s >= stop_speed_pt_s)) return;

    scroll_fsm_clear_payload(scroll);
    scroll->state = (mom_params->ramp_s > 1e-6)
        ? TPP_SCROLL_MOMENTUM_RAMP : TPP_SCROLL_MOMENTUM_COAST;
    tpp_scroll_momentum_t *mom = &scroll->payload.momentum;
    mom->saw_full_lift = full_lift;
    mom->emitted_began = false;
    mom->start_ns = t_ns;
    mom->last_step_ns = t_ns;
    mom->vel_pt_s = peak;

    if (tpp_log_ring_enabled(log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_SCROLL)) {
        tpp_log_record_t rec = tpp_log_make_record(
            t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_SCROLL,
            TPP_LOG_SCROLL_MOMENTUM_LAUNCH, TPP_LOG_CONTACT_ID_NONE);
        rec.data.momentum.vx_pt_s = peak.x;
        rec.data.momentum.vy_pt_s = peak.y;
        rec.data.momentum.speed_pt_s = peak_speed_pt_s;
        rec.data.momentum.reason = 0U;
        tpp_log_ring_push(log, &rec);
    }
}

static void scroll_fsm_cancel_momentum(tpp_scroll_fsm_t *scroll,
                                       tpp_log_ring_t *log,
                                       uint64_t t_ns,
                                       uint32_t reason,
                                       bool save_cancel_memory,
                                       int32_t *phase_out) {
    if (!scroll_state_is_momentum(scroll->state)) return;
    tpp_scroll_momentum_t *mom = &scroll->payload.momentum;
    bool had_began = mom->emitted_began;
    tpp_vec2_t prev_vel = mom->vel_pt_s;
    double prev_speed_pt_s = hypot(prev_vel.x, prev_vel.y);
    scroll_fsm_stop_momentum(scroll);
    if (save_cancel_memory && prev_speed_pt_s > 1e-6) {
        scroll->cancel_memory.has_dir = true;
        scroll->cancel_memory.cancel_ns = t_ns;
        scroll->cancel_memory.dir.x = prev_vel.x / prev_speed_pt_s;
        scroll->cancel_memory.dir.y = prev_vel.y / prev_speed_pt_s;
    }
    if (tpp_log_ring_enabled(log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_SCROLL)) {
        tpp_log_record_t rec = tpp_log_make_record(
            t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_SCROLL,
            TPP_LOG_SCROLL_MOMENTUM_CANCEL, TPP_LOG_CONTACT_ID_NONE);
        rec.data.momentum.vx_pt_s = prev_vel.x;
        rec.data.momentum.vy_pt_s = prev_vel.y;
        rec.data.momentum.speed_pt_s = prev_speed_pt_s;
        rec.data.momentum.reason = reason;
        tpp_log_ring_push(log, &rec);
    }
    if (phase_out && had_began) {
        *phase_out = TPP_MODEL_PHASE_CANCELLED;
    }
}

static void scroll_fsm_check_momentum_cancel(tpp_scroll_fsm_t *scroll,
                                             tpp_log_ring_t *log,
                                             uint64_t t_ns,
                                             int n_eligible,
                                             int32_t *phase_out) {
    if (!scroll_state_is_momentum(scroll->state)) return;
    tpp_scroll_momentum_t *mom = &scroll->payload.momentum;
    if (n_eligible == 0) {
        mom->saw_full_lift = true;
    }
    bool past_debounce =
        (t_ns > mom->start_ns && (t_ns - mom->start_ns) > TPP_MODEL_CANCEL_DEBOUNCE_NS);
    if (n_eligible >= 2 || (n_eligible >= 1 && mom->saw_full_lift && past_debounce)) {
        scroll_fsm_cancel_momentum(scroll, log, t_ns, TPP_SCROLL_STOP_TOUCH_CAUGHT,
                                   true, phase_out);
    }
}

/* ============================================================================
 * Internal entry points
 * ============================================================================ */

void tpp_model_notify_click(tpp_model_t *model, uint64_t t_ns, bool pressed) {
    if (!model) return;
    model->ptr.button_down = pressed;
    if (pressed) {
        model->ptr.click_down_ns = t_ns;
        if (model->mode == TPP_MODE_POINTER &&
            (model->ptr.state == TPP_PTR_TOUCHDOWN_LOCKED ||
             !model->ptr.track.has_speed ||
             model->ptr.track.speed_ema_mm_s < TPP_MODEL_CLICK_LOCK_MAX_SPEED_MM_S)) {
            model->ptr.state = TPP_PTR_CLICK_LOCKED;
            model->ptr.track.anchor_mm = model->ptr.track.prev_pos_mm;
        }
    } else {
        model->ptr.click_down_ns = 0;
        if (model->ptr.state == TPP_PTR_CLICK_LOCKED) {
            model->ptr.state = TPP_PTR_TRACKING;
            model->ptr.track.anchor_mm = model->ptr.track.prev_pos_mm;
        }
    }
}

void tpp_model_feed_frame_hw(tpp_model_t *model,
                             uint64_t t_ns,
                             uint64_t hw_t_ns,
                             const tpp_contact_t *contacts,
                             int n_contacts,
                             tpp_model_output_t *out) {
    if (!model || !out) return;
    if (!contacts || n_contacts < 0) n_contacts = 0;
    memset(out, 0, sizeof(*out));

    bool scroll_active = scroll_state_is_active(model->scroll.state);
    bool pinch_active = scroll_state_is_pinch_active(model->scroll.state);
    bool allow_new_resting_thumb = !multifinger_drag_is_holding(model->multifinger_drag.state) &&
                                   !pinch_active;
    tpp_tracked_contact_t eligible[TPP_MAX_CONTACTS];
    int n_eligible = 0;
    contact_tracker_update(&model->geometry, &model->params.palm, &model->params.smooth,
                           model->scroll_method, model->bottom_button_areas,
                           scroll_active, allow_new_resting_thumb,
                           &model->contacts, t_ns, hw_t_ns, contacts, n_contacts,
                           model->log, model->pre_logged_palm_ids, &model->n_pre_logged_palm_ids,
                           eligible, &n_eligible);
    drop_unpaired_edge_scroll(eligible, &n_eligible);

    out->multifinger_drag_event = (int32_t)multifinger_drag_fsm_transition(
        model, t_ns, hw_t_ns, scroll_active || pinch_active, eligible, n_eligible);

    tpp_mode_t next_mode = route_mode(&model->geometry, &model->params.palm,
                                      &model->params.pinch, model->scroll_method,
                                      model->pinch_enabled, pinch_active,
                                      model->multifinger_drag.state,
                                      model->log, t_ns,
                                      eligible, &n_eligible);
    model->eligible_fingers = n_eligible;

    /* Run after route_mode so wide-span palm pairs do not cancel momentum. */
    scroll_fsm_check_momentum_cancel(&model->scroll, model->log, t_ns, n_eligible,
                                     &out->momentum_phase);

    tpp_effective_deadbands_t eff_deadband = resolve_effective_deadbands(model);

    bool was_scroll_mode = (model->mode == TPP_MODE_TWO_FINGER ||
                            model->mode == TPP_MODE_EDGE_SCROLL);
    if (was_scroll_mode && next_mode != model->mode) {
        tpp_scroll_release_t release =
            scroll_fsm_exit(&model->params.scroll, &model->params.friction, &model->params.momentum,
                            eff_deadband.reversal_cushion_mm,
                            model->scroll_friction_smooth_tau_s,
                            model->scroll_natural_sign, &model->scroll,
                            hw_t_ns, contacts, n_contacts, out);
        bool can_launch = (model->mode == TPP_MODE_EDGE_SCROLL)
            ? (n_eligible == 0)
            : (n_eligible <= 1);
        if (release.released && can_launch) {
            scroll_fsm_launch_momentum(&model->params.momentum, &model->scroll, t_ns,
                                       release.raw_vel_mm_s, n_eligible == 0, model->log);
        } else if (!scroll_state_is_momentum(model->scroll.state)) {
            model->scroll.cancel_memory.has_dir = false;
        }
    }
    if (next_mode != TPP_MODE_POINTER) {
        pointer_fsm_reset(&model->ptr);
    }
    if (next_mode != TPP_MODE_GESTURE) {
        gesture_fsm_reset(&model->gesture);
    }

    tpp_mode_t prev_mode = model->mode;
    model->mode = next_mode;
    if (prev_mode != next_mode &&
        tpp_log_ring_enabled(model->log, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_SCROLL)) {
        tpp_log_record_t rec = tpp_log_make_record(
            t_ns, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_SCROLL,
            TPP_LOG_MODE_CHANGED, TPP_LOG_CONTACT_ID_NONE);
        rec.data.state_change.from_state = map_log_mode(prev_mode);
        rec.data.state_change.to_state = map_log_mode(next_mode);
        rec.data.state_change.fingers = n_eligible;
        tpp_log_ring_push(model->log, &rec);
    }

    const tpp_vec2_t *cancel_dir =
        scroll_active_cancel_dir(&model->params.momentum, &model->scroll, t_ns);

    switch (model->mode) {
        case TPP_MODE_POINTER: {
            bool second_landing =
                (model->scroll_method == TPP_SCROLL_TWO_FINGER) &&
                has_second_finger_landing(&model->geometry, &model->params.palm,
                                          model->bottom_button_areas, &model->contacts,
                                          &eligible[0].contact, contacts, n_contacts);
            pointer_fsm_step(&model->params.ptr, model->accel_profile, &eff_deadband,
                             &model->ptr, t_ns, hw_t_ns,
                             &eligible[0].contact, second_landing, out);
            break;
        }
        case TPP_MODE_TWO_FINGER:
            contact_tracker_mark_two_finger_lockout(&model->contacts,
                                                    eligible[0].contact.id,
                                                    eligible[1].contact.id);
            two_finger_fsm_step(&model->geometry, &model->params.palm,
                                &model->params.scroll, &model->params.friction,
                                &model->params.momentum, &model->params.pinch, &eff_deadband,
                                model->scroll_friction_smooth_tau_s,
                                model->scroll_method, model->pinch_enabled,
                                model->scroll_natural_sign, &model->scroll, t_ns, hw_t_ns,
                                &eligible[0], &eligible[1], cancel_dir, model->log, out);
            break;
        case TPP_MODE_EDGE_SCROLL:
            edge_scroll_fsm_step(&model->params.scroll, &model->params.friction,
                                 &model->params.momentum, &eff_deadband,
                                 model->scroll_friction_smooth_tau_s,
                                 model->scroll_natural_sign, &model->scroll, hw_t_ns,
                                 &eligible[0], cancel_dir, out);
            break;
        case TPP_MODE_GESTURE:
            gesture_fsm_step(&model->gesture, eligible, n_eligible, out);
            break;
        case TPP_MODE_MULTIFINGER_DRAG:
            multifinger_drag_fsm_track(&model->params.ptr, model->accel_profile,
                                       eff_deadband.reversal_cushion_mm,
                                       &model->multifinger_drag, hw_t_ns,
                                       eligible, n_eligible, out);
            break;
        case TPP_MODE_IDLE:
            break;
    }

    bool in_mom = scroll_state_is_momentum(model->scroll.state);
    out->in_momentum = in_mom;
    out->momentum_speed_pt_s = in_mom
        ? hypot(model->scroll.payload.momentum.vel_pt_s.x,
                model->scroll.payload.momentum.vel_pt_s.y)
        : 0.0;
}

void tpp_model_step_momentum(tpp_model_t *model, uint64_t now_ns, tpp_model_output_t *out) {
    if (!model || !out) return;
    memset(out, 0, sizeof(*out));
    tpp_scroll_fsm_t *scroll = &model->scroll;
    const tpp_momentum_params_t *mom_params = &model->params.momentum;

    if (!scroll_state_is_momentum(scroll->state)) {
        return;
    }

    tpp_scroll_momentum_t *mom = &scroll->payload.momentum;
    if (now_ns <= mom->last_step_ns) {
        out->in_momentum = true;
        out->momentum_speed_pt_s = hypot(mom->vel_pt_s.x, mom->vel_pt_s.y);
        return;
    }

    double prev_elapsed_s = tpp_ns_diff_s(mom->last_step_ns, mom->start_ns);
    double dt_total_s = tpp_ns_diff_s(now_ns, mom->last_step_ns);
    if (dt_total_s > TPP_MODEL_MAX_DT_S) dt_total_s = TPP_MODEL_MAX_DT_S;
    mom->last_step_ns = now_ns;

    double stop_speed_pt_s = momentum_stop_floor(mom_params);
    double speed = hypot(mom->vel_pt_s.x, mom->vel_pt_s.y);
    if (!isfinite(speed) || !(speed >= stop_speed_pt_s)) {
        bool had_began = mom->emitted_began;
        scroll_fsm_stop_momentum(scroll);
        if (had_began) out->momentum_phase = TPP_MODEL_PHASE_ENDED;
        return;
    }

    double dir_x = mom->vel_pt_s.x / speed;
    double dir_y = mom->vel_pt_s.y / speed;
    double distance_pt = 0.0;

    /* Sub-step at <= 2 ms and split at momentum.ramp_s so distance stays rate-independent. */
    double remaining_dt_s = dt_total_s;
    double elapsed_s = prev_elapsed_s;
    bool stopped = false;

    while (remaining_dt_s > 1e-9 && !stopped) {
        double substep_s = (remaining_dt_s > TPP_MODEL_MOMENTUM_MAX_SUBSTEP_S)
            ? TPP_MODEL_MOMENTUM_MAX_SUBSTEP_S : remaining_dt_s;

        if (scroll->state == TPP_SCROLL_MOMENTUM_RAMP) {
            double to_boundary = mom_params->ramp_s - elapsed_s;
            if (to_boundary <= 1e-9) {
                scroll->state = TPP_SCROLL_MOMENTUM_COAST;
                continue;
            }
            if (substep_s > to_boundary) {
                substep_s = to_boundary;
            }
            double scale_start = momentum_ramp_scale(mom_params, speed, elapsed_s);
            double scale_end = momentum_ramp_scale(mom_params, speed, elapsed_s + substep_s);
            distance_pt += speed * 0.5 * (scale_start + scale_end) * substep_s;
            elapsed_s += substep_s;
            remaining_dt_s -= substep_s;
            if (elapsed_s >= mom_params->ramp_s - 1e-9) {
                scroll->state = TPP_SCROLL_MOMENTUM_COAST;
            }
        } else {
            double decel_start = momentum_decel_pt_s2(mom_params, speed);
            double speed_mid = speed - 0.5 * decel_start * substep_s;
            if (speed_mid <= 0.0) speed_mid = 0.0;
            double decel_mid = (speed_mid > 0.0)
                ? momentum_decel_pt_s2(mom_params, speed_mid) : decel_start;
            double speed_next = speed - decel_mid * substep_s;
            if (speed_next < stop_speed_pt_s) {
                if (decel_mid > 1e-6 && speed > stop_speed_pt_s) {
                    double stop_substep_s = (speed - stop_speed_pt_s) / decel_mid;
                    if (stop_substep_s > substep_s) stop_substep_s = substep_s;
                    distance_pt += 0.5 * (speed + stop_speed_pt_s) * stop_substep_s;
                }
                speed = 0.0;
                stopped = true;
                break;
            }
            distance_pt += 0.5 * (speed + speed_next) * substep_s;
            speed = speed_next;
            elapsed_s += substep_s;
            remaining_dt_s -= substep_s;
        }
    }

    tpp_vec2_t delta_pt = { dir_x * distance_pt, dir_y * distance_pt };
    tpp_vec2_t emitted =
        emit_scroll_delta(model->params.scroll.quantize_integers, &mom->remainder_pt, delta_pt);
    out->scroll_dx_pt = emitted.x;
    out->scroll_dy_pt = emitted.y;

    if (stopped) {
        bool had_began = mom->emitted_began;
        scroll_fsm_stop_momentum(scroll);
        out->in_momentum = false;
        out->momentum_speed_pt_s = 0.0;
        if (had_began) out->momentum_phase = TPP_MODEL_PHASE_ENDED;
        return;
    }

    mom->vel_pt_s.x = dir_x * speed;
    mom->vel_pt_s.y = dir_y * speed;
    out->in_momentum = true;
    out->momentum_speed_pt_s = speed;
    if (!mom->emitted_began) {
        mom->emitted_began = true;
        out->momentum_phase = TPP_MODEL_PHASE_BEGAN;
    } else {
        out->momentum_phase = TPP_MODEL_PHASE_CHANGED;
    }
}

void tpp_model_cancel_scroll(tpp_model_t *model) {
    if (!model) return;
    switch (model->scroll.state) {
    case TPP_SCROLL_HOLD_TWO_FINGER_NORMAL:
    case TPP_SCROLL_HOLD_TWO_FINGER_BEZEL:
        if (model->scroll_method != TPP_SCROLL_TWO_FINGER && model->pinch_enabled) {
            model->scroll.state = TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY;
            return;
        }
        scroll_fsm_reset_to_idle(&model->scroll);
        break;
    case TPP_SCROLL_HOLD_EDGE:
    case TPP_SCROLL_ACTIVE_TWO_FINGER:
    case TPP_SCROLL_ACTIVE_EDGE:
        scroll_fsm_reset_to_idle(&model->scroll);
        break;
    case TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY:
    case TPP_SCROLL_ACTIVE_PINCH:
    case TPP_SCROLL_IDLE:
    case TPP_SCROLL_MOMENTUM_RAMP:
    case TPP_SCROLL_MOMENTUM_COAST:
        return;
    }
    if (model->mode == TPP_MODE_TWO_FINGER || model->mode == TPP_MODE_EDGE_SCROLL) {
        model->mode = TPP_MODE_IDLE;
    }
}

void tpp_model_cancel_pinch(tpp_model_t *model) {
    if (!model) return;
    switch (model->scroll.state) {
    case TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY:
    case TPP_SCROLL_ACTIVE_PINCH:
        scroll_fsm_reset_to_idle(&model->scroll);
        if (model->mode == TPP_MODE_TWO_FINGER) {
            model->mode = TPP_MODE_IDLE;
        }
        break;
    case TPP_SCROLL_IDLE:
    case TPP_SCROLL_HOLD_TWO_FINGER_NORMAL:
    case TPP_SCROLL_HOLD_TWO_FINGER_BEZEL:
    case TPP_SCROLL_HOLD_EDGE:
    case TPP_SCROLL_ACTIVE_TWO_FINGER:
    case TPP_SCROLL_ACTIVE_EDGE:
    case TPP_SCROLL_MOMENTUM_RAMP:
    case TPP_SCROLL_MOMENTUM_COAST:
        break;
    }
}

void tpp_model_cancel_momentum(tpp_model_t *model,
                               uint64_t t_ns,
                               uint32_t reason,
                               tpp_model_output_t *out) {
    if (out) memset(out, 0, sizeof(*out));
    if (!model) return;
    scroll_fsm_cancel_momentum(&model->scroll, model->log, t_ns, reason,
                               false, out ? &out->momentum_phase : NULL);
}

tpp_multifinger_drag_event_t tpp_model_step_multifinger_drag(tpp_model_t *model, uint64_t now_ns) {
    if (!model) return TPP_MULTIFINGER_DRAG_EVENT_NONE;

    switch (model->multifinger_drag.state) {
    case TPP_MULTIFINGER_DRAG_STATE_IDLE:
    case TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT:
    case TPP_MULTIFINGER_DRAG_STATE_ARMED:
    case TPP_MULTIFINGER_DRAG_STATE_ACTIVE:
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;

    case TPP_MULTIFINGER_DRAG_STATE_LIFT_DEBOUNCE:
        if (multifinger_drag_debounce_expired(model, now_ns)) {
            contact_tracker_clear_two_finger_lockout(&model->contacts, NULL, 0);
            multifinger_drag_set_state(model, now_ns, model->eligible_fingers,
                                       TPP_MULTIFINGER_DRAG_STATE_IDLE);
            return TPP_MULTIFINGER_DRAG_EVENT_END_CONSUME_TOUCH;
        }
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;

    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RELEASE:
        if (multifinger_drag_wait_release_expired(model, now_ns)) {
            multifinger_drag_set_state(model, now_ns, 0, TPP_MULTIFINGER_DRAG_STATE_IDLE);
            return TPP_MULTIFINGER_DRAG_EVENT_END;
        }
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;

    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RESUME:
        if (multifinger_drag_wait_resume_expired(model, now_ns)) {
            multifinger_drag_set_state(model, now_ns, model->eligible_fingers,
                                       TPP_MULTIFINGER_DRAG_STATE_IDLE);
            return TPP_MULTIFINGER_DRAG_EVENT_END_CONSUME_TOUCH;
        }
        return TPP_MULTIFINGER_DRAG_EVENT_NONE;
    }

    return TPP_MULTIFINGER_DRAG_EVENT_NONE;
}

void tpp_model_cancel_multifinger_drag(tpp_model_t *model, bool has_contacts) {
    if (!model || model->multifinger_drag.state == TPP_MULTIFINGER_DRAG_STATE_IDLE) {
        return;
    }
    bool lock_out = has_contacts &&
                    (model->multifinger_drag_mode != TPP_MULTIFINGER_DRAG_NONE);
    multifinger_drag_set_state(model, 0ULL, model->eligible_fingers,
                               lock_out ? TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT
                                        : TPP_MULTIFINGER_DRAG_STATE_IDLE);
}

void tpp_model_cancel_multifinger_drag_if_armed(tpp_model_t *model) {
    if (!model || model->multifinger_drag.state != TPP_MULTIFINGER_DRAG_STATE_ARMED) {
        return;
    }
    multifinger_drag_set_state(model, 0ULL, model->eligible_fingers,
                               TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT);
}

tpp_multifinger_drag_event_t tpp_model_set_multifinger_drag(tpp_model_t *model,
                                                            tpp_multifinger_drag_t mode,
                                                            double timeout_s,
                                                            bool has_contacts) {
    if (!model) return TPP_MULTIFINGER_DRAG_EVENT_NONE;
    model->multifinger_drag_timeout_s =
        (isfinite(timeout_s) && timeout_s > 0.0) ? timeout_s : 0.0;

    if (mode != model->multifinger_drag_mode) {
        bool was_holding = multifinger_drag_is_holding(model->multifinger_drag.state);
        model->multifinger_drag_mode = mode;
        tpp_model_cancel_multifinger_drag(model, has_contacts);
        return was_holding ? TPP_MULTIFINGER_DRAG_EVENT_END : TPP_MULTIFINGER_DRAG_EVENT_NONE;
    }

    if (model->multifinger_drag_timeout_s <= 0.0 &&
        model->multifinger_drag.state == TPP_MULTIFINGER_DRAG_STATE_WAIT_RELEASE) {
        multifinger_drag_set_state(model, 0ULL, 0, TPP_MULTIFINGER_DRAG_STATE_IDLE);
        return TPP_MULTIFINGER_DRAG_EVENT_END;
    }
    return TPP_MULTIFINGER_DRAG_EVENT_NONE;
}

void tpp_model_set_scroll_friction_tau_s(tpp_model_t *model, double tau_s) {
    if (!model) return;
    double clamped = clamp_d(tau_s, 0.0, TPP_MAX_FRICTION_SMOOTH_TAU_S);
    if (clamped == model->scroll_friction_smooth_tau_s) return;
    model->scroll_friction_smooth_tau_s = clamped;
    if (scroll_state_is_active(model->scroll.state)) {
        tpp_scroll_active_t *active = &model->scroll.payload.active;
        scroll_friction_reset(&active->friction, active->prev_centroid_mm);
        active->anchor_mm = active->prev_centroid_mm;
    }
}

bool tpp_model_scroll_active(const tpp_model_t *model) {
    return (model != NULL && scroll_state_is_active(model->scroll.state));
}

bool tpp_model_pinch_active(const tpp_model_t *model) {
    return (model != NULL && scroll_state_is_pinch_active(model->scroll.state));
}

bool tpp_model_in_momentum(const tpp_model_t *model) {
    return (model != NULL && scroll_state_is_momentum(model->scroll.state));
}

bool tpp_model_multifinger_drag_needs_tick(const tpp_model_t *model) {
    if (!model) return false;
    switch (model->multifinger_drag.state) {
    case TPP_MULTIFINGER_DRAG_STATE_LIFT_DEBOUNCE:
    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RELEASE:
    case TPP_MULTIFINGER_DRAG_STATE_WAIT_RESUME:
        return true;
    case TPP_MULTIFINGER_DRAG_STATE_IDLE:
    case TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT:
    case TPP_MULTIFINGER_DRAG_STATE_ARMED:
    case TPP_MULTIFINGER_DRAG_STATE_ACTIVE:
        return false;
    }
    return false;
}

bool tpp_model_pointer_tracking(const tpp_model_t *model) {
    return (model != NULL && model->ptr.state == TPP_PTR_TRACKING);
}

int tpp_model_eligible_fingers(const tpp_model_t *model) {
    return model ? model->eligible_fingers : 0;
}

void tpp_model_mark_contact_palm_locked(tpp_model_t *model, int32_t contact_id) {
    if (!model) return;
    int idx = find_slot(&model->contacts, contact_id);
    if (idx >= 0) {
        model->contacts.slots[idx].role = TPP_ROLE_PALM_LOCKED;
        return;
    }
    /* Contact has not reached contact_tracker_update yet; remember so its first frame
     * does not emit a duplicate FW_PALM log after async telemetry already logged it.
     */
    for (int i = 0; i < model->n_pre_logged_palm_ids; i++) {
        if (model->pre_logged_palm_ids[i] == contact_id) return;
    }
    if (model->n_pre_logged_palm_ids < TPP_MAX_CONTACTS) {
        model->pre_logged_palm_ids[model->n_pre_logged_palm_ids++] = contact_id;
    }
}

bool tpp_model_has_contact(const tpp_model_t *model, int32_t contact_id) {
    return model != NULL && find_slot(&model->contacts, contact_id) >= 0;
}

bool tpp_model_contact_is_tap_eligible(const tpp_model_t *model, int32_t contact_id) {
    if (!model) return false;
    int idx = find_slot(&model->contacts, contact_id);
    if (idx < 0) return false;
    return role_is_tap_eligible(model->contacts.slots[idx].role);
}

bool tpp_model_contact_is_not_palm_locked(const tpp_model_t *model, int32_t contact_id) {
    if (!model) return false;
    int idx = find_slot(&model->contacts, contact_id);
    if (idx < 0) return false;
    return role_is_not_palm_locked(model->contacts.slots[idx].role);
}

int tpp_model_collect_palm_locked_ids(const tpp_model_t *model, int32_t *out_ids, int max_ids) {
    if (!model || !out_ids || max_ids <= 0) return 0;
    int count = 0;
    for (int i = 0; i < model->contacts.count && count < max_ids; i++) {
        if (model->contacts.slots[i].role == TPP_ROLE_PALM_LOCKED) {
            out_ids[count++] = model->contacts.slots[i].id;
        }
    }
    return count;
}
