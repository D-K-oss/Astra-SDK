/* Astra UI: multi-run fixed-point paragraph layout, alignment, trimming, decorations, and incremental edits. Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "font.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Horizontal alignment of laid-out paragraph lines. */
typedef enum astra_para_align {
    ASTRA_PARA_ALIGN_LEFT = 0,
    ASTRA_PARA_ALIGN_CENTER = 1,
    ASTRA_PARA_ALIGN_RIGHT = 2,
    ASTRA_PARA_ALIGN_JUSTIFY = 3
} astra_para_align;

/* Line wrapping policy matching WinUI TextWrapping. */
typedef enum astra_para_wrap {
    ASTRA_PARA_NO_WRAP = 0,
    ASTRA_PARA_WRAP = 1,
    ASTRA_PARA_WRAP_WHOLE_WORDS = 2
} astra_para_wrap;

/* Line trimming policy matching WinUI TextTrimming. */
typedef enum astra_para_trim {
    ASTRA_PARA_TRIM_NONE = 0,
    ASTRA_PARA_TRIM_CHAR_ELLIPSIS = 1,
    ASTRA_PARA_TRIM_WORD_ELLIPSIS = 2
} astra_para_trim;

/* White-space handling policy for paragraph layout. */
typedef enum astra_para_whitespace {
    ASTRA_PARA_WS_PRESERVE = 0,        /* keep spaces and tabs, break on explicit newlines */
    ASTRA_PARA_WS_COLLAPSE = 1,        /* collapse runs of spaces/tabs/newlines to one space, trim ends */
    ASTRA_PARA_WS_PRESERVE_NOWRAP = 2  /* keep spaces and tabs, honor hard breaks, suppress soft wrap */
} astra_para_whitespace;

/* Bitmask flags for run text decorations. */
enum {
    ASTRA_PARA_DEC_NONE = 0u,
    ASTRA_PARA_DEC_UNDERLINE = 1u << 0,
    ASTRA_PARA_DEC_STRIKETHROUGH = 1u << 1,
    ASTRA_PARA_DEC_HIGHLIGHT = 1u << 2
};

/* Decoration rectangle kind. */
typedef enum astra_para_decor_kind {
    ASTRA_PARA_DECOR_HIGHLIGHT = 0,
    ASTRA_PARA_DECOR_UNDERLINE = 1,
    ASTRA_PARA_DECOR_STRIKETHROUGH = 2
} astra_para_decor_kind;

/* One styled byte range [byte_start, byte_end) in the source UTF-8 text. */
typedef struct astra_para_run {
    uint32_t byte_start;      /* inclusive UTF-8 byte offset */
    uint32_t byte_end;        /* exclusive UTF-8 byte offset */
    const astra_font *font;      /* caller-owned font (must stay alive while paragraph is used) */
    astra_fixed font_size;       /* 16.16 pixels (> 0) */
    uint32_t color;           /* straight 0xAARRGGBB foreground color */
    uint32_t highlight_color; /* straight 0xAARRGGBB background highlight color */
    uint32_t decorations;     /* bitmask of ASTRA_PARA_DEC_* */
    bool kerning;             /* enable pair kerning within same (font, font_size) */
} astra_para_run;

/* Paragraph-wide layout parameters. */
typedef struct astra_para_style {
    astra_fixed max_width;            /* 16.16 pixels; <= 0 means unbounded */
    astra_fixed line_height;          /* 16.16 pixels; <= 0 uses natural per-line max font height */
    uint32_t max_lines;            /* 0 means unlimited */
    astra_para_align align;
    astra_para_wrap wrap;
    astra_para_trim trim;
    astra_para_whitespace whitespace;
    const astra_fixed *tab_stops;     /* strictly increasing 16.16 x positions, or NULL */
    uint32_t tab_stop_count;
    astra_fixed default_tab_width;    /* 16.16 pixels; <= 0 defaults to 4 * space advance of run 0 */
} astra_para_style;

/* One positioned glyph in a laid-out paragraph. X and Y use 64-bit 48.16 fixed-point pixels so
   tall documents (>32,767 px) and long NoWrap lines (>32,767 px) never saturate. */
typedef struct astra_para_glyph {
    uint16_t glyph_id;
    uint32_t run_index;   /* index into retained paragraph runs */
    uint32_t byte_offset; /* UTF-8 byte offset in source text (or trimmed boundary for ellipsis) */
    uint32_t byte_len;    /* UTF-8 byte length (0 for synthetic ellipsis glyphs) */
    int64_t x;            /* 48.16 horizontal offset relative to paragraph origin */
    int64_t y;            /* 48.16 baseline Y relative to paragraph origin */
    astra_fixed advance;     /* 16.16 positioned advance (nominal + kerning + justify delta) */
    astra_fixed nominal_adv; /* 16.16 nominal unkerned advance */
    bool is_ellipsis;     /* true for synthetic trimming ellipsis glyphs */
    bool is_space;        /* true for normalized ASCII space (0x20) eligible for justification */
} astra_para_glyph;

/* One emitted decoration rectangle (highlight, underline, or strikethrough). */
typedef struct astra_para_decor_rect {
    int64_t x;            /* 48.16 horizontal origin */
    int64_t y;            /* 48.16 vertical origin */
    int64_t width;        /* 48.16 width */
    astra_fixed height;      /* 16.16 height */
    uint32_t color;       /* straight 0xAARRGGBB */
    astra_para_decor_kind kind;
    uint32_t line_index;
    uint32_t run_index;
} astra_para_decor_rect;

