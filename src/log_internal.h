#ifndef TPP_LOG_INTERNAL_H
#define TPP_LOG_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "touchpadphysics-log.h"

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(TPP_LOG_RING_CAPACITY > 0U, "TPP_LOG_RING_CAPACITY must be positive");
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tpp_log_ring {
    uint32_t level;
    uint32_t subsystem_mask;
    uint32_t head;
    uint32_t count;
    uint32_t dropped;
    tpp_log_record_t records[TPP_LOG_RING_CAPACITY];
} tpp_log_ring_t;

static inline void tpp_log_ring_init(tpp_log_ring_t *ring) {
    if (!ring) return;
    memset(ring, 0, sizeof(*ring));
    ring->level = TPP_LOG_OFF;
    ring->subsystem_mask = TPP_LOG_SUBSYS_ALL;
}

static inline void tpp_log_ring_set_filter(tpp_log_ring_t *ring,
                                           uint32_t level,
                                           uint32_t subsystem_mask) {
    if (!ring) return;
    ring->level = (level <= TPP_LOG_TRACE) ? level : TPP_LOG_OFF;
    ring->subsystem_mask = subsystem_mask & TPP_LOG_SUBSYS_ALL;
}

static inline bool tpp_log_ring_enabled(const tpp_log_ring_t *ring,
                                        uint32_t level,
                                        uint32_t subsystem) {
    return ring != NULL &&
           level != TPP_LOG_OFF &&
           level <= ring->level &&
           (ring->subsystem_mask & subsystem) != 0U;
}

static inline bool tpp_log_ring_push(tpp_log_ring_t *ring,
                                     const tpp_log_record_t *rec) {
    if (!rec || !tpp_log_ring_enabled(ring, rec->level, rec->subsystem)) {
        return false;
    }
    if (ring->count == TPP_LOG_RING_CAPACITY) {
        ring->records[ring->head] = *rec;
        ring->head = (ring->head + 1U) % TPP_LOG_RING_CAPACITY;
        if (ring->dropped < UINT32_MAX) {
            ring->dropped++;
        }
    } else {
        uint32_t tail = (ring->head + ring->count) % TPP_LOG_RING_CAPACITY;
        ring->records[tail] = *rec;
        ring->count++;
    }
    return true;
}

static inline bool tpp_log_ring_has_pending(const tpp_log_ring_t *ring) {
    return ring != NULL && ring->count > 0U;
}

static inline uint32_t tpp_log_ring_drain(tpp_log_ring_t *ring,
                                          tpp_log_record_t *out_records,
                                          uint32_t max_records,
                                          uint32_t *dropped_out) {
    if (dropped_out) *dropped_out = 0U;
    if (!ring || !out_records || max_records == 0U) {
        return 0U;
    }

    uint32_t take = (ring->count < max_records) ? ring->count : max_records;
    for (uint32_t i = 0U; i < take; i++) {
        out_records[i] = ring->records[(ring->head + i) % TPP_LOG_RING_CAPACITY];
    }
    ring->head = (ring->head + take) % TPP_LOG_RING_CAPACITY;
    ring->count -= take;
    if (dropped_out) {
        *dropped_out = ring->dropped;
    }
    ring->dropped = 0U;
    return take;
}

static inline tpp_log_record_t tpp_log_make_record(uint64_t t_ns,
                                                   uint32_t level,
                                                   uint32_t subsystem,
                                                   uint32_t kind,
                                                   int32_t contact_id) {
    tpp_log_record_t rec;
    memset(&rec, 0, sizeof(rec));
    rec.t_ns = t_ns;
    rec.level = level;
    rec.subsystem = subsystem;
    rec.kind = kind;
    rec.contact_id = contact_id;
    return rec;
}

#ifdef __cplusplus
}
#endif

#endif /* TPP_LOG_INTERNAL_H */
