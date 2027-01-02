#if defined(TPP_LINUX_HAS_HARDWARE_ASSIST) && TPP_LINUX_HAS_HARDWARE_ASSIST
#include "touchpadphysics-assist.h"
#endif
#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
#include "touchpadphysics-compat.h"
#endif
#include "touchpadphysics-linux.h"

#include "../../abi_check_common.h"

TPP_ABI_ASSERT_U32_ENUM(tpp_linux_error_kind_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_linux_assist_status_t);
TPP_ABI_ASSERT_U32_ENUM(tpp_linux_dispatch_status_t);

static const tpp_abi_field_t k_linux_abi_fields[] = {
    TPP_ABI_FIELD(tpp_linux_device_options_t, width_mm_override),
    TPP_ABI_FIELD(tpp_linux_device_options_t, height_mm_override),
    TPP_ABI_FIELD(tpp_linux_device_options_t, lookback_ns),
    TPP_ABI_FIELD(tpp_linux_device_options_t, vsync_refresh_period_ns),
    TPP_ABI_FIELD(tpp_linux_device_options_t, enable_hardware_assist),
    TPP_ABI_FIELD(tpp_linux_device_options_t, start_disabled),
    TPP_ABI_FIELD(tpp_linux_device_options_t, enable_compat),
    TPP_ABI_FIELD(tpp_linux_device_options_t, reserved),

    TPP_ABI_FIELD(tpp_linux_error_t, kind),
    TPP_ABI_FIELD(tpp_linux_error_t, os_errno),

    TPP_ABI_FIELD(tpp_linux_dispatch_result_t, event_time_ns),
    TPP_ABI_FIELD(tpp_linux_dispatch_result_t, fallback_present_ns),
    TPP_ABI_FIELD(tpp_linux_dispatch_result_t, status),
    TPP_ABI_FIELD(tpp_linux_dispatch_result_t, os_errno),
    TPP_ABI_FIELD(tpp_linux_dispatch_result_t, wake_vsync),
    TPP_ABI_FIELD(tpp_linux_dispatch_result_t, need_vsync_tick),
    TPP_ABI_FIELD(tpp_linux_dispatch_result_t, from_fallback),
    TPP_ABI_FIELD(tpp_linux_dispatch_result_t, reserved),

    TPP_ABI_FIELD(tpp_linux_applied_telemetry_t, applied_t_ns),
    TPP_ABI_FIELD(tpp_linux_applied_telemetry_t, item),
};

static const tpp_abi_u64_const_t k_linux_abi_u64_consts[] = {
    TPP_ABI_U64(TPP_LINUX_EVDEV_RING_CAPACITY),
    TPP_ABI_U64(TPP_LINUX_APPLIED_TELEMETRY_RING_CAPACITY),
    TPP_ABI_U64(TPP_LINUX_ERR_NONE),
    TPP_ABI_U64(TPP_LINUX_ERR_INVALID_ARGS),
    TPP_ABI_U64(TPP_LINUX_ERR_INVALID_CONFIG),
    TPP_ABI_U64(TPP_LINUX_ERR_CLOCK_SETUP_FAILED),
    TPP_ABI_U64(TPP_LINUX_ERR_NOT_A_TOUCHPAD),
    TPP_ABI_U64(TPP_LINUX_ERR_IO),
    TPP_ABI_U64(TPP_LINUX_ERR_EPOLL),
    TPP_ABI_U64(TPP_LINUX_ERR_ALLOC),
    TPP_ABI_U64(TPP_LINUX_ASSIST_OK),
    TPP_ABI_U64(TPP_LINUX_ASSIST_UNSUPPORTED),
    TPP_ABI_U64(TPP_LINUX_ASSIST_NO_PERMISSION),
    TPP_ABI_U64(TPP_LINUX_ASSIST_IO_ERROR),
    TPP_ABI_U64(TPP_LINUX_ASSIST_INVALID_ARGS),
    TPP_ABI_U64(TPP_LINUX_ASSIST_DISABLED),
    TPP_ABI_U64(TPP_LINUX_DISPATCH_OK),
    TPP_ABI_U64(TPP_LINUX_DISPATCH_MORE),
    TPP_ABI_U64(TPP_LINUX_DISPATCH_DEVICE_REMOVED),
    TPP_ABI_U64(TPP_LINUX_DISPATCH_IO_ERROR),
};

const tpp_abi_field_t *tpp_rust_linux_abi_fields(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_linux_abi_fields) / sizeof(k_linux_abi_fields[0]);
    return k_linux_abi_fields;
}

const tpp_abi_u64_const_t *tpp_rust_linux_abi_u64_consts(size_t *count_out) {
    if (count_out) *count_out = sizeof(k_linux_abi_u64_consts) / sizeof(k_linux_abi_u64_consts[0]);
    return k_linux_abi_u64_consts;
}
