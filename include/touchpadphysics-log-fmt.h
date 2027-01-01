#ifndef TOUCHPADPHYSICS_LOG_FMT_H
#define TOUCHPADPHYSICS_LOG_FMT_H

/* Optional header-only snprintf formatter for C/C++ compositor shells.
 * Never included by libtouchpadphysics.so so the core stays free of stdio imports.
 */

#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

static inline const char *tpp_log_palm_reason_name(uint32_t reason) {
    switch (reason) {
    case TPP_LOG_PALM_REASON_EDGE:             return "edge";
    case TPP_LOG_PALM_REASON_SIZE:             return "size";
    case TPP_LOG_PALM_REASON_ELLIPSE:          return "ellipse";
    case TPP_LOG_PALM_REASON_PRESSURE:         return "pressure";
    case TPP_LOG_PALM_REASON_FW_PALM:          return "fw_palm";
    case TPP_LOG_PALM_REASON_THUMB_RESTING:    return "thumb_resting";
    case TPP_LOG_PALM_REASON_THUMB_SOFTBUTTON: return "thumb_softbutton";
    default:                                   return "unknown";
    }
}

static inline const char *tpp_log_contact_promote_reason_name(uint32_t reason) {
    switch (reason) {
    case TPP_LOG_PROMOTE_EDGE_ESCAPED:  return "edge_escaped";
    case TPP_LOG_PROMOTE_EDGE_PAIRED:   return "edge_paired";
    case TPP_LOG_PROMOTE_THUMB_CLEARED: return "thumb_cleared";
    default:                            return "unknown";
    }
}

static inline const char *tpp_log_tap_commit_path_name(uint32_t path) {
    switch (path) {
    case TPP_LOG_TAP_COMMIT_IMMEDIATE:      return "immediate";
    case TPP_LOG_TAP_COMMIT_EARLY_RELEASE:  return "early_release";
    case TPP_LOG_TAP_COMMIT_VERIFY_TIMEOUT: return "verify_timeout";
    case TPP_LOG_TAP_COMMIT_TAPPED_TIMEOUT: return "tapped_timeout";
    case TPP_LOG_TAP_COMMIT_FLUSHED:        return "flushed";
    default:                                return "unknown";
    }
}

static inline const char *tpp_log_tap_cancel_reason_name(uint32_t reason) {
    switch (reason) {
    case TPP_LOG_TAP_CANCEL_PALM:       return "palm";
    case TPP_LOG_TAP_CANCEL_ASYNC_PALM: return "async_palm";
    case TPP_LOG_TAP_CANCEL_MOVE:       return "move";
    case TPP_LOG_TAP_CANCEL_DURATION:   return "duration";
    case TPP_LOG_TAP_CANCEL_MOMENTUM:   return "momentum";
    case TPP_LOG_TAP_CANCEL_SCROLL:     return "scroll";
    case TPP_LOG_TAP_CANCEL_PINCH:      return "pinch";
    case TPP_LOG_TAP_CANCEL_BUTTON:     return "button";
    case TPP_LOG_TAP_CANCEL_CONFIG:     return "config";
    default:                            return "unknown";
    }
}

static inline const char *tpp_log_mode_id_name(uint32_t mode) {
    switch (mode) {
    case TPP_LOG_MODE_IDLE:             return "IDLE";
    case TPP_LOG_MODE_POINTER:          return "POINTER";
    case TPP_LOG_MODE_TWO_FINGER:       return "TWO_FINGER";
    case TPP_LOG_MODE_EDGE_SCROLL:      return "EDGE_SCROLL";
    case TPP_LOG_MODE_GESTURE:          return "GESTURE";
    case TPP_LOG_MODE_MULTIFINGER_DRAG: return "MULTIFINGER_DRAG";
    default:                            return "UNKNOWN";
    }
}

