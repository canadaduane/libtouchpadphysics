#include "compat_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

tpp_compat_policy_t tpp_compat_policy_flat(void) {
    tpp_compat_policy_t policy = {
        .scale = 1.0,
        .scale_mode = (uint32_t)TPP_COMPAT_SCALE_CONTINUOUS,
        .client_int_multiplier = 0U,
        .stop_mode = (uint32_t)TPP_COMPAT_STOP_NORMAL,
        .reserved = 0U,
    };
    return policy;
}

bool tpp_compat_policy_validate(const tpp_compat_policy_t *policy) {
    if (!policy) return false;
    if (!isfinite(policy->scale) || policy->scale <= 0.0 ||
        policy->scale > TPP_COMPAT_MAX_SCALE) {
        return false;
    }
    if (policy->reserved != 0U) return false;

    switch ((tpp_compat_scale_mode_t)policy->scale_mode) {
    case TPP_COMPAT_SCALE_CONTINUOUS:
        if (policy->client_int_multiplier != 0U) return false;
        break;
    case TPP_COMPAT_SCALE_QUANTIZED_INT:
        if (policy->client_int_multiplier < TPP_COMPAT_MIN_QUANTIZE_MULT ||
            policy->client_int_multiplier > TPP_COMPAT_MAX_QUANTIZE_MULT) {
            return false;
        }
        break;
    default:
        return false;
    }

    switch ((tpp_compat_stop_mode_t)policy->stop_mode) {
    case TPP_COMPAT_STOP_NORMAL:
    case TPP_COMPAT_STOP_NO_HOLD_CANCEL:
    case TPP_COMPAT_STOP_SUPPRESS:
        break;
    default:
        return false;
    }

    return true;
}

tpp_compat_table_t *tpp_compat_table_create(bool include_builtins) {
    tpp_compat_table_t *table = (tpp_compat_table_t *)calloc(1U, sizeof(*table));
    if (!table) return NULL;

    if (include_builtins && !tpp_compat_populate_builtins(table)) {
        tpp_compat_table_destroy(table);
        return NULL;
    }
    return table;
}

void tpp_compat_table_destroy(tpp_compat_table_t *table) {
    if (!table) return;
    free(table->profiles);
    free(table->rules);
    free(table);
}

bool tpp_compat_table_add_profile(tpp_compat_table_t *table,
                                  uint32_t tier,
                                  const char *name_start,
                                  const char *name_end,
                                  const tpp_compat_policy_t *policy) {
    if (!table || !name_start || !name_end || name_end <= name_start ||
        !tpp_compat_policy_validate(policy)) {
        return false;
    }

    char name_buf[TPP_COMPAT_PROFILE_NAME_MAX];
    if (!tpp_compat_copy_slice(name_buf, sizeof(name_buf), name_start, name_end)) {
        return false;
    }

    /* Update existing profile in the same tier in place; higher tiers append. */
    for (size_t i = 0U; i < table->profile_count; i++) {
        if (table->profiles[i].tier == tier &&
            tpp_compat_cstr_eq_ci(table->profiles[i].name, name_buf)) {
            table->profiles[i].policy = *policy;
            table->profiles[i].order = table->next_order++;
            return true;
        }
    }

    if (table->profile_count >= TPP_COMPAT_MAX_PROFILES) {
        return false;
    }
    if (table->profile_count == table->profile_cap) {
        size_t next_cap = (table->profile_cap == 0U) ? 16U : (table->profile_cap * 2U);
        if (next_cap > TPP_COMPAT_MAX_PROFILES) next_cap = TPP_COMPAT_MAX_PROFILES;
        tpp_compat_profile_entry_t *grown = (tpp_compat_profile_entry_t *)realloc(
            table->profiles, next_cap * sizeof(*grown));
        if (!grown) return false;
        table->profiles = grown;
        table->profile_cap = next_cap;
    }

    tpp_compat_profile_entry_t *slot = &table->profiles[table->profile_count++];
    memset(slot, 0, sizeof(*slot));
    tpp_compat_copy_cstr_trunc(slot->name, sizeof(slot->name), name_buf);
    slot->policy = *policy;
    slot->tier = tier;
    slot->order = table->next_order++;
    return true;
}

