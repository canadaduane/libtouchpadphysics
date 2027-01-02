#ifndef TPP_COMPAT_INTERNAL_H
#define TPP_COMPAT_INTERNAL_H

#include "touchpadphysics-compat.h"
#include "ascii_internal.h"

#include <stddef.h>
#include <stdint.h>

#define TPP_COMPAT_PATTERN_MAX      128U
#define TPP_COMPAT_MAX_PROFILES     128U
#define TPP_COMPAT_MAX_RULES        512U

typedef struct {
    char name[TPP_COMPAT_PROFILE_NAME_MAX];
    tpp_compat_policy_t policy;
    uint32_t tier;
    uint32_t order;
} tpp_compat_profile_entry_t;

typedef struct {
    uint32_t protocol;
    uint32_t tier;
    uint32_t order;
    bool has_app_id;
    bool app_id_is_glob;
    bool has_wm_instance;
    bool wm_instance_is_glob;
    char app_id[TPP_COMPAT_PATTERN_MAX];
    char wm_instance[TPP_COMPAT_PATTERN_MAX];
    char profile_name[TPP_COMPAT_PROFILE_NAME_MAX];
    tpp_compat_policy_t policy;
} tpp_compat_rule_entry_t;

struct tpp_compat_table {
    tpp_compat_profile_entry_t *profiles;
    size_t profile_count;
    size_t profile_cap;

    tpp_compat_rule_entry_t *rules;
    size_t rule_count;
    size_t rule_cap;

    uint32_t next_order;
};

static inline size_t tpp_compat_cstr_len(const char *s) {
    if (!s) return 0U;
    size_t n = 0U;
    while (s[n] != '\0') n++;
    return n;
}

static inline bool tpp_compat_cstr_eq_ci(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a != '\0' && *b != '\0') {
        if (tpp_ascii_tolower((unsigned char)*a) != tpp_ascii_tolower((unsigned char)*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static inline bool tpp_compat_copy_slice(char *dst,
                                         size_t dst_cap,
                                         const char *start,
                                         const char *end) {
    if (!dst || dst_cap == 0U || !start || !end || end < start) return false;
    size_t len = (size_t)(end - start);
    if (len >= dst_cap) return false;
    for (size_t i = 0U; i < len; i++) {
        dst[i] = start[i];
    }
    dst[len] = '\0';
    return true;
}

static inline void tpp_compat_copy_cstr_trunc(char *dst, size_t dst_cap, const char *src) {
    if (!dst || dst_cap == 0U) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0U;
    while (i + 1U < dst_cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static inline bool tpp_compat_slice_has_glob(const char *start, const char *end) {
    for (const char *p = start; p < end; p++) {
        if (*p == '*') return true;
    }
    return false;
}

bool tpp_compat_table_add_profile(tpp_compat_table_t *table,
                                  uint32_t tier,
                                  const char *name_start,
                                  const char *name_end,
                                  const tpp_compat_policy_t *policy);

bool tpp_compat_table_add_rule(tpp_compat_table_t *table,
                               const tpp_compat_rule_entry_t *rule);

bool tpp_compat_table_find_profile_slice(const tpp_compat_table_t *table,
                                         const char *name_start,
                                         const char *name_end,
                                         tpp_compat_policy_t *policy_out,
                                         char name_out[TPP_COMPAT_PROFILE_NAME_MAX]);

bool tpp_compat_builtin_profile_policy(const char *name, tpp_compat_policy_t *policy_out);

bool tpp_compat_populate_builtins(tpp_compat_table_t *table);

#endif /* TPP_COMPAT_INTERNAL_H */
