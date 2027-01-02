#ifndef TOUCHPADPHYSICS_LINUX_H
#define TOUCHPADPHYSICS_LINUX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics.h"
#include "touchpadphysics-evdev.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_LINUX_EVDEV_RING_CAPACITY             32U
#define TPP_LINUX_APPLIED_TELEMETRY_RING_CAPACITY 32U

typedef struct tpp_linux_device tpp_linux_device_t;

typedef struct {
    double width_mm_override;         /* <= 0.0 keeps kernel-derived width */
    double height_mm_override;        /* <= 0.0 keeps kernel-derived height */
    uint64_t lookback_ns;             /* 0 => TPP_DEFAULT_LOOKBACK_NS */
    uint64_t vsync_refresh_period_ns; /* display refresh period (e.g. 16.67 ms); 0 disables fallback tick pacer */
    bool enable_hardware_assist;      /* default true */
    bool start_disabled;              /* default false (zero-init safe; e.g. DeviceState::Disabled) */
    bool enable_compat;               /* default true (client scroll compatibility layer) */
    uint8_t reserved[5];              /* always 0 */
} tpp_linux_device_options_t;

typedef enum {
    TPP_LINUX_ERR_NONE               = 0,
    TPP_LINUX_ERR_INVALID_ARGS       = 1,
    TPP_LINUX_ERR_INVALID_CONFIG     = 2,
    TPP_LINUX_ERR_CLOCK_SETUP_FAILED = 3,
    TPP_LINUX_ERR_NOT_A_TOUCHPAD     = 4,
    TPP_LINUX_ERR_IO                 = 5,
    TPP_LINUX_ERR_EPOLL              = 6,
    TPP_LINUX_ERR_ALLOC              = 7
} tpp_linux_error_kind_t;

/* Returned by both tpp_linux_device_create() and tpp_linux_device_resume(). */
typedef struct {
    uint32_t kind;    /* tpp_linux_error_kind_t */
    int32_t os_errno; /* positive errno when applicable, else 0 */
} tpp_linux_error_t;

typedef enum {
    TPP_LINUX_ASSIST_OK            = 0,
    TPP_LINUX_ASSIST_UNSUPPORTED   = 1,
    TPP_LINUX_ASSIST_NO_PERMISSION = 2,
    TPP_LINUX_ASSIST_IO_ERROR      = 3,
    TPP_LINUX_ASSIST_INVALID_ARGS  = 4,
    TPP_LINUX_ASSIST_DISABLED      = 5
} tpp_linux_assist_status_t;

typedef enum {
    TPP_LINUX_DISPATCH_OK             = 0,
    TPP_LINUX_DISPATCH_MORE           = 1,
    TPP_LINUX_DISPATCH_DEVICE_REMOVED = 2,
    TPP_LINUX_DISPATCH_IO_ERROR       = 3
} tpp_linux_dispatch_status_t;

typedef struct {
    uint64_t event_time_ns;       /* valid when out->count > 0 or from_fallback == true; 0 otherwise */
    uint64_t fallback_present_ns; /* non-zero when from_fallback == true */
    uint32_t status;              /* tpp_linux_dispatch_status_t */
    int32_t os_errno;             /* positive errno on IO_ERROR, else 0 */
    bool wake_vsync;              /* true on false -> true edge of need_vsync_tick */
    bool need_vsync_tick;         /* current tpp_linux_device_need_vsync_tick() after dispatch */
    bool from_fallback;           /* true when this batch came from the fallback tick pacer timerfd */
    uint8_t reserved[5];          /* always 0 */
} tpp_linux_dispatch_result_t;

typedef struct {
    uint64_t applied_t_ns;
    tpp_contact_telemetry_t item;
} tpp_linux_applied_telemetry_t;

/* Populate default Linux device options. Pass opts_size == sizeof(tpp_linux_device_options_t). */
TPP_API bool tpp_linux_device_options_default(tpp_linux_device_options_t *opts, size_t opts_size);

/* Validate Linux device options. Pass opts_size == sizeof(tpp_linux_device_options_t). */
TPP_API bool tpp_linux_device_options_validate(const tpp_linux_device_options_t *opts,
                                               size_t opts_size);

