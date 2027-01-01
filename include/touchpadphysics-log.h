#ifndef TOUCHPADPHYSICS_LOG_H
#define TOUCHPADPHYSICS_LOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef TPP_API
#  if defined(_WIN32) || defined(__CYGWIN__)
#    ifdef TPP_BUILDING_SHARED
#      define TPP_API __declspec(dllexport)
#    else
#      define TPP_API
#    endif
#  elif defined(__GNUC__) && __GNUC__ >= 4
#    define TPP_API __attribute__((visibility("default")))
#  else
#    define TPP_API
#  endif
#endif

#define TPP_LOG_RING_CAPACITY   64U
#define TPP_LOG_CONTACT_ID_NONE (-1)

typedef enum {
    TPP_LOG_OFF   = 0,
    TPP_LOG_ERROR = 1,
    TPP_LOG_WARN  = 2,
    TPP_LOG_INFO  = 3,
    TPP_LOG_DEBUG = 4,
    TPP_LOG_TRACE = 5
} tpp_log_level_t;

typedef enum {
    TPP_LOG_SUBSYS_ENGINE   = 1U << 0,
    TPP_LOG_SUBSYS_CONTACTS = 1U << 1,
    TPP_LOG_SUBSYS_SCROLL   = 1U << 2,
    TPP_LOG_SUBSYS_TAP      = 1U << 3,
    TPP_LOG_SUBSYS_GESTURE  = 1U << 4,
    TPP_LOG_SUBSYS_ASSIST   = 1U << 5
} tpp_log_subsystem_t;

#define TPP_LOG_SUBSYS_COUNT    6U
#define TPP_LOG_SUBSYS_ALL \
    (TPP_LOG_SUBSYS_ENGINE | TPP_LOG_SUBSYS_CONTACTS | TPP_LOG_SUBSYS_SCROLL | \
     TPP_LOG_SUBSYS_TAP | TPP_LOG_SUBSYS_GESTURE | TPP_LOG_SUBSYS_ASSIST)

typedef enum {
    /* ENGINE */
    TPP_LOG_CONFIG_REJECTED          = 1,
    TPP_LOG_EVENT_BATCH_OVERFLOW     = 2,
    TPP_LOG_TELEMETRY_WINDOW_CHANGED = 3,
    TPP_LOG_ENGINE_RESET             = 4,
    /* CONTACTS */
    TPP_LOG_PALM_LOCKED              = 5,
    TPP_LOG_THUMB_SUPPRESSED         = 6,
    TPP_LOG_PAIR_SPAN_DROPPED        = 7,
    TPP_LOG_TELEMETRY_CLEARED        = 8,
    TPP_LOG_CONTACT_PROMOTED         = 9,
    /* TAP */
    TPP_LOG_TAP_CANCELLED            = 10,
    TPP_LOG_TAP_VERIFY_WAIT          = 11,
    TPP_LOG_TAP_COMMITTED            = 12,
    TPP_LOG_DWT_SUPPRESSED           = 13,
    /* SCROLL */
    TPP_LOG_MODE_CHANGED             = 14,
    TPP_LOG_SCROLL_MOMENTUM_LAUNCH   = 15,
    TPP_LOG_SCROLL_MOMENTUM_CANCEL   = 16,
    /* GESTURE */
    TPP_LOG_PINCH_CLASSIFIED         = 17,
    TPP_LOG_MULTIFINGER_DRAG_STATE   = 18,
    /* ASSIST */
    TPP_LOG_ASSIST_PROBE_FAIL        = 19,
    TPP_LOG_ASSIST_READ_OK           = 20,
    TPP_LOG_ASSIST_READ_ERR          = 21,
    TPP_LOG_ASSIST_BACKOFF_CHANGED   = 22,
    TPP_LOG_ASSIST_REPROBE           = 23
} tpp_log_kind_t;

