#ifndef TPP_LAZY_RING_INTERNAL_H
#define TPP_LAZY_RING_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Shared header-only lazy ring buffer generator for companion libraries (hardware/, linux/).
 * Allocates zero storage while disabled; overwrites oldest elements on overflow while counting
 * dropped entries (saturating at UINT32_MAX).
 */
#define TPP_DEFINE_LAZY_RING(prefix, elem_t, capacity_expr)                                     \
    typedef struct {                                                                             \
        bool enabled;                                                                            \
        uint32_t head;                                                                           \
        uint32_t count;                                                                          \
        uint32_t dropped;                                                                        \
        elem_t *frames;                                                                          \
    } prefix##_t;                                                                                \
                                                                                                 \
    static inline void prefix##_init(prefix##_t *ring) {                                         \
        if (!ring) return;                                                                       \
        memset(ring, 0, sizeof(*ring));                                                          \
    }                                                                                            \
                                                                                                 \
    static inline void prefix##_destroy(prefix##_t *ring) {                                      \
        if (!ring) return;                                                                       \
        free(ring->frames);                                                                      \
        memset(ring, 0, sizeof(*ring));                                                          \
    }                                                                                            \
                                                                                                 \
    static inline bool prefix##_set_enabled(prefix##_t *ring, bool enabled) {                    \
        if (!ring) return false;                                                                 \
        if (enabled) {                                                                           \
            if (!ring->frames) {                                                                 \
                ring->frames = (elem_t *)calloc((size_t)(capacity_expr), sizeof(elem_t));        \
                if (!ring->frames) {                                                             \
                    ring->enabled = false;                                                       \
                    return false;                                                                \
                }                                                                                \
                ring->head = 0U;                                                                 \
                ring->count = 0U;                                                                \
                ring->dropped = 0U;                                                              \
            }                                                                                    \
            ring->enabled = true;                                                                \
            return true;                                                                         \
        }                                                                                        \
                                                                                                 \
        ring->enabled = false;                                                                   \
        free(ring->frames);                                                                      \
        ring->frames = NULL;                                                                     \
        ring->head = 0U;                                                                         \
        ring->count = 0U;                                                                        \
        ring->dropped = 0U;                                                                      \
        return true;                                                                             \
    }                                                                                            \
                                                                                                 \
    static inline bool prefix##_push(prefix##_t *ring, const elem_t *frame) {                    \
        if (!ring || !frame || !ring->enabled || !ring->frames) {                                \
            return false;                                                                        \
        }                                                                                        \
        const uint32_t cap = (uint32_t)(capacity_expr);                                          \
        if (ring->count == cap) {                                                                \
            ring->frames[ring->head] = *frame;                                                   \
            ring->head = (ring->head + 1U) % cap;                                                \
            if (ring->dropped < UINT32_MAX) {                                                    \
                ring->dropped++;                                                                 \
            }                                                                                    \
        } else {                                                                                 \
            uint32_t tail = (ring->head + ring->count) % cap;                                    \
            ring->frames[tail] = *frame;                                                         \
            ring->count++;                                                                       \
        }                                                                                        \
        return true;                                                                             \
    }                                                                                            \
                                                                                                 \
    static inline uint32_t prefix##_drain(prefix##_t *ring,                                      \
                                          elem_t *out_frames,                                    \
                                          uint32_t max_frames,                                   \
                                          uint32_t *dropped_out,                                 \
                                          bool *more_remaining_out) {                            \
        if (dropped_out) *dropped_out = 0U;                                                      \
        if (more_remaining_out) *more_remaining_out = false;                                     \
        if (!ring || !out_frames || max_frames == 0U || !ring->frames) {                         \
            return 0U;                                                                           \
        }                                                                                        \
        const uint32_t cap = (uint32_t)(capacity_expr);                                          \
        uint32_t take = (ring->count < max_frames) ? ring->count : max_frames;                   \
        for (uint32_t i = 0U; i < take; i++) {                                                   \
            out_frames[i] = ring->frames[(ring->head + i) % cap];                                \
        }                                                                                        \
        ring->head = (ring->head + take) % cap;                                                  \
        ring->count -= take;                                                                     \
        if (dropped_out) {                                                                       \
            *dropped_out = ring->dropped;                                                        \
        }                                                                                        \
        ring->dropped = 0U;                                                                      \
        if (more_remaining_out) {                                                                \
            *more_remaining_out = (ring->count > 0U);                                            \
        }                                                                                        \
        return take;                                                                             \
    }

#endif /* TPP_LAZY_RING_INTERNAL_H */
