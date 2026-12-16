/* Tier-0 freestanding verification fixture for ui/panels.{h,c} (D01 T01 s16). */
#include <astra-os/base.h>
#include <windows.h>
#include "dirty.h"
#include "draw.h"
#include "input.h"
#include "layout.h"
#include "panels.h"
#include "states.h"
#include "transform.h"
#include "tree.h"

#define FX(n) ((astra_fixed)((int64_t)(n) * ASTRA_ONE))

static int g_failures = 0;

static void write_str(DWORD handle_id, const char *s) {
    HANDLE h = GetStdHandle(handle_id);
    DWORD len = 0;
    while (s[len]) len++;
    DWORD written = 0;
    WriteFile(h, s, len, &written, NULL);
}

static void write_i64(DWORD handle_id, int64_t v) {
    char buf[32];
    int n = 0;
    uint64_t u;
    if (v < 0) {
        write_str(handle_id, "-");
        u = (uint64_t)(-(v + 1)) + 1u;
    } else {
        u = (uint64_t)v;
    }
    if (u == 0) {
        buf[n++] = '0';
    } else {
        while (u > 0) {
            buf[n++] = (char)('0' + (u % 10u));
            u /= 10u;
        }
    }
    char out[32];
    for (int i = 0; i < n; i++) out[i] = buf[n - 1 - i];
    out[n] = 0;
    write_str(handle_id, out);
}

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        write_str(STD_ERROR_HANDLE, "FAIL: " msg "\n"); \
        g_failures++; \
    } \
} while (0)

typedef struct heap_ctx {
    HANDLE heap;
    size_t limit;
    size_t used;
} heap_ctx;

static void *h_alloc(void *vctx, size_t size) {
    heap_ctx *c = (heap_ctx *)vctx;
    if (c->limit > 0 && c->used + size > c->limit) return NULL;
    void *p = HeapAlloc(c->heap, 0, size ? size : 1);
    if (p) c->used += size;
    return p;
}

static void *h_realloc(void *vctx, void *ptr, size_t old_size, size_t new_size) {
    heap_ctx *c = (heap_ctx *)vctx;
    if (c->limit > 0 && c->used - old_size + new_size > c->limit) return NULL;
    void *p = ptr ? HeapReAlloc(c->heap, 0, ptr, new_size ? new_size : 1)
                  : HeapAlloc(c->heap, 0, new_size ? new_size : 1);
    if (p) c->used = c->used - old_size + new_size;
    return p;
}

static void h_free(void *vctx, void *ptr, size_t size) {
    heap_ctx *c = (heap_ctx *)vctx;
    if (ptr) {
        HeapFree(c->heap, 0, ptr);
        if (c->used >= size) c->used -= size;
        else c->used = 0;
    }
}

static uint32_t rng_next(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static bool s_eq(const char *a, const char *b) {
    if (a == b) return true;
    if (!a || !b) return false;
    while (*a && *b) { if (*a != *b) return false; a++; b++; }
    return *a == *b;
}

static astra_node *make_box(astra_tree *t, const char *name, astra_fixed w, astra_fixed h) {
    astra_node *n = astra_tree_create_node(t, ASTRA_ELEM_BORDER, name);
    if (n) {
        astra_node_set_size(n, w, h);
        astra_node_set_alignment(n, ASTRA_ALIGN_START, ASTRA_ALIGN_START);
    }
    return n;
}

static bool has_arg_w(const wchar_t *cmd, const char *needle) {
    if (!cmd || !needle) return false;
    for (const wchar_t *p = cmd; *p; p++) {
        const wchar_t *a = p;
        const char *b = needle;
        while (*a && *b && *a == (wchar_t)(unsigned char)*b) { a++; b++; }
        if (*b == '\0') return true;
    }
    return false;
}

static void emit_live_rect(const char *cid, const char *name, astra_fixed x, astra_fixed y, astra_fixed w, astra_fixed h) {
    write_str(STD_OUTPUT_HANDLE, "LIVE ");
    write_str(STD_OUTPUT_HANDLE, cid);
    write_str(STD_OUTPUT_HANDLE, " ");
    write_str(STD_OUTPUT_HANDLE, name);
    write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, x);
    write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, y);
    write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, w);
    write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, h);
    write_str(STD_OUTPUT_HANDLE, "\n");
}

