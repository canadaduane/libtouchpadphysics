#ifndef TOUCHPADPHYSICS_H
#define TOUCHPADPHYSICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics-log.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_VERSION_MAJOR 0
#define TPP_VERSION_MINOR 1
#define TPP_VERSION_PATCH 0

#define TPP_MAX_CONTACTS 10
#define TPP_MAX_EVENTS 16
#define TPP_DEFAULT_LOOKBACK_NS 8500000ULL
#define TPP_MAX_LOOKBACK_NS     100000000ULL

#define TPP_MAX_FIRMWARE_DEADBAND_MM      2.0
#define TPP_MAX_TOUCHDOWN_MM              5.0
#define TPP_MAX_REVERSAL_CUSHION_MM       1.0
#define TPP_DEFAULT_FRICTION_SMOOTH_TAU_S 0.035 /* default active-scroll stick-slip smoother tau (s) */
#define TPP_MAX_FRICTION_SMOOTH_TAU_S     0.100 /* max scroll_friction_smooth_tau_s (s) */
#define TPP_DEFAULT_FINE_SCALE            0.25  /* default fine-pointer and fine-scroll multiplier */
#define TPP_MIN_FINE_SCALE                0.1   /* min fine_pointer_scale and fine_scroll_scale */
#define TPP_MAX_FINE_SCALE                10.0  /* max fine_pointer_scale and fine_scroll_scale */
#define TPP_GESTURE_PX_PER_MM             10.0  /* standard Wayland/libinput normalized gesture px/mm scale */

/* Standard Linux input-event-codes button values. */
#define TPP_BTN_LEFT   0x110U
#define TPP_BTN_RIGHT  0x111U
#define TPP_BTN_MIDDLE 0x112U

typedef struct tpp_engine tpp_engine_t;

/* Zero-initialize (= {0}) before setting width_mm and height_mm so future fields default safely. */
typedef struct {
    double width_mm;             /* required > 0; tpp_engine_create returns NULL otherwise */
    double height_mm;            /* required > 0; tpp_engine_create returns NULL otherwise */
    uint64_t lookback_ns;        /* 0 => default 8,500,000 ns; valid [0, TPP_MAX_LOOKBACK_NS] */
    bool is_clickpad;           /* true on single-switch clickpads; uses click_method for physical clicks */
    uint8_t reserved[7];         /* always 0; aligns x_counts to offset 32 */
    uint32_t x_counts;           /* logical X axis span (max - min); 0 disables X quantization smoothing */
    uint32_t y_counts;           /* logical Y axis span (max - min); 0 disables Y quantization smoothing */
    double firmware_deadband_mm; /* sensor MCU hysteresis in mm (default 0.0; valid [0.0, TPP_MAX_FIRMWARE_DEADBAND_MM]) */
} tpp_device_info_t;

typedef enum {
    TPP_DRAG_LOCK_NONE = 0,
    TPP_DRAG_LOCK_TIMEOUT = 1,
    TPP_DRAG_LOCK_STICKY = 2
} tpp_drag_lock_t;

typedef enum {
    TPP_TAP_MAP_LRM = 0,             /* 1-finger left, 2-finger right, 3-finger middle */
    TPP_TAP_MAP_LMR = 1              /* 1-finger left, 2-finger middle, 3-finger right */
} tpp_tap_button_map_t;

typedef enum {
    TPP_CLICK_METHOD_CLICKFINGER = 0,  /* clickpads: 1/2/3-finger left/right/middle */
    TPP_CLICK_METHOD_BUTTON_AREAS = 1, /* clickpads: bottom left/middle/right software button areas */
    TPP_CLICK_METHOD_NONE = 2          /* clickpads: physical click always emits BTN_LEFT */
} tpp_click_method_t;

typedef enum {
    TPP_ACCEL_ADAPTIVE = 0,            /* 3-segment speed-adaptive pointer acceleration curve */
    TPP_ACCEL_FLAT = 1                 /* constant linear pointer gain regardless of finger speed */
} tpp_accel_profile_t;

typedef enum {
    TPP_SCROLL_TWO_FINGER = 0,         /* two-finger 2D scrolling */
    TPP_SCROLL_EDGE = 1,               /* single-finger vertical scrolling along the right edge strip */
    TPP_SCROLL_NONE = 2                /* scrolling disabled (2-finger tap and clickfinger still work) */
} tpp_scroll_method_t;

typedef enum {
    TPP_MULTIFINGER_DRAG_NONE = 0,      /* disabled; 3+ finger motion emits swipe gestures */
    TPP_MULTIFINGER_DRAG_3_FINGERS = 1, /* 3-finger drag (4-finger swipes stay intact) */
    TPP_MULTIFINGER_DRAG_4_FINGERS = 2  /* 4-finger drag (3-finger swipes stay intact) */
} tpp_multifinger_drag_t;

