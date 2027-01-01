#ifndef TPP_LINUX_LOGIC_H
#define TPP_LINUX_LOGIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics-linux.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TPP_LINUX_PACER_IDLE            = 0,
    TPP_LINUX_PACER_AWAITING_VBLANK = 1,
    TPP_LINUX_PACER_FALLBACK        = 2
} tpp_linux_pacer_state_t;

typedef enum {
    TPP_LINUX_PACER_ACT_NONE           = 0,
    TPP_LINUX_PACER_ACT_DISARM         = 1,
    TPP_LINUX_PACER_ACT_ARM_DELAY      = 2,
    TPP_LINUX_PACER_ACT_TICK_AND_REARM = 3
} tpp_linux_pacer_action_kind_t;

typedef struct {
    tpp_linux_pacer_action_kind_t kind;
    uint64_t delay_ns;
    uint64_t present_ns;
} tpp_linux_pacer_action_t;

typedef struct {
    tpp_linux_pacer_state_t state;
    uint64_t refresh_period_ns;
    uint64_t deadline_ns;
} tpp_linux_pacer_t;

void tpp_linux_apply_device_overrides(tpp_device_info_t *dev_info,
                                      const tpp_linux_device_options_t *opts);

uint64_t tpp_linux_timeval_to_ns(int64_t tv_sec, int64_t tv_usec);

uint64_t tpp_linux_pacer_stale_delay_ns(uint64_t refresh_period_ns);
void tpp_linux_pacer_init(tpp_linux_pacer_t *pacer, uint64_t refresh_period_ns);
tpp_linux_pacer_action_t tpp_linux_pacer_set_refresh_period(tpp_linux_pacer_t *pacer,
                                                            uint64_t refresh_period_ns,
                                                            uint64_t now_ns,
                                                            bool need_vsync_tick);
tpp_linux_pacer_action_t tpp_linux_pacer_sync(tpp_linux_pacer_t *pacer,
                                              uint64_t now_ns,
                                              bool need_vsync_tick);
tpp_linux_pacer_action_t tpp_linux_pacer_on_vblank(tpp_linux_pacer_t *pacer,
                                                   uint64_t now_ns,
                                                   bool keep_ticking);
tpp_linux_pacer_action_t tpp_linux_pacer_on_timer(tpp_linux_pacer_t *pacer,
                                                  uint64_t now_ns,
                                                  bool need_vsync_tick);
tpp_linux_pacer_action_t tpp_linux_pacer_disarm(tpp_linux_pacer_t *pacer);

bool tpp_linux_is_valid_evdev_sysname(const char *sysname);
bool tpp_linux_parse_sysfs_bustype_hex(const char *raw, uint32_t *bustype_out);
bool tpp_linux_is_external_bus_classified(uint32_t bustype, const char *canonical_sysfs_path);

#ifdef __cplusplus
}
#endif

#endif /* TPP_LINUX_LOGIC_H */
