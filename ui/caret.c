/* Astra UI: caret geometry, hit testing, keyboard navigation, selection rectangles, and host-rate blinking. Portable. */
#include "caret.h"

/* Clamp 48.16 integer to 16.16 astra_fixed range after viewport clipping. */
static astra_fixed caret_clamp_fx(int64_t v) {
    if (v > (int64_t)INT32_MAX) return INT32_MAX;
    if (v < (int64_t)INT32_MIN) return INT32_MIN;
    return (astra_fixed)v;
}

/* Binary search for the astra_para_block owning byte_offset (inclusive of its trailing separator). */
static uint32_t find_block_for_offset(const astra_paragraph *para, uint32_t byte_offset) {
    if (!para || para->block_count == 0u) return 0u;
    uint32_t lo = 0u;
    uint32_t hi = para->block_count;
    while (lo + 1u < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (para->blocks[mid].byte_start <= byte_offset) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}

/* Return a positive newline-stub width (48.16) for selected empty or hard-break-terminated lines. */
/* Return the visual end byte, non-ellipsis end X, painted right edge (including ellipsis), and non-ellipsis count. */
static void line_visible_end(const astra_paragraph *para, const astra_para_line *ln,
                             uint32_t *out_byte_end, int64_t *out_x_end,
                             int64_t *out_painted_end, uint32_t *out_vis_glyphs) {
    uint32_t vg = 0u;
    int64_t x_end = ln->x;
    int64_t painted_end = ln->x + ln->full_width;
    uint32_t b_end = ln->byte_start;
    bool hit_ellipsis = false;
    for (uint32_t i = 0u; i < ln->glyph_count; ++i) {
        const astra_para_glyph *g = &para->glyphs[ln->glyph_start + i];
        int64_t gx1 = g->x + (int64_t)g->advance;
        if (gx1 > painted_end) painted_end = gx1;
        if (g->is_ellipsis || g->byte_len == 0u) {
            hit_ellipsis = true;
            continue;
        }
        if (!hit_ellipsis) {
            ++vg;
            x_end = gx1;
            uint32_t ge = g->byte_offset + g->byte_len;
            if (ge > b_end) b_end = ge;
        }
    }
    if (!ln->trimmed) {
        b_end = ln->byte_end;
        if (vg == 0u) x_end = ln->x + ln->full_width;
    }
    if (out_byte_end) *out_byte_end = b_end;
    if (out_x_end) *out_x_end = x_end;
    if (out_painted_end) *out_painted_end = painted_end;
    if (out_vis_glyphs) *out_vis_glyphs = vg;
}

/* Single-pass O(N) grapheme boundary cursor over para->text[start..end) using astra_breaks_stream. */
typedef struct line_grapheme_cursor {
    astra_breaks_stream st;
    const char *text;
    uint32_t pos;
    uint32_t end;
    uint32_t next_break;
    bool eof;
} line_grapheme_cursor;

static uint32_t utf8_step_len(const char *s, uint32_t pos, uint32_t end) {
    if (pos >= end) return 0u;
    uint8_t c = (uint8_t)s[pos];
    uint32_t n = 1u;
    if ((c & 0xE0u) == 0xC0u) n = 2u;
    else if ((c & 0xF0u) == 0xE0u) n = 3u;
    else if ((c & 0xF8u) == 0xF0u) n = 4u;
    if (pos + n > end) n = end - pos;
    return n;
}

static void lgc_advance_to_next_break(line_grapheme_cursor *c) {
    while (!c->eof) {
        uint8_t b = 0u;
        size_t consumed = 0u, written = 0u;
        bool more = false;
        uint32_t scalar_start = c->pos;
        uint32_t step = utf8_step_len(c->text, c->pos, c->end);
        bool is_end = (step == 0u);
        if (!astra_breaks_stream_feed(&c->st, c->text + c->pos, (size_t)step, is_end, &b, 1u,
                                   &consumed, &written, &more)) {
            c->next_break = c->end;
            c->eof = true;
            return;
        }
        c->pos += (uint32_t)consumed;
        if (written > 0u && b != ASTRA_BREAK_NONE && scalar_start > c->next_break) {
            c->next_break = scalar_start;
            if (is_end && !more) c->eof = true;
            return;
        }
        if (is_end && !more) {
            c->next_break = c->end;
            c->eof = true;
            return;
        }
    }
    c->next_break = c->end;
}

static void lgc_init(line_grapheme_cursor *c, const char *text, uint32_t start, uint32_t end) {
    astra_breaks_stream_init(&c->st, ASTRA_BREAK_KIND_GRAPHEME, ASTRA_BREAK_WINUI_NONE);
    c->text = text;
    c->pos = start;
    c->end = end;
    c->next_break = start;
    c->eof = (text == NULL || start >= end);
}

/* Advance cursor until next_break > byte_offset (O(1) amortized across a forward line scan). */
static uint32_t lgc_cluster_end(line_grapheme_cursor *c, uint32_t byte_offset, uint32_t fallback_end) {
    if (!c->text || byte_offset >= c->end) return fallback_end;
    while (c->next_break <= byte_offset && !c->eof) {
        lgc_advance_to_next_break(c);
    }
    return (c->next_break > byte_offset) ? c->next_break : fallback_end;
}

/* Compute the 48.16 horizontal X for byte_offset on a specific laid-out line ln in O(line_glyphs) time. */
static int64_t x_for_offset_on_line(const astra_paragraph *para, uint32_t line_idx, uint32_t byte_offset) {
    const astra_para_line *ln = &para->lines[line_idx];
    uint32_t vis_b_end = ln->byte_start;
    int64_t vis_x_end = ln->x;
    uint32_t vg = 0u;
    line_visible_end(para, ln, &vis_b_end, &vis_x_end, NULL, &vg);

    if (vg == 0u) return ln->x;
    if (byte_offset <= para->glyphs[ln->glyph_start].byte_offset) return para->glyphs[ln->glyph_start].x;
    if (byte_offset >= vis_b_end) return vis_x_end;

    line_grapheme_cursor lgc;
    uint32_t scan_start = para->glyphs[ln->glyph_start].byte_offset;
    uint32_t scan_end = (vis_b_end <= para->text_len) ? vis_b_end : para->text_len;
    lgc_init(&lgc, para->text, scan_start, scan_end);

    uint32_t i = 0u;
    while (i < vg) {
        const astra_para_glyph *g0 = &para->glyphs[ln->glyph_start + i];
        uint32_t cl_start = g0->byte_offset;
        uint32_t cl_end = lgc_cluster_end(&lgc, cl_start, cl_start + g0->byte_len);
        if (cl_end <= cl_start) cl_end = cl_start + g0->byte_len;

        int64_t cl_x0 = g0->x;
        int64_t cl_x1 = g0->x + (int64_t)g0->advance;
        uint32_t j = i + 1u;
        while (j < vg) {
            const astra_para_glyph *gj = &para->glyphs[ln->glyph_start + j];
            if (gj->byte_offset >= cl_end) break;
            int64_t end_x = gj->x + (int64_t)gj->advance;
            if (end_x > cl_x1) cl_x1 = end_x;
            if (gj->byte_offset + gj->byte_len > cl_end) {
                cl_end = gj->byte_offset + gj->byte_len;
            }
            ++j;
        }

        if (byte_offset <= cl_start) return cl_x0;
        if (byte_offset < cl_end) return cl_x0;
        if (byte_offset == cl_end) return cl_x1;
        if (j < vg && byte_offset < para->glyphs[ln->glyph_start + j].byte_offset) {
            return cl_x1;
        }
        i = j;
    }
    return vis_x_end;
}

/* Resolve which laid-out visual line owns pos (honoring TRAILING vs LEADING at soft-wrap boundaries). */
static uint32_t find_line_for_pos(const astra_paragraph *para, astra_caret_pos pos) {
    uint32_t off = pos.byte_offset;
    uint32_t lc = para->line_count;
    if (lc <= 1u) return 0u;

    for (uint32_t i = 0u; i < lc; ++i) {
        const astra_para_line *ln = &para->lines[i];
        if (off < ln->byte_start) {
            return (i > 0u) ? (i - 1u) : 0u;
        }
        if (off < ln->byte_end) {
            return i;
        }
        if (off == ln->byte_end) {
            if (i + 1u < lc && !ln->hard_break_after && para->lines[i + 1u].byte_start == off) {
                return (pos.affinity == ASTRA_CARET_TRAILING) ? i : (i + 1u);
            }
            return i;
        }
        if (i + 1u < lc && off < para->lines[i + 1u].byte_start) {
            return i;
        }
    }
    return lc - 1u;
}

/* Clip a 48.16 rectangle against the surface viewport (identity transform only) and fill it if non-empty. */
static bool fill_clipped_rect(astra_surface *surface, int64_t x0, int64_t y0, int64_t x1, int64_t y1, uint32_t argb) {
    if (!surface) return false;
    if (surface->transform == NULL) {
        int64_t vw = (int64_t)surface->width * (int64_t)ASTRA_ONE;
        int64_t vh = (int64_t)surface->height * (int64_t)ASTRA_ONE;
        if (x1 <= 0 || y1 <= 0 || x0 >= vw || y0 >= vh) return true;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > vw) x1 = vw;
        if (y1 > vh) y1 = vh;
    }
    if (x1 <= x0 || y1 <= y0) return true;
    astra_rect r;
    r.left = caret_clamp_fx(x0);
    r.top = caret_clamp_fx(y0);
    r.right = caret_clamp_fx(x1);
    r.bottom = caret_clamp_fx(y1);
    astra_radii zero_radii = { 0 };
    astra_fill_argb(surface, r, zero_radii, argb);
    return true;
}