/* Create a per-touchpad Linux single-fd reactor wrapping a borrowed evdev_fd.
 * The caller retains ownership of evdev_fd and must close it through logind/libseat only
 * after tpp_linux_device_suspend() or tpp_linux_device_destroy().
 * Pass opts == NULL and opts_size == 0 to apply defaults. Pass cfg == NULL for default config.
 */
TPP_API tpp_linux_device_t *tpp_linux_device_create(int evdev_fd,
                                                    const char *evdev_sysname,
                                                    const tpp_linux_device_options_t *opts,
                                                    size_t opts_size,
                                                    const tpp_config_t *cfg,
                                                    tpp_linux_error_t *err_out);

/* Destroy the device and close its internal epoll/timerfd handles without closing evdev_fd. */
TPP_API void tpp_linux_device_destroy(tpp_linux_device_t *dev);

/* Return the single pollable internal epoll fd (or -1 if dev is NULL). */
TPP_API int tpp_linux_device_get_fd(const tpp_linux_device_t *dev);

/* Suspend for VT switch or power sleep: zeroes telemetry latency before pausing assist,
 * clears cached physics flags, removes evdev_fd from internal epoll, disarms fallback pacer,
 * and emits cleanup events into out. Safe to call on an already suspended device.
 */
TPP_API void tpp_linux_device_suspend(tpp_linux_device_t *dev, tpp_event_batch_t *out);

/* Resume after suspend with a freshly opened borrowed new_evdev_fd.
 * Enforces O_NONBLOCK and CLOCK_MONOTONIC, re-syncs MT slots, registers new_evdev_fd in
 * internal epoll, resumes hardware assist, and restores assist latency atomically.
 * On failure, leaves dev suspended and writes err_out (if non-NULL).
 */
TPP_API bool tpp_linux_device_resume(tpp_linux_device_t *dev,
                                     int new_evdev_fd,
                                     tpp_linux_error_t *err_out);

/* Drain pending events from evdev_fd, optional assist_notify_fd, and optional fallback pacer.
 * Call in a loop while result.status == TPP_LINUX_DISPATCH_MORE whenever get_fd() is readable.
 * Accepts out == NULL.
 */
TPP_API tpp_linux_dispatch_result_t tpp_linux_device_dispatch(tpp_linux_device_t *dev,
                                                              tpp_event_batch_t *out);

/* Tick the physics engine on a compositor VBlank, pump hardware assist demand, and push back
 * or disarm the opt-in fallback tick pacer. Accepts out == NULL.
 */
TPP_API bool tpp_linux_device_tick_vsync(tpp_linux_device_t *dev,
                                         uint64_t target_present_ns,
                                         uint64_t now_ns,
                                         tpp_event_batch_t *out);

/* Return true while the device is attached, enabled, and the engine needs VSync ticks. */
TPP_API bool tpp_linux_device_need_vsync_tick(const tpp_linux_device_t *dev);

/* Update the display refresh period used by the opt-in fallback tick pacer (0 disables it). */
TPP_API bool tpp_linux_device_set_refresh_period(tpp_linux_device_t *dev,
                                                 uint64_t refresh_period_ns);

/* Update runtime configuration without resetting active contacts. Accepts out == NULL. */
TPP_API bool tpp_linux_device_set_config(tpp_linux_device_t *dev,
                                         const tpp_config_t *cfg,
                                         tpp_event_batch_t *out);

/* Enable or disable event emission (for example DeviceState::Disabled / DisabledOnExternalMouse).
 * While disabled, evdev_fd is still drained into the slot decoder to prevent kernel buffer
 * overflow. Disabling resets engine/assist and emits cleanup events; re-enabling restores
 * cached physics_flags. Returns need_vsync_tick. Accepts out == NULL.
 */
TPP_API bool tpp_linux_device_set_enabled(tpp_linux_device_t *dev,
                                          bool enabled,
                                          tpp_event_batch_t *out);

/* Return true when device emission is enabled. */
TPP_API bool tpp_linux_device_is_enabled(const tpp_linux_device_t *dev);

/* Forward non-modifier key press timestamp for disable-while-typing. */
TPP_API void tpp_linux_device_notify_typing(tpp_linux_device_t *dev, uint64_t t_ns);

