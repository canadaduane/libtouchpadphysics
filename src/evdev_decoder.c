#include "touchpadphysics-evdev.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "tpp_internal.h"

#define TPP_EVDEV_FALLBACK_WIDTH_MM   100.0
#define TPP_EVDEV_FALLBACK_HEIGHT_MM  70.0
#define TPP_EVDEV_TYPICAL_FINGER_MM   10.0
#define TPP_EVDEV_MAJOR_FALLBACK_FRAC 0.25
#define TPP_EVDEV_PI                  3.14159265358979323846
#define TPP_EVDEV_HALF_PI             1.57079632679489661923

typedef enum {
    TPP_SLOT_INACTIVE = 0,
    TPP_SLOT_NEW,      /* TRACKING_ID >= 0 received; first SYN_REPORT not yet emitted */
    TPP_SLOT_HOVERING, /* emitted START_IN_RANGE; further hover frames emit HOVER */
    TPP_SLOT_TOUCHING  /* emitted MAKE_TOUCH; further touch frames emit TOUCHING */
} tpp_slot_phase_t;

typedef struct {
    tpp_slot_phase_t phase;
    int32_t tracking_id;
    int32_t raw_x;
    int32_t raw_y;
    int32_t touch_major;
    int32_t touch_minor;
    int32_t orientation;
    int32_t distance;
    int32_t tool_type;
} tpp_evdev_slot_state_t;

struct tpp_evdev_decoder {
    tpp_evdev_caps_t caps;
    double width_mm;
    double height_mm;
    double x_scale;
    double y_scale;
    double typical_major;
    double orientation_max_abs;
    int32_t num_slots;

    int32_t cur_slot;
    tpp_evdev_slot_state_t slots[TPP_EVDEV_MAX_SLOTS];

    bool saw_syn_dropped;
    int32_t pending_buttons_count;
    tpp_evdev_button_t pending_buttons[TPP_EVDEV_MAX_BUTTON_EVENTS];
};

static double compute_dim_mm(int32_t min_v, int32_t max_v, int32_t res, double fallback_mm) {
    int64_t span = (int64_t)max_v - (int64_t)min_v;
    if (res > 0 && span > 0) {
        return (double)span / (double)res;
    }
    return fallback_mm;
}

static void select_slot(tpp_evdev_decoder_t *dec, int32_t slot) {
    dec->cur_slot = (slot >= 0 && slot < dec->num_slots) ? slot : -1;
}

static tpp_evdev_slot_state_t *current_slot(tpp_evdev_decoder_t *dec) {
    if (dec->cur_slot < 0 || dec->cur_slot >= dec->num_slots) return NULL;
    return &dec->slots[dec->cur_slot];
}

static tpp_contact_state_t step_slot_phase(tpp_slot_phase_t *phase, bool hovering) {
    switch (*phase) {
        case TPP_SLOT_INACTIVE:
            return TPP_CONTACT_NOT_TOUCHING;
        case TPP_SLOT_NEW:
            *phase = hovering ? TPP_SLOT_HOVERING : TPP_SLOT_TOUCHING;
            return hovering ? TPP_CONTACT_START_IN_RANGE : TPP_CONTACT_MAKE_TOUCH;
        case TPP_SLOT_HOVERING:
            if (hovering) {
                return TPP_CONTACT_HOVER;
            }
            *phase = TPP_SLOT_TOUCHING;
            return TPP_CONTACT_MAKE_TOUCH;
        case TPP_SLOT_TOUCHING:
            if (hovering) {
                *phase = TPP_SLOT_HOVERING;
                return TPP_CONTACT_START_IN_RANGE;
            }
            return TPP_CONTACT_TOUCHING;
    }
    return TPP_CONTACT_NOT_TOUCHING;
}