/* Shared per-line selection rectangle computation used by both astra_caret_selection_rects and astra_caret_draw_selection. */
static bool line_selection_rect(const astra_paragraph *para, uint32_t li, uint32_t a, uint32_t b,
                                astra_caret_sel_rect *out) {
    const astra_para_line *ln = &para->lines[li];
    uint32_t lc = para->line_count;
    uint32_t span_end = (li + 1u < lc && ln->hard_break_after)
        ? para->lines[li + 1u].byte_start
        : ln->byte_end;
    bool text_overlap = (a < ln->byte_end && b > ln->byte_start);
    bool hard_break_selected = (span_end > ln->byte_end && a <= ln->byte_end && b >= span_end);
    if (!text_overlap && !hard_break_selected) return false;

    uint32_t s0 = (a > ln->byte_start) ? a : ln->byte_start;
    uint32_t s1 = (b < ln->byte_end) ? b : ln->byte_end;
    int64_t x0 = x_for_offset_on_line(para, li, s0);
    int64_t x1 = x_for_offset_on_line(para, li, s1);
    /* Match WinUI 3 RichTextBlock: non-empty lines highlight only their text/spaces;
       empty selected lines paint a 1 DIP highlight stub. */
    if (hard_break_selected && x1 == x0) {
        x1 += (int64_t)ASTRA_ONE;
    }
    if (x1 <= x0) return false;

    out->x = x0;
    out->y = ln->y;
    out->width = x1 - x0;
    out->height = ln->height;
    out->line_index = li;
    return true;
}

