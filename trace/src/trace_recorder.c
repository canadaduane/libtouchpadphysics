#include "touchpadphysics-trace.h"
#include "touchpadphysics-log-fmt.h"

#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TPP_TRACE_MAX_SYSNAME_LEN 64U
#define TPP_TRACE_CHUNK_CAP       4096U
#define TPP_TRACE_MAX_CELLS       4096U

typedef enum {
    TPP_TRACE_ENTRY_EVDEV_FRAME       = 1,
    TPP_TRACE_ENTRY_TYPING            = 2,
    TPP_TRACE_ENTRY_PHYSICS_FLAGS     = 3,
    TPP_TRACE_ENTRY_FOCUS_CHANGED     = 4,
    TPP_TRACE_ENTRY_VSYNC_TICK        = 5,
    TPP_TRACE_ENTRY_HEATMAP_FRAME     = 6,
    TPP_TRACE_ENTRY_TELEMETRY_APPLIED = 7,
    TPP_TRACE_ENTRY_TPP_EVENTS        = 8,
    TPP_TRACE_ENTRY_TPP_LOG           = 9
} tpp_trace_entry_kind_t;

typedef struct tpp_trace_node {
    struct tpp_trace_node *next;
    tpp_trace_entry_kind_t kind;
    uint64_t t_ns;
    size_t approx_bytes;
    char device[TPP_TRACE_MAX_SYSNAME_LEN];
    union {
        struct {
            bool syn_dropped;
            uint32_t n_contacts;
            uint32_t n_buttons;
            tpp_contact_t *contacts;
            tpp_evdev_button_t *buttons;
        } evdev;
        struct {
            uint32_t bits;
        } physics_flags;
        struct {
            uint64_t present_ns;
            uint64_t now_ns;
        } vsync;
        struct {
            uint64_t t_start_ns;
            uint64_t t_end_ns;
            tpp_trace_heatmap_geom_t geom;
            uint32_t rows_read;
            uint32_t decoded_cells;
            bool is_reprobe;
            uint32_t n_blobs;
            uint32_t n_matched;
            uint32_t n_targets;
            uint32_t n_cells;
            tpp_telemetry_target_t *targets;
            int16_t *cells;
        } heatmap;
        struct {
            uint32_t n_items;
            tpp_contact_telemetry_t *items;
        } telemetry;
        struct {
            bool overflow;
            uint32_t n_events;
            tpp_event_t *events;
        } events;
        struct {
            tpp_log_record_t record;
        } log;
    } data;
} tpp_trace_node_t;

struct tpp_trace_recorder {
    uint64_t window_ns;
    size_t max_bytes;
    tpp_trace_node_t *head;
    tpp_trace_node_t *tail;
    uint64_t entry_count;
    size_t approx_bytes;
    uint64_t latest_t_ns;
    uint64_t evicted_count;
};

