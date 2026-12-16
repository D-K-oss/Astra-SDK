/* Draws every case of the reference program (16 button/accent cases and 10
   radius probes) and writes the raw BGRA pixels to standard output. Seven
   8-hex-digit ARGB accent shades may be passed on the command line (matching
   cases.json["accents"]); otherwise accents.h supplies the defaults. */
#include <astra-os/base.h>
#include <windows.h>
#include "button.h"
#include "gradient.h"
#include "layer.h"
#include "layout.h"
#include "path.h"
#include "states.h"
#include "tree.h"
#include "accents.h"
#include "path_theme_shots.h"

enum { MAX_W = 160, MAX_H = 128 };
static uint32_t pixels[MAX_W * MAX_H];

static int hex_digit(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'A' && c <= L'F') return 10 + (c - L'A');
    if (c >= L'a' && c <= L'f') return 10 + (c - L'a');
    return -1;
}

/* Returns 1 if 7 valid accent args were parsed, 0 if no args were passed, -1 if malformed. */
static int parse_accents(uint32_t out[7]) {
    const wchar_t *p = GetCommandLineW();
    if (!p) return 0;
    /* Skip executable name (quoted or unquoted). */
    while (*p == L' ' || *p == L'\t') p++;
    if (*p == L'"') {
        p++;
        while (*p && *p != L'"') p++;
        if (*p == L'"') p++;
    } else {
        while (*p && *p != L' ' && *p != L'\t') p++;
    }
    while (*p == L' ' || *p == L'\t') p++;
    if (!*p) return 0;
    uint32_t parsed[7];
    for (int i = 0; i < 7; i++) {
        while (*p == L' ' || *p == L'\t') p++;
        uint32_t value = 0;
        for (int j = 0; j < 8; j++) {
            int d = hex_digit(p[j]);
            if (d < 0) return -1;
            value = (value << 4) | (uint32_t)d;
        }
        p += 8;
        if (*p && *p != L' ' && *p != L'\t') return -1;
        parsed[i] = value;
    }
    while (*p == L' ' || *p == L'\t') p++;
    if (*p) return -1;
    for (int i = 0; i < 7; i++) out[i] = parsed[i];
    return 1;
}

static bool write_all(HANDLE out, const void *data, size_t size) {
    const uint8_t *bytes = (const uint8_t *)data;
    while (size > 0) {
        DWORD chunk = size > 65536 ? 65536 : (DWORD)size;
        DWORD done = 0;
        if (!WriteFile(out, bytes, chunk, &done, NULL) || done == 0) return false;
        bytes += done;
        size -= done;
    }
    return true;
}

static uint8_t shot_arena[512 * 1024];
static size_t shot_arena_used = 0;

static void *sa_alloc(void *ctx, size_t size) {
    (void)ctx;
    size = (size + 7u) & ~(size_t)7u;
    if (shot_arena_used + size > sizeof(shot_arena)) return NULL;
    void *p = &shot_arena[shot_arena_used];
    shot_arena_used += size;
    return p;
}

static void *sa_realloc(void *ctx, void *ptr, size_t old_size, size_t new_size) {
    void *n = sa_alloc(ctx, new_size);
    if (!n) return NULL;
    if (ptr && old_size > 0) {
        size_t c = old_size < new_size ? old_size : new_size;
        uint8_t *d = (uint8_t *)n;
        const uint8_t *s = (const uint8_t *)ptr;
        for (size_t i = 0; i < c; i++) d[i] = s[i];
    }
    return n;
}

static void sa_free(void *ctx, void *ptr, size_t size) {
    (void)ctx; (void)ptr; (void)size;
}

