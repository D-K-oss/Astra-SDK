/* Astra UI: single-style fixed-point UTF-8 text layout wrapper over ui/paragraph.c. Portable. */
#include "text.h"
#include "paragraph.h"
#include "theme.h"
#include "tree.h"

static void zero_bytes(void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0; i < n; ++i) b[i] = 0;
}

static astra_fixed sat_add_fx(astra_fixed a, astra_fixed b) {
    int64_t s = (int64_t)a + (int64_t)b;
    if (s > INT32_MAX) return INT32_MAX;
    if (s < INT32_MIN) return INT32_MIN;
    return (astra_fixed)s;
}

static astra_fixed clamp_fx(int64_t v) {
    if (v > INT32_MAX) return INT32_MAX;
    if (v < INT32_MIN) return INT32_MIN;
    return (astra_fixed)v;
}

/* WHATWG / Unicode maximal subpart UTF-8 decoder: invalid bytes emit U+FFFD and consume
   only the invalid prefix so any immediately following valid byte sequence survives. */
size_t astra_utf8_decode(const char *src, size_t len, uint32_t *out_cp) {
    if (!src || len == 0) {
        if (out_cp) *out_cp = 0xFFFDu;
        return 0;
    }
    uint8_t b0 = (uint8_t)src[0];
    if (b0 < 0x80u) {
        if (out_cp) *out_cp = b0;
        return 1u;
    }
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if (len >= 2u) {
            uint8_t b1 = (uint8_t)src[1];
            if ((b1 & 0xC0u) == 0x80u) {
                if (out_cp) *out_cp = (((uint32_t)b0 & 0x1Fu) << 6) | ((uint32_t)b1 & 0x3Fu);
                return 2u;
            }
        }
        if (out_cp) *out_cp = 0xFFFDu;
        return 1u;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        uint8_t lo = (b0 == 0xE0u) ? 0xA0u : 0x80u;
        uint8_t hi = (b0 == 0xEDu) ? 0x9Fu : 0xBFu;
        if (len >= 2u) {
            uint8_t b1 = (uint8_t)src[1];
            if (b1 >= lo && b1 <= hi) {
                if (len >= 3u) {
                    uint8_t b2 = (uint8_t)src[2];
                    if ((b2 & 0xC0u) == 0x80u) {
                        if (out_cp) {
                            *out_cp = (((uint32_t)b0 & 0x0Fu) << 12) |
                                      (((uint32_t)b1 & 0x3Fu) << 6) |
                                      ((uint32_t)b2 & 0x3Fu);
                        }
                        return 3u;
                    }
                }
                if (out_cp) *out_cp = 0xFFFDu;
                return 2u;
            }
        }
        if (out_cp) *out_cp = 0xFFFDu;
        return 1u;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        uint8_t lo = (b0 == 0xF0u) ? 0x90u : 0x80u;
        uint8_t hi = (b0 == 0xF4u) ? 0x8Fu : 0xBFu;
        if (len >= 2u) {
            uint8_t b1 = (uint8_t)src[1];
            if (b1 >= lo && b1 <= hi) {
                if (len >= 3u) {
                    uint8_t b2 = (uint8_t)src[2];
                    if ((b2 & 0xC0u) == 0x80u) {
                        if (len >= 4u) {
                            uint8_t b3 = (uint8_t)src[3];
                            if ((b3 & 0xC0u) == 0x80u) {
                                if (out_cp) {
                                    *out_cp = (((uint32_t)b0 & 0x07u) << 18) |
                                              (((uint32_t)b1 & 0x3Fu) << 12) |
                                              (((uint32_t)b2 & 0x3Fu) << 6) |
                                              ((uint32_t)b3 & 0x3Fu);
                                }
                                return 4u;
                            }
                        }
                        if (out_cp) *out_cp = 0xFFFDu;
                        return 3u;
                    }
                }
                if (out_cp) *out_cp = 0xFFFDu;
                return 2u;
            }
        }
        if (out_cp) *out_cp = 0xFFFDu;
        return 1u;
    }
    if (out_cp) *out_cp = 0xFFFDu;
    return 1u;
}

