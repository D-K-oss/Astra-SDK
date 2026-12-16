/* Astra UI: dirty-rectangle collection, bounded merging, and scaled damage conversion. Portable. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "draw.h"
#include "layer.h"
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Maximum number of dirty rectangles held after merging. */
#define ASTRA_DIRTY_MAX_RECTS 16

/* Integer device-pixel rectangle [left, right) x [top, bottom). */
typedef struct astra_irect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} astra_irect;

/* Bounded set of device-pixel dirty rectangles clipped to [0, width) x [0, height). */
typedef struct astra_dirty_list {
    astra_irect rects[ASTRA_DIRTY_MAX_RECTS];
    uint32_t count;
    int32_t width;
    int32_t height;
    astra_fixed last_scale;
    bool has_scale;
} astra_dirty_list;

/* Initialize an empty dirty-rectangle list for a device-pixel viewport of width x height. */
void astra_dirty_init(astra_dirty_list *list, int32_t width, int32_t height);

/* Clear all pending dirty rectangles while retaining viewport dimensions and last_scale. */
void astra_dirty_clear(astra_dirty_list *list);

/* Update the viewport size (and mark the full new viewport dirty if dimensions changed). */
void astra_dirty_set_viewport(astra_dirty_list *list, int32_t width, int32_t height);

/* Add a device-pixel rectangle, clipping to viewport and merging if count would exceed ASTRA_DIRTY_MAX_RECTS. */
bool astra_dirty_add(astra_dirty_list *list, astra_irect rect);

/* Scale a 16.16 logical rectangle by scale (16.16), round outward to whole device pixels, clip, and add. */
bool astra_dirty_add_scaled(astra_dirty_list *list, astra_rect logical_rect, astra_fixed scale);

/* Drain detached-subtree damage from tree and collect all changed, moved, collapsed, or paint-dirty
   live nodes at device scale (marking full viewport dirty if scale changed since last collect). */
void astra_dirty_collect_tree(astra_dirty_list *list, astra_tree *tree, astra_node *root, astra_fixed scale);

/* Return true if every pixel of rect (after clipping to list viewport) is covered by list->rects. */
bool astra_dirty_covers(const astra_dirty_list *list, astra_irect rect);

/* Push a device-pixel dirty rectangle as a clip on ctx; returns false without altering outer clips on failure. */
bool astra_dirty_push_clip(astra_layer_ctx *ctx, astra_irect rect);

/* Move unchanged pixels inside area by (dx, dy) in-place when no pending dirty rect intersects the copy source.
   Appends only newly exposed strip(s) to dirty and writes the clipped presentation region to out_present_rect.
   For a zero-distance no-op (dx == 0 && dy == 0), leaves out_present_rect empty and returns true.
   Returns true when pixels were shifted (or no-op), or false when falling back to repainting the full clipped area. */
bool astra_dirty_scroll_pixels(uint32_t *pixels, int32_t width, int32_t height, int32_t stride,
                            astra_irect area, int32_t dx, int32_t dy,
                            astra_dirty_list *dirty, astra_irect *out_present_rect);

#ifdef __cplusplus
}
#endif
