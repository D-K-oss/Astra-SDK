/* Astra SDK: Windows host callback table initializer. Tier 1. */
#pragma once
#include <astra-os/window.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declaration of the portable host table defined in ui/host.h. */
struct astra_host;

/* Forward declaration of the portable input event defined in ui/input.h. */
struct astra_input_event;

/* Forward declaration of the portable gesture recognizer defined in ui/gesture.h. */
struct astra_gesture_recognizer;

/* Fill a portable astra_host table with the Windows Tier 0/1 memory, monotonic clock,
   and cursor callbacks bound to an optional astra_window (retained across WM_SETCURSOR). */
void astra_win_host_init(struct astra_host *host, astra_window *window);

/* Bind a portable astra_gesture_recognizer to window's astra_window_request_frame timer so stationary
   hold deadlines and bound scroll-inertia animations schedule host frames automatically. */
void astra_win_gesture_bind_window(struct astra_gesture_recognizer *rec, astra_window *window);

/* Translate a Windows Tier 1 astra_event into a portable ui/input.h astra_input_event.
   Translates ASTRA_THEME_CHANGED to ASTRA_INPUT_APPEARANCE_CHANGED; returns false for unknown events or invalid pointers. */
bool astra_win_event_to_input(const astra_event *wev, struct astra_input_event *out);

#ifdef __cplusplus
}
#endif
