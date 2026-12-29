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
    if (idx >= nbytes) return false;
    return (bits[idx] & (uint8_t)(1U << (bit % 8U))) != 0;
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
        if (span > TPP_EVDEV_MAX_SLOTS) {
            num_slots = TPP_EVDEV_MAX_SLOTS;
        } else if (span < 1) {
            num_slots = 1;
        } else {
            num_slots = (int32_t)span;
        }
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

/* Configure evdev timestamps on fd to CLOCK_MONOTONIC. Returns 0 on success or -errno. */
static inline int tpp_evdev_set_monotonic_clock(int fd) {
    if (fd < 0) return -EINVAL;
#ifdef CLOCK_MONOTONIC
    int clkid = CLOCK_MONOTONIC;
#else
    /* Linux UAPI CLOCK_MONOTONIC == 1 when compiled under strict -std=c11 without _POSIX_C_SOURCE. */
    int clkid = 1;
#endif
    if (ioctl(fd, EVIOCSCLOCKID, &clkid) < 0) {
        return -errno;
    }
    return 0;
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

    if (ioctl(fd, EVIOCGBIT(0, sizeof(probe.ev_bits)), probe.ev_bits) < 0) {
        return -errno;
    }
    if (!tpp_evdev_linux_test_bit(probe.ev_bits, sizeof(probe.ev_bits), EV_ABS)) {
        return -ENOTSUP;
    }
    if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(probe.abs_bits)), probe.abs_bits) < 0) {
        return -errno;
    }
    if (ioctl(fd, EVIOCGPROP(sizeof(probe.prop_bits)), probe.prop_bits) < 0) {
        return -errno;
    }
    if (!tpp_evdev_linux_has_mt_touchpad_bits(&probe)) {
        return -ENOTSUP;
    }

    if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &probe.mt_x) < 0) return -errno;
    if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &probe.mt_y) < 0) return -errno;
    if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &probe.mt_slot) < 0) return -errno;

    if (tpp_evdev_linux_test_bit(probe.abs_bits, sizeof(probe.abs_bits), ABS_X)) {
        struct input_absinfo tmp;
        memset(&tmp, 0, sizeof(tmp));
        if (ioctl(fd, EVIOCGABS(ABS_X), &tmp) == 0) {
            probe.st_x = tmp;
        }
    }
    if (tpp_evdev_linux_test_bit(probe.abs_bits, sizeof(probe.abs_bits), ABS_Y)) {
        struct input_absinfo tmp;
        memset(&tmp, 0, sizeof(tmp));
        if (ioctl(fd, EVIOCGABS(ABS_Y), &tmp) == 0) {
            probe.st_y = tmp;
        }
    }
    if (tpp_evdev_linux_test_bit(probe.abs_bits, sizeof(probe.abs_bits), ABS_MT_TOUCH_MAJOR)) {
        struct input_absinfo tmp;
        memset(&tmp, 0, sizeof(tmp));
        if (ioctl(fd, EVIOCGABS(ABS_MT_TOUCH_MAJOR), &tmp) == 0) {
            probe.mt_major = tmp;
        }
    }
    if (tpp_evdev_linux_test_bit(probe.abs_bits, sizeof(probe.abs_bits), ABS_MT_TOUCH_MINOR)) {
        struct input_absinfo tmp;
        memset(&tmp, 0, sizeof(tmp));
        if (ioctl(fd, EVIOCGABS(ABS_MT_TOUCH_MINOR), &tmp) == 0) {
            probe.mt_minor = tmp;
        }
    }
    if (tpp_evdev_linux_test_bit(probe.abs_bits, sizeof(probe.abs_bits), ABS_MT_ORIENTATION)) {
        struct input_absinfo tmp;
        memset(&tmp, 0, sizeof(tmp));
        if (ioctl(fd, EVIOCGABS(ABS_MT_ORIENTATION), &tmp) == 0) {
            probe.mt_orientation = tmp;
        }
    }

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

    struct {
        uint32_t code;
        int32_t values[TPP_EVDEV_MAX_SLOTS];
    } tid, rx, ry, maj, min_ax, orient, dist, tool;

    memset(&tid, 0, sizeof(tid));
    memset(&rx, 0, sizeof(rx));
    memset(&ry, 0, sizeof(ry));
    memset(&maj, 0, sizeof(maj));
    memset(&min_ax, 0, sizeof(min_ax));
    memset(&orient, 0, sizeof(orient));
    memset(&dist, 0, sizeof(dist));
    memset(&tool, 0, sizeof(tool));

    size_t req_len = sizeof(uint32_t) + (size_t)n * sizeof(int32_t);
    tid.code = ABS_MT_TRACKING_ID;
    rx.code = ABS_MT_POSITION_X;
    ry.code = ABS_MT_POSITION_Y;
    if (ioctl(fd, EVIOCGMTSLOTS(req_len), &tid) < 0) return -errno;
    if (ioctl(fd, EVIOCGMTSLOTS(req_len), &rx) < 0) return -errno;
    if (ioctl(fd, EVIOCGMTSLOTS(req_len), &ry) < 0) return -errno;

    if (caps->has_touch_major) {
        maj.code = ABS_MT_TOUCH_MAJOR;
        if (ioctl(fd, EVIOCGMTSLOTS(req_len), &maj) < 0) return -errno;
    }
    if (caps->has_touch_minor) {
        min_ax.code = ABS_MT_TOUCH_MINOR;
        if (ioctl(fd, EVIOCGMTSLOTS(req_len), &min_ax) < 0) return -errno;
    }
    if (caps->has_orientation) {
        orient.code = ABS_MT_ORIENTATION;
        if (ioctl(fd, EVIOCGMTSLOTS(req_len), &orient) < 0) return -errno;
    }
    if (caps->has_distance) {
        dist.code = ABS_MT_DISTANCE;
        if (ioctl(fd, EVIOCGMTSLOTS(req_len), &dist) < 0) return -errno;
    }
    if (caps->has_tool_type) {
        tool.code = ABS_MT_TOOL_TYPE;
        if (ioctl(fd, EVIOCGMTSLOTS(req_len), &tool) < 0) return -errno;
    }

    struct input_absinfo aslot;
    memset(&aslot, 0, sizeof(aslot));
    if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &aslot) < 0) return -errno;

    tpp_evdev_decoder_set_current_slot(dec, aslot.value);
    for (int32_t s = 0; s < n; s++) {
        tpp_evdev_slot_sync_t sync_state = {
            .tracking_id = tid.values[s],
            .raw_x = rx.values[s],
            .raw_y = ry.values[s],
            .touch_major = maj.values[s],
            .touch_minor = min_ax.values[s],
            .orientation = orient.values[s],
            .distance = dist.values[s],
            .tool_type = caps->has_tool_type ? tool.values[s] : TPP_MT_TOOL_FINGER,
        };
        tpp_evdev_decoder_sync_slot(dec, s, &sync_state);
    }
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif /* __linux__ */

#endif /* TOUCHPADPHYSICS_EVDEV_LINUX_H */
