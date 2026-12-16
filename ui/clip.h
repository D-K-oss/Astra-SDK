/* Astra UI: rectangular and rounded-rectangle clip stacks. Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "draw.h"
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One clip entry on an astra_clip_stack (rectangular when all radii are 0). */
typedef struct astra_clip_entry {
    astra_rect rect;
    int64_t own_left;
    int64_t own_top;
    int64_t own_right;
    int64_t own_bottom;
    int64_t eff_left;
    int64_t eff_top;
    int64_t eff_right;
    int64_t eff_bottom;
    astra_radii radii;
    bool is_rounded;
    int int_left;
    int int_top;
    int int_right;
    int int_bottom;
} astra_clip_entry;

/* Growable stack of active clips backed by a caller-supplied allocator. */
typedef struct astra_clip_stack {
    astra_allocator alloc;
    astra_clip_entry *entries;
    uint32_t count;
    uint32_t cap;
    int surface_w;
    int surface_h;
} astra_clip_stack;

/* Initialise an empty clip stack for a surface of dimensions (width, height). */
bool astra_clip_init(astra_clip_stack *stack, astra_allocator alloc, int width, int height);

/* Release all memory owned by the clip stack. */
void astra_clip_destroy(astra_clip_stack *stack);

/* Push a rectangular clip. Returns false on allocation failure, leaving the stack unchanged. */
bool astra_clip_push_rect(astra_clip_stack *stack, astra_rect rect);

/* Push a wide integer-pixel rectangular clip [left, right) x [top, bottom) without 16.16 range limits.
   Returns false on allocation failure, leaving the stack unchanged. */
bool astra_clip_push_irect(astra_clip_stack *stack, int left, int top, int right, int bottom);

/* Push a rounded-rectangle clip. Returns false on allocation failure, leaving the stack unchanged. */
bool astra_clip_push_rounded(astra_clip_stack *stack, astra_rect rect, astra_radii radii);

/* Pop the top clip entry. Safe no-op on an empty stack. */
void astra_clip_pop(astra_clip_stack *stack);

/* Return the intersected integer pixel bounding box [left, right) x [top, bottom) of all active clips. */
void astra_clip_bounds(const astra_clip_stack *stack, int *left, int *top, int *right, int *bottom);

/* Return the combined clip coverage (0 to ASTRA_ONE) for pixel (x, y) across stack entries [from_idx, to_idx). */
uint32_t astra_clip_pixel_coverage_range(const astra_clip_stack *stack, uint32_t from_idx, uint32_t to_idx, int x, int y);

/* Return the combined clip coverage (0 to ASTRA_ONE) for pixel (x, y) across all active clips. */
uint32_t astra_clip_pixel_coverage(const astra_clip_stack *stack, int x, int y);

#ifdef __cplusplus
}
#endif
