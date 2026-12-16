/* Exits 0, or with the number of the first check that failed. */
#include <astra-os/appearance.h>
#include <astra-os/base.h>
#include <astra-os/win_host.h>
#include <astra-os/window.h>
#include "../../src/window_state.h"
#include <windows.h>
#include "caret.h"
#include "host.h"
#include "input.h"
#include "layer.h"
#include "layout.h"
#include "paragraph.h"
#include "resources.h"
#include "states.h"
#include "text.h"
#include "transition.h"
#include "tree.h"

static bool str_eq(const char *a, const char *b) {
    if (a == b) return true;
    if (!a || !b) return false;
    while (*a && *b) {
        if (*a != *b) return false;
        a++;
        b++;
    }
    return *a == *b;
}

/* Genuinely shorter v1 backing struct (no v2 fields exist in memory after now_ms). */
typedef struct host_v1_table {
    uint32_t version;
    uint32_t size;
    void *ctx;
    void *(*alloc)(void *ctx, size_t size);
    void *(*realloc)(void *ctx, void *ptr, size_t old_size, size_t new_size);
    void (*free)(void *ctx, void *ptr, size_t size);
    uint32_t (*now_ms)(void *ctx);
} host_v1_table;

static uint32_t v1_clock(void *ctx) {
    return *(const uint32_t *)ctx;
}

typedef enum rec_op {
    OP_ALLOC = 1,
    OP_REALLOC,
    OP_FREE,
    OP_NOW_MS,
    OP_CLIP_GET,
    OP_CLIP_SET,
    OP_CURSOR,
    OP_CARET,
    OP_IME,
    OP_OPEN_URL,
    OP_SOUND,
    OP_FILE_PICK,
    OP_ANNOUNCE
} rec_op;

typedef struct rec_event {
    rec_op op;
    void *ctx;
    int32_t arg;
} rec_event;

enum { REC_POOL_CAP = 256 * 1024, REC_LOG_CAP = 128 };
static uint8_t rec_pool[REC_POOL_CAP];

typedef struct rec_host {
    astra_host host;
    size_t pool_used;
    uint32_t live_allocs;
    size_t live_bytes;
    bool fail_next_realloc;
    uint32_t clock_ms;
    bool cancel_next_pick;
    bool fail_next_clip_get;
    char clip_buf[64];
    size_t clip_len;
    astra_rect last_ime_rect;
    char last_url[64];
    char last_announce[64];
    size_t last_pick_cap;
    rec_event log[REC_LOG_CAP];
    uint32_t log_count;
} rec_host;

static void rec_push(rec_host *r, rec_op op, void *ctx, int32_t arg) {
    if (r->log_count < REC_LOG_CAP) {
        r->log[r->log_count++] = (rec_event){op, ctx, arg};
    }
}

static void *rec_alloc(void *ctx, size_t size) {
    rec_host *r = (rec_host *)ctx;
    rec_push(r, OP_ALLOC, ctx, (int32_t)size);
    size_t aligned = (size + 7u) & ~(size_t)7u;
    if (size == 0u || r->pool_used + aligned > REC_POOL_CAP) return NULL;
    void *p = &rec_pool[r->pool_used];
    r->pool_used += aligned;
    memset(p, 0, size);
    r->live_allocs++;
    r->live_bytes += size;
    return p;
}

static void *rec_realloc(void *ctx, void *ptr, size_t old_size, size_t new_size) {
    rec_host *r = (rec_host *)ctx;
    rec_push(r, OP_REALLOC, ctx, (int32_t)new_size);
    if (r->fail_next_realloc) {
        r->fail_next_realloc = false;
        return NULL;
    }
    if (new_size == 0u) {
        if (ptr) {
            if (r->live_allocs > 0u) r->live_allocs--;
            r->live_bytes -= old_size;
        }
        return NULL;
    }
    size_t aligned = (new_size + 7u) & ~(size_t)7u;
    if (r->pool_used + aligned > REC_POOL_CAP) return NULL;
    void *n = &rec_pool[r->pool_used];
    r->pool_used += aligned;
    memset(n, 0, new_size);
    if (ptr && old_size > 0u) {
        memcpy(n, ptr, old_size < new_size ? old_size : new_size);
        r->live_bytes -= old_size;
    } else {
        r->live_allocs++;
    }
    r->live_bytes += new_size;
    return n;
}

static void rec_free(void *ctx, void *ptr, size_t size) {
    rec_host *r = (rec_host *)ctx;
    rec_push(r, OP_FREE, ctx, (int32_t)size);
    if (!ptr) return;
    if (r->live_allocs > 0u) r->live_allocs--;
    r->live_bytes -= size;
}

static uint32_t rec_now_ms(void *ctx) {
    rec_host *r = (rec_host *)ctx;
    rec_push(r, OP_NOW_MS, ctx, (int32_t)r->clock_ms);
    return r->clock_ms;
}

static astra_host_result rec_clip_get(void *ctx, char *buf, size_t cap, size_t *out_len) {
    rec_host *r = (rec_host *)ctx;
    rec_push(r, OP_CLIP_GET, ctx, (int32_t)cap);
    if (r->fail_next_clip_get) {
        r->fail_next_clip_get = false;
        /* Deliberately write partial output before failing to prove wrapper clears it. */
        if (buf && cap > 1u) { buf[0] = 'y'; buf[1] = '\0'; }
        if (out_len) *out_len = 1u;
        return ASTRA_HOST_FAILED;
    }
    size_t n = r->clip_len;
    if (buf && cap > 0u) {
        size_t copy = n < cap - 1u ? n : cap - 1u;
        if (copy > 0u) memcpy(buf, r->clip_buf, copy);
        buf[copy] = '\0';
    }
    if (out_len) *out_len = n;
    return ASTRA_HOST_OK;
}

static astra_host_result rec_clip_set(void *ctx, const char *utf8, size_t len) {
    rec_host *r = (rec_host *)ctx;
    rec_push(r, OP_CLIP_SET, ctx, (int32_t)len);
    size_t copy = len < sizeof(r->clip_buf) - 1u ? len : sizeof(r->clip_buf) - 1u;
    if (copy > 0u) memcpy(r->clip_buf, utf8, copy);
    r->clip_buf[copy] = '\0';
    r->clip_len = copy;
    return ASTRA_HOST_OK;
}

static astra_host_result rec_set_cursor(void *ctx, astra_cursor cursor) {
    rec_host *r = (rec_host *)ctx;
    rec_push(r, OP_CURSOR, ctx, (int32_t)cursor);
    return ASTRA_HOST_OK;
}

static astra_host_result rec_caret_blink(void *ctx, uint32_t *out_ms) {
    rec_host *r = (rec_host *)ctx;
    rec_push(r, OP_CARET, ctx, 600);
    if (out_ms) *out_ms = 600u;
    return ASTRA_HOST_OK;
}

static astra_host_result rec_ime(void *ctx, astra_rect rect) {
    rec_host *r = (rec_host *)ctx;
    r->last_ime_rect = rect;
    rec_push(r, OP_IME, ctx, rect.left);
    return ASTRA_HOST_OK;
}

