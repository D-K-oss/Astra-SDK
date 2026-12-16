/* Astra UI: fixed-point animation curves, keyframe tracks and brush transitions. Portable. */
#include "animate.h"

uint32_t astra_anim_elapsed_ms(uint32_t start_ms, uint32_t now_ms) {
    uint32_t delta = now_ms - start_ms;
    if (delta >= 0x80000000u) return 0u;
    return delta;
}

/* Solve B_x(u) = num / den in Q30 [0, 2^30] with Q30 control points and return B_y(u) in Q30. */
int64_t astra_spline_eval_q30_ratio(int64_t x1_q30, int64_t y1_q30, int64_t x2_q30, int64_t y2_q30,
                                 uint32_t num, uint32_t den) {
    const int64_t q30 = 1LL << 30;
    if (den == 0u || num >= den) return q30;
    if (num == 0u) return 0;

    int64_t cx1 = x1_q30 < 0 ? 0 : (x1_q30 > q30 ? q30 : x1_q30);
    int64_t cx2 = x2_q30 < 0 ? 0 : (x2_q30 > q30 ? q30 : x2_q30);

    /* Fast path for exact linear identity spline. */
    if (cx1 == y1_q30 && cx2 == y2_q30) {
        return (int64_t)((((uint64_t)num << 30) + ((uint64_t)den >> 1)) / (uint64_t)den);
    }

    uint64_t target = (((uint64_t)num << 30) + ((uint64_t)den >> 1)) / (uint64_t)den;
    if (target >= (uint64_t)q30) return q30;

    uint64_t lo = 0;
    uint64_t hi = (uint64_t)q30;
    for (int i = 0; i < 30; i++) {
        uint64_t u = (lo + hi) >> 1;
        uint64_t om = (uint64_t)q30 - u;
        uint64_t u2 = (u * u) >> 30;
        uint64_t u3 = (u2 * u) >> 30;
        uint64_t om2 = (om * om) >> 30;
        uint64_t c1 = 3ULL * ((om2 * u) >> 30);
        uint64_t c2 = 3ULL * ((om * u2) >> 30);
        uint64_t bx = ((c1 * (uint64_t)cx1 + (1ULL << 29)) >> 30)
                    + ((c2 * (uint64_t)cx2 + (1ULL << 29)) >> 30)
                    + u3;
        if (bx < target) {
            lo = u;
        } else {
            hi = u;
        }
    }

    uint64_t u = (lo + hi) >> 1;
    uint64_t om = (uint64_t)q30 - u;
    uint64_t u2 = (u * u) >> 30;
    uint64_t u3 = (u2 * u) >> 30;
    uint64_t om2 = (om * om) >> 30;
    uint64_t c1 = 3ULL * ((om2 * u) >> 30);
    uint64_t c2 = 3ULL * ((om * u2) >> 30);
    int64_t p1 = (y1_q30 >= 0) ? (int64_t)((c1 * (uint64_t)y1_q30 + (1ULL << 29)) >> 30)
                               : -(int64_t)((c1 * (uint64_t)(-y1_q30) + (1ULL << 29)) >> 30);
    int64_t p2 = (y2_q30 >= 0) ? (int64_t)((c2 * (uint64_t)y2_q30 + (1ULL << 29)) >> 30)
                               : -(int64_t)((c2 * (uint64_t)(-y2_q30) + (1ULL << 29)) >> 30);
    return p1 + p2 + (int64_t)u3;
}

static int64_t spline_eval_q30(astra_fixed x1, astra_fixed y1, astra_fixed x2, astra_fixed y2, uint32_t num, uint32_t den) {
    return astra_spline_eval_q30_ratio((int64_t)x1 << 14, (int64_t)y1 << 14, (int64_t)x2 << 14, (int64_t)y2 << 14, num, den);
}

astra_fixed astra_lerp_fixed_q30(astra_fixed from, astra_fixed to, int64_t progress_q30) {
    const int64_t q30 = 1LL << 30;
    if (progress_q30 <= 0) return from;
    if (progress_q30 >= q30) return to;
    int64_t delta = (int64_t)to - (int64_t)from;
    bool neg = delta < 0;
    uint64_t mag = neg ? (uint64_t)(-delta) : (uint64_t)delta;
    uint64_t pq = (uint64_t)progress_q30;
    /* Split mag * pq / 2^30 cleanly so full int32_t span cannot overflow uint64_t. */
    uint64_t hi_part = (mag >> 16) * pq;
    uint64_t lo_part = (mag & 0xFFFFULL) * pq;
    uint64_t total_shifted = (hi_part >> 14) + ((((hi_part & 0x3FFFULL) << 16) + lo_part + (1ULL << 29)) >> 30);
    int64_t step = neg ? -(int64_t)total_shifted : (int64_t)total_shifted;
    return (astra_fixed)((int64_t)from + step);
}

