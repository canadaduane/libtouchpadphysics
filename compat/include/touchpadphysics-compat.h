#ifndef TOUCHPADPHYSICS_COMPAT_H
#define TOUCHPADPHYSICS_COMPAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_COMPAT_PROFILE_NAME_MAX  48U
#define TPP_COMPAT_MIN_QUANTIZE_MULT 2U
#define TPP_COMPAT_MAX_QUANTIZE_MULT 128U
#define TPP_COMPAT_MAX_SCALE         100.0

typedef enum {
    TPP_COMPAT_PROTO_ANY     = 0,
    TPP_COMPAT_PROTO_WAYLAND = 1,
    TPP_COMPAT_PROTO_X11     = 2
} tpp_compat_protocol_t;

typedef enum {
    TPP_COMPAT_TIER_DEFAULT = 0, /* implicit flat fallback (no rule or probe matched) */
    TPP_COMPAT_TIER_PROBE   = 1, /* automatic Wayland toolkit probe */
    TPP_COMPAT_TIER_BUILTIN = 2, /* compiled-in unconditional rule */
    TPP_COMPAT_TIER_SYSTEM  = 3, /* /etc/touchpadphysics/compat.conf */
    TPP_COMPAT_TIER_USER    = 4  /* ~/.config/touchpadphysics/compat.conf */
} tpp_compat_tier_t;

typedef enum {
    TPP_COMPAT_SCALE_CONTINUOUS    = 0, /* emit dx * scale directly */
    TPP_COMPAT_SCALE_QUANTIZED_INT = 1  /* emit wl_fixed_t-safe integer steps for truncating clients */
} tpp_compat_scale_mode_t;

typedef enum {
    TPP_COMPAT_STOP_NORMAL         = 0, /* emit axis_stop + hold cancel as core requests */
    TPP_COMPAT_STOP_NO_HOLD_CANCEL = 1, /* emit axis_stop, omit cancelled hold */
    TPP_COMPAT_STOP_SUPPRESS       = 2  /* omit both axis_stop and cancelled hold */
} tpp_compat_stop_mode_t;

typedef struct {
    double scale;                   /* (0.0, 100.0], default 1.0 (user-facing speed relative to 1:1) */
    uint32_t scale_mode;            /* tpp_compat_scale_mode_t */
    uint32_t client_int_multiplier; /* 0 for CONTINUOUS; [2, 128] for QUANTIZED_INT */
    uint32_t stop_mode;             /* tpp_compat_stop_mode_t */
    uint32_t reserved;              /* always 0 */
} tpp_compat_policy_t;

typedef struct {
    uint32_t protocol;              /* tpp_compat_protocol_t (WAYLAND or X11) */
    int32_t pid;                    /* Wayland SO_PEERCRED host PID (<= 0 unknown; ignored for X11) */
    const char *app_id;             /* Wayland app_id or X11 WM_CLASS class (nullable) */
    const char *wm_instance;        /* X11 WM_CLASS instance (nullable; unused on Wayland) */
} tpp_compat_client_t;

typedef struct {
    tpp_compat_policy_t policy;
    uint32_t tier;                  /* tpp_compat_tier_t */
    uint32_t reserved;              /* always 0 */
    char profile_name[TPP_COMPAT_PROFILE_NAME_MAX]; /* NUL-terminated */
} tpp_compat_match_info_t;

typedef struct {
    tpp_compat_policy_t policy;
    double accum_x;
    double accum_y;
} tpp_compat_adapter_t;

typedef struct {
    bool emit_horizontal;
    bool emit_vertical;
    bool emit_hold_cancel;
    uint8_t reserved[5];
} tpp_compat_stop_result_t;

typedef struct {
    uint32_t line_number;           /* 1-based line of first error, 0 if ok */
    uint32_t rejected_lines;        /* count of invalid/skipped lines or blocks */
} tpp_compat_parse_result_t;

/* Pure streaming toolkit-soname classifier state (fed mapped paths by OS shells). */
typedef struct {
    bool saw_gecko;
    bool saw_webkit2gtk_4;
    bool saw_webkitgtk_6;
    uint8_t reserved[5];
} tpp_compat_soname_scan_t;

typedef struct tpp_compat_table tpp_compat_table_t;

/* Return the default 1:1 pass-through policy. */
TPP_API tpp_compat_policy_t tpp_compat_policy_flat(void);

