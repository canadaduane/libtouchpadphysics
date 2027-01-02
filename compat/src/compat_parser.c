#include "compat_internal.h"

#include <string.h>

typedef enum {
    PARSE_SEC_NONE    = 0,
    PARSE_SEC_PROFILE = 1,
    PARSE_SEC_MATCH   = 2
} parse_section_kind_t;

typedef struct {
    bool has_scale;
    double scale;
    bool has_scale_mode;
    uint32_t scale_mode;
    bool has_client_int_multiplier;
    uint32_t client_int_multiplier;
    bool has_stop_mode;
    uint32_t stop_mode;
} policy_patch_t;

typedef struct {
    parse_section_kind_t kind;
    uint32_t start_line;
    bool poisoned;

    /* For [profile <name>] */
    char profile_name[TPP_COMPAT_PROFILE_NAME_MAX];

    /* For [match] */
    bool has_protocol;
    uint32_t protocol;
    bool has_app_id;
    bool app_id_is_glob;
    char app_id[TPP_COMPAT_PATTERN_MAX];
    bool has_wm_instance;
    bool wm_instance_is_glob;
    char wm_instance[TPP_COMPAT_PATTERN_MAX];
    bool has_profile_ref;
    char profile_ref[TPP_COMPAT_PROFILE_NAME_MAX];

    policy_patch_t patch;
} section_builder_t;

static void record_parse_error(tpp_compat_parse_result_t *res, uint32_t line_no) {
    if (!res) return;
    if (res->line_number == 0U) {
        res->line_number = line_no;
    }
    res->rejected_lines++;
}

static bool parse_protocol_slice(const char *start, const char *end, uint32_t *out) {
    tpp_trim_slice(&start, &end);
    if (tpp_slice_eq_ci(start, end, "any") || tpp_slice_eq_ci(start, end, "*")) {
        *out = (uint32_t)TPP_COMPAT_PROTO_ANY;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "wayland")) {
        *out = (uint32_t)TPP_COMPAT_PROTO_WAYLAND;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "x11") || tpp_slice_eq_ci(start, end, "xwayland")) {
        *out = (uint32_t)TPP_COMPAT_PROTO_X11;
        return true;
    }
    return false;
}

static bool parse_scale_mode_slice(const char *start, const char *end, uint32_t *out) {
    tpp_trim_slice(&start, &end);
    if (tpp_slice_eq_ci(start, end, "continuous")) {
        *out = (uint32_t)TPP_COMPAT_SCALE_CONTINUOUS;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "quantized_int") ||
        tpp_slice_eq_ci(start, end, "quantized-int")) {
        *out = (uint32_t)TPP_COMPAT_SCALE_QUANTIZED_INT;
        return true;
    }
    return false;
}

static bool parse_stop_mode_slice(const char *start, const char *end, uint32_t *out) {
    tpp_trim_slice(&start, &end);
    if (tpp_slice_eq_ci(start, end, "normal")) {
        *out = (uint32_t)TPP_COMPAT_STOP_NORMAL;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "no_hold_cancel") ||
        tpp_slice_eq_ci(start, end, "no-hold-cancel")) {
        *out = (uint32_t)TPP_COMPAT_STOP_NO_HOLD_CANCEL;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "suppress")) {
        *out = (uint32_t)TPP_COMPAT_STOP_SUPPRESS;
        return true;
    }
    return false;
}

static void apply_patch_to_policy(tpp_compat_policy_t *policy, const policy_patch_t *patch) {
    if (patch->has_scale) {
        policy->scale = patch->scale;
    }
    if (patch->has_scale_mode) {
        policy->scale_mode = patch->scale_mode;
        if (patch->scale_mode == (uint32_t)TPP_COMPAT_SCALE_CONTINUOUS &&
            !patch->has_client_int_multiplier) {
            policy->client_int_multiplier = 0U;
        }
    }
    if (patch->has_client_int_multiplier) {
        policy->client_int_multiplier = patch->client_int_multiplier;
    }
    if (patch->has_stop_mode) {
        policy->stop_mode = patch->stop_mode;
    }
}