typedef enum {
    TPP_LOG_PALM_REASON_EDGE             = 1,
    TPP_LOG_PALM_REASON_SIZE             = 2,
    TPP_LOG_PALM_REASON_ELLIPSE          = 3,
    TPP_LOG_PALM_REASON_PRESSURE         = 4,
    TPP_LOG_PALM_REASON_FW_PALM          = 5,
    TPP_LOG_PALM_REASON_THUMB_RESTING    = 6,
    TPP_LOG_PALM_REASON_THUMB_SOFTBUTTON = 7
} tpp_log_palm_reason_t;

typedef enum {
    TPP_LOG_PROMOTE_EDGE_ESCAPED  = 1,
    TPP_LOG_PROMOTE_EDGE_PAIRED   = 2,
    TPP_LOG_PROMOTE_THUMB_CLEARED = 3
} tpp_log_contact_promote_reason_t;

typedef enum {
    TPP_LOG_TAP_COMMIT_IMMEDIATE      = 1,
    TPP_LOG_TAP_COMMIT_EARLY_RELEASE  = 2,
    TPP_LOG_TAP_COMMIT_VERIFY_TIMEOUT = 3,
    TPP_LOG_TAP_COMMIT_TAPPED_TIMEOUT = 4,
    TPP_LOG_TAP_COMMIT_FLUSHED        = 5
} tpp_log_tap_commit_path_t;

typedef enum {
    TPP_LOG_TAP_CANCEL_PALM       = 1,
    TPP_LOG_TAP_CANCEL_ASYNC_PALM = 2,
    TPP_LOG_TAP_CANCEL_MOVE       = 3,
    TPP_LOG_TAP_CANCEL_DURATION   = 4,
    TPP_LOG_TAP_CANCEL_MOMENTUM   = 5,
    TPP_LOG_TAP_CANCEL_SCROLL     = 6,
    TPP_LOG_TAP_CANCEL_PINCH      = 7,
    TPP_LOG_TAP_CANCEL_BUTTON     = 8,
    TPP_LOG_TAP_CANCEL_CONFIG     = 9
} tpp_log_tap_cancel_reason_t;

typedef enum {
    TPP_LOG_MODE_IDLE             = 0,
    TPP_LOG_MODE_POINTER          = 1,
    TPP_LOG_MODE_TWO_FINGER       = 2,
    TPP_LOG_MODE_EDGE_SCROLL      = 3,
    TPP_LOG_MODE_GESTURE          = 4,
    TPP_LOG_MODE_MULTIFINGER_DRAG = 5
} tpp_log_mode_id_t;

typedef enum {
    TPP_LOG_MF_DRAG_IDLE          = 0,
    TPP_LOG_MF_DRAG_LOCKED_OUT    = 1,
    TPP_LOG_MF_DRAG_ARMED         = 2,
    TPP_LOG_MF_DRAG_ACTIVE        = 3,
    TPP_LOG_MF_DRAG_LIFT_DEBOUNCE = 4,
    TPP_LOG_MF_DRAG_WAIT_RELEASE  = 5,
    TPP_LOG_MF_DRAG_WAIT_RESUME   = 6
} tpp_log_multifinger_drag_state_id_t;

typedef enum {
    TPP_LOG_ASSIST_PROBE_OPEN             = 1,
    TPP_LOG_ASSIST_PROBE_FLOCK            = 2,
    TPP_LOG_ASSIST_PROBE_REG_READ         = 3,
    TPP_LOG_ASSIST_PROBE_UNSUPPORTED_PART = 4,
    TPP_LOG_ASSIST_PROBE_SRAM_INIT        = 5,
    TPP_LOG_ASSIST_PROBE_EVENTFD          = 6,
    TPP_LOG_ASSIST_PROBE_THREAD           = 7,
    TPP_LOG_ASSIST_PROBE_ALLOC            = 8
} tpp_log_assist_probe_step_t;

typedef enum {
    TPP_LOG_ASSIST_ERR_FLOCK_BUSY        = 1,
    TPP_LOG_ASSIST_ERR_IOCTL_FAIL        = 2,
    TPP_LOG_ASSIST_ERR_UNPACK_FAIL       = 3,
    TPP_LOG_ASSIST_ERR_IMPLAUSIBLE_FRAME = 4,
    TPP_LOG_ASSIST_ERR_RESUME_OPEN_FAIL  = 5
} tpp_log_assist_err_reason_t;

