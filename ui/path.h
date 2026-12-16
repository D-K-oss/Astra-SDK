/* Astra UI: fixed-point vector paths, arcs, strokes and analytic fill rasterization. Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "draw.h"
#include "transform.h"
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Path interior fill rule matching WinUI FillRule. */
typedef enum astra_fill_rule {
    ASTRA_FILL_EVEN_ODD = 0,
    ASTRA_FILL_NON_ZERO = 1
} astra_fill_rule;

/* Stroke line cap shape matching WinUI PenLineCap. */
typedef enum astra_line_cap {
    ASTRA_CAP_FLAT = 0,
    ASTRA_CAP_SQUARE = 1,
    ASTRA_CAP_ROUND = 2,
    ASTRA_CAP_TRIANGLE = 3
} astra_line_cap;

/* Stroke line join shape matching WinUI PenLineJoin. */
typedef enum astra_line_join {
    ASTRA_JOIN_MITER = 0,
    ASTRA_JOIN_BEVEL = 1,
    ASTRA_JOIN_ROUND = 2
} astra_line_join;

/* Read-only view of a fixed-point vector path (usable with static compiled tables without allocation).
   astra_path_cmd and astra_path_seg are defined in template.h (included via tree.h) so compiled tables
   bind directly into astra_path_data without copying. */
typedef struct astra_path_data {
    const astra_path_seg *segs;
    uint32_t count;
    astra_fill_rule fill_rule;
} astra_path_data;

/* Growable fixed-point vector path backed by a caller-supplied allocator. */
typedef struct astra_path {
    astra_allocator alloc;
    astra_path_seg *segs;
    uint32_t count;
    uint32_t cap;
    astra_fill_rule fill_rule;
} astra_path;

/* Stroke expansion parameters matching WinUI Shape stroke properties.
   dash_array and dash_offset are expressed in multiples of thickness (matching WinUI StrokeDashArray). */
typedef struct astra_stroke_style {
    astra_fixed thickness;
    astra_line_cap start_cap;
    astra_line_cap end_cap;
    astra_line_cap dash_cap;
    astra_line_join line_join;
    astra_fixed miter_limit; /* <= 0 defaults to WinUI 10.0 */
    const astra_fixed *dash_array;
    uint32_t dash_count;
    astra_fixed dash_offset;
} astra_stroke_style;

/* Per-pixel shader callback receiving local-space Q30 coordinates and returning straight 0xAARRGGBB. */
typedef uint32_t (*astra_path_shader_fn)(ASTRA_CONTEXT void *ctx, int64_t lx_q30, int64_t ly_q30);

/* Initialise an empty growable path with a caller-supplied allocator and fill rule. */
bool astra_path_init(astra_path *path, astra_allocator alloc, astra_fill_rule fill_rule);

/* Release all memory owned by path. */
void astra_path_destroy(astra_path *path);

/* Remove all segments from path while keeping its allocated buffer. */
void astra_path_clear(astra_path *path);

/* Return a read-only astra_path_data view of path. */
astra_path_data astra_path_view(const astra_path *path);

/* Append a MoveTo command starting a new subpath at (x, y). */
bool astra_path_move_to(astra_path *path, astra_fixed x, astra_fixed y);

/* Append a LineTo command to (x, y). */
bool astra_path_line_to(astra_path *path, astra_fixed x, astra_fixed y);

/* Append a quadratic Bezier curve with control point (cx, cy) and end point (x, y). */
bool astra_path_quad_to(astra_path *path, astra_fixed cx, astra_fixed cy, astra_fixed x, astra_fixed y);

/* Append a cubic Bezier curve with control points (c1x, c1y), (c2x, c2y) and end point (x, y). */
bool astra_path_cubic_to(astra_path *path, astra_fixed c1x, astra_fixed c1y, astra_fixed c2x, astra_fixed c2y, astra_fixed x, astra_fixed y);

/* Append an SVG/WinUI endpoint-parameterized elliptical arc to (x, y). */
bool astra_path_arc_to(astra_path *path, astra_fixed rx, astra_fixed ry, astra_fixed x_axis_rot_deg,
                    bool large_arc, bool sweep, astra_fixed x, astra_fixed y);

/* Append an elliptical arc parameterized by center (cx, cy), radii (rx, ry), start_deg and sweep_deg
   (16.16 degrees, clockwise in screen coordinates: 0 = +X, 90 = +Y), split into <= 45-degree cubic
   Bezier segments using exact Q30 trigonometry. If move_to_start is true, emits MoveTo at the start
   point; otherwise LineTo connects from the current point. */
bool astra_path_arc_angles(astra_path *path, astra_fixed cx, astra_fixed cy, astra_fixed rx, astra_fixed ry,
                        astra_fixed start_deg, astra_fixed sweep_deg, bool move_to_start);

/* Append a ClosePath command closing the current subpath. */
bool astra_path_close(astra_path *path);

