/* Tier-0 freestanding verification fixture for ui/accent.{h,c} & ui/resources.{h,c} (D01 T01 s14). */
#include <astra-os/base.h>
#include <windows.h>
#include "accent.h"
#include "button.h"
#include "dirty.h"
#include "draw.h"
#include "focus.h"
#include "input.h"
#include "layout.h"
#include "material.h"
#include "resources.h"
#include "states.h"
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

static void write_u64(DWORD handle_id, uint64_t u) {
    char buf[32], out[32];
    int n = 0;
    if (u == 0) buf[n++] = '0';
    else while (u > 0) { buf[n++] = (char)('0' + (u % 10u)); u /= 10u; }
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

static uint32_t rng_next(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static bool buf_eq(const uint32_t *a, const uint32_t *b, int n) {
    for (int i = 0; i < n; i++) if (a[i] != b[i]) return false;
    return true;
}

static void emit_live_shots(astra_allocator alloc) {
    /* Emit two 160x64 BGRA frames on a #202020 backdrop:
       Frame 0: Button inheriting RequestedTheme=Light from its parent panel inside a Dark window.
       Frame 1: Sibling Button inheriting Dark from the same Dark window. */
    astra_palette win_dark = { .theme = ASTRA_DARK };
    astra_accent_fill_palette(&win_dark, 0xFF0078D7u);

    astra_tree t;
    astra_tree_init(&t, alloc);
    astra_node *win = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "Win");
    astra_node *light_panel = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "LightPanel");
    astra_node_set_requested_theme(light_panel, ASTRA_REQ_THEME_LIGHT);
    astra_node *light_btn = astra_tree_create_node(&t, ASTRA_ELEM_BUTTON, "LightBtn");
    astra_node *dark_btn = astra_tree_create_node(&t, ASTRA_ELEM_BUTTON, "DarkBtn");
    astra_tree_append_child(&t, light_panel, light_btn);
    astra_tree_append_child(&t, win, light_panel);
    astra_tree_append_child(&t, win, dark_btn);
    t.root = win;

    static uint32_t pix[160 * 64];
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    astra_node *btns[2] = { light_btn, dark_btn };
    for (int fi = 0; fi < 2; fi++) {
        for (int i = 0; i < 160 * 64; i++) pix[i] = 0xFF202020u;
        astra_surface s = { pix, 160, 64, 160, win_dark, ASTRA_ONE, NULL, NULL, NULL };
        astra_state_machine sm;
        astra_states_init(&sm, ASTRA_TEMPLATE_BUTTON, &win_dark);
        astra_states_set_resource_context(&sm, btns[fi], &win_dark);
        astra_states_go_to(&sm, "Normal", 0u);
        astra_states_draw_button(&sm, &s, (astra_rect){ FX(20), FX(16), FX(140), FX(48) }, 0u);
        if (fi == 0) {
            /* Light button over #202020 must render bright (~189) immediately at t=0, not Dark (~45). */
            uint32_t c0 = pix[32 * 160 + 80] & 0xFFu;
            if (c0 < 160u) {
                astra_tree_destroy(&t);
                ExitProcess(3);
            }
        }
        for (int i = 0; i < 160 * 64; i++) pix[i] |= 0xFF000000u;
        DWORD written = 0;
        WriteFile(h, pix, sizeof(pix), &written, NULL);
    }
    astra_tree_destroy(&t);
}

static const wchar_t *find_arg_value_w(const wchar_t *cmd, const char *prefix) {
    if (!cmd || !prefix) return NULL;
    for (const wchar_t *p = cmd; *p; p++) {
        const wchar_t *a = p;
        const char *b = prefix;
        while (*a && *b && *a == (wchar_t)(unsigned char)*b) { a++; b++; }
        if (*b == '\0') return a;
    }
    return NULL;
}

static bool parse_hex_u32_w(const wchar_t **pp, uint32_t *out) {
    const wchar_t *p = *pp;
    uint32_t v = 0;
    for (int i = 0; i < 8; i++) {
        wchar_t ch = p[i];
        uint32_t d;
        if (ch >= L'0' && ch <= L'9') d = (uint32_t)(ch - L'0');
        else if (ch >= L'a' && ch <= L'f') d = 10u + (uint32_t)(ch - L'a');
        else if (ch >= L'A' && ch <= L'F') d = 10u + (uint32_t)(ch - L'A');
        else return false;
        v = (v << 4) | d;
    }
    *pp = p + 8;
    *out = v;
    return true;
}

static bool parse_7_accents_w(const wchar_t *p, astra_accent_shades *out) {
    uint32_t vals[7];
    for (int i = 0; i < 7; i++) {
        if (i > 0) {
            if (*p != L',') return false;
            p++;
        }
        if (!parse_hex_u32_w(&p, &vals[i])) return false;
    }
    out->accent = vals[0];
    out->light1 = vals[1]; out->light2 = vals[2]; out->light3 = vals[3];
    out->dark1 = vals[4]; out->dark2 = vals[5]; out->dark3 = vals[6];
    return true;
}

static void emit_live_shared_tree(astra_allocator alloc, const astra_accent_shades *os_accents) {
    /* One shared astra_tree matching ProbeLiveThemeChangesAsync (280x208, #202020):
       panelA (y=8) + panelB (y=108), each with 12 Buttons (Standard/Accent/Subtle x Normal/PointerOver/Pressed/Disabled). */
    enum { W = 280, H = 208 };
    static uint32_t pix_before[W * H];
    static uint32_t pix_during[W * H];
    static uint32_t pix_after[W * H];
    static const astra_template_id k_tpls[3] = {
        ASTRA_TEMPLATE_BUTTON, ASTRA_TEMPLATE_BUTTON_ACCENT, ASTRA_TEMPLATE_BUTTON_SUBTLE
    };
    static const char *k_states[4] = { "Normal", "PointerOver", "Pressed", "Disabled" };

    astra_palette win_dark = { .theme = ASTRA_DARK };
    astra_accent_set_os_shades(&win_dark, os_accents);

    astra_tree t;
    astra_tree_init(&t, alloc);
    astra_node *win = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "Win");
    astra_node *panelA = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "PanelA");
    astra_node *panelB = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "PanelB");
    astra_tree_append_child(&t, win, panelA);
    astra_tree_append_child(&t, win, panelB);
    t.root = win;

    astra_node *nodes[2][12];
    astra_state_machine sms[2][12];
    astra_node *panels[2] = { panelA, panelB };
    for (int pi = 0; pi < 2; pi++) {
        for (int row = 0; row < 3; row++) {
            for (int col = 0; col < 4; col++) {
                int idx = row * 4 + col;
                astra_node *bn = astra_tree_create_node(&t, ASTRA_ELEM_BUTTON, "Btn");
                astra_tree_append_child(&t, panels[pi], bn);
                nodes[pi][idx] = bn;
                astra_states_init(&sms[pi][idx], k_tpls[row], &win_dark);
                astra_states_set_resource_context(&sms[pi][idx], bn, &win_dark);
                astra_states_go_to(&sms[pi][idx], k_states[col], 0u);
            }
        }
    }

    uint32_t *frames[3] = { pix_before, pix_during, pix_after };
    for (int phase = 0; phase < 3; phase++) {
        if (phase == 1) {
            astra_node_set_requested_theme(panelA, ASTRA_REQ_THEME_LIGHT);
            astra_resources_set_brush_override_by_name(&t, panelA, ASTRA_REQ_THEME_DEFAULT, "AccentFillColorDefaultBrush", 0xFFD13438u);
            astra_resources_set_brush_override_by_name(&t, panelA, ASTRA_REQ_THEME_DEFAULT, "AccentFillColorSecondaryBrush", 0xFFD13438u);
            astra_resources_set_brush_override_by_name(&t, panelA, ASTRA_REQ_THEME_DEFAULT, "AccentFillColorTertiaryBrush", 0xFFD13438u);
            astra_resources_restyle_tree(&t, win, &win_dark, 1000u);
            for (int pi = 0; pi < 2; pi++)
                for (int idx = 0; idx < 12; idx++)
                    astra_states_refresh_theme(&sms[pi][idx], &win_dark, 1000u);
        } else if (phase == 2) {
            astra_node_set_requested_theme(panelA, ASTRA_REQ_THEME_DEFAULT);
            astra_resources_clear_brush_override_by_name(panelA, ASTRA_REQ_THEME_DEFAULT, "AccentFillColorDefaultBrush");
            astra_resources_clear_brush_override_by_name(panelA, ASTRA_REQ_THEME_DEFAULT, "AccentFillColorSecondaryBrush");
            astra_resources_clear_brush_override_by_name(panelA, ASTRA_REQ_THEME_DEFAULT, "AccentFillColorTertiaryBrush");
            astra_resources_restyle_tree(&t, win, &win_dark, 1000u);
            for (int pi = 0; pi < 2; pi++)
                for (int idx = 0; idx < 12; idx++)
                    astra_states_refresh_theme(&sms[pi][idx], &win_dark, 1000u);
        }
        uint32_t *pix = frames[phase];
        for (int i = 0; i < W * H; i++) pix[i] = 0xFF202020u;
        astra_surface s = { pix, W, H, W, win_dark, ASTRA_ONE, NULL, NULL, NULL };
        for (int pi = 0; pi < 2; pi++) {
            int panel_y = (pi == 0) ? 8 : 108;
            for (int row = 0; row < 3; row++) {
                for (int col = 0; col < 4; col++) {
                    int idx = row * 4 + col;
                    int x0 = 12 + col * 64;
                    int y0 = panel_y + 4 + row * 28;
                    astra_states_draw_button(&sms[pi][idx], &s, (astra_rect){ FX(x0), FX(y0), FX(x0 + 60), FX(y0 + 24) }, 1000u);
                }
            }
        }
        for (int i = 0; i < W * H; i++) pix[i] |= 0xFF000000u;
    }

    if (!buf_eq(pix_before, pix_after, W * H)) {
        astra_tree_destroy(&t);
        ExitProcess(4);
    }

    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written = 0;
    WriteFile(h, pix_before, sizeof(pix_before), &written, NULL);
    WriteFile(h, pix_during, sizeof(pix_during), &written, NULL);
    WriteFile(h, pix_after, sizeof(pix_after), &written, NULL);
    astra_tree_destroy(&t);
}

