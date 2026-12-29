#ifndef TOUCHPADPHYSICS_EVDEV_LINUX_H
#define TOUCHPADPHYSICS_EVDEV_LINUX_H

#ifdef __linux__

#include <errno.h>
#include <linux/input.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>

#include "touchpadphysics-evdev.h"
#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Raw Linux evdev capability snapshot from EVIOCG* ioctls. */
typedef struct {
    uint8_t ev_bits[(EV_MAX / 8) + 1];
    uint8_t abs_bits[(ABS_MAX / 8) + 1];
    uint8_t prop_bits[(INPUT_PROP_MAX / 8) + 1];
    struct input_absinfo mt_x;
    struct input_absinfo mt_y;
    struct input_absinfo mt_slot;
    struct input_absinfo st_x;
    struct input_absinfo st_y;
    struct input_absinfo mt_major;
    struct input_absinfo mt_minor;
    struct input_absinfo mt_orientation;
} tpp_evdev_linux_probe_t;

static inline bool tpp_evdev_linux_test_bit(const uint8_t *bits, size_t nbytes, unsigned int bit) {
    size_t idx = bit / 8U;
    if (!bits || idx >= nbytes) return false;
    return (bits[idx] & (uint8_t)(1U << (bit % 8U))) != 0;
}

static inline void tpp_evdev_linux_clear_bit(uint8_t *bits, size_t nbytes, unsigned int bit) {
    size_t idx = bit / 8U;
    if (!bits || idx >= nbytes) return;
    bits[idx] &= (uint8_t)~(1U << (bit % 8U));
}

/* Return true when probe bitmasks describe an indirect Type B MT touchpad. */
static inline bool tpp_evdev_linux_has_mt_touchpad_bits(const tpp_evdev_linux_probe_t *probe) {
    if (!probe) return false;
    if (!tpp_evdev_linux_test_bit(probe->ev_bits, sizeof(probe->ev_bits), EV_ABS)) {
        return false;
    }
    if (!tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits), ABS_MT_SLOT) ||
        !tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits), ABS_MT_TRACKING_ID) ||
        !tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits), ABS_MT_POSITION_X) ||
        !tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits), ABS_MT_POSITION_Y)) {
        return false;
    }
    if (tpp_evdev_linux_test_bit(probe->prop_bits, sizeof(probe->prop_bits), INPUT_PROP_DIRECT)) {
        return false;
    }
    return true;
}

/* Validate and parse raw Linux evdev capability data without issuing syscalls.
 * Writes caps_out (required) and dev_out (optional) only on success.
 * Returns 0 on success, -EINVAL for NULL required pointers, or -ENOTSUP if unsupported.
 */
static inline int tpp_evdev_caps_from_linux_probe(const tpp_evdev_linux_probe_t *probe,
                                                  tpp_evdev_caps_t *caps_out,
                                                  tpp_device_info_t *dev_out) {
    if (!probe || !caps_out) return -EINVAL;
    if (!tpp_evdev_linux_has_mt_touchpad_bits(probe)) {
        return -ENOTSUP;
    }
    if (probe->mt_x.maximum <= probe->mt_x.minimum ||
        probe->mt_y.maximum <= probe->mt_y.minimum) {
        return -ENOTSUP;
    }

    tpp_evdev_caps_t caps;
    memset(&caps, 0, sizeof(caps));

    /* Translate Linux kernel INPUT_PROP_BUTTONPAD into domain is_clickpad. */
    caps.is_clickpad = tpp_evdev_linux_test_bit(probe->prop_bits, sizeof(probe->prop_bits),
                                                INPUT_PROP_BUTTONPAD);

    caps.x_min = probe->mt_x.minimum;
    caps.x_max = probe->mt_x.maximum;
    if (probe->mt_x.resolution > 0) {
        caps.x_res = probe->mt_x.resolution;
    } else if (tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits), ABS_X) &&
               probe->st_x.resolution > 0) {
        caps.x_res = probe->st_x.resolution;
    }

    caps.y_min = probe->mt_y.minimum;
    caps.y_max = probe->mt_y.maximum;
    if (probe->mt_y.resolution > 0) {
        caps.y_res = probe->mt_y.resolution;
    } else if (tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits), ABS_Y) &&
               probe->st_y.resolution > 0) {
        caps.y_res = probe->st_y.resolution;
    }

    int32_t num_slots = TPP_EVDEV_DEFAULT_SLOTS;
    if (probe->mt_slot.minimum >= 0 && probe->mt_slot.maximum >= probe->mt_slot.minimum) {
        int64_t span = (int64_t)probe->mt_slot.maximum - (int64_t)probe->mt_slot.minimum + 1;
        num_slots = (span > TPP_EVDEV_MAX_SLOTS) ? TPP_EVDEV_MAX_SLOTS : (int32_t)span;
    }
    caps.num_slots = num_slots;

    caps.has_touch_major = tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits),
                                                    ABS_MT_TOUCH_MAJOR);
    caps.has_touch_minor = tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits),
                                                    ABS_MT_TOUCH_MINOR);
    caps.has_orientation = tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits),
                                                    ABS_MT_ORIENTATION);
    caps.has_distance = tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits),
                                                 ABS_MT_DISTANCE);
    caps.has_tool_type = tpp_evdev_linux_test_bit(probe->abs_bits, sizeof(probe->abs_bits),
                                                  ABS_MT_TOOL_TYPE);

    if (caps.has_touch_major) {
        caps.major_min = probe->mt_major.minimum;
        caps.major_max = probe->mt_major.maximum;
        caps.major_res = probe->mt_major.resolution;
    }
    if (caps.has_touch_minor) {
        caps.minor_min = probe->mt_minor.minimum;
        caps.minor_max = probe->mt_minor.maximum;
        caps.minor_res = probe->mt_minor.resolution;
    }
    if (caps.has_orientation) {
        caps.orientation_min = probe->mt_orientation.minimum;
        caps.orientation_max = probe->mt_orientation.maximum;
    }

    *caps_out = caps;
    if (dev_out) {
        tpp_evdev_caps_to_device_info(caps_out, dev_out);
    }
    return 0;
}