/* Validate policy fields, bounds, and mode invariants. */
TPP_API bool tpp_compat_policy_validate(const tpp_compat_policy_t *policy);

/* Create a rule table, optionally preloaded with built-in profiles and unconditional rules. */
TPP_API tpp_compat_table_t *tpp_compat_table_create(bool include_builtins);

/* Destroy a rule table. Safe on NULL. */
TPP_API void tpp_compat_table_destroy(tpp_compat_table_t *table);

/* Parse INI-section profiles and [match] blocks from UTF-8 text into a file tier.
 * Only TPP_COMPAT_TIER_SYSTEM and TPP_COMPAT_TIER_USER are accepted; other tiers fail closed.
 * Returns false on invalid arguments or allocation failure. Invalid lines are skipped and
 * counted in parse_result_out (if non-NULL) while valid entries are applied.
 */
TPP_API bool tpp_compat_table_load_text(tpp_compat_table_t *table,
                                        uint32_t tier,
                                        const char *text,
                                        size_t text_len,
                                        tpp_compat_parse_result_t *parse_result_out);

/* Look up a named profile in the table (highest-priority definition wins). */
TPP_API bool tpp_compat_table_find_profile(const tpp_compat_table_t *table,
                                           const char *name,
                                           tpp_compat_policy_t *policy_out);

/* Resolve explicit rules (user > system > builtin) for client.
 * Returns true when an explicit rule matched, or false with the implicit flat policy when no
 * explicit rule matched (signaling OS shells that an automatic Wayland toolkit probe may run).
 */
TPP_API bool tpp_compat_table_resolve(const tpp_compat_table_t *table,
                                      const tpp_compat_client_t *client,
                                      tpp_compat_policy_t *policy_out,
                                      tpp_compat_match_info_t *match_info_out);

/* Initialize a streaming toolkit-soname scan state. */
TPP_API void tpp_compat_soname_scan_init(tpp_compat_soname_scan_t *scan);

/* Feed one mapped file path (e.g. from /proc/<pid>/maps) into the soname classifier. */
TPP_API void tpp_compat_soname_scan_feed_path(tpp_compat_soname_scan_t *scan,
                                              const char *path,
                                              size_t path_len);

/* Resolve a completed soname scan against table profiles (nullable table uses built-in defaults).
 * Returns true if a non-flat toolkit policy was selected, or false for flat/Gecko pass-through.
 */
TPP_API bool tpp_compat_soname_scan_resolve(const tpp_compat_soname_scan_t *scan,
                                            const tpp_compat_table_t *table,
                                            tpp_compat_policy_t *policy_out,
                                            tpp_compat_match_info_t *match_info_out);

/* Initialize a per-seat scroll adapter with the flat policy and zero residuals. */
TPP_API void tpp_compat_adapter_init(tpp_compat_adapter_t *adapter);

/* Update the adapter's active policy (falls back to flat on NULL/invalid).
 * Zeroes fractional residuals whenever the policy changes.
 */
TPP_API bool tpp_compat_adapter_set_policy(tpp_compat_adapter_t *adapter,
                                           const tpp_compat_policy_t *policy);

/* Clear fractional residuals while keeping the active policy intact. */
TPP_API void tpp_compat_adapter_reset(tpp_compat_adapter_t *adapter);

/* Transform one WL_POINTER_AXIS_SOURCE_FINGER scroll delta pair.
 * Returns true when at least one output axis is non-zero; returns false when sub-pixel
 * quantization holds both axes in the residual accumulator.
 */
TPP_API bool tpp_compat_adapter_step_scroll(tpp_compat_adapter_t *adapter,
                                            double dx,
                                            double dy,
                                            double *out_dx,
                                            double *out_dy);

/* Transform one SCROLL_STOP event and clear stopped-axis fractional residuals. */
TPP_API void tpp_compat_adapter_step_stop(tpp_compat_adapter_t *adapter,
                                          bool horizontal,
                                          bool vertical,
                                          bool suppress_client_fling,
                                          tpp_compat_stop_result_t *out_stop);

/* Adapt all TPP_EVENT_SCROLL and TPP_EVENT_SCROLL_STOP entries in batch in place.
 * Preserves non-scroll events, ordering barriers, overflow, and need_vsync_tick.
 */