astra_caret_pos astra_caret_normalize_pos(const astra_paragraph *para, astra_caret_pos pos) {
    astra_caret_pos out = pos;
    if (!para) {
        out.byte_offset = 0u;
        out.affinity = ASTRA_CARET_LEADING;
        return out;
    }
    if (out.byte_offset > para->text_len) {
        out.byte_offset = para->text_len;
        out.affinity = ASTRA_CARET_LEADING;
    }
    if (para->block_count == 0u || !para->text) {
        out.byte_offset = 0u;
        out.affinity = ASTRA_CARET_LEADING;
        return out;
    }
    uint32_t bi = find_block_for_offset(para, out.byte_offset);
    const astra_para_block *blk = &para->blocks[bi];
    if (out.byte_offset < blk->byte_start) {
        return out;
    }
    /* Never sit inside a CRLF separator (between \r and \n). */
    if (out.byte_offset > blk->byte_end && out.byte_offset < blk->byte_next) {
        out.byte_offset = blk->byte_end;
        out.affinity = ASTRA_CARET_LEADING;
        return out;
    }
    if (out.byte_offset > blk->byte_start && out.byte_offset < blk->byte_end) {
        size_t slen = (size_t)(blk->byte_end - blk->byte_start);
        size_t local = (size_t)(out.byte_offset - blk->byte_start);
        size_t prev = astra_breaks_prev_grapheme(para->text + blk->byte_start, slen, local);
        size_t next_from_prev = astra_breaks_next_grapheme(para->text + blk->byte_start, slen, prev);
        if (next_from_prev != local) {
            out.byte_offset = blk->byte_start + (uint32_t)prev;
            out.affinity = ASTRA_CARET_LEADING;
        }
    }
    return out;
}

bool astra_caret_rect_for_pos(const astra_paragraph *para, astra_caret_pos pos, astra_fixed caret_width,
                           astra_caret_rect *out_rect) {
    if (!para || !out_rect || para->line_count == 0u) return false;
    astra_caret_pos norm = astra_caret_normalize_pos(para, pos);
    uint32_t li = find_line_for_pos(para, norm);
    const astra_para_line *ln = &para->lines[li];
    int64_t cx = x_for_offset_on_line(para, li, norm.byte_offset);
    out_rect->x = cx;
    out_rect->y = ln->y;
    out_rect->width = (caret_width > 0) ? caret_width : ASTRA_ONE;
    out_rect->height = ln->height;
    out_rect->line_index = li;
    return true;
}

bool astra_caret_hit_test(const astra_paragraph *para, int64_t x, int64_t y, astra_caret_hit *out_hit) {
    if (!para || !out_hit || para->line_count == 0u) return false;

    uint32_t li = 0u;
    bool y_inside = false;
    uint32_t lc = para->line_count;
    if (y < para->lines[0].y) {
        li = 0u;
    } else if (y >= para->lines[lc - 1u].y + (int64_t)para->lines[lc - 1u].height) {
        li = lc - 1u;
    } else {
        uint32_t lo = 0u;
        uint32_t hi = lc;
        while (lo + 1u < hi) {
            uint32_t mid = lo + (hi - lo) / 2u;
            if (para->lines[mid].y <= y) lo = mid;
            else hi = mid;
        }
        li = lo;
        const astra_para_line *cur = &para->lines[li];
        int64_t cur_bot = cur->y + (int64_t)cur->height;
        if (y >= cur->y && y < cur_bot) {
            y_inside = true;
        } else if (li + 1u < lc) {
            int64_t d_prev = y - cur_bot;
            int64_t d_next = para->lines[li + 1u].y - y;
            if (d_next < d_prev) li = li + 1u;
        }
    }

    const astra_para_line *ln = &para->lines[li];
    uint32_t vis_b_end = ln->byte_start;
    int64_t vis_x_end = ln->x;
    int64_t painted_end = ln->x + ln->full_width;
    uint32_t vg = 0u;
    line_visible_end(para, ln, &vis_b_end, &vis_x_end, &painted_end, &vg);

    out_hit->line_index = li;
    if (vg == 0u) {
        out_hit->pos.byte_offset = ln->byte_start;
        out_hit->pos.affinity = ASTRA_CARET_LEADING;
        out_hit->inside_line = y_inside && (x >= ln->x && x < painted_end);
        out_hit->is_trailing = (x > ln->x);
        return true;
    }

    int64_t first_x = para->glyphs[ln->glyph_start].x;
    if (x < first_x) {
        out_hit->pos.byte_offset = para->glyphs[ln->glyph_start].byte_offset;
        out_hit->pos.affinity = ASTRA_CARET_LEADING;
        out_hit->inside_line = false;
        out_hit->is_trailing = false;
        return true;
    }

    line_grapheme_cursor lgc;
    uint32_t scan_start = para->glyphs[ln->glyph_start].byte_offset;
    uint32_t scan_end = (vis_b_end <= para->text_len) ? vis_b_end : para->text_len;
    lgc_init(&lgc, para->text, scan_start, scan_end);

    uint32_t i = 0u;
    while (i < vg) {
        const astra_para_glyph *g0 = &para->glyphs[ln->glyph_start + i];
        uint32_t cl_start = g0->byte_offset;
        uint32_t cl_end = lgc_cluster_end(&lgc, cl_start, cl_start + g0->byte_len);
        if (cl_end <= cl_start) cl_end = cl_start + g0->byte_len;

        int64_t cl_x0 = g0->x;
        int64_t cl_x1 = g0->x + (int64_t)g0->advance;
        uint32_t j = i + 1u;
        while (j < vg) {
            const astra_para_glyph *gj = &para->glyphs[ln->glyph_start + j];
            if (gj->byte_offset >= cl_end) break;
            int64_t end_x = gj->x + (int64_t)gj->advance;
            if (end_x > cl_x1) cl_x1 = end_x;
            if (gj->byte_offset + gj->byte_len > cl_end) {
                cl_end = gj->byte_offset + gj->byte_len;
            }
            ++j;
        }

        if (x < cl_x1) {
            int64_t mid = cl_x0 + (cl_x1 - cl_x0) / 2;
            if (x <= mid) {
                out_hit->pos.byte_offset = cl_start;
                out_hit->pos.affinity = ASTRA_CARET_LEADING;
                out_hit->is_trailing = false;
            } else {
                out_hit->pos.byte_offset = cl_end;
                bool is_soft_wrap_end = (cl_end == ln->byte_end && !ln->hard_break_after &&
                                         li + 1u < lc && para->lines[li + 1u].byte_start == cl_end);
                out_hit->pos.affinity = is_soft_wrap_end ? ASTRA_CARET_TRAILING : ASTRA_CARET_LEADING;
                out_hit->is_trailing = true;
            }
            out_hit->inside_line = y_inside;
            return true;
        }
        i = j;
    }

    /* Past the last visible non-ellipsis glyph: if x landed inside painted ellipsis, inside_line stays true. */
    bool is_soft_wrap_end = (!ln->trimmed && vis_b_end == ln->byte_end && !ln->hard_break_after &&
                             li + 1u < lc && para->lines[li + 1u].byte_start == vis_b_end);
    out_hit->pos.byte_offset = vis_b_end;
    out_hit->pos.affinity = is_soft_wrap_end ? ASTRA_CARET_TRAILING : ASTRA_CARET_LEADING;
    out_hit->inside_line = y_inside && (x >= first_x && x < painted_end);
    out_hit->is_trailing = true;
    return true;
}

