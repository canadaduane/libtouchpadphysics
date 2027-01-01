#ifndef TPP_PHYSICS_MODEL_INTERNAL_H
#define TPP_PHYSICS_MODEL_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics.h"
#include "touchpadphysics-tuning.h"
#include "log_internal.h"
#include "tpp_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double width_mm;
    double height_mm;
    double x_step_mm;
    double y_step_mm;
    double firmware_deadband_mm;
} tpp_pad_geometry_t;

typedef struct {
    double x;
    double y;
} tpp_vec2_t;

/* State machine 1: Per-contact lifecycle role. */
typedef enum {
    TPP_ROLE_ABSENT = 0,
    TPP_ROLE_PRE_TOUCH,
    TPP_ROLE_PALM_EDGE,
    TPP_ROLE_PALM_LOCKED,
    TPP_ROLE_THUMB,
    TPP_ROLE_EDGE_SCROLL,
    TPP_ROLE_ACTIVE,
    TPP_ROLE_TWO_FINGER_LOCKED_OUT
} tpp_contact_role_t;

/* State machine 2: Top-level interaction mode. */
typedef enum {
    TPP_MODE_IDLE = 0,
    TPP_MODE_POINTER,
    TPP_MODE_TWO_FINGER,
    TPP_MODE_EDGE_SCROLL,
    TPP_MODE_GESTURE,
    TPP_MODE_MULTIFINGER_DRAG
} tpp_mode_t;

/* State machine 3: Single-finger pointer state. */
typedef enum {
    TPP_PTR_IDLE = 0,
    TPP_PTR_TOUCHDOWN_LOCKED,
    TPP_PTR_CLICK_LOCKED,
    TPP_PTR_TRACKING
} tpp_ptr_state_t;

/* State machine 4: Two-finger hold/scroll/pinch, edge scroll, and inertial momentum lifecycle. */
typedef enum {
    TPP_SCROLL_IDLE = 0,
    TPP_SCROLL_HOLD_TWO_FINGER_NORMAL,
    TPP_SCROLL_HOLD_TWO_FINGER_BEZEL,
    TPP_SCROLL_HOLD_TWO_FINGER_PINCH_ONLY,
    TPP_SCROLL_HOLD_EDGE,
    TPP_SCROLL_ACTIVE_TWO_FINGER,
    TPP_SCROLL_ACTIVE_EDGE,
    TPP_SCROLL_ACTIVE_PINCH,
    TPP_SCROLL_MOMENTUM_RAMP,
    TPP_SCROLL_MOMENTUM_COAST
} tpp_scroll_state_t;

/* State machine 5: Multi-finger drag (3-finger or 4-finger). */
typedef enum {
    TPP_MULTIFINGER_DRAG_STATE_IDLE = 0,
    TPP_MULTIFINGER_DRAG_STATE_LOCKED_OUT,
    TPP_MULTIFINGER_DRAG_STATE_ARMED,
    TPP_MULTIFINGER_DRAG_STATE_ACTIVE,
    TPP_MULTIFINGER_DRAG_STATE_LIFT_DEBOUNCE,
    TPP_MULTIFINGER_DRAG_STATE_WAIT_RELEASE,
    TPP_MULTIFINGER_DRAG_STATE_WAIT_RESUME
} tpp_multifinger_drag_state_t;

typedef enum {
    TPP_MULTIFINGER_DRAG_EVENT_NONE = 0,
    TPP_MULTIFINGER_DRAG_EVENT_BEGIN,
    TPP_MULTIFINGER_DRAG_EVENT_END,
    TPP_MULTIFINGER_DRAG_EVENT_END_CONSUME_TOUCH
} tpp_multifinger_drag_event_t;

/* Internal 6-state scroll/momentum phase emitted by physics_model.c.
 * Numeric values are preserved for tools/replay_traces.py; engine.c maps
 * these explicitly onto the 4-state public tpp_phase_t.
 */
