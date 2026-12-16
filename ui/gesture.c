/* Astra UI: portable touch/pen gesture recognizer and scroll inertia with bounce. Portable. */
#include "gesture.h"
#include <stddef.h>

static int64_t iabs64(int64_t v) {
    return v < 0 ? -v : v;
}

static uint64_t isqrt64(uint64_t n) {
    if (n == 0u) return 0u;
    uint64_t x = n;
    uint64_t y = (x + 1u) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return x;
}

static astra_fixed sat_sub(astra_fixed a, astra_fixed b) {
    int64_t d = (int64_t)a - (int64_t)b;
    if (d > INT32_MAX) return INT32_MAX;
    if (d < INT32_MIN) return INT32_MIN;
    return (astra_fixed)d;
}

static bool ms_elapsed(uint32_t earlier, uint32_t later, uint32_t *out_dt) {
    uint32_t diff = (uint32_t)(later - earlier);
    if (diff >= 0x80000000u) {
        if (out_dt) *out_dt = 0u;
        return false;
    }
    if (out_dt) *out_dt = diff;
    return true;
}

static astra_fixed fixed_dist(astra_fixed x0, astra_fixed y0, astra_fixed x1, astra_fixed y1) {
    int64_t dx = (int64_t)x1 - (int64_t)x0;
    int64_t dy = (int64_t)y1 - (int64_t)y0;
    uint64_t adx = (dx < 0) ? (uint64_t)(-dx) : (uint64_t)dx;
    uint64_t ady = (dy < 0) ? (uint64_t)(-dy) : (uint64_t)dy;
    unsigned shift = 0u;
    if (adx > 0xB504F333ULL || ady > 0xB504F333ULL) {
        adx >>= 1;
        ady >>= 1;
        shift = 1u;
    }
    uint64_t d2 = adx * adx + ady * ady;
    uint64_t r = isqrt64(d2) << shift;
    return (r > (uint64_t)INT32_MAX) ? INT32_MAX : (astra_fixed)r;
}

static astra_fixed to_dip(astra_fixed dev_px, astra_fixed dpi_scale) {
    if (dpi_scale <= 0 || dpi_scale == ASTRA_ONE) return dev_px;
    int64_t num = (int64_t)dev_px * (int64_t)ASTRA_ONE;
    int64_t q = (num >= 0) ? ((num + dpi_scale / 2) / dpi_scale)
                           : ((num - dpi_scale / 2) / dpi_scale);
    if (q > INT32_MAX) return INT32_MAX;
    if (q < INT32_MIN) return INT32_MIN;
    return (astra_fixed)q;
}

static void emit_gesture(astra_gesture_recognizer *rec, const astra_gesture_event *ev, astra_gesture_event *out_last) {
    if (!ev) return;
    if (out_last) *out_last = *ev;
    if (rec && rec->callback) {
        rec->callback(ev, rec->callback_ctx);
    }
}

static astra_gesture_contact *find_gcontact(astra_gesture_recognizer *rec, uint32_t pointer_id) {
    if (!rec) return NULL;
    for (uint32_t i = 0u; i < ASTRA_GESTURE_MAX_CONTACTS; i++) {
        if (rec->contacts[i].active && rec->contacts[i].pointer_id == pointer_id) {
            return &rec->contacts[i];
        }
    }
    return NULL;
}

static astra_gesture_contact *alloc_gcontact(astra_gesture_recognizer *rec, uint32_t pointer_id) {
    astra_gesture_contact *ex = find_gcontact(rec, pointer_id);
    if (ex) return ex;
    for (uint32_t i = 0u; i < ASTRA_GESTURE_MAX_CONTACTS; i++) {
        if (!rec->contacts[i].active) {
            rec->contacts[i] = (astra_gesture_contact){ 0 };
            rec->contacts[i].active = true;
            rec->contacts[i].pointer_id = pointer_id;
            rec->active_count++;
            return &rec->contacts[i];
        }
    }
    return NULL;
}

static void free_gcontact(astra_gesture_recognizer *rec, astra_gesture_contact *c) {
    if (!rec || !c || !c->active) return;
    c->active = false;
    c->consumed = false;
    c->holding = false;
    c->dragging = false;
    if (rec->active_count > 0u) rec->active_count--;
}