static void run_live_dump(astra_allocator alloc) {
    static const astra_fixed scales[5] = { ASTRA_ONE, (5 * ASTRA_ONE) / 4, (3 * ASTRA_ONE) / 2, 2 * ASTRA_ONE, 3 * ASTRA_ONE };
    static const char *tags[5] = { "s100", "s125", "s150", "s200", "s300" };
    for (int si = 0; si < 5; si++) {
        astra_fixed sc = scales[si];
        char cid[64];
        const char *tag = tags[si];
        /* Helper to build "<prefix>-<tag>" without libc. */
        #define MK_CID(pfx) do { \
            const char *_p = (pfx); int _k = 0; \
            while (*_p && _k < 56) cid[_k++] = *_p++; \
            cid[_k++] = '-'; \
            const char *_t = tag; while (*_t && _k < 63) cid[_k++] = *_t++; \
            cid[_k] = '\0'; \
        } while (0)

        /* 1. Canvas LTR */
        {
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *cv = astra_tree_create_node(&t, ASTRA_ELEM_CANVAS, "CvRoot");
            astra_node_set_size(cv, FX(100), FX(60));
            astra_node *a = make_box(&t, "A", FX(20), FX(12));
            astra_node *b = make_box(&t, "B", FX(30), FX(16));
            astra_node_set_canvas_pos(a, FX(10), FX(8));
            astra_node_set_canvas_pos(b, FX(40), FX(24));
            astra_tree_append_child(&t, cv, a); astra_tree_append_child(&t, cv, b);
            t.root = cv; astra_layout_run(&t, cv, FX(120), FX(80), sc);
            MK_CID("panel-canvas-ltr");
            emit_live_rect(cid, "A", a->absolute_rect.left - cv->absolute_rect.left, a->absolute_rect.top - cv->absolute_rect.top,
                           a->absolute_rect.right - a->absolute_rect.left, a->absolute_rect.bottom - a->absolute_rect.top);
            emit_live_rect(cid, "B", b->absolute_rect.left - cv->absolute_rect.left, b->absolute_rect.top - cv->absolute_rect.top,
                           b->absolute_rect.right - b->absolute_rect.left, b->absolute_rect.bottom - b->absolute_rect.top);
            astra_tree_destroy(&t);
        }
        /* 2. Canvas RTL */
        {
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *cv = astra_tree_create_node(&t, ASTRA_ELEM_CANVAS, "CvRtl");
            astra_node_set_size(cv, FX(100), FX(60));
            astra_node_set_flow_direction(cv, ASTRA_FLOW_RTL);
            astra_node *a = make_box(&t, "A", FX(20), FX(12));
            astra_node_set_canvas_pos(a, FX(10), FX(8));
            astra_tree_append_child(&t, cv, a);
            t.root = cv; astra_layout_run(&t, cv, FX(120), FX(80), sc);
            MK_CID("panel-canvas-rtl");
            emit_live_rect(cid, "A", a->absolute_rect.left - cv->absolute_rect.left, a->absolute_rect.top - cv->absolute_rect.top,
                           a->absolute_rect.right - a->absolute_rect.left, a->absolute_rect.bottom - a->absolute_rect.top);
            astra_tree_destroy(&t);
        }
        /* 3. Viewbox Uniform */
        {
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *vb = astra_tree_create_node(&t, ASTRA_ELEM_VIEWBOX, "VbRoot");
            astra_node_set_size(vb, FX(80), FX(60));
            astra_node_set_alignment(vb, ASTRA_ALIGN_START, ASTRA_ALIGN_START);
            astra_node_set_viewbox_stretch(vb, ASTRA_STRETCH_UNIFORM, ASTRA_STRETCH_DIR_BOTH);
            astra_node *ch = make_box(&t, "Ch", FX(20), FX(10));
            astra_tree_append_child(&t, vb, ch);
            t.root = vb; astra_layout_run(&t, vb, FX(120), FX(80), sc);
            astra_transform dev_tr;
            astra_node_device_transform(ch, sc, &dev_tr);
            int64_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            astra_fixed cw = ch->layout_rect.right - ch->layout_rect.left;
            astra_fixed ch_h = ch->layout_rect.bottom - ch->layout_rect.top;
            astra_transform_point_q30(&dev_tr, 0, 0, &x0, &y0);
            astra_transform_point_q30(&dev_tr, astra_fixed_to_q30(cw), astra_fixed_to_q30(ch_h), &x1, &y1);
            /* Convert device-pixel Q30 back to DIPs (16.16) relative to VbRoot to match WinUI TransformToVisual. */
            astra_fixed lx0 = (astra_fixed)((x0 * ASTRA_ONE) / ((int64_t)sc << 14)) - vb->absolute_rect.left;
            astra_fixed ly0 = (astra_fixed)((y0 * ASTRA_ONE) / ((int64_t)sc << 14)) - vb->absolute_rect.top;
            astra_fixed lx1 = (astra_fixed)((x1 * ASTRA_ONE) / ((int64_t)sc << 14)) - vb->absolute_rect.left;
            astra_fixed ly1 = (astra_fixed)((y1 * ASTRA_ONE) / ((int64_t)sc << 14)) - vb->absolute_rect.top;
            MK_CID("panel-viewbox-uniform");
            emit_live_rect(cid, "Ch", lx0, ly0, lx1 - lx0, ly1 - ly0);
            /* 3b. Viewbox Uniform RTL */
            astra_node_set_flow_direction(vb, ASTRA_FLOW_RTL);
            astra_layout_run(&t, vb, FX(120), FX(80), sc);
            astra_node_device_transform(ch, sc, &dev_tr);
            astra_transform_point_q30(&dev_tr, 0, 0, &x0, &y0);
            astra_transform_point_q30(&dev_tr, astra_fixed_to_q30(cw), astra_fixed_to_q30(ch_h), &x1, &y1);
            lx0 = (astra_fixed)((x0 * ASTRA_ONE) / ((int64_t)sc << 14)) - vb->absolute_rect.left;
            ly0 = (astra_fixed)((y0 * ASTRA_ONE) / ((int64_t)sc << 14)) - vb->absolute_rect.top;
            lx1 = (astra_fixed)((x1 * ASTRA_ONE) / ((int64_t)sc << 14)) - vb->absolute_rect.left;
            ly1 = (astra_fixed)((y1 * ASTRA_ONE) / ((int64_t)sc << 14)) - vb->absolute_rect.top;
            MK_CID("panel-viewbox-rtl");
            emit_live_rect(cid, "Ch", lx0, ly0, lx1 - lx0, ly1 - ly0);
            astra_tree_destroy(&t);
        }
        /* 4. RelativePanel LTR + RTL */
        {
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *rp = astra_tree_create_node(&t, ASTRA_ELEM_RELATIVE_PANEL, "RpRoot");
            astra_node_set_size(rp, FX(120), FX(80));
            astra_node_set_padding(rp, (astra_thickness){ FX(4), FX(5), FX(4), FX(5) });
            astra_node_set_border_thickness(rp, (astra_thickness){ FX(2), FX(3), FX(2), FX(3) });
            astra_node *a = make_box(&t, "Alpha", FX(30), FX(20));
            astra_node *b = make_box(&t, "Beta", FX(25), FX(15));
            astra_node_set_relative_target(a, ASTRA_REL_RIGHT_OF, "Beta");
            astra_node_set_relative_target(a, ASTRA_REL_ALIGN_TOP, "Beta");
            astra_node_set_relative_panel_flags(b, ASTRA_REL_PANEL_LEFT | ASTRA_REL_PANEL_TOP);
            astra_tree_append_child(&t, rp, a); astra_tree_append_child(&t, rp, b);
            t.root = rp; astra_layout_run(&t, rp, FX(140), FX(90), sc);
            MK_CID("panel-relative-ltr");
            emit_live_rect(cid, "Beta", b->absolute_rect.left - rp->absolute_rect.left, b->absolute_rect.top - rp->absolute_rect.top,
                           b->absolute_rect.right - b->absolute_rect.left, b->absolute_rect.bottom - b->absolute_rect.top);
            emit_live_rect(cid, "Alpha", a->absolute_rect.left - rp->absolute_rect.left, a->absolute_rect.top - rp->absolute_rect.top,
                           a->absolute_rect.right - a->absolute_rect.left, a->absolute_rect.bottom - a->absolute_rect.top);
            astra_node_set_flow_direction(rp, ASTRA_FLOW_RTL);
            astra_layout_run(&t, rp, FX(140), FX(90), sc);
            MK_CID("panel-relative-rtl");
            emit_live_rect(cid, "Beta", b->absolute_rect.left - rp->absolute_rect.left, b->absolute_rect.top - rp->absolute_rect.top,
                           b->absolute_rect.right - b->absolute_rect.left, b->absolute_rect.bottom - b->absolute_rect.top);
            emit_live_rect(cid, "Alpha", a->absolute_rect.left - rp->absolute_rect.left, a->absolute_rect.top - rp->absolute_rect.top,
                           a->absolute_rect.right - a->absolute_rect.left, a->absolute_rect.bottom - a->absolute_rect.top);
            astra_tree_destroy(&t);
        }
        /* 5. VariableSizedWrapGrid spans LTR + RTL */
        {
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *vg = astra_tree_create_node(&t, ASTRA_ELEM_VARIABLE_SIZED_WRAP_GRID, "VgRoot");
            astra_node_set_size(vg, FX(100), FX(60));
            astra_node_set_wrap_grid(vg, ASTRA_ORIENT_HORIZONTAL, FX(20), FX(15), 4);
            astra_node *c0 = make_box(&t, "C0", ASTRA_FIXED_AUTO, ASTRA_FIXED_AUTO);
            astra_node_set_alignment(c0, ASTRA_ALIGN_STRETCH, ASTRA_ALIGN_STRETCH);
            astra_node_set_vswg_span(c0, 2, 2);
            astra_node *c1 = make_box(&t, "C1", ASTRA_FIXED_AUTO, ASTRA_FIXED_AUTO);
            astra_node_set_alignment(c1, ASTRA_ALIGN_STRETCH, ASTRA_ALIGN_STRETCH);
            astra_node_set_vswg_span(c1, 1, 1);
            astra_tree_append_child(&t, vg, c0); astra_tree_append_child(&t, vg, c1);
            t.root = vg; astra_layout_run(&t, vg, FX(140), FX(90), sc);
            MK_CID("panel-vswg-spans");
            emit_live_rect(cid, "C0", c0->absolute_rect.left - vg->absolute_rect.left, c0->absolute_rect.top - vg->absolute_rect.top,
                           c0->absolute_rect.right - c0->absolute_rect.left, c0->absolute_rect.bottom - c0->absolute_rect.top);
            emit_live_rect(cid, "C1", c1->absolute_rect.left - vg->absolute_rect.left, c1->absolute_rect.top - vg->absolute_rect.top,
                           c1->absolute_rect.right - c1->absolute_rect.left, c1->absolute_rect.bottom - c1->absolute_rect.top);
            astra_node_set_flow_direction(vg, ASTRA_FLOW_RTL);
            astra_layout_run(&t, vg, FX(140), FX(90), sc);
            MK_CID("panel-vswg-rtl");
            emit_live_rect(cid, "C0", c0->absolute_rect.left - vg->absolute_rect.left, c0->absolute_rect.top - vg->absolute_rect.top,
                           c0->absolute_rect.right - c0->absolute_rect.left, c0->absolute_rect.bottom - c0->absolute_rect.top);
            emit_live_rect(cid, "C1", c1->absolute_rect.left - vg->absolute_rect.left, c1->absolute_rect.top - vg->absolute_rect.top,
                           c1->absolute_rect.right - c1->absolute_rect.left, c1->absolute_rect.bottom - c1->absolute_rect.top);
            astra_tree_destroy(&t);
        }
        /* 6. ItemsStackPanel unequal heights (>=40 so ListViewItem MinHeight does not pad) */
        {
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *isp = astra_tree_create_node(&t, ASTRA_ELEM_ITEMS_STACK_PANEL, "LvRoot");
            astra_node_set_size(isp, FX(120), FX(140));
            astra_node *r0 = make_box(&t, "Row0", FX(80), FX(44));
            astra_node *r1 = make_box(&t, "Row1", FX(80), FX(64));
            astra_tree_append_child(&t, isp, r0); astra_tree_append_child(&t, isp, r1);
            t.root = isp; astra_layout_run(&t, isp, FX(140), FX(160), sc);
            MK_CID("panel-items-stack");
            emit_live_rect(cid, "Row0", r0->absolute_rect.left - isp->absolute_rect.left, r0->absolute_rect.top - isp->absolute_rect.top,
                           r0->absolute_rect.right - r0->absolute_rect.left, r0->absolute_rect.bottom - r0->absolute_rect.top);
            emit_live_rect(cid, "Row1", r1->absolute_rect.left - isp->absolute_rect.left, r1->absolute_rect.top - isp->absolute_rect.top,
                           r1->absolute_rect.right - r1->absolute_rect.left, r1->absolute_rect.bottom - r1->absolute_rect.top);
            astra_tree_destroy(&t);
        }
        /* 7. ItemsWrapGrid 3-item wrap (2 per row in 110 DIP width, 44x44 cells matching GridViewItem content) */
        {
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *iwg = astra_tree_create_node(&t, ASTRA_ELEM_ITEMS_WRAP_GRID, "GvRoot");
            astra_node_set_size(iwg, FX(110), FX(120));
            astra_node_set_wrap_grid(iwg, ASTRA_ORIENT_HORIZONTAL, FX(44), FX(44), 2);
            astra_node *g0 = make_box(&t, "G0", FX(44), FX(44));
            astra_node *g1 = make_box(&t, "G1", FX(44), FX(44));
            astra_node *g2 = make_box(&t, "G2", FX(44), FX(44));
            astra_tree_append_child(&t, iwg, g0); astra_tree_append_child(&t, iwg, g1); astra_tree_append_child(&t, iwg, g2);
            t.root = iwg; astra_layout_run(&t, iwg, FX(120), FX(110), sc);
            MK_CID("panel-items-wrap");
            emit_live_rect(cid, "G0", g0->absolute_rect.left - iwg->absolute_rect.left, g0->absolute_rect.top - iwg->absolute_rect.top,
                           g0->absolute_rect.right - g0->absolute_rect.left, g0->absolute_rect.bottom - g0->absolute_rect.top);
            emit_live_rect(cid, "G1", g1->absolute_rect.left - iwg->absolute_rect.left, g1->absolute_rect.top - iwg->absolute_rect.top,
                           g1->absolute_rect.right - g1->absolute_rect.left, g1->absolute_rect.bottom - g1->absolute_rect.top);
            emit_live_rect(cid, "G2", g2->absolute_rect.left - iwg->absolute_rect.left, g2->absolute_rect.top - iwg->absolute_rect.top,
                           g2->absolute_rect.right - g2->absolute_rect.left, g2->absolute_rect.bottom - g2->absolute_rect.top);
            astra_tree_destroy(&t);
        }
        #undef MK_CID
    }
}