typedef struct {
    uint32_t dropped_event_type; /* tpp_event_type_t of the first dropped event */
    uint32_t reserved;           /* always 0 */
} tpp_log_engine_overflow_t;

typedef struct {
    uint64_t observed_tail_ns;
    uint64_t margin_ns;
    uint64_t verify_window_ns;
    uint64_t ceiling_ns;
    bool failed_open;            /* true when observed_tail_ns > ceiling_ns */
    uint8_t reserved[7];         /* always 0 */
} tpp_log_telemetry_window_t;

typedef struct {
    double x_mm;
    double y_mm;
    double major_mm;             /* major_mm (HAS_ELLIPSE), else normalized size (HAS_SIZE), else 0.0 */
    double pressure;
    uint32_t flags;              /* tpp_contact_flags_t bitmask */
    uint16_t reason;             /* tpp_log_palm_reason_t */
    bool from_async_telemetry;   /* true when rejected asynchronously via tpp_push_contact_telemetry */
    uint8_t reserved;            /* always 0 */
} tpp_log_palm_t;

typedef struct {
    double span_mm;
    double max_span_mm;
    int32_t dropped_contact_id;
    int32_t kept_contact_id;
} tpp_log_pair_span_t;

typedef struct {
    uint64_t age_ns;             /* sample_time_ns - touchdown_t_ns, or 0 if unknown */
    float major_mm;
    float minor_mm;
    float pressure;
    float x_mm;                  /* live or touchdown x_mm */
    float y_mm;                  /* live or touchdown y_mm */
    uint32_t flags;              /* sanitized tpp_contact_flags_t */
    bool has_tap_anchor;         /* true if contact_id is still anchored in tap_click */
    uint8_t reserved[7];         /* always 0 */
} tpp_log_telemetry_cleared_t;

typedef struct {
    double x_mm;
    double y_mm;
    uint32_t reason;             /* tpp_log_contact_promote_reason_t */
    uint32_t flags;              /* tpp_contact_flags_t */
} tpp_log_contact_promoted_t;

typedef struct {
    double travel_mm;
    double duration_s;
    uint32_t reason;             /* tpp_log_tap_cancel_reason_t */
    uint32_t fingers;
} tpp_log_tap_cancel_t;

typedef struct {
    uint64_t deadline_ns;
    uint32_t button_code;        /* TPP_BTN_LEFT / RIGHT / MIDDLE */
    uint32_t reserved;           /* always 0 */
} tpp_log_tap_verify_t;

typedef struct {
    float x_mm;                  /* primary anchor touchdown x_mm */
    float y_mm;                  /* primary anchor touchdown y_mm */
    float major_mm;              /* peak major_mm (HAS_ELLIPSE) or peak size (HAS_SIZE) */
    float pressure;              /* peak pressure (HAS_PRESSURE) */
    float travel_mm;             /* max anchor travel across the tap */
    float duration_s;            /* contact duration from touchdown to lift */
    float dt_since_key_s;        /* seconds since last key at touchdown (0.0f if !has_last_key) */
    uint32_t flags;              /* union of tpp_contact_flags_t seen on primary anchor */
    uint32_t button_code;        /* TPP_BTN_LEFT / RIGHT / MIDDLE */
    uint8_t commit_path;         /* tpp_log_tap_commit_path_t */
    uint8_t fingers;             /* tap finger count */
    bool verified;               /* true when all anchors were verified (native or assist) */
    bool has_last_key;           /* true when dt_since_key_s holds a real keystroke delta */
} tpp_log_tap_commit_t;

typedef struct {
    double dt_since_key_s;
} tpp_log_dwt_t;

typedef struct {
    uint32_t from_state;         /* tpp_log_mode_id_t or tpp_log_multifinger_drag_state_id_t */
    uint32_t to_state;           /* tpp_log_mode_id_t or tpp_log_multifinger_drag_state_id_t */
    int32_t fingers;
    uint32_t reserved;           /* always 0 */
} tpp_log_state_change_t;

