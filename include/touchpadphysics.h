#ifndef TOUCHPADPHYSICS_H
#define TOUCHPADPHYSICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef TPP_API
#  if defined(_WIN32) || defined(__CYGWIN__)
#    ifdef TPP_BUILDING_SHARED
#      define TPP_API __declspec(dllexport)
#    else
#      define TPP_API
#    endif
#  elif defined(__GNUC__) && __GNUC__ >= 4
#    define TPP_API __attribute__((visibility("default")))
#  else
#    define TPP_API
#  endif
#endif

#define TPP_MAX_CONTACTS 10
#define TPP_MAX_EVENTS 16
#define TPP_DEFAULT_LOOKBACK_NS 8500000ULL

/* Standard Linux input-event-codes button values. */
#define TPP_BTN_LEFT   0x110U
#define TPP_BTN_RIGHT  0x111U
#define TPP_BTN_MIDDLE 0x112U

typedef struct tpp_engine tpp_engine_t;

typedef struct {
    double width_mm;             /* required > 0; tpp_engine_create returns NULL otherwise */
    double height_mm;            /* required > 0; tpp_engine_create returns NULL otherwise */
    uint64_t lookback_ns;        /* 0 => default 8,500,000 ns */
    bool is_buttonpad;           /* true on single-switch clickpads; enables 1/2/3-finger clickfinger */
} tpp_device_info_t;

typedef struct {
    double pointer_scale;        /* default 1.0 */
    double scroll_scale;         /* default 1.0 */
    double dwt_timeout_s;        /* quiet window after non-modifier key press (default 0.300) */
    double tap_drag_timeout_s;   /* max gap between tap lift and re-touch to hold BTN_LEFT (default 0.200) */
    bool natural_scroll;         /* default true; false negates both scroll axes */
    bool tap_to_click;           /* default true; maps 1/2/3-finger taps to left/right/middle */
    bool tap_drag;               /* default true; holds BTN_LEFT when re-touching after a 1-finger tap */
    bool momentum_enabled;       /* default true */
    bool disable_while_typing;   /* default true */
} tpp_config_t;

typedef enum {
    TPP_CONTACT_NOT_TOUCHING = 0,
    TPP_CONTACT_START_IN_RANGE = 1,
    TPP_CONTACT_HOVER = 2,
    TPP_CONTACT_MAKE_TOUCH = 3,
    TPP_CONTACT_TOUCHING = 4,
    TPP_CONTACT_BREAK_TOUCH = 5
} tpp_contact_state_t;

typedef struct {
    int32_t id;                  /* unique per finger touch until lift-off */
    int32_t state;               /* tpp_contact_state_t value; emit MAKE_TOUCH on first touch frame, then TOUCHING */
    double x_mm;                 /* distance from left edge (mm) */
    double y_mm;                 /* distance from bottom edge (mm) */
    double size;                 /* normalized contact area; pass 0.0 when unavailable */
} tpp_contact_t;

typedef enum {
    TPP_PHASE_NONE = 0,
    TPP_PHASE_MAY_BEGIN,
    TPP_PHASE_BEGAN,
    TPP_PHASE_CHANGED,
    TPP_PHASE_ENDED,
    TPP_PHASE_CANCELLED
} tpp_phase_t;

typedef enum {
    TPP_EVENT_NONE = 0,
    TPP_EVENT_POINTER_MOTION = 1,
    TPP_EVENT_BUTTON = 2,
    TPP_EVENT_SCROLL = 3,
    TPP_EVENT_SCROLL_STOP = 4,
    TPP_EVENT_GESTURE_SWIPE_BEGIN = 5,
    TPP_EVENT_GESTURE_SWIPE_UPDATE = 6,
    TPP_EVENT_GESTURE_SWIPE_END = 7
} tpp_event_type_t;

typedef enum {
    TPP_SCROLL_STOP_NATURAL = 0,      /* lift below launch threshold or momentum decayed to rest */
    TPP_SCROLL_STOP_TOUCH_CAUGHT = 1, /* finger touchdown stopped active momentum */
    TPP_SCROLL_STOP_CANCELLED = 2     /* modifier press, focus change, config disable, or engine reset */
} tpp_scroll_stop_reason_t;