static void copy_sysname(char dst[TPP_TRACE_MAX_SYSNAME_LEN], const char *src) {
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= TPP_TRACE_MAX_SYSNAME_LEN) {
        len = TPP_TRACE_MAX_SYSNAME_LEN - 1U;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void free_node(tpp_trace_node_t *node) {
    if (!node) return;
    switch (node->kind) {
    case TPP_TRACE_ENTRY_EVDEV_FRAME:
        free(node->data.evdev.contacts);
        free(node->data.evdev.buttons);
        break;
    case TPP_TRACE_ENTRY_HEATMAP_FRAME:
        free(node->data.heatmap.targets);
        free(node->data.heatmap.cells);
        break;
    case TPP_TRACE_ENTRY_TELEMETRY_APPLIED:
        free(node->data.telemetry.items);
        break;
    case TPP_TRACE_ENTRY_TPP_EVENTS:
        free(node->data.events.events);
        break;
    case TPP_TRACE_ENTRY_TYPING:
    case TPP_TRACE_ENTRY_PHYSICS_FLAGS:
    case TPP_TRACE_ENTRY_FOCUS_CHANGED:
    case TPP_TRACE_ENTRY_VSYNC_TICK:
    case TPP_TRACE_ENTRY_TPP_LOG:
        break;
    }
    free(node);
}

static void evict_old(tpp_trace_recorder_t *rec) {
    while (rec->entry_count > 1U && rec->head != NULL) {
        bool over_bytes = (rec->approx_bytes > rec->max_bytes);
        bool over_time = (rec->latest_t_ns > 0ULL &&
                          rec->latest_t_ns > rec->head->t_ns &&
                          (rec->latest_t_ns - rec->head->t_ns) > rec->window_ns);
        if (!over_bytes && !over_time) {
            break;
        }
        tpp_trace_node_t *front = rec->head;
        rec->head = front->next;
        if (!rec->head) {
            rec->tail = NULL;
        }
        rec->entry_count--;
        rec->approx_bytes = (rec->approx_bytes >= front->approx_bytes)
                                ? (rec->approx_bytes - front->approx_bytes)
                                : 0U;
        if (rec->evicted_count < UINT64_MAX) {
            rec->evicted_count++;
        }
        free_node(front);
    }
}

static void push_node(tpp_trace_recorder_t *rec, tpp_trace_node_t *node) {
    /* Anchor zero-timestamp entries to latest_t_ns so an entry recorded without
     * an explicit clock value after latest_t_ns > window_ns is not immediately
     * evicted on the next time-window sweep. */
    if (node->t_ns == 0ULL && rec->latest_t_ns > 0ULL) {
        node->t_ns = rec->latest_t_ns;
        if (node->kind == TPP_TRACE_ENTRY_VSYNC_TICK && node->data.vsync.now_ns == 0ULL) {
            node->data.vsync.now_ns = rec->latest_t_ns;
        } else if (node->kind == TPP_TRACE_ENTRY_HEATMAP_FRAME &&
                   node->data.heatmap.t_end_ns == 0ULL) {
            node->data.heatmap.t_end_ns = rec->latest_t_ns;
        }
    }
    if (node->t_ns > rec->latest_t_ns) {
        rec->latest_t_ns = node->t_ns;
    }
    if (rec->tail) {
        rec->tail->next = node;
    } else {
        rec->head = node;
    }
    rec->tail = node;
    rec->entry_count++;
    rec->approx_bytes += node->approx_bytes;
    evict_old(rec);
}

static tpp_trace_node_t *alloc_node(tpp_trace_entry_kind_t kind,
                                    uint64_t t_ns,
                                    const char *device_sysname) {
    tpp_trace_node_t *node = (tpp_trace_node_t *)calloc(1U, sizeof(*node));
    if (!node) return NULL;
    node->kind = kind;
    node->t_ns = t_ns;
    node->approx_bytes = sizeof(*node);
    copy_sysname(node->device, device_sysname);
    return node;
}

tpp_trace_recorder_t *tpp_trace_recorder_create(uint64_t window_secs, size_t max_bytes) {
    if (window_secs == 0ULL) {
        window_secs = TPP_TRACE_DEFAULT_WINDOW_SECS;
    } else if (window_secs < TPP_TRACE_MIN_WINDOW_SECS) {
        window_secs = TPP_TRACE_MIN_WINDOW_SECS;
    } else if (window_secs > TPP_TRACE_MAX_WINDOW_SECS) {
        window_secs = TPP_TRACE_MAX_WINDOW_SECS;
    }

    if (max_bytes == 0U) {
        max_bytes = TPP_TRACE_DEFAULT_MAX_BYTES;
    } else if (max_bytes < TPP_TRACE_MIN_MAX_BYTES) {
        max_bytes = TPP_TRACE_MIN_MAX_BYTES;
    }

    tpp_trace_recorder_t *rec = (tpp_trace_recorder_t *)calloc(1U, sizeof(*rec));
    if (!rec) return NULL;
    rec->window_ns = window_secs * 1000000000ULL;
    rec->max_bytes = max_bytes;
    return rec;
}

void tpp_trace_recorder_clear(tpp_trace_recorder_t *rec) {
    if (!rec) return;
    tpp_trace_node_t *cur = rec->head;
    while (cur) {
        tpp_trace_node_t *next = cur->next;
        free_node(cur);
        cur = next;
    }
    rec->head = NULL;
    rec->tail = NULL;
    rec->entry_count = 0U;
    rec->approx_bytes = 0U;
    rec->latest_t_ns = 0ULL;
    rec->evicted_count = 0U;
}

void tpp_trace_recorder_destroy(tpp_trace_recorder_t *rec) {
    if (!rec) return;
    tpp_trace_recorder_clear(rec);
    free(rec);
}

bool tpp_trace_recorder_stats(const tpp_trace_recorder_t *rec, tpp_trace_stats_t *out) {
    if (!rec || !out) return false;
    out->entry_count = rec->entry_count;
    out->approx_bytes = (uint64_t)rec->approx_bytes;
    out->evicted_count = rec->evicted_count;
    return true;
}

void tpp_trace_record_evdev_frame(tpp_trace_recorder_t *rec,
                                  uint64_t t_ns,
                                  const char *device_sysname,
                                  bool syn_dropped,
                                  const tpp_contact_t *contacts,
                                  int32_t n_contacts,
                                  const tpp_evdev_button_t *buttons,
                                  int32_t n_buttons) {
    if (!rec) return;
    uint32_t nc = (contacts && n_contacts > 0) ? (uint32_t)n_contacts : 0U;
    if (nc > TPP_MAX_CONTACTS) nc = TPP_MAX_CONTACTS;
    uint32_t nb = (buttons && n_buttons > 0) ? (uint32_t)n_buttons : 0U;
    if (nb > TPP_EVDEV_MAX_BUTTON_EVENTS) nb = TPP_EVDEV_MAX_BUTTON_EVENTS;

    tpp_trace_node_t *node = alloc_node(TPP_TRACE_ENTRY_EVDEV_FRAME, t_ns, device_sysname);
    if (!node) return;
    node->data.evdev.syn_dropped = syn_dropped;

    if (nc > 0U) {
        size_t bytes = (size_t)nc * sizeof(tpp_contact_t);
        node->data.evdev.contacts = (tpp_contact_t *)malloc(bytes);
        if (!node->data.evdev.contacts) {
            free_node(node);
            return;
        }
        memcpy(node->data.evdev.contacts, contacts, bytes);
        node->data.evdev.n_contacts = nc;
        node->approx_bytes += bytes;
    }
    if (nb > 0U) {
        size_t bytes = (size_t)nb * sizeof(tpp_evdev_button_t);
        node->data.evdev.buttons = (tpp_evdev_button_t *)malloc(bytes);
        if (!node->data.evdev.buttons) {
            free_node(node);
            return;
        }
        memcpy(node->data.evdev.buttons, buttons, bytes);
        node->data.evdev.n_buttons = nb;
        node->approx_bytes += bytes;
    }
    push_node(rec, node);
}

void tpp_trace_record_typing(tpp_trace_recorder_t *rec, uint64_t t_ns) {
    if (!rec) return;
    tpp_trace_node_t *node = alloc_node(TPP_TRACE_ENTRY_TYPING, t_ns, NULL);
    if (!node) return;
    push_node(rec, node);
}

void tpp_trace_record_physics_flags(tpp_trace_recorder_t *rec, uint64_t t_ns, uint32_t flags) {
    if (!rec) return;
    tpp_trace_node_t *node = alloc_node(TPP_TRACE_ENTRY_PHYSICS_FLAGS, t_ns, NULL);
    if (!node) return;
    node->data.physics_flags.bits = flags;
    push_node(rec, node);
}

void tpp_trace_record_focus_changed(tpp_trace_recorder_t *rec, uint64_t t_ns) {
    if (!rec) return;
    tpp_trace_node_t *node = alloc_node(TPP_TRACE_ENTRY_FOCUS_CHANGED, t_ns, NULL);
    if (!node) return;
    push_node(rec, node);
}

void tpp_trace_record_vsync_tick(tpp_trace_recorder_t *rec,
                                 uint64_t present_ns,
                                 uint64_t now_ns) {
    if (!rec) return;
    tpp_trace_node_t *node = alloc_node(TPP_TRACE_ENTRY_VSYNC_TICK, now_ns, NULL);
    if (!node) return;
    node->data.vsync.present_ns = present_ns;
    node->data.vsync.now_ns = now_ns;
    push_node(rec, node);
}

void tpp_trace_record_heatmap_frame(tpp_trace_recorder_t *rec,
                                    const char *device_sysname,
                                    const tpp_trace_heatmap_frame_t *frame) {
    if (!rec || !frame) return;
    uint32_t nt = (frame->targets && frame->n_targets > 0U) ? frame->n_targets : 0U;
    if (nt > TPP_MAX_CONTACTS) nt = TPP_MAX_CONTACTS;
    uint32_t nc = (frame->cells && frame->n_cells > 0U) ? frame->n_cells : 0U;
    if (nc > TPP_TRACE_MAX_CELLS) nc = TPP_TRACE_MAX_CELLS;

    tpp_trace_node_t *node =
        alloc_node(TPP_TRACE_ENTRY_HEATMAP_FRAME, frame->t_end_ns, device_sysname);
    if (!node) return;
    node->data.heatmap.t_start_ns = frame->t_start_ns;
    node->data.heatmap.t_end_ns = frame->t_end_ns;
    node->data.heatmap.geom = frame->geom;
    node->data.heatmap.rows_read = frame->rows_read;
    node->data.heatmap.decoded_cells = frame->decoded_cells;
    node->data.heatmap.is_reprobe = frame->is_reprobe;
    node->data.heatmap.n_blobs = frame->n_blobs;
    node->data.heatmap.n_matched = frame->n_matched;

    if (nt > 0U) {
        size_t bytes = (size_t)nt * sizeof(tpp_telemetry_target_t);
        node->data.heatmap.targets = (tpp_telemetry_target_t *)malloc(bytes);
        if (!node->data.heatmap.targets) {
            free_node(node);
            return;
        }
        memcpy(node->data.heatmap.targets, frame->targets, bytes);
        node->data.heatmap.n_targets = nt;
        node->approx_bytes += bytes;
    }
    if (nc > 0U) {
        size_t bytes = (size_t)nc * sizeof(int16_t);
        node->data.heatmap.cells = (int16_t *)malloc(bytes);
        if (!node->data.heatmap.cells) {
            free_node(node);
            return;
        }
        memcpy(node->data.heatmap.cells, frame->cells, bytes);
        node->data.heatmap.n_cells = nc;
        node->approx_bytes += bytes;
    }
    push_node(rec, node);
}

void tpp_trace_record_telemetry_applied(tpp_trace_recorder_t *rec,
                                        uint64_t t_ns,
                                        const char *device_sysname,
                                        const tpp_contact_telemetry_t *items,
                                        int32_t n_items) {
    if (!rec) return;
    uint32_t ni = (items && n_items > 0) ? (uint32_t)n_items : 0U;
    if (ni > TPP_MAX_CONTACTS) ni = TPP_MAX_CONTACTS;

    tpp_trace_node_t *node = alloc_node(TPP_TRACE_ENTRY_TELEMETRY_APPLIED, t_ns, device_sysname);
    if (!node) return;
    if (ni > 0U) {
        size_t bytes = (size_t)ni * sizeof(tpp_contact_telemetry_t);
        node->data.telemetry.items = (tpp_contact_telemetry_t *)malloc(bytes);
        if (!node->data.telemetry.items) {
            free_node(node);
            return;
        }
        memcpy(node->data.telemetry.items, items, bytes);
        node->data.telemetry.n_items = ni;
        node->approx_bytes += bytes;
    }
    push_node(rec, node);
}

void tpp_trace_record_tpp_events(tpp_trace_recorder_t *rec,
                                 uint64_t t_ns,
                                 const char *device_sysname,
                                 const tpp_event_batch_t *batch) {
    if (!rec || !batch) return;
    if (batch->count == 0U && !batch->overflow) return;
    uint32_t ne = (batch->count > TPP_MAX_EVENTS) ? TPP_MAX_EVENTS : batch->count;

    tpp_trace_node_t *node = alloc_node(TPP_TRACE_ENTRY_TPP_EVENTS, t_ns, device_sysname);
    if (!node) return;
    node->data.events.overflow = batch->overflow;
    if (ne > 0U) {
        size_t bytes = (size_t)ne * sizeof(tpp_event_t);
        node->data.events.events = (tpp_event_t *)malloc(bytes);
        if (!node->data.events.events) {
            free_node(node);
            return;
        }
        memcpy(node->data.events.events, batch->events, bytes);
        node->data.events.n_events = ne;
        node->approx_bytes += bytes;
    }
    push_node(rec, node);
}

void tpp_trace_record_log(tpp_trace_recorder_t *rec,
                          const char *device_sysname,
                          const tpp_log_record_t *record,
                          uint64_t fallback_t_ns) {
    if (!rec || !record || record->kind == 0U) return;
    uint64_t t_ns = (record->t_ns != 0ULL) ? record->t_ns : fallback_t_ns;
    tpp_trace_node_t *node = alloc_node(TPP_TRACE_ENTRY_TPP_LOG, t_ns, device_sysname);
    if (!node) return;
    node->data.log.record = *record;
    push_node(rec, node);
}

static bool is_ascii_alnum(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static bool is_ascii_space(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

size_t tpp_trace_sanitize_note(const char *raw, char *out, size_t out_cap) {
    if (!out || out_cap == 0U) return 0U;
    out[0] = '\0';
    if (!raw) return 0U;

    size_t limit = TPP_TRACE_MAX_NOTE_LEN;
    if (out_cap - 1U < limit) {
        limit = out_cap - 1U;
    }

    size_t len = 0U;
    bool prev_space = false;
    for (const unsigned char *p = (const unsigned char *)raw; *p != '\0' && len < limit; p++) {
        unsigned char c = *p;
        if (is_ascii_alnum(c) || c == '_' || c == '-' || c == '.') {
            out[len++] = (char)c;
            prev_space = false;
        } else if (is_ascii_space(c)) {
            if (len > 0U && !prev_space) {
                out[len++] = ' ';
                prev_space = true;
            }
        }
    }
    while (len > 0U && out[len - 1U] == ' ') {
        len--;
    }
    out[len] = '\0';
    return len;
}

static unsigned char trace_ascii_tolower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + ('a' - 'A')) : c;
}

static bool trace_slice_eq_ci(const char *start, const char *end, const char *lit) {
    const char *p = start;
    while (p < end && *lit != '\0') {
        if (trace_ascii_tolower((unsigned char)*p) != trace_ascii_tolower((unsigned char)*lit)) {
            return false;
        }
        p++;
        lit++;
    }
    return p == end && *lit == '\0';
}

uint64_t tpp_trace_parse_window_secs(const char *spec) {
    if (!spec) return 0ULL;

    const char *start = spec;
    const char *end = spec;
    while (*end != '\0') end++;
    while (start < end && is_ascii_space((unsigned char)*start)) start++;
    while (end > start && is_ascii_space((unsigned char)end[-1])) end--;
    if (start >= end) return 0ULL;

    if (trace_slice_eq_ci(start, end, "0") || trace_slice_eq_ci(start, end, "false") ||
        trace_slice_eq_ci(start, end, "off") || trace_slice_eq_ci(start, end, "none")) {
        return 0ULL;
    }
    if (trace_slice_eq_ci(start, end, "1") || trace_slice_eq_ci(start, end, "true") ||
        trace_slice_eq_ci(start, end, "on")) {
        return TPP_TRACE_DEFAULT_WINDOW_SECS;
    }

    uint64_t val = 0ULL;
    for (const char *p = start; p < end; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < '0' || c > '9') {
            return 0ULL;
        }
        uint64_t digit = (uint64_t)(c - '0');
        if (val > (UINT64_MAX - digit) / 10ULL) {
            val = UINT64_MAX;
        } else {
            val = val * 10ULL + digit;
        }
    }

    if (val == 0ULL) return 0ULL;
    if (val < TPP_TRACE_MIN_WINDOW_SECS) return TPP_TRACE_MIN_WINDOW_SECS;
    if (val > TPP_TRACE_MAX_WINDOW_SECS) return TPP_TRACE_MAX_WINDOW_SECS;
    return val;
}