typedef struct {
    double vx_pt_s;
    double vy_pt_s;
    double speed_pt_s;
    uint32_t reason;             /* tpp_scroll_stop_reason_t on cancel, 0 on launch */
    uint32_t reserved;           /* always 0 */
} tpp_log_momentum_t;

typedef struct {
    double span_delta_mm;
    double angle_deg;
    double centroid_mm;
    double rel_mm;
    bool is_pinch;               /* true = classified as pinch, false = classified as scroll */
    uint8_t reserved[7];         /* always 0 */
} tpp_log_pinch_t;

typedef struct {
    uint32_t step;               /* tpp_log_assist_probe_step_t */
    int32_t os_errno;            /* captured errno (0 if none) */
    uint32_t part_id;
    uint32_t rows;
    uint32_t cols;
    uint32_t reserved;           /* always 0 */
} tpp_log_assist_probe_t;

typedef struct {
    uint64_t duration_ns;
    uint32_t reason;             /* 0 on READ_OK, tpp_log_assist_err_reason_t on READ_ERR */
    int32_t os_errno;            /* captured errno on READ_ERR (0 if none) */
    uint32_t rows_read;
    uint32_t n_blobs;
    uint32_t n_matched;
    uint32_t consecutive_errors;
    uint32_t n_targets;          /* requested targets on READ_OK and READ_ERR */
    uint32_t reserved;           /* always 0 */
} tpp_log_assist_read_t;

typedef struct {
    uint64_t backoff_ns;
    uint32_t consecutive_errors;
    bool in_backoff;
    uint8_t reserved[3];         /* always 0 */
} tpp_log_assist_backoff_t;

typedef struct {
    uint64_t elapsed_ns;
} tpp_log_assist_reprobe_t;

typedef union {
    tpp_log_engine_overflow_t overflow;
    tpp_log_telemetry_window_t telemetry_window;
    tpp_log_palm_t palm;
    tpp_log_pair_span_t pair_span;
    tpp_log_telemetry_cleared_t telemetry_cleared;
    tpp_log_contact_promoted_t contact_promoted;
    tpp_log_tap_cancel_t tap_cancel;
    tpp_log_tap_verify_t tap_verify;
    tpp_log_tap_commit_t tap_commit;
    tpp_log_dwt_t dwt;
    tpp_log_state_change_t state_change;
    tpp_log_momentum_t momentum;
    tpp_log_pinch_t pinch;
    tpp_log_assist_probe_t assist_probe;
    tpp_log_assist_read_t assist_read;
    tpp_log_assist_backoff_t assist_backoff;
    tpp_log_assist_reprobe_t assist_reprobe;
    uint8_t raw[40];             /* locks union size to 40 bytes across versions */
} tpp_log_data_t;

typedef struct {
    uint64_t t_ns;               /* host CLOCK_MONOTONIC ns, or 0 for instantaneous calls */
    uint32_t level;              /* tpp_log_level_t */
    uint32_t subsystem;          /* single tpp_log_subsystem_t bit */
    uint32_t kind;               /* tpp_log_kind_t (0 = empty) */
    int32_t contact_id;          /* matching tpp_contact_t.id, or TPP_LOG_CONTACT_ID_NONE */
    tpp_log_data_t data;         /* 40-byte typed payload union */
} tpp_log_record_t;

/* Per-subsystem diagnostic log severity filter (zero-syscall, stack value type).
 * Zero-initialized memory defaults to TPP_LOG_OFF across all subsystems.
 */
typedef struct {
    uint8_t levels[TPP_LOG_SUBSYS_COUNT]; /* indexed by subsystem bit position (0..5) */
    uint8_t reserved[2];                  /* always 0 */
} tpp_log_filter_t;

/* Pure zero-syscall static string lookups for log enums. Never return NULL. */
TPP_API const char *tpp_log_level_name(uint32_t level);
TPP_API const char *tpp_log_subsystem_name(uint32_t subsystem);
TPP_API const char *tpp_log_kind_name(uint32_t kind);

