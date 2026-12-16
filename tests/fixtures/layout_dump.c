/* Dumps ui/layout.c computed Rect and DesiredSize for the 5-scale layout oracle cases as JSON. */
#include <astra-os/base.h>
#include "layout.h"

/* Simple bump/free allocator backed by a static arena for the console fixture. */
static uint8_t arena[256 * 1024];
static size_t arena_used = 0;

static void *arena_alloc(void *ctx, size_t size) {
    (void)ctx;
    size = (size + 7u) & ~(size_t)7u;
    if (arena_used + size > sizeof(arena)) return NULL;
    void *p = &arena[arena_used];
    arena_used += size;
    return p;
}

static void *arena_realloc(void *ctx, void *ptr, size_t old_size, size_t new_size) {
    void *n = arena_alloc(ctx, new_size);
    if (!n) return NULL;
    if (ptr && old_size > 0) {
        size_t copy = old_size < new_size ? old_size : new_size;
        uint8_t *d = (uint8_t *)n;
        const uint8_t *s = (const uint8_t *)ptr;
        for (size_t i = 0; i < copy; i++) d[i] = s[i];
    }
    return n;
}

static void arena_free(void *ctx, void *ptr, size_t size) {
    (void)ctx; (void)ptr; (void)size;
}

static void out_str(const char *s) {
    astra_print(s);
}

static void out_int(int64_t v) {
    char buf[32];
    int len = 0;
    if (v < 0) { out_str("-"); v = -v; }
    if (v == 0) { out_str("0"); return; }
    while (v > 0) { buf[len++] = (char)('0' + (v % 10)); v /= 10; }
    char rev[33];
    for (int i = 0; i < len; i++) rev[i] = buf[len - 1 - i];
    rev[len] = '\0';
    astra_print(rev);
}

/* Print a 16.16 fixed-point number rounded to 3 decimal places. */
static void out_fixed(astra_fixed f) {
    int64_t scaled = (int64_t)f * 1000;
    int64_t rounded = scaled >= 0 ? (scaled + 32768) / 65536 : -((-scaled + 32768) / 65536);
    if (rounded < 0) { out_str("-"); rounded = -rounded; }
    out_int(rounded / 1000);
    int64_t frac = rounded % 1000;
    if (frac != 0) {
        out_str(".");
        char d[4] = {
            (char)('0' + (frac / 100)),
            (char)('0' + ((frac / 10) % 10)),
            (char)('0' + (frac % 10)),
            '\0',
        };
        int n = 3;
        while (n > 1 && d[n - 1] == '0') n--;
        d[n] = '\0';
        astra_print(d);
    }
}

static astra_fixed fx(int v) { return (astra_fixed)(v * ASTRA_ONE); }

static void emit_node_json(const astra_node *node, bool *first) {
    if (!node) return;
    if (node->name && node->name[0]) {
        if (!*first) out_str(",");
        *first = false;
        out_str("\""); out_str(node->name); out_str("\":{");
        out_str("\"Visibility\":\""); out_str(node->visibility == ASTRA_VIS_COLLAPSED ? "Collapsed" : "Visible"); out_str("\",");
        out_str("\"Rect\":{\"X\":"); out_fixed(node->absolute_rect.left);
        out_str(",\"Y\":"); out_fixed(node->absolute_rect.top);
        out_str(",\"Width\":"); out_fixed(node->absolute_rect.right - node->absolute_rect.left);
        out_str(",\"Height\":"); out_fixed(node->absolute_rect.bottom - node->absolute_rect.top);
        out_str("},\"DesiredSize\":{\"Width\":"); out_fixed(node->desired_size.width);
        out_str(",\"Height\":"); out_fixed(node->desired_size.height);
        out_str("}}");
    }
    for (uint32_t i = 0; i < node->child_count; i++) {
        emit_node_json(node->children[i], first);
    }
}

static void emit_case(const char *base, const char *tag, astra_fixed scale, astra_node *root) {
    out_str("\""); out_str(base); out_str("-"); out_str(tag); out_str("\":{");
    out_str("\"scale\":"); out_fixed(scale);
    out_str(",\"nodes\":{");
    bool first = true;
    emit_node_json(root, &first);
    out_str("}}");
}