static bool parse_policy_key(policy_patch_t *patch,
                             const char *key_start,
                             const char *key_end,
                             const char *val_start,
                             const char *val_end) {
    if (tpp_slice_eq_ci(key_start, key_end, "scale")) {
        double parsed = 0.0;
        if (!tpp_parse_decimal_f64(val_start, val_end, &parsed)) return false;
        patch->has_scale = true;
        patch->scale = parsed;
        return true;
    }
    if (tpp_slice_eq_ci(key_start, key_end, "scale_mode")) {
        uint32_t mode = 0U;
        if (!parse_scale_mode_slice(val_start, val_end, &mode)) return false;
        patch->has_scale_mode = true;
        patch->scale_mode = mode;
        return true;
    }
    if (tpp_slice_eq_ci(key_start, key_end, "client_int_multiplier")) {
        uint32_t mult = 0U;
        if (!tpp_parse_uint32_slice(val_start, val_end, &mult)) return false;
        patch->has_client_int_multiplier = true;
        patch->client_int_multiplier = mult;
        return true;
    }
    if (tpp_slice_eq_ci(key_start, key_end, "stop_mode")) {
        uint32_t mode = 0U;
        if (!parse_stop_mode_slice(val_start, val_end, &mode)) return false;
        patch->has_stop_mode = true;
        patch->stop_mode = mode;
        return true;
    }
    return false;
}

static void flush_section(tpp_compat_table_t *table,
                          uint32_t tier,
                          section_builder_t *sec,
                          tpp_compat_parse_result_t *res) {
    if (sec->kind == PARSE_SEC_NONE) return;
    if (sec->poisoned) {
        memset(sec, 0, sizeof(*sec));
        return;
    }

    if (sec->kind == PARSE_SEC_PROFILE) {
        tpp_compat_policy_t policy = tpp_compat_policy_flat();
        apply_patch_to_policy(&policy, &sec->patch);
        size_t nlen = tpp_compat_cstr_len(sec->profile_name);
        if (!tpp_compat_policy_validate(&policy) ||
            !tpp_compat_table_add_profile(table,
                                          tier,
                                          sec->profile_name,
                                          sec->profile_name + nlen,
                                          &policy)) {
            record_parse_error(res, sec->start_line);
        }
    } else if (sec->kind == PARSE_SEC_MATCH) {
        /* Require at least one selector (protocol, app_id, or wm_instance) and a policy or profile. */
        bool has_selector = sec->has_protocol || sec->has_app_id || sec->has_wm_instance;
        bool has_patch = sec->patch.has_scale || sec->patch.has_scale_mode ||
                         sec->patch.has_client_int_multiplier || sec->patch.has_stop_mode;
        if (!has_selector || (!sec->has_profile_ref && !has_patch)) {
            record_parse_error(res, sec->start_line);
            memset(sec, 0, sizeof(*sec));
            return;
        }

        tpp_compat_policy_t policy = tpp_compat_policy_flat();
        char resolved_name[TPP_COMPAT_PROFILE_NAME_MAX];
        resolved_name[0] = '\0';

        if (sec->has_profile_ref) {
            size_t rlen = tpp_compat_cstr_len(sec->profile_ref);
            if (!tpp_compat_table_find_profile_slice(table,
                                                     sec->profile_ref,
                                                     sec->profile_ref + rlen,
                                                     &policy,
                                                     resolved_name)) {
                record_parse_error(res, sec->start_line);
                memset(sec, 0, sizeof(*sec));
                return;
            }
        }

        apply_patch_to_policy(&policy, &sec->patch);
        if (!tpp_compat_policy_validate(&policy)) {
            record_parse_error(res, sec->start_line);
            memset(sec, 0, sizeof(*sec));
            return;
        }

        tpp_compat_rule_entry_t rule;
        memset(&rule, 0, sizeof(rule));
        rule.protocol = sec->has_protocol ? sec->protocol : (uint32_t)TPP_COMPAT_PROTO_ANY;
        rule.tier = tier;
        rule.has_app_id = sec->has_app_id;
        rule.app_id_is_glob = sec->app_id_is_glob;
        rule.has_wm_instance = sec->has_wm_instance;
        rule.wm_instance_is_glob = sec->wm_instance_is_glob;
        tpp_compat_copy_cstr_trunc(rule.app_id, sizeof(rule.app_id), sec->app_id);
        tpp_compat_copy_cstr_trunc(rule.wm_instance, sizeof(rule.wm_instance), sec->wm_instance);
        tpp_compat_copy_cstr_trunc(rule.profile_name,
                                   sizeof(rule.profile_name),
                                   resolved_name[0] != '\0' ? resolved_name : "custom");
        rule.policy = policy;

        if (!tpp_compat_table_add_rule(table, &rule)) {
            record_parse_error(res, sec->start_line);
        }
    }

    memset(sec, 0, sizeof(*sec));
}

