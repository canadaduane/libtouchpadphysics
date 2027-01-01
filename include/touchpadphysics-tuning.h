#ifndef TOUCHPADPHYSICS_TUNING_H
#define TOUCHPADPHYSICS_TUNING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Three-segment smooth acceleration curve (polynomial, tangent line, square-root taper).
 * Validity: x_scale > 0, out_dpi > 0, lin/par/cub >= 0, 0 <= tlin <= troot, max_gain >= base_gain.
 */
typedef struct {
    double x_scale;                   /* input speed scale factor (> 0) */
    double out_dpi;                   /* nominal output DPI (> 0) */
    double lin;                       /* linear polynomial coefficient (>= 0) */
    double par;                       /* quadratic polynomial coefficient (>= 0) */
    double cub;                       /* cubic polynomial coefficient (>= 0) */
    double tlin;                      /* polynomial-to-tangent join speed (>= 0) */
    double troot;                     /* tangent-to-sqrt join speed (>= tlin) */
    double max_gain;                  /* upper gain cap (>= base_gain) */
} tpp_curve_t;

/* FSM 1-2: Palm rejection and two-finger span guards. */
typedef struct {
    double edge_x_mm;                 /* side palm margin in mm (0 disables) */
    double max_size;                  /* legacy dimensionless area threshold (0 disables; ignored when HAS_ELLIPSE is set) */
    double max_major_mm;              /* physical ellipse major-axis palm threshold in mm (0 disables) */
    double min_pressure;              /* calibrated minimum fingertip pressure (0 disables) */
    double pair_exempt_mm;            /* max span in mm for edge-palm exemption on two-finger pairs */
    double scroll_max_span_mm;        /* max two-finger span in mm for scroll unlock */
} tpp_palm_params_t;

/* FSM 1: Per-contact quantization-box smoother for coarse sensors (inactive when step_mm <= min_step_mm). */
typedef struct {
    double min_step_mm;               /* physical count step above which smoothing activates (mm) */
    double min_cutoff_hz;             /* base observer cutoff frequency in Hz (0 disables smoothing) */
    double cutoff_slope;              /* adaptive cutoff slope in Hz per (mm/s) */
} tpp_smooth_params_t;

/* FSM 3: Single-finger pointer tracking, click stability, and acceleration. */
typedef struct {
    double touchdown_fast_mm;         /* reduced touchdown unlock radius for fast flicks (mm) */
    double touchdown_speed_lo_mm_s;   /* speed at which touchdown radius begins blending down (mm/s) */
    double touchdown_speed_hi_mm_s;   /* speed at which touchdown radius reaches touchdown_fast_mm (mm/s; >= lo) */
    double holdoff_s;                 /* minimum time from landing before pointer tracking unlocks (s) */
    double click_breakout_mm;         /* anchor radius held during a physical click before drag unlocks (mm) */
    double click_ramp_s;              /* click-down gain ramp duration while button is held (s) */
    double bloom_rate;                /* fingertip landing-bloom area growth rate threshold (1/s; 0 disables) */
    double bloom_max_mm_s;            /* max finger speed during landing-bloom re-anchoring (mm/s) */
    double speed_ema_s;               /* speed smoothing time constant (s) */
    tpp_curve_t curve;
} tpp_pointer_params_t;

/* FSM 4: Two-finger and edge active scroll thresholds, bezel quarantine, and speed scaling. */
typedef struct {
    double holdoff_s;                 /* minimum time from two-finger landing before scroll unlocks (s) */
    double bezel_top_mm;              /* top-bezel quarantine zone height (mm) */
    double bezel_side_mm;             /* side-bezel quarantine zone width (mm) */
    double bezel_bottom_mm;           /* bottom-bezel quarantine zone height (mm) */
    double bezel_swipe_y_mm;          /* max landing y_mm for bottom-bezel upward-entry quarantine (mm) */
    double bezel_swipe_orig_mm;       /* max back-projected origin y_mm for bottom-bezel entry quarantine (mm) */
    double bezel_swipe_dt_s;          /* back-projection window for bottom-bezel entry quarantine (s) */
    double bezel_swipe_speed_mm_s;    /* min upward entry speed for bottom-bezel quarantine (mm/s; 0 disables) */
    double bezel_holdoff_s;           /* quarantine holdoff duration when landing in a bezel zone (s) */
    double break_min_size;            /* min contact size to include BREAK_TOUCH lift centroid (0 disables) */
    double peel_min_size;             /* min contact size to suppress peel-off distortion (0 disables) */
    double speed_ema_s;               /* active scroll speed smoothing time constant (s) */
    double low_rate_pt_s;             /* slow-scroll floor output rate (pt/s) */
    double low_knee_mm_s;             /* finger speed knee for slow-scroll floor blend (mm/s) */
    tpp_curve_t curve;
    bool quantize_integers;           /* true truncates scroll deltas to whole pixels for macOS trace replay */
    uint8_t reserved[7];              /* always 0; pads struct to 8-byte boundary on 32-bit and 64-bit */
} tpp_scroll_params_t;