int astra_main(void) {
    static const struct { const char *tag; astra_fixed scale; } scales[5] = {
        {"s100", 65536},
        {"s125", 81920},
        {"s150", 98304},
        {"s200", 131072},
        {"s300", 196608},
    };
    astra_palette pal = {ASTRA_DARK, {0}};
    astra_allocator alloc = {arena_alloc, arena_realloc, arena_free, NULL};
    out_str("{");
    bool first_case = true;

    for (int si = 0; si < 5; si++) {
        astra_fixed sc = scales[si].scale;
        const char *tag = scales[si].tag;

        /* 1. grid-mixed */
        {
            arena_used = 0;
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *g = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "GridRoot");
            astra_node_set_padding(g, (astra_thickness){fx(3), fx(5), fx(7), fx(9)});
            astra_node_set_border_thickness(g, (astra_thickness){fx(1), fx(2), fx(3), fx(4)});
            astra_node_set_grid_spacing(g, fx(5), fx(7));
            astra_grid_def rows[4] = {
                {ASTRA_GRID_PIXEL, fx(21), 0, ASTRA_FIXED_INF},
                {ASTRA_GRID_AUTO, 0, fx(15), ASTRA_FIXED_INF},
                {ASTRA_GRID_STAR, fx(1), fx(10), fx(50)},
                {ASTRA_GRID_STAR, fx(2), 0, ASTRA_FIXED_INF},
            };
            astra_grid_def cols[3] = {
                {ASTRA_GRID_PIXEL, fx(25), 0, ASTRA_FIXED_INF},
                {ASTRA_GRID_AUTO, 0, 0, fx(40)},
                {ASTRA_GRID_STAR, fx(1), 0, ASTRA_FIXED_INF},
            };
            astra_tree_set_grid_rows(&t, g, rows, 4);
            astra_tree_set_grid_cols(&t, g, cols, 3);
            astra_node *c0 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "CellPix");
            astra_node_set_grid_cell(c0, 0, 0, 1, 1);
            astra_node *c1 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "CellSpanCol");
            astra_node_set_grid_cell(c1, 0, 1, 1, 2);
            astra_node *c2 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "CellSpanRow");
            astra_node_set_grid_cell(c2, 1, 0, 2, 1);
            astra_node *c3 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "CellAuto");
            astra_node_set_grid_cell(c3, 1, 1, 1, 1);
            astra_node_set_size(c3, fx(28), fx(19));
            astra_node_set_alignment(c3, ASTRA_ALIGN_START, ASTRA_ALIGN_START);
            astra_node *c4 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "CellStar");
            astra_node_set_grid_cell(c4, 3, 2, 1, 1);
            astra_tree_append_child(&t, g, c0);
            astra_tree_append_child(&t, g, c1);
            astra_tree_append_child(&t, g, c2);
            astra_tree_append_child(&t, g, c3);
            astra_tree_append_child(&t, g, c4);
            t.root = g;
            astra_layout_run(&t, g, fx(160), fx(120), sc);
            if (!first_case) out_str(",");
            first_case = false;
            emit_case("grid-mixed", tag, sc, g);
        }

        /* 2. grid-unbounded */
        {
            arena_used = 0;
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *st = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "OuterStack");
            astra_node_set_stack(st, ASTRA_ORIENT_VERTICAL, fx(4));
            astra_node *g = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "InnerGrid");
            astra_node_set_grid_spacing(g, fx(3), 0);
            astra_grid_def rows[2] = {
                {ASTRA_GRID_STAR, fx(1), 0, ASTRA_FIXED_INF},
                {ASTRA_GRID_STAR, fx(2), 0, ASTRA_FIXED_INF},
            };
            astra_tree_set_grid_rows(&t, g, rows, 2);
            astra_node *ra = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "RowA");
            astra_node_set_grid_cell(ra, 0, 0, 1, 1);
            astra_node_set_size(ra, fx(50), fx(17));
            astra_node_set_alignment(ra, ASTRA_ALIGN_START, ASTRA_ALIGN_STRETCH);
            astra_node *rb = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "RowB");
            astra_node_set_grid_cell(rb, 1, 0, 1, 1);
            astra_node_set_size(rb, fx(70), fx(23));
            astra_node_set_alignment(rb, ASTRA_ALIGN_START, ASTRA_ALIGN_STRETCH);
            astra_tree_append_child(&t, g, ra);
            astra_tree_append_child(&t, g, rb);
            astra_tree_append_child(&t, st, g);
            t.root = st;
            astra_layout_run(&t, st, fx(160), fx(120), sc);
            out_str(",");
            emit_case("grid-unbounded", tag, sc, st);
        }

        /* 3. stack-vert */
        {
            arena_used = 0;
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *st = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "VStack");
            astra_node_set_stack(st, ASTRA_ORIENT_VERTICAL, fx(7));
            astra_node_set_padding(st, (astra_thickness){fx(4), fx(6), fx(8), fx(10)});
            astra_node *a = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "VFirst");
            astra_node_set_size(a, ASTRA_FIXED_AUTO, fx(15));
            astra_node *b = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "VMidCollapsed");
            astra_node_set_size(b, ASTRA_FIXED_AUTO, fx(30));
            astra_node_set_visibility(b, ASTRA_VIS_COLLAPSED);
            astra_node *c = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "VLast");
            astra_node_set_size(c, ASTRA_FIXED_AUTO, fx(19));
            astra_tree_append_child(&t, st, a);
            astra_tree_append_child(&t, st, b);
            astra_tree_append_child(&t, st, c);
            t.root = st;
            astra_layout_run(&t, st, fx(140), fx(100), sc);
            out_str(",");
            emit_case("stack-vert", tag, sc, st);
        }

        /* 4. stack-horiz */
        {
            arena_used = 0;
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *st = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "HStack");
            astra_node_set_stack(st, ASTRA_ORIENT_HORIZONTAL, fx(5));
            astra_node *a = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "HTop");
            astra_node_set_size(a, fx(21), fx(17));
            astra_node_set_alignment(a, ASTRA_ALIGN_STRETCH, ASTRA_ALIGN_START);
            astra_node *b = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "HCenter");
            astra_node_set_size(b, fx(25), fx(19));
            astra_node_set_alignment(b, ASTRA_ALIGN_STRETCH, ASTRA_ALIGN_CENTER);
            astra_node *c = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "HBottom");
            astra_node_set_size(c, fx(29), fx(23));
            astra_node_set_alignment(c, ASTRA_ALIGN_STRETCH, ASTRA_ALIGN_END);
            astra_tree_append_child(&t, st, a);
            astra_tree_append_child(&t, st, b);
            astra_tree_append_child(&t, st, c);
            t.root = st;
            astra_layout_run(&t, st, fx(160), fx(80), sc);
            out_str(",");
            emit_case("stack-horiz", tag, sc, st);
        }

        /* 5. border-round */
        {
            arena_used = 0;
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *g = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "RoundGrid");
            astra_grid_def cols[2] = {
                {ASTRA_GRID_PIXEL, fx(60), 0, ASTRA_FIXED_INF},
                {ASTRA_GRID_PIXEL, fx(60), 0, ASTRA_FIXED_INF},
            };
            astra_tree_set_grid_cols(&t, g, cols, 2);

            astra_node *br = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "RoundedBorder");
            astra_node_set_grid_cell(br, 0, 0, 1, 1);
            astra_node_set_size(br, fx(40), fx(40));
            astra_node_set_border_thickness(br, (astra_thickness){fx(1), fx(2), fx(3), fx(1)});
            astra_node_set_padding(br, (astra_thickness){fx(2), fx(3), fx(2), fx(3)});
            astra_node_set_margin(br, (astra_thickness){fx(3), fx(5), fx(7), fx(9)});
            astra_node_set_alignment(br, ASTRA_ALIGN_START, ASTRA_ALIGN_START);
            astra_node_set_layout_rounding(br, true);
            astra_node *brc = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "RoundedChild");
            astra_node_set_size(brc, fx(11), fx(11));
            astra_node_set_alignment(brc, ASTRA_ALIGN_CENTER, ASTRA_ALIGN_CENTER);
            astra_node_set_layout_rounding(brc, true);
            astra_tree_append_child(&t, br, brc);

            astra_node *bu = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "UnroundedBorder");
            astra_node_set_grid_cell(bu, 0, 1, 1, 1);
            astra_node_set_size(bu, fx(40), fx(40));
            astra_node_set_border_thickness(bu, (astra_thickness){fx(1), fx(2), fx(3), fx(1)});
            astra_node_set_padding(bu, (astra_thickness){fx(2), fx(3), fx(2), fx(3)});
            astra_node_set_margin(bu, (astra_thickness){fx(3), fx(5), fx(7), fx(9)});
            astra_node_set_alignment(bu, ASTRA_ALIGN_START, ASTRA_ALIGN_START);
            astra_node_set_layout_rounding(bu, false);
            astra_node *buc = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "UnroundedChild");
            astra_node_set_size(buc, fx(11), fx(11));
            astra_node_set_alignment(buc, ASTRA_ALIGN_CENTER, ASTRA_ALIGN_CENTER);
            astra_node_set_layout_rounding(buc, false);
            astra_tree_append_child(&t, bu, buc);

            astra_tree_append_child(&t, g, br);
            astra_tree_append_child(&t, g, bu);
            t.root = g;
            astra_layout_run(&t, g, fx(120), fx(60), sc);
            out_str(",");
            emit_case("border-round", tag, sc, g);
        }

        /* 6. presenter-rtl */
        {
            arena_used = 0;
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *g = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "RtlRoot");
            astra_node_set_flow_direction(g, ASTRA_FLOW_RTL);
            astra_node *cp = astra_tree_create_node(&t, ASTRA_ELEM_CONTENT_PRESENTER, "RtlPresenter");
            astra_node_set_size(cp, fx(100), fx(50));
            astra_node_set_margin(cp, (astra_thickness){fx(3), fx(4), fx(11), fx(6)});
            astra_node_set_padding(cp, (astra_thickness){fx(5), fx(3), fx(9), fx(7)});
            astra_node_set_border_thickness(cp, (astra_thickness){fx(1), fx(2), fx(3), fx(4)});
            astra_node_set_alignment(cp, ASTRA_ALIGN_START, ASTRA_ALIGN_START);
            astra_node_set_content_alignment(cp, ASTRA_ALIGN_START, ASTRA_ALIGN_END);
            astra_node *ch = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "RtlChild");
            astra_node_set_size(ch, fx(23), fx(13));
            astra_tree_append_child(&t, cp, ch);
            astra_tree_append_child(&t, g, cp);
            t.root = g;
            astra_layout_run(&t, g, fx(160), fx(80), sc);
            out_str(",");
            emit_case("presenter-rtl", tag, sc, g);
        }

        /* 7. button-child */
        {
            arena_used = 0;
            astra_tree t; astra_tree_init(&t, alloc);
            astra_node *frame = astra_tree_create_node(&t, ASTRA_ELEM_GRID, NULL);
            astra_node *btn = astra_tree_instantiate_template(&t, &pal, ASTRA_TEMPLATE_BUTTON, "BtnRoot");
            astra_node_set_size(btn, fx(110), fx(36));
            astra_node_set_padding(btn, (astra_thickness){fx(5), fx(3), fx(13), fx(7)});
            astra_node_set_alignment(btn, ASTRA_ALIGN_CENTER, ASTRA_ALIGN_CENTER);
            astra_node_set_content_alignment(btn, ASTRA_ALIGN_START, ASTRA_ALIGN_END);
            astra_node *cp = astra_tree_find_by_name(btn, "ContentPresenter");
            astra_node *ch = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "BtnChild");
            astra_node_set_size(ch, fx(31), fx(13));
            astra_tree_append_child(&t, cp, ch);
            astra_tree_append_child(&t, frame, btn);
            t.root = frame;
            astra_layout_run(&t, frame, fx(160), fx(64), sc);
            out_str(",");
            emit_case("button-child", tag, sc, frame);
        }
    }
    /* 8. stored-button-s100: matches tests/reference/cases.json button-dark-rest (120x32 centered in 160x64). */
    {
        arena_used = 0;
        astra_tree t; astra_tree_init(&t, alloc);
        astra_node *frame = astra_tree_create_node(&t, ASTRA_ELEM_GRID, NULL);
        astra_node *btn = astra_tree_instantiate_template(&t, &pal, ASTRA_TEMPLATE_BUTTON, "StoredButton");
        astra_node_set_size(btn, fx(120), fx(32));
        astra_node_set_alignment(btn, ASTRA_ALIGN_CENTER, ASTRA_ALIGN_CENTER);
        astra_tree_append_child(&t, frame, btn);
        t.root = frame;
        astra_layout_run(&t, frame, fx(160), fx(64), ASTRA_ONE);
        out_str(",");
        emit_case("stored-button", "s100", ASTRA_ONE, frame);
    }
    out_str("}\n");
    return 0;
}
