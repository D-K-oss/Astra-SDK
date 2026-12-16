/* Astra UI: fixed-point UTF-8 text shaping, UAX #14 line breaking, alignment and drawing. Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "font.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Horizontal alignment of laid-out text lines within max_width (or natural width when unbounded). */
typedef enum astra_text_align {
    ASTRA_TEXT_ALIGN_LEFT = 0,
    ASTRA_TEXT_ALIGN_CENTER = 1,
    ASTRA_TEXT_ALIGN_RIGHT = 2
} astra_text_align;

/* Line wrapping policy matching WinUI TextWrapping. */
typedef enum astra_text_wrap {
    ASTRA_TEXT_NO_WRAP = 0,
    ASTRA_TEXT_WRAP = 1,
    ASTRA_TEXT_WRAP_WHOLE_WORDS = 2
} astra_text_wrap;

/* Parameters governing text shaping, line breaking, alignment, and drawing. */
typedef struct astra_text_style {
    const astra_font *font;
    astra_fixed font_size;   /* 16.16 pixels (must be > 0) */
    astra_fixed line_height; /* 16.16 pixels; <= 0 uses font natural line height */
    astra_fixed max_width;   /* 16.16 pixels; <= 0 means unbounded single-line/explicit-break layout */
    astra_text_align align;
    astra_text_wrap wrap;
    uint32_t color;       /* straight 0xAARRGGBB */
    bool kerning;         /* enable pair kerning from GPOS / kern */
} astra_text_style;

/* One positioned glyph within a laid-out text block. */
typedef struct astra_text_glyph {
    uint16_t glyph_id;
    uint32_t byte_offset; /* UTF-8 byte offset in source text */
    uint32_t byte_len;    /* UTF-8 byte length of source scalar */
    astra_fixed x;           /* 16.16 pixel offset relative to layout origin (0, 0) */
    astra_fixed y;           /* 16.16 baseline Y relative to layout origin (0, 0) */
    astra_fixed advance;     /* 16.16 positioned advance (nominal + kerning within line) */
    astra_fixed nominal_adv; /* 16.16 nominal unkerned advance */
} astra_text_glyph;

/* One laid-out line of text with byte range, glyph range, and metrics. */
typedef struct astra_text_line {
    uint32_t byte_start;     /* inclusive UTF-8 byte start in source text */
    uint32_t byte_end;       /* exclusive UTF-8 byte end (excluding consumed hard line separator) */
    uint32_t glyph_start;    /* index into layout->glyphs */
    uint32_t glyph_count;    /* number of glyphs on this line */
    astra_fixed x;              /* 16.16 aligned horizontal origin */
    astra_fixed y;              /* 16.16 top of line box */
    astra_fixed width;          /* 16.16 visible width excluding trailing whitespace */
    astra_fixed full_width;     /* 16.16 width including trailing whitespace */
    astra_fixed height;         /* 16.16 line box height */
    astra_fixed baseline;       /* 16.16 baseline offset from line top */
} astra_text_line;

/* Caller-allocator backed text layout holding positioned lines and glyphs.
   Does not retain pointers to the source UTF-8 buffer; the caller must keep style->font valid during draw. */
typedef struct astra_text_layout {
    astra_allocator alloc;
    astra_text_line *lines;
    uint32_t line_count;
    uint32_t line_cap;
    astra_text_glyph *glyphs;
    uint32_t glyph_count;
    uint32_t glyph_cap;
    astra_fixed width;
    astra_fixed height;
} astra_text_layout;

/* Decode one UTF-8 scalar value from src[0..len-1] using the Unicode maximal subpart rule.
   Writes the decoded scalar (or U+FFFD on invalid bytes) to *out_cp and returns bytes consumed (>= 1 when len > 0). */
size_t astra_utf8_decode(const char *src, size_t len, uint32_t *out_cp);

/* Shape, break (UAX #14 with UAX #29 grapheme emergency fallback), and align UTF-8 text into *layout.
   Caller must pass an uninitialized or previously destroyed *layout (call astra_text_layout_destroy before rebuilding).
   Zeroes *layout and releases any temporary buffers on error or allocation failure. */
bool astra_text_layout_build(astra_text_layout *layout, astra_allocator alloc,
                          const char *utf8, size_t utf8_len, const astra_text_style *style);

/* Release all memory owned by layout and zero the struct. */
void astra_text_layout_destroy(astra_text_layout *layout);

/* Measure the natural width and height of UTF-8 text under style without retaining the layout. */
bool astra_text_layout_measure(astra_allocator alloc, const char *utf8, size_t utf8_len,
                            const astra_text_style *style, astra_fixed *out_width, astra_fixed *out_height);

/* Draw all glyphs in layout at origin (x, y) on surface using style->font and style->color. */
bool astra_text_layout_draw(astra_surface *surface, astra_allocator alloc,
                         const astra_text_layout *layout, const astra_text_style *style,
                         astra_fixed x, astra_fixed y);

/* Return a copy of style with font_size (and explicit line_height > 0) scaled by text_scale_percent ([100, 225]). */
astra_text_style astra_text_style_scaled(const astra_text_style *base, uint32_t text_scale_percent);

/* Forward declaration of the portable UI tree node defined in ui/tree.h. */
struct astra_node;

/* Return a copy of style whose font_size (and proportionally scaled explicit line_height) comes from node's
   effective_font_size (set by astra_resources_apply_text_scale / astra_resources_apply_appearance). */
astra_text_style astra_text_style_for_node(const astra_text_style *base, const struct astra_node *node);

/* Assign borrowed UTF-8 text and font to an ASTRA_ELEM_TEXT_BLOCK node, wiring automatic scaled measurement. */
void astra_node_set_text(struct astra_node *node, const astra_font *font, const char *utf8, size_t len);

#ifdef __cplusplus
}
#endif