bool tpp_compat_table_add_rule(tpp_compat_table_t *table,
                               const tpp_compat_rule_entry_t *rule) {
    if (!table || !rule || !tpp_compat_policy_validate(&rule->policy)) {
        return false;
    }
    if (table->rule_count >= TPP_COMPAT_MAX_RULES) {
        return false;
    }
    if (table->rule_count == table->rule_cap) {
        size_t next_cap = (table->rule_cap == 0U) ? 16U : (table->rule_cap * 2U);
        if (next_cap > TPP_COMPAT_MAX_RULES) next_cap = TPP_COMPAT_MAX_RULES;
        tpp_compat_rule_entry_t *grown = (tpp_compat_rule_entry_t *)realloc(
            table->rules, next_cap * sizeof(*grown));
        if (!grown) return false;
        table->rules = grown;
        table->rule_cap = next_cap;
    }

    tpp_compat_rule_entry_t *slot = &table->rules[table->rule_count++];
    *slot = *rule;
    slot->order = table->next_order++;
    return true;
}

bool tpp_compat_table_find_profile_slice(const tpp_compat_table_t *table,
                                         const char *name_start,
                                         const char *name_end,
                                         tpp_compat_policy_t *policy_out,
                                         char name_out[TPP_COMPAT_PROFILE_NAME_MAX]) {
    if (!table || !name_start || !name_end || name_end <= name_start) return false;

    const tpp_compat_profile_entry_t *best = NULL;
    for (size_t i = 0U; i < table->profile_count; i++) {
        const tpp_compat_profile_entry_t *entry = &table->profiles[i];
        if (!tpp_slice_eq_ci(name_start, name_end, entry->name)) {
            continue;
        }
        if (!best || entry->tier > best->tier ||
            (entry->tier == best->tier && entry->order > best->order)) {
            best = entry;
        }
    }

    if (!best) return false;
    if (policy_out) *policy_out = best->policy;
    if (name_out) {
        tpp_compat_copy_cstr_trunc(name_out, TPP_COMPAT_PROFILE_NAME_MAX, best->name);
    }
    return true;
}

bool tpp_compat_table_find_profile(const tpp_compat_table_t *table,
                                   const char *name,
                                   tpp_compat_policy_t *policy_out) {
    if (!table || !name || name[0] == '\0') return false;
    size_t len = tpp_compat_cstr_len(name);
    return tpp_compat_table_find_profile_slice(table, name, name + len, policy_out, NULL);
}

/* Linear-time case-insensitive ASCII glob matcher supporting '*' wildcards. */
static bool glob_match_ci(const char *pattern, const char *text) {
    if (!pattern || !text) return false;

    const char *p = pattern;
    const char *t = text;
    const char *star_p = NULL;
    const char *star_t = NULL;

    while (*t != '\0') {
        if (*p == '*') {
            star_p = p++;
            star_t = t;
        } else if (*p != '\0' &&
                   tpp_ascii_tolower((unsigned char)*p) == tpp_ascii_tolower((unsigned char)*t)) {
            p++;
            t++;
        } else if (star_p != NULL) {
            p = star_p + 1;
            t = ++star_t;
        } else {
            return false;
        }
    }

    while (*p == '*') p++;
    return *p == '\0';
}

typedef struct {
    uint32_t tier;
    uint32_t exact_protocol;
    uint32_t app_spec;
    uint32_t inst_spec;
    uint32_t order;
} rule_score_t;

static bool score_is_better(rule_score_t cand, rule_score_t best) {
    if (cand.tier != best.tier) return cand.tier > best.tier;
    if (cand.exact_protocol != best.exact_protocol) return cand.exact_protocol > best.exact_protocol;
    if (cand.app_spec != best.app_spec) return cand.app_spec > best.app_spec;
    if (cand.inst_spec != best.inst_spec) return cand.inst_spec > best.inst_spec;
    return cand.order > best.order;
}

static void write_match_info(tpp_compat_match_info_t *info_out,
                             const tpp_compat_policy_t *policy,
                             tpp_compat_tier_t tier,
                             const char *profile_name) {
    if (!info_out) return;
    memset(info_out, 0, sizeof(*info_out));
    info_out->policy = *policy;
    info_out->tier = (uint32_t)tier;
    tpp_compat_copy_cstr_trunc(info_out->profile_name, sizeof(info_out->profile_name), profile_name);
}

