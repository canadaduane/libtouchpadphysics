#include "touchpadphysics-assist.h"
#include "assist_internal.h"

#include <string.h>

#define TPP_ASSIST_DEFAULT_MARGIN_NS           12000000ULL
#define TPP_ASSIST_DEFAULT_BACKOFF_BASE_NS    500000000ULL
#define TPP_ASSIST_DEFAULT_BACKOFF_MAX_NS    5000000000ULL
#define TPP_ASSIST_DEFAULT_REPROBE_NS        5000000000ULL
#define TPP_ASSIST_DEFAULT_ERROR_THRESHOLD            3U
#define TPP_ASSIST_MIN_SAMPLES_FOR_FLOOR              3U
#define TPP_ASSIST_MIN_SAMPLES_FOR_OUTLIER_DROP       4U

static uint64_t add_ns_sat(uint64_t base_ns, uint64_t delta_ns) {
    return (base_ns <= UINT64_MAX - delta_ns) ? (base_ns + delta_ns) : UINT64_MAX;
}

static bool timing_in_backoff(const tpp_assist_timing_t *timing) {
    return timing->params.error_backoff_threshold > 0U &&
           timing->consecutive_errors >= timing->params.error_backoff_threshold;
}

bool tpp_assist_timing_in_backoff(const tpp_assist_timing_t *timing) {
    return timing != NULL && timing_in_backoff(timing);
}

static uint32_t timing_sample_count(const tpp_assist_timing_t *timing) {
    return (timing->sample_count <= TPP_ASSIST_TIMING_WINDOW)
        ? timing->sample_count : TPP_ASSIST_TIMING_WINDOW;
}

void tpp_assist_timing_params_default(tpp_assist_timing_params_t *params) {
    if (!params) return;
    memset(params, 0, sizeof(*params));
    params->initial_estimate_ns = 0ULL;
    params->budget_margin_ns = TPP_ASSIST_DEFAULT_MARGIN_NS;
    params->backoff_base_ns = TPP_ASSIST_DEFAULT_BACKOFF_BASE_NS;
    params->backoff_max_ns = TPP_ASSIST_DEFAULT_BACKOFF_MAX_NS;
    params->reprobe_interval_ns = TPP_ASSIST_DEFAULT_REPROBE_NS;
    params->error_backoff_threshold = TPP_ASSIST_DEFAULT_ERROR_THRESHOLD;
}

bool tpp_assist_timing_params_validate(const tpp_assist_timing_params_t *params) {
    if (!params) return false;
    if (params->error_backoff_threshold > 0U) {
        if (params->backoff_base_ns == 0ULL || params->backoff_max_ns < params->backoff_base_ns) {
            return false;
        }
    }
    return true;
}

void tpp_assist_timing_init(tpp_assist_timing_t *timing,
                            const tpp_assist_timing_params_t *params,
                            uint64_t driver_default_estimate_ns) {
    if (!timing) return;
    memset(timing, 0, sizeof(*timing));
    if (params && tpp_assist_timing_params_validate(params)) {
        timing->params = *params;
    } else {
        tpp_assist_timing_params_default(&timing->params);
    }
    if (timing->params.initial_estimate_ns == 0ULL) {
        timing->params.initial_estimate_ns = driver_default_estimate_ns;
    }
}

void tpp_assist_timing_observe_ok(tpp_assist_timing_t *timing,
                                  uint64_t now_ns,
                                  uint64_t duration_ns) {
    if (!timing) return;
    uint32_t head = timing->sample_head % TPP_ASSIST_TIMING_WINDOW;
    timing->samples_ns[head] = duration_ns;
    timing->sample_head = (head + 1U) % TPP_ASSIST_TIMING_WINDOW;
    if (timing->sample_count < TPP_ASSIST_TIMING_WINDOW) {
        timing->sample_count++;
    } else {
        timing->sample_count = TPP_ASSIST_TIMING_WINDOW;
    }
    timing->consecutive_errors = 0U;
    timing->backoff_until_ns = 0ULL;
    timing->last_attempt_ns = now_ns;
    timing->has_attempt = true;
}

