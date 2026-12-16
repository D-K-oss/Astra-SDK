/* Astra UI: portable touch/pen gesture recognizer and scroll inertia with bounce. Portable. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "draw.h"
#include "input.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Maximum simultaneous contacts tracked by astra_gesture_recognizer. */
#define ASTRA_GESTURE_MAX_CONTACTS 16

/* Recognised touch/pen gesture event kind. */
typedef enum astra_gesture_kind {
    ASTRA_GESTURE_NONE = 0,
    ASTRA_GESTURE_TAP,
    ASTRA_GESTURE_DOUBLE_TAP,
    ASTRA_GESTURE_HOLD_START,
    ASTRA_GESTURE_HOLD_END,
    ASTRA_GESTURE_HOLD_CANCEL,
    ASTRA_GESTURE_DRAG_START,
    ASTRA_GESTURE_DRAG_DELTA,
    ASTRA_GESTURE_DRAG_END,
    ASTRA_GESTURE_PINCH_START,
    ASTRA_GESTURE_PINCH_DELTA,
    ASTRA_GESTURE_PINCH_END,
    ASTRA_GESTURE_CANCEL
} astra_gesture_kind;

/* One gesture event emitted by astra_gesture_recognizer. All coordinates and deltas are 16.16 DIPs. */
typedef struct astra_gesture_event {
    astra_gesture_kind kind;
    uint32_t pointer_id;    /* primary contact id */
    uint32_t secondary_id;  /* second contact id for ASTRA_GESTURE_PINCH_* */
    astra_fixed x;             /* focal or contact X in 16.16 DIPs */
    astra_fixed y;             /* focal or contact Y in 16.16 DIPs */
    astra_fixed dx;            /* incremental X translation in 16.16 DIPs */
    astra_fixed dy;            /* incremental Y translation in 16.16 DIPs */
    astra_fixed total_dx;      /* cumulative X translation in 16.16 DIPs */
    astra_fixed total_dy;      /* cumulative Y translation in 16.16 DIPs */
    astra_fixed scale;         /* cumulative pinch scale in 16.16 (ASTRA_ONE = 1.0) */
    astra_fixed delta_scale;   /* incremental pinch scale ratio in 16.16 (ASTRA_ONE = 1.0) */
    astra_fixed velocity_x;    /* estimated X velocity in 16.16 DIPs/sec at drag end */
    astra_fixed velocity_y;    /* estimated Y velocity in 16.16 DIPs/sec at drag end */
    uint32_t timestamp_ms;  /* event timestamp in ms */
} astra_gesture_event;

/* Optional callback invoked for each recognised gesture event. */
typedef void (*astra_gesture_fn)(const astra_gesture_event *ev, ASTRA_CONTEXT void *ctx);

/* Optional host frame-request callback (e.g. astra_window_request_frame) invoked by the recognizer
   to schedule stationary hold deadlines and scroll-inertia animation frames. */
typedef bool (*astra_gesture_request_frame_fn)(ASTRA_CONTEXT void *ctx, uint32_t delay_ms);

/* Portable fixed-point scroll inertia and over-scroll bounce state (no floating point). */
typedef struct astra_scroll_inertia {
    bool active;
    astra_fixed pos;              /* current scroll offset in 16.16 DIPs */
    astra_fixed velocity;         /* current velocity in 16.16 DIPs/sec */
    astra_fixed min_offset;       /* minimum clamped bound in 16.16 DIPs */
    astra_fixed max_offset;       /* maximum clamped bound in 16.16 DIPs */
    uint32_t start_ms;         /* start timestamp in ms */
    uint32_t last_ms;          /* most recently simulated timestamp in ms */
    bool bounced;              /* true if trajectory entered over-scroll beyond [min_offset, max_offset] */
} astra_scroll_inertia;

/* Per-contact tracking state inside astra_gesture_recognizer. */
typedef struct astra_gesture_contact {
    bool active;
    bool consumed;          /* true once contact entered hold, drag, or pinch (suppresses click) */
    bool holding;           /* true while ASTRA_GESTURE_HOLD_START is active */
    bool dragging;          /* true while ASTRA_GESTURE_DRAG_* is active */
    astra_pointer_device device;
    uint32_t pointer_id;
    astra_fixed start_x;
    astra_fixed start_y;
    astra_fixed last_x;
    astra_fixed last_y;
    astra_fixed vel_x;         /* smoothed velocity in 16.16 DIPs/sec */
    astra_fixed vel_y;
    uint32_t down_ms;
    uint32_t last_ms;
} astra_gesture_contact;