static void copy_str_cap(char *dst, size_t cap, const char *src) {
    size_t i = 0u;
    while (src && src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
    if (cap > 0u) dst[i] = '\0';
}

static astra_host_result rec_open_url(void *ctx, const char *utf8_url) {
    rec_host *r = (rec_host *)ctx;
    copy_str_cap(r->last_url, sizeof(r->last_url), utf8_url);
    rec_push(r, OP_OPEN_URL, ctx, (int32_t)utf8_url[0]);
    return ASTRA_HOST_OK;
}

static astra_host_result rec_play_sound(void *ctx, astra_sound_id sound) {
    rec_host *r = (rec_host *)ctx;
    rec_push(r, OP_SOUND, ctx, (int32_t)sound);
    return ASTRA_HOST_OK;
}

static astra_host_result rec_file_pick(void *ctx, astra_file_pick_kind kind, char *utf8_path, size_t cap, size_t *out_len) {
    rec_host *r = (rec_host *)ctx;
    r->last_pick_cap = cap;
    rec_push(r, OP_FILE_PICK, ctx, (int32_t)kind);
    if (r->cancel_next_pick) {
        r->cancel_next_pick = false;
        /* Deliberately write partial output before cancelling to prove wrapper clears it. */
        if (utf8_path && cap > 1u) { utf8_path[0] = 'x'; utf8_path[1] = '\0'; }
        if (out_len) *out_len = 1u;
        return ASTRA_HOST_CANCELLED;
    }
    const char *sample = "C:/demo.txt";
    size_t n = 11u;
    if (utf8_path && cap > 0u) {
        size_t copy = n < cap - 1u ? n : cap - 1u;
        memcpy(utf8_path, sample, copy);
        utf8_path[copy] = '\0';
    }
    if (out_len) *out_len = n;
    return ASTRA_HOST_OK;
}

static astra_host_result rec_announce(void *ctx, const char *utf8_text) {
    rec_host *r = (rec_host *)ctx;
    copy_str_cap(r->last_announce, sizeof(r->last_announce), utf8_text);
    rec_push(r, OP_ANNOUNCE, ctx, (int32_t)utf8_text[0]);
    return ASTRA_HOST_OK;
}

static void rec_host_init(rec_host *r) {
    memset(r, 0, sizeof(*r));
    r->host.version = ASTRA_HOST_VERSION;
    r->host.size = (uint32_t)sizeof(astra_host);
    r->host.ctx = r;
    r->host.alloc = rec_alloc;
    r->host.realloc = rec_realloc;
    r->host.free = rec_free;
    r->host.now_ms = rec_now_ms;
    r->host.clipboard_get_utf8 = rec_clip_get;
    r->host.clipboard_set_utf8 = rec_clip_set;
    r->host.set_cursor = rec_set_cursor;
    r->host.caret_blink_ms = rec_caret_blink;
    r->host.ime_set_rect = rec_ime;
    r->host.open_url = rec_open_url;
    r->host.play_sound = rec_play_sound;
    r->host.file_pick = rec_file_pick;
    r->host.announce = rec_announce;
}

typedef struct cursor_win_ctx {
    astra_host host;
    int run_index;
    int status;
} cursor_win_ctx;

static void cursor_test_paint(astra_window *window, astra_canvas *canvas) {
    cursor_win_ctx *c = (cursor_win_ctx *)window->user;
    for (int i = 0; i < canvas->width * canvas->height; i++) canvas->pixels[i] = 0x00202020u;
    if (!window->state || !window->state->native) { c->status = 71; return; }
    HCURSOR ibeam = LoadCursorW(NULL, (LPCWSTR)IDC_IBEAM);
    HCURSOR hand = LoadCursorW(NULL, (LPCWSTR)IDC_HAND);
    HCURSOR arrow = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    HCURSOR wait = LoadCursorW(NULL, (LPCWSTR)IDC_WAIT);
    HWND hwnd = window->state->native;
    WNDPROC proc = (WNDPROC)GetWindowLongPtrW(hwnd, GWLP_WNDPROC);
    if (c->run_index == 0) {
        /* Pre-open ASTRA_CURSOR_HAND selection must already be active on first WM_SETCURSOR. */
        if (window->state->cursor != hand) { c->status = 72; return; }
        SetCursor(ibeam);
        LRESULT handled = proc(hwnd, WM_SETCURSOR, (WPARAM)hwnd, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
        if (handled != TRUE || SetCursor(ibeam) != hand) { c->status = 73; return; }
        /* Change while open to arrow, verify WM_SETCURSOR, then leave WAIT selected for reopen. */
        if (astra_host_set_cursor(&c->host, ASTRA_CURSOR_ARROW) != ASTRA_HOST_OK) { c->status = 74; return; }
        if (window->state->cursor != arrow) { c->status = 75; return; }
        SetCursor(ibeam);
        handled = proc(hwnd, WM_SETCURSOR, (WPARAM)hwnd, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
        if (handled != TRUE || SetCursor(ibeam) != arrow) { c->status = 76; return; }
        if (astra_host_set_cursor(&c->host, ASTRA_CURSOR_WAIT) != ASTRA_HOST_OK) { c->status = 77; return; }
        if (window->state->cursor != wait) { c->status = 78; return; }
    } else {
        /* Reopened window must retain WAIT selection across close and reopen. */
        if (window->state->cursor != wait) { c->status = 79; return; }
        SetCursor(ibeam);
        LRESULT handled = proc(hwnd, WM_SETCURSOR, (WPARAM)hwnd, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
        if (handled != TRUE || SetCursor(ibeam) != wait) { c->status = 80; return; }
        if (astra_host_set_cursor(&c->host, ASTRA_CURSOR_ARROW) != ASTRA_HOST_OK) { c->status = 81; return; }
    }
    c->status = 0;
}

typedef struct fake_v4_popup_host {
    astra_host_popup_handle next_handle;
    astra_host_popup_handle active_handle;
    int opens, moves, closes;
    int32_t last_w, last_h;
    void *cb_user;
    void (*cb_paint)(astra_host_popup_handle, void *, astra_surface *);
    bool (*cb_event)(astra_host_popup_handle, void *, const astra_input_event *);
    void (*cb_dismiss)(void *, astra_host_popup_handle);
} fake_v4_popup_host;

static astra_host_result fake_v4_open(void *ctx, const astra_host_popup_desc *desc, astra_host_popup_handle *out_h) {
    fake_v4_popup_host *f = (fake_v4_popup_host *)ctx;
    f->opens++;
    f->active_handle = ++f->next_handle;
    f->last_w = desc->width_dip;
    f->last_h = desc->height_dip;
    f->cb_user = desc->user;
    f->cb_paint = desc->paint;
    f->cb_event = desc->event;
    f->cb_dismiss = desc->on_dismiss;
    *out_h = f->active_handle;
    return ASTRA_HOST_OK;
}

static astra_host_result fake_v4_move(void *ctx, astra_host_popup_handle h, astra_rect a, int32_t w, int32_t ht, astra_popup_placement p) {
    (void)a; (void)p;
    fake_v4_popup_host *f = (fake_v4_popup_host *)ctx;
    if (h != f->active_handle) return ASTRA_HOST_INVALID;
    f->moves++;
    f->last_w = w;
    f->last_h = ht;
    return ASTRA_HOST_OK;
}

static astra_host_result fake_v4_close(void *ctx, astra_host_popup_handle h) {
    fake_v4_popup_host *f = (fake_v4_popup_host *)ctx;
    if (h != f->active_handle) return ASTRA_HOST_INVALID;
    f->closes++;
    f->active_handle = 0u;
    if (f->cb_dismiss) f->cb_dismiss(f->cb_user, h);
    return ASTRA_HOST_OK;
}

typedef struct host_popup_cb_state {
    int paints;
    int events;
    int dismisses;
    uint32_t painted_pixel;
    astra_host_popup_handle dismissed_h;
} host_popup_cb_state;

static void host_popup_test_paint(astra_host_popup_handle h, void *user, astra_surface *s) {
    (void)h;
    host_popup_cb_state *st = (host_popup_cb_state *)user;
    st->paints++;
    if (s && s->pixels && s->width > 0 && s->height > 0) {
        s->pixels[0] = 0x00CAFE01u;
        st->painted_pixel = s->pixels[0];
    }
}

static bool host_popup_test_event(astra_host_popup_handle h, void *user, const astra_input_event *ev) {
    (void)h;
    host_popup_cb_state *st = (host_popup_cb_state *)user;
    if (ev && ev->kind == ASTRA_INPUT_POINTER_DOWN) {
        st->events++;
        return true;
    }
    return false;
}

static void host_popup_test_dismiss(void *user, astra_host_popup_handle h) {
    host_popup_cb_state *st = (host_popup_cb_state *)user;
    st->dismisses++;
    st->dismissed_h = h;
}

typedef struct mock_win_settings {
    bool fail_trans;
    bool absent_trans;
    DWORD trans_val;
    bool fail_scale;
    bool absent_scale;
    DWORD scale_val;
    bool fail_anim;
    BOOL anim_enabled;
    UINT caret_ms;
    UINT dbl_click_ms;
    bool fail_scroll;
    UINT scroll_lines;
    bool hc_on;
    DWORD apps_light;
    bool use_dwm_fallback;
    bool fail_accent;
    bool fail_sys_color;
    uint8_t accent_bytes[28];
    DWORD dwm_abgr;
} mock_win_settings;

static bool mock_w_eq(LPCWSTR a, LPCWSTR b) {
    if (!a || !b) return a == b;
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == *b;
}

static void mock_w_copy(PVOID data, LPDWORD pcb, const wchar_t *src) {
    wchar_t *dst = (wchar_t *)data;
    size_t i = 0u;
    for (; src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
    *pcb = (DWORD)((i + 1u) * sizeof(wchar_t));
}

static LONG mock_reg_get(void *u, HKEY key, LPCWSTR subkey, LPCWSTR val, DWORD flags,
                         LPDWORD type, PVOID data, LPDWORD pcb) {
    (void)key; (void)flags; (void)type;
    mock_win_settings *m = (mock_win_settings *)u;
    if (mock_w_eq(val, L"EnableTransparency")) {
        if (m->fail_trans) return ERROR_ACCESS_DENIED;
        if (m->absent_trans) return ERROR_FILE_NOT_FOUND;
        *(DWORD *)data = m->trans_val;
        *pcb = sizeof(DWORD);
        return 0;
    }
    if (mock_w_eq(val, L"TextScaleFactor")) {
        if (m->fail_scale) return ERROR_ACCESS_DENIED;
        if (m->absent_scale) return ERROR_FILE_NOT_FOUND;
        *(DWORD *)data = m->scale_val;
        *pcb = sizeof(DWORD);
        return 0;
    }
    if (mock_w_eq(subkey, L"Control Panel\\Accessibility\\HighContrast") && mock_w_eq(val, L"Flags")) {
        mock_w_copy(data, pcb, m->hc_on ? L"127" : L"126");
        return 0;
    }
    if (mock_w_eq(subkey, L"Control Panel\\Colors")) {
        if (m->fail_sys_color && mock_w_eq(val, L"WindowText")) return ERROR_ACCESS_DENIED;
        const wchar_t *s = mock_w_eq(val, L"Window") ? L"32 32 32" :
                           mock_w_eq(val, L"Hilight") ? L"142 227 240" : L"255 255 255";
        mock_w_copy(data, pcb, s);
        return 0;
    }
    if (mock_w_eq(val, L"AppsUseLightTheme")) {
        *(DWORD *)data = m->apps_light;
        *pcb = sizeof(DWORD);
        return 0;
    }
    if (mock_w_eq(val, L"AccentPalette")) {
        if (m->fail_accent || m->use_dwm_fallback) return ERROR_FILE_NOT_FOUND;
        memcpy(data, m->accent_bytes, 28u);
        *pcb = 28u;
        return 0;
    }
    if (mock_w_eq(val, L"AccentColor")) {
        if (m->fail_accent) return ERROR_FILE_NOT_FOUND;
        *(DWORD *)data = m->dwm_abgr;
        *pcb = sizeof(DWORD);
        return 0;
    }
    return ERROR_FILE_NOT_FOUND;
}

static BOOL mock_spi(void *u, UINT action, UINT param, PVOID pv, UINT win_ini) {
    (void)param; (void)win_ini;
    mock_win_settings *m = (mock_win_settings *)u;
    if (action == 0x1042u /* SPI_GETCLIENTAREAANIMATION */) {
        if (m->fail_anim) return FALSE;
        *(BOOL *)pv = m->anim_enabled;
        return TRUE;
    }
    if (action == 0x0068u /* SPI_GETWHEELSCROLLLINES */) {
        if (m->fail_scroll) return FALSE;
        *(UINT *)pv = m->scroll_lines;
        return TRUE;
    }
    return FALSE;
}

static UINT mock_caret_cb(void *u) { return ((mock_win_settings *)u)->caret_ms; }
static UINT mock_dbl_cb(void *u) { return ((mock_win_settings *)u)->dbl_click_ms; }

typedef struct app_win_ctx {
    astra_host *host;
    int theme_events;
    astra_appearance seen_in_cb;
    bool cb_read_ok;
    bool translated_ok;
} app_win_ctx;

static void app_win_paint(astra_window *w, astra_canvas *c) {
    (void)w;
    if (c && c->pixels && c->width > 0 && c->height > 0) c->pixels[0] = 0xFF202020u;
}

static bool app_win_event(astra_window *w, const astra_event *ev) {
    app_win_ctx *c = (app_win_ctx *)w->user;
    if (c && ev && ev->kind == ASTRA_THEME_CHANGED) {
        c->theme_events++;
        c->cb_read_ok = (astra_host_appearance(c->host, &c->seen_in_cb) == ASTRA_HOST_OK);
        astra_input_event iev = {0};
        c->translated_ok = astra_win_event_to_input(ev, &iev) && iev.kind == ASTRA_INPUT_APPEARANCE_CHANGED;
        return true;
    }
    return false;
}

static astra_host_result fixed_v5_appearance_cb(void *ctx, astra_appearance *out) {
    const astra_appearance *src = (const astra_appearance *)ctx;
    if (!src || !out) return ASTRA_HOST_FAILED;
    *out = *src;
    return ASTRA_HOST_OK;
}

static astra_host_result fixed_v5_fail_cb(void *ctx, astra_appearance *out) {
    (void)ctx; (void)out;
    return ASTRA_HOST_FAILED;
}

static astra_host_result fixed_caret_cb(void *ctx, uint32_t *out_ms) {
    *out_ms = *(const uint32_t *)ctx;
    return ASTRA_HOST_OK;
}

int astra_main(void) {
    /* 1. ABI version/size compatibility: genuinely shorter v1 struct, present NULL slot,
          partial memory set refused as a unit, and incompatible versions (0 and 99). */
    {
        uint32_t v1_t = 4321u;
        host_v1_table v1 = {
            .version = 1u, .size = (uint32_t)sizeof(host_v1_table), .ctx = &v1_t,
            .alloc = NULL, .realloc = NULL, .free = NULL, .now_ms = v1_clock
        };
        const astra_host *v1_as_host = (const astra_host *)&v1;
        const char *reason = NULL;
        const char *missing = NULL;
        if (astra_host_accept(v1_as_host, &reason) != ASTRA_HOST_OK || reason != NULL) return 1;
        if (astra_host_now_ms(v1_as_host) != 4321u) return 2;
        if (astra_host_require(v1_as_host, "now_ms", &missing) != ASTRA_HOST_OK || missing != NULL) return 3;
        if (astra_host_require(v1_as_host, "set_cursor", &missing) != ASTRA_HOST_UNSUPPORTED || !str_eq(missing, "set_cursor")) return 4;
        if (astra_host_set_cursor(v1_as_host, ASTRA_CURSOR_HAND) != ASTRA_HOST_UNSUPPORTED) return 5;
        char buf[16] = "dirty";
        size_t len = 99u;
        if (astra_host_clipboard_get_utf8(v1_as_host, buf, sizeof(buf), &len) != ASTRA_HOST_UNSUPPORTED || len != 0u || buf[0] != '\0') return 6;
        uint32_t blink = 0u;
        if (astra_host_caret_blink_ms(v1_as_host, &blink) != ASTRA_HOST_UNSUPPORTED || blink != ASTRA_HOST_DEFAULT_CARET_BLINK_MS) return 7;

        /* Present NULL slot in full v2 table. */
        rec_host partial;
        rec_host_init(&partial);
        partial.host.open_url = NULL;
        if (astra_host_require(&partial.host, "open_url", &missing) != ASTRA_HOST_UNSUPPORTED || !str_eq(missing, "open_url")) return 8;
        if (astra_host_open_url(&partial.host, "https://github.com/D-K-oss/Astra-OS") != ASTRA_HOST_UNSUPPORTED) return 9;

        /* Partial memory callback set (alloc + realloc without free) must be refused as a unit. */
        partial.host.free = NULL;
        if (astra_host_require(&partial.host, "memory", &missing) != ASTRA_HOST_UNSUPPORTED || !str_eq(missing, "free")) return 10;
        if (astra_host_alloc(&partial.host, 32u) != NULL) return 11;
        astra_allocator bad_alloc = astra_host_allocator(&partial.host);
        if (bad_alloc.alloc(bad_alloc.ctx, 32u) != NULL) return 12;

        /* Larger storage advertising version = 1 MUST still cap readable extent at ASTRA_HOST_V1_SIZE. */
        rec_host v1_big;
        rec_host_init(&v1_big);
        v1_big.host.version = 1u;
        v1_big.host.size = (uint32_t)sizeof(astra_host);
        if (astra_host_accept(&v1_big.host, &reason) != ASTRA_HOST_OK || reason != NULL) return 17;
        if (astra_host_require(&v1_big.host, "set_cursor", &missing) != ASTRA_HOST_UNSUPPORTED || !str_eq(missing, "set_cursor")) return 18;
        if (astra_host_set_cursor(&v1_big.host, ASTRA_CURSOR_HAND) != ASTRA_HOST_UNSUPPORTED) return 19;

        /* Incompatible versions (0 and 99) and undersized header must each provide a fresh refusal reason. */
        astra_host bad_v0 = {.version = 0u, .size = (uint32_t)sizeof(astra_host)};
        astra_host bad_v99 = {.version = 99u, .size = (uint32_t)sizeof(astra_host)};
        astra_host bad_sz = {.version = 1u, .size = 4u};
        reason = NULL;
        if (astra_host_accept(NULL, &reason) != ASTRA_HOST_INVALID || !reason) return 13;
        reason = NULL;
        if (astra_host_accept(&bad_v0, &reason) != ASTRA_HOST_INVALID || !reason) return 14;
        reason = NULL;
        if (astra_host_accept(&bad_v99, &reason) != ASTRA_HOST_INVALID || !reason) return 15;
        reason = NULL;
        if (astra_host_accept(&bad_sz, &reason) != ASTRA_HOST_INVALID || !reason) return 16;
    }

    /* 2. Empty and NULL table safe defaults across all wrappers plus real ui/ consumers. */
    {
        astra_host empty = {.version = ASTRA_HOST_VERSION, .size = (uint32_t)sizeof(astra_host)};
        const astra_host *cases[2] = {&empty, NULL};
        for (int ci = 0; ci < 2; ci++) {
            const astra_host *h = cases[ci];
            astra_host_result expect = (ci == 0) ? ASTRA_HOST_UNSUPPORTED : ASTRA_HOST_INVALID;
            char buf[8] = "abc";
            size_t len = 5u;
            uint32_t blink = 0u;
            if (astra_host_alloc(h, 16u) != NULL) return 20;
            if (astra_host_realloc(h, NULL, 0u, 16u) != NULL) return 21;
            astra_host_free(h, buf, 8u);
            if (astra_host_now_ms(h) != 0u) return 22;
            if (astra_host_clipboard_get_utf8(h, buf, sizeof(buf), &len) != expect || len != 0u || buf[0] != '\0') return 23;
            if (astra_host_clipboard_set_utf8(h, "hi", 2u) != expect) return 24;
            if (astra_host_set_cursor(h, ASTRA_CURSOR_IBEAM) != expect) return 25;
            if (astra_host_caret_blink_ms(h, &blink) != expect || blink != ASTRA_HOST_DEFAULT_CARET_BLINK_MS) return 26;
            if (astra_host_ime_set_rect(h, (astra_rect){0, 0, ASTRA_ONE, ASTRA_ONE}) != expect) return 27;
            if (astra_host_open_url(h, "https://sdk.github.com/D-K-oss/Astra-OS") != expect) return 28;
            if (astra_host_play_sound(h, ASTRA_SOUND_INVOKE) != expect) return 29;
            if (astra_host_file_pick(h, ASTRA_FILE_PICK_OPEN, buf, sizeof(buf), &len) != expect || len != 0u || buf[0] != '\0') return 30;
            if (astra_host_announce(h, "Ready") != expect) return 31;

            /* Real ui/ consumers with empty/NULL host allocator must fail cleanly without crashing. */
            astra_tree t;
            if (!astra_tree_init(&t, astra_host_allocator(h))) return 32;
            if (astra_tree_create_node(&t, ASTRA_ELEM_GRID, "R") != NULL) return 33;
            astra_tree_destroy(&t);

            uint32_t px[16] = {0};
            astra_surface s = {px, 4, 4, 4, {ASTRA_DARK, {0}}, ASTRA_ONE, NULL, NULL, NULL};
            astra_layer_ctx lctx;
            if (!astra_layer_init(&lctx, &s, astra_host_allocator(h), 1024u)) return 34;
            if (astra_layer_push(&lctx, (astra_rect){0, 0, 4 * ASTRA_ONE, 4 * ASTRA_ONE}, 128u, false, (astra_radii){0}) != ASTRA_LAYER_ERR) return 35;
            astra_layer_destroy(&lctx);

            astra_state_machine sm;
            astra_states_init(&sm, ASTRA_TEMPLATE_BUTTON, &s.palette);
            astra_states_go_to(&sm, "PointerOver", astra_host_now_ms(h));
            astra_states_draw_button(&sm, &s, (astra_rect){0, 0, 4 * ASTRA_ONE, 4 * ASTRA_ONE}, astra_host_now_ms(h));
        }
    }

    /* 3. Recording host: real consumers (astra_tree first append via realloc(NULL), growth, refusal, teardown;
          astra_layer_ctx; astra_state_machine driven by advancing clock) + all 10 wrapper domains in exact order. */
    {
        rec_host rec;
        rec_host_init(&rec);
        astra_allocator alloc = astra_host_allocator(&rec.host);

        /* Tree: first child append calls realloc(NULL, 0, ...), growth preserves exact child order,
           refusal preserves all 8 children intact, teardown leaks 0 bytes. */
        astra_tree tree;
        if (!astra_tree_init(&tree, alloc)) return 40;
        astra_node *root = astra_tree_create_node(&tree, ASTRA_ELEM_STACK_PANEL, "Root");
        if (!root) return 41;
        tree.root = root;
        astra_node *kids[8] = {0};
        for (int i = 0; i < 8; i++) {
            kids[i] = astra_tree_create_node(&tree, ASTRA_ELEM_BORDER, "Child");
            if (!kids[i] || !astra_tree_append_child(&tree, root, kids[i])) return 42;
        }
        for (uint32_t i = 0; i < 8u; i++) {
            if (root->children[i] != kids[i]) return 43;
        }
        astra_node *extra = astra_tree_create_node(&tree, ASTRA_ELEM_BORDER, "Extra");
        if (!extra) return 44;
        rec.fail_next_realloc = true;
        if (astra_tree_append_child(&tree, root, extra)) return 45;
        if (root->child_count != 8u) return 46;
        for (uint32_t i = 0; i < 8u; i++) {
            if (root->children[i] != kids[i]) return 46;
        }
        astra_tree_destroy_subtree(&tree, extra);
        astra_tree_destroy(&tree);
        if (rec.live_allocs != 0u || rec.live_bytes != 0u) return 47;

        /* Layer consumer backed by recording host allocator: push ASTRA_LAYER_OK, fill, pop, zero leaks. */
        uint32_t lpx[64] = {0};
        astra_surface lsurf = {lpx, 8, 8, 8, {ASTRA_DARK, {0}}, ASTRA_ONE, NULL, NULL, NULL};
        astra_layer_ctx lctx;
        if (!astra_layer_init(&lctx, &lsurf, alloc, 4096u)) return 47;
        if (astra_layer_push(&lctx, (astra_rect){0, 0, 8 * ASTRA_ONE, 8 * ASTRA_ONE}, 128u, false, (astra_radii){0}) != ASTRA_LAYER_OK) return 47;
        astra_fill_argb(&lsurf, (astra_rect){0, 0, 8 * ASTRA_ONE, 8 * ASTRA_ONE}, (astra_radii){0}, 0xFFFF0000u);
        astra_layer_pop(&lctx);
        astra_layer_destroy(&lctx);
        if (lpx[0] == 0u || rec.live_allocs != 0u || rec.live_bytes != 0u) return 47;

        /* State machine driven by recording host clock advancing 1000 -> 1021 -> 1083 ms. */
        astra_palette pal = {ASTRA_DARK, {0}};
        astra_state_machine sm;
        astra_states_init(&sm, ASTRA_TEMPLATE_BUTTON, &pal);
        rec.clock_ms = 1000u;
        astra_states_go_to(&sm, "Normal", astra_host_now_ms(&rec.host));
        astra_states_go_to(&sm, "PointerOver", astra_host_now_ms(&rec.host));
        rec.clock_ms = 1021u;
        if (!astra_states_is_animating(&sm, astra_host_now_ms(&rec.host))) return 48;
        rec.clock_ms = 1083u;
        if (astra_states_is_animating(&sm, astra_host_now_ms(&rec.host))) return 49;

        /* Reset log and invoke all 10 callback families in exact known order, verifying forwarded ctx, args, outputs. */
        rec.log_count = 0u;
        void *p = astra_host_alloc(&rec.host, 16u);
        p = astra_host_realloc(&rec.host, p, 16u, 32u);
        astra_host_free(&rec.host, p, 32u);
        rec.clock_ms = 777u;
        if (astra_host_now_ms(&rec.host) != 777u) return 50;
        if (astra_host_clipboard_set_utf8(&rec.host, "hello", 5u) != ASTRA_HOST_OK) return 51;
        char cbuf[32] = {0};
        size_t clen = 0u;
        if (astra_host_clipboard_get_utf8(&rec.host, cbuf, sizeof(cbuf), &clen) != ASTRA_HOST_OK || clen != 5u || !str_eq(cbuf, "hello")) return 52;
        /* Clipboard failure after partial write must clear caller outputs. */
        rec.fail_next_clip_get = true;
        if (astra_host_clipboard_get_utf8(&rec.host, cbuf, sizeof(cbuf), &clen) != ASTRA_HOST_FAILED || clen != 0u || cbuf[0] != '\0') return 52;
        if (astra_host_set_cursor(&rec.host, ASTRA_CURSOR_SIZE_WE) != ASTRA_HOST_OK) return 53;
        uint32_t blink = 0u;
        if (astra_host_caret_blink_ms(&rec.host, &blink) != ASTRA_HOST_OK || blink != 600u) return 54;
        astra_rect ime_r = {12 * ASTRA_ONE, 4 * ASTRA_ONE, 20 * ASTRA_ONE, 16 * ASTRA_ONE};
        if (astra_host_ime_set_rect(&rec.host, ime_r) != ASTRA_HOST_OK) return 55;
        if (rec.last_ime_rect.left != ime_r.left || rec.last_ime_rect.top != ime_r.top ||
            rec.last_ime_rect.right != ime_r.right || rec.last_ime_rect.bottom != ime_r.bottom) return 55;
        if (astra_host_open_url(&rec.host, "https://sdk.github.com/D-K-oss/Astra-OS") != ASTRA_HOST_OK ||
            !str_eq(rec.last_url, "https://sdk.github.com/D-K-oss/Astra-OS")) return 56;
        if (astra_host_play_sound(&rec.host, ASTRA_SOUND_FOCUS) != ASTRA_HOST_OK) return 57;
        char pbuf[32] = {0};
        size_t plen = 0u;
        if (astra_host_file_pick(&rec.host, ASTRA_FILE_PICK_OPEN, pbuf, sizeof(pbuf), &plen) != ASTRA_HOST_OK ||
            rec.last_pick_cap != sizeof(pbuf) || plen != 11u || !str_eq(pbuf, "C:/demo.txt")) return 58;
        rec.cancel_next_pick = true;
        rec.last_pick_cap = 0u;
        if (astra_host_file_pick(&rec.host, ASTRA_FILE_PICK_SAVE, pbuf, sizeof(pbuf), &plen) != ASTRA_HOST_CANCELLED ||
            rec.last_pick_cap != sizeof(pbuf) || plen != 0u || pbuf[0] != '\0') return 59;
        if (astra_host_announce(&rec.host, "Saved") != ASTRA_HOST_OK || !str_eq(rec.last_announce, "Saved")) return 60;

        const rec_op want_ops[15] = {
            OP_ALLOC, OP_REALLOC, OP_FREE, OP_NOW_MS, OP_CLIP_SET, OP_CLIP_GET, OP_CLIP_GET,
            OP_CURSOR, OP_CARET, OP_IME, OP_OPEN_URL, OP_SOUND, OP_FILE_PICK, OP_FILE_PICK, OP_ANNOUNCE
        };
        const int32_t want_args[15] = {
            16, 32, 32, 777, 5, 32, 32,
            (int32_t)ASTRA_CURSOR_SIZE_WE, 600, 12 * ASTRA_ONE, (int32_t)'h', (int32_t)ASTRA_SOUND_FOCUS,
            (int32_t)ASTRA_FILE_PICK_OPEN, (int32_t)ASTRA_FILE_PICK_SAVE, (int32_t)'S'
        };
        if (rec.log_count != 15u) return 61;
        for (uint32_t i = 0; i < 15u; i++) {
            if (rec.log[i].op != want_ops[i] || rec.log[i].ctx != &rec || rec.log[i].arg != want_args[i]) return 62;
        }
    }

    /* 4. Live Windows host (astra_win_host_init): HeapAlloc/HeapReAlloc(NULL)/HeapFree via astra_tree,
          advancing monotonic QPC clock, and WM_SETCURSOR cursor retention + arrow restoration. */
    {
        astra_host wh;
        astra_win_host_init(&wh, NULL);
        if (astra_host_accept(&wh, NULL) != ASTRA_HOST_OK) return 63;

        /* Tree backed directly by Windows host allocator (exercises win_realloc(NULL, 0, ...) on first append!). */
        astra_tree wtree;
        if (!astra_tree_init(&wtree, astra_host_allocator(&wh))) return 64;
        astra_node *wroot = astra_tree_create_node(&wtree, ASTRA_ELEM_STACK_PANEL, "WRoot");
        if (!wroot) return 65;
        wtree.root = wroot;
        for (int i = 0; i < 10; i++) {
            astra_node *ch = astra_tree_create_node(&wtree, ASTRA_ELEM_BORDER, "WChild");
            if (!ch || !astra_tree_append_child(&wtree, wroot, ch)) return 66;
        }
        if (wroot->child_count != 10u) return 67;
        astra_tree_destroy(&wtree);

        /* Monotonic clock actually advances across Sleep(20). */
        uint32_t t0 = astra_host_now_ms(&wh);
        Sleep(20);
        uint32_t t1 = astra_host_now_ms(&wh);
        if ((uint32_t)(t1 - t0) == 0u || (uint32_t)(t1 - t0) >= 0x80000000u) return 68;

        /* Unbound host (ctx == NULL) still updates thread cursor immediately. */
        {
            HCURSOR ibeam = LoadCursorW(NULL, (LPCWSTR)IDC_IBEAM);
            HCURSOR hand = LoadCursorW(NULL, (LPCWSTR)IDC_HAND);
            SetCursor(ibeam);
            if (astra_host_set_cursor(&wh, ASTRA_CURSOR_HAND) != ASTRA_HOST_OK) return 82;
            if (SetCursor(ibeam) != hand) return 83;
        }

        /* Window cursor selection preserved before open, updated while open, and retained across reopen. */
        cursor_win_ctx cctx = {.run_index = 0, .status = 70};
        astra_window win = {
            .title = L"Host cursor check", .width = 64, .height = 64,
            .user = &cctx, .paint = cursor_test_paint
        };
        astra_win_host_init(&cctx.host, &win);
        if (astra_host_set_cursor(&cctx.host, ASTRA_CURSOR_HAND) != ASTRA_HOST_OK) return 84;
        if (!astra_window_run(&win, true)) return 69;
        if (cctx.status != 0) return cctx.status;
        if (win.state != NULL) return 85;
        cctx.run_index = 1;
        cctx.status = 70;
        if (!astra_window_run(&win, true)) return 86;
        if (cctx.status != 0) return cctx.status;
        if (win.state != NULL) return 87;
    }

    /* 5. v4 host pop-up callbacks: version/size gating, missing popup_close refusal, fake host, and bound/unbound Windows host. */
    {
        /* 5a. v3 host with full v4 backing storage must still refuse v4 pop-up callbacks. */
        astra_host v3_large;
        astra_win_host_init(&v3_large, NULL);
        v3_large.version = 3u;
        v3_large.size = (uint32_t)sizeof(astra_host);
        const char *missing = NULL;
        if (astra_host_require(&v3_large, "popup_open", &missing) != ASTRA_HOST_UNSUPPORTED) return 90;
        if (astra_host_require(&v3_large, "popup_move", &missing) != ASTRA_HOST_UNSUPPORTED) return 91;
        if (astra_host_require(&v3_large, "popup_close", &missing) != ASTRA_HOST_UNSUPPORTED) return 92;
        astra_host_popup_handle h = 123u;
        astra_host_popup_desc desc = { .anchor_dip = {0, 0, 10 * ASTRA_ONE, 10 * ASTRA_ONE}, .width_dip = 60, .height_dip = 40, .placement = ASTRA_POPUP_BELOW };
        if (astra_host_popup_open(&v3_large, &desc, &h) != ASTRA_HOST_UNSUPPORTED || h != 0u) return 93;
        if (astra_host_popup_move(&v3_large, 1u, desc.anchor_dip, 60, 40, ASTRA_POPUP_BELOW) != ASTRA_HOST_UNSUPPORTED) return 94;
        if (astra_host_popup_close(&v3_large, 1u) != ASTRA_HOST_UNSUPPORTED) return 95;

        /* 5b. Truncated v4 host (missing popup_close) refuses popup_open and reports "popup_close". */
        astra_host v4_trunc;
        astra_win_host_init(&v4_trunc, NULL);
        v4_trunc.version = 4u;
        v4_trunc.size = (uint32_t)offsetof(astra_host, popup_close);
        if (astra_host_require(&v4_trunc, "popup_open", &missing) != ASTRA_HOST_UNSUPPORTED || !missing || missing[6] != 'c') return 96;
        h = 456u;
        if (astra_host_popup_open(&v4_trunc, &desc, &h) != ASTRA_HOST_UNSUPPORTED || h != 0u) return 97;

        /* 5c. Full v4 host with NULL popup_close refuses popup_open. */
        astra_host v4_noclose;
        astra_win_host_init(&v4_noclose, NULL);
        v4_noclose.popup_close = NULL;
        if (astra_host_require(&v4_noclose, "popup_open", &missing) != ASTRA_HOST_UNSUPPORTED) return 98;
        h = 789u;
        if (astra_host_popup_open(&v4_noclose, &desc, &h) != ASTRA_HOST_UNSUPPORTED || h != 0u) return 99;

        /* 5d. Unbound Windows host (ctx == NULL) refuses popup_open/move/close with ASTRA_HOST_INVALID and zero handle. */
        astra_host wh_unbound;
        astra_win_host_init(&wh_unbound, NULL);
        if (astra_host_require(&wh_unbound, "popup_open", &missing) != ASTRA_HOST_OK) return 100;
        if (astra_host_require(&wh_unbound, "popup_move", &missing) != ASTRA_HOST_OK) return 101;
        if (astra_host_require(&wh_unbound, "popup_close", &missing) != ASTRA_HOST_OK) return 102;
        h = 999u;
        if (astra_host_popup_open(&wh_unbound, &desc, &h) != ASTRA_HOST_INVALID || h != 0u) return 103;
        if (astra_host_popup_move(&wh_unbound, 1u, desc.anchor_dip, 60, 40, ASTRA_POPUP_BELOW) != ASTRA_HOST_INVALID) return 104;
        if (astra_host_popup_close(&wh_unbound, 1u) != ASTRA_HOST_INVALID) return 105;

        /* 5e. Pure fake v4 host (no Windows) exercises paint, event, move, close, and on_dismiss. */
        {
            fake_v4_popup_host fake_ctx = {0};
            astra_host fake_v4 = {
                .version = ASTRA_HOST_VERSION,
                .size = (uint32_t)sizeof(astra_host),
                .ctx = &fake_ctx,
                .popup_open = fake_v4_open,
                .popup_move = fake_v4_move,
                .popup_close = fake_v4_close,
            };
            host_popup_cb_state cbs = {0};
            astra_host_popup_desc fdesc = {
                .anchor_dip = { 4 * ASTRA_ONE, 8 * ASTRA_ONE, 40 * ASTRA_ONE, 24 * ASTRA_ONE },
                .width_dip = 90,
                .height_dip = 50,
                .placement = ASTRA_POPUP_BELOW,
                .user = &cbs,
                .paint = host_popup_test_paint,
                .event = host_popup_test_event,
                .on_dismiss = host_popup_test_dismiss,
            };
            astra_host_popup_handle fh = 0u;
            if (astra_host_popup_open(&fake_v4, &fdesc, &fh) != ASTRA_HOST_OK || fh == 0u) return 113;
            uint32_t fp[16];
            astra_surface fs = { .pixels = fp, .width = 4, .height = 4, .stride = 4, .scale = ASTRA_ONE };
            fake_ctx.cb_paint(fh, fake_ctx.cb_user, &fs);
            astra_input_event fev = { .kind = ASTRA_INPUT_POINTER_DOWN };
            if (!fake_ctx.cb_event(fh, fake_ctx.cb_user, &fev)) return 114;
            if (astra_host_popup_move(&fake_v4, fh, fdesc.anchor_dip, 110, 60, ASTRA_POPUP_RIGHT) != ASTRA_HOST_OK) return 115;
            if (astra_host_popup_close(&fake_v4, fh) != ASTRA_HOST_OK) return 116;
            if (cbs.paints != 1 || cbs.painted_pixel != 0x00CAFE01u || cbs.events != 1 ||
                cbs.dismisses != 1 || cbs.dismissed_h != fh) return 117;
            if (astra_host_popup_close(&fake_v4, fh) != ASTRA_HOST_INVALID) return 118;
        }

        /* 5f. Bound Windows host opens, paints, receives pointer input, moves, and closes a real pop-up with owner isolation. */
        astra_window w1 = { .title = L"HostPop1", .width = 160, .height = 120, .paint = cursor_test_paint };
        astra_window w2 = { .title = L"HostPop2", .width = 160, .height = 120, .paint = cursor_test_paint };
        cursor_win_ctx dummy1 = { .run_index = 2, .status = 0 };
        w1.user = &dummy1;
        w2.user = &dummy1;
        if (!astra_window_open(&w1, false) || !astra_window_open(&w2, false)) return 106;
        astra_host h1, h2;
        astra_win_host_init(&h1, &w1);
        astra_win_host_init(&h2, &w2);
        host_popup_cb_state wcbs = {0};
        astra_host_popup_desc wdesc = desc;
        wdesc.user = &wcbs;
        wdesc.paint = host_popup_test_paint;
        wdesc.event = host_popup_test_event;
        wdesc.on_dismiss = host_popup_test_dismiss;
        astra_host_popup_handle ph = 0u;
        if (astra_host_popup_open(&h1, &wdesc, &ph) != ASTRA_HOST_OK || ph == 0u) return 107;
        /* Deliver WM_PAINT + WM_LBUTTONDOWN to the live host pop-up HWND (matched by owner + exact placed rect). */
        astra_popup_bounds pb = {0};
        if (!astra_popup_get_bounds((astra_popup_handle)ph, &pb)) return 119;
        HWND w1_hwnd = w1.state->native;
        HWND hp_hwnd = NULL;
        for (HWND cur = GetWindow(w1_hwnd, GW_HWNDPREV); cur != NULL; cur = GetWindow(cur, GW_HWNDPREV)) {
            RECT r = {0};
            if (GetWindow(cur, GW_OWNER) == w1_hwnd && GetWindowRect(cur, &r) &&
                r.left == pb.left && r.top == pb.top && r.right == pb.right && r.bottom == pb.bottom) {
                hp_hwnd = cur;
                break;
            }
        }
        if (!hp_hwnd) return 119;
        SendMessageW(hp_hwnd, WM_PAINT, 0, 0);
        SendMessageW(hp_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
        if (wcbs.paints < 1) return 120;
        if (wcbs.painted_pixel != 0x00CAFE01u) return 122;
        if (wcbs.events != 1) return 123;
        /* Owner 2's host must refuse to move or close owner 1's popup handle. */
        if (astra_host_popup_move(&h2, ph, desc.anchor_dip, 80, 50, ASTRA_POPUP_RIGHT) != ASTRA_HOST_INVALID) return 108;
        if (astra_host_popup_close(&h2, ph) != ASTRA_HOST_INVALID) return 109;
        if (astra_host_popup_move(&h1, ph, desc.anchor_dip, 80, 50, ASTRA_POPUP_RIGHT) != ASTRA_HOST_OK) return 110;
        if (astra_host_popup_close(&h1, ph) != ASTRA_HOST_OK) return 111;
        if (wcbs.dismisses != 1 || wcbs.dismissed_h != ph) return 121;
        if (astra_host_popup_close(&h1, ph) != ASTRA_HOST_INVALID) return 112;
        astra_window_close(&w2);
        astra_window_close(&w1);
    }

    /* 6. System appearance and user settings (D07 T01 s3). */
    {
        /* 6a. v5 astra_host version/size gating, exact-name require, and safe defaults. */
        const char *missing = NULL;
        astra_host v4_oversized = {0};
        v4_oversized.version = 4u;
        v4_oversized.size = (uint32_t)sizeof(astra_host);
        v4_oversized.appearance = (astra_host_result (*)(void *, astra_appearance *))1;
        if (astra_host_require(&v4_oversized, "appearance", &missing) != ASTRA_HOST_UNSUPPORTED ||
            !str_eq(missing, "appearance")) return 130;
        astra_appearance app_out;
        app_out.text_scale_percent = 999u;
        if (astra_host_appearance(&v4_oversized, &app_out) != ASTRA_HOST_UNSUPPORTED) return 131;
        if (app_out.text_scale_percent != ASTRA_APPEARANCE_TEXT_SCALE_MIN || app_out.caret_blink_ms != 530u) return 132;

        astra_host v5_trunc = {0};
        v5_trunc.version = 5u;
        v5_trunc.size = ASTRA_HOST_V4_SIZE;
        if (astra_host_require(&v5_trunc, "appearance", &missing) != ASTRA_HOST_UNSUPPORTED) return 133;
        if (astra_host_appearance(&v5_trunc, &app_out) != ASTRA_HOST_UNSUPPORTED) return 134;

        astra_host v5_null_cb = { .version = 5u, .size = ASTRA_HOST_V5_SIZE };
        if (astra_host_require(&v5_null_cb, "appearance", &missing) != ASTRA_HOST_UNSUPPORTED) return 135;
        if (astra_host_appearance(&v5_null_cb, NULL) != ASTRA_HOST_INVALID) return 136;

        /* 6a-2. Valid v5 fixed-value host clamps out-of-range text_scale and handles callback failure safely. */
        astra_appearance fixed_src;
        astra_appearance_defaults(&fixed_src);
        fixed_src.text_scale_percent = 300u;
        fixed_src.double_click_ms = 320u;
        astra_host v5_ok = { .version = 5u, .size = ASTRA_HOST_V5_SIZE, .ctx = &fixed_src, .appearance = fixed_v5_appearance_cb };
        if (astra_host_require(&v5_ok, "appearance", &missing) != ASTRA_HOST_OK) return 137;
        if (astra_host_appearance(&v5_ok, &app_out) != ASTRA_HOST_OK) return 138;
        if (app_out.text_scale_percent != ASTRA_APPEARANCE_TEXT_SCALE_MAX || app_out.double_click_ms != 320u) return 139;
        fixed_src.text_scale_percent = 50u;
        if (astra_host_appearance(&v5_ok, &app_out) != ASTRA_HOST_OK ||
            app_out.text_scale_percent != ASTRA_APPEARANCE_TEXT_SCALE_MIN) return 140;
        astra_host v5_fail = { .version = 5u, .size = ASTRA_HOST_V5_SIZE, .ctx = NULL, .appearance = fixed_v5_fail_cb };
        if (astra_host_appearance(&v5_fail, &app_out) != ASTRA_HOST_FAILED ||
            app_out.text_scale_percent != ASTRA_APPEARANCE_TEXT_SCALE_MIN) return 141;

        /* 6b. Injectable astra_win_appearance_ops exercising real Windows decoding (fixed values, zero OS dependency). */
        mock_win_settings ms = {0};
        ms.trans_val = 1u;
        ms.scale_val = 100u;
        ms.anim_enabled = TRUE;
        ms.caret_ms = 530u;
        ms.dbl_click_ms = 500u;
        ms.scroll_lines = 3u;
        ms.hc_on = false;
        ms.apps_light = 0u;
        for (int i = 0; i < 7; i++) {
            ms.accent_bytes[i * 4 + 0] = (uint8_t)(0x10 + i * 0x10);
            ms.accent_bytes[i * 4 + 1] = (uint8_t)(0x60 + i * 0x08);
            ms.accent_bytes[i * 4 + 2] = 0xD4u;
            ms.accent_bytes[i * 4 + 3] = 0xFFu;
        }
        ms.dwm_abgr = 0xFF332211u;
        astra_win_appearance_ops ops = {
            .reg_get_value = mock_reg_get,
            .system_parameters_info = mock_spi,
            .get_caret_blink_time = mock_caret_cb,
            .get_double_click_time = mock_dbl_cb,
            .user = &ms,
        };

        astra_appearance snap;
        bool accent_fb = false;
        if (!astra_win_read_appearance_with_ops(&ops, &snap, &accent_fb) || accent_fb) return 142;
        if (snap.palette.theme != ASTRA_DARK || !snap.transparency_enabled ||
            snap.text_scale_percent != 100u || snap.reduced_animation ||
            snap.caret_blink_ms != 530u || snap.double_click_ms != 500u || snap.scroll_lines != 3u) return 143;

        /* Table of changed values: Light, DWM fallback, transparency off, 150% text, reduced anim, 250ms caret, 350ms dbl, 6 lines. */
        ms.apps_light = 1u;
        ms.use_dwm_fallback = true;
        ms.trans_val = 0u;
        ms.scale_val = 150u;
        ms.anim_enabled = FALSE;
        ms.caret_ms = 250u;
        ms.dbl_click_ms = 350u;
        ms.scroll_lines = 6u;
        if (!astra_win_read_appearance_with_ops(&ops, &snap, &accent_fb) || !accent_fb) return 144;
        if (snap.palette.theme != ASTRA_LIGHT || snap.transparency_enabled ||
            snap.text_scale_percent != 150u || !snap.reduced_animation ||
            snap.caret_blink_ms != 250u || snap.double_click_ms != 350u || snap.scroll_lines != 6u) return 145;
        if (snap.palette.slot[ASTRA_SLOT_ACCENT] != 0xFF112233u) return 146;

        /* High Contrast + steady caret (INFINITE) + page scroll (WHEEL_PAGESCROLL) + 225% clamped from 300%. */
        ms.hc_on = true;
        ms.use_dwm_fallback = false;
        ms.scale_val = 300u;
        ms.caret_ms = 0xFFFFFFFFu;
        ms.scroll_lines = 0xFFFFFFFFu;
        if (!astra_win_read_appearance_with_ops(&ops, &snap, &accent_fb)) return 147;
        if (snap.palette.theme != ASTRA_CONTRAST || snap.text_scale_percent != 225u ||
            snap.caret_blink_ms != ASTRA_APPEARANCE_CARET_STEADY ||
            snap.scroll_lines != ASTRA_APPEARANCE_SCROLL_PAGE) return 148;

        /* Absent optional keys default cleanly (transparency=true, text_scale=100, scroll_lines=0 preserved). */
        ms.hc_on = false;
        ms.absent_trans = true;
        ms.absent_scale = true;
        ms.scroll_lines = 0u;
        ms.caret_ms = 530u;
        if (!astra_win_read_appearance_with_ops(&ops, &snap, &accent_fb)) return 149;
        if (!snap.transparency_enabled || snap.text_scale_percent != 100u || snap.scroll_lines != 0u) return 150;
        ms.absent_trans = false;
        ms.absent_scale = false;

        /* Individual read failures return false cleanly. */
        ms.fail_scale = true;
        if (astra_win_read_appearance_with_ops(&ops, &snap, &accent_fb)) return 151;
        ms.fail_scale = false;
        ms.fail_anim = true;
        if (astra_win_read_appearance_with_ops(&ops, &snap, &accent_fb)) return 152;
        ms.fail_anim = false;
        ms.caret_ms = 0u;
        if (astra_win_read_appearance_with_ops(&ops, &snap, &accent_fb)) return 153;
        ms.caret_ms = 530u;
        ms.fail_scroll = true;
        if (astra_win_read_appearance_with_ops(&ops, &snap, &accent_fb)) return 154;
        ms.fail_scroll = false;
        /* Round 1 #1: failed system-colour read in Dark mode must fail instead of publishing zeroed slot. */
        ms.hc_on = false;
        ms.fail_sys_color = true;
        if (astra_win_read_appearance_with_ops(&ops, &snap, &accent_fb)) return 192;
        ms.fail_sys_color = false;
        /* Round 1 #2: open window with !has_palette must not fall through to independent uncached live reads. */
        astra_window_state unpub_st = {0};
        astra_window unpub_win = { .state = &unpub_st };
        if (astra_appearance_read_window(&unpub_win, &snap)) return 193;

        /* 6c. Live WM_SETTINGCHANGE / WM_SYSCOLORCHANGE / WM_DWMCOLORIZATIONCOLORCHANGED across two open windows. */
        ms.apps_light = 0u;
        ms.trans_val = 1u;
        ms.scale_val = 100u;
        ms.anim_enabled = TRUE;
        ms.caret_ms = 530u;
        ms.dbl_click_ms = 500u;
        ms.scroll_lines = 3u;
        astra_win_set_appearance_ops(&ops);

        astra_host hA, hB;
        app_win_ctx cA = { .host = &hA }, cB = { .host = &hB };
        astra_window wA = { .title = L"AppA", .width = 120, .height = 90, .user = &cA, .paint = app_win_paint, .event = app_win_event };
        astra_window wB = { .title = L"AppB", .width = 120, .height = 90, .user = &cB, .paint = app_win_paint, .event = app_win_event };
        astra_win_host_init(&hA, &wA);
        astra_win_host_init(&hB, &wB);
        if (!astra_window_open(&wA, false) || !astra_window_open(&wB, false)) {
            astra_win_set_appearance_ops(NULL);
            return 155;
        }
        /* Shared snapshot consistency across appearance, system_palette, transparency_enabled, caret_blink_ms. */
        astra_appearance a0;
        astra_palette p0;
        bool t0 = false;
        uint32_t cb0 = 0u;
        if (astra_host_appearance(&hA, &a0) != ASTRA_HOST_OK ||
            astra_host_system_palette(&hA, &p0) != ASTRA_HOST_OK ||
            astra_host_transparency_enabled(&hA, &t0) != ASTRA_HOST_OK ||
            astra_host_caret_blink_ms(&hA, &cb0) != ASTRA_HOST_OK) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 156;
        }
        if (a0.palette.theme != p0.theme || a0.transparency_enabled != t0 || a0.caret_blink_ms != cb0) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 157;
        }
        /* Unchanged broadcast must produce 0 events. */
        SendMessageW(wA.state->native, WM_SETTINGCHANGE, 0, 0);
        SendMessageW(wB.state->native, WM_SETTINGCHANGE, 0, 0);
        if (cA.theme_events != 0 || cB.theme_events != 0) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 158;
        }
        /* Independent setting changes: text_scale, reduced_animation, caret_blink_ms, double_click_ms, scroll_lines, theme. */
        ms.scale_val = 175u;
        SendMessageW(wA.state->native, WM_SETTINGCHANGE, 0, 0);
        SendMessageW(wB.state->native, WM_SETTINGCHANGE, 0, 0);
        if (cA.theme_events != 1 || cB.theme_events != 1 || !cA.cb_read_ok || !cA.translated_ok ||
            cA.seen_in_cb.text_scale_percent != 175u || cB.seen_in_cb.text_scale_percent != 175u) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 159;
        }
        ms.anim_enabled = FALSE;
        SendMessageW(wA.state->native, WM_SETTINGCHANGE, 0, 0);
        if (cA.theme_events != 2 || !cA.seen_in_cb.reduced_animation) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 160;
        }
        ms.caret_ms = 0xFFFFFFFFu;
        SendMessageW(wA.state->native, WM_SETTINGCHANGE, 0, 0);
        if (cA.theme_events != 3 || cA.seen_in_cb.caret_blink_ms != ASTRA_APPEARANCE_CARET_STEADY) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 161;
        }
        ms.dbl_click_ms = 280u;
        SendMessageW(wA.state->native, WM_SETTINGCHANGE, 0, 0);
        if (cA.theme_events != 4 || cA.seen_in_cb.double_click_ms != 280u) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 162;
        }
        ms.scroll_lines = 7u;
        SendMessageW(wA.state->native, WM_SETTINGCHANGE, 0, 0);
        if (cA.theme_events != 5 || cA.seen_in_cb.scroll_lines != 7u) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 163;
        }
        /* Transient read failure preserves last complete snapshot without emitting event. */
        ms.fail_scroll = true;
        SendMessageW(wA.state->native, WM_SETTINGCHANGE, 0, 0);
        astra_appearance after_fail;
        if (cA.theme_events != 5 || astra_host_appearance(&hA, &after_fail) != ASTRA_HOST_OK || after_fail.scroll_lines != 7u) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 164;
        }
        ms.fail_scroll = false;
        /* Isolated theme-only change (Dark -> Light, all other settings unchanged). */
        ms.apps_light = 1u;
        SendMessageW(wA.state->native, WM_SETTINGCHANGE, 0, 0);
        if (cA.theme_events != 6 || cA.seen_in_cb.palette.theme != ASTRA_LIGHT || cA.seen_in_cb.text_scale_percent != 175u) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 165;
        }
        /* Isolated accent-only change via WM_DWMCOLORIZATIONCOLORCHANGED. */
        for (int ai = 0; ai < 7; ai++) {
            ms.accent_bytes[ai * 4 + 0] = 0x44u;
            ms.accent_bytes[ai * 4 + 1] = 0x77u;
            ms.accent_bytes[ai * 4 + 2] = 0xBBu;
            ms.accent_bytes[ai * 4 + 3] = 0xFFu;
        }
        SendMessageW(wA.state->native, 0x0320 /* WM_DWMCOLORIZATIONCOLORCHANGED */, 0, 0);
        if (cA.theme_events != 7 || cA.seen_in_cb.palette.slot[ASTRA_SLOT_ACCENT] != 0xFF4477BBu ||
            cA.seen_in_cb.palette.theme != ASTRA_LIGHT) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 194;
        }
        /* Isolated transparency-only change (true -> false). */
        ms.trans_val = 0u;
        SendMessageW(wA.state->native, WM_SETTINGCHANGE, 0, 0);
        if (cA.theme_events != 8 || cA.seen_in_cb.transparency_enabled || cA.seen_in_cb.palette.theme != ASTRA_LIGHT) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 195;
        }
        /* Isolated high-contrast-only change via WM_SYSCOLORCHANGE. */
        ms.hc_on = true;
        SendMessageW(wA.state->native, WM_SYSCOLORCHANGE, 0, 0);
        if (cA.theme_events != 9 || cA.seen_in_cb.palette.theme != ASTRA_CONTRAST) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 196;
        }
        /* Reverse back to Light + 100% scale. */
        ms.hc_on = false;
        ms.scale_val = 100u;
        SendMessageW(wA.state->native, WM_SETTINGCHANGE, 0, 0);
        if (cA.theme_events != 10 || cA.seen_in_cb.text_scale_percent != 100u || cA.seen_in_cb.palette.theme != ASTRA_LIGHT) {
            astra_window_close(&wB); astra_window_close(&wA); astra_win_set_appearance_ops(NULL);
            return 197;
        }
        astra_window_close(&wB);
        astra_window_close(&wA);
        astra_win_set_appearance_ops(NULL);

        /* 6d. Reduced animation, live focused caret refresh, double-click timing, and wheel scroll lines. */
        astra_transition tr = {0};
        astra_transition_start_offset(&tr, ASTRA_TRANS_ENTRANCE, 40 * ASTRA_ONE, 0, 0, 0, 100u, 0u, false);
        if (!tr.active) return 166;
        astra_transition_set_reduced_motion(&tr, true, 120u);
        if (tr.active) return 167;
        astra_transition_start_offset(&tr, ASTRA_TRANS_ENTRANCE, 40 * ASTRA_ONE, 0, 0, 0, 200u, 0u, true);
        if (tr.active) return 168;
        astra_transition_set_reduced_motion(&tr, false, 250u);
        astra_transition_start_offset(&tr, ASTRA_TRANS_ENTRANCE, 40 * ASTRA_ONE, 0, 0, 0, 300u, 0u, false);
        if (!tr.active) return 169;

        uint32_t live_caret = 530u;
        astra_host chost = { .version = 5u, .size = ASTRA_HOST_V5_SIZE, .ctx = &live_caret, .caret_blink_ms = fixed_caret_cb };
        astra_caret_blink blink = {0};
        astra_caret_blink_init(&blink, &chost, 100u);
        astra_caret_blink_set_focus(&blink, &chost, true, 100u);
        if (!blink.focused || blink.period_ms != 530u || blink.steady) return 170;
        live_caret = 200u;
        astra_caret_blink_refresh_rate(&blink, &chost, 150u);
        if (!blink.focused || blink.period_ms != 200u || blink.steady) return 171;
        live_caret = ASTRA_APPEARANCE_CARET_STEADY;
        astra_caret_blink_refresh_rate(&blink, &chost, 200u);
        uint32_t delay = 0u;
        if (!blink.focused || !blink.steady || astra_caret_blink_next_delay_ms(&blink, 200u, &delay)) return 172;
        live_caret = 400u;
        astra_caret_blink_refresh_rate(&blink, &chost, 250u);
        if (!blink.focused || blink.steady || blink.period_ms != 400u ||
            !astra_caret_blink_next_delay_ms(&blink, 250u, &delay) || delay != 400u) return 173;

        /* Double-click threshold and wheel scroll lines via astra_input_router. */
        astra_host wh_alloc;
        astra_win_host_init(&wh_alloc, NULL);
        astra_tree itree;
        if (!astra_tree_init(&itree, astra_host_allocator(&wh_alloc))) return 174;
        astra_node *iroot = astra_tree_create_node(&itree, ASTRA_ELEM_BORDER, "IRoot");
        if (!iroot) return 174;
        iroot->width = 100 * ASTRA_ONE; iroot->height = 100 * ASTRA_ONE;
        iroot->absolute_rect = (astra_rect){ 0, 0, 100 * ASTRA_ONE, 100 * ASTRA_ONE };
        iroot->is_hit_test_visible = true;
        iroot->is_enabled = true;
        itree.root = iroot;
        astra_layout_run(&itree, iroot, 100 * ASTRA_ONE, 100 * ASTRA_ONE, ASTRA_ONE);
        astra_input_router router;
        if (!astra_input_router_init(&router, &itree, NULL, ASTRA_ONE)) return 174;
        astra_appearance iapp;
        astra_appearance_defaults(&iapp);
        iapp.double_click_ms = 300u;
        iapp.scroll_lines = 5u;
        astra_input_router_apply_appearance(&router, &iapp);
        astra_input_event dn1 = { .kind = ASTRA_INPUT_POINTER_DOWN, .dev_x = 10 * ASTRA_ONE, .dev_y = 10 * ASTRA_ONE, .timestamp_ms = 1000u };
        astra_input_event up1 = { .kind = ASTRA_INPUT_POINTER_UP, .dev_x = 10 * ASTRA_ONE, .dev_y = 10 * ASTRA_ONE, .timestamp_ms = 1010u };
        astra_input_event dn2 = { .kind = ASTRA_INPUT_POINTER_DOWN, .dev_x = 10 * ASTRA_ONE, .dev_y = 10 * ASTRA_ONE, .timestamp_ms = 1200u };
        astra_input_event up2 = { .kind = ASTRA_INPUT_POINTER_UP, .dev_x = 10 * ASTRA_ONE, .dev_y = 10 * ASTRA_ONE, .timestamp_ms = 1210u };
        astra_input_event dn3 = { .kind = ASTRA_INPUT_POINTER_DOWN, .dev_x = 10 * ASTRA_ONE, .dev_y = 10 * ASTRA_ONE, .timestamp_ms = 1700u };
        astra_input_event up3 = { .kind = ASTRA_INPUT_POINTER_UP, .dev_x = 10 * ASTRA_ONE, .dev_y = 10 * ASTRA_ONE, .timestamp_ms = 1710u };
        astra_input_route(&router, &dn1); astra_input_route(&router, &up1);
        if (router.multi_click_streak != 1u) return 175;
        astra_input_route(&router, &dn2); astra_input_route(&router, &up2);
        if (router.multi_click_streak != 2u) return 176;
        astra_input_route(&router, &dn3); astra_input_route(&router, &up3);
        if (router.multi_click_streak != 1u) return 177;
        bool is_page = false;
        /* Round 1 #7: four +30 high-res wheel messages accumulate to one physical detent (3 lines or 1 page). */
        iapp.scroll_lines = 3u;
        astra_input_router_apply_appearance(&router, &iapp);
        if (astra_input_wheel_lines(&router, 30, &is_page) != 0 ||
            astra_input_wheel_lines(&router, 30, &is_page) != 0 ||
            astra_input_wheel_lines(&router, 30, &is_page) != 0 ||
            astra_input_wheel_lines(&router, 30, &is_page) != 3 || is_page) return 194;
        /* Direction reversal clears remainder. */
        if (astra_input_wheel_lines(&router, 60, &is_page) != 0 ||
            astra_input_wheel_lines(&router, -60, &is_page) != 0 ||
            astra_input_wheel_lines(&router, -60, &is_page) != -3) return 195;
        iapp.scroll_lines = 5u;
        astra_input_router_apply_appearance(&router, &iapp);
        if (astra_input_wheel_lines(&router, 120, &is_page) != 5 || is_page) return 178;
        iapp.scroll_lines = 0u;
        astra_input_router_apply_appearance(&router, &iapp);
        if (astra_input_wheel_lines(&router, 120, &is_page) != 0 || is_page) return 179;
        iapp.scroll_lines = ASTRA_APPEARANCE_SCROLL_PAGE;
        astra_input_router_apply_appearance(&router, &iapp);
        if (astra_input_wheel_lines(&router, -30, &is_page) != 0 ||
            astra_input_wheel_lines(&router, -90, &is_page) != -1 || !is_page) return 180;
        /* Round 1 #4: Windows pointer events translated via astra_win_event_to_input preserve timestamp_ms. */
        astra_event wev1 = { .kind = ASTRA_POINTER_UP, .x = 10, .y = 10, .timestamp_ms = 2000u };
        astra_input_event iev1 = {0};
        if (!astra_win_event_to_input(&wev1, &iev1) || iev1.timestamp_ms != 2000u) return 196;
        astra_input_router_destroy(&router);

        /* 6e. Text scaling 100%..225% scales text only, honours opt-out, leaves padding/margins/icons untouched. */
        astra_node *tn = astra_tree_create_node(&itree, ASTRA_ELEM_TEXT_BLOCK, "ScaledText");
        tn->font_size = 14 * ASTRA_ONE;
        tn->padding = (astra_thickness){ 8 * ASTRA_ONE, 8 * ASTRA_ONE, 8 * ASTRA_ONE, 8 * ASTRA_ONE };
        tn->margin = (astra_thickness){ 4 * ASTRA_ONE, 4 * ASTRA_ONE, 4 * ASTRA_ONE, 4 * ASTRA_ONE };
        astra_node *opt_out = astra_tree_create_node(&itree, ASTRA_ELEM_TEXT_BLOCK, "OptOutText");
        opt_out->font_size = 14 * ASTRA_ONE;
        opt_out->text_scale_disabled = true;
        astra_node *icon_n = astra_tree_create_node(&itree, ASTRA_ELEM_TEXT_BLOCK, "IconNode");
        icon_n->font_size = 16 * ASTRA_ONE;
        icon_n->path_icon_id = (astra_icon_id)1;
        astra_node *def_tn = astra_tree_create_node(&itree, ASTRA_ELEM_TEXT_BLOCK, "DefaultSizedText");
        /* Leave def_tn->font_size == 0 to prove default 14 DIP text scales automatically without explicit assignment. */
        astra_tree_append_child(&itree, iroot, tn);
        astra_tree_append_child(&itree, iroot, opt_out);
        astra_tree_append_child(&itree, iroot, icon_n);
        astra_tree_append_child(&itree, iroot, def_tn);

        if (astra_resources_apply_text_scale(&itree, iroot, 150u) != 2u) return 181;
        if (astra_node_effective_font_size(tn) != 21 * ASTRA_ONE) return 182;
        if (astra_node_effective_font_size(def_tn) != 21 * ASTRA_ONE) return 198;
        if (astra_node_effective_font_size(opt_out) != 14 * ASTRA_ONE) return 183;
        if (astra_node_effective_font_size(icon_n) != 16 * ASTRA_ONE) return 184;
        if (tn->padding.left != 8 * ASTRA_ONE || tn->margin.left != 4 * ASTRA_ONE) return 185;
        if (astra_resources_apply_text_scale(&itree, iroot, 225u) != 2u) return 186;
        if (astra_node_effective_font_size(tn) != (31 * ASTRA_ONE + ASTRA_ONE / 2)) return 187;
        if (astra_node_effective_font_size(def_tn) != (31 * ASTRA_ONE + ASTRA_ONE / 2)) return 199;
        if (astra_resources_apply_text_scale(&itree, iroot, 100u) != 2u) return 188;
        if (astra_node_effective_font_size(tn) != 14 * ASTRA_ONE || astra_node_effective_font_size(def_tn) != 14 * ASTRA_ONE) return 189;

        astra_text_style ts = { .font_size = 14 * ASTRA_ONE, .line_height = 20 * ASTRA_ONE };
        astra_text_style ts225 = astra_text_style_scaled(&ts, 225u);
        if (ts225.font_size != (31 * ASTRA_ONE + ASTRA_ONE / 2) || ts225.line_height != 45 * ASTRA_ONE) return 190;
        /* Round 1 #3: astra_text_style_for_node consumes node->effective_font_size. */
        astra_resources_apply_text_scale(&itree, iroot, 150u);
        astra_text_style ts_node = astra_text_style_for_node(&ts, tn);
        if (ts_node.font_size != 21 * ASTRA_ONE || ts_node.line_height != 30 * ASTRA_ONE) return 197;
        /* Round 1 #6: non-compounding astra_paragraph_apply_text_scale (150% -> 225% -> 100% yields 21, 31.5, 14). */
        astra_para_run base_pr = { .font_size = 14 * ASTRA_ONE };
        astra_para_style base_ps = { .line_height = 20 * ASTRA_ONE };
        astra_para_run out_pr = {0};
        astra_para_style out_ps = {0};
        astra_paragraph_apply_text_scale(&base_pr, &out_pr, 1u, &base_ps, &out_ps, 150u);
        if (out_pr.font_size != 21 * ASTRA_ONE || out_ps.line_height != 30 * ASTRA_ONE) return 191;
        astra_paragraph_apply_text_scale(&base_pr, &out_pr, 1u, &base_ps, &out_ps, 225u);
        if (out_pr.font_size != (31 * ASTRA_ONE + ASTRA_ONE / 2) || out_ps.line_height != 45 * ASTRA_ONE) return 198;
        astra_paragraph_apply_text_scale(&base_pr, &out_pr, 1u, &base_ps, &out_ps, 100u);
        if (out_pr.font_size != 14 * ASTRA_ONE || out_ps.line_height != 20 * ASTRA_ONE) return 199;
        /* Round 1 #5 & #9: astra_resources_apply_appearance_ex snaps controller transitions and counts each node once. */
        astra_transition_controller tctrl = {0};
        if (!astra_transition_controller_init(&tctrl, &itree, NULL, astra_host_allocator(&wh_alloc))) return 200;
        astra_transition_decl tdecl = {
            .kind = ASTRA_ELEM_ENTRANCE_THEME_TRANSITION,
            .from_h = 20 * ASTRA_ONE,
            .has_from_h = true,
            .scope = ASTRA_TRANS_SCOPE_SELF,
        };
        if (!astra_node_add_transition_decl(tn, &tdecl)) return 201;
        if (!astra_transition_controller_enter_node(&tctrl, tn, 100u)) return 201;
        astra_appearance app_rm;
        astra_appearance_defaults(&app_rm);
        app_rm.reduced_animation = true;
        app_rm.text_scale_percent = 125u;
        uint32_t upd = astra_resources_apply_appearance_ex(&itree, iroot, &app_rm, &tctrl, NULL, 110u);
        if (!tctrl.reduced_motion || astra_transition_controller_step(&tctrl, NULL, ASTRA_ONE, 110u) || upd != 2u) return 202;
        astra_transition_controller_destroy(&tctrl);

        astra_tree_destroy(&itree);
    }

    return 0;
}
