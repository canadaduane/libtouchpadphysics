#ifndef TPP_INTERNAL_H
#define TPP_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

static inline bool tpp_contact_is_touching(int32_t state) {
    return state == TPP_CONTACT_MAKE_TOUCH || state == TPP_CONTACT_TOUCHING;
}

static inline double tpp_ns_diff_s(uint64_t later_ns, uint64_t earlier_ns) {
    return (later_ns > earlier_ns) ? ((double)(later_ns - earlier_ns) / 1e9) : 0.0;
}

#ifdef __cplusplus
}
#endif

#endif /* TPP_INTERNAL_H */
