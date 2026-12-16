#include <astra-os/pointer.h>
#include <astra-os/window.h>
#include "window_state.h"
#include "../ui/popup.h"
#include <windows.h>
#include <windowsx.h>

#define ASTRA_POPUP_CLASS L"AstraSDK.Popup"
#define ASTRA_MAX_POPUPS 64

typedef struct astra_popup_slot {
    bool in_use;
    bool close_pending;
    bool mouse_captured;
    bool releasing_capture;
    uint32_t generation;
    int dispatch_depth;
    astra_window *owner;
    HWND native;
    astra_popup_bounds bounds;
    void *user;
    void (*paint)(astra_popup_handle handle, void *user, astra_canvas *canvas);
    bool (*event)(astra_popup_handle handle, void *user, const astra_event *event);
    void (*on_dismiss)(astra_popup_handle handle, void *user);
    uint32_t *buffer;
    size_t capacity;
    int last_dpi;
} astra_popup_slot;

static astra_popup_slot g_popups[ASTRA_MAX_POPUPS];

static astra_popup_handle make_handle(int idx, uint32_t gen) {
    return (((uint64_t)gen) << 16) | (uint64_t)(idx + 1);
}

static astra_popup_slot *resolve_handle(astra_popup_handle handle, int *out_idx) {
    if (handle == 0u) return NULL;
    int idx = (int)(handle & 0xFFFFu) - 1;
    uint32_t gen = (uint32_t)(handle >> 16);
    if (idx < 0 || idx >= ASTRA_MAX_POPUPS || gen == 0u) return NULL;
    astra_popup_slot *slot = &g_popups[idx];
    if (!slot->in_use || slot->generation != gen) return NULL;
    if (out_idx) *out_idx = idx;
    return slot;
}

static uint32_t popup_mods(void) {
    uint32_t mods = 0u;
    if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) mods |= ASTRA_MOD_SHIFT;
    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) mods |= ASTRA_MOD_CTRL;
    if ((GetKeyState(VK_MENU) & 0x8000) != 0) mods |= ASTRA_MOD_ALT;
    return mods;
}

static void finish_popup_teardown(astra_popup_slot *slot) {
    if (!slot) return;
    HWND native = slot->native;
    if (native) {
        slot->native = NULL;
        SetWindowLongPtrW(native, GWLP_USERDATA, 0);
        DestroyWindow(native);
    }
    if (slot->buffer) {
        VirtualFree(slot->buffer, 0, MEM_RELEASE);
        slot->buffer = NULL;
    }
    slot->capacity = 0;
    slot->last_dpi = 0;
    slot->mouse_captured = false;
    slot->releasing_capture = false;
    slot->owner = NULL;
    slot->user = NULL;
    slot->paint = NULL;
    slot->event = NULL;
    slot->on_dismiss = NULL;
    slot->close_pending = false;
    slot->in_use = false;
}

static bool close_popup_slot(astra_popup_slot *slot, int idx) {
    if (!slot || !slot->in_use) return false;
    astra_popup_handle handle = make_handle(idx, slot->generation);
    void (*dismiss_cb)(astra_popup_handle, void *) = slot->on_dismiss;
    void *user = slot->user;

    /* Invalidate handle before firing on_dismiss so stale move/close cannot match. */
    slot->generation++;
    if (slot->generation == 0u) slot->generation = 1u;
    slot->in_use = false;
    slot->on_dismiss = NULL;

    if (slot->dispatch_depth > 0) {
        slot->close_pending = true;
    } else {
        finish_popup_teardown(slot);
    }

    if (dismiss_cb) {
        dismiss_cb(handle, user);
    }
    return true;
}