static astra_fixed lerp_fixed_q30(astra_fixed from, astra_fixed to, int64_t progress_q30) {
    return astra_lerp_fixed_q30(from, to, progress_q30);
}

astra_fixed astra_spline_eval_ratio(astra_fixed x1, astra_fixed y1, astra_fixed x2, astra_fixed y2, uint32_t num, uint32_t den) {
    int64_t by_q30 = spline_eval_q30(x1, y1, x2, y2, num, den);
    if (by_q30 >= 0) {
        return (astra_fixed)((by_q30 + (1LL << 13)) >> 14);
    }
    return (astra_fixed)-((-by_q30 + (1LL << 13)) >> 14);
}

astra_fixed astra_spline_lerp_fixed_ratio(astra_fixed from, astra_fixed to, astra_fixed x1, astra_fixed y1, astra_fixed x2, astra_fixed y2,
                                    uint32_t num, uint32_t den) {
    int64_t pq = spline_eval_q30(x1, y1, x2, y2, num, den);
    return lerp_fixed_q30(from, to, pq);
}

astra_fixed astra_spline_eval(astra_fixed x1, astra_fixed y1, astra_fixed x2, astra_fixed y2, astra_fixed t) {
    if (t <= 0) return 0;
    if (t >= ASTRA_ONE) return ASTRA_ONE;
    return astra_spline_eval_ratio(x1, y1, x2, y2, (uint32_t)t, (uint32_t)ASTRA_ONE);
}

astra_fixed astra_lerp_fixed_ratio(astra_fixed from, astra_fixed to, uint32_t num, uint32_t den) {
    if (den == 0u || num >= den) return to;
    if (num == 0u) return from;
    int64_t delta = (int64_t)to - (int64_t)from;
    bool neg = delta < 0;
    uint64_t mag = neg ? (uint64_t)(-delta) : (uint64_t)delta;
    uint64_t n = (uint64_t)num;
    uint64_t d = (uint64_t)den;
    while (n > 0u && mag > (UINT64_MAX - d) / n) {
        n >>= 1;
        d >>= 1;
        if (d == 0u) return to;
    }
    uint64_t step_u = (mag * n + (d >> 1)) / d;
    int64_t step = neg ? -(int64_t)step_u : (int64_t)step_u;
    return (astra_fixed)((int64_t)from + step);
}

astra_fixed astra_lerp_fixed(astra_fixed from, astra_fixed to, astra_fixed progress) {
    if (progress <= 0) return from;
    if (progress >= ASTRA_ONE) return to;
    return astra_lerp_fixed_ratio(from, to, (uint32_t)progress, (uint32_t)ASTRA_ONE);
}

static uint32_t lerp_chan_ratio(uint32_t c0, uint32_t c1, uint32_t num, uint32_t den) {
    int64_t delta = (int64_t)c1 - (int64_t)c0;
    int64_t prod = delta * (int64_t)num;
    int64_t half = (int64_t)(den >> 1);
    int64_t step = prod >= 0 ? (prod + half) / (int64_t)den : (prod - half) / (int64_t)den;
    int64_t v = (int64_t)c0 + step;
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return (uint32_t)v;
}

uint32_t astra_lerp_argb_ratio(uint32_t from_argb, uint32_t to_argb, uint32_t num, uint32_t den) {
    if (den == 0u || num >= den) return to_argb;
    if (num == 0u) return from_argb;
    uint32_t a = lerp_chan_ratio((from_argb >> 24) & 0xFFu, (to_argb >> 24) & 0xFFu, num, den);
    uint32_t r = lerp_chan_ratio((from_argb >> 16) & 0xFFu, (to_argb >> 16) & 0xFFu, num, den);
    uint32_t g = lerp_chan_ratio((from_argb >> 8) & 0xFFu, (to_argb >> 8) & 0xFFu, num, den);
    uint32_t b = lerp_chan_ratio(from_argb & 0xFFu, to_argb & 0xFFu, num, den);
    return (a << 24) | (r << 16) | (g << 8) | b;
}

uint32_t astra_lerp_argb(uint32_t from_argb, uint32_t to_argb, astra_fixed progress) {
    if (progress <= 0) return from_argb;
    if (progress >= ASTRA_ONE) return to_argb;
    return astra_lerp_argb_ratio(from_argb, to_argb, (uint32_t)progress, (uint32_t)ASTRA_ONE);
}