void astra_caret_nav_init(astra_caret_nav *nav, astra_caret_pos pos) {
    if (!nav) return;
    nav->anchor = pos;
    nav->active = pos;
    nav->preferred_x = 0;
    nav->has_preferred_x = false;
}

/* Return the visible end byte of the last laid-out line (used when stepping Left from trimmed tail). */
static uint32_t last_visible_byte_end(const astra_paragraph *para) {
    if (!para || para->line_count == 0u) return 0u;
    const astra_para_line *last = &para->lines[para->line_count - 1u];
    uint32_t vis_b = last->byte_end;
    line_visible_end(para, last, &vis_b, NULL, NULL, NULL);
    return vis_b;
}

/* Step one grapheme forward across block boundaries (handling Collapse leading/trailing trims & CRLF). */
static astra_caret_pos move_grapheme_right(const astra_paragraph *para, astra_caret_pos pos) {
    astra_caret_pos cur = astra_caret_normalize_pos(para, pos);
    if (cur.byte_offset >= para->text_len || para->block_count == 0u) return cur;
    uint32_t bi = find_block_for_offset(para, cur.byte_offset);
    const astra_para_block *blk = &para->blocks[bi];
    /* In ASTRA_PARA_WS_COLLAPSE, leading trimmed whitespace sits before blk->byte_start: step into visible block start. */
    if (cur.byte_offset < blk->byte_start) {
        size_t slen = (size_t)(blk->byte_end - blk->byte_start);
        if (slen > 0u) {
            size_t nxt = astra_breaks_next_grapheme(para->text + blk->byte_start, slen, 0u);
            cur.byte_offset = blk->byte_start + (uint32_t)nxt;
        } else {
            cur.byte_offset = blk->byte_end;
        }
        cur.affinity = ASTRA_CARET_LEADING;
        return cur;
    }
    if (cur.byte_offset < blk->byte_end) {
        size_t slen = (size_t)(blk->byte_end - blk->byte_start);
        size_t local = (size_t)(cur.byte_offset - blk->byte_start);
        size_t nxt = astra_breaks_next_grapheme(para->text + blk->byte_start, slen, local);
        cur.byte_offset = blk->byte_start + (uint32_t)nxt;
        cur.affinity = ASTRA_CARET_LEADING;
        return cur;
    }
    if (blk->has_hard_break && blk->byte_next <= para->text_len) {
        cur.byte_offset = blk->byte_next;
        cur.affinity = ASTRA_CARET_LEADING;
    } else if (bi + 1u < para->block_count) {
        cur.byte_offset = para->blocks[bi + 1u].byte_start;
        cur.affinity = ASTRA_CARET_LEADING;
    } else if (cur.byte_offset < para->text_len) {
        /* Trailing collapsed whitespace after last block: advance cleanly to text_len. */
        cur.byte_offset = para->text_len;
        cur.affinity = ASTRA_CARET_LEADING;
    }
    return cur;
}

/* Step one grapheme backward across block boundaries (snapping trimmed tail to visible text first). */
static astra_caret_pos move_grapheme_left(const astra_paragraph *para, astra_caret_pos pos) {
    astra_caret_pos cur = astra_caret_normalize_pos(para, pos);
    if (cur.byte_offset == 0u || para->block_count == 0u) {
        cur.byte_offset = 0u;
        cur.affinity = ASTRA_CARET_LEADING;
        return cur;
    }
    /* If caret is beyond a trimmed/MaxLines visible end (e.g. after Ctrl+End), step into visible text. */
    if (para->line_count > 0u && para->lines[para->line_count - 1u].trimmed) {
        uint32_t vis_end = last_visible_byte_end(para);
        if (cur.byte_offset > vis_end) {
            cur.byte_offset = vis_end;
            if (cur.byte_offset == 0u) {
                cur.affinity = ASTRA_CARET_LEADING;
                return cur;
            }
        }
    }
    uint32_t bi = find_block_for_offset(para, cur.byte_offset);
    const astra_para_block *blk = &para->blocks[bi];
    if (cur.byte_offset <= blk->byte_start) {
        if (bi > 0u) {
            cur.byte_offset = para->blocks[bi - 1u].byte_end;
        } else {
            cur.byte_offset = 0u;
        }
        cur.affinity = ASTRA_CARET_LEADING;
        return cur;
    }
    if (cur.byte_offset > blk->byte_end) {
        cur.byte_offset = blk->byte_end;
    }
    size_t slen = (size_t)(blk->byte_end - blk->byte_start);
    size_t local = (size_t)(cur.byte_offset - blk->byte_start);
    if (local > slen) local = slen;
    size_t prv = astra_breaks_prev_grapheme(para->text + blk->byte_start, slen, local);
    cur.byte_offset = blk->byte_start + (uint32_t)prv;
    cur.affinity = ASTRA_CARET_LEADING;
    return cur;
}