static inline int tpp_evdev_linux_ioctl(int fd, unsigned long req, void *arg) {
    int rc;
    do {
        rc = ioctl(fd, req, arg);
    } while (rc < 0 && errno == EINTR);
    if (rc < 0) {
        int err = errno;
        return (err > 0) ? -err : -EIO;
    }
    return 0;
}

static inline void tpp_evdev_linux_read_opt_abs(int fd,
                                                uint8_t *abs_bits,
                                                size_t abs_bits_len,
                                                unsigned int code,
                                                struct input_absinfo *out) {
    if (fd < 0 || !abs_bits || !out) return;
    if (!tpp_evdev_linux_test_bit(abs_bits, abs_bits_len, code)) return;
    struct input_absinfo tmp;
    memset(&tmp, 0, sizeof(tmp));
    if (tpp_evdev_linux_ioctl(fd, EVIOCGABS(code), &tmp) == 0) {
        *out = tmp;
    } else {
        tpp_evdev_linux_clear_bit(abs_bits, abs_bits_len, code);
    }
}

static inline int tpp_evdev_linux_read_mtslots(int fd,
                                               uint32_t code,
                                               int32_t n_slots,
                                               int32_t out_values[TPP_EVDEV_MAX_SLOTS]) {
    if (fd < 0 || !out_values || n_slots <= 0 || n_slots > TPP_EVDEV_MAX_SLOTS) return -EINVAL;
    struct {
        uint32_t code;
        int32_t values[TPP_EVDEV_MAX_SLOTS];
    } req;
    memset(&req, 0, sizeof(req));
    req.code = code;
    size_t req_len = sizeof(uint32_t) + (size_t)n_slots * sizeof(int32_t);
    int rc = tpp_evdev_linux_ioctl(fd, EVIOCGMTSLOTS(req_len), &req);
    if (rc < 0) return rc;
    memcpy(out_values, req.values, (size_t)n_slots * sizeof(int32_t));
    return 0;
}

/* Configure evdev timestamps on fd to CLOCK_MONOTONIC. Returns 0 on success or -errno. */
static inline int tpp_evdev_set_monotonic_clock(int fd) {
    if (fd < 0) return -EINVAL;
#ifdef CLOCK_MONOTONIC
    int clkid = CLOCK_MONOTONIC;
#else
    /* Linux UAPI CLOCK_MONOTONIC == 1 when compiled under strict -std=c11 without _POSIX_C_SOURCE. */
    int clkid = 1;
#endif
    return tpp_evdev_linux_ioctl(fd, EVIOCSCLOCKID, &clkid);
}

/* Query Linux evdev MT capabilities via direct EVIOCG* ioctls.
 * Writes caps_out (required) and dev_out (optional) only on success.
 * Returns 0 on success, -ENOTSUP if fd is not an indirect MT touchpad, or negative errno.
 */