/* Chunked JSON writer calling user write_fn. */
typedef struct {
    tpp_trace_write_fn write_fn;
    void *user_data;
    char buf[TPP_TRACE_CHUNK_CAP];
    size_t len;
    bool failed;
} json_writer_t;

static void jw_flush(json_writer_t *w) {
    if (w->failed || w->len == 0U) return;
    if (!w->write_fn(w->buf, w->len, w->user_data)) {
        w->failed = true;
    }
    w->len = 0U;
}

static void jw_raw(json_writer_t *w, const char *s, size_t n) {
    if (w->failed || n == 0U) return;
    while (n > 0U) {
        size_t avail = TPP_TRACE_CHUNK_CAP - w->len;
        if (avail == 0U) {
            jw_flush(w);
            if (w->failed) return;
            avail = TPP_TRACE_CHUNK_CAP;
        }
        size_t chunk = (n < avail) ? n : avail;
        memcpy(w->buf + w->len, s, chunk);
        w->len += chunk;
        s += chunk;
        n -= chunk;
    }
}

static void jw_cstr(json_writer_t *w, const char *s) {
    if (!s) return;
    jw_raw(w, s, strlen(s));
}

static void jw_ch(json_writer_t *w, char c) {
    jw_raw(w, &c, 1U);
}

