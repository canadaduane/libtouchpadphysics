#include "touchpadphysics-trace.h"

#include "../../abi_check_common.h"

static const tpp_abi_field_t k_trace_abi_fields[] = {
    TPP_ABI_FIELD(tpp_trace_heatmap_geom_t, rows),
    TPP_ABI_FIELD(tpp_trace_heatmap_geom_t, cols),
    TPP_ABI_FIELD(tpp_trace_heatmap_geom_t, width_mm),
    TPP_ABI_FIELD(tpp_trace_heatmap_geom_t, height_mm),
    TPP_ABI_FIELD(tpp_trace_heatmap_geom_t, origin_top_left),
    TPP_ABI_FIELD(tpp_trace_heatmap_geom_t, reserved),

    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, t_start_ns),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, t_end_ns),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, geom),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, rows_read),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, decoded_cells),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, n_blobs),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, n_matched),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, n_targets),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, n_cells),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, is_reprobe),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, reserved),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, targets),
    TPP_ABI_FIELD(tpp_trace_heatmap_frame_t, cells),

    TPP_ABI_FIELD(tpp_trace_device_meta_t, sysname),
    TPP_ABI_FIELD(tpp_trace_device_meta_t, name),
    TPP_ABI_FIELD(tpp_trace_device_meta_t, assist_driver),
    TPP_ABI_FIELD(tpp_trace_device_meta_t, dev_info),
    TPP_ABI_FIELD(tpp_trace_device_meta_t, config),
    TPP_ABI_FIELD(tpp_trace_device_meta_t, heatmap_geom),
    TPP_ABI_FIELD(tpp_trace_device_meta_t, has_heatmap_geom),
    TPP_ABI_FIELD(tpp_trace_device_meta_t, reserved),

    TPP_ABI_FIELD(tpp_trace_stats_t, entry_count),
    TPP_ABI_FIELD(tpp_trace_stats_t, approx_bytes),
    TPP_ABI_FIELD(tpp_trace_stats_t, evicted_count),
};

static const tpp_abi_u64_const_t k_trace_abi_u64_consts[] = {
    TPP_ABI_U64(TPP_TRACE_SCHEMA_VERSION),
    TPP_ABI_U64(TPP_TRACE_DEFAULT_WINDOW_SECS),
    TPP_ABI_U64(TPP_TRACE_MIN_WINDOW_SECS),
    TPP_ABI_U64(TPP_TRACE_MAX_WINDOW_SECS),
    TPP_ABI_U64(TPP_TRACE_DEFAULT_MAX_BYTES),
    TPP_ABI_U64(TPP_TRACE_MIN_MAX_BYTES),
    TPP_ABI_U64(TPP_TRACE_MAX_NOTE_LEN),
};

const tpp_abi_field_t *tpp_rust_trace_abi_fields(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_trace_abi_fields) / sizeof(k_trace_abi_fields[0]);
    return k_trace_abi_fields;
}

const tpp_abi_u64_const_t *tpp_rust_trace_abi_u64_consts(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_trace_abi_u64_consts) / sizeof(k_trace_abi_u64_consts[0]);
    return k_trace_abi_u64_consts;
}
