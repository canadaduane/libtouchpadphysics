#include "touchpadphysics-log.h"

const char *tpp_log_level_name(uint32_t level) {
    switch (level) {
    case TPP_LOG_OFF:   return "OFF";
    case TPP_LOG_ERROR: return "ERROR";
    case TPP_LOG_WARN:  return "WARN";
    case TPP_LOG_INFO:  return "INFO";
    case TPP_LOG_DEBUG: return "DEBUG";
    case TPP_LOG_TRACE: return "TRACE";
    default:            return "UNKNOWN";
    }
}

const char *tpp_log_subsystem_name(uint32_t subsystem) {
    switch (subsystem) {
    case TPP_LOG_SUBSYS_ENGINE:   return "engine";
    case TPP_LOG_SUBSYS_CONTACTS: return "contacts";
    case TPP_LOG_SUBSYS_SCROLL:   return "scroll";
    case TPP_LOG_SUBSYS_TAP:      return "tap";
    case TPP_LOG_SUBSYS_GESTURE:  return "gesture";
    case TPP_LOG_SUBSYS_ASSIST:   return "assist";
    default:                      return "unknown";
    }
}

const char *tpp_log_kind_name(uint32_t kind) {
    switch (kind) {
    case TPP_LOG_CONFIG_REJECTED:          return "config_rejected";
    case TPP_LOG_EVENT_BATCH_OVERFLOW:     return "event_batch_overflow";
    case TPP_LOG_TELEMETRY_WINDOW_CHANGED: return "telemetry_window_changed";
    case TPP_LOG_ENGINE_RESET:             return "engine_reset";
    case TPP_LOG_PALM_LOCKED:              return "palm_locked";
    case TPP_LOG_THUMB_SUPPRESSED:         return "thumb_suppressed";
    case TPP_LOG_PAIR_SPAN_DROPPED:        return "pair_span_dropped";
    case TPP_LOG_TELEMETRY_CLEARED:        return "telemetry_cleared";
    case TPP_LOG_CONTACT_PROMOTED:         return "contact_promoted";
    case TPP_LOG_TAP_CANCELLED:            return "tap_cancelled";
    case TPP_LOG_TAP_VERIFY_WAIT:          return "tap_verify_wait";
    case TPP_LOG_TAP_COMMITTED:            return "tap_committed";
    case TPP_LOG_DWT_SUPPRESSED:           return "dwt_suppressed";
    case TPP_LOG_MODE_CHANGED:             return "mode_changed";
    case TPP_LOG_SCROLL_MOMENTUM_LAUNCH:   return "scroll_momentum_launch";
    case TPP_LOG_SCROLL_MOMENTUM_CANCEL:   return "scroll_momentum_cancel";
    case TPP_LOG_PINCH_CLASSIFIED:         return "pinch_classified";
    case TPP_LOG_MULTIFINGER_DRAG_STATE:   return "multifinger_drag_state";
    case TPP_LOG_ASSIST_PROBE_FAIL:        return "assist_probe_fail";
    case TPP_LOG_ASSIST_READ_OK:           return "assist_read_ok";
    case TPP_LOG_ASSIST_READ_ERR:          return "assist_read_err";
    case TPP_LOG_ASSIST_BACKOFF_CHANGED:   return "assist_backoff_changed";
    case TPP_LOG_ASSIST_REPROBE:           return "assist_reprobe";
    default:                               return "unknown";
    }
}

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(TPP_LOG_SUBSYS_COUNT == 6U, "update filter subsystem table if count changes");
_Static_assert(TPP_LOG_SUBSYS_ENGINE == (1U << 0), "engine bit index");
_Static_assert(TPP_LOG_SUBSYS_CONTACTS == (1U << 1), "contacts bit index");
_Static_assert(TPP_LOG_SUBSYS_SCROLL == (1U << 2), "scroll bit index");
_Static_assert(TPP_LOG_SUBSYS_TAP == (1U << 3), "tap bit index");
_Static_assert(TPP_LOG_SUBSYS_GESTURE == (1U << 4), "gesture bit index");
_Static_assert(TPP_LOG_SUBSYS_ASSIST == (1U << 5), "assist bit index");
_Static_assert(TPP_LOG_SUBSYS_ALL == ((1U << TPP_LOG_SUBSYS_COUNT) - 1U),
               "TPP_LOG_SUBSYS_ALL must cover exactly 0..TPP_LOG_SUBSYS_COUNT-1");
