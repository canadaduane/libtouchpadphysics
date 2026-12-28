#include "touchpadphysics-heatmap.h"

#include <math.h>
#include <string.h>

#define TPP_HEATMAP_DEFAULT_CELL_THRESHOLD  70.0
#define TPP_HEATMAP_DEFAULT_SADDLE_RATIO    0.70
#define TPP_HEATMAP_DEFAULT_REFERENCE_PEAK  1900.0
#define TPP_HEATMAP_DEFAULT_MATCH_RADIUS_MM 18.0

static bool geom_is_valid(const tpp_heatmap_geometry_t *geom) {
    if (!geom) return false;
    if (geom->rows == 0U || geom->cols == 0U) return false;
    if ((uint64_t)geom->rows * (uint64_t)geom->cols > TPP_HEATMAP_MAX_CELLS) return false;
    if (!isfinite(geom->width_mm) || geom->width_mm <= 0.0) return false;
    if (!isfinite(geom->height_mm) || geom->height_mm <= 0.0) return false;
    return true;
}

static int16_t uf_find(int16_t *parent, int16_t x) {
    int16_t r = x;
    while (parent[r] != r) {
        r = parent[r];
    }
    while (parent[x] != r) {
        int16_t next = parent[x];
        parent[x] = r;
        x = next;
    }
    return r;
}

static double cell_x_mm(const tpp_heatmap_geometry_t *geom, uint32_t col) {
    double pitch_x = geom->width_mm / (double)geom->cols;
    return ((double)col + 0.5) * pitch_x;
}

static double cell_y_mm(const tpp_heatmap_geometry_t *geom, uint32_t row) {
    double pitch_y = geom->height_mm / (double)geom->rows;
    double from_top = ((double)row + 0.5) * pitch_y;
    return geom->origin_top_left ? (geom->height_mm - from_top) : from_top;
}

void tpp_heatmap_params_default(tpp_heatmap_params_t *params) {
    if (!params) return;
    memset(params, 0, sizeof(*params));
    params->cell_threshold = TPP_HEATMAP_DEFAULT_CELL_THRESHOLD;
    params->saddle_ratio = TPP_HEATMAP_DEFAULT_SADDLE_RATIO;
    params->reference_peak = TPP_HEATMAP_DEFAULT_REFERENCE_PEAK;
    params->match_radius_mm = TPP_HEATMAP_DEFAULT_MATCH_RADIUS_MM;
}

bool tpp_heatmap_params_validate(const tpp_heatmap_params_t *params) {
    if (!params) return false;
    if (!isfinite(params->cell_threshold) || params->cell_threshold <= 0.0) return false;
    if (!isfinite(params->saddle_ratio) ||
        params->saddle_ratio <= 0.0 ||
        params->saddle_ratio > 1.0) {
        return false;
    }
    if (!isfinite(params->reference_peak) || params->reference_peak <= 0.0) return false;
    if (!isfinite(params->match_radius_mm) || params->match_radius_mm <= 0.0) return false;
    return true;
}

