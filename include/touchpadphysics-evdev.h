#ifndef TOUCHPADPHYSICS_EVDEV_H
#define TOUCHPADPHYSICS_EVDEV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_EVDEV_DEFAULT_SLOTS     5
#define TPP_EVDEV_MAX_SLOTS         16
#define TPP_EVDEV_MAX_BUTTON_EVENTS 8

/* Linux input-event-codes constants (defined here so this header stays OS-independent). */
#define TPP_EV_SYN                  0x00U
#define TPP_EV_KEY                  0x01U
#define TPP_EV_ABS                  0x03U

#define TPP_SYN_REPORT              0x00U
#define TPP_SYN_DROPPED             0x03U

#define TPP_ABS_MT_SLOT             0x2fU
#define TPP_ABS_MT_TOUCH_MAJOR      0x30U
#define TPP_ABS_MT_TOUCH_MINOR      0x31U
#define TPP_ABS_MT_ORIENTATION      0x34U
#define TPP_ABS_MT_POSITION_X       0x35U
#define TPP_ABS_MT_POSITION_Y       0x36U
#define TPP_ABS_MT_TOOL_TYPE        0x37U
#define TPP_ABS_MT_TRACKING_ID      0x39U
#define TPP_ABS_MT_DISTANCE         0x3bU

#define TPP_MT_TOOL_FINGER          0
#define TPP_MT_TOOL_PEN             1
#define TPP_MT_TOOL_PALM            2

typedef struct tpp_evdev_decoder tpp_evdev_decoder_t;

typedef struct {
    int32_t x_min;
    int32_t x_max;
    int32_t x_res;
    int32_t y_min;
    int32_t y_max;
    int32_t y_res;
    int32_t num_slots;
    int32_t major_min;
    int32_t major_max;
    int32_t major_res;
    int32_t minor_min;
    int32_t minor_max;
    int32_t minor_res;
    int32_t orientation_min;
    int32_t orientation_max;
    bool is_buttonpad;
    bool has_touch_major;
    bool has_touch_minor;
    bool has_orientation;
    bool has_distance;
    bool has_tool_type;
    uint8_t reserved[2];         /* always 0 */
} tpp_evdev_caps_t;

typedef struct {
    int32_t tracking_id;         /* < 0 marks the slot inactive */
    int32_t raw_x;
    int32_t raw_y;
    int32_t touch_major;
    int32_t touch_minor;
    int32_t orientation;
    int32_t distance;
    int32_t tool_type;
} tpp_evdev_slot_sync_t;

typedef struct {
    uint64_t t_ns;
    uint32_t code;               /* TPP_BTN_LEFT, TPP_BTN_RIGHT, or TPP_BTN_MIDDLE */
    bool pressed;
} tpp_evdev_button_t;

/* Decoded evdev SYN_REPORT frame. Linux evdev callers pass (frame.ev_time_ns, frame.ev_time_ns)
 * to tpp_push_contacts().
 */
typedef struct {
    uint64_t ev_time_ns;         /* kernel CLOCK_MONOTONIC timestamp on SYN_REPORT */
    int32_t n_contacts;
    int32_t n_buttons;
    bool syn_dropped;            /* true if SYN_DROPPED occurred prior to this SYN_REPORT */
    uint8_t reserved[7];         /* always 0; aligns contacts to offset 24 */
    tpp_contact_t contacts[TPP_MAX_CONTACTS];
    tpp_evdev_button_t buttons[TPP_EVDEV_MAX_BUTTON_EVENTS];
} tpp_evdev_frame_t;

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(tpp_evdev_caps_t) == 68, "tpp_evdev_caps_t size mismatch");
_Static_assert(sizeof(tpp_evdev_slot_sync_t) == 32, "tpp_evdev_slot_sync_t size mismatch");
_Static_assert(sizeof(tpp_evdev_button_t) == 16, "tpp_evdev_button_t size mismatch");
_Static_assert(offsetof(tpp_evdev_frame_t, contacts) == 24, "tpp_evdev_frame_t.contacts offset mismatch");
_Static_assert(offsetof(tpp_evdev_frame_t, buttons) == 744, "tpp_evdev_frame_t.buttons offset mismatch");
_Static_assert(sizeof(tpp_evdev_frame_t) == 872, "tpp_evdev_frame_t size mismatch");
#endif

/* Derive tpp_device_info_t physical dimensions, logical spans, and buttonpad flag from evdev capabilities. */
TPP_API void tpp_evdev_caps_to_device_info(const tpp_evdev_caps_t *caps, tpp_device_info_t *dev_out);

/* Create a pure, zero-syscall evdev Type B multitouch decoder.
 * Pass the same tpp_device_info_t used for tpp_engine_create() so decoder coordinates match
 * engine geometry even when dimensions are overridden (for example from libinput_device_get_size()).
 * Passing dev == NULL derives width_mm and height_mm via tpp_evdev_caps_to_device_info().
 * Returns NULL if caps is NULL, X/Y ranges are invalid, or dev has non-positive/non-finite dimensions.
 */
TPP_API tpp_evdev_decoder_t *tpp_evdev_decoder_create(const tpp_evdev_caps_t *caps,
                                                      const tpp_device_info_t *dev);
TPP_API void tpp_evdev_decoder_destroy(tpp_evdev_decoder_t *dec);

/* Clear all slot state and pending button events. */
TPP_API void tpp_evdev_decoder_reset(tpp_evdev_decoder_t *dec);

/* Synchronize one MT slot's state after device open or SYN_DROPPED recovery.
 * Pass state->tracking_id < 0 to mark the slot inactive.
 */
TPP_API void tpp_evdev_decoder_sync_slot(tpp_evdev_decoder_t *dec,
                                         int32_t slot,
                                         const tpp_evdev_slot_sync_t *state);

/* Update the currently selected MT slot (for example after reading EVIOCGABS(ABS_MT_SLOT)).
 * Out-of-range slot indices place the decoder in an untracked-slot state that ignores
 * ABS_MT_* updates until a valid slot is selected.
 */
TPP_API void tpp_evdev_decoder_set_current_slot(tpp_evdev_decoder_t *dec, int32_t slot);

/* Feed one Linux input_event tuple (type, code, value, ev_time_ns).
 * Returns true on SYN_REPORT. Accepts frame_out == NULL; internal slot state still
 * advances and SYN_DROPPED and pending buttons are cleared on SYN_REPORT.
 */
TPP_API bool tpp_evdev_decoder_feed(tpp_evdev_decoder_t *dec,
                                    uint16_t type,
                                    uint16_t code,
                                    int32_t value,
                                    uint64_t ev_time_ns,
                                    tpp_evdev_frame_t *frame_out);

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_EVDEV_H */