bool tpp_compat_table_load_text(tpp_compat_table_t *table,
                                uint32_t tier,
                                const char *text,
                                size_t text_len,
                                tpp_compat_parse_result_t *parse_result_out) {
    if (parse_result_out) {
        memset(parse_result_out, 0, sizeof(*parse_result_out));
    }
    if (!table) return false;
    if (tier != (uint32_t)TPP_COMPAT_TIER_SYSTEM &&
        tier != (uint32_t)TPP_COMPAT_TIER_USER) {
        return false;
    }
    if (!text) {
        return text_len == 0U;
    }

    tpp_compat_parse_result_t res = {0U, 0U};
    section_builder_t sec;
    memset(&sec, 0, sizeof(sec));

    const char *p = text;
    const char *end = text + text_len;
    uint32_t line_no = 0U;

    while (p < end) {
        line_no++;
        const char *line_start = p;
        while (p < end && *p != '\n') p++;
        const char *line_end = p;
        if (p < end && *p == '\n') p++;

        /* Strip trailing comments starting with '#' or ';' outside section content. */
        const char *eff_end = line_start;
        while (eff_end < line_end && *eff_end != '#' && *eff_end != ';') {
            eff_end++;
        }

        const char *s = line_start;
        const char *e = eff_end;
        tpp_trim_slice(&s, &e);
        if (s >= e) continue;

        if (*s == '[') {
            flush_section(table, tier, &sec, &res);

            if (e[-1] != ']') {
                record_parse_error(&res, line_no);
                sec.kind = PARSE_SEC_NONE;
                continue;
            }

            const char *hs = s + 1;
            const char *he = e - 1;
            tpp_trim_slice(&hs, &he);

            if (tpp_slice_eq_ci(hs, he, "match")) {
                sec.kind = PARSE_SEC_MATCH;
                sec.start_line = line_no;
            } else {
                /* Expect "profile <name>" */
                const char *tok_end = hs;
                while (tok_end < he && !tpp_ascii_is_space((unsigned char)*tok_end)) {
                    tok_end++;
                }
                const char *name_start = tok_end;
                const char *name_end = he;
                tpp_trim_slice(&name_start, &name_end);

                if (tpp_slice_eq_ci(hs, tok_end, "profile") &&
                    name_start < name_end &&
                    tpp_compat_copy_slice(sec.profile_name,
                                          sizeof(sec.profile_name),
                                          name_start,
                                          name_end)) {
                    sec.kind = PARSE_SEC_PROFILE;
                    sec.start_line = line_no;
                } else {
                    record_parse_error(&res, line_no);
                    sec.kind = PARSE_SEC_NONE;
                }
            }
            continue;
        }

        if (sec.kind == PARSE_SEC_NONE) {
            record_parse_error(&res, line_no);
            continue;
        }

        const char *eq = NULL;
        for (const char *q = s; q < e; q++) {
            if (*q == '=') {
                eq = q;
                break;
            }
        }
        if (!eq) {
            record_parse_error(&res, line_no);
            sec.poisoned = true;
            continue;
        }

        const char *ks = s;
        const char *ke = eq;
        const char *vs = eq + 1;
        const char *ve = e;
        tpp_trim_slice(&ks, &ke);
        tpp_trim_slice(&vs, &ve);
        if (ks >= ke || vs >= ve) {
            record_parse_error(&res, line_no);
            sec.poisoned = true;
            continue;
        }

        bool ok = false;
        if (sec.kind == PARSE_SEC_PROFILE) {
            ok = parse_policy_key(&sec.patch, ks, ke, vs, ve);
        } else if (sec.kind == PARSE_SEC_MATCH) {
            if (tpp_slice_eq_ci(ks, ke, "protocol")) {
                ok = parse_protocol_slice(vs, ve, &sec.protocol);
                if (ok) sec.has_protocol = true;
            } else if (tpp_slice_eq_ci(ks, ke, "app_id")) {
                ok = tpp_compat_copy_slice(sec.app_id, sizeof(sec.app_id), vs, ve);
                if (ok) {
                    sec.has_app_id = true;
                    sec.app_id_is_glob = tpp_compat_slice_has_glob(vs, ve);
                }
            } else if (tpp_slice_eq_ci(ks, ke, "wm_instance")) {
                ok = tpp_compat_copy_slice(sec.wm_instance, sizeof(sec.wm_instance), vs, ve);
                if (ok) {
                    sec.has_wm_instance = true;
                    sec.wm_instance_is_glob = tpp_compat_slice_has_glob(vs, ve);
                }
            } else if (tpp_slice_eq_ci(ks, ke, "profile")) {
                ok = tpp_compat_copy_slice(sec.profile_ref, sizeof(sec.profile_ref), vs, ve);
                if (ok) sec.has_profile_ref = true;
            } else {
                ok = parse_policy_key(&sec.patch, ks, ke, vs, ve);
            }
        }

        if (!ok) {
            record_parse_error(&res, line_no);
            sec.poisoned = true;
        }
    }

    flush_section(table, tier, &sec, &res);

    if (parse_result_out) {
        *parse_result_out = res;
    }
    return true;
}