static void jw_fmt(json_writer_t *w, const char *fmt, ...) {
    if (w->failed) return;
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    size_t len = ((size_t)n < sizeof(tmp)) ? (size_t)n : (sizeof(tmp) - 1U);
    jw_raw(w, tmp, len);
}

static void jw_bool(json_writer_t *w, bool v) {
    jw_cstr(w, v ? "true" : "false");
}

static void jw_f64(json_writer_t *w, double v) {
    if (!isfinite(v)) v = 0.0;
    if (v == 0.0) v = 0.0; /* normalize -0.0 */
    jw_fmt(w, "%.15g", v);
}

static void jw_str(json_writer_t *w, const char *s) {
    jw_ch(w, '"');
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
            unsigned char c = *p;
            switch (c) {
            case '"':  jw_cstr(w, "\\\""); break;
            case '\\': jw_cstr(w, "\\\\"); break;
            case '\b': jw_cstr(w, "\\b"); break;
            case '\f': jw_cstr(w, "\\f"); break;
            case '\n': jw_cstr(w, "\\n"); break;
            case '\r': jw_cstr(w, "\\r"); break;
            case '\t': jw_cstr(w, "\\t"); break;
            default:
                if (c < 0x20U) {
                    jw_fmt(w, "\\u%04x", (unsigned)c);
                } else {
                    jw_ch(w, (char)c);
                }
                break;
            }
        }
    }
    jw_ch(w, '"');
}

static const char *drag_lock_str(uint32_t v) {
    switch (v) {
    case TPP_DRAG_LOCK_NONE:    return "none";
    case TPP_DRAG_LOCK_TIMEOUT: return "timeout";
    case TPP_DRAG_LOCK_STICKY:  return "sticky";
    default:                    return "none";
    }
}

static const char *tap_map_str(uint32_t v) {
    switch (v) {
    case TPP_TAP_MAP_LRM: return "lrm";
    case TPP_TAP_MAP_LMR: return "lmr";
    default:              return "lrm";
    }
}