static astra_gesture_contact *find_other_active(astra_gesture_recognizer *rec, uint32_t exclude_id) {
    for (uint32_t i = 0u; i < ASTRA_GESTURE_MAX_CONTACTS; i++) {
        if (rec->contacts[i].active && rec->contacts[i].pointer_id != exclude_id) {
            return &rec->contacts[i];
        }
    }
    return NULL;
}

void astra_gesture_init(astra_gesture_recognizer *rec, uint32_t double_tap_ms) {
    if (!rec) return;
    *rec = (astra_gesture_recognizer){ 0 };
    rec->tap_max_distance = 8 * ASTRA_ONE;
    rec->drag_threshold = 8 * ASTRA_ONE;
    rec->hold_ms = 500u;
    rec->double_tap_ms = (double_tap_ms > 0u) ? double_tap_ms : 500u;
    rec->pinch_scale = ASTRA_ONE;
}

void astra_gesture_set_callback(astra_gesture_recognizer *rec, astra_gesture_fn cb, ASTRA_CONTEXT void *ctx) {
    if (!rec) return;
    rec->callback = cb;
    rec->callback_ctx = ctx;
}

void astra_gesture_set_frame_requester(astra_gesture_recognizer *rec, astra_gesture_request_frame_fn fn, ASTRA_CONTEXT void *ctx) {
    if (!rec) return;
    rec->request_frame = fn;
    rec->request_frame_ctx = ctx;
}

void astra_gesture_bind_inertia(astra_gesture_recognizer *rec, astra_scroll_inertia *inertia_x, astra_scroll_inertia *inertia_y) {
    if (!rec) return;
    rec->inertia_x = inertia_x;
    rec->inertia_y = inertia_y;
}

static void gesture_stop_bound_inertia(astra_gesture_recognizer *rec) {
    if (!rec) return;
    if (rec->inertia_x && rec->inertia_x->active) {
        astra_scroll_inertia_stop(rec->inertia_x);
    }
    if (rec->inertia_y && rec->inertia_y->active) {
        astra_scroll_inertia_stop(rec->inertia_y);
    }
}

static void gesture_schedule_next_frame(const astra_gesture_recognizer *rec, uint32_t now_ms) {
    if (!rec || !rec->request_frame) return;
    bool inertia_active = (rec->inertia_x && rec->inertia_x->active) ||
                          (rec->inertia_y && rec->inertia_y->active);
    uint32_t hold_delay = 0u;
    bool has_hold = astra_gesture_next_deadline_ms(rec, now_ms, &hold_delay);
    if (inertia_active) {
        uint32_t delay = 16u;
        if (has_hold && hold_delay < delay) delay = hold_delay;
        (void)rec->request_frame(rec->request_frame_ctx, delay);
    } else if (has_hold) {
        (void)rec->request_frame(rec->request_frame_ctx, hold_delay);
    }
}

void astra_gesture_set_double_tap_ms(astra_gesture_recognizer *rec, uint32_t double_tap_ms) {
    if (!rec) return;
    rec->double_tap_ms = (double_tap_ms > 0u) ? double_tap_ms : 500u;
}

bool astra_gesture_contact_consumed(const astra_gesture_recognizer *rec, uint32_t pointer_id) {
    if (!rec) return false;
    for (uint32_t i = 0u; i < ASTRA_GESTURE_MAX_CONTACTS; i++) {
        if (rec->contacts[i].active && rec->contacts[i].pointer_id == pointer_id) {
            return rec->contacts[i].consumed;
        }
    }
    return false;
}

static void end_pinch(astra_gesture_recognizer *rec, uint32_t now_ms, astra_gesture_event *out_last) {
    if (!rec || !rec->pinch_active) return;
    astra_gesture_event ev = {
        .kind = ASTRA_GESTURE_PINCH_END,
        .pointer_id = rec->pinch_id_a,
        .secondary_id = rec->pinch_id_b,
        .x = rec->pinch_last_cx,
        .y = rec->pinch_last_cy,
        .total_dx = sat_sub(rec->pinch_last_cx, rec->pinch_start_cx),
        .total_dy = sat_sub(rec->pinch_last_cy, rec->pinch_start_cy),
        .scale = rec->pinch_scale,
        .delta_scale = ASTRA_ONE,
        .timestamp_ms = now_ms,
    };
    rec->pinch_active = false;
    rec->pinch_id_a = 0u;
    rec->pinch_id_b = 0u;
    rec->pinch_scale = ASTRA_ONE;
    emit_gesture(rec, &ev, out_last);
}