/* Step one word forward scoped to the enclosing astra_para_block, crossing hard breaks cleanly. */
static astra_caret_pos move_word_right(const astra_paragraph *para, astra_caret_pos pos) {
    astra_caret_pos cur = astra_caret_normalize_pos(para, pos);
    if (cur.byte_offset >= para->text_len || para->block_count == 0u) return cur;
    uint32_t bi = find_block_for_offset(para, cur.byte_offset);
    const astra_para_block *blk = &para->blocks[bi];
    if (cur.byte_offset < blk->byte_start) {
        size_t slen = (size_t)(blk->byte_end - blk->byte_start);
        cur.byte_offset = (slen > 0u)
            ? (blk->byte_start + (uint32_t)astra_breaks_next_word(para->text + blk->byte_start, slen, 0u))
            : blk->byte_end;
        cur.affinity = ASTRA_CARET_LEADING;
        return cur;
    }
    if (cur.byte_offset < blk->byte_end) {
        size_t slen = (size_t)(blk->byte_end - blk->byte_start);
        size_t local = (size_t)(cur.byte_offset - blk->byte_start);
        size_t nxt = astra_breaks_next_word(para->text + blk->byte_start, slen, local);
        cur.byte_offset = blk->byte_start + (uint32_t)nxt;
        cur.affinity = ASTRA_CARET_LEADING;
        return cur;
    }
    if (blk->has_hard_break && blk->byte_next <= para->text_len) {
        cur.byte_offset = blk->byte_next;
        cur.affinity = ASTRA_CARET_LEADING;
    } else if (bi + 1u < para->block_count) {
        cur.byte_offset = para->blocks[bi + 1u].byte_start;
        cur.affinity = ASTRA_CARET_LEADING;
    } else if (cur.byte_offset < para->text_len) {
        cur.byte_offset = para->text_len;
        cur.affinity = ASTRA_CARET_LEADING;
    }
    return cur;
}

/* Step one word backward scoped to the enclosing astra_para_block, crossing hard breaks cleanly. */
static astra_caret_pos move_word_left(const astra_paragraph *para, astra_caret_pos pos) {
    astra_caret_pos cur = astra_caret_normalize_pos(para, pos);
    if (cur.byte_offset == 0u || para->block_count == 0u) {
        cur.byte_offset = 0u;
        cur.affinity = ASTRA_CARET_LEADING;
        return cur;
    }
    if (para->line_count > 0u && para->lines[para->line_count - 1u].trimmed) {
        uint32_t vis_end = last_visible_byte_end(para);
        if (cur.byte_offset > vis_end) {
            cur.byte_offset = vis_end;
            if (cur.byte_offset == 0u) {
                cur.affinity = ASTRA_CARET_LEADING;
                return cur;
            }
        }
    }
    uint32_t bi = find_block_for_offset(para, cur.byte_offset);
    const astra_para_block *blk = &para->blocks[bi];
    if (cur.byte_offset <= blk->byte_start) {
        cur.byte_offset = (bi > 0u) ? para->blocks[bi - 1u].byte_end : 0u;
        cur.affinity = ASTRA_CARET_LEADING;
        return cur;
    }
    if (cur.byte_offset > blk->byte_end) cur.byte_offset = blk->byte_end;
    size_t slen = (size_t)(blk->byte_end - blk->byte_start);
    size_t local = (size_t)(cur.byte_offset - blk->byte_start);
    if (local > slen) local = slen;
    size_t prv = astra_breaks_prev_word(para->text + blk->byte_start, slen, local);
    cur.byte_offset = blk->byte_start + (uint32_t)prv;
    cur.affinity = ASTRA_CARET_LEADING;
    return cur;
}

/* Hit-test horizontal X on a specific target visual line index. */
static astra_caret_pos pos_on_line_at_x(const astra_paragraph *para, uint32_t target_li, int64_t target_x) {
    const astra_para_line *ln = &para->lines[target_li];
    int64_t mid_y = ln->y + (int64_t)ln->height / 2;
    astra_caret_hit hit;
    if (astra_caret_hit_test(para, target_x, mid_y, &hit) && hit.line_index == target_li) {
        return hit.pos;
    }
    astra_caret_pos fallback = { ln->byte_start, ASTRA_CARET_LEADING };
    return fallback;
}