uint32_t astra_template_value_to_argb(const astra_template_value *val, const astra_palette *palette) {
    if (!val || !palette) return 0u;
    if (val->kind == ASTRA_TVAL_COLOR) {
        if (palette->theme == ASTRA_DARK) return (uint32_t)val->a;
        if (palette->theme == ASTRA_LIGHT) return (uint32_t)val->b;
        if (val->d >= 0 && val->d < ASTRA_SLOT_COUNT) return palette->slot[val->d];
        return (uint32_t)val->c;
    }
    if (val->kind == ASTRA_TVAL_BRUSH) {
        if (val->a >= 0 && val->a < ASTRA_BRUSH_COUNT) {
            return astra_brush_over(palette, (enum astra_brush_id)val->a, 0, ASTRA_ONE, ASTRA_ONE);
        }
    }
    return 0u;
}

astra_fixed astra_template_value_to_fixed(const astra_template_value *val, const astra_palette *palette, astra_fixed fallback) {
    if (!val) return fallback;
    if (val->kind == ASTRA_TVAL_FIXED) return val->a;
    if (val->kind == ASTRA_TVAL_THEME_VALUE && palette) {
        if (val->a >= 0 && val->a < ASTRA_VALUE_COUNT) {
            return astra_value(palette, (enum astra_value_id)val->a)[0];
        }
    }
    if (val->kind == ASTRA_TVAL_INT) return (astra_fixed)((int64_t)val->a * (int64_t)ASTRA_ONE);
    return fallback;
}

uint32_t astra_anim_duration_ms(const astra_template_anim *anim, const astra_template_keyframe *keyframes) {
    if (!anim) return 0u;
    switch (anim->kind) {
    case ASTRA_ANIM_DOUBLE:
        return anim->duration_ms;
    case ASTRA_ANIM_OBJECT_KEYFRAMES:
    case ASTRA_ANIM_DOUBLE_KEYFRAMES:
    case ASTRA_ANIM_COLOR_KEYFRAMES: {
        uint32_t max_t = 0u;
        if (keyframes) {
            for (uint16_t i = 0; i < anim->kf_count; i++) {
                uint32_t kt = keyframes[anim->kf_start + i].key_time_ms;
                if (kt > max_t) max_t = kt;
            }
        }
        return max_t;
    }
    case ASTRA_ANIM_REPOSITION_THEME:
        return anim->duration_ms ? anim->duration_ms : ASTRA_REPOSITION_DURATION_MS;
    case ASTRA_ANIM_FADE_IN_THEME:
        return anim->duration_ms ? anim->duration_ms : ASTRA_FADE_IN_DURATION_MS;
    case ASTRA_ANIM_FADE_OUT_THEME:
        return anim->duration_ms ? anim->duration_ms : ASTRA_FADE_OUT_DURATION_MS;
    case ASTRA_ANIM_DRAG_OVER_THEME:
        return anim->duration_ms ? anim->duration_ms : ASTRA_DRAG_OVER_DURATION_MS;
    case ASTRA_ANIM_DRAG_ITEM_THEME:
        return anim->duration_ms ? anim->duration_ms : ASTRA_DRAG_ITEM_DURATION_MS;
    case ASTRA_ANIM_DROP_TARGET_THEME:
        return anim->duration_ms ? anim->duration_ms : ASTRA_DROP_TARGET_DURATION_MS;
    }
    return 0u;
}

