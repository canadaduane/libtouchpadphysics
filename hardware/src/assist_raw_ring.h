#ifndef TPP_HARDWARE_ASSIST_RAW_RING_H
#define TPP_HARDWARE_ASSIST_RAW_RING_H

#include "lazy_ring_internal.h"
#include "touchpadphysics-assist.h"

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(TPP_ASSIST_RAW_RING_CAPACITY > 0U,
               "TPP_ASSIST_RAW_RING_CAPACITY must be positive");
#endif

#ifdef __cplusplus
extern "C" {
#endif

TPP_DEFINE_LAZY_RING(tpp_assist_raw_ring, tpp_assist_heatmap_frame_t, TPP_ASSIST_RAW_RING_CAPACITY)

#ifdef __cplusplus
}
#endif

#endif /* TPP_HARDWARE_ASSIST_RAW_RING_H */