bool astra_caret_move(const astra_paragraph *para, astra_caret_nav *nav, astra_caret_move_kind kind,
                   bool extend_selection, int64_t viewport_height) {
    if (!para || !nav || para->line_count == 0u) return false;
    nav->anchor = astra_caret_normalize_pos(para, nav->anchor);
    nav->active = astra_caret_normalize_pos(para, nav->active);

    bool has_sel = (nav->anchor.byte_offset != nav->active.byte_offset);
    bool is_vertical = (kind == ASTRA_CARET_MOVE_UP || kind == ASTRA_CARET_MOVE_DOWN ||
                        kind == ASTRA_CARET_MOVE_PAGE_UP || kind == ASTRA_CARET_MOVE_PAGE_DOWN);

    if (!is_vertical) {
        nav->has_preferred_x = false;
    } else if (!nav->has_preferred_x) {
        astra_caret_rect r;
        if (astra_caret_rect_for_pos(para, nav->active, ASTRA_ONE, &r)) {
            nav->preferred_x = r.x;
            nav->has_preferred_x = true;
        }
    }

    astra_caret_pos next = nav->active;

    switch (kind) {
        case ASTRA_CARET_MOVE_LEFT:
            if (!extend_selection && has_sel) {
                next = (nav->anchor.byte_offset < nav->active.byte_offset) ? nav->anchor : nav->active;
            } else {
                next = move_grapheme_left(para, nav->active);
            }
            break;

        case ASTRA_CARET_MOVE_RIGHT:
            if (!extend_selection && has_sel) {
                next = (nav->anchor.byte_offset > nav->active.byte_offset) ? nav->anchor : nav->active;
            } else {
                next = move_grapheme_right(para, nav->active);
            }
            break;

        case ASTRA_CARET_MOVE_WORD_LEFT:
            next = move_word_left(para, nav->active);
            break;

        case ASTRA_CARET_MOVE_WORD_RIGHT:
            next = move_word_right(para, nav->active);
            break;

        case ASTRA_CARET_MOVE_LINE_HOME: {
            uint32_t li = find_line_for_pos(para, nav->active);
            next.byte_offset = para->lines[li].byte_start;
            next.affinity = ASTRA_CARET_LEADING;
            break;
        }

        case ASTRA_CARET_MOVE_LINE_END: {
            uint32_t li = find_line_for_pos(para, nav->active);
            const astra_para_line *ln = &para->lines[li];
            bool soft = (!ln->hard_break_after && li + 1u < para->line_count &&
                         para->lines[li + 1u].byte_start == ln->byte_end);
            next.byte_offset = ln->byte_end;
            next.affinity = soft ? ASTRA_CARET_TRAILING : ASTRA_CARET_LEADING;
            break;
        }

        case ASTRA_CARET_MOVE_DOC_HOME:
            next.byte_offset = 0u;
            next.affinity = ASTRA_CARET_LEADING;
            break;

        case ASTRA_CARET_MOVE_DOC_END:
            next.byte_offset = para->text_len;
            next.affinity = ASTRA_CARET_LEADING;
            break;

        case ASTRA_CARET_MOVE_PARA_UP: {
            if (para->block_count == 0u) {
                next.byte_offset = 0u;
                next.affinity = ASTRA_CARET_LEADING;
            } else {
                uint32_t bi = find_block_for_offset(para, nav->active.byte_offset);
                if (nav->active.byte_offset > para->blocks[bi].byte_start) {
                    next.byte_offset = para->blocks[bi].byte_start;
                } else if (bi > 0u) {
                    next.byte_offset = para->blocks[bi - 1u].byte_start;
                } else {
                    next.byte_offset = 0u;
                }
                next.affinity = ASTRA_CARET_LEADING;
            }
            break;
        }

        case ASTRA_CARET_MOVE_PARA_DOWN: {
            if (para->block_count == 0u) {
                next.byte_offset = para->text_len;
                next.affinity = ASTRA_CARET_LEADING;
            } else {
                uint32_t bi = find_block_for_offset(para, nav->active.byte_offset);
                if (bi + 1u < para->block_count) {
                    next.byte_offset = para->blocks[bi + 1u].byte_start;
                } else {
                    next.byte_offset = para->text_len;
                }
                next.affinity = ASTRA_CARET_LEADING;
            }
            break;
        }

        case ASTRA_CARET_MOVE_UP: {
            uint32_t li = find_line_for_pos(para, nav->active);
            if (li == 0u) {
                next.byte_offset = 0u;
                next.affinity = ASTRA_CARET_LEADING;
            } else {
                next = pos_on_line_at_x(para, li - 1u, nav->preferred_x);
            }
            break;
        }

        case ASTRA_CARET_MOVE_DOWN: {
            uint32_t li = find_line_for_pos(para, nav->active);
            if (li + 1u >= para->line_count) {
                next.byte_offset = para->text_len;
                next.affinity = ASTRA_CARET_LEADING;
            } else {
                next = pos_on_line_at_x(para, li + 1u, nav->preferred_x);
            }
            break;
        }

        case ASTRA_CARET_MOVE_PAGE_UP: {
            uint32_t li = find_line_for_pos(para, nav->active);
            if (li == 0u) {
                next.byte_offset = 0u;
                next.affinity = ASTRA_CARET_LEADING;
            } else {
                int64_t step = (viewport_height > 0) ? viewport_height : (int64_t)para->lines[li].height;
                int64_t target_y = para->lines[li].y - step;
                if (target_y <= para->lines[0].y) {
                    next = pos_on_line_at_x(para, 0u, nav->preferred_x);
                } else {
                    uint32_t tli = li - 1u;
                    while (tli > 0u && para->lines[tli].y > target_y) --tli;
                    next = pos_on_line_at_x(para, tli, nav->preferred_x);
                }
            }
            break;
        }

        case ASTRA_CARET_MOVE_PAGE_DOWN: {
            uint32_t li = find_line_for_pos(para, nav->active);
            uint32_t last = para->line_count - 1u;
            if (li >= last) {
                next.byte_offset = para->text_len;
                next.affinity = ASTRA_CARET_LEADING;
            } else {
                int64_t step = (viewport_height > 0) ? viewport_height : (int64_t)para->lines[li].height;
                int64_t target_y = para->lines[li].y + step;
                if (target_y >= para->lines[last].y) {
                    next = pos_on_line_at_x(para, last, nav->preferred_x);
                } else {
                    uint32_t tli = li + 1u;
                    while (tli < last && para->lines[tli + 1u].y <= target_y) ++tli;
                    next = pos_on_line_at_x(para, tli, nav->preferred_x);
                }
            }
            break;
        }
    }

    nav->active = next;
    if (!extend_selection) {
        nav->anchor = next;
    }
    return true;
}

