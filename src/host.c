/* Astra SDK: Windows Tier 0/1 implementation of the portable astra_host callback table. */
#include <astra-os/appearance.h>
#include <astra-os/win_host.h>
#include "accent.h"
#include "gesture.h"
#include "host.h"
#include "input.h"
#include "window_state.h"
#include <windows.h>

static void *win_alloc(void *ctx, size_t size) {
    (void)ctx;
    if (size == 0u) return NULL;
    HANDLE heap = GetProcessHeap();
    if (!heap) return NULL;
    return HeapAlloc(heap, HEAP_ZERO_MEMORY, size);
}

static void *win_realloc(void *ctx, void *ptr, size_t old_size, size_t new_size) {
    (void)ctx;
    (void)old_size;
    HANDLE heap = GetProcessHeap();
    if (!heap) return NULL;
    if (new_size == 0u) {
        if (ptr) HeapFree(heap, 0, ptr);
        return NULL;
    }
    if (!ptr) {
        return HeapAlloc(heap, HEAP_ZERO_MEMORY, new_size);
    }
    return HeapReAlloc(heap, HEAP_ZERO_MEMORY, ptr, new_size);
}

static void win_free(void *ctx, void *ptr, size_t size) {
    (void)ctx;
    (void)size;
    if (!ptr) return;
    HANDLE heap = GetProcessHeap();
    if (heap) HeapFree(heap, 0, ptr);
}

static uint32_t win_now_ms(void *ctx) {
    (void)ctx;
    LARGE_INTEGER freq, count;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) return 0u;
    if (!QueryPerformanceCounter(&count) || count.QuadPart < 0) return 0u;
    uint64_t c = (uint64_t)count.QuadPart;
    uint64_t f = (uint64_t)freq.QuadPart;
    uint64_t sec = c / f;
    uint64_t rem = c % f;
    uint64_t ms = sec * 1000ULL + (rem * 1000ULL) / f;
    return (uint32_t)ms;
}

HCURSOR astra_win_cursor_for_kind(int kind) {
    LPCWSTR id = (LPCWSTR)IDC_ARROW;
    switch (kind) {
    case ASTRA_CURSOR_ARROW: id = (LPCWSTR)IDC_ARROW; break;
    case ASTRA_CURSOR_IBEAM: id = (LPCWSTR)IDC_IBEAM; break;
    case ASTRA_CURSOR_HAND: id = (LPCWSTR)IDC_HAND; break;
    case ASTRA_CURSOR_SIZE_WE: id = (LPCWSTR)IDC_SIZEWE; break;
    case ASTRA_CURSOR_SIZE_NS: id = (LPCWSTR)IDC_SIZENS; break;
    case ASTRA_CURSOR_WAIT: id = (LPCWSTR)IDC_WAIT; break;
    default: return NULL;
    }
    return LoadCursorW(NULL, id);
}

static astra_host_result win_set_cursor(void *ctx, astra_cursor cursor) {
    if (cursor < ASTRA_CURSOR_ARROW || cursor > ASTRA_CURSOR_WAIT) {
        return ASTRA_HOST_INVALID;
    }
    HCURSOR hcur = astra_win_cursor_for_kind((int)cursor);
    if (!hcur) return ASTRA_HOST_FAILED;
    if (ctx) {
        astra_window *window = (astra_window *)ctx;
        window->cursor_kind = (int)cursor;
        if (window->state) {
            window->state->cursor = hcur;
        }
    }
    SetCursor(hcur);
    return ASTRA_HOST_OK;
}

/* The window backdrop a frame asks for: the window-backdrop region that covers the whole client, unless the user's
   settings force its fallback; no such region asks for none. */