astra_fixed astra_anim_eval_fixed(const astra_template_anim *anim, const astra_template_keyframe *keyframes, const astra_palette *palette,
    astra_fixed start_val, uint32_t start_ms, uint32_t now_ms, bool reduced_motion) {
    if (!anim) return start_val;
    uint32_t elapsed = astra_anim_elapsed_ms(start_ms, now_ms);

    switch (anim->kind) {
    case ASTRA_ANIM_DOUBLE: {
        astra_fixed from = anim->has_from ? astra_template_value_to_fixed(&anim->from_val, palette, start_val) : start_val;
        astra_fixed to = anim->has_to ? astra_template_value_to_fixed(&anim->to_val, palette, from) : from;
        if (reduced_motion || anim->duration_ms == 0u || elapsed >= anim->duration_ms) return to;
        return astra_lerp_fixed_ratio(from, to, elapsed, anim->duration_ms);
    }
    case ASTRA_ANIM_DOUBLE_KEYFRAMES: {
        if (!keyframes || anim->kf_count == 0u) return start_val;
        const astra_template_keyframe *kfs = &keyframes[anim->kf_start];
        if (reduced_motion) {
            return astra_template_value_to_fixed(&kfs[anim->kf_count - 1u].value, palette, start_val);
        }
        astra_fixed prev_val = start_val;
        uint32_t prev_t = 0u;
        for (uint16_t i = 0; i < anim->kf_count; i++) {
            const astra_template_keyframe *kf = &kfs[i];
            astra_fixed kf_val = astra_template_value_to_fixed(&kf->value, palette, prev_val);
            if (elapsed < kf->key_time_ms) {
                uint32_t seg_dur = kf->key_time_ms - prev_t;
                uint32_t seg_el = elapsed - prev_t;
                if (kf->kind == ASTRA_KF_DISCRETE || seg_dur == 0u) {
                    return prev_val;
                }
                if (kf->kind == ASTRA_KF_SPLINE_DOUBLE) {
                    int64_t pq = spline_eval_q30(kf->spline[0], kf->spline[1], kf->spline[2], kf->spline[3], seg_el, seg_dur);
                    return lerp_fixed_q30(prev_val, kf_val, pq);
                }
                return astra_lerp_fixed_ratio(prev_val, kf_val, seg_el, seg_dur);
            }
            prev_val = kf_val;
            prev_t = kf->key_time_ms;
        }
        return prev_val;
    }
    case ASTRA_ANIM_REPOSITION_THEME: {
        uint32_t dur = astra_anim_duration_ms(anim, keyframes);
        if (reduced_motion || dur == 0u || elapsed >= dur) return 0;
        int64_t pq = spline_eval_q30(ASTRA_PVL_SPLINE_X1, ASTRA_PVL_SPLINE_Y1, ASTRA_PVL_SPLINE_X2, ASTRA_PVL_SPLINE_Y2, elapsed, dur);
        return lerp_fixed_q30(start_val, 0, pq);
    }
    case ASTRA_ANIM_FADE_IN_THEME: {
        uint32_t dur = astra_anim_duration_ms(anim, keyframes);
        if (reduced_motion || dur == 0u || elapsed >= dur) return ASTRA_ONE;
        return astra_lerp_fixed_ratio(start_val, ASTRA_ONE, elapsed, dur);
    }
    case ASTRA_ANIM_FADE_OUT_THEME: {
        uint32_t dur = astra_anim_duration_ms(anim, keyframes);
        if (reduced_motion || dur == 0u || elapsed >= dur) return 0;
        return astra_lerp_fixed_ratio(start_val, 0, elapsed, dur);
    }
    case ASTRA_ANIM_DRAG_OVER_THEME: {
        uint32_t dur = astra_anim_duration_ms(anim, keyframes);
        astra_fixed mag = anim->has_to ? astra_template_value_to_fixed(&anim->to_val, palette, 0) : 0;
        astra_fixed to = (anim->direction == ASTRA_DIR_LEFT || anim->direction == ASTRA_DIR_TOP) ? -mag : mag;
        if (reduced_motion || dur == 0u || elapsed >= dur) return to;
        int64_t pq = spline_eval_q30(ASTRA_PVL_SPLINE_X1, ASTRA_PVL_SPLINE_Y1, ASTRA_PVL_SPLINE_X2, ASTRA_PVL_SPLINE_Y2, elapsed, dur);
        return lerp_fixed_q30(start_val, to, pq);
    }
    case ASTRA_ANIM_DRAG_ITEM_THEME: {
        uint32_t dur = astra_anim_duration_ms(anim, keyframes);
        if (reduced_motion || dur == 0u || elapsed >= dur) return ASTRA_DRAG_ITEM_SCALE;
        int64_t pq = spline_eval_q30(ASTRA_PVL_SPLINE_X1, ASTRA_PVL_SPLINE_Y1, ASTRA_PVL_SPLINE_X2, ASTRA_PVL_SPLINE_Y2, elapsed, dur);
        return lerp_fixed_q30(start_val, ASTRA_DRAG_ITEM_SCALE, pq);
    }
    case ASTRA_ANIM_DROP_TARGET_THEME: {
        uint32_t dur = astra_anim_duration_ms(anim, keyframes);
        if (reduced_motion || dur == 0u || elapsed >= dur) return ASTRA_DROP_TARGET_SCALE;
        int64_t pq = spline_eval_q30(ASTRA_PVL_SPLINE_X1, ASTRA_PVL_SPLINE_Y1, ASTRA_PVL_SPLINE_X2, ASTRA_PVL_SPLINE_Y2, elapsed, dur);
        return lerp_fixed_q30(start_val, ASTRA_DROP_TARGET_SCALE, pq);
    }
    case ASTRA_ANIM_OBJECT_KEYFRAMES:
    case ASTRA_ANIM_COLOR_KEYFRAMES:
        break;
    }
    return start_val;
}

