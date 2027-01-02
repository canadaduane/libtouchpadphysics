#include "linux_logic.h"

#include <math.h>
#include <string.h>

static uint64_t add_ns_sat(uint64_t a, uint64_t b) {
    return (b > UINT64_MAX - a) ? UINT64_MAX : (a + b);
}

static uint64_t sub_ns_sat(uint64_t a, uint64_t b) {
    return (a > b) ? (a - b) : 0ULL;
}

static bool is_valid_override_dim(double v) {
    return isfinite(v) && v >= 0.0;
}

bool tpp_linux_device_options_default(tpp_linux_device_options_t *opts, size_t opts_size) {
    if (!opts || opts_size != sizeof(tpp_linux_device_options_t)) return false;
    memset(opts, 0, sizeof(*opts));
    opts->enable_hardware_assist = true;
    opts->start_disabled = false;
    opts->enable_compat = true;
    return true;
}

bool tpp_linux_device_options_validate(const tpp_linux_device_options_t *opts, size_t opts_size) {
    if (!opts || opts_size != sizeof(tpp_linux_device_options_t)) return false;
    if (!is_valid_override_dim(opts->width_mm_override)) return false;
    if (!is_valid_override_dim(opts->height_mm_override)) return false;
    if (opts->lookback_ns > TPP_MAX_LOOKBACK_NS) return false;
    return true;
}

void tpp_linux_apply_device_overrides(tpp_device_info_t *dev_info,
                                      const tpp_linux_device_options_t *opts) {
    if (!dev_info || !opts) return;
    if (isfinite(opts->width_mm_override) && isfinite(opts->height_mm_override) &&
        opts->width_mm_override > 0.0 && opts->height_mm_override > 0.0) {
        dev_info->width_mm = opts->width_mm_override;
        dev_info->height_mm = opts->height_mm_override;
    }
    if (opts->lookback_ns > 0ULL && opts->lookback_ns <= TPP_MAX_LOOKBACK_NS) {
        dev_info->lookback_ns = opts->lookback_ns;
    }
}

uint64_t tpp_linux_timeval_to_ns(int64_t tv_sec, int64_t tv_usec) {
    uint64_t sec = (tv_sec > 0) ? (uint64_t)tv_sec : 0ULL;
    uint64_t usec = (tv_usec > 0) ? (uint64_t)tv_usec : 0ULL;
    uint64_t sec_ns = (sec > UINT64_MAX / 1000000000ULL)
                          ? UINT64_MAX
                          : (sec * 1000000000ULL);
    uint64_t usec_ns = (usec > UINT64_MAX / 1000ULL)
                           ? UINT64_MAX
                           : (usec * 1000ULL);
    return add_ns_sat(sec_ns, usec_ns);
}

uint64_t tpp_linux_pacer_stale_delay_ns(uint64_t refresh_period_ns) {
    if (refresh_period_ns == 0ULL) return 0ULL;
    uint64_t stale_ns;
    if (refresh_period_ns > UINT64_MAX / 5ULL) {
        stale_ns = UINT64_MAX;
    } else {
        stale_ns = (refresh_period_ns * 5ULL) / 4ULL;
    }
    return (stale_ns == 0ULL) ? 1ULL : stale_ns;
}

void tpp_linux_pacer_init(tpp_linux_pacer_t *pacer, uint64_t refresh_period_ns) {
    if (!pacer) return;
    pacer->state = TPP_LINUX_PACER_IDLE;
    pacer->refresh_period_ns = refresh_period_ns;
    pacer->deadline_ns = 0ULL;
}

tpp_linux_pacer_action_t tpp_linux_pacer_disarm(tpp_linux_pacer_t *pacer) {
    tpp_linux_pacer_action_t act = {TPP_LINUX_PACER_ACT_NONE, 0ULL, 0ULL};
    if (!pacer) return act;
    if (pacer->state != TPP_LINUX_PACER_IDLE) {
        pacer->state = TPP_LINUX_PACER_IDLE;
        pacer->deadline_ns = 0ULL;
        act.kind = TPP_LINUX_PACER_ACT_DISARM;
    }
    return act;
}

tpp_linux_pacer_action_t tpp_linux_pacer_set_refresh_period(tpp_linux_pacer_t *pacer,
                                                            uint64_t refresh_period_ns,
                                                            uint64_t now_ns,
                                                            bool need_vsync_tick) {
    tpp_linux_pacer_action_t act = {TPP_LINUX_PACER_ACT_NONE, 0ULL, 0ULL};
    if (!pacer) return act;
    if (pacer->refresh_period_ns == refresh_period_ns) {
        return act;
    }
    pacer->refresh_period_ns = refresh_period_ns;
    if (refresh_period_ns == 0ULL || !need_vsync_tick) {
        return tpp_linux_pacer_disarm(pacer);
    }
    uint64_t delay_ns = (pacer->state == TPP_LINUX_PACER_FALLBACK)
                            ? refresh_period_ns
                            : tpp_linux_pacer_stale_delay_ns(refresh_period_ns);
    if (pacer->state == TPP_LINUX_PACER_IDLE) {
        pacer->state = TPP_LINUX_PACER_AWAITING_VBLANK;
    }
    pacer->deadline_ns = add_ns_sat(now_ns, delay_ns);
    act.kind = TPP_LINUX_PACER_ACT_ARM_DELAY;
    act.delay_ns = delay_ns;
    return act;
}