typedef enum {
    TPP_MODEL_PHASE_NONE = 0,
    TPP_MODEL_PHASE_MAY_BEGIN = 1,
    TPP_MODEL_PHASE_BEGAN = 2,
    TPP_MODEL_PHASE_CHANGED = 3,
    TPP_MODEL_PHASE_ENDED = 4,
    TPP_MODEL_PHASE_CANCELLED = 5
} tpp_model_phase_t;

typedef struct {
    double ptr_dx_pt;
    double ptr_dy_pt;
    double scroll_dx_pt;
    double scroll_dy_pt;
    bool in_momentum;
    double momentum_speed_pt_s;
    int32_t gesture_fingers;     /* >= 3 when a 3+ finger gesture is active, else 0 */
    double gesture_dx_mm;        /* 1:1 centroid delta in mm for 3+ finger gestures */
    double gesture_dy_mm;
    int32_t pinch_fingers;       /* >= 2 when a 2-finger pinch gesture is active, else 0 */
    double pinch_dx_mm;          /* 1:1 centroid delta in mm (+x right) */
    double pinch_dy_mm;          /* 1:1 centroid delta in mm (+y down) */
    double pinch_scale;          /* cumulative scale relative to pinch begin (> 0.0) */
    double pinch_rotation_deg;   /* incremental clockwise angle delta in degrees */
    int32_t scroll_phase;        /* tpp_model_phase_t value */
    int32_t momentum_phase;      /* tpp_model_phase_t value */
    int32_t multifinger_drag_event; /* tpp_multifinger_drag_event_t value */
} tpp_model_output_t;

typedef struct {
    double pos_mm;
    double vel_mm_s;
    double prev_raw_mm;
    double stationary_s;
} tpp_contact_axis_smoother_t;

typedef struct {
    bool initialized;
    bool has_speed;
    uint64_t prev_hw_ns;
    double speed_ema_mm_s;
    tpp_contact_axis_smoother_t x;
    tpp_contact_axis_smoother_t y;
} tpp_contact_smoother_t;

typedef struct {
    int32_t id;
    tpp_contact_role_t role;
    double birth_y_mm;
    uint64_t birth_hw_ns;
    double touch_x_mm;
    double touch_y_mm;
    double entry_vy_mm_s;
    tpp_contact_smoother_t smoother;
} tpp_contact_slot_t;

typedef struct {
    tpp_contact_slot_t slots[TPP_MAX_CONTACTS];
    int count;
} tpp_contact_tracker_t;

typedef struct {
    bool has_speed;
    uint64_t prev_hw_ns;
    tpp_vec2_t prev_pos_mm;
    tpp_vec2_t anchor_mm;
    double speed_ema_mm_s;
} tpp_pointer_track_t;

typedef struct {
    tpp_ptr_state_t state;
    bool button_down;
    int32_t contact_id;
    uint64_t touchdown_hw_ns;
    uint64_t click_down_ns;
    double prev_size;
    tpp_pointer_track_t track;
} tpp_pointer_fsm_t;

typedef struct {
    bool has_dir;
    uint64_t cancel_ns;
    tpp_vec2_t dir;
} tpp_scroll_cancel_memory_t;

typedef struct {
    bool initialized;
    int8_t last_dir_x;
    int8_t last_dir_y;
    double still_s;
    tpp_vec2_t p1_mm;
    tpp_vec2_t p2_mm;
    tpp_vec2_t ff_mm;
    tpp_vec2_t bias_mm;
    tpp_vec2_t prev_out_mm;
    tpp_vec2_t v_fast_mm_s;
    tpp_vec2_t v_slow_mm_s;
    tpp_vec2_t rev_accum_mm;
} tpp_scroll_friction_state_t;

typedef struct {
    bool has_speed;
    int32_t contact_ids[2];
    uint64_t touchdown_hw_ns;
    double hold_s;
    uint64_t prev_hw_ns;
    tpp_vec2_t anchor_mm;
    tpp_vec2_t prev_centroid_mm;
    tpp_vec2_t anchor_p0_mm;
    tpp_vec2_t anchor_p1_mm;
    double anchor_dist_mm;
    double anchor_angle_rad;
    double speed_ema_mm_s;
    tpp_vec2_t launch_vel_stage1;
    tpp_vec2_t launch_vel_stage2;
    tpp_vec2_t launch_vel_slow;
    tpp_vec2_t remainder_pt;
    tpp_scroll_friction_state_t friction;
} tpp_scroll_active_t;

