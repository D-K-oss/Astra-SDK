/* Astra UI: portable Astra Symbols icon lookup and vector renderer. Zero floats, zero libc, zero OS calls. */
#include "icon.h"
#include "layer.h"
#include "transform.h"

astra_icon_id astra_icon_from_codepoint(uint32_t codepoint) {
    uint32_t lo = 0u;
    uint32_t hi = (uint32_t)ASTRA_ICON_CODEPOINT_COUNT;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        uint32_t cp = astra_icon_codepoints[mid].codepoint;
        if (cp == codepoint) {
            return (astra_icon_id)astra_icon_codepoints[mid].icon_id;
        }
        if (cp < codepoint) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return ASTRA_ICON_NONE;
}

astra_icon_id astra_icon_lookup_codepoint(uint32_t codepoint) {
    return astra_icon_from_codepoint(codepoint);
}

bool astra_icon_has_style(astra_icon_id id, astra_icon_style style) {
    if (id <= ASTRA_ICON_NONE || id >= ASTRA_ICON_COUNT) return false;
    if ((int)style < 0 || (int)style >= 3) return false;
    const astra_icon_desc *d = &astra_icon_descs[id];
    int idx = (int)style * 2;
    return d->variants[idx].cmd_count > 0u || d->variants[idx + 1].cmd_count > 0u;
}

bool astra_icon_should_mirror(astra_icon_id id) {
    if (id <= ASTRA_ICON_NONE || id >= ASTRA_ICON_COUNT) return false;
    return astra_icon_descs[id].mirror != 0u;
}

astra_fixed astra_icon_intrinsic_size(astra_icon_id id) {
    if (id == ASTRA_ICON_WINDOW_MAXIMIZE || id == ASTRA_ICON_WINDOW_RESTORE) {
        return 10 * ASTRA_ONE;
    }
    return 16 * ASTRA_ONE;
}

static inline astra_fixed clamp_i64_to_fx(int64_t v) {
    if (v < (int64_t)INT32_MIN) return INT32_MIN;
    if (v > (int64_t)INT32_MAX) return INT32_MAX;
    return (astra_fixed)v;
}

static inline astra_fixed map_coord64(astra_fixed v, int64_t origin, int64_t side, int grid, bool mirror) {
    int64_t mv = mirror ? ((int64_t)grid * (int64_t)ASTRA_ONE - (int64_t)v) : (int64_t)v;
    int64_t den = (int64_t)grid * (int64_t)ASTRA_ONE;
    __int128 num = (__int128)mv * (__int128)side;
    int64_t scaled = astra_sdiv128_i64(num, den);
    return clamp_i64_to_fx(origin + scaled);
}

static inline astra_fixed map_scale64(astra_fixed v, int64_t side, int grid) {
    int64_t den = (int64_t)grid * (int64_t)ASTRA_ONE;
    int64_t scaled = astra_sdiv128_i64((__int128)v * (__int128)side, den);
    return clamp_i64_to_fx(scaled);
}

