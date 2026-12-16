/* Astra UI: multi-run fixed-point paragraph layout, alignment, trimming, decorations, and incremental edits. Portable. */
#include "paragraph.h"
#include "breaks.h"
#include "theme.h"
#include "text.h"

static void zero_bytes(void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0; i < n; ++i) b[i] = 0;
}

static void copy_bytes(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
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

static bool is_trailing_space_cp(uint32_t cp) {
    return cp == 0x0020u || cp == 0x0009u || cp == 0x2000u || cp == 0x2001u ||
           cp == 0x2002u || cp == 0x2003u || cp == 0x2004u || cp == 0x2005u ||
           cp == 0x2006u || cp == 0x2008u || cp == 0x2009u || cp == 0x200Au ||
           cp == 0x3000u;
}

static bool is_ascii_ws(uint32_t cp) {
    return cp == 0x0020u || cp == 0x0009u || cp == 0x000Au || cp == 0x000Du;
}

/* Check whether byte_off lies on a UTF-8 scalar boundary in text[0..len-1]. */
static bool is_utf8_boundary(const char *text, uint32_t len, uint32_t byte_off) {
    if (byte_off == 0 || byte_off == len) return true;
    if (byte_off > len) return false;
    uint32_t off = 0;
    while (off < byte_off) {
        uint32_t cp = 0;
        size_t n = astra_utf8_decode(text + off, (size_t)(len - off), &cp);
        if (n == 0) return false;
        off += (uint32_t)n;
    }
    return off == byte_off;
}

static bool validate_runs(const char *utf8, uint32_t utf8_len,
                          const astra_para_run *runs, uint32_t run_count) {
    if (!runs || run_count == 0) return false;
    uint32_t scan_off = 0;
    for (uint32_t i = 0; i < run_count; ++i) {
        if (!runs[i].font || !runs[i].font->data || runs[i].font_size <= 0) return false;
        if (runs[i].byte_start > runs[i].byte_end || runs[i].byte_end > utf8_len) return false;
        if (i == 0) {
            if (runs[i].byte_start != 0) return false;
        } else {
            if (runs[i].byte_start != runs[i - 1u].byte_end) return false;
        }
        if (utf8_len > 0) {
            while (scan_off < runs[i].byte_start) {
                uint32_t cp = 0;
                size_t n = astra_utf8_decode(utf8 + scan_off, (size_t)(utf8_len - scan_off), &cp);
                if (n == 0) return false;
                scan_off += (uint32_t)n;
            }
            if (scan_off != runs[i].byte_start) return false;
        }
    }
    if (runs[run_count - 1u].byte_end != utf8_len) return false;
    return true;
}

static bool validate_style(const astra_para_style *style) {
    if (!style) return false;
    if (style->tab_stop_count > 0) {
        if (!style->tab_stops) return false;
        for (uint32_t i = 0; i < style->tab_stop_count; ++i) {
            if (style->tab_stops[i] <= 0) return false;
            if (i > 0 && style->tab_stops[i] <= style->tab_stops[i - 1u]) return false;
        }
    }
    return true;
}

static astra_fixed resolve_default_tab(const astra_para_style *style, const astra_para_run *run0) {
    if (style->default_tab_width > 0) return style->default_tab_width;
    uint16_t sp_gid = astra_font_glyph_index(run0->font, 0x0020u);
    astra_glyph_metrics gm;
    astra_fixed sp_adv = 0;
    if (astra_font_glyph_metrics(run0->font, sp_gid, &gm) && gm.advance_width > 0) {
        sp_adv = astra_font_scale_units(run0->font, (int32_t)gm.advance_width, run0->font_size);
    }
    if (sp_adv <= 0) sp_adv = run0->font_size / 2;
    if (sp_adv <= 0) sp_adv = ASTRA_ONE;
    return clamp_fx((int64_t)sp_adv * 4);
}

static int64_t next_tab_stop(int64_t pen, const astra_para_style *style, astra_fixed def_tab) {
    for (uint32_t i = 0; i < style->tab_stop_count; ++i) {
        if ((int64_t)style->tab_stops[i] > pen) {
            return (int64_t)style->tab_stops[i];
        }
    }
    int64_t step = (def_tab > 0) ? (int64_t)def_tab : (int64_t)ASTRA_ONE;
    if (pen < 0) return 0;
    return ((pen / step) + 1) * step;
}

static uint32_t find_run_for_byte(const astra_para_run *runs, uint32_t run_count, uint32_t byte_off) {
    uint32_t lo = 0, hi = run_count;
    while (lo + 1u < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (runs[mid].byte_start <= byte_off) lo = mid;
        else hi = mid;
    }
    while (lo + 1u < run_count && runs[lo].byte_end <= byte_off) ++lo;
    return lo;
}

typedef struct span_item {
    uint32_t cp;
    uint32_t run_idx;
    uint32_t byte_off;
    uint32_t byte_len;
    uint16_t glyph_id;
    astra_fixed nominal_adv;
} span_item;

/* Growable vectors backed by caller allocator. */
typedef struct block_vec {
    astra_allocator alloc;
    astra_para_block *data;
    uint32_t count;
    uint32_t cap;
} block_vec;

typedef struct line_vec {
    astra_allocator alloc;
    astra_para_line *data;
    uint32_t count;
    uint32_t cap;
} line_vec;

typedef struct glyph_vec {
    astra_allocator alloc;
    astra_para_glyph *data;
    uint32_t count;
    uint32_t cap;
} glyph_vec;

typedef struct decor_vec {
    astra_allocator alloc;
    astra_para_decor_rect *data;
    uint32_t count;
    uint32_t cap;
} decor_vec;

static bool block_vec_push(block_vec *v, astra_para_block b) {
    if (v->count == v->cap) {
        uint32_t ncap = v->cap ? v->cap * 2u : 8u;
        astra_para_block *nd = (astra_para_block *)v->alloc.realloc(
            v->alloc.ctx, v->data,
            (size_t)v->cap * sizeof(astra_para_block),
            (size_t)ncap * sizeof(astra_para_block));
        if (!nd) return false;
        v->data = nd;
        v->cap = ncap;
    }
    v->data[v->count++] = b;
    return true;
}

static bool line_vec_push(line_vec *v, astra_para_line ln) {
    if (v->count == v->cap) {
        uint32_t ncap = v->cap ? v->cap * 2u : 8u;
        astra_para_line *nd = (astra_para_line *)v->alloc.realloc(
            v->alloc.ctx, v->data,
            (size_t)v->cap * sizeof(astra_para_line),
            (size_t)ncap * sizeof(astra_para_line));
        if (!nd) return false;
        v->data = nd;
        v->cap = ncap;
    }
    v->data[v->count++] = ln;
    return true;
}

static bool glyph_vec_push(glyph_vec *v, astra_para_glyph g) {
    if (v->count == v->cap) {
        uint32_t ncap = v->cap ? v->cap * 2u : 32u;
        astra_para_glyph *nd = (astra_para_glyph *)v->alloc.realloc(
            v->alloc.ctx, v->data,
            (size_t)v->cap * sizeof(astra_para_glyph),
            (size_t)ncap * sizeof(astra_para_glyph));
        if (!nd) return false;
        v->data = nd;
        v->cap = ncap;
    }
    v->data[v->count++] = g;
    return true;
}

static bool decor_vec_push(decor_vec *v, astra_para_decor_rect d) {
    if (v->count == v->cap) {
        uint32_t ncap = v->cap ? v->cap * 2u : 16u;
        astra_para_decor_rect *nd = (astra_para_decor_rect *)v->alloc.realloc(
            v->alloc.ctx, v->data,
            (size_t)v->cap * sizeof(astra_para_decor_rect),
            (size_t)ncap * sizeof(astra_para_decor_rect));
        if (!nd) return false;
        v->data = nd;
        v->cap = ncap;
    }
    v->data[v->count++] = d;
    return true;
}

static void free_vecs(block_vec *bv, line_vec *lv, glyph_vec *gv, decor_vec *dv) {
    if (bv && bv->data) bv->alloc.free(bv->alloc.ctx, bv->data, (size_t)bv->cap * sizeof(astra_para_block));
    if (lv && lv->data) lv->alloc.free(lv->alloc.ctx, lv->data, (size_t)lv->cap * sizeof(astra_para_line));
    if (gv && gv->data) gv->alloc.free(gv->alloc.ctx, gv->data, (size_t)gv->cap * sizeof(astra_para_glyph));
    if (dv && dv->data) dv->alloc.free(dv->alloc.ctx, dv->data, (size_t)dv->cap * sizeof(astra_para_decor_rect));
}

/* Compute pair kerning between adjacent items; splits shaping when font or font_size differs. */
static astra_fixed pair_kern(const span_item *a, const span_item *b, const astra_para_run *runs) {
    if (a->cp == 0x00ADu || b->cp == 0x00ADu || a->cp == 0x0009u || b->cp == 0x0009u) return 0;
    const astra_para_run *ra = &runs[a->run_idx];
    const astra_para_run *rb = &runs[b->run_idx];
    if (!ra->kerning || !rb->kerning) return 0;
    if (ra->font != rb->font || ra->font_size != rb->font_size) return 0;
    int32_t k = astra_font_kerning(ra->font, a->glyph_id, b->glyph_id);
    return (k != 0) ? astra_font_scale_units(ra->font, k, ra->font_size) : 0;
}

static void run_line_metrics(const astra_para_run *r, astra_fixed *out_asc, astra_fixed *out_below) {
    astra_font_metrics fm = astra_font_get_metrics(r->font);
    astra_fixed asc = astra_font_scale_units(r->font, fm.ascent, r->font_size);
    astra_fixed below = astra_font_scale_units(r->font, -(int32_t)fm.descent + (int32_t)fm.line_gap, r->font_size);
    if ((int64_t)asc + (int64_t)below <= 0) {
        asc = r->font_size;
        below = 0;
    }
    *out_asc = asc;
    *out_below = below;
}

static void compute_line_box(const span_item *items, uint32_t start, uint32_t end,
                             const astra_para_run *runs, uint32_t fallback_run,
                             const astra_para_style *style,
                             astra_fixed *out_height, astra_fixed *out_baseline) {
    astra_fixed max_asc = 0, max_below = 0;
    if (start == end) {
        run_line_metrics(&runs[fallback_run], &max_asc, &max_below);
    } else {
        for (uint32_t i = start; i < end; ++i) {
            astra_fixed a = 0, b = 0;
            run_line_metrics(&runs[items[i].run_idx], &a, &b);
            if (i == start || a > max_asc) max_asc = a;
            if (i == start || b > max_below) max_below = b;
        }
    }
    astra_fixed nat_h = sat_add_fx(max_asc, max_below);
    if (nat_h <= 0) nat_h = runs[fallback_run].font_size;
    *out_baseline = max_asc;
    *out_height = (style->line_height > 0) ? style->line_height : nat_h;
}

/* Measure visible and full width of items[start..end), honouring tab stops and cross-run kerning. */
static void measure_range(const span_item *items, uint32_t start, uint32_t end,
                          const astra_para_run *runs, const astra_para_style *style, astra_fixed def_tab,
                          int64_t *out_visible, int64_t *out_full) {
    uint32_t vis_end = end;
    while (vis_end > start && is_trailing_space_cp(items[vis_end - 1u].cp)) {
        --vis_end;
    }
    int64_t pen = 0;
    int64_t vis_w = 0;
    for (uint32_t i = start; i < end; ++i) {
        if (items[i].cp == 0x00ADu) continue;
        int64_t adv = 0;
        if (items[i].cp == 0x0009u) {
            int64_t ns = next_tab_stop(pen, style, def_tab);
            adv = ns - pen;
        } else {
            adv = items[i].nominal_adv;
            if (i + 1u < end) adv += pair_kern(&items[i], &items[i + 1u], runs);
        }
        if (i < vis_end) {
            int64_t vadv = (items[i].cp == 0x0009u) ? adv : (int64_t)items[i].nominal_adv;
            if (items[i].cp != 0x0009u && i + 1u < vis_end) {
                vadv += pair_kern(&items[i], &items[i + 1u], runs);
            }
            vis_w = pen + vadv;
        }
        pen += adv;
    }
    if (vis_w < 0) vis_w = 0;
    if (pen < 0) pen = 0;
    *out_visible = vis_w;
    *out_full = pen;
}

/* Compute ellipsis glyph IDs (1x U+2026 or 3x '.') and total width for a run. */
static uint32_t ellipsis_glyphs(const astra_para_run *run, uint16_t out_gids[3],
                                astra_fixed out_advs[3], astra_fixed *out_total_w) {
    uint16_t ell = astra_font_glyph_index(run->font, 0x2026u);
    astra_glyph_metrics gm;
    if (ell != 0 && astra_font_glyph_metrics(run->font, ell, &gm)) {
        out_gids[0] = ell;
        out_advs[0] = astra_font_scale_units(run->font, (int32_t)gm.advance_width, run->font_size);
        *out_total_w = out_advs[0];
        return 1u;
    }
    uint16_t dot = astra_font_glyph_index(run->font, (uint32_t)'.');
    astra_fixed dot_adv = 0;
    if (astra_font_glyph_metrics(run->font, dot, &gm)) {
        dot_adv = astra_font_scale_units(run->font, (int32_t)gm.advance_width, run->font_size);
    }
    for (uint32_t i = 0; i < 3u; ++i) {
        out_gids[i] = dot;
        out_advs[i] = dot_adv;
    }
    *out_total_w = clamp_fx((int64_t)dot_adv * 3);
    return 3u;
}

/* Emit decoration rectangles for a finalized line (after alignment / justification). */
static bool emit_line_decors(decor_vec *dvec, const astra_para_line *ln, uint32_t line_idx,
                             const astra_para_glyph *glyphs, const astra_para_run *runs) {
    uint32_t i = 0;
    while (i < ln->glyph_count) {
        uint32_t ridx = glyphs[ln->glyph_start + i].run_index;
        const astra_para_run *r = &runs[ridx];
        uint32_t j = i + 1u;
        while (j < ln->glyph_count && glyphs[ln->glyph_start + j].run_index == ridx) ++j;
        if (r->decorations != ASTRA_PARA_DEC_NONE) {
            int64_t x0 = glyphs[ln->glyph_start + i].x;
            const astra_para_glyph *last_g = &glyphs[ln->glyph_start + j - 1u];
            int64_t x1 = last_g->x + (int64_t)last_g->advance;
            int64_t w = x1 - x0;
            if (w > 0) {
                astra_font_metrics fm = astra_font_get_metrics(r->font);
                int64_t baseline_y = ln->y + (int64_t)ln->baseline;
                if (r->decorations & ASTRA_PARA_DEC_HIGHLIGHT) {
                    astra_para_decor_rect d;
                    d.x = x0;
                    d.y = ln->y;
                    d.width = w;
                    d.height = ln->height;
                    d.color = r->highlight_color;
                    d.kind = ASTRA_PARA_DECOR_HIGHLIGHT;
                    d.line_index = line_idx;
                    d.run_index = ridx;
                    if (!decor_vec_push(dvec, d)) return false;
                }
                if (r->decorations & ASTRA_PARA_DEC_UNDERLINE) {
                    astra_fixed u_pos = astra_font_scale_units(r->font, fm.underline_position, r->font_size);
                    astra_fixed u_thick = astra_font_scale_units(r->font, fm.underline_thickness, r->font_size);
                    if (u_thick <= 0) u_thick = 1;
                    astra_para_decor_rect d;
                    d.x = x0;
                    d.y = baseline_y - (int64_t)u_pos;
                    d.width = w;
                    d.height = u_thick;
                    d.color = r->color;
                    d.kind = ASTRA_PARA_DECOR_UNDERLINE;
                    d.line_index = line_idx;
                    d.run_index = ridx;
                    if (!decor_vec_push(dvec, d)) return false;
                }
                if (r->decorations & ASTRA_PARA_DEC_STRIKETHROUGH) {
                    astra_fixed s_pos = astra_font_scale_units(r->font, fm.strikeout_position, r->font_size);
                    astra_fixed s_size = astra_font_scale_units(r->font, fm.strikeout_size, r->font_size);
                    if (s_size <= 0) s_size = 1;
                    astra_para_decor_rect d;
                    d.x = x0;
                    d.y = baseline_y - (int64_t)s_pos;
                    d.width = w;
                    d.height = s_size;
                    d.color = r->color;
                    d.kind = ASTRA_PARA_DECOR_STRIKETHROUGH;
                    d.line_index = line_idx;
                    d.run_index = ridx;
                    if (!decor_vec_push(dvec, d)) return false;
                }
            }
        }
        i = j;
    }
    return true;
}

static bool emit_line(line_vec *lvec, glyph_vec *gvec,
                      const span_item *items, uint32_t start, uint32_t end,
                      uint32_t byte_start, uint32_t byte_end,
                      const astra_para_run *runs, uint32_t fallback_run,
                      const astra_para_style *style, astra_fixed def_tab,
                      int64_t y, bool hard_break_after, bool add_ellipsis,
                      uint32_t ell_run_idx, uint32_t ell_byte_off) {
    astra_fixed line_h = 0, baseline = 0;
    compute_line_box(items, start, end, runs, fallback_run, style, &line_h, &baseline);
    if (add_ellipsis) {
        astra_fixed ea = 0, eb = 0;
        run_line_metrics(&runs[ell_run_idx], &ea, &eb);
        if (ea > baseline) baseline = ea;
        if (style->line_height <= 0) {
            astra_fixed eh = sat_add_fx(baseline, eb);
            if (eh > line_h) line_h = eh;
        }
    }

    int64_t vis_w = 0, full_w = 0;
    measure_range(items, start, end, runs, style, def_tab, &vis_w, &full_w);

    uint32_t gstart = gvec->count;
    int64_t pen = 0;
    for (uint32_t i = start; i < end; ++i) {
        if (items[i].cp == 0x00ADu) continue;
        astra_fixed adv = 0;
        if (items[i].cp == 0x0009u) {
            int64_t ns = next_tab_stop(pen, style, def_tab);
            adv = clamp_fx(ns - pen);
        } else {
            adv = items[i].nominal_adv;
            if (i + 1u < end) adv = sat_add_fx(adv, pair_kern(&items[i], &items[i + 1u], runs));
        }
        astra_para_glyph g;
        g.glyph_id = items[i].glyph_id;
        g.run_index = items[i].run_idx;
        g.byte_offset = items[i].byte_off;
        g.byte_len = items[i].byte_len;
        g.x = pen;
        g.y = y + (int64_t)baseline;
        g.advance = adv;
        g.nominal_adv = (items[i].cp == 0x0009u) ? adv : items[i].nominal_adv;
        g.is_ellipsis = false;
        g.is_space = (items[i].cp == 0x0020u);
        if (!glyph_vec_push(gvec, g)) return false;
        pen += (int64_t)adv;
    }

    if (add_ellipsis) {
        uint16_t egids[3];
        astra_fixed eadvs[3];
        astra_fixed ew = 0;
        uint32_t ec = ellipsis_glyphs(&runs[ell_run_idx], egids, eadvs, &ew);
        for (uint32_t e = 0; e < ec; ++e) {
            astra_para_glyph g;
            g.glyph_id = egids[e];
            g.run_index = ell_run_idx;
            g.byte_offset = ell_byte_off;
            g.byte_len = 0;
            g.x = pen;
            g.y = y + (int64_t)baseline;
            g.advance = eadvs[e];
            g.nominal_adv = eadvs[e];
            g.is_ellipsis = true;
            g.is_space = false;
            if (!glyph_vec_push(gvec, g)) return false;
            pen += (int64_t)eadvs[e];
        }
        vis_w = pen;
        full_w = vis_w;
    }

    astra_para_line ln;
    ln.byte_start = byte_start;
    ln.byte_end = byte_end;
    ln.glyph_start = gstart;
    ln.glyph_count = gvec->count - gstart;
    ln.decor_start = 0;
    ln.decor_count = 0;
    ln.x = 0;
    ln.y = y;
    ln.width = vis_w;
    ln.full_width = full_w;
    ln.height = line_h;
    ln.baseline = baseline;
    ln.trimmed = add_ellipsis;
    ln.hard_break_after = hard_break_after;
    return line_vec_push(lvec, ln);
}

/* Compute trimmed cut index in [start, end] in O(N) using the actual marker origin pen,
   guaranteeing emitted prefix + ellipsis right edge <= max_w. */
static uint32_t compute_trim_cut(const span_item *items, uint32_t start, uint32_t end,
                                 const uint8_t *lbreaks, const uint8_t *gbreaks,
                                 const astra_para_run *runs, const astra_para_style *style,
                                 astra_fixed def_tab, int64_t max_w, uint32_t *out_ell_run) {
    uint32_t ell_run = (end > start) ? items[start].run_idx : 0;
    uint16_t egids[3];
    astra_fixed eadvs[3];
    astra_fixed ew = 0;
    uint32_t best_cut = start;

    int64_t pen = 0;
    int64_t last_nonspace_pen = 0;
    uint32_t last_nonspace_idx = start;

    for (uint32_t i = start; i < end; ++i) {
        int64_t adv = 0;
        if (items[i].cp == 0x0009u) {
            int64_t ns = next_tab_stop(pen, style, def_tab);
            adv = ns - pen;
        } else if (items[i].cp != 0x00ADu) {
            adv = items[i].nominal_adv;
        }
        int64_t kern_prev = (i > start && items[i].cp != 0x0009u && items[i - 1u].cp != 0x0009u)
            ? (int64_t)pair_kern(&items[i - 1u], &items[i], runs) : 0;
        pen += kern_prev + adv;

        uint32_t cand = i + 1u;
        if (!is_trailing_space_cp(items[i].cp)) {
            last_nonspace_pen = pen;
            last_nonspace_idx = cand;
        }

        bool valid = (style->trim == ASTRA_PARA_TRIM_CHAR_ELLIPSIS)
            ? ((cand == end) || (gbreaks[cand] != ASTRA_BREAK_NONE))
            : ((cand == end) || (lbreaks[cand] != ASTRA_BREAK_NONE));
        if (!valid) continue;

        /* WinUI 3 strips trailing spaces before the ellipsis in both CharacterEllipsis and WordEllipsis. */
        uint32_t cut_idx = last_nonspace_idx;
        int64_t cut_pen = last_nonspace_pen;
        uint32_t ridx = (cut_idx > start) ? items[cut_idx - 1u].run_idx : items[start].run_idx;
        ellipsis_glyphs(&runs[ridx], egids, eadvs, &ew);

        if (cut_pen + (int64_t)ew <= max_w) {
            best_cut = cut_idx;
            ell_run = ridx;
        } else if (cut_idx > start) {
            break;
        }
    }
    *out_ell_run = ell_run;
    return best_cut;
}

/* Apply alignment (Left/Center/Right/Justify) to a single line and its glyphs. */
static void align_line(astra_para_line *ln, astra_para_glyph *glyphs,
                       const char *text, size_t text_len,
                       const astra_para_style *style, int64_t align_w) {
    if (style->align == ASTRA_PARA_ALIGN_JUSTIFY &&
        !ln->hard_break_after && !ln->trimmed &&
        style->max_width > 0 && ln->width < align_w && ln->glyph_count > 1u) {
        /* Find visible end (excluding trailing spaces) and count eligible interior spaces. */
        uint32_t vis_end = ln->glyph_count;
        while (vis_end > 0 && glyphs[ln->glyph_start + vis_end - 1u].is_space) --vis_end;
        uint32_t first_vis = 0;
        while (first_vis < vis_end && glyphs[ln->glyph_start + first_vis].is_space) ++first_vis;
        uint32_t gaps = 0;
        for (uint32_t i = first_vis; i < vis_end; ++i) {
            const astra_para_glyph *g = &glyphs[ln->glyph_start + i];
            if (!g->is_ellipsis && g->is_space) ++gaps;
        }
        if (gaps > 0) {
            int64_t extra = align_w - ln->width;
            /* WinUI 3 / LineServices two-tier justification:
               Tier 1 adds up to +1.0x nominal advance per inter-word space (up to 2.0x total per space,
               water-filled so mixed font-size spaces never exceed their individual nominal_adv cap);
               Tier 2 distributes any remaining deficit across non-space inter-character gaps. */
            int64_t max_space_total = 0;
            uint32_t char_gaps = 0;
            for (uint32_t i = first_vis; i < vis_end; ++i) {
                const astra_para_glyph *g = &glyphs[ln->glyph_start + i];
                if (!g->is_ellipsis && g->is_space) {
                    max_space_total += (int64_t)g->nominal_adv;
                } else if (i + 1u < vis_end) {
                    const astra_para_glyph *gn = &glyphs[ln->glyph_start + i + 1u];
                    size_t next_g = (text && g->byte_offset < text_len)
                        ? astra_breaks_next_grapheme(text, text_len, g->byte_offset) : (size_t)gn->byte_offset;
                    if ((size_t)gn->byte_offset >= next_g) ++char_gaps;
                }
            }
            int64_t space_budget = (extra <= max_space_total) ? extra : max_space_total;
            int64_t char_budget = extra - space_budget;
            if (char_gaps == 0) {
                space_budget = extra;
                char_budget = 0;
            }

            /* Water-fill Tier 1 per-space cap: settle every space with cap_i <= q and record settled_thresh = q
               so every remaining active space satisfies cap_i >= q + 1 (exact zero-shortfall, zero-overflow). */
            int64_t rem_budget = space_budget;
            uint32_t uncapped = gaps;
            int64_t settled_thresh = -1;
            int64_t cap_thresh = 0;
            int64_t cap_rem = 0;
            if (space_budget < max_space_total && gaps > 0) {
                for (;;) {
                    int64_t q = (uncapped > 0) ? (rem_budget / (int64_t)uncapped) : 0;
                    int64_t r = (uncapped > 0) ? (rem_budget % (int64_t)uncapped) : 0;
                    int64_t newly_capped_sum = 0;
                    uint32_t newly_capped = 0;
                    for (uint32_t i = first_vis; i < vis_end; ++i) {
                        const astra_para_glyph *g = &glyphs[ln->glyph_start + i];
                        if (g->is_ellipsis || !g->is_space) continue;
                        int64_t cap_i = (int64_t)g->nominal_adv;
                        if (cap_i <= settled_thresh) continue;
                        if (cap_i <= q) {
                            newly_capped_sum += cap_i;
                            ++newly_capped;
                        }
                    }
                    if (newly_capped == 0) {
                        cap_thresh = q;
                        cap_rem = r;
                        break;
                    }
                    rem_budget -= newly_capped_sum;
                    uncapped -= newly_capped;
                    settled_thresh = q;
                    if (uncapped == 0) { cap_thresh = 0; cap_rem = 0; break; }
                }
            }

            int64_t cq = (char_gaps > 0) ? (char_budget / (int64_t)char_gaps) : 0;
            int64_t crem = (char_gaps > 0) ? (char_budget % (int64_t)char_gaps) : 0;

            int64_t shift = 0;
            uint32_t gap_idx = 0;
            uint32_t cg_idx = 0;
            for (uint32_t i = 0; i < ln->glyph_count; ++i) {
                astra_para_glyph *g = &glyphs[ln->glyph_start + i];
                g->x += shift;
                int64_t add = 0;
                if (i >= first_vis && i < vis_end && !g->is_ellipsis && g->is_space) {
                    int64_t cap_i = (int64_t)g->nominal_adv;
                    if (space_budget >= max_space_total || cap_i <= settled_thresh) {
                        add = cap_i;
                    } else {
                        add = cap_thresh + ((int64_t)gap_idx < cap_rem ? 1 : 0);
                        ++gap_idx;
                    }
                } else if (char_budget > 0 && i >= first_vis && i + 1u < vis_end) {
                    const astra_para_glyph *gn = &glyphs[ln->glyph_start + i + 1u];
                    size_t next_g = (text && g->byte_offset < text_len)
                        ? astra_breaks_next_grapheme(text, text_len, g->byte_offset) : (size_t)gn->byte_offset;
                    if ((size_t)gn->byte_offset >= next_g) {
                        add += cq + ((int64_t)cg_idx < crem ? 1 : 0);
                        ++cg_idx;
                    }
                }
                if (add != 0) {
                    g->advance = clamp_fx((int64_t)g->advance + add);
                    shift += add;
                }
            }
            ln->x = 0;
            ln->width = align_w;
            ln->full_width += extra;
            return;
        }
    }

    int64_t lx = 0;
    if (style->align == ASTRA_PARA_ALIGN_CENTER) {
        lx = (align_w - ln->width) / 2;
    } else if (style->align == ASTRA_PARA_ALIGN_RIGHT) {
        lx = align_w - ln->width;
    }
    ln->x = lx;
    if (lx != 0) {
        for (uint32_t i = 0; i < ln->glyph_count; ++i) {
            glyphs[ln->glyph_start + i].x += lx;
        }
    }
}

/* Decode a UTF-8 byte slice [slice_start, slice_end) into span_items, applying whitespace collapse if configured. */
static bool decode_slice(astra_allocator alloc, const char *text, size_t text_len,
                         uint32_t slice_start, uint32_t slice_end,
                         const astra_para_run *runs, uint32_t run_count,
                         const astra_para_style *style,
                         uint32_t **out_cps, span_item **out_items, size_t *out_count) {
    *out_cps = NULL;
    *out_items = NULL;
    *out_count = 0;

    size_t max_cps = 0;
    uint32_t off = slice_start;
    while (off < slice_end) {
        uint32_t cp = 0;
        size_t n = astra_utf8_decode(text + off, (size_t)(slice_end - off), &cp);
        if (n == 0) break;
        off += (uint32_t)n;
        ++max_cps;
    }
    if (max_cps == 0) return true;

    uint32_t *cps = (uint32_t *)alloc.alloc(alloc.ctx, max_cps * sizeof(uint32_t));
    span_item *items = (span_item *)alloc.alloc(alloc.ctx, max_cps * sizeof(span_item));
    if (!cps || !items) {
        if (cps) alloc.free(alloc.ctx, cps, max_cps * sizeof(uint32_t));
        if (items) alloc.free(alloc.ctx, items, max_cps * sizeof(span_item));
        return false;
    }

    size_t count = 0;
    bool collapse = (style->whitespace == ASTRA_PARA_WS_COLLAPSE);
    bool in_ws = false;
    off = slice_start;
    uint32_t cur_run = find_run_for_byte(runs, run_count, slice_start);

    while (off < slice_end) {
        uint32_t cp = 0;
        size_t n = astra_utf8_decode(text + off, (size_t)(slice_end - off), &cp);
        if (n == 0) break;
        while (cur_run + 1u < run_count && runs[cur_run].byte_end <= off) ++cur_run;

        if (collapse && is_ascii_ws(cp)) {
            if (count == 0 && slice_start == 0u) {
                /* Trim document-leading collapsible whitespace only at document byte 0. */
                off += (uint32_t)n;
                in_ws = true;
                continue;
            }
            if (in_ws) {
                /* Extend byte_len of the single collapsed space item. */
                items[count - 1u].byte_len += (uint32_t)n;
                off += (uint32_t)n;
                continue;
            }
            in_ws = true;
            cp = 0x0020u;
        } else {
            in_ws = false;
        }

        const astra_para_run *r = &runs[cur_run];
        uint32_t lookup_cp = (cp == 0x0009u) ? 0x0020u : cp;
        uint16_t gid = astra_font_glyph_index(r->font, lookup_cp);
        astra_fixed adv = 0;
        if (cp != 0x00ADu) {
            astra_glyph_metrics gm;
            if (!astra_font_glyph_metrics(r->font, gid, &gm)) {
                alloc.free(alloc.ctx, cps, max_cps * sizeof(uint32_t));
                alloc.free(alloc.ctx, items, max_cps * sizeof(span_item));
                return false;
            }
            adv = astra_font_scale_units(r->font, (int32_t)gm.advance_width, r->font_size);
        }
        cps[count] = cp;
        items[count].cp = cp;
        items[count].run_idx = cur_run;
        items[count].byte_off = off;
        items[count].byte_len = (uint32_t)n;
        items[count].glyph_id = gid;
        items[count].nominal_adv = adv;
        ++count;
        off += (uint32_t)n;
    }

    if (collapse && (size_t)slice_end == text_len) {
        while (count > 0 && items[count - 1u].cp == 0x0020u) --count;
    }

    if (count == 0) {
        alloc.free(alloc.ctx, cps, max_cps * sizeof(uint32_t));
        alloc.free(alloc.ctx, items, max_cps * sizeof(span_item));
        return true;
    }

    /* Shrink or keep exact cap? Caller frees using returned max_cps -> keep exact allocation size. */
    /* Actually return count and free with max_cps by reallocating to exact count if smaller. */
    if (count < max_cps) {
        uint32_t *nc = (uint32_t *)alloc.realloc(alloc.ctx, cps, max_cps * sizeof(uint32_t), count * sizeof(uint32_t));
        span_item *ni = (span_item *)alloc.realloc(alloc.ctx, items, max_cps * sizeof(span_item), count * sizeof(span_item));
        if (!nc || !ni) {
            alloc.free(alloc.ctx, nc ? nc : cps, (nc ? count : max_cps) * sizeof(uint32_t));
            alloc.free(alloc.ctx, ni ? ni : items, (ni ? count : max_cps) * sizeof(span_item));
            return false;
        }
        cps = nc;
        items = ni;
    }

    *out_cps = cps;
    *out_items = items;
    *out_count = count;
    return true;
}

/* Compute widest unbreakable token in items[seg_start..seg_end) for WrapWholeWords. */
static int64_t measure_widest_token(const span_item *items, uint32_t seg_start, uint32_t seg_end,
                                    const uint8_t *lbreaks, const astra_para_run *runs,
                                    const astra_para_style *style, astra_fixed def_tab,
                                    uint32_t *io_tokens) {
    int64_t widest = 0;
    uint32_t tok_start = seg_start;
    while (tok_start < seg_end) {
        int64_t tok_w = 0;
        int64_t tok_vis_w = 0;
        uint32_t tok_end = tok_start;
        while (tok_end < seg_end) {
            int64_t adv = 0;
            if (items[tok_end].cp == 0x0009u) {
                int64_t ns = next_tab_stop(tok_w, style, def_tab);
                adv = ns - tok_w;
            } else if (items[tok_end].cp != 0x00ADu) {
                adv = items[tok_end].nominal_adv;
                if (tok_end > tok_start) adv += pair_kern(&items[tok_end - 1u], &items[tok_end], runs);
            }
            tok_w += adv;
            if (!is_trailing_space_cp(items[tok_end].cp)) tok_vis_w = tok_w;
            ++tok_end;
            if (tok_end < seg_end && lbreaks[tok_end] != ASTRA_BREAK_NONE) break;
        }
        if (io_tokens) ++(*io_tokens);
        if (tok_vis_w > widest) widest = tok_vis_w;
        tok_start = tok_end;
    }
    return widest;
}

/* Lay out a UTF-8 slice [slice_start, slice_end) into blocks/lines/glyphs starting at start_y.
   If is_final_slice is true and the slice ends with a hard break, emits the trailing empty block/line.
   If max_lines_limit > 0, stops and trims at max_lines_limit. */
static bool layout_slice(astra_allocator alloc, const char *text, uint32_t text_len,
                         uint32_t slice_start, uint32_t slice_end, bool is_final_slice,
                         const astra_para_run *runs, uint32_t run_count,
                         const astra_para_style *style, int64_t effective_max_w,
                         int64_t start_y, uint32_t max_lines_limit,
                         block_vec *bvec, line_vec *lvec, glyph_vec *gvec,
                         uint32_t *io_measured_lines, uint32_t *io_measured_tokens) {
    astra_fixed def_tab = resolve_default_tab(style, &runs[0]);
    astra_para_wrap eff_wrap = (style->whitespace == ASTRA_PARA_WS_PRESERVE_NOWRAP) ? ASTRA_PARA_NO_WRAP : style->wrap;

    uint32_t *cps = NULL;
    span_item *items = NULL;
    size_t cp_count = 0;
    if (!decode_slice(alloc, text, text_len, slice_start, slice_end, runs, run_count, style, &cps, &items, &cp_count)) {
        return false;
    }

    if (cp_count == 0) {
        if (is_final_slice && lvec->count == 0) {
            uint32_t b_lstart = lvec->count;
            uint32_t b_gstart = gvec->count;
            uint32_t frun = (run_count > 0) ? find_run_for_byte(runs, run_count, slice_start) : 0;
            if (!emit_line(lvec, gvec, NULL, 0, 0, slice_start, slice_start,
                           runs, frun, style, def_tab, start_y, true, false, frun, slice_start)) {
                return false;
            }
            if (io_measured_lines) ++(*io_measured_lines);
            astra_para_block blk;
            zero_bytes(&blk, sizeof(blk));
            blk.byte_start = slice_start;
            blk.byte_end = slice_end;
            blk.byte_next = slice_end;
            blk.line_start = b_lstart;
            blk.line_count = 1u;
            blk.glyph_start = b_gstart;
            blk.glyph_count = 0;
            blk.y_start = start_y;
            blk.height = lvec->data[b_lstart].height;
            if (!block_vec_push(bvec, blk)) return false;
        }
        return true;
    }

    uint8_t *lbreaks = (uint8_t *)alloc.alloc(alloc.ctx, (cp_count + 1u) * sizeof(uint8_t));
    uint8_t *gbreaks = (uint8_t *)alloc.alloc(alloc.ctx, (cp_count + 1u) * sizeof(uint8_t));
    if (!lbreaks || !gbreaks) {
        if (lbreaks) alloc.free(alloc.ctx, lbreaks, (cp_count + 1u) * sizeof(uint8_t));
        if (gbreaks) alloc.free(alloc.ctx, gbreaks, (cp_count + 1u) * sizeof(uint8_t));
        alloc.free(alloc.ctx, cps, cp_count * sizeof(uint32_t));
        alloc.free(alloc.ctx, items, cp_count * sizeof(span_item));
        return false;
    }

    bool ok = astra_breaks_line(cps, cp_count, lbreaks, cp_count + 1u) &&
              astra_breaks_grapheme(cps, cp_count, gbreaks, cp_count + 1u);

    int64_t cur_y = start_y;
    uint32_t line_start = 0;
    bool ended_with_hard = false;

    while (ok && line_start < (uint32_t)cp_count) {
        if (max_lines_limit > 0 && lvec->count >= max_lines_limit) break;

        uint32_t seg_end = line_start;
        uint32_t next_after_hard = (uint32_t)cp_count;
        bool has_hard = false;
        while (seg_end < (uint32_t)cp_count) {
            uint32_t cp = items[seg_end].cp;
            if (cp == 0x000Du && seg_end + 1u < (uint32_t)cp_count && items[seg_end + 1u].cp == 0x000Au &&
                lbreaks[seg_end + 2u] == ASTRA_BREAK_MUST) {
                has_hard = true;
                next_after_hard = seg_end + 2u;
                break;
            }
            if (seg_end + 1u < (uint32_t)cp_count && lbreaks[seg_end + 1u] == ASTRA_BREAK_MUST) {
                has_hard = true;
                next_after_hard = seg_end + 1u;
                break;
            }
            if (seg_end + 1u == (uint32_t)cp_count) {
                uint32_t probe[2] = { cp, (uint32_t)'a' };
                uint8_t pbrk[3] = { 0, 0, 0 };
                if (astra_breaks_line_with_flags(probe, 2u, ASTRA_BREAK_WINUI_NONE, pbrk, 3u) &&
                    pbrk[1] == ASTRA_BREAK_MUST) {
                    has_hard = true;
                    next_after_hard = seg_end + 1u;
                    break;
                }
            }
            ++seg_end;
        }

        uint32_t blk_bstart = items[line_start].byte_off;
        uint32_t blk_bend = (seg_end > line_start)
            ? (items[seg_end - 1u].byte_off + items[seg_end - 1u].byte_len)
            : blk_bstart;
        uint32_t blk_bnext = (next_after_hard < (uint32_t)cp_count)
            ? items[next_after_hard].byte_off
            : slice_end;
        uint32_t blk_lstart = lvec->count;
        uint32_t blk_gstart = gvec->count;
        int64_t blk_ystart = cur_y;

        int64_t blk_widest_tok = 0;
        if (eff_wrap == ASTRA_PARA_WRAP_WHOLE_WORDS && style->max_width > 0) {
            blk_widest_tok = measure_widest_token(items, line_start, seg_end, lbreaks,
                                                  runs, style, def_tab, io_measured_tokens);
        }

        bool more_after_seg = has_hard || (next_after_hard < (uint32_t)cp_count);
        uint32_t frun = items[line_start].run_idx;

        if (eff_wrap == ASTRA_PARA_NO_WRAP || style->max_width <= 0) {
            bool is_last_allowed = (max_lines_limit > 0 && lvec->count + 1u == max_lines_limit);
            int64_t vw = 0, fw = 0;
            measure_range(items, line_start, seg_end, runs, style, def_tab, &vw, &fw);
            bool overflow_w = (style->max_width > 0 && vw > (int64_t)style->max_width);
            bool overflow_l = (is_last_allowed && more_after_seg);
            if (style->trim != ASTRA_PARA_TRIM_NONE && style->max_width > 0 && (overflow_w || overflow_l)) {
                uint32_t ell_run = frun;
                uint32_t cut = compute_trim_cut(items, line_start, seg_end, lbreaks, gbreaks,
                                                runs, style, def_tab, (int64_t)style->max_width, &ell_run);
                uint32_t be = (cut > line_start) ? (items[cut - 1u].byte_off + items[cut - 1u].byte_len) : blk_bstart;
                ok = emit_line(lvec, gvec, items, line_start, cut, blk_bstart, be,
                               runs, frun, style, def_tab, cur_y, true, true, ell_run, be);
            } else {
                ok = emit_line(lvec, gvec, items, line_start, seg_end, blk_bstart, blk_bend,
                               runs, frun, style, def_tab, cur_y, true, false, frun, blk_bend);
            }
            if (ok) {
                cur_y += (int64_t)lvec->data[lvec->count - 1u].height;
                if (io_measured_lines) ++(*io_measured_lines);
            }
        } else if (line_start == seg_end) {
            bool is_last_allowed = (max_lines_limit > 0 && lvec->count + 1u == max_lines_limit);
            bool trim_empty = (is_last_allowed && more_after_seg && style->trim != ASTRA_PARA_TRIM_NONE && style->max_width > 0);
            ok = emit_line(lvec, gvec, items, line_start, seg_end, blk_bstart, blk_bstart,
                           runs, frun, style, def_tab, cur_y, true, trim_empty, frun, blk_bstart);
            if (ok) {
                cur_y += (int64_t)lvec->data[lvec->count - 1u].height;
                if (io_measured_lines) ++(*io_measured_lines);
            }
        } else {
            uint32_t p = line_start;
            while (ok && p < seg_end) {
                if (max_lines_limit > 0 && lvec->count >= max_lines_limit) break;
                bool is_last_allowed = (max_lines_limit > 0 && lvec->count + 1u == max_lines_limit);

                uint32_t best_uax = 0, first_uax = 0, best_gr = 0, first_gr = 0;
                int64_t full_w = 0, last_vis_w = 0;
                bool fits_all = true;

                for (uint32_t idx = p; idx < seg_end; ++idx) {
                    int64_t adv = 0;
                    if (items[idx].cp == 0x0009u) {
                        int64_t ns = next_tab_stop(full_w, style, def_tab);
                        adv = ns - full_w;
                    } else if (items[idx].cp != 0x00ADu) {
                        adv = items[idx].nominal_adv;
                        if (idx > p) adv += pair_kern(&items[idx - 1u], &items[idx], runs);
                    }
                    full_w += adv;
                    if (!is_trailing_space_cp(items[idx].cp)) last_vis_w = full_w;
                    uint32_t cand = idx + 1u;
                    bool is_uax = (cand == seg_end) || (lbreaks[cand] != ASTRA_BREAK_NONE);
                    bool is_gr = (cand == seg_end) || (gbreaks[cand] != ASTRA_BREAK_NONE);
                    if (is_uax && first_uax == 0) first_uax = cand;
                    if (is_gr && first_gr == 0) first_gr = cand;

                    if (last_vis_w <= (int64_t)effective_max_w) {
                        if (is_uax) best_uax = cand;
                        if (is_gr) best_gr = cand;
                    } else {
                        fits_all = false;
                        if (eff_wrap == ASTRA_PARA_WRAP_WHOLE_WORDS) {
                            if (first_uax != 0) break;
                        } else {
                            if (first_gr != 0) break;
                        }
                    }
                }

                uint32_t chosen = fits_all ? seg_end : best_uax;
                if (chosen == 0) {
                    if (eff_wrap == ASTRA_PARA_WRAP_WHOLE_WORDS) {
                        chosen = first_uax ? first_uax : seg_end;
                    } else {
                        chosen = best_gr ? best_gr : (first_gr ? first_gr : (p + 1u));
                    }
                }
                while (chosen < seg_end && is_trailing_space_cp(items[chosen].cp)) ++chosen;

                bool line_hard_end = (chosen == seg_end);
                bool has_more = (chosen < seg_end) || more_after_seg;
                uint32_t bs = items[p].byte_off;
                uint32_t be = items[chosen - 1u].byte_off + items[chosen - 1u].byte_len;

                if (is_last_allowed && has_more && style->trim != ASTRA_PARA_TRIM_NONE) {
                    /* Match WinUI 3 TextBlock (TextWrapping=Wrap + MaxLines): trim within the
                       wrapped line [p, chosen) rather than pulling characters from the next hidden line. */
                    uint32_t trim_end = chosen;
                    while (trim_end > p && is_trailing_space_cp(items[trim_end - 1u].cp)) --trim_end;
                    uint32_t ell_run = items[p].run_idx;
                    uint32_t cut = compute_trim_cut(items, p, trim_end, lbreaks, gbreaks,
                                                    runs, style, def_tab, effective_max_w, &ell_run);
                    uint32_t tbe = (cut > p) ? (items[cut - 1u].byte_off + items[cut - 1u].byte_len) : bs;
                    ok = emit_line(lvec, gvec, items, p, cut, bs, tbe,
                                   runs, items[p].run_idx, style, def_tab, cur_y, true, true, ell_run, tbe);
                    if (ok) {
                        cur_y += (int64_t)lvec->data[lvec->count - 1u].height;
                        if (io_measured_lines) ++(*io_measured_lines);
                    }
                    break;
                }

                ok = emit_line(lvec, gvec, items, p, chosen, bs, be,
                               runs, items[p].run_idx, style, def_tab, cur_y, line_hard_end, false,
                               items[p].run_idx, be);
                if (ok) {
                    cur_y += (int64_t)lvec->data[lvec->count - 1u].height;
                    if (io_measured_lines) ++(*io_measured_lines);
                }
                p = chosen;
            }
        }

        if (ok) {
            int64_t blk_max_w = 0;
            for (uint32_t li = blk_lstart; li < lvec->count; ++li) {
                if (lvec->data[li].width > blk_max_w) blk_max_w = lvec->data[li].width;
            }
            astra_para_block blk;
            zero_bytes(&blk, sizeof(blk));
            blk.byte_start = blk_bstart;
            blk.byte_end = blk_bend;
            blk.byte_next = blk_bnext;
            blk.line_start = blk_lstart;
            blk.line_count = lvec->count - blk_lstart;
            blk.glyph_start = blk_gstart;
            blk.glyph_count = gvec->count - blk_gstart;
            blk.y_start = blk_ystart;
            blk.height = cur_y - blk_ystart;
            blk.max_line_width = blk_max_w;
            blk.widest_token_w = blk_widest_tok;
            blk.has_hard_break = has_hard;
            ok = block_vec_push(bvec, blk);
        }

        line_start = next_after_hard;
        ended_with_hard = has_hard && (line_start == (uint32_t)cp_count);
    }

    if (ok && is_final_slice && ended_with_hard &&
        (max_lines_limit == 0 || lvec->count < max_lines_limit)) {
        uint32_t b_lstart = lvec->count;
        uint32_t b_gstart = gvec->count;
        uint32_t last_run = (run_count > 0) ? (run_count - 1u) : 0;
        ok = emit_line(lvec, gvec, NULL, 0, 0, text_len, text_len,
                       runs, last_run, style, def_tab, cur_y, true, false, last_run, text_len);
        if (ok) {
            if (io_measured_lines) ++(*io_measured_lines);
            astra_fixed lh = lvec->data[b_lstart].height;
            astra_para_block blk;
            zero_bytes(&blk, sizeof(blk));
            blk.byte_start = text_len;
            blk.byte_end = text_len;
            blk.byte_next = text_len;
            blk.line_start = b_lstart;
            blk.line_count = 1u;
            blk.glyph_start = b_gstart;
            blk.glyph_count = 0;
            blk.y_start = cur_y;
            blk.height = lh;
            ok = block_vec_push(bvec, blk);
        }
    }

    alloc.free(alloc.ctx, lbreaks, (cp_count + 1u) * sizeof(uint8_t));
    alloc.free(alloc.ctx, gbreaks, (cp_count + 1u) * sizeof(uint8_t));
    alloc.free(alloc.ctx, cps, cp_count * sizeof(uint32_t));
    alloc.free(alloc.ctx, items, cp_count * sizeof(span_item));
    return ok;
}

/* Compute global WrapWholeWords effective width across text[0..text_len-1]. */
static bool compute_global_effective_width(astra_allocator alloc, const char *text, uint32_t text_len,
                                           const astra_para_run *runs, uint32_t run_count,
                                           const astra_para_style *style, int64_t *out_eff_w,
                                           uint32_t *io_tokens) {
    *out_eff_w = (int64_t)style->max_width;
    astra_para_wrap eff_wrap = (style->whitespace == ASTRA_PARA_WS_PRESERVE_NOWRAP) ? ASTRA_PARA_NO_WRAP : style->wrap;
    if (eff_wrap != ASTRA_PARA_WRAP_WHOLE_WORDS || style->max_width <= 0 || text_len == 0) return true;

    astra_fixed def_tab = resolve_default_tab(style, &runs[0]);
    uint32_t *cps = NULL;
    span_item *items = NULL;
    size_t cp_count = 0;
    if (!decode_slice(alloc, text, text_len, 0, text_len, runs, run_count, style, &cps, &items, &cp_count)) {
        return false;
    }
    if (cp_count == 0) return true;

    uint8_t *lbreaks = (uint8_t *)alloc.alloc(alloc.ctx, (cp_count + 1u) * sizeof(uint8_t));
    if (!lbreaks) {
        alloc.free(alloc.ctx, cps, cp_count * sizeof(uint32_t));
        alloc.free(alloc.ctx, items, cp_count * sizeof(span_item));
        return false;
    }
    bool ok = astra_breaks_line(cps, cp_count, lbreaks, cp_count + 1u);
    if (ok) {
        int64_t w = measure_widest_token(items, 0, (uint32_t)cp_count, lbreaks, runs, style, def_tab, io_tokens);
        if (w > *out_eff_w) *out_eff_w = w;
    }
    alloc.free(alloc.ctx, lbreaks, (cp_count + 1u) * sizeof(uint8_t));
    alloc.free(alloc.ctx, cps, cp_count * sizeof(uint32_t));
    alloc.free(alloc.ctx, items, cp_count * sizeof(span_item));
    return ok;
}

static bool build_full_internal(astra_allocator alloc, const char *text, uint32_t text_len,
                                const astra_para_run *runs, uint32_t run_count,
                                const astra_para_style *style,
                                block_vec *bvec, line_vec *lvec, glyph_vec *gvec, decor_vec *dvec,
                                int64_t *out_width, int64_t *out_height, int64_t *out_eff_w,
                                uint32_t *out_measured_lines, uint32_t *out_measured_tokens) {
    uint32_t m_lines = 0, m_tokens = 0;
    int64_t eff_w = (int64_t)style->max_width;
    if (!compute_global_effective_width(alloc, text, text_len, runs, run_count, style, &eff_w, &m_tokens)) {
        return false;
    }

    if (!layout_slice(alloc, text, text_len, 0, text_len, true, runs, run_count,
                      style, eff_w, 0, style->max_lines, bvec, lvec, gvec, &m_lines, &m_tokens)) {
        return false;
    }

    int64_t max_line_w = 0;
    for (uint32_t i = 0; i < lvec->count; ++i) {
        if (lvec->data[i].width > max_line_w) max_line_w = lvec->data[i].width;
    }
    int64_t align_w = (style->max_width > 0) ? eff_w : max_line_w;

    for (uint32_t bi = 0; bi < bvec->count; ++bi) {
        astra_para_block *blk = &bvec->data[bi];
        blk->decor_start = dvec->count;
        int64_t blk_aligned_max_w = 0;
        for (uint32_t li = blk->line_start; li < blk->line_start + blk->line_count; ++li) {
            astra_para_line *ln = &lvec->data[li];
            align_line(ln, gvec->data, text, text_len, style, align_w);
            if (ln->width > blk_aligned_max_w) blk_aligned_max_w = ln->width;
            ln->decor_start = dvec->count;
            if (!emit_line_decors(dvec, ln, li, gvec->data, runs)) return false;
            ln->decor_count = dvec->count - ln->decor_start;
        }
        blk->max_line_width = blk_aligned_max_w;
        blk->decor_count = dvec->count - blk->decor_start;
    }

    int64_t final_w = 0;
    int64_t final_h = 0;
    for (uint32_t i = 0; i < lvec->count; ++i) {
        if (lvec->data[i].width > final_w) final_w = lvec->data[i].width;
        int64_t bot = lvec->data[i].y + (int64_t)lvec->data[i].height;
        if (bot > final_h) final_h = bot;
    }

    *out_width = final_w;
    *out_height = final_h;
    *out_eff_w = eff_w;
    *out_measured_lines = m_lines;
    *out_measured_tokens = m_tokens;
    return true;
}

bool astra_paragraph_build(astra_paragraph *para, astra_allocator alloc,
                        const char *utf8, size_t utf8_len,
                        const astra_para_run *runs, uint32_t run_count,
                        const astra_para_style *style) {
    if (!para) return false;
    zero_bytes(para, sizeof(*para));
    if (!alloc.alloc || !alloc.realloc || !alloc.free) return false;
    if (!utf8 && utf8_len > 0) return false;
    if (utf8_len > (size_t)(UINT32_MAX - 1u)) return false;
    uint32_t tlen = (uint32_t)utf8_len;
    if (!validate_style(style) || !validate_runs(utf8, tlen, runs, run_count)) return false;

    uint32_t tcap = tlen > 0 ? tlen : 1u;
    char *text_copy = (char *)alloc.alloc(alloc.ctx, (size_t)tcap);
    astra_para_run *runs_copy = (astra_para_run *)alloc.alloc(alloc.ctx, (size_t)run_count * sizeof(astra_para_run));
    astra_fixed *tabs_copy = NULL;
    if (style->tab_stop_count > 0) {
        tabs_copy = (astra_fixed *)alloc.alloc(alloc.ctx, (size_t)style->tab_stop_count * sizeof(astra_fixed));
    }
    if (!text_copy || !runs_copy || (style->tab_stop_count > 0 && !tabs_copy)) {
        if (text_copy) alloc.free(alloc.ctx, text_copy, (size_t)tcap);
        if (runs_copy) alloc.free(alloc.ctx, runs_copy, (size_t)run_count * sizeof(astra_para_run));
        if (tabs_copy) alloc.free(alloc.ctx, tabs_copy, (size_t)style->tab_stop_count * sizeof(astra_fixed));
        return false;
    }
    if (tlen > 0) copy_bytes(text_copy, utf8, tlen);
    else text_copy[0] = '\0';
    copy_bytes(runs_copy, runs, (size_t)run_count * sizeof(astra_para_run));
    if (tabs_copy) copy_bytes(tabs_copy, style->tab_stops, (size_t)style->tab_stop_count * sizeof(astra_fixed));

    astra_para_style owned_style = *style;
    owned_style.tab_stops = tabs_copy;

    block_vec bvec = { alloc, NULL, 0, 0 };
    line_vec lvec = { alloc, NULL, 0, 0 };
    glyph_vec gvec = { alloc, NULL, 0, 0 };
    decor_vec dvec = { alloc, NULL, 0, 0 };
    int64_t width = 0, eff_w = 0;
    int64_t height = 0;
    uint32_t m_lines = 0, m_tokens = 0;

    if (!build_full_internal(alloc, text_copy, tlen, runs_copy, run_count, &owned_style,
                             &bvec, &lvec, &gvec, &dvec, &width, &height, &eff_w, &m_lines, &m_tokens)) {
        free_vecs(&bvec, &lvec, &gvec, &dvec);
        alloc.free(alloc.ctx, text_copy, (size_t)tcap);
        alloc.free(alloc.ctx, runs_copy, (size_t)run_count * sizeof(astra_para_run));
        if (tabs_copy) alloc.free(alloc.ctx, tabs_copy, (size_t)style->tab_stop_count * sizeof(astra_fixed));
        return false;
    }

    para->alloc = alloc;
    para->text = text_copy;
    para->text_len = tlen;
    para->text_cap = tcap;
    para->runs = runs_copy;
    para->run_count = run_count;
    para->run_cap = run_count;
    para->tab_stops = tabs_copy;
    para->tab_stop_count = style->tab_stop_count;
    para->style = owned_style;
    para->blocks = bvec.data;
    para->block_count = bvec.count;
    para->block_cap = bvec.cap;
    para->lines = lvec.data;
    para->line_count = lvec.count;
    para->line_cap = lvec.cap;
    para->glyphs = gvec.data;
    para->glyph_count = gvec.count;
    para->glyph_cap = gvec.cap;
    para->decors = dvec.data;
    para->decor_count = dvec.count;
    para->decor_cap = dvec.cap;
    para->width = width;
    para->height = height;
    para->effective_max_w = eff_w;
    para->last_measured_lines = m_lines;
    para->last_measured_tokens = m_tokens;
    return true;
}

/* Build spliced runs array after replacing [byte_start, byte_end) with new_len bytes. */
static bool splice_runs(astra_allocator alloc, const astra_para_run *old_runs, uint32_t old_count,
                        uint32_t old_text_len, uint32_t byte_start, uint32_t byte_end,
                        uint32_t new_len, const astra_para_run *new_runs, uint32_t new_run_count,
                        astra_para_run **out_runs, uint32_t *out_count, uint32_t *out_cap,
                        int32_t *out_suffix_run_delta) {
    *out_runs = NULL;
    *out_count = 0;
    *out_cap = 0;
    *out_suffix_run_delta = 0;

    uint32_t inherit_idx = (old_text_len == 0) ? 0
        : find_run_for_byte(old_runs, old_count, byte_start < old_text_len ? byte_start : (old_text_len - 1u));
    astra_para_run inherit_style = old_runs[inherit_idx];

    uint32_t max_runs = old_count + (new_run_count > 0 ? new_run_count : 1u) + 2u;
    astra_para_run *res = (astra_para_run *)alloc.alloc(alloc.ctx, (size_t)max_runs * sizeof(astra_para_run));
    if (!res) return false;
    uint32_t rc = 0;
    int64_t delta = (int64_t)new_len - (int64_t)(byte_end - byte_start);

    /* Prefix runs strictly before byte_start. */
    uint32_t first_suffix_old = old_count;
    for (uint32_t i = 0; i < old_count; ++i) {
        if (old_runs[i].byte_start < byte_start) {
            astra_para_run r = old_runs[i];
            if (r.byte_end > byte_start) r.byte_end = byte_start;
            if (r.byte_end > r.byte_start) res[rc++] = r;
        }
        if (first_suffix_old == old_count && old_runs[i].byte_end > byte_end) {
            first_suffix_old = i;
        }
    }

    /* Inserted runs. */
    if (new_len > 0) {
        if (new_run_count > 0) {
            for (uint32_t i = 0; i < new_run_count; ++i) {
                astra_para_run r = new_runs[i];
                r.byte_start += byte_start;
                r.byte_end += byte_start;
                if (r.byte_end > r.byte_start) res[rc++] = r;
            }
        } else {
            astra_para_run r = inherit_style;
            r.byte_start = byte_start;
            r.byte_end = byte_start + new_len;
            res[rc++] = r;
        }
    }

    uint32_t suffix_new_start = rc;
    /* Suffix runs strictly after byte_end. */
    for (uint32_t i = first_suffix_old; i < old_count; ++i) {
        astra_para_run r = old_runs[i];
        uint32_t s = (r.byte_start < byte_end) ? byte_end : r.byte_start;
        uint32_t e = r.byte_end;
        if (e > s) {
            r.byte_start = (uint32_t)((int64_t)s + delta);
            r.byte_end = (uint32_t)((int64_t)e + delta);
            res[rc++] = r;
        }
    }

    /* Empty document retains 1 zero-length run with inherited style. */
    if (rc == 0) {
        astra_para_run r = inherit_style;
        r.byte_start = 0;
        r.byte_end = 0;
        res[rc++] = r;
    }

    *out_runs = res;
    *out_count = rc;
    *out_cap = max_runs;
    *out_suffix_run_delta = (int32_t)suffix_new_start - (int32_t)first_suffix_old;
    return true;
}

bool astra_paragraph_edit(astra_paragraph *para, uint32_t byte_start, uint32_t byte_end,
                       const char *new_utf8, size_t new_len,
                       const astra_para_run *new_runs, uint32_t new_run_count) {
    if (!para || !para->alloc.alloc || !para->alloc.realloc || !para->alloc.free) return false;
    if (byte_start > byte_end || byte_end > para->text_len) return false;
    if (!new_utf8 && new_len > 0) return false;
    if (new_len > (size_t)(UINT32_MAX - 1u)) return false;
    if (!is_utf8_boundary(para->text, para->text_len, byte_start) ||
        !is_utf8_boundary(para->text, para->text_len, byte_end)) {
        return false;
    }
    uint32_t nlen = (uint32_t)new_len;
    if (new_run_count > 0) {
        if (!validate_runs(new_utf8, nlen, new_runs, new_run_count)) return false;
    } else if (new_runs != NULL) {
        return false;
    }

    uint64_t total64 = (uint64_t)para->text_len - (uint64_t)(byte_end - byte_start) + (uint64_t)nlen;
    if (total64 > (uint64_t)(UINT32_MAX - 1u)) return false;
    uint32_t new_text_len = (uint32_t)total64;
    uint32_t new_text_cap = new_text_len > 0 ? new_text_len : 1u;

    astra_allocator alloc = para->alloc;
    char *ntext = (char *)alloc.alloc(alloc.ctx, (size_t)new_text_cap);
    if (!ntext) return false;
    if (byte_start > 0) copy_bytes(ntext, para->text, byte_start);
    if (nlen > 0) copy_bytes(ntext + byte_start, new_utf8, nlen);
    if (byte_end < para->text_len) {
        copy_bytes(ntext + byte_start + nlen, para->text + byte_end, para->text_len - byte_end);
    }
    if (new_text_len == 0) ntext[0] = '\0';

    astra_para_run *nruns = NULL;
    uint32_t nrun_count = 0, nrun_cap = 0;
    int32_t suffix_run_delta = 0;
    if (!splice_runs(alloc, para->runs, para->run_count, para->text_len,
                     byte_start, byte_end, nlen, new_runs, new_run_count,
                     &nruns, &nrun_count, &nrun_cap, &suffix_run_delta)) {
        alloc.free(alloc.ctx, ntext, (size_t)new_text_cap);
        return false;
    }

    /* Can we use the fast incremental block-splice path?
       Invalidates if default tab width changed (when style.default_tab_width <= 0) or max_lines is binding. */
    astra_fixed old_def_tab = resolve_default_tab(&para->style, &para->runs[0]);
    astra_fixed new_def_tab = resolve_default_tab(&para->style, &nruns[0]);
    bool max_lines_nonbinding = (para->style.max_lines == 0) ||
        (para->line_count < para->style.max_lines &&
         (para->line_count == 0 || !para->lines[para->line_count - 1u].trimmed));
    bool collapse_safe = (para->style.whitespace != ASTRA_PARA_WS_COLLAPSE);
    if (!collapse_safe && byte_start > 0u) {
        collapse_safe = true;
        uint8_t prev_b = (uint8_t)para->text[byte_start - 1u];
        if (prev_b == ' ' || prev_b == '\t' || prev_b == '\n' || prev_b == '\r') collapse_safe = false;
        if (collapse_safe && byte_end < para->text_len) {
            uint8_t next_b = (uint8_t)para->text[byte_end];
            if (next_b == ' ' || next_b == '\t' || next_b == '\n' || next_b == '\r') collapse_safe = false;
        }
        for (uint32_t k = byte_start; k < byte_end && collapse_safe; ++k) {
            uint8_t c = (uint8_t)para->text[k];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') collapse_safe = false;
        }
        for (size_t k = 0; k < nlen && collapse_safe; ++k) {
            uint8_t c = (uint8_t)ntext[byte_start + k];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') collapse_safe = false;
        }
    }
    bool can_incremental =
        collapse_safe &&
        max_lines_nonbinding &&
        (old_def_tab == new_def_tab) &&
        (para->block_count > 0) &&
        (para->style.max_width > 0 || para->style.align == ASTRA_PARA_ALIGN_LEFT) &&
        (new_text_len > 0);

    if (can_incremental) {
        /* Locate affected block range [b0, b1] (inclusive). */
        uint32_t b0 = 0;
        while (b0 + 1u < para->block_count && para->blocks[b0].byte_next <= byte_start) ++b0;
        /* Expand b0 left by 1 if edit starts at block boundary (handles CRLF join/split & separator delete). */
        if (b0 > 0 && byte_start == para->blocks[b0].byte_start) --b0;

        uint32_t b1 = b0;
        while (b1 + 1u < para->block_count && para->blocks[b1].byte_next < byte_end) ++b1;
        /* Expand b1 right by 1 if edit ends on or inside the hard separator of b1. */
        if (b1 + 1u < para->block_count && byte_end >= para->blocks[b1].byte_end) ++b1;

        uint32_t slice_start = para->blocks[b0].byte_start;
        int64_t byte_delta = (int64_t)nlen - (int64_t)(byte_end - byte_start);
        uint32_t slice_end = (uint32_t)((int64_t)para->blocks[b1].byte_next + byte_delta);
        bool is_final_slice = (b1 + 1u == para->block_count);
        int64_t start_y = para->blocks[b0].y_start;

        /* Intra-block soft-wrap splicing: when a single long soft-wrapped paragraph is edited
           without deleting a hard break, start measuring 2 visual lines before the edit so
           lines before it (ASCII space, CJK ideograph, hyphen, or tab breaks) stay untouched
           and tail edits (including inserting a newline) measure < 10 lines. */
        astra_para_wrap eff_wrap_pre = (para->style.whitespace == ASTRA_PARA_WS_PRESERVE_NOWRAP)
            ? ASTRA_PARA_NO_WRAP : para->style.wrap;
        bool intra_splice = false;
        uint32_t splice_li = para->blocks[b0].line_start;
        if (b0 == b1 && eff_wrap_pre == ASTRA_PARA_WRAP && para->blocks[b0].line_count > 3u &&
            byte_start > para->blocks[b0].byte_start) {
            bool del_hard = false;
            for (uint32_t k = byte_start; k < byte_end && !del_hard; ++k) {
                uint8_t c = (uint8_t)para->text[k];
                if (c == '\n' || c == '\r' || (c == 0xE2u && k + 2u < byte_end && (uint8_t)para->text[k + 1u] == 0x80u &&
                    ((uint8_t)para->text[k + 2u] == 0xA8u || (uint8_t)para->text[k + 2u] == 0xA9u))) del_hard = true;
            }
            if (!del_hard) {
                uint32_t bl0 = para->blocks[b0].line_start;
                uint32_t bl_end = bl0 + para->blocks[b0].line_count;
                uint32_t lo = bl0, hi = bl_end - 1u;
                while (lo < hi) {
                    uint32_t mid = lo + (hi - lo + 1u) / 2u;
                    if (para->lines[mid].byte_start <= byte_start) lo = mid;
                    else hi = mid - 1u;
                }
                uint32_t cand = (lo >= bl0 + 2u) ? (lo - 2u) : bl0;
                if (cand > bl0) {
                    uint32_t sp_byte = para->lines[cand].byte_start;
                    if (sp_byte > para->blocks[b0].byte_start && sp_byte < byte_start) {
                        intra_splice = true;
                        splice_li = cand;
                        slice_start = sp_byte;
                        start_y = para->lines[cand].y;
                    }
                }
            }
        }

        block_vec mid_b = { alloc, NULL, 0, 0 };
        line_vec mid_l = { alloc, NULL, 0, 0 };
        glyph_vec mid_g = { alloc, NULL, 0, 0 };
        decor_vec mid_d = { alloc, NULL, 0, 0 };
        uint32_t m_lines = 0, m_tokens = 0;

        if (!layout_slice(alloc, ntext, new_text_len, slice_start, slice_end, is_final_slice,
                          nruns, nrun_count, &para->style, para->effective_max_w,
                          start_y, 0, &mid_b, &mid_l, &mid_g, &m_lines, &m_tokens)) {
            free_vecs(&mid_b, &mid_l, &mid_g, &mid_d);
            alloc.free(alloc.ctx, ntext, (size_t)new_text_cap);
            alloc.free(alloc.ctx, nruns, (size_t)nrun_cap * sizeof(astra_para_run));
            return false;
        }

        /* Check if WrapWholeWords global effective width changed. */
        bool need_full = false;
        astra_para_wrap eff_wrap = (para->style.whitespace == ASTRA_PARA_WS_PRESERVE_NOWRAP)
            ? ASTRA_PARA_NO_WRAP : para->style.wrap;
        if (eff_wrap == ASTRA_PARA_WRAP_WHOLE_WORDS && para->style.max_width > 0) {
            int64_t old_mid_max = 0;
            for (uint32_t bi = b0; bi <= b1; ++bi) {
                if (para->blocks[bi].widest_token_w > old_mid_max) old_mid_max = para->blocks[bi].widest_token_w;
            }
            int64_t new_mid_max = 0;
            for (uint32_t bi = 0; bi < mid_b.count; ++bi) {
                if (mid_b.data[bi].widest_token_w > new_mid_max) new_mid_max = mid_b.data[bi].widest_token_w;
            }
            if (new_mid_max > para->effective_max_w) {
                need_full = true;
            } else if (old_mid_max >= para->effective_max_w && new_mid_max < para->effective_max_w) {
                int64_t global_max = (int64_t)para->style.max_width;
                if (new_mid_max > global_max) global_max = new_mid_max;
                for (uint32_t bi = 0; bi < b0; ++bi) {
                    if (para->blocks[bi].widest_token_w > global_max) global_max = para->blocks[bi].widest_token_w;
                }
                for (uint32_t bi = b1 + 1u; bi < para->block_count; ++bi) {
                    if (para->blocks[bi].widest_token_w > global_max) global_max = para->blocks[bi].widest_token_w;
                }
                if (global_max != para->effective_max_w) need_full = true;
            }
        }

        /* If a nonbinding max_lines would now become binding after the edit, fall back to full rebuild. */
        if (!need_full && para->style.max_lines > 0) {
            uint32_t old_mid_lstart_chk = intra_splice ? splice_li : para->blocks[b0].line_start;
            uint32_t old_suff_lstart_chk = (b1 + 1u < para->block_count) ? para->blocks[b1 + 1u].line_start : para->line_count;
            uint32_t new_tot_lines = old_mid_lstart_chk + mid_l.count + (para->line_count - old_suff_lstart_chk);
            if (new_tot_lines >= para->style.max_lines) need_full = true;
        }
        if (!need_full && intra_splice && mid_b.count == 0u) need_full = true;

        if (!need_full) {
            /* Align and emit decorations for mid lines, caching post-alignment block max_line_width. */
            int64_t align_w = para->effective_max_w;
            uint32_t pref_lines = intra_splice ? splice_li : para->blocks[b0].line_start;
            for (uint32_t bi = 0; bi < mid_b.count; ++bi) {
                astra_para_block *blk = &mid_b.data[bi];
                blk->decor_start = mid_d.count;
                int64_t blk_aligned_max_w = 0;
                for (uint32_t li = blk->line_start; li < blk->line_start + blk->line_count; ++li) {
                    astra_para_line *ln = &mid_l.data[li];
                    align_line(ln, mid_g.data, ntext, new_text_len, &para->style, align_w);
                    if (ln->width > blk_aligned_max_w) blk_aligned_max_w = ln->width;
                    ln->decor_start = mid_d.count;
                    if (!emit_line_decors(&mid_d, ln, pref_lines + li, mid_g.data, nruns)) {
                        free_vecs(&mid_b, &mid_l, &mid_g, &mid_d);
                        alloc.free(alloc.ctx, ntext, (size_t)new_text_cap);
                        alloc.free(alloc.ctx, nruns, (size_t)nrun_cap * sizeof(astra_para_run));
                        return false;
                    }
                    ln->decor_count = mid_d.count - ln->decor_start;
                }
                blk->max_line_width = blk_aligned_max_w;
                blk->decor_count = mid_d.count - blk->decor_start;
            }

            /* Assemble combined arrays atomically. */
            uint32_t pref_blocks = b0;
            uint32_t suff_blocks = para->block_count - (b1 + 1u);
            uint32_t tot_blocks = pref_blocks + mid_b.count + suff_blocks;

            uint32_t old_mid_lstart = intra_splice ? splice_li : para->blocks[b0].line_start;
            uint32_t old_suff_lstart = (b1 + 1u < para->block_count) ? para->blocks[b1 + 1u].line_start : para->line_count;
            uint32_t suff_lines = para->line_count - old_suff_lstart;
            uint32_t tot_lines = old_mid_lstart + mid_l.count + suff_lines;

            uint32_t old_mid_gstart = intra_splice ? para->lines[splice_li].glyph_start : para->blocks[b0].glyph_start;
            uint32_t old_suff_gstart = (b1 + 1u < para->block_count) ? para->blocks[b1 + 1u].glyph_start : para->glyph_count;
            uint32_t suff_glyphs = para->glyph_count - old_suff_gstart;
            uint32_t tot_glyphs = old_mid_gstart + mid_g.count + suff_glyphs;

            uint32_t old_mid_dstart = intra_splice ? para->lines[splice_li].decor_start : para->blocks[b0].decor_start;
            uint32_t old_suff_dstart = (b1 + 1u < para->block_count) ? para->blocks[b1 + 1u].decor_start : para->decor_count;
            uint32_t suff_decors = para->decor_count - old_suff_dstart;
            uint32_t tot_decors = old_mid_dstart + mid_d.count + suff_decors;

            astra_para_block *nb = tot_blocks ? (astra_para_block *)alloc.alloc(alloc.ctx, (size_t)tot_blocks * sizeof(astra_para_block)) : NULL;
            astra_para_line *nl = tot_lines ? (astra_para_line *)alloc.alloc(alloc.ctx, (size_t)tot_lines * sizeof(astra_para_line)) : NULL;
            astra_para_glyph *ng = tot_glyphs ? (astra_para_glyph *)alloc.alloc(alloc.ctx, (size_t)tot_glyphs * sizeof(astra_para_glyph)) : NULL;
            astra_para_decor_rect *nd = tot_decors ? (astra_para_decor_rect *)alloc.alloc(alloc.ctx, (size_t)tot_decors * sizeof(astra_para_decor_rect)) : NULL;

            if ((tot_blocks && !nb) || (tot_lines && !nl) || (tot_glyphs && !ng) || (tot_decors && !nd)) {
                if (nb) alloc.free(alloc.ctx, nb, (size_t)tot_blocks * sizeof(astra_para_block));
                if (nl) alloc.free(alloc.ctx, nl, (size_t)tot_lines * sizeof(astra_para_line));
                if (ng) alloc.free(alloc.ctx, ng, (size_t)tot_glyphs * sizeof(astra_para_glyph));
                if (nd) alloc.free(alloc.ctx, nd, (size_t)tot_decors * sizeof(astra_para_decor_rect));
                free_vecs(&mid_b, &mid_l, &mid_g, &mid_d);
                alloc.free(alloc.ctx, ntext, (size_t)new_text_cap);
                alloc.free(alloc.ctx, nruns, (size_t)nrun_cap * sizeof(astra_para_run));
                return false;
            }

            /* Prefix copies (unchanged). */
            if (pref_blocks > 0) copy_bytes(nb, para->blocks, (size_t)pref_blocks * sizeof(astra_para_block));
            if (old_mid_lstart > 0) copy_bytes(nl, para->lines, (size_t)old_mid_lstart * sizeof(astra_para_line));
            if (old_mid_gstart > 0) copy_bytes(ng, para->glyphs, (size_t)old_mid_gstart * sizeof(astra_para_glyph));
            if (old_mid_dstart > 0) copy_bytes(nd, para->decors, (size_t)old_mid_dstart * sizeof(astra_para_decor_rect));

            /* Middle copies with shifted array indices. */
            int64_t mid_end_y = start_y;
            for (uint32_t i = 0; i < mid_b.count; ++i) {
                astra_para_block b = mid_b.data[i];
                if (intra_splice && i == 0) {
                    const astra_para_block *ob = &para->blocks[b0];
                    b.byte_start = ob->byte_start;
                    b.line_start = ob->line_start;
                    b.line_count = (splice_li - ob->line_start) + b.line_count;
                    b.glyph_start = ob->glyph_start;
                    b.glyph_count = (old_mid_gstart - ob->glyph_start) + b.glyph_count;
                    b.decor_start = ob->decor_start;
                    b.decor_count = (old_mid_dstart - ob->decor_start) + b.decor_count;
                    b.y_start = ob->y_start;
                    b.height = (mid_b.data[0].y_start + mid_b.data[0].height) - ob->y_start;
                    int64_t mw_b = b.max_line_width;
                    for (uint32_t kli = ob->line_start; kli < splice_li; ++kli) {
                        if (para->lines[kli].width > mw_b) mw_b = para->lines[kli].width;
                    }
                    b.max_line_width = mw_b;
                } else {
                    b.line_start += old_mid_lstart;
                    b.glyph_start += old_mid_gstart;
                    b.decor_start += old_mid_dstart;
                }
                nb[pref_blocks + i] = b;
                mid_end_y = b.y_start + b.height;
            }
            for (uint32_t i = 0; i < mid_l.count; ++i) {
                astra_para_line ln = mid_l.data[i];
                ln.glyph_start += old_mid_gstart;
                ln.decor_start += old_mid_dstart;
                nl[old_mid_lstart + i] = ln;
            }
            if (mid_g.count > 0) copy_bytes(ng + old_mid_gstart, mid_g.data, (size_t)mid_g.count * sizeof(astra_para_glyph));
            if (mid_d.count > 0) copy_bytes(nd + old_mid_dstart, mid_d.data, (size_t)mid_d.count * sizeof(astra_para_decor_rect));

            /* Suffix copies with shifted byte offsets, Y coordinates, and indices. */
            int64_t old_mid_end_y = para->blocks[b1].y_start + para->blocks[b1].height;
            int64_t y_delta = mid_end_y - old_mid_end_y;
            int32_t l_delta = (int32_t)(old_mid_lstart + mid_l.count) - (int32_t)old_suff_lstart;
            int32_t g_delta = (int32_t)(old_mid_gstart + mid_g.count) - (int32_t)old_suff_gstart;
            int32_t d_delta = (int32_t)(old_mid_dstart + mid_d.count) - (int32_t)old_suff_dstart;

            for (uint32_t i = 0; i < suff_blocks; ++i) {
                astra_para_block b = para->blocks[b1 + 1u + i];
                b.byte_start = (uint32_t)((int64_t)b.byte_start + byte_delta);
                b.byte_end = (uint32_t)((int64_t)b.byte_end + byte_delta);
                b.byte_next = (uint32_t)((int64_t)b.byte_next + byte_delta);
                b.line_start = (uint32_t)((int32_t)b.line_start + l_delta);
                b.glyph_start = (uint32_t)((int32_t)b.glyph_start + g_delta);
                b.decor_start = (uint32_t)((int32_t)b.decor_start + d_delta);
                b.y_start += y_delta;
                nb[pref_blocks + mid_b.count + i] = b;
            }
            for (uint32_t i = 0; i < suff_lines; ++i) {
                astra_para_line ln = para->lines[old_suff_lstart + i];
                ln.byte_start = (uint32_t)((int64_t)ln.byte_start + byte_delta);
                ln.byte_end = (uint32_t)((int64_t)ln.byte_end + byte_delta);
                ln.glyph_start = (uint32_t)((int32_t)ln.glyph_start + g_delta);
                ln.decor_start = (uint32_t)((int32_t)ln.decor_start + d_delta);
                ln.y += y_delta;
                nl[old_mid_lstart + mid_l.count + i] = ln;
            }
            for (uint32_t i = 0; i < suff_glyphs; ++i) {
                astra_para_glyph g = para->glyphs[old_suff_gstart + i];
                g.byte_offset = (uint32_t)((int64_t)g.byte_offset + byte_delta);
                g.run_index = (uint32_t)((int32_t)g.run_index + suffix_run_delta);
                g.y += y_delta;
                ng[old_mid_gstart + mid_g.count + i] = g;
            }
            for (uint32_t i = 0; i < suff_decors; ++i) {
                astra_para_decor_rect d = para->decors[old_suff_dstart + i];
                d.y += y_delta;
                d.line_index = (uint32_t)((int32_t)d.line_index + l_delta);
                d.run_index = (uint32_t)((int32_t)d.run_index + suffix_run_delta);
                nd[old_mid_dstart + mid_d.count + i] = d;
            }

            int64_t max_w = 0;
            for (uint32_t i = 0; i < tot_blocks; ++i) {
                if (nb[i].max_line_width > max_w) max_w = nb[i].max_line_width;
            }
            int64_t new_h = (tot_blocks > 0) ? (nb[tot_blocks - 1u].y_start + nb[tot_blocks - 1u].height) : 0;

            /* Free old buffers and commit atomically. */
            free_vecs(&mid_b, &mid_l, &mid_g, &mid_d);
            alloc.free(alloc.ctx, para->text, (size_t)para->text_cap);
            alloc.free(alloc.ctx, para->runs, (size_t)para->run_cap * sizeof(astra_para_run));
            if (para->blocks) alloc.free(alloc.ctx, para->blocks, (size_t)para->block_cap * sizeof(astra_para_block));
            if (para->lines) alloc.free(alloc.ctx, para->lines, (size_t)para->line_cap * sizeof(astra_para_line));
            if (para->glyphs) alloc.free(alloc.ctx, para->glyphs, (size_t)para->glyph_cap * sizeof(astra_para_glyph));
            if (para->decors) alloc.free(alloc.ctx, para->decors, (size_t)para->decor_cap * sizeof(astra_para_decor_rect));

            para->text = ntext;
            para->text_len = new_text_len;
            para->text_cap = new_text_cap;
            para->runs = nruns;
            para->run_count = nrun_count;
            para->run_cap = nrun_cap;
            para->blocks = nb;
            para->block_count = tot_blocks;
            para->block_cap = tot_blocks;
            para->lines = nl;
            para->line_count = tot_lines;
            para->line_cap = tot_lines;
            para->glyphs = ng;
            para->glyph_count = tot_glyphs;
            para->glyph_cap = tot_glyphs;
            para->decors = nd;
            para->decor_count = tot_decors;
            para->decor_cap = tot_decors;
            para->width = max_w;
            para->height = new_h;
            para->last_measured_lines = m_lines;
            para->last_measured_tokens = m_tokens;
            return true;
        }
        free_vecs(&mid_b, &mid_l, &mid_g, &mid_d);
    }

    /* Full rebuild fallback (Collapse whitespace, max_lines, empty doc, or WrapWholeWords effective_max_w changed). */
    block_vec bvec = { alloc, NULL, 0, 0 };
    line_vec lvec = { alloc, NULL, 0, 0 };
    glyph_vec gvec = { alloc, NULL, 0, 0 };
    decor_vec dvec = { alloc, NULL, 0, 0 };
    int64_t width = 0, eff_w = 0;
    int64_t height = 0;
    uint32_t m_lines = 0, m_tokens = 0;

    if (!build_full_internal(alloc, ntext, new_text_len, nruns, nrun_count, &para->style,
                             &bvec, &lvec, &gvec, &dvec, &width, &height, &eff_w, &m_lines, &m_tokens)) {
        free_vecs(&bvec, &lvec, &gvec, &dvec);
        alloc.free(alloc.ctx, ntext, (size_t)new_text_cap);
        alloc.free(alloc.ctx, nruns, (size_t)nrun_cap * sizeof(astra_para_run));
        return false;
    }

    alloc.free(alloc.ctx, para->text, (size_t)para->text_cap);
    alloc.free(alloc.ctx, para->runs, (size_t)para->run_cap * sizeof(astra_para_run));
    if (para->blocks) alloc.free(alloc.ctx, para->blocks, (size_t)para->block_cap * sizeof(astra_para_block));
    if (para->lines) alloc.free(alloc.ctx, para->lines, (size_t)para->line_cap * sizeof(astra_para_line));
    if (para->glyphs) alloc.free(alloc.ctx, para->glyphs, (size_t)para->glyph_cap * sizeof(astra_para_glyph));
    if (para->decors) alloc.free(alloc.ctx, para->decors, (size_t)para->decor_cap * sizeof(astra_para_decor_rect));

    para->text = ntext;
    para->text_len = new_text_len;
    para->text_cap = new_text_cap;
    para->runs = nruns;
    para->run_count = nrun_count;
    para->run_cap = nrun_cap;
    para->blocks = bvec.data;
    para->block_count = bvec.count;
    para->block_cap = bvec.cap;
    para->lines = lvec.data;
    para->line_count = lvec.count;
    para->line_cap = lvec.cap;
    para->glyphs = gvec.data;
    para->glyph_count = gvec.count;
    para->glyph_cap = gvec.cap;
    para->decors = dvec.data;
    para->decor_count = dvec.count;
    para->decor_cap = dvec.cap;
    para->width = width;
    para->height = height;
    para->effective_max_w = eff_w;
    para->last_measured_lines = m_lines;
    para->last_measured_tokens = m_tokens;
    return true;
}

void astra_paragraph_destroy(astra_paragraph *para) {
    if (!para) return;
    if (para->alloc.free) {
        if (para->text) para->alloc.free(para->alloc.ctx, para->text, (size_t)para->text_cap);
        if (para->runs) para->alloc.free(para->alloc.ctx, para->runs, (size_t)para->run_cap * sizeof(astra_para_run));
        if (para->tab_stops) para->alloc.free(para->alloc.ctx, para->tab_stops, (size_t)para->tab_stop_count * sizeof(astra_fixed));
        if (para->blocks) para->alloc.free(para->alloc.ctx, para->blocks, (size_t)para->block_cap * sizeof(astra_para_block));
        if (para->lines) para->alloc.free(para->alloc.ctx, para->lines, (size_t)para->line_cap * sizeof(astra_para_line));
        if (para->glyphs) para->alloc.free(para->alloc.ctx, para->glyphs, (size_t)para->glyph_cap * sizeof(astra_para_glyph));
        if (para->decors) para->alloc.free(para->alloc.ctx, para->decors, (size_t)para->decor_cap * sizeof(astra_para_decor_rect));
    }
    zero_bytes(para, sizeof(*para));
}

bool astra_paragraph_measure(astra_allocator alloc, const char *utf8, size_t utf8_len,
                          const astra_para_run *runs, uint32_t run_count,
                          const astra_para_style *style,
                          int64_t *out_width, int64_t *out_height) {
    astra_paragraph tmp;
    if (!astra_paragraph_build(&tmp, alloc, utf8, utf8_len, runs, run_count, style)) return false;
    if (out_width) *out_width = tmp.width;
    if (out_height) *out_height = tmp.height;
    astra_paragraph_destroy(&tmp);
    return true;
}

static bool rect_in_fx_range(int64_t x, int64_t y, int64_t w, astra_fixed h) {
    int64_t lim = (int64_t)30000 * (int64_t)ASTRA_ONE;
    if (x > lim || x + w < -lim) return false;
    if (y > lim || y + (int64_t)h < -lim) return false;
    return true;
}

/* Clip a wide 48.16 decoration rect horizontally to a safe 16.16-representable span
   (width <= 30,000 px, or clamped to [0, surf_w_fx] on identity transforms) so scrolled wide
   highlights and underlines never overflow astra_fixed width. */
static bool clip_decor_to_fx(int64_t x, int64_t y, int64_t w, astra_fixed h,
                             bool identity_xf, int64_t surf_w_fx,
                             astra_fixed *ox, astra_fixed *oy, astra_fixed *ow) {
    int64_t lim = (int64_t)15000 * (int64_t)ASTRA_ONE;
    if (y > (int64_t)30000 * ASTRA_ONE || y + (int64_t)h < -(int64_t)30000 * ASTRA_ONE) return false;
    int64_t lo = identity_xf ? 0 : -lim;
    int64_t hi = identity_xf ? (surf_w_fx < lim ? surf_w_fx : lim) : lim;
    int64_t x0 = x < lo ? lo : x;
    int64_t x1 = (x + w) > hi ? hi : (x + w);
    if (x1 <= x0) return false;
    *ox = (astra_fixed)x0;
    *oy = (astra_fixed)y;
    *ow = (astra_fixed)(x1 - x0);
    return true;
}

bool astra_paragraph_draw(astra_surface *surface, astra_allocator alloc,
                       const astra_paragraph *para, int64_t origin_x, int64_t origin_y) {
    if (!surface || !para) return false;
    int64_t surf_w_fx = (int64_t)surface->width * (int64_t)ASTRA_ONE;
    int64_t surf_h_fx = (int64_t)surface->height * (int64_t)ASTRA_ONE;
    bool identity_xf = (surface->transform == NULL);

    for (uint32_t li = 0; li < para->line_count; ++li) {
        const astra_para_line *ln = &para->lines[li];
        int64_t ly = ln->y + origin_y;
        int64_t lbot = ly + (int64_t)ln->height;
        int64_t vmargin = (int64_t)ln->height * 2;
        if (identity_xf && (lbot + vmargin <= 0 || ly - vmargin >= surf_h_fx)) continue;

        /* Pass 1: highlight rectangles behind glyphs. */
        for (uint32_t di = 0; di < ln->decor_count; ++di) {
            const astra_para_decor_rect *d = &para->decors[ln->decor_start + di];
            if (d->kind != ASTRA_PARA_DECOR_HIGHLIGHT) continue;
            astra_fixed rx = 0, ry = 0, rw = 0;
            if (!clip_decor_to_fx(d->x + origin_x, d->y + origin_y, d->width, d->height, identity_xf, surf_w_fx, &rx, &ry, &rw)) continue;
            astra_fill_argb(surface, (astra_rect){ rx, ry, sat_add_fx(rx, rw), sat_add_fx(ry, d->height) }, (astra_radii){ 0, 0, 0, 0 }, d->color);
        }

        /* Pass 2: glyphs (with generous horizontal overhang margin so italic/overhanging ink is never clipped). */
        for (uint32_t gi = 0; gi < ln->glyph_count; ++gi) {
            const astra_para_glyph *g = &para->glyphs[ln->glyph_start + gi];
            const astra_para_run *r = &para->runs[g->run_index];
            int64_t gx = g->x + origin_x;
            int64_t gy = g->y + origin_y;
            int64_t hmargin = (int64_t)r->font_size * 2;
            if (identity_xf && (gx + (int64_t)g->advance + hmargin <= 0 || gx - hmargin >= surf_w_fx)) continue;
            if (!rect_in_fx_range(gx, gy, (int64_t)g->advance, r->font_size)) continue;
            if (!astra_font_draw_glyph(surface, alloc, r->font, g->glyph_id,
                                    (astra_fixed)gx, (astra_fixed)gy, r->font_size, r->color)) {
                return false;
            }
        }

        /* Pass 3: underline and strikethrough on top of glyphs.
           Snap sub-pixel stroke thickness up to 1 px when painting so thin font metrics
           (e.g. 50/2048 em at 16-20 px) never vanish between pixel centers. */
        for (uint32_t di = 0; di < ln->decor_count; ++di) {
            const astra_para_decor_rect *d = &para->decors[ln->decor_start + di];
            if (d->kind == ASTRA_PARA_DECOR_HIGHLIGHT) continue;
            astra_fixed paint_h = (d->height < ASTRA_ONE) ? ASTRA_ONE : d->height;
            astra_fixed rx = 0, ry = 0, rw = 0;
            if (!clip_decor_to_fx(d->x + origin_x, d->y + origin_y, d->width, paint_h, identity_xf, surf_w_fx, &rx, &ry, &rw)) continue;
            astra_fill_argb(surface, (astra_rect){ rx, ry, sat_add_fx(rx, rw), sat_add_fx(ry, paint_h) }, (astra_radii){ 0, 0, 0, 0 }, d->color);
        }
    }
    return true;
}

void astra_paragraph_apply_text_scale(const astra_para_run *base_runs, astra_para_run *out_runs, uint32_t run_count,
                                   const astra_para_style *base_style, astra_para_style *out_style,
                                   uint32_t text_scale_percent) {
    if (base_runs && out_runs) {
        for (uint32_t i = 0; i < run_count; ++i) {
            out_runs[i] = base_runs[i];
            out_runs[i].font_size = astra_scale_text_size(base_runs[i].font_size, text_scale_percent);
        }
    }
    if (base_style && out_style) {
        *out_style = *base_style;
        if (base_style->line_height > 0) {
            out_style->line_height = astra_scale_text_size(base_style->line_height, text_scale_percent);
        }
    }
}
