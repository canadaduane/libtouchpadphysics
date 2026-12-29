#ifndef TOUCHPADPHYSICS_TUNING_H
#define TOUCHPADPHYSICS_TUNING_H

#include <stdbool.h>
#include <stddef.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Three-segment smooth acceleration curve (polynomial, tangent line, square-root taper). */
typedef struct {
    double x_scale;
    double out_dpi;
    double lin;
    double par;
    double cub;
    double tlin;
    double troot;
    double max_gain;
} tpp_curve_t;

/* FSM 1-2: Palm rejection and two-finger span guards. */
typedef struct {
    double edge_x_mm;
    double max_size;
    double max_major_mm;
    double min_pressure;
    double pair_exempt_mm;
    double scroll_max_span_mm;
} tpp_palm_params_t;

/* FSM 1: Per-contact quantization-box smoother for coarse sensors (inactive when step_mm <= min_step_mm). */
typedef struct {
    double min_step_mm;
    double min_cutoff_hz;
    double cutoff_slope;
} tpp_smooth_params_t;

/* FSM 3: Single-finger pointer tracking, click stability, and acceleration. */
typedef struct {
    double touchdown_fast_mm;
    double touchdown_v_lo;
    double touchdown_v_hi;
    double holdoff_s;
    double click_breakout_mm;
    double click_ramp_s;
    double bloom_rate;
    double bloom_max_mm_s;
    double speed_ema_s;
    tpp_curve_t curve;
} tpp_pointer_params_t;

/* FSM 4: Two-finger active scroll thresholds, bezel quarantine, and speed scaling. */
typedef struct {
    double holdoff_s;
    double bezel_top_mm;
    double bezel_side_mm;
    double bezel_bottom_mm;
    double bezel_swipe_y_mm;
    double bezel_swipe_orig_mm;
    double bezel_swipe_dt_s;
    double bezel_swipe_v_mm_s;
    double bezel_holdoff_s;
    double break_min_size;
    double peel_min_size;
    double speed_ema_s;
    double low_rate_pt_s;
    double low_knee_mm_s;
    bool quantize_integers;
    tpp_curve_t curve;
} tpp_scroll_params_t;

/* FSM 5: Inertial scroll momentum launch, ramp, and deceleration. */
typedef struct {
    double min_raw_mm_s;
    double axis_lock_ratio;
    double launch_ema_s;
    double launch_slow_ema_s;
    double launch_slow_t_lo_s;
    double launch_slow_t_hi_s;
    double boost_high;
    double reversal_scale;
    double reversal_window_s;
    double max_speed_pt_s;
    double ramp_s;
    double ramp_start;
    double ramp_v_knee_pt_s;
    double ramp_v_slope;
    double ramp_s0_max;
    double tau_s;
    double tau_tail_s;
    double tau_v_lo_pt_s;
    double tau_v_hi_pt_s;
    double decel_max;
    double stop_pt_s;
    tpp_curve_t curve;
} tpp_momentum_params_t;

/* Two-finger pinch and rotation unlock thresholds and wide-span touchdown cap. */
typedef struct {
    double min_span_mm;
    double max_touchdown_span_mm;
    double distance_mm;
    double rotate_deg;
    double rotate_arc_mm;
    double scroll_rel_ratio;
} tpp_pinch_params_t;

/* Async hardware telemetry demand and tap-verification timing ceilings. */
typedef struct {
    double tap_verify_ceiling_s;      /* max grace wait from touchdown when tap_drag == false (default 0.080; 0 disables) */
    double palm_verify_max_travel_mm; /* travel past which core stops requesting palm verify (default 4.0; 0 disables) */
    double palm_verify_deadline_s;    /* deadline from touchdown for resting-contact palm verify (default 0.500) */
} tpp_telemetry_params_t;

/* Low-level physics parameters exposed for tuning and conformance tests.
 * Physical pad dimensions, firmware deadband, scroll direction, and portable deadband targets
 * live on tpp_device_info_t and tpp_config_t.
 */
typedef struct {
    tpp_palm_params_t palm;
    tpp_smooth_params_t smooth;
    tpp_pointer_params_t ptr;
    tpp_scroll_params_t scroll;
    tpp_momentum_params_t momentum;
    tpp_pinch_params_t pinch;
    tpp_telemetry_params_t telemetry;
} tpp_params_t;

/* Populate default low-level physics parameters (continuous Wayland pixel mode).
 * Pass params_size == sizeof(tpp_params_t); returns false without touching params otherwise.
 */
TPP_API bool tpp_params_default(tpp_params_t *params, size_t params_size);

/* Return true if every parameter is finite and within valid physical bounds. */
TPP_API bool tpp_params_validate(const tpp_params_t *params);

/* Read low-level physics parameters into out.
 * Returns false without modifying out if eng or out is NULL or out_size != sizeof(tpp_params_t).
 */
TPP_API bool tpp_engine_get_params(const tpp_engine_t *eng,
                                   tpp_params_t *out,
                                   size_t out_size);

/* Atomically validate and replace low-level physics parameters.
 * Preserves device geometry and tpp_config_t settings (such as natural_scroll).
 * Returns false without modifying the engine if size or validation fails.
 */
TPP_API bool tpp_engine_set_params(tpp_engine_t *eng,
                                   const tpp_params_t *params,
                                   size_t params_size);

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_TUNING_H */