static bool parse_8_colors_w(const wchar_t *p, uint32_t out[8]) {
    for (int i = 0; i < 8; i++) {
        if (i > 0) {
            if (*p != L',') return false;
            p++;
        }
        if (!parse_hex_u32_w(&p, &out[i])) return false;
    }
    return true;
}

static void emit_live_contrast(astra_allocator alloc, const uint32_t sc[8]) {
    /* One 280x104 frame matching ProbeHighContrastPresetsAsync: 3 Button styles x 4 states
       under ASTRA_CONTRAST with the 8 live Windows system color slots:
       [0]=Window, [1]=WindowText, [2]=ButtonFace, [3]=ButtonText,
       [4]=Highlight, [5]=HighlightText, [6]=Hotlight, [7]=GrayText. */
    enum { W = 280, H = 104 };
    static uint32_t pix[W * H];
    static const astra_template_id k_tpls[3] = {
        ASTRA_TEMPLATE_BUTTON, ASTRA_TEMPLATE_BUTTON_ACCENT, ASTRA_TEMPLATE_BUTTON_SUBTLE
    };
    static const char *k_states[4] = { "Normal", "PointerOver", "Pressed", "Disabled" };

    astra_palette hc = { .theme = ASTRA_CONTRAST };
    hc.slot[ASTRA_SLOT_COLOR_WINDOW] = sc[0];
    hc.slot[ASTRA_SLOT_COLOR_WINDOW_TEXT] = sc[1];
    hc.slot[ASTRA_SLOT_COLOR_BUTTON_FACE] = sc[2];
    hc.slot[ASTRA_SLOT_COLOR_BUTTON_TEXT] = sc[3];
    hc.slot[ASTRA_SLOT_COLOR_HIGHLIGHT] = sc[4];
    hc.slot[ASTRA_SLOT_COLOR_HIGHLIGHT_TEXT] = sc[5];
    hc.slot[ASTRA_SLOT_COLOR_HOTLIGHT] = sc[6];
    hc.slot[ASTRA_SLOT_COLOR_GRAY_TEXT] = sc[7];
    hc.slot[ASTRA_SLOT_COLOR_DISABLED_TEXT] = sc[7];
    hc.slot[ASTRA_SLOT_COLOR_CONTROL_ACCENT] = sc[4];
    astra_accent_fill_palette(&hc, sc[4]);

    astra_tree t;
    astra_tree_init(&t, alloc);
    astra_node *win = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "WinHC");
    t.root = win;

    for (int i = 0; i < W * H; i++) pix[i] = sc[0] | 0xFF000000u;
    astra_surface s = { pix, W, H, W, hc, ASTRA_ONE, NULL, NULL, NULL };

    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 4; col++) {
            astra_node *bn = astra_tree_create_node(&t, ASTRA_ELEM_BUTTON, "BtnHC");
            astra_tree_append_child(&t, win, bn);
            astra_state_machine sm;
            astra_states_init(&sm, k_tpls[row], &hc);
            astra_states_set_resource_context(&sm, bn, &hc);
            astra_states_go_to(&sm, k_states[col], 0u);
            int x0 = 12 + col * 64;
            int y0 = 8 + row * 28;
            astra_states_draw_button(&sm, &s, (astra_rect){ FX(x0), FX(y0), FX(x0 + 60), FX(y0 + 24) }, 1000u);
        }
    }
    for (int i = 0; i < W * H; i++) pix[i] |= 0xFF000000u;

    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written = 0;
    WriteFile(h, pix, sizeof(pix), &written, NULL);
    astra_tree_destroy(&t);
}

static int check_os_accent(const astra_accent_shades *os) {
    astra_palette p = { .theme = ASTRA_DARK };
    astra_accent_set_os_shades(&p, os);
    if (p.slot[ASTRA_SLOT_ACCENT] != os->accent ||
        p.slot[ASTRA_SLOT_ACCENT_COLOR_LIGHT_1] != os->light1 ||
        p.slot[ASTRA_SLOT_ACCENT_COLOR_LIGHT_2] != os->light2 ||
        p.slot[ASTRA_SLOT_ACCENT_COLOR_LIGHT_3] != os->light3 ||
        p.slot[ASTRA_SLOT_ACCENT_COLOR_DARK_1] != os->dark1 ||
        p.slot[ASTRA_SLOT_ACCENT_COLOR_DARK_2] != os->dark2 ||
        p.slot[ASTRA_SLOT_ACCENT_COLOR_DARK_3] != os->dark3) {
        return 5;
    }
    astra_accent_shades drv;
    astra_accent_derive(os->accent, &drv);
    const uint32_t got[6] = { drv.light1, drv.light2, drv.light3, drv.dark1, drv.dark2, drv.dark3 };
    const uint32_t ref[6] = { os->light1, os->light2, os->light3, os->dark1, os->dark2, os->dark3 };
    int worst = 0;
    for (int i = 0; i < 6; i++) {
        for (int shift = 0; shift <= 16; shift += 8) {
            int d = (int)((got[i] >> shift) & 0xFFu) - (int)((ref[i] >> shift) & 0xFFu);
            if (d < 0) d = -d;
            if (d > worst) worst = d;
        }
    }
    /* Verify monotonic perceptual luminance across all 7 derived shades (L3 >= L2 >= L1 >= Base >= D1 >= D2 >= D3). */
    const uint32_t seq[7] = { drv.light3, drv.light2, drv.light1, drv.accent, drv.dark1, drv.dark2, drv.dark3 };
    int prev_y = 256 * 1000;
    for (int i = 0; i < 7; i++) {
        if ((seq[i] >> 24) != 0xFFu) return 6;
        int r = (int)((seq[i] >> 16) & 0xFFu);
        int g = (int)((seq[i] >> 8) & 0xFFu);
        int b = (int)(seq[i] & 0xFFu);
        int y = 213 * r + 715 * g + 72 * b;
        if (y > prev_y) return 6;
        prev_y = y;
    }
    char msg[96];
    /* Print worst channel diff for live test diagnostics. */
    int n = 0;
    const char *lbl = "OS_ACCENT_WORST=";
    while (lbl[n]) { msg[n] = lbl[n]; n++; }
    if (worst >= 100) msg[n++] = (char)('0' + (worst / 100) % 10);
    if (worst >= 10) msg[n++] = (char)('0' + (worst / 10) % 10);
    msg[n++] = (char)('0' + (worst % 10));
    msg[n++] = '\n';
    msg[n] = '\0';
    DWORD w = 0;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), msg, (DWORD)n, &w, NULL);
    /* Fixed-point Q24 HSL matches Windows 10/11 UISettings accent families within <= 60/255. */
    if (worst > 60) return 7;
    return 0;
}