void tpp_evdev_caps_to_device_info(const tpp_evdev_caps_t *caps, tpp_device_info_t *dev_out) {
    if (!caps || !dev_out) return;
    memset(dev_out, 0, sizeof(*dev_out));
    dev_out->width_mm = compute_dim_mm(caps->x_min, caps->x_max, caps->x_res,
                                       TPP_EVDEV_FALLBACK_WIDTH_MM);
    dev_out->height_mm = compute_dim_mm(caps->y_min, caps->y_max, caps->y_res,
                                        TPP_EVDEV_FALLBACK_HEIGHT_MM);
    dev_out->lookback_ns = 0;
    dev_out->is_clickpad = caps->is_clickpad;
    int64_t x_span = (int64_t)caps->x_max - (int64_t)caps->x_min;
    int64_t y_span = (int64_t)caps->y_max - (int64_t)caps->y_min;
    dev_out->x_counts = (x_span > 0) ? (uint32_t)x_span : 0U;
    dev_out->y_counts = (y_span > 0) ? (uint32_t)y_span : 0U;
}

tpp_evdev_decoder_t *tpp_evdev_decoder_create(const tpp_evdev_caps_t *caps,
                                              const tpp_device_info_t *dev) {
    if (!caps) return NULL;
    if (caps->x_max <= caps->x_min || caps->y_max <= caps->y_min) {
        return NULL;
    }

    tpp_device_info_t dev_info;
    if (dev) {
        if (!tpp_device_info_validate(dev)) {
            return NULL;
        }
        dev_info = *dev;
    } else {
        tpp_evdev_caps_to_device_info(caps, &dev_info);
    }

    tpp_evdev_decoder_t *dec = (tpp_evdev_decoder_t *)calloc(1, sizeof(*dec));
    if (!dec) return NULL;

    dec->caps = *caps;
    dec->width_mm = dev_info.width_mm;
    dec->height_mm = dev_info.height_mm;
    dec->x_scale = dec->width_mm / (double)((int64_t)caps->x_max - (int64_t)caps->x_min);
    dec->y_scale = dec->height_mm / (double)((int64_t)caps->y_max - (int64_t)caps->y_min);

    int32_t slots = caps->num_slots;
    if (slots <= 0) slots = TPP_EVDEV_DEFAULT_SLOTS;
    if (slots > TPP_EVDEV_MAX_SLOTS) slots = TPP_EVDEV_MAX_SLOTS;
    dec->num_slots = slots;

    if (caps->has_touch_major) {
        if (caps->major_res > 0) {
            /* Map a typical 10 mm fingertip diameter to normalized size 1.0. */
            dec->typical_major = TPP_EVDEV_TYPICAL_FINGER_MM * (double)caps->major_res;
        } else if (caps->major_max > caps->major_min) {
            dec->typical_major = TPP_EVDEV_MAJOR_FALLBACK_FRAC *
                                 (double)((int64_t)caps->major_max - (int64_t)caps->major_min);
        }
    }

    if (caps->has_orientation) {
        int64_t abs_min = (caps->orientation_min < 0)
            ? -(int64_t)caps->orientation_min : (int64_t)caps->orientation_min;
        int64_t abs_max = (caps->orientation_max < 0)
            ? -(int64_t)caps->orientation_max : (int64_t)caps->orientation_max;
        int64_t max_abs = (abs_max > abs_min) ? abs_max : abs_min;
        if (max_abs > 0) {
            dec->orientation_max_abs = (double)max_abs;
        }
    }

    tpp_evdev_decoder_reset(dec);
    return dec;
}

void tpp_evdev_decoder_destroy(tpp_evdev_decoder_t *dec) {
    free(dec);
}

void tpp_evdev_decoder_reset(tpp_evdev_decoder_t *dec) {
    if (!dec) return;
    dec->cur_slot = 0;
    dec->saw_syn_dropped = false;
    dec->pending_buttons_count = 0;
    memset(dec->slots, 0, sizeof(dec->slots));
    for (int i = 0; i < TPP_EVDEV_MAX_SLOTS; i++) {
        dec->slots[i].phase = TPP_SLOT_INACTIVE;
        dec->slots[i].tracking_id = -1;
        dec->slots[i].tool_type = TPP_MT_TOOL_FINGER;
    }
}

void tpp_evdev_decoder_set_current_slot(tpp_evdev_decoder_t *dec, int32_t slot) {
    if (!dec) return;
    select_slot(dec, slot);
}