typedef struct {
    int32_t contact_ids[2];
    double begin_dist_mm;
    double prev_angle_rad;
    tpp_vec2_t prev_centroid_mm;
} tpp_pinch_active_t;

typedef struct {
    bool saw_full_lift;
    bool emitted_began;
    uint64_t start_ns;
    uint64_t last_step_ns;
    tpp_vec2_t vel_pt_s;
    tpp_vec2_t remainder_pt;
} tpp_scroll_momentum_t;

typedef union {
    tpp_scroll_active_t active;
    tpp_pinch_active_t pinch;
    tpp_scroll_momentum_t momentum;
} tpp_scroll_payload_t;

typedef struct {
    tpp_scroll_state_t state;
    tpp_scroll_cancel_memory_t cancel_memory;
    tpp_scroll_payload_t payload;
} tpp_scroll_fsm_t;

typedef struct {
    int32_t prev_fingers;
    int32_t prev_ids[TPP_MAX_CONTACTS];
    tpp_vec2_t prev_centroid_mm;
} tpp_gesture_fsm_t;

typedef struct {
    uint64_t armed_hw_ns;
    int32_t prev_ids[TPP_MAX_CONTACTS];
    tpp_vec2_t anchor_mm;
} tpp_multifinger_drag_armed_t;

typedef struct {
    int32_t prev_fingers;
    int32_t prev_ids[TPP_MAX_CONTACTS];
    tpp_pointer_track_t track;
} tpp_multifinger_drag_active_t;

typedef struct {
    uint64_t start_ns;
    int32_t prev_fingers;
    int32_t prev_ids[TPP_MAX_CONTACTS];
    tpp_vec2_t anchor_mm;
} tpp_multifinger_drag_window_t;

typedef struct {
    uint64_t wait_start_ns;
} tpp_multifinger_drag_wait_release_t;

typedef struct {
    tpp_multifinger_drag_state_t state;
    union {
        tpp_multifinger_drag_armed_t armed;
        tpp_multifinger_drag_active_t active;
        tpp_multifinger_drag_window_t debounce;
        tpp_multifinger_drag_wait_release_t wait_release;
        tpp_multifinger_drag_window_t wait_resume;
    };
} tpp_multifinger_drag_fsm_t;

typedef struct {
    tpp_pad_geometry_t geometry;
    double pointer_touchdown_mm;
    double scroll_touchdown_mm;
    double reversal_cushion_mm;
    double scroll_friction_smooth_tau_s;
    double scroll_natural_sign;
    tpp_accel_profile_t accel_profile;
    tpp_scroll_method_t scroll_method;
    bool pinch_enabled;
    bool momentum_enabled;
    tpp_multifinger_drag_t multifinger_drag_mode;
    double multifinger_drag_timeout_s;
    bool bottom_button_areas;
    bool phys_button_held;
    tpp_params_t params;
    tpp_mode_t mode;
    int eligible_fingers;
    tpp_contact_tracker_t contacts;
    tpp_pointer_fsm_t ptr;
    tpp_scroll_fsm_t scroll;
    tpp_gesture_fsm_t gesture;
    tpp_multifinger_drag_fsm_t multifinger_drag;
    tpp_log_ring_t *log;
} tpp_model_t;

/* FFI size helpers used by optional tools/replay_traces.py. */
size_t tpp_model_sizeof(void);
size_t tpp_model_output_sizeof(void);

void tpp_model_init(tpp_model_t *model,
                    double pad_width_mm,
                    double pad_height_mm,
                    bool natural_scroll,
                    const tpp_params_t *params);