bool astra_gesture_cancel_contact(astra_gesture_recognizer *rec, uint32_t pointer_id,
                               uint32_t now_ms, astra_gesture_event *out_last) {
    if (out_last) *out_last = (astra_gesture_event){ 0 };
    if (!rec) return false;
    astra_gesture_contact *c = find_gcontact(rec, pointer_id);
    if (!c) return false;

    if (rec->pinch_active && (rec->pinch_id_a == pointer_id || rec->pinch_id_b == pointer_id)) {
        end_pinch(rec, now_ms, out_last);
    }
    if (c->holding) {
        astra_gesture_event hev = {
            .kind = ASTRA_GESTURE_HOLD_CANCEL,
            .pointer_id = pointer_id,
            .x = c->last_x,
            .y = c->last_y,
            .scale = ASTRA_ONE,
            .delta_scale = ASTRA_ONE,
            .timestamp_ms = now_ms,
        };
        emit_gesture(rec, &hev, out_last);
    }
    astra_gesture_event cev = {
        .kind = ASTRA_GESTURE_CANCEL,
        .pointer_id = pointer_id,
        .x = c->last_x,
        .y = c->last_y,
        .scale = ASTRA_ONE,
        .delta_scale = ASTRA_ONE,
        .timestamp_ms = now_ms,
    };
    free_gcontact(rec, c);
    emit_gesture(rec, &cev, out_last);
    return true;
}

bool astra_gesture_next_deadline_ms(const astra_gesture_recognizer *rec, uint32_t now_ms, uint32_t *out_delay_ms) {
    if (out_delay_ms) *out_delay_ms = 0u;
    if (!rec || rec->pinch_active || rec->hold_ms == 0u) return false;
    bool found = false;
    uint32_t best = 0xFFFFFFFFu;
    for (uint32_t i = 0u; i < ASTRA_GESTURE_MAX_CONTACTS; i++) {
        const astra_gesture_contact *c = &rec->contacts[i];
        if (!c->active || c->consumed || c->holding || c->dragging || c->down_ms == 0u) continue;
        uint32_t elapsed = 0u;
        (void)ms_elapsed(c->down_ms, now_ms, &elapsed);
        uint32_t rem = (elapsed >= rec->hold_ms) ? 0u : (rec->hold_ms - elapsed);
        if (!found || rem < best) {
            best = rem;
            found = true;
        }
    }
    if (found && out_delay_ms) *out_delay_ms = best;
    return found;
}

bool astra_gesture_tick(astra_gesture_recognizer *rec, uint32_t now_ms, astra_gesture_event *out_last) {
    if (out_last) *out_last = (astra_gesture_event){ 0 };
    if (!rec || rec->pinch_active || rec->hold_ms == 0u) return false;
    bool fired = false;
    for (uint32_t i = 0u; i < ASTRA_GESTURE_MAX_CONTACTS; i++) {
        astra_gesture_contact *c = &rec->contacts[i];
        if (!c->active || c->consumed || c->holding || c->dragging || c->down_ms == 0u) continue;
        uint32_t elapsed = 0u;
        if (ms_elapsed(c->down_ms, now_ms, &elapsed) && elapsed >= rec->hold_ms) {
            c->holding = true;
            c->consumed = true;
            if (rec->attached_router && rec->suppress_contact_fn) {
                rec->suppress_contact_fn(rec->attached_router, c->pointer_id);
            }
            astra_gesture_event ev = {
                .kind = ASTRA_GESTURE_HOLD_START,
                .pointer_id = c->pointer_id,
                .x = c->last_x,
                .y = c->last_y,
                .scale = ASTRA_ONE,
                .delta_scale = ASTRA_ONE,
                .timestamp_ms = now_ms,
            };
            emit_gesture(rec, &ev, out_last);
            fired = true;
        }
    }
    return fired;
}

bool astra_gesture_on_frame(astra_gesture_recognizer *rec, uint32_t now_ms, astra_gesture_event *out_last) {
    if (!rec) return false;
    bool progressed = astra_gesture_tick(rec, now_ms, out_last);
    if (rec->inertia_x && rec->inertia_x->active) {
        (void)astra_scroll_inertia_step(rec->inertia_x, now_ms, NULL);
        progressed = true;
    }
    if (rec->inertia_y && rec->inertia_y->active) {
        (void)astra_scroll_inertia_step(rec->inertia_y, now_ms, NULL);
        progressed = true;
    }
    gesture_schedule_next_frame(rec, now_ms);
    return progressed;
}

