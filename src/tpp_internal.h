#ifndef TPP_INTERNAL_H
#define TPP_INTERNAL_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_BOTTOM_STRIP_MAX_HEIGHT_MM 10.0
#define TPP_BOTTOM_STRIP_HEIGHT_RATIO  0.15

#define TPP_DEFAULT_POINTER_TOUCHDOWN_MM 0.90
#define TPP_DEFAULT_SCROLL_TOUCHDOWN_MM  1.62
#define TPP_DEFAULT_REVERSAL_CUSHION_MM  0.1875

static inline bool tpp_device_info_is_valid(const tpp_device_info_t *dev) {
    return dev != NULL &&
           isfinite(dev->width_mm) && isfinite(dev->height_mm) &&
           dev->width_mm > 0.0 && dev->height_mm > 0.0 &&
           isfinite(dev->firmware_deadband_mm) &&
           dev->firmware_deadband_mm >= 0.0 &&
           dev->firmware_deadband_mm <= TPP_MAX_FIRMWARE_DEADBAND_MM;
}

static inline bool tpp_contact_is_touching(uint32_t state) {
    return state == TPP_CONTACT_MAKE_TOUCH || state == TPP_CONTACT_TOUCHING;
}

static inline double tpp_ns_diff_s(uint64_t later_ns, uint64_t earlier_ns) {
    return (later_ns > earlier_ns) ? ((double)(later_ns - earlier_ns) / 1e9) : 0.0;
}

static inline double tpp_bottom_strip_height_mm(double pad_height_mm) {
    if (pad_height_mm <= 0.0) return 0.0;
    double scaled = pad_height_mm * TPP_BOTTOM_STRIP_HEIGHT_RATIO;
    return (scaled < TPP_BOTTOM_STRIP_MAX_HEIGHT_MM) ? scaled : TPP_BOTTOM_STRIP_MAX_HEIGHT_MM;
}

#ifdef __cplusplus
}
#endif

#endif /* TPP_INTERNAL_H */