static astra_backdrop_kind backdrop_for_frame(RECT client, const astra_material_region *regions, uint32_t count) {
    for (uint32_t i = count; i-- > 0u;) { /* the last recorded window background wins */
        const astra_material_region *r = &regions[i];
        if (!astra_material_region_covers_client(r, client.right, client.bottom)) continue;
        if (r->forced_fallback) return ASTRA_BACKDROP_NONE;
        if (r->kind == ASTRA_MATERIAL_MICA) return ASTRA_BACKDROP_MICA;
        if (r->kind == ASTRA_MATERIAL_MICA_ALT) return ASTRA_BACKDROP_MICA_ALT;
        return ASTRA_BACKDROP_ACRYLIC;
    }
    return ASTRA_BACKDROP_NONE;
}

static astra_host_result win_present_materials(void *ctx, const astra_material_region *regions, uint32_t count) {
    astra_window *window = (astra_window *)ctx;
    if (!window) return ASTRA_HOST_INVALID;
    if (count > 0u && !regions) return ASTRA_HOST_INVALID;
    RECT client = {0, 0, 0, 0};
    if (window->state && window->state->native && !GetClientRect(window->state->native, &client)) {
        window->backdrop_active = false;
        return ASTRA_HOST_UNSUPPORTED;
    }
    astra_backdrop_kind want = backdrop_for_frame(client, regions, count);
    if (want == window->applied_backdrop && (want == ASTRA_BACKDROP_NONE) == !window->backdrop_active) return ASTRA_HOST_OK;
    if (astra_window_set_backdrop(window, want)) return ASTRA_HOST_OK;
    /* Refused (older Windows, or DWM failed): the frame keeps its fallback colours. */
    window->backdrop_active = false;
    return ASTRA_HOST_UNSUPPORTED;
}

static astra_host_result win_caret_blink_ms(void *ctx, uint32_t *out_ms) {
    if (!out_ms) return ASTRA_HOST_INVALID;
    astra_window *window = (astra_window *)ctx;
    astra_appearance snap;
    if (!astra_appearance_read_window(window, &snap)) {
        *out_ms = ASTRA_HOST_DEFAULT_CARET_BLINK_MS;
        return ASTRA_HOST_UNSUPPORTED;
    }
    *out_ms = snap.caret_blink_ms;
    return ASTRA_HOST_OK;
}

static astra_host_result win_transparency_enabled(void *ctx, bool *out_enabled) {
    if (!out_enabled) return ASTRA_HOST_INVALID;
    astra_window *window = (astra_window *)ctx;
    astra_appearance snap;
    if (!astra_appearance_read_window(window, &snap)) return ASTRA_HOST_UNSUPPORTED;
    *out_enabled = snap.transparency_enabled;
    return ASTRA_HOST_OK;
}

static astra_host_result win_system_palette(void *ctx, astra_palette *out_palette) {
    if (!out_palette) return ASTRA_HOST_INVALID;
    astra_window *window = (astra_window *)ctx;
    astra_appearance snap;
    if (!astra_appearance_read_window(window, &snap)) return ASTRA_HOST_UNSUPPORTED;
    *out_palette = snap.palette;
    return ASTRA_HOST_OK;
}

static astra_host_result win_appearance(void *ctx, astra_appearance *out) {
    if (!out) return ASTRA_HOST_INVALID;
    astra_window *window = (astra_window *)ctx;
    if (!astra_appearance_read_window(window, out)) return ASTRA_HOST_UNSUPPORTED;
    return ASTRA_HOST_OK;
}

/* Round a 16.16 fixed-point DIP coordinate to device pixels at dpi in one step (signed round-to-nearest). */
static int fixed_dip_to_dev_px(astra_fixed v, int dpi) {
    if (dpi <= 0) dpi = 96;
    int64_t denom = (int64_t)96 * (int64_t)ASTRA_ONE;
    int64_t num = (int64_t)v * (int64_t)dpi;
    return (int)((num >= 0 ? (num + denom / 2) : (num - denom / 2)) / denom);
}