static inline int tpp_evdev_caps_from_fd(int fd,
                                         tpp_evdev_caps_t *caps_out,
                                         tpp_device_info_t *dev_out) {
    if (fd < 0 || !caps_out) return -EINVAL;

    tpp_evdev_linux_probe_t probe;
    memset(&probe, 0, sizeof(probe));

    int rc;
    if ((rc = tpp_evdev_linux_ioctl(fd, EVIOCGBIT(0, sizeof(probe.ev_bits)), probe.ev_bits)) < 0) {
        return rc;
    }
    if (!tpp_evdev_linux_test_bit(probe.ev_bits, sizeof(probe.ev_bits), EV_ABS)) {
        return -ENOTSUP;
    }
    if ((rc = tpp_evdev_linux_ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(probe.abs_bits)), probe.abs_bits)) < 0) {
        return rc;
    }
    if ((rc = tpp_evdev_linux_ioctl(fd, EVIOCGPROP(sizeof(probe.prop_bits)), probe.prop_bits)) < 0) {
        return rc;
    }
    if (!tpp_evdev_linux_has_mt_touchpad_bits(&probe)) {
        return -ENOTSUP;
    }

    if ((rc = tpp_evdev_linux_ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &probe.mt_x)) < 0) return rc;
    if ((rc = tpp_evdev_linux_ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &probe.mt_y)) < 0) return rc;
    if ((rc = tpp_evdev_linux_ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &probe.mt_slot)) < 0) return rc;

    tpp_evdev_linux_read_opt_abs(fd, probe.abs_bits, sizeof(probe.abs_bits), ABS_X, &probe.st_x);
    tpp_evdev_linux_read_opt_abs(fd, probe.abs_bits, sizeof(probe.abs_bits), ABS_Y, &probe.st_y);
    tpp_evdev_linux_read_opt_abs(fd, probe.abs_bits, sizeof(probe.abs_bits),
                                 ABS_MT_TOUCH_MAJOR, &probe.mt_major);
    tpp_evdev_linux_read_opt_abs(fd, probe.abs_bits, sizeof(probe.abs_bits),
                                 ABS_MT_TOUCH_MINOR, &probe.mt_minor);
    tpp_evdev_linux_read_opt_abs(fd, probe.abs_bits, sizeof(probe.abs_bits),
                                 ABS_MT_ORIENTATION, &probe.mt_orientation);

    return tpp_evdev_caps_from_linux_probe(&probe, caps_out, dev_out);
}

/* Synchronize all MT slots from the kernel via EVIOCGMTSLOTS (for open or SYN_DROPPED recovery).
 * Leaves dec untouched if any ioctl fails. Returns 0 on success or negative errno.
 */
static inline int tpp_evdev_sync_from_fd(int fd,
                                         const tpp_evdev_caps_t *caps,
                                         tpp_evdev_decoder_t *dec) {
    if (fd < 0 || !caps || !dec) return -EINVAL;

    int32_t n = caps->num_slots;
    if (n <= 0) n = TPP_EVDEV_DEFAULT_SLOTS;
    if (n > TPP_EVDEV_MAX_SLOTS) n = TPP_EVDEV_MAX_SLOTS;

    int32_t tid[TPP_EVDEV_MAX_SLOTS] = {0};
    int32_t rx[TPP_EVDEV_MAX_SLOTS] = {0};
    int32_t ry[TPP_EVDEV_MAX_SLOTS] = {0};
    int32_t maj[TPP_EVDEV_MAX_SLOTS] = {0};
    int32_t min_ax[TPP_EVDEV_MAX_SLOTS] = {0};
    int32_t orient[TPP_EVDEV_MAX_SLOTS] = {0};
    int32_t dist[TPP_EVDEV_MAX_SLOTS] = {0};
    int32_t tool[TPP_EVDEV_MAX_SLOTS] = {0};

    int rc;
    if ((rc = tpp_evdev_linux_read_mtslots(fd, ABS_MT_TRACKING_ID, n, tid)) < 0) return rc;
    if ((rc = tpp_evdev_linux_read_mtslots(fd, ABS_MT_POSITION_X, n, rx)) < 0) return rc;
    if ((rc = tpp_evdev_linux_read_mtslots(fd, ABS_MT_POSITION_Y, n, ry)) < 0) return rc;
    if (caps->has_touch_major &&
        (rc = tpp_evdev_linux_read_mtslots(fd, ABS_MT_TOUCH_MAJOR, n, maj)) < 0) return rc;
    if (caps->has_touch_minor &&
        (rc = tpp_evdev_linux_read_mtslots(fd, ABS_MT_TOUCH_MINOR, n, min_ax)) < 0) return rc;
    if (caps->has_orientation &&
        (rc = tpp_evdev_linux_read_mtslots(fd, ABS_MT_ORIENTATION, n, orient)) < 0) return rc;
    if (caps->has_distance &&
        (rc = tpp_evdev_linux_read_mtslots(fd, ABS_MT_DISTANCE, n, dist)) < 0) return rc;
    if (caps->has_tool_type &&
        (rc = tpp_evdev_linux_read_mtslots(fd, ABS_MT_TOOL_TYPE, n, tool)) < 0) return rc;

    struct input_absinfo aslot;
    memset(&aslot, 0, sizeof(aslot));
    if ((rc = tpp_evdev_linux_ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &aslot)) < 0) return rc;

    tpp_evdev_decoder_set_current_slot(dec, aslot.value);
    for (int32_t s = 0; s < n; s++) {
        tpp_evdev_slot_sync_t sync_state = {
            .tracking_id = tid[s],
            .raw_x = rx[s],
            .raw_y = ry[s],
            .touch_major = maj[s],
            .touch_minor = min_ax[s],
            .orientation = orient[s],
            .distance = dist[s],
            .tool_type = caps->has_tool_type ? tool[s] : TPP_MT_TOOL_FINGER,
        };
        tpp_evdev_decoder_sync_slot(dec, s, &sync_state);
    }
    return 0;
}

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
/* Verify mirrored OS-independent constants match Linux kernel UAPI definitions. */
_Static_assert(TPP_BTN_LEFT == BTN_LEFT, "TPP_BTN_LEFT must match Linux BTN_LEFT");
_Static_assert(TPP_BTN_RIGHT == BTN_RIGHT, "TPP_BTN_RIGHT must match Linux BTN_RIGHT");
_Static_assert(TPP_BTN_MIDDLE == BTN_MIDDLE, "TPP_BTN_MIDDLE must match Linux BTN_MIDDLE");