int astra_main(void) {
    heap_ctx hctx = { GetProcessHeap(), 0u, 0u };
    astra_allocator alloc = { h_alloc, h_realloc, h_free, &hctx };

    if (has_arg_w(GetCommandLineW(), "--live-dump")) {
        run_live_dump(alloc);
        return (hctx.used == 0u) ? 0 : 2;
    }

    /* 1. Canvas: 5-scale positioning, same-size mutation & reversal, stable Z-order paint & hit-test. */
    {
        astra_tree t;
        astra_tree_init(&t, alloc);
        astra_node *cv = astra_tree_create_node(&t, ASTRA_ELEM_CANVAS, "Cv");
        astra_node *a = make_box(&t, "A", FX(20), FX(20));
        astra_node *b = make_box(&t, "B", FX(20), FX(20));
        astra_node *c = make_box(&t, "C", FX(20), FX(20));
        astra_node_set_canvas_pos(a, FX(10), FX(10));
        astra_node_set_canvas_pos(b, FX(15), FX(15));
        astra_node_set_canvas_pos(c, FX(15), FX(15));
        astra_node_set_canvas_z(a, 5);
        astra_node_set_canvas_z(b, 2);
        astra_node_set_canvas_z(c, 2);
        astra_tree_append_child(&t, cv, a);
        astra_tree_append_child(&t, cv, b);
        astra_tree_append_child(&t, cv, c);
        t.root = cv;

        astra_layout_run(&t, cv, FX(100), FX(100), ASTRA_ONE);
        CHECK(a->absolute_rect.left == FX(10) && a->absolute_rect.top == FX(10), "Canvas A at (10,10)");
        astra_node *order[3];
        CHECK(astra_node_paint_order(cv, order, 3u) == 3u && order[0] == b && order[1] == c && order[2] == a,
              "Canvas paint order sorts ascending by ZIndex preserving tie insertion order (B, C, A)");
        astra_node *hit = astra_input_hit_test(cv, ASTRA_ONE, FX(18), FX(18), NULL, NULL);
        CHECK(hit == a, "Canvas hit-test picks highest ZIndex (A) at overlap (18,18)");

        /* Finding #11: visible pixel proof using astra_node_paint_order before and after ZIndex flip! */
        uint32_t pix[40 * 40];
        astra_palette pal;
        for (size_t pi = 0; pi < sizeof(pal); pi++) ((uint8_t *)&pal)[pi] = 0;
        astra_surface surf = { pix, 40, 40, 40, pal, ASTRA_ONE, NULL, NULL, NULL };
        for (int pi = 0; pi < 40 * 40; pi++) pix[pi] = 0u;
        for (uint32_t oi = 0; oi < 3u; oi++) {
            uint32_t col = (order[oi] == a) ? 0xFFFF0000u : ((order[oi] == b) ? 0xFF0000FFu : 0xFF00FF00u);
            astra_fill_argb(&surf, order[oi]->absolute_rect, (astra_radii){0, 0, 0, 0}, col);
        }
        CHECK(pix[18 * 40 + 18] == 0x00FF0000u, "Canvas overlap pixel (18,18) is Red (A) before ZIndex flip");

        /* Raise B above A on the existing tree and verify paint order, visible pixel, and hit target ALL flip! */
        astra_node_set_canvas_z(b, 10);
        CHECK(astra_node_paint_order(cv, order, 3u) == 3u && order[0] == c && order[1] == a && order[2] == b,
              "Canvas paint order updates to (C, A, B) after ZIndex mutation");
        for (int pi = 0; pi < 40 * 40; pi++) pix[pi] = 0u;
        for (uint32_t oi = 0; oi < 3u; oi++) {
            uint32_t col = (order[oi] == a) ? 0xFFFF0000u : ((order[oi] == b) ? 0xFF0000FFu : 0xFF00FF00u);
            astra_fill_argb(&surf, order[oi]->absolute_rect, (astra_radii){0, 0, 0, 0}, col);
        }
        CHECK(pix[18 * 40 + 18] == 0x000000FFu, "Canvas overlap pixel (18,18) flips to Blue (B) after ZIndex flip");
        hit = astra_input_hit_test(cv, ASTRA_ONE, FX(18), FX(18), NULL, NULL);
        CHECK(hit == b, "Canvas hit-test picks newly raised B at overlap (18,18)");

        /* Move A and reverse at same size (must invalidate cached arrange). */
        astra_node_set_canvas_pos(a, FX(40), FX(30));
        astra_layout_run(&t, cv, FX(100), FX(100), ASTRA_ONE);
        CHECK(a->absolute_rect.left == FX(40) && a->absolute_rect.top == FX(30), "Canvas move updates at same size");
        astra_node_set_canvas_pos(a, FX(10), FX(10));
        astra_layout_run(&t, cv, FX(100), FX(100), ASTRA_ONE);
        CHECK(a->absolute_rect.left == FX(10) && a->absolute_rect.top == FX(10), "Canvas move reversal restores (10,10)");

        astra_tree_destroy(&t);
    }

    /* 2. Viewbox: Stretch/StretchDirection, zero-size axis, second-child refusal, distinct transform + child RenderTransform + damage + hit-test. */
    {
        astra_tree t;
        astra_tree_init(&t, alloc);
        astra_node *vb = astra_tree_create_node(&t, ASTRA_ELEM_VIEWBOX, "VB");
        astra_node *ch = make_box(&t, "Ch", FX(20), FX(10));
        astra_node *extra = make_box(&t, "Extra", FX(5), FX(5));
        CHECK(astra_tree_append_child(&t, vb, ch), "Viewbox accepts first child");
        CHECK(!astra_tree_append_child(&t, vb, extra), "Viewbox refuses second child");
        astra_tree_destroy_subtree(&t, extra);
        /* Give child its own RenderTransform (translate +2, +3): Viewbox must NOT overwrite or double-scale it! */
        astra_transform ch_tr = astra_transform_translate(FX(2), FX(3));
        astra_node_set_render_transform(ch, &ch_tr, 0, 0);
        t.root = vb;

        astra_node_set_viewbox_stretch(vb, ASTRA_STRETCH_UNIFORM, ASTRA_STRETCH_DIR_BOTH);
        astra_layout_run(&t, vb, FX(80), FX(60), ASTRA_ONE);
        /* Uniform scale of 20x10 into 80x60 = min(4, 6) = 4 -> desired 80x40, child local 20x10, Viewbox scale 4x! */
        CHECK(vb->desired_size.width == FX(80) && vb->desired_size.height == FX(40),
              "Viewbox Uniform 20x10 in 80x60 measures 80x40");
        CHECK(ch->absolute_rect.right - ch->absolute_rect.left == FX(20) && ch->has_render_transform,
              "Viewbox preserves child local size and child RenderTransform");
        astra_transform dev_tr;
        CHECK(astra_node_device_transform(ch, ASTRA_ONE, &dev_tr), "Viewbox child device transform succeeds");
        int64_t ox = 0, oy = 0;
        CHECK(astra_transform_point_q30(&dev_tr, 0, 0, &ox, &oy) && ox == astra_fixed_to_q30(FX(8)) && oy == astra_fixed_to_q30(FX(12)),
              "Viewbox 4x scales child (2,3) RenderTransform to (8,12)");
        astra_node *hit = astra_input_hit_test(vb, ASTRA_ONE, FX(12), FX(16), NULL, NULL);
        CHECK(hit == ch, "Viewbox hit-test lands on transformed child");

        /* Dirty tracking across Viewbox resize: collect initial, resize to 40x30 (2x), collect old+new damage. */
        astra_dirty_list dl;
        astra_dirty_init(&dl, 100, 100);
        astra_dirty_collect_tree(&dl, &t, vb, ASTRA_ONE);
        astra_dirty_init(&dl, 100, 100);
        astra_layout_run(&t, vb, FX(40), FX(30), ASTRA_ONE);
        astra_dirty_collect_tree(&dl, &t, vb, ASTRA_ONE);
        CHECK(dl.count > 0u, "Viewbox resize produces device-pixel damage for scaled child");

        /* DownOnly prevents upscaling; UpOnly prevents downscaling; zero-size content axis safe. */
        astra_node_set_viewbox_stretch(vb, ASTRA_STRETCH_UNIFORM, ASTRA_STRETCH_DIR_DOWN_ONLY);
        astra_layout_run(&t, vb, FX(80), FX(60), ASTRA_ONE);
        CHECK(vb->desired_size.width == FX(20) && vb->desired_size.height == FX(10),
              "Viewbox DownOnly caps scale at 1.0");
        astra_node_set_size(ch, 0, FX(10));
        astra_node_set_viewbox_stretch(vb, ASTRA_STRETCH_UNIFORM, ASTRA_STRETCH_DIR_BOTH);
        astra_layout_run(&t, vb, FX(80), FX(60), ASTRA_ONE);
        CHECK(vb->desired_size.width == 0 && vb->desired_size.height == 0,
              "Viewbox handles zero-size content axis without division by zero");

        /* Remove child clears has_viewbox_transform cleanly. */
        CHECK(astra_tree_remove_child(&t, vb, ch) && !vb->has_viewbox_transform,
              "Removing Viewbox child clears has_viewbox_transform");
        astra_tree_destroy_subtree(&t, ch);
        astra_tree_destroy(&t);

        /* Finding #4: RTL 80x40 Viewbox with 20x10 child at 4x uniform scale stays inside [0, 80) and is hit-testable! */
        astra_tree trtl;
        astra_tree_init(&trtl, alloc);
        astra_node *vbr = astra_tree_create_node(&trtl, ASTRA_ELEM_VIEWBOX, "VBRTL");
        astra_node *chr = make_box(&trtl, "ChRTL", FX(20), FX(10));
        astra_node_set_viewbox_stretch(vbr, ASTRA_STRETCH_UNIFORM, ASTRA_STRETCH_DIR_BOTH);
        astra_node_set_flow_direction(vbr, ASTRA_FLOW_RTL);
        astra_tree_append_child(&trtl, vbr, chr);
        trtl.root = vbr;
        astra_layout_run(&trtl, vbr, FX(80), FX(40), ASTRA_ONE);
        astra_transform rtl_tr;
        CHECK(astra_node_device_transform(chr, ASTRA_ONE, &rtl_tr), "RTL Viewbox device transform succeeds");
        int64_t rx0 = 0, ry0 = 0, rx1 = 0, ry1 = 0;
        CHECK(astra_transform_point_q30(&rtl_tr, 0, 0, &rx0, &ry0) &&
              astra_transform_point_q30(&rtl_tr, astra_fixed_to_q30(FX(20)), astra_fixed_to_q30(FX(10)), &rx1, &ry1) &&
              rx0 == 0 && rx1 == astra_fixed_to_q30(FX(80)) && ry0 == 0 && ry1 == astra_fixed_to_q30(FX(40)),
              "RTL Viewbox 4x scales 20x10 child inside [0,80)x[0,40) without 4x-multiplying an unscaled mirror offset");
        CHECK(astra_input_hit_test(vbr, ASTRA_ONE, FX(10), FX(10), NULL, NULL) == chr,
              "RTL Viewbox hit-test inside [0,80) hits scaled child");
        astra_tree_destroy(&trtl);
    }

    /* 3. UniformGrid: 5 scales, padding, FirstColumn, spacing, overflow, same-size mutation + oracle dump. */
    {
        static const astra_fixed scales[5] = { ASTRA_ONE, (5 * ASTRA_ONE) / 4, (3 * ASTRA_ONE) / 2, 2 * ASTRA_ONE, 3 * ASTRA_ONE };
        for (int si = 0; si < 5; si++) {
            astra_tree t;
            astra_tree_init(&t, alloc);
            astra_node *ug = astra_tree_create_node(&t, ASTRA_ELEM_UNIFORM_GRID, "UG");
            astra_node_set_uniform_grid(ug, 2u, 3u, 1u);
            astra_node_set_grid_spacing(ug, FX(4), FX(6));
            astra_node_set_padding(ug, (astra_thickness){ FX(2), FX(2), FX(2), FX(2) });
            for (int k = 0; k < 6; k++) {
                astra_node *c = make_box(&t, "C", ASTRA_FIXED_AUTO, ASTRA_FIXED_AUTO);
                astra_node_set_alignment(c, ASTRA_ALIGN_STRETCH, ASTRA_ALIGN_STRETCH);
                astra_tree_append_child(&t, ug, c);
            }
            t.root = ug;
            astra_layout_run(&t, ug, FX(120), FX(60), scales[si]);
            write_str(STD_OUTPUT_HANDLE, "UGRID ");
            write_i64(STD_OUTPUT_HANDLE, scales[si]);
            for (uint32_t k = 0; k < ug->child_count; k++) {
                astra_rect r = ug->children[k]->absolute_rect;
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, r.left);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, r.top);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, r.right);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, r.bottom);
            }
            write_str(STD_OUTPUT_HANDLE, "\n");
            /* Child 5 (6th child with FirstColumn=1 in 2x3=6 grid -> slot 6 >= 6) overflows to empty rect. */
            CHECK(ug->children[5]->absolute_rect.right == ug->children[5]->absolute_rect.left,
                  "UniformGrid overflow child beyond Rows*Columns gets empty rect");
            astra_tree_destroy(&t);
        }

        /* Finding #9: UniformGrid overflow hides descendant from hit-test and restores cleanly at same size! */
        {
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *ug = astra_tree_create_node(&t, ASTRA_ELEM_UNIFORM_GRID, "UGOvf");
            astra_node_set_uniform_grid(ug, 2u, 2u, 0u);
            astra_node *cells[4];
            for (int k = 0; k < 4; k++) {
                cells[k] = make_box(&t, "C", ASTRA_FIXED_AUTO, ASTRA_FIXED_AUTO);
                astra_node_set_alignment(cells[k], ASTRA_ALIGN_STRETCH, ASTRA_ALIGN_STRETCH);
                astra_tree_append_child(&t, ug, cells[k]);
            }
            astra_node *leaf = make_box(&t, "Leaf", FX(20), FX(20));
            astra_tree_append_child(&t, cells[3], leaf);
            t.root = ug;
            astra_layout_run(&t, ug, FX(100), FX(100), ASTRA_ONE);
            CHECK(astra_input_hit_test(ug, ASTRA_ONE, FX(60), FX(60), NULL, NULL) == leaf,
                  "UniformGrid cell 3 descendant is hit-testable before overflow");
            /* Shrink to 1x2 -> cell 3 overflows and must NOT receive hits via stale descendant rect! */
            astra_node_set_uniform_grid(ug, 1u, 2u, 0u);
            astra_layout_run(&t, ug, FX(100), FX(100), ASTRA_ONE);
            CHECK(cells[3]->layout_overflowed &&
                  astra_input_hit_test(ug, ASTRA_ONE, FX(60), FX(60), NULL, NULL) != leaf &&
                  astra_input_hit_test(ug, ASTRA_ONE, FX(60), FX(60), NULL, NULL) != cells[3],
                  "UniformGrid overflowed child and its descendant are excluded from hit-testing");
            /* Restore 2x2 at exact same size -> cell 3 reappears with valid rect and hit-test works again! */
            astra_node_set_uniform_grid(ug, 2u, 2u, 0u);
            astra_layout_run(&t, ug, FX(100), FX(100), ASTRA_ONE);
            CHECK(!cells[3]->layout_overflowed &&
                  cells[3]->absolute_rect.left == FX(50) && cells[3]->absolute_rect.top == FX(50) &&
                  astra_input_hit_test(ug, ASTRA_ONE, FX(60), FX(60), NULL, NULL) == leaf,
                  "UniformGrid restored child reappears cleanly at the exact same size");
            astra_tree_destroy(&t);
        }

        /* Finding #13: 65536x65536 UniformGrid with 1 child does not overflow 32-bit capacity. */
        {
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *ug = astra_tree_create_node(&t, ASTRA_ELEM_UNIFORM_GRID, "UGHuge");
            astra_node_set_uniform_grid(ug, 65536u, 65536u, 0u);
            astra_node *c0 = make_box(&t, "C0", FX(10), FX(10));
            astra_tree_append_child(&t, ug, c0);
            t.root = ug;
            astra_layout_run(&t, ug, FX(100), FX(100), ASTRA_ONE);
            CHECK(!c0->layout_overflowed, "UniformGrid 65536x65536 with 1 child does not overflow uint32 capacity");
            astra_tree_destroy(&t);
        }
    }

    /* 4. WrapPanel: 200 random children + narrower arrange reflow + collapsed last child + vertical orientation. */
    {
        uint32_t seed = 0x57524150u;
        astra_tree t;
        astra_tree_init(&t, alloc);
        astra_node *wp = astra_tree_create_node(&t, ASTRA_ELEM_WRAP_PANEL, "WP200");
        astra_node_set_wrap_panel(wp, ASTRA_ORIENT_HORIZONTAL, FX(4), FX(6), ASTRA_WRAP_STRETCH_NONE);
        astra_node_set_padding(wp, (astra_thickness){ FX(5), FX(3), FX(5), FX(3) });
        for (int i = 0; i < 200; i++) {
            int w = 10 + (int)(rng_next(&seed) % 45u);
            int h = 8 + (int)(rng_next(&seed) % 24u);
            astra_node *ch = make_box(&t, "W", FX(w), FX(h));
            if ((i % 19) == 7) astra_node_set_visibility(ch, ASTRA_VIS_COLLAPSED);
            astra_tree_append_child(&t, wp, ch);
        }
        t.root = wp;
        astra_layout_run(&t, wp, FX(180), FX(4000), ASTRA_ONE);
        for (uint32_t i = 0; i < wp->child_count; i++) {
            astra_node *ch = wp->children[i];
            write_str(STD_OUTPUT_HANDLE, "WRAP200 ");
            write_i64(STD_OUTPUT_HANDLE, (int64_t)i);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, (int64_t)ch->visibility);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->width);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->height);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->absolute_rect.left);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->absolute_rect.top);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->absolute_rect.right);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->absolute_rect.bottom);
            write_str(STD_OUTPUT_HANDLE, "\n");
        }
        /* Narrower arrange reflow across all five scales (100/125/150/200/300%): measure at 180, arrange at 90. */
        static const astra_fixed wrap_scales[5] = {
            ASTRA_ONE, ASTRA_ONE + ASTRA_ONE / 4, ASTRA_ONE + ASTRA_ONE / 2, 2 * ASTRA_ONE, 3 * ASTRA_ONE
        };
        for (int si = 0; si < 5; si++) {
            astra_fixed sc = wrap_scales[si];
            astra_tree_invalidate_measure(wp);
            (void)astra_layout_measure(&t, wp, (astra_size){ FX(180), FX(4000) }, sc);
            astra_layout_arrange(&t, wp, (astra_rect){ 0, 0, FX(90), FX(4000) }, sc);
            CHECK(wp->children[2]->absolute_rect.top > FX(3), "WrapPanel reflows on narrower arrange width");
            for (uint32_t i = 0; i < wp->child_count; i++) {
                astra_node *ch = wp->children[i];
                write_str(STD_OUTPUT_HANDLE, "WRAP5 ");
                write_i64(STD_OUTPUT_HANDLE, (int64_t)sc);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, (int64_t)i);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, (int64_t)ch->visibility);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->width);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->height);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->absolute_rect.left);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->absolute_rect.top);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->absolute_rect.right);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, ch->absolute_rect.bottom);
                write_str(STD_OUTPUT_HANDLE, "\n");
            }
        }
        astra_tree_destroy(&t);

        /* Collapsed final child with ItemsStretch=Last must NOT stretch penultimate child (pinned WrapPanel.cpp:144). */
        astra_tree t2;
        astra_tree_init(&t2, alloc);
        astra_node *wp2 = astra_tree_create_node(&t2, ASTRA_ELEM_WRAP_PANEL, "WPColLast");
        astra_node_set_wrap_panel(wp2, ASTRA_ORIENT_HORIZONTAL, FX(4), FX(4), ASTRA_WRAP_STRETCH_LAST);
        astra_node *c0 = make_box(&t2, "C0", FX(20), FX(10));
        astra_node *c1 = make_box(&t2, "C1", FX(20), FX(10));
        astra_node_set_visibility(c1, ASTRA_VIS_COLLAPSED);
        astra_tree_append_child(&t2, wp2, c0);
        astra_tree_append_child(&t2, wp2, c1);
        t2.root = wp2;
        astra_layout_run(&t2, wp2, FX(100), FX(40), ASTRA_ONE);
        CHECK((c0->absolute_rect.right - c0->absolute_rect.left) == FX(20),
              "WrapPanel ItemsStretch=Last with collapsed final child keeps C0 unstretched at 20");
        astra_tree_destroy(&t2);

        /* Finding #8: pinned WrapPanel.cpp:46,124,129 (trailing spacing in desired width, ItemsStretch=Last ignores trailing pad, wider arrange keeps wrap). */
        {
            astra_tree t3; astra_tree_init(&t3, alloc);
            astra_node *wp3 = astra_tree_create_node(&t3, ASTRA_ELEM_WRAP_PANEL, "WPExact");
            astra_node_set_wrap_panel(wp3, ASTRA_ORIENT_HORIZONTAL, FX(4), FX(4), ASTRA_WRAP_STRETCH_NONE);
            astra_node *one = make_box(&t3, "One", FX(20), FX(10));
            astra_tree_append_child(&t3, wp3, one);
            t3.root = wp3;
            astra_layout_measure(&t3, wp3, (astra_size){ FX(100), FX(40) }, ASTRA_ONE);
            CHECK(wp3->desired_size.width == FX(24), "WrapPanel 20-unit child with ItemSpacing=4 reports desired width 24");

            /* Wider arrange preserves measured wrap width instead of unwrapping rows. */
            astra_node *two = make_box(&t3, "Two", FX(20), FX(10));
            astra_node *three = make_box(&t3, "Three", FX(20), FX(10));
            astra_tree_append_child(&t3, wp3, two);
            astra_tree_append_child(&t3, wp3, three);
            astra_layout_measure(&t3, wp3, (astra_size){ FX(50), FX(100) }, ASTRA_ONE);
            astra_layout_arrange(&t3, wp3, (astra_rect){ 0, 0, FX(200), FX(100) }, ASTRA_ONE);
            CHECK(three->absolute_rect.top > 0, "WrapPanel wider arrange preserves measured row break");
            astra_tree_destroy(&t3);
        }
    }

    /* 5. RelativePanel: forward refs, chrome padding/border, cycle refusal by name, missing target, destroy safety, recovery. */
    {
        astra_tree t;
        astra_tree_init(&t, alloc);
        astra_node *rp = astra_tree_create_node(&t, ASTRA_ELEM_RELATIVE_PANEL, "RP");
        astra_node_set_border_thickness(rp, (astra_thickness){ FX(2), FX(3), FX(2), FX(3) });
        astra_node_set_padding(rp, (astra_thickness){ FX(4), FX(5), FX(4), FX(5) });
        astra_node *a = make_box(&t, "Alpha", FX(30), FX(20));
        astra_node *b = make_box(&t, "Beta", FX(25), FX(15));
        /* Forward reference: Alpha is RightOf Beta (defined after Alpha). */
        astra_node_set_relative_target(a, ASTRA_REL_RIGHT_OF, "Beta");
        astra_node_set_relative_panel_flags(b, ASTRA_REL_PANEL_LEFT | ASTRA_REL_PANEL_TOP);
        astra_tree_append_child(&t, rp, a);
        astra_tree_append_child(&t, rp, b);
        t.root = rp;

        astra_layout_run(&t, rp, FX(120), FX(80), ASTRA_ONE);
        CHECK(astra_layout_last_error(&t, NULL) == ASTRA_LAYOUT_OK, "RelativePanel valid forward ref succeeds");
        CHECK(b->absolute_rect.left == FX(6) && b->absolute_rect.top == FX(8) &&
              a->absolute_rect.left == FX(31) && a->absolute_rect.top == FX(8),
              "RelativePanel honors border+padding chrome (6,8) and forward RightOf");

        /* Introduce a cycle: Beta RightOf Alpha -> must refuse with ASTRA_LAYOUT_ERR_CYCLE and offending name! */
        astra_node_set_relative_target(b, ASTRA_REL_RIGHT_OF, "Alpha");
        astra_layout_run(&t, rp, FX(120), FX(80), ASTRA_ONE);
        const char *err_name = NULL;
        CHECK(astra_layout_last_error(&t, &err_name) == ASTRA_LAYOUT_ERR_CYCLE &&
              (s_eq(err_name, "Alpha") || s_eq(err_name, "Beta")),
              "RelativePanel refuses circular relation by exact node name");
        CHECK(rp->measure_dirty, "RelativePanel cycle leaves measure_dirty set and skips arrange");

        /* Recover by clearing Beta's cyclic constraint at the exact same size! */
        astra_node_set_relative_target(b, ASTRA_REL_RIGHT_OF, NULL);
        astra_layout_run(&t, rp, FX(120), FX(80), ASTRA_ONE);
        CHECK(astra_layout_last_error(&t, NULL) == ASTRA_LAYOUT_OK && !rp->measure_dirty &&
              a->absolute_rect.left == FX(31),
              "RelativePanel recovers cleanly at the same size after fixing cycle");

        /* Destroy referenced sibling Beta -> Alpha now has missing target (no dangling pointer!). */
        astra_tree_destroy_subtree(&t, b);
        astra_layout_run(&t, rp, FX(120), FX(80), ASTRA_ONE);
        CHECK(astra_layout_last_error(&t, &err_name) == ASTRA_LAYOUT_ERR_MISSING_TARGET && s_eq(err_name, "Beta"),
              "RelativePanel reports missing target 'Beta' safely after sibling destruction");
        astra_tree_destroy(&t);

        /* Finding #5: Auto-sized RelativePanel desired size is maxX - minX (20, NOT 100!). */
        /* Finding #12: RelativePanel copies caller target string into node storage (overwriting stack buffer is safe). */
        {
            astra_tree t2; astra_tree_init(&t2, alloc);
            astra_node *rp2 = astra_tree_create_node(&t2, ASTRA_ELEM_RELATIVE_PANEL, "RPAuto");
            astra_node *rchild = make_box(&t2, "RChild", FX(20), FX(15));
            astra_node_set_relative_panel_flags(rchild, ASTRA_REL_PANEL_RIGHT | ASTRA_REL_PANEL_BOTTOM);
            astra_tree_append_child(&t2, rp2, rchild);
            t2.root = rp2;
            astra_layout_measure(&t2, rp2, (astra_size){ FX(100), FX(80) }, ASTRA_ONE);
            CHECK(rp2->desired_size.width == FX(20) && rp2->desired_size.height == FX(15),
                  "RelativePanel auto-sized right+bottom child reports desired 20x15 (max-min), not 100x80");
            astra_tree_destroy(&t2);

            astra_tree t3; astra_tree_init(&t3, alloc);
            astra_node *rp3 = astra_tree_create_node(&t3, ASTRA_ELEM_RELATIVE_PANEL, "RPCopy");
            astra_node *x = make_box(&t3, "X", FX(10), FX(10));
            astra_node *y = make_box(&t3, "Y", FX(15), FX(10));
            char tmp_target[16] = { 'Y', '\0' };
            astra_node_set_relative_target(x, ASTRA_REL_RIGHT_OF, tmp_target);
            tmp_target[0] = 'Z'; /* Immediately clobber caller stack buffer! */
            astra_tree_append_child(&t3, rp3, x);
            astra_tree_append_child(&t3, rp3, y);
            t3.root = rp3;
            astra_layout_run(&t3, rp3, FX(100), FX(40), ASTRA_ONE);
            CHECK(astra_layout_last_error(&t3, NULL) == ASTRA_LAYOUT_OK && x->absolute_rect.left == FX(15),
                  "RelativePanel copies target string safely even when caller stack buffer is overwritten");
            astra_tree_destroy(&t3);
        }
    }

    /* 6. VariableSizedWrapGrid: 200 random span lists + auto first-item sizing + oversized/nonpositive clamp + OOM retry. */
    {
        uint32_t seed = 0x56535747u;
        for (int li = 0; li < 200; li++) {
            astra_tree t;
            astra_tree_init(&t, alloc);
            astra_node *vg = astra_tree_create_node(&t, ASTRA_ELEM_VARIABLE_SIZED_WRAP_GRID, "VG");
            astra_orientation ori = (li & 1) ? ASTRA_ORIENT_HORIZONTAL : ASTRA_ORIENT_VERTICAL;
            int32_t max_rc = 3 + (int32_t)(rng_next(&seed) % 4u);
            astra_node_set_wrap_grid(vg, ori, FX(20), FX(15), max_rc);
            int cnt = 4 + (int)(rng_next(&seed) % 8u);
            write_str(STD_OUTPUT_HANDLE, "VSWG200 ");
            write_i64(STD_OUTPUT_HANDLE, li);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, (int64_t)ori);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, max_rc);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, cnt);
            for (int k = 0; k < cnt; k++) {
                astra_node *c = make_box(&t, "V", ASTRA_FIXED_AUTO, ASTRA_FIXED_AUTO);
                astra_node_set_alignment(c, ASTRA_ALIGN_STRETCH, ASTRA_ALIGN_STRETCH);
                int32_t rs = (int32_t)(rng_next(&seed) % 4u); /* includes 0 to test nonpositive clamp */
                int32_t cs = (int32_t)(rng_next(&seed) % 4u);
                if (li == 0 && k == 1) { rs = 9; cs = 9; } /* oversized span > max_rc */
                astra_node_set_vswg_span(c, rs, cs);
                astra_tree_append_child(&t, vg, c);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, rs);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, cs);
            }
            t.root = vg;
            astra_layout_run(&t, vg, FX(200), FX(200), ASTRA_ONE);
            write_str(STD_OUTPUT_HANDLE, " :");
            for (uint32_t k = 0; k < vg->child_count; k++) {
                astra_rect r = vg->children[k]->absolute_rect;
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, r.left);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, r.top);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, r.right);
                write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, r.bottom);
            }
            write_str(STD_OUTPUT_HANDLE, "\n");
            astra_tree_destroy(&t);
        }

        /* Finding #6: Auto first-item sizing (40x30 first item -> item_w=40, item_h=30, NOT divided by 2x2 span!) + OOM retry! */
        heap_ctx octx = { GetProcessHeap(), 0u, 0u };
        astra_allocator oalloc = { h_alloc, h_realloc, h_free, &octx };
        astra_tree t;
        astra_tree_init(&t, oalloc);
        astra_node *vg = astra_tree_create_node(&t, ASTRA_ELEM_VARIABLE_SIZED_WRAP_GRID, "VGOOM");
        astra_node_set_wrap_grid(vg, ASTRA_ORIENT_HORIZONTAL, ASTRA_FIXED_AUTO, ASTRA_FIXED_AUTO, 4);
        astra_node *c0 = make_box(&t, "C0", FX(40), FX(30));
        astra_node_set_vswg_span(c0, 2, 2);
        astra_node *c1 = make_box(&t, "C1", FX(20), FX(15));
        astra_tree_append_child(&t, vg, c0);
        astra_tree_append_child(&t, vg, c1);
        t.root = vg;
        /* Cap memory right at current usage so occupancy map allocation fails cleanly! */
        octx.limit = octx.used;
        astra_layout_run(&t, vg, FX(200), FX(200), ASTRA_ONE);
        CHECK(astra_layout_last_error(&t, NULL) == ASTRA_LAYOUT_ERR_OOM && vg->measure_dirty,
              "VSWG OOM reports ASTRA_LAYOUT_ERR_OOM and leaves measure_dirty without partial cache");
        /* Lift cap and retry on the exact same tree -> succeeds! */
        octx.limit = 0u;
        astra_layout_run(&t, vg, FX(200), FX(200), ASTRA_ONE);
        CHECK(astra_layout_last_error(&t, NULL) == ASTRA_LAYOUT_OK &&
              c1->absolute_rect.left == FX(80) && c1->absolute_rect.top == 0,
              "VSWG recovers on retry after OOM and uses 40x30 auto cell size directly (C1 at x=80)");
        astra_tree_destroy(&t);
        CHECK(octx.used == 0u, "VSWG OOM + retry leaks 0 bytes");

        /* Finding #7: 20-unit cells, 4-col cap, 120 avail, leading 5-col tile -> restored to width 100 (NOT 80)! */
        {
            astra_tree t2; astra_tree_init(&t2, alloc);
            astra_node *vg2 = astra_tree_create_node(&t2, ASTRA_ELEM_VARIABLE_SIZED_WRAP_GRID, "VGLead");
            astra_node_set_wrap_grid(vg2, ASTRA_ORIENT_HORIZONTAL, FX(20), FX(15), 4);
            astra_node *lead = make_box(&t2, "Lead", ASTRA_FIXED_AUTO, ASTRA_FIXED_AUTO);
            astra_node_set_alignment(lead, ASTRA_ALIGN_STRETCH, ASTRA_ALIGN_STRETCH);
            astra_node_set_vswg_span(lead, 1, 5);
            astra_tree_append_child(&t2, vg2, lead);
            t2.root = vg2;
            astra_layout_run(&t2, vg2, FX(120), FX(60), ASTRA_ONE);
            CHECK((lead->absolute_rect.right - lead->absolute_rect.left) == FX(100),
                  "VSWG oversized leading 5-col tile with 4-col cap in 120 avail restores to 100");
            astra_tree_destroy(&t2);
        }

        /* Finding #14: small 1/128-unit cell in 1024-unit slot with 1 tile succeeds without OOM! */
        {
            astra_tree t3; astra_tree_init(&t3, alloc);
            astra_node *vg3 = astra_tree_create_node(&t3, ASTRA_ELEM_VARIABLE_SIZED_WRAP_GRID, "VGSmall");
            astra_node_set_wrap_grid(vg3, ASTRA_ORIENT_HORIZONTAL, ASTRA_ONE / 128, ASTRA_ONE / 128, -1);
            astra_node *one = make_box(&t3, "One", ASTRA_FIXED_AUTO, ASTRA_FIXED_AUTO);
            astra_tree_append_child(&t3, vg3, one);
            t3.root = vg3;
            astra_layout_run(&t3, vg3, FX(1024), FX(1024), ASTRA_ONE);
            CHECK(astra_layout_last_error(&t3, NULL) == ASTRA_LAYOUT_OK,
                  "VSWG 1/128-unit cell in 1024 slot with 1 tile succeeds without OOM");
            astra_tree_destroy(&t3);
        }

        /* Finding #16: HorizontalChildrenAlignment=Center, VerticalChildrenAlignment=End positions tile at (40, 45). */
        {
            astra_tree t4; astra_tree_init(&t4, alloc);
            astra_node *vg4 = astra_tree_create_node(&t4, ASTRA_ELEM_VARIABLE_SIZED_WRAP_GRID, "VGAlign");
            astra_node_set_wrap_grid(vg4, ASTRA_ORIENT_HORIZONTAL, FX(20), FX(15), 4);
            astra_node_set_vswg_children_alignment(vg4, ASTRA_ALIGN_CENTER, ASTRA_ALIGN_END);
            astra_node *tile = make_box(&t4, "Tile", FX(20), FX(15));
            astra_tree_append_child(&t4, vg4, tile);
            t4.root = vg4;
            astra_layout_run(&t4, vg4, FX(100), FX(60), ASTRA_ONE);
            CHECK(tile->absolute_rect.left == FX(40) && tile->absolute_rect.top == FX(45),
                  "VSWG HorizontalChildrenAlignment=Center and VerticalChildrenAlignment=End place tile at (40,45)");
            astra_tree_destroy(&t4);
        }
    }

    /* 7. ItemsStackPanel (unequal containers + group header + GroupPadding) & ItemsWrapGrid. */
    {
        astra_tree t;
        astra_tree_init(&t, alloc);
        astra_node *isp = astra_tree_create_node(&t, ASTRA_ELEM_ITEMS_STACK_PANEL, "ISP");
        astra_node_set_group_padding(isp, (astra_thickness){ FX(6), FX(4), FX(6), FX(8) });
        astra_node *hdr = make_box(&t, "Hdr", FX(80), FX(22));
        astra_node_set_group_header(hdr, true);
        astra_node *r1 = make_box(&t, "R1", FX(80), FX(18));
        astra_node *r2 = make_box(&t, "R2", FX(80), FX(35));
        astra_tree_append_child(&t, isp, hdr);
        astra_tree_append_child(&t, isp, r1);
        astra_tree_append_child(&t, isp, r2);
        t.root = isp;
        astra_layout_run(&t, isp, FX(100), FX(200), ASTRA_ONE);
        /* Finding #10: Hdr gets cross-axis GroupPadding.left=6 (pinned StackingLayoutStrategyImpl.cpp:933). */
        CHECK(hdr->absolute_rect.left == FX(6) && hdr->absolute_rect.top == 0 && hdr->absolute_rect.bottom == FX(22) &&
              r1->absolute_rect.left == FX(6) && r1->absolute_rect.top == FX(26) &&
              r2->absolute_rect.top == FX(44) && r2->absolute_rect.bottom == FX(79) &&
              isp->desired_size.height == FX(87),
              "ItemsStackPanel sizes unequal containers, group headers (with cross-axis GroupPadding), and GroupPadding accurately");
        astra_tree_destroy(&t);

        astra_tree t2;
        astra_tree_init(&t2, alloc);
        astra_node *iwg = astra_tree_create_node(&t2, ASTRA_ELEM_ITEMS_WRAP_GRID, "IWG");
        astra_node_set_wrap_grid(iwg, ASTRA_ORIENT_HORIZONTAL, FX(25), FX(20), 2);
        astra_node_set_group_padding(iwg, (astra_thickness){ FX(4), FX(2), FX(4), FX(2) });
        for (int i = 0; i < 3; i++) {
            astra_node *c = make_box(&t2, "I", FX(25), FX(20));
            astra_tree_append_child(&t2, iwg, c);
        }
        t2.root = iwg;
        astra_layout_run(&t2, iwg, FX(100), FX(100), ASTRA_ONE);
        CHECK(iwg->children[0]->absolute_rect.left == FX(4) && iwg->children[1]->absolute_rect.left == FX(29) &&
              iwg->children[2]->absolute_rect.left == FX(4) && iwg->children[2]->absolute_rect.top == FX(22),
              "ItemsWrapGrid wraps at MaximumRowsOrColumns=2 with GroupPadding");
        astra_tree_destroy(&t2);
    }

    /* 8. RTL mirroring across ALL 8 panels + nested LTR override inside RTL. */
    {
        static const astra_element_kind kinds[8] = {
            ASTRA_ELEM_CANVAS, ASTRA_ELEM_VIEWBOX, ASTRA_ELEM_UNIFORM_GRID, ASTRA_ELEM_WRAP_PANEL,
            ASTRA_ELEM_RELATIVE_PANEL, ASTRA_ELEM_VARIABLE_SIZED_WRAP_GRID, ASTRA_ELEM_ITEMS_WRAP_GRID,
            ASTRA_ELEM_ITEMS_STACK_PANEL
        };
        for (int ki = 0; ki < 8; ki++) {
            astra_tree t;
            astra_tree_init(&t, alloc);
            astra_node *p = astra_tree_create_node(&t, kinds[ki], "P");
            astra_node *c0 = make_box(&t, "C0", FX(20), FX(12));
            if (kinds[ki] == ASTRA_ELEM_CANVAS) astra_node_set_canvas_pos(c0, FX(10), FX(4));
            if (kinds[ki] == ASTRA_ELEM_UNIFORM_GRID) astra_node_set_uniform_grid(p, 1u, 3u, 0u);
            if (kinds[ki] == ASTRA_ELEM_VARIABLE_SIZED_WRAP_GRID || kinds[ki] == ASTRA_ELEM_ITEMS_WRAP_GRID) {
                astra_node_set_wrap_grid(p, ASTRA_ORIENT_HORIZONTAL, FX(20), FX(12), 4);
            }
            astra_tree_append_child(&t, p, c0);
            if (kinds[ki] != ASTRA_ELEM_VIEWBOX) {
                astra_node *c1 = make_box(&t, "C1", FX(30), FX(12));
                if (kinds[ki] == ASTRA_ELEM_CANVAS) astra_node_set_canvas_pos(c1, FX(35), FX(4));
                if (kinds[ki] == ASTRA_ELEM_RELATIVE_PANEL) astra_node_set_relative_target(c1, ASTRA_REL_RIGHT_OF, "C0");
                astra_tree_append_child(&t, p, c1);
            }
            t.root = p;

            astra_node_set_flow_direction(p, ASTRA_FLOW_LTR);
            astra_layout_run(&t, p, FX(100), FX(60), ASTRA_ONE);
            astra_fixed ltr_l = c0->absolute_rect.left;
            astra_fixed ltr_w = c0->absolute_rect.right - c0->absolute_rect.left;
            if (kinds[ki] == ASTRA_ELEM_VIEWBOX) {
                /* Viewbox owns RTL placement in viewbox_transform (device space), not unscaled absolute_rect. */
                astra_transform tr_ltr, tr_rtl;
                int64_t lx0 = 0, ly0 = 0, lx1 = 0, ly1 = 0, rx0 = 0, ry0 = 0, rx1 = 0, ry1 = 0;
                astra_node_device_transform(c0, ASTRA_ONE, &tr_ltr);
                astra_transform_point_q30(&tr_ltr, 0, 0, &lx0, &ly0);
                astra_transform_point_q30(&tr_ltr, astra_fixed_to_q30(FX(20)), astra_fixed_to_q30(FX(12)), &lx1, &ly1);
                astra_node_set_flow_direction(p, ASTRA_FLOW_RTL);
                astra_layout_run(&t, p, FX(100), FX(60), ASTRA_ONE);
                astra_node_device_transform(c0, ASTRA_ONE, &tr_rtl);
                astra_transform_point_q30(&tr_rtl, 0, 0, &rx0, &ry0);
                astra_transform_point_q30(&tr_rtl, astra_fixed_to_q30(FX(20)), astra_fixed_to_q30(FX(12)), &rx1, &ry1);
                int64_t pw_q30 = astra_fixed_to_q30(p->absolute_rect.right - p->absolute_rect.left);
                CHECK(rx0 == pw_q30 - lx1 && rx1 == pw_q30 - lx0,
                      "RTL mirrors Viewbox scaled child device X symmetrically");
            } else {
                astra_node_set_flow_direction(p, ASTRA_FLOW_RTL);
                astra_layout_run(&t, p, FX(100), FX(60), ASTRA_ONE);
                astra_fixed rtl_l = c0->absolute_rect.left;
                astra_fixed pw = p->absolute_rect.right - p->absolute_rect.left;
                CHECK(rtl_l == pw - ltr_l - ltr_w, "RTL mirrors child X symmetrically for every panel");
                CHECK(rtl_l != ltr_l, "RTL asymmetric fixture actually moves C0 (catches missing/double mirror)");
            }
            astra_tree_destroy(&t);
        }

        /* Nested LTR override inside an RTL parent restores LTR child placement. */
        astra_tree t;
        astra_tree_init(&t, alloc);
        astra_node *outer = astra_tree_create_node(&t, ASTRA_ELEM_CANVAS, "OuterRTL");
        astra_node *inner = astra_tree_create_node(&t, ASTRA_ELEM_CANVAS, "InnerLTR");
        astra_node *leaf = make_box(&t, "Leaf", FX(10), FX(10));
        astra_node_set_size(inner, FX(50), FX(30));
        astra_node_set_canvas_pos(inner, FX(10), FX(0));
        astra_node_set_canvas_pos(leaf, FX(5), FX(0));
        astra_node_set_flow_direction(outer, ASTRA_FLOW_RTL);
        astra_node_set_flow_direction(inner, ASTRA_FLOW_LTR);
        astra_tree_append_child(&t, inner, leaf);
        astra_tree_append_child(&t, outer, inner);
        t.root = outer;
        astra_layout_run(&t, outer, FX(100), FX(40), ASTRA_ONE);
        /* Inner in Outer(100) RTL at left=10, w=50 -> inner.abs.left = 100 - 10 - 50 = 40;
           Leaf in Inner(LTR) at left=5 -> leaf.abs.left = 40 + 5 = 45! */
        CHECK(inner->absolute_rect.left == FX(40) && leaf->absolute_rect.left == FX(45),
              "Nested LTR panel inside RTL parent preserves LTR child coordinates");
        astra_tree_destroy(&t);
    }

    /* 9. Completion-review regressions (D01 T01 s16):
          - RelativePanel independent alignment chains desired width
          - RelativePanel >63-byte target name without truncation
          - VariableSizedWrapGrid collapsed child zero auto sizing
          - VariableSizedWrapGrid zero-allocation arrange after measure
          - VariableSizedWrapGrid Stretch justification across multiple tracks
          - WrapPanel five-scale 200-child + narrower-arrange reflow
          - Canvas production paint order via astra_states_draw_tree
          - Mixed-Z 1,000-child Canvas O(N) cached pointer-miss path */
    {
        /* 9a. RelativePanel independent chains: Left(20) and Right(20) offered 100 -> desired width 20 (not 100). */
        astra_tree trp;
        astra_tree_init(&trp, alloc);
        astra_node *rp = astra_tree_create_node(&trp, ASTRA_ELEM_RELATIVE_PANEL, "RPIndep");
        astra_node *lbox = make_box(&trp, "LBox", FX(20), FX(12));
        astra_node *rbox = make_box(&trp, "RBox", FX(20), FX(14));
        astra_node_set_relative_panel_flags(lbox, ASTRA_REL_PANEL_LEFT);
        astra_node_set_relative_panel_flags(rbox, ASTRA_REL_PANEL_RIGHT);
        astra_tree_append_child(&trp, rp, lbox);
        astra_tree_append_child(&trp, rp, rbox);
        trp.root = rp;
        astra_size rpd = astra_layout_measure(&trp, rp, (astra_size){FX(100), FX(60)}, ASTRA_ONE);
        CHECK(rpd.width == FX(20) && rpd.height == FX(14),
              "C1: RelativePanel independent left/right chains measure to max chain width (20, not 100)");

        /* 9b. RelativePanel >63-byte target name resolves full name, not 63-byte prefix sibling. */
        static const char *k_prefix63 =
            "LongRelativePanelSiblingNameThatIsExactlySixtyThreeBytesLong123";
        static const char *k_full80 =
            "LongRelativePanelSiblingNameThatIsExactlySixtyThreeBytesLong123_WithSuffix123456";
        astra_node *spref = make_box(&trp, k_prefix63, FX(10), FX(10));
        astra_node *sfull = make_box(&trp, k_full80, FX(30), FX(10));
        astra_node *sdep = make_box(&trp, "Dep", FX(15), FX(10));
        astra_node_set_relative_target(sdep, ASTRA_REL_RIGHT_OF, k_full80);
        astra_tree_append_child(&trp, rp, spref);
        astra_tree_append_child(&trp, rp, sfull);
        astra_tree_append_child(&trp, rp, sdep);
        astra_layout_run(&trp, rp, FX(100), FX(60), ASTRA_ONE);
        CHECK(sdep->absolute_rect.left == FX(30),
              "C2: RelativePanel target name >63 bytes matches full sibling (x=30, not 63-byte prefix x=10)");
        astra_tree_destroy(&trp);

        /* 9c. VSWG collapsed child 0 determines auto cell size (0), does not pick child 1. */
        astra_tree tv;
        astra_tree_init(&tv, alloc);
        astra_node *vg = astra_tree_create_node(&tv, ASTRA_ELEM_VARIABLE_SIZED_WRAP_GRID, "VGC0");
        astra_node_set_wrap_grid(vg, ASTRA_ORIENT_HORIZONTAL, ASTRA_FIXED_AUTO, ASTRA_FIXED_AUTO, 4);
        astra_node *vc0 = make_box(&tv, "VC0", FX(20), FX(20));
        astra_node *vc1 = make_box(&tv, "VC1", FX(40), FX(30));
        astra_node_set_visibility(vc0, ASTRA_VIS_COLLAPSED);
        astra_tree_append_child(&tv, vg, vc0);
        astra_tree_append_child(&tv, vg, vc1);
        tv.root = vg;
        astra_size vgd = astra_layout_measure(&tv, vg, (astra_size){FX(100), FX(100)}, ASTRA_ONE);
        CHECK(vgd.width == 0 && vgd.height == 0,
              "C3: VSWG auto cell sizing uses collapsed child 0 (0x0), not child 1");

        /* 9d. VSWG zero-allocation arrange after measure + Stretch justification across 2 columns. */
        astra_node_set_visibility(vc0, ASTRA_VIS_VISIBLE);
        astra_node_set_wrap_grid(vg, ASTRA_ORIENT_HORIZONTAL, FX(20), FX(20), 4);
        astra_node_set_vswg_children_alignment(vg, ASTRA_ALIGN_STRETCH, ASTRA_ALIGN_START);
        astra_size vgd2 = astra_layout_measure(&tv, vg, (astra_size){FX(100), FX(60)}, ASTRA_ONE);
        CHECK(vgd2.width == FX(40) && vgd2.height == FX(20), "C4: VSWG measured 2x1 grid");
        /* Force allocator to fail during arrange to prove zero allocation during arrange. */
        size_t saved_limit = hctx.limit;
        hctx.limit = hctx.used;
        astra_layout_arrange(&tv, vg, (astra_rect){0, 0, FX(100), FX(60)}, ASTRA_ONE);
        hctx.limit = saved_limit;
        CHECK(tv.layout_error == ASTRA_LAYOUT_OK &&
              vc0->absolute_rect.left == FX(0) && vc1->absolute_rect.left == FX(80),
              "C4+C5: VSWG arranges with zero allocation and Stretch justifies col 1 to x=80");
        astra_tree_destroy(&tv);

        /* 9e. WrapPanel five-scale (100/125/150/200/300%) 200-child + narrower-arrange reflow check. */
        static const astra_fixed scales5[5] = {
            ASTRA_ONE, ASTRA_ONE + ASTRA_ONE / 4, ASTRA_ONE + ASTRA_ONE / 2, 2 * ASTRA_ONE, 3 * ASTRA_ONE
        };
        for (int si = 0; si < 5; si++) {
            astra_fixed sc = scales5[si];
            astra_tree tw;
            astra_tree_init(&tw, alloc);
            astra_node *wp = astra_tree_create_node(&tw, ASTRA_ELEM_WRAP_PANEL, "WP5");
            astra_node_set_wrap_panel(wp, ASTRA_ORIENT_HORIZONTAL, FX(4), FX(3), ASTRA_WRAP_STRETCH_NONE);
            for (int k = 0; k < 200; k++) {
                astra_node *it = make_box(&tw, "W", FX(15 + (k % 5) * 5), FX(10));
                astra_tree_append_child(&tw, wp, it);
            }
            tw.root = wp;
            astra_size wm = astra_layout_measure(&tw, wp, (astra_size){FX(120), ASTRA_FIXED_INF}, sc);
            astra_layout_arrange(&tw, wp, (astra_rect){0, 0, FX(80), wm.height}, sc);
            /* Narrower arrange (80 vs 120) must reflow children onto more rows without exceeding x=80. */
            astra_fixed max_y_narrow = wp->children[199]->absolute_rect.bottom;
            astra_layout_arrange(&tw, wp, (astra_rect){0, 0, FX(120), wm.height}, sc);
            astra_fixed max_y_wide = wp->children[199]->absolute_rect.bottom;
            CHECK(max_y_narrow > max_y_wide && wp->children[0]->absolute_rect.left == 0,
                  "C7: WrapPanel 200-child narrower arrange reflows at all five scales");
            astra_tree_destroy(&tw);
        }

        /* 9f. Canvas production paint order via astra_states_draw_tree (overlap pixel flips on Canvas.ZIndex). */
        {
            astra_tree tc;
            astra_tree_init(&tc, alloc);
            astra_node *cv = astra_tree_create_node(&tc, ASTRA_ELEM_CANVAS, "CvPaint");
            astra_node *p0 = astra_tree_create_node(&tc, ASTRA_ELEM_PATH, "Red");
            astra_node *p1 = astra_tree_create_node(&tc, ASTRA_ELEM_PATH, "Blue");
            static const astra_template_path_seg box_segs[5] = {
                { .cmd = ASTRA_PATH_MOVE, .x1 = 0, .y1 = 0 },
                { .cmd = ASTRA_PATH_LINE, .x1 = FX(10), .y1 = 0 },
                { .cmd = ASTRA_PATH_LINE, .x1 = FX(10), .y1 = FX(10) },
                { .cmd = ASTRA_PATH_LINE, .x1 = 0, .y1 = FX(10) },
                { .cmd = ASTRA_PATH_CLOSE },
            };
            p0->path_seg_start = 0u; p0->path_seg_count = 5u; p0->path_stretch = ASTRA_STRETCH_FILL;
            p0->path_has_fill = true; p0->path_fill_brush = ASTRA_BRUSH_COUNT; p0->path_fill_argb = 0xFFFF0000u;
            p1->path_seg_start = 0u; p1->path_seg_count = 5u; p1->path_stretch = ASTRA_STRETCH_FILL;
            p1->path_has_fill = true; p1->path_fill_brush = ASTRA_BRUSH_COUNT; p1->path_fill_argb = 0xFF0000FFu;
            astra_node_set_size(p0, FX(20), FX(20));
            astra_node_set_size(p1, FX(20), FX(20));
            astra_node_set_canvas_pos(p0, FX(4), FX(4));
            astra_node_set_canvas_pos(p1, FX(4), FX(4));
            astra_tree_append_child(&tc, cv, p0);
            astra_tree_append_child(&tc, cv, p1);
            tc.root = cv;
            astra_layout_run(&tc, cv, FX(32), FX(32), ASTRA_ONE);

            astra_template_tables tbls = {0};
            tbls.path_segs = box_segs;
            tbls.path_seg_count = 5u;
            astra_state_machine sm;
            astra_palette pal = { .theme = ASTRA_DARK };
            astra_states_init(&sm, ASTRA_TEMPLATE_BUTTON, &pal);
            sm.tables = tbls;
            static uint32_t cbuf[32 * 32];
            for (int i = 0; i < 32 * 32; i++) cbuf[i] = 0xFF000000u;
            astra_surface cs = { cbuf, 32, 32, 32, pal, ASTRA_ONE, NULL, NULL, NULL };
            CHECK(astra_states_draw_tree(&sm, cv, &cs, alloc, 0u), "C8: astra_states_draw_tree initial paint");
            uint32_t px_before = cbuf[12 * 32 + 12];
            astra_node_set_canvas_z(p0, 5);
            for (int i = 0; i < 32 * 32; i++) cbuf[i] = 0xFF000000u;
            CHECK(astra_states_draw_tree(&sm, cv, &cs, alloc, 0u), "C8: astra_states_draw_tree raised-Z paint");
            uint32_t px_after = cbuf[12 * 32 + 12];
            CHECK((px_before & 0x00FFFFFFu) == 0x000000FFu && (px_after & 0x00FFFFFFu) == 0x00FF0000u,
                  "C8: production astra_states_draw_tree flips overlap pixel from Blue to Red on Canvas.ZIndex");
            astra_tree_destroy(&tc);
        }

        /* 9g. Mixed-Z 1,000-child Canvas pointer misses reuse O(N log N) cache in O(N). */
        {
            astra_tree tbig;
            astra_tree_init(&tbig, alloc);
            astra_node *cv = astra_tree_create_node(&tbig, ASTRA_ELEM_CANVAS, "CvBig");
            for (int i = 0; i < 1000; i++) {
                astra_node *b = make_box(&tbig, "B", FX(10), FX(10));
                astra_node_set_canvas_pos(b, FX(10), FX(10));
                if (i == 0) astra_node_set_canvas_z(b, 5);
                astra_tree_append_child(&tbig, cv, b);
            }
            tbig.root = cv;
            astra_layout_run(&tbig, cv, FX(100), FX(100), ASTRA_ONE);
            bool all_miss = true;
            for (int q = 0; q < 20; q++) {
                if (astra_input_hit_test(cv, ASTRA_ONE, FX(90), FX(90), NULL, NULL) != cv) all_miss = false;
            }
            astra_node *top_hit = astra_input_hit_test(cv, ASTRA_ONE, FX(15), FX(15), NULL, NULL);
            CHECK(all_miss && top_hit == cv->children[0] &&
                  cv->paint_order_cache != NULL && !cv->paint_order_dirty,
                  "C9: mixed-Z 1,000-child Canvas caches sorted order and hits raised child 0");
            astra_tree_destroy(&tbig);
        }

        /* 9h. R1-1: Destroying the only lower-Z child in a 3-child Canvas never leaves a stale pointer in paint_order_cache. */
        {
            astra_tree td;
            astra_tree_init(&td, alloc);
            astra_node *cv = astra_tree_create_node(&td, ASTRA_ELEM_CANVAS, "CvDel");
            astra_node *a = make_box(&td, "A", FX(20), FX(20));
            astra_node *b = make_box(&td, "B", FX(20), FX(20));
            astra_node *c = make_box(&td, "C", FX(20), FX(20));
            astra_node_set_canvas_pos(a, FX(0), FX(0));
            astra_node_set_canvas_pos(b, FX(0), FX(0));
            astra_node_set_canvas_pos(c, FX(0), FX(0));
            astra_node_set_canvas_z(a, -1);
            astra_tree_append_child(&td, cv, a);
            astra_tree_append_child(&td, cv, b);
            astra_tree_append_child(&td, cv, c);
            td.root = cv;
            astra_layout_run(&td, cv, FX(40), FX(40), ASTRA_ONE);
            CHECK(astra_input_hit_test(cv, ASTRA_ONE, FX(10), FX(10), NULL, NULL) == c, "R1-1: initial hit selects c");
            astra_tree_destroy_subtree(&td, a);
            /* Two successive traversals after transition to equal-Z must both see only {b, c}, never freed a. */
            uint32_t cn1 = 0u, cn2 = 0u;
            astra_node *const *o1 = astra_node_sorted_children(cv, &cn1);
            astra_node *const *o2 = astra_node_sorted_children(cv, &cn2);
            CHECK(cn1 == 2u && cn2 == 2u && o1[0] == b && o1[1] == c && o2[0] == b && o2[1] == c &&
                  astra_input_hit_test(cv, ASTRA_ONE, FX(10), FX(10), NULL, NULL) == c,
                  "R1-1: equal-Z transition after child deletion never reuses freed child in paint_order_cache");
            astra_tree_destroy(&td);
        }

        /* 9i. R1-2: RelativePanel ignores overridden sibling edges when grouping chains for desired width. */
        {
            astra_tree tov;
            astra_tree_init(&tov, alloc);
            astra_node *rp = astra_tree_create_node(&tov, ASTRA_ELEM_RELATIVE_PANEL, "RPOvr");
            astra_node *a = make_box(&tov, "A", FX(20), FX(10));
            astra_node *b = make_box(&tov, "B", FX(20), FX(10));
            astra_node_set_relative_panel_flags(a, ASTRA_REL_PANEL_RIGHT);
            astra_node_set_relative_panel_flags(b, ASTRA_REL_PANEL_LEFT);
            astra_node_set_relative_target(b, ASTRA_REL_RIGHT_OF, "A"); /* overridden by ASTRA_REL_PANEL_LEFT */
            astra_tree_append_child(&tov, rp, a);
            astra_tree_append_child(&tov, rp, b);
            tov.root = rp;
            astra_size od = astra_layout_measure(&tov, rp, (astra_size){FX(100), FX(40)}, ASTRA_ONE);
            CHECK(od.width == FX(20), "R1-2: RelativePanel ignores overridden RightOf=A so desired width is 20, not 100");
            astra_tree_destroy(&tov);
        }

        /* 9j. R1-3: Mixed-Z Canvas OOM fails astra_states_draw_tree cleanly and keeps exact Z-order in hit_test. */
        {
            astra_tree toom;
            astra_tree_init(&toom, alloc);
            astra_node *cv = astra_tree_create_node(&toom, ASTRA_ELEM_CANVAS, "CvOOM");
            astra_node *a = make_box(&toom, "A", FX(20), FX(20));
            astra_node *b = make_box(&toom, "B", FX(20), FX(20));
            astra_node_set_canvas_pos(a, FX(0), FX(0));
            astra_node_set_canvas_pos(b, FX(0), FX(0));
            astra_node_set_canvas_z(a, 5);
            astra_tree_append_child(&toom, cv, a);
            astra_tree_append_child(&toom, cv, b);
            toom.root = cv;
            astra_layout_run(&toom, cv, FX(40), FX(40), ASTRA_ONE);
            size_t sv_lim = hctx.limit;
            hctx.limit = hctx.used;
            astra_state_machine sm;
            astra_palette pal = { .theme = ASTRA_DARK };
            astra_states_init(&sm, ASTRA_TEMPLATE_BUTTON, &pal);
            static uint32_t obuf[16 * 16];
            astra_surface os = { obuf, 16, 16, 16, pal, ASTRA_ONE, NULL, NULL, NULL };
            bool draw_ok = astra_states_draw_tree(&sm, cv, &os, alloc, 0u);
            astra_node *hit_oom = astra_input_hit_test(cv, ASTRA_ONE, FX(10), FX(10), NULL, NULL);
            hctx.limit = sv_lim;
            CHECK(!draw_ok && hit_oom == a,
                  "R1-3: mixed-Z Canvas OOM returns false from astra_states_draw_tree and preserves exact hit Z-order");
            astra_tree_destroy(&toom);
        }

        /* 9k. R2-1: Unbounded RelativePanel measure links chains using the exact constraints positioning consumes. */
        {
            astra_tree tu;
            astra_tree_init(&tu, alloc);
            astra_node *rp = astra_tree_create_node(&tu, ASTRA_ELEM_RELATIVE_PANEL, "RPUnb");
            astra_node *a = make_box(&tu, "A", FX(20), FX(20));
            astra_node *b = make_box(&tu, "B", FX(40), FX(40));
            astra_node *c = make_box(&tu, "C", FX(20), FX(20));
            astra_node_set_relative_panel_flags(b, ASTRA_REL_PANEL_RIGHT | ASTRA_REL_PANEL_BOTTOM);
            astra_node_set_relative_target(b, ASTRA_REL_ALIGN_HCENTER, "A");
            astra_node_set_relative_target(b, ASTRA_REL_ALIGN_VCENTER, "A");
            astra_node_set_relative_target(c, ASTRA_REL_RIGHT_OF, "A");
            astra_node_set_relative_target(c, ASTRA_REL_BELOW, "A");
            astra_tree_append_child(&tu, rp, a);
            astra_tree_append_child(&tu, rp, b);
            astra_tree_append_child(&tu, rp, c);
            tu.root = rp;
            astra_size ud = astra_layout_measure(&tu, rp, (astra_size){ASTRA_FIXED_INF, ASTRA_FIXED_INF}, ASTRA_ONE);
            /* A=[0,20], B=[-10,30] (panel-right/bottom inactive under Inf, so HCENTER/VCENTER to A runs),
               C=[20,40] -> combined chain span is 40 - (-10) = 50 on both axes! */
            CHECK(ud.width == FX(50) && ud.height == FX(50),
                  "R2-1: unbounded RelativePanel measure reports 50x50 for A+B(HCENTER/VCENTER)+C(RightOf/Below)");
            astra_tree_destroy(&tu);
        }
    }

    CHECK(hctx.used == 0u, "all panel tests freed 100% of allocated memory");
    if (g_failures > 0) {
        write_str(STD_ERROR_HANDLE, "test_panels: FAILED\n");
        return 1;
    }
    write_str(STD_OUTPUT_HANDLE, "test_panels: ALL PASSED\n");
    return 0;
}
