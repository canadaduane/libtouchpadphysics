#include "touchpadphysics.h"
#include "ascii_internal.h"

#include <math.h>
#include <stddef.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(tpp_config_t) == 128,
               "update config_overrides.c when tpp_config_t fields change");
#endif

static bool parse_decimal_f64(const char *start, const char *end, double *out) {
    tpp_trim_slice(&start, &end);
    if (start >= end) return false;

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

static bool parse_bool_slice(const char *start, const char *end, bool *out) {
    tpp_trim_slice(&start, &end);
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

static bool parse_drag_lock(const char *start, const char *end, uint32_t *out) {
    tpp_trim_slice(&start, &end);
    if (tpp_slice_eq_ci(start, end, "none") || tpp_slice_eq_ci(start, end, "off")) {
        *out = (uint32_t)TPP_DRAG_LOCK_NONE;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "timeout")) {
        *out = (uint32_t)TPP_DRAG_LOCK_TIMEOUT;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "sticky")) {
        *out = (uint32_t)TPP_DRAG_LOCK_STICKY;
        return true;
    }
    return false;
}

static bool parse_tap_button_map(const char *start, const char *end, uint32_t *out) {
    tpp_trim_slice(&start, &end);
    if (tpp_slice_eq_ci(start, end, "lrm") ||
        tpp_slice_eq_ci(start, end, "left_right_middle")) {
        *out = (uint32_t)TPP_TAP_MAP_LRM;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "lmr") ||
        tpp_slice_eq_ci(start, end, "left_middle_right")) {
        *out = (uint32_t)TPP_TAP_MAP_LMR;
        return true;
    }
    return false;
}

static bool parse_click_method(const char *start, const char *end, uint32_t *out) {
    tpp_trim_slice(&start, &end);
    if (tpp_slice_eq_ci(start, end, "clickfinger")) {
        *out = (uint32_t)TPP_CLICK_METHOD_CLICKFINGER;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "button_areas")) {
        *out = (uint32_t)TPP_CLICK_METHOD_BUTTON_AREAS;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "none")) {
        *out = (uint32_t)TPP_CLICK_METHOD_NONE;
        return true;
    }
    return false;
}

static bool parse_accel_profile(const char *start, const char *end, uint32_t *out) {
    tpp_trim_slice(&start, &end);
    if (tpp_slice_eq_ci(start, end, "adaptive")) {
        *out = (uint32_t)TPP_ACCEL_ADAPTIVE;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "flat")) {
        *out = (uint32_t)TPP_ACCEL_FLAT;
        return true;
    }
    return false;
}

static bool parse_scroll_method(const char *start, const char *end, uint32_t *out) {
    tpp_trim_slice(&start, &end);
    if (tpp_slice_eq_ci(start, end, "two_finger") || tpp_slice_eq_ci(start, end, "2fg")) {
        *out = (uint32_t)TPP_SCROLL_TWO_FINGER;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "edge")) {
        *out = (uint32_t)TPP_SCROLL_EDGE;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "none") || tpp_slice_eq_ci(start, end, "off")) {
        *out = (uint32_t)TPP_SCROLL_NONE;
        return true;
    }
    return false;
}

static bool parse_multifinger_drag(const char *start, const char *end, uint32_t *out) {
    tpp_trim_slice(&start, &end);
    if (tpp_slice_eq_ci(start, end, "none") || tpp_slice_eq_ci(start, end, "off") ||
        tpp_slice_eq_ci(start, end, "0")) {
        *out = (uint32_t)TPP_MULTIFINGER_DRAG_NONE;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "3_fingers") || tpp_slice_eq_ci(start, end, "3fg") ||
        tpp_slice_eq_ci(start, end, "3")) {
        *out = (uint32_t)TPP_MULTIFINGER_DRAG_3_FINGERS;
        return true;
    }
    if (tpp_slice_eq_ci(start, end, "4_fingers") || tpp_slice_eq_ci(start, end, "4fg") ||
        tpp_slice_eq_ci(start, end, "4")) {
        *out = (uint32_t)TPP_MULTIFINGER_DRAG_4_FINGERS;
        return true;
    }
    return false;
}

typedef enum {
    CFG_FIELD_F64 = 1,
    CFG_FIELD_BOOL = 2,
    CFG_FIELD_ENUM = 3
} cfg_field_kind_t;

typedef bool (*cfg_enum_parser_fn)(const char *start, const char *end, uint32_t *out);

typedef struct {
    const char *name;
    size_t offset;
    cfg_field_kind_t kind;
    cfg_enum_parser_fn enum_parser;
} cfg_field_desc_t;