static int emit_clip_shots(HANDLE out) {
    static uint32_t big[192 * 192];
    static const struct { int num, den; } scales[4] = {{1, 1}, {3, 2}, {2, 1}, {3, 1}};
    astra_allocator alloc = {sa_alloc, sa_realloc, sa_free, NULL};
    astra_radii sq = {0, 0, 0, 0};

    /* 1. Oversized white fill clipped to rounded 48x48 r=8 centered in 64x64 at 100%, 150%, 200%, 300%. */
    for (int i = 0; i < 4; i++) {
        int w = 64 * scales[i].num / scales[i].den;
        int h = 64 * scales[i].num / scales[i].den;
        int bw = 48 * scales[i].num / scales[i].den;
        int bh = 48 * scales[i].num / scales[i].den;
        int left = (w - bw) / 2, top = (h - bh) / 2;
        astra_fixed sc = (astra_fixed)((int64_t)ASTRA_ONE * scales[i].num / scales[i].den);
        astra_fixed rad = (astra_fixed)(8LL * sc);
        astra_surface s = {big, w, h, w, {ASTRA_DARK, {0}}, sc, NULL, NULL, NULL};
        for (int p = 0; p < w * h; p++) big[p] = 0;
        shot_arena_used = 0;
        astra_layer_ctx ctx;
        if (!astra_layer_init(&ctx, &s, alloc, sizeof(shot_arena))) return 1;
        if (!astra_layer_push_clip_rounded(&ctx, (astra_rect){left * ASTRA_ONE, top * ASTRA_ONE, (left + bw) * ASTRA_ONE, (top + bh) * ASTRA_ONE}, (astra_radii){rad, rad, rad, rad})) return 1;
        astra_fill_argb(&s, (astra_rect){0, 0, w * ASTRA_ONE, h * ASTRA_ONE}, sq, 0xFFFFFFFF);
        astra_layer_pop_clip(&ctx);
        astra_layer_destroy(&ctx);
        if (!write_all(out, big, (size_t)w * (size_t)h * 4)) return 1;
    }

    /* 2. Clip + group-opacity scene at 100%, 150%, 200%, 300% (64x64 logical). */
    for (int i = 0; i < 4; i++) {
        int w = 64 * scales[i].num / scales[i].den;
        int h = 64 * scales[i].num / scales[i].den;
        astra_fixed sc = (astra_fixed)((int64_t)ASTRA_ONE * scales[i].num / scales[i].den);
        astra_fixed rad = (astra_fixed)(8LL * sc);
        astra_surface s = {big, w, h, w, {ASTRA_DARK, {0}}, sc, NULL, NULL, NULL};
        for (int p = 0; p < w * h; p++) big[p] = 0x00202020;
        shot_arena_used = 0;
        astra_layer_ctx ctx;
        if (!astra_layer_init(&ctx, &s, alloc, sizeof(shot_arena))) return 1;
        astra_rect clip_r = {(astra_fixed)(12LL * sc), (astra_fixed)(12LL * sc), (astra_fixed)(52LL * sc), (astra_fixed)(52LL * sc)};
        if (!astra_layer_push_clip_rounded(&ctx, clip_r, (astra_radii){rad, rad, rad, rad})) return 1;
        astra_fill_argb(&s, (astra_rect){0, 0, w * ASTRA_ONE, h * ASTRA_ONE}, sq, 0xFF183048);
        if (astra_layer_push(&ctx, clip_r, 128u, false, sq) != ASTRA_LAYER_OK) return 1;
        astra_fill_argb(&s, (astra_rect){(astra_fixed)(16LL * sc), (astra_fixed)(16LL * sc), (astra_fixed)(40LL * sc), (astra_fixed)(40LL * sc)}, sq, 0xFFFF0000);
        astra_fill_argb(&s, (astra_rect){(astra_fixed)(24LL * sc), (astra_fixed)(24LL * sc), (astra_fixed)(48LL * sc), (astra_fixed)(48LL * sc)}, sq, 0xFF0000FF);
        astra_layer_pop(&ctx);
        astra_layer_pop_clip(&ctx);
        astra_layer_destroy(&ctx);
        if (!write_all(out, big, (size_t)w * (size_t)h * 4)) return 1;
    }

    /* 3. WinUI-matched rounded-clip + 0.5 opacity scene (oversized left-red + right-blue halves clipped by r=8 Border)
          at 100%, 150%, 200%, 300%, compared pixel-by-pixel against live WinUI in tests/test_live.py. */
    for (int i = 0; i < 4; i++) {
        int w = 64 * scales[i].num / scales[i].den;
        int h = 64 * scales[i].num / scales[i].den;
        astra_fixed sc = (astra_fixed)((int64_t)ASTRA_ONE * scales[i].num / scales[i].den);
        astra_fixed rad = (astra_fixed)(8LL * sc);
        astra_surface s = {big, w, h, w, {ASTRA_DARK, {0}}, sc, NULL, NULL, NULL};
        for (int p = 0; p < w * h; p++) big[p] = 0x00202020;
        shot_arena_used = 0;
        astra_layer_ctx ctx;
        if (!astra_layer_init(&ctx, &s, alloc, sizeof(shot_arena))) return 1;
        astra_rect clip_r = {(astra_fixed)(12LL * sc), (astra_fixed)(12LL * sc), (astra_fixed)(52LL * sc), (astra_fixed)(52LL * sc)};
        if (!astra_layer_push_clip_rounded(&ctx, clip_r, (astra_radii){rad, rad, rad, rad})) return 1;
        astra_fill_argb(&s, (astra_rect){0, 0, w * ASTRA_ONE, h * ASTRA_ONE}, sq, 0xFF183048);
        if (astra_layer_push(&ctx, clip_r, 128u, false, sq) != ASTRA_LAYER_OK) return 1;
        astra_fill_argb(&s, (astra_rect){(astra_fixed)(12LL * sc), (astra_fixed)(12LL * sc), (astra_fixed)(32LL * sc), (astra_fixed)(52LL * sc)}, sq, 0xFF602020);
        astra_fill_argb(&s, (astra_rect){(astra_fixed)(32LL * sc), (astra_fixed)(12LL * sc), (astra_fixed)(52LL * sc), (astra_fixed)(52LL * sc)}, sq, 0xFF202060);
        astra_layer_pop(&ctx);
        astra_layer_pop_clip(&ctx);
        astra_layer_destroy(&ctx);
        if (!write_all(out, big, (size_t)w * (size_t)h * 4)) return 1;
    }
    return 0;
}

