#ifndef TPP_TAP_CLICK_INTERNAL_H
#define TPP_TAP_CLICK_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#include "touchpadphysics.h"
#include "log_internal.h"
#include "tpp_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_TAP_MAX_DURATION_S       0.220
#define TPP_TAP_MAX_MOVE_MM          2.0
#define TPP_MIDDLE_EMU_TIMEOUT_S     0.050
#define TPP_BUTTON_AREA_MIDDLE_MIN_X 0.375
#define TPP_BUTTON_AREA_MIDDLE_MAX_X 0.625

enum {
    TPP_PHYS_BTN_LEFT = 0,
    TPP_PHYS_BTN_RIGHT = 1,
    TPP_PHYS_BTN_MIDDLE = 2,
    TPP_PHYS_BTN_COUNT = 3
};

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
    bool has_last_key;
    double dt_since_key_s;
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
    double peak_major_mm;
    double peak_size;
    double peak_pressure;
    double max_travel_mm;
    uint32_t seen_flags;
    bool verified;
} tpp_tap_anchor_t;

typedef struct {
    uint64_t touchdown_ns;
    uint64_t deadline_ns;
    const tpp_tap_anchor_t *anchors;
    int n_anchors;
} tpp_tap_verify_info_t;

typedef struct {
    tpp_tap_state_t state;
    uint64_t touchdown_ns;
    uint64_t lift_ns;
    uint64_t verify_deadline_ns;
    uint32_t verify_button_code;
    int max_fingers;
    int n_anchors;
    bool touchdown_has_last_key;
    double touchdown_dt_since_key_s;
    tpp_tap_anchor_t anchors[TPP_MAX_CONTACTS];
    uint32_t held_virtual_for_phys[TPP_PHYS_BTN_COUNT]; /* indexed by TPP_PHYS_BTN_* */
    tpp_middle_emu_state_t middle_emu_state;
    uint64_t middle_emu_down_ns;
    uint32_t middle_emu_pending_virtual;
    tpp_log_ring_t *log;
} tpp_tap_click_t;

/* Initialize (or reset) tap/click arbiter state. */
void tpp_tap_click_init(tpp_tap_click_t *tap);

/* Attach or detach a non-owning log ring (NULL disables tap-click logging). */
void tpp_tap_click_set_log(tpp_tap_click_t *tap, tpp_log_ring_t *log);

/* Advance the tap/drag/drag-lock FSM for one contact frame and emit button events. */
int tpp_tap_click_step_contacts(tpp_tap_click_t *tap,
                                const tpp_config_t *cfg,
                                uint64_t t_ns,
                                const tpp_contact_t *non_palm_contacts,
                                int n_non_palm,
                                const tpp_tap_frame_ctx_t *ctx,
                                tpp_event_button_t *out_btns,
                                int max_btns);

/* Process a physical button press/release (clickfinger, button areas, left-handed, middle-emu). */
int tpp_tap_click_step_button(tpp_tap_click_t *tap,
                              const tpp_config_t *cfg,
                              uint64_t t_ns,
                              const tpp_tap_button_ctx_t *btn_ctx,
                              uint32_t phys_btn_code,
                              bool pressed,
                              tpp_event_button_t *out_btns,
                              int max_btns,
                              tpp_click_notify_t *click_notify_out);

/* Expire pending tap, verify-wait, drag-lock, and middle-button-emulation timers at t_ns. */
int tpp_tap_click_tick(tpp_tap_click_t *tap,
                       const tpp_config_t *cfg,
                       uint64_t t_ns,
                       tpp_event_button_t *out_btns,
                       int max_btns,
                       tpp_click_notify_t *click_notify_out);

/* Reconcile active tap/drag/middle-emu state after a config update and emit cleanup events. */
int tpp_tap_click_on_config_change(tpp_tap_click_t *tap,
                                   const tpp_config_t *cfg,
                                   bool has_contacts,
                                   tpp_event_button_t *out_btns,
                                   int max_btns);

/* Apply async hardware telemetry for an anchored contact (cancel palm or early-release verified tap).
 * Optional `telemetry` carries sanitized metrics (flags, major_mm, pressure) to merge on clearance.
 */
int tpp_tap_click_on_telemetry(tpp_tap_click_t *tap,
                               uint64_t sample_time_ns,
                               int32_t contact_id,
                               bool is_palm,
                               bool has_live_non_palm,
                               const tpp_contact_telemetry_t *telemetry,
                               tpp_event_button_t *out_btns,
                               int max_btns);

/* Return true when contact_id is currently anchored in an active or pending tap/drag state. */
bool tpp_tap_click_has_anchor(const tpp_tap_click_t *tap, int32_t contact_id);

/* Release all held physical and synthetic buttons and reset to idle. */
int tpp_tap_click_cancel_all(tpp_tap_click_t *tap,
                             tpp_event_button_t *out_btns,
                             int max_btns);

/* Acquire synthetic BTN_LEFT for multi-finger drag (flushing pending taps or handing off tap-drag). */
int tpp_tap_click_begin_multifinger_drag(tpp_tap_click_t *tap,
                                         uint64_t t_ns,
                                         tpp_event_button_t *out_btns,
                                         int max_btns);

/* Release multi-finger drag BTN_LEFT; set consume_touch to suppress tapping until fingers lift. */
int tpp_tap_click_end_multifinger_drag(tpp_tap_click_t *tap,
                                       bool consume_touch,
                                       tpp_event_button_t *out_btns,
                                       int max_btns);

/* Return true while any physical switch or middle-button-emulation chord is held. */
bool tpp_tap_click_has_held_physical_button(const tpp_tap_click_t *tap);

/* Return true when a timer is pending and VSync ticks must continue. */
bool tpp_tap_click_needs_tick(const tpp_tap_click_t *tap, const tpp_config_t *cfg);

/* Return true while any tap-drag, multi-finger drag, or physical button hold is active. */
bool tpp_tap_click_is_dragging(const tpp_tap_click_t *tap);

/* Return true when tap-drag is enabled under cfg (tap_to_click && tap_drag && timeout > 0). */
bool tpp_tap_click_tap_drag_enabled(const tpp_config_t *cfg);

/* Return true when the tap/drag FSM is currently in TPP_TAP_IDLE. */
bool tpp_tap_click_is_idle(const tpp_tap_click_t *tap);

/* Populate pending tap-verification anchor and deadline metadata when the FSM is in a
 * verifiable state (TOUCHING, TAPPED, or VERIFY_WAIT). Returns false otherwise.
 */
bool tpp_tap_click_pending_verify_info(const tpp_tap_click_t *tap,
                                       uint64_t tap_touching_window_ns,
                                       uint64_t tap_drag_ns,
                                       tpp_tap_verify_info_t *out);

#ifdef __cplusplus
}
#endif

#endif /* TPP_TAP_CLICK_INTERNAL_H */
