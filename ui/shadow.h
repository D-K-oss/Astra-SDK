/* Astra UI: integer elevation shadows and LRU shadow mask cache (pinned DropShadowRecipe.h). Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "draw.h"
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact WinUI ThemeShadow recipe derived from pinned DropShadowRecipe.h (integers only, 16.16 fixed point). */
typedef struct astra_shadow_recipe {
    astra_fixed elevation;
    astra_fixed ambient_blur_radius;
    astra_fixed directional_blur_radius;
    astra_fixed ambient_y_offset;
    astra_fixed directional_y_offset;
    uint8_t ambient_alpha;
    uint8_t directional_alpha;
    astra_thickness insets;
} astra_shadow_recipe;

/* One cached theme-independent shadow mask entry (directional + optional ambient blurred alpha masks). */
typedef struct astra_shadow_cache_entry {
    int32_t caster_w;
    int32_t caster_h;
    astra_radii caster_radii;
    astra_fixed elevation;
    astra_fixed scale;
    int32_t mask_w;
    int32_t mask_h;
    int32_t pad_left;
    int32_t pad_top;
    uint8_t *dir_mask;
    uint8_t *amb_mask;
    size_t bytes;
    uint64_t last_use;
} astra_shadow_cache_entry;

/* Maximum number of cached shadow mask entries in an astra_shadow_cache. */
#define ASTRA_SHADOW_CACHE_MAX_ENTRIES 16

/* Most Gaussian taps per side (3 sigma = blur radius + 1 pixels); Translation.Z 128 needs 65 per 100% of scale. */
#define ASTRA_SHADOW_MAX_TAPS 1024

/* Bounded LRU cache for blurred elevation shadow masks. */
typedef struct astra_shadow_cache {
    astra_allocator alloc;
    size_t memory_limit;
    size_t used_bytes;
    uint64_t use_clock;
    uint32_t blur_computations;
    uint32_t cache_hits;
    uint32_t entry_count;
    astra_shadow_cache_entry entries[ASTRA_SHADOW_CACHE_MAX_ENTRIES];
} astra_shadow_cache;

/* Compute the pinned WinUI DropShadowRecipe for translation_z (16.16 DIPs) and theme (Light/Dark/Contrast). */
void astra_shadow_recipe_for(astra_fixed translation_z, astra_theme theme, astra_shadow_recipe *out);

/* Return the logical shadow outset thickness (for astra_node_set_paint_outset) at translation_z and theme. */
astra_thickness astra_shadow_outset(astra_fixed translation_z, astra_theme theme);

/* Initialize a shadow cache with caller-supplied allocator and byte memory_limit (0 = unlimited). */
void astra_shadow_cache_init(astra_shadow_cache *cache, astra_allocator alloc, size_t memory_limit);

/* Destroy all cached shadow masks and free 100% of allocated memory. */
void astra_shadow_cache_destroy(astra_shadow_cache *cache);

/* Draw a hollow rounded-rectangle elevation shadow onto surface (using cache when non-NULL).
   Follows WinUI's drop-shadow pipeline: one blurred source per corner radius, elevation and scale, stretched by a
   nine-grid to the caster, reaching exactly astra_shadow_outset past it and one pixel under its edge.
   Honours surface->layers clips/opacity and surface->transform (singular = no-op). Source planes come from the
   cache's allocator, else surface->layers' allocator; with neither, only planes up to 8192 bytes (the 64 DIP source
   plus its insets, up to about Translation.Z 26 at 100%) can be drawn and a larger one returns false. Returns false on OOM. */
bool astra_shadow_draw(astra_surface *surface, astra_shadow_cache *cache, astra_rect caster_bounds,
                    astra_radii caster_radii, astra_fixed translation_z);

#ifdef __cplusplus
}
#endif