typedef struct {
    double pointer_scale;            /* default 1.0; must be finite and > 0.0 */
    double scroll_scale;             /* default 1.0; must be finite and > 0.0 */
    double fine_pointer_scale;       /* default 0.25; valid [TPP_MIN_FINE_SCALE, TPP_MAX_FINE_SCALE] */
    double fine_scroll_scale;        /* default 0.25; valid [TPP_MIN_FINE_SCALE, TPP_MAX_FINE_SCALE] */
    double dwt_timeout_s;            /* quiet window after non-modifier key press (default 0.300; finite >= 0.0, 0.0 disables) */
    double tap_drag_timeout_s;       /* max gap between tap lift and re-touch to hold BTN_LEFT (default 0.180; finite >= 0.0, 0.0 disables) */
    double tap_drag_lock_timeout_s;  /* max lift gap to resume drag in TIMEOUT drag-lock (default 0.500; finite >= 0.0, 0.0 disables) */
    double multifinger_drag_timeout_s; /* post-lift clutch grace window for multifinger drag (default 0.500; finite >= 0.0, 0.0 releases immediately) */
    double pointer_touchdown_mm;     /* portable 1-finger unlock travel in mm (default 0.90; valid [0.0, TPP_MAX_TOUCHDOWN_MM]) */
    double scroll_touchdown_mm;      /* portable 2-finger/edge scroll unlock travel in mm (default 1.62; valid [0.0, TPP_MAX_TOUCHDOWN_MM]) */
    double reversal_cushion_mm;      /* portable direction-reversal deadband in mm (default 0.1875; valid [0.0, TPP_MAX_REVERSAL_CUSHION_MM]) */
    double scroll_friction_smooth_tau_s; /* active-scroll stick-slip smoother tau in s (default 0.035; valid [0.0, TPP_MAX_FRICTION_SMOOTH_TAU_S], 0.0 disables) */
    uint32_t tap_drag_lock;          /* tpp_drag_lock_t (default TPP_DRAG_LOCK_NONE) */
    uint32_t tap_button_map;         /* tpp_tap_button_map_t (default TPP_TAP_MAP_LRM) */
    uint32_t click_method;           /* tpp_click_method_t (default TPP_CLICK_METHOD_CLICKFINGER) */
    uint32_t accel_profile;          /* tpp_accel_profile_t (default TPP_ACCEL_ADAPTIVE) */
    uint32_t scroll_method;          /* tpp_scroll_method_t (default TPP_SCROLL_TWO_FINGER) */
    uint32_t multifinger_drag;       /* tpp_multifinger_drag_t (default TPP_MULTIFINGER_DRAG_NONE) */
    bool natural_scroll;             /* default true; false negates both scroll axes */
    bool tap_to_click;               /* default true; maps 1/2/3-finger taps per tap_button_map */
    bool tap_drag;                   /* default true; requires tap_to_click == true; holds BTN_LEFT on tap-and-retouch */
    bool momentum_enabled;           /* default true */
    bool disable_while_typing;       /* default true */
    bool left_handed;                /* default false; swaps physical/softbutton left and right (not taps or clickfinger) */
    bool middle_button_emulation;    /* default false; 50 ms L+R chord on 2-button pads, or 2-zone L+R on BUTTON_AREAS clickpads */
    bool pinch_enabled;              /* default true; enables 2-finger pinch and rotation gestures */
} tpp_config_t;

typedef enum {
    TPP_CONTACT_NOT_TOUCHING = 0,
    TPP_CONTACT_START_IN_RANGE = 1,
    TPP_CONTACT_HOVER = 2,
    TPP_CONTACT_MAKE_TOUCH = 3,
    TPP_CONTACT_TOUCHING = 4,
    TPP_CONTACT_BREAK_TOUCH = 5
} tpp_contact_state_t;

typedef enum {
    TPP_CONTACT_HAS_SIZE        = 1U << 0, /* size holds normalized finger area (1.0 = typical fingertip) */
    TPP_CONTACT_HAS_ELLIPSE     = 1U << 1, /* major_mm and minor_mm hold physical ellipse axes in mm */
    TPP_CONTACT_HAS_ORIENTATION = 1U << 2, /* orientation_rad holds major-axis angle in rad from +x */
    TPP_CONTACT_HAS_PRESSURE    = 1U << 3, /* pressure holds calibrated contact intensity (1.0 = fingertip) */
    TPP_CONTACT_FW_PALM         = 1U << 4  /* firmware explicitly classified this contact as a palm */
} tpp_contact_flags_t;

/* Valid tpp_contact_flags_t bits accepted on tpp_contact_telemetry_t (HAS_SIZE is ignored). */
#define TPP_CONTACT_TELEMETRY_FLAGS_MASK \
    (TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_ORIENTATION | \
     TPP_CONTACT_HAS_PRESSURE | TPP_CONTACT_FW_PALM)

typedef struct {
    int32_t id;                  /* unique per finger touch until lift-off */
    uint32_t state;              /* tpp_contact_state_t value; emit MAKE_TOUCH on first touch frame, then TOUCHING */
    uint32_t flags;              /* bitmask of tpp_contact_flags_t */
    uint32_t reserved;           /* always 0 */
    double x_mm;                 /* distance from left edge (mm) */
    double y_mm;                 /* distance from bottom edge (mm) */
    double size;                 /* normalized contact area (valid when TPP_CONTACT_HAS_SIZE is set) */
    double major_mm;             /* contact ellipse major axis in mm (valid when TPP_CONTACT_HAS_ELLIPSE is set) */
    double minor_mm;             /* contact ellipse minor axis in mm (valid when TPP_CONTACT_HAS_ELLIPSE is set) */
    double orientation_rad;      /* ellipse major-axis angle in rad in (-pi/2, pi/2] from +x (valid when HAS_ORIENTATION) */
    double pressure;             /* calibrated contact intensity >= 0.0 (valid when TPP_CONTACT_HAS_PRESSURE is set) */
} tpp_contact_t;