TPP_API void tpp_compat_adapter_apply_batch(tpp_compat_adapter_t *adapter,
                                            tpp_event_batch_t *batch);

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(tpp_compat_policy_t) == 24, "tpp_compat_policy_t size");
_Static_assert(offsetof(tpp_compat_policy_t, scale) == 0, "tpp_compat_policy_t.scale");
_Static_assert(offsetof(tpp_compat_policy_t, scale_mode) == 8, "tpp_compat_policy_t.scale_mode");
_Static_assert(offsetof(tpp_compat_policy_t, client_int_multiplier) == 12,
               "tpp_compat_policy_t.client_int_multiplier");
_Static_assert(offsetof(tpp_compat_policy_t, stop_mode) == 16, "tpp_compat_policy_t.stop_mode");
_Static_assert(offsetof(tpp_compat_policy_t, reserved) == 20, "tpp_compat_policy_t.reserved");

_Static_assert(offsetof(tpp_compat_client_t, protocol) == 0, "tpp_compat_client_t.protocol");
_Static_assert(offsetof(tpp_compat_client_t, pid) == 4, "tpp_compat_client_t.pid");
_Static_assert(offsetof(tpp_compat_client_t, app_id) == 8, "tpp_compat_client_t.app_id");

_Static_assert(sizeof(tpp_compat_match_info_t) == 80, "tpp_compat_match_info_t size");
_Static_assert(offsetof(tpp_compat_match_info_t, policy) == 0, "tpp_compat_match_info_t.policy");
_Static_assert(offsetof(tpp_compat_match_info_t, tier) == 24, "tpp_compat_match_info_t.tier");
_Static_assert(offsetof(tpp_compat_match_info_t, reserved) == 28,
               "tpp_compat_match_info_t.reserved");
_Static_assert(offsetof(tpp_compat_match_info_t, profile_name) == 32,
               "tpp_compat_match_info_t.profile_name");

_Static_assert(sizeof(tpp_compat_adapter_t) == 40, "tpp_compat_adapter_t size");
_Static_assert(offsetof(tpp_compat_adapter_t, policy) == 0, "tpp_compat_adapter_t.policy");
_Static_assert(offsetof(tpp_compat_adapter_t, accum_x) == 24, "tpp_compat_adapter_t.accum_x");
_Static_assert(offsetof(tpp_compat_adapter_t, accum_y) == 32, "tpp_compat_adapter_t.accum_y");

_Static_assert(sizeof(tpp_compat_stop_result_t) == 8, "tpp_compat_stop_result_t size");
_Static_assert(offsetof(tpp_compat_stop_result_t, emit_horizontal) == 0,
               "tpp_compat_stop_result_t.emit_horizontal");
_Static_assert(offsetof(tpp_compat_stop_result_t, emit_vertical) == 1,
               "tpp_compat_stop_result_t.emit_vertical");
_Static_assert(offsetof(tpp_compat_stop_result_t, emit_hold_cancel) == 2,
               "tpp_compat_stop_result_t.emit_hold_cancel");
_Static_assert(offsetof(tpp_compat_stop_result_t, reserved) == 3,
               "tpp_compat_stop_result_t.reserved");

_Static_assert(sizeof(tpp_compat_parse_result_t) == 8, "tpp_compat_parse_result_t size");
_Static_assert(offsetof(tpp_compat_parse_result_t, line_number) == 0,
               "tpp_compat_parse_result_t.line_number");
_Static_assert(offsetof(tpp_compat_parse_result_t, rejected_lines) == 4,
               "tpp_compat_parse_result_t.rejected_lines");

_Static_assert(sizeof(tpp_compat_soname_scan_t) == 8, "tpp_compat_soname_scan_t size");
_Static_assert(offsetof(tpp_compat_soname_scan_t, saw_gecko) == 0,
               "tpp_compat_soname_scan_t.saw_gecko");
_Static_assert(offsetof(tpp_compat_soname_scan_t, saw_webkit2gtk_4) == 1,
               "tpp_compat_soname_scan_t.saw_webkit2gtk_4");
_Static_assert(offsetof(tpp_compat_soname_scan_t, saw_webkitgtk_6) == 2,
               "tpp_compat_soname_scan_t.saw_webkitgtk_6");
_Static_assert(offsetof(tpp_compat_soname_scan_t, reserved) == 3,
               "tpp_compat_soname_scan_t.reserved");
#endif

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_COMPAT_H */