/* Update held semantic physics flags and cache them for SYN_DROPPED recovery. Accepts out == NULL. */
TPP_API bool tpp_linux_device_set_physics_flags(tpp_linux_device_t *dev,
                                                uint32_t flags,
                                                tpp_event_batch_t *out);

/* Cancel active momentum when keyboard focus changes or a surface unmaps.
 * Adapts the outgoing SCROLL_STOP under the active pointer compat policy without
 * changing the hovered pointer client. Accepts out == NULL.
 */
TPP_API bool tpp_linux_device_notify_focus_changed(tpp_linux_device_t *dev,
                                                   tpp_event_batch_t *out);

#ifdef TOUCHPADPHYSICS_COMPAT_H
/* Atomic pointer-focus transition:
 * 1. Cancels active momentum and adapts the outgoing SCROLL_STOP under the OLD policy.
 *    (No-op when idle or no momentum is active.)
 * 2. Resolves client (NULL => flat) via user > system > builtin > cached Wayland PID probe,
 *    switches the compat adapter to the NEW policy, and zeroes fractional residuals.
 * Accepts match_info_out == NULL and out == NULL.
 */
TPP_API bool tpp_linux_device_notify_pointer_focus(tpp_linux_device_t *dev,
                                                   const tpp_compat_client_t *client,
                                                   tpp_compat_match_info_t *match_info_out,
                                                   tpp_event_batch_t *out);

/* Reload /etc/touchpadphysics/compat.conf and $XDG_CONFIG_HOME/touchpadphysics/compat.conf,
 * clear the PID probe cache, and re-resolve the active pointer client.
 */
TPP_API bool tpp_linux_device_reload_compat(tpp_linux_device_t *dev);
#endif

/* Query resolved device geometry and hardware traits for startup logging. */
TPP_API bool tpp_linux_device_get_info(const tpp_linux_device_t *dev, tpp_device_info_t *out);

/* Return attached hardware assist driver name (e.g. "pixart"), or NULL if none attached. */
TPP_API const char *tpp_linux_device_assist_driver_name(const tpp_linux_device_t *dev);

/* Query the startup hardware assist probe status (tpp_linux_assist_status_t) and optional detail record. */
TPP_API bool tpp_linux_device_assist_probe_result(const tpp_linux_device_t *dev,
                                                  uint32_t *status_out,
                                                  tpp_log_record_t *detail_out);

/* Configure unified structured pull-based logging across both engine and hardware assist. */
TPP_API void tpp_linux_device_set_log_filter(tpp_linux_device_t *dev,
                                             uint32_t level,
                                             uint32_t subsystem_mask);

/* Drain up to max_records unified log entries (engine then assist) in FIFO order.
 * Writes true to *more_out (if non-NULL) when unread logs remain in either ring.
 */
TPP_API uint32_t tpp_linux_device_drain_logs(tpp_linux_device_t *dev,
                                             tpp_log_record_t *out_records,
                                             uint32_t max_records,
                                             uint32_t *dropped_out,
                                             bool *more_out);

/* Opt-in lazy capture ring for decoded evdev SYN_REPORT frames (default false). */
TPP_API bool tpp_linux_device_set_evdev_capture(tpp_linux_device_t *dev, bool enabled);
TPP_API uint32_t tpp_linux_device_drain_evdev_frames(tpp_linux_device_t *dev,
                                                     tpp_evdev_frame_t *out_frames,
                                                     uint32_t max_frames,
                                                     uint32_t *dropped_out);

/* Opt-in lazy capture ring for applied hardware telemetry items (default false). */
TPP_API bool tpp_linux_device_set_telemetry_capture(tpp_linux_device_t *dev, bool enabled);
TPP_API uint32_t tpp_linux_device_drain_applied_telemetry(tpp_linux_device_t *dev,
                                                          tpp_linux_applied_telemetry_t *out_records,
                                                          uint32_t max_records,
                                                          uint32_t *dropped_out);

#ifdef TOUCHPADPHYSICS_ASSIST_H
/* Opt-in pass-through to hardware assist raw sensor capture (default false). */
TPP_API bool tpp_linux_device_set_assist_raw_capture(tpp_linux_device_t *dev, bool enabled);
TPP_API uint32_t tpp_linux_device_drain_assist_raw_frames(tpp_linux_device_t *dev,
                                                          tpp_assist_heatmap_frame_t *out_frames,
                                                          uint32_t max_frames,
                                                          uint32_t *dropped_out);