bool astra_text_layout_build(astra_text_layout *layout, astra_allocator alloc,
                          const char *utf8, size_t utf8_len, const astra_text_style *style) {
    if (!layout) return false;
    zero_bytes(layout, sizeof(*layout));
    if (!style || !style->font || !style->font->data || style->font_size <= 0) return false;
    if (!alloc.alloc || !alloc.realloc || !alloc.free) return false;
    if (!utf8 && utf8_len > 0) return false;
    if (utf8_len > (size_t)(UINT32_MAX - 1u)) return false;

    astra_para_run run;
    zero_bytes(&run, sizeof(run));
    run.byte_start = 0;
    run.byte_end = (uint32_t)utf8_len;
    run.font = style->font;
    run.font_size = style->font_size;
    run.color = style->color;
    run.kerning = style->kerning;

    astra_para_style ps;
    zero_bytes(&ps, sizeof(ps));
    ps.max_width = style->max_width;
    ps.line_height = style->line_height;
    ps.align = (astra_para_align)style->align;
    ps.wrap = (astra_para_wrap)style->wrap;
    ps.trim = ASTRA_PARA_TRIM_NONE;
    ps.whitespace = ASTRA_PARA_WS_PRESERVE;

    astra_paragraph para;
    if (!astra_paragraph_build(&para, alloc, utf8, utf8_len, &run, 1u, &ps)) {
        return false;
    }

    astra_text_line *lines = NULL;
    astra_text_glyph *glyphs = NULL;
    if (para.line_count > 0) {
        lines = (astra_text_line *)alloc.alloc(alloc.ctx, (size_t)para.line_count * sizeof(astra_text_line));
        if (!lines) {
            astra_paragraph_destroy(&para);
            return false;
        }
    }
    if (para.glyph_count > 0) {
        glyphs = (astra_text_glyph *)alloc.alloc(alloc.ctx, (size_t)para.glyph_count * sizeof(astra_text_glyph));
        if (!glyphs) {
            if (lines) alloc.free(alloc.ctx, lines, (size_t)para.line_count * sizeof(astra_text_line));
            astra_paragraph_destroy(&para);
            return false;
        }
    }

    for (uint32_t i = 0; i < para.line_count; ++i) {
        const astra_para_line *pl = &para.lines[i];
        lines[i].byte_start = pl->byte_start;
        lines[i].byte_end = pl->byte_end;
        lines[i].glyph_start = pl->glyph_start;
        lines[i].glyph_count = pl->glyph_count;
        lines[i].x = clamp_fx(pl->x);
        lines[i].y = clamp_fx(pl->y);
        lines[i].width = clamp_fx(pl->width);
        lines[i].full_width = clamp_fx(pl->full_width);
        lines[i].height = pl->height;
        lines[i].baseline = pl->baseline;
    }
    for (uint32_t i = 0; i < para.glyph_count; ++i) {
        const astra_para_glyph *pg = &para.glyphs[i];
        glyphs[i].glyph_id = pg->glyph_id;
        glyphs[i].byte_offset = pg->byte_offset;
        glyphs[i].byte_len = pg->byte_len;
        glyphs[i].x = clamp_fx(pg->x);
        glyphs[i].y = clamp_fx(pg->y);
        glyphs[i].advance = pg->advance;
        glyphs[i].nominal_adv = pg->nominal_adv;
    }

    layout->alloc = alloc;
    layout->lines = lines;
    layout->line_count = para.line_count;
    layout->line_cap = para.line_count;
    layout->glyphs = glyphs;
    layout->glyph_count = para.glyph_count;
    layout->glyph_cap = para.glyph_count;
    layout->width = clamp_fx(para.width);
    layout->height = clamp_fx(para.height);

    astra_paragraph_destroy(&para);
    return true;
}