/* Pure zero-syscall per-subsystem log filter helpers. */
TPP_API void tpp_log_filter_default(tpp_log_filter_t *out);
TPP_API void tpp_log_filter_uniform(uint32_t level, tpp_log_filter_t *out);
TPP_API void tpp_log_filter_parse(const char *spec, tpp_log_filter_t *out);
TPP_API uint32_t tpp_log_filter_level_for(const tpp_log_filter_t *filter, uint32_t subsystem);
TPP_API void tpp_log_filter_effective(const tpp_log_filter_t *filter,
                                      uint32_t min_level,
                                      uint32_t *out_level,
                                      uint32_t *out_subsys_mask);
TPP_API bool tpp_log_filter_allows(const tpp_log_filter_t *filter,
                                   uint32_t level,
                                   uint32_t subsystem);

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(tpp_log_engine_overflow_t) == 8, "tpp_log_engine_overflow_t size");
_Static_assert(offsetof(tpp_log_engine_overflow_t, dropped_event_type) == 0, "tpp_log_engine_overflow_t.dropped_event_type");
_Static_assert(offsetof(tpp_log_engine_overflow_t, reserved) == 4, "tpp_log_engine_overflow_t.reserved");

_Static_assert(sizeof(tpp_log_telemetry_window_t) == 40, "tpp_log_telemetry_window_t size");
_Static_assert(offsetof(tpp_log_telemetry_window_t, observed_tail_ns) == 0, "tpp_log_telemetry_window_t.observed_tail_ns");
_Static_assert(offsetof(tpp_log_telemetry_window_t, margin_ns) == 8, "tpp_log_telemetry_window_t.margin_ns");
_Static_assert(offsetof(tpp_log_telemetry_window_t, verify_window_ns) == 16, "tpp_log_telemetry_window_t.verify_window_ns");
_Static_assert(offsetof(tpp_log_telemetry_window_t, ceiling_ns) == 24, "tpp_log_telemetry_window_t.ceiling_ns");
_Static_assert(offsetof(tpp_log_telemetry_window_t, failed_open) == 32, "tpp_log_telemetry_window_t.failed_open");
_Static_assert(offsetof(tpp_log_telemetry_window_t, reserved) == 33, "tpp_log_telemetry_window_t.reserved");

_Static_assert(sizeof(tpp_log_palm_t) == 40, "tpp_log_palm_t size");
_Static_assert(offsetof(tpp_log_palm_t, x_mm) == 0, "tpp_log_palm_t.x_mm");
_Static_assert(offsetof(tpp_log_palm_t, y_mm) == 8, "tpp_log_palm_t.y_mm");
_Static_assert(offsetof(tpp_log_palm_t, major_mm) == 16, "tpp_log_palm_t.major_mm");
_Static_assert(offsetof(tpp_log_palm_t, pressure) == 24, "tpp_log_palm_t.pressure");
_Static_assert(offsetof(tpp_log_palm_t, flags) == 32, "tpp_log_palm_t.flags");
_Static_assert(offsetof(tpp_log_palm_t, reason) == 36, "tpp_log_palm_t.reason");
_Static_assert(offsetof(tpp_log_palm_t, from_async_telemetry) == 38, "tpp_log_palm_t.from_async_telemetry");
_Static_assert(offsetof(tpp_log_palm_t, reserved) == 39, "tpp_log_palm_t.reserved");

_Static_assert(sizeof(tpp_log_pair_span_t) == 24, "tpp_log_pair_span_t size");
_Static_assert(offsetof(tpp_log_pair_span_t, span_mm) == 0, "tpp_log_pair_span_t.span_mm");
_Static_assert(offsetof(tpp_log_pair_span_t, max_span_mm) == 8, "tpp_log_pair_span_t.max_span_mm");
_Static_assert(offsetof(tpp_log_pair_span_t, dropped_contact_id) == 16, "tpp_log_pair_span_t.dropped_contact_id");
_Static_assert(offsetof(tpp_log_pair_span_t, kept_contact_id) == 20, "tpp_log_pair_span_t.kept_contact_id");