bool tpp_compat_table_resolve(const tpp_compat_table_t *table,
                              const tpp_compat_client_t *client,
                              tpp_compat_policy_t *policy_out,
                              tpp_compat_match_info_t *match_info_out) {
    tpp_compat_policy_t flat = tpp_compat_policy_flat();
    if (policy_out) *policy_out = flat;
    write_match_info(match_info_out, &flat, TPP_COMPAT_TIER_DEFAULT, "flat");

    if (!table || !client) return false;
    if (client->protocol != (uint32_t)TPP_COMPAT_PROTO_WAYLAND &&
        client->protocol != (uint32_t)TPP_COMPAT_PROTO_X11) {
        return false;
    }

    const char *app_id = client->app_id ? client->app_id : "";
    const char *wm_instance = client->wm_instance ? client->wm_instance : "";

    const tpp_compat_rule_entry_t *best = NULL;
    rule_score_t best_score = {0U, 0U, 0U, 0U, 0U};

    for (size_t i = 0U; i < table->rule_count; i++) {
        const tpp_compat_rule_entry_t *rule = &table->rules[i];

        if (rule->protocol != (uint32_t)TPP_COMPAT_PROTO_ANY &&
            rule->protocol != client->protocol) {
            continue;
        }
        if (rule->has_app_id) {
            if (app_id[0] == '\0') continue;
            if (rule->app_id_is_glob) {
                if (!glob_match_ci(rule->app_id, app_id)) continue;
            } else {
                if (!tpp_compat_cstr_eq_ci(rule->app_id, app_id)) continue;
            }
        }
        if (rule->has_wm_instance) {
            if (wm_instance[0] == '\0') continue;
            if (rule->wm_instance_is_glob) {
                if (!glob_match_ci(rule->wm_instance, wm_instance)) continue;
            } else {
                if (!tpp_compat_cstr_eq_ci(rule->wm_instance, wm_instance)) continue;
            }
        }

        rule_score_t score = {
            .tier = rule->tier,
            .exact_protocol = (rule->protocol != (uint32_t)TPP_COMPAT_PROTO_ANY) ? 1U : 0U,
            .app_spec = !rule->has_app_id ? 0U : (rule->app_id_is_glob ? 1U : 2U),
            .inst_spec = !rule->has_wm_instance ? 0U : (rule->wm_instance_is_glob ? 1U : 2U),
            .order = rule->order,
        };

        if (!best || score_is_better(score, best_score)) {
            best = rule;
            best_score = score;
        }
    }

    if (!best) return false;

    if (policy_out) *policy_out = best->policy;
    write_match_info(match_info_out,
                     &best->policy,
                     (tpp_compat_tier_t)best->tier,
                     best->profile_name[0] != '\0' ? best->profile_name : "custom");
    return true;
}

static bool bytes_has_prefix(const char *s, size_t len, const char *prefix) {
    size_t i = 0U;
    while (prefix[i] != '\0') {
        if (i >= len || s[i] != prefix[i]) return false;
        i++;
    }
    return true;
}

void tpp_compat_soname_scan_init(tpp_compat_soname_scan_t *scan) {
    if (!scan) return;
    memset(scan, 0, sizeof(*scan));
}

void tpp_compat_soname_scan_feed_path(tpp_compat_soname_scan_t *scan,
                                      const char *path,
                                      size_t path_len) {
    if (!scan || !path || path_len == 0U) return;

    /* Extract basename after the last '/'. */
    size_t start = 0U;
    for (size_t i = 0U; i < path_len; i++) {
        if (path[i] == '/') {
            start = i + 1U;
        }
    }
    if (start >= path_len) return;

    const char *base = path + start;
    size_t base_len = path_len - start;

    if (bytes_has_prefix(base, base_len, "libxul.so")) {
        scan->saw_gecko = true;
    } else if (bytes_has_prefix(base, base_len, "libwebkit2gtk-4.")) {
        scan->saw_webkit2gtk_4 = true;
    } else if (bytes_has_prefix(base, base_len, "libwebkitgtk-6.0")) {
        scan->saw_webkitgtk_6 = true;
    }
}

bool tpp_compat_soname_scan_resolve(const tpp_compat_soname_scan_t *scan,
                                    const tpp_compat_table_t *table,
                                    tpp_compat_policy_t *policy_out,
                                    tpp_compat_match_info_t *match_info_out) {
    tpp_compat_policy_t flat = tpp_compat_policy_flat();
    if (policy_out) *policy_out = flat;
    write_match_info(match_info_out, &flat, TPP_COMPAT_TIER_DEFAULT, "flat");

    if (!scan || scan->saw_gecko) {
        return false;
    }

    const char *profile_name = NULL;
    if (scan->saw_webkit2gtk_4) {
        profile_name = "webkit2gtk-4";
    } else if (scan->saw_webkitgtk_6) {
        profile_name = "webkitgtk-6";
    } else {
        return false;
    }

    tpp_compat_policy_t resolved = flat;
    (void)tpp_compat_builtin_profile_policy(profile_name, &resolved);
    if (table) {
        (void)tpp_compat_table_find_profile(table, profile_name, &resolved);
    }

    if (policy_out) *policy_out = resolved;
    write_match_info(match_info_out, &resolved, TPP_COMPAT_TIER_PROBE, profile_name);
    return true;
}
