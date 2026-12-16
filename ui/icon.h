/* Astra UI: portable Astra Symbols icon lookup and vector renderer. Zero floats, zero libc, zero OS calls. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "draw.h"
#include "icon_data.h"
#include "path.h"
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Generated fixed-point vector segments backing astra_icon_cmds (defined in ui/icon_data.c). */
extern const astra_path_seg astra_icon_path_segs[];

/* Look up an astra_icon_id by Segoe Fluent Icons or legacy alias codepoint (returns ASTRA_ICON_NONE if unmapped). */
astra_icon_id astra_icon_from_codepoint(uint32_t codepoint);

/* Alias for astra_icon_from_codepoint: look up an astra_icon_id by Segoe Fluent Icons or legacy alias codepoint. */
astra_icon_id astra_icon_lookup_codepoint(uint32_t codepoint);

/* Return true if the given icon has authored artwork for style (ASTRA_ICON_REGULAR is always true for valid icons). */
bool astra_icon_has_style(astra_icon_id id, astra_icon_style style);

/* Return true if the given icon mirrors horizontally in right-to-left (RTL) layouts. */
bool astra_icon_should_mirror(astra_icon_id id);

/* Return the logical intrinsic square size in 16.16 DIPs (10 DIPs for caption maximize/restore, 16 DIPs otherwise). */
astra_fixed astra_icon_intrinsic_size(astra_icon_id id);

/* Return the optical grid size (16 or 20) selected for bounds under transform (or pure scale when transform == NULL),
   using exact Euclidean transformed axis lengths so pure rotation never bumps 16 to 20. */
int astra_icon_select_grid(astra_rect bounds, const astra_transform *transform, astra_fixed scale);

/* Draw an icon into bounds on surface using fg_argb (and accent_argb for ASTRA_ICON_ACCENT).
   Selects the 16 px grid when round(min(dev_w, dev_h)) <= 18 px (measured by Euclidean transformed axis length)
   and the 20 px grid otherwise, preserving the full authored viewBox centered uniformly inside bounds.
   Falls back to ASTRA_ICON_REGULAR if style is unauthored. Mirrors horizontally when rtl && astra_icon_should_mirror(id).
   For missing/invalid icon IDs, draws a visible box in debug builds (!defined(NDEBUG)) and nothing in release builds.
   Returns false on allocation failure with surface untouched. */
bool astra_icon_draw(astra_surface *surface, astra_allocator alloc, astra_icon_id id, astra_icon_style style,
                  astra_rect bounds, uint32_t fg_argb, uint32_t accent_argb, bool rtl);

/* Extended icon draw allowing an optional local-space foreground shader callback (when fg_shader != NULL, used for
   multi-stop gradient brushes), group opacity (0..ASTRA_ONE) applied once to the composed glyph, stroke_scale
   (ASTRA_ONE for authored stroke width, >0 to scale authored strokes), and explicit control over debug_missing box
   rendering on invalid/missing icon IDs. Returns false on allocation failure with destination pixels untouched
   and all scratch allocations freed. */
bool astra_icon_draw_ex(astra_surface *surface, astra_allocator alloc, astra_icon_id id, astra_icon_style style,
                     astra_rect bounds, uint32_t fg_argb, uint32_t accent_argb,
                     astra_path_shader_fn fg_shader, ASTRA_CONTEXT void *fg_shader_ctx,
                     astra_fixed opacity, astra_fixed stroke_scale, bool rtl, bool debug_missing);

/* Atomically draw an icon with both Fill (fg_argb/fg_shader) and a contrasting outline Stroke (stroke_argb/stroke_shader
   at stroke_thickness) into one off-surface buffer, applying opacity once on composite. Returns false on any allocation
   failure with destination pixels byte-for-byte untouched and all scratch allocations freed. */
bool astra_icon_draw_filled_and_stroked(astra_surface *surface, astra_allocator alloc, astra_icon_id id, astra_icon_style style,
                                     astra_rect bounds, uint32_t fg_argb, uint32_t accent_argb,
                                     astra_path_shader_fn fg_shader, ASTRA_CONTEXT void *fg_shader_ctx,
                                     uint32_t stroke_argb, astra_path_shader_fn stroke_shader,
                                     ASTRA_CONTEXT void *stroke_shader_ctx,
                                     astra_fixed opacity, astra_fixed stroke_thickness, bool rtl, bool debug_missing);

#ifdef __cplusplus
}
#endif
