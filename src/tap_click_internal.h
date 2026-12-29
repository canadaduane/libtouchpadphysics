#ifndef TPP_TAP_CLICK_INTERNAL_H
#define TPP_TAP_CLICK_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#include "touchpadphysics.h"
#include "tpp_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_TAP_MAX_DURATION_S       0.220
#define TPP_TAP_MAX_MOVE_MM          2.0
#define TPP_MIDDLE_EMU_TIMEOUT_S     0.050
#define TPP_BUTTON_AREA_MIDDLE_MIN_X 0.375
#define TPP_BUTTON_AREA_MIDDLE_MAX_X 0.625

typedef enum {
    TPP_TAP_IDLE = 0,
    TPP_TAP_TOUCHING,
    TPP_TAP_DEAD,
    TPP_TAP_TAPPED,
    TPP_TAP_VERIFY_WAIT,
    TPP_TAP_DRAGGING_OR_DOUBLETAP,
    TPP_TAP_DRAGGING,
    TPP_TAP_DRAGGING_WAIT,
    TPP_TAP_DRAGGING_OR_RELEASE,
    TPP_TAP_MULTIFINGER_DRAG
} tpp_tap_state_t;

typedef enum {
    TPP_MIDDLE_IDLE = 0,
    TPP_MIDDLE_LEFT_MAYBE,
    TPP_MIDDLE_RIGHT_MAYBE,
    TPP_MIDDLE_BOTH,
    TPP_MIDDLE_LEFT_UP,
    TPP_MIDDLE_RIGHT_UP
} tpp_middle_emu_state_t;

typedef enum {
    TPP_CLICK_NOTIFY_NONE = 0,
    TPP_CLICK_NOTIFY_DOWN,
    TPP_CLICK_NOTIFY_UP
} tpp_click_notify_t;

typedef struct {
    int eligible_fingers;
    bool scroll_active;
    bool pinch_active;
    bool had_momentum_before;
    bool momentum_cancelled;
    const int32_t *palm_locked_ids;
    int n_palm_locked;
    uint64_t verify_window_ns;
} tpp_tap_frame_ctx_t;

typedef struct {
    int eligible_fingers;
    const tpp_contact_t *contacts;
    int n_contacts;
    double pad_width_mm;
    double pad_height_mm;
    bool is_clickpad;
} tpp_tap_button_ctx_t;

typedef struct {
    int32_t id;
    double start_x_mm;
    double start_y_mm;
    bool verified;
} tpp_tap_anchor_t;

typedef struct {
    tpp_tap_state_t state;
    uint64_t touchdown_ns;
    uint64_t lift_ns;
    uint64_t verify_deadline_ns;
    uint32_t verify_button_code;
    int max_fingers;
    int n_anchors;
    tpp_tap_anchor_t anchors[TPP_MAX_CONTACTS];
    uint32_t held_virtual_for_phys[3]; /* indexed by 0=LEFT, 1=RIGHT, 2=MIDDLE */
    tpp_middle_emu_state_t middle_emu_state;
    uint64_t middle_emu_down_ns;
    uint32_t middle_emu_pending_virtual;
} tpp_tap_click_t;

void tpp_tap_click_init(tpp_tap_click_t *tap);

int tpp_tap_click_step_contacts(tpp_tap_click_t *tap,
                                const tpp_config_t *cfg,
                                uint64_t t_ns,
                                const tpp_contact_t *non_palm_contacts,
                                int n_non_palm,
                                const tpp_tap_frame_ctx_t *ctx,
                                tpp_event_button_t *out_btns,
                                int max_btns);

int tpp_tap_click_step_button(tpp_tap_click_t *tap,
                              const tpp_config_t *cfg,
                              uint64_t t_ns,
                              const tpp_tap_button_ctx_t *btn_ctx,
                              uint32_t phys_btn_code,
                              bool pressed,
                              tpp_event_button_t *out_btns,
                              int max_btns,
                              tpp_click_notify_t *click_notify_out);

int tpp_tap_click_tick(tpp_tap_click_t *tap,
                       const tpp_config_t *cfg,
                       uint64_t t_ns,
                       tpp_event_button_t *out_btns,
                       int max_btns,
                       tpp_click_notify_t *click_notify_out);

int tpp_tap_click_on_config_change(tpp_tap_click_t *tap,
                                   const tpp_config_t *cfg,
                                   bool has_contacts,
                                   tpp_event_button_t *out_btns,
                                   int max_btns);

int tpp_tap_click_on_telemetry(tpp_tap_click_t *tap,
                               const tpp_config_t *cfg,
                               int32_t contact_id,
                               bool is_palm,
                               bool has_live_non_palm,
                               tpp_event_button_t *out_btns,
                               int max_btns);

bool tpp_tap_click_has_anchor(const tpp_tap_click_t *tap, int32_t contact_id);

int tpp_tap_click_cancel_all(tpp_tap_click_t *tap,
                             tpp_event_button_t *out_btns,
                             int max_btns);

int tpp_tap_click_begin_multifinger_drag(tpp_tap_click_t *tap,
                                         tpp_event_button_t *out_btns,
                                         int max_btns);

int tpp_tap_click_end_multifinger_drag(tpp_tap_click_t *tap,
                                       bool consume_touch,
                                       tpp_event_button_t *out_btns,
                                       int max_btns);

bool tpp_tap_click_has_held_physical_button(const tpp_tap_click_t *tap);

bool tpp_tap_click_needs_tick(const tpp_tap_click_t *tap, const tpp_config_t *cfg);

bool tpp_tap_click_is_dragging(const tpp_tap_click_t *tap);

#ifdef __cplusplus
}
#endif

#endif /* TPP_TAP_CLICK_INTERNAL_H */