bool astra_caret_selection_rects(const astra_paragraph *para, astra_caret_pos anchor, astra_caret_pos active,
                              astra_caret_sel_rect *out_rects, uint32_t cap, uint32_t *out_count) {
    if (!para || !out_count || para->line_count == 0u) return false;
    astra_caret_pos na = astra_caret_normalize_pos(para, anchor);
    astra_caret_pos nb = astra_caret_normalize_pos(para, active);
    uint32_t a = (na.byte_offset <= nb.byte_offset) ? na.byte_offset : nb.byte_offset;
    uint32_t b = (na.byte_offset <= nb.byte_offset) ? nb.byte_offset : na.byte_offset;
    if (a == b) {
        *out_count = 0u;
        return true;
    }

    uint32_t needed = 0u;
    for (uint32_t li = 0u; li < para->line_count; ++li) {
        astra_caret_sel_rect sr;
        if (!line_selection_rect(para, li, a, b, &sr)) continue;
        if (out_rects && needed < cap) {
            out_rects[needed] = sr;
        }
        ++needed;
    }

    *out_count = needed;
    if (out_rects && cap < needed) return false;
    return true;
}

bool astra_caret_draw_selection(astra_surface *surface, const astra_paragraph *para,
                             astra_caret_pos anchor, astra_caret_pos active,
                             int64_t origin_x, int64_t origin_y, uint32_t argb) {
    if (!surface || !para || para->line_count == 0u) return false;
    astra_caret_pos na = astra_caret_normalize_pos(para, anchor);
    astra_caret_pos nb = astra_caret_normalize_pos(para, active);
    uint32_t a = (na.byte_offset <= nb.byte_offset) ? na.byte_offset : nb.byte_offset;
    uint32_t b = (na.byte_offset <= nb.byte_offset) ? nb.byte_offset : na.byte_offset;
    if (a == b) return true;

    int64_t vh = (int64_t)surface->height * (int64_t)ASTRA_ONE;
    for (uint32_t li = 0u; li < para->line_count; ++li) {
        const astra_para_line *ln = &para->lines[li];
        int64_t ly0 = ln->y + origin_y;
        int64_t ly1 = ly0 + (int64_t)ln->height;
        if (surface->transform == NULL && (ly1 <= 0 || ly0 >= vh)) continue;

        astra_caret_sel_rect sr;
        if (!line_selection_rect(para, li, a, b, &sr)) continue;
        if (!fill_clipped_rect(surface, sr.x + origin_x, sr.y + origin_y,
                               sr.x + sr.width + origin_x, sr.y + (int64_t)sr.height + origin_y, argb)) {
            return false;
        }
    }
    return true;
}

bool astra_caret_draw_caret(astra_surface *surface, const astra_paragraph *para,
                         astra_caret_pos pos, astra_fixed caret_width,
                         int64_t origin_x, int64_t origin_y, uint32_t argb) {
    if (!surface || !para) return false;
    astra_caret_rect r;
    if (!astra_caret_rect_for_pos(para, pos, caret_width, &r)) return false;
    int64_t x0 = r.x + origin_x;
    int64_t y0 = r.y + origin_y;
    int64_t x1 = x0 + (int64_t)r.width;
    int64_t y1 = y0 + (int64_t)r.height;
    return fill_clipped_rect(surface, x0, y0, x1, y1, argb);
}

static void blink_refresh_rate(astra_caret_blink *blink, const astra_host *host) {
    uint32_t ms = ASTRA_HOST_DEFAULT_CARET_BLINK_MS;
    if (host && astra_host_caret_blink_ms(host, &ms) != ASTRA_HOST_OK) {
        ms = ASTRA_HOST_DEFAULT_CARET_BLINK_MS;
    }
    blink->period_ms = ms;
    blink->steady = (ms == 0u || ms == UINT32_MAX);
}

void astra_caret_blink_init(astra_caret_blink *blink, const astra_host *host, uint32_t now_ms) {
    if (!blink) return;
    blink_refresh_rate(blink, host);
    blink->last_toggle_ms = now_ms;
    blink->last_activity_ms = now_ms;
    blink->wake_deadline_ms = now_ms;
    blink->focused = false;
    blink->visible = false;
    blink->wake_armed = false;
}

void astra_caret_blink_set_focus(astra_caret_blink *blink, const astra_host *host, bool focused, uint32_t now_ms) {
    if (!blink) return;
    if (focused) {
        blink_refresh_rate(blink, host);
        blink->focused = true;
        blink->visible = true;
        blink->last_toggle_ms = now_ms;
        blink->last_activity_ms = now_ms;
    } else {
        blink->focused = false;
        blink->visible = false;
    }
}

void astra_caret_blink_refresh_rate(astra_caret_blink *blink, const astra_host *host, uint32_t now_ms) {
    if (!blink) return;
    blink_refresh_rate(blink, host);
    if (blink->focused) {
        blink->visible = true;
        blink->last_toggle_ms = now_ms;
        blink->last_activity_ms = now_ms;
        blink->wake_deadline_ms = blink->steady ? now_ms : (now_ms + blink->period_ms);
    }
}

void astra_caret_blink_notify_activity(astra_caret_blink *blink, uint32_t now_ms) {
    if (!blink) return;
    blink->last_activity_ms = now_ms;
    blink->last_toggle_ms = now_ms;
    if (blink->focused) {
        blink->visible = true;
    }
}

bool astra_caret_blink_next_delay_ms(const astra_caret_blink *blink, uint32_t now_ms, uint32_t *out_delay_ms) {
    if (!blink || !out_delay_ms) return false;
    if (!blink->focused || blink->steady) return false;
    uint32_t elapsed_toggle = now_ms - blink->last_toggle_ms;
    uint32_t elapsed_act = now_ms - blink->last_activity_ms;
    uint32_t rem_toggle = (elapsed_toggle >= blink->period_ms) ? 0u : (blink->period_ms - elapsed_toggle);
    uint32_t rem_act = (elapsed_act >= blink->period_ms) ? 0u : (blink->period_ms - elapsed_act);
    *out_delay_ms = (rem_toggle >= rem_act) ? rem_toggle : rem_act;
    return true;
}

