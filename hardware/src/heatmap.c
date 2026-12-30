#include "touchpadphysics-heatmap.h"

#include <limits.h>
#include <math.h>
#include <string.h>

#define TPP_HEATMAP_PI      3.14159265358979323846
#define TPP_HEATMAP_HALF_PI (0.5 * TPP_HEATMAP_PI)

#define TPP_HEATMAP_DEFAULT_CELL_THRESHOLD  70.0
#define TPP_HEATMAP_DEFAULT_SADDLE_RATIO    0.70
#define TPP_HEATMAP_DEFAULT_REFERENCE_PEAK  1900.0
#define TPP_HEATMAP_DEFAULT_MATCH_RADIUS_MM 18.0

_Static_assert(TPP_HEATMAP_MAX_CELLS <= INT16_MAX, "cell indices fit in int16_t");

typedef struct {
    double sum_w;
    double sum_wx;
    double sum_wy;
    double cov_xx;
    double cov_yy;
    double cov_xy;
    double centroid_x_mm;
    double centroid_y_mm;
    double peak;
    uint32_t cell_count;
} tpp_blob_accum_t;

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

static double cell_x_mm(double pitch_x, uint32_t col) {
    return ((double)col + 0.5) * pitch_x;
}

static double cell_y_mm(const tpp_heatmap_geometry_t *geom, double pitch_y, uint32_t row) {
    double from_top = ((double)row + 0.5) * pitch_y;
    return geom->origin_top_left ? (geom->height_mm - from_top) : from_top;
}

static bool resolve_params(const tpp_heatmap_params_t *params, tpp_heatmap_params_t *out) {
    if (params) {
        if (!tpp_heatmap_params_validate(params)) return false;
        *out = *params;
    } else {
        tpp_heatmap_params_default(out);
    }
    return true;
}

static void watershed_label_cells(const int16_t *cells,
                                  int rows,
                                  int cols,
                                  double cell_threshold,
                                  int16_t *label) {
    const int n_cells = rows * cols;
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            int idx = r * cols + c;
            if ((double)cells[idx] < cell_threshold) continue;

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
                        if ((double)cells[nidx] >= cell_threshold &&
                            (cells[nidx] > best_val ||
                             (cells[nidx] == best_val && nidx < best))) {
                            best_val = cells[nidx];
                            best = nidx;
                        }
                    }
                }
                if (best == cur) break;
                if (label[best] >= 0) {
                    cur = label[best];
                    break;
                }
                cur = best;
            }
            label[idx] = (int16_t)cur;
        }
    }
}