tpp_linux_pacer_action_t tpp_linux_pacer_sync(tpp_linux_pacer_t *pacer,
                                              uint64_t now_ns,
                                              bool need_vsync_tick) {
    tpp_linux_pacer_action_t act = {TPP_LINUX_PACER_ACT_NONE, 0ULL, 0ULL};
    if (!pacer) return act;
    if (pacer->refresh_period_ns == 0ULL || !need_vsync_tick) {
        return tpp_linux_pacer_disarm(pacer);
    }
    if (pacer->state == TPP_LINUX_PACER_IDLE) {
        uint64_t delay_ns = tpp_linux_pacer_stale_delay_ns(pacer->refresh_period_ns);
        pacer->state = TPP_LINUX_PACER_AWAITING_VBLANK;
        pacer->deadline_ns = add_ns_sat(now_ns, delay_ns);
        act.kind = TPP_LINUX_PACER_ACT_ARM_DELAY;
        act.delay_ns = delay_ns;
    }
    return act;
}

tpp_linux_pacer_action_t tpp_linux_pacer_on_vblank(tpp_linux_pacer_t *pacer,
                                                   uint64_t now_ns,
                                                   bool keep_ticking) {
    tpp_linux_pacer_action_t act = {TPP_LINUX_PACER_ACT_NONE, 0ULL, 0ULL};
    if (!pacer) return act;
    if (pacer->refresh_period_ns == 0ULL || !keep_ticking) {
        return tpp_linux_pacer_disarm(pacer);
    }
    uint64_t delay_ns = tpp_linux_pacer_stale_delay_ns(pacer->refresh_period_ns);
    pacer->state = TPP_LINUX_PACER_AWAITING_VBLANK;
    pacer->deadline_ns = add_ns_sat(now_ns, delay_ns);
    act.kind = TPP_LINUX_PACER_ACT_ARM_DELAY;
    act.delay_ns = delay_ns;
    return act;
}

tpp_linux_pacer_action_t tpp_linux_pacer_on_timer(tpp_linux_pacer_t *pacer,
                                                  uint64_t now_ns,
                                                  bool need_vsync_tick) {
    tpp_linux_pacer_action_t act = {TPP_LINUX_PACER_ACT_NONE, 0ULL, 0ULL};
    if (!pacer) return act;
    if (pacer->refresh_period_ns == 0ULL || !need_vsync_tick ||
        pacer->state == TPP_LINUX_PACER_IDLE) {
        return tpp_linux_pacer_disarm(pacer);
    }
    if (pacer->state == TPP_LINUX_PACER_AWAITING_VBLANK && now_ns < pacer->deadline_ns) {
        uint64_t remaining_ns = sub_ns_sat(pacer->deadline_ns, now_ns);
        act.kind = TPP_LINUX_PACER_ACT_ARM_DELAY;
        act.delay_ns = (remaining_ns == 0ULL) ? 1ULL : remaining_ns;
        return act;
    }
    pacer->state = TPP_LINUX_PACER_FALLBACK;
    uint64_t present_ns = add_ns_sat(now_ns, pacer->refresh_period_ns);
    pacer->deadline_ns = present_ns;
    act.kind = TPP_LINUX_PACER_ACT_TICK_AND_REARM;
    act.present_ns = present_ns;
    act.delay_ns = pacer->refresh_period_ns;
    return act;
}

bool tpp_linux_is_valid_evdev_sysname(const char *sysname) {
    if (!sysname || sysname[0] == '\0') return false;
    size_t len = 0U;
    for (const char *p = sysname; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
        len++;
        if (len > 63U) return false;
    }
    return true;
}

bool tpp_linux_parse_sysfs_bustype_hex(const char *raw, uint32_t *bustype_out) {
    if (!raw || !bustype_out) return false;
    const char *p = raw;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
    }
    bool has_digit = false;
    uint32_t val = 0U;
    while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') {
        unsigned char c = (unsigned char)*p;
        uint32_t d;
        if (c >= '0' && c <= '9') {
            d = (uint32_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            d = 10U + (uint32_t)(c - 'a');
        } else if (c >= 'A' && c <= 'F') {
            d = 10U + (uint32_t)(c - 'A');
        } else {
            return false;
        }
        if (val > (UINT32_MAX - d) / 16U) return false;
        val = (val << 4U) | d;
        has_digit = true;
        p++;
    }
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (!has_digit || *p != '\0') return false;
    *bustype_out = val;
    return true;
}

bool tpp_linux_is_external_bus_classified(uint32_t bustype, const char *canonical_sysfs_path) {
    const uint32_t k_bus_usb = 0x03U;
    const uint32_t k_bus_bluetooth = 0x05U;
    static const char k_virtual_prefix[] = "/sys/devices/virtual/";
    if (bustype != k_bus_usb && bustype != k_bus_bluetooth) return false;
    if (!canonical_sysfs_path || canonical_sysfs_path[0] == '\0') return false;
    if (strncmp(canonical_sysfs_path, k_virtual_prefix, sizeof(k_virtual_prefix) - 1U) == 0) {
        return false;
    }
    return true;
}
