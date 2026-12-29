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
    uint64_t t_ns;
    uint64_t hw_t_ns;
    int n_contacts;
    tpp_contact_t contacts[TPP_MAX_CONTACTS];
} tpp_resampler_slot_t;

typedef struct {
    uint64_t lookback_ns;
    uint64_t vsync_lead_ns;
    uint64_t raw_seq;
    uint64_t fed_seq;
    uint64_t last_fed_hw_ns;
    bool vsync_lead_init;
    bool has_fed_hw;

    tpp_resampler_slot_t ring[TPP_RESAMPLER_RING_CAP];
} tpp_resampler_t;

/* Initialize (or reset) resampler; lookback_ns == 0 uses TPP_DEFAULT_LOOKBACK_NS, clamped to TPP_MAX_LOOKBACK_NS. */
void tpp_resampler_init(tpp_resampler_t *resampler, uint64_t lookback_ns);

void tpp_resampler_push(tpp_resampler_t *resampler,
                        uint64_t t_ns,
                        uint64_t hw_t_ns,
                        const tpp_contact_t *contacts,
                        int n_contacts);

const tpp_resampler_slot_t *tpp_resampler_latest(const tpp_resampler_t *resampler);

void tpp_resampler_mark_all_fed(tpp_resampler_t *resampler);

bool tpp_resampler_has_unfed(const tpp_resampler_t *resampler);

/* Update the idle VSync lead estimate and return the resulting lookback sample timestamp. */
uint64_t tpp_resampler_update_sample_time(tpp_resampler_t *resampler,
                                          uint64_t vsync_ns,
                                          uint64_t now_ns,
                                          bool idle_now);

/* Emit unfed topology transitions verbatim and interpolate steady motion at the lookback sample time.
 * Always writes *t_sample_out when non-NULL, even if 0 frames are emitted.
 */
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