static void popup_paint(astra_popup_slot *slot, int idx, HWND handle) {
    PAINTSTRUCT ps;
    RECT area;
    HDC screen = BeginPaint(handle, &ps);
    if (!screen) return;
    GetClientRect(handle, &area);
    int w = area.right - area.left;
    int h = area.bottom - area.top;
    int dpi = (int)GetDpiForWindow(handle);
    if (dpi <= 0) dpi = 96;
    float scale = (float)dpi / 96.0f;
    if (w > 0 && h > 0 && slot->paint) {
        size_t need = (size_t)w * (size_t)h * sizeof(uint32_t);
        if (need > slot->capacity) {
            if (slot->buffer) VirtualFree(slot->buffer, 0, MEM_RELEASE);
            slot->buffer = (uint32_t *)VirtualAlloc(NULL, need, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            slot->capacity = slot->buffer ? need : 0;
        }
        if (slot->buffer) {
            astra_dirty_rect full = {0, 0, w, h};
            astra_canvas canvas = {
                .pixels = slot->buffer,
                .width = w,
                .height = h,
                .scale = scale,
                .dirty = full,
                .dirty_rects = &full,
                .dirty_count = 1,
                .full_redraw = true,
            };
            slot->paint(make_handle(idx, slot->generation), slot->user, &canvas);
            if (!slot->close_pending && slot->buffer) {
                BITMAPINFO bmi = {.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = w,
                                                .biHeight = -h, .biPlanes = 1, .biBitCount = 32,
                                                .biCompression = BI_RGB}};
                SetDIBitsToDevice(screen, 0, 0, (DWORD)w, (DWORD)h, 0, 0, 0, (UINT)h,
                                  slot->buffer, &bmi, DIB_RGB_COLORS);
                slot->last_dpi = dpi;
            }
        }
    }
    EndPaint(handle, &ps);
}

static LRESULT CALLBACK popup_proc(HWND handle, UINT message, WPARAM wide, LPARAM longer) {
    if (message == WM_NCCREATE) {
        astra_popup_slot *created = (astra_popup_slot *)((CREATESTRUCTW *)longer)->lpCreateParams;
        SetWindowLongPtrW(handle, GWLP_USERDATA, (LONG_PTR)created);
        return TRUE;
    }
    if (message == WM_MOUSEACTIVATE) {
        /* Never steal activation or keyboard focus from the owner window on click. */
        return MA_NOACTIVATE;
    }
    astra_popup_slot *slot = (astra_popup_slot *)GetWindowLongPtrW(handle, GWLP_USERDATA);
    if (!slot) return DefWindowProcW(handle, message, wide, longer);
    int idx = (int)(slot - g_popups);
    if (idx < 0 || idx >= ASTRA_MAX_POPUPS) return DefWindowProcW(handle, message, wide, longer);

    slot->dispatch_depth++;
    LRESULT res = 0;
    bool use_default = false;
    astra_event ev = {.x = GET_X_LPARAM(longer), .y = GET_Y_LPARAM(longer)};

    switch (message) {
    case WM_PAINT:
        popup_paint(slot, idx, handle);
        break;
    case WM_ERASEBKGND:
        res = 1;
        break;
    case WM_MOUSEMOVE:
        if (slot->in_use && slot->event) {
            ev.kind = ASTRA_POINTER_MOVE;
            ev.mods = popup_mods();
            if (slot->event(make_handle(idx, slot->generation), slot->user, &ev) && !slot->close_pending) {
                InvalidateRect(handle, NULL, FALSE);
            }
        }
        break;
    case WM_LBUTTONDOWN:
        if (slot->in_use) {
            slot->mouse_captured = true;
            SetCapture(handle);
            if (slot->event) {
                ev.kind = ASTRA_POINTER_DOWN;
                ev.mods = popup_mods();
                if (slot->event(make_handle(idx, slot->generation), slot->user, &ev) && !slot->close_pending) {
                    InvalidateRect(handle, NULL, FALSE);
                }
            }
        }
        break;
    case WM_LBUTTONUP:
        if (slot->in_use && slot->event) {
            ev.kind = ASTRA_POINTER_UP;
            ev.mods = popup_mods();
            if (slot->event(make_handle(idx, slot->generation), slot->user, &ev) && !slot->close_pending) {
                InvalidateRect(handle, NULL, FALSE);
            }
        }
        if (slot->mouse_captured) {
            slot->releasing_capture = true;
            slot->mouse_captured = false;
            ReleaseCapture();
            slot->releasing_capture = false;
        }
        break;
    case WM_CAPTURECHANGED:
        if (slot->mouse_captured && !slot->releasing_capture) {
            slot->mouse_captured = false;
            if (slot->in_use && slot->event) {
                astra_event cev = { .kind = ASTRA_POINTER_CANCEL, .mods = popup_mods() };
                if (slot->event(make_handle(idx, slot->generation), slot->user, &cev) && !slot->close_pending) {
                    InvalidateRect(handle, NULL, FALSE);
                }
            }
        }
        break;
    case WM_CLOSE:
        if (slot->in_use) {
            close_popup_slot(slot, idx);
        }
        break;
    case WM_DESTROY:
        if (slot->in_use) {
            close_popup_slot(slot, idx);
        }
        break;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
    case 0x0245: /* WM_POINTERUPDATE */
    case 0x0246: /* WM_POINTERDOWN */
    case 0x0247: /* WM_POINTERUP */
    case 0x024C: /* WM_POINTERCAPTURECHANGED */
    case 0x024E: /* WM_POINTERWHEEL */
    case 0x024F: /* WM_POINTERHWHEEL */
        if (slot->in_use && slot->event) {
            astra_event pev;
            if (astra_win_pointer_decode_message(handle, message, (uintptr_t)wide, (intptr_t)longer, popup_mods(), &pev)) {
                if (slot->event(make_handle(idx, slot->generation), slot->user, &pev) && !slot->close_pending) {
                    InvalidateRect(handle, NULL, FALSE);
                }
            }
        }
        res = 0;
        break;
    case WM_NCDESTROY:
        slot->native = NULL;
        SetWindowLongPtrW(handle, GWLP_USERDATA, 0);
        use_default = true;
        break;
    default:
        use_default = true;
        break;
    }

    if (use_default) {
        res = DefWindowProcW(handle, message, wide, longer);
    }

    if (slot->dispatch_depth > 0) slot->dispatch_depth--;
    if (slot->dispatch_depth == 0 && slot->close_pending) {
        finish_popup_teardown(slot);
    }
    return res;
}