static inline const char *tpp_log_multifinger_drag_state_name(uint32_t state) {
    switch (state) {
    case TPP_LOG_MF_DRAG_IDLE:          return "IDLE";
    case TPP_LOG_MF_DRAG_LOCKED_OUT:    return "LOCKED_OUT";
    case TPP_LOG_MF_DRAG_ARMED:         return "ARMED";
    case TPP_LOG_MF_DRAG_ACTIVE:        return "ACTIVE";
    case TPP_LOG_MF_DRAG_LIFT_DEBOUNCE: return "LIFT_DEBOUNCE";
    case TPP_LOG_MF_DRAG_WAIT_RELEASE:  return "WAIT_RELEASE";
    case TPP_LOG_MF_DRAG_WAIT_RESUME:   return "WAIT_RESUME";
    default:                            return "UNKNOWN";
    }
}

static inline const char *tpp_log_assist_probe_step_name(uint32_t step) {
    switch (step) {
    case TPP_LOG_ASSIST_PROBE_OPEN:             return "open";
    case TPP_LOG_ASSIST_PROBE_FLOCK:            return "flock";
    case TPP_LOG_ASSIST_PROBE_REG_READ:         return "reg_read";
    case TPP_LOG_ASSIST_PROBE_UNSUPPORTED_PART: return "unsupported_part";
    case TPP_LOG_ASSIST_PROBE_SRAM_INIT:        return "sram_init";
    case TPP_LOG_ASSIST_PROBE_EVENTFD:          return "eventfd";
    case TPP_LOG_ASSIST_PROBE_THREAD:           return "thread";
    case TPP_LOG_ASSIST_PROBE_ALLOC:            return "alloc";
    default:                                    return "unknown";
    }
}

static inline const char *tpp_log_assist_err_reason_name(uint32_t reason) {
    switch (reason) {
    case TPP_LOG_ASSIST_ERR_FLOCK_BUSY:        return "flock_busy";
    case TPP_LOG_ASSIST_ERR_IOCTL_FAIL:        return "ioctl_fail";
    case TPP_LOG_ASSIST_ERR_UNPACK_FAIL:       return "unpack_fail";
    case TPP_LOG_ASSIST_ERR_IMPLAUSIBLE_FRAME: return "implausible_frame";
    case TPP_LOG_ASSIST_ERR_RESUME_OPEN_FAIL:  return "resume_open_fail";
    default:                                   return "unknown";
    }
}

static inline const char *tpp_log_scroll_stop_reason_name(uint32_t reason) {
    switch (reason) {
    case TPP_SCROLL_STOP_NATURAL:      return "natural";
    case TPP_SCROLL_STOP_TOUCH_CAUGHT: return "touch_caught";
    case TPP_SCROLL_STOP_CANCELLED:    return "cancelled";
    default:                           return "unknown";
    }
}

static inline void tpp_log_fmt_advance(char **tail, size_t *rem, int written) {
    if (written <= 0 || *rem <= 1U) return;
    size_t adv = ((size_t)written < *rem) ? (size_t)written : (*rem - 1U);
    *tail += adv;
    *rem -= adv;
}

static inline const char *tpp_log_fmt_bool(bool value, bool numeric) {
    if (numeric) {
        return value ? "1" : "0";
    }
    return value ? "true" : "false";
}

