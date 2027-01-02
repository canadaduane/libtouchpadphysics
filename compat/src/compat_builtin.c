#include "compat_internal.h"

#include <string.h>

static bool add_builtin_profile(tpp_compat_table_t *table,
                                const char *name,
                                const tpp_compat_policy_t *policy) {
    size_t len = tpp_compat_cstr_len(name);
    return tpp_compat_table_add_profile(table,
                                        (uint32_t)TPP_COMPAT_TIER_BUILTIN,
                                        name,
                                        name + len,
                                        policy);
}

static bool add_builtin_rule(tpp_compat_table_t *table,
                             tpp_compat_protocol_t protocol,
                             const char *app_id,
                             const char *wm_instance,
                             const char *profile_name) {
    tpp_compat_policy_t policy;
    char resolved_name[TPP_COMPAT_PROFILE_NAME_MAX];
    size_t pname_len = tpp_compat_cstr_len(profile_name);
    if (!tpp_compat_table_find_profile_slice(table,
                                             profile_name,
                                             profile_name + pname_len,
                                             &policy,
                                             resolved_name)) {
        return false;
    }

    tpp_compat_rule_entry_t rule;
    memset(&rule, 0, sizeof(rule));
    rule.protocol = (uint32_t)protocol;
    rule.tier = (uint32_t)TPP_COMPAT_TIER_BUILTIN;
    rule.policy = policy;
    tpp_compat_copy_cstr_trunc(rule.profile_name, sizeof(rule.profile_name), resolved_name);

    if (app_id && app_id[0] != '\0') {
        size_t len = tpp_compat_cstr_len(app_id);
        if (!tpp_compat_copy_slice(rule.app_id, sizeof(rule.app_id), app_id, app_id + len)) {
            return false;
        }
        rule.has_app_id = true;
        rule.app_id_is_glob = tpp_compat_slice_has_glob(app_id, app_id + len);
    }

    if (wm_instance && wm_instance[0] != '\0') {
        size_t len = tpp_compat_cstr_len(wm_instance);
        if (!tpp_compat_copy_slice(rule.wm_instance,
                                   sizeof(rule.wm_instance),
                                   wm_instance,
                                   wm_instance + len)) {
            return false;
        }
        rule.has_wm_instance = true;
        rule.wm_instance_is_glob = tpp_compat_slice_has_glob(wm_instance, wm_instance + len);
    }

    return tpp_compat_table_add_rule(table, &rule);
}

typedef struct {
    const char *name;
    tpp_compat_policy_t policy;
} builtin_profile_spec_t;

static const builtin_profile_spec_t k_builtin_profiles[] = {
    {
        "flat",
        {
            .scale = 1.0,
            .scale_mode = (uint32_t)TPP_COMPAT_SCALE_CONTINUOUS,
            .client_int_multiplier = 0U,
            .stop_mode = (uint32_t)TPP_COMPAT_STOP_NORMAL,
            .reserved = 0U,
        },
    },
    {
        "chromium-x11",
        {
            .scale = 1.0,
            .scale_mode = (uint32_t)TPP_COMPAT_SCALE_QUANTIZED_INT,
            .client_int_multiplier = 12U,
            .stop_mode = (uint32_t)TPP_COMPAT_STOP_NORMAL,
            .reserved = 0U,
        },
    },
    {
        "chromium-wayland-legacy",
        {
            .scale = 1.0,
            .scale_mode = (uint32_t)TPP_COMPAT_SCALE_QUANTIZED_INT,
            .client_int_multiplier = 12U,
            .stop_mode = (uint32_t)TPP_COMPAT_STOP_NORMAL,
            .reserved = 0U,
        },
    },
    {
        "webkit2gtk-4",
        {
            .scale = 0.25,
            .scale_mode = (uint32_t)TPP_COMPAT_SCALE_CONTINUOUS,
            .client_int_multiplier = 0U,
            .stop_mode = (uint32_t)TPP_COMPAT_STOP_SUPPRESS,
            .reserved = 0U,
        },
    },
    {
        "webkitgtk-6",
        {
            .scale = 1.0,
            .scale_mode = (uint32_t)TPP_COMPAT_SCALE_CONTINUOUS,
            .client_int_multiplier = 0U,
            .stop_mode = (uint32_t)TPP_COMPAT_STOP_SUPPRESS,
            .reserved = 0U,
        },
    },
    {
        "gtk3",
        {
            .scale = 1.0,
            .scale_mode = (uint32_t)TPP_COMPAT_SCALE_CONTINUOUS,
            .client_int_multiplier = 0U,
            .stop_mode = (uint32_t)TPP_COMPAT_STOP_SUPPRESS,
            .reserved = 0U,
        },
    },
    {
        "x11-toolkit",
        {
            .scale = 1.0 / 5.3,
            .scale_mode = (uint32_t)TPP_COMPAT_SCALE_CONTINUOUS,
            .client_int_multiplier = 0U,
            .stop_mode = (uint32_t)TPP_COMPAT_STOP_NORMAL,
            .reserved = 0U,
        },
    },
};

bool tpp_compat_builtin_profile_policy(const char *name, tpp_compat_policy_t *policy_out) {
    if (!name || !policy_out) return false;
    const size_t n = sizeof(k_builtin_profiles) / sizeof(k_builtin_profiles[0]);
    for (size_t i = 0U; i < n; i++) {
        if (tpp_compat_cstr_eq_ci(k_builtin_profiles[i].name, name)) {
            *policy_out = k_builtin_profiles[i].policy;
            return true;
        }
    }
    return false;
}

bool tpp_compat_populate_builtins(tpp_compat_table_t *table) {
    if (!table) return false;

    const size_t n = sizeof(k_builtin_profiles) / sizeof(k_builtin_profiles[0]);
    for (size_t i = 0U; i < n; i++) {
        if (!add_builtin_profile(table, k_builtin_profiles[i].name, &k_builtin_profiles[i].policy)) {
            return false;
        }
    }

    /* Unconditional XWayland rules: Steam UI embeds Chrome 126 X11 windows
     * (12x via XWayland /10 and libcef *120), while Steam games stay 1:1.
     */
    if (!add_builtin_rule(table, TPP_COMPAT_PROTO_X11, "steam", "steamwebhelper", "chromium-x11") ||
        !add_builtin_rule(table, TPP_COMPAT_PROTO_X11, "steam_app_*", NULL, "flat")) {
        return false;
    }

    return true;
}