static int32_t scale_signed_dip(int32_t dip, int32_t dpi) {
    if (dpi <= 0) dpi = 96;
    int64_t num = (int64_t)dip * (int64_t)dpi;
    return (int32_t)((num >= 0 ? (num + 48) : (num - 48)) / 96);
}

static astra_popup_rect resolve_anchor_screen(astra_window *owner, astra_popup_bounds anchor, bool is_client_dip) {
    if (!is_client_dip || !owner || !owner->state || !owner->state->native) {
        return (astra_popup_rect){anchor.left, anchor.top, anchor.right, anchor.bottom};
    }
    HWND owner_hwnd = owner->state->native;
    int dpi = (int)GetDpiForWindow(owner_hwnd);
    if (dpi <= 0) dpi = 96;
    POINT tl = {scale_signed_dip(anchor.left, dpi), scale_signed_dip(anchor.top, dpi)};
    POINT br = {scale_signed_dip(anchor.right, dpi), scale_signed_dip(anchor.bottom, dpi)};
    ClientToScreen(owner_hwnd, &tl);
    ClientToScreen(owner_hwnd, &br);
    return (astra_popup_rect){(int32_t)tl.x, (int32_t)tl.y, (int32_t)br.x, (int32_t)br.y};
}

typedef struct popup_enum_ctx {
    const astra_win_popup_monitor_ops *ops;
    HMONITOR *hmons;
    astra_popup_monitor *pmons;
    int32_t count;
    int32_t cap;
    bool failed;
} popup_enum_ctx;

static BOOL real_enum_monitors(void *user, MONITORENUMPROC proc, LPARAM data) {
    (void)user;
    return EnumDisplayMonitors(NULL, NULL, proc, data);
}

static BOOL real_get_monitor_info(void *user, HMONITOR mon, LPMONITORINFO info) {
    (void)user;
    return GetMonitorInfoW(mon, info);
}