/* Portable gesture recognizer supporting tap, double tap, hold, drag, pinch, and clean cancel. */
typedef struct astra_gesture_recognizer {
    astra_gesture_contact contacts[ASTRA_GESTURE_MAX_CONTACTS];
    uint32_t active_count;
    /* Pinch state when two contacts are paired. */
    bool pinch_active;
    uint32_t pinch_id_a;
    uint32_t pinch_id_b;
    astra_fixed pinch_init_dist;
    astra_fixed pinch_last_dist;
    astra_fixed pinch_start_cx;
    astra_fixed pinch_start_cy;
    astra_fixed pinch_last_cx;
    astra_fixed pinch_last_cy;
    astra_fixed pinch_scale;
    /* Last completed tap for double-tap detection. */
    bool has_last_tap;
    astra_fixed last_tap_x;
    astra_fixed last_tap_y;
    uint32_t last_tap_ms;
    /* Configurable WinUI thresholds. */
    astra_fixed tap_max_distance; /* default 8 DIPs */
    astra_fixed drag_threshold;   /* default 8 DIPs */
    uint32_t hold_ms;          /* default 500 ms (matches WinUI 3 HoldingState.Started) */
    uint32_t double_tap_ms;    /* default 500 ms */
    /* Optional listener, frame requester, bound inertia, and attached router for hold/cancel arbitration. */
    astra_gesture_fn callback;
    ASTRA_CONTEXT void *callback_ctx;
    astra_gesture_request_frame_fn request_frame;
    ASTRA_CONTEXT void *request_frame_ctx;
    astra_scroll_inertia *inertia_x;
    astra_scroll_inertia *inertia_y;
    astra_input_router *attached_router;
    void (*suppress_contact_fn)(astra_input_router *router, uint32_t pointer_id);
} astra_gesture_recognizer;

/* Initialize a gesture recognizer with WinUI defaults and double_tap_ms (0 uses 500 ms). */
void astra_gesture_init(astra_gesture_recognizer *rec, uint32_t double_tap_ms);

/* Install an optional gesture callback on rec. */
void astra_gesture_set_callback(astra_gesture_recognizer *rec, astra_gesture_fn cb, ASTRA_CONTEXT void *ctx);

/* Install an optional host frame requester (e.g. astra_window_request_frame adapter) so stationary
   hold deadlines and bound scroll-inertia animations schedule host frames automatically. */
void astra_gesture_set_frame_requester(astra_gesture_recognizer *rec, astra_gesture_request_frame_fn fn, ASTRA_CONTEXT void *ctx);

/* Bind optional horizontal and/or vertical scroll inertia states to rec so fresh pointer down or
   cancel interrupts active inertia automatically and astra_gesture_on_frame advances them. */
void astra_gesture_bind_inertia(astra_gesture_recognizer *rec, astra_scroll_inertia *inertia_x, astra_scroll_inertia *inertia_y);

/* Update the double-tap interval in milliseconds (e.g. from astra_appearance.double_click_ms). */
void astra_gesture_set_double_tap_ms(astra_gesture_recognizer *rec, uint32_t double_tap_ms);

/* Feed one portable pointer event at dpi_scale (16.16) into rec.
   Returns true when the contact has been consumed by a hold, drag, or pinch gesture
   (so astra_input_router suppresses ordinary click activation). */
bool astra_gesture_process(astra_gesture_recognizer *rec, const astra_input_event *ev,
                        astra_fixed dpi_scale, astra_gesture_event *out_last);

/* Advance stationary hold timers to now_ms (call from host frame tick).
   Returns true if a hold gesture started. */
bool astra_gesture_tick(astra_gesture_recognizer *rec, uint32_t now_ms, astra_gesture_event *out_last);

/* Handle one host frame callback at now_ms: advance pending hold timers, step any bound scroll
   inertia animations, and reschedule the host frame requester while any hold or inertia remains active.
   Returns true if a hold fired or any bound inertia animation stepped. */
bool astra_gesture_on_frame(astra_gesture_recognizer *rec, uint32_t now_ms, astra_gesture_event *out_last);

/* Query the next pending hold deadline relative to now_ms so the host can schedule astra_window_request_frame.
   Returns true and writes *out_delay_ms when a stationary contact is awaiting hold recognition. */
bool astra_gesture_next_deadline_ms(const astra_gesture_recognizer *rec, uint32_t now_ms, uint32_t *out_delay_ms);

/* Cancel one contact cleanly by pointer_id without disturbing unrelated simultaneous contacts.
   Returns true if pointer_id was active and cancelled. */
bool astra_gesture_cancel_contact(astra_gesture_recognizer *rec, uint32_t pointer_id,
                               uint32_t now_ms, astra_gesture_event *out_last);

/* Return true if pointer_id is currently active and consumed by a hold, drag, or pinch. */
bool astra_gesture_contact_consumed(const astra_gesture_recognizer *rec, uint32_t pointer_id);

/* Attach rec to router so touch/pen hold, drag, and pinch gestures suppress ordinary click activation. */
void astra_gesture_attach_router(astra_gesture_recognizer *rec, astra_input_router *router);

/* Start a scroll inertia animation from start_pos with initial velocity_px_per_sec (16.16 DIPs/sec)
   and bounds [min_offset, max_offset]. */
void astra_scroll_inertia_start(astra_scroll_inertia *in, astra_fixed start_pos, astra_fixed velocity_px_per_sec,
                             astra_fixed min_offset, astra_fixed max_offset, uint32_t start_ms);

/* Step scroll inertia forward to now_ms, writing the updated position to *out_pos.
   Returns true while still animating (caller schedules next frame), false when settled. */
bool astra_scroll_inertia_step(astra_scroll_inertia *in, uint32_t now_ms, astra_fixed *out_pos);

/* Deterministically evaluate scroll inertia position at timestamp at_ms without mutating *in. */
astra_fixed astra_scroll_inertia_eval_at(const astra_scroll_inertia *in, uint32_t at_ms);

/* Immediately stop an active scroll inertia animation (e.g. on fresh touch down or cancel). */
void astra_scroll_inertia_stop(astra_scroll_inertia *in);

#ifdef __cplusplus
}
#endif
