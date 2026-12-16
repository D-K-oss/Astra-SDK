<!-- page: group="Start here" order=2 sources=include/astra-os/window.h,include/astra-os/win_host.h,include/astra-os/pointer.h,samples/window/main.c reviewed=2026-12-12 -->
# Your first window

How do you open a window and paint it? Fill in one structure, give it a function that writes pixels, and run it.

## What does the smallest window look like?

This is a whole program. Windows asks for the picture, and `paint` writes it. Each pixel is `0x00RRGGBB`, top row first.

```c program=first_window window tier=1
#include <astra-os/window.h>

static void paint(astra_window *window, astra_canvas *canvas) {
    (void)window;
    for (int i = 0; i < canvas->width * canvas->height; i++)
        canvas->pixels[i] = 0x00102040;
}

int astra_main(void) {
    astra_window window = {.title = L"First window", .width = 640, .height = 400, .paint = paint};
    return astra_window_run(&window, false) ? 0 : 1;
}
```

> [!NOTE]
> A window needs `WINDOW TIER 1` in `CMakeLists.txt`. At tier 0 the build stops and names the functions that are too many.

## How does it answer the pointer?

Add an `event` function. Return `true` to mark the event handled (repainting the window unless explicit dirty rectangles were queued, and suppressing default Windows handling for `WM_SYSKEYDOWN`/`WM_SYSKEYUP`). This is the one of the window sample, which keeps the pointer's place in its own structure:

```c from=samples/window/main.c
static bool event(astra_window *window, const astra_event *event) {
    /* Leaving ASTRA_THEME_CHANGED unhandled triggers the default full-client repaint for the new palette. */
    if (event->kind != ASTRA_POINTER_MOVE) return false;
    state *at = window->user;
    at->x = event->x;
    at->y = event->y;
    astra_host_set_cursor(&at->host, ASTRA_CURSOR_HAND);
    return true;
}
```

The kinds of event cover pointer move, down, up, cancel, and wheel (`ASTRA_POINTER_*`), touch contacts (`ASTRA_TOUCH_*`), key down and up (`ASTRA_KEY_DOWN`, `ASTRA_KEY_UP`, including `WM_SYSKEYDOWN`/`WM_SYSKEYUP` for Alt access keys while leaving unhandled system chords to Windows), decoded UTF-32 text input (`ASTRA_TEXT_INPUT` with UTF-16 surrogate-pair reassembly), DPI changes (`ASTRA_DPI_CHANGED`), and theme changes (`ASTRA_THEME_CHANGED`), appending new kinds and fields to preserve existing positional `astra_event` initializers. `window->user` is marked `ASTRA_CONTEXT`: it carries caller-owned state back into your `paint`, `event`, and `tick` callbacks and is never interpreted as a system handle. [window.h](site:api-window.html) lists the events, supports any number of top-level windows on one thread (`astra_window_open`, `astra_window_close`, `astra_window_run_loop`, `astra_window_open_count`) alongside single-window `astra_window_run`, reports named failures (`astra_window_last_error`, `astra_window_error_name`), configures per-window minimum client size (`astra_window_set_min_size`), display state (`astra_window_set_state`, `astra_window_get_state`), custom title-bar drag strips (`astra_window_set_title_bar_height`), and RGBA window icons (`astra_window_set_icon_rgba`), opens owned non-activating pop-ups (`astra_popup_open`, `astra_popup_move`, `astra_popup_close`, `astra_popup_is_open`, `astra_popup_get_bounds`, `astra_popup_open_count`), and provides `astra_window_invalidate`, `astra_window_invalidate_rects`, `astra_window_request_frame`, and `astra_window_cancel_frame` for disjoint partial repaints and one-shot animation ticks (`canvas->dirty`, `canvas->dirty_rects`, `canvas->dirty_count`, and `canvas->full_redraw`), while [win_host.h](site:api-win_host.html) initializes the v5 Windows host callback table for clock (`now_ms`), cursor updates, pop-ups (`popup_open`/`popup_move`/`popup_close`), live system appearance (`astra_host_appearance`), `astra_win_gesture_bind_window` frame scheduling, and `astra_win_event_to_input` translation into portable `ui/input.h` events, paired with [pointer.h](site:api-pointer.html) for Tier 1 touch, pen (pressure, tilt, eraser/barrel flags), and high-resolution wheel/touchpad decoding.

## What happens on a screen at 150 percent?

Set `.backdrop = ASTRA_BACKDROP_MICA` (or Mica Alt, or Acrylic) to ask Windows 11 for a system backdrop. While `window->backdrop_active` is true the canvas is premultiplied `0xAARRGGBB`: alpha 0 lets the backdrop show through and 255 is opaque. When Windows refuses, or the user turns transparency effects off or enables Contrast, it stays false and you paint the fallback colour opaquely; `samples/window/main.c` reads `astra_host_appearance`, hands its Mica region to the host each frame with `astra_host_present_materials`, and paints either premultiplied light over Mica or the opaque fallback alongside a live appearance-driven panel and scaled tree text.

The width and height you give are for 100 percent. The canvas you get is already in real pixels, and `canvas->scale` is 1.5, so multiply your own sizes by it. Moving the window to a screen with another scale paints it again at that scale.

## How do you draw more than a colour?

Astra UI draws rounded shapes and buttons into the same pixels. [Drawing](drawing.md) shows how.