static void transform_icon_segs(const astra_path_seg *src, uint16_t count, astra_path_seg *dst,
                                int64_t ox, int64_t oy, int64_t side, int grid, bool mirror) {
    for (uint16_t i = 0; i < count; i++) {
        astra_path_seg s = src[i];
        switch (s.cmd) {
            case ASTRA_PATH_MOVE:
            case ASTRA_PATH_LINE:
                s.x1 = map_coord64(s.x1, ox, side, grid, mirror);
                s.y1 = map_coord64(s.y1, oy, side, grid, false);
                break;
            case ASTRA_PATH_QUAD:
                s.x1 = map_coord64(s.x1, ox, side, grid, mirror);
                s.y1 = map_coord64(s.y1, oy, side, grid, false);
                s.x2 = map_coord64(s.x2, ox, side, grid, mirror);
                s.y2 = map_coord64(s.y2, oy, side, grid, false);
                break;
            case ASTRA_PATH_CUBIC:
                s.x1 = map_coord64(s.x1, ox, side, grid, mirror);
                s.y1 = map_coord64(s.y1, oy, side, grid, false);
                s.x2 = map_coord64(s.x2, ox, side, grid, mirror);
                s.y2 = map_coord64(s.y2, oy, side, grid, false);
                s.x3 = map_coord64(s.x3, ox, side, grid, mirror);
                s.y3 = map_coord64(s.y3, oy, side, grid, false);
                break;
            case ASTRA_PATH_ARC:
                s.x1 = map_scale64(s.x1, side, grid);
                s.y1 = map_scale64(s.y1, side, grid);
                s.x2 = map_coord64(s.x2, ox, side, grid, mirror);
                s.y2 = map_coord64(s.y2, oy, side, grid, false);
                if (mirror) {
                    s.angle_deg = -s.angle_deg;
                    s.sweep = !s.sweep;
                }
                break;
            case ASTRA_PATH_CLOSE:
            default:
                break;
        }
        dst[i] = s;
    }
}

static void zero_u32(uint32_t *buf, size_t n) {
    for (size_t i = 0; i < n; i++) {
        buf[i] = 0u;
    }
}

static inline uint32_t premul_over(uint32_t dst_pm, uint32_t src_argb, uint32_t cov) {
    uint32_t sa = (((src_argb >> 24) & 0xFFu) * cov + 127u) / 255u;
    if (sa == 0u) return dst_pm;
    uint32_t sr = (((src_argb >> 16) & 0xFFu) * sa + 127u) / 255u;
    uint32_t sg = (((src_argb >> 8) & 0xFFu) * sa + 127u) / 255u;
    uint32_t sb = ((src_argb & 0xFFu) * sa + 127u) / 255u;
    if (sa >= 255u) {
        return (255u << 24) | (sr << 16) | (sg << 8) | sb;
    }
    uint32_t inv = 255u - sa;
    uint32_t da = (dst_pm >> 24) & 0xFFu;
    uint32_t dr = (dst_pm >> 16) & 0xFFu;
    uint32_t dg = (dst_pm >> 8) & 0xFFu;
    uint32_t db = dst_pm & 0xFFu;
    uint32_t oa = sa + (da * inv + 127u) / 255u;
    uint32_t or_ = sr + (dr * inv + 127u) / 255u;
    uint32_t og = sg + (dg * inv + 127u) / 255u;
    uint32_t ob = sb + (db * inv + 127u) / 255u;
    if (oa > 255u) oa = 255u;
    if (or_ > 255u) or_ = 255u;
    if (og > 255u) og = 255u;
    if (ob > 255u) ob = 255u;
    return (oa << 24) | (or_ << 16) | (og << 8) | ob;
}

static inline uint32_t premul_mask(uint32_t dst_pm, uint32_t cut_cov) {
    if (cut_cov == 0u) return dst_pm;
    if (cut_cov >= 255u) return 0u;
    uint32_t keep = 255u - cut_cov;
    uint32_t da = ((dst_pm >> 24) & 0xFFu) * keep;
    uint32_t dr = ((dst_pm >> 16) & 0xFFu) * keep;
    uint32_t dg = ((dst_pm >> 8) & 0xFFu) * keep;
    uint32_t db = (dst_pm & 0xFFu) * keep;
    return (((da + 127u) / 255u) << 24) |
           (((dr + 127u) / 255u) << 16) |
           (((dg + 127u) / 255u) << 8) |
           ((db + 127u) / 255u);
}