typedef enum {
    TPP_TELEMETRY_REASON_TAP_VERIFY  = 1, /* unverified contact in an active or pending tap */
    TPP_TELEMETRY_REASON_PALM_VERIFY = 2  /* stationary live contact lacking physical ellipse/pressure */
} tpp_telemetry_reason_t;

typedef struct {
    int32_t contact_id;          /* matches tpp_contact_t.id */
    uint32_t reason;             /* tpp_telemetry_reason_t */
    uint32_t wanted_flags;       /* bitmask of tpp_contact_flags_t needed */
    uint32_t reserved;           /* always 0 */
    double x_mm;                 /* latest known X (current if live, else anchor) */
    double y_mm;                 /* latest known Y (current if live, else anchor) */
    uint64_t touchdown_ns;       /* host CLOCK_MONOTONIC landing timestamp */
    uint64_t deadline_ns;        /* host CLOCK_MONOTONIC ceiling after which reading is stale */
} tpp_telemetry_target_t;

typedef struct {
    uint32_t count;              /* populated entries in targets[0..count-1] */
    uint32_t reserved;           /* always 0 */
    tpp_telemetry_target_t targets[TPP_MAX_CONTACTS];
} tpp_telemetry_demand_t;

typedef struct {
    int32_t contact_id;          /* matches tpp_contact_t.id */
    uint32_t flags;              /* bitmask of TPP_CONTACT_TELEMETRY_FLAGS_MASK (HAS_SIZE is ignored) */
    uint64_t sample_time_ns;     /* host CLOCK_MONOTONIC sensor capture timestamp */
    double major_mm;             /* contact ellipse major axis in mm (valid if HAS_ELLIPSE) */
    double minor_mm;             /* contact ellipse minor axis in mm (valid if HAS_ELLIPSE) */
    double orientation_rad;      /* ellipse major-axis angle in rad (valid if HAS_ORIENTATION) */
    double pressure;             /* calibrated contact intensity >= 0.0 (valid if HAS_PRESSURE) */
} tpp_contact_telemetry_t;

typedef enum {
    TPP_PHASE_NONE = 0,
    TPP_PHASE_BEGAN = 1,
    TPP_PHASE_CHANGED = 2,
    TPP_PHASE_ENDED = 3
} tpp_phase_t;

typedef enum {
    TPP_EVENT_POINTER_MOTION = 1,
    TPP_EVENT_BUTTON = 2,
    TPP_EVENT_SCROLL = 3,
    TPP_EVENT_SCROLL_STOP = 4,
    TPP_EVENT_GESTURE_SWIPE_BEGIN = 5,
    TPP_EVENT_GESTURE_SWIPE_UPDATE = 6,
    TPP_EVENT_GESTURE_SWIPE_END = 7,
    TPP_EVENT_GESTURE_PINCH_BEGIN = 8,
    TPP_EVENT_GESTURE_PINCH_UPDATE = 9,
    TPP_EVENT_GESTURE_PINCH_END = 10
} tpp_event_type_t;

typedef enum {
    TPP_SCROLL_STOP_NATURAL = 0,      /* lift below launch threshold or momentum decayed to rest */
    TPP_SCROLL_STOP_TOUCH_CAUGHT = 1, /* finger touchdown stopped active momentum */
    TPP_SCROLL_STOP_CANCELLED = 2     /* momentum brake flag, focus change, config disable, or engine reset */
} tpp_scroll_stop_reason_t;

typedef enum {
    TPP_PHYSICS_FLAG_NONE           = 0,
    TPP_PHYSICS_FLAG_MOMENTUM_BRAKE = 1U << 0, /* cancel coasting momentum and suppress launch */
    TPP_PHYSICS_FLAG_FINE_POINTER   = 1U << 1, /* multiply pointer and 3/4-finger drag deltas by fine_pointer_scale */
    TPP_PHYSICS_FLAG_FINE_SCROLL    = 1U << 2  /* multiply active 2-finger and edge scroll deltas by fine_scroll_scale */
} tpp_physics_flags_t;

#define TPP_PHYSICS_FLAGS_MASK \
    (TPP_PHYSICS_FLAG_MOMENTUM_BRAKE | TPP_PHYSICS_FLAG_FINE_POINTER | \
     TPP_PHYSICS_FLAG_FINE_SCROLL)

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
    uint32_t reason;            /* tpp_scroll_stop_reason_t */
    bool horizontal;            /* emit wl_pointer::axis_stop(HORIZONTAL) */
    bool vertical;              /* emit wl_pointer::axis_stop(VERTICAL) */
    bool suppress_client_fling; /* true when Wayland compositors should emit a cancelled 2-finger hold */
    uint8_t reserved;           /* always 0 */
} tpp_event_scroll_stop_t;

typedef struct {
    int32_t fingers;                  /* >= 3 */
} tpp_event_gesture_swipe_begin_t;

typedef struct {
    double dx_mm;                     /* physical centroid delta in mm (+x right) */
    double dy_mm;                     /* physical centroid delta in mm (+y down) */
    int32_t fingers;                  /* >= 3 */
    uint32_t reserved;                /* always 0; aligns struct size to 24 bytes on 32-bit and 64-bit */
} tpp_event_gesture_swipe_update_t;

