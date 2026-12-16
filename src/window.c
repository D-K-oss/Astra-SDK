#include <astra-os/pointer.h>
#include <astra-os/window.h>
#include "window_state.h"
#include <windows.h>
#include <windowsx.h>

#define ASTRA_CLASS L"AstraSDK.Window"
#define ASTRA_MSG_FRAME_WAKE (WM_APP + 1)

/* Single-UI-thread window bookkeeping (plain statics avoid emitting a native TLS directory). */
static int g_open_windows = 0;
static DWORD g_ui_thread_id = 0u;
static bool g_in_run_loop = false;
static int g_fail_next_create = 0;
static int g_fail_next_draw = 0;

void astra_win_test_fail_next_create(int fail_flag) {
    g_fail_next_create = fail_flag;
}

void astra_win_test_fail_next_draw(int fail_flag) {
    g_fail_next_draw = fail_flag;
}

const char *astra_window_error_name(astra_window_error error) {
    switch (error) {
    case ASTRA_WINDOW_OK: return "ok";
    case ASTRA_WINDOW_ERR_NULL_WINDOW: return "null_window";
    case ASTRA_WINDOW_ERR_INVALID_SIZE: return "invalid_size";
    case ASTRA_WINDOW_ERR_MISSING_PAINT: return "missing_paint";
    case ASTRA_WINDOW_ERR_ALREADY_OPEN: return "already_open";
    case ASTRA_WINDOW_ERR_CLASS_REGISTER: return "class_register";
    case ASTRA_WINDOW_ERR_OUT_OF_MEMORY: return "out_of_memory";
    case ASTRA_WINDOW_ERR_CREATE_FAILED: return "create_failed";
    case ASTRA_WINDOW_ERR_DRAW_FAILED: return "draw_failed";
    case ASTRA_WINDOW_ERR_NOT_OPEN: return "not_open";
    case ASTRA_WINDOW_ERR_OWNER_NOT_OPEN: return "owner_not_open";
    case ASTRA_WINDOW_ERR_LOOP_ACTIVE: return "loop_active";
    default: return "unknown";
    }
}

astra_window_error astra_window_last_error(const astra_window *window) {
    return window ? window->last_error : ASTRA_WINDOW_ERR_NULL_WINDOW;
}

int astra_window_open_count(void) {
    if (g_open_windows <= 0 || GetCurrentThreadId() != g_ui_thread_id) return 0;
    return g_open_windows;
}

static void fail(astra_window *window) {
    window->failed = true;
    window->last_error = ASTRA_WINDOW_ERR_DRAW_FAILED;
    if (window->state) {
        window->state->close_pending = true;
    }
}

static void finish_window_teardown(astra_window *window) {
    if (!window) return;
    astra_window_state *st = window->state;
    if (st) {
        st->closing = true;
        st->dispatch_depth++;
        astra_win_popup_dismiss_for_owner(window);
        st->dispatch_depth--;
        HWND native = st->native;
        if (native) {
            st->native = NULL;
            SetWindowLongPtrW(native, GWLP_USERDATA, 0);
            DestroyWindow(native);
        }
        if (st->icon) {
            DestroyIcon(st->icon);
            st->icon = NULL;
        }
        if (st->registered_open) {
            st->registered_open = false;
            if (g_open_windows > 0) g_open_windows--;
            if (g_open_windows == 0) {
                g_ui_thread_id = 0u;
                if (g_in_run_loop) PostQuitMessage(0);
            }
        }
        window->state = NULL;
        HeapFree(GetProcessHeap(), 0, st);
    }
    window->applied_backdrop = ASTRA_BACKDROP_NONE;
    window->backdrop_active = false;
    window->frame_timer_active = false;
    window->frame_timer_is_posted = false;
    window->pending_count = 0;
    window->pending_overflow = false;
    if (window->buffer) VirtualFree(window->buffer, 0, MEM_RELEASE);
    window->buffer = NULL;
    window->capacity = 0;
}

static bool blit_rect(HDC screen, const astra_canvas *canvas, astra_dirty_rect r) {
    int rw = r.right - r.left;
    int rh = r.bottom - r.top;
    if (rw <= 0 || rh <= 0) return true;
    BITMAPINFO format = {.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = canvas->width,
                                       .biHeight = -rh, .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB}};
    const uint32_t *band = canvas->pixels + (size_t)r.top * (size_t)canvas->width;
    int rows = SetDIBitsToDevice(screen, r.left, r.top, (DWORD)rw, (DWORD)rh,
                                 r.left, 0, 0, (UINT)rh, band, &format, DIB_RGB_COLORS);
    return rows == rh;
}

static bool send(astra_window *window, HWND handle, astra_event event);