static astra_popup_bounds host_anchor_to_screen(astra_window *window, astra_rect anchor_dip) {
    HWND hwnd = window->state->native;
    int dpi = (int)GetDpiForWindow(hwnd);
    if (dpi <= 0) dpi = 96;
    POINT tl = {fixed_dip_to_dev_px(anchor_dip.left, dpi), fixed_dip_to_dev_px(anchor_dip.top, dpi)};
    POINT br = {fixed_dip_to_dev_px(anchor_dip.right, dpi), fixed_dip_to_dev_px(anchor_dip.bottom, dpi)};
    ClientToScreen(hwnd, &tl);
    ClientToScreen(hwnd, &br);
    return (astra_popup_bounds){(int)tl.x, (int)tl.y, (int)br.x, (int)br.y};
}

typedef struct host_popup_bridge {
    astra_window *owner;
    void *user;
    void (*paint)(astra_host_popup_handle handle, void *user, astra_surface *surface);
    bool (*event)(astra_host_popup_handle handle, void *user, const astra_input_event *event);
    void (*on_dismiss)(void *user, astra_host_popup_handle handle);
} host_popup_bridge;

static void win_host_popup_paint_thunk(astra_popup_handle handle, void *raw, astra_canvas *canvas) {
    host_popup_bridge *br = (host_popup_bridge *)raw;
    if (!br || !br->paint || !canvas || !canvas->pixels) return;
    astra_palette pal = {.theme = ASTRA_DARK};
    if (br->owner && br->owner->state && br->owner->state->has_palette) {
        pal = br->owner->state->last_palette;
    }
    astra_surface surface = {
        .pixels = canvas->pixels,
        .width = canvas->width,
        .height = canvas->height,
        .stride = canvas->width,
        .palette = pal,
        .scale = (astra_fixed)(canvas->scale * (float)ASTRA_ONE + 0.5f),
    };
    br->paint((astra_host_popup_handle)handle, br->user, &surface);
}

static bool win_host_popup_event_thunk(astra_popup_handle handle, void *raw, const astra_event *ev) {
    host_popup_bridge *br = (host_popup_bridge *)raw;
    if (!br || !br->event || !ev) return false;
    astra_input_event iev;
    if (!astra_win_event_to_input(ev, &iev)) return false;
    return br->event((astra_host_popup_handle)handle, br->user, &iev);
}

static void win_host_popup_dismiss_thunk(astra_popup_handle handle, void *raw) {
    host_popup_bridge *br = (host_popup_bridge *)raw;
    if (!br) return;
    void *user = br->user;
    void (*cb)(void *, astra_host_popup_handle) = br->on_dismiss;
    HeapFree(GetProcessHeap(), 0, br);
    if (cb) cb(user, (astra_host_popup_handle)handle);
}

static astra_host_result win_popup_open(void *ctx, const astra_host_popup_desc *desc, astra_host_popup_handle *out_handle) {
    if (out_handle) *out_handle = 0u;
    astra_window *window = (astra_window *)ctx;
    if (!window || !desc || !out_handle || desc->width_dip <= 0 || desc->height_dip <= 0) {
        return ASTRA_HOST_INVALID;
    }
    if (!window->state || !window->state->native || window->state->closing) {
        return ASTRA_HOST_FAILED;
    }
    host_popup_bridge *br = NULL;
    if (desc->paint || desc->event || desc->on_dismiss) {
        br = (host_popup_bridge *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*br));
        if (!br) return ASTRA_HOST_FAILED;
        br->owner = window;
        br->user = desc->user;
        br->paint = desc->paint;
        br->event = desc->event;
        br->on_dismiss = desc->on_dismiss;
    }
    astra_popup_config cfg = {
        .anchor = host_anchor_to_screen(window, desc->anchor_dip),
        .width_dip = desc->width_dip,
        .height_dip = desc->height_dip,
        .placement = (astra_popup_edge)desc->placement,
        .anchor_is_client_dip = false,
        .user = br,
        .paint = (br && br->paint) ? win_host_popup_paint_thunk : NULL,
        .event = (br && br->event) ? win_host_popup_event_thunk : NULL,
        .on_dismiss = br ? win_host_popup_dismiss_thunk : NULL,
    };
    astra_popup_handle h = astra_popup_open(window, &cfg);
    if (h == 0u) {
        if (br) HeapFree(GetProcessHeap(), 0, br);
        return ASTRA_HOST_FAILED;
    }
    *out_handle = (astra_host_popup_handle)h;
    return ASTRA_HOST_OK;
}