static const char *click_method_str(uint32_t v) {
    switch (v) {
    case TPP_CLICK_METHOD_CLICKFINGER:  return "clickfinger";
    case TPP_CLICK_METHOD_BUTTON_AREAS: return "button_areas";
    case TPP_CLICK_METHOD_NONE:         return "none";
    default:                            return "clickfinger";
    }
}

static const char *accel_profile_str(uint32_t v) {
    switch (v) {
    case TPP_ACCEL_ADAPTIVE: return "adaptive";
    case TPP_ACCEL_FLAT:     return "flat";
    default:                 return "adaptive";
    }
}

static const char *scroll_method_str(uint32_t v) {
    switch (v) {
    case TPP_SCROLL_TWO_FINGER: return "two_finger";
    case TPP_SCROLL_EDGE:       return "edge";
    case TPP_SCROLL_NONE:       return "none";
    default:                    return "two_finger";
    }
}

static const char *multifinger_drag_str(uint32_t v) {
    switch (v) {
    case TPP_MULTIFINGER_DRAG_NONE:      return "none";
    case TPP_MULTIFINGER_DRAG_3_FINGERS: return "three_fingers";
    case TPP_MULTIFINGER_DRAG_4_FINGERS: return "four_fingers";
    default:                             return "none";
    }
}

static const char *contact_state_str(uint32_t v) {
    switch (v) {
    case TPP_CONTACT_NOT_TOUCHING:   return "not_touching";
    case TPP_CONTACT_START_IN_RANGE: return "start_in_range";
    case TPP_CONTACT_HOVER:          return "hover";
    case TPP_CONTACT_MAKE_TOUCH:     return "make_touch";
    case TPP_CONTACT_TOUCHING:       return "touching";
    case TPP_CONTACT_BREAK_TOUCH:    return "break_touch";
    default:                         return "not_touching";
    }
}

static const char *telemetry_reason_str(uint32_t v) {
    switch (v) {
    case TPP_TELEMETRY_REASON_TAP_VERIFY:  return "tap_verify";
    case TPP_TELEMETRY_REASON_PALM_VERIFY: return "palm_verify";
    default:                               return "unknown";
    }
}

static const char *phase_str(uint32_t v) {
    switch (v) {
    case TPP_PHASE_NONE:    return "none";
    case TPP_PHASE_BEGAN:   return "began";
    case TPP_PHASE_CHANGED: return "changed";
    case TPP_PHASE_ENDED:   return "ended";
    default:                return "none";
    }
}

static void write_heatmap_geom(json_writer_t *w, const tpp_trace_heatmap_geom_t *g) {
    jw_fmt(w, "{\"rows\":%" PRIu32 ",\"cols\":%" PRIu32 ",\"width_mm\":", g->rows, g->cols);
    jw_f64(w, g->width_mm);
    jw_cstr(w, ",\"height_mm\":");
    jw_f64(w, g->height_mm);
    jw_cstr(w, ",\"origin_top_left\":");
    jw_bool(w, g->origin_top_left);
    jw_ch(w, '}');
}

static void write_device_meta(json_writer_t *w, const tpp_trace_device_meta_t *d) {
    jw_cstr(w, "{\"sysname\":");
    jw_str(w, d->sysname ? d->sysname : "");
    jw_cstr(w, ",\"name\":");
    jw_str(w, d->name ? d->name : "");
    jw_cstr(w, ",\"dev_info\":{\"width_mm\":");
    jw_f64(w, d->dev_info.width_mm);
    jw_cstr(w, ",\"height_mm\":");
    jw_f64(w, d->dev_info.height_mm);
    jw_fmt(w, ",\"lookback_ns\":%" PRIu64 ",\"is_clickpad\":", d->dev_info.lookback_ns);
    jw_bool(w, d->dev_info.is_clickpad);
    jw_fmt(w, ",\"x_counts\":%" PRIu32 ",\"y_counts\":%" PRIu32 ",\"firmware_deadband_mm\":",
           d->dev_info.x_counts, d->dev_info.y_counts);
    jw_f64(w, d->dev_info.firmware_deadband_mm);
    jw_cstr(w, "},\"config\":{\"pointer_scale\":");
    jw_f64(w, d->config.pointer_scale);
    jw_cstr(w, ",\"scroll_scale\":");
    jw_f64(w, d->config.scroll_scale);
    jw_cstr(w, ",\"fine_pointer_scale\":");
    jw_f64(w, d->config.fine_pointer_scale);
    jw_cstr(w, ",\"fine_scroll_scale\":");
    jw_f64(w, d->config.fine_scroll_scale);
    jw_cstr(w, ",\"dwt_timeout_s\":");
    jw_f64(w, d->config.dwt_timeout_s);
    jw_cstr(w, ",\"tap_drag_timeout_s\":");
    jw_f64(w, d->config.tap_drag_timeout_s);
    jw_cstr(w, ",\"tap_drag_lock_timeout_s\":");
    jw_f64(w, d->config.tap_drag_lock_timeout_s);
    jw_cstr(w, ",\"multifinger_drag_timeout_s\":");
    jw_f64(w, d->config.multifinger_drag_timeout_s);
    jw_cstr(w, ",\"pointer_touchdown_mm\":");
    jw_f64(w, d->config.pointer_touchdown_mm);
    jw_cstr(w, ",\"scroll_touchdown_mm\":");
    jw_f64(w, d->config.scroll_touchdown_mm);
    jw_cstr(w, ",\"reversal_cushion_mm\":");
    jw_f64(w, d->config.reversal_cushion_mm);
    jw_cstr(w, ",\"scroll_friction_smooth_tau_s\":");
    jw_f64(w, d->config.scroll_friction_smooth_tau_s);
    jw_cstr(w, ",\"tap_drag_lock\":");
    jw_str(w, drag_lock_str(d->config.tap_drag_lock));
    jw_cstr(w, ",\"tap_button_map\":");
    jw_str(w, tap_map_str(d->config.tap_button_map));
    jw_cstr(w, ",\"click_method\":");
    jw_str(w, click_method_str(d->config.click_method));
    jw_cstr(w, ",\"accel_profile\":");
    jw_str(w, accel_profile_str(d->config.accel_profile));
    jw_cstr(w, ",\"scroll_method\":");
    jw_str(w, scroll_method_str(d->config.scroll_method));
    jw_cstr(w, ",\"multifinger_drag\":");
    jw_str(w, multifinger_drag_str(d->config.multifinger_drag));
    jw_cstr(w, ",\"natural_scroll\":");
    jw_bool(w, d->config.natural_scroll);
    jw_cstr(w, ",\"tap_to_click\":");
    jw_bool(w, d->config.tap_to_click);
    jw_cstr(w, ",\"tap_drag\":");
    jw_bool(w, d->config.tap_drag);
    jw_cstr(w, ",\"momentum_enabled\":");
    jw_bool(w, d->config.momentum_enabled);
    jw_cstr(w, ",\"disable_while_typing\":");
    jw_bool(w, d->config.disable_while_typing);
    jw_cstr(w, ",\"left_handed\":");
    jw_bool(w, d->config.left_handed);
    jw_cstr(w, ",\"middle_button_emulation\":");
    jw_bool(w, d->config.middle_button_emulation);
    jw_cstr(w, ",\"pinch_enabled\":");
    jw_bool(w, d->config.pinch_enabled);
    jw_cstr(w, "},\"assist_driver\":");
    if (d->assist_driver) {
        jw_str(w, d->assist_driver);
    } else {
        jw_cstr(w, "null");
    }
    jw_cstr(w, ",\"heatmap_geom\":");
    if (d->has_heatmap_geom) {
        write_heatmap_geom(w, &d->heatmap_geom);
    } else {
        jw_cstr(w, "null");
    }
    jw_ch(w, '}');
}