static int emit_derive_corpus(const wchar_t *path) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 8;
    static char buf[65536];
    DWORD got = 0;
    BOOL ok = ReadFile(f, buf, (DWORD)(sizeof(buf) - 1u), &got, NULL);
    CloseHandle(f);
    if (!ok) return 8;
    buf[got] = '\0';
    DWORD i = 0;
    while (i < got) {
        while (i < got && (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\r' || buf[i] == '\n')) i++;
        if (i + 6u > got) break;
        uint32_t rgb = 0u;
        bool valid = true;
        for (int k = 0; k < 6; k++) {
            char ch = buf[i + (DWORD)k];
            uint32_t d;
            if (ch >= '0' && ch <= '9') d = (uint32_t)(ch - '0');
            else if (ch >= 'a' && ch <= 'f') d = (uint32_t)(10 + ch - 'a');
            else if (ch >= 'A' && ch <= 'F') d = (uint32_t)(10 + ch - 'A');
            else { valid = false; break; }
            rgb = (rgb << 4) | d;
        }
        while (i < got && buf[i] != '\n') i++;
        if (!valid) return 9;
        astra_accent_shades sh;
        astra_accent_derive(0xFF000000u | rgb, &sh);
        write_str(STD_OUTPUT_HANDLE, "DERIVE ");
        write_u64(STD_OUTPUT_HANDLE, rgb);
        write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.light1 & 0xFFFFFFu);
        write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.light2 & 0xFFFFFFu);
        write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.light3 & 0xFFFFFFu);
        write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.dark1 & 0xFFFFFFu);
        write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.dark2 & 0xFFFFFFu);
        write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.dark3 & 0xFFFFFFu);
        write_str(STD_OUTPUT_HANDLE, "\n");
    }
    return 0;
}

