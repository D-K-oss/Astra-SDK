/* Astra SDK: Tier 1 end-to-end window WndProc -> astra_win_event_to_input -> ui/input.c test. */
#include <astra-os/window.h>
#include <astra-os/win_host.h>
#include "../../src/window_state.h"
#include "focus.h"
#include "host.h"
#include "input.h"
#include "tree.h"
#include <windows.h>

static void print_str(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)n, &written, NULL);
}

static void print_i64(int64_t v) {
    char buf[32];
    int n = 0;
    uint64_t u;
    if (v < 0) {
        print_str("-");
        u = (uint64_t)(-(v + 1)) + 1u;
    } else {
        u = (uint64_t)v;
    }
    if (u == 0) buf[n++] = '0';
    while (u > 0) {
        buf[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    DWORD written = 0;
    for (int i = n - 1; i >= 0; --i) {
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), &buf[i], 1, &written, NULL);
    }
}

typedef struct win_test_ctx {
    astra_tree tree;
    astra_focus_manager fm;
    astra_input_router router;
    astra_node *btn;
    astra_node *btn_a;
    astra_node *btn_ru;
    astra_node *btn_tr_i;
    astra_node *btn_tr_idot;
    bool posted;
    bool ru_activated;
    bool a_falsely_activated;
    bool tr_auto_activated;
    int wheel_v;
    int wheel_h;
    int cancel_count;
    int dpi_events;
    int last_dpi;
    uint32_t text_cps[8];
    int text_count;
    int access_hits;
    bool f10_seen_no_alt;
    bool alt_s_seen_with_alt;
    bool alt_up_seen_no_alt;
    bool touch_cancel_zero_xy;
    bool neg_coord_ok;
} win_test_ctx;

static bool on_routed(astra_routed_event *ev, ASTRA_CONTEXT void *ctx) {
    win_test_ctx *c = (win_test_ctx *)ctx;
    if (ev->input.kind == ASTRA_INPUT_POINTER_WHEEL && ev->current_target == c->btn && ev->original_target == c->btn) {
        if (ev->input.wheel_dy != 0) c->wheel_v += ev->input.wheel_dy;
        if (ev->input.wheel_dx != 0) c->wheel_h += ev->input.wheel_dx;
        ev->handled = true;
        return true;
    }
    if (ev->input.kind == ASTRA_INPUT_TEXT && ev->current_target == ev->original_target) {
        if (c->text_count < 8) c->text_cps[c->text_count++] = ev->input.codepoint;
        ev->handled = true;
        return true;
    }
    return false;
}

static bool on_event(astra_window *window, const astra_event *wev) {
    win_test_ctx *c = (win_test_ctx *)window->user;
    if (!c || !wev) return false;
    if (wev->kind == ASTRA_POINTER_CANCEL) c->cancel_count++;
    if (wev->kind == ASTRA_TOUCH_CANCEL && wev->x == 0 && wev->y == 0 && wev->pointer_id == 9u) {
        c->touch_cancel_zero_xy = true;
    }
    if (wev->kind == ASTRA_KEY_DOWN && wev->key == VK_F10 && (wev->mods & ASTRA_MOD_ALT) == 0u) {
        c->f10_seen_no_alt = true;
    }
    if (wev->kind == ASTRA_KEY_DOWN && wev->key == 'S' && (wev->mods & ASTRA_MOD_ALT) != 0u) {
        c->alt_s_seen_with_alt = true;
    }
    if (wev->kind == ASTRA_KEY_UP && wev->key == VK_MENU && (wev->mods & ASTRA_MOD_ALT) == 0u) {
        c->alt_up_seen_no_alt = true;
    }
    if (wev->kind == ASTRA_DPI_CHANGED) {
        c->dpi_events++;
        c->last_dpi = wev->dpi;
    }
    astra_input_event iev;
    if (!astra_win_event_to_input(wev, &iev)) return false;
    if (wev->kind == ASTRA_POINTER_MOVE && wev->x == -10 && wev->y == -5 &&
        iev.dev_x == (-10 * ASTRA_ONE) && iev.dev_y == (-5 * ASTRA_ONE)) {
        c->neg_coord_ok = true;
    }
    astra_input_result res = astra_input_route(&c->router, &iev);
    if (res.outcome == ASTRA_INPUT_OUTCOME_ACCESS_KEY) c->access_hits++;
    return res.handled;
}

static RECT g_dpi_rect = { 100, 100, 460, 340 };