static void write_event_json(json_writer_t *w, const tpp_event_t *ev) {
    switch ((tpp_event_type_t)ev->type) {
    case TPP_EVENT_POINTER_MOTION:
        jw_cstr(w, "{\"kind\":\"pointer_motion\",\"dx\":");
        jw_f64(w, ev->data.pointer_motion.dx);
        jw_cstr(w, ",\"dy\":");
        jw_f64(w, ev->data.pointer_motion.dy);
        jw_ch(w, '}');
        break;
    case TPP_EVENT_BUTTON:
        jw_fmt(w, "{\"kind\":\"button\",\"code\":%" PRIu32 ",\"pressed\":", ev->data.button.code);
        jw_bool(w, ev->data.button.pressed);
        jw_ch(w, '}');
        break;
    case TPP_EVENT_SCROLL:
        jw_cstr(w, "{\"kind\":\"scroll\",\"dx\":");
        jw_f64(w, ev->data.scroll.dx);
        jw_cstr(w, ",\"dy\":");
        jw_f64(w, ev->data.scroll.dy);
        jw_cstr(w, ",\"scroll_phase\":");
        jw_str(w, phase_str(ev->data.scroll.scroll_phase));
        jw_cstr(w, ",\"momentum_phase\":");
        jw_str(w, phase_str(ev->data.scroll.momentum_phase));
        jw_ch(w, '}');
        break;
    case TPP_EVENT_SCROLL_STOP:
        jw_cstr(w, "{\"kind\":\"scroll_stop\",\"reason\":");
        jw_str(w, tpp_log_scroll_stop_reason_name(ev->data.scroll_stop.reason));
        jw_cstr(w, ",\"horizontal\":");
        jw_bool(w, ev->data.scroll_stop.horizontal);
        jw_cstr(w, ",\"vertical\":");
        jw_bool(w, ev->data.scroll_stop.vertical);
        jw_cstr(w, ",\"suppress_client_fling\":");
        jw_bool(w, ev->data.scroll_stop.suppress_client_fling);
        jw_ch(w, '}');
        break;
    case TPP_EVENT_GESTURE_SWIPE_BEGIN:
        jw_fmt(w, "{\"kind\":\"gesture_swipe_begin\",\"fingers\":%" PRId32 "}",
               ev->data.gesture_swipe_begin.fingers);
        break;
    case TPP_EVENT_GESTURE_SWIPE_UPDATE:
        jw_cstr(w, "{\"kind\":\"gesture_swipe_update\",\"dx_mm\":");
        jw_f64(w, ev->data.gesture_swipe_update.dx_mm);
        jw_cstr(w, ",\"dy_mm\":");
        jw_f64(w, ev->data.gesture_swipe_update.dy_mm);
        jw_fmt(w, ",\"fingers\":%" PRId32 "}", ev->data.gesture_swipe_update.fingers);
        break;
    case TPP_EVENT_GESTURE_SWIPE_END:
        jw_fmt(w, "{\"kind\":\"gesture_swipe_end\",\"fingers\":%" PRId32 ",\"cancelled\":",
               ev->data.gesture_swipe_end.fingers);
        jw_bool(w, ev->data.gesture_swipe_end.cancelled);
        jw_ch(w, '}');
        break;
    case TPP_EVENT_GESTURE_PINCH_BEGIN:
        jw_fmt(w, "{\"kind\":\"gesture_pinch_begin\",\"fingers\":%" PRId32 "}",
               ev->data.gesture_pinch_begin.fingers);
        break;
    case TPP_EVENT_GESTURE_PINCH_UPDATE:
        jw_cstr(w, "{\"kind\":\"gesture_pinch_update\",\"dx_mm\":");
        jw_f64(w, ev->data.gesture_pinch_update.dx_mm);
        jw_cstr(w, ",\"dy_mm\":");
        jw_f64(w, ev->data.gesture_pinch_update.dy_mm);
        jw_cstr(w, ",\"scale\":");
        jw_f64(w, ev->data.gesture_pinch_update.scale);
        jw_cstr(w, ",\"rotation_deg\":");
        jw_f64(w, ev->data.gesture_pinch_update.rotation_deg);
        jw_fmt(w, ",\"fingers\":%" PRId32 "}", ev->data.gesture_pinch_update.fingers);
        break;
    case TPP_EVENT_GESTURE_PINCH_END:
        jw_fmt(w, "{\"kind\":\"gesture_pinch_end\",\"fingers\":%" PRId32 ",\"cancelled\":",
               ev->data.gesture_pinch_end.fingers);
        jw_bool(w, ev->data.gesture_pinch_end.cancelled);
        jw_ch(w, '}');
        break;
    }
}

