#ifndef TPP_HARDWARE_ASSIST_RAW_RING_H
#define TPP_HARDWARE_ASSIST_RAW_RING_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "touchpadphysics-assist.h"

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(TPP_ASSIST_RAW_RING_CAPACITY > 0U,
               "TPP_ASSIST_RAW_RING_CAPACITY must be positive");
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool enabled;
    uint32_t head;
    uint32_t count;
    uint32_t dropped;
    tpp_assist_heatmap_frame_t *frames;
} tpp_assist_raw_ring_t;

static inline void tpp_assist_raw_ring_init(tpp_assist_raw_ring_t *ring) {
    if (!ring) return;
    memset(ring, 0, sizeof(*ring));
}

static inline void tpp_assist_raw_ring_destroy(tpp_assist_raw_ring_t *ring) {
    if (!ring) return;
    free(ring->frames);
    memset(ring, 0, sizeof(*ring));
}

static inline bool tpp_assist_raw_ring_set_enabled(tpp_assist_raw_ring_t *ring, bool enabled) {
    if (!ring) return false;
    if (enabled) {
        if (!ring->frames) {
            ring->frames = (tpp_assist_heatmap_frame_t *)calloc(
                TPP_ASSIST_RAW_RING_CAPACITY, sizeof(tpp_assist_heatmap_frame_t));
            if (!ring->frames) {
                ring->enabled = false;
                return false;
            }
            ring->head = 0U;
            ring->count = 0U;
            ring->dropped = 0U;
        }
        ring->enabled = true;
        return true;
    }

    ring->enabled = false;
    free(ring->frames);
    ring->frames = NULL;
    ring->head = 0U;
    ring->count = 0U;
    ring->dropped = 0U;
    return true;
}

static inline bool tpp_assist_raw_ring_push(tpp_assist_raw_ring_t *ring,
                                            const tpp_assist_heatmap_frame_t *frame) {
    if (!ring || !frame || !ring->enabled || !ring->frames) {
        return false;
    }
    if (ring->count == TPP_ASSIST_RAW_RING_CAPACITY) {
        ring->frames[ring->head] = *frame;
        ring->head = (ring->head + 1U) % TPP_ASSIST_RAW_RING_CAPACITY;
        if (ring->dropped < UINT32_MAX) {
            ring->dropped++;
        }
    } else {
        uint32_t tail = (ring->head + ring->count) % TPP_ASSIST_RAW_RING_CAPACITY;
        ring->frames[tail] = *frame;
        ring->count++;
    }
    return true;
}

static inline uint32_t tpp_assist_raw_ring_drain(tpp_assist_raw_ring_t *ring,
                                                 tpp_assist_heatmap_frame_t *out_frames,
                                                 uint32_t max_frames,
                                                 uint32_t *dropped_out,
                                                 bool *more_remaining_out) {
    if (dropped_out) *dropped_out = 0U;
    if (more_remaining_out) *more_remaining_out = false;
    if (!ring || !out_frames || max_frames == 0U || !ring->frames) {
        return 0U;
    }

    uint32_t take = (ring->count < max_frames) ? ring->count : max_frames;
    for (uint32_t i = 0U; i < take; i++) {
        out_frames[i] = ring->frames[(ring->head + i) % TPP_ASSIST_RAW_RING_CAPACITY];
    }
    ring->head = (ring->head + take) % TPP_ASSIST_RAW_RING_CAPACITY;
    ring->count -= take;
    if (dropped_out) {
        *dropped_out = ring->dropped;
    }
    ring->dropped = 0U;
    if (more_remaining_out) {
        *more_remaining_out = (ring->count > 0U);
    }
    return take;
}

#ifdef __cplusplus
}
#endif

#endif /* TPP_HARDWARE_ASSIST_RAW_RING_H */
