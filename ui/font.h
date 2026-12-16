/* Astra UI: fixed-point TrueType and OpenType CFF font parser and outline rasteriser. Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "draw.h"
#include "path.h"
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Per-glyph safety limits preventing malicious fonts from causing unbounded work or allocation. */
#define ASTRA_FONT_MAX_DEPTH 16u
#define ASTRA_FONT_MAX_COMPONENTS 64u
#define ASTRA_FONT_MAX_OPS 4096u
#define ASTRA_FONT_MAX_POINTS 4096u

/* Font-wide vertical and decoration metrics in font design units (units_per_em). */
typedef struct astra_font_metrics {
    uint16_t units_per_em;
    uint16_t num_glyphs;
    int16_t ascent;              /* positive distance above baseline */
    int16_t descent;             /* negative distance below baseline (or <= 0) */
    int16_t line_gap;            /* additional leading between lines */
    int16_t x_min;
    int16_t y_min;
    int16_t x_max;
    int16_t y_max;
    int16_t underline_position;  /* post underlinePosition (design units, typically negative below baseline) */
    int16_t underline_thickness; /* post underlineThickness (design units, > 0) */
    int16_t strikeout_position;  /* OS/2 yStrikeoutPosition (design units, typically positive above baseline) */
    int16_t strikeout_size;      /* OS/2 yStrikeoutSize (design units, > 0) */
    bool is_cff;
} astra_font_metrics;

/* Per-glyph horizontal metrics and bounding box in font design units. */
typedef struct astra_glyph_metrics {
    uint16_t advance_width;
    int16_t left_side_bearing;
    int16_t x_min;
    int16_t y_min;
    int16_t x_max;
    int16_t y_max;
    bool is_empty;
} astra_glyph_metrics;

/* Parsed table offsets into a caller-owned SFNT/TTC/OTF font buffer.
   The caller must keep data[0..size-1] valid and unmodified for the lifetime of astra_font. */
typedef struct astra_font {
    const uint8_t *data;
    size_t size;
    uint64_t face_id;    /* content + face_index identity for glyph caching */
    astra_font_metrics metrics;
    uint16_t num_hmetrics;
    int16_t index_to_loc_format;
    uint32_t cmap_off;
    uint32_t cmap_len;
    uint32_t cmap_subtable_off;
    uint32_t cmap_subtable_end;
    uint16_t cmap_format;
    uint32_t hmtx_off;
    uint32_t hmtx_len;
    uint32_t loca_off;
    uint32_t loca_len;
    uint32_t glyf_off;
    uint32_t glyf_len;
    uint32_t cff_off;
    uint32_t cff_len;
    uint32_t cff_charstrings_off;
    uint32_t cff_gsubrs_off;
    uint32_t cff_lsubrs_off;
    int32_t cff_default_width_x;
    int32_t cff_nominal_width_x;
    uint32_t kern_off;
    uint32_t kern_len;
    uint32_t gpos_off;
    uint32_t gpos_len;
    uint32_t gpos_kern_feature_off;
    bool has_gpos_kern;
} astra_font;

/* Parse and validate a TrueType, OpenType CFF v1, or TTC (face 0) font buffer without heap allocation.
   Returns false and zeroes *font on any truncated, out-of-bounds, or unsupported table. */
bool astra_font_init(astra_font *font, const uint8_t *data, size_t size);

/* Parse and validate a specific face index inside a TrueType Collection (or face 0 for single-face fonts).
   Returns false and zeroes *font on invalid face_index or malformed font data. */
bool astra_font_init_face(astra_font *font, const uint8_t *data, size_t size, uint32_t face_index);

/* Structurally validate a specific face index inside data[0..size-1] without computing face_id or
   retaining a parsed astra_font. Used by font discovery to avoid hashing whole collections per probe. */
bool astra_font_validate_face(const uint8_t *data, size_t size, uint32_t face_index);

/* Return the font-wide metrics in font design units. */
astra_font_metrics astra_font_get_metrics(const astra_font *font);

/* Scale a font design-unit value to 16.16 fixed-point pixels at size_px (raw 16.16 fixed point)
   using 64-bit integer arithmetic with symmetric rounding. */
astra_fixed astra_font_scale_units(const astra_font *font, int32_t units, astra_fixed size_px);

/* Map a Unicode scalar value to its glyph ID via cmap (Format 12 or Format 4). Returns 0 (.notdef) if unmapped. */
uint16_t astra_font_glyph_index(const astra_font *font, uint32_t codepoint);

/* Read horizontal metrics and design-unit bounding box for glyph_id.
   Returns false and zeroes *out if font is NULL or glyph_id >= num_glyphs. */
bool astra_font_glyph_metrics(const astra_font *font, uint16_t glyph_id, astra_glyph_metrics *out);

/* Return the horizontal kerning adjustment in font design units for (left_glyph, right_glyph).
   Uses GPOS kern PairPos when present, falling back to legacy kern Format 0 without double-applying. */
int32_t astra_font_kerning(const astra_font *font, uint16_t left_glyph, uint16_t right_glyph);

/* Extract the scaled Y-down glyph outline into out_path (cleared first) at size_px (16.16 pixels),
   with origin at the baseline left (0, 0). Returns false and clears out_path on invalid glyph,
   malformed outline, exceeded safety limits, or allocation failure. */
bool astra_font_glyph_outline(const astra_font *font, uint16_t glyph_id, astra_fixed size_px, astra_path *out_path);

/* Extract and rasterise glyph_id at baseline origin (x, y) and size_px (16.16 pixels) with straight
   0xAARRGGBB color argb through the analytic fixed-point path rasteriser, honouring surface->transform
   and surface->layers. Returns true for valid empty glyphs (drawing nothing) and false on error/OOM. */
bool astra_font_draw_glyph(astra_surface *surface, astra_allocator alloc, const astra_font *font,
                        uint16_t glyph_id, astra_fixed x, astra_fixed y, astra_fixed size_px, uint32_t argb);

#ifdef __cplusplus
}
#endif