#endif

static bool ascii_is_space(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

static unsigned char ascii_tolower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + ('a' - 'A')) : c;
}

static void trim_slice(const char **start, const char **end) {
    const char *s = *start;
    const char *e = *end;
    while (s < e && ascii_is_space((unsigned char)*s)) s++;
    while (e > s && ascii_is_space((unsigned char)e[-1])) e--;
    *start = s;
    *end = e;
}

static bool slice_eq_ci(const char *start, const char *end, const char *lit) {
    const char *p = start;
    while (p < end && *lit != '\0') {
        if (ascii_tolower((unsigned char)*p) != ascii_tolower((unsigned char)*lit)) {
            return false;
        }
        p++;
        lit++;
    }
    return p == end && *lit == '\0';
}

static bool parse_level_slice(const char *start, const char *end, uint8_t *out_level) {
    trim_slice(&start, &end);
    if (start >= end) return false;
    if (slice_eq_ci(start, end, "off") || slice_eq_ci(start, end, "none") ||
        slice_eq_ci(start, end, "0")) {
        *out_level = (uint8_t)TPP_LOG_OFF;
        return true;
    }
    if (slice_eq_ci(start, end, "error")) {
        *out_level = (uint8_t)TPP_LOG_ERROR;
        return true;
    }
    if (slice_eq_ci(start, end, "warn") || slice_eq_ci(start, end, "warning")) {
        *out_level = (uint8_t)TPP_LOG_WARN;
        return true;
    }
    if (slice_eq_ci(start, end, "info")) {
        *out_level = (uint8_t)TPP_LOG_INFO;
        return true;
    }
    if (slice_eq_ci(start, end, "debug")) {
        *out_level = (uint8_t)TPP_LOG_DEBUG;
        return true;
    }
    if (slice_eq_ci(start, end, "trace")) {
        *out_level = (uint8_t)TPP_LOG_TRACE;
        return true;
    }
    return false;
}

static int parse_subsystem_index(const char *start, const char *end) {
    static const char *const k_names[TPP_LOG_SUBSYS_COUNT] = {
        "engine", "contacts", "scroll", "tap", "gesture", "assist",
    };
    trim_slice(&start, &end);
    for (unsigned int i = 0U; i < TPP_LOG_SUBSYS_COUNT; i++) {
        if (slice_eq_ci(start, end, k_names[i])) {
            return (int)i;
        }
    }
    return -1;
}

static int subsystem_bit_index(uint32_t subsystem) {
    switch (subsystem) {
    case TPP_LOG_SUBSYS_ENGINE:   return 0;
    case TPP_LOG_SUBSYS_CONTACTS: return 1;
    case TPP_LOG_SUBSYS_SCROLL:   return 2;
    case TPP_LOG_SUBSYS_TAP:      return 3;
    case TPP_LOG_SUBSYS_GESTURE:  return 4;
    case TPP_LOG_SUBSYS_ASSIST:   return 5;
    default:                      return -1;
    }
}

static uint8_t clamp_log_level(uint32_t level) {
    return (level <= (uint32_t)TPP_LOG_TRACE) ? (uint8_t)level : (uint8_t)TPP_LOG_OFF;
}

void tpp_log_filter_uniform(uint32_t level, tpp_log_filter_t *out) {
    if (!out) return;
    uint8_t clamped = clamp_log_level(level);
    for (unsigned int i = 0U; i < TPP_LOG_SUBSYS_COUNT; i++) {
        out->levels[i] = clamped;
    }
    out->reserved[0] = 0U;
    out->reserved[1] = 0U;
}

void tpp_log_filter_default(tpp_log_filter_t *out) {
    tpp_log_filter_uniform((uint32_t)TPP_LOG_WARN, out);
}