static BOOL CALLBACK popup_enum_monitors_proc(HMONITOR mon, HDC dc, LPRECT rect, LPARAM data) {
    (void)dc;
    (void)rect;
    popup_enum_ctx *ctx = (popup_enum_ctx *)data;
    if (!ctx || !ctx->ops || !ctx->ops->get_monitor_info) return FALSE;
    MONITORINFO mi = {.cbSize = sizeof(mi)};
    if (!ctx->ops->get_monitor_info(ctx->ops->user, mon, &mi)) {
        ctx->failed = true;
        return FALSE;
    }
    if (ctx->count >= ctx->cap) {
        if (ctx->cap > INT32_MAX / 2) {
            ctx->failed = true;
            return FALSE;
        }
        int32_t new_cap = ctx->cap > 0 ? ctx->cap * 2 : 16;
        size_t h_bytes = (size_t)new_cap * sizeof(HMONITOR);
        size_t p_bytes = (size_t)new_cap * sizeof(astra_popup_monitor);
        if (h_bytes / sizeof(HMONITOR) != (size_t)new_cap ||
            p_bytes / sizeof(astra_popup_monitor) != (size_t)new_cap) {
            ctx->failed = true;
            return FALSE;
        }
        HANDLE heap = GetProcessHeap();
        if (!heap) {
            ctx->failed = true;
            return FALSE;
        }
        HMONITOR *new_hmons = ctx->hmons
            ? (HMONITOR *)HeapReAlloc(heap, 0, ctx->hmons, h_bytes)
            : (HMONITOR *)HeapAlloc(heap, 0, h_bytes);
        if (!new_hmons) {
            ctx->failed = true;
            return FALSE;
        }
        ctx->hmons = new_hmons;
        astra_popup_monitor *new_pmons = ctx->pmons
            ? (astra_popup_monitor *)HeapReAlloc(heap, 0, ctx->pmons, p_bytes)
            : (astra_popup_monitor *)HeapAlloc(heap, 0, p_bytes);
        if (!new_pmons) {
            ctx->failed = true;
            return FALSE;
        }
        ctx->pmons = new_pmons;
        ctx->cap = new_cap;
    }
    ctx->hmons[ctx->count] = mon;
    ctx->pmons[ctx->count].work_area = (astra_popup_rect){
        mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom
    };
    ctx->pmons[ctx->count].dpi = 96;
    ctx->count++;
    return TRUE;
}

bool astra_win_popup_select_native_monitor(const astra_win_popup_monitor_ops *ops,
                                        int32_t anchor_left, int32_t anchor_top,
                                        int32_t anchor_right, int32_t anchor_bottom,
                                        HMONITOR *out_mon, RECT *out_work) {
    if (!out_mon || !out_work) return false;
    astra_win_popup_monitor_ops real_ops = {
        .enum_monitors = real_enum_monitors,
        .get_monitor_info = real_get_monitor_info,
        .user = NULL,
    };
    const astra_win_popup_monitor_ops *use_ops = ops ? ops : &real_ops;
    if (!use_ops->enum_monitors || !use_ops->get_monitor_info) return false;

    popup_enum_ctx ectx = { .ops = use_ops };
    BOOL enum_ok = use_ops->enum_monitors(use_ops->user, popup_enum_monitors_proc, (LPARAM)&ectx);
    bool ok = false;
    if (enum_ok && !ectx.failed && ectx.count > 0) {
        astra_popup_rect anchor = { anchor_left, anchor_top, anchor_right, anchor_bottom };
        int32_t chosen = astra_popup_select_monitor(anchor, ectx.pmons, ectx.count);
        if (chosen >= 0 && chosen < ectx.count) {
            *out_mon = ectx.hmons[chosen];
            out_work->left = ectx.pmons[chosen].work_area.left;
            out_work->top = ectx.pmons[chosen].work_area.top;
            out_work->right = ectx.pmons[chosen].work_area.right;
            out_work->bottom = ectx.pmons[chosen].work_area.bottom;
            ok = true;
        }
    }
    HANDLE heap = GetProcessHeap();
    if (heap) {
        if (ectx.hmons) HeapFree(heap, 0, ectx.hmons);
        if (ectx.pmons) HeapFree(heap, 0, ectx.pmons);
    }
    return ok;
}