uint32_t astra_anim_eval_color(const astra_template_anim *anim, const astra_template_keyframe *keyframes, const astra_palette *palette,
    uint32_t start_argb, uint32_t start_ms, uint32_t now_ms, bool reduced_motion) {
    if (!anim || !keyframes || anim->kf_count == 0u) return start_argb;
    const astra_template_keyframe *kfs = &keyframes[anim->kf_start];
    if (reduced_motion) {
        return astra_template_value_to_argb(&kfs[anim->kf_count - 1u].value, palette);
    }
    uint32_t elapsed = astra_anim_elapsed_ms(start_ms, now_ms);
    uint32_t prev_argb = start_argb;
    uint32_t prev_t = 0u;
    for (uint16_t i = 0; i < anim->kf_count; i++) {
        const astra_template_keyframe *kf = &kfs[i];
        uint32_t kf_argb = astra_template_value_to_argb(&kf->value, palette);
        if (elapsed < kf->key_time_ms) {
            uint32_t seg_dur = kf->key_time_ms - prev_t;
            uint32_t seg_el = elapsed - prev_t;
            if (kf->kind == ASTRA_KF_DISCRETE || seg_dur == 0u) {
                return prev_argb;
            }
            return astra_lerp_argb_ratio(prev_argb, kf_argb, seg_el, seg_dur);
        }
        prev_argb = kf_argb;
        prev_t = kf->key_time_ms;
    }
    return prev_argb;
}

bool astra_anim_eval_object(const astra_template_anim *anim, const astra_template_keyframe *keyframes,
    uint32_t start_ms, uint32_t now_ms, bool reduced_motion, astra_template_value *out_val) {
    if (!anim || !keyframes || anim->kf_count == 0u || !out_val) return false;
    const astra_template_keyframe *kfs = &keyframes[anim->kf_start];
    if (reduced_motion) {
        *out_val = kfs[anim->kf_count - 1u].value;
        return true;
    }
    uint32_t elapsed = astra_anim_elapsed_ms(start_ms, now_ms);
    bool found = false;
    for (uint16_t i = 0; i < anim->kf_count; i++) {
        if (elapsed >= kfs[i].key_time_ms) {
            *out_val = kfs[i].value;
            found = true;
        } else {
            break;
        }
    }
    return found;
}

void astra_brush_transition_init(astra_brush_transition *bt, bool is_solid_color, enum astra_brush_id initial_brush, uint32_t initial_argb, uint32_t duration_ms) {
    if (!bt) return;
    bt->active = false;
    bt->is_solid_color = is_solid_color;
    bt->target_brush = initial_brush;
    bt->from_argb = initial_argb;
    bt->to_argb = initial_argb;
    bt->start_ms = 0u;
    bt->duration_ms = duration_ms;
}

void astra_brush_transition_set(astra_brush_transition *bt, bool is_solid_color, enum astra_brush_id new_brush, uint32_t new_argb, uint32_t now_ms, bool reduced_motion) {
    if (!bt) return;
    uint32_t current_argb = astra_brush_transition_sample(bt, now_ms, reduced_motion);
    bt->is_solid_color = is_solid_color;
    bt->target_brush = new_brush;
    bt->from_argb = current_argb;
    bt->to_argb = new_argb;
    bt->start_ms = now_ms;
    if (reduced_motion || bt->duration_ms == 0u || current_argb == new_argb) {
        bt->from_argb = new_argb;
        bt->active = false;
    } else {
        bt->active = true;
    }
}

uint32_t astra_brush_transition_sample(const astra_brush_transition *bt, uint32_t now_ms, bool reduced_motion) {
    if (!bt) return 0u;
    if (!bt->active || reduced_motion || bt->duration_ms == 0u) return bt->to_argb;
    uint32_t elapsed = astra_anim_elapsed_ms(bt->start_ms, now_ms);
    if (elapsed >= bt->duration_ms) return bt->to_argb;
    return astra_lerp_argb_ratio(bt->from_argb, bt->to_argb, elapsed, bt->duration_ms);
}

bool astra_brush_transition_is_active(const astra_brush_transition *bt, uint32_t now_ms, bool reduced_motion) {
    if (!bt || !bt->active || reduced_motion || bt->duration_ms == 0u) return false;
    return astra_anim_elapsed_ms(bt->start_ms, now_ms) < bt->duration_ms;
}