static inline uint32_t scale_premul_opacity(uint32_t pm, astra_fixed opacity) {
    if (opacity >= ASTRA_ONE) return pm;
    if (opacity <= 0) return 0u;
    uint32_t op = (uint32_t)opacity;
    uint32_t a = (uint32_t)(((uint64_t)((pm >> 24) & 0xFFu) * op + (ASTRA_ONE / 2)) >> 16);
    uint32_t r = (uint32_t)(((uint64_t)((pm >> 16) & 0xFFu) * op + (ASTRA_ONE / 2)) >> 16);
    uint32_t g = (uint32_t)(((uint64_t)((pm >> 8) & 0xFFu) * op + (ASTRA_ONE / 2)) >> 16);
    uint32_t b = (uint32_t)(((uint64_t)(pm & 0xFFu) * op + (ASTRA_ONE / 2)) >> 16);
    return (a << 24) | (r << 16) | (g << 8) | b;
}

static void composite_premul_onto_surface(astra_surface *surface, const uint32_t *glyph_buf,
                                          int bx0, int by0, int bw, int bh, astra_fixed opacity) {
    for (int ly = 0; ly < bh; ly++) {
        int dy = by0 + ly;
        if (dy < 0 || dy >= surface->height) continue;
        const uint32_t *src_row = glyph_buf + (size_t)ly * (size_t)bw;
        uint32_t *dst_row = surface->pixels + (size_t)dy * (size_t)surface->stride;
        for (int lx = 0; lx < bw; lx++) {
            uint32_t pm = src_row[lx];
            if (pm == 0u) continue;
            if (opacity < ASTRA_ONE) pm = scale_premul_opacity(pm, opacity);
            uint32_t sa = (pm >> 24) & 0xFFu;
            if (sa == 0u) continue;
            int dx = bx0 + lx;
            if (dx < 0 || dx >= surface->width) continue;
            if (surface->layers != NULL) {
                astra_layer_blend_premul_pixel(surface->layers, dx, dy, pm, ASTRA_ONE);
                continue;
            }
            uint32_t sr = (pm >> 16) & 0xFFu;
            uint32_t sg = (pm >> 8) & 0xFFu;
            uint32_t sb = pm & 0xFFu;
            if (sa >= 255u) {
                dst_row[dx] = (sr << 16) | (sg << 8) | sb;
            } else {
                uint32_t inv = 255u - sa;
                uint32_t bg = dst_row[dx];
                uint32_t dr = (bg >> 16) & 0xFFu;
                uint32_t dg = (bg >> 8) & 0xFFu;
                uint32_t db = bg & 0xFFu;
                uint32_t or_ = sr + (dr * inv + 127u) / 255u;
                uint32_t og = sg + (dg * inv + 127u) / 255u;
                uint32_t ob = sb + (db * inv + 127u) / 255u;
                if (or_ > 255u) or_ = 255u;
                if (og > 255u) og = 255u;
                if (ob > 255u) ob = 255u;
                dst_row[dx] = (or_ << 16) | (og << 8) | ob;
            }
        }
    }
}

static bool draw_missing_debug_box(astra_surface *surface, astra_allocator alloc, astra_rect bounds, uint32_t fg_argb) {
    int64_t bw = (int64_t)bounds.right - (int64_t)bounds.left;
    int64_t bh = (int64_t)bounds.bottom - (int64_t)bounds.top;
    int64_t side = (bw < bh) ? bw : bh;
    if (side <= 0) return true;
    int64_t ox = (int64_t)bounds.left + (bw - side) / 2;
    int64_t oy = (int64_t)bounds.top + (bh - side) / 2;
    int64_t inset = (side > 2 * ASTRA_ONE) ? (ASTRA_ONE / 2) : 0;
    astra_fixed x0 = clamp_i64_to_fx(ox + inset), y0 = clamp_i64_to_fx(oy + inset);
    astra_fixed x1 = clamp_i64_to_fx(ox + side - inset), y1 = clamp_i64_to_fx(oy + side - inset);
    astra_path_seg box_segs[9] = {
        {ASTRA_PATH_MOVE, x0, y0, 0, 0, 0, 0, 0, false, false},
        {ASTRA_PATH_LINE, x1, y0, 0, 0, 0, 0, 0, false, false},
        {ASTRA_PATH_LINE, x1, y1, 0, 0, 0, 0, 0, false, false},
        {ASTRA_PATH_LINE, x0, y1, 0, 0, 0, 0, 0, false, false},
        {ASTRA_PATH_CLOSE, 0, 0, 0, 0, 0, 0, 0, false, false},
        {ASTRA_PATH_MOVE, x0, y0, 0, 0, 0, 0, 0, false, false},
        {ASTRA_PATH_LINE, x1, y1, 0, 0, 0, 0, 0, false, false},
        {ASTRA_PATH_MOVE, x1, y0, 0, 0, 0, 0, 0, false, false},
        {ASTRA_PATH_LINE, x0, y1, 0, 0, 0, 0, 0, false, false},
    };
    astra_path_data pd = { box_segs, 9u, ASTRA_FILL_NON_ZERO };
    astra_stroke_style st = {
        .thickness = ASTRA_ONE,
        .start_cap = ASTRA_CAP_FLAT,
        .end_cap = ASTRA_CAP_FLAT,
        .dash_cap = ASTRA_CAP_FLAT,
        .line_join = ASTRA_JOIN_MITER,
        .miter_limit = 4 * ASTRA_ONE,
    };
    return astra_path_stroke_argb(surface, alloc, &pd, &st, fg_argb);
}