static BOOL real_get_window_rect(void *user, HWND hwnd, LPRECT rect) {
    (void)user;
    return GetWindowRect(hwnd, rect);
}

static HMONITOR real_monitor_from_window(void *user, HWND hwnd, DWORD flags) {
    (void)user;
    return MonitorFromWindow(hwnd, flags);
}

static UINT real_get_dpi_for_window(void *user, HWND hwnd) {
    (void)user;
    return GetDpiForWindow(hwnd);
}

static BOOL real_set_window_pos(void *user, HWND hwnd, HWND insert_after, int x, int y, int cx, int cy, UINT flags) {
    (void)user;
    return SetWindowPos(hwnd, insert_after, x, y, cx, cy, flags);
}

bool astra_win_popup_place_with_ops(const astra_win_popup_place_ops *ops,
                                 HWND popup_hwnd, HWND owner_hwnd,
                                 int32_t anchor_left, int32_t anchor_top,
                                 int32_t anchor_right, int32_t anchor_bottom,
                                 int width_dip, int height_dip, astra_popup_edge placement,
                                 bool initial_hidden, astra_popup_bounds *out_bounds, bool *out_needs_repaint) {
    astra_win_popup_place_ops real_ops = {
        .monitor = { .enum_monitors = real_enum_monitors, .get_monitor_info = real_get_monitor_info, .user = NULL },
        .get_window_rect = real_get_window_rect,
        .monitor_from_window = real_monitor_from_window,
        .get_dpi_for_window = real_get_dpi_for_window,
        .set_window_pos = real_set_window_pos,
        .user = NULL,
    };
    const astra_win_popup_place_ops *use = ops ? ops : &real_ops;
    const astra_win_popup_monitor_ops *mon_ops = ops ? &ops->monitor : NULL;

    /* Enumerate every display monitor's work area on the desktop so native selection runs
       astra_popup_select_monitor on the complete set of work areas (no fixed cap, no silent partial prefix). */
    HMONITOR mon = NULL;
    RECT work_rc = {0};
    if (!astra_win_popup_select_native_monitor(mon_ops, anchor_left, anchor_top, anchor_right, anchor_bottom,
                                            &mon, &work_rc)) {
        return false;
    }
    astra_popup_rect screen_anchor = { anchor_left, anchor_top, anchor_right, anchor_bottom };
    astra_popup_rect work = { work_rc.left, work_rc.top, work_rc.right, work_rc.bottom };

    RECT prev_rect = {0};
    bool have_prev = (!initial_hidden && use->get_window_rect(use->user, popup_hwnd, &prev_rect));
    HMONITOR cur_mon = initial_hidden ? NULL : use->monitor_from_window(use->user, popup_hwnd, MONITOR_DEFAULTTONEAREST);
    int prev_dpi = initial_hidden ? 0 : (int)use->get_dpi_for_window(use->user, popup_hwnd);
    bool moved_for_dpi = false;

    /* Move a 1x1 probe wholly inside the destination work area so an existing wide pop-up cannot
       straddle back onto its previous display and retain the old monitor's DPI. */
    if (initial_hidden || cur_mon != mon) {
        if (!use->set_window_pos(use->user, popup_hwnd, NULL, work.left, work.top, 1, 1,
                                 SWP_NOACTIVATE | SWP_NOZORDER)) {
            return false;
        }
        moved_for_dpi = true;
    }
    int dpi = (int)use->get_dpi_for_window(use->user, popup_hwnd);
    if (dpi <= 0 && owner_hwnd) dpi = (int)use->get_dpi_for_window(use->user, owner_hwnd);
    if (dpi <= 0) dpi = 96;

    astra_popup_monitor chosen_mon = { .work_area = work, .dpi = dpi };
    astra_popup_rect placed = {0, 0, 0, 0};
    if (!astra_popup_place(screen_anchor, width_dip, height_dip, (astra_popup_placement)placement,
                        &chosen_mon, 1, &placed, NULL)) {
        if (moved_for_dpi && have_prev) {
            use->set_window_pos(use->user, popup_hwnd, NULL, prev_rect.left, prev_rect.top,
                                prev_rect.right - prev_rect.left, prev_rect.bottom - prev_rect.top,
                                SWP_NOACTIVATE | SWP_NOZORDER);
        }
        return false;
    }
    int w = placed.right - placed.left;
    int h = placed.bottom - placed.top;
    if (!use->set_window_pos(use->user, popup_hwnd, HWND_TOP, placed.left, placed.top, w, h, SWP_NOACTIVATE)) {
        if (moved_for_dpi && have_prev) {
            use->set_window_pos(use->user, popup_hwnd, NULL, prev_rect.left, prev_rect.top,
                                prev_rect.right - prev_rect.left, prev_rect.bottom - prev_rect.top,
                                SWP_NOACTIVATE | SWP_NOZORDER);
        }
        return false;
    }
    if (out_needs_repaint) {
        int prev_w = have_prev ? (prev_rect.right - prev_rect.left) : -1;
        int prev_h = have_prev ? (prev_rect.bottom - prev_rect.top) : -1;
        *out_needs_repaint = (initial_hidden || w != prev_w || h != prev_h || dpi != prev_dpi);
    }
    if (out_bounds) {
        out_bounds->left = placed.left;
        out_bounds->top = placed.top;
        out_bounds->right = placed.right;
        out_bounds->bottom = placed.bottom;
    }
    return true;
}