/* FSM 4: Velocity-feedforward zero-lag smoother for high-friction stick-slip chatter.
 * Active when tpp_config_t.scroll_friction_smooth_tau_s > 0.0.
 */
typedef struct {
    double velocity_ema_s;            /* slow feedforward velocity EMA time constant (> 0, s; default 0.120) */
    double feedforward_gain;          /* steady-state lag cancellation gain k_ff ([0.0, 1.0]; default 0.90) */
    double max_lead_mm;               /* max forward lead ahead of raw finger (>= 0, mm; 0.0 enforces zero lead; default 0.25) */
    double reversal_snap_mm;          /* reverse travel to flush residual lag (>= 0, mm; 0 disables; default 0.15) */
} tpp_friction_params_t;

/* FSM 4: Inertial scroll momentum launch, ramp, and deceleration. */
typedef struct {
    double min_raw_mm_s;              /* min lift speed required to launch momentum (mm/s) */
    double axis_lock_ratio;           /* cross-axis suppression ratio on momentum launch */
    double launch_ema_s;              /* fast launch-speed smoothing time constant (s) */
    double launch_slow_ema_s;         /* slower launch-speed smoothing time constant for long drags (s) */
    double launch_slow_t_lo_s;        /* scroll duration where launch EMA begins blending to slow (s) */
    double launch_slow_t_hi_s;        /* scroll duration where launch EMA completes blend to slow (s; >= lo) */
    double boost_high;                /* high-speed launch gain multiplier */
    double reversal_scale;            /* launch scale factor after a rapid direction reversal */
    double reversal_window_s;         /* window within which a reversal applies reversal_scale (s) */
    double max_speed_pt_s;            /* maximum momentum coast speed (> 0, pt/s) */
    double ramp_s;                    /* launch transition ramp duration (s) */
    double ramp_start;                /* base launch ramp initial scale */
    double ramp_speed_knee_pt_s;      /* launch speed above which ramp_speed_slope boosts start scale (pt/s) */
    double ramp_speed_slope;          /* scale gain per (pt/s) above ramp_speed_knee_pt_s */
    double ramp_start_max;            /* upper cap on ramped launch start scale (0 disables; else >= ramp_start) */
    double tau_s;                     /* primary exponential decay time constant (> 0, s) */
    double tau_tail_s;                /* low-speed decay time constant (s; 0 disables tail taper) */
    double tau_speed_lo_pt_s;         /* coast speed where decay tau begins blending from tail (pt/s) */
    double tau_speed_hi_pt_s;         /* coast speed where decay tau reaches tau_s (pt/s; >= lo) */
    double decel_max_pt_s2;           /* deceleration cap in pt/s^2 (0 disables) */
    double stop_pt_s;                 /* coast speed threshold below which momentum stops (pt/s) */
    tpp_curve_t curve;
} tpp_momentum_params_t;

/* FSM 4: Two-finger pinch and rotation unlock thresholds and wide-span touchdown cap. */
typedef struct {
    double min_span_mm;               /* min finger separation for pinch/rotate (> 0, mm) */
    double max_touchdown_span_mm;     /* max interior touchdown span for pinch-only hold (mm; 0 disables extension) */
    double distance_mm;               /* radial span change required to unlock pinch (> 0, mm) */
    double rotate_deg;                /* chord rotation required to unlock pinch (> 0, deg) */
    double rotate_arc_mm;             /* minimum rotational arc travel to unlock pinch (> 0, mm) */
    double scroll_rel_ratio;          /* min relative-deformation-to-centroid ratio for pinch (> 0) */
} tpp_pinch_params_t;

/* Async hardware telemetry demand and tap-verification timing ceilings. */
typedef struct {
    double tap_verify_ceiling_s;      /* max grace wait from touchdown when tap_drag == false (default 0.080; 0 disables) */
    double palm_verify_max_travel_mm; /* travel past which core skips async palm verification (default 4.0; 0 disables) */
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
    tpp_friction_params_t friction;
    tpp_momentum_params_t momentum;
    tpp_pinch_params_t pinch;
    tpp_telemetry_params_t telemetry;
} tpp_params_t;

/* Populate default low-level physics parameters (continuous Wayland pixel mode).
 * Pass params_size == sizeof(tpp_params_t); returns false without touching params otherwise.
 */
TPP_API bool tpp_params_default(tpp_params_t *params, size_t params_size);

/* Return true if params is non-NULL, params_size == sizeof(tpp_params_t),
 * and every parameter is finite and within valid physical bounds.
 */
TPP_API bool tpp_params_validate(const tpp_params_t *params, size_t params_size);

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