static uint64_t isqrt128(unsigned __int128 n) {
    unsigned __int128 x = 0;
    unsigned __int128 bit = ((unsigned __int128)1) << 126;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= x + bit) {
            n -= x + bit;
            x = (x >> 1) + bit;
        } else {
            x >>= 1;
        }
        bit >>= 2;
    }
    return (uint64_t)x;
}

static int64_t hypot_q30(int64_t a, int64_t b) {
    uint64_t ua = (a < 0) ? (uint64_t)(-a) : (uint64_t)a;
    uint64_t ub = (b < 0) ? (uint64_t)(-b) : (uint64_t)b;
    if (ua == 0u) return (int64_t)ub;
    if (ub == 0u) return (int64_t)ua;
    int shift = 0;
    while (ua > ((uint64_t)1 << 60) || ub > ((uint64_t)1 << 60)) {
        ua >>= 1;
        ub >>= 1;
        shift++;
    }
    unsigned __int128 sq = (unsigned __int128)ua * ua + (unsigned __int128)ub * ub;
    return (int64_t)(isqrt128(sq) << shift);
}

int astra_icon_select_grid(astra_rect bounds, const astra_transform *transform, astra_fixed scale) {
    int64_t bw = (int64_t)bounds.right - (int64_t)bounds.left;
    int64_t bh = (int64_t)bounds.bottom - (int64_t)bounds.top;
    if (bw <= 0 || bh <= 0) return 16;
    astra_fixed sc = (scale > 0) ? scale : ASTRA_ONE;
    astra_transform dev_tr = transform ? *transform : astra_transform_scale(sc, sc);
    int64_t sx_q30 = hypot_q30(dev_tr.m11, dev_tr.m12);
    int64_t sy_q30 = hypot_q30(dev_tr.m21, dev_tr.m22);
    int64_t dev_w = (int64_t)((((__int128)bw * sx_q30) + ((__int128)1 << (ASTRA_TR_SHIFT + 15))) >> (ASTRA_TR_SHIFT + 16));
    int64_t dev_h = (int64_t)((((__int128)bh * sy_q30) + ((__int128)1 << (ASTRA_TR_SHIFT + 15))) >> (ASTRA_TR_SHIFT + 16));
    int64_t dev_min = (dev_w < dev_h) ? dev_w : dev_h;
    return (dev_min > 18) ? 20 : 16;
}