static void merge_saddle_basins(const int16_t *cells,
                                int rows,
                                int cols,
                                double saddle_ratio,
                                const int16_t *label,
                                int16_t *uf_parent) {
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
                    int16_t min_peak = (cells[ra] < cells[rb]) ? cells[ra] : cells[rb];
                    if ((double)saddle >= saddle_ratio * (double)min_peak) {
                        if (cells[rb] > cells[ra]) {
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
}

static int select_top_basin_roots(const int16_t *cells,
                                  int n_cells,
                                  int limit,
                                  int16_t *label,
                                  int16_t *uf_parent,
                                  int16_t *root_to_blob) {
    int16_t top_roots[TPP_HEATMAP_MAX_BLOBS];
    int n_top = 0;

    for (int i = 0; i < n_cells; i++) {
        root_to_blob[i] = -1;
        if (label[i] < 0) continue;
        int16_t root = uf_find(uf_parent, label[i]);
        label[i] = root;
        if (root != i) continue;

        int16_t peak = cells[root];
        if (n_top == limit && peak <= cells[top_roots[n_top - 1]]) {
            continue;
        }
        int pos = (n_top < limit) ? n_top++ : (limit - 1);
        while (pos > 0 && cells[top_roots[pos - 1]] < peak) {
            top_roots[pos] = top_roots[pos - 1];
            pos--;
        }
        top_roots[pos] = root;
    }

    for (int k = 0; k < n_top; k++) {
        root_to_blob[top_roots[k]] = (int16_t)k;
    }
    return n_top;
}

static void fit_blob_ellipses(const int16_t *cells,
                              const tpp_heatmap_geometry_t *geom,
                              const int16_t *label,
                              const int16_t *root_to_blob,
                              int n_blobs,
                              tpp_heatmap_blob_t *blobs_out) {
    const int rows = (int)geom->rows;
    const int cols = (int)geom->cols;
    const double pitch_x = geom->width_mm / (double)cols;
    const double pitch_y = geom->height_mm / (double)rows;
    const double min_pitch = (pitch_x < pitch_y) ? pitch_x : pitch_y;
    const double min_var = (0.5 * min_pitch) * (0.5 * min_pitch);

    tpp_blob_accum_t accum[TPP_HEATMAP_MAX_BLOBS];
    memset(accum, 0, (size_t)n_blobs * sizeof(accum[0]));

    for (int r = 0; r < rows; r++) {
        double y_mm = cell_y_mm(geom, pitch_y, (uint32_t)r);
        for (int c = 0; c < cols; c++) {
            int i = r * cols + c;
            if (label[i] < 0) continue;
            int bidx = root_to_blob[label[i]];
            if (bidx < 0) continue;
            tpp_blob_accum_t *acc = &accum[bidx];
            double w = (double)cells[i];
            acc->sum_w += w;
            acc->sum_wx += w * cell_x_mm(pitch_x, (uint32_t)c);
            acc->sum_wy += w * y_mm;
            if (w > acc->peak) acc->peak = w;
            acc->cell_count++;
        }
    }

    for (int b = 0; b < n_blobs; b++) {
        accum[b].centroid_x_mm = accum[b].sum_wx / accum[b].sum_w;
        accum[b].centroid_y_mm = accum[b].sum_wy / accum[b].sum_w;
    }

    for (int r = 0; r < rows; r++) {
        double y_mm = cell_y_mm(geom, pitch_y, (uint32_t)r);
        for (int c = 0; c < cols; c++) {
            int i = r * cols + c;
            if (label[i] < 0) continue;
            int bidx = root_to_blob[label[i]];
            if (bidx < 0) continue;
            tpp_blob_accum_t *acc = &accum[bidx];
            double w = (double)cells[i];
            double dx = cell_x_mm(pitch_x, (uint32_t)c) - acc->centroid_x_mm;
            double dy = y_mm - acc->centroid_y_mm;
            acc->cov_xx += w * dx * dx;
            acc->cov_yy += w * dy * dy;
            acc->cov_xy += w * dx * dy;
        }
    }

    for (int b = 0; b < n_blobs; b++) {
        const tpp_blob_accum_t *acc = &accum[b];
        /* Include uniform sensor-pad Sheppard variance (pitch^2 / 12). */
        double xx = (acc->cov_xx / acc->sum_w) + (pitch_x * pitch_x) / 12.0;
        double yy = (acc->cov_yy / acc->sum_w) + (pitch_y * pitch_y) / 12.0;
        double xy = acc->cov_xy / acc->sum_w;
        double half_tr = 0.5 * (xx + yy);
        double half_diff = 0.5 * (xx - yy);
        double disc = hypot(half_diff, xy);
        double lam1 = half_tr + disc;
        double lam2 = half_tr - disc;
        if (lam1 < min_var) lam1 = min_var;
        if (lam2 < min_var) lam2 = min_var;

        double angle = (disc > 1e-9) ? (0.5 * atan2(2.0 * xy, xx - yy)) : 0.0;
        if (angle <= -TPP_HEATMAP_HALF_PI) {
            angle = TPP_HEATMAP_HALF_PI;
        }

        tpp_heatmap_blob_t *dst = &blobs_out[b];
        memset(dst, 0, sizeof(*dst));
        dst->centroid_x_mm = acc->centroid_x_mm;
        dst->centroid_y_mm = acc->centroid_y_mm;
        dst->major_mm = 4.0 * sqrt(lam1);
        dst->minor_mm = 4.0 * sqrt(lam2);
        dst->orientation_rad = angle;
        dst->peak = acc->peak;
        dst->sum = acc->sum_w;
        dst->cell_count = acc->cell_count;
    }
}

static int clamp_grid_index(double scaled, int limit) {
    if (!isfinite(scaled) || scaled <= 0.0) return 0;
    if (scaled >= (double)(limit - 1)) return limit - 1;
    return (int)floor(scaled);
}

static double sample_local_peak_3x3(const int16_t *cells,
                                    const tpp_heatmap_geometry_t *geom,
                                    double x_mm,
                                    double y_mm) {
    int cols = (int)geom->cols;
    int rows = (int)geom->rows;
    double from_top = geom->origin_top_left ? (geom->height_mm - y_mm) : y_mm;
    int col = clamp_grid_index((x_mm / geom->width_mm) * (double)cols, cols);
    int row = clamp_grid_index((from_top / geom->height_mm) * (double)rows, rows);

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

bool tpp_heatmap_geometry_validate(const tpp_heatmap_geometry_t *geom) {
    if (!geom) return false;
    if (geom->rows == 0U || geom->cols == 0U) return false;
    if ((uint64_t)geom->rows * (uint64_t)geom->cols > TPP_HEATMAP_MAX_CELLS) return false;
    if (!isfinite(geom->width_mm) || geom->width_mm <= 0.0) return false;
    if (!isfinite(geom->height_mm) || geom->height_mm <= 0.0) return false;
    return true;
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
    if (!cells || !tpp_heatmap_geometry_validate(geom) || !blobs_out || max_blobs <= 0) return 0;

    tpp_heatmap_params_t cfg;
    if (!resolve_params(params, &cfg)) return 0;

    const int rows = (int)geom->rows;
    const int cols = (int)geom->cols;
    const int n_cells = rows * cols;
    const int limit = (max_blobs < TPP_HEATMAP_MAX_BLOBS) ? max_blobs : TPP_HEATMAP_MAX_BLOBS;

    int16_t label[TPP_HEATMAP_MAX_CELLS];
    int16_t uf_parent[TPP_HEATMAP_MAX_CELLS];
    int16_t root_to_blob[TPP_HEATMAP_MAX_CELLS];

    for (int i = 0; i < n_cells; i++) {
        label[i] = -1;
        uf_parent[i] = (int16_t)i;
    }

    watershed_label_cells(cells, rows, cols, cfg.cell_threshold, label);
    merge_saddle_basins(cells, rows, cols, cfg.saddle_ratio, label, uf_parent);
    int n_emit = select_top_basin_roots(cells, n_cells, limit, label, uf_parent, root_to_blob);
    if (n_emit > 0) {
        fit_blob_ellipses(cells, geom, label, root_to_blob, n_emit, blobs_out);
    }
    return n_emit;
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
    if (!tpp_heatmap_geometry_validate(geom) || !targets || n_targets <= 0 ||
        !out_items || max_items <= 0) {
        return 0;
    }

    tpp_heatmap_params_t cfg;
    if (!resolve_params(params, &cfg)) return 0;

    if (!blobs || n_blobs < 0) n_blobs = 0;

    int n_out = 0;
    for (int i = 0; i < n_targets && n_out < max_items; i++) {
        const tpp_telemetry_target_t *t = &targets[i];
        if (!isfinite(t->x_mm) || !isfinite(t->y_mm)) continue;

        int best_blob = -1;
        double best_dist = cfg.match_radius_mm;
        for (int b = 0; b < n_blobs; b++) {
            double d = hypot(blobs[b].centroid_x_mm - t->x_mm,
                             blobs[b].centroid_y_mm - t->y_mm);
            if (d <= cfg.match_radius_mm && (best_blob < 0 || d < best_dist)) {
                best_dist = d;
                best_blob = b;
            }
        }

        if (best_blob < 0 && !cells) continue;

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
        } else {
            /* Ultra-faint touch below cell_threshold: emit calibrated local peak pressure. */
            double local_peak = sample_local_peak_3x3(cells, geom, t->x_mm, t->y_mm);
            dst->flags = TPP_CONTACT_HAS_PRESSURE;
            dst->pressure = local_peak / cfg.reference_peak;
        }
    }
    return n_out;
}
