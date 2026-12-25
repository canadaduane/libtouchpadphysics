#ifndef TPP_PHYSICS_MODEL_INTERNAL_H
#define TPP_PHYSICS_MODEL_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef TPP_TEST_API
#  define TPP_TEST_API
#endif

static inline bool tpp_contact_is_touching(int32_t state) {
    return state == TPP_CONTACT_MAKE_TOUCH || state == TPP_CONTACT_TOUCHING;
}

static inline bool tpp_contact_is_hovering(int32_t state) {
    return state == TPP_CONTACT_START_IN_RANGE || state == TPP_CONTACT_HOVER;
}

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
    TPP_ROLE_ACTIVE,
    TPP_ROLE_SCROLL_LOCKED_OUT
} tpp_contact_role_t;

/* State machine 2: Top-level interaction mode. */
typedef enum {
    TPP_MODE_IDLE = 0,
    TPP_MODE_POINTER,
    TPP_MODE_SCROLL,
    TPP_MODE_GESTURE
} tpp_mode_t;

/* State machine 3: Single-finger pointer state. */
typedef enum {
    TPP_PTR_IDLE = 0,
    TPP_PTR_TOUCHDOWN_LOCKED,
    TPP_PTR_CLICK_LOCKED,
    TPP_PTR_TRACKING
} tpp_ptr_state_t;

/* State machine 4: Two-finger scroll state. */
typedef enum {
    TPP_SCROLL_IDLE = 0,
    TPP_SCROLL_HOLD_NORMAL,
    TPP_SCROLL_HOLD_BEZEL,
    TPP_SCROLL_ACTIVE
} tpp_scroll_state_t;

/* State machine 5: Inertial scroll momentum state. */
typedef enum {
    TPP_MOM_IDLE = 0,
    TPP_MOM_LAUNCH_TRANSITION,
    TPP_MOM_COASTING
} tpp_mom_state_t;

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
    int32_t scroll_phase;        /* tpp_phase_t value */
    int32_t momentum_phase;      /* tpp_phase_t value */
} tpp_model_output_t;

typedef struct {
    int32_t id;
    tpp_contact_role_t role;
    double birth_y_mm;
    uint64_t birth_hw_ns;
    double entry_vy_mm_s;
} tpp_contact_slot_t;

typedef struct {
    tpp_contact_slot_t slots[TPP_MAX_CONTACTS];
    int count;
} tpp_contact_tracker_t;

typedef struct {
    tpp_ptr_state_t state;
    bool button_down;
    bool has_click_down;
    bool has_speed;
    int32_t contact_id;
    uint64_t touchdown_hw_ns;
    uint64_t prev_hw_ns;
    uint64_t click_down_ns;
    tpp_vec2_t prev_pos_mm;
    double prev_size;
    tpp_vec2_t anchor_mm;
    double speed_ema_mm_s;
} tpp_pointer_fsm_t;

typedef struct {
    tpp_scroll_state_t state;
    bool has_speed;
    int32_t contact_ids[2];
    uint64_t touchdown_hw_ns;
    double hold_s;
    uint64_t prev_hw_ns;
    tpp_vec2_t anchor_mm;
    tpp_vec2_t prev_centroid_mm;
    double speed_ema_mm_s;
    tpp_vec2_t launch_vel_stage1;
    tpp_vec2_t launch_vel_stage2;
    tpp_vec2_t launch_vel_slow;
    tpp_vec2_t rem_pt;
} tpp_scroll_fsm_t;

typedef struct {
    int32_t prev_fingers;
    int32_t prev_ids[TPP_MAX_CONTACTS];
    tpp_vec2_t prev_centroid_mm;
} tpp_gesture_fsm_t;

typedef struct {
    tpp_mom_state_t state;
    bool saw_full_lift;
    bool emitted_began;
    bool has_cancel_dir;
    uint64_t start_ns;
    uint64_t last_step_ns;
    uint64_t cancel_ns;
    tpp_vec2_t vel_pt_s;
    tpp_vec2_t cancel_dir;
    tpp_vec2_t rem_pt;
} tpp_momentum_fsm_t;

typedef struct {
    tpp_params_t params;
    tpp_mode_t mode;
    tpp_contact_tracker_t contacts;
    tpp_pointer_fsm_t ptr;
    tpp_scroll_fsm_t scroll;
    tpp_gesture_fsm_t gesture;
    tpp_momentum_fsm_t mom;
} tpp_model_t;

TPP_TEST_API void tpp_model_params_default_macos(tpp_params_t *p);
TPP_TEST_API size_t tpp_model_sizeof(void);
TPP_TEST_API void tpp_model_init(tpp_model_t *m, const tpp_params_t *p);

TPP_TEST_API void tpp_model_feed_frame(tpp_model_t *m,
                                       uint64_t t_ns,
                                       const tpp_contact_t *contacts,
                                       int n_contacts,
                                       tpp_model_output_t *out);

TPP_TEST_API void tpp_model_feed_frame_hw(tpp_model_t *m,
                                          uint64_t t_ns,
                                          uint64_t hw_t_ns,
                                          const tpp_contact_t *contacts,
                                          int n_contacts,
                                          tpp_model_output_t *out);

TPP_TEST_API void tpp_model_notify_click(tpp_model_t *m, uint64_t t_ns, bool is_down);
TPP_TEST_API void tpp_model_step_momentum(tpp_model_t *m, uint64_t now_ns, tpp_model_output_t *out);
TPP_TEST_API void tpp_model_cancel_momentum(tpp_model_t *m, tpp_model_output_t *out);
TPP_TEST_API bool tpp_model_in_momentum(const tpp_model_t *m);

#ifdef __cplusplus
}
#endif

#endif /* TPP_PHYSICS_MODEL_INTERNAL_H */