static bool sync_window_palette(astra_window *window, HWND handle, bool notify_if_changed) {
    if (!window || !window->state) return false;
    astra_appearance fresh;
    bool accent_fb = false;
    if (!astra_win_read_appearance_with_ops(NULL, &fresh, &accent_fb)) {
        window->state->palette_retry_pending = true;
        return false;
    }
    window->state->palette_retry_pending = accent_fb;
    if (accent_fb && window->state->has_palette && !window->state->last_accent_fallback) {
        /* Retain the whole last complete published snapshot until retry recovers a complete read;
           never publish a mixed snapshot combining new mode/contrast with old accent slots. */
        return false;
    }
    if (window->state->has_palette &&
        astra_appearance_equal(&fresh, &window->state->last_appearance)) {
        /* An equal-value complete recovery must clear last_accent_fallback while keeping zero damage. */
        window->state->last_accent_fallback = accent_fb;
        return false;
    }
    bool trans_changed = !window->state->has_palette ||
                         (fresh.transparency_enabled != window->state->last_transparency);
    window->state->last_appearance = fresh;
    window->state->last_palette = fresh.palette;
    window->state->last_transparency = fresh.transparency_enabled;
    window->state->last_accent_fallback = accent_fb;
    window->state->has_palette = true;
    if (notify_if_changed && handle) {
        bool prev_damaged = window->event_damaged;
        window->event_damaged = false;
        astra_event tev = {.kind = ASTRA_THEME_CHANGED};
        bool handled = window->event && window->event(window, &tev);
        bool damaged_by_handler = window->event_damaged;
        window->event_damaged = prev_damaged;
        /* A transparency change affects the whole Mica/acrylic frame and always needs full-client
           invalidation independently of any partial control damage recorded by the handler; otherwise
           preserve precise handler damage and full-repaint only when the event was unhandled. */
        if (trans_changed || (!damaged_by_handler && !handled)) {
            window->pending_count = 0;
            window->pending_overflow = true;
            InvalidateRect(handle, NULL, FALSE);
        }
    }
    return true;
}

static void paint(astra_window *window, HWND handle) {
    if (window->state && window->state->palette_retry_pending) {
        sync_window_palette(window, handle, true);
    }
    PAINTSTRUCT state;
    RECT area;
    HDC screen = BeginPaint(handle, &state);
    if (!screen) {
        fail(window);
        return;
    }
    GetClientRect(handle, &area);
    float scale = (float)GetDpiForWindow(handle) / 96.0f;
    bool resized_or_new = (!window->buffer || area.right != window->last_width ||
                           area.bottom != window->last_height || scale != window->last_scale);
    int dl = state.rcPaint.left < 0 ? 0 : state.rcPaint.left;
    int dt = state.rcPaint.top < 0 ? 0 : state.rcPaint.top;
    int dr = state.rcPaint.right > area.right ? area.right : state.rcPaint.right;
    int db = state.rcPaint.bottom > area.bottom ? area.bottom : state.rcPaint.bottom;
    if (resized_or_new) {
        dl = 0; dt = 0; dr = area.right; db = area.bottom;
    }

    astra_dirty_rect local_rects[ASTRA_WINDOW_MAX_DIRTY_RECTS];
    int local_count = 0;
    bool use_pending = (!resized_or_new && !window->pending_overflow && window->pending_count > 0);
    if (use_pending) {
        int ul = area.right, ut = area.bottom, ur = 0, ub = 0;
        for (int i = 0; i < window->pending_count; i++) {
            astra_dirty_rect r = window->pending_rects[i];
            if (r.left < 0) r.left = 0;
            if (r.top < 0) r.top = 0;
            if (r.right > area.right) r.right = area.right;
            if (r.bottom > area.bottom) r.bottom = area.bottom;
            if (r.left < r.right && r.top < r.bottom) {
                local_rects[local_count++] = r;
                if (r.left < ul) ul = r.left;
                if (r.top < ut) ut = r.top;
                if (r.right > ur) ur = r.right;
                if (r.bottom > ub) ub = r.bottom;
            }
        }
        /* If Windows reported external exposure outside our queued rects, fall back to rcPaint. */
        if (local_count == 0 || dl < ul || dt < ut || dr > ur || db > ub) {
            use_pending = false;
            local_count = 0;
        }
    }
    window->pending_count = 0;
    window->pending_overflow = false;

    astra_dirty_rect single_rect = {dl, dt, dr, db};
    const astra_dirty_rect *rects_ptr = use_pending ? local_rects : &single_rect;
    int rects_cnt = use_pending ? local_count : 1;

    bool full = resized_or_new;
    if (!full && !use_pending && dl <= 0 && dt <= 0 && dr >= area.right && db >= area.bottom) {
        full = true;
    } else if (!full && use_pending) {
        for (int i = 0; i < rects_cnt; i++) {
            if (rects_ptr[i].left <= 0 && rects_ptr[i].top <= 0 &&
                rects_ptr[i].right >= area.right && rects_ptr[i].bottom >= area.bottom) {
                full = true;
                break;
            }
        }
    }

    astra_canvas canvas = {
        .width = area.right, .height = area.bottom, .scale = scale,
        .dirty = single_rect, .dirty_rects = rects_ptr, .dirty_count = rects_cnt,
        .full_redraw = full
    };
    size_t need = (size_t)canvas.width * (size_t)canvas.height * sizeof(uint32_t);
    if (need > window->capacity) {
        if (window->buffer) VirtualFree(window->buffer, 0, MEM_RELEASE);
        window->buffer = VirtualAlloc(NULL, need, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        window->capacity = window->buffer ? need : 0;
    }
    if (need && !window->buffer) {
        fail(window);
    } else if (g_fail_next_draw > 0) {
        g_fail_next_draw--;
        fail(window);
    } else if (need && dr > dl && db > dt) {
        canvas.pixels = window->buffer;
        if (window->paint) window->paint(window, &canvas);
        if (!window->state || window->state->close_pending) {
            EndPaint(handle, &state);
            return;
        }
        window->last_width = canvas.width;
        window->last_height = canvas.height;
        window->last_scale = scale;
        bool ok = blit_rect(screen, &canvas, single_rect);
        if (ok) window->painted = true;
        else fail(window);
    }
    EndPaint(handle, &state);
}

static uint32_t win_event_now_ms(void) {
    LARGE_INTEGER freq, count;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) return 1u;
    if (!QueryPerformanceCounter(&count) || count.QuadPart < 0) return 1u;
    uint64_t c = (uint64_t)count.QuadPart;
    uint64_t f = (uint64_t)freq.QuadPart;
    uint32_t ms = (uint32_t)((c / f) * 1000ULL + ((c % f) * 1000ULL) / f);
    return ms ? ms : 1u;
}