static inline int tpp_log_record_format_impl(const tpp_log_record_t *rec,
                                             char *buf,
                                             size_t cap,
                                             bool with_header) {
    if (!rec || !buf || cap == 0U) return -1;

    const char *lvl = tpp_log_level_name(rec->level);
    const char *sub = tpp_log_subsystem_name(rec->subsystem);
    const char *knd = tpp_log_kind_name(rec->kind);

    int prefix_len;
    if (with_header) {
        if (rec->contact_id != TPP_LOG_CONTACT_ID_NONE) {
            prefix_len = snprintf(buf, cap, "[%s][%s] %s cid=%" PRId32,
                                  lvl, sub, knd, rec->contact_id);
        } else {
            prefix_len = snprintf(buf, cap, "[%s][%s] %s", lvl, sub, knd);
        }
    } else {
        if (rec->contact_id != TPP_LOG_CONTACT_ID_NONE) {
            prefix_len = snprintf(buf, cap, "cid=%" PRId32 " %s", rec->contact_id, knd);
        } else {
            prefix_len = snprintf(buf, cap, "%s", knd);
        }
    }
    if (prefix_len < 0) return -1;

    char *tail = buf;
    size_t rem = cap;
    tpp_log_fmt_advance(&tail, &rem, prefix_len);
    int extra = 0;

    switch (rec->kind) {
    case TPP_LOG_CONFIG_REJECTED:
    case TPP_LOG_ENGINE_RESET:
        extra = 0;
        break;
    case TPP_LOG_EVENT_BATCH_OVERFLOW:
        extra = snprintf(tail, rem, " dropped_event_type=%" PRIu32,
                         rec->data.overflow.dropped_event_type);
        break;
    case TPP_LOG_TELEMETRY_WINDOW_CHANGED:
        extra = snprintf(tail, rem,
                         " tail_ns=%" PRIu64 " margin_ns=%" PRIu64
                         " window_ns=%" PRIu64 " ceiling_ns=%" PRIu64 " failed_open=%s",
                         rec->data.telemetry_window.observed_tail_ns,
                         rec->data.telemetry_window.margin_ns,
                         rec->data.telemetry_window.verify_window_ns,
                         rec->data.telemetry_window.ceiling_ns,
                         tpp_log_fmt_bool(rec->data.telemetry_window.failed_open, with_header));
        break;
    case TPP_LOG_PALM_LOCKED:
        extra = snprintf(tail, rem,
                         " reason=%s async=%s x=%.2f y=%.2f major=%.2f pressure=%.3f flags=0x%" PRIx32,
                         tpp_log_palm_reason_name(rec->data.palm.reason),
                         tpp_log_fmt_bool(rec->data.palm.from_async_telemetry, with_header),
                         rec->data.palm.x_mm,
                         rec->data.palm.y_mm,
                         rec->data.palm.major_mm,
                         rec->data.palm.pressure,
                         rec->data.palm.flags);
        break;
    case TPP_LOG_THUMB_SUPPRESSED:
        extra = snprintf(tail, rem,
                         " reason=%s x=%.2f y=%.2f major=%.2f pressure=%.3f flags=0x%" PRIx32,
                         tpp_log_palm_reason_name(rec->data.palm.reason),
                         rec->data.palm.x_mm,
                         rec->data.palm.y_mm,
                         rec->data.palm.major_mm,
                         rec->data.palm.pressure,
                         rec->data.palm.flags);
        break;
    case TPP_LOG_PAIR_SPAN_DROPPED:
        extra = snprintf(tail, rem,
                         " span=%.2f max=%.2f dropped=%" PRId32 " kept=%" PRId32,
                         rec->data.pair_span.span_mm,
                         rec->data.pair_span.max_span_mm,
                         rec->data.pair_span.dropped_contact_id,
                         rec->data.pair_span.kept_contact_id);
        break;
    case TPP_LOG_TELEMETRY_CLEARED:
        extra = snprintf(tail, rem,
                         " major=%.2f minor=%.2f pressure=%.3f x=%.2f y=%.2f flags=0x%" PRIx32
                         " age_ns=%" PRIu64 " anchor=%s",
                         (double)rec->data.telemetry_cleared.major_mm,
                         (double)rec->data.telemetry_cleared.minor_mm,
                         (double)rec->data.telemetry_cleared.pressure,
                         (double)rec->data.telemetry_cleared.x_mm,
                         (double)rec->data.telemetry_cleared.y_mm,
                         rec->data.telemetry_cleared.flags,
                         rec->data.telemetry_cleared.age_ns,
                         tpp_log_fmt_bool(rec->data.telemetry_cleared.has_tap_anchor, with_header));
        break;
    case TPP_LOG_CONTACT_PROMOTED:
        extra = snprintf(tail, rem,
                         " reason=%s x=%.2f y=%.2f flags=0x%" PRIx32,
                         tpp_log_contact_promote_reason_name(rec->data.contact_promoted.reason),
                         rec->data.contact_promoted.x_mm,
                         rec->data.contact_promoted.y_mm,
                         rec->data.contact_promoted.flags);
        break;
    case TPP_LOG_TAP_CANCELLED:
        extra = snprintf(tail, rem,
                         " reason=%s fingers=%" PRIu32 " travel=%.2f duration=%.3fs",
                         tpp_log_tap_cancel_reason_name(rec->data.tap_cancel.reason),
                         rec->data.tap_cancel.fingers,
                         rec->data.tap_cancel.travel_mm,
                         rec->data.tap_cancel.duration_s);
        break;
    case TPP_LOG_TAP_VERIFY_WAIT:
        extra = snprintf(tail, rem, " btn=0x%" PRIx32 " deadline_ns=%" PRIu64,
                         rec->data.tap_verify.button_code,
                         rec->data.tap_verify.deadline_ns);
        break;
    case TPP_LOG_TAP_COMMITTED: {
        int part1 = snprintf(tail, rem,
                             " path=%s btn=0x%" PRIx32 " fingers=%u verified=%s x=%.2f y=%.2f"
                             " major=%.2f pressure=%.3f travel=%.2f duration=%.3fs",
                             tpp_log_tap_commit_path_name(rec->data.tap_commit.commit_path),
                             rec->data.tap_commit.button_code,
                             (unsigned)rec->data.tap_commit.fingers,
                             tpp_log_fmt_bool(rec->data.tap_commit.verified, with_header),
                             (double)rec->data.tap_commit.x_mm,
                             (double)rec->data.tap_commit.y_mm,
                             (double)rec->data.tap_commit.major_mm,
                             (double)rec->data.tap_commit.pressure,
                             (double)rec->data.tap_commit.travel_mm,
                             (double)rec->data.tap_commit.duration_s);
        if (part1 < 0) return -1;
        tpp_log_fmt_advance(&tail, &rem, part1);
        int part2;
        if (rec->data.tap_commit.has_last_key) {
            part2 = snprintf(tail, rem, " dt_since_key=%.3fs flags=0x%" PRIx32,
                             (double)rec->data.tap_commit.dt_since_key_s,
                             rec->data.tap_commit.flags);
        } else {
            part2 = snprintf(tail, rem, " dt_since_key=none flags=0x%" PRIx32,
                             rec->data.tap_commit.flags);
        }
        if (part2 < 0) return -1;
        extra = part1 + part2;
        break;
    }
    case TPP_LOG_DWT_SUPPRESSED:
        extra = snprintf(tail, rem, " dt_since_key=%.3fs",
                         rec->data.dwt.dt_since_key_s);
        break;
    case TPP_LOG_MODE_CHANGED:
        extra = snprintf(tail, rem, " %s->%s fingers=%" PRId32,
                         tpp_log_mode_id_name(rec->data.state_change.from_state),
                         tpp_log_mode_id_name(rec->data.state_change.to_state),
                         rec->data.state_change.fingers);
        break;
    case TPP_LOG_SCROLL_MOMENTUM_LAUNCH:
        extra = snprintf(tail, rem, " vx=%.1f vy=%.1f speed=%.1f",
                         rec->data.momentum.vx_pt_s,
                         rec->data.momentum.vy_pt_s,
                         rec->data.momentum.speed_pt_s);
        break;
    case TPP_LOG_SCROLL_MOMENTUM_CANCEL:
        extra = snprintf(tail, rem, " reason=%s speed=%.1f",
                         tpp_log_scroll_stop_reason_name(rec->data.momentum.reason),
                         rec->data.momentum.speed_pt_s);
        break;
    case TPP_LOG_PINCH_CLASSIFIED:
        extra = snprintf(tail, rem,
                         " is_pinch=%s span_delta=%.2f angle=%.2f centroid=%.2f rel=%.2f",
                         tpp_log_fmt_bool(rec->data.pinch.is_pinch, with_header),
                         rec->data.pinch.span_delta_mm,
                         rec->data.pinch.angle_deg,
                         rec->data.pinch.centroid_mm,
                         rec->data.pinch.rel_mm);
        break;
    case TPP_LOG_MULTIFINGER_DRAG_STATE:
        extra = snprintf(tail, rem, " %s->%s fingers=%" PRId32,
                         tpp_log_multifinger_drag_state_name(rec->data.state_change.from_state),
                         tpp_log_multifinger_drag_state_name(rec->data.state_change.to_state),
                         rec->data.state_change.fingers);
        break;
    case TPP_LOG_ASSIST_PROBE_FAIL:
        extra = snprintf(tail, rem,
                         " step=%s errno=%" PRId32 " part=0x%" PRIx32 " grid=%" PRIu32 "x%" PRIu32,
                         tpp_log_assist_probe_step_name(rec->data.assist_probe.step),
                         rec->data.assist_probe.os_errno,
                         rec->data.assist_probe.part_id,
                         rec->data.assist_probe.rows,
                         rec->data.assist_probe.cols);
        break;
    case TPP_LOG_ASSIST_READ_OK:
        extra = snprintf(tail, rem,
                         " dur_ns=%" PRIu64 " rows=%" PRIu32 " targets=%" PRIu32
                         " blobs=%" PRIu32 " matched=%" PRIu32,
                         rec->data.assist_read.duration_ns,
                         rec->data.assist_read.rows_read,
                         rec->data.assist_read.n_targets,
                         rec->data.assist_read.n_blobs,
                         rec->data.assist_read.n_matched);
        break;
    case TPP_LOG_ASSIST_READ_ERR:
        extra = snprintf(tail, rem,
                         " reason=%s errno=%" PRId32 " dur_ns=%" PRIu64
                         " targets=%" PRIu32 " errors=%" PRIu32,
                         tpp_log_assist_err_reason_name(rec->data.assist_read.reason),
                         rec->data.assist_read.os_errno,
                         rec->data.assist_read.duration_ns,
                         rec->data.assist_read.n_targets,
                         rec->data.assist_read.consecutive_errors);
        break;
    case TPP_LOG_ASSIST_BACKOFF_CHANGED:
        extra = snprintf(tail, rem,
                         " in_backoff=%s errors=%" PRIu32 " backoff_ns=%" PRIu64,
                         tpp_log_fmt_bool(rec->data.assist_backoff.in_backoff, with_header),
                         rec->data.assist_backoff.consecutive_errors,
                         rec->data.assist_backoff.backoff_ns);
        break;
    case TPP_LOG_ASSIST_REPROBE:
        extra = snprintf(tail, rem, " elapsed_ns=%" PRIu64,
                         rec->data.assist_reprobe.elapsed_ns);
        break;
    default:
        extra = snprintf(tail, rem, " kind=%" PRIu32, rec->kind);
        break;
    }

    if (extra < 0) return -1;
    return prefix_len + extra;
}

/* Format a structured log record into buf[0..cap-1] with `[LEVEL][subsystem]` prefix.
 * Returns the snprintf-style length (number of chars excluding NUL that would have been written),
 * or -1 on invalid arguments.
 */
static inline int tpp_log_record_format(const tpp_log_record_t *rec, char *buf, size_t cap) {
    return tpp_log_record_format_impl(rec, buf, cap, true);
}

/* Format only the structured log message body (`cid=<id> <kind> ...`, with `true`/`false`
 * booleans matching Rust `LogRecord::Display` and `.jsonl` `tpp_log.message`).
 */
static inline int tpp_log_record_format_body(const tpp_log_record_t *rec, char *buf, size_t cap) {
    return tpp_log_record_format_impl(rec, buf, cap, false);
}

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_LOG_FMT_H */