static astra_host_result win_popup_move(void *ctx, astra_host_popup_handle handle, astra_rect anchor_dip,
                                     int32_t width_dip, int32_t height_dip, astra_popup_placement placement) {
    astra_window *window = (astra_window *)ctx;
    if (!window || handle == 0u || width_dip <= 0 || height_dip <= 0) return ASTRA_HOST_INVALID;
    if (!window->state || !window->state->native) return ASTRA_HOST_FAILED;
    if (!astra_win_popup_owned_by((astra_popup_handle)handle, window)) return ASTRA_HOST_INVALID;
    astra_popup_bounds b = host_anchor_to_screen(window, anchor_dip);
    return astra_popup_move((astra_popup_handle)handle, b, width_dip, height_dip, (astra_popup_edge)placement, false)
        ? ASTRA_HOST_OK : ASTRA_HOST_FAILED;
}

static astra_host_result win_popup_close(void *ctx, astra_host_popup_handle handle) {
    astra_window *window = (astra_window *)ctx;
    if (!window || handle == 0u) return ASTRA_HOST_INVALID;
    if (!astra_win_popup_owned_by((astra_popup_handle)handle, window)) return ASTRA_HOST_INVALID;
    return astra_popup_close((astra_popup_handle)handle) ? ASTRA_HOST_OK : ASTRA_HOST_FAILED;
}

void astra_win_host_init(astra_host *host, astra_window *window) {
    if (!host) return;
    memset(host, 0, sizeof(*host));
    host->version = ASTRA_HOST_VERSION;
    host->size = (uint32_t)sizeof(*host);
    host->ctx = window;
    host->alloc = win_alloc;
    host->realloc = win_realloc;
    host->free = win_free;
    host->now_ms = win_now_ms;
    host->set_cursor = win_set_cursor;
    host->caret_blink_ms = win_caret_blink_ms;
    host->present_materials = win_present_materials;
    host->transparency_enabled = win_transparency_enabled;
    host->system_palette = win_system_palette;
    host->popup_open = win_popup_open;
    host->popup_move = win_popup_move;
    host->popup_close = win_popup_close;
    host->appearance = win_appearance;
}

typedef LANGID (WINAPI *get_thread_ui_lang_fn)(void);

static bool win_thread_uses_turkic_casing(void) {
    static void *cached_fn = NULL;
    void *p = __atomic_load_n(&cached_fn, __ATOMIC_ACQUIRE);
    if (!p) {
        HMODULE k32 = LoadLibraryW(L"kernel32.dll");
        void *fn = k32 ? (void *)GetProcAddress(k32, "GetThreadUILanguage") : NULL;
        p = fn ? fn : (void *)(uintptr_t)1;
        __atomic_store_n(&cached_fn, p, __ATOMIC_RELEASE);
    }
    if (p == (void *)(uintptr_t)1) return false;
    uint16_t primary = (uint16_t)(((get_thread_ui_lang_fn)p)() & 0x3FFu);
    return primary == 0x1Fu /* LANG_TURKISH */ || primary == 0x2Cu /* LANG_AZERI */;
}

static bool win_gesture_request_frame(ASTRA_CONTEXT void *ctx, uint32_t delay_ms) {
    astra_window *window = (astra_window *)ctx;
    if (!window) return false;
    return astra_window_request_frame(window, delay_ms);
}

void astra_win_gesture_bind_window(astra_gesture_recognizer *rec, astra_window *window) {
    if (!rec) return;
    rec->request_frame = window ? win_gesture_request_frame : NULL;
    rec->request_frame_ctx = window;
}

