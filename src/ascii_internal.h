#ifndef TPP_ASCII_INTERNAL_H
#define TPP_ASCII_INTERNAL_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

static inline bool tpp_ascii_is_space(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

static inline unsigned char tpp_ascii_tolower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + ('a' - 'A')) : c;
}

static inline void tpp_trim_slice(const char **start, const char **end) {
    const char *s = *start;
    const char *e = *end;
    while (s < e && tpp_ascii_is_space((unsigned char)*s)) s++;
    while (e > s && tpp_ascii_is_space((unsigned char)e[-1])) e--;
    *start = s;
    *end = e;
}

static inline bool tpp_slice_eq_ci(const char *start, const char *end, const char *lit) {
    const char *p = start;
    while (p < end && *lit != '\0') {
        if (tpp_ascii_tolower((unsigned char)*p) != tpp_ascii_tolower((unsigned char)*lit)) {
            return false;
        }
        p++;
        lit++;
    }
    return p == end && *lit == '\0';
}

static inline bool tpp_parse_decimal_f64(const char *start, const char *end, double *out) {
    tpp_trim_slice(&start, &end);
    if (start >= end || !out) return false;

    const char *p = start;
    bool neg = false;
    if (*p == '-') {
        neg = true;
        p++;
    } else if (*p == '+') {
        p++;
    }
    if (p >= end) return false;

    bool has_digit = false;
    double value = 0.0;
    while (p < end && *p >= '0' && *p <= '9') {
        has_digit = true;
        value = value * 10.0 + (double)(*p - '0');
        if (!isfinite(value)) return false;
        p++;
    }

    if (p < end && *p == '.') {
        p++;
        double scale = 0.1;
        while (p < end && *p >= '0' && *p <= '9') {
            has_digit = true;
            value += (double)(*p - '0') * scale;
            scale *= 0.1;
            if (!isfinite(value)) return false;
            p++;
        }
    }

    if (!has_digit || p != end) return false;
    if (neg) value = -value;
    if (!isfinite(value)) return false;
    *out = value;
    return true;
}

static inline bool tpp_parse_bool_slice(const char *start, const char *end, bool *out) {
    tpp_trim_slice(&start, &end);
    if (!out) return false;
    if (tpp_slice_eq_ci(start, end, "1") || tpp_slice_eq_ci(start, end, "true") ||
        tpp_slice_eq_ci(start, end, "on") || tpp_slice_eq_ci(start, end, "yes")) {
        *out = true;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "0") || tpp_slice_eq_ci(start, end, "false") ||
        tpp_slice_eq_ci(start, end, "off") || tpp_slice_eq_ci(start, end, "no")) {
        *out = false;
        return true;
    }
    return false;
}

static inline bool tpp_parse_uint32_slice(const char *start, const char *end, uint32_t *out) {
    tpp_trim_slice(&start, &end);
    if (start >= end || !out) return false;

    uint64_t value = 0ULL;
    for (const char *p = start; p < end; p++) {
        if (*p < '0' || *p > '9') return false;
        value = value * 10ULL + (uint64_t)(*p - '0');
        if (value > (uint64_t)UINT32_MAX) return false;
    }
    *out = (uint32_t)value;
    return true;
}

#endif /* TPP_ASCII_INTERNAL_H */