static int emit_path_shots(HANDLE out) {
    static uint32_t buf[64 * 64];
    astra_allocator alloc = {sa_alloc, sa_realloc, sa_free, NULL};
    astra_radii sq = {0, 0, 0, 0};

    /* 1. Stroked Path: M 12,48 L 28,16 L 52,44 with Round start cap, Square end cap, Round join, thickness 6. */
    {
        for (int i = 0; i < 64 * 64; i++) buf[i] = 0x00202020u;
        astra_surface s = {buf, 64, 64, 64, {ASTRA_DARK, {0}}, ASTRA_ONE, NULL, NULL, NULL};
        shot_arena_used = 0;
        astra_path p;
        if (!astra_path_init(&p, alloc, ASTRA_FILL_EVEN_ODD)) return 1;
        astra_path_move_to(&p, 12 * ASTRA_ONE, 48 * ASTRA_ONE);
        astra_path_line_to(&p, 28 * ASTRA_ONE, 16 * ASTRA_ONE);
        astra_path_line_to(&p, 52 * ASTRA_ONE, 44 * ASTRA_ONE);
        astra_stroke_style st = {6 * ASTRA_ONE, ASTRA_CAP_ROUND, ASTRA_CAP_SQUARE, ASTRA_CAP_FLAT, ASTRA_JOIN_ROUND, 10 * ASTRA_ONE, NULL, 0u, 0};
        astra_path_data pd = astra_path_view(&p);
        if (!astra_path_stroke_argb(&s, alloc, &pd, &st, 0xFFFFFFFFu)) return 1;
        astra_path_destroy(&p);
        if (!write_all(out, buf, 64 * 64 * 4)) return 1;
    }

    /* 2. LinearGradientBrush on 48x32 centered Border in 64x64: (0,0)->(1,1) with translucent middle stop. */
    {
        for (int i = 0; i < 64 * 64; i++) buf[i] = 0x00202020u;
        astra_surface s = {buf, 64, 64, 64, {ASTRA_DARK, {0}}, ASTRA_ONE, NULL, NULL, NULL};
        astra_gradient_stop stops[3] = {
            {0, 0xFFFF2020u},
            {ASTRA_ONE / 2, 0x8020FF20u},
            {ASTRA_ONE, 0xFF2020FFu},
        };
        astra_linear_gradient lg = {0, 0, ASTRA_ONE, ASTRA_ONE, ASTRA_MAPPING_RELATIVE, ASTRA_SPREAD_PAD, ASTRA_GRAD_SPACE_SRGB, stops, 3u};
        astra_gradient_fill_rect_linear(&s, (astra_rect){8 * ASTRA_ONE, 16 * ASTRA_ONE, 56 * ASTRA_ONE, 48 * ASTRA_ONE}, sq, &lg);
        if (!write_all(out, buf, 64 * 64 * 4)) return 1;
    }

    /* 3. RadialGradientBrush on 48x32 centered Border: Center=(0.35,0.4), default Origin=(0.5,0.5), Rx=0.55, Ry=0.6,
          including translucent midpoint stop to discriminate straight vs premultiplied interpolation against live WinUI. */
    {
        for (int i = 0; i < 64 * 64; i++) buf[i] = 0x00202020u;
        astra_surface s = {buf, 64, 64, 64, {ASTRA_DARK, {0}}, ASTRA_ONE, NULL, NULL, NULL};
        astra_gradient_stop stops[3] = {
            {0, 0xFFFFFF40u},
            {ASTRA_ONE / 2, 0x8020FF20u},
            {ASTRA_ONE, 0xFF2040C0u},
        };
        astra_radial_gradient rg = astra_radial_gradient_default(stops, 3u);
        rg.center_x = (35 * ASTRA_ONE + 50) / 100;
        rg.center_y = (40 * ASTRA_ONE + 50) / 100;
        rg.radius_x = (55 * ASTRA_ONE + 50) / 100;
        rg.radius_y = (60 * ASTRA_ONE + 50) / 100;
        astra_gradient_fill_rect_radial(&s, (astra_rect){8 * ASTRA_ONE, 16 * ASTRA_ONE, 56 * ASTRA_ONE, 48 * ASTRA_ONE}, sq, &rg);
        if (!write_all(out, buf, 64 * 64 * 4)) return 1;
    }

    /* 4 & 5. Compiled <Path> filled and stroked with multi-stop theme brush AccentButtonBorderBrush in Light theme
       (compiled from tests/fixtures/path_theme_shots.xaml by tools/winui/templates.py -> path_theme_shots.h,
       rendered declaratively by astra_states_draw_path_node with zero hand-authored brush/path tables). */
    {
        astra_palette pal = {ASTRA_LIGHT, {0}};
        shot_arena_used = 0;
        astra_tree tree;
        if (!astra_tree_init(&tree, alloc)) return 1;
        astra_node *root = astra_tree_instantiate_custom_template(
            &tree, &pal, &path_theme_shots_templates[0],
            path_theme_shots_tables.setters, path_theme_shots_tables.elements, path_theme_shots_tables.props, "root");
        if (!root) return 1;
        astra_state_machine sm;
        astra_states_init_custom(&sm, &path_theme_shots_templates[0], &path_theme_shots_tables, &pal);
        astra_states_apply_to_tree(&sm, root, 0);
        astra_layout_run(&tree, root, 64 * ASTRA_ONE, 64 * ASTRA_ONE, ASTRA_ONE);
        astra_node *pf = astra_tree_find_by_name(root, "GradFillPath");
        astra_node *ps = astra_tree_find_by_name(root, "GradStrokePath");
        if (!pf || !ps) return 1;

        for (int i = 0; i < 64 * 64; i++) buf[i] = 0x00F3F3F3u;
        astra_surface s = {buf, 64, 64, 64, pal, ASTRA_ONE, NULL, NULL, NULL};
        if (!astra_states_draw_path_node(&sm, pf, &s, alloc, NULL, 0)) return 1;
        if (!write_all(out, buf, 64 * 64 * 4)) return 1;

        for (int i = 0; i < 64 * 64; i++) buf[i] = 0x00F3F3F3u;
        if (!astra_states_draw_path_node(&sm, ps, &s, alloc, NULL, 0)) return 1;
        if (!write_all(out, buf, 64 * 64 * 4)) return 1;
        astra_tree_destroy_subtree(&tree, root);
    }
    return 0;
}

