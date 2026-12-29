#include "resampler_internal.h"

#include <math.h>
#include <string.h>

#define TPP_RESAMPLER_MAX_LEAD_NS       25000000ULL
#define TPP_RESAMPLER_MAX_INTERP_GAP_NS 25000000ULL
#define TPP_RESAMPLER_LEAD_EMA_ALPHA    0.05
#define TPP_RESAMPLER_PI                3.14159265358979323846
#define TPP_RESAMPLER_HALF_PI           1.57079632679489661923

static double interp_orientation_mod_pi(double a, double b, double alpha) {
    double delta = b - a;
    while (delta > TPP_RESAMPLER_HALF_PI) delta -= TPP_RESAMPLER_PI;
    while (delta <= -TPP_RESAMPLER_HALF_PI) delta += TPP_RESAMPLER_PI;
    double res = a + alpha * delta;
    while (res > TPP_RESAMPLER_HALF_PI) res -= TPP_RESAMPLER_PI;
    while (res <= -TPP_RESAMPLER_HALF_PI) res += TPP_RESAMPLER_PI;
    return res;
}

static bool frames_same_topology(const tpp_resampler_slot_t *frame_before,
                                 const tpp_resampler_slot_t *frame_after) {
    if (frame_before->n_contacts != frame_after->n_contacts) return false;
    if (frame_before->n_contacts == 0) return true;
    for (int i = 0; i < frame_before->n_contacts; i++) {
        bool found = false;
        for (int j = 0; j < frame_after->n_contacts; j++) {
            if (frame_before->contacts[i].id == frame_after->contacts[j].id &&
                frame_before->contacts[i].state == frame_after->contacts[j].state) {
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

static bool can_interpolate_pair(const tpp_resampler_slot_t *frame_before,
                                 const tpp_resampler_slot_t *frame_after,
                                 uint64_t t_sample) {
    return frame_before != NULL &&
           frame_after != NULL &&
           frame_before->t_ns <= t_sample &&
           frame_after->t_ns >= t_sample &&
           frame_after->t_ns > frame_before->t_ns &&
           (frame_after->t_ns - frame_before->t_ns) <= TPP_RESAMPLER_MAX_INTERP_GAP_NS &&
           frames_same_topology(frame_before, frame_after) &&
           frame_before->n_contacts > 0;
}

static const tpp_resampler_slot_t *ring_get(const tpp_resampler_t *resampler, uint64_t seq) {
    if (seq == 0 || seq > resampler->raw_seq) return NULL;
    if (resampler->raw_seq - seq >= TPP_RESAMPLER_RING_CAP) return NULL;
    return &resampler->ring[(seq - 1) % TPP_RESAMPLER_RING_CAP];
}

void tpp_resampler_init(tpp_resampler_t *resampler, uint64_t lookback_ns) {
    if (!resampler) return;
    memset(resampler, 0, sizeof(*resampler));
    if (lookback_ns == 0) {
        resampler->lookback_ns = TPP_DEFAULT_LOOKBACK_NS;
    } else if (lookback_ns > TPP_MAX_LOOKBACK_NS) {
        resampler->lookback_ns = TPP_MAX_LOOKBACK_NS;
    } else {
        resampler->lookback_ns = lookback_ns;
    }
}

void tpp_resampler_push(tpp_resampler_t *resampler,
                        uint64_t t_ns,
                        uint64_t hw_t_ns,
                        const tpp_contact_t *contacts,
                        int n_contacts) {
    if (!resampler) return;
    if (!contacts || n_contacts < 0) n_contacts = 0;
    if (n_contacts > TPP_MAX_CONTACTS) n_contacts = TPP_MAX_CONTACTS;

    resampler->raw_seq++;
    tpp_resampler_slot_t *slot =
        &resampler->ring[(resampler->raw_seq - 1) % TPP_RESAMPLER_RING_CAP];
    slot->seq = resampler->raw_seq;
    slot->t_ns = t_ns;
    slot->hw_t_ns = hw_t_ns;
    slot->n_contacts = n_contacts;
    if (n_contacts > 0) {
        memcpy(slot->contacts, contacts, (size_t)n_contacts * sizeof(tpp_contact_t));
    }
}

const tpp_resampler_slot_t *tpp_resampler_latest(const tpp_resampler_t *resampler) {
    if (!resampler || resampler->raw_seq == 0) return NULL;
    return ring_get(resampler, resampler->raw_seq);
}

void tpp_resampler_mark_all_fed(tpp_resampler_t *resampler) {
    if (!resampler) return;
    resampler->fed_seq = resampler->raw_seq;
    if (resampler->raw_seq > 0) {
        const tpp_resampler_slot_t *latest = ring_get(resampler, resampler->raw_seq);
        if (latest && (!resampler->has_fed_hw || latest->hw_t_ns > resampler->last_fed_hw_ns)) {
            resampler->last_fed_hw_ns = latest->hw_t_ns;
            resampler->has_fed_hw = true;
        }
    }
}

bool tpp_resampler_has_unfed(const tpp_resampler_t *resampler) {
    return (resampler != NULL && resampler->fed_seq < resampler->raw_seq);
}

uint64_t tpp_resampler_compute_sample_time(tpp_resampler_t *resampler,
                                           uint64_t vsync_ns,
                                           uint64_t now_ns,
                                           bool idle_now) {
    if (!resampler) return vsync_ns;
    uint64_t cur_lead = (vsync_ns > now_ns) ? (vsync_ns - now_ns) : 0ULL;
    if (cur_lead > TPP_RESAMPLER_MAX_LEAD_NS) cur_lead = TPP_RESAMPLER_MAX_LEAD_NS;

    /* Track (vsync_ns - now_ns) only while idle so t_sample stays uniform mid-gesture. */
    if (!resampler->vsync_lead_init) {
        resampler->vsync_lead_ns = cur_lead;
        resampler->vsync_lead_init = true;
    } else if (idle_now) {
        if (cur_lead > resampler->vsync_lead_ns) {
            resampler->vsync_lead_ns = cur_lead;
        } else {
            double blended = (1.0 - TPP_RESAMPLER_LEAD_EMA_ALPHA) * (double)resampler->vsync_lead_ns +
                             TPP_RESAMPLER_LEAD_EMA_ALPHA * (double)cur_lead;
            resampler->vsync_lead_ns = (uint64_t)blended;
        }
    }

    uint64_t total_back = resampler->vsync_lead_ns + resampler->lookback_ns;
    return (vsync_ns > total_back) ? (vsync_ns - total_back) : 0ULL;
}

int tpp_resampler_sample(tpp_resampler_t *resampler,
                         uint64_t vsync_ns,
                         uint64_t now_ns,
                         bool idle_now,
                         tpp_resampled_frame_t *out,
                         int max_out,
                         uint64_t *t_sample_out) {
    uint64_t t_sample = tpp_resampler_compute_sample_time(resampler, vsync_ns, now_ns, idle_now);
    if (t_sample_out) *t_sample_out = t_sample;
    if (!resampler || !out || max_out <= 0 || resampler->raw_seq == 0) return 0;

    uint64_t oldest = (resampler->raw_seq > TPP_RESAMPLER_RING_CAP)
                          ? (resampler->raw_seq - TPP_RESAMPLER_RING_CAP + 1)
                          : 1;
    if (resampler->fed_seq + 1 < oldest) {
        resampler->fed_seq = oldest - 1;
    }

    uint64_t bracket_seq = 0;
    for (uint64_t seq = resampler->raw_seq; seq >= oldest; seq--) {
        const tpp_resampler_slot_t *slot = ring_get(resampler, seq);
        if (slot && slot->t_ns <= t_sample) {
            bracket_seq = seq;
            break;
        }
        if (seq == oldest) break;
    }
    if (bracket_seq == 0) return 0;

    int n_out = 0;

    /* Emit unfed transition frames through bracket_seq verbatim to preserve landings and lift-offs. */
    uint64_t seq = resampler->fed_seq + 1;
    while (seq <= bracket_seq) {
        const tpp_resampler_slot_t *cur_slot = ring_get(resampler, seq);
        const tpp_resampler_slot_t *next_slot = ring_get(resampler, seq + 1);
        if (seq == bracket_seq && can_interpolate_pair(cur_slot, next_slot, t_sample)) {
            break;
        }
        const tpp_resampler_slot_t *prev_slot = (seq > oldest) ? ring_get(resampler, seq - 1) : NULL;
        bool skip_interior = (seq < bracket_seq && next_slot != NULL &&
                              frames_same_topology(cur_slot, next_slot) &&
                              cur_slot->n_contacts > 0 &&
                              prev_slot != NULL &&
                              frames_same_topology(prev_slot, cur_slot));
        bool is_topology_change = (prev_slot == NULL) || !frames_same_topology(prev_slot, cur_slot);
        bool allow_emit = !resampler->has_fed_hw ||
                          (cur_slot->hw_t_ns > resampler->last_fed_hw_ns) ||
                          (is_topology_change && cur_slot->hw_t_ns == resampler->last_fed_hw_ns);
        if (!skip_interior && allow_emit) {
            if (n_out >= max_out) {
                return n_out;
            }
            tpp_resampled_frame_t *dst = &out[n_out++];
            dst->src = TPP_SAMPLE_RAW;
            dst->t_ns = cur_slot->t_ns;
            dst->hw_t_ns = cur_slot->hw_t_ns;
            dst->n_contacts = cur_slot->n_contacts;
            if (cur_slot->n_contacts > 0) {
                memcpy(dst->contacts, cur_slot->contacts,
                       (size_t)cur_slot->n_contacts * sizeof(tpp_contact_t));
            }
            resampler->last_fed_hw_ns = cur_slot->hw_t_ns;
            resampler->has_fed_hw = true;
        }
        resampler->fed_seq = seq;
        seq++;
    }

    const tpp_resampler_slot_t *frame_before = ring_get(resampler, bracket_seq);
    const tpp_resampler_slot_t *frame_after = ring_get(resampler, bracket_seq + 1);
    if (can_interpolate_pair(frame_before, frame_after, t_sample)) {
        double alpha = (double)(t_sample - frame_before->t_ns) /
                       (double)(frame_after->t_ns - frame_before->t_ns);
        if (alpha < 0.0) alpha = 0.0;
        if (alpha > 1.0) alpha = 1.0;
        uint64_t hw_span = (frame_after->hw_t_ns > frame_before->hw_t_ns)
                               ? (frame_after->hw_t_ns - frame_before->hw_t_ns)
                               : 0ULL;
        uint64_t interp_hw_ns = frame_before->hw_t_ns +
                                (uint64_t)llround(alpha * (double)hw_span);
        if (!resampler->has_fed_hw || interp_hw_ns > resampler->last_fed_hw_ns) {
            if (n_out >= max_out) {
                return n_out;
            }
            tpp_resampled_frame_t *dst = &out[n_out++];
            dst->src = TPP_SAMPLE_VSYNC;
            dst->t_ns = t_sample;
            dst->hw_t_ns = interp_hw_ns;
            dst->n_contacts = frame_after->n_contacts;
            for (int i = 0; i < frame_after->n_contacts; i++) {
                dst->contacts[i] = frame_after->contacts[i];
                for (int j = 0; j < frame_before->n_contacts; j++) {
                    if (frame_before->contacts[j].id == frame_after->contacts[i].id) {
                        const tpp_contact_t *cb = &frame_before->contacts[j];
                        const tpp_contact_t *ca = &frame_after->contacts[i];
                        uint32_t both_flags = cb->flags & ca->flags;
                        dst->contacts[i].x_mm = cb->x_mm + alpha * (ca->x_mm - cb->x_mm);
                        dst->contacts[i].y_mm = cb->y_mm + alpha * (ca->y_mm - cb->y_mm);
                        if ((both_flags & TPP_CONTACT_HAS_SIZE) != 0U) {
                            dst->contacts[i].size = cb->size + alpha * (ca->size - cb->size);
                        }
                        if ((both_flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) {
                            dst->contacts[i].major_mm =
                                cb->major_mm + alpha * (ca->major_mm - cb->major_mm);
                            dst->contacts[i].minor_mm =
                                cb->minor_mm + alpha * (ca->minor_mm - cb->minor_mm);
                        }
                        if ((both_flags & TPP_CONTACT_HAS_ORIENTATION) != 0U) {
                            dst->contacts[i].orientation_rad =
                                interp_orientation_mod_pi(cb->orientation_rad,
                                                          ca->orientation_rad, alpha);
                        }
                        if ((both_flags & TPP_CONTACT_HAS_PRESSURE) != 0U) {
                            dst->contacts[i].pressure =
                                cb->pressure + alpha * (ca->pressure - cb->pressure);
                        }
                        dst->contacts[i].flags |= (cb->flags & TPP_CONTACT_FW_PALM);
                        break;
                    }
                }
            }
            resampler->last_fed_hw_ns = interp_hw_ns;
            resampler->has_fed_hw = true;
        }
        resampler->fed_seq = bracket_seq;
    }

    return n_out;
}