static void on_paint(astra_window *window, astra_canvas *canvas) {
    win_test_ctx *c = (win_test_ctx *)window->user;
    for (int i = 0; i < canvas->width * canvas->height; i++) canvas->pixels[i] = 0x00202020u;
    if (!c || c->posted || !window->state || !window->state->native) return;
    c->posted = true;
    HWND hwnd = window->state->native;

    WNDPROC proc = (WNDPROC)GetWindowLongPtrW(hwnd, GWLP_WNDPROC);
    if (!proc) { PostMessageW(hwnd, WM_CLOSE, 0, 0); return; }

    /* Compute screen coordinates of client (50, 35) for WM_MOUSEWHEEL / WM_POINTER* */
    RECT wr = { 0, 0, 0, 0 };
    GetWindowRect(hwnd, &wr);
    POINT origin = { wr.left, wr.top };
    ScreenToClient(hwnd, &origin);
    int screen_x = wr.left - origin.x + 50;
    int screen_y = wr.top - origin.y + 35;

    /* 1. Normal inside mouse click (proves voluntary ReleaseCapture does NOT cancel its own click!) */
    proc(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(50, 35));
    proc(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(50, 35));

    /* 2. Stolen capture + negative drag coordinates (defined fixed-point conversion) */
    proc(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(50, 35));
    proc(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((WORD)(SHORT)-10, (WORD)(SHORT)-5));
    proc(hwnd, WM_CAPTURECHANGED, 0, 0);
    proc(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(50, 35));

    /* 3. Vertical & horizontal wheel specifically targeting btn at (50, 35) */
    proc(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), MAKELPARAM(screen_x, screen_y));
    proc(hwnd, WM_MOUSEHWHEEL, MAKEWPARAM(0, (WORD)(SHORT)-120), MAKELPARAM(screen_x, screen_y));

    /* 4. Touch tap via WM_POINTERDOWN / WM_POINTERUP (pointer_id=7) -> 1 click, plus WM_POINTERCAPTURECHANGED (pointer_id=9) */
    proc(hwnd, 0x0246 /* WM_POINTERDOWN */, MAKEWPARAM(7, 0), MAKELPARAM(screen_x, screen_y));
    proc(hwnd, 0x0247 /* WM_POINTERUP */, MAKEWPARAM(7, 0), MAKELPARAM(screen_x, screen_y));
    proc(hwnd, 0x024C /* WM_POINTERCAPTURECHANGED */, MAKEWPARAM(9, 0), (LPARAM)hwnd);

    /* 5. Unicode text: BMP 'H', surrogate pair U+1F600, lone high surrogate + WM_KILLFOCUS + low surrogate 0xDC00
          (if WM_KILLFOCUS did NOT clear pending_high_surrogate, 0xDC00 would falsely emit U+10000!), then 'A' and WM_UNICHAR U+1F601. */
    proc(hwnd, WM_CHAR, (WPARAM)'H', 0);
    proc(hwnd, WM_CHAR, (WPARAM)0xD83Du, 0);
    proc(hwnd, WM_CHAR, (WPARAM)0xDE00u, 0);
    proc(hwnd, WM_CHAR, (WPARAM)0xD83Du, 0);
    proc(hwnd, WM_KILLFOCUS, 0, 0);
    proc(hwnd, WM_CHAR, (WPARAM)0xDC00u, 0);
    proc(hwnd, WM_CHAR, (WPARAM)'A', 0);
    proc(hwnd, WM_UNICHAR, (WPARAM)0x1F601u, 0);

    /* 6. WM_SYSKEYDOWN + WM_SYSCHAR: standalone F10 (bit 29 == 0 -> NO Alt modifier),
          Alt+S (WM_SYSKEYDOWN + WM_SYSCHAR -> AccessKey "S"), and Russian layout Alt+Ф
          (VK_A on WM_SYSKEYDOWN followed by WM_SYSCHAR U+0444 'ф' -> activates btn_ru "Ф", never btn_a "A"). */
    proc(hwnd, WM_SYSKEYDOWN, (WPARAM)VK_F10, 0);
    proc(hwnd, WM_SYSKEYDOWN, (WPARAM)'S', (LPARAM)(1L << 29));
    proc(hwnd, WM_SYSCHAR, (WPARAM)'s', (LPARAM)(1L << 29));
    proc(hwnd, WM_SYSKEYUP, (WPARAM)VK_MENU, 0);
    proc(hwnd, WM_SYSKEYDOWN, (WPARAM)'A', (LPARAM)(1L << 29));
    if (astra_focus_current(&c->fm) == c->btn_a) c->a_falsely_activated = true;
    proc(hwnd, WM_SYSCHAR, (WPARAM)0x0444u, (LPARAM)(1L << 29));
    if (astra_focus_current(&c->fm) == c->btn_ru) c->ru_activated = true;
    proc(hwnd, WM_SYSKEYUP, (WPARAM)VK_MENU, 0);

    /* 6b. R3-2: Turkish thread UI language automatically activates 'İ' over earlier 'I' without manual opt-in. */
    {
        typedef LANGID (WINAPI *set_thread_ui_lang_fn)(LANGID);
        typedef LANGID (WINAPI *get_thread_ui_lang_fn)(void);
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        set_thread_ui_lang_fn set_lang = k32 ? (set_thread_ui_lang_fn)(void *)GetProcAddress(k32, "SetThreadUILanguage") : NULL;
        get_thread_ui_lang_fn get_lang = k32 ? (get_thread_ui_lang_fn)(void *)GetProcAddress(k32, "GetThreadUILanguage") : NULL;
        if (set_lang && get_lang) {
            LANGID prev = get_lang();
            if (set_lang(0x041Fu) == 0x041Fu) {
                proc(hwnd, WM_SYSKEYDOWN, (WPARAM)'I', (LPARAM)(1L << 29));
                proc(hwnd, WM_SYSCHAR, (WPARAM)'i', (LPARAM)(1L << 29));
                if (astra_focus_current(&c->fm) == c->btn_tr_idot) c->tr_auto_activated = true;
                proc(hwnd, WM_SYSKEYUP, (WPARAM)VK_MENU, 0);
            }
            (void)set_lang(prev);
        }
    }

    /* 7. WM_DPICHANGED updates DPI to 144 (1.5x), then click at scaled device pixel (180, 60) -> logical (120, 40) inside btn [20..140, 20..60]! */
    proc(hwnd, WM_DPICHANGED, MAKEWPARAM(144, 144), (LPARAM)&g_dpi_rect);
    proc(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(180, 60));
    proc(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(180, 60));

    /* 8. Close cleanly via queued WM_CLOSE */
    PostMessageW(hwnd, WM_CLOSE, 0, 0);
}

