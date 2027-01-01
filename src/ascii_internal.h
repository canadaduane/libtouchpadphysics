#ifndef TPP_ASCII_INTERNAL_H
#define TPP_ASCII_INTERNAL_H

#include <stdbool.h>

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

#endif /* TPP_ASCII_INTERNAL_H */