/* One laid-out line of text in a paragraph. */
typedef struct astra_para_line {
    uint32_t byte_start;   /* inclusive UTF-8 byte offset in source text */
    uint32_t byte_end;     /* exclusive UTF-8 byte offset (excluding consumed hard break) */
    uint32_t glyph_start;  /* index into paragraph->glyphs */
    uint32_t glyph_count;
    uint32_t decor_start;  /* index into paragraph->decors */
    uint32_t decor_count;
    int64_t x;             /* 48.16 aligned horizontal origin */
    int64_t y;             /* 48.16 top of line box */
    int64_t width;         /* 48.16 visible width excluding trailing whitespace */
    int64_t full_width;    /* 48.16 width including trailing whitespace */
    astra_fixed height;       /* 16.16 line box height */
    astra_fixed baseline;     /* 16.16 baseline offset from line top */
    bool trimmed;          /* true if this line was trimmed with an ellipsis */
    bool hard_break_after; /* true if this line ends at an explicit hard break or end of text */
} astra_para_line;

/* Internal per-hard-paragraph block record enabling incremental re-layout on edits. */
typedef struct astra_para_block {
    uint32_t byte_start;     /* inclusive byte start in owned UTF-8 text */
    uint32_t byte_end;       /* exclusive byte end excluding trailing hard separator */
    uint32_t byte_next;      /* byte offset of next block (after trailing hard separator) */
    uint32_t line_start;     /* index into paragraph->lines */
    uint32_t line_count;
    uint32_t glyph_start;    /* index into paragraph->glyphs */
    uint32_t glyph_count;
    uint32_t decor_start;    /* index into paragraph->decors */
    uint32_t decor_count;
    int64_t y_start;         /* 48.16 top of first line in this block */
    int64_t height;          /* 48.16 total height of this block */
    int64_t max_line_width;  /* 48.16 widest visible line in this block */
    int64_t widest_token_w;  /* 48.16 widest unbreakable token in this block (for WrapWholeWords) */
    bool has_hard_break;     /* true if terminated by explicit hard separator */
} astra_para_block;

/* Caller-allocator backed multi-run paragraph layout with owned copies of text, runs, and tab stops.
   The caller must keep every referenced astra_font alive for the lifetime of the paragraph. */
typedef struct astra_paragraph {
    astra_allocator alloc;
    char *text;
    uint32_t text_len;
    uint32_t text_cap;
    astra_para_run *runs;
    uint32_t run_count;
    uint32_t run_cap;
    astra_fixed *tab_stops;
    uint32_t tab_stop_count;
    astra_para_style style;

    astra_para_block *blocks;
    uint32_t block_count;
    uint32_t block_cap;
    astra_para_line *lines;
    uint32_t line_count;
    uint32_t line_cap;
    astra_para_glyph *glyphs;
    uint32_t glyph_count;
    uint32_t glyph_cap;
    astra_para_decor_rect *decors;
    uint32_t decor_count;
    uint32_t decor_cap;

    int64_t width;
    int64_t height;
    int64_t effective_max_w;
    uint32_t last_measured_lines;  /* lines measured by the most recent build or edit */
    uint32_t last_measured_tokens; /* WrapWholeWords tokens scanned by the most recent build or edit */
} astra_paragraph;

/* Build a multi-run paragraph layout into *para, copying utf8, runs, and tab_stops into alloc.
   Caller must pass an uninitialized or previously destroyed *para. Returns false and zeroes *para on error/OOM. */
bool astra_paragraph_build(astra_paragraph *para, astra_allocator alloc,
                        const char *utf8, size_t utf8_len,
                        const astra_para_run *runs, uint32_t run_count,
                        const astra_para_style *style);

/* Replace UTF-8 byte range [byte_start, byte_end) in *para with new_utf8[0..new_len-1] and optional
   replacement runs (local byte offsets in [0, new_len); pass NULL/0 to inherit the style at byte_start).
   Re-measures only the affected hard paragraphs unless global effective width or line-limit visibility changes.
   Atomic on error or OOM: returns false and leaves the previous *para intact, drawable, and editable. */
bool astra_paragraph_edit(astra_paragraph *para, uint32_t byte_start, uint32_t byte_end,
                       const char *new_utf8, size_t new_len,
                       const astra_para_run *new_runs, uint32_t new_run_count);

/* Release all memory owned by *para and zero the struct. */
void astra_paragraph_destroy(astra_paragraph *para);

/* Copy base_runs and base_style into out_runs and out_style with font_size and explicit line_height > 0
   scaled from the unscaled base values by text_scale_percent ([100, 225]). Non-compounding across repeated calls. */
void astra_paragraph_apply_text_scale(const astra_para_run *base_runs, astra_para_run *out_runs, uint32_t run_count,
                                   const astra_para_style *base_style, astra_para_style *out_style,
                                   uint32_t text_scale_percent);

/* Measure the natural width (48.16) and height (48.16) of a styled paragraph without retaining the layout. */
bool astra_paragraph_measure(astra_allocator alloc, const char *utf8, size_t utf8_len,
                          const astra_para_run *runs, uint32_t run_count,
                          const astra_para_style *style,
                          int64_t *out_width, int64_t *out_height);

/* Draw all visible highlights, glyphs, underlines, and strikethroughs in *para at 48.16 origin (origin_x, origin_y).
   Lines outside the surface vertical viewport are skipped without saturating 16.16 glyph coordinates. */
bool astra_paragraph_draw(astra_surface *surface, astra_allocator alloc,
                       const astra_paragraph *para, int64_t origin_x, int64_t origin_y);

#ifdef __cplusplus
}
#endif
