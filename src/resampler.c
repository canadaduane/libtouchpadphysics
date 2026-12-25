#include "resampler_internal.h"

#include <math.h>
#include <string.h>

static bool frames_same_topology(const tpp_resampler_slot_t *a, const tpp_resampler_slot_t *b) {
    if (a->n_contacts != b->n_contacts) return false;
    if (a->n_contacts == 0) return true;
    for (int i = 0; i < a->n_contacts; i++) {
        bool found = false;
        for (int j = 0; j < b->n_contacts; j++) {
            if (a->contacts[i].id == b->contacts[j].id &&
                a->contacts[i].state == b->contacts[j].state) {
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

static const tpp_resampler_slot_t *ring_get(const tpp_resampler_t *r, uint64_t seq) {
    if (seq == 0 || seq > r->raw_seq) return NULL;
    if (r->raw_seq - seq >= TPP_RESAMPLER_RING_CAP) return NULL;
    return &r->ring[(seq - 1) % TPP_RESAMPLER_RING_CAP];
}

void tpp_resampler_init(tpp_resampler_t *r, uint64_t lookback_ns) {
    if (!r) return;
    memset(r, 0, sizeof(*r));
    r->lookback_ns = (lookback_ns > 0) ? lookback_ns : TPP_DEFAULT_LOOKBACK_NS;
}

void tpp_resampler_push(tpp_resampler_t *r,
                        uint64_t t_ns,
                        uint64_t hw_t_ns,
                        const tpp_contact_t *contacts,
                        int n_contacts) {
    if (!r) return;
    if (!contacts || n_contacts < 0) n_contacts = 0;
    if (n_contacts > TPP_MAX_CONTACTS) n_contacts = TPP_MAX_CONTACTS;

    r->raw_seq++;
    tpp_resampler_slot_t *slot = &r->ring[(r->raw_seq - 1) % TPP_RESAMPLER_RING_CAP];
    slot->seq = r->raw_seq;
    slot->t_ns = t_ns;
    slot->hw_t_ns = hw_t_ns;
    slot->n_contacts = n_contacts;
    if (n_contacts > 0) {
        memcpy(slot->contacts, contacts, (size_t)n_contacts * sizeof(tpp_contact_t));
    }
}

const tpp_resampler_slot_t *tpp_resampler_latest(const tpp_resampler_t *r) {
    if (!r || r->raw_seq == 0) return NULL;
    return ring_get(r, r->raw_seq);
}

void tpp_resampler_mark_all_fed(tpp_resampler_t *r) {
    if (!r) return;
    r->fed_seq = r->raw_seq;
    if (r->raw_seq > 0) {
        const tpp_resampler_slot_t *latest = ring_get(r, r->raw_seq);
        if (latest && latest->hw_t_ns > r->last_fed_hw_ns) {
            r->last_fed_hw_ns = latest->hw_t_ns;
        }
    }
}

bool tpp_resampler_has_unfed(const tpp_resampler_t *r) {
    return (r != NULL && r->fed_seq < r->raw_seq);
}

uint64_t tpp_resampler_compute_sample_time(tpp_resampler_t *r,
                                           uint64_t vsync_ns,
                                           uint64_t now_ns,
                                           bool idle_now) {
    if (!r) return vsync_ns;
    uint64_t cur_lead = (vsync_ns > now_ns) ? (vsync_ns - now_ns) : 0ULL;
    if (cur_lead > 25000000ULL) cur_lead = 25000000ULL;

    /* Track (vsync_ns - now_ns) only while idle so t_sample stays uniform mid-gesture. */
    if (!r->vsync_lead_init) {
        r->vsync_lead_ns = cur_lead;
        r->vsync_lead_init = true;
    } else if (idle_now) {
        if (cur_lead > r->vsync_lead_ns) {
            r->vsync_lead_ns = cur_lead;
        } else {
            r->vsync_lead_ns = (uint64_t)(0.95 * (double)r->vsync_lead_ns + 0.05 * (double)cur_lead);
        }
    }

    uint64_t total_back = r->vsync_lead_ns + r->lookback_ns;
    return (vsync_ns > total_back) ? (vsync_ns - total_back) : 0ULL;
}

int tpp_resampler_sample(tpp_resampler_t *r,
                         uint64_t vsync_ns,
                         uint64_t now_ns,
                         bool idle_now,
                         tpp_resampled_frame_t *out,
                         int max_out,
                         uint64_t *t_sample_out) {
    uint64_t t_sample = tpp_resampler_compute_sample_time(r, vsync_ns, now_ns, idle_now);
    if (t_sample_out) *t_sample_out = t_sample;
    if (!r || !out || max_out <= 0 || r->raw_seq == 0) return 0;

    uint64_t oldest = (r->raw_seq > TPP_RESAMPLER_RING_CAP) ? (r->raw_seq - TPP_RESAMPLER_RING_CAP + 1) : 1;
    if (r->fed_seq + 1 < oldest) {
        r->fed_seq = oldest - 1;
    }

    uint64_t a_seq = 0;
    for (uint64_t s = r->raw_seq; s >= oldest; s--) {
        const tpp_resampler_slot_t *rf = ring_get(r, s);
        if (rf && rf->t_ns <= t_sample) {
            a_seq = s;
            break;
        }
        if (s == oldest) break;
    }
    if (a_seq == 0) return 0;

    int n_out = 0;

    /* Emit unfed transition frames through a_seq verbatim so landings and lift-offs are preserved. */
    uint64_t next_s = r->fed_seq + 1;
    while (next_s <= a_seq) {
        const tpp_resampler_slot_t *cur = ring_get(r, next_s);
        const tpp_resampler_slot_t *nxt = ring_get(r, next_s + 1);
        bool can_interp_at_a = (next_s == a_seq && nxt != NULL &&
                                nxt->t_ns >= t_sample &&
                                nxt->t_ns > cur->t_ns &&
                                (nxt->t_ns - cur->t_ns) <= 25000000ULL &&
                                frames_same_topology(cur, nxt) &&
                                cur->n_contacts > 0);
        if (can_interp_at_a) {
            break;
        }
        const tpp_resampler_slot_t *prev = (next_s > oldest) ? ring_get(r, next_s - 1) : NULL;
        bool skip_interior = (next_s < a_seq && nxt != NULL &&
                              frames_same_topology(cur, nxt) &&
                              cur->n_contacts > 0 &&
                              prev != NULL &&
                              frames_same_topology(prev, cur));
        if (!skip_interior && cur->hw_t_ns > r->last_fed_hw_ns) {
            if (n_out < max_out) {
                tpp_resampled_frame_t *dst = &out[n_out++];
                dst->src = TPP_SAMPLE_RAW;
                dst->t_ns = cur->t_ns;
                dst->hw_t_ns = cur->hw_t_ns;
                dst->n_contacts = cur->n_contacts;
                if (cur->n_contacts > 0) {
                    memcpy(dst->contacts, cur->contacts, (size_t)cur->n_contacts * sizeof(tpp_contact_t));
                }
            }
            r->last_fed_hw_ns = cur->hw_t_ns;
        }
        r->fed_seq = next_s;
        next_s++;
    }

    const tpp_resampler_slot_t *a = ring_get(r, a_seq);
    const tpp_resampler_slot_t *b = ring_get(r, a_seq + 1);
    if (a && b && a->t_ns <= t_sample && b->t_ns >= t_sample &&
        b->t_ns > a->t_ns && (b->t_ns - a->t_ns) <= 25000000ULL &&
        frames_same_topology(a, b) && a->n_contacts > 0) {
        double f = (double)(t_sample - a->t_ns) / (double)(b->t_ns - a->t_ns);
        if (f < 0.0) f = 0.0;
        if (f > 1.0) f = 1.0;
        uint64_t hw_span = (b->hw_t_ns > a->hw_t_ns) ? (b->hw_t_ns - a->hw_t_ns) : 0ULL;
        uint64_t hw_q = a->hw_t_ns + (uint64_t)llround(f * (double)hw_span);
        if (hw_q > r->last_fed_hw_ns && n_out < max_out) {
            tpp_resampled_frame_t *dst = &out[n_out++];
            dst->src = TPP_SAMPLE_VSYNC;
            dst->t_ns = t_sample;
            dst->hw_t_ns = hw_q;
            dst->n_contacts = b->n_contacts;
            for (int i = 0; i < b->n_contacts; i++) {
                dst->contacts[i] = b->contacts[i];
                for (int j = 0; j < a->n_contacts; j++) {
                    if (a->contacts[j].id == b->contacts[i].id) {
                        dst->contacts[i].x_mm = a->contacts[j].x_mm + f * (b->contacts[i].x_mm - a->contacts[j].x_mm);
                        dst->contacts[i].y_mm = a->contacts[j].y_mm + f * (b->contacts[i].y_mm - a->contacts[j].y_mm);
                        dst->contacts[i].size = a->contacts[j].size + f * (b->contacts[i].size - a->contacts[j].size);
                        break;
                    }
                }
            }
            r->last_fed_hw_ns = hw_q;
        }
        r->fed_seq = a_seq;
    }

    return n_out;
}