bool astra_gesture_process(astra_gesture_recognizer *rec, const astra_input_event *ev,
                        astra_fixed dpi_scale, astra_gesture_event *out_last) {
    if (out_last) *out_last = (astra_gesture_event){ 0 };
    if (!rec || !ev) return false;

    astra_fixed x = to_dip(ev->dev_x, dpi_scale);
    astra_fixed y = to_dip(ev->dev_y, dpi_scale);
    uint32_t t = ev->timestamp_ms;

    if (ev->kind == ASTRA_INPUT_POINTER_WHEEL) {
        gesture_stop_bound_inertia(rec);
        return false;
    }

    if (ev->kind == ASTRA_INPUT_POINTER_CANCEL) {
        gesture_stop_bound_inertia(rec);
        (void)astra_gesture_cancel_contact(rec, ev->pointer_id, t, out_last);
        return false;
    }

    if (ev->kind == ASTRA_INPUT_POINTER_DOWN) {
        gesture_stop_bound_inertia(rec);
        if (ev->device == ASTRA_DEVICE_MOUSE) {
            return false;
        }
        astra_gesture_contact *c = alloc_gcontact(rec, ev->pointer_id);
        if (!c) return false;
        c->device = ev->device;
        c->start_x = c->last_x = x;
        c->start_y = c->last_y = y;
        c->vel_x = c->vel_y = 0;
        c->down_ms = t;
        c->last_ms = t;

        /* Two simultaneous contacts initiate a pinch gesture and consume both contacts. */
        if (rec->active_count == 2u && !rec->pinch_active) {
            astra_gesture_contact *other = find_other_active(rec, ev->pointer_id);
            if (other) {
                if (other->holding) {
                    other->holding = false;
                    astra_gesture_event hev = {
                        .kind = ASTRA_GESTURE_HOLD_CANCEL,
                        .pointer_id = other->pointer_id,
                        .x = other->last_x,
                        .y = other->last_y,
                        .scale = ASTRA_ONE,
                        .delta_scale = ASTRA_ONE,
                        .timestamp_ms = t,
                    };
                    emit_gesture(rec, &hev, out_last);
                }
                if (other->dragging) {
                    other->dragging = false;
                    astra_gesture_event dev = {
                        .kind = ASTRA_GESTURE_DRAG_END,
                        .pointer_id = other->pointer_id,
                        .x = other->last_x,
                        .y = other->last_y,
                        .total_dx = sat_sub(other->last_x, other->start_x),
                        .total_dy = sat_sub(other->last_y, other->start_y),
                        .scale = ASTRA_ONE,
                        .delta_scale = ASTRA_ONE,
                        .velocity_x = other->vel_x,
                        .velocity_y = other->vel_y,
                        .timestamp_ms = t,
                    };
                    emit_gesture(rec, &dev, out_last);
                }
                other->consumed = true;
                c->consumed = true;
                astra_fixed dist = fixed_dist(other->last_x, other->last_y, c->last_x, c->last_y);
                if (dist < ASTRA_ONE) dist = ASTRA_ONE;
                astra_fixed cx = (astra_fixed)(((int64_t)other->last_x + (int64_t)c->last_x) / 2);
                astra_fixed cy = (astra_fixed)(((int64_t)other->last_y + (int64_t)c->last_y) / 2);
                rec->pinch_active = true;
                rec->pinch_id_a = other->pointer_id;
                rec->pinch_id_b = c->pointer_id;
                rec->pinch_init_dist = dist;
                rec->pinch_last_dist = dist;
                rec->pinch_start_cx = rec->pinch_last_cx = cx;
                rec->pinch_start_cy = rec->pinch_last_cy = cy;
                rec->pinch_scale = ASTRA_ONE;
                astra_gesture_event pev = {
                    .kind = ASTRA_GESTURE_PINCH_START,
                    .pointer_id = rec->pinch_id_a,
                    .secondary_id = rec->pinch_id_b,
                    .x = cx,
                    .y = cy,
                    .scale = ASTRA_ONE,
                    .delta_scale = ASTRA_ONE,
                    .timestamp_ms = t,
                };
                emit_gesture(rec, &pev, out_last);
                return true;
            }
        }
        gesture_schedule_next_frame(rec, t);
        return c->consumed;
    }

    if (ev->kind == ASTRA_INPUT_POINTER_MOVE) {
        astra_gesture_contact *c = find_gcontact(rec, ev->pointer_id);
        if (!c) return false;
        astra_fixed dx = sat_sub(x, c->last_x);
        astra_fixed dy = sat_sub(y, c->last_y);
        uint32_t dt = 0u;
        (void)ms_elapsed(c->last_ms, t, &dt);
        if (dt > 0u) {
            int64_t vx = ((int64_t)dx * 1000) / (int64_t)dt;
            int64_t vy = ((int64_t)dy * 1000) / (int64_t)dt;
            if (vx > INT32_MAX) vx = INT32_MAX;
            if (vx < INT32_MIN) vx = INT32_MIN;
            if (vy > INT32_MAX) vy = INT32_MAX;
            if (vy < INT32_MIN) vy = INT32_MIN;
            /* Exponential smoothing (3/4 new + 1/4 old) in integer arithmetic. */
            c->vel_x = (astra_fixed)(((int64_t)c->vel_x + 3 * vx) / 4);
            c->vel_y = (astra_fixed)(((int64_t)c->vel_y + 3 * vy) / 4);
        }
        c->last_x = x;
        c->last_y = y;
        c->last_ms = t;

        if (rec->pinch_active && (ev->pointer_id == rec->pinch_id_a || ev->pointer_id == rec->pinch_id_b)) {
            astra_gesture_contact *ca = find_gcontact(rec, rec->pinch_id_a);
            astra_gesture_contact *cb = find_gcontact(rec, rec->pinch_id_b);
            if (ca && cb) {
                astra_fixed dist = fixed_dist(ca->last_x, ca->last_y, cb->last_x, cb->last_y);
                if (dist < ASTRA_ONE) dist = ASTRA_ONE;
                astra_fixed cx = (astra_fixed)(((int64_t)ca->last_x + (int64_t)cb->last_x) / 2);
                astra_fixed cy = (astra_fixed)(((int64_t)ca->last_y + (int64_t)cb->last_y) / 2);
                int64_t sc64 = ((int64_t)dist * (int64_t)ASTRA_ONE) / (int64_t)rec->pinch_init_dist;
                int64_t dsc64 = ((int64_t)dist * (int64_t)ASTRA_ONE) / (int64_t)rec->pinch_last_dist;
                astra_fixed sc = (sc64 > INT32_MAX) ? INT32_MAX : (astra_fixed)sc64;
                astra_fixed dsc = (dsc64 > INT32_MAX) ? INT32_MAX : (astra_fixed)dsc64;
                astra_gesture_event pev = {
                    .kind = ASTRA_GESTURE_PINCH_DELTA,
                    .pointer_id = rec->pinch_id_a,
                    .secondary_id = rec->pinch_id_b,
                    .x = cx,
                    .y = cy,
                    .dx = sat_sub(cx, rec->pinch_last_cx),
                    .dy = sat_sub(cy, rec->pinch_last_cy),
                    .total_dx = sat_sub(cx, rec->pinch_start_cx),
                    .total_dy = sat_sub(cy, rec->pinch_start_cy),
                    .scale = sc,
                    .delta_scale = dsc,
                    .timestamp_ms = t,
                };
                rec->pinch_last_dist = dist;
                rec->pinch_last_cx = cx;
                rec->pinch_last_cy = cy;
                rec->pinch_scale = sc;
                emit_gesture(rec, &pev, out_last);
                return true;
            }
        }

        if (!c->dragging) {
            astra_fixed moved = fixed_dist(c->start_x, c->start_y, x, y);
            if (moved >= rec->drag_threshold) {
                if (c->holding) {
                    c->holding = false;
                    astra_gesture_event hev = {
                        .kind = ASTRA_GESTURE_HOLD_CANCEL,
                        .pointer_id = c->pointer_id,
                        .x = x,
                        .y = y,
                        .scale = ASTRA_ONE,
                        .delta_scale = ASTRA_ONE,
                        .timestamp_ms = t,
                    };
                    emit_gesture(rec, &hev, out_last);
                }
                c->dragging = true;
                c->consumed = true;
                astra_gesture_event dev = {
                    .kind = ASTRA_GESTURE_DRAG_START,
                    .pointer_id = c->pointer_id,
                    .x = x,
                    .y = y,
                    .dx = sat_sub(x, c->start_x),
                    .dy = sat_sub(y, c->start_y),
                    .total_dx = sat_sub(x, c->start_x),
                    .total_dy = sat_sub(y, c->start_y),
                    .scale = ASTRA_ONE,
                    .delta_scale = ASTRA_ONE,
                    .velocity_x = c->vel_x,
                    .velocity_y = c->vel_y,
                    .timestamp_ms = t,
                };
                emit_gesture(rec, &dev, out_last);
                return true;
            }
        }
        if (c->dragging && (dx != 0 || dy != 0)) {
            astra_gesture_event dev = {
                .kind = ASTRA_GESTURE_DRAG_DELTA,
                .pointer_id = c->pointer_id,
                .x = x,
                .y = y,
                .dx = dx,
                .dy = dy,
                .total_dx = sat_sub(x, c->start_x),
                .total_dy = sat_sub(y, c->start_y),
                .scale = ASTRA_ONE,
                .delta_scale = ASTRA_ONE,
                .velocity_x = c->vel_x,
                .velocity_y = c->vel_y,
                .timestamp_ms = t,
            };
            emit_gesture(rec, &dev, out_last);
            return true;
        }
        /* Check stationary hold on move too when caller didn't tick separately. */
        uint32_t hold_elapsed = 0u;
        if (!c->consumed && !c->holding && !c->dragging && c->down_ms != 0u &&
            ms_elapsed(c->down_ms, t, &hold_elapsed) && hold_elapsed >= rec->hold_ms) {
            c->holding = true;
            c->consumed = true;
            if (rec->attached_router && rec->suppress_contact_fn) {
                rec->suppress_contact_fn(rec->attached_router, c->pointer_id);
            }
            astra_gesture_event hev = {
                .kind = ASTRA_GESTURE_HOLD_START,
                .pointer_id = c->pointer_id,
                .x = x,
                .y = y,
                .scale = ASTRA_ONE,
                .delta_scale = ASTRA_ONE,
                .timestamp_ms = t,
            };
            emit_gesture(rec, &hev, out_last);
            return true;
        }
        return c->consumed;
    }

    if (ev->kind == ASTRA_INPUT_POINTER_UP) {
        astra_gesture_contact *c = find_gcontact(rec, ev->pointer_id);
        if (!c) return false;
        bool was_consumed = c->consumed;
        bool was_holding = c->holding;
        bool was_dragging = c->dragging;
        astra_fixed sx = c->start_x, sy = c->start_y;
        astra_fixed vx = c->vel_x, vy = c->vel_y;
        uint32_t down_ms = c->down_ms;
        uint32_t last_ms = c->last_ms;

        if (rec->pinch_active && (ev->pointer_id == rec->pinch_id_a || ev->pointer_id == rec->pinch_id_b)) {
            end_pinch(rec, t, out_last);
            free_gcontact(rec, c);
            return true;
        }

        free_gcontact(rec, c);

        if (was_holding) {
            astra_gesture_event hev = {
                .kind = ASTRA_GESTURE_HOLD_END,
                .pointer_id = ev->pointer_id,
                .x = x,
                .y = y,
                .scale = ASTRA_ONE,
                .delta_scale = ASTRA_ONE,
                .timestamp_ms = t,
            };
            emit_gesture(rec, &hev, out_last);
            return true;
        }
        if (was_dragging) {
            /* Zero release velocity if the contact paused stationary before lifting so it does not fling. */
            uint32_t pause_dt = 0u;
            if (last_ms != 0u && ms_elapsed(last_ms, t, &pause_dt) && pause_dt >= 100u) {
                vx = 0;
                vy = 0;
            }
            astra_gesture_event dev = {
                .kind = ASTRA_GESTURE_DRAG_END,
                .pointer_id = ev->pointer_id,
                .x = x,
                .y = y,
                .total_dx = sat_sub(x, sx),
                .total_dy = sat_sub(y, sy),
                .scale = ASTRA_ONE,
                .delta_scale = ASTRA_ONE,
                .velocity_x = vx,
                .velocity_y = vy,
                .timestamp_ms = t,
            };
            emit_gesture(rec, &dev, out_last);
            gesture_schedule_next_frame(rec, t);
            return true;
        }
        if (was_consumed) {
            return true;
        }

        astra_fixed dist = fixed_dist(sx, sy, x, y);
        uint32_t held_dt = 0u;
        bool held_too_long = (down_ms != 0u && ms_elapsed(down_ms, t, &held_dt) && held_dt >= rec->hold_ms);
        if (dist <= rec->tap_max_distance && !held_too_long) {
            uint32_t tap_dt = 0u;
            bool is_double = rec->has_last_tap &&
                             ms_elapsed(rec->last_tap_ms, t, &tap_dt) &&
                             tap_dt <= rec->double_tap_ms &&
                             fixed_dist(rec->last_tap_x, rec->last_tap_y, x, y) <= rec->tap_max_distance;
            astra_gesture_event tev = {
                .kind = is_double ? ASTRA_GESTURE_DOUBLE_TAP : ASTRA_GESTURE_TAP,
                .pointer_id = ev->pointer_id,
                .x = x,
                .y = y,
                .scale = ASTRA_ONE,
                .delta_scale = ASTRA_ONE,
                .timestamp_ms = t,
            };
            if (is_double) {
                rec->has_last_tap = false;
            } else {
                rec->has_last_tap = true;
                rec->last_tap_x = x;
                rec->last_tap_y = y;
                rec->last_tap_ms = t;
            }
            emit_gesture(rec, &tev, out_last);
        }
        return false;
    }

    return false;
}