typedef struct {
    int32_t fingers;                  /* retained active finger count (>= 3) */
    bool cancelled;                   /* true on reset or interruption */
} tpp_event_gesture_swipe_end_t;

typedef struct {
    int32_t fingers;                  /* >= 2 */
} tpp_event_gesture_pinch_begin_t;

typedef struct {
    double dx_mm;                     /* physical centroid delta in mm (+x right) */
    double dy_mm;                     /* physical centroid delta in mm (+y down) */
    double scale;                     /* cumulative scale relative to pinch begin (> 0.0, starts at 1.0) */
    double rotation_deg;              /* incremental clockwise angle delta in degrees */
    int32_t fingers;                  /* >= 2 */
    uint32_t reserved;                /* always 0; aligns struct size to 40 bytes on 32-bit and 64-bit */
} tpp_event_gesture_pinch_update_t;

typedef struct {
    int32_t fingers;                  /* retained active finger count (>= 2) */
    bool cancelled;                   /* true on reset, config disable, or physical click */
} tpp_event_gesture_pinch_end_t;

typedef union {
    tpp_event_pointer_motion_t pointer_motion;
    tpp_event_button_t button;
    tpp_event_scroll_t scroll;
    tpp_event_scroll_stop_t scroll_stop;
    tpp_event_gesture_swipe_begin_t gesture_swipe_begin;
    tpp_event_gesture_swipe_update_t gesture_swipe_update;
    tpp_event_gesture_swipe_end_t gesture_swipe_end;
    tpp_event_gesture_pinch_begin_t gesture_pinch_begin;
    tpp_event_gesture_pinch_update_t gesture_pinch_update;
    tpp_event_gesture_pinch_end_t gesture_pinch_end;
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
 * - gesture_pinch_update: 1:1 physical centroid delta in mm (+x right, +y down),
 *   cumulative scale relative to pinch begin (> 0.0), and incremental clockwise rotation in degrees.
 */
typedef struct {
    uint32_t count;                   /* populated entries in events[0..count-1] */
    bool overflow;                    /* true if more than TPP_MAX_EVENTS occurred in one call */
    bool need_vsync_tick;             /* keep calling tpp_tick_vsync() on each VBlank while true */
    uint16_t reserved;                /* always 0; aligns events to offset 8 */
    tpp_event_t events[TPP_MAX_EVENTS];
} tpp_event_batch_t;

/* Clock-domain contract:
 * - t_ns, now_ns, and target_present_ns must share one monotonic clock (e.g. CLOCK_MONOTONIC).
 * - hw_t_ns may use the hardware sensor clock, or pass t_ns when unavailable.
 *
 * Output batch contract:
 * - Every mutating function taking tpp_event_batch_t *out accepts out == NULL (engine state
 *   still mutates and emitted events are discarded) and sets out->need_vsync_tick when out != NULL.
 * - Return values: tpp_engine_reset() returns void (out->need_vsync_tick = false);
 *   tpp_engine_set_config() returns true if applied and false if rejected (check out->need_vsync_tick
 *   or tpp_need_vsync_tick(eng) to schedule VBlank); all other batch-producing functions return
 *   need_vsync_tick directly.
 */

/* Return true if dev is non-NULL, width_mm and height_mm are finite and > 0,
 * lookback_ns is in [0, TPP_MAX_LOOKBACK_NS], and firmware_deadband_mm is finite
 * and in [0, TPP_MAX_FIRMWARE_DEADBAND_MM].
 */
TPP_API bool tpp_device_info_validate(const tpp_device_info_t *dev);

/* Populate default high-level configuration. */
TPP_API void tpp_config_default(tpp_config_t *cfg);

/* Return true if cfg is non-NULL, scales (> 0), fine scales (in [TPP_MIN_FINE_SCALE,
 * TPP_MAX_FINE_SCALE]), timeouts (>= 0), deadband targets (touchdown in [0, TPP_MAX_TOUCHDOWN_MM],
 * reversal_cushion in [0, TPP_MAX_REVERSAL_CUSHION_MM]), and scroll_friction_smooth_tau_s (in
 * [0, TPP_MAX_FRICTION_SMOOTH_TAU_S]) are finite, and enum fields hold valid values.
 */
TPP_API bool tpp_config_validate(const tpp_config_t *cfg);

typedef struct {
    uint32_t applied;  /* number of valid key=value overrides applied to *cfg */
    uint32_t rejected; /* number of malformed, unknown, or out-of-range tokens skipped */
} tpp_config_override_result_t;

/* Apply comma-separated key=value overrides (exact tpp_config_t field names, ASCII case-insensitive)
 * onto a valid *cfg. Returns {0, 0} without mutating *cfg if cfg == NULL, spec == NULL, or
 * !tpp_config_validate(cfg). Each entry is validated via tpp_config_validate() before committing;
 * invalid entries leave *cfg unchanged and increment result.rejected. Pure, zero-syscall, and
 * locale-independent.
 */
TPP_API tpp_config_override_result_t tpp_config_apply_overrides(tpp_config_t *cfg,
                                                                const char *spec);

/* Create an engine instance.
 * Returns NULL if dev fails tpp_device_info_validate(dev)
 * or cfg is non-NULL and fails tpp_config_validate(cfg).
 * Passing cfg == NULL applies tpp_config_default().
 */
TPP_API tpp_engine_t *tpp_engine_create(const tpp_device_info_t *dev, const tpp_config_t *cfg);
TPP_API void tpp_engine_destroy(tpp_engine_t *eng);

/* Update runtime configuration without resetting active contacts.
 * Returns true if cfg was valid and applied. Returns false without mutating engine state if
 * eng == NULL, cfg == NULL, or tpp_config_validate(cfg) fails (when out != NULL, out is still
 * initialized with count = 0 and out->need_vsync_tick = eng ? tpp_need_vsync_tick(eng) : false).
 * Emits cleanup events into out if changing scroll_method or multifinger_drag or disabling
 * momentum, tap-drag, or pinch stops an active interaction (switching to TPP_SCROLL_NONE also
 * cancels coasting momentum).
 * Accepts out == NULL. Check out->need_vsync_tick or tpp_need_vsync_tick(eng) to schedule VBlank.
 */
TPP_API bool tpp_engine_set_config(tpp_engine_t *eng,
                                   const tpp_config_t *cfg,
                                   tpp_event_batch_t *out);

/* Clear all active contacts, buffered frames, tap state, momentum, and held physics flags
 * (resetting flags to TPP_PHYSICS_FLAG_NONE so VT switch and suspend/resume fail safe).
 * Call on VT switch, suspend/resume, or SYN_DROPPED; after SYN_DROPPED recovery, callers should
 * re-push current seat flags via tpp_set_physics_flags().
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
                             bool pressed,
                             tpp_event_batch_t *out);

/* Record a non-modifier key press for disable-while-typing (DWT).
 * Arms DWT for dwt_timeout_s without interrupting active drags or scrolls. Emits no events.
 */
TPP_API void tpp_notify_typing_activity(tpp_engine_t *eng, uint64_t t_ns);

/* Update held semantic physics flags (bitmask of tpp_physics_flags_t; unknown bits are ignored).
 * Setting TPP_PHYSICS_FLAG_MOMENTUM_BRAKE cancels active momentum (emitting TPP_EVENT_SCROLL_STOP
 * with TPP_SCROLL_STOP_CANCELLED) and suppresses subsequent momentum launches while held.
 * Setting TPP_PHYSICS_FLAG_FINE_POINTER multiplies single-finger pointer and 3/4-finger drag
 * motion deltas by cfg.fine_pointer_scale.
 * Setting TPP_PHYSICS_FLAG_FINE_SCROLL multiplies active two-finger and edge scroll deltas by
 * cfg.fine_scroll_scale without altering momentum coasting or launch suppression.
 * Accepts out == NULL. Returns tpp_need_vsync_tick(eng).
 */
TPP_API bool tpp_set_physics_flags(tpp_engine_t *eng,
                                   uint32_t flags,
                                   tpp_event_batch_t *out);

/* Cancel active momentum when pointer focus changes or a surface unmaps.
 * Emits TPP_EVENT_SCROLL_STOP with TPP_SCROLL_STOP_CANCELLED into out for the previous surface.
 * Leaves active drags held so dragging across windows keeps TPP_BTN_LEFT pressed.
 * Accepts out == NULL. Returns tpp_need_vsync_tick(eng).
 */
TPP_API bool tpp_notify_focus_changed(tpp_engine_t *eng,
                                      tpp_event_batch_t *out);

/* Sample buffered contacts at target_present_ns, expire pending tap/button/drag timers,
 * and advance momentum by one display frame.
 * Call once per VBlank right before sending Wayland frame callbacks while tpp_need_vsync_tick() is true.
 * Accepts out == NULL. Returns tpp_need_vsync_tick(eng).
 */
TPP_API bool tpp_tick_vsync(tpp_engine_t *eng,
                            uint64_t target_present_ns,
                            uint64_t now_ns,
                            tpp_event_batch_t *out);

/* Return true while contacts are active/buffered, momentum coasts, or a tap, button, or drag timer is pending. */
TPP_API bool tpp_need_vsync_tick(const tpp_engine_t *eng);

/* Query which active or pending-tap contacts still need async hardware telemetry (size/pressure).
 * All returned timestamps use the host monotonic clock domain passed to tpp_push_contacts().
 */
TPP_API void tpp_engine_telemetry_demand(const tpp_engine_t *eng,
                                         tpp_telemetry_demand_t *out);

/* Report the attached hardware assist driver's observed p95 read latency and margin.
 * Engine derives its bounded tap-verify grace wait against params.telemetry.tap_verify_ceiling_s:
 * 0 when observed_tail_ns == 0 or observed_tail_ns > ceiling, else min(tail + margin, ceiling).
 * Pass (0, 0) when no hardware assist is attached or when the driver is in error backoff.
 */
TPP_API void tpp_engine_set_telemetry_latency(tpp_engine_t *eng,
                                              uint64_t observed_tail_ns,
                                              uint64_t margin_ns);

/* Deliver async contact geometry/pressure measurements from an optional hardware assist driver.
 * Promotes palm-classified live contacts to palm-locked, silently cancels pending taps in
 * TPP_TAP_TAPPED or verify wait, and early-releases verified taps waiting on telemetry.
 * Accepts out == NULL. Returns tpp_need_vsync_tick(eng).
 */
TPP_API bool tpp_push_contact_telemetry(tpp_engine_t *eng,
                                        const tpp_contact_telemetry_t *items,
                                        int32_t n_items,
                                        tpp_event_batch_t *out);

/* Configure structured pull-based diagnostic logging (default: TPP_LOG_OFF).
 * Invalid levels above TPP_LOG_TRACE are treated as TPP_LOG_OFF.
 * subsystem_mask is a bitmask of tpp_log_subsystem_t values (e.g. TPP_LOG_SUBSYS_ALL).
 */
TPP_API void tpp_engine_set_log_filter(tpp_engine_t *eng,
                                       uint32_t level,
                                       uint32_t subsystem_mask);

/* Drain up to max_records buffered log entries in FIFO order.
 * When out_records == NULL or max_records == 0, leaves the ring untouched, writes 0 to
 * *dropped_out (if non-NULL), and returns 0. Otherwise writes and resets the count of
 * records overwritten due to ring overflow into *dropped_out (if non-NULL).
 */
TPP_API uint32_t tpp_engine_drain_logs(tpp_engine_t *eng,
                                       tpp_log_record_t *out_records,
                                       uint32_t max_records,
                                       uint32_t *dropped_out);

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
/* Complete C11 ABI layout assertions shared with Rust bindings and trace replay tooling. */
_Static_assert(sizeof(tpp_device_info_t) == 48, "tpp_device_info_t size");
_Static_assert(offsetof(tpp_device_info_t, width_mm) == 0, "tpp_device_info_t.width_mm");
_Static_assert(offsetof(tpp_device_info_t, height_mm) == 8, "tpp_device_info_t.height_mm");
_Static_assert(offsetof(tpp_device_info_t, lookback_ns) == 16, "tpp_device_info_t.lookback_ns");
_Static_assert(offsetof(tpp_device_info_t, is_clickpad) == 24, "tpp_device_info_t.is_clickpad");
_Static_assert(offsetof(tpp_device_info_t, reserved) == 25, "tpp_device_info_t.reserved");
_Static_assert(offsetof(tpp_device_info_t, x_counts) == 32, "tpp_device_info_t.x_counts");
_Static_assert(offsetof(tpp_device_info_t, y_counts) == 36, "tpp_device_info_t.y_counts");
_Static_assert(offsetof(tpp_device_info_t, firmware_deadband_mm) == 40, "tpp_device_info_t.firmware_deadband_mm");

_Static_assert(sizeof(tpp_config_t) == 128, "tpp_config_t size");
_Static_assert(offsetof(tpp_config_t, pointer_scale) == 0, "tpp_config_t.pointer_scale");
_Static_assert(offsetof(tpp_config_t, scroll_scale) == 8, "tpp_config_t.scroll_scale");
_Static_assert(offsetof(tpp_config_t, fine_pointer_scale) == 16, "tpp_config_t.fine_pointer_scale");
_Static_assert(offsetof(tpp_config_t, fine_scroll_scale) == 24, "tpp_config_t.fine_scroll_scale");
_Static_assert(offsetof(tpp_config_t, dwt_timeout_s) == 32, "tpp_config_t.dwt_timeout_s");
_Static_assert(offsetof(tpp_config_t, tap_drag_timeout_s) == 40, "tpp_config_t.tap_drag_timeout_s");
_Static_assert(offsetof(tpp_config_t, tap_drag_lock_timeout_s) == 48, "tpp_config_t.tap_drag_lock_timeout_s");
_Static_assert(offsetof(tpp_config_t, multifinger_drag_timeout_s) == 56, "tpp_config_t.multifinger_drag_timeout_s");
_Static_assert(offsetof(tpp_config_t, pointer_touchdown_mm) == 64, "tpp_config_t.pointer_touchdown_mm");
_Static_assert(offsetof(tpp_config_t, scroll_touchdown_mm) == 72, "tpp_config_t.scroll_touchdown_mm");
_Static_assert(offsetof(tpp_config_t, reversal_cushion_mm) == 80, "tpp_config_t.reversal_cushion_mm");
_Static_assert(offsetof(tpp_config_t, scroll_friction_smooth_tau_s) == 88, "tpp_config_t.scroll_friction_smooth_tau_s");
_Static_assert(offsetof(tpp_config_t, tap_drag_lock) == 96, "tpp_config_t.tap_drag_lock");
_Static_assert(offsetof(tpp_config_t, tap_button_map) == 100, "tpp_config_t.tap_button_map");
_Static_assert(offsetof(tpp_config_t, click_method) == 104, "tpp_config_t.click_method");
_Static_assert(offsetof(tpp_config_t, accel_profile) == 108, "tpp_config_t.accel_profile");
_Static_assert(offsetof(tpp_config_t, scroll_method) == 112, "tpp_config_t.scroll_method");
_Static_assert(offsetof(tpp_config_t, multifinger_drag) == 116, "tpp_config_t.multifinger_drag");
_Static_assert(offsetof(tpp_config_t, natural_scroll) == 120, "tpp_config_t.natural_scroll");
_Static_assert(offsetof(tpp_config_t, tap_to_click) == 121, "tpp_config_t.tap_to_click");
_Static_assert(offsetof(tpp_config_t, tap_drag) == 122, "tpp_config_t.tap_drag");
_Static_assert(offsetof(tpp_config_t, momentum_enabled) == 123, "tpp_config_t.momentum_enabled");
_Static_assert(offsetof(tpp_config_t, disable_while_typing) == 124, "tpp_config_t.disable_while_typing");
_Static_assert(offsetof(tpp_config_t, left_handed) == 125, "tpp_config_t.left_handed");
_Static_assert(offsetof(tpp_config_t, middle_button_emulation) == 126, "tpp_config_t.middle_button_emulation");
_Static_assert(offsetof(tpp_config_t, pinch_enabled) == 127, "tpp_config_t.pinch_enabled");

_Static_assert(sizeof(tpp_config_override_result_t) == 8, "tpp_config_override_result_t size");
_Static_assert(offsetof(tpp_config_override_result_t, applied) == 0,
               "tpp_config_override_result_t.applied");
_Static_assert(offsetof(tpp_config_override_result_t, rejected) == 4,
               "tpp_config_override_result_t.rejected");

_Static_assert(sizeof(tpp_contact_t) == 72, "tpp_contact_t size");
_Static_assert(offsetof(tpp_contact_t, id) == 0, "tpp_contact_t.id");
_Static_assert(offsetof(tpp_contact_t, state) == 4, "tpp_contact_t.state");
_Static_assert(offsetof(tpp_contact_t, flags) == 8, "tpp_contact_t.flags");
_Static_assert(offsetof(tpp_contact_t, reserved) == 12, "tpp_contact_t.reserved");
_Static_assert(offsetof(tpp_contact_t, x_mm) == 16, "tpp_contact_t.x_mm");
_Static_assert(offsetof(tpp_contact_t, y_mm) == 24, "tpp_contact_t.y_mm");
_Static_assert(offsetof(tpp_contact_t, size) == 32, "tpp_contact_t.size");
_Static_assert(offsetof(tpp_contact_t, major_mm) == 40, "tpp_contact_t.major_mm");
_Static_assert(offsetof(tpp_contact_t, minor_mm) == 48, "tpp_contact_t.minor_mm");
_Static_assert(offsetof(tpp_contact_t, orientation_rad) == 56, "tpp_contact_t.orientation_rad");
_Static_assert(offsetof(tpp_contact_t, pressure) == 64, "tpp_contact_t.pressure");

_Static_assert(sizeof(tpp_telemetry_target_t) == 48, "tpp_telemetry_target_t size");
_Static_assert(offsetof(tpp_telemetry_target_t, contact_id) == 0, "tpp_telemetry_target_t.contact_id");
_Static_assert(offsetof(tpp_telemetry_target_t, reason) == 4, "tpp_telemetry_target_t.reason");
_Static_assert(offsetof(tpp_telemetry_target_t, wanted_flags) == 8, "tpp_telemetry_target_t.wanted_flags");
_Static_assert(offsetof(tpp_telemetry_target_t, reserved) == 12, "tpp_telemetry_target_t.reserved");
_Static_assert(offsetof(tpp_telemetry_target_t, x_mm) == 16, "tpp_telemetry_target_t.x_mm");
_Static_assert(offsetof(tpp_telemetry_target_t, y_mm) == 24, "tpp_telemetry_target_t.y_mm");
_Static_assert(offsetof(tpp_telemetry_target_t, touchdown_ns) == 32, "tpp_telemetry_target_t.touchdown_ns");
_Static_assert(offsetof(tpp_telemetry_target_t, deadline_ns) == 40, "tpp_telemetry_target_t.deadline_ns");

_Static_assert(sizeof(tpp_telemetry_demand_t) == 488, "tpp_telemetry_demand_t size");
_Static_assert(offsetof(tpp_telemetry_demand_t, count) == 0, "tpp_telemetry_demand_t.count");
_Static_assert(offsetof(tpp_telemetry_demand_t, reserved) == 4, "tpp_telemetry_demand_t.reserved");
_Static_assert(offsetof(tpp_telemetry_demand_t, targets) == 8, "tpp_telemetry_demand_t.targets");

_Static_assert(sizeof(tpp_contact_telemetry_t) == 48, "tpp_contact_telemetry_t size");
_Static_assert(offsetof(tpp_contact_telemetry_t, contact_id) == 0, "tpp_contact_telemetry_t.contact_id");
_Static_assert(offsetof(tpp_contact_telemetry_t, flags) == 4, "tpp_contact_telemetry_t.flags");
_Static_assert(offsetof(tpp_contact_telemetry_t, sample_time_ns) == 8, "tpp_contact_telemetry_t.sample_time_ns");
_Static_assert(offsetof(tpp_contact_telemetry_t, major_mm) == 16, "tpp_contact_telemetry_t.major_mm");
_Static_assert(offsetof(tpp_contact_telemetry_t, minor_mm) == 24, "tpp_contact_telemetry_t.minor_mm");
_Static_assert(offsetof(tpp_contact_telemetry_t, orientation_rad) == 32, "tpp_contact_telemetry_t.orientation_rad");
_Static_assert(offsetof(tpp_contact_telemetry_t, pressure) == 40, "tpp_contact_telemetry_t.pressure");

_Static_assert(sizeof(tpp_event_pointer_motion_t) == 16, "tpp_event_pointer_motion_t size");
_Static_assert(offsetof(tpp_event_pointer_motion_t, dx) == 0, "tpp_event_pointer_motion_t.dx");
_Static_assert(offsetof(tpp_event_pointer_motion_t, dy) == 8, "tpp_event_pointer_motion_t.dy");

_Static_assert(offsetof(tpp_event_button_t, code) == 0, "tpp_event_button_t.code");
_Static_assert(offsetof(tpp_event_button_t, pressed) == 4, "tpp_event_button_t.pressed");

_Static_assert(sizeof(tpp_event_scroll_t) == 24, "tpp_event_scroll_t size");
_Static_assert(offsetof(tpp_event_scroll_t, dx) == 0, "tpp_event_scroll_t.dx");
_Static_assert(offsetof(tpp_event_scroll_t, dy) == 8, "tpp_event_scroll_t.dy");
_Static_assert(offsetof(tpp_event_scroll_t, scroll_phase) == 16, "tpp_event_scroll_t.scroll_phase");
_Static_assert(offsetof(tpp_event_scroll_t, momentum_phase) == 20, "tpp_event_scroll_t.momentum_phase");

_Static_assert(sizeof(tpp_event_scroll_stop_t) == 8, "tpp_event_scroll_stop_t size");
_Static_assert(offsetof(tpp_event_scroll_stop_t, reason) == 0, "tpp_event_scroll_stop_t.reason");
_Static_assert(offsetof(tpp_event_scroll_stop_t, horizontal) == 4, "tpp_event_scroll_stop_t.horizontal");
_Static_assert(offsetof(tpp_event_scroll_stop_t, vertical) == 5, "tpp_event_scroll_stop_t.vertical");
_Static_assert(offsetof(tpp_event_scroll_stop_t, suppress_client_fling) == 6,
               "tpp_event_scroll_stop_t.suppress_client_fling");
_Static_assert(offsetof(tpp_event_scroll_stop_t, reserved) == 7, "tpp_event_scroll_stop_t.reserved");

_Static_assert(offsetof(tpp_event_gesture_swipe_begin_t, fingers) == 0, "tpp_event_gesture_swipe_begin_t.fingers");

_Static_assert(sizeof(tpp_event_gesture_swipe_update_t) == 24, "tpp_event_gesture_swipe_update_t size");
_Static_assert(offsetof(tpp_event_gesture_swipe_update_t, dx_mm) == 0, "tpp_event_gesture_swipe_update_t.dx_mm");
_Static_assert(offsetof(tpp_event_gesture_swipe_update_t, dy_mm) == 8, "tpp_event_gesture_swipe_update_t.dy_mm");
_Static_assert(offsetof(tpp_event_gesture_swipe_update_t, fingers) == 16, "tpp_event_gesture_swipe_update_t.fingers");
_Static_assert(offsetof(tpp_event_gesture_swipe_update_t, reserved) == 20, "tpp_event_gesture_swipe_update_t.reserved");

_Static_assert(offsetof(tpp_event_gesture_swipe_end_t, fingers) == 0, "tpp_event_gesture_swipe_end_t.fingers");
_Static_assert(offsetof(tpp_event_gesture_swipe_end_t, cancelled) == 4, "tpp_event_gesture_swipe_end_t.cancelled");

_Static_assert(offsetof(tpp_event_gesture_pinch_begin_t, fingers) == 0, "tpp_event_gesture_pinch_begin_t.fingers");

_Static_assert(sizeof(tpp_event_gesture_pinch_update_t) == 40, "tpp_event_gesture_pinch_update_t size");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, dx_mm) == 0, "tpp_event_gesture_pinch_update_t.dx_mm");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, dy_mm) == 8, "tpp_event_gesture_pinch_update_t.dy_mm");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, scale) == 16, "tpp_event_gesture_pinch_update_t.scale");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, rotation_deg) == 24, "tpp_event_gesture_pinch_update_t.rotation_deg");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, fingers) == 32, "tpp_event_gesture_pinch_update_t.fingers");
_Static_assert(offsetof(tpp_event_gesture_pinch_update_t, reserved) == 36, "tpp_event_gesture_pinch_update_t.reserved");

