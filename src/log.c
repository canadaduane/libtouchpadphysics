#include "touchpadphysics-log.h"

const char *tpp_log_level_name(uint32_t level) {
    switch (level) {
    case TPP_LOG_OFF:   return "OFF";
    case TPP_LOG_ERROR: return "ERROR";
    case TPP_LOG_WARN:  return "WARN";
    case TPP_LOG_INFO:  return "INFO";
    case TPP_LOG_DEBUG: return "DEBUG";
    case TPP_LOG_TRACE: return "TRACE";
    default:            return "UNKNOWN";
    }
}

const char *tpp_log_subsystem_name(uint32_t subsystem) {
    switch (subsystem) {
    case TPP_LOG_SUBSYS_ENGINE:   return "engine";
    case TPP_LOG_SUBSYS_CONTACTS: return "contacts";
    case TPP_LOG_SUBSYS_SCROLL:   return "scroll";
    case TPP_LOG_SUBSYS_TAP:      return "tap";
    case TPP_LOG_SUBSYS_GESTURE:  return "gesture";
    case TPP_LOG_SUBSYS_ASSIST:   return "assist";
    default:                      return "unknown";
    }
}

const char *tpp_log_kind_name(uint32_t kind) {
    switch (kind) {
    case TPP_LOG_CONFIG_REJECTED:          return "config_rejected";
    case TPP_LOG_EVENT_BATCH_OVERFLOW:     return "event_batch_overflow";
    case TPP_LOG_TELEMETRY_WINDOW_CHANGED: return "telemetry_window_changed";
    case TPP_LOG_ENGINE_RESET:             return "engine_reset";
    case TPP_LOG_PALM_LOCKED:              return "palm_locked";
    case TPP_LOG_THUMB_SUPPRESSED:         return "thumb_suppressed";
    case TPP_LOG_PAIR_SPAN_DROPPED:        return "pair_span_dropped";
    case TPP_LOG_TELEMETRY_CLEARED:        return "telemetry_cleared";
    case TPP_LOG_CONTACT_PROMOTED:         return "contact_promoted";
    case TPP_LOG_TAP_CANCELLED:            return "tap_cancelled";
    case TPP_LOG_TAP_VERIFY_WAIT:          return "tap_verify_wait";
    case TPP_LOG_TAP_COMMITTED:            return "tap_committed";
    case TPP_LOG_DWT_SUPPRESSED:           return "dwt_suppressed";
    case TPP_LOG_MODE_CHANGED:             return "mode_changed";
    case TPP_LOG_SCROLL_MOMENTUM_LAUNCH:   return "scroll_momentum_launch";
    case TPP_LOG_SCROLL_MOMENTUM_CANCEL:   return "scroll_momentum_cancel";
    case TPP_LOG_PINCH_CLASSIFIED:         return "pinch_classified";
    case TPP_LOG_MULTIFINGER_DRAG_STATE:   return "multifinger_drag_state";
    case TPP_LOG_ASSIST_PROBE_FAIL:        return "assist_probe_fail";
    case TPP_LOG_ASSIST_READ_OK:           return "assist_read_ok";
    case TPP_LOG_ASSIST_READ_ERR:          return "assist_read_err";
    case TPP_LOG_ASSIST_BACKOFF_CHANGED:   return "assist_backoff_changed";
    case TPP_LOG_ASSIST_REPROBE:           return "assist_reprobe";
    default:                               return "unknown";
    }
}