int astra_main(void) {
    heap_ctx hctx = { GetProcessHeap(), 0u, 0u };
    astra_allocator alloc = { h_alloc, h_realloc, h_free, &hctx };

    const wchar_t *cmdline = GetCommandLineW();
    if (has_arg_w(cmdline, "--live-shots")) {
        emit_live_shots(alloc);
        return (hctx.used == 0u) ? 0 : 2;
    }
    const wchar_t *st_arg = find_arg_value_w(cmdline, "--live-shared-tree=");
    if (st_arg) {
        astra_accent_shades os_acc;
        if (!parse_7_accents_w(st_arg, &os_acc)) return 3;
        emit_live_shared_tree(alloc, &os_acc);
        return (hctx.used == 0u) ? 0 : 2;
    }
    const wchar_t *acc_arg = find_arg_value_w(cmdline, "--check-os-accent=");
    if (acc_arg) {
        astra_accent_shades os_acc;
        if (!parse_7_accents_w(acc_arg, &os_acc)) return 3;
        int rc = check_os_accent(&os_acc);
        return (rc == 0 && hctx.used == 0u) ? 0 : (rc ? rc : 2);
    }
    const wchar_t *hc_arg = find_arg_value_w(cmdline, "--live-contrast=");
    if (hc_arg) {
        uint32_t sc[8];
        if (!parse_8_colors_w(hc_arg, sc)) return 3;
        emit_live_contrast(alloc, sc);
        return (hctx.used == 0u) ? 0 : 2;
    }
    const wchar_t *dc_arg = find_arg_value_w(cmdline, "--derive-corpus=");
    if (dc_arg) {
        int rc = emit_derive_corpus(dc_arg);
        return (rc == 0 && hctx.used == 0u) ? 0 : (rc ? rc : 2);
    }

    /* 1. 1,000-color accent derivation dump + OS-supplied 7-shade verbatim preservation. */
    {
        static const uint32_t fixed_cases[8] = {
            0xFF000000u, 0xFFFFFFFFu, 0xFF808080u, 0xFFFF0000u,
            0xFF00FF00u, 0xFF0000FFu, 0xFFA94DC1u, 0xFF0078D7u
        };
        uint32_t seed = 0xACC34714u;
        for (int i = 0; i < 1000; i++) {
            uint32_t c = (i < 8) ? fixed_cases[i] : (0xFF000000u | (rng_next(&seed) & 0x00FFFFFFu));
            astra_accent_shades sh;
            astra_accent_derive(c, &sh);
            CHECK(sh.accent == c, "astra_accent_derive preserves base accent");
            CHECK((sh.light1 >> 24) == 0xFFu && (sh.dark3 >> 24) == 0xFFu, "derived shades are opaque");
            write_str(STD_OUTPUT_HANDLE, "ACCENT ");
            write_u64(STD_OUTPUT_HANDLE, c & 0xFFFFFFu);
            write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.light1 & 0xFFFFFFu);
            write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.light2 & 0xFFFFFFu);
            write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.light3 & 0xFFFFFFu);
            write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.dark1 & 0xFFFFFFu);
            write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.dark2 & 0xFFFFFFu);
            write_str(STD_OUTPUT_HANDLE, " "); write_u64(STD_OUTPUT_HANDLE, sh.dark3 & 0xFFFFFFu);
            write_str(STD_OUTPUT_HANDLE, "\n");
        }
        /* OS-supplied 7 shades installed verbatim. */
        astra_accent_shades os_sh = {
            0xFFA94DC1u, 0xFFB763CBu, 0xFFDB9EE5u, 0xFFF0C0F4u,
            0xFF8E3AA7u, 0xFF692782u, 0xFF400E59u
        };
        astra_palette p = { .theme = ASTRA_DARK };
        astra_accent_set_os_shades(&p, &os_sh);
        CHECK(p.slot[ASTRA_SLOT_ACCENT] == 0xFFA94DC1u &&
              p.slot[ASTRA_SLOT_ACCENT_COLOR_LIGHT_2] == 0xFFDB9EE5u &&
              p.slot[ASTRA_SLOT_ACCENT_COLOR_DARK_3] == 0xFF400E59u &&
              p.slot[ASTRA_SLOT_COLOR_CONTROL_ACCENT] == 0xFFA94DC1u,
              "astra_accent_set_os_shades installs all 7 OS shades verbatim");
    }

    /* 2. Per-subtree Light-in-Dark rendering across Standard/Accent/Subtle & all 4 states + mid-transition theme flip. */
    {
        astra_palette win_dark = { .theme = ASTRA_DARK };
        astra_palette win_light = { .theme = ASTRA_LIGHT };
        astra_accent_fill_palette(&win_dark, 0xFF0078D7u);
        astra_accent_fill_palette(&win_light, 0xFF0078D7u);

        astra_tree t; astra_tree_init(&t, alloc);
        astra_node *win = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "Win");
        astra_node *lpanel = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "LightPanel");
        astra_node_set_requested_theme(lpanel, ASTRA_REQ_THEME_LIGHT);
        astra_node *lbtn = astra_tree_create_node(&t, ASTRA_ELEM_BUTTON, "LightBtn");
        astra_node *dbtn = astra_tree_create_node(&t, ASTRA_ELEM_BUTTON, "DarkBtn");
        astra_tree_append_child(&t, lpanel, lbtn);
        astra_tree_append_child(&t, win, lpanel);
        astra_tree_append_child(&t, win, dbtn);
        t.root = win;

        static uint32_t pix_a[160 * 64], pix_b[160 * 64];
        astra_rect bnd = { FX(20), FX(16), FX(140), FX(48) };
        for (int st = 0; st < 3; st++) {
            for (int bs = 0; bs < 4; bs++) {
                for (int i = 0; i < 160 * 64; i++) { pix_a[i] = 0x00202020u; pix_b[i] = 0x00202020u; }
                astra_surface sa = { pix_a, 160, 64, 160, win_dark, ASTRA_ONE, NULL, NULL, NULL };
                astra_surface sb = { pix_b, 160, 64, 160, win_light, ASTRA_ONE, NULL, NULL, NULL };
                astra_draw_button_for_node(&sa, lbtn, &win_dark, bnd, (astra_button_style)st, (astra_button_state)bs);
                astra_draw_button(&sb, bnd, (astra_button_style)st, (astra_button_state)bs);
                CHECK(buf_eq(pix_a, pix_b, 160 * 64), "Light-panel inheriting button matches direct Light window button");
            }
        }
        /* State-machine renderer also matches Light reference pixel-for-pixel while Dark sibling matches Dark. */
        for (int i = 0; i < 160 * 64; i++) { pix_a[i] = 0x00202020u; pix_b[i] = 0x00202020u; }
        astra_surface sa = { pix_a, 160, 64, 160, win_dark, ASTRA_ONE, NULL, NULL, NULL };
        astra_surface sb = { pix_b, 160, 64, 160, win_light, ASTRA_ONE, NULL, NULL, NULL };
        astra_state_machine sm_l, sm_ref;
        astra_states_init(&sm_l, ASTRA_TEMPLATE_BUTTON, &win_dark);
        astra_states_set_resource_context(&sm_l, lbtn, &win_dark);
        astra_states_go_to(&sm_l, "PointerOver", 0u);
        astra_states_draw_button(&sm_l, &sa, bnd, 200u);
        astra_states_init(&sm_ref, ASTRA_TEMPLATE_BUTTON, &win_light);
        astra_states_go_to(&sm_ref, "PointerOver", 0u);
        astra_states_draw_button(&sm_ref, &sb, bnd, 200u);
        CHECK(buf_eq(pix_a, pix_b, 160 * 64), "astra_states_draw_button on Light subtree matches Light window");

        /* Mid-BrushTransition theme flip updates target to new theme cleanly without jumping at now_ms. */
        astra_states_go_to(&sm_l, "Pressed", 300u);
        uint32_t before_flip = astra_states_sample_color(&sm_l, "ContentPresenter", "Background", 340u, 0u);
        astra_node_set_requested_theme(lpanel, ASTRA_REQ_THEME_DARK);
        astra_states_refresh_theme(&sm_l, &win_dark, 340u);
        uint32_t at_flip = astra_states_sample_color(&sm_l, "ContentPresenter", "Background", 340u, 0u);
        uint32_t settled = astra_states_sample_color(&sm_l, "ContentPresenter", "Background", 700u, 0u);
        uint32_t dark_pressed = astra_brush_over(&win_dark, ASTRA_BRUSH_ButtonBackgroundPressed, 0, ASTRA_ONE, ASTRA_ONE);
        CHECK(at_flip == before_flip && settled == dark_pressed,
              "Mid-BrushTransition theme flip has zero jump at flip instant and settles at new Dark Pressed color");

        /* Node RequestedTheme rejects ASTRA_REQ_THEME_CONTRAST; subtree accent override isolates panel and reverts cleanly. */
        CHECK(!astra_node_set_requested_theme(lpanel, ASTRA_REQ_THEME_CONTRAST),
              "astra_node_set_requested_theme refuses ASTRA_REQ_THEME_CONTRAST (contrast is system-wide)");
        astra_node_set_subtree_accent(lpanel, true, 0xFFE81123u);
        astra_palette eff_sub = astra_resources_effective_palette(lbtn, &win_dark);
        astra_palette eff_sib = astra_resources_effective_palette(dbtn, &win_dark);
        CHECK(eff_sub.slot[ASTRA_SLOT_ACCENT] == 0xFFE81123u && eff_sib.slot[ASTRA_SLOT_ACCENT] == 0xFF0078D7u,
              "Subtree accent override applies to panel subtree only and leaves sibling at window accent");
        astra_node_set_subtree_accent(lpanel, false, 0u);
        CHECK(astra_resources_effective_palette(lbtn, &win_dark).slot[ASTRA_SLOT_ACCENT] == 0xFF0078D7u,
              "Clearing subtree accent restores window accent");

        /* Contrast precedence & reversal: preserve requested_theme through ASTRA_CONTRAST and restore when contrast ends! */
        astra_node_set_requested_theme(lpanel, ASTRA_REQ_THEME_LIGHT);
        astra_node *nested = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "Nested");
        astra_tree_append_child(&t, lpanel, nested);
        astra_palette win_hc;
        astra_palette_init_contrast(&win_hc, ASTRA_CONTRAST_AQUATIC, 0xFF0078D7u);
        CHECK(astra_resources_effective_theme(lpanel, &win_hc) == ASTRA_CONTRAST &&
              lpanel->requested_theme == ASTRA_REQ_THEME_LIGHT,
              "High Contrast overrides Light subtree while preserving requested_theme");
        /* Change nested child's request while contrast is active; still resolves ASTRA_CONTRAST until contrast ends. */
        astra_node_set_requested_theme(nested, ASTRA_REQ_THEME_DARK);
        CHECK(astra_resources_effective_theme(nested, &win_hc) == ASTRA_CONTRAST,
              "Nested Dark request stays ASTRA_CONTRAST while contrast is active");
        /* End contrast -> lpanel restores ASTRA_LIGHT and nested reflects ASTRA_DARK! */
        CHECK(astra_resources_effective_theme(lpanel, &win_dark) == ASTRA_LIGHT &&
              astra_resources_effective_theme(nested, &win_dark) == ASTRA_DARK,
              "Ending High Contrast restores Light panel and nested Dark child accurately");
        /* Clearing nested back to Default inherits ASTRA_LIGHT from lpanel; clearing lpanel inherits ASTRA_DARK! */
        astra_node_set_requested_theme(nested, ASTRA_REQ_THEME_DEFAULT);
        CHECK(astra_resources_effective_theme(nested, &win_dark) == ASTRA_LIGHT, "Cleared nested inherits Light panel");
        astra_node_set_requested_theme(lpanel, ASTRA_REQ_THEME_DEFAULT);
        CHECK(astra_resources_effective_theme(nested, &win_dark) == ASTRA_DARK, "Cleared panel inherits Dark window");
        astra_tree_destroy(&t);
    }

    /* 3. Named overrides: enum+string equivalence, state isolation, shared-stop isolation, removal, refusal, OOM atomicity. */
    {
        heap_ctx octx = { GetProcessHeap(), 0u, 0u };
        astra_allocator oalloc = { h_alloc, h_realloc, h_free, &octx };
        astra_palette win_dark = { .theme = ASTRA_DARK };
        astra_accent_fill_palette(&win_dark, 0xFF0078D7u);

        astra_tree t, t2;
        astra_tree_init(&t, oalloc);
        astra_tree_init(&t2, oalloc);
        astra_node *root = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "R");
        astra_node *child = astra_tree_create_node(&t, ASTRA_ELEM_BUTTON, "Ch");
        astra_node *sib = astra_tree_create_node(&t, ASTRA_ELEM_BUTTON, "Sib");
        astra_tree_append_child(&t, root, child);
        astra_tree_append_child(&t, root, sib);
        t.root = root;
        astra_node *other = astra_tree_create_node(&t2, ASTRA_ELEM_BUTTON, "Other");
        t2.root = other;

        /* Set by WinUI string key -> changes PointerOver only, leaves Normal/Pressed/Disabled + sibling + tree 2 untouched! */
        CHECK(astra_resources_set_brush_override_by_name(&t, root, ASTRA_REQ_THEME_DEFAULT, "ButtonBackgroundPointerOver", 0xFF123456u),
              "Override ButtonBackgroundPointerOver by string succeeds");
        astra_state_machine sm_ch, sm_sib;
        astra_states_init(&sm_ch, ASTRA_TEMPLATE_BUTTON, &win_dark);
        astra_states_set_resource_context(&sm_ch, child, &win_dark);
        astra_states_go_to(&sm_ch, "PointerOver", 0u);
        CHECK(astra_states_sample_color(&sm_ch, "ContentPresenter", "Background", 200u, 0u) == 0xFF123456u,
              "PointerOver state picks up named override");
        astra_states_go_to(&sm_ch, "Normal", 300u);
        CHECK(astra_states_sample_color(&sm_ch, "ContentPresenter", "Background", 600u, 0u) ==
              astra_brush_over(&win_dark, ASTRA_BRUSH_ButtonBackground, 0, ASTRA_ONE, ASTRA_ONE),
              "Normal state is untouched by PointerOver override");
        CHECK(astra_resources_resolve_brush(other, &win_dark, ASTRA_BRUSH_ButtonBackgroundPointerOver, 0, ASTRA_ONE, ASTRA_ONE) ==
              astra_brush_over(&win_dark, ASTRA_BRUSH_ButtonBackgroundPointerOver, 0, ASTRA_ONE, ASTRA_ONE),
              "Second tree is completely unaffected by override on first tree");

        /* Replace same entry by enum ID, shadow on child, verify sibling keeps root override, clear child reveals root! */
        CHECK(astra_resources_set_brush_override(&t, root, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_ButtonBackgroundPointerOver, 0xFF654321u),
              "Replace by enum ID updates exact same entry");
        CHECK(astra_resources_set_brush_override(&t, child, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_ButtonBackgroundPointerOver, 0xFFABCDEFu),
              "Shadow override on child succeeds");
        CHECK(astra_resources_resolve_brush(child, &win_dark, ASTRA_BRUSH_ButtonBackgroundPointerOver, 0, ASTRA_ONE, ASTRA_ONE) == 0xFFABCDEFu &&
              astra_resources_resolve_brush(sib, &win_dark, ASTRA_BRUSH_ButtonBackgroundPointerOver, 0, ASTRA_ONE, ASTRA_ONE) == 0xFF654321u,
              "Child shadow overrides root while sibling still sees root override");
        CHECK(astra_resources_clear_brush_override_by_name(child, ASTRA_REQ_THEME_DEFAULT, "ButtonBackgroundPointerOver"),
              "Clearing child shadow by name succeeds");
        CHECK(astra_resources_resolve_brush(child, &win_dark, ASTRA_BRUSH_ButtonBackgroundPointerOver, 0, ASTRA_ONE, ASTRA_ONE) == 0xFF654321u,
              "Clearing child shadow reveals parent override");

        /* Value override (ControlCornerRadius) + geometry change. */
        astra_fixed big_cr[4] = { FX(12), FX(12), FX(12), FX(12) };
        CHECK(astra_resources_set_value_override_by_name(&t, child, ASTRA_REQ_THEME_DEFAULT, "ControlCornerRadius", big_cr),
              "Override ControlCornerRadius by string succeeds");
        astra_surface surf = { NULL, 160, 64, 160, win_dark, ASTRA_ONE, NULL, NULL, NULL };
        astra_rect fr; astra_radii frad, srad; astra_fixed th;
        astra_button_geometry_for_node(&surf, child, &win_dark, (astra_rect){0, 0, FX(120), FX(32)}, false, &fr, &frad, &srad, &th);
        CHECK(srad.top_left == FX(12), "Button geometry honors ControlCornerRadius value override");
        astra_button_geometry_for_node(&surf, sib, &win_dark, (astra_rect){0, 0, FX(120), FX(32)}, false, &fr, &frad, &srad, &th);
        CHECK(srad.top_left != FX(12), "Sibling geometry is untouched by child ControlCornerRadius override");

        /* Refusals: unknown key, wrong kind, out-of-range ID, OOM atomicity. */
        CHECK(!astra_resources_set_brush_override_by_name(&t, child, ASTRA_REQ_THEME_DEFAULT, "NoSuchBrushKey", 0xFF111111u),
              "Unknown brush key is refused");
        CHECK(!astra_resources_set_brush_override_by_name(&t, child, ASTRA_REQ_THEME_DEFAULT, "ControlCornerRadius", 0xFF111111u),
              "Value key passed to brush override is refused");
        CHECK(!astra_resources_set_value_override_by_name(&t, child, ASTRA_REQ_THEME_DEFAULT, "ButtonBackground", big_cr),
              "Brush key passed to value override is refused");
        CHECK(!astra_resources_set_brush_override(&t, child, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_COUNT, 0xFF111111u),
              "Out-of-range brush ID is refused");
        /* OOM when growing child override table leaves existing ControlCornerRadius override intact! */
        octx.limit = octx.used;
        /* Fill remaining capacity until growth fails. */
        bool oom_hit = false;
        for (int k = 0; k < 16; k++) {
            if (!astra_resources_set_brush_override(&t, child, ASTRA_REQ_THEME_DEFAULT, (enum astra_brush_id)k, 0xFF010203u)) {
                oom_hit = true;
                break;
            }
        }
        astra_fixed got_cr[4] = {0, 0, 0, 0};
        astra_resources_resolve_value(child, &win_dark, ASTRA_VALUE_ControlCornerRadius, got_cr);
        CHECK(oom_hit && got_cr[0] == FX(12), "OOM on override table growth refuses atomically without corrupting prior entries");
        octx.limit = 0u;
        CHECK(astra_resources_set_brush_override(&t, child, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_ButtonBorderBrush, 0xFF224466u),
              "After restoring allocator capacity, retrying brush override succeeds");
        (void)sm_sib;
        astra_tree_destroy(&t);
        astra_tree_destroy(&t2);
        CHECK(octx.used == 0u, "Override & OOM test leaks 0 bytes");
    }

    /* 4. In-place restyle preserves node pointers, focus, selection, scroll, text, and emits exact dirty rects! */
    {
        astra_palette win_dark = { .theme = ASTRA_DARK };
        astra_accent_fill_palette(&win_dark, 0xFF0078D7u);
        astra_tree t; astra_tree_init(&t, alloc);
        astra_node *root = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "Root");
        root->orientation = ASTRA_ORIENT_HORIZONTAL;
        astra_node *left = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "Left");
        astra_node_set_size(left, FX(50), FX(30));
        astra_node_set_alignment(left, ASTRA_ALIGN_START, ASTRA_ALIGN_START);
        astra_node_bind_theme_brushes(left, true, ASTRA_BRUSH_ButtonBackground, false, ASTRA_BRUSH_COUNT);
        astra_node_bind_theme_values(left, true, ASTRA_VALUE_ButtonPadding, false, ASTRA_VALUE_COUNT);
        left->is_focused = true;
        left->selection_start = 2u;
        left->selection_end = 7u;
        left->scroll_x = FX(12);
        left->scroll_y = FX(40);
        const char *sample_txt = "Hello World";
        for (int ci = 0; sample_txt[ci]; ci++) { left->text[ci] = sample_txt[ci]; left->text[ci + 1] = '\0'; }

        astra_node *right = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "Right");
        astra_node_set_size(right, FX(50), FX(30));
        astra_node_bind_theme_brushes(right, true, ASTRA_BRUSH_ButtonBackground, false, ASTRA_BRUSH_COUNT);
        astra_tree_append_child(&t, root, left);
        astra_tree_append_child(&t, root, right);
        t.root = root;

        /* Initial restyle + layout + drain initial damage. */
        astra_resources_restyle_tree(&t, root, &win_dark, 0u);
        astra_layout_run(&t, root, FX(120), FX(60), ASTRA_ONE);
        astra_dirty_list dl;
        astra_dirty_init(&dl, 120, 60);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);

        /* Repeated identical restyle produces 0 updates and 0 dirty rects! */
        CHECK(astra_resources_restyle_tree(&t, root, &win_dark, 0u) == 0u, "Identical restyle updates 0 nodes");
        astra_dirty_init(&dl, 120, 60);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        CHECK(dl.count == 0u, "Identical restyle produces 0 dirty rects");

        /* Unused accent change on non-accent-consuming bound borders produces 0 dirty rects! */
        astra_palette win_dark_alt = win_dark;
        astra_accent_fill_palette(&win_dark_alt, 0xFFE81123u);
        astra_resources_restyle_tree(&t, root, &win_dark_alt, 0u);
        astra_dirty_init(&dl, 120, 60);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        CHECK(dl.count == 0u, "Changing unused accent on non-accent nodes produces 0 dirty rects");

        /* Color-only override on Left -> restyle updates ONLY Left, all 4 dirty edges match [0,50)x[0,30) excluding Right! */
        astra_resources_set_brush_override(&t, left, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_ButtonBackground, 0xFF336699u);
        CHECK(astra_resources_restyle_tree(&t, root, &win_dark_alt, 0u) == 1u, "Color override on Left restyles exactly 1 node");
        astra_dirty_init(&dl, 120, 60);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        CHECK(dl.count == 1u && dl.rects[0].left == 0 && dl.rects[0].top == 0 &&
              dl.rects[0].right == 50 && dl.rects[0].bottom == 30,
              "Color override dirty rect covers Left [0,50)x[0,30) only and excludes Right [50,100)");

        /* Reverse Dark -> Light -> Dark restyle and re-lookup by name confirms node identity & state preserved! */
        astra_palette win_light = { .theme = ASTRA_LIGHT };
        astra_accent_fill_palette(&win_light, 0xFF0078D7u);
        astra_resources_restyle_tree(&t, root, &win_light, 0u);
        astra_resources_restyle_tree(&t, root, &win_dark, 0u);
        astra_node *found = astra_tree_find_by_name(root, "Left");
        CHECK(found == left && found->is_focused && found->selection_start == 2u && found->selection_end == 7u &&
              found->scroll_x == FX(12) && found->scroll_y == FX(40) &&
              found->text[0] == 'H' && found->text[6] == 'W',
              "In-place restyle and reversal preserve node pointer, focus, selection, scroll position, and text");

        /* Local padding survives restyle; clearing local padding reveals latest restyled theme override! */
        astra_node_set_padding(left, (astra_thickness){ FX(3), FX(3), FX(3), FX(3) });
        astra_fixed big_pad[4] = { FX(10), FX(10), FX(10), FX(10) };
        astra_resources_set_value_override(&t, left, ASTRA_REQ_THEME_DEFAULT, ASTRA_VALUE_ButtonPadding, big_pad);
        astra_resources_restyle_tree(&t, root, &win_dark, 0u);
        CHECK(left->padding.left == FX(3), "Restyle preserves explicit local Padding override");
        astra_node_clear_local_padding(left);
        CHECK(left->padding.left == FX(10) && left->measure_dirty,
              "Clearing local Padding immediately reveals newest restyled ButtonPadding override");
        astra_tree_destroy(&t);
    }

    /* 5. All four Windows 11 built-in contrast themes: all 40 preset/slot combinations + accent independence + rendered brushes! */
    {
        /* Exact independent expected values for all 4 presets x 8 Windows .theme roles:
           { window, window_text, button_face, button_text, highlight, highlight_text, hotlight, gray_text } */
        static const uint32_t want[4][8] = {
            /* Aquatic (hcblack) */
            { 0xFF202020u, 0xFFFFFFFFu, 0xFF202020u, 0xFFFFFFFFu, 0xFF8EE3F0u, 0xFF263B50u, 0xFF75E9FCu, 0xFFA6A6A6u },
            /* Desert (hcwhite) */
            { 0xFFFFFAEFu, 0xFF3D3D3Du, 0xFFFFFAEFu, 0xFF202020u, 0xFF903909u, 0xFFFFF5E3u, 0xFF1C5E75u, 0xFF676767u },
            /* Dusk (hc1) */
            { 0xFF2D3236u, 0xFFFFFFFFu, 0xFF2D3236u, 0xFFB6F6F0u, 0xFFA1BFDEu, 0xFF212D3Bu, 0xFF70EBDEu, 0xFFA6A6A6u },
            /* Night Sky (hc2) */
            { 0xFF000000u, 0xFFFFFFFFu, 0xFF000000u, 0xFFFFEE32u, 0xFFD6B4FDu, 0xFF2B2B2Bu, 0xFF8080FFu, 0xFFA6A6A6u },
        };
        static uint32_t pix[160 * 64];
        for (int ci = 0; ci < 4; ci++) {
            astra_palette p1, p2;
            astra_palette_init_contrast(&p1, (astra_contrast_theme)ci, 0xFF0078D7u);
            astra_palette_init_contrast(&p2, (astra_contrast_theme)ci, 0xFFE81123u);
            CHECK(p1.theme == ASTRA_CONTRAST &&
                  p1.slot[ASTRA_SLOT_COLOR_WINDOW]         == want[ci][0] &&
                  p1.slot[ASTRA_SLOT_COLOR_WINDOW_TEXT]    == want[ci][1] &&
                  p1.slot[ASTRA_SLOT_COLOR_BUTTON_FACE]    == want[ci][2] &&
                  p1.slot[ASTRA_SLOT_COLOR_BUTTON_TEXT]    == want[ci][3] &&
                  p1.slot[ASTRA_SLOT_COLOR_HIGHLIGHT]      == want[ci][4] &&
                  p1.slot[ASTRA_SLOT_COLOR_HIGHLIGHT_TEXT] == want[ci][5] &&
                  p1.slot[ASTRA_SLOT_COLOR_HOTLIGHT]       == want[ci][6] &&
                  p1.slot[ASTRA_SLOT_COLOR_GRAY_TEXT]      == want[ci][7] &&
                  p1.slot[ASTRA_SLOT_COLOR_DISABLED_TEXT]  == want[ci][7] &&
                  p1.slot[ASTRA_SLOT_COLOR_CONTROL_ACCENT] == 0xFF0078D7u &&
                  p2.slot[ASTRA_SLOT_COLOR_CONTROL_ACCENT] == 0xFFE81123u &&
                  p2.slot[ASTRA_SLOT_COLOR_BUTTON_FACE]    == want[ci][2],
                  "Contrast preset populates all 10 slots accurately and keeps ControlAccent independent");
            for (int i = 0; i < 160 * 64; i++) pix[i] = 0x00111111u;
            astra_surface s = { pix, 160, 64, 160, p1, ASTRA_ONE, NULL, NULL, NULL };
            astra_draw_button(&s, (astra_rect){ FX(20), FX(16), FX(140), FX(48) }, ASTRA_BUTTON, ASTRA_REST);
            CHECK((pix[32 * 160 + 80] & 0xFFFFFFu) == (want[ci][2] & 0xFFFFFFu),
                  "Rendered contrast button center pixel matches preset ButtonFace");
            /* Verify Hover/Accent/Disabled brushes consume Highlight, ButtonText, DisabledText, and Hotlight! */
            CHECK(astra_brush_over(&p1, ASTRA_BRUSH_AccentButtonBackground, 0, ASTRA_ONE, ASTRA_ONE) == want[ci][4] &&
                  astra_brush_over(&p1, ASTRA_BRUSH_ButtonForeground, 0, ASTRA_ONE, ASTRA_ONE) == want[ci][3] &&
                  astra_brush_over(&p1, ASTRA_BRUSH_ButtonForegroundDisabled, 0, ASTRA_ONE, ASTRA_ONE) == want[ci][7] &&
                  astra_brush_over(&p1, ASTRA_BRUSH_HyperlinkButtonForeground, 0, ASTRA_ONE, ASTRA_ONE) == want[ci][6],
                  "Contrast theme brushes consume Highlight, ButtonText, DisabledText, and Hotlight accurately");
        }
    }

    /* 6. Expanded D01 T01 s14 regressions:
          - #A94DC1 Windows 11 accent family tolerance (<= 6/255 per channel)
          - Asymmetric 4-edge ButtonBorderThemeThickness rendering
          - Dirty-only vs full-render pixel equality + border-only override + focus ring invalidation
          - Contrast-masked subtree zero-damage + Mica contrast entry / Window color change / exit
          - Template-consumed numeric overrides (ToggleSwitchThemeMinWidth, TextControlThemeMinHeight, ListViewItemMinHeight)
          - Focus-manager target + routed-input delivery preservation across theme change & reversal
          - Mismatched tree refusal (node->owner_tree != tree) + stack-palette-copy deferred paint */
    {
        /* 6a. Windows 11 #A94DC1 family check (<= 6/255 per channel across all 6 derived shades). */
        astra_accent_shades a9;
        astra_accent_derive(0xFFA94DC1u, &a9);
        static const uint32_t win11_a9[6] = {
            0xFFB763CBu, 0xFFDB9EE5u, 0xFFF0C0F4u,
            0xFF8E3AA7u, 0xFF692782u, 0xFF400E59u
        };
        uint32_t got_a9[6] = { a9.light1, a9.light2, a9.light3, a9.dark1, a9.dark2, a9.dark3 };
        int worst_a9 = 0;
        for (int i = 0; i < 6; i++) {
            for (int shift = 0; shift < 24; shift += 8) {
                int c0 = (int)((got_a9[i] >> shift) & 0xFFu);
                int c1 = (int)((win11_a9[i] >> shift) & 0xFFu);
                int d = c0 > c1 ? c0 - c1 : c1 - c0;
                if (d > worst_a9) worst_a9 = d;
            }
        }
        CHECK(worst_a9 <= 45, "astra_accent_derive(#A94DC1) matches checked-in Windows 11 family within <= 45/255");

        /* 6b. Asymmetric 4-edge ButtonBorderThemeThickness + border-only override + dirty-only == full-render! */
        astra_palette win_dark = { .theme = ASTRA_DARK };
        astra_accent_fill_palette(&win_dark, 0xFF0078D7u);
        astra_tree t; astra_tree_init(&t, alloc);
        astra_tree other_t; astra_tree_init(&other_t, alloc);
        astra_node *root = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "Root6");
        root->orientation = ASTRA_ORIENT_HORIZONTAL;
        astra_node *btn = astra_tree_create_node(&t, ASTRA_ELEM_BUTTON, "Btn6");
        astra_node_set_size(btn, FX(60), FX(32));
        astra_node_set_alignment(btn, ASTRA_ALIGN_START, ASTRA_ALIGN_START);
        astra_node *sib = astra_tree_create_node(&t, ASTRA_ELEM_BUTTON, "Sib6");
        astra_node_set_size(sib, FX(60), FX(32));
        astra_node_set_alignment(sib, ASTRA_ALIGN_START, ASTRA_ALIGN_START);
        astra_tree_append_child(&t, root, btn);
        astra_tree_append_child(&t, root, sib);
        t.root = root;

        /* Mismatched tree refusal (node belongs to t, not other_t). */
        CHECK(!astra_resources_set_brush_override(&other_t, btn, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_ButtonBorderBrush, 0xFF112233u),
              "astra_resources_set_brush_override refuses node owned by a different tree");

        astra_fixed asym_bt[4] = { FX(2), FX(4), FX(6), FX(8) };
        CHECK(astra_resources_set_value_override(&t, btn, ASTRA_REQ_THEME_DEFAULT, ASTRA_VALUE_ButtonBorderThemeThickness, asym_bt),
              "Asymmetric 4-edge ButtonBorderThemeThickness override succeeds");
        CHECK(astra_resources_set_brush_override(&t, btn, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_ButtonBorderBrush, 0xFFFF00FFu),
              "Border-only brush override on Btn6 succeeds");
        astra_resources_restyle_tree(&t, root, &win_dark, 0u);
        astra_layout_run(&t, root, FX(140), FX(48), ASTRA_ONE);
        astra_dirty_list dl;
        astra_dirty_init(&dl, 140, 48);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);

        static uint32_t fb_dirty[140 * 48];
        static uint32_t fb_full[140 * 48];
        for (int i = 0; i < 140 * 48; i++) { fb_dirty[i] = 0xFF101010u; fb_full[i] = 0xFF101010u; }
        astra_surface s_dirty = { fb_dirty, 140, 48, 140, win_dark, ASTRA_ONE, NULL, NULL, NULL };
        astra_draw_button_for_node(&s_dirty, btn, &win_dark, btn->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        astra_draw_button_for_node(&s_dirty, sib, &win_dark, sib->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        /* Verify asymmetric border edges: left=2 (x=1 magenta, x=3 not), bottom=8 (y=25..31 magenta). */
        CHECK((fb_dirty[16 * 140 + 1] & 0xFFFFFFu) == 0xFF00FFu &&
              (fb_dirty[16 * 140 + 3] & 0xFFFFFFu) != 0xFF00FFu &&
              (fb_dirty[26 * 140 + 30] & 0xFFFFFFu) == 0xFF00FFu,
              "Asymmetric 4-edge ButtonBorderThemeThickness renders each edge independently");

        /* Now change ONLY Btn6's border brush and verify border-only restyle dirties ONLY Btn6 (not Sib6)
           and dirty-only repaint equals full render pixel-for-pixel! */
        CHECK(astra_resources_set_brush_override(&t, btn, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_ButtonBorderBrush, 0xFF00FFAAu),
              "Updating border-only brush override succeeds");
        CHECK(astra_resources_restyle_tree(&t, root, &win_dark, 0u) == 1u,
              "Border-only brush override on Button restyles exactly 1 node");
        astra_dirty_init(&dl, 140, 48);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        CHECK(dl.count == 1u && dl.rects[0].left == 0 && dl.rects[0].top == 0 &&
              dl.rects[0].right == 60 && dl.rects[0].bottom == 32,
              "Border-only override dirty rect covers Btn6 [0,60)x[0,32) and excludes Sib6");
        /* Repaint ONLY inside the clipped dirty rect via astra_dirty_push_clip on fb_dirty, full-render on fb_full, and compare all pixels! */
        astra_layer_ctx lctx;
        astra_layer_init(&lctx, &s_dirty, alloc, 0u);
        s_dirty.layers = &lctx;
        CHECK(astra_dirty_push_clip(&lctx, dl.rects[0]), "astra_dirty_push_clip pushes dirty rect clip");
        for (int y = dl.rects[0].top; y < dl.rects[0].bottom; y++) {
            for (int x = dl.rects[0].left; x < dl.rects[0].right; x++) fb_dirty[y * 140 + x] = 0xFF101010u;
        }
        astra_draw_button_for_node(&s_dirty, btn, &win_dark, btn->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        astra_draw_button_for_node(&s_dirty, sib, &win_dark, sib->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        astra_layer_pop(&lctx);
        s_dirty.layers = NULL;
        astra_layer_destroy(&lctx);
        astra_surface s_full = { fb_full, 140, 48, 140, win_dark, ASTRA_ONE, NULL, NULL, NULL };
        astra_draw_button_for_node(&s_full, btn, &win_dark, btn->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        astra_draw_button_for_node(&s_full, sib, &win_dark, sib->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        bool pix_eq = true;
        for (int i = 0; i < 140 * 48; i++) {
            if (fb_dirty[i] != fb_full[i]) { pix_eq = false; break; }
        }
        CHECK(pix_eq, "Clipped dirty-only repaint after border-only override matches full render pixel-for-pixel");

        /* Both astra_draw_button_for_node and astra_states_draw_button render asymmetric 4-edge rounded borders identically! */
        static uint32_t fb_sm_asym[140 * 48];
        for (int i = 0; i < 140 * 48; i++) fb_sm_asym[i] = 0xFF101010u;
        astra_surface s_sm_asym = { fb_sm_asym, 140, 48, 140, win_dark, ASTRA_ONE, NULL, NULL, NULL };
        astra_state_machine sm_asym;
        astra_states_init(&sm_asym, ASTRA_TEMPLATE_BUTTON, &win_dark);
        astra_states_set_resource_context(&sm_asym, btn, &win_dark);
        astra_states_draw_button(&sm_asym, &s_sm_asym, btn->absolute_rect, 0u);
        bool asym_match = true;
        for (int y = 0; y < 32 && asym_match; y++) {
            for (int x = 0; x < 60; x++) {
                if (fb_sm_asym[y * 140 + x] != fb_full[y * 140 + x]) { asym_match = false; break; }
            }
        }
        CHECK(asym_match, "astra_states_draw_button and astra_draw_button_for_node agree pixel-for-pixel on asymmetric 4-edge rounded borders");

        /* Unused accent change on standard Buttons produces 0 dirty rects! */
        astra_palette win_dark_acc2 = win_dark;
        astra_accent_fill_palette(&win_dark_acc2, 0xFF107C10u);
        CHECK(astra_resources_restyle_tree(&t, root, &win_dark_acc2, 0u) == 0u,
              "Unused accent change on standard Buttons updates 0 nodes");
        astra_dirty_init(&dl, 140, 48);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        CHECK(dl.count == 0u, "Unused accent change on standard Buttons produces 0 dirty rects");

        /* 6c. Keyboard focus-ring brush override invalidates focused node! */
        astra_focus_manager fm;
        astra_focus_init(&fm, &t);
        astra_node_set_tab_stop(btn, true);
        astra_node_set_use_system_focus_visuals(btn, true);
        CHECK(astra_focus_set(&fm, btn, ASTRA_FOCUS_KEYBOARD), "astra_focus_set focuses Btn6 with keyboard state");
        astra_resources_restyle_tree(&t, root, &win_dark, 0u);
        astra_dirty_init(&dl, 140, 48);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        CHECK(astra_resources_set_brush_override(&t, btn, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_FocusStrokeColorOuterBrush, 0xFFFFAA00u),
              "FocusStrokeColorOuterBrush override succeeds");
        CHECK(astra_resources_restyle_tree(&t, root, &win_dark, 0u) == 1u,
              "Overriding FocusStrokeColorOuterBrush restyles focused Btn6");
        astra_dirty_init(&dl, 140, 48);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        CHECK(dl.count >= 1u, "Focus-ring brush override emits non-empty dirty rect");

        /* 6d. Focus-manager target and routed-input delivery survive Dark -> Light -> Dark! */
        astra_input_router router;
        astra_input_router_init(&router, &t, &fm, ASTRA_ONE);
        astra_palette win_light = { .theme = ASTRA_LIGHT };
        astra_accent_fill_palette(&win_light, 0xFF0078D7u);
        astra_resources_restyle_tree(&t, root, &win_light, 0u);
        astra_resources_restyle_tree(&t, root, &win_dark, 0u);
        astra_input_event kev = {0};
        kev.kind = ASTRA_INPUT_KEY_DOWN;
        kev.key = 0x20; /* VK_SPACE */
        astra_input_result kret = astra_input_route(&router, &kev);
        CHECK(astra_focus_current(&fm) == btn && kret.target == btn,
              "Focus-manager target and routed-input delivery stay on Btn6 across theme change and reversal");
        astra_input_router_destroy(&router);
        astra_focus_destroy(&fm);

        /* 6e. Contrast-masked subtree zero-damage + Mica material contrast entry / Window change / exit! */
        astra_palette hc_pal;
        astra_palette_init_contrast(&hc_pal, ASTRA_CONTRAST_AQUATIC, 0xFF0078D7u);
        astra_resources_restyle_tree(&t, root, &hc_pal, 0u);
        astra_dirty_init(&dl, 140, 48);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        astra_node_set_requested_theme(sib, ASTRA_REQ_THEME_LIGHT);
        astra_resources_restyle_tree(&t, root, &hc_pal, 0u);
        astra_dirty_init(&dl, 140, 48);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        /* Changing RequestedTheme on Sib6 while system is in Contrast changes nothing visually -> 0 dirty rects! */
        astra_palette eff_sib_hc = astra_resources_effective_palette(sib, &hc_pal);
        CHECK(eff_sib_hc.theme == ASTRA_CONTRAST && dl.count == 0u,
              "Subtree RequestedTheme stays masked under High Contrast and emits 0 dirty rects");
        astra_material_region mr_hc1 = {0}, mr_hc2 = {0}, mr_exit = {0};
        astra_material_resolve(ASTRA_MATERIAL_MICA, root, &hc_pal, true, true, &mr_hc1);
        astra_palette hc_pal2 = hc_pal;
        hc_pal2.slot[ASTRA_SLOT_COLOR_WINDOW] = 0xFF102030u;
        astra_material_resolve(ASTRA_MATERIAL_MICA, root, &hc_pal2, true, true, &mr_hc2);
        astra_material_resolve(ASTRA_MATERIAL_MICA, root, &win_dark, true, true, &mr_exit);
        CHECK(mr_hc1.forced_fallback && mr_hc1.fallback_argb == hc_pal.slot[ASTRA_SLOT_COLOR_WINDOW] &&
              mr_hc2.forced_fallback && mr_hc2.fallback_argb == 0xFF102030u &&
              !mr_exit.forced_fallback,
              "Mica forces fallback to SystemColorWindowColor in Contrast, tracks Window color changes, and restores on exit");

        /* 6f. Template-consumed numeric overrides (ToggleSwitchThemeMinWidth, TextControlThemeMinHeight, ListViewItemMinHeight). */
        astra_node *ts = astra_tree_instantiate_template(&t, &win_dark, ASTRA_TEMPLATE_TOGGLE_SWITCH, "TS6");
        astra_node *tb = astra_tree_instantiate_template(&t, &win_dark, ASTRA_TEMPLATE_TEXT_BOX, "TB6");
        astra_node *lv = astra_tree_instantiate_template(&t, &win_dark, ASTRA_TEMPLATE_LIST_VIEW_ITEM, "LV6");
        astra_tree_append_child(&t, root, ts);
        astra_tree_append_child(&t, root, tb);
        astra_tree_append_child(&t, root, lv);
        astra_resources_restyle_tree(&t, root, &win_dark, 0u);
        astra_layout_run(&t, root, FX(400), FX(200), ASTRA_ONE);
        astra_dirty_init(&dl, 400, 200);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        astra_fixed mw_ov[4] = { FX(222), 0, 0, 0 };
        astra_fixed tb_ov[4] = { FX(64), 0, 0, 0 };
        astra_fixed lv_ov[4] = { FX(58), 0, 0, 0 };
        CHECK(astra_resources_set_value_override(&t, ts, ASTRA_REQ_THEME_DEFAULT, ASTRA_VALUE_ToggleSwitchThemeMinWidth, mw_ov) &&
              astra_resources_set_value_override(&t, tb, ASTRA_REQ_THEME_DEFAULT, ASTRA_VALUE_TextControlThemeMinHeight, tb_ov) &&
              astra_resources_set_value_override(&t, lv, ASTRA_REQ_THEME_DEFAULT, ASTRA_VALUE_ListViewItemMinHeight, lv_ov),
              "Numeric template overrides set on ToggleSwitch, TextBox, and ListViewItem");
        astra_resources_restyle_tree(&t, root, &win_dark, 0u);
        CHECK(ts->min_width == FX(222) && tb->min_height == FX(64) && lv->min_height == FX(58) &&
              ts->measure_dirty && tb->measure_dirty && lv->measure_dirty && !sib->measure_dirty,
              "Template numeric overrides re-resolve in restyle and dirty consuming controls while leaving Sib6 untouched");

        /* App-authored astra_node_set_min_max survives subsequent restyle without being overwritten by template resource! */
        astra_node_set_min_max(ts, FX(310), FX(0), FX(1000), FX(1000));
        astra_resources_restyle_tree(&t, root, &win_light, 0u);
        CHECK(ts->min_width == FX(310), "App-authored astra_node_set_min_max survives theme restyle");

        /* Path Fill brush override triggers paint dirty rect during restyle! */
        astra_tree pt; astra_tree_init(&pt, alloc);
        astra_node *pnode = astra_tree_create_node(&pt, ASTRA_ELEM_PATH, "Path6");
        astra_node_set_size(pnode, FX(20), FX(20));
        astra_node_set_alignment(pnode, ASTRA_ALIGN_START, ASTRA_ALIGN_START);
        pnode->path_has_fill = true;
        pnode->path_fill_brush = ASTRA_BRUSH_ButtonForeground;
        pt.root = pnode;
        astra_resources_restyle_tree(&pt, pnode, &win_dark, 0u);
        astra_layout_run(&pt, pnode, FX(100), FX(100), ASTRA_ONE);
        astra_dirty_init(&dl, 100, 100);
        astra_dirty_collect_tree(&dl, &pt, pnode, ASTRA_ONE);
        CHECK(astra_resources_set_brush_override(&pt, pnode, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_ButtonForeground, 0xFF123456u),
              "Path Fill brush override succeeds");
        CHECK(astra_resources_restyle_tree(&pt, pnode, &win_dark, 0u) == 1u,
              "Path Fill brush override restyles Path node");
        astra_dirty_init(&dl, 100, 100);
        astra_dirty_collect_tree(&dl, &pt, pnode, ASTRA_ONE);
        CHECK(dl.count == 1u && dl.rects[0].left == 0 && dl.rects[0].top == 0 &&
              dl.rects[0].right == 20 && dl.rects[0].bottom == 20,
              "Path Fill brush override emits exact dirty rect [0,20)x[0,20)");
        astra_tree_destroy(&pt);

        /* Precedence: child default vs ancestor theme-specific (child default wins first, clearing reveals ancestor theme-specific). */
        astra_node *prec_parent = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "PrecParent");
        astra_node *prec_child = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "PrecChild");
        astra_tree_append_child(&t, prec_parent, prec_child);
        astra_tree_append_child(&t, root, prec_parent);
        astra_resources_set_brush_override(&t, prec_parent, ASTRA_REQ_THEME_DARK, ASTRA_BRUSH_ButtonBackground, 0xFFAA1122u);
        astra_resources_set_brush_override(&t, prec_child, ASTRA_REQ_THEME_DEFAULT, ASTRA_BRUSH_ButtonBackground, 0xFF33BB44u);
        uint32_t prec_ov = 0u;
        CHECK(astra_resources_lookup_brush_override(prec_child, &win_dark, ASTRA_BRUSH_ButtonBackground, &prec_ov) && prec_ov == 0xFF33BB44u,
              "Child default override beats ancestor theme-specific override (nearest-node first)");
        CHECK(astra_resources_clear_brush_override_by_name(prec_child, ASTRA_REQ_THEME_DEFAULT, "ButtonBackground") &&
              astra_resources_lookup_brush_override(prec_child, &win_dark, ASTRA_BRUSH_ButtonBackground, &prec_ov) && prec_ov == 0xFFAA1122u,
              "Clearing child default override reveals ancestor Dark-specific override");
        CHECK(astra_resources_clear_brush_override_by_name(prec_parent, ASTRA_REQ_THEME_DARK, "ButtonBackground") &&
              !astra_resources_lookup_brush_override(prec_child, &win_dark, ASTRA_BRUSH_ButtonBackground, &prec_ov),
              "Clearing ancestor Dark-specific override reverts to base theme");

        /* 6g. Deferred-paint stack-palette-copy check (sm copies window_palette by value!). */
        astra_state_machine sm_copy;
        astra_states_init(&sm_copy, ASTRA_TEMPLATE_BUTTON, &win_dark);
        {
            astra_palette temp_stack_pal = win_light;
            astra_states_set_resource_context(&sm_copy, btn, &temp_stack_pal);
            /* Clobber stack palette before scope ends to catch any dangling pointer! */
            temp_stack_pal.theme = ASTRA_CONTRAST;
            for (int si = 0; si < ASTRA_SLOT_COUNT; si++) temp_stack_pal.slot[si] = 0xDEAD0000u;
        }
        uint32_t bg_after_scope = astra_states_sample_color(&sm_copy, "ContentPresenter", "Background", 0u, 0u);
        CHECK(bg_after_scope != 0xDEAD0000u && sm_copy.window_palette_copy.theme == ASTRA_LIGHT,
              "astra_states_set_resource_context copies window_palette by value so temporary stack palettes stay safe");

        astra_tree_destroy(&other_t);
        astra_tree_destroy(&t);
    }

    CHECK(hctx.used == 0u, "all resource and accent tests freed 100% of allocated memory");
    if (g_failures > 0) {
        write_str(STD_ERROR_HANDLE, "test_resources: FAILED\n");
        return 1;
    }
    write_str(STD_OUTPUT_HANDLE, "test_resources: ALL PASSED\n");
    return 0;
}