void astra_text_layout_destroy(astra_text_layout *layout) {
    if (!layout) return;
    if (layout->alloc.free) {
        if (layout->lines) layout->alloc.free(layout->alloc.ctx, layout->lines, (size_t)layout->line_cap * sizeof(astra_text_line));
        if (layout->glyphs) layout->alloc.free(layout->alloc.ctx, layout->glyphs, (size_t)layout->glyph_cap * sizeof(astra_text_glyph));
    }
    zero_bytes(layout, sizeof(*layout));
}

bool astra_text_layout_measure(astra_allocator alloc, const char *utf8, size_t utf8_len,
                            const astra_text_style *style, astra_fixed *out_width, astra_fixed *out_height) {
    astra_text_layout tmp;
    if (!astra_text_layout_build(&tmp, alloc, utf8, utf8_len, style)) return false;
    if (out_width) *out_width = tmp.width;
    if (out_height) *out_height = tmp.height;
    astra_text_layout_destroy(&tmp);
    return true;
}

bool astra_text_layout_draw(astra_surface *surface, astra_allocator alloc,
                         const astra_text_layout *layout, const astra_text_style *style,
                         astra_fixed x, astra_fixed y) {
    if (!surface || !layout || !style || !style->font) return false;
    for (uint32_t i = 0; i < layout->glyph_count; ++i) {
        const astra_text_glyph *g = &layout->glyphs[i];
        astra_fixed gx = sat_add_fx(x, g->x);
        astra_fixed gy = sat_add_fx(y, g->y);
        if (!astra_font_draw_glyph(surface, alloc, style->font, g->glyph_id, gx, gy, style->font_size, style->color)) {
            return false;
        }
    }
    return true;
}

astra_text_style astra_text_style_scaled(const astra_text_style *base, uint32_t text_scale_percent) {
    astra_text_style out = {0};
    if (!base) return out;
    out = *base;
    out.font_size = astra_scale_text_size(base->font_size, text_scale_percent);
    if (base->line_height > 0) {
        out.line_height = astra_scale_text_size(base->line_height, text_scale_percent);
    }
    return out;
}

astra_text_style astra_text_style_for_node(const astra_text_style *base, const struct astra_node *node) {
    astra_text_style out = {0};
    if (!base) return out;
    out = *base;
    if (!node) return out;
    astra_fixed eff = astra_node_effective_font_size(node);
    if (eff > 0) {
        if (base->line_height > 0 && node->font_size > 0 && eff != node->font_size) {
            int64_t lh = ((int64_t)base->line_height * (int64_t)eff + (int64_t)node->font_size / 2) / (int64_t)node->font_size;
            if (lh > INT32_MAX) lh = INT32_MAX;
            if (lh < 1) lh = 1;
            out.line_height = (astra_fixed)lh;
        }
        out.font_size = eff;
    }
    return out;
}

static bool text_node_measure(astra_allocator alloc, const struct astra_node *node, astra_fixed max_width,
                              bool wrap, astra_fixed *out_width, astra_fixed *out_height) {
    if (!node || !node->text_font || !node->text_utf8 || node->text_len == 0u) return false;
    astra_text_style base_ts = {
        .font = node->text_font,
        .font_size = (node->font_size > 0) ? node->font_size : (14 * ASTRA_ONE),
        .line_height = 0,
        .max_width = wrap ? max_width : 0,
        .align = ASTRA_TEXT_ALIGN_LEFT,
        .wrap = wrap ? ASTRA_TEXT_WRAP : ASTRA_TEXT_NO_WRAP,
        .color = 0xFFFFFFFFu,
        .kerning = true,
    };
    astra_text_style ts = astra_text_style_for_node(&base_ts, node);
    return astra_text_layout_measure(alloc, node->text_utf8, node->text_len, &ts, out_width, out_height);
}

void astra_node_set_text(struct astra_node *node, const astra_font *font, const char *utf8, size_t len) {
    if (!node) return;
    node->text_font = font;
    node->text_utf8 = utf8;
    node->text_len = len;
    node->text_measure = (font && utf8 && len > 0u) ? text_node_measure : NULL;
    astra_tree_invalidate_measure(node);
    astra_tree_invalidate_paint(node);
}
