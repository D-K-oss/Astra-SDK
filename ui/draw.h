/* Astra UI: drawing into a buffer of opaque pixels. Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "theme.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A rectangle in pixels, 16.16 fixed point. */
typedef struct astra_rect {
    astra_fixed left, top, right, bottom; /* pixels */
} astra_rect;

/* The four corner radii of a shape. */
typedef struct astra_radii {
    astra_fixed top_left, top_right, bottom_right, bottom_left;
} astra_radii;

/* Where drawing goes, with the colours, scale and optional clip/layer/transform/glyph-cache state to use. */
struct astra_layer_ctx;
struct astra_transform;
struct astra_glyph_cache;
typedef struct astra_surface {
    uint32_t *pixels; /* 0x00RRGGBB, top row first */
    int width, height, stride;
    astra_palette palette;
    astra_fixed scale; /* 1.0 at 96 DPI */
    struct astra_layer_ctx *layers; /* NULL when drawing directly without clips or layers */
    const struct astra_transform *transform; /* NULL for identity; when set, shapes and masks transform through it */
    struct astra_glyph_cache *glyphs; /* NULL when drawing glyphs uncached */
} astra_surface;

/* Pixel coverage (0 to ASTRA_ONE) of a rounded rectangle at integer pixel (x, y),
   using WinUI's proportional corner clamping and Wang-formula Bezier flattening. */
uint32_t astra_shape_coverage(astra_rect shape, astra_radii radii, int x, int y);

/* Return true when the 16.16 point (x, y) lies inside the rounded rectangle (shape, radii). */
bool astra_shape_contains(astra_rect shape, astra_radii radii, astra_fixed x, astra_fixed y);

/* Fill a rounded rectangle with a straight (non-premultiplied) 0xAARRGGBB color,
   honoring surface->layers clips, group opacity, and active offscreen layers. */
void astra_fill_argb(astra_surface *surface, astra_rect shape, astra_radii radii, uint32_t argb);

/* Edges are smoothed. Adjacent corner radii that exceed their shared edge are
   partitioned proportionally along that edge, matching WinUI's geometry rule. */
void astra_fill(astra_surface *surface, astra_rect shape, astra_radii radii, enum astra_brush_id brush);

/* The ring between a shape and the same shape inset by the thickness. The radii
   are those of the line's middle, as WinUI's CornerRadius is: half a thickness
   more outside, half less inside. A gradient runs over the outer shape. */
void astra_stroke(astra_surface *surface, astra_rect shape, astra_radii radii, astra_fixed thickness, enum astra_brush_id brush);

/* Stroke a rounded rectangle with a straight (non-premultiplied) 0xAARRGGBB color. */
void astra_stroke_argb(astra_surface *surface, astra_rect shape, astra_radii radii, astra_fixed thickness, uint32_t argb);

/* Stroke a rounded rectangle with four independent edge thicknesses using a theme brush. */
void astra_stroke_edges(astra_surface *surface, astra_rect shape, astra_radii radii,
                     astra_fixed left, astra_fixed top, astra_fixed right, astra_fixed bottom, enum astra_brush_id brush);

/* Stroke a rounded rectangle with four independent edge thicknesses using a straight 0xAARRGGBB color. */
void astra_stroke_edges_argb(astra_surface *surface, astra_rect shape, astra_radii radii,
                          astra_fixed left, astra_fixed top, astra_fixed right, astra_fixed bottom, uint32_t argb);

/* Draw an 8-bit alpha mask (e.g. a rasterized glyph) tinted with straight 0xAARRGGBB argb into dst_rect,
   honouring surface->transform (bilinear sampling) and surface->layers. */
void astra_draw_alpha_mask(astra_surface *surface, astra_rect dst_rect, const uint8_t *alpha,
                        int width, int height, int stride_bytes, uint32_t argb);

/* Compute the local-space half-source-texel filter outset (pad_x, pad_y) in 16.16 fixed point that
   astra_draw_alpha_mask can paint beyond dst_rect, so nodes hosting magnified masks can declare
   astra_node_set_paint_outset for exact dirty-rectangle invalidation. */
void astra_draw_alpha_mask_outset(astra_fixed dst_w, astra_fixed dst_h, int width, int height,
                               astra_fixed *out_pad_x, astra_fixed *out_pad_y);

/* The shape with every edge moved in by a distance. */
astra_rect astra_inset(astra_rect shape, astra_fixed by);

/* A corner radius moved out (or in, when negative) by a distance; square corners stay square. */
astra_radii astra_grow(astra_radii radii, astra_fixed by);

/* Optional host-supplied SIMD row kernels (must be bit-exact with scalar ui/draw.c). */
typedef struct astra_draw_simd_ops {
    void (*fill_span_opaque)(uint32_t *dst, int count, uint32_t rgb24);
    void (*blend_span_const)(uint32_t *dst, int count, uint32_t color, uint32_t alpha);
} astra_draw_simd_ops;

/* Dispatch counters recording how many spans executed each fast path vs plain pixels. */
typedef struct astra_draw_stats {
    uint64_t opaque_spans;
    uint64_t const_spans;
    uint64_t simd_spans;
    uint64_t plain_pixels;
} astra_draw_stats;

/* Install optional host SIMD row kernels (pass NULL to revert to portable scalar kernels).
   Requires quiescent drawing across all threads; the pointed-to table must remain alive and
   immutable until deselected and all outstanding draws complete. */
void astra_draw_set_simd_ops(const astra_draw_simd_ops *ops);

/* Return the currently installed SIMD ops table (or NULL when scalar portable mode is active). */
const astra_draw_simd_ops *astra_draw_get_simd_ops(void);

/* Enable or disable plain per-pixel reference mode (bypassing row fast paths and SIMD for parity tests).
   Requires quiescent drawing across all threads while switching modes. */
void astra_draw_set_force_plain(bool force_plain);

/* Enable or disable atomic dispatch-counter recording (off by default for zero shared writes). */
void astra_draw_set_stats_enabled(bool enabled);

/* Reset row-dispatch counters to zero. */
void astra_draw_reset_stats(void);

/* Read current row-dispatch counters into out. */
void astra_draw_get_stats(astra_draw_stats *out);

#ifdef __cplusplus
}
#endif