void tpp_assist_timing_observe_err(tpp_assist_timing_t *timing, uint64_t now_ns) {
    if (!timing) return;
    if (timing->consecutive_errors < UINT32_MAX) {
        timing->consecutive_errors++;
    }
    timing->last_attempt_ns = now_ns;
    timing->has_attempt = true;

    if (!timing_in_backoff(timing)) return;

    uint32_t shift = timing->consecutive_errors - timing->params.error_backoff_threshold;
    if (shift > 63U) shift = 63U;
    uint64_t max_ns = timing->params.backoff_max_ns;
    uint64_t delay = timing->params.backoff_base_ns;
    if (delay >= max_ns) {
        delay = max_ns;
    } else {
        for (uint32_t i = 0; i < shift; i++) {
            if (delay > max_ns - delay) {
                delay = max_ns;
                break;
            }
            delay *= 2ULL;
        }
    }
    timing->backoff_until_ns = add_ns_sat(now_ns, delay);
}

uint64_t tpp_assist_timing_observed_tail_ns(const tpp_assist_timing_t *timing) {
    if (!timing) return 0ULL;
    if (timing_in_backoff(timing)) return 0ULL;
    uint32_t count = timing_sample_count(timing);
    if (count == 0U) {
        return timing->params.initial_estimate_ns;
    }

    uint64_t largest = 0ULL;
    uint64_t second = 0ULL;
    for (uint32_t i = 0; i < count; i++) {
        uint64_t v = timing->samples_ns[i];
        if (v >= largest) {
            second = largest;
            largest = v;
        } else if (v > second) {
            second = v;
        }
    }

    /* Once >= 4 samples exist, return the 2nd-largest (95th percentile at N=20) so a single
     * freak bus stall does not poison subsequent tap budgets.
     */
    if (count >= TPP_ASSIST_MIN_SAMPLES_FOR_OUTLIER_DROP) {
        return second;
    }
    return largest;
}

uint64_t tpp_assist_timing_observed_min_ns(const tpp_assist_timing_t *timing) {
    if (!timing) return 0ULL;
    uint32_t count = timing_sample_count(timing);
    if (count < TPP_ASSIST_MIN_SAMPLES_FOR_FLOOR) {
        return 0ULL;
    }
    uint64_t floor_ns = timing->samples_ns[0];
    for (uint32_t i = 1; i < count; i++) {
        if (timing->samples_ns[i] < floor_ns) {
            floor_ns = timing->samples_ns[i];
        }
    }
    return floor_ns;
}

bool tpp_assist_timing_plan_launch(const tpp_assist_timing_t *timing,
                                   uint64_t now_ns,
                                   uint64_t deadline_ns,
                                   bool *is_reprobe_out,
                                   uint64_t *reprobe_elapsed_ns_out) {
    if (is_reprobe_out) *is_reprobe_out = false;
    if (reprobe_elapsed_ns_out) *reprobe_elapsed_ns_out = 0ULL;
    if (!timing) return false;
    if (deadline_ns <= now_ns) return false;
    if (timing_in_backoff(timing) && now_ns < timing->backoff_until_ns) {
        return false;
    }

    uint64_t remaining = deadline_ns - now_ns;
    uint64_t min_ns = tpp_assist_timing_observed_min_ns(timing);
    if (remaining >= min_ns) {
        return true;
    }

    /* Periodic re-probe escape: never lock out measurement permanently after a transient slow bus. */
    if (timing->params.reprobe_interval_ns > 0ULL &&
        (!timing->has_attempt ||
         (now_ns >= timing->last_attempt_ns &&
          (now_ns - timing->last_attempt_ns) >= timing->params.reprobe_interval_ns))) {
        if (is_reprobe_out) *is_reprobe_out = true;
        if (reprobe_elapsed_ns_out) {
            *reprobe_elapsed_ns_out =
                (timing->has_attempt && now_ns >= timing->last_attempt_ns)
                    ? (now_ns - timing->last_attempt_ns) : 0ULL;
        }
        return true;
    }
    return false;
}

bool tpp_assist_timing_should_launch(const tpp_assist_timing_t *timing,
                                     uint64_t now_ns,
                                     uint64_t deadline_ns) {
    return tpp_assist_timing_plan_launch(timing, now_ns, deadline_ns, NULL, NULL);
}

void tpp_assist_timing_reset(tpp_assist_timing_t *timing) {
    if (!timing) return;
    timing->consecutive_errors = 0U;
    timing->backoff_until_ns = 0ULL;
}