int astra_main(void) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (astra_has_argument(L"--clip-shots")) return emit_clip_shots(out);
    if (astra_has_argument(L"--path-shots")) return emit_path_shots(out);
    uint32_t accents[7] = ACCENTS;
    if (parse_accents(accents) < 0) return 2;
    static const astra_fixed pad = ASTRA_ONE;
    for (int theme = 0; theme < 2; theme++)
        for (int style = 0; style < 2; style++)
            for (int state = 0; state < 4; state++) {
                enum { W = 160, H = 64 };
                astra_surface surface = {pixels, W, H, W, {theme ? ASTRA_LIGHT : ASTRA_DARK, {0}}, ASTRA_ONE, NULL, NULL, NULL};
                for (int k = 0; k < 7; k++) surface.palette.slot[k] = accents[k];
                for (int i = 0; i < W * H; i++) pixels[i] = theme ? 0xF3F3F3 : 0x202020;
                astra_draw_button(&surface, (astra_rect){20 * pad, 16 * pad, 140 * pad, 48 * pad}, (astra_button_style)style, (astra_button_state)state);
                if (!write_all(out, pixels, (size_t)W * H * 4)) return 1;
            }

    static const struct {
        int logical_w, logical_h, box_w, box_h;
        int radii[4];
        int scale_num, scale_den;
    } probes[] = {
        {64, 64, 48, 48, {4, 4, 4, 4}, 1, 1},
        {64, 64, 48, 48, {4, 4, 4, 4}, 3, 2},
        {64, 64, 48, 48, {4, 4, 4, 4}, 2, 1},
        {64, 64, 48, 48, {8, 8, 8, 8}, 1, 1},
        {64, 64, 48, 48, {8, 8, 8, 8}, 3, 2},
        {64, 64, 48, 48, {8, 8, 8, 8}, 2, 1},
        {64, 64, 48, 48, {16, 16, 16, 16}, 1, 1},
        {64, 64, 48, 48, {16, 16, 16, 16}, 3, 2},
        {64, 64, 48, 48, {16, 16, 16, 16}, 2, 1},
        {64, 64, 40, 20, {16, 0, 0, 0}, 1, 1},
    };
    const enum astra_brush_id white = ASTRA_BRUSH_TextFillColorPrimaryBrush;
    for (size_t idx = 0; idx < sizeof probes / sizeof probes[0]; idx++) {
        int w = probes[idx].logical_w * probes[idx].scale_num / probes[idx].scale_den;
        int h = probes[idx].logical_h * probes[idx].scale_num / probes[idx].scale_den;
        int bw = probes[idx].box_w * probes[idx].scale_num / probes[idx].scale_den;
        int bh = probes[idx].box_h * probes[idx].scale_num / probes[idx].scale_den;
        int left = (w - bw) / 2;
        int top = (h - bh) / 2;
        astra_fixed scale = (astra_fixed)((int64_t)ASTRA_ONE * probes[idx].scale_num / probes[idx].scale_den);
        astra_surface surface = {pixels, w, h, w, {ASTRA_DARK, {0}}, scale, NULL, NULL, NULL};
        for (int i = 0; i < w * h; i++) pixels[i] = 0;
        astra_radii radii = {
            (astra_fixed)((int64_t)probes[idx].radii[0] * scale),
            (astra_fixed)((int64_t)probes[idx].radii[1] * scale),
            (astra_fixed)((int64_t)probes[idx].radii[2] * scale),
            (astra_fixed)((int64_t)probes[idx].radii[3] * scale),
        };
        astra_fill(&surface, (astra_rect){left * ASTRA_ONE, top * ASTRA_ONE, (left + bw) * ASTRA_ONE, (top + bh) * ASTRA_ONE}, radii, white);
        if (!write_all(out, pixels, (size_t)w * (size_t)h * 4)) return 1;
    }
    return 0;
}
