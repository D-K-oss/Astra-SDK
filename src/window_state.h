/* Astra SDK: private Windows state for astra_window (never installed or included from include/). */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <windows.h>
#include <astra-os/window.h>
#include "../ui/theme.h"

typedef struct astra_window_state {
    HWND native;
    HCURSOR cursor;
    HICON icon;
    bool mouse_captured;
    bool releasing_capture;
    bool registered_open;
    bool closing;
    bool close_pending;
    int dispatch_depth;
    uint16_t pending_high_surrogate;
    bool has_palette;
    bool palette_retry_pending;
    bool last_accent_fallback;
    bool last_transparency;
    astra_palette last_palette;
    astra_appearance last_appearance;
} astra_window_state;

/* Shared private Windows resolver from portable astra_cursor kind (ui/host.h) to HCURSOR. */
HCURSOR astra_win_cursor_for_kind(int kind);

/* Dismiss every open pop-up owned by owner (defined in src/popup.c, called on owner move/size/deactivate/close). */
void astra_win_popup_dismiss_for_owner(astra_window *owner);

/* True when hwnd is a live pop-up owned by owner (defined in src/popup.c). */
bool astra_win_popup_is_owned_hwnd(const astra_window *owner, HWND hwnd);

/* True when handle refers to an open pop-up owned by owner (defined in src/popup.c). */
bool astra_win_popup_owned_by(astra_popup_handle handle, const astra_window *owner);

/* Return the native HWND of an open pop-up handle, or NULL if closed/stale (defined in src/popup.c). */
HWND astra_win_popup_hwnd(astra_popup_handle handle);

/* Internal monitor-enumeration seam for native pop-up placement (defined in src/popup.c). */
typedef struct astra_win_popup_monitor_ops {
    BOOL (*enum_monitors)(void *user, MONITORENUMPROC proc, LPARAM data);
    BOOL (*get_monitor_info)(void *user, HMONITOR mon, LPMONITORINFO info);
    void *user;
} astra_win_popup_monitor_ops;

/* Enumerate every monitor via ops (or real Win32 when ops is NULL) and select the target work area.
   Returns false if enumeration or any GetMonitorInfoW call fails or no monitors exist. */
bool astra_win_popup_select_native_monitor(const astra_win_popup_monitor_ops *ops,
                                        int32_t anchor_left, int32_t anchor_top,
                                        int32_t anchor_right, int32_t anchor_bottom,
                                        HMONITOR *out_mon, RECT *out_work);

/* Internal placement seam for native pop-up cross-monitor DPI probing and rollback (defined in src/popup.c). */
typedef struct astra_win_popup_place_ops {
    astra_win_popup_monitor_ops monitor;
    BOOL (*get_window_rect)(void *user, HWND hwnd, LPRECT rect);
    HMONITOR (*monitor_from_window)(void *user, HWND hwnd, DWORD flags);
    UINT (*get_dpi_for_window)(void *user, HWND hwnd);
    BOOL (*set_window_pos)(void *user, HWND hwnd, HWND insert_after, int x, int y, int cx, int cy, UINT flags);
    void *user;
} astra_win_popup_place_ops;

/* Place or move popup_hwnd via ops (or real Win32 when ops is NULL). */
bool astra_win_popup_place_with_ops(const astra_win_popup_place_ops *ops,
                                 HWND popup_hwnd, HWND owner_hwnd,
                                 int32_t anchor_left, int32_t anchor_top,
                                 int32_t anchor_right, int32_t anchor_bottom,
                                 int width_dip, int height_dip, astra_popup_edge placement,
                                 bool initial_hidden, astra_popup_bounds *out_bounds, bool *out_needs_repaint);

/* Test-only fault-injection hooks for post-allocation CreateWindowExW failure and paint draw failure. */
void astra_win_test_fail_next_create(int fail_flag);
void astra_win_test_fail_next_draw(int fail_flag);

/* Test-only fault-injection hook for multi-format clipboard copy (1=prep, 2=first SetClipboardData, 3=second). */
void astra_win_clipboard_test_fail_stage(int stage);

/* Injectable low-level Windows settings seam for src/appearance.c tests (NULL members fall back to Win32). */
typedef struct astra_win_appearance_ops {
    LONG (*reg_get_value)(void *user, HKEY key, LPCWSTR subkey, LPCWSTR value,
                          DWORD flags, LPDWORD type, PVOID data, LPDWORD pcb);
    BOOL (*system_parameters_info)(void *user, UINT action, UINT param, PVOID pv, UINT win_ini);
    UINT (*get_caret_blink_time)(void *user);
    UINT (*get_double_click_time)(void *user);
    void *user;
} astra_win_appearance_ops;

/* Install or clear (NULL) the active test appearance seam used by astra_win_read_appearance_with_ops(NULL, ...). */
void astra_win_set_appearance_ops(const astra_win_appearance_ops *ops);

/* Read a complete Windows appearance and user settings snapshot using ops (or active/Win32 when NULL). */
bool astra_win_read_appearance_with_ops(const astra_win_appearance_ops *ops,
                                     astra_appearance *out, bool *out_accent_fallback);

/* Read a complete Windows theme/accent/high-contrast palette snapshot and transparency preference;
   false on read failure. Sets *out_accent_fallback when 7-slot AccentPalette was unavailable. */
bool astra_win_read_system_settings(astra_palette *out_palette, bool *out_transparency, bool *out_accent_fallback);

/* Compare two astra_palette snapshots for exact theme and slot equality. */
static inline bool astra_palette_equal(const astra_palette *a, const astra_palette *b) {
    if (!a || !b) return false;
    if (a->theme != b->theme) return false;
    for (int i = 0; i < ASTRA_SLOT_COUNT; i++) {
        if (a->slot[i] != b->slot[i]) return false;
    }
    return true;
}