void tpp_log_filter_parse(const char *spec, tpp_log_filter_t *out) {
    if (!out) return;
    if (!spec) {
        tpp_log_filter_default(out);
        return;
    }

    const char *end = spec;
    while (*end != '\0') end++;
    const char *start = spec;
    trim_slice(&start, &end);
    if (start >= end) {
        tpp_log_filter_default(out);
        return;
    }

    uint8_t single_level = (uint8_t)TPP_LOG_OFF;
    if (parse_level_slice(start, end, &single_level)) {
        tpp_log_filter_uniform((uint32_t)single_level, out);
        return;
    }

    uint8_t base = (uint8_t)TPP_LOG_OFF;
    bool has_override[TPP_LOG_SUBSYS_COUNT] = {false, false, false, false, false, false};
    uint8_t overrides[TPP_LOG_SUBSYS_COUNT] = {0, 0, 0, 0, 0, 0};
    bool any_valid = false;

    const char *p = start;
    while (p < end) {
        const char *tok_start = p;
        while (p < end && *p != ',') p++;
        const char *tok_end = p;
        if (p < end && *p == ',') p++;

        trim_slice(&tok_start, &tok_end);
        if (tok_start >= tok_end) continue;

        const char *eq = NULL;
        for (const char *q = tok_start; q < tok_end; q++) {
            if (*q == '=') {
                eq = q;
                break;
            }
        }

        if (eq) {
            uint8_t lvl = (uint8_t)TPP_LOG_OFF;
            if (!parse_level_slice(eq + 1, tok_end, &lvl)) continue;
            const char *key_start = tok_start;
            const char *key_end = eq;
            trim_slice(&key_start, &key_end);
            if (slice_eq_ci(key_start, key_end, "all") ||
                slice_eq_ci(key_start, key_end, "*")) {
                base = lvl;
                any_valid = true;
            } else {
                int idx = parse_subsystem_index(key_start, key_end);
                if (idx >= 0) {
                    has_override[idx] = true;
                    overrides[idx] = lvl;
                    any_valid = true;
                }
            }
        } else {
            uint8_t lvl = (uint8_t)TPP_LOG_OFF;
            if (parse_level_slice(tok_start, tok_end, &lvl)) {
                base = lvl;
                any_valid = true;
            }
        }
    }

    if (!any_valid) {
        tpp_log_filter_default(out);
        return;
    }

    for (unsigned int i = 0U; i < TPP_LOG_SUBSYS_COUNT; i++) {
        out->levels[i] = has_override[i] ? overrides[i] : base;
    }
    out->reserved[0] = 0U;
    out->reserved[1] = 0U;
}

uint32_t tpp_log_filter_level_for(const tpp_log_filter_t *filter, uint32_t subsystem) {
    if (!filter) return (uint32_t)TPP_LOG_OFF;
    int idx = subsystem_bit_index(subsystem);
    if (idx < 0) return (uint32_t)TPP_LOG_OFF;
    return (uint32_t)clamp_log_level((uint32_t)filter->levels[idx]);
}

void tpp_log_filter_effective(const tpp_log_filter_t *filter,
                              uint32_t min_level,
                              uint32_t *out_level,
                              uint32_t *out_subsys_mask) {
    uint32_t max_level = (uint32_t)TPP_LOG_OFF;
    uint32_t mask = 0U;

    if (filter) {
        for (unsigned int i = 0U; i < TPP_LOG_SUBSYS_COUNT; i++) {
            uint32_t lvl = (uint32_t)clamp_log_level((uint32_t)filter->levels[i]);
            if (lvl != (uint32_t)TPP_LOG_OFF) {
                if (lvl > max_level) {
                    max_level = lvl;
                }
                mask |= (1U << i);
            }
        }
    }

    uint32_t floor_level = (uint32_t)clamp_log_level(min_level);
    if (floor_level != (uint32_t)TPP_LOG_OFF) {
        if (floor_level > max_level) {
            max_level = floor_level;
        }
        mask = TPP_LOG_SUBSYS_ALL;
    }

    if (out_level) *out_level = max_level;
    if (out_subsys_mask) *out_subsys_mask = mask;
}

bool tpp_log_filter_allows(const tpp_log_filter_t *filter,
                           uint32_t level,
                           uint32_t subsystem) {
    if (!filter || level == (uint32_t)TPP_LOG_OFF || level > (uint32_t)TPP_LOG_TRACE) {
        return false;
    }
    return level <= tpp_log_filter_level_for(filter, subsystem);
}