_Static_assert(sizeof(tpp_log_telemetry_cleared_t) == 40, "tpp_log_telemetry_cleared_t size");
_Static_assert(offsetof(tpp_log_telemetry_cleared_t, age_ns) == 0, "tpp_log_telemetry_cleared_t.age_ns");
_Static_assert(offsetof(tpp_log_telemetry_cleared_t, major_mm) == 8, "tpp_log_telemetry_cleared_t.major_mm");
_Static_assert(offsetof(tpp_log_telemetry_cleared_t, minor_mm) == 12, "tpp_log_telemetry_cleared_t.minor_mm");
_Static_assert(offsetof(tpp_log_telemetry_cleared_t, pressure) == 16, "tpp_log_telemetry_cleared_t.pressure");
_Static_assert(offsetof(tpp_log_telemetry_cleared_t, x_mm) == 20, "tpp_log_telemetry_cleared_t.x_mm");
_Static_assert(offsetof(tpp_log_telemetry_cleared_t, y_mm) == 24, "tpp_log_telemetry_cleared_t.y_mm");
_Static_assert(offsetof(tpp_log_telemetry_cleared_t, flags) == 28, "tpp_log_telemetry_cleared_t.flags");
_Static_assert(offsetof(tpp_log_telemetry_cleared_t, has_tap_anchor) == 32, "tpp_log_telemetry_cleared_t.has_tap_anchor");
_Static_assert(offsetof(tpp_log_telemetry_cleared_t, reserved) == 33, "tpp_log_telemetry_cleared_t.reserved");

_Static_assert(sizeof(tpp_log_contact_promoted_t) == 24, "tpp_log_contact_promoted_t size");
_Static_assert(offsetof(tpp_log_contact_promoted_t, x_mm) == 0, "tpp_log_contact_promoted_t.x_mm");
_Static_assert(offsetof(tpp_log_contact_promoted_t, y_mm) == 8, "tpp_log_contact_promoted_t.y_mm");
_Static_assert(offsetof(tpp_log_contact_promoted_t, reason) == 16, "tpp_log_contact_promoted_t.reason");
_Static_assert(offsetof(tpp_log_contact_promoted_t, flags) == 20, "tpp_log_contact_promoted_t.flags");

_Static_assert(sizeof(tpp_log_tap_cancel_t) == 24, "tpp_log_tap_cancel_t size");
_Static_assert(offsetof(tpp_log_tap_cancel_t, travel_mm) == 0, "tpp_log_tap_cancel_t.travel_mm");
_Static_assert(offsetof(tpp_log_tap_cancel_t, duration_s) == 8, "tpp_log_tap_cancel_t.duration_s");
_Static_assert(offsetof(tpp_log_tap_cancel_t, reason) == 16, "tpp_log_tap_cancel_t.reason");
_Static_assert(offsetof(tpp_log_tap_cancel_t, fingers) == 20, "tpp_log_tap_cancel_t.fingers");

_Static_assert(sizeof(tpp_log_tap_verify_t) == 16, "tpp_log_tap_verify_t size");
_Static_assert(offsetof(tpp_log_tap_verify_t, deadline_ns) == 0, "tpp_log_tap_verify_t.deadline_ns");
_Static_assert(offsetof(tpp_log_tap_verify_t, button_code) == 8, "tpp_log_tap_verify_t.button_code");
_Static_assert(offsetof(tpp_log_tap_verify_t, reserved) == 12, "tpp_log_tap_verify_t.reserved");