static bool icon_draw_internal(astra_surface *surface, astra_allocator alloc, astra_icon_id id, astra_icon_style style,
                               astra_rect bounds, uint32_t fg_argb, uint32_t accent_argb,
                               astra_path_shader_fn fg_shader, ASTRA_CONTEXT void *fg_shader_ctx,
                               bool with_outline, uint32_t outline_argb,
                               astra_path_shader_fn outline_shader, ASTRA_CONTEXT void *outline_shader_ctx,
                               astra_fixed opacity, astra_fixed stroke_scale, astra_fixed outline_thickness,
                               bool rtl, bool debug_missing) {
    if (!surface || !surface->pixels || surface->width <= 0 || surface->height <= 0) return true;
    if (opacity <= 0) return true;
    if (opacity > ASTRA_ONE) opacity = ASTRA_ONE;
    int64_t bw = (int64_t)bounds.right - (int64_t)bounds.left;
    int64_t bh = (int64_t)bounds.bottom - (int64_t)bounds.top;
    if (bw <= 0 || bh <= 0) return true;

    if (id <= ASTRA_ICON_NONE || id >= ASTRA_ICON_COUNT) {
        if (!debug_missing) return true;
        uint32_t col = fg_argb ? fg_argb : 0xFFFF00FFu;
        if (opacity < ASTRA_ONE) {
            uint32_t a = (uint32_t)(((uint64_t)((col >> 24) & 0xFFu) * (uint32_t)opacity + (ASTRA_ONE / 2)) >> 16);
            col = (a << 24) | (col & 0x00FFFFFFu);
        }
        return draw_missing_debug_box(surface, alloc, bounds, col);
    }

    if (!astra_icon_has_style(id, style)) {
        style = ASTRA_ICON_REGULAR;
    }

    astra_fixed sc = (surface->scale > 0) ? surface->scale : ASTRA_ONE;
    astra_transform dev_tr = surface->transform ? *surface->transform : astra_transform_scale(sc, sc);
    int grid = astra_icon_select_grid(bounds, surface->transform, sc);
    int grid_idx = (grid == 20) ? 1 : 0;

    const astra_icon_desc *desc = &astra_icon_descs[id];
    astra_icon_variant var = desc->variants[(int)style * 2 + grid_idx];
    if (var.cmd_count == 0u) return true;

    int64_t side = (bw < bh) ? bw : bh;
    int64_t ox = (int64_t)bounds.left + (bw - side) / 2;
    int64_t oy = (int64_t)bounds.top + (bh - side) / 2;
    bool mirror = rtl && (desc->mirror != 0u);

    /* Compute clipped device bounding box in 64-bit Q30 before clamping to viewport, with 2-px margin for round caps. */
    int bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
    int64_t l_q30 = ox * ((int64_t)1 << (ASTRA_TR_SHIFT - 16));
    int64_t t_q30 = oy * ((int64_t)1 << (ASTRA_TR_SHIFT - 16));
    int64_t r_q30 = (ox + side) * ((int64_t)1 << (ASTRA_TR_SHIFT - 16));
    int64_t b_q30 = (oy + side) * ((int64_t)1 << (ASTRA_TR_SHIFT - 16));
    if (!astra_transform_viewport_bounds_q30(&dev_tr, l_q30, t_q30, r_q30, b_q30,
                                          0, 0, surface->width, surface->height,
                                          &bx0, &by0, &bx1, &by1)) {
        return true;
    }
    bx0 = (bx0 > 2) ? (bx0 - 2) : 0;
    by0 = (by0 > 2) ? (by0 - 2) : 0;
    bx1 = (bx1 + 2 < surface->width) ? (bx1 + 2) : surface->width;
    by1 = (by1 + 2 < surface->height) ? (by1 + 2) : surface->height;
    if (bx1 <= bx0 || by1 <= by0) return true;

    int bw_px = bx1 - bx0;
    int bh_px = by1 - by0;
    size_t px_count = (size_t)bw_px * (size_t)bh_px;
    if (px_count > (size_t)4096 * (size_t)4096) return false;

    uint16_t max_segs = 0u;
    for (uint16_t ci = 0; ci < var.cmd_count; ci++) {
        uint16_t scnt = astra_icon_cmds[var.cmd_start + ci].seg_count;
        if (scnt > max_segs) max_segs = scnt;
    }
    if (max_segs == 0u) return true;

    if (!alloc.alloc || !alloc.free) return false;

    size_t buf_bytes = px_count * sizeof(uint32_t);
    size_t seg_bytes = (size_t)max_segs * sizeof(astra_path_seg);

    uint32_t *glyph_buf = (uint32_t *)alloc.alloc(alloc.ctx, buf_bytes);
    if (!glyph_buf) return false;
    uint32_t *part_buf = (uint32_t *)alloc.alloc(alloc.ctx, buf_bytes);
    if (!part_buf) {
        alloc.free(alloc.ctx, glyph_buf, buf_bytes);
        return false;
    }
    astra_path_seg *tmp_segs = (astra_path_seg *)alloc.alloc(alloc.ctx, seg_bytes);
    if (!tmp_segs) {
        alloc.free(alloc.ctx, part_buf, buf_bytes);
        alloc.free(alloc.ctx, glyph_buf, buf_bytes);
        return false;
    }

    zero_u32(glyph_buf, px_count);

    astra_transform local_tr = dev_tr;
    local_tr.dx -= (int64_t)bx0 << ASTRA_TR_SHIFT;
    local_tr.dy -= (int64_t)by0 << ASTRA_TR_SHIFT;

    astra_transform inv_tr;
    bool have_inv = ((fg_shader != NULL) || (with_outline && outline_shader != NULL)) &&
                    astra_transform_invert(&dev_tr, &inv_tr);

    astra_surface psurf = {
        .pixels = part_buf,
        .width = bw_px,
        .height = bh_px,
        .stride = bw_px,
        .palette = surface->palette,
        .scale = ASTRA_ONE,
        .layers = NULL,
        .transform = &local_tr,
    };

    bool ok = true;
    for (uint16_t ci = 0; ci < var.cmd_count && ok; ci++) {
        const astra_icon_cmd *cmd = &astra_icon_cmds[var.cmd_start + ci];
        if (cmd->seg_count == 0u) continue;
        transform_icon_segs(&astra_icon_path_segs[cmd->seg_start], cmd->seg_count, tmp_segs,
                            ox, oy, side, grid, mirror);
        astra_path_data pd = { tmp_segs, cmd->seg_count, ASTRA_FILL_NON_ZERO };

        zero_u32(part_buf, px_count);

        bool is_cut = (cmd->op == ASTRA_ICON_OP_CUT_FILL ||
                       cmd->op == ASTRA_ICON_OP_CUT_STROKE ||
                       cmd->op == ASTRA_ICON_OP_CUT_FILL_STROKE);
        bool do_fill = (cmd->op == ASTRA_ICON_OP_FILL ||
                        cmd->op == ASTRA_ICON_OP_FILL_STROKE ||
                        cmd->op == ASTRA_ICON_OP_CUT_FILL ||
                        cmd->op == ASTRA_ICON_OP_CUT_FILL_STROKE);
        bool do_stroke = (cmd->op == ASTRA_ICON_OP_STROKE ||
                          cmd->op == ASTRA_ICON_OP_FILL_STROKE ||
                          cmd->op == ASTRA_ICON_OP_CUT_STROKE ||
                          cmd->op == ASTRA_ICON_OP_CUT_FILL_STROKE);

        if (do_fill) {
            if (!astra_path_fill_argb(&psurf, alloc, &pd, 0xFFFFFFFFu)) {
                ok = false;
                break;
            }
        }
        if (do_stroke) {
            astra_fixed sw = map_scale64(cmd->stroke_width, side, grid);
            if (stroke_scale > 0 && stroke_scale != ASTRA_ONE) {
                sw = clamp_i64_to_fx(((int64_t)sw * (int64_t)stroke_scale + (ASTRA_ONE / 2)) >> 16);
            }
            if (sw <= 0) sw = ASTRA_ONE / 4;
            bool closed = (cmd->flags & ASTRA_ICON_F_CLOSED) != 0u;
            astra_stroke_style st = {
                .thickness = sw,
                .start_cap = closed ? ASTRA_CAP_FLAT : ASTRA_CAP_ROUND,
                .end_cap = closed ? ASTRA_CAP_FLAT : ASTRA_CAP_ROUND,
                .dash_cap = ASTRA_CAP_ROUND,
                .line_join = ASTRA_JOIN_ROUND,
                .miter_limit = 4 * ASTRA_ONE,
            };
            if (!astra_path_stroke_argb(&psurf, alloc, &pd, &st, 0xFFFFFFFFu)) {
                ok = false;
                break;
            }
        }

        if (is_cut) {
            for (size_t p = 0; p < px_count; p++) {
                uint32_t m = part_buf[p] & 0xFFu;
                if (m != 0u) glyph_buf[p] = premul_mask(glyph_buf[p], m);
            }
        } else {
            bool is_acc = (cmd->flags & ASTRA_ICON_F_ACCENT) != 0u;
            bool use_shader = (fg_shader != NULL) && have_inv && !is_acc;
            uint32_t col = is_acc ? accent_argb : fg_argb;
            for (int ly = 0; ly < bh_px; ly++) {
                size_t row_off = (size_t)ly * (size_t)bw_px;
                int64_t dev_y_q30 = ((int64_t)(by0 + ly) << ASTRA_TR_SHIFT) + (ASTRA_TR_ONE >> 1);
                for (int lx = 0; lx < bw_px; lx++) {
                    uint32_t cov = part_buf[row_off + (size_t)lx] & 0xFFu;
                    if (cov == 0u) continue;
                    uint32_t px_col = col;
                    if (use_shader) {
                        int64_t dev_x_q30 = ((int64_t)(bx0 + lx) << ASTRA_TR_SHIFT) + (ASTRA_TR_ONE >> 1);
                        int64_t lx_q30 = 0, ly_q30 = 0;
                        if (astra_transform_point_q30(&inv_tr, dev_x_q30, dev_y_q30, &lx_q30, &ly_q30)) {
                            px_col = fg_shader(fg_shader_ctx, lx_q30, ly_q30);
                        }
                    }
                    glyph_buf[row_off + (size_t)lx] = premul_over(glyph_buf[row_off + (size_t)lx], px_col, cov);
                }
            }
        }
    }

    if (ok && with_outline && outline_thickness > 0) {
        /* Composite outline strokes into the SAME off-surface glyph_buf before touching surface,
           so any OOM during outline rasterization leaves destination pixels byte-for-byte untouched. */
        bool use_oshader = (outline_shader != NULL) && have_inv;
        for (uint16_t ci = 0; ci < var.cmd_count && ok; ci++) {
            const astra_icon_cmd *cmd = &astra_icon_cmds[var.cmd_start + ci];
            if (cmd->seg_count == 0u) continue;
            bool is_cut = (cmd->op == ASTRA_ICON_OP_CUT_FILL ||
                           cmd->op == ASTRA_ICON_OP_CUT_STROKE ||
                           cmd->op == ASTRA_ICON_OP_CUT_FILL_STROKE);
            if (is_cut) continue;
            transform_icon_segs(&astra_icon_path_segs[cmd->seg_start], cmd->seg_count, tmp_segs,
                                ox, oy, side, grid, mirror);
            astra_path_data pd = { tmp_segs, cmd->seg_count, ASTRA_FILL_NON_ZERO };
            zero_u32(part_buf, px_count);
            bool closed = (cmd->flags & ASTRA_ICON_F_CLOSED) != 0u;
            astra_stroke_style st = {
                .thickness = outline_thickness,
                .start_cap = closed ? ASTRA_CAP_FLAT : ASTRA_CAP_ROUND,
                .end_cap = closed ? ASTRA_CAP_FLAT : ASTRA_CAP_ROUND,
                .dash_cap = ASTRA_CAP_ROUND,
                .line_join = ASTRA_JOIN_ROUND,
                .miter_limit = 4 * ASTRA_ONE,
            };
            if (!astra_path_stroke_argb(&psurf, alloc, &pd, &st, 0xFFFFFFFFu)) {
                ok = false;
                break;
            }
            for (int ly = 0; ly < bh_px; ly++) {
                size_t row_off = (size_t)ly * (size_t)bw_px;
                int64_t dev_y_q30 = ((int64_t)(by0 + ly) << ASTRA_TR_SHIFT) + (ASTRA_TR_ONE >> 1);
                for (int lx = 0; lx < bw_px; lx++) {
                    uint32_t cov = part_buf[row_off + (size_t)lx] & 0xFFu;
                    if (cov == 0u) continue;
                    uint32_t px_col = outline_argb;
                    if (use_oshader) {
                        int64_t dev_x_q30 = ((int64_t)(bx0 + lx) << ASTRA_TR_SHIFT) + (ASTRA_TR_ONE >> 1);
                        int64_t lx_q30 = 0, ly_q30 = 0;
                        if (astra_transform_point_q30(&inv_tr, dev_x_q30, dev_y_q30, &lx_q30, &ly_q30)) {
                            px_col = outline_shader(outline_shader_ctx, lx_q30, ly_q30);
                        }
                    }
                    glyph_buf[row_off + (size_t)lx] = premul_over(glyph_buf[row_off + (size_t)lx], px_col, cov);
                }
            }
        }
    }

    if (ok) {
        composite_premul_onto_surface(surface, glyph_buf, bx0, by0, bw_px, bh_px, opacity);
    }

    alloc.free(alloc.ctx, tmp_segs, seg_bytes);
    alloc.free(alloc.ctx, part_buf, buf_bytes);
    alloc.free(alloc.ctx, glyph_buf, buf_bytes);
    return ok;
}

