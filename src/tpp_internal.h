#ifndef TPP_INTERNAL_H
#define TPP_INTERNAL_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_PI      3.14159265358979323846
#define TPP_HALF_PI (0.5 * TPP_PI)
#define TPP_TWO_PI  (2.0 * TPP_PI)

#define TPP_BOTTOM_STRIP_MAX_HEIGHT_MM 10.0
#define TPP_BOTTOM_STRIP_HEIGHT_RATIO  0.15

#define TPP_DEFAULT_POINTER_TOUCHDOWN_MM 0.90
#define TPP_DEFAULT_SCROLL_TOUCHDOWN_MM  1.62
#define TPP_DEFAULT_REVERSAL_CUSHION_MM  0.1875

static inline bool tpp_contact_is_touching(uint32_t state) {
    return state == TPP_CONTACT_MAKE_TOUCH || state == TPP_CONTACT_TOUCHING;
}

static inline bool tpp_contact_coords_valid(const tpp_contact_t *contact) {
    return contact && isfinite(contact->x_mm) && isfinite(contact->y_mm);
}

static inline bool tpp_contact_is_valid_touch(const tpp_contact_t *contact) {
    return contact && tpp_contact_is_touching(contact->state) && tpp_contact_coords_valid(contact);
}

static inline double tpp_ns_diff_s(uint64_t later_ns, uint64_t earlier_ns) {
    return (later_ns > earlier_ns) ? ((double)(later_ns - earlier_ns) / 1e9) : 0.0;
}

static inline uint64_t tpp_add_ns_sat(uint64_t base_ns, uint64_t delta_ns) {
    return (base_ns <= UINT64_MAX - delta_ns) ? (base_ns + delta_ns) : UINT64_MAX;
}

static inline double tpp_bottom_strip_height_mm(double pad_height_mm) {
    if (!isfinite(pad_height_mm) || pad_height_mm <= 0.0) return 0.0;
    double scaled = pad_height_mm * TPP_BOTTOM_STRIP_HEIGHT_RATIO;
    return (scaled < TPP_BOTTOM_STRIP_MAX_HEIGHT_MM) ? scaled : TPP_BOTTOM_STRIP_MAX_HEIGHT_MM;
}

#ifdef __cplusplus
}
#endif

#endif /* TPP_INTERNAL_H */