typedef enum {
    TPP_MOD_NONE  = 0,
    TPP_MOD_CTRL  = 1U << 0,
    TPP_MOD_ALT   = 1U << 1,
    TPP_MOD_SUPER = 1U << 2,
    TPP_MOD_SHIFT = 1U << 3
} tpp_modifier_t;

typedef struct {
    double dx;                        /* Wayland logical pixels (+x right) */
    double dy;                        /* Wayland logical pixels (+y down) */
} tpp_event_pointer_motion_t;

typedef struct {
    uint32_t code;                    /* TPP_BTN_LEFT / RIGHT / MIDDLE */
    bool pressed;                     /* true = press, false = release */
} tpp_event_button_t;

typedef struct {
    double dx;                        /* Wayland logical pixels (+x right), WL_POINTER_AXIS_SOURCE_FINGER */
    double dy;                        /* Wayland logical pixels (+y down), WL_POINTER_AXIS_SOURCE_FINGER */
    uint32_t scroll_phase;            /* tpp_phase_t for active fingers */
    uint32_t momentum_phase;          /* tpp_phase_t for inertial coasting */
} tpp_event_scroll_t;

typedef struct {
    uint32_t reason;                  /* tpp_scroll_stop_reason_t */
    bool horizontal;                  /* emit wl_pointer::axis_stop(HORIZONTAL) */
    bool vertical;                    /* emit wl_pointer::axis_stop(VERTICAL) */
} tpp_event_scroll_stop_t;

typedef struct {
    int32_t fingers;                  /* >= 3 */
} tpp_event_gesture_swipe_begin_t;

typedef struct {
    double dx_mm;                     /* physical centroid delta in mm (+x right) */
    double dy_mm;                     /* physical centroid delta in mm (+y down) */
    int32_t fingers;                  /* >= 3 */
} tpp_event_gesture_swipe_update_t;

typedef struct {
    int32_t fingers;                  /* retained active finger count (>= 3) */
    bool cancelled;                   /* true on reset or interruption */
} tpp_event_gesture_swipe_end_t;

typedef union {
    tpp_event_pointer_motion_t pointer_motion;
    tpp_event_button_t button;
    tpp_event_scroll_t scroll;
    tpp_event_scroll_stop_t scroll_stop;
    tpp_event_gesture_swipe_begin_t gesture_swipe_begin;
    tpp_event_gesture_swipe_update_t gesture_swipe_update;
    tpp_event_gesture_swipe_end_t gesture_swipe_end;
} tpp_event_data_t;

typedef struct {
    uint32_t type;                    /* tpp_event_type_t */
    uint32_t reserved;                /* always 0 */
    tpp_event_data_t data;
} tpp_event_t;

/* Ordered event batch returned by mutating engine functions.
 * Output sign conventions:
 * - pointer_motion: Wayland logical pixels (+x right, +y down).
 * - scroll: Wayland logical pixels (+x right, +y down) for WL_POINTER_AXIS_SOURCE_FINGER;
 *   setting natural_scroll = false negates both scroll axes.
 * - gesture_swipe_update: 1:1 physical centroid delta in mm (+x right, +y down).
 */
typedef struct {
    uint32_t count;                   /* populated entries in events[0..count-1] */
    bool overflow;                    /* true if more than TPP_MAX_EVENTS occurred in one call */
    bool need_vsync_tick;             /* keep calling tpp_tick_vsync() on each VBlank while true */
    uint16_t reserved;                /* always 0; aligns events to offset 8 */
    tpp_event_t events[TPP_MAX_EVENTS];
} tpp_event_batch_t;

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