static bool gesture_router_hook(ASTRA_CONTEXT void *gesture_ctx, const astra_input_event *ev, astra_fixed dpi_scale) {
    astra_gesture_recognizer *rec = (astra_gesture_recognizer *)gesture_ctx;
    if (!rec || !ev) return false;
    return astra_gesture_process(rec, ev, dpi_scale, NULL);
}

static void gesture_router_cancel_hook(ASTRA_CONTEXT void *gesture_ctx, uint32_t pointer_id, uint32_t now_ms) {
    astra_gesture_recognizer *rec = (astra_gesture_recognizer *)gesture_ctx;
    if (!rec) return;
    (void)astra_gesture_cancel_contact(rec, pointer_id, now_ms, NULL);
}

static void gesture_suppress_router_contact(astra_input_router *router, uint32_t pointer_id) {
    if (!router) return;
    for (uint32_t i = 0u; i < ASTRA_INPUT_MAX_CONTACTS; i++) {
        if (router->contacts[i].active && router->contacts[i].pointer_id == pointer_id) {
            router->contacts[i].custom_consumed = true;
            router->contacts[i].pointer_over = false;
            return;
        }
    }
}

void astra_gesture_attach_router(astra_gesture_recognizer *rec, astra_input_router *router) {
    if (!router) return;
    if (!rec) {
        router->gesture_hook = NULL;
        router->gesture_cancel_hook = NULL;
        router->gesture_ctx = NULL;
        return;
    }
    rec->attached_router = router;
    rec->suppress_contact_fn = gesture_suppress_router_contact;
    router->gesture_hook = gesture_router_hook;
    router->gesture_cancel_hook = gesture_router_cancel_hook;
    router->gesture_ctx = rec;
}

