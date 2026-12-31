#include "touchpadphysics-assist.h"

#include "../../abi_check_common.h"

_Static_assert(sizeof(tpp_assist_probe_status_t) == sizeof(uint32_t),
               "tpp_assist_probe_status_t size must match Rust u32");
_Static_assert(_Alignof(tpp_assist_probe_status_t) == _Alignof(uint32_t),
               "tpp_assist_probe_status_t alignment must match Rust u32");

static const tpp_abi_field_t k_hw_abi_fields[] = {
    TPP_ABI_FIELD(tpp_heatmap_geometry_t, rows),
    TPP_ABI_FIELD(tpp_heatmap_geometry_t, cols),
    TPP_ABI_FIELD(tpp_heatmap_geometry_t, width_mm),
    TPP_ABI_FIELD(tpp_heatmap_geometry_t, height_mm),
    TPP_ABI_FIELD(tpp_heatmap_geometry_t, origin_top_left),
    TPP_ABI_FIELD(tpp_heatmap_geometry_t, reserved),

    TPP_ABI_FIELD(tpp_heatmap_params_t, cell_threshold),
    TPP_ABI_FIELD(tpp_heatmap_params_t, saddle_ratio),
    TPP_ABI_FIELD(tpp_heatmap_params_t, reference_peak),
    TPP_ABI_FIELD(tpp_heatmap_params_t, match_radius_mm),

    TPP_ABI_FIELD(tpp_assist_timing_params_t, initial_estimate_ns),
    TPP_ABI_FIELD(tpp_assist_timing_params_t, budget_margin_ns),
    TPP_ABI_FIELD(tpp_assist_timing_params_t, backoff_base_ns),
    TPP_ABI_FIELD(tpp_assist_timing_params_t, backoff_max_ns),
    TPP_ABI_FIELD(tpp_assist_timing_params_t, reprobe_interval_ns),
    TPP_ABI_FIELD(tpp_assist_timing_params_t, error_backoff_threshold),
    TPP_ABI_FIELD(tpp_assist_timing_params_t, reserved),

    TPP_ABI_FIELD(tpp_assist_options_t, heatmap),
    TPP_ABI_FIELD(tpp_assist_options_t, timing),
    TPP_ABI_FIELD(tpp_assist_options_t, partial_row_margin),
    TPP_ABI_FIELD(tpp_assist_options_t, allow_partial_reads),
    TPP_ABI_FIELD(tpp_assist_options_t, reserved),

    TPP_ABI_FIELD(tpp_assist_probe_result_t, status),
    TPP_ABI_FIELD(tpp_assist_probe_result_t, reserved),
    TPP_ABI_FIELD(tpp_assist_probe_result_t, detail),

    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, t_start_ns),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, t_end_ns),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, geom),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, rows_read),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, decoded_cells),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, n_targets),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, n_blobs),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, n_matched),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, is_reprobe),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, reserved),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, targets),
    TPP_ABI_FIELD(tpp_assist_heatmap_frame_t, cells),
};

static const tpp_abi_u64_const_t k_hw_abi_u64_consts[] = {
    TPP_ABI_U64(TPP_HEATMAP_MAX_CELLS),
    TPP_ABI_U64(TPP_ASSIST_RAW_RING_CAPACITY),
    TPP_ABI_U64(TPP_ASSIST_PROBE_UNSUPPORTED),
    TPP_ABI_U64(TPP_ASSIST_PROBE_NO_PERMISSION),
    TPP_ABI_U64(TPP_ASSIST_PROBE_IO_ERROR),
    TPP_ABI_U64(TPP_ASSIST_PROBE_INVALID_ARGS),
};

const tpp_abi_field_t *tpp_rust_hw_abi_fields(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_hw_abi_fields) / sizeof(k_hw_abi_fields[0]);
    return k_hw_abi_fields;
}

const tpp_abi_u64_const_t *tpp_rust_hw_abi_u64_consts(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_hw_abi_u64_consts) / sizeof(k_hw_abi_u64_consts[0]);
    return k_hw_abi_u64_consts;
}