int tpp_heatmap_segment(const int16_t *cells,
                        const tpp_heatmap_geometry_t *geom,
                        const tpp_heatmap_params_t *params,
                        tpp_heatmap_blob_t *blobs_out,
                        int max_blobs) {
    if (!cells || !geom_is_valid(geom) || !blobs_out || max_blobs <= 0) return 0;

    tpp_heatmap_params_t cfg;
    if (params) {
        if (!tpp_heatmap_params_validate(params)) return 0;
        cfg = *params;
    } else {
        tpp_heatmap_params_default(&cfg);
    }

    const int rows = (int)geom->rows;
    const int cols = (int)geom->cols;
    const int n_cells = rows * cols;
    const double pitch_x = geom->width_mm / (double)cols;
    const double pitch_y = geom->height_mm / (double)rows;
    const double min_pitch = (pitch_x < pitch_y) ? pitch_x : pitch_y;
    const double min_var = (0.5 * min_pitch) * (0.5 * min_pitch);

    int16_t label[TPP_HEATMAP_MAX_CELLS];
    int16_t uf_parent[TPP_HEATMAP_MAX_CELLS];
    int16_t basin_peak[TPP_HEATMAP_MAX_CELLS];

    for (int i = 0; i < n_cells; i++) {
        label[i] = -1;
        uf_parent[i] = (int16_t)i;
        basin_peak[i] = cells[i];
    }

    /* 1. Steepest-ascent 8-neighbor label propagation to local peaks. */
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            int idx = r * cols + c;
            if ((double)cells[idx] < cfg.cell_threshold) continue;

            int cur = idx;
            for (int step = 0; step < n_cells; step++) {
                int cr = cur / cols;
                int cc = cur % cols;
                int best = cur;
                int16_t best_val = cells[cur];
                for (int dr = -1; dr <= 1; dr++) {
                    int nr = cr + dr;
                    if (nr < 0 || nr >= rows) continue;
                    for (int dc = -1; dc <= 1; dc++) {
                        int nc = cc + dc;
                        if ((dr == 0 && dc == 0) || nc < 0 || nc >= cols) continue;
                        int nidx = nr * cols + nc;
                        if ((double)cells[nidx] >= cfg.cell_threshold &&
                            (cells[nidx] > best_val ||
                             (cells[nidx] == best_val && nidx < best))) {
                            best_val = cells[nidx];
                            best = nidx;
                        }
                    }
                }
                if (best == cur) break;
                cur = best;
            }
            label[idx] = (int16_t)cur;
        }
    }

    /* 2. Iterative saddle merge across 8-connected boundary pairs. */
    static const int fwd_dr[4] = { 0, 1, 1, 1 };
    static const int fwd_dc[4] = { 1, -1, 0, 1 };
    bool merged = true;
    while (merged) {
        merged = false;
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                int i = r * cols + c;
                if (label[i] < 0) continue;
                for (int k = 0; k < 4; k++) {
                    int nr = r + fwd_dr[k];
                    int nc = c + fwd_dc[k];
                    if (nr < 0 || nr >= rows || nc < 0 || nc >= cols) continue;
                    int j = nr * cols + nc;
                    if (label[j] < 0) continue;
                    int16_t ra = uf_find(uf_parent, label[i]);
                    int16_t rb = uf_find(uf_parent, label[j]);
                    if (ra == rb) continue;
                    int16_t saddle = (cells[i] < cells[j]) ? cells[i] : cells[j];
                    int16_t min_peak =
                        (basin_peak[ra] < basin_peak[rb]) ? basin_peak[ra] : basin_peak[rb];
                    if ((double)saddle >= cfg.saddle_ratio * (double)min_peak) {
                        if (basin_peak[rb] > basin_peak[ra]) {
                            uf_parent[ra] = rb;
                        } else {
                            uf_parent[rb] = ra;
                        }
                        merged = true;
                    }
                }
            }
        }
    }

    /* 3. Compress roots and gather distinct basins (up to TPP_HEATMAP_MAX_BLOBS). */
    int16_t blob_roots[TPP_HEATMAP_MAX_BLOBS];
    double sum_w[TPP_HEATMAP_MAX_BLOBS];
    double sum_wx[TPP_HEATMAP_MAX_BLOBS];
    double sum_wy[TPP_HEATMAP_MAX_BLOBS];
    double peak_val[TPP_HEATMAP_MAX_BLOBS];
    uint32_t cell_cnt[TPP_HEATMAP_MAX_BLOBS];
    int n_found = 0;

    int16_t root_to_blob[TPP_HEATMAP_MAX_CELLS];
    for (int i = 0; i < n_cells; i++) {
        root_to_blob[i] = -1;
    }

    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            int i = r * cols + c;
            if (label[i] < 0) continue;
            int16_t root = uf_find(uf_parent, label[i]);
            label[i] = root;
            int bidx = root_to_blob[root];
            if (bidx < 0) {
                if (n_found >= TPP_HEATMAP_MAX_BLOBS) continue;
                bidx = n_found++;
                root_to_blob[root] = (int16_t)bidx;
                blob_roots[bidx] = root;
                sum_w[bidx] = 0.0;
                sum_wx[bidx] = 0.0;
                sum_wy[bidx] = 0.0;
                peak_val[bidx] = 0.0;
                cell_cnt[bidx] = 0U;
            }
            double w = (double)cells[i];
            sum_w[bidx] += w;
            sum_wx[bidx] += w * cell_x_mm(geom, (uint32_t)c);
            sum_wy[bidx] += w * cell_y_mm(geom, (uint32_t)r);
            if (w > peak_val[bidx]) peak_val[bidx] = w;
            cell_cnt[bidx]++;
        }
    }

    double cov_xx[TPP_HEATMAP_MAX_BLOBS];
    double cov_yy[TPP_HEATMAP_MAX_BLOBS];
    double cov_xy[TPP_HEATMAP_MAX_BLOBS];
    double cx[TPP_HEATMAP_MAX_BLOBS];
    double cy[TPP_HEATMAP_MAX_BLOBS];
    for (int b = 0; b < n_found; b++) {
        cx[b] = sum_wx[b] / sum_w[b];
        cy[b] = sum_wy[b] / sum_w[b];
        cov_xx[b] = 0.0;
        cov_yy[b] = 0.0;
        cov_xy[b] = 0.0;
    }

    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            int i = r * cols + c;
            if (label[i] < 0) continue;
            int bidx = root_to_blob[label[i]];
            if (bidx < 0) continue;
            double w = (double)cells[i];
            double dx = cell_x_mm(geom, (uint32_t)c) - cx[bidx];
            double dy = cell_y_mm(geom, (uint32_t)r) - cy[bidx];
            cov_xx[bidx] += w * dx * dx;
            cov_yy[bidx] += w * dy * dy;
            cov_xy[bidx] += w * dx * dy;
        }
    }

    tpp_heatmap_blob_t all_blobs[TPP_HEATMAP_MAX_BLOBS];
    for (int b = 0; b < n_found; b++) {
        (void)blob_roots[b];
        /* Include uniform sensor-pad Sheppard variance (pitch^2 / 12). */
        double xx = (cov_xx[b] / sum_w[b]) + (pitch_x * pitch_x) / 12.0;
        double yy = (cov_yy[b] / sum_w[b]) + (pitch_y * pitch_y) / 12.0;
        double xy = cov_xy[b] / sum_w[b];
        double half_tr = 0.5 * (xx + yy);
        double half_diff = 0.5 * (xx - yy);
        double disc = hypot(half_diff, xy);
        double lam1 = half_tr + disc;
        double lam2 = half_tr - disc;
        if (lam1 < min_var) lam1 = min_var;
        if (lam2 < min_var) lam2 = min_var;

        tpp_heatmap_blob_t *dst = &all_blobs[b];
        memset(dst, 0, sizeof(*dst));
        dst->centroid_x_mm = cx[b];
        dst->centroid_y_mm = cy[b];
        dst->major_mm = 4.0 * sqrt(lam1);
        dst->minor_mm = 4.0 * sqrt(lam2);
        dst->orientation_rad = (disc > 1e-9) ? (0.5 * atan2(2.0 * xy, xx - yy)) : 0.0;
        dst->peak = peak_val[b];
        dst->sum = sum_w[b];
        dst->cell_count = cell_cnt[b];
    }

    /* Sort by descending peak (insertion sort; n_found <= 32). */
    for (int i = 1; i < n_found; i++) {
        tpp_heatmap_blob_t key = all_blobs[i];
        int j = i - 1;
        while (j >= 0 && all_blobs[j].peak < key.peak) {
            all_blobs[j + 1] = all_blobs[j];
            j--;
        }
        all_blobs[j + 1] = key;
    }

    int n_emit = (n_found < max_blobs) ? n_found : max_blobs;
    for (int i = 0; i < n_emit; i++) {
        blobs_out[i] = all_blobs[i];
    }
    return n_emit;
}

