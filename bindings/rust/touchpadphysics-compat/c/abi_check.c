#include "touchpadphysics-compat.h"

#include "../../abi_check_common.h"

TPP_ABI_ASSERT_U32_ENUM(tpp_compat_protocol_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_compat_tier_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_compat_scale_mode_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_compat_stop_mode_t);

static const tpp_abi_field_t k_compat_abi_fields[] = {
    TPP_ABI_FIELD(tpp_compat_policy_t, scale),
    TPP_ABI_FIELD(tpp_compat_policy_t, scale_mode),
    TPP_ABI_FIELD(tpp_compat_policy_t, client_int_multiplier),
    TPP_ABI_FIELD(tpp_compat_policy_t, stop_mode),
    TPP_ABI_FIELD(tpp_compat_policy_t, reserved),

    TPP_ABI_FIELD(tpp_compat_client_t, protocol),
    TPP_ABI_FIELD(tpp_compat_client_t, pid),
    TPP_ABI_FIELD(tpp_compat_client_t, app_id),
    TPP_ABI_FIELD(tpp_compat_client_t, wm_instance),

    TPP_ABI_FIELD(tpp_compat_match_info_t, policy),
    TPP_ABI_FIELD(tpp_compat_match_info_t, tier),
    TPP_ABI_FIELD(tpp_compat_match_info_t, reserved),
    TPP_ABI_FIELD(tpp_compat_match_info_t, profile_name),

    TPP_ABI_FIELD(tpp_compat_adapter_t, policy),
    TPP_ABI_FIELD(tpp_compat_adapter_t, accum_x),
    TPP_ABI_FIELD(tpp_compat_adapter_t, accum_y),

    TPP_ABI_FIELD(tpp_compat_stop_result_t, emit_horizontal),
    TPP_ABI_FIELD(tpp_compat_stop_result_t, emit_vertical),
    TPP_ABI_FIELD(tpp_compat_stop_result_t, emit_hold_cancel),
    TPP_ABI_FIELD(tpp_compat_stop_result_t, reserved),

    TPP_ABI_FIELD(tpp_compat_parse_result_t, line_number),
    TPP_ABI_FIELD(tpp_compat_parse_result_t, rejected_lines),

    TPP_ABI_FIELD(tpp_compat_soname_scan_t, saw_gecko),
    TPP_ABI_FIELD(tpp_compat_soname_scan_t, saw_webkit2gtk_4),
    TPP_ABI_FIELD(tpp_compat_soname_scan_t, saw_webkitgtk_6),
    TPP_ABI_FIELD(tpp_compat_soname_scan_t, reserved),
};

static const tpp_abi_u64_const_t k_compat_abi_u64_consts[] = {
    TPP_ABI_U64(TPP_COMPAT_PROFILE_NAME_MAX),
    TPP_ABI_U64(TPP_COMPAT_MIN_QUANTIZE_MULT),
    TPP_ABI_U64(TPP_COMPAT_MAX_QUANTIZE_MULT),
    TPP_ABI_U64(TPP_COMPAT_PROTO_ANY),
    TPP_ABI_U64(TPP_COMPAT_PROTO_WAYLAND),
    TPP_ABI_U64(TPP_COMPAT_PROTO_X11),
    TPP_ABI_U64(TPP_COMPAT_TIER_DEFAULT),
    TPP_ABI_U64(TPP_COMPAT_TIER_PROBE),
    TPP_ABI_U64(TPP_COMPAT_TIER_BUILTIN),
    TPP_ABI_U64(TPP_COMPAT_TIER_SYSTEM),
    TPP_ABI_U64(TPP_COMPAT_TIER_USER),
    TPP_ABI_U64(TPP_COMPAT_SCALE_CONTINUOUS),
    TPP_ABI_U64(TPP_COMPAT_SCALE_QUANTIZED_INT),
    TPP_ABI_U64(TPP_COMPAT_STOP_NORMAL),
    TPP_ABI_U64(TPP_COMPAT_STOP_NO_HOLD_CANCEL),
    TPP_ABI_U64(TPP_COMPAT_STOP_SUPPRESS),
};

static const tpp_abi_f64_const_t k_compat_abi_f64_consts[] = {
    TPP_ABI_F64(TPP_COMPAT_MAX_SCALE),
};

const tpp_abi_field_t *tpp_rust_compat_abi_fields(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_compat_abi_fields) / sizeof(k_compat_abi_fields[0]);
    return k_compat_abi_fields;
}

const tpp_abi_u64_const_t *tpp_rust_compat_abi_u64_consts(size_t *count_out) {
    if (count_out) {
        *count_out = sizeof(k_compat_abi_u64_consts) / sizeof(k_compat_abi_u64_consts[0]);
    }
    return k_compat_abi_u64_consts;
}

const tpp_abi_f64_const_t *tpp_rust_compat_abi_f64_consts(size_t *count_out) {
    if (count_out) {
        *count_out = sizeof(k_compat_abi_f64_consts) / sizeof(k_compat_abi_f64_consts[0]);
    }
    return k_compat_abi_f64_consts;
}
