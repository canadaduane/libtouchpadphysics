#include "pixart_protocol.h"

#include <math.h>
#include <string.h>

_Static_assert(TPP_HEATMAP_MAX_CELLS * 2U <= TPP_PIXART_MAX_CHUNKS * TPP_PIXART_BURST_PAYLOAD,
               "max heatmap fits in PixArt burst chunks");

void tpp_pixart_encode_reg_write(uint8_t report_id,
                                 uint8_t bank,
                                 uint8_t addr,
                                 uint8_t value,
                                 uint8_t out_pkt[TPP_PIXART_REG_REPORT_LEN]) {
    if (!out_pkt) return;
    out_pkt[0] = report_id;
    out_pkt[1] = addr;
    out_pkt[2] = bank;
    out_pkt[3] = value;
}

void tpp_pixart_encode_reg_read_cmd(uint8_t report_id,
                                    uint8_t bank,
                                    uint8_t addr,
                                    uint8_t out_pkt[TPP_PIXART_REG_REPORT_LEN]) {
    tpp_pixart_encode_reg_write(report_id, (uint8_t)(bank | TPP_PIXART_READ_FLAG),
                                addr, 0x00U, out_pkt);
}

uint16_t tpp_pixart_decode_u16_le(uint8_t lo, uint8_t hi) {
    return (uint16_t)lo | ((uint16_t)hi << 8);
}

bool tpp_pixart_is_supported_part(uint16_t part_id, uint32_t rows, uint32_t cols) {
    if (part_id != TPP_PIXART_PART_ID_PJP274) return false;
    if (rows == 0U || cols == 0U || rows > 255U || cols > 255U) return false;
    return (uint64_t)rows * (uint64_t)cols <= TPP_HEATMAP_MAX_CELLS;
}

static bool parse_hex_u32(const char **p, char delim, uint32_t *out) {
    const char *s = *p;
    uint32_t val = 0U;
    int digits = 0;
    while (*s != '\0' && *s != delim && *s != '\n' && *s != '\r') {
        uint32_t d;
        if (*s >= '0' && *s <= '9') {
            d = (uint32_t)(*s - '0');
        } else if (*s >= 'a' && *s <= 'f') {
            d = (uint32_t)(*s - 'a' + 10);
        } else if (*s >= 'A' && *s <= 'F') {
            d = (uint32_t)(*s - 'A' + 10);
        } else {
            return false;
        }
        if (digits >= 8) return false;
        val = (val << 4) | d;
        digits++;
        s++;
    }
    if (digits == 0) return false;
    if (delim != '\0') {
        if (*s != delim) return false;
        s++;
    } else if (*s != '\0' && *s != '\n' && *s != '\r') {
        return false;
    }
    *p = s;
    *out = val;
    return true;
}

bool tpp_pixart_parse_hid_uevent(const char *uevent_text,
                                 uint32_t *bus_out,
                                 uint32_t *vid_out,
                                 uint32_t *pid_out) {
    if (!uevent_text) return false;
    const char *line = uevent_text;
    while (*line != '\0') {
        if (strncmp(line, "HID_ID=", 7) == 0) {
            const char *p = line + 7;
            uint32_t bus = 0U, vid = 0U, pid = 0U;
            if (parse_hex_u32(&p, ':', &bus) &&
                parse_hex_u32(&p, ':', &vid) &&
                parse_hex_u32(&p, '\0', &pid)) {
                if (bus_out) *bus_out = bus;
                if (vid_out) *vid_out = vid;
                if (pid_out) *pid_out = pid;
                return true;
            }
            return false;
        }
        while (*line != '\0' && *line != '\n') line++;
        if (*line == '\n') line++;
    }
    return false;
}

static bool id_in_list(const int32_t *ids, int count, int32_t id) {
    for (int i = 0; i < count; i++) {
        if (ids[i] == id) return true;
    }
    return false;
}

static uint32_t target_row_index(const tpp_heatmap_geometry_t *geom, double y_mm) {
    double from_top = geom->origin_top_left ? (geom->height_mm - y_mm) : y_mm;
    double scaled = (from_top / geom->height_mm) * (double)geom->rows;
    if (!isfinite(scaled) || scaled <= 0.0) return 0U;
    if (scaled >= (double)(geom->rows - 1U)) return geom->rows - 1U;
    return (uint32_t)floor(scaled);
}