/* Scroll inertia & over-scroll bounce in pure 64-bit integer fixed-point (zero floating point).
   Free-scroll deceleration matches WinUI 3 InertiaTranslationBehavior.DesiredDeceleration
   (0.002 DIP/ms^2 = 2000 DIP/s^2 = 2 DIP/s per ms).
   Over-scroll bounce applies a critically damped spring back to [min_offset, max_offset]. */
void astra_scroll_inertia_start(astra_scroll_inertia *in, astra_fixed start_pos, astra_fixed velocity_px_per_sec,
                             astra_fixed min_offset, astra_fixed max_offset, uint32_t start_ms) {
    if (!in) return;
    if (max_offset < min_offset) {
        astra_fixed tmp = min_offset;
        min_offset = max_offset;
        max_offset = tmp;
    }
    *in = (astra_scroll_inertia){
        .active = true,
        .pos = start_pos,
        .velocity = velocity_px_per_sec,
        .min_offset = min_offset,
        .max_offset = max_offset,
        .start_ms = start_ms,
        .last_ms = start_ms,
        .bounced = (start_pos < min_offset || start_pos > max_offset),
    };
}

static void inertia_advance_ms(astra_scroll_inertia *in, uint32_t steps_ms) {
    /* Cap single jump to 10 seconds to prevent pathological wrap loops. */
    if (steps_ms > 10000u) steps_ms = 10000u;
    int64_t pos = (int64_t)in->pos;
    int64_t vel = (int64_t)in->velocity;
    int64_t lo = (int64_t)in->min_offset;
    int64_t hi = (int64_t)in->max_offset;
    const int64_t stop_vel = 4 * ASTRA_ONE;   /* 4 DIPs/sec settle threshold */
    const int64_t stop_eps = ASTRA_ONE / 16;  /* 1/16 DIP boundary settle threshold */
    const int64_t decel_per_ms = 2 * ASTRA_ONE; /* 2000 DIP/s^2 = 2 DIP/s per ms */

    for (uint32_t ms = 0u; ms < steps_ms; ms++) {
        if (pos < lo || pos > hi) {
            bool was_high = (pos > hi);
            /* Integrate position over 1 ms: pos += vel / 1000. */
            pos += (vel >= 0) ? ((vel + 500) / 1000) : ((vel - 500) / 1000);
            in->bounced = true;
            int64_t bound = was_high ? hi : lo;
            if ((was_high && pos <= hi) || (!was_high && pos >= lo)) {
                /* Clean settle on return crossing (matches WinUI 3 InteractionTracker, no reverse undershoot). */
                pos = bound;
                vel = 0;
                in->active = false;
                break;
            }
            int64_t disp = pos - bound; /* signed excursion outside bound */
            /* Bounce spring calibrated to WinUI 3 InteractionTracker over-scroll:
               k = 170 / s^2, c = 19 / s (zeta ~ 0.73).
               Per 1 ms: dv = (-170 * disp - 19 * vel) / 1000. */
            int64_t accel = (-170 * disp - 19 * vel) / 1000;
            vel += accel;
            if (iabs64(disp) <= stop_eps && iabs64(vel) <= stop_vel) {
                pos = bound;
                vel = 0;
                in->active = false;
                break;
            }
        } else {
            /* Free-scroll constant deceleration (2000 DIP/s^2) with trapezoidal 1 ms integration. */
            int64_t next_vel = vel;
            if (next_vel > decel_per_ms) {
                next_vel -= decel_per_ms;
            } else if (next_vel < -decel_per_ms) {
                next_vel += decel_per_ms;
            } else {
                next_vel = 0;
            }
            int64_t avg_vel = (vel + next_vel) / 2;
            pos += (avg_vel >= 0) ? ((avg_vel + 500) / 1000) : ((avg_vel - 500) / 1000);
            vel = next_vel;
            if (pos < lo || pos > hi) {
                in->bounced = true;
            } else if (iabs64(vel) <= stop_vel) {
                vel = 0;
                in->active = false;
                break;
            }
        }
    }

    if (pos > INT32_MAX) pos = INT32_MAX;
    if (pos < INT32_MIN) pos = INT32_MIN;
    if (vel > INT32_MAX) vel = INT32_MAX;
    if (vel < INT32_MIN) vel = INT32_MIN;
    in->pos = (astra_fixed)pos;
    in->velocity = (astra_fixed)vel;
}

bool astra_scroll_inertia_step(astra_scroll_inertia *in, uint32_t now_ms, astra_fixed *out_pos) {
    if (!in) {
        if (out_pos) *out_pos = 0;
        return false;
    }
    uint32_t dt = 0u;
    if (in->active && ms_elapsed(in->last_ms, now_ms, &dt) && dt > 0u) {
        inertia_advance_ms(in, dt);
        in->last_ms = now_ms;
    }
    if (out_pos) *out_pos = in->pos;
    return in->active;
}

astra_fixed astra_scroll_inertia_eval_at(const astra_scroll_inertia *in, uint32_t at_ms) {
    if (!in) return 0;
    astra_scroll_inertia copy = *in;
    astra_fixed pos = copy.pos;
    (void)astra_scroll_inertia_step(&copy, at_ms, &pos);
    return pos;
}

void astra_scroll_inertia_stop(astra_scroll_inertia *in) {
    if (!in) return;
    in->active = false;
    in->velocity = 0;
}