bool astra_icon_draw_ex(astra_surface *surface, astra_allocator alloc, astra_icon_id id, astra_icon_style style,
                     astra_rect bounds, uint32_t fg_argb, uint32_t accent_argb,
                     astra_path_shader_fn fg_shader, ASTRA_CONTEXT void *fg_shader_ctx,
                     astra_fixed opacity, astra_fixed stroke_scale, bool rtl, bool debug_missing) {
    return icon_draw_internal(surface, alloc, id, style, bounds, fg_argb, accent_argb,
                              fg_shader, fg_shader_ctx, false, 0u, NULL, NULL,
                              opacity, stroke_scale, 0, rtl, debug_missing);
}

bool astra_icon_draw_filled_and_stroked(astra_surface *surface, astra_allocator alloc, astra_icon_id id, astra_icon_style style,
                                     astra_rect bounds, uint32_t fg_argb, uint32_t accent_argb,
                                     astra_path_shader_fn fg_shader, ASTRA_CONTEXT void *fg_shader_ctx,
                                     uint32_t stroke_argb, astra_path_shader_fn stroke_shader,
                                     ASTRA_CONTEXT void *stroke_shader_ctx,
                                     astra_fixed opacity, astra_fixed stroke_thickness, bool rtl, bool debug_missing) {
    return icon_draw_internal(surface, alloc, id, style, bounds, fg_argb, accent_argb,
                              fg_shader, fg_shader_ctx, stroke_thickness > 0, stroke_argb,
                              stroke_shader, stroke_shader_ctx,
                              opacity, ASTRA_ONE, stroke_thickness, rtl, debug_missing);
}

bool astra_icon_draw(astra_surface *surface, astra_allocator alloc, astra_icon_id id, astra_icon_style style,
                  astra_rect bounds, uint32_t fg_argb, uint32_t accent_argb, bool rtl) {
#ifdef NDEBUG
    bool debug_missing = false;
#else
    bool debug_missing = true;
#endif
    return astra_icon_draw_ex(surface, alloc, id, style, bounds, fg_argb, accent_argb, NULL, NULL,
                           ASTRA_ONE, ASTRA_ONE, rtl, debug_missing);
}