static double sample_local_peak_3x3(const int16_t *cells,
                                    const tpp_heatmap_geometry_t *geom,
                                    double x_mm,
                                    double y_mm) {
    int cols = (int)geom->cols;
    int rows = (int)geom->rows;
    double from_top = geom->origin_top_left ? (geom->height_mm - y_mm) : y_mm;
    int col = (int)floor((x_mm / geom->width_mm) * (double)cols);
    int row = (int)floor((from_top / geom->height_mm) * (double)rows);
    if (col < 0) col = 0;
    if (col >= cols) col = cols - 1;
    if (row < 0) row = 0;
    if (row >= rows) row = rows - 1;

    double best = 0.0;
    for (int dr = -1; dr <= 1; dr++) {
        int nr = row + dr;
        if (nr < 0 || nr >= rows) continue;
        for (int dc = -1; dc <= 1; dc++) {
            int nc = col + dc;
            if (nc < 0 || nc >= cols) continue;
            double v = (double)cells[nr * cols + nc];
            if (v > best) best = v;
        }
    }
    return best;
}

int tpp_heatmap_match_targets(const int16_t *cells,
                              const tpp_heatmap_geometry_t *geom,
                              const tpp_heatmap_params_t *params,
                              const tpp_heatmap_blob_t *blobs,
                              int n_blobs,
                              const tpp_telemetry_target_t *targets,
                              int n_targets,
                              uint64_t sample_time_ns,
                              tpp_contact_telemetry_t *out_items,
                              int max_items) {
    if (!geom_is_valid(geom) || !targets || n_targets <= 0 || !out_items || max_items <= 0) {
        return 0;
    }

    tpp_heatmap_params_t cfg;
    if (params) {
        if (!tpp_heatmap_params_validate(params)) return 0;
        cfg = *params;
    } else {
        tpp_heatmap_params_default(&cfg);
    }

    if (!blobs || n_blobs < 0) n_blobs = 0;

    int n_out = 0;
    for (int i = 0; i < n_targets && n_out < max_items; i++) {
        const tpp_telemetry_target_t *t = &targets[i];
        int best_blob = -1;
        double best_dist = cfg.match_radius_mm;

        for (int b = 0; b < n_blobs; b++) {
            double d = hypot(blobs[b].centroid_x_mm - t->x_mm,
                             blobs[b].centroid_y_mm - t->y_mm);
            if (d <= best_dist) {
                best_dist = d;
                best_blob = b;
            }
        }

        tpp_contact_telemetry_t *dst = &out_items[n_out++];
        memset(dst, 0, sizeof(*dst));
        dst->contact_id = t->contact_id;
        dst->sample_time_ns = sample_time_ns;

        if (best_blob >= 0) {
            const tpp_heatmap_blob_t *blob = &blobs[best_blob];
            dst->flags = TPP_CONTACT_HAS_ELLIPSE |
                         TPP_CONTACT_HAS_ORIENTATION |
                         TPP_CONTACT_HAS_PRESSURE;
            dst->major_mm = blob->major_mm;
            dst->minor_mm = blob->minor_mm;
            dst->orientation_rad = blob->orientation_rad;
            dst->pressure = (blob->peak > 0.0) ? (blob->peak / cfg.reference_peak) : 0.0;
        } else if (cells) {
            /* Ultra-faint touch below cell_threshold: emit calibrated local peak pressure. */
            double local_peak = sample_local_peak_3x3(cells, geom, t->x_mm, t->y_mm);
            dst->flags = TPP_CONTACT_HAS_PRESSURE;
            dst->pressure = local_peak / cfg.reference_peak;
        }
    }
    return n_out;
}
