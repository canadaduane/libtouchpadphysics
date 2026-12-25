#include "physics_model_internal.h"

#include <math.h>
#include <string.h>

/* ============================================================================
 * Stateless math helpers
 * ============================================================================ */

static double clamp_d(double v, double lo, double hi) {
    if (!isfinite(v) || v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static double ns_diff_s(uint64_t later_ns, uint64_t earlier_ns) {
    return (later_ns > earlier_ns) ? (double)(later_ns - earlier_ns) / 1e9 : 0.0;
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

static void update_speed_ema(bool *has_speed, double *ema, double inst_v, double dt_s, double tau_s) {
    if (!*has_speed) {
        *ema = inst_v;
        *has_speed = true;
    } else {
        *ema = zoh_1pole(*ema, inst_v, dt_s, tau_s);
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
    double r = dt_s / tau_s;
    double k = exp(-r);
    tpp_vec2_t prev1 = *stage1;
    stage2->x = target.x + (stage2->x - target.x) * k + (prev1.x - target.x) * r * k;
    stage2->y = target.y + (stage2->y - target.y) * k + (prev1.y - target.y) * r * k;
    stage1->x = target.x + (prev1.x - target.x) * k;
    stage1->y = target.y + (prev1.y - target.y) * k;
}

static double eval_curve(const tpp_curve_t *c, double speed_mm_s) {
    double base = (c->out_dpi / 25.4) * c->lin;
    if (!isfinite(speed_mm_s) || speed_mm_s <= 0.0) return base;
    double x = (speed_mm_s / 25.4) * c->x_scale;
    if (x < 1e-6) return base;

    double y;
    if (x <= c->tlin) {
        double px = c->par * x;
        double cx = c->cub * x;
        y = c->lin * x + px * px + cx * cx * cx;
    } else {
        double pt = c->par * c->tlin;
        double ct = c->cub * c->tlin;
        double y0 = c->lin * c->tlin + pt * pt + ct * ct * ct;
        double m = c->lin + 2.0 * c->par * c->par * c->tlin +
                   3.0 * c->cub * c->cub * c->cub * c->tlin * c->tlin;
        if (x <= c->troot) {
            y = y0 + m * (x - c->tlin);
        } else {
            double y1 = y0 + m * (c->troot - c->tlin);
            double rad = y1 * y1 + 2.0 * m * y1 * (x - c->troot);
            y = (rad > 0.0) ? sqrt(rad) : 0.0;
        }
    }
    double g = (c->out_dpi / 25.4) * (y / x);
    return clamp_d(g, base, c->max_gain);
}

/* Per-axis deadband box: forward motion passes 1:1 and reversals absorb 2*h. */
static tpp_vec2_t apply_axis_deadband(tpp_vec2_t pos, tpp_vec2_t *anchor, double half_width_mm) {
    double h = (half_width_mm > 0.0) ? half_width_mm : 0.0;
    double rx = pos.x - anchor->x;
    double ry = pos.y - anchor->y;
    tpp_vec2_t step = { 0.0, 0.0 };
    if (rx > h) {
        step.x = rx - h;
        anchor->x += step.x;
    } else if (rx < -h) {
        step.x = rx + h;
        anchor->x += step.x;
    }
    if (ry > h) {
        step.y = ry - h;
        anchor->y += step.y;
    } else if (ry < -h) {
        step.y = ry + h;
        anchor->y += step.y;
    }
    return step;
}

static double eval_scroll_gain(const tpp_scroll_params_t *sc_p, double speed_mm_s) {
    double g = eval_curve(&sc_p->curve, speed_mm_s);
    if (sc_p->low_rate_pt_s > 0.0 && isfinite(speed_mm_s) && speed_mm_s > 1e-4) {
        double ramp = (sc_p->low_knee_mm_s > 1e-4)
            ? clamp_d(speed_mm_s / sc_p->low_knee_mm_s, 0.0, 1.0)
            : 1.0;
        double r_floor = sc_p->low_rate_pt_s * ramp;
        double r_base = g * speed_mm_s;
        /* Smooth L_3 blend joins the low-speed rate floor to scroll.curve without a dip. */
        double r_max = (r_floor > r_base) ? r_floor : r_base;
        double r_min = (r_floor > r_base) ? r_base : r_floor;
        double r_blend = (r_max > 0.0)
            ? r_max * pow(1.0 + pow(r_min / r_max, 3.0), 1.0 / 3.0)
            : 0.0;
        g = fmin(r_blend / speed_mm_s, sc_p->curve.max_gain);
    }
    return g;
}

static double momentum_decel_pt_s2(const tpp_momentum_params_t *mom_p, double speed_pt_s) {
    double tau_s = mom_p->tau_s;
    if (mom_p->tau_tail_s > 0.0 &&
        mom_p->tau_v_hi_pt_s > mom_p->tau_v_lo_pt_s) {
        double u = smoothstep(mom_p->tau_v_lo_pt_s, mom_p->tau_v_hi_pt_s, speed_pt_s);
        tau_s = mom_p->tau_tail_s + u * (tau_s - mom_p->tau_tail_s);
    }
    if (!(tau_s >= 1e-4)) tau_s = 1e-4;
    double decel = speed_pt_s / tau_s;
    if (mom_p->decel_max > 0.0 && decel > mom_p->decel_max) {
        decel = mom_p->decel_max;
    }
    return decel;
}

static double momentum_ramp_scale(const tpp_momentum_params_t *mom_p,
                                  double launch_speed_pt_s,
                                  double elapsed_s) {
    if (mom_p->ramp_s <= 1e-6 || elapsed_s >= mom_p->ramp_s) {
        return 1.0;
    }
    double u = clamp_d(elapsed_s / mom_p->ramp_s, 0.0, 1.0);
    double s0 = mom_p->ramp_start;
    if (mom_p->ramp_v_slope > 0.0 && launch_speed_pt_s > mom_p->ramp_v_knee_pt_s) {
        s0 += mom_p->ramp_v_slope * (launch_speed_pt_s - mom_p->ramp_v_knee_pt_s);
        if (mom_p->ramp_s0_max > 0.0 && s0 > mom_p->ramp_s0_max) {
            s0 = mom_p->ramp_s0_max;
        }
    }
    return s0 + (1.0 - s0) * u;
}

static tpp_vec2_t emit_scroll_delta(bool quantize_integers, tpp_vec2_t *rem, tpp_vec2_t delta_pt) {
    if (!quantize_integers) {
        return delta_pt;
    }
    rem->x += delta_pt.x;
    rem->y += delta_pt.y;
    tpp_vec2_t emitted = { trunc(rem->x), trunc(rem->y) };
    rem->x -= emitted.x;
    rem->y -= emitted.y;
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

static bool validate_curve(const tpp_curve_t *c) {
    if (!is_pos(c->x_scale) || !is_pos(c->out_dpi)) return false;
    if (!is_nonneg(c->lin) || !is_nonneg(c->par) || !is_nonneg(c->cub)) return false;
    if (!is_nonneg(c->tlin) || !isfinite(c->troot) || c->troot < c->tlin) return false;
    double base = (c->out_dpi / 25.4) * c->lin;
    if (!isfinite(base) || !isfinite(c->max_gain) || c->max_gain < base) return false;
    return true;
}

bool tpp_params_default(tpp_params_t *params, size_t params_size) {
    if (!params || params_size != sizeof(tpp_params_t)) return false;
    memset(params, 0, sizeof(*params));

    params->palm.edge_x_mm = 12.0;
    params->palm.max_size = 1.85;
    params->palm.pair_exempt_mm = 45.0;
    params->palm.scroll_max_span_mm = 65.0;

    params->ptr.touchdown_mm = 0.90;
    params->ptr.touchdown_fast_mm = 0.25;
    params->ptr.touchdown_v_lo = 15.0;
    params->ptr.touchdown_v_hi = 80.0;
    params->ptr.holdoff_s = 0.014;
    params->ptr.click_breakout_mm = 2.2;
    params->ptr.click_ramp_s = 0.24;
    params->ptr.bloom_rate = 4.5;
    params->ptr.bloom_max_mm_s = 35.0;
    params->ptr.breakout_mm = 0.1875;
    params->ptr.speed_ema_s = 0.00347; /* matches 0.90 per-frame weight at 125 Hz */
    params->ptr.curve.x_scale = 0.375;
    params->ptr.curve.out_dpi = 95.5;
    params->ptr.curve.lin = 0.94;
    params->ptr.curve.par = 1.00;
    params->ptr.curve.cub = 0.15;
    params->ptr.curve.tlin = 7.0;
    params->ptr.curve.troot = 17.0;
    params->ptr.curve.max_gain = 40.0;

    params->scroll.touchdown_mm = 1.62;
    params->scroll.holdoff_s = 0.016;
    params->scroll.bezel_top_mm = 1.9;
    params->scroll.bezel_side_mm = 0.8;
    params->scroll.bezel_bottom_mm = 1.0;
    params->scroll.bezel_swipe_y_mm = 1.4;
    params->scroll.bezel_swipe_orig_mm = 1.35;
    params->scroll.bezel_swipe_dt_s = 0.014;
    params->scroll.bezel_swipe_v_mm_s = 21.0;
    params->scroll.bezel_holdoff_s = 0.122;
    params->scroll.breakout_mm = 0.1875;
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
    params->momentum.ramp_v_knee_pt_s = 4000.0;
    params->momentum.ramp_v_slope = 0.00010;
    params->momentum.ramp_s0_max = 1.60;
    params->momentum.tau_s = 0.204;
    params->momentum.tau_tail_s = 0.134;
    params->momentum.tau_v_lo_pt_s = 55.0;
    params->momentum.tau_v_hi_pt_s = 260.0;
    params->momentum.decel_max = 19500.0;
    params->momentum.stop_pt_s = 11.0;
    params->momentum.curve.x_scale = 0.255;
    params->momentum.curve.out_dpi = 99.0;
    params->momentum.curve.lin = 1.180;
    params->momentum.curve.par = 1.46;
    params->momentum.curve.cub = 0.0;
    params->momentum.curve.tlin = 1.45;
    params->momentum.curve.troot = 2.12;
    params->momentum.curve.max_gain = 60.0;
    return true;
}

bool tpp_params_validate(const tpp_params_t *p) {
    if (!p) return false;

    const tpp_palm_params_t *palm = &p->palm;
    if (!is_nonneg(palm->edge_x_mm) ||
        !is_nonneg(palm->max_size) ||
        !is_nonneg(palm->pair_exempt_mm) ||
        !is_nonneg(palm->scroll_max_span_mm)) {
        return false;
    }

    const tpp_pointer_params_t *ptr = &p->ptr;
    if (!is_nonneg(ptr->touchdown_mm) ||
        !is_nonneg(ptr->touchdown_fast_mm) ||
        !is_nonneg(ptr->touchdown_v_lo) ||
        !is_nonneg(ptr->touchdown_v_hi) ||
        ptr->touchdown_v_hi < ptr->touchdown_v_lo ||
        !is_nonneg(ptr->holdoff_s) ||
        !is_nonneg(ptr->click_breakout_mm) ||
        !is_nonneg(ptr->click_ramp_s) ||
        !is_nonneg(ptr->bloom_rate) ||
        !is_nonneg(ptr->bloom_max_mm_s) ||
        !is_nonneg(ptr->breakout_mm) ||
        !is_nonneg(ptr->speed_ema_s) ||
        !validate_curve(&ptr->curve)) {
        return false;
    }

    const tpp_scroll_params_t *sc = &p->scroll;
    if (!is_nonneg(sc->touchdown_mm) ||
        !is_nonneg(sc->holdoff_s) ||
        !is_nonneg(sc->bezel_top_mm) ||
        !is_nonneg(sc->bezel_side_mm) ||
        !is_nonneg(sc->bezel_bottom_mm) ||
        !is_nonneg(sc->bezel_swipe_y_mm) ||
        !is_nonneg(sc->bezel_swipe_orig_mm) ||
        !is_nonneg(sc->bezel_swipe_dt_s) ||
        !is_nonneg(sc->bezel_swipe_v_mm_s) ||
        !is_nonneg(sc->bezel_holdoff_s) ||
        !is_nonneg(sc->breakout_mm) ||
        !is_nonneg(sc->break_min_size) ||
        !is_nonneg(sc->peel_min_size) ||
        !is_nonneg(sc->speed_ema_s) ||
        !is_nonneg(sc->low_rate_pt_s) ||
        !is_nonneg(sc->low_knee_mm_s) ||
        !validate_curve(&sc->curve)) {
        return false;
    }

    const tpp_momentum_params_t *mom = &p->momentum;
    if (!is_nonneg(mom->min_raw_mm_s) ||
        !is_nonneg(mom->axis_lock_ratio) ||
        !is_nonneg(mom->launch_ema_s) ||
        !is_nonneg(mom->launch_slow_ema_s) ||
        !is_nonneg(mom->launch_slow_t_lo_s) ||
        !is_nonneg(mom->launch_slow_t_hi_s) ||
        mom->launch_slow_t_hi_s < mom->launch_slow_t_lo_s ||
        !is_nonneg(mom->boost_high) ||
        !is_nonneg(mom->reversal_scale) ||
        !is_nonneg(mom->reversal_window_s) ||
        !is_pos(mom->max_speed_pt_s) ||
        !is_nonneg(mom->ramp_s) ||
        !is_nonneg(mom->ramp_start) ||
        !is_nonneg(mom->ramp_v_knee_pt_s) ||
        !is_nonneg(mom->ramp_v_slope) ||
        !is_nonneg(mom->ramp_s0_max) ||
        !is_pos(mom->tau_s) ||
        !is_nonneg(mom->tau_tail_s) ||
        !is_nonneg(mom->tau_v_lo_pt_s) ||
        !is_nonneg(mom->tau_v_hi_pt_s) ||
        mom->tau_v_hi_pt_s < mom->tau_v_lo_pt_s ||
        !is_nonneg(mom->decel_max) ||
        !is_nonneg(mom->stop_pt_s) ||
        !validate_curve(&mom->curve)) {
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

void tpp_model_init(tpp_model_t *m,
                    double pad_width_mm,
                    double pad_height_mm,
                    bool natural_scroll,
                    const tpp_params_t *p) {
    if (!m) return;
    memset(m, 0, sizeof(*m));
    m->geometry.width_mm = (isfinite(pad_width_mm) && pad_width_mm > 0.0) ? pad_width_mm : 0.0;
    m->geometry.height_mm = (isfinite(pad_height_mm) && pad_height_mm > 0.0) ? pad_height_mm : 0.0;
    m->scroll_natural_sign = natural_scroll ? 1.0 : -1.0;
    if (p) {
        m->params = *p;
    } else {
        tpp_params_default(&m->params, sizeof(m->params));
    }
}

void tpp_model_init_macos_default(tpp_model_t *m) {
    if (!m) return;
    tpp_params_t p;
    tpp_params_default(&p, sizeof(p));
    p.scroll.quantize_integers = true;
    tpp_model_init(m, 156.0, 96.0, true, &p);
}

void tpp_model_set_natural_scroll(tpp_model_t *m, bool natural_scroll) {
    if (!m) return;
    m->scroll_natural_sign = natural_scroll ? 1.0 : -1.0;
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

static int find_slot(const tpp_contact_tracker_t *tr, int32_t id) {
    for (int i = 0; i < tr->count; i++) {
        if (tr->slots[i].id == id) return i;
    }
    return -1;
}

static tpp_contact_role_t prev_role_for(const tpp_contact_tracker_t *tr, int32_t id) {
    int idx = find_slot(tr, id);
    return (idx >= 0) ? tr->slots[idx].role : TPP_ROLE_ABSENT;
}

static bool contact_coords_valid(const tpp_contact_t *c) {
    return isfinite(c->x_mm) && isfinite(c->y_mm);
}

static double sanitize_size(double size) {
    return (isfinite(size) && size > 0.0) ? size : 0.0;
}

static bool is_in_side_palm_margin(const tpp_pad_geometry_t *geom,
                                   const tpp_palm_params_t *palm,
                                   const tpp_contact_t *c) {
    if (geom->width_mm <= 0.0 || palm->edge_x_mm <= 0.0) return false;
    return (c->x_mm < palm->edge_x_mm || c->x_mm > geom->width_mm - palm->edge_x_mm);
}

static double edge_distance_mm(const tpp_pad_geometry_t *geom, const tpp_contact_t *c) {
    double d = 1e9;
    if (geom->width_mm > 0.0) {
        if (c->x_mm < d) d = c->x_mm;
        if (geom->width_mm - c->x_mm < d) d = geom->width_mm - c->x_mm;
    }
    if (geom->height_mm > 0.0) {
        if (c->y_mm < d) d = c->y_mm;
        if (geom->height_mm - c->y_mm < d) d = geom->height_mm - c->y_mm;
    }
    return d;
}

static bool is_in_top_or_side_bezel(const tpp_pad_geometry_t *geom,
                                    const tpp_scroll_params_t *sc_p,
                                    const tpp_contact_t *c) {
    if (geom->height_mm > 0.0 && sc_p->bezel_top_mm > 0.0) {
        if ((geom->height_mm - c->y_mm) <= sc_p->bezel_top_mm) return true;
    }
    if (geom->width_mm > 0.0 && sc_p->bezel_side_mm > 0.0) {
        if (c->x_mm <= sc_p->bezel_side_mm ||
            (geom->width_mm - c->x_mm) <= sc_p->bezel_side_mm) {
            return true;
        }
    }
    return false;
}

static void contact_tracker_update(const tpp_pad_geometry_t *geom,
                                   const tpp_palm_params_t *palm,
                                   tpp_contact_tracker_t *tr,
                                   uint64_t hw_t_ns,
                                   const tpp_contact_t *contacts,
                                   int n_contacts,
                                   tpp_tracked_contact_t *eligible_out,
                                   int *n_eligible_out) {
    int touch_idx[TPP_MAX_CONTACTS];
    int n_touch = 0;
    for (int i = 0; i < n_contacts && n_touch < TPP_MAX_CONTACTS; i++) {
        if (tpp_contact_is_touching(contacts[i].state) && contact_coords_valid(&contacts[i])) {
            touch_idx[n_touch++] = i;
        }
    }

    bool paired[TPP_MAX_CONTACTS];
    memset(paired, 0, sizeof(paired));
    if (palm->pair_exempt_mm > 0.0 && n_touch >= 2) {
        for (int a = 0; a < n_touch; a++) {
            const tpp_contact_t *ca = &contacts[touch_idx[a]];
            double sz_a = sanitize_size(ca->size);
            if (prev_role_for(tr, ca->id) == TPP_ROLE_PALM_LOCKED) continue;
            if (palm->max_size > 0.0 && sz_a > palm->max_size) continue;
            for (int b = a + 1; b < n_touch; b++) {
                const tpp_contact_t *cb = &contacts[touch_idx[b]];
                double sz_b = sanitize_size(cb->size);
                if (prev_role_for(tr, cb->id) == TPP_ROLE_PALM_LOCKED) continue;
                if (palm->max_size > 0.0 && sz_b > palm->max_size) continue;
                if (hypot(ca->x_mm - cb->x_mm, ca->y_mm - cb->y_mm) <= palm->pair_exempt_mm) {
                    paired[a] = true;
                    paired[b] = true;
                }
            }
        }
    }

    tpp_contact_tracker_t next;
    memset(&next, 0, sizeof(next));
    int n_eligible = 0;

    /* Record touching contacts first so hover contacts cannot crowd them out. */
    for (int t = 0; t < n_touch && next.count < TPP_MAX_CONTACTS; t++) {
        tpp_contact_t c = contacts[touch_idx[t]];
        c.size = sanitize_size(c.size);

        int prev_i = find_slot(tr, c.id);
        tpp_contact_role_t prev_role = (prev_i >= 0) ? tr->slots[prev_i].role : TPP_ROLE_ABSENT;

        tpp_contact_slot_t slot;
        slot.id = c.id;
        slot.birth_y_mm = (prev_i >= 0) ? tr->slots[prev_i].birth_y_mm : c.y_mm;
        slot.birth_hw_ns = (prev_i >= 0) ? tr->slots[prev_i].birth_hw_ns : hw_t_ns;
        slot.entry_vy_mm_s = (prev_i >= 0) ? tr->slots[prev_i].entry_vy_mm_s : 0.0;

        bool first_touch = (prev_role == TPP_ROLE_ABSENT || prev_role == TPP_ROLE_PRE_TOUCH);
        if (first_touch) {
            double dt_b = ns_diff_s(hw_t_ns, slot.birth_hw_ns);
            slot.entry_vy_mm_s = (dt_b >= 0.002) ? ((c.y_mm - slot.birth_y_mm) / dt_b) : 0.0;
        }

        bool oversized = (palm->max_size > 0.0 && c.size > palm->max_size);
        bool in_edge = is_in_side_palm_margin(geom, palm, &c);

        if (oversized || prev_role == TPP_ROLE_PALM_LOCKED) {
            slot.role = TPP_ROLE_PALM_LOCKED;
        } else if (prev_role == TPP_ROLE_SCROLL_LOCKED_OUT) {
            slot.role = TPP_ROLE_SCROLL_LOCKED_OUT;
        } else if (!paired[t] && in_edge && (first_touch || prev_role == TPP_ROLE_PALM_EDGE)) {
            slot.role = TPP_ROLE_PALM_EDGE;
        } else {
            slot.role = TPP_ROLE_ACTIVE;
        }

        next.slots[next.count++] = slot;

        if (slot.role == TPP_ROLE_ACTIVE || slot.role == TPP_ROLE_SCROLL_LOCKED_OUT) {
            eligible_out[n_eligible].contact = c;
            eligible_out[n_eligible].role = slot.role;
            eligible_out[n_eligible].birth_y_mm = slot.birth_y_mm;
            eligible_out[n_eligible].entry_vy_mm_s = slot.entry_vy_mm_s;
            n_eligible++;
        }
    }

    for (int i = 0; i < n_contacts && next.count < TPP_MAX_CONTACTS; i++) {
        const tpp_contact_t *c = &contacts[i];
        if (!tpp_contact_is_hovering(c->state) || !contact_coords_valid(c)) continue;

        int prev_i = find_slot(tr, c->id);
        tpp_contact_role_t prev_role = (prev_i >= 0) ? tr->slots[prev_i].role : TPP_ROLE_ABSENT;

        tpp_contact_slot_t slot;
        slot.id = c->id;
        slot.birth_y_mm = (prev_i >= 0) ? tr->slots[prev_i].birth_y_mm : c->y_mm;
        slot.birth_hw_ns = (prev_i >= 0) ? tr->slots[prev_i].birth_hw_ns : hw_t_ns;
        slot.entry_vy_mm_s = (prev_i >= 0) ? tr->slots[prev_i].entry_vy_mm_s : 0.0;

        /* Keep palm lock and scroll lockout across brief hover bounces. */
        if (prev_role == TPP_ROLE_PALM_LOCKED || prev_role == TPP_ROLE_SCROLL_LOCKED_OUT) {
            slot.role = prev_role;
        } else {
            slot.role = TPP_ROLE_PRE_TOUCH;
        }
        next.slots[next.count++] = slot;
    }

    *tr = next;
    *n_eligible_out = n_eligible;
}

static void contact_tracker_mark_scroll_lockout(tpp_contact_tracker_t *tr, int32_t id0, int32_t id1) {
    for (int i = 0; i < tr->count; i++) {
        if ((tr->slots[i].id == id0 || tr->slots[i].id == id1) &&
            tr->slots[i].role == TPP_ROLE_ACTIVE) {
            tr->slots[i].role = TPP_ROLE_SCROLL_LOCKED_OUT;
        }
    }
}

static bool has_second_finger_landing(const tpp_pad_geometry_t *geom,
                                      const tpp_palm_params_t *palm,
                                      const tpp_contact_tracker_t *tr,
                                      const tpp_contact_t *primary,
                                      const tpp_contact_t *contacts,
                                      int n_contacts) {
    for (int i = 0; i < n_contacts; i++) {
        if (contacts[i].id == primary->id) continue;
        if (!tpp_contact_is_hovering(contacts[i].state)) continue;
        if (!contact_coords_valid(&contacts[i])) continue;
        if (prev_role_for(tr, contacts[i].id) == TPP_ROLE_PALM_LOCKED) continue;
        double sz = sanitize_size(contacts[i].size);
        if (palm->max_size > 0.0 && sz > palm->max_size) continue;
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

static tpp_mode_t route_mode(const tpp_pad_geometry_t *geom,
                             const tpp_palm_params_t *palm,
                             tpp_tracked_contact_t *eligible,
                             int *n_eligible) {
    /* Drop the edge-closer contact when two touches exceed scroll_max_span_mm. */
    if (*n_eligible == 2 && palm->scroll_max_span_mm > 0.0) {
        double span = hypot(eligible[0].contact.x_mm - eligible[1].contact.x_mm,
                            eligible[0].contact.y_mm - eligible[1].contact.y_mm);
        if (span > palm->scroll_max_span_mm) {
            double d0 = edge_distance_mm(geom, &eligible[0].contact);
            double d1 = edge_distance_mm(geom, &eligible[1].contact);
            if (d1 > d0) eligible[0] = eligible[1];
            *n_eligible = 1;
        }
    }

    if (*n_eligible == 0) return TPP_MODE_IDLE;
    if (*n_eligible == 1) {
        return (eligible[0].role == TPP_ROLE_SCROLL_LOCKED_OUT) ? TPP_MODE_IDLE : TPP_MODE_POINTER;
    }
    if (*n_eligible == 2) return TPP_MODE_SCROLL;
    return TPP_MODE_GESTURE;
}

/* ============================================================================
 * State machine 3: Single-finger pointer
 * ============================================================================ */

static void pointer_fsm_reset(tpp_pointer_fsm_t *ptr) {
    ptr->state = TPP_PTR_IDLE;
    ptr->has_speed = false;
    ptr->speed_ema_mm_s = 0.0;
}

static void pointer_fsm_step(const tpp_pointer_params_t *ptr_p,
                             tpp_pointer_fsm_t *ptr,
                             uint64_t t_ns,
                             uint64_t hw_t_ns,
                             const tpp_contact_t *c,
                             bool second_landing,
                             tpp_model_output_t *out) {
    tpp_vec2_t pos = { c->x_mm, c->y_mm };

    if (ptr->state == TPP_PTR_IDLE || ptr->contact_id != c->id) {
        ptr->state = TPP_PTR_TOUCHDOWN_LOCKED;
        ptr->contact_id = c->id;
        ptr->touchdown_hw_ns = hw_t_ns;
        ptr->anchor_mm = pos;
        ptr->has_speed = false;
        ptr->speed_ema_mm_s = 0.0;
    } else if (second_landing) {
        ptr->anchor_mm = pos;
    } else if (ptr->state == TPP_PTR_CLICK_LOCKED) {
        double dist = hypot(pos.x - ptr->anchor_mm.x, pos.y - ptr->anchor_mm.y);
        if (dist >= ptr_p->click_breakout_mm) {
            ptr->state = TPP_PTR_TRACKING;
            ptr->anchor_mm = pos;
        }
    } else {
        double dt_s = ns_diff_s(hw_t_ns, ptr->prev_hw_ns);
        if (dt_s < 0.001) {
            /* Keep prev_hw_ns and prev_pos_mm so sub-millisecond bursts accumulate to >= 1 ms. */
            return;
        }

        if (dt_s > 0.1) {
            ptr->has_speed = false;
            ptr->speed_ema_mm_s = 0.0;
            if (ptr->state == TPP_PTR_TOUCHDOWN_LOCKED) {
                double since_down_s = ns_diff_s(hw_t_ns, ptr->touchdown_hw_ns);
                double dist = hypot(pos.x - ptr->anchor_mm.x, pos.y - ptr->anchor_mm.y);
                if (since_down_s >= ptr_p->holdoff_s && dist >= ptr_p->touchdown_mm) {
                    ptr->state = TPP_PTR_TRACKING;
                    ptr->anchor_mm = pos;
                }
            } else {
                ptr->anchor_mm = pos;
            }
        } else {
            double raw_dx = pos.x - ptr->prev_pos_mm.x;
            double raw_dy = pos.y - ptr->prev_pos_mm.y;
            double inst_v = hypot(raw_dx, raw_dy) / dt_s;
            double dsz_dt = (c->size > 0.0 && ptr->prev_size > 0.0)
                ? (c->size - ptr->prev_size) / dt_s : 0.0;

            if (ptr->state == TPP_PTR_TOUCHDOWN_LOCKED) {
                double since_down_s = ns_diff_s(hw_t_ns, ptr->touchdown_hw_ns);
                if (ptr_p->bloom_rate > 0.0 &&
                    dsz_dt > ptr_p->bloom_rate &&
                    inst_v < ptr_p->bloom_max_mm_s) {
                    ptr->anchor_mm = pos;
                } else {
                    double v_span = ptr_p->touchdown_v_hi - ptr_p->touchdown_v_lo;
                    double u = (v_span > 1e-6)
                        ? clamp_d((inst_v - ptr_p->touchdown_v_lo) / v_span, 0.0, 1.0)
                        : 0.0;
                    double td_r = ptr_p->touchdown_mm + u * (ptr_p->touchdown_fast_mm - ptr_p->touchdown_mm);
                    double dist = hypot(pos.x - ptr->anchor_mm.x, pos.y - ptr->anchor_mm.y);
                    if (since_down_s >= ptr_p->holdoff_s && dist >= td_r) {
                        ptr->state = TPP_PTR_TRACKING;
                        ptr->anchor_mm = pos;
                    }
                }
            } else {
                tpp_vec2_t step = apply_axis_deadband(pos, &ptr->anchor_mm, ptr_p->breakout_mm);
                update_speed_ema(&ptr->has_speed, &ptr->speed_ema_mm_s, inst_v, dt_s, ptr_p->speed_ema_s);

                if (step.x != 0.0 || step.y != 0.0) {
                    double gain = eval_curve(&ptr_p->curve, ptr->speed_ema_mm_s);
                    if (ptr->button_down && ptr->has_click_down && ptr_p->click_ramp_s > 0.0) {
                        double ramp_t = ns_diff_s(t_ns, ptr->click_down_ns);
                        if (ramp_t < ptr_p->click_ramp_s) {
                            gain *= smoothstep(0.0, ptr_p->click_ramp_s, ramp_t);
                        }
                    }
                    out->ptr_dx_pt = step.x * gain;
                    out->ptr_dy_pt = -step.y * gain;
                }
            }
        }
    }

    ptr->prev_hw_ns = hw_t_ns;
    ptr->prev_pos_mm = pos;
    ptr->prev_size = c->size;
}

/* ============================================================================
 * State machine 4: Two-finger active scroll
 * ============================================================================ */

typedef struct {
    bool released;
    tpp_vec2_t raw_vel_mm_s;
} tpp_scroll_release_t;

static void scroll_fsm_reset_filters(tpp_scroll_fsm_t *sc) {
    sc->has_speed = false;
    sc->speed_ema_mm_s = 0.0;
    sc->launch_vel_stage1.x = 0.0;
    sc->launch_vel_stage1.y = 0.0;
    sc->launch_vel_stage2.x = 0.0;
    sc->launch_vel_stage2.y = 0.0;
    sc->launch_vel_slow.x = 0.0;
    sc->launch_vel_slow.y = 0.0;
    sc->rem_pt.x = 0.0;
    sc->rem_pt.y = 0.0;
}

static tpp_scroll_release_t scroll_fsm_exit(const tpp_scroll_params_t *sc_p,
                                            const tpp_momentum_params_t *mom_p,
                                            double natural_sign,
                                            tpp_scroll_fsm_t *sc,
                                            uint64_t hw_t_ns,
                                            const tpp_contact_t *contacts,
                                            int n_contacts,
                                            tpp_model_output_t *out) {
    tpp_scroll_release_t rel;
    memset(&rel, 0, sizeof(rel));
    if (sc->state == TPP_SCROLL_ACTIVE) {
        rel.released = true;
        /* Zero launch speed after a stationary pause (> 80 ms) on change-only sensors. */
        if (ns_diff_s(hw_t_ns, sc->prev_hw_ns) <= 0.080) {
            rel.raw_vel_mm_s = sc->launch_vel_stage2;
            if (mom_p->launch_slow_ema_s > 1e-6) {
                double dur_s = ns_diff_s(sc->prev_hw_ns, sc->touchdown_hw_ns);
                double u = smoothstep(mom_p->launch_slow_t_lo_s,
                                      mom_p->launch_slow_t_hi_s,
                                      dur_s);
                if (u > 0.0) {
                    rel.raw_vel_mm_s.x += u * (sc->launch_vel_slow.x - rel.raw_vel_mm_s.x);
                    rel.raw_vel_mm_s.y += u * (sc->launch_vel_slow.y - rel.raw_vel_mm_s.y);
                }
            }
        }
        /* Emit one final active scroll step on BreakTouch without altering launch velocity. */
        if (sc_p->break_min_size > 0.0 && contacts && n_contacts > 0) {
            const tpp_contact_t *b0 = NULL;
            const tpp_contact_t *b1 = NULL;
            for (int i = 0; i < n_contacts; i++) {
                int32_t st = contacts[i].state;
                if ((st == TPP_CONTACT_TOUCHING || st == TPP_CONTACT_BREAK_TOUCH) &&
                    contact_coords_valid(&contacts[i]) &&
                    sanitize_size(contacts[i].size) >= sc_p->break_min_size) {
                    if (contacts[i].id == sc->contact_ids[0]) b0 = &contacts[i];
                    else if (contacts[i].id == sc->contact_ids[1]) b1 = &contacts[i];
                }
            }
            if (b0 && b1 &&
                (b0->state == TPP_CONTACT_BREAK_TOUCH || b1->state == TPP_CONTACT_BREAK_TOUCH)) {
                double dt_s = ns_diff_s(hw_t_ns, sc->prev_hw_ns);
                if (dt_s >= 0.001 && dt_s <= 0.1) {
                    tpp_vec2_t centroid = { 0.5 * (b0->x_mm + b1->x_mm), 0.5 * (b0->y_mm + b1->y_mm) };
                    tpp_vec2_t step = apply_axis_deadband(centroid, &sc->anchor_mm, sc_p->breakout_mm);
                    double dx_s = step.x * natural_sign;
                    double dy_s = -step.y * natural_sign;
                    double gain = eval_scroll_gain(sc_p, sc->speed_ema_mm_s);
                    tpp_vec2_t delta_pt = { dx_s * gain, dy_s * gain };
                    tpp_vec2_t emitted = emit_scroll_delta(sc_p->quantize_integers, &sc->rem_pt, delta_pt);
                    out->scroll_dx_pt = emitted.x;
                    out->scroll_dy_pt = emitted.y;
                }
            }
        }
        out->scroll_phase = TPP_MODEL_PHASE_ENDED;
    } else if (sc->state == TPP_SCROLL_HOLD_NORMAL || sc->state == TPP_SCROLL_HOLD_BEZEL) {
        out->scroll_phase = TPP_MODEL_PHASE_CANCELLED;
    }
    sc->state = TPP_SCROLL_IDLE;
    scroll_fsm_reset_filters(sc);
    return rel;
}

static bool classify_bezel_quarantine(const tpp_pad_geometry_t *geom,
                                      const tpp_scroll_params_t *sc_p,
                                      const tpp_tracked_contact_t *c0,
                                      const tpp_tracked_contact_t *c1) {
    if (sc_p->bezel_holdoff_s <= sc_p->holdoff_s) return false;
    if (is_in_top_or_side_bezel(geom, sc_p, &c0->contact) ||
        is_in_top_or_side_bezel(geom, sc_p, &c1->contact)) {
        return true;
    }

    double y0_max = (c0->contact.y_mm > c1->contact.y_mm) ? c0->contact.y_mm : c1->contact.y_mm;
    if (sc_p->bezel_bottom_mm > 0.0 && y0_max <= sc_p->bezel_bottom_mm) {
        return true;
    }

    double y1_min = (c0->birth_y_mm < c1->birth_y_mm) ? c0->birth_y_mm : c1->birth_y_mm;
    double y1_max = (c0->birth_y_mm > c1->birth_y_mm) ? c0->birth_y_mm : c1->birth_y_mm;
    double v_max = (c0->entry_vy_mm_s > c1->entry_vy_mm_s) ? c0->entry_vy_mm_s : c1->entry_vy_mm_s;
    double v_avg = 0.5 * (c0->entry_vy_mm_s + c1->entry_vy_mm_s);
    double yo_pair = y1_max - sc_p->bezel_swipe_dt_s * ((v_avg > 0.0) ? v_avg : 0.0);

    return (sc_p->bezel_swipe_v_mm_s > 0.0 &&
            y1_min <= sc_p->bezel_swipe_y_mm &&
            yo_pair <= sc_p->bezel_swipe_orig_mm &&
            v_max >= sc_p->bezel_swipe_v_mm_s);
}

static bool same_contact_pair(const int32_t a[2], int32_t id0, int32_t id1) {
    return (a[0] == id0 && a[1] == id1) || (a[0] == id1 && a[1] == id0);
}

static void scroll_fsm_unlock(const tpp_scroll_params_t *sc_p,
                              double natural_sign,
                              tpp_scroll_fsm_t *sc,
                              tpp_vec2_t centroid,
                              const tpp_vec2_t *cancel_dir,
                              tpp_model_output_t *out) {
    double udx = centroid.x - sc->anchor_mm.x;
    double udy = centroid.y - sc->anchor_mm.y;
    if (cancel_dir) {
        double hdx = udx * natural_sign;
        double hdy = -udy * natural_sign;
        if (hdx * cancel_dir->x + hdy * cancel_dir->y < 0.0) {
            sc->speed_ema_mm_s = 0.0;
            sc->has_speed = true;
        }
    }
    sc->state = TPP_SCROLL_ACTIVE;
    sc->anchor_mm = centroid;
    /* Offset anchor behind the unlock direction so the first forward move passes 1:1. */
    double h = (sc_p->breakout_mm > 0.0) ? sc_p->breakout_mm : 0.0;
    if (udx > 1e-6) sc->anchor_mm.x -= h;
    else if (udx < -1e-6) sc->anchor_mm.x += h;
    if (udy > 1e-6) sc->anchor_mm.y -= h;
    else if (udy < -1e-6) sc->anchor_mm.y += h;
    out->scroll_phase = TPP_MODEL_PHASE_BEGAN;
}

static void scroll_fsm_step(const tpp_pad_geometry_t *geom,
                            const tpp_scroll_params_t *sc_p,
                            const tpp_momentum_params_t *mom_p,
                            double natural_sign,
                            tpp_scroll_fsm_t *sc,
                            uint64_t hw_t_ns,
                            const tpp_tracked_contact_t *c0,
                            const tpp_tracked_contact_t *c1,
                            const tpp_vec2_t *cancel_dir,
                            tpp_model_output_t *out) {
    tpp_vec2_t centroid = {
        0.5 * (c0->contact.x_mm + c1->contact.x_mm),
        0.5 * (c0->contact.y_mm + c1->contact.y_mm)
    };

    if (sc->state == TPP_SCROLL_IDLE) {
        bool in_bezel = classify_bezel_quarantine(geom, sc_p, c0, c1);
        bool needs_hold = (sc_p->touchdown_mm > 0.0 || sc_p->holdoff_s > 0.0 || in_bezel);
        sc->contact_ids[0] = c0->contact.id;
        sc->contact_ids[1] = c1->contact.id;
        sc->touchdown_hw_ns = hw_t_ns;
        sc->hold_s = in_bezel ? sc_p->bezel_holdoff_s : sc_p->holdoff_s;
        if (sc->hold_s < 0.0) sc->hold_s = 0.0;
        if (!needs_hold) {
            sc->state = TPP_SCROLL_ACTIVE;
            out->scroll_phase = TPP_MODEL_PHASE_BEGAN;
        } else {
            sc->state = in_bezel ? TPP_SCROLL_HOLD_BEZEL : TPP_SCROLL_HOLD_NORMAL;
            out->scroll_phase = TPP_MODEL_PHASE_MAY_BEGIN;
        }
        sc->anchor_mm = centroid;
        scroll_fsm_reset_filters(sc);
    } else if (!same_contact_pair(sc->contact_ids, c0->contact.id, c1->contact.id)) {
        sc->contact_ids[0] = c0->contact.id;
        sc->contact_ids[1] = c1->contact.id;
        sc->anchor_mm = centroid;
        out->scroll_phase = (sc->state == TPP_SCROLL_ACTIVE) ? TPP_MODEL_PHASE_CHANGED : TPP_MODEL_PHASE_MAY_BEGIN;
    } else {
        double dt_s = ns_diff_s(hw_t_ns, sc->prev_hw_ns);
        if (dt_s < 0.001) {
            out->scroll_phase = (sc->state == TPP_SCROLL_ACTIVE) ? TPP_MODEL_PHASE_CHANGED : TPP_MODEL_PHASE_MAY_BEGIN;
            return;
        }

        if (dt_s > 0.1) {
            sc->has_speed = false;
            sc->speed_ema_mm_s = 0.0;
            sc->launch_vel_stage1.x = 0.0;
            sc->launch_vel_stage1.y = 0.0;
            sc->launch_vel_stage2.x = 0.0;
            sc->launch_vel_stage2.y = 0.0;
            sc->launch_vel_slow.x = 0.0;
            sc->launch_vel_slow.y = 0.0;
            if (sc->state == TPP_SCROLL_HOLD_NORMAL || sc->state == TPP_SCROLL_HOLD_BEZEL) {
                double dist = hypot(centroid.x - sc->anchor_mm.x, centroid.y - sc->anchor_mm.y);
                if (ns_diff_s(hw_t_ns, sc->touchdown_hw_ns) >= sc->hold_s && dist >= sc_p->touchdown_mm) {
                    scroll_fsm_unlock(sc_p, natural_sign, sc, centroid, cancel_dir, out);
                } else {
                    out->scroll_phase = TPP_MODEL_PHASE_MAY_BEGIN;
                }
            } else {
                sc->anchor_mm = centroid;
                out->scroll_phase = TPP_MODEL_PHASE_CHANGED;
            }
        } else {
            double raw_dx = centroid.x - sc->prev_centroid_mm.x;
            double raw_dy = centroid.y - sc->prev_centroid_mm.y;
            double inst_v = hypot(raw_dx, raw_dy) / dt_s;
            tpp_vec2_t inst_vel = {
                (raw_dx * natural_sign) / dt_s,
                (-raw_dy * natural_sign) / dt_s
            };

            update_speed_ema(&sc->has_speed, &sc->speed_ema_mm_s, inst_v, dt_s, sc_p->speed_ema_s);

            if (sc->state == TPP_SCROLL_HOLD_NORMAL || sc->state == TPP_SCROLL_HOLD_BEZEL) {
                if (mom_p->launch_slow_ema_s > 1e-6) {
                    sc->launch_vel_slow.x = zoh_1pole(sc->launch_vel_slow.x, inst_vel.x,
                                                      dt_s, mom_p->launch_slow_ema_s);
                    sc->launch_vel_slow.y = zoh_1pole(sc->launch_vel_slow.y, inst_vel.y,
                                                      dt_s, mom_p->launch_slow_ema_s);
                }
                double dist = hypot(centroid.x - sc->anchor_mm.x, centroid.y - sc->anchor_mm.y);
                if (ns_diff_s(hw_t_ns, sc->touchdown_hw_ns) >= sc->hold_s && dist >= sc_p->touchdown_mm) {
                    scroll_fsm_unlock(sc_p, natural_sign, sc, centroid, cancel_dir, out);
                } else {
                    out->scroll_phase = TPP_MODEL_PHASE_MAY_BEGIN;
                }
            } else {
                tpp_vec2_t step = apply_axis_deadband(centroid, &sc->anchor_mm, sc_p->breakout_mm);
                double dx_s = step.x * natural_sign;
                double dy_s = -step.y * natural_sign;

                double ema2_spd = hypot(sc->launch_vel_stage2.x, sc->launch_vel_stage2.y);
                double inst_spd = hypot(inst_vel.x, inst_vel.y);
                double dot = inst_vel.x * sc->launch_vel_stage2.x + inst_vel.y * sc->launch_vel_stage2.y;
                double min_sz = (c0->contact.size < c1->contact.size) ? c0->contact.size : c1->contact.size;
                bool peeling = (sc_p->peel_min_size > 0.0 &&
                                min_sz > 0.0 &&
                                min_sz < sc_p->peel_min_size &&
                                ema2_spd >= mom_p->min_raw_mm_s &&
                                (dot < 0.0 || inst_spd < 0.75 * ema2_spd));
                if (!peeling) {
                    zoh_2pole_vec2(&sc->launch_vel_stage1, &sc->launch_vel_stage2,
                                   inst_vel, dt_s, mom_p->launch_ema_s);
                    if (mom_p->launch_slow_ema_s > 1e-6) {
                        sc->launch_vel_slow.x = zoh_1pole(sc->launch_vel_slow.x, inst_vel.x,
                                                          dt_s, mom_p->launch_slow_ema_s);
                        sc->launch_vel_slow.y = zoh_1pole(sc->launch_vel_slow.y, inst_vel.y,
                                                          dt_s, mom_p->launch_slow_ema_s);
                    }
                }

                double gain = eval_scroll_gain(sc_p, sc->speed_ema_mm_s);
                tpp_vec2_t delta_pt = { dx_s * gain, dy_s * gain };
                tpp_vec2_t emitted = emit_scroll_delta(sc_p->quantize_integers, &sc->rem_pt, delta_pt);
                out->scroll_dx_pt = emitted.x;
                out->scroll_dy_pt = emitted.y;
                out->scroll_phase = TPP_MODEL_PHASE_CHANGED;
            }
        }
    }

    sc->prev_hw_ns = hw_t_ns;
    sc->prev_centroid_mm = centroid;
}

/* ============================================================================
 * Multi-finger gesture tracker
 * ============================================================================ */

static void gesture_fsm_reset(tpp_gesture_fsm_t *g) {
    g->prev_fingers = 0;
}

static bool same_id_set(const int32_t *prev_ids, const tpp_tracked_contact_t *eligible, int n) {
    for (int i = 0; i < n; i++) {
        bool found = false;
        for (int j = 0; j < n; j++) {
            if (prev_ids[j] == eligible[i].contact.id) {
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

static void gesture_fsm_step(tpp_gesture_fsm_t *g,
                             const tpp_tracked_contact_t *eligible,
                             int n_eligible,
                             tpp_model_output_t *out) {
    tpp_vec2_t centroid = { 0.0, 0.0 };
    for (int i = 0; i < n_eligible; i++) {
        centroid.x += eligible[i].contact.x_mm;
        centroid.y += eligible[i].contact.y_mm;
    }
    centroid.x /= (double)n_eligible;
    centroid.y /= (double)n_eligible;

    out->gesture_fingers = n_eligible;
    if (g->prev_fingers == n_eligible && same_id_set(g->prev_ids, eligible, n_eligible)) {
        out->gesture_dx_mm = centroid.x - g->prev_centroid_mm.x;
        out->gesture_dy_mm = -(centroid.y - g->prev_centroid_mm.y);
    }
    g->prev_fingers = n_eligible;
    for (int i = 0; i < n_eligible && i < TPP_MAX_CONTACTS; i++) {
        g->prev_ids[i] = eligible[i].contact.id;
    }
    g->prev_centroid_mm = centroid;
}

/* ============================================================================
 * State machine 5: Inertial scroll momentum
 * ============================================================================ */

static double momentum_stop_floor(const tpp_momentum_params_t *mom_p) {
    return (mom_p->stop_pt_s > 1e-6) ? mom_p->stop_pt_s : 1e-6;
}

static void momentum_fsm_stop(tpp_momentum_fsm_t *mom) {
    mom->state = TPP_MOM_IDLE;
    mom->saw_full_lift = false;
    mom->emitted_began = false;
    mom->has_cancel_dir = false;
    mom->vel_pt_s.x = 0.0;
    mom->vel_pt_s.y = 0.0;
    mom->rem_pt.x = 0.0;
    mom->rem_pt.y = 0.0;
}

static bool momentum_cancel_active(const tpp_momentum_params_t *mom_p,
                                   const tpp_momentum_fsm_t *mom,
                                   uint64_t t_ns) {
    return mom->has_cancel_dir &&
           mom_p->reversal_window_s > 0.0 &&
           ns_diff_s(t_ns, mom->cancel_ns) <= mom_p->reversal_window_s;
}

static void momentum_fsm_launch(const tpp_momentum_params_t *mom_p,
                                tpp_momentum_fsm_t *mom,
                                uint64_t t_ns,
                                tpp_vec2_t raw_vel_mm_s,
                                bool full_lift) {
    bool cancel_active = momentum_cancel_active(mom_p, mom, t_ns);
    tpp_vec2_t cancel_dir = mom->cancel_dir;
    mom->has_cancel_dir = false;

    double raw_speed = hypot(raw_vel_mm_s.x, raw_vel_mm_s.y);
    if (!isfinite(raw_speed) || raw_speed < mom_p->min_raw_mm_s) return;

    if (mom_p->axis_lock_ratio > 0.0) {
        double ax = fabs(raw_vel_mm_s.x);
        double ay = fabs(raw_vel_mm_s.y);
        if (ax < mom_p->axis_lock_ratio * ay) raw_vel_mm_s.x = 0.0;
        else if (ay < mom_p->axis_lock_ratio * ax) raw_vel_mm_s.y = 0.0;
        raw_speed = hypot(raw_vel_mm_s.x, raw_vel_mm_s.y);
        if (raw_speed < mom_p->min_raw_mm_s) return;
    }

    double g_mom = eval_curve(&mom_p->curve, raw_speed) * mom_p->boost_high;
    if (cancel_active && mom_p->reversal_scale > 0.0) {
        if (raw_vel_mm_s.x * cancel_dir.x + raw_vel_mm_s.y * cancel_dir.y < 0.0) {
            g_mom *= mom_p->reversal_scale;
        }
    }
    if (!isfinite(g_mom) || g_mom <= 0.0) return;

    tpp_vec2_t peak = { raw_vel_mm_s.x * g_mom, raw_vel_mm_s.y * g_mom };
    double pk_spd = hypot(peak.x, peak.y);
    if (mom_p->max_speed_pt_s > 0.0 && pk_spd > mom_p->max_speed_pt_s) {
        double sc = mom_p->max_speed_pt_s / pk_spd;
        peak.x *= sc;
        peak.y *= sc;
        pk_spd = mom_p->max_speed_pt_s;
    }

    double stop_v = momentum_stop_floor(mom_p);
    if (!isfinite(pk_spd) || !(pk_spd >= stop_v)) return;

    mom->state = (mom_p->ramp_s > 1e-6) ? TPP_MOM_LAUNCH_TRANSITION : TPP_MOM_COASTING;
    mom->saw_full_lift = full_lift;
    mom->emitted_began = false;
    mom->start_ns = t_ns;
    mom->last_step_ns = t_ns;
    mom->vel_pt_s = peak;
    mom->rem_pt.x = 0.0;
    mom->rem_pt.y = 0.0;
}

static void momentum_fsm_check_cancel(tpp_momentum_fsm_t *mom,
                                      uint64_t t_ns,
                                      int n_eligible,
                                      int32_t *phase_out) {
    if (mom->state == TPP_MOM_IDLE) return;
    if (n_eligible == 0) {
        mom->saw_full_lift = true;
    }
    bool past_debounce = (t_ns > mom->start_ns && (t_ns - mom->start_ns) > 50000000ULL);
    if (n_eligible >= 2 || (n_eligible >= 1 && mom->saw_full_lift && past_debounce)) {
        bool had_began = mom->emitted_began;
        tpp_vec2_t prev_vel = mom->vel_pt_s;
        momentum_fsm_stop(mom);
        double sp = hypot(prev_vel.x, prev_vel.y);
        if (sp > 1e-6) {
            mom->has_cancel_dir = true;
            mom->cancel_ns = t_ns;
            mom->cancel_dir.x = prev_vel.x / sp;
            mom->cancel_dir.y = prev_vel.y / sp;
        }
        if (phase_out && had_began) *phase_out = TPP_MODEL_PHASE_CANCELLED;
    }
}

/* ============================================================================
 * Internal entry points
 * ============================================================================ */

void tpp_model_notify_click(tpp_model_t *m, uint64_t t_ns, bool pressed) {
    if (!m) return;
    m->ptr.button_down = pressed;
    if (pressed) {
        m->ptr.click_down_ns = t_ns;
        m->ptr.has_click_down = true;
        if (m->mode == TPP_MODE_POINTER &&
            (m->ptr.state == TPP_PTR_TOUCHDOWN_LOCKED ||
             !m->ptr.has_speed ||
             m->ptr.speed_ema_mm_s < 10.0)) {
            m->ptr.state = TPP_PTR_CLICK_LOCKED;
            m->ptr.anchor_mm = m->ptr.prev_pos_mm;
        }
    } else {
        m->ptr.click_down_ns = 0;
        m->ptr.has_click_down = false;
        if (m->ptr.state == TPP_PTR_CLICK_LOCKED) {
            m->ptr.state = TPP_PTR_TRACKING;
            m->ptr.anchor_mm = m->ptr.prev_pos_mm;
        }
    }
}

void tpp_model_feed_frame_hw(tpp_model_t *m,
                             uint64_t t_ns,
                             uint64_t hw_t_ns,
                             const tpp_contact_t *contacts,
                             int n_contacts,
                             tpp_model_output_t *out) {
    if (!m || !out) return;
    if (!contacts || n_contacts < 0) n_contacts = 0;
    memset(out, 0, sizeof(*out));

    tpp_tracked_contact_t eligible[TPP_MAX_CONTACTS];
    int n_eligible = 0;
    contact_tracker_update(&m->geometry, &m->params.palm, &m->contacts,
                           hw_t_ns, contacts, n_contacts, eligible, &n_eligible);

    tpp_mode_t next_mode = route_mode(&m->geometry, &m->params.palm, eligible, &n_eligible);

    /* Run after route_mode so wide-span palm pairs do not cancel momentum. */
    momentum_fsm_check_cancel(&m->mom, t_ns, n_eligible, &out->momentum_phase);

    if (m->mode == TPP_MODE_SCROLL && next_mode != TPP_MODE_SCROLL) {
        tpp_scroll_release_t rel = scroll_fsm_exit(&m->params.scroll, &m->params.momentum,
                                                   m->scroll_natural_sign, &m->scroll,
                                                   hw_t_ns, contacts, n_contacts, out);
        if (rel.released && n_eligible <= 1) {
            momentum_fsm_launch(&m->params.momentum, &m->mom, t_ns, rel.raw_vel_mm_s, n_eligible == 0);
        } else {
            m->mom.has_cancel_dir = false;
        }
    }
    if (next_mode != TPP_MODE_POINTER) {
        pointer_fsm_reset(&m->ptr);
    }
    if (next_mode != TPP_MODE_GESTURE) {
        gesture_fsm_reset(&m->gesture);
    }

    m->mode = next_mode;

    switch (m->mode) {
        case TPP_MODE_POINTER: {
            bool second_landing = has_second_finger_landing(&m->geometry, &m->params.palm, &m->contacts,
                                                            &eligible[0].contact, contacts, n_contacts);
            pointer_fsm_step(&m->params.ptr, &m->ptr, t_ns, hw_t_ns, &eligible[0].contact, second_landing, out);
            break;
        }
        case TPP_MODE_SCROLL: {
            const tpp_vec2_t *cancel_dir = momentum_cancel_active(&m->params.momentum, &m->mom, t_ns)
                ? &m->mom.cancel_dir : NULL;
            contact_tracker_mark_scroll_lockout(&m->contacts, eligible[0].contact.id, eligible[1].contact.id);
            scroll_fsm_step(&m->geometry, &m->params.scroll, &m->params.momentum, m->scroll_natural_sign,
                            &m->scroll, hw_t_ns, &eligible[0], &eligible[1], cancel_dir, out);
            break;
        }
        case TPP_MODE_GESTURE:
            gesture_fsm_step(&m->gesture, eligible, n_eligible, out);
            break;
        case TPP_MODE_IDLE:
        default:
            break;
    }

    out->in_momentum = (m->mom.state != TPP_MOM_IDLE);
    out->momentum_speed_pt_s = hypot(m->mom.vel_pt_s.x, m->mom.vel_pt_s.y);
}

void tpp_model_step_momentum(tpp_model_t *m, uint64_t now_ns, tpp_model_output_t *out) {
    if (!m || !out) return;
    memset(out, 0, sizeof(*out));
    tpp_momentum_fsm_t *mom = &m->mom;
    const tpp_momentum_params_t *mom_p = &m->params.momentum;

    if (mom->state == TPP_MOM_IDLE || now_ns <= mom->last_step_ns) {
        out->in_momentum = (mom->state != TPP_MOM_IDLE);
        out->momentum_speed_pt_s = hypot(mom->vel_pt_s.x, mom->vel_pt_s.y);
        return;
    }

    double prev_elapsed_s = ns_diff_s(mom->last_step_ns, mom->start_ns);
    double dt_total_s = ns_diff_s(now_ns, mom->last_step_ns);
    if (dt_total_s > 0.1) dt_total_s = 0.1;
    mom->last_step_ns = now_ns;

    double stop_v = momentum_stop_floor(mom_p);
    double speed = hypot(mom->vel_pt_s.x, mom->vel_pt_s.y);
    if (!isfinite(speed) || !(speed >= stop_v)) {
        bool had_began = mom->emitted_began;
        momentum_fsm_stop(mom);
        if (had_began) out->momentum_phase = TPP_MODEL_PHASE_ENDED;
        return;
    }

    double dir_x = mom->vel_pt_s.x / speed;
    double dir_y = mom->vel_pt_s.y / speed;
    double disp_mag = 0.0;

    /* Sub-step at <= 2 ms and split at momentum.ramp_s so distance stays rate-independent. */
    const double max_substep_s = 0.002;
    double rem_dt = dt_total_s;
    double el = prev_elapsed_s;
    bool stopped = false;

    while (rem_dt > 1e-9 && !stopped) {
        double h = (rem_dt > max_substep_s) ? max_substep_s : rem_dt;

        if (mom->state == TPP_MOM_LAUNCH_TRANSITION) {
            double to_boundary = mom_p->ramp_s - el;
            if (to_boundary <= 1e-9) {
                mom->state = TPP_MOM_COASTING;
                continue;
            }
            if (h > to_boundary) {
                h = to_boundary;
            }
            double s_a = momentum_ramp_scale(mom_p, speed, el);
            double s_b = momentum_ramp_scale(mom_p, speed, el + h);
            disp_mag += speed * 0.5 * (s_a + s_b) * h;
            el += h;
            rem_dt -= h;
            if (el >= mom_p->ramp_s - 1e-9) {
                mom->state = TPP_MOM_COASTING;
            }
        } else {
            double a0 = momentum_decel_pt_s2(mom_p, speed);
            double v_mid = speed - 0.5 * a0 * h;
            if (v_mid <= 0.0) v_mid = 0.0;
            double a_mid = (v_mid > 0.0) ? momentum_decel_pt_s2(mom_p, v_mid) : a0;
            double v_next = speed - a_mid * h;
            if (v_next < stop_v) {
                if (a_mid > 1e-6 && speed > stop_v) {
                    double h_stop = (speed - stop_v) / a_mid;
                    if (h_stop > h) h_stop = h;
                    disp_mag += 0.5 * (speed + stop_v) * h_stop;
                }
                speed = 0.0;
                stopped = true;
                break;
            }
            disp_mag += 0.5 * (speed + v_next) * h;
            speed = v_next;
            el += h;
            rem_dt -= h;
        }
    }

    tpp_vec2_t delta_pt = { dir_x * disp_mag, dir_y * disp_mag };
    tpp_vec2_t emitted = emit_scroll_delta(m->params.scroll.quantize_integers, &mom->rem_pt, delta_pt);
    out->scroll_dx_pt = emitted.x;
    out->scroll_dy_pt = emitted.y;

    if (stopped) {
        bool had_began = mom->emitted_began;
        momentum_fsm_stop(mom);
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

void tpp_model_cancel_momentum(tpp_model_t *m, tpp_model_output_t *out) {
    if (out) memset(out, 0, sizeof(*out));
    if (!m || m->mom.state == TPP_MOM_IDLE) return;
    bool had_began = m->mom.emitted_began;
    momentum_fsm_stop(&m->mom);
    if (out && had_began) {
        out->momentum_phase = TPP_MODEL_PHASE_CANCELLED;
    }
}

bool tpp_model_in_momentum(const tpp_model_t *m) {
    return (m != NULL && m->mom.state != TPP_MOM_IDLE);
}
