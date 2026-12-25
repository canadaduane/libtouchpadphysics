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

static inline bool tpp_evdev_linux_test_bit(const uint8_t *bits, size_t nbytes, unsigned int bit) {
    size_t idx = bit / 8U;
    if (idx >= nbytes) return false;
    return (bits[idx] & (uint8_t)(1U << (bit % 8U))) != 0;
}

/* Configure evdev timestamps on fd to CLOCK_MONOTONIC. Returns 0 on success or -errno. */
static inline int tpp_evdev_set_monotonic_clock(int fd) {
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
 * Populates caps_out (required) and dev_out (optional).
 * Returns 0 on success, -ENOTSUP if fd is not an indirect MT touchpad, or negative errno.
 */
static inline int tpp_evdev_caps_from_fd(int fd,
                                         tpp_evdev_caps_t *caps_out,
                                         tpp_device_info_t *dev_out) {
    if (fd < 0 || !caps_out) return -EINVAL;
    memset(caps_out, 0, sizeof(*caps_out));

    uint8_t ev_bits[(EV_MAX / 8) + 1];
    uint8_t abs_bits[(ABS_MAX / 8) + 1];
    uint8_t prop_bits[(INPUT_PROP_MAX / 8) + 1];
    memset(ev_bits, 0, sizeof(ev_bits));
    memset(abs_bits, 0, sizeof(abs_bits));
    memset(prop_bits, 0, sizeof(prop_bits));

    if (ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits) < 0) {
        return -errno;
    }
    if (!tpp_evdev_linux_test_bit(ev_bits, sizeof(ev_bits), EV_ABS)) {
        return -ENOTSUP;
    }
    if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs_bits)), abs_bits) < 0) {
        return -errno;
    }
    if (!tpp_evdev_linux_test_bit(abs_bits, sizeof(abs_bits), ABS_MT_SLOT) ||
        !tpp_evdev_linux_test_bit(abs_bits, sizeof(abs_bits), ABS_MT_TRACKING_ID) ||
        !tpp_evdev_linux_test_bit(abs_bits, sizeof(abs_bits), ABS_MT_POSITION_X) ||
        !tpp_evdev_linux_test_bit(abs_bits, sizeof(abs_bits), ABS_MT_POSITION_Y)) {
        return -ENOTSUP;
    }

    if (ioctl(fd, EVIOCGPROP(sizeof(prop_bits)), prop_bits) >= 0) {
        if (tpp_evdev_linux_test_bit(prop_bits, sizeof(prop_bits), INPUT_PROP_DIRECT)) {
            return -ENOTSUP;
        }
        caps_out->is_buttonpad = tpp_evdev_linux_test_bit(prop_bits, sizeof(prop_bits), INPUT_PROP_BUTTONPAD);
    }

    struct input_absinfo ax, ay, ax_st, ay_st, aslot;
    memset(&ax, 0, sizeof(ax));
    memset(&ay, 0, sizeof(ay));
    memset(&ax_st, 0, sizeof(ax_st));
    memset(&ay_st, 0, sizeof(ay_st));
    memset(&aslot, 0, sizeof(aslot));

    if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ax) < 0) return -errno;
    if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ay) < 0) return -errno;
    if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &aslot) < 0) return -errno;

    bool have_st_x = tpp_evdev_linux_test_bit(abs_bits, sizeof(abs_bits), ABS_X) &&
                     (ioctl(fd, EVIOCGABS(ABS_X), &ax_st) == 0);
    bool have_st_y = tpp_evdev_linux_test_bit(abs_bits, sizeof(abs_bits), ABS_Y) &&
                     (ioctl(fd, EVIOCGABS(ABS_Y), &ay_st) == 0);

    caps_out->x_min = ax.minimum;
    caps_out->x_max = ax.maximum;
    caps_out->x_res = (ax.resolution > 0) ? ax.resolution : (have_st_x ? ax_st.resolution : 0);

    caps_out->y_min = ay.minimum;
    caps_out->y_max = ay.maximum;
    caps_out->y_res = (ay.resolution > 0) ? ay.resolution : (have_st_y ? ay_st.resolution : 0);

    int32_t slots = (aslot.maximum >= aslot.minimum) ? (aslot.maximum - aslot.minimum + 1) : 5;
    if (slots <= 0) slots = 5;
    if (slots > TPP_EVDEV_MAX_SLOTS) slots = TPP_EVDEV_MAX_SLOTS;
    caps_out->num_slots = slots;

    caps_out->has_touch_major = tpp_evdev_linux_test_bit(abs_bits, sizeof(abs_bits), ABS_MT_TOUCH_MAJOR);
    caps_out->has_distance = tpp_evdev_linux_test_bit(abs_bits, sizeof(abs_bits), ABS_MT_DISTANCE);
    caps_out->has_tool_type = tpp_evdev_linux_test_bit(abs_bits, sizeof(abs_bits), ABS_MT_TOOL_TYPE);

    if (caps_out->has_touch_major) {
        struct input_absinfo am;
        memset(&am, 0, sizeof(am));
        if (ioctl(fd, EVIOCGABS(ABS_MT_TOUCH_MAJOR), &am) == 0) {
            caps_out->major_min = am.minimum;
            caps_out->major_max = am.maximum;
            caps_out->major_res = am.resolution;
        }
    }

    if (dev_out) {
        tpp_evdev_caps_to_device_info(caps_out, dev_out);
    }
    return 0;
}

/* Synchronize all MT slots from the kernel via EVIOCGMTSLOTS (for open or SYN_DROPPED recovery).
 * Returns 0 on success or negative errno.
 */
static inline int tpp_evdev_sync_from_fd(int fd,
                                         const tpp_evdev_caps_t *caps,
                                         tpp_evdev_decoder_t *dec) {
    if (fd < 0 || !caps || !dec) return -EINVAL;

    int32_t n = caps->num_slots;
    if (n <= 0) n = 5;
    if (n > TPP_EVDEV_MAX_SLOTS) n = TPP_EVDEV_MAX_SLOTS;

    struct {
        uint32_t code;
        int32_t values[TPP_EVDEV_MAX_SLOTS];
    } tid, rx, ry, maj, dist, tool;

    memset(&tid, 0, sizeof(tid));
    memset(&rx, 0, sizeof(rx));
    memset(&ry, 0, sizeof(ry));
    memset(&maj, 0, sizeof(maj));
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
        (void)ioctl(fd, EVIOCGMTSLOTS(req_len), &maj);
    }
    if (caps->has_distance) {
        dist.code = ABS_MT_DISTANCE;
        (void)ioctl(fd, EVIOCGMTSLOTS(req_len), &dist);
    }
    if (caps->has_tool_type) {
        tool.code = ABS_MT_TOOL_TYPE;
        (void)ioctl(fd, EVIOCGMTSLOTS(req_len), &tool);
    }

    struct input_absinfo aslot;
    memset(&aslot, 0, sizeof(aslot));
    if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &aslot) == 0) {
        tpp_evdev_decoder_set_current_slot(dec, aslot.value);
    }

    for (int32_t s = 0; s < n; s++) {
        tpp_evdev_decoder_sync_slot(dec, s, tid.values[s], rx.values[s], ry.values[s],
                                    maj.values[s], dist.values[s],
                                    caps->has_tool_type ? tool.values[s] : TPP_MT_TOOL_FINGER);
    }
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif /* __linux__ */

#endif /* TOUCHPADPHYSICS_EVDEV_LINUX_H */