static void write_entry_line(json_writer_t *w, const tpp_trace_node_t *node) {
    switch (node->kind) {
    case TPP_TRACE_ENTRY_EVDEV_FRAME:
        jw_fmt(w, "{\"type\":\"evdev_frame\",\"t_ns\":%" PRIu64 ",\"device\":", node->t_ns);
        jw_str(w, node->device);
        jw_cstr(w, ",\"syn_dropped\":");
        jw_bool(w, node->data.evdev.syn_dropped);
        jw_cstr(w, ",\"contacts\":[");
        for (uint32_t i = 0U; i < node->data.evdev.n_contacts; i++) {
            const tpp_contact_t *c = &node->data.evdev.contacts[i];
            if (i > 0U) jw_ch(w, ',');
            jw_fmt(w, "{\"id\":%" PRId32 ",\"state\":", c->id);
            jw_str(w, contact_state_str(c->state));
            jw_fmt(w, ",\"flags\":%" PRIu32 ",\"x_mm\":", c->flags);
            jw_f64(w, c->x_mm);
            jw_cstr(w, ",\"y_mm\":");
            jw_f64(w, c->y_mm);
            if ((c->flags & TPP_CONTACT_HAS_SIZE) != 0U) {
                jw_cstr(w, ",\"size\":");
                jw_f64(w, c->size);
            }
            if ((c->flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) {
                jw_cstr(w, ",\"major_mm\":");
                jw_f64(w, c->major_mm);
                jw_cstr(w, ",\"minor_mm\":");
                jw_f64(w, c->minor_mm);
            }
            if ((c->flags & TPP_CONTACT_HAS_ORIENTATION) != 0U) {
                jw_cstr(w, ",\"orientation_rad\":");
                jw_f64(w, c->orientation_rad);
            }
            if ((c->flags & TPP_CONTACT_HAS_PRESSURE) != 0U) {
                jw_cstr(w, ",\"pressure\":");
                jw_f64(w, c->pressure);
            }
            jw_cstr(w, ",\"fw_palm\":");
            jw_bool(w, (c->flags & TPP_CONTACT_FW_PALM) != 0U);
            jw_ch(w, '}');
        }
        jw_cstr(w, "],\"buttons\":[");
        for (uint32_t i = 0U; i < node->data.evdev.n_buttons; i++) {
            const tpp_evdev_button_t *b = &node->data.evdev.buttons[i];
            if (i > 0U) jw_ch(w, ',');
            jw_fmt(w, "{\"t_ns\":%" PRIu64 ",\"code\":%" PRIu32 ",\"pressed\":", b->t_ns, b->code);
            jw_bool(w, b->pressed);
            jw_ch(w, '}');
        }
        jw_cstr(w, "]}\n");
        break;
    case TPP_TRACE_ENTRY_TYPING:
        jw_fmt(w, "{\"type\":\"typing\",\"t_ns\":%" PRIu64 "}\n", node->t_ns);
        break;
    case TPP_TRACE_ENTRY_PHYSICS_FLAGS:
        jw_fmt(w, "{\"type\":\"physics_flags\",\"t_ns\":%" PRIu64 ",\"bits\":%" PRIu32 "}\n",
               node->t_ns, node->data.physics_flags.bits);
        break;
    case TPP_TRACE_ENTRY_FOCUS_CHANGED:
        jw_fmt(w, "{\"type\":\"focus_changed\",\"t_ns\":%" PRIu64 "}\n", node->t_ns);
        break;
    case TPP_TRACE_ENTRY_VSYNC_TICK:
        jw_fmt(w, "{\"type\":\"vsync_tick\",\"present_ns\":%" PRIu64 ",\"now_ns\":%" PRIu64 "}\n",
               node->data.vsync.present_ns, node->data.vsync.now_ns);
        break;
    case TPP_TRACE_ENTRY_HEATMAP_FRAME:
        jw_fmt(w, "{\"type\":\"heatmap_frame\",\"t_start_ns\":%" PRIu64 ",\"t_end_ns\":%" PRIu64
                  ",\"device\":",
               node->data.heatmap.t_start_ns, node->data.heatmap.t_end_ns);
        jw_str(w, node->device);
        jw_cstr(w, ",\"geom\":");
        write_heatmap_geom(w, &node->data.heatmap.geom);
        jw_fmt(w, ",\"rows_read\":%" PRIu32 ",\"decoded_cells\":%" PRIu32 ",\"is_reprobe\":",
               node->data.heatmap.rows_read, node->data.heatmap.decoded_cells);
        jw_bool(w, node->data.heatmap.is_reprobe);
        jw_fmt(w, ",\"n_blobs\":%" PRIu32 ",\"n_matched\":%" PRIu32 ",\"targets\":[",
               node->data.heatmap.n_blobs, node->data.heatmap.n_matched);
        for (uint32_t i = 0U; i < node->data.heatmap.n_targets; i++) {
            const tpp_telemetry_target_t *t = &node->data.heatmap.targets[i];
            if (i > 0U) jw_ch(w, ',');
            jw_fmt(w, "{\"contact_id\":%" PRId32 ",\"reason\":", t->contact_id);
            jw_str(w, telemetry_reason_str(t->reason));
            jw_fmt(w, ",\"wanted_flags\":%" PRIu32 ",\"x_mm\":", t->wanted_flags);
            jw_f64(w, t->x_mm);
            jw_cstr(w, ",\"y_mm\":");
            jw_f64(w, t->y_mm);
            jw_fmt(w, ",\"touchdown_ns\":%" PRIu64 ",\"deadline_ns\":%" PRIu64 "}",
                   t->touchdown_ns, t->deadline_ns);
        }
        jw_cstr(w, "],\"cells\":[");
        for (uint32_t i = 0U; i < node->data.heatmap.n_cells; i++) {
            if (i > 0U) jw_ch(w, ',');
            jw_fmt(w, "%" PRId16, node->data.heatmap.cells[i]);
        }
        jw_cstr(w, "]}\n");
        break;
    case TPP_TRACE_ENTRY_TELEMETRY_APPLIED:
        jw_fmt(w, "{\"type\":\"telemetry_applied\",\"t_ns\":%" PRIu64 ",\"device\":", node->t_ns);
        jw_str(w, node->device);
        jw_cstr(w, ",\"items\":[");
        for (uint32_t i = 0U; i < node->data.telemetry.n_items; i++) {
            const tpp_contact_telemetry_t *it = &node->data.telemetry.items[i];
            if (i > 0U) jw_ch(w, ',');
            jw_fmt(w, "{\"contact_id\":%" PRId32 ",\"sample_time_ns\":%" PRIu64
                      ",\"flags\":%" PRIu32,
                   it->contact_id, it->sample_time_ns, it->flags);
            if ((it->flags & TPP_CONTACT_HAS_ELLIPSE) != 0U) {
                jw_cstr(w, ",\"major_mm\":");
                jw_f64(w, it->major_mm);
                jw_cstr(w, ",\"minor_mm\":");
                jw_f64(w, it->minor_mm);
            }
            if ((it->flags & TPP_CONTACT_HAS_ORIENTATION) != 0U) {
                jw_cstr(w, ",\"orientation_rad\":");
                jw_f64(w, it->orientation_rad);
            }
            if ((it->flags & TPP_CONTACT_HAS_PRESSURE) != 0U) {
                jw_cstr(w, ",\"pressure\":");
                jw_f64(w, it->pressure);
            }
            jw_cstr(w, ",\"fw_palm\":");
            jw_bool(w, (it->flags & TPP_CONTACT_FW_PALM) != 0U);
            jw_ch(w, '}');
        }
        jw_cstr(w, "]}\n");
        break;
    case TPP_TRACE_ENTRY_TPP_EVENTS:
        jw_fmt(w, "{\"type\":\"tpp_events\",\"t_ns\":%" PRIu64 ",\"device\":", node->t_ns);
        jw_str(w, node->device);
        jw_cstr(w, ",\"overflow\":");
        jw_bool(w, node->data.events.overflow);
        jw_cstr(w, ",\"events\":[");
        for (uint32_t i = 0U; i < node->data.events.n_events; i++) {
            if (i > 0U) jw_ch(w, ',');
            write_event_json(w, &node->data.events.events[i]);
        }
        jw_cstr(w, "]}\n");
        break;
    case TPP_TRACE_ENTRY_TPP_LOG: {
        char msg[320];
        msg[0] = '\0';
        (void)tpp_log_record_format_body(&node->data.log.record, msg, sizeof(msg));
        jw_fmt(w, "{\"type\":\"tpp_log\",\"t_ns\":%" PRIu64 ",\"device\":", node->t_ns);
        jw_str(w, node->device);
        jw_cstr(w, ",\"level\":");
        jw_str(w, tpp_log_level_name(node->data.log.record.level));
        jw_cstr(w, ",\"subsystem\":");
        jw_str(w, tpp_log_subsystem_name(node->data.log.record.subsystem));
        if (node->data.log.record.contact_id != TPP_LOG_CONTACT_ID_NONE) {
            jw_fmt(w, ",\"contact_id\":%" PRId32, node->data.log.record.contact_id);
        }
        jw_cstr(w, ",\"message\":");
        jw_str(w, msg);
        jw_cstr(w, "}\n");
        break;
    }
    }
}

bool tpp_trace_dump_jsonl(const tpp_trace_recorder_t *rec,
                          const tpp_trace_device_meta_t *devices,
                          uint32_t n_devices,
                          int64_t wall_unix_ms,
                          uint64_t dump_t_ns,
                          const char *note,
                          tpp_trace_write_fn write_fn,
                          void *user_data) {
    if (!rec || !write_fn || (n_devices > 0U && !devices)) return false;

    json_writer_t w;
    memset(&w, 0, sizeof(w));
    w.write_fn = write_fn;
    w.user_data = user_data;

    jw_fmt(&w,
           "{\"type\":\"session_meta\",\"schema_version\":%u,\"wall_unix_ms\":%" PRId64
           ",\"dump_t_ns\":%" PRIu64 ",\"window_secs\":%" PRIu64 ",\"entry_count\":%" PRIu64
           ",\"evicted_count\":%" PRIu64 ",\"devices\":[",
           TPP_TRACE_SCHEMA_VERSION, wall_unix_ms, dump_t_ns,
           rec->window_ns / 1000000000ULL, rec->entry_count, rec->evicted_count);
    for (uint32_t i = 0U; i < n_devices; i++) {
        if (i > 0U) jw_ch(&w, ',');
        write_device_meta(&w, &devices[i]);
    }
    jw_cstr(&w, "]}\n");

    for (const tpp_trace_node_t *node = rec->head; node != NULL && !w.failed; node = node->next) {
        write_entry_line(&w, node);
    }

    char clean_note[TPP_TRACE_MAX_NOTE_LEN + 1U];
    size_t note_len = tpp_trace_sanitize_note(note, clean_note, sizeof(clean_note));
    jw_fmt(&w, "{\"type\":\"marker\",\"t_ns\":%" PRIu64 ",\"event\":\"incident_dump\"", dump_t_ns);
    if (note_len > 0U) {
        jw_cstr(&w, ",\"note\":");
        jw_str(&w, clean_note);
    }
    jw_cstr(&w, "}\n");

    jw_flush(&w);
    return !w.failed;
}