int astra_main(void) {
    win_test_ctx ctx;
    for (size_t i = 0; i < sizeof(ctx); i++) ((uint8_t *)&ctx)[i] = 0;

    astra_window win = {
        .title = L"WindowInputTest",
        .width = 240,
        .height = 160,
        .user = &ctx,
        .paint = on_paint,
        .event = on_event,
    };
    astra_host host;
    astra_win_host_init(&host, &win);
    astra_allocator alloc = { host.alloc, host.realloc, host.free, host.ctx };
    if (!astra_tree_init(&ctx.tree, alloc)) return 2;
    astra_node *root = astra_tree_create_node(&ctx.tree, ASTRA_ELEM_CANVAS, "root");
    root->absolute_rect = (astra_rect){ 0, 0, 240 * ASTRA_ONE, 160 * ASTRA_ONE };
    ctx.tree.root = root;
    ctx.btn = astra_tree_create_node(&ctx.tree, ASTRA_ELEM_BUTTON, "btn");
    ctx.btn->absolute_rect = (astra_rect){ 20 * ASTRA_ONE, 20 * ASTRA_ONE, 140 * ASTRA_ONE, 60 * ASTRA_ONE };
    astra_node_set_access_key(ctx.btn, "S");
    astra_tree_append_child(&ctx.tree, root, ctx.btn);
    ctx.btn_a = astra_tree_create_node(&ctx.tree, ASTRA_ELEM_BUTTON, "btn_a");
    ctx.btn_a->absolute_rect = (astra_rect){ 20 * ASTRA_ONE, 70 * ASTRA_ONE, 80 * ASTRA_ONE, 100 * ASTRA_ONE };
    astra_node_set_access_key(ctx.btn_a, "A");
    astra_tree_append_child(&ctx.tree, root, ctx.btn_a);
    ctx.btn_ru = astra_tree_create_node(&ctx.tree, ASTRA_ELEM_BUTTON, "btn_ru");
    ctx.btn_ru->absolute_rect = (astra_rect){ 90 * ASTRA_ONE, 70 * ASTRA_ONE, 150 * ASTRA_ONE, 100 * ASTRA_ONE };
    astra_node_set_access_key(ctx.btn_ru, "\xD0\xA4"); /* Russian 'Ф' U+0424 */
    astra_tree_append_child(&ctx.tree, root, ctx.btn_ru);
    ctx.btn_tr_i = astra_tree_create_node(&ctx.tree, ASTRA_ELEM_BUTTON, "btn_tr_i");
    ctx.btn_tr_i->absolute_rect = (astra_rect){ 20 * ASTRA_ONE, 110 * ASTRA_ONE, 60 * ASTRA_ONE, 140 * ASTRA_ONE };
    astra_node_set_access_key(ctx.btn_tr_i, "I");
    astra_tree_append_child(&ctx.tree, root, ctx.btn_tr_i);
    ctx.btn_tr_idot = astra_tree_create_node(&ctx.tree, ASTRA_ELEM_BUTTON, "btn_tr_idot");
    ctx.btn_tr_idot->absolute_rect = (astra_rect){ 70 * ASTRA_ONE, 110 * ASTRA_ONE, 110 * ASTRA_ONE, 140 * ASTRA_ONE };
    astra_node_set_access_key(ctx.btn_tr_idot, "\xC4\xB0"); /* Turkish 'İ' U+0130 */
    astra_tree_append_child(&ctx.tree, root, ctx.btn_tr_idot);
    astra_focus_init(&ctx.fm, &ctx.tree);
    astra_input_router_init(&ctx.router, &ctx.tree, &ctx.fm, ASTRA_ONE);
    astra_input_router_set_handler(&ctx.router, on_routed, &ctx);

    bool ran = astra_window_run(&win, false);
    bool ok = ran &&
              (ctx.router.click_count == 3u) &&
              (ctx.router.last_clicked == ctx.btn) &&
              (ctx.cancel_count == 1) &&
              ctx.touch_cancel_zero_xy &&
              ctx.neg_coord_ok &&
              ctx.f10_seen_no_alt &&
              ctx.alt_s_seen_with_alt &&
              ctx.alt_up_seen_no_alt &&
              (ctx.wheel_v == 120) &&
              (ctx.wheel_h == -120) &&
              (ctx.text_count == 4 &&
               ctx.text_cps[0] == 'H' &&
               ctx.text_cps[1] == 0x1F600u &&
               ctx.text_cps[2] == 'A' &&
               ctx.text_cps[3] == 0x1F601u) &&
              (ctx.access_hits == 3) &&
              ctx.ru_activated &&
              !ctx.a_falsely_activated &&
              ctx.tr_auto_activated &&
              (ctx.dpi_events == 1 && ctx.last_dpi == 144 && ctx.router.scale == (ASTRA_ONE + ASTRA_ONE / 2));

    astra_input_router_destroy(&ctx.router);
    astra_focus_destroy(&ctx.fm);
    astra_tree_destroy(&ctx.tree);

    if (ok) {
        print_str("test_window_input: ALL PASSED\n");
        return 0;
    }
    print_str("test_window_input: FAILED ran="); print_i64(ran ? 1 : 0);
    print_str(" clicks="); print_i64((int64_t)ctx.router.click_count);
    print_str(" last_btn="); print_i64(ctx.router.last_clicked == ctx.btn ? 1 : 0);
    print_str(" cancel="); print_i64(ctx.cancel_count);
    print_str(" tcancel="); print_i64(ctx.touch_cancel_zero_xy ? 1 : 0);
    print_str(" neg="); print_i64(ctx.neg_coord_ok ? 1 : 0);
    print_str(" f10="); print_i64(ctx.f10_seen_no_alt ? 1 : 0);
    print_str(" alts="); print_i64(ctx.alt_s_seen_with_alt ? 1 : 0);
    print_str(" altup="); print_i64(ctx.alt_up_seen_no_alt ? 1 : 0);
    print_str(" wv="); print_i64(ctx.wheel_v);
    print_str(" wh="); print_i64(ctx.wheel_h);
    print_str(" tc="); print_i64(ctx.text_count);
    print_str(" ak="); print_i64(ctx.access_hits);
    print_str(" dpi="); print_i64(ctx.dpi_events);
    print_str(" last_dpi="); print_i64(ctx.last_dpi);
    print_str(" scale="); print_i64(ctx.router.scale);
    print_str("\n");
    return 1;
}