static bool place_popup_native(HWND popup_hwnd, HWND owner_hwnd, astra_popup_rect screen_anchor,
                               int width_dip, int height_dip, astra_popup_edge placement,
                               bool initial_hidden, astra_popup_bounds *out_bounds, bool *out_needs_repaint) {
    return astra_win_popup_place_with_ops(NULL, popup_hwnd, owner_hwnd,
                                       screen_anchor.left, screen_anchor.top,
                                       screen_anchor.right, screen_anchor.bottom,
                                       width_dip, height_dip, placement,
                                       initial_hidden, out_bounds, out_needs_repaint);
}

astra_popup_handle astra_popup_open(astra_window *owner, const astra_popup_config *config) {
    if (!owner || !owner->state || !owner->state->native || owner->state->closing) {
        if (owner) owner->last_error = ASTRA_WINDOW_ERR_OWNER_NOT_OPEN;
        return 0u;
    }
    if (!config || config->width_dip <= 0 || config->height_dip <= 0) {
        owner->last_error = ASTRA_WINDOW_ERR_INVALID_SIZE;
        return 0u;
    }

    int slot_idx = -1;
    for (int i = 0; i < ASTRA_MAX_POPUPS; i++) {
        if (!g_popups[i].in_use && g_popups[i].dispatch_depth == 0 && !g_popups[i].native) {
            slot_idx = i;
            break;
        }
    }
    if (slot_idx < 0) {
        owner->last_error = ASTRA_WINDOW_ERR_OUT_OF_MEMORY;
        return 0u;
    }

    HINSTANCE self = GetModuleHandleW(NULL);
    WNDCLASSEXW wc = {.cbSize = sizeof(wc), .lpfnWndProc = popup_proc, .hInstance = self,
                      .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW), .lpszClassName = ASTRA_POPUP_CLASS};
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        owner->last_error = ASTRA_WINDOW_ERR_CLASS_REGISTER;
        return 0u;
    }

    astra_popup_slot *slot = &g_popups[slot_idx];
    slot->generation++;
    if (slot->generation == 0u) slot->generation = 1u;
    slot->in_use = true;
    slot->close_pending = false;
    slot->owner = owner;
    slot->user = config->user;
    slot->paint = config->paint;
    slot->event = config->event;
    slot->on_dismiss = config->on_dismiss;

    HWND owner_hwnd = owner->state->native;
    HWND popup_hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, ASTRA_POPUP_CLASS, L"",
                                      WS_POPUP, 0, 0, 1, 1, owner_hwnd, NULL, self, slot);
    if (!popup_hwnd) {
        finish_popup_teardown(slot);
        owner->last_error = ASTRA_WINDOW_ERR_CREATE_FAILED;
        return 0u;
    }
    slot->native = popup_hwnd;

    astra_popup_rect screen_anchor = resolve_anchor_screen(owner, config->anchor, config->anchor_is_client_dip);
    bool needs_repaint = true;
    if (!place_popup_native(popup_hwnd, owner_hwnd, screen_anchor, config->width_dip, config->height_dip,
                            config->placement, true, &slot->bounds, &needs_repaint)) {
        finish_popup_teardown(slot);
        owner->last_error = ASTRA_WINDOW_ERR_CREATE_FAILED;
        return 0u;
    }

    ShowWindow(popup_hwnd, SW_SHOWNOACTIVATE);
    InvalidateRect(popup_hwnd, NULL, FALSE);
    owner->last_error = ASTRA_WINDOW_OK;
    return make_handle(slot_idx, slot->generation);
}