/* Low-level physics parameters exposed for tuning and conformance tests. */
typedef struct {
    double pad_width_mm;
    double pad_height_mm;
    double palm_edge_x_mm;
    double palm_max_size;
    double palm_pair_exempt_mm;
    double scroll_max_span_mm;

    double ptr_touchdown_mm;
    double ptr_touchdown_fast_mm;
    double ptr_touchdown_v_lo;
    double ptr_touchdown_v_hi;
    double ptr_holdoff_s;
    double ptr_click_breakout_mm;
    double ptr_click_ramp_s;
    double ptr_bloom_rate;
    double ptr_bloom_max_mm_s;
    double ptr_breakout_mm;
    double ptr_speed_ema_s;
    tpp_curve_t ptr_curve;

    double scroll_touchdown_mm;
    double scroll_holdoff_s;
    double scroll_bezel_top_mm;
    double scroll_bezel_side_mm;
    double scroll_bezel_bottom_mm;
    double scroll_bezel_swipe_y_mm;
    double scroll_bezel_swipe_orig_mm;
    double scroll_bezel_swipe_dt_s;
    double scroll_bezel_swipe_v_mm_s;
    double scroll_bezel_holdoff_s;
    double scroll_breakout_mm;
    double scroll_break_min_size;
    double scroll_speed_ema_s;
    double scroll_low_rate_pt_s;
    double scroll_low_knee_mm_s;
    double scroll_natural_sign;
    bool scroll_quantize_integers;
    tpp_curve_t scroll_curve;

    double momentum_min_raw_mm_s;
    double momentum_axis_lock_ratio;
    double momentum_launch_ema_s;
    double momentum_launch_slow_ema_s;
    double momentum_launch_slow_t_lo_s;
    double momentum_launch_slow_t_hi_s;
    double scroll_peel_min_size;
    double momentum_boost_high;
    double momentum_reversal_scale;
    double momentum_reversal_window_s;
    double momentum_max_speed_pt_s;
    double momentum_ramp_s;
    double momentum_ramp_start;
    double momentum_ramp_v_knee_pt_s;
    double momentum_ramp_v_slope;
    double momentum_ramp_s0_max;
    double momentum_tau_s;
    double momentum_tau_tail_s;
    double momentum_tau_v_lo_pt_s;
    double momentum_tau_v_hi_pt_s;
    double momentum_decel_max;
    double momentum_stop_pt_s;
    tpp_curve_t momentum_curve;
} tpp_params_t;

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(offsetof(tpp_contact_t, id) == 0, "tpp_contact_t.id offset mismatch");
_Static_assert(offsetof(tpp_contact_t, state) == 4, "tpp_contact_t.state offset mismatch");
_Static_assert(offsetof(tpp_contact_t, x_mm) == 8, "tpp_contact_t.x_mm offset mismatch");
_Static_assert(offsetof(tpp_contact_t, y_mm) == 16, "tpp_contact_t.y_mm offset mismatch");
_Static_assert(offsetof(tpp_contact_t, size) == 24, "tpp_contact_t.size offset mismatch");
_Static_assert(sizeof(tpp_contact_t) == 32, "tpp_contact_t size mismatch");
_Static_assert(offsetof(tpp_event_t, data) == 8, "tpp_event_t.data offset mismatch");
_Static_assert(sizeof(tpp_event_t) == 32, "tpp_event_t size mismatch");
_Static_assert(offsetof(tpp_event_batch_t, events) == 8, "tpp_event_batch_t.events offset mismatch");
_Static_assert(sizeof(tpp_event_batch_t) == 520, "tpp_event_batch_t size mismatch");
#endif

/* Clock-domain contract:
 * - t_ns, now_ns, and target_present_ns must share one monotonic clock (e.g. CLOCK_MONOTONIC).
 * - hw_t_ns may use the hardware sensor clock, or pass t_ns when unavailable.
 *
 * Output batch contract:
 * - Every mutating function taking tpp_event_batch_t *out accepts out == NULL (engine state
 *   still mutates and emitted events are discarded) and returns need_vsync_tick, except
 *   tpp_engine_reset(), which returns void and sets out->need_vsync_tick = false when out != NULL.
 */

/* Populate default high-level configuration. */
TPP_API void tpp_config_default(tpp_config_t *cfg);

/* Populate default low-level physics parameters (continuous Wayland pixel mode). */
TPP_API void tpp_params_default(tpp_params_t *params);

/* Create an engine instance.
 * Returns NULL if dev is NULL or width_mm <= 0 or height_mm <= 0 (or non-finite).
 * Passing cfg == NULL applies tpp_config_default().
 */
TPP_API tpp_engine_t *tpp_engine_create(const tpp_device_info_t *dev, const tpp_config_t *cfg);
TPP_API void tpp_engine_destroy(tpp_engine_t *eng);

