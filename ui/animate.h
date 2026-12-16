/* Astra UI: fixed-point animation curves, keyframe tracks and brush transitions. Portable. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "template.h"
#include "theme.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Standard WinUI animation durations in milliseconds (pinned ThemeAnimations.cpp / PVL). */
#define ASTRA_BRUSH_TRANSITION_DURATION_MS 83u
#define ASTRA_REPOSITION_DURATION_MS 367u
#define ASTRA_FADE_IN_DURATION_MS 167u
#define ASTRA_FADE_OUT_DURATION_MS 167u
#define ASTRA_DRAG_OVER_DURATION_MS 200u
#define ASTRA_DRAG_ITEM_DURATION_MS 240u
#define ASTRA_DROP_TARGET_DURATION_MS 240u

/* WinUI PVL Reposition/DragOver deceleration spline (0.1, 0.9, 0.2, 1.0) in 16.16 fixed point. */
#define ASTRA_PVL_SPLINE_X1 ((astra_fixed)6554)
#define ASTRA_PVL_SPLINE_Y1 ((astra_fixed)58982)
#define ASTRA_PVL_SPLINE_X2 ((astra_fixed)13107)
#define ASTRA_PVL_SPLINE_Y2 ((astra_fixed)65536)

/* WinUI DragItemThemeAnimation source scale (1.05) and opacity multiplier (0.65) in 16.16 fixed point. */
#define ASTRA_DRAG_ITEM_SCALE ((astra_fixed)68813)
#define ASTRA_DRAG_ITEM_OPACITY_MULT ((astra_fixed)42598)

/* WinUI DropTargetItemThemeAnimation target scale (0.95) in 16.16 fixed point. */
#define ASTRA_DROP_TARGET_SCALE ((astra_fixed)62259)

/* In-flight straight-ARGB brush transition state (e.g. Button Background 83 ms fade). */
typedef struct astra_brush_transition {
    bool active;
    bool is_solid_color;
    enum astra_brush_id target_brush;
    uint32_t from_argb;
    uint32_t to_argb;
    uint32_t start_ms;
    uint32_t duration_ms;
} astra_brush_transition;

/* Unsigned 32-bit wrap-safe elapsed milliseconds since start_ms (valid for elapsed < 2^31 ms). */
uint32_t astra_anim_elapsed_ms(uint32_t start_ms, uint32_t now_ms);

/* Evaluate a XAML cubic Bezier KeySpline at exact ratio num / den without pre-quantizing time to 16.16. */
astra_fixed astra_spline_eval_ratio(astra_fixed x1, astra_fixed y1, astra_fixed x2, astra_fixed y2, uint32_t num, uint32_t den);

/* Evaluate a cubic Bezier KeySpline with Q30 control points [0, 2^30] at exact ratio num / den, returning Q30 progress. */
int64_t astra_spline_eval_q30_ratio(int64_t x1_q30, int64_t y1_q30, int64_t x2_q30, int64_t y2_q30,
                                 uint32_t num, uint32_t den);

/* Linearly interpolate two 16.16 fixed-point values using a precomputed Q30 progress in [0, 2^30]. */
astra_fixed astra_lerp_fixed_q30(astra_fixed from, astra_fixed to, int64_t progress_q30);

/* Interpolate two 16.16 fixed-point values along a cubic Bezier KeySpline at exact ratio num / den using Q30 progress. */
astra_fixed astra_spline_lerp_fixed_ratio(astra_fixed from, astra_fixed to, astra_fixed x1, astra_fixed y1, astra_fixed x2, astra_fixed y2,
                                    uint32_t num, uint32_t den);

/* Evaluate a XAML cubic Bezier KeySpline at 16.16 progress t in [0, ASTRA_ONE]. */
astra_fixed astra_spline_eval(astra_fixed x1, astra_fixed y1, astra_fixed x2, astra_fixed y2, astra_fixed t);

/* Linearly interpolate two 16.16 fixed-point values at exact ratio num / den without signed overflow. */
astra_fixed astra_lerp_fixed_ratio(astra_fixed from, astra_fixed to, uint32_t num, uint32_t den);

/* Linearly interpolate two 16.16 fixed-point values at 16.16 progress in [0, ASTRA_ONE]. */
astra_fixed astra_lerp_fixed(astra_fixed from, astra_fixed to, astra_fixed progress);

/* Linearly interpolate two straight 0xAARRGGBB colors across all four channels at exact ratio num / den. */
uint32_t astra_lerp_argb_ratio(uint32_t from_argb, uint32_t to_argb, uint32_t num, uint32_t den);

/* Linearly interpolate two straight 0xAARRGGBB colors across all four channels at 16.16 progress. */
uint32_t astra_lerp_argb(uint32_t from_argb, uint32_t to_argb, astra_fixed progress);

/* Resolve a compiled template value (ASTRA_TVAL_COLOR or ASTRA_TVAL_BRUSH) to a straight 0xAARRGGBB color. */
uint32_t astra_template_value_to_argb(const astra_template_value *val, const astra_palette *palette);

/* Resolve a compiled template value (ASTRA_TVAL_FIXED, ASTRA_TVAL_THEME_VALUE, or ASTRA_TVAL_INT) to 16.16 fixed point. */
astra_fixed astra_template_value_to_fixed(const astra_template_value *val, const astra_palette *palette, astra_fixed fallback);

/* Return the effective duration in milliseconds for a compiled storyboard animation entry. */
uint32_t astra_anim_duration_ms(const astra_template_anim *anim, const astra_template_keyframe *keyframes);

/* Evaluate a numeric storyboard track (Double, DoubleKeyFrames, or theme animation) at now_ms. */
astra_fixed astra_anim_eval_fixed(const astra_template_anim *anim, const astra_template_keyframe *keyframes, const astra_palette *palette,
    astra_fixed start_val, uint32_t start_ms, uint32_t now_ms, bool reduced_motion);

/* Evaluate a ColorAnimationUsingKeyFrames track (straight ARGB) at now_ms. */
uint32_t astra_anim_eval_color(const astra_template_anim *anim, const astra_template_keyframe *keyframes, const astra_palette *palette,
    uint32_t start_argb, uint32_t start_ms, uint32_t now_ms, bool reduced_motion);

/* Evaluate an ObjectAnimationUsingKeyFrames track at now_ms; returns false if before the first keyframe. */
bool astra_anim_eval_object(const astra_template_anim *anim, const astra_template_keyframe *keyframes,
    uint32_t start_ms, uint32_t now_ms, bool reduced_motion, astra_template_value *out_val);

/* Initialize a brush transition in a settled state with its initial brush or solid color and duration. */
void astra_brush_transition_init(astra_brush_transition *bt, bool is_solid_color, enum astra_brush_id initial_brush, uint32_t initial_argb, uint32_t duration_ms);

/* Retarget a brush transition at now_ms, seamlessly starting from the current presentation ARGB. */
void astra_brush_transition_set(astra_brush_transition *bt, bool is_solid_color, enum astra_brush_id new_brush, uint32_t new_argb, uint32_t now_ms, bool reduced_motion);

/* Sample the straight 0xAARRGGBB color of a brush transition at now_ms. */
uint32_t astra_brush_transition_sample(const astra_brush_transition *bt, uint32_t now_ms, bool reduced_motion);

/* Return true while a brush transition is still interpolating at now_ms. */
bool astra_brush_transition_is_active(const astra_brush_transition *bt, uint32_t now_ms, bool reduced_motion);

#ifdef __cplusplus
}
#endif