bool astra_popup_move(astra_popup_handle handle, astra_popup_bounds anchor, int width_dip, int height_dip,
                   astra_popup_edge placement, bool anchor_is_client_dip) {
    if (width_dip <= 0 || height_dip <= 0) return false;
    astra_popup_slot *slot = resolve_handle(handle, NULL);
    if (!slot || !slot->native || !slot->owner || !slot->owner->state || !slot->owner->state->native) {
        return false;
    }
    astra_popup_rect screen_anchor = resolve_anchor_screen(slot->owner, anchor, anchor_is_client_dip);
    bool needs_repaint = false;
    if (!place_popup_native(slot->native, slot->owner->state->native, screen_anchor,
                            width_dip, height_dip, placement, false, &slot->bounds, &needs_repaint)) {
        return false;
    }
    if (needs_repaint) {
        InvalidateRect(slot->native, NULL, FALSE);
    }
    return true;
}

bool astra_popup_close(astra_popup_handle handle) {
    int idx = -1;
    astra_popup_slot *slot = resolve_handle(handle, &idx);
    if (!slot) return false;
    return close_popup_slot(slot, idx);
}

bool astra_popup_is_open(astra_popup_handle handle) {
    return resolve_handle(handle, NULL) != NULL;
}

HWND astra_win_popup_hwnd(astra_popup_handle handle) {
    astra_popup_slot *slot = resolve_handle(handle, NULL);
    return slot ? slot->native : NULL;
}

bool astra_popup_get_bounds(astra_popup_handle handle, astra_popup_bounds *out_bounds) {
    if (!out_bounds) return false;
    astra_popup_slot *slot = resolve_handle(handle, NULL);
    if (!slot) return false;
    *out_bounds = slot->bounds;
    return true;
}

int astra_popup_open_count(const astra_window *owner) {
    if (!owner) return 0;
    int count = 0;
    for (int i = 0; i < ASTRA_MAX_POPUPS; i++) {
        if (g_popups[i].in_use && g_popups[i].owner == owner) count++;
    }
    return count;
}

void astra_win_popup_dismiss_for_owner(astra_window *owner) {
    if (!owner) return;
    for (int i = 0; i < ASTRA_MAX_POPUPS; i++) {
        if (g_popups[i].in_use && g_popups[i].owner == owner) {
            close_popup_slot(&g_popups[i], i);
        }
    }
}

bool astra_win_popup_is_owned_hwnd(const astra_window *owner, HWND hwnd) {
    if (!owner || !hwnd) return false;
    for (int i = 0; i < ASTRA_MAX_POPUPS; i++) {
        if (g_popups[i].in_use && g_popups[i].owner == owner && g_popups[i].native == hwnd) {
            return true;
        }
    }
    return false;
}

bool astra_win_popup_owned_by(astra_popup_handle handle, const astra_window *owner) {
    if (!owner) return false;
    astra_popup_slot *slot = resolve_handle(handle, NULL);
    return slot != NULL && slot->owner == owner;
}