static const cfg_field_desc_t k_config_fields[] = {
    {"pointer_scale", offsetof(tpp_config_t, pointer_scale), CFG_FIELD_F64, NULL},
    {"scroll_scale", offsetof(tpp_config_t, scroll_scale), CFG_FIELD_F64, NULL},
    {"fine_pointer_scale", offsetof(tpp_config_t, fine_pointer_scale), CFG_FIELD_F64, NULL},
    {"fine_scroll_scale", offsetof(tpp_config_t, fine_scroll_scale), CFG_FIELD_F64, NULL},
    {"dwt_timeout_s", offsetof(tpp_config_t, dwt_timeout_s), CFG_FIELD_F64, NULL},
    {"tap_drag_timeout_s", offsetof(tpp_config_t, tap_drag_timeout_s), CFG_FIELD_F64, NULL},
    {"tap_drag_lock_timeout_s", offsetof(tpp_config_t, tap_drag_lock_timeout_s), CFG_FIELD_F64, NULL},
    {"multifinger_drag_timeout_s", offsetof(tpp_config_t, multifinger_drag_timeout_s), CFG_FIELD_F64, NULL},
    {"pointer_touchdown_mm", offsetof(tpp_config_t, pointer_touchdown_mm), CFG_FIELD_F64, NULL},
    {"scroll_touchdown_mm", offsetof(tpp_config_t, scroll_touchdown_mm), CFG_FIELD_F64, NULL},
    {"reversal_cushion_mm", offsetof(tpp_config_t, reversal_cushion_mm), CFG_FIELD_F64, NULL},
    {"scroll_friction_smooth_tau_s", offsetof(tpp_config_t, scroll_friction_smooth_tau_s), CFG_FIELD_F64, NULL},
    {"tap_drag_lock", offsetof(tpp_config_t, tap_drag_lock), CFG_FIELD_ENUM, parse_drag_lock},
    {"tap_button_map", offsetof(tpp_config_t, tap_button_map), CFG_FIELD_ENUM, parse_tap_button_map},
    {"click_method", offsetof(tpp_config_t, click_method), CFG_FIELD_ENUM, parse_click_method},
    {"accel_profile", offsetof(tpp_config_t, accel_profile), CFG_FIELD_ENUM, parse_accel_profile},
    {"scroll_method", offsetof(tpp_config_t, scroll_method), CFG_FIELD_ENUM, parse_scroll_method},
    {"multifinger_drag", offsetof(tpp_config_t, multifinger_drag), CFG_FIELD_ENUM, parse_multifinger_drag},
    {"natural_scroll", offsetof(tpp_config_t, natural_scroll), CFG_FIELD_BOOL, NULL},
    {"tap_to_click", offsetof(tpp_config_t, tap_to_click), CFG_FIELD_BOOL, NULL},
    {"tap_drag", offsetof(tpp_config_t, tap_drag), CFG_FIELD_BOOL, NULL},
    {"momentum_enabled", offsetof(tpp_config_t, momentum_enabled), CFG_FIELD_BOOL, NULL},
    {"disable_while_typing", offsetof(tpp_config_t, disable_while_typing), CFG_FIELD_BOOL, NULL},
    {"left_handed", offsetof(tpp_config_t, left_handed), CFG_FIELD_BOOL, NULL},
    {"middle_button_emulation", offsetof(tpp_config_t, middle_button_emulation), CFG_FIELD_BOOL, NULL},
    {"pinch_enabled", offsetof(tpp_config_t, pinch_enabled), CFG_FIELD_BOOL, NULL},
};

static bool apply_single_override(tpp_config_t *cfg,
                                  const char *key_start,
                                  const char *key_end,
                                  const char *val_start,
                                  const char *val_end) {
    tpp_trim_slice(&key_start, &key_end);
    if (key_start >= key_end) return false;

    const size_t n_fields = sizeof(k_config_fields) / sizeof(k_config_fields[0]);
    for (size_t i = 0U; i < n_fields; i++) {
        const cfg_field_desc_t *desc = &k_config_fields[i];
        if (!tpp_slice_eq_ci(key_start, key_end, desc->name)) {
            continue;
        }

        tpp_config_t next = *cfg;
        unsigned char *base = (unsigned char *)&next;
        switch (desc->kind) {
        case CFG_FIELD_F64: {
            double parsed = 0.0;
            if (!parse_decimal_f64(val_start, val_end, &parsed)) return false;
            *(double *)(void *)(base + desc->offset) = parsed;
            break;
        }
        case CFG_FIELD_BOOL: {
            bool parsed = false;
            if (!parse_bool_slice(val_start, val_end, &parsed)) return false;
            *(bool *)(void *)(base + desc->offset) = parsed;
            break;
        }
        case CFG_FIELD_ENUM: {
            uint32_t parsed = 0U;
            if (!desc->enum_parser(val_start, val_end, &parsed)) return false;
            *(uint32_t *)(void *)(base + desc->offset) = parsed;
            break;
        }
        }

        if (!tpp_config_validate(&next)) return false;
        *cfg = next;
        return true;
    }

    return false;
}

tpp_config_override_result_t tpp_config_apply_overrides(tpp_config_t *cfg, const char *spec) {
    tpp_config_override_result_t res = {0U, 0U};
    if (!cfg || !tpp_config_validate(cfg) || !spec) {
        return res;
    }

    const char *end = spec;
    while (*end != '\0') end++;

    const char *p = spec;
    while (p < end) {
        const char *tok_start = p;
        while (p < end && *p != ',') p++;
        const char *tok_end = p;
        if (p < end && *p == ',') p++;

        tpp_trim_slice(&tok_start, &tok_end);
        if (tok_start >= tok_end) continue;

        const char *eq = NULL;
        for (const char *q = tok_start; q < tok_end; q++) {
            if (*q == '=') {
                eq = q;
                break;
            }
        }
        if (!eq) {
            res.rejected++;
            continue;
        }

        if (apply_single_override(cfg, tok_start, eq, eq + 1, tok_end)) {
            res.applied++;
        } else {
            res.rejected++;
        }
    }

    return res;
}