void tpp_model_init_macos_default(tpp_model_t *model);
void tpp_model_set_log(tpp_model_t *model, tpp_log_ring_t *log);
void tpp_model_set_step_mm(tpp_model_t *model, double x_step_mm, double y_step_mm);
void tpp_model_set_firmware_deadband_mm(tpp_model_t *model, double firmware_deadband_mm);
void tpp_model_set_deadbands(tpp_model_t *model,
                             double pointer_touchdown_mm,
                             double scroll_touchdown_mm,
                             double reversal_cushion_mm);
void tpp_model_set_scroll_friction_tau_s(tpp_model_t *model, double tau_s);
void tpp_model_set_natural_scroll(tpp_model_t *model, bool natural_scroll);
void tpp_model_set_accel_profile(tpp_model_t *model, tpp_accel_profile_t profile);
void tpp_model_set_scroll_method(tpp_model_t *model, tpp_scroll_method_t method);
void tpp_model_set_pinch_enabled(tpp_model_t *model, bool enabled);
void tpp_model_set_momentum_enabled(tpp_model_t *model, bool enabled);
void tpp_model_set_bottom_button_areas(tpp_model_t *model, bool enabled);
tpp_multifinger_drag_event_t tpp_model_set_multifinger_drag(tpp_model_t *model,
                                                            tpp_multifinger_drag_t mode,
                                                            double timeout_s,
                                                            bool has_contacts);
void tpp_model_set_phys_button_held(tpp_model_t *model, bool held);

void tpp_model_feed_frame_hw(tpp_model_t *model,
                             uint64_t t_ns,
                             uint64_t hw_t_ns,
                             const tpp_contact_t *contacts,
                             int n_contacts,
                             tpp_model_output_t *out);

void tpp_model_feed_frame_hw_ex(tpp_model_t *model,
                                uint64_t t_ns,
                                uint64_t hw_t_ns,
                                const tpp_contact_t *contacts,
                                int n_contacts,
                                uint32_t pre_logged_palm_mask,
                                tpp_model_output_t *out);

void tpp_model_notify_click(tpp_model_t *model, uint64_t t_ns, bool pressed);
void tpp_model_step_momentum(tpp_model_t *model, uint64_t now_ns, tpp_model_output_t *out);
tpp_multifinger_drag_event_t tpp_model_step_multifinger_drag(tpp_model_t *model, uint64_t now_ns);
void tpp_model_cancel_scroll(tpp_model_t *model, uint64_t t_ns);
void tpp_model_cancel_pinch(tpp_model_t *model, uint64_t t_ns);
void tpp_model_cancel_momentum(tpp_model_t *model,
                               uint64_t t_ns,
                               uint32_t reason,
                               tpp_model_output_t *out);
void tpp_model_cancel_multifinger_drag(tpp_model_t *model, uint64_t t_ns, bool has_contacts);
void tpp_model_cancel_multifinger_drag_if_armed(tpp_model_t *model, uint64_t t_ns);
bool tpp_model_scroll_active(const tpp_model_t *model);
bool tpp_model_pinch_active(const tpp_model_t *model);
bool tpp_model_in_momentum(const tpp_model_t *model);
bool tpp_model_multifinger_drag_needs_tick(const tpp_model_t *model);
bool tpp_model_pointer_tracking(const tpp_model_t *model);
int tpp_model_eligible_fingers(const tpp_model_t *model);
/* Returns 0 when metrics do not indicate a palm, or a tpp_log_palm_reason_t value. */
uint32_t tpp_model_classify_palm_metrics(const tpp_palm_params_t *palm,
                                         uint32_t flags,
                                         double size,
                                         double major_mm,
                                         double pressure);
void tpp_model_mark_contact_palm_locked(tpp_model_t *model, int32_t contact_id);
bool tpp_model_has_contact(const tpp_model_t *model, int32_t contact_id);
bool tpp_model_contact_is_tap_eligible(const tpp_model_t *model, int32_t contact_id);
bool tpp_model_contact_is_not_palm_locked(const tpp_model_t *model, int32_t contact_id);
int tpp_model_collect_palm_locked_ids(const tpp_model_t *model, int32_t *out_ids, int max_ids);

#ifdef __cplusplus
}
#endif

#endif /* TPP_PHYSICS_MODEL_INTERNAL_H */
