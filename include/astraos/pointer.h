/* Astra SDK: Windows touch, pen, and high-resolution wheel pointer service. Tier 1. */
#pragma once
#include <astra-os/window.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Portable snapshot of a Windows pointer contact populated by GetPointer* or a test fake. */
typedef struct astra_win_pointer_sample {
    astra_pointer_kind kind;
    uint32_t pointer_id;
    int32_t screen_x;
    int32_t screen_y;
    uint32_t timestamp_ms;
    uint32_t valid_mask;   /* ASTRA_POINTER_HAS_* */
    uint32_t pressure;     /* 0..1024 */
    int32_t tilt_x;        /* -90..90 */
    int32_t tilt_y;        /* -90..90 */
    uint32_t pen_flags;    /* ASTRA_PEN_FLAG_* */
    bool canceled;         /* true when POINTER_FLAG_CANCELED is set */
    bool in_contact;       /* true when contact is touching the surface */
} astra_win_pointer_sample;

/* Injectable pointer-query operations seam (NULL installs the real Windows Tier 1 implementation). */
typedef struct astra_win_pointer_ops {
    bool (*query_pointer)(ASTRA_CONTEXT void *user, uint32_t pointer_id, astra_win_pointer_sample *out_sample);
    bool (*screen_to_client)(ASTRA_CONTEXT void *user, ASTRA_CONTEXT void *hwnd, int32_t *x, int32_t *y);
    uint32_t (*now_ms)(ASTRA_CONTEXT void *user);
    ASTRA_CONTEXT void *user;
} astra_win_pointer_ops;

/* Install or clear (NULL) the thread-wide pointer query test seam. */
void astra_win_set_pointer_ops(const astra_win_pointer_ops *ops);

/* Decode one Windows pointer or wheel message (WM_POINTERDOWN/UPDATE/UP/CAPTURECHANGED/WHEEL/HWHEEL,
   WM_MOUSEWHEEL, WM_MOUSEHWHEEL) into an astra_event. Returns true when out_event is populated and should
   be dispatched (caller returns 0 from WndProc to suppress duplicate mouse synthesis for WM_POINTER*). */
bool astra_win_pointer_decode_message(ASTRA_CONTEXT void *hwnd, uint32_t message, uintptr_t wparam, intptr_t lparam,
                                   uint32_t mods, astra_event *out_event);

#ifdef __cplusplus
}
#endif
