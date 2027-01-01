#ifndef TPP_HARDWARE_HEATMAP_INTERNAL_H
#define TPP_HARDWARE_HEATMAP_INTERNAL_H

#include <math.h>
#include <stdint.h>

#include "touchpadphysics-heatmap.h"

static inline uint32_t tpp_heatmap_clamp_index(double scaled, uint32_t limit) {
    if (limit == 0U || !isfinite(scaled) || scaled <= 0.0) return 0U;
    if (scaled >= (double)(limit - 1U)) return limit - 1U;
    return (uint32_t)floor(scaled);
}

static inline uint32_t tpp_heatmap_x_to_col(const tpp_heatmap_geometry_t *geom, double x_mm) {
    return tpp_heatmap_clamp_index((x_mm / geom->width_mm) * (double)geom->cols, geom->cols);
}

static inline uint32_t tpp_heatmap_y_to_row(const tpp_heatmap_geometry_t *geom, double y_mm) {
    double from_top = geom->origin_top_left ? (geom->height_mm - y_mm) : y_mm;
    return tpp_heatmap_clamp_index((from_top / geom->height_mm) * (double)geom->rows, geom->rows);
}

#endif /* TPP_HARDWARE_HEATMAP_INTERNAL_H */
