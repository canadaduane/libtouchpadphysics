#ifndef TPP_LINUX_CAPTURE_RINGS_H
#define TPP_LINUX_CAPTURE_RINGS_H

#include "lazy_ring_internal.h"
#include "touchpadphysics-linux.h"

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(TPP_LINUX_EVDEV_RING_CAPACITY > 0U,
               "TPP_LINUX_EVDEV_RING_CAPACITY must be positive");
_Static_assert(TPP_LINUX_APPLIED_TELEMETRY_RING_CAPACITY > 0U,
               "TPP_LINUX_APPLIED_TELEMETRY_RING_CAPACITY must be positive");
#endif

#ifdef __cplusplus
extern "C" {
#endif

TPP_DEFINE_LAZY_RING(tpp_linux_evdev_ring, tpp_evdev_frame_t, TPP_LINUX_EVDEV_RING_CAPACITY)
TPP_DEFINE_LAZY_RING(tpp_linux_telemetry_ring,
                     tpp_linux_applied_telemetry_t,
                     TPP_LINUX_APPLIED_TELEMETRY_RING_CAPACITY)

#ifdef __cplusplus
}
#endif

#endif /* TPP_LINUX_CAPTURE_RINGS_H */