void tpp_evdev_decoder_sync_slot(tpp_evdev_decoder_t *dec,
                                 int32_t slot,
                                 const tpp_evdev_slot_sync_t *state) {
    if (!dec || !state) return;
    if (slot < 0 || slot >= dec->num_slots) return;

    tpp_evdev_slot_state_t *st = &dec->slots[slot];
    bool same_active = (st->phase != TPP_SLOT_INACTIVE) && (st->tracking_id == state->tracking_id);

    st->raw_x = state->raw_x;
    st->raw_y = state->raw_y;
    st->touch_major = dec->caps.has_touch_major ? state->touch_major : 0;
    st->touch_minor = dec->caps.has_touch_minor ? state->touch_minor : 0;
    st->orientation = dec->caps.has_orientation ? state->orientation : 0;
    st->distance = dec->caps.has_distance ? state->distance : 0;
    st->tool_type = dec->caps.has_tool_type ? state->tool_type : TPP_MT_TOOL_FINGER;

    if (state->tracking_id < 0) {
        st->tracking_id = -1;
        st->phase = TPP_SLOT_INACTIVE;
        return;
    }

    st->tracking_id = state->tracking_id;
    if (!same_active) {
        st->phase = TPP_SLOT_NEW;
    }
}

static double decode_orientation_rad(int32_t raw_orient, double max_abs) {
    double ratio = (double)raw_orient / max_abs;
    if (ratio < -1.0) ratio = -1.0;
    if (ratio > 1.0) ratio = 1.0;
    /* Linux MT ABI: 0 is vertical (+pi/2 from +x); +max rotates 90 deg clockwise to horizontal (0). */
    double angle = TPP_EVDEV_HALF_PI - ratio * TPP_EVDEV_HALF_PI;
    while (angle > TPP_EVDEV_HALF_PI) angle -= TPP_EVDEV_PI;
    while (angle <= -TPP_EVDEV_HALF_PI) angle += TPP_EVDEV_PI;
    return angle;
}

static void commit_syn_report(tpp_evdev_decoder_t *dec,
                              uint64_t ev_time_ns,
                              tpp_evdev_frame_t *out) {
    if (out) {
        memset(out, 0, sizeof(*out));
        out->ev_time_ns = ev_time_ns;
        out->syn_dropped = dec->saw_syn_dropped;
    }

    int32_t n_out = 0;
    for (int32_t s = 0; s < dec->num_slots; s++) {
        tpp_evdev_slot_state_t *st = &dec->slots[s];
        if (st->phase == TPP_SLOT_INACTIVE) continue;

        bool hovering = (dec->caps.has_distance && st->distance > 0);
        tpp_contact_state_t contact_state = step_slot_phase(&st->phase, hovering);

        if (!out || n_out >= TPP_MAX_CONTACTS) continue;

        double dx = (double)((int64_t)st->raw_x - (int64_t)dec->caps.x_min);
        double dy = (double)((int64_t)st->raw_y - (int64_t)dec->caps.y_min);

        /* Flip Y so (0, 0) is bottom-left and +y points toward the keyboard. */
        double x_mm = dx * dec->x_scale;
        double y_mm = dec->height_mm - (dy * dec->y_scale);

        uint32_t flags = 0U;
        double norm_size = 0.0;
        double major_mm = 0.0;
        double minor_mm = 0.0;
        double orientation_rad = 0.0;

        if (dec->caps.has_tool_type && st->tool_type == TPP_MT_TOOL_PALM) {
            flags |= TPP_CONTACT_FW_PALM;
        }
        if (dec->caps.has_touch_major && dec->typical_major > 0.0 && st->touch_major > 0) {
            norm_size = (double)st->touch_major / dec->typical_major;
            flags |= TPP_CONTACT_HAS_SIZE;
            if (dec->caps.major_res > 0) {
                major_mm = (double)st->touch_major / (double)dec->caps.major_res;
                int32_t minor_res = (dec->caps.minor_res > 0)
                    ? dec->caps.minor_res : dec->caps.major_res;
                if (dec->caps.has_touch_minor && st->touch_minor > 0 && minor_res > 0) {
                    minor_mm = (double)st->touch_minor / (double)minor_res;
                } else {
                    minor_mm = major_mm;
                }
                flags |= TPP_CONTACT_HAS_ELLIPSE;
            }
        }
        if (dec->caps.has_orientation && dec->orientation_max_abs > 0.0) {
            orientation_rad = decode_orientation_rad(st->orientation, dec->orientation_max_abs);
            flags |= TPP_CONTACT_HAS_ORIENTATION;
        }

        tpp_contact_t *c = &out->contacts[n_out++];
        memset(c, 0, sizeof(*c));
        c->id = st->tracking_id;
        c->state = (uint32_t)contact_state;
        c->flags = flags;
        c->x_mm = x_mm;
        c->y_mm = y_mm;
        c->size = norm_size;
        c->major_mm = major_mm;
        c->minor_mm = minor_mm;
        c->orientation_rad = orientation_rad;
    }

    if (out) {
        out->n_contacts = n_out;
        out->n_buttons = dec->pending_buttons_count;
        for (int32_t i = 0; i < dec->pending_buttons_count; i++) {
            out->buttons[i] = dec->pending_buttons[i];
        }
    }

    dec->saw_syn_dropped = false;
    dec->pending_buttons_count = 0;
}