_Static_assert(sizeof(tpp_log_tap_commit_t) == 40, "tpp_log_tap_commit_t size");
_Static_assert(offsetof(tpp_log_tap_commit_t, x_mm) == 0, "tpp_log_tap_commit_t.x_mm");
_Static_assert(offsetof(tpp_log_tap_commit_t, y_mm) == 4, "tpp_log_tap_commit_t.y_mm");
_Static_assert(offsetof(tpp_log_tap_commit_t, major_mm) == 8, "tpp_log_tap_commit_t.major_mm");
_Static_assert(offsetof(tpp_log_tap_commit_t, pressure) == 12, "tpp_log_tap_commit_t.pressure");
_Static_assert(offsetof(tpp_log_tap_commit_t, travel_mm) == 16, "tpp_log_tap_commit_t.travel_mm");
_Static_assert(offsetof(tpp_log_tap_commit_t, duration_s) == 20, "tpp_log_tap_commit_t.duration_s");
_Static_assert(offsetof(tpp_log_tap_commit_t, dt_since_key_s) == 24, "tpp_log_tap_commit_t.dt_since_key_s");
_Static_assert(offsetof(tpp_log_tap_commit_t, flags) == 28, "tpp_log_tap_commit_t.flags");
_Static_assert(offsetof(tpp_log_tap_commit_t, button_code) == 32, "tpp_log_tap_commit_t.button_code");
_Static_assert(offsetof(tpp_log_tap_commit_t, commit_path) == 36, "tpp_log_tap_commit_t.commit_path");
_Static_assert(offsetof(tpp_log_tap_commit_t, fingers) == 37, "tpp_log_tap_commit_t.fingers");
_Static_assert(offsetof(tpp_log_tap_commit_t, verified) == 38, "tpp_log_tap_commit_t.verified");
_Static_assert(offsetof(tpp_log_tap_commit_t, has_last_key) == 39, "tpp_log_tap_commit_t.has_last_key");

_Static_assert(sizeof(tpp_log_dwt_t) == 8, "tpp_log_dwt_t size");
_Static_assert(offsetof(tpp_log_dwt_t, dt_since_key_s) == 0, "tpp_log_dwt_t.dt_since_key_s");

_Static_assert(sizeof(tpp_log_state_change_t) == 16, "tpp_log_state_change_t size");
_Static_assert(offsetof(tpp_log_state_change_t, from_state) == 0, "tpp_log_state_change_t.from_state");
_Static_assert(offsetof(tpp_log_state_change_t, to_state) == 4, "tpp_log_state_change_t.to_state");
_Static_assert(offsetof(tpp_log_state_change_t, fingers) == 8, "tpp_log_state_change_t.fingers");
_Static_assert(offsetof(tpp_log_state_change_t, reserved) == 12, "tpp_log_state_change_t.reserved");

_Static_assert(sizeof(tpp_log_momentum_t) == 32, "tpp_log_momentum_t size");
_Static_assert(offsetof(tpp_log_momentum_t, vx_pt_s) == 0, "tpp_log_momentum_t.vx_pt_s");
_Static_assert(offsetof(tpp_log_momentum_t, vy_pt_s) == 8, "tpp_log_momentum_t.vy_pt_s");
_Static_assert(offsetof(tpp_log_momentum_t, speed_pt_s) == 16, "tpp_log_momentum_t.speed_pt_s");
_Static_assert(offsetof(tpp_log_momentum_t, reason) == 24, "tpp_log_momentum_t.reason");
_Static_assert(offsetof(tpp_log_momentum_t, reserved) == 28, "tpp_log_momentum_t.reserved");

_Static_assert(sizeof(tpp_log_pinch_t) == 40, "tpp_log_pinch_t size");
_Static_assert(offsetof(tpp_log_pinch_t, span_delta_mm) == 0, "tpp_log_pinch_t.span_delta_mm");
_Static_assert(offsetof(tpp_log_pinch_t, angle_deg) == 8, "tpp_log_pinch_t.angle_deg");
_Static_assert(offsetof(tpp_log_pinch_t, centroid_mm) == 16, "tpp_log_pinch_t.centroid_mm");
_Static_assert(offsetof(tpp_log_pinch_t, rel_mm) == 24, "tpp_log_pinch_t.rel_mm");
_Static_assert(offsetof(tpp_log_pinch_t, is_pinch) == 32, "tpp_log_pinch_t.is_pinch");
_Static_assert(offsetof(tpp_log_pinch_t, reserved) == 33, "tpp_log_pinch_t.reserved");