_Static_assert(offsetof(tpp_event_gesture_pinch_end_t, fingers) == 0, "tpp_event_gesture_pinch_end_t.fingers");
_Static_assert(offsetof(tpp_event_gesture_pinch_end_t, cancelled) == 4, "tpp_event_gesture_pinch_end_t.cancelled");

_Static_assert(sizeof(tpp_event_data_t) == 40, "tpp_event_data_t size");
_Static_assert(sizeof(tpp_event_t) == 48, "tpp_event_t size");
_Static_assert(offsetof(tpp_event_t, type) == 0, "tpp_event_t.type");
_Static_assert(offsetof(tpp_event_t, reserved) == 4, "tpp_event_t.reserved");
_Static_assert(offsetof(tpp_event_t, data) == 8, "tpp_event_t.data");

_Static_assert(sizeof(tpp_event_batch_t) == 776, "tpp_event_batch_t size");
_Static_assert(offsetof(tpp_event_batch_t, count) == 0, "tpp_event_batch_t.count");
_Static_assert(offsetof(tpp_event_batch_t, overflow) == 4, "tpp_event_batch_t.overflow");
_Static_assert(offsetof(tpp_event_batch_t, need_vsync_tick) == 5, "tpp_event_batch_t.need_vsync_tick");
_Static_assert(offsetof(tpp_event_batch_t, reserved) == 6, "tpp_event_batch_t.reserved");
_Static_assert(offsetof(tpp_event_batch_t, events) == 8, "tpp_event_batch_t.events");
#endif

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_H */