/* Compute the local axis-aligned bounding box of path. Returns false if path is empty. */
bool astra_path_bounds(const astra_path_data *path, astra_rect *out_bounds);

/* Update a Path node's intrinsic_width and intrinsic_height from compiled path segments (including
   stroke thickness extent when stroked), invalidating measure when the natural extent changes. */
void astra_node_set_path_intrinsic_bounds(astra_node *node, const astra_template_path_seg *segs,
                                       uint32_t start, uint32_t count);

/* Return the SDK-owned geometric checkmark path (normalized to [0, 16] x [0, 16]). */
astra_path_data astra_path_sdk_checkmark(void);

/* Return the SDK-owned geometric window maximize icon path (normalized to [0, 10] x [0, 10]). */
astra_path_data astra_path_sdk_window_maximize(void);

/* Return the SDK-owned geometric window restore icon path (normalized to [0, 10] x [0, 10]). */
astra_path_data astra_path_sdk_window_restore(void);

/* Fill path with a straight 0xAARRGGBB color using 16-subscanline analytic horizontal coverage,
   honouring surface->transform and surface->layers. Returns false on allocation failure without
   modifying surface pixels. */
bool astra_path_fill_argb(astra_surface *surface, astra_allocator alloc, const astra_path_data *path, uint32_t argb);

/* Rasterise the full unclipped path into a tight integer device-pixel bounding box and exact
   17-bit [0, ASTRA_ONE] uint32_t coverage buffer allocated from alloc. Checks the unclipped byte size
   against max_cov_bytes before allocating the coverage buffer: if larger than max_cov_bytes, sets
   *out_oversized = true, *out_cov = NULL, and returns true without allocating the coverage buffer.
   For an empty path, zeroes bounds, sets *out_cov = NULL and *out_oversized = false, and returns true. */
bool astra_path_rasterize_coverage(astra_allocator alloc, const astra_path_data *path, size_t max_cov_bytes,
                                int *out_left, int *out_top, int *out_width, int *out_height,
                                uint32_t **out_cov, bool *out_oversized);

/* Blend a tight [0, ASTRA_ONE] coverage buffer (width * height entries) at integer device position
   (dst_x, dst_y) with straight 0xAARRGGBB argb into surface, honouring surface bounds, clips,
   and opacity layers byte-for-byte identically to astra_path_fill_argb. */
void astra_path_blend_coverage(astra_surface *surface, int dst_x, int dst_y, int width, int height,
                            const uint32_t *cov, uint32_t argb);

/* Fill path with a per-pixel local-space shader callback, honouring surface->transform and
   surface->layers. Returns false on allocation failure without modifying surface pixels. */
bool astra_path_fill_shaded(astra_surface *surface, astra_allocator alloc, const astra_path_data *path,
                         astra_path_shader_fn shader, ASTRA_CONTEXT void *shader_ctx);

/* Stroke path in local space (before surface->transform) with style and straight 0xAARRGGBB color,
   honouring caps, joins, miter limit, dashes, surface->transform and surface->layers.
   Returns false on allocation failure without modifying surface pixels. */
bool astra_path_stroke_argb(astra_surface *surface, astra_allocator alloc, const astra_path_data *path,
                         const astra_stroke_style *style, uint32_t argb);

/* Stroke path in local space (before surface->transform) with style and a per-pixel local-space
   shader callback, honouring surface->transform and surface->layers.
   Returns false on allocation failure without modifying surface pixels. */
bool astra_path_stroke_shaded(astra_surface *surface, astra_allocator alloc, const astra_path_data *path,
                           const astra_stroke_style *style, astra_path_shader_fn shader, ASTRA_CONTEXT void *shader_ctx);

/* Draw a compiled path stretched into dst_rect (stretch_mode matches astra_stretch: 0=None, 1=Fill,
   2=Uniform, 3=UniformToFill) with optional straight ARGB fill and optional stroke. */
bool astra_path_draw_stretched(astra_surface *surface, astra_allocator alloc, const astra_path_data *path,
                            astra_rect dst_rect, int stretch_mode, uint32_t fill_argb,
                            const astra_stroke_style *stroke_style, uint32_t stroke_argb);

/* Draw a compiled path stretched into dst_rect with optional solid ARGB or local-space shader
   callback for fill and stroke (used for multi-stop theme brushes on compiled Path nodes). */
bool astra_path_draw_stretched_shaded(astra_surface *surface, astra_allocator alloc, const astra_path_data *path,
                                   astra_rect dst_rect, int stretch_mode,
                                   uint32_t fill_argb, astra_path_shader_fn fill_shader, ASTRA_CONTEXT void *fill_ctx,
                                   const astra_stroke_style *stroke_style, uint32_t stroke_argb,
                                   astra_path_shader_fn stroke_shader, ASTRA_CONTEXT void *stroke_ctx);

#ifdef __cplusplus
}
#endif