_Static_assert(sizeof(tpp_log_assist_probe_t) == 24, "tpp_log_assist_probe_t size");
_Static_assert(offsetof(tpp_log_assist_probe_t, step) == 0, "tpp_log_assist_probe_t.step");
_Static_assert(offsetof(tpp_log_assist_probe_t, os_errno) == 4, "tpp_log_assist_probe_t.os_errno");
_Static_assert(offsetof(tpp_log_assist_probe_t, part_id) == 8, "tpp_log_assist_probe_t.part_id");
_Static_assert(offsetof(tpp_log_assist_probe_t, rows) == 12, "tpp_log_assist_probe_t.rows");
_Static_assert(offsetof(tpp_log_assist_probe_t, cols) == 16, "tpp_log_assist_probe_t.cols");
_Static_assert(offsetof(tpp_log_assist_probe_t, reserved) == 20, "tpp_log_assist_probe_t.reserved");

_Static_assert(sizeof(tpp_log_assist_read_t) == 40, "tpp_log_assist_read_t size");
_Static_assert(offsetof(tpp_log_assist_read_t, duration_ns) == 0, "tpp_log_assist_read_t.duration_ns");
_Static_assert(offsetof(tpp_log_assist_read_t, reason) == 8, "tpp_log_assist_read_t.reason");
_Static_assert(offsetof(tpp_log_assist_read_t, os_errno) == 12, "tpp_log_assist_read_t.os_errno");
_Static_assert(offsetof(tpp_log_assist_read_t, rows_read) == 16, "tpp_log_assist_read_t.rows_read");
_Static_assert(offsetof(tpp_log_assist_read_t, n_blobs) == 20, "tpp_log_assist_read_t.n_blobs");
_Static_assert(offsetof(tpp_log_assist_read_t, n_matched) == 24, "tpp_log_assist_read_t.n_matched");
_Static_assert(offsetof(tpp_log_assist_read_t, consecutive_errors) == 28, "tpp_log_assist_read_t.consecutive_errors");
_Static_assert(offsetof(tpp_log_assist_read_t, n_targets) == 32, "tpp_log_assist_read_t.n_targets");
_Static_assert(offsetof(tpp_log_assist_read_t, reserved) == 36, "tpp_log_assist_read_t.reserved");

_Static_assert(sizeof(tpp_log_assist_backoff_t) == 16, "tpp_log_assist_backoff_t size");
_Static_assert(offsetof(tpp_log_assist_backoff_t, backoff_ns) == 0, "tpp_log_assist_backoff_t.backoff_ns");
_Static_assert(offsetof(tpp_log_assist_backoff_t, consecutive_errors) == 8, "tpp_log_assist_backoff_t.consecutive_errors");
_Static_assert(offsetof(tpp_log_assist_backoff_t, in_backoff) == 12, "tpp_log_assist_backoff_t.in_backoff");
_Static_assert(offsetof(tpp_log_assist_backoff_t, reserved) == 13, "tpp_log_assist_backoff_t.reserved");

_Static_assert(sizeof(tpp_log_assist_reprobe_t) == 8, "tpp_log_assist_reprobe_t size");
_Static_assert(offsetof(tpp_log_assist_reprobe_t, elapsed_ns) == 0, "tpp_log_assist_reprobe_t.elapsed_ns");

_Static_assert(sizeof(tpp_log_data_t) == 40, "tpp_log_data_t size");

_Static_assert(sizeof(tpp_log_record_t) == 64, "tpp_log_record_t size");
_Static_assert(offsetof(tpp_log_record_t, t_ns) == 0, "tpp_log_record_t.t_ns");
_Static_assert(offsetof(tpp_log_record_t, level) == 8, "tpp_log_record_t.level");
_Static_assert(offsetof(tpp_log_record_t, subsystem) == 12, "tpp_log_record_t.subsystem");
_Static_assert(offsetof(tpp_log_record_t, kind) == 16, "tpp_log_record_t.kind");
_Static_assert(offsetof(tpp_log_record_t, contact_id) == 20, "tpp_log_record_t.contact_id");
_Static_assert(offsetof(tpp_log_record_t, data) == 24, "tpp_log_record_t.data");

_Static_assert(sizeof(tpp_log_filter_t) == 8, "tpp_log_filter_t size");
_Static_assert(offsetof(tpp_log_filter_t, levels) == 0, "tpp_log_filter_t.levels");
_Static_assert(offsetof(tpp_log_filter_t, reserved) == 6, "tpp_log_filter_t.reserved");
#endif

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_LOG_H */
