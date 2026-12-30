#define _POSIX_C_SOURCE 200809L

#ifdef __linux__

#include "touchpadphysics-evdev-linux.h"

int tpp_rust_evdev_caps_from_fd(int fd, tpp_evdev_caps_t *caps_out, tpp_device_info_t *dev_out) {
    return tpp_evdev_caps_from_fd(fd, caps_out, dev_out);
}

int tpp_rust_evdev_sync_from_fd(int fd, const tpp_evdev_caps_t *caps, tpp_evdev_decoder_t *dec) {
    return tpp_evdev_sync_from_fd(fd, caps, dec);
}

int tpp_rust_evdev_set_monotonic_clock(int fd) {
    return tpp_evdev_set_monotonic_clock(fd);
}

#endif