bool astra_caret_blink_step(astra_caret_blink *blink, uint32_t now_ms, bool *out_dirty,
                         astra_frame_request_fn request_fn, astra_frame_cancel_fn cancel_fn,
                         ASTRA_CONTEXT void *ctx) {
    if (!blink) return false;
    if (out_dirty) *out_dirty = false;

    if (!blink->focused || blink->steady) {
        if (blink->wake_armed) {
            if (cancel_fn) cancel_fn(ctx);
            blink->wake_armed = false;
        }
        return true;
    }

    uint32_t delay_ms = 0u;
    if (!astra_caret_blink_next_delay_ms(blink, now_ms, &delay_ms)) return true;

    /* One-shot timer delivery at/past wake_deadline_ms consumes the prior wake; clear wake_armed so a new one is armed. */
    if (blink->wake_armed && (uint32_t)(now_ms - blink->wake_deadline_ms) < 0x80000000u) {
        blink->wake_armed = false;
    }

    if (delay_ms == 0u) {
        if (request_fn) {
            if (!request_fn(ctx, blink->period_ms)) {
                blink->wake_armed = false;
                return false;
            }
            blink->wake_armed = true;
            blink->wake_deadline_ms = now_ms + blink->period_ms;
        }
        blink->visible = !blink->visible;
        blink->last_toggle_ms = now_ms;
        if (out_dirty) *out_dirty = true;
        return true;
    }

    if (request_fn && !blink->wake_armed) {
        if (!request_fn(ctx, delay_ms)) {
            blink->wake_armed = false;
            return false;
        }
        blink->wake_armed = true;
        blink->wake_deadline_ms = now_ms + delay_ms;
    }
    return true;
}

typedef struct caret_frame_mux {
    astra_frame_request_fn inner_request;
    astra_frame_cancel_fn inner_cancel;
    void *inner_ctx;
    bool called;
    uint32_t requested_delay;
    bool has_caret;
    uint32_t caret_delay;
} caret_frame_mux;

static bool caret_frame_mux_request(ASTRA_CONTEXT void *vctx, uint32_t delay_ms) {
    caret_frame_mux *m = (caret_frame_mux *)vctx;
    m->called = true;
    uint32_t chosen = delay_ms;
    if (m->has_caret && m->caret_delay < chosen) chosen = m->caret_delay;
    m->requested_delay = chosen;
    return m->inner_request ? m->inner_request(m->inner_ctx, chosen) : true;
}

static void caret_frame_mux_cancel(ASTRA_CONTEXT void *vctx) {
    caret_frame_mux *m = (caret_frame_mux *)vctx;
    if (m->inner_cancel) m->inner_cancel(m->inner_ctx);
}

bool astra_caret_blink_step_with_frame(astra_caret_blink *blink, astra_frame_scheduler *sched,
                                    const astra_dirty_list *dirty, bool animating,
                                    uint32_t now_ms, bool *out_caret_dirty,
                                    astra_frame_request_fn request_fn, astra_frame_cancel_fn cancel_fn,
                                    ASTRA_CONTEXT void *ctx) {
    if (!blink || !sched) return false;
    bool caret_dirty = false;
    uint32_t caret_delay = 0u;
    bool caret_wants_wake = false;

    if (blink->focused && !blink->steady) {
        if (astra_caret_blink_next_delay_ms(blink, now_ms, &caret_delay)) {
            if (caret_delay == 0u) {
                blink->visible = !blink->visible;
                blink->last_toggle_ms = now_ms;
                caret_dirty = true;
                astra_frame_mark_dirty(sched);
                caret_delay = blink->period_ms;
            }
            caret_wants_wake = true;
        }
    }
    if (out_caret_dirty) *out_caret_dirty = caret_dirty;

    if (blink->wake_armed && (uint32_t)(now_ms - blink->wake_deadline_ms) < 0x80000000u) {
        blink->wake_armed = false;
    }

    /* Always advance astra_frame_step so was_animating, needs_final_frame, and exact delay_ms
       stay owned by ui/frame.c. Mux both request_fn and cancel_fn so inner_ctx is always passed. */
    caret_frame_mux mux = { request_fn, cancel_fn, ctx, false, 0u, caret_wants_wake, caret_delay };
    astra_frame_cancel_fn frame_cancel = (!caret_wants_wake && cancel_fn) ? caret_frame_mux_cancel : NULL;
    bool frame_req = astra_frame_step(sched, dirty, animating, now_ms,
        request_fn ? caret_frame_mux_request : NULL, frame_cancel, &mux);

    if (mux.called) {
        if (!frame_req) {
            blink->wake_armed = false;
            return false;
        }
        sched->pending_delay_ms = mux.requested_delay;
        if (caret_wants_wake && mux.requested_delay == caret_delay) {
            blink->wake_armed = true;
            blink->wake_deadline_ms = now_ms + caret_delay;
        } else {
            blink->wake_armed = false;
        }
        return true;
    }

    if (caret_wants_wake) {
        if (sched->pending_request) {
            /* Compare caret_delay against the actual remaining delay of the pending frame wake
               (0 for an already-posted immediate repaint, so a caret timer never postpones it). */
            uint32_t elapsed = astra_anim_elapsed_ms(sched->last_request_ms, now_ms);
            uint32_t rem = (elapsed < sched->pending_delay_ms) ? (sched->pending_delay_ms - elapsed) : 0u;
            if (caret_delay < rem && request_fn) {
                if (!request_fn(ctx, caret_delay)) {
                    blink->wake_armed = false;
                    return false;
                }
                sched->last_request_ms = now_ms;
                sched->pending_delay_ms = caret_delay;
                blink->wake_armed = true;
                blink->wake_deadline_ms = now_ms + caret_delay;
            }
            return true;
        }
        if (request_fn && !blink->wake_armed) {
            if (!request_fn(ctx, caret_delay)) {
                blink->wake_armed = false;
                return false;
            }
            blink->wake_armed = true;
            blink->wake_deadline_ms = now_ms + caret_delay;
        }
        return true;
    }

    blink->wake_armed = false;
    return frame_req;
}