#endif

/* Return true when /sys/class/input/<evdev_sysname> is a non-virtual USB or Bluetooth
 * input device (used by compositors implementing "disable touchpad on external mouse").
 * Rejects NULL, invalid/traversal sysnames, virtual uinput devices (e.g. keyd), and
 * internal buses (I2C, PS/2 i8042, RMI, SPI).
 */
TPP_API bool tpp_linux_sysname_is_external_bus(const char *evdev_sysname);

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(tpp_linux_device_options_t) == 40, "tpp_linux_device_options_t size");
_Static_assert(offsetof(tpp_linux_device_options_t, width_mm_override) == 0,
               "tpp_linux_device_options_t.width_mm_override");
_Static_assert(offsetof(tpp_linux_device_options_t, height_mm_override) == 8,
               "tpp_linux_device_options_t.height_mm_override");
_Static_assert(offsetof(tpp_linux_device_options_t, lookback_ns) == 16,
               "tpp_linux_device_options_t.lookback_ns");
_Static_assert(offsetof(tpp_linux_device_options_t, vsync_refresh_period_ns) == 24,
               "tpp_linux_device_options_t.vsync_refresh_period_ns");
_Static_assert(offsetof(tpp_linux_device_options_t, enable_hardware_assist) == 32,
               "tpp_linux_device_options_t.enable_hardware_assist");
_Static_assert(offsetof(tpp_linux_device_options_t, start_disabled) == 33,
               "tpp_linux_device_options_t.start_disabled");
_Static_assert(offsetof(tpp_linux_device_options_t, enable_compat) == 34,
               "tpp_linux_device_options_t.enable_compat");
_Static_assert(offsetof(tpp_linux_device_options_t, reserved) == 35,
               "tpp_linux_device_options_t.reserved");

_Static_assert(sizeof(tpp_linux_error_t) == 8, "tpp_linux_error_t size");
_Static_assert(offsetof(tpp_linux_error_t, kind) == 0, "tpp_linux_error_t.kind");
_Static_assert(offsetof(tpp_linux_error_t, os_errno) == 4, "tpp_linux_error_t.os_errno");

_Static_assert(sizeof(tpp_linux_dispatch_result_t) == 32, "tpp_linux_dispatch_result_t size");
_Static_assert(offsetof(tpp_linux_dispatch_result_t, event_time_ns) == 0,
               "tpp_linux_dispatch_result_t.event_time_ns");
_Static_assert(offsetof(tpp_linux_dispatch_result_t, fallback_present_ns) == 8,
               "tpp_linux_dispatch_result_t.fallback_present_ns");
_Static_assert(offsetof(tpp_linux_dispatch_result_t, status) == 16,
               "tpp_linux_dispatch_result_t.status");
_Static_assert(offsetof(tpp_linux_dispatch_result_t, os_errno) == 20,
               "tpp_linux_dispatch_result_t.os_errno");
_Static_assert(offsetof(tpp_linux_dispatch_result_t, wake_vsync) == 24,
               "tpp_linux_dispatch_result_t.wake_vsync");
_Static_assert(offsetof(tpp_linux_dispatch_result_t, need_vsync_tick) == 25,
               "tpp_linux_dispatch_result_t.need_vsync_tick");
_Static_assert(offsetof(tpp_linux_dispatch_result_t, from_fallback) == 26,
               "tpp_linux_dispatch_result_t.from_fallback");
_Static_assert(offsetof(tpp_linux_dispatch_result_t, reserved) == 27,
               "tpp_linux_dispatch_result_t.reserved");

_Static_assert(sizeof(tpp_linux_applied_telemetry_t) == 56,
               "tpp_linux_applied_telemetry_t size");
_Static_assert(offsetof(tpp_linux_applied_telemetry_t, applied_t_ns) == 0,
               "tpp_linux_applied_telemetry_t.applied_t_ns");
_Static_assert(offsetof(tpp_linux_applied_telemetry_t, item) == 8,
               "tpp_linux_applied_telemetry_t.item");
#endif

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_LINUX_H */