bool astra_win_event_to_input(const astra_event *wev, astra_input_event *out) {
    if (!wev || !out) return false;
    memset(out, 0, sizeof(*out));
    out->dev_x = (astra_fixed)((int64_t)wev->x * (int64_t)ASTRA_ONE);
    out->dev_y = (astra_fixed)((int64_t)wev->y * (int64_t)ASTRA_ONE);
    out->wheel_dx = wev->dx;
    out->wheel_dy = wev->dy;
    out->key = wev->key;
    out->codepoint = wev->codepoint;
    out->pointer_id = wev->pointer_id;
    out->mods = wev->mods;
    out->timestamp_ms = wev->timestamp_ms;
    out->pointer_valid_mask = wev->pointer_valid_mask;
    out->pressure = wev->pressure;
    out->tilt_x = wev->tilt_x;
    out->tilt_y = wev->tilt_y;
    out->pen_flags = wev->pen_flags;
    out->wheel_is_precise = wev->wheel_is_precise;
    /* Zero-initialized ASTRA_TOUCH_* events (pointer_kind == 0) remain ASTRA_DEVICE_TOUCH for compatibility. */
    astra_pointer_device contact_dev = (wev->pointer_kind == ASTRA_POINTER_KIND_PEN)
                                  ? ASTRA_DEVICE_PEN : ASTRA_DEVICE_TOUCH;
    switch (wev->kind) {
    case ASTRA_POINTER_MOVE:
        out->kind = ASTRA_INPUT_POINTER_MOVE;
        out->device = ASTRA_DEVICE_MOUSE;
        out->pointer_id = 0u;
        return true;
    case ASTRA_POINTER_DOWN:
        out->kind = ASTRA_INPUT_POINTER_DOWN;
        out->device = ASTRA_DEVICE_MOUSE;
        out->pointer_id = 0u;
        return true;
    case ASTRA_POINTER_UP:
        out->kind = ASTRA_INPUT_POINTER_UP;
        out->device = ASTRA_DEVICE_MOUSE;
        out->pointer_id = 0u;
        return true;
    case ASTRA_POINTER_CANCEL:
        out->kind = ASTRA_INPUT_POINTER_CANCEL;
        out->device = ASTRA_DEVICE_MOUSE;
        out->pointer_id = 0u;
        return true;
    case ASTRA_POINTER_WHEEL:
        out->kind = ASTRA_INPUT_POINTER_WHEEL;
        out->device = ASTRA_DEVICE_MOUSE;
        out->pointer_id = 0u;
        return true;
    case ASTRA_TOUCH_DOWN:
        out->kind = ASTRA_INPUT_POINTER_DOWN;
        out->device = contact_dev;
        return true;
    case ASTRA_TOUCH_MOVE:
        out->kind = ASTRA_INPUT_POINTER_MOVE;
        out->device = contact_dev;
        return true;
    case ASTRA_TOUCH_UP:
        out->kind = ASTRA_INPUT_POINTER_UP;
        out->device = contact_dev;
        return true;
    case ASTRA_TOUCH_CANCEL:
        out->kind = ASTRA_INPUT_POINTER_CANCEL;
        out->device = contact_dev;
        return true;
    case ASTRA_KEY_DOWN:
        out->kind = ASTRA_INPUT_KEY_DOWN;
        return true;
    case ASTRA_KEY_UP:
        out->kind = ASTRA_INPUT_KEY_UP;
        return true;
    case ASTRA_TEXT_INPUT:
        out->kind = ASTRA_INPUT_TEXT;
        if (win_thread_uses_turkic_casing()) out->mods |= ASTRA_INPUT_MOD_TURKIC;
        return true;
    case ASTRA_DPI_CHANGED:
        out->kind = ASTRA_INPUT_DPI_CHANGED;
        out->new_scale = wev->dpi > 0
            ? (astra_fixed)(((int64_t)wev->dpi * (int64_t)ASTRA_ONE + 48) / 96)
            : ASTRA_ONE;
        return true;
    case ASTRA_THEME_CHANGED:
        out->kind = ASTRA_INPUT_APPEARANCE_CHANGED;
        return true;
    default:
        return false;
    }
}