static uint32_t current_mods(void) {
    uint32_t mods = 0u;
    if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) mods |= ASTRA_MOD_SHIFT;
    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) mods |= ASTRA_MOD_CTRL;
    if ((GetKeyState(VK_MENU) & 0x8000) != 0) mods |= ASTRA_MOD_ALT;
    return mods;
}

static bool send(astra_window *window, HWND handle, astra_event event) {
    if (event.kind != ASTRA_THEME_CHANGED && window->state && window->state->palette_retry_pending) {
        sync_window_palette(window, handle, true);
    }
    bool prev_damaged = window->event_damaged;
    window->event_damaged = false;
    bool handled = window->event && window->event(window, &event);
    bool damaged_here = window->event_damaged;
    window->event_damaged = prev_damaged;
    if (!window->state || window->state->close_pending) return handled;
    if (handled && !damaged_here) {
        window->pending_count = 0;
        window->pending_overflow = true;
        InvalidateRect(handle, NULL, FALSE);
    }
    return handled;
}

static LRESULT CALLBACK procedure(HWND handle, UINT message, WPARAM wide, LPARAM longer) {
    if (message == WM_NCCREATE) {
        astra_window *created = ((CREATESTRUCTW *)longer)->lpCreateParams;
        if (created && created->state) {
            created->state->native = handle;
        }
        SetWindowLongPtrW(handle, GWLP_USERDATA, (LONG_PTR)created);
    }
    astra_window *window = (astra_window *)GetWindowLongPtrW(handle, GWLP_USERDATA);
    if (!window) return DefWindowProcW(handle, message, wide, longer);

    astra_window_state *st = window->state;
    if (st) st->dispatch_depth++;

    LRESULT result = 0;
    bool use_default = false;
    astra_event event = {.x = GET_X_LPARAM(longer), .y = GET_Y_LPARAM(longer)};
    switch (message) {
    case WM_PAINT: paint(window, handle); break;
    case WM_ERASEBKGND: result = 1; break; /* every pixel is painted in WM_PAINT */
    case WM_MOVE:
        astra_win_popup_dismiss_for_owner(window);
        break;
    case WM_SIZE:
        astra_win_popup_dismiss_for_owner(window);
        window->pending_count = 0;
        window->pending_overflow = true;
        InvalidateRect(handle, NULL, FALSE);
        break;
    case WM_ACTIVATE:
        if (LOWORD(wide) == WA_INACTIVE) {
            HWND next_hwnd = (HWND)longer;
            if (!astra_win_popup_is_owned_hwnd(window, next_hwnd)) {
                astra_win_popup_dismiss_for_owner(window);
            }
        }
        use_default = true;
        break;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)longer;
        if (mmi && (window->min_width > 0 || window->min_height > 0)) {
            int dpi = (int)GetDpiForWindow(handle);
            if (dpi <= 0) dpi = 96;
            RECT outer = {0, 0, 0, 0}, inner = {0, 0, 0, 0};
            int fw = 0, fh = 0;
            if (GetWindowRect(handle, &outer) && GetClientRect(handle, &inner) &&
                (outer.right - outer.left) >= inner.right && (outer.bottom - outer.top) >= inner.bottom) {
                fw = (outer.right - outer.left) - inner.right;
                fh = (outer.bottom - outer.top) - inner.bottom;
            }
            if (window->min_width > 0) {
                mmi->ptMinTrackSize.x = (window->min_width * dpi + 48) / 96 + fw;
            }
            if (window->min_height > 0) {
                mmi->ptMinTrackSize.y = (window->min_height * dpi + 48) / 96 + fh;
            }
        }
        break;
    }
    case WM_NCHITTEST: {
        LRESULT hit = DefWindowProcW(handle, message, wide, longer);
        if (hit == HTCLIENT && window->title_bar_height > 0) {
            POINT pt = {GET_X_LPARAM(longer), GET_Y_LPARAM(longer)};
            ScreenToClient(handle, &pt);
            int dpi = (int)GetDpiForWindow(handle);
            if (dpi <= 0) dpi = 96;
            int strip_px = (window->title_bar_height * dpi + 48) / 96;
            if (pt.y >= 0 && pt.y < strip_px) {
                hit = HTCAPTION;
            }
        }
        result = hit;
        break;
    }
    case WM_CLOSE:
        astra_window_close(window);
        break;
    case WM_TIMER:
        KillTimer(handle, wide);
        if (window->frame_timer_active && !window->frame_timer_is_posted &&
            wide == (WPARAM)window->frame_token) {
            window->frame_timer_active = false;
            if (window->tick) window->tick(window);
        }
        break;
    case ASTRA_MSG_FRAME_WAKE:
        if (window->frame_timer_active && window->frame_timer_is_posted &&
            wide == (WPARAM)window->frame_token) {
            window->frame_timer_active = false;
            window->frame_timer_is_posted = false;
            if (window->tick) window->tick(window);
        }
        break;
    case WM_SETCURSOR:
        if (LOWORD(longer) == HTCLIENT) {
            HCURSOR active = (window->state && window->state->cursor)
                ? window->state->cursor
                : LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
            SetCursor(active);
            result = TRUE;
        } else {
            use_default = true;
        }
        break;
    case WM_MOUSEMOVE:
        event.kind = ASTRA_POINTER_MOVE;
        event.mods = current_mods();
        send(window, handle, event);
        break;
    case WM_LBUTTONDOWN:
        if (window->state) window->state->mouse_captured = true;
        SetCapture(handle);
        event.kind = ASTRA_POINTER_DOWN;
        event.mods = current_mods();
        event.timestamp_ms = win_event_now_ms();
        send(window, handle, event);
        break;
    case WM_LBUTTONUP:
        event.kind = ASTRA_POINTER_UP;
        event.mods = current_mods();
        event.timestamp_ms = win_event_now_ms();
        send(window, handle, event);
        if (window->state && !window->state->close_pending) {
            window->state->releasing_capture = true;
            window->state->mouse_captured = false;
            ReleaseCapture();
            if (window->state) window->state->releasing_capture = false;
        } else {
            ReleaseCapture();
        }
        break;
    case WM_CAPTURECHANGED:
        if (window->state && window->state->mouse_captured && !window->state->releasing_capture) {
            window->state->mouse_captured = false;
            send(window, handle, (astra_event){.kind = ASTRA_POINTER_CANCEL, .mods = current_mods()});
        }
        break;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
    case 0x0245: /* WM_POINTERUPDATE */
    case 0x0246: /* WM_POINTERDOWN */
    case 0x0247: /* WM_POINTERUP */
    case 0x024C: /* WM_POINTERCAPTURECHANGED */
    case 0x024E: /* WM_POINTERWHEEL */
    case 0x024F: /* WM_POINTERHWHEEL */ {
        astra_event pev;
        if (astra_win_pointer_decode_message(handle, message, (uintptr_t)wide, (intptr_t)longer, current_mods(), &pev)) {
            send(window, handle, pev);
        }
        result = 0;
        break;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        uint32_t mods = current_mods();
        if ((longer & (1L << 29)) != 0) mods |= ASTRA_MOD_ALT;
        bool handled = send(window, handle, (astra_event){.kind = ASTRA_KEY_DOWN, .key = (int)wide, .mods = mods});
        if (message == WM_SYSKEYDOWN && !handled) use_default = true;
        break;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP: {
        uint32_t mods = current_mods();
        if ((longer & (1L << 29)) != 0) mods |= ASTRA_MOD_ALT;
        bool handled = send(window, handle, (astra_event){.kind = ASTRA_KEY_UP, .key = (int)wide, .mods = mods});
        if (message == WM_SYSKEYUP && !handled) use_default = true;
        break;
    }
    case WM_CHAR:
    case WM_SYSCHAR: {
        uint32_t mods = current_mods();
        if (message == WM_SYSCHAR && (longer & (1L << 29)) != 0) mods |= ASTRA_MOD_ALT;
        uint32_t unit = (uint32_t)(wide & 0xFFFFu);
        uint16_t high = window->state ? window->state->pending_high_surrogate : 0u;
        if (unit >= 0xD800u && unit <= 0xDBFFu) {
            if (window->state) window->state->pending_high_surrogate = (uint16_t)unit;
            break;
        }
        if (unit >= 0xDC00u && unit <= 0xDFFFu) {
            if (window->state) window->state->pending_high_surrogate = 0u;
            if (high >= 0xD800u && high <= 0xDBFFu) {
                uint32_t cp = 0x10000u + (((uint32_t)(high - 0xD800u) << 10) | (uint32_t)(unit - 0xDC00u));
                bool handled = send(window, handle, (astra_event){.kind = ASTRA_TEXT_INPUT, .codepoint = cp, .mods = mods});
                if (message == WM_SYSCHAR && !handled) use_default = true;
            }
            break;
        }
        if (window->state) window->state->pending_high_surrogate = 0u;
        if (unit >= 0x20u && unit != 0x7Fu) {
            bool handled = send(window, handle, (astra_event){.kind = ASTRA_TEXT_INPUT, .codepoint = unit, .mods = mods});
            if (message == WM_SYSCHAR && !handled) use_default = true;
        } else if (message == WM_SYSCHAR) {
            use_default = true;
        }
        break;
    }
    case WM_UNICHAR: {
        if (wide == 0xFFFFu /* UNICODE_NOCHAR */) {
            result = TRUE;
            break;
        }
        if (window->state) window->state->pending_high_surrogate = 0u;
        uint32_t cp = (uint32_t)wide;
        if (cp >= 0x20u && cp != 0x7Fu && cp <= 0x10FFFFu && (cp < 0xD800u || cp > 0xDFFFu)) {
            send(window, handle, (astra_event){.kind = ASTRA_TEXT_INPUT, .codepoint = cp, .mods = current_mods()});
        }
        result = FALSE;
        break;
    }
    case WM_KILLFOCUS:
        if (window->state) window->state->pending_high_surrogate = 0u;
        break;
    case WM_DPICHANGED: {
        const RECT *best = (const RECT *)longer;
        if (best) {
            SetWindowPos(handle, NULL, best->left, best->top, best->right - best->left, best->bottom - best->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        int dpi = (int)LOWORD(wide);
        if (dpi <= 0) dpi = (int)GetDpiForWindow(handle);
        if (dpi <= 0) dpi = 96;
        window->pending_count = 0;
        window->pending_overflow = true;
        send(window, handle, (astra_event){.kind = ASTRA_DPI_CHANGED, .dpi = dpi, .scale = (float)dpi / 96.0f});
        if (window->state && !window->state->close_pending) {
            InvalidateRect(handle, NULL, FALSE);
        }
        break;
    }
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
    case 0x0320: /* WM_DWMCOLORIZATIONCOLORCHANGED */
        sync_window_palette(window, handle, true);
        break;
    case WM_DESTROY:
        if (window->state) {
            window->state->closing = true;
            window->state->pending_high_surrogate = 0u;
            window->state->close_pending = true;
        }
        astra_win_popup_dismiss_for_owner(window);
        if (window->state) {
            if (window->state->registered_open) {
                window->state->registered_open = false;
                if (g_open_windows > 0) g_open_windows--;
                if (g_open_windows == 0) {
                    g_ui_thread_id = 0u;
                    if (g_in_run_loop) PostQuitMessage(0);
                }
            }
        }
        break;
    case WM_NCDESTROY:
        if (window->state) {
            window->state->native = NULL;
            window->state->close_pending = true;
        }
        SetWindowLongPtrW(handle, GWLP_USERDATA, 0);
        use_default = true;
        break;
    default:
        use_default = true;
        break;
    }

    if (use_default) {
        result = DefWindowProcW(handle, message, wide, longer);
    }

    if (window->state) {
        if (window->state->dispatch_depth > 0) window->state->dispatch_depth--;
        if (window->state->dispatch_depth == 0 && window->state->close_pending) {
            finish_window_teardown(window);
        }
    }
    return result;
}

/* Grows the window until its client area is the asked size at its own DPI. */
static void fit(HWND handle, int width, int height) {
    RECT outer, inner;
    int dpi = (int)GetDpiForWindow(handle);
    GetWindowRect(handle, &outer);
    GetClientRect(handle, &inner);
    SetWindowPos(handle, NULL, 0, 0, width * dpi / 96 + (outer.right - outer.left) - inner.right,
                 height * dpi / 96 + (outer.bottom - outer.top) - inner.bottom, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

typedef HRESULT (WINAPI *dwm_set_attr_fn)(HWND, DWORD, LPCVOID, DWORD);
typedef struct dwm_margins { int left, right, top, bottom; } dwm_margins; /* MARGINS */
typedef HRESULT (WINAPI *dwm_extend_fn)(HWND, const dwm_margins *);

static bool apply_native_backdrop(HWND handle, astra_backdrop_kind backdrop) {
    /* Resolve the two DWM calls once (one cached module reference, nothing in the import table). */
    static bool probed = false;
    static dwm_set_attr_fn set_attr = NULL;
    static dwm_extend_fn extend = NULL;
    if (!probed) {
        probed = true;
        HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        if (dwm) {
            set_attr = (dwm_set_attr_fn)(void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
            extend = (dwm_extend_fn)(void *)GetProcAddress(dwm, "DwmExtendFrameIntoClientArea");
        }
    }
    if (!set_attr || !extend) return false;
    DWORD val = 1u; /* DWMSBT_NONE */
    if (backdrop == ASTRA_BACKDROP_MICA) val = 2u;          /* DWMSBT_MAINWINDOW */
    else if (backdrop == ASTRA_BACKDROP_ACRYLIC) val = 3u;  /* DWMSBT_TRANSIENTWINDOW */
    else if (backdrop == ASTRA_BACKDROP_MICA_ALT) val = 4u; /* DWMSBT_TABBEDWINDOW */
    HRESULT hr = set_attr(handle, 38u /* DWMWA_SYSTEMBACKDROP_TYPE */, &val, sizeof(val));
    if (!SUCCEEDED(hr)) return false;
    /* The backdrop shows through the client only where the frame reaches it: the whole client while one is set
       (the canvas then carries premultiplied alpha), none once cleared. */
    dwm_margins margins = backdrop == ASTRA_BACKDROP_NONE ? (dwm_margins){0, 0, 0, 0} : (dwm_margins){-1, -1, -1, -1};
    if (!SUCCEEDED(extend(handle, &margins))) {
        DWORD none = 1u;
        (void)set_attr(handle, 38u, &none, sizeof(none));
        return false;
    }
    return true;
}

bool astra_window_set_backdrop(astra_window *window, astra_backdrop_kind backdrop) {
    if (!window) return false;
    if (backdrop != ASTRA_BACKDROP_NONE && backdrop != ASTRA_BACKDROP_MICA &&
        backdrop != ASTRA_BACKDROP_MICA_ALT && backdrop != ASTRA_BACKDROP_ACRYLIC) {
        return false;
    }
    if (!window->state || !window->state->native) {
        window->backdrop = backdrop;
        window->backdrop_active = false;
        window->applied_backdrop = ASTRA_BACKDROP_NONE;
        return true;
    }
    HWND handle = window->state->native;
    if (!apply_native_backdrop(handle, backdrop)) {
        return false;
    }
    window->backdrop = backdrop;
    window->applied_backdrop = backdrop;
    window->backdrop_active = (backdrop != ASTRA_BACKDROP_NONE);
    window->pending_count = 0;
    window->pending_overflow = true;
    InvalidateRect(handle, NULL, FALSE);
    return true;
}

bool astra_window_open(astra_window *window, bool activate) {
    if (!window) return false;
    window->last_error = ASTRA_WINDOW_OK;
    if (g_open_windows > 0 && GetCurrentThreadId() != g_ui_thread_id) {
        window->last_error = ASTRA_WINDOW_ERR_LOOP_ACTIVE;
        return false;
    }
    if (window->state) {
        window->last_error = ASTRA_WINDOW_ERR_ALREADY_OPEN;
        return false;
    }
    if (window->width < 1 || window->height < 1 || window->width > 32767 || window->height > 32767) {
        window->last_error = ASTRA_WINDOW_ERR_INVALID_SIZE;
        return false;
    }
    if (!window->paint) {
        window->last_error = ASTRA_WINDOW_ERR_MISSING_PAINT;
        return false;
    }
    window->painted = window->failed = false;
    window->pending_count = 0;
    window->pending_overflow = false;
    window->frame_timer_active = false;
    window->frame_timer_is_posted = false;
    window->frame_token = 0u;
    window->applied_backdrop = ASTRA_BACKDROP_NONE;
    window->backdrop_active = false;
    HINSTANCE self = GetModuleHandleW(NULL);
    WNDCLASSEXW type = {.cbSize = sizeof type, .lpfnWndProc = procedure, .hInstance = self,
                        .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW), .lpszClassName = ASTRA_CLASS};
    if (!RegisterClassExW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        window->last_error = ASTRA_WINDOW_ERR_CLASS_REGISTER;
        return false;
    }
    HANDLE heap = GetProcessHeap();
    if (!heap) {
        window->last_error = ASTRA_WINDOW_ERR_OUT_OF_MEMORY;
        return false;
    }
    astra_window_state *st = (astra_window_state *)HeapAlloc(heap, HEAP_ZERO_MEMORY, sizeof(*st));
    if (!st) {
        window->last_error = ASTRA_WINDOW_ERR_OUT_OF_MEMORY;
        return false;
    }
    st->cursor = astra_win_cursor_for_kind(window->cursor_kind);
    window->state = st;
    HWND handle = NULL;
    if (g_fail_next_create > 0) {
        g_fail_next_create--;
    } else {
        handle = CreateWindowExW(0, ASTRA_CLASS, window->title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                 window->width, window->height, NULL, NULL, self, window);
    }
    if (!handle) {
        HeapFree(heap, 0, window->state);
        window->state = NULL;
        window->last_error = ASTRA_WINDOW_ERR_CREATE_FAILED;
        return false;
    }
    st->native = handle;
    st->registered_open = true;
    if (g_open_windows == 0) g_ui_thread_id = GetCurrentThreadId();
    g_open_windows++;
    if (window->backdrop != ASTRA_BACKDROP_NONE) {
        (void)astra_window_set_backdrop(window, window->backdrop);
    }
    sync_window_palette(window, handle, false);
    fit(handle, window->width, window->height);
    ShowWindow(handle, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
    return true;
}

bool astra_window_close(astra_window *window) {
    if (!window) return false;
    if (!window->failed) window->last_error = ASTRA_WINDOW_OK;
    if (!window->state || window->state->closing) {
        if (!window->failed) window->last_error = ASTRA_WINDOW_ERR_NOT_OPEN;
        return false;
    }
    window->state->closing = true;
    window->state->dispatch_depth++;
    astra_win_popup_dismiss_for_owner(window);
    window->state->dispatch_depth--;
    if (window->state->dispatch_depth > 0) {
        window->state->close_pending = true;
        return true;
    }
    finish_window_teardown(window);
    return true;
}

bool astra_window_run_loop(void) {
    if (g_in_run_loop || g_open_windows <= 0 || GetCurrentThreadId() != g_ui_thread_id) return false;
    g_in_run_loop = true;
    MSG message;
    BOOL got = 1;
    bool external_error_quit = false;
    while (g_open_windows > 0 && (got = GetMessageW(&message, NULL, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (got == 0 && message.message == WM_QUIT && message.wParam != 0) {
        external_error_quit = true;
    }
    g_in_run_loop = false;
    while (g_open_windows == 0 && PeekMessageW(&message, NULL, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
    return got >= 0 && !external_error_quit;
}

bool astra_window_run(astra_window *window, bool one_frame) {
    if (!window) return false;
    if (g_in_run_loop) {
        window->last_error = ASTRA_WINDOW_ERR_LOOP_ACTIVE;
        return false;
    }
    if (!astra_window_open(window, !one_frame)) return false;

    bool prev_loop = g_in_run_loop;
    g_in_run_loop = true;
    MSG message;
    BOOL got = 1;
    while (window->state && !(one_frame && window->painted) && !window->failed &&
           (got = GetMessageW(&message, NULL, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    g_in_run_loop = prev_loop;
    if (window->state) {
        astra_window_close(window);
    }
    if (g_open_windows == 0) {
        while (PeekMessageW(&message, NULL, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
    }
    return got >= 0 && window->painted && !window->failed;
}

bool astra_window_set_min_size(astra_window *window, int min_width_dip, int min_height_dip) {
    if (!window) return false;
    if (min_width_dip < 0 || min_height_dip < 0 || min_width_dip > 32767 || min_height_dip > 32767) {
        window->last_error = ASTRA_WINDOW_ERR_INVALID_SIZE;
        return false;
    }
    window->min_width = min_width_dip;
    window->min_height = min_height_dip;
    window->last_error = ASTRA_WINDOW_OK;
    if (window->state && window->state->native && (min_width_dip > 0 || min_height_dip > 0)) {
        HWND handle = window->state->native;
        int dpi = (int)GetDpiForWindow(handle);
        if (dpi <= 0) dpi = 96;
        RECT outer, inner;
        if (GetWindowRect(handle, &outer) && GetClientRect(handle, &inner)) {
            int cw = inner.right - inner.left;
            int ch = inner.bottom - inner.top;
            int mw = min_width_dip > 0 ? (min_width_dip * dpi + 48) / 96 : 0;
            int mh = min_height_dip > 0 ? (min_height_dip * dpi + 48) / 96 : 0;
            if ((mw > 0 && cw < mw) || (mh > 0 && ch < mh)) {
                int fw = (outer.right - outer.left) - cw;
                int fh = (outer.bottom - outer.top) - ch;
                int nw = (mw > cw ? mw : cw) + fw;
                int nh = (mh > ch ? mh : ch) + fh;
                SetWindowPos(handle, NULL, 0, 0, nw, nh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
    }
    return true;
}

bool astra_window_set_state(astra_window *window, astra_window_state_kind state) {
    if (!window) return false;
    if (!window->state || !window->state->native) {
        window->last_error = ASTRA_WINDOW_ERR_NOT_OPEN;
        return false;
    }
    int cmd = SW_SHOWNORMAL;
    if (state == ASTRA_WINDOW_MINIMIZED) cmd = SW_MINIMIZE;
    else if (state == ASTRA_WINDOW_MAXIMIZED) cmd = SW_MAXIMIZE;
    else if (state != ASTRA_WINDOW_NORMAL) {
        window->last_error = ASTRA_WINDOW_ERR_INVALID_SIZE;
        return false;
    }
    ShowWindow(window->state->native, cmd);
    window->last_error = ASTRA_WINDOW_OK;
    return true;
}

astra_window_state_kind astra_window_get_state(const astra_window *window) {
    if (!window || !window->state || !window->state->native) return ASTRA_WINDOW_NORMAL;
    LONG_PTR style = GetWindowLongPtrW(window->state->native, GWL_STYLE);
    if ((style & WS_MINIMIZE) != 0) return ASTRA_WINDOW_MINIMIZED;
    if ((style & WS_MAXIMIZE) != 0) return ASTRA_WINDOW_MAXIMIZED;
    return ASTRA_WINDOW_NORMAL;
}

bool astra_window_set_title_bar_height(astra_window *window, int height_dip) {
    if (!window) return false;
    if (height_dip < 0 || height_dip > 32767) {
        window->last_error = ASTRA_WINDOW_ERR_INVALID_SIZE;
        return false;
    }
    window->title_bar_height = height_dip;
    window->last_error = ASTRA_WINDOW_OK;
    return true;
}

bool astra_window_set_icon_rgba(astra_window *window, const uint32_t *argb_pixels, int width, int height) {
    if (!window) return false;
    if (!window->state || !window->state->native) {
        window->last_error = ASTRA_WINDOW_ERR_NOT_OPEN;
        return false;
    }
    HWND handle = window->state->native;
    if (!argb_pixels && width == 0 && height == 0) {
        SendMessageW(handle, WM_SETICON, ICON_SMALL, 0);
        SendMessageW(handle, WM_SETICON, ICON_BIG, 0);
        if (window->state->icon) {
            DestroyIcon(window->state->icon);
            window->state->icon = NULL;
        }
        window->last_error = ASTRA_WINDOW_OK;
        return true;
    }
    if (!argb_pixels || width < 1 || width > 256 || height < 1 || height > 256) {
        window->last_error = ASTRA_WINDOW_ERR_INVALID_SIZE;
        return false;
    }
    size_t mask_stride = (size_t)(((width + 15) / 16) * 2);
    size_t mask_bytes = mask_stride * (size_t)height;
    HANDLE heap = GetProcessHeap();
    void *mask_bits = heap ? HeapAlloc(heap, HEAP_ZERO_MEMORY, mask_bytes) : NULL;
    if (!mask_bits) {
        window->last_error = ASTRA_WINDOW_ERR_OUT_OF_MEMORY;
        return false;
    }
    HBITMAP color_bmp = CreateBitmap(width, height, 1, 32, argb_pixels);
    HBITMAP mask_bmp = CreateBitmap(width, height, 1, 1, mask_bits);
    HeapFree(heap, 0, mask_bits);
    if (!color_bmp || !mask_bmp) {
        if (color_bmp) DeleteObject(color_bmp);
        if (mask_bmp) DeleteObject(mask_bmp);
        window->last_error = ASTRA_WINDOW_ERR_CREATE_FAILED;
        return false;
    }
    ICONINFO ii = {.fIcon = TRUE, .xHotspot = 0, .yHotspot = 0, .hbmMask = mask_bmp, .hbmColor = color_bmp};
    HICON new_icon = CreateIconIndirect(&ii);
    DeleteObject(color_bmp);
    DeleteObject(mask_bmp);
    if (!new_icon) {
        window->last_error = ASTRA_WINDOW_ERR_CREATE_FAILED;
        return false;
    }
    SendMessageW(handle, WM_SETICON, ICON_SMALL, (LPARAM)new_icon);
    SendMessageW(handle, WM_SETICON, ICON_BIG, (LPARAM)new_icon);
    if (window->state->icon) {
        DestroyIcon(window->state->icon);
    }
    window->state->icon = new_icon;
    window->last_error = ASTRA_WINDOW_OK;
    return true;
}

bool astra_window_invalidate(astra_window *window, int left, int top, int right, int bottom) {
    if (!window || !window->state || !window->state->native || left >= right || top >= bottom) return false;
    RECT r = {left, top, right, bottom};
    if (!InvalidateRect(window->state->native, &r, FALSE)) return false;
    if (!window->pending_overflow) {
        if (window->pending_count < ASTRA_WINDOW_MAX_DIRTY_RECTS) {
            window->pending_rects[window->pending_count++] = (astra_dirty_rect){left, top, right, bottom};
        } else {
            window->pending_overflow = true;
        }
    }
    window->event_damaged = true;
    return true;
}

bool astra_window_invalidate_rects(astra_window *window, const astra_dirty_rect *rects, int count) {
    if (!window || !window->state || !window->state->native || !rects || count <= 0) return false;
    bool any = false;
    for (int i = 0; i < count; i++) {
        if (astra_window_invalidate(window, rects[i].left, rects[i].top, rects[i].right, rects[i].bottom)) {
            any = true;
        }
    }
    return any;
}

static uint32_t next_frame_token(astra_window *window) {
    window->frame_token++;
    if (window->frame_token == 0u) window->frame_token = 1u;
    return window->frame_token;
}

bool astra_window_request_frame(astra_window *window, uint32_t delay_ms) {
    if (!window || !window->state || !window->state->native) return false;
    if (window->frame_timer_active && !window->frame_timer_is_posted) {
        KillTimer(window->state->native, (UINT_PTR)window->frame_token);
    }
    uint32_t tok = next_frame_token(window);
    if (delay_ms == 0u) {
        if (!PostMessageW(window->state->native, ASTRA_MSG_FRAME_WAKE, (WPARAM)tok, 0)) {
            window->frame_timer_active = false;
            window->frame_timer_is_posted = false;
            return false;
        }
        window->frame_timer_active = true;
        window->frame_timer_is_posted = true;
        return true;
    }
    if (!SetTimer(window->state->native, (UINT_PTR)tok, (UINT)delay_ms, NULL)) {
        window->frame_timer_active = false;
        window->frame_timer_is_posted = false;
        return false;
    }
    window->frame_timer_active = true;
    window->frame_timer_is_posted = false;
    return true;
}

bool astra_window_cancel_frame(astra_window *window) {
    if (!window || !window->state || !window->state->native) return false;
    if (window->frame_timer_active && !window->frame_timer_is_posted) {
        KillTimer(window->state->native, (UINT_PTR)window->frame_token);
    }
    next_frame_token(window);
    window->frame_timer_active = false;
    window->frame_timer_is_posted = false;
    return true;
}