/* Update runtime configuration without resetting active contacts.
 * Emits cleanup events into out if disabling momentum or tap-drag stops an active interaction.
 * Accepts out == NULL. Returns tpp_need_vsync_tick(eng).
 */
TPP_API bool tpp_engine_set_config(tpp_engine_t *eng,
                                   const tpp_config_t *cfg,
                                   tpp_event_batch_t *out);

/* Read or override low-level physics parameters (primarily for tuning and conformance tests). */
TPP_API void tpp_engine_get_params(const tpp_engine_t *eng, tpp_params_t *out);
TPP_API void tpp_engine_set_params(tpp_engine_t *eng, const tpp_params_t *params);

/* Clear all active contacts, buffered frames, tap state, and momentum.
 * Call on VT switch, suspend/resume, or SYN_DROPPED.
 * Emits button release, scroll stop (CANCELLED), and gesture end (cancelled = true) events
 * into out for any active interactions before clearing state. Accepts out == NULL.
 */
TPP_API void tpp_engine_reset(tpp_engine_t *eng, tpp_event_batch_t *out);

/* Record one raw sensor frame (call on every evdev SYN_REPORT).
 * Ordering contract: when a SYN_REPORT includes both contacts and physical button transitions,
 * invoke tpp_push_contacts() before tpp_push_button().
 * Returns true while the compositor must schedule tpp_tick_vsync() on each VBlank.
 */
TPP_API bool tpp_push_contacts(tpp_engine_t *eng,
                               uint64_t t_ns,
                               uint64_t hw_t_ns,
                               const tpp_contact_t *contacts,
                               int32_t n_contacts);

/* Process a physical button press or release immediately without waiting for VBlank.
 * Flushes the latest pushed contacts so clickfinger routing sees live fingers; may emit
 * pointer, scroll, scroll stop, or gesture events ahead of TPP_EVENT_BUTTON.
 * Accepts out == NULL. Returns tpp_need_vsync_tick(eng).
 */
TPP_API bool tpp_push_button(tpp_engine_t *eng,
                             uint64_t t_ns,
                             uint32_t phys_btn_code,
                             bool is_down,
                             tpp_event_batch_t *out);

/* Record a non-modifier key press for disable-while-typing (DWT).
 * Arms DWT for dwt_timeout_s without interrupting active drags or scrolls. Emits no events.
 */
TPP_API void tpp_notify_typing_activity(tpp_engine_t *eng, uint64_t t_ns);

/* Update held keyboard modifiers (bitmask of tpp_modifier_t).
 * Holding TPP_MOD_CTRL, TPP_MOD_ALT, or TPP_MOD_SUPER cancels active momentum and emits
 * TPP_EVENT_SCROLL_STOP with TPP_SCROLL_STOP_CANCELLED. TPP_MOD_SHIFT does not cancel momentum.
 * Accepts out == NULL. Returns tpp_need_vsync_tick(eng).
 */
TPP_API bool tpp_set_modifiers(tpp_engine_t *eng,
                               uint32_t modifiers,
                               tpp_event_batch_t *out);

/* Cancel active momentum when pointer focus changes or a surface unmaps.
 * Emits TPP_EVENT_SCROLL_STOP with TPP_SCROLL_STOP_CANCELLED into out for the previous surface.
 * Accepts out == NULL. Returns tpp_need_vsync_tick(eng).
 */
TPP_API bool tpp_notify_focus_changed(tpp_engine_t *eng,
                                      tpp_event_batch_t *out);

/* Sample buffered contacts at target_present_ns and advance momentum by one display frame.
 * Call once per VBlank right before sending Wayland frame callbacks while tpp_need_vsync_tick() is true.
 * Accepts out == NULL. Returns tpp_need_vsync_tick(eng).
 */
TPP_API bool tpp_tick_vsync(tpp_engine_t *eng,
                            uint64_t target_present_ns,
                            uint64_t now_ns,
                            tpp_event_batch_t *out);

/* Return true while contacts are active/buffered, a tap-drag release timer is pending, or momentum coasts. */
TPP_API bool tpp_need_vsync_tick(const tpp_engine_t *eng);

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_H */
