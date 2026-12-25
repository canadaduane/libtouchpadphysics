#ifndef TPP_RESAMPLER_INTERNAL_H
#define TPP_RESAMPLER_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_RESAMPLER_RING_CAP 32

typedef enum {
    TPP_SAMPLE_RAW = 0,
    TPP_SAMPLE_VSYNC
} tpp_sample_src_t;

typedef struct {
    tpp_sample_src_t src;
    uint64_t t_ns;
    uint64_t hw_t_ns;
    int n_contacts;
    tpp_contact_t contacts[TPP_MAX_CONTACTS];
} tpp_resampled_frame_t;

typedef struct {
    uint64_t seq;
    uint64_t t_ns;
    uint64_t hw_t_ns;
    int n_contacts;
    tpp_contact_t contacts[TPP_MAX_CONTACTS];
} tpp_resampler_slot_t;

typedef struct {
    uint64_t lookback_ns;
    uint64_t vsync_lead_ns;
    bool vsync_lead_init;

    tpp_resampler_slot_t ring[TPP_RESAMPLER_RING_CAP];
    uint64_t raw_seq;
    uint64_t fed_seq;
    uint64_t last_fed_hw_ns;
    bool has_fed_hw;
} tpp_resampler_t;

void tpp_resampler_init(tpp_resampler_t *resampler, uint64_t lookback_ns);

void tpp_resampler_push(tpp_resampler_t *resampler,
                        uint64_t t_ns,
                        uint64_t hw_t_ns,
                        const tpp_contact_t *contacts,
                        int n_contacts);

const tpp_resampler_slot_t *tpp_resampler_latest(const tpp_resampler_t *resampler);

void tpp_resampler_mark_all_fed(tpp_resampler_t *resampler);

bool tpp_resampler_has_unfed(const tpp_resampler_t *resampler);

uint64_t tpp_resampler_compute_sample_time(tpp_resampler_t *resampler,
                                           uint64_t vsync_ns,
                                           uint64_t now_ns,
                                           bool idle_now);

int tpp_resampler_sample(tpp_resampler_t *resampler,
                         uint64_t vsync_ns,
                         uint64_t now_ns,
                         bool idle_now,
                         tpp_resampled_frame_t *out,
                         int max_out,
                         uint64_t *t_sample_out);

#ifdef __cplusplus
}
#endif

#endif /* TPP_RESAMPLER_INTERNAL_H */