void tpp_pixart_plan_read(const tpp_telemetry_demand_t *demand,
                          const int32_t *fulfilled_ids,
                          int n_fulfilled,
                          const tpp_assist_timing_t *timing,
                          uint64_t now_ns,
                          const tpp_heatmap_geometry_t *geom,
                          const tpp_assist_options_t *opts,
                          tpp_pixart_read_plan_t *plan_out) {
    if (!plan_out) return;
    memset(plan_out, 0, sizeof(*plan_out));
    if (!demand || !timing || !tpp_heatmap_geometry_validate(geom) || !opts) {
        return;
    }

    uint32_t count = demand->count;
    if (count > TPP_MAX_CONTACTS) count = TPP_MAX_CONTACTS;

    uint64_t best_deadline = 0ULL;
    uint32_t max_row = 0U;
    for (uint32_t i = 0; i < count; i++) {
        const tpp_telemetry_target_t *t = &demand->targets[i];
        if (!isfinite(t->x_mm) || !isfinite(t->y_mm)) {
            continue;
        }
        if (fulfilled_ids && n_fulfilled > 0 && id_in_list(fulfilled_ids, n_fulfilled, t->contact_id)) {
            continue;
        }
        if (t->deadline_ns <= now_ns) {
            continue;
        }
        plan_out->targets[plan_out->n_targets++] = *t;
        if (t->deadline_ns > best_deadline) {
            best_deadline = t->deadline_ns;
        }
        uint32_t r = target_row_index(geom, t->y_mm);
        if (r > max_row) {
            max_row = r;
        }
    }

    if (plan_out->n_targets == 0) {
        return;
    }
    if (!tpp_assist_timing_should_launch(timing, now_ns, best_deadline)) {
        plan_out->n_targets = 0;
        return;
    }

    uint64_t remaining = best_deadline - now_ns;
    uint64_t min_ns = tpp_assist_timing_observed_min_ns(timing);
    if (remaining < min_ns) {
        plan_out->is_reprobe = true;
        plan_out->reprobe_elapsed_ns =
            (timing->has_attempt && now_ns >= timing->last_attempt_ns)
                ? (now_ns - timing->last_attempt_ns) : 0ULL;
    }

    uint32_t rows_to_read = geom->rows;
    if (opts->allow_partial_reads) {
        uint64_t needed_rows = (uint64_t)max_row + 1ULL + (uint64_t)opts->partial_row_margin;
        if (needed_rows < (uint64_t)geom->rows) {
            rows_to_read = (uint32_t)needed_rows;
        }
    }

    uint32_t full_bytes = geom->rows * geom->cols * 2U;
    uint32_t req_bytes = rows_to_read * geom->cols * 2U;
    uint32_t n_chunks = (req_bytes + TPP_PIXART_BURST_PAYLOAD - 1U) / TPP_PIXART_BURST_PAYLOAD;

    uint32_t capped_bytes = n_chunks * TPP_PIXART_BURST_PAYLOAD;
    if (capped_bytes > full_bytes) capped_bytes = full_bytes;

    plan_out->should_read = true;
    plan_out->n_chunks = n_chunks;
    plan_out->total_bytes = capped_bytes;
    plan_out->rows_read = rows_to_read;
}

uint32_t tpp_pixart_unpack_sram(const uint8_t *raw_bytes,
                                uint32_t n_raw_bytes,
                                uint32_t rows,
                                uint32_t cols,
                                int16_t *cells_out,
                                uint32_t *decoded_cells_out) {
    if (decoded_cells_out) *decoded_cells_out = 0U;
    if (!cells_out || rows == 0U || cols == 0U) return 0U;
    uint64_t n_cells_u64 = (uint64_t)rows * (uint64_t)cols;
    if (n_cells_u64 > TPP_HEATMAP_MAX_CELLS) return 0U;

    uint32_t n_cells = (uint32_t)n_cells_u64;
    uint32_t avail_cells = raw_bytes ? (n_raw_bytes / 2U) : 0U;
    if (avail_cells > n_cells) avail_cells = n_cells;

    for (uint32_t i = 0; i < avail_cells; i++) {
        uint16_t u = tpp_pixart_decode_u16_le(raw_bytes[2U * i], raw_bytes[2U * i + 1U]);
        cells_out[i] = (int16_t)u;
    }
    if (avail_cells < n_cells) {
        memset(&cells_out[avail_cells], 0, (size_t)(n_cells - avail_cells) * sizeof(int16_t));
    }
    if (decoded_cells_out) *decoded_cells_out = avail_cells;
    return n_cells;
}

bool tpp_pixart_frame_is_plausible(const int16_t *cells,
                                   uint32_t decoded_cells,
                                   uint32_t total_cells) {
    if (!cells || decoded_cells == 0U || decoded_cells > total_cells) {
        return false;
    }
    uint32_t active_cells = 0U;
    uint32_t deep_neg_cells = 0U;
    for (uint32_t i = 0U; i < decoded_cells; i++) {
        int32_t v = (int32_t)cells[i];
        if (v < TPP_PIXART_CELL_MIN_VALID || v > TPP_PIXART_CELL_MAX_VALID) {
            return false;
        }
        if (v > TPP_PIXART_ACTIVE_CELL_THRESH) {
            active_cells++;
        } else if (v < TPP_PIXART_DEEP_NEG_THRESH) {
            deep_neg_cells++;
        }
    }
    if ((uint64_t)deep_neg_cells * 10ULL > (uint64_t)decoded_cells) {
        return false;
    }
    if ((uint64_t)active_cells * 4ULL > (uint64_t)total_cells * 3ULL) {
        return false;
    }
    return true;
}

uint32_t tpp_pixart_read_ok_log_level(int n_targets, int n_matched) {
    if (n_targets > 0 && n_matched < n_targets) {
        return TPP_LOG_DEBUG;
    }
    return TPP_LOG_TRACE;
}
