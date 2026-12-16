/* Astra SDK: one window whose program paints every pixel. Tier 1. */
#pragma once
#include <astra-os/base.h>

#ifdef __cplusplus
extern "C" {
#endif

/* An integer device-pixel update rectangle [left, right) x [top, bottom). */
typedef struct astra_dirty_rect {
    int left, top, right, bottom;
} astra_dirty_rect;

/* Maximum number of individual dirty rectangles preserved across invalidations before paint. */
#define ASTRA_WINDOW_MAX_DIRTY_RECTS 16

/* The pixels of a window while it is painted. */
typedef struct astra_canvas {
    uint32_t *pixels; /* 0x00RRGGBB, top row first, width pixels per row; while the window's backdrop_active is
                         true, 0xAARRGGBB premultiplied: alpha 0 shows the system backdrop, 255 is opaque */
    int width, height;
    float scale; /* 1.0 at 96 DPI */
    astra_dirty_rect dirty; /* bounding update rectangle from Windows WM_PAINT */
    const astra_dirty_rect *dirty_rects; /* individual disjoint dirty rectangles (at least 1) */
    int dirty_count;
    bool full_redraw; /* true on first paint, resize, scale change, or full-client invalidation */
} astra_canvas;

/* Modifier key bitmask carried on astra_event.mods. */
#define ASTRA_MOD_SHIFT 0x01u
#define ASTRA_MOD_CTRL  0x02u
#define ASTRA_MOD_ALT   0x04u

/* Pointer device kind carried on astra_event.pointer_kind. */
typedef enum astra_pointer_kind {
    ASTRA_POINTER_KIND_MOUSE = 0,
    ASTRA_POINTER_KIND_TOUCH = 1,
    ASTRA_POINTER_KIND_PEN   = 2
} astra_pointer_kind;

/* Field validity bitmask carried on astra_event.pointer_valid_mask. */
#ifndef ASTRA_POINTER_HAS_PRESSURE
#define ASTRA_POINTER_HAS_PRESSURE  0x01u
#define ASTRA_POINTER_HAS_TILT_X    0x02u
#define ASTRA_POINTER_HAS_TILT_Y    0x04u
#define ASTRA_POINTER_HAS_PEN_FLAGS 0x08u
#endif

/* Pen state flags carried on astra_event.pen_flags. */
#ifndef ASTRA_PEN_FLAG_BARREL
#define ASTRA_PEN_FLAG_BARREL     0x01u
#define ASTRA_PEN_FLAG_INVERTED   0x02u
#define ASTRA_PEN_FLAG_ERASER     0x04u
#define ASTRA_PEN_FLAG_IN_CONTACT 0x08u
#endif

/* What the user or system did (existing enum values preserved at 0..4; new kinds appended). */
typedef enum astra_event_kind {
    ASTRA_POINTER_MOVE,
    ASTRA_POINTER_DOWN,
    ASTRA_POINTER_UP,
    ASTRA_KEY_DOWN,
    ASTRA_THEME_CHANGED,
    ASTRA_POINTER_CANCEL,
    ASTRA_POINTER_WHEEL,
    ASTRA_TOUCH_DOWN,
    ASTRA_TOUCH_MOVE,
    ASTRA_TOUCH_UP,
    ASTRA_TOUCH_CANCEL,
    ASTRA_KEY_UP,
    ASTRA_TEXT_INPUT,
    ASTRA_DPI_CHANGED
} astra_event_kind;

/* One thing the user did, where, or with which key or text scalar.
   Existing positional fields (kind, x, y, key) stay first; new fields are appended. */
typedef struct astra_event {
    astra_event_kind kind;
    int x, y;            /* client device pixels */
    int key;             /* Windows virtual key, for ASTRA_KEY_DOWN / ASTRA_KEY_UP */
    int dx, dy;          /* signed wheel delta (120 per detent; sub-120 for precision touchpad) for ASTRA_POINTER_WHEEL */
    uint32_t codepoint;  /* Unicode scalar value, for ASTRA_TEXT_INPUT */
    uint32_t pointer_id; /* 0 for mouse, contact id for touch and pen */
    uint32_t mods;       /* ASTRA_MOD_* bitmask */
    int dpi;             /* new DPI (e.g. 96, 144, 192) for ASTRA_DPI_CHANGED */
    float scale;         /* dpi / 96.0f for ASTRA_DPI_CHANGED */
    uint32_t timestamp_ms; /* monotonic event timestamp in ms (non-zero for pointer/touch/pen/wheel) */
    astra_pointer_kind pointer_kind; /* ASTRA_POINTER_KIND_MOUSE / TOUCH / PEN */
    uint32_t pointer_valid_mask;  /* ASTRA_POINTER_HAS_* validity bits for pressure, tilt, and pen_flags */
    uint32_t pressure;            /* 0..1024 normalized pressure when ASTRA_POINTER_HAS_PRESSURE is set */
    int32_t tilt_x;               /* -90..90 degrees X tilt when ASTRA_POINTER_HAS_TILT_X is set */
    int32_t tilt_y;               /* -90..90 degrees Y tilt when ASTRA_POINTER_HAS_TILT_Y is set */
    uint32_t pen_flags;           /* ASTRA_PEN_FLAG_* bitmask when ASTRA_POINTER_HAS_PEN_FLAGS is set */
    bool wheel_is_precise;        /* true for high-resolution wheel or precision touchpad sub-detent deltas */
} astra_event;

/* System backdrop material requested for a top-level window (Windows 11 DWMWA_SYSTEMBACKDROP_TYPE). */
typedef enum astra_backdrop_kind {
    ASTRA_BACKDROP_NONE = 0,
    ASTRA_BACKDROP_MICA,
    ASTRA_BACKDROP_MICA_ALT,
    ASTRA_BACKDROP_ACRYLIC
} astra_backdrop_kind;

/* Named error codes reported when a window or pop-up operation fails. */
typedef enum astra_window_error {
    ASTRA_WINDOW_OK = 0,
    ASTRA_WINDOW_ERR_NULL_WINDOW,
    ASTRA_WINDOW_ERR_INVALID_SIZE,
    ASTRA_WINDOW_ERR_MISSING_PAINT,
    ASTRA_WINDOW_ERR_ALREADY_OPEN,
    ASTRA_WINDOW_ERR_CLASS_REGISTER,
    ASTRA_WINDOW_ERR_OUT_OF_MEMORY,
    ASTRA_WINDOW_ERR_CREATE_FAILED,
    ASTRA_WINDOW_ERR_DRAW_FAILED,
    ASTRA_WINDOW_ERR_NOT_OPEN,
    ASTRA_WINDOW_ERR_OWNER_NOT_OPEN,
    ASTRA_WINDOW_ERR_LOOP_ACTIVE
} astra_window_error;

/* Top-level window display state (normal, minimized, or maximized). */
typedef enum astra_window_state_kind {
    ASTRA_WINDOW_NORMAL = 0,
    ASTRA_WINDOW_MINIMIZED,
    ASTRA_WINDOW_MAXIMIZED
} astra_window_state_kind;

/* Opaque host-owned window state allocated while astra_window_run is active and NULL when closed. */
struct astra_window_state;

/* Fill in from title to event; the rest belongs to the kit and starts as zero. */
typedef struct astra_window {
    const wchar_t *title;
    int width, height; /* client size at 96 DPI, 1 to 32767 */
    ASTRA_CONTEXT void *user;
    void (*paint)(struct astra_window *window, astra_canvas *canvas);
    bool (*event)(struct astra_window *window, const astra_event *event); /* true repaints; may be NULL */
    void (*tick)(struct astra_window *window); /* one-shot frame timer callback; may be NULL */
    astra_backdrop_kind backdrop; /* requested backdrop material (applied on open or via astra_window_set_backdrop) */
    astra_backdrop_kind applied_backdrop; /* backdrop currently active on the native window */
    bool backdrop_active; /* true when the host accepted the requested backdrop; false means draw fallback */
    struct astra_window_state *state; /* opaque host state while open; NULL before open and after close */
    int cursor_kind; /* requested portable astra_cursor value (0 = arrow), retained across open/reopen */
    uint32_t *buffer;
    size_t capacity;
    int last_width, last_height;
    float last_scale;
    astra_dirty_rect pending_rects[ASTRA_WINDOW_MAX_DIRTY_RECTS];
    int pending_count;
    bool pending_overflow;
    bool event_damaged;
    bool frame_timer_active;
    bool frame_timer_is_posted;
    uint32_t frame_token;
    bool painted; /* a frame has reached the screen */
    bool failed;
    int min_width, min_height; /* optional minimum client size at 96 DPI (0 = unconstrained) */
    int title_bar_height; /* optional custom title-bar drag strip at 96 DPI (0 = standard OS title bar) */
    astra_window_error last_error; /* named error from the most recent operation on this window */
} astra_window;

/* Return a stable ASCII name for an astra_window_error code (never NULL). */
const char *astra_window_error_name(astra_window_error error);

/* Return the last error recorded on window, or ASTRA_WINDOW_ERR_NULL_WINDOW when window is NULL. */
astra_window_error astra_window_last_error(const astra_window *window);

/* Opens one top-level window on the current thread without blocking. Returns false and sets window->last_error on failure. */
bool astra_window_open(astra_window *window, bool activate);

/* Closes an open top-level window and dismisses its owned pop-ups; safe to call from paint, event, or tick callbacks. */
bool astra_window_close(astra_window *window);

/* Runs the shared message loop on the current thread until every open top-level window on this thread closes.
   Returns false when called with no open windows, recursively, on a message-loop error, or on non-zero external quit. */
bool astra_window_run_loop(void);

/* Returns the number of currently open top-level windows on the current thread. */
int astra_window_open_count(void);

/* Opens the window and runs it until it closes. False when it could not be
   opened or drawn. With one_frame it closes itself after the first frame. */
bool astra_window_run(astra_window *window, bool one_frame);

/* Invalidates one device-pixel rectangle on an open window without erasing background.
   Returns false before the window opens, after it closes, or if the rectangle is empty. */
bool astra_window_invalidate(astra_window *window, int left, int top, int right, int bottom);

/* Invalidates a list of device-pixel rectangles on an open window. Returns true if at least one succeeded. */
bool astra_window_invalidate_rects(astra_window *window, const astra_dirty_rect *rects, int count);

/* Arms a one-shot frame wake-up for an open window (delay_ms == 0 posts an immediate wake-up). */
bool astra_window_request_frame(astra_window *window, uint32_t delay_ms);

/* Cancels any pending one-shot frame wake-up on an open window. Returns false if window is not open. */
bool astra_window_cancel_frame(astra_window *window);

/* Request or clear a native system backdrop (Mica, Mica Alt, Acrylic, or None) on a window.
   Valid before open (deferred until creation) and while open; returns false on invalid kind or host failure
   without corrupting the previously active backdrop state. */
bool astra_window_set_backdrop(astra_window *window, astra_backdrop_kind backdrop);

/* Set per-window minimum client size at 96 DPI (0 clears that axis). Valid before open or while open. */
bool astra_window_set_min_size(astra_window *window, int min_width_dip, int min_height_dip);

/* Request normal, minimized, or maximized state on an open window. Returns false if not open or invalid. */
bool astra_window_set_state(astra_window *window, astra_window_state_kind state);

/* Read the current native display state (normal, minimized, or maximized) of a window. */
astra_window_state_kind astra_window_get_state(const astra_window *window);

/* Set per-window custom title-bar drag strip height in 96-DPI client DIPs (0 disables and restores default hit testing). */
bool astra_window_set_title_bar_height(astra_window *window, int height_dip);

/* Set or clear an open window's small and large icon from straight 0xAARRGGBB pixels (1..256 px per side).
   Pass argb_pixels=NULL, width=0, height=0 to clear back to the default window icon. Preserves prior icon on failure. */
bool astra_window_set_icon_rgba(astra_window *window, const uint32_t *argb_pixels, int width, int height);

/* Opaque generational handle for an owned non-activating pop-up window (0 means invalid or dismissed). */
typedef uint64_t astra_popup_handle;

/* Preferred edge of an owned pop-up relative to its anchor rectangle. */
typedef enum astra_popup_edge {
    ASTRA_POPUP_EDGE_BELOW = 0,
    ASTRA_POPUP_EDGE_ABOVE,
    ASTRA_POPUP_EDGE_RIGHT,
    ASTRA_POPUP_EDGE_LEFT,
    ASTRA_POPUP_EDGE_AT_POINT
} astra_popup_edge;

/* Signed integer rectangle [left, right) x [top, bottom) for pop-up anchors and placed bounds. */
typedef struct astra_popup_bounds {
    int left, top, right, bottom;
} astra_popup_bounds;

/* Configuration for opening an owned non-activating pop-up window. */
typedef struct astra_popup_config {
    astra_popup_bounds anchor; /* screen device pixels, or owner client DIPs when anchor_is_client_dip is true */
    int width_dip;          /* requested logical width in 96-DPI DIPs (> 0) */
    int height_dip;         /* requested logical height in 96-DPI DIPs (> 0) */
    astra_popup_edge placement;
    bool anchor_is_client_dip;
    ASTRA_CONTEXT void *user;
    void (*paint)(astra_popup_handle handle, ASTRA_CONTEXT void *user, astra_canvas *canvas); /* may be NULL */
    bool (*event)(astra_popup_handle handle, ASTRA_CONTEXT void *user, const astra_event *event); /* may be NULL */
    void (*on_dismiss)(astra_popup_handle handle, ASTRA_CONTEXT void *user); /* called once when dismissed; may be NULL */
} astra_popup_config;

/* Open an owned non-activating pop-up above owner, placed whole inside the destination monitor work area.
   Returns 0 on failure (and sets owner->last_error when owner is non-NULL). */
astra_popup_handle astra_popup_open(astra_window *owner, const astra_popup_config *config);

/* Reposition or resize an open pop-up without activating it. Returns false if handle is stale, closed, or invalid. */
bool astra_popup_move(astra_popup_handle handle, astra_popup_bounds anchor, int width_dip, int height_dip,
                   astra_popup_edge placement, bool anchor_is_client_dip);

/* Close an open pop-up and fire its on_dismiss callback once. Returns false if handle is stale or already closed. */
bool astra_popup_close(astra_popup_handle handle);

/* Return true if handle refers to a currently open pop-up (false for 0, closed, or stale handles). */
bool astra_popup_is_open(astra_popup_handle handle);

/* Read the current screen device-pixel bounds of an open pop-up. Returns false if handle is not open or out_bounds is NULL. */
bool astra_popup_get_bounds(astra_popup_handle handle, astra_popup_bounds *out_bounds);

/* Return the number of currently open pop-ups owned by owner (0 if owner is NULL or closed). */
int astra_popup_open_count(const astra_window *owner);

#ifdef __cplusplus
}
#endif