bool tpp_evdev_decoder_feed(tpp_evdev_decoder_t *dec,
                            uint16_t type,
                            uint16_t code,
                            int32_t value,
                            uint64_t ev_time_ns,
                            tpp_evdev_frame_t *frame_out) {
    if (!dec) return false;

    if (type == TPP_EV_SYN) {
        if (code == TPP_SYN_DROPPED) {
            dec->saw_syn_dropped = true;
            dec->pending_buttons_count = 0;
            return false;
        }
        if (code == TPP_SYN_REPORT) {
            commit_syn_report(dec, ev_time_ns, frame_out);
            return true;
        }
        return false;
    }

    if (type == TPP_EV_ABS) {
        if (code == TPP_ABS_MT_SLOT) {
            select_slot(dec, value);
            return false;
        }
        tpp_evdev_slot_state_t *st = current_slot(dec);
        if (!st) return false;

        switch (code) {
            case TPP_ABS_MT_TRACKING_ID:
                if (value < 0) {
                    st->phase = TPP_SLOT_INACTIVE;
                    st->tracking_id = -1;
                } else {
                    if (st->phase == TPP_SLOT_INACTIVE || st->tracking_id != value) {
                        st->phase = TPP_SLOT_NEW;
                    }
                    st->tracking_id = value;
                }
                break;
            case TPP_ABS_MT_POSITION_X:
                st->raw_x = value;
                break;
            case TPP_ABS_MT_POSITION_Y:
                st->raw_y = value;
                break;
            case TPP_ABS_MT_TOUCH_MAJOR:
                st->touch_major = value;
                break;
            case TPP_ABS_MT_TOUCH_MINOR:
                st->touch_minor = value;
                break;
            case TPP_ABS_MT_ORIENTATION:
                st->orientation = value;
                break;
            case TPP_ABS_MT_DISTANCE:
                st->distance = value;
                break;
            case TPP_ABS_MT_TOOL_TYPE:
                st->tool_type = value;
                break;
            default:
                break;
        }
        return false;
    }

    if (type == TPP_EV_KEY) {
        if ((code == TPP_BTN_LEFT || code == TPP_BTN_RIGHT || code == TPP_BTN_MIDDLE) &&
            (value == 0 || value == 1)) {
            if (dec->pending_buttons_count < TPP_EVDEV_MAX_BUTTON_EVENTS) {
                tpp_evdev_button_t *b = &dec->pending_buttons[dec->pending_buttons_count++];
                memset(b, 0, sizeof(*b));
                b->t_ns = ev_time_ns;
                b->code = (uint32_t)code;
                b->pressed = (value != 0);
            }
        }
    }

    return false;
}