_Static_assert(TPP_EV_SYN == EV_SYN, "TPP_EV_SYN must match Linux EV_SYN");
_Static_assert(TPP_EV_KEY == EV_KEY, "TPP_EV_KEY must match Linux EV_KEY");
_Static_assert(TPP_EV_ABS == EV_ABS, "TPP_EV_ABS must match Linux EV_ABS");

_Static_assert(TPP_SYN_REPORT == SYN_REPORT, "TPP_SYN_REPORT must match Linux SYN_REPORT");
_Static_assert(TPP_SYN_DROPPED == SYN_DROPPED, "TPP_SYN_DROPPED must match Linux SYN_DROPPED");

_Static_assert(TPP_ABS_MT_SLOT == ABS_MT_SLOT, "TPP_ABS_MT_SLOT must match Linux ABS_MT_SLOT");
_Static_assert(TPP_ABS_MT_TOUCH_MAJOR == ABS_MT_TOUCH_MAJOR,
               "TPP_ABS_MT_TOUCH_MAJOR must match Linux ABS_MT_TOUCH_MAJOR");
_Static_assert(TPP_ABS_MT_TOUCH_MINOR == ABS_MT_TOUCH_MINOR,
               "TPP_ABS_MT_TOUCH_MINOR must match Linux ABS_MT_TOUCH_MINOR");
_Static_assert(TPP_ABS_MT_ORIENTATION == ABS_MT_ORIENTATION,
               "TPP_ABS_MT_ORIENTATION must match Linux ABS_MT_ORIENTATION");
_Static_assert(TPP_ABS_MT_POSITION_X == ABS_MT_POSITION_X,
               "TPP_ABS_MT_POSITION_X must match Linux ABS_MT_POSITION_X");
_Static_assert(TPP_ABS_MT_POSITION_Y == ABS_MT_POSITION_Y,
               "TPP_ABS_MT_POSITION_Y must match Linux ABS_MT_POSITION_Y");
_Static_assert(TPP_ABS_MT_TOOL_TYPE == ABS_MT_TOOL_TYPE,
               "TPP_ABS_MT_TOOL_TYPE must match Linux ABS_MT_TOOL_TYPE");
_Static_assert(TPP_ABS_MT_TRACKING_ID == ABS_MT_TRACKING_ID,
               "TPP_ABS_MT_TRACKING_ID must match Linux ABS_MT_TRACKING_ID");
_Static_assert(TPP_ABS_MT_DISTANCE == ABS_MT_DISTANCE,
               "TPP_ABS_MT_DISTANCE must match Linux ABS_MT_DISTANCE");

_Static_assert(TPP_MT_TOOL_FINGER == MT_TOOL_FINGER,
               "TPP_MT_TOOL_FINGER must match Linux MT_TOOL_FINGER");
_Static_assert(TPP_MT_TOOL_PEN == MT_TOOL_PEN, "TPP_MT_TOOL_PEN must match Linux MT_TOOL_PEN");
_Static_assert(TPP_MT_TOOL_PALM == MT_TOOL_PALM, "TPP_MT_TOOL_PALM must match Linux MT_TOOL_PALM");

#ifdef CLOCK_MONOTONIC
_Static_assert(CLOCK_MONOTONIC == 1,
               "strict-C11 fallback assumes Linux CLOCK_MONOTONIC == 1");
#endif
#endif

#ifdef __cplusplus
}
#endif

#endif /* __linux__ */

#endif /* TOUCHPADPHYSICS_EVDEV_LINUX_H */
