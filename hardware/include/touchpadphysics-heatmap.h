#ifndef TOUCHPADPHYSICS_HEATMAP_H
#define TOUCHPADPHYSICS_HEATMAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TPP_HEATMAP_MAX_CELLS 2048
#define TPP_HEATMAP_MAX_BLOBS 32

typedef struct {
    uint32_t rows;               /* number of sensor rows (> 0) */
    uint32_t cols;               /* number of sensor columns (> 0, rows * cols <= TPP_HEATMAP_MAX_CELLS) */
    double width_mm;             /* physical touchpad width in mm (> 0) */
    double height_mm;            /* physical touchpad height in mm (> 0) */
    bool origin_top_left;        /* true when row 0 is the top edge (flipped into bottom-left tpp y_mm) */
    uint8_t reserved[7];         /* always 0 */
} tpp_heatmap_geometry_t;

typedef struct {
    double cell_threshold;       /* minimum cell signal to enter a watershed basin (default 70.0) */
    double saddle_ratio;         /* merge adjacent basins when saddle >= saddle_ratio * min_peak (default 0.70) */
    double reference_peak;       /* typical fingertip peak for pressure = peak / reference_peak (default 1900.0) */
    double match_radius_mm;      /* max centroid-to-contact distance in mm for blob matching (default 18.0) */
} tpp_heatmap_params_t;

typedef struct {
    double centroid_x_mm;        /* intensity-weighted centroid X from left edge (mm) */
    double centroid_y_mm;        /* intensity-weighted centroid Y from bottom edge (mm) */
    double major_mm;             /* PCA ellipse major axis length (mm) */
    double minor_mm;             /* PCA ellipse minor axis length (mm) */
    double orientation_rad;      /* major-axis angle in (-pi/2, pi/2] from +x (rad) */
    double peak;                 /* peak cell value inside this basin */
    double sum;                  /* sum of active cell values inside this basin */
    uint32_t cell_count;         /* number of active cells in this basin */
    uint32_t reserved;           /* always 0 */
} tpp_heatmap_blob_t;

/* Return true when dimensions are finite and positive and rows * cols <= TPP_HEATMAP_MAX_CELLS. */
TPP_API bool tpp_heatmap_geometry_validate(const tpp_heatmap_geometry_t *geom);

/* Populate default segmentation and matching parameters. */
TPP_API void tpp_heatmap_params_default(tpp_heatmap_params_t *params);

/* Return true when all parameters are finite and within valid bounds. */
TPP_API bool tpp_heatmap_params_validate(const tpp_heatmap_params_t *params);

/* Segment a row-major signed 16-bit 2D capacitance matrix into contact blobs using
 * steepest-ascent watershed, iterative saddle merge, and intensity-weighted PCA.
 * Writes up to max_blobs blobs sorted by descending peak and returns the count written.
 */
TPP_API int tpp_heatmap_segment(const int16_t *cells,
                                const tpp_heatmap_geometry_t *geom,
                                const tpp_heatmap_params_t *params,
                                tpp_heatmap_blob_t *blobs_out,
                                int max_blobs);

/* Match demanded contact targets against segmented blobs using pure geometric coordinates.
 * Emits TPP_CONTACT_HAS_ELLIPSE | TPP_CONTACT_HAS_ORIENTATION | TPP_CONTACT_HAS_PRESSURE for
 * matched blobs, or TPP_CONTACT_HAS_PRESSURE from a local 3x3 peak when a faint touch falls
 * below cell_threshold. Targets with non-finite coordinates are skipped, and unmatched targets
 * are skipped when cells == NULL so every written item carries non-zero telemetry flags.
 * Returns the number of telemetry items written into out_items.
 */
TPP_API int tpp_heatmap_match_targets(const int16_t *cells,
                                      const tpp_heatmap_geometry_t *geom,
                                      const tpp_heatmap_params_t *params,
                                      const tpp_heatmap_blob_t *blobs,
                                      int n_blobs,
                                      const tpp_telemetry_target_t *targets,
                                      int n_targets,
                                      uint64_t sample_time_ns,
                                      tpp_contact_telemetry_t *out_items,
                                      int max_items);

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(tpp_heatmap_geometry_t) == 32, "tpp_heatmap_geometry_t size");
_Static_assert(offsetof(tpp_heatmap_geometry_t, rows) == 0, "tpp_heatmap_geometry_t.rows");
_Static_assert(offsetof(tpp_heatmap_geometry_t, cols) == 4, "tpp_heatmap_geometry_t.cols");
_Static_assert(offsetof(tpp_heatmap_geometry_t, width_mm) == 8, "tpp_heatmap_geometry_t.width_mm");
_Static_assert(offsetof(tpp_heatmap_geometry_t, height_mm) == 16, "tpp_heatmap_geometry_t.height_mm");
_Static_assert(offsetof(tpp_heatmap_geometry_t, origin_top_left) == 24, "tpp_heatmap_geometry_t.origin_top_left");
_Static_assert(offsetof(tpp_heatmap_geometry_t, reserved) == 25, "tpp_heatmap_geometry_t.reserved");

_Static_assert(sizeof(tpp_heatmap_params_t) == 32, "tpp_heatmap_params_t size");
_Static_assert(offsetof(tpp_heatmap_params_t, cell_threshold) == 0, "tpp_heatmap_params_t.cell_threshold");
_Static_assert(offsetof(tpp_heatmap_params_t, saddle_ratio) == 8, "tpp_heatmap_params_t.saddle_ratio");
_Static_assert(offsetof(tpp_heatmap_params_t, reference_peak) == 16, "tpp_heatmap_params_t.reference_peak");
_Static_assert(offsetof(tpp_heatmap_params_t, match_radius_mm) == 24, "tpp_heatmap_params_t.match_radius_mm");

_Static_assert(sizeof(tpp_heatmap_blob_t) == 64, "tpp_heatmap_blob_t size");
_Static_assert(offsetof(tpp_heatmap_blob_t, centroid_x_mm) == 0, "tpp_heatmap_blob_t.centroid_x_mm");
_Static_assert(offsetof(tpp_heatmap_blob_t, centroid_y_mm) == 8, "tpp_heatmap_blob_t.centroid_y_mm");
_Static_assert(offsetof(tpp_heatmap_blob_t, major_mm) == 16, "tpp_heatmap_blob_t.major_mm");
_Static_assert(offsetof(tpp_heatmap_blob_t, minor_mm) == 24, "tpp_heatmap_blob_t.minor_mm");
_Static_assert(offsetof(tpp_heatmap_blob_t, orientation_rad) == 32, "tpp_heatmap_blob_t.orientation_rad");
_Static_assert(offsetof(tpp_heatmap_blob_t, peak) == 40, "tpp_heatmap_blob_t.peak");
_Static_assert(offsetof(tpp_heatmap_blob_t, sum) == 48, "tpp_heatmap_blob_t.sum");
_Static_assert(offsetof(tpp_heatmap_blob_t, cell_count) == 56, "tpp_heatmap_blob_t.cell_count");
_Static_assert(offsetof(tpp_heatmap_blob_t, reserved) == 60, "tpp_heatmap_blob_t.reserved");
#endif

#ifdef __cplusplus
}
#endif

#endif /* TOUCHPADPHYSICS_HEATMAP_H */
