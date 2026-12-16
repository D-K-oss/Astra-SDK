/* Astra UI: 2D affine transforms in Q30 signed 64-bit fixed point. Portable. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "draw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Fractional bit shift and unit (1.0) for astra_transform matrix entries (Q30 signed 64-bit). */
#define ASTRA_TR_SHIFT 30
#define ASTRA_TR_ONE ((int64_t)1 << ASTRA_TR_SHIFT)

/* Maximum representable magnitude for any astra_transform coefficient (leaves headroom for 128-bit math).
   2^58 in Q30 supports +/- 268,435,456 logical units (while 2^58 * 2^60 = 2^118 < 2^127). */
#define ASTRA_TR_MAX_COEFF ((int64_t)1 << 58)

/* 2D affine matrix in row-vector (WinUI/Direct2D) convention:
   x' = x * m11 + y * m21 + dx
   y' = x * m12 + y * m22 + dy
   All entries are Q30 fixed point (1.0 == ASTRA_TR_ONE). */
typedef struct astra_transform {
    int64_t m11;
    int64_t m12;
    int64_t m21;
    int64_t m22;
    int64_t dx;
    int64_t dy;
} astra_transform;

/* Convert a 16.16 astra_fixed value to Q30 fixed point without undefined signed left shifts. */
static inline int64_t astra_fixed_to_q30(astra_fixed v) {
    return (int64_t)v * ((int64_t)1 << (ASTRA_TR_SHIFT - 16));
}

/* Signed 128-bit by 64-bit integer division helper (freestanding, no __divti3/__udivti3). */
int64_t astra_sdiv128_i64(__int128 num, int64_t den);

/* Sine of angle_deg (16.16 degrees) in Q30 fixed point ([-ASTRA_TR_ONE, ASTRA_TR_ONE]). */
int64_t astra_sin_deg(astra_fixed angle_deg);

/* Cosine of angle_deg (16.16 degrees) in Q30 fixed point ([-ASTRA_TR_ONE, ASTRA_TR_ONE]). */
int64_t astra_cos_deg(astra_fixed angle_deg);

/* Tangent of angle_deg (16.16 degrees) in Q30 fixed point; returns false at singular 90+180k angles or overflow. */
bool astra_tan_deg(astra_fixed angle_deg, int64_t *out_q30);

/* Return the identity transform. */
astra_transform astra_transform_identity(void);

/* Return a translation transform by (tx, ty) in 16.16 logical/pixel units. */
astra_transform astra_transform_translate(astra_fixed tx, astra_fixed ty);

/* Return a scale transform by (sx, sy) in 16.16 fixed point about the origin. */
astra_transform astra_transform_scale(astra_fixed sx, astra_fixed sy);

/* Return a scale transform by (sx, sy) about (cx, cy). */
astra_transform astra_transform_scale_at(astra_fixed sx, astra_fixed sy, astra_fixed cx, astra_fixed cy);

/* Return a clockwise rotation transform by angle_deg (16.16 degrees) about the origin. */
astra_transform astra_transform_rotate(astra_fixed angle_deg);

/* Return a clockwise rotation transform by angle_deg (16.16 degrees) about (cx, cy). */
astra_transform astra_transform_rotate_at(astra_fixed angle_deg, astra_fixed cx, astra_fixed cy);

/* Construct a WinUI SkewTransform (angle_x_deg, angle_y_deg in 16.16 degrees); returns false if either tangent is singular. */
bool astra_transform_skew(astra_fixed angle_x_deg, astra_fixed angle_y_deg, astra_transform *out);

/* Construct a WinUI CompositeTransform in WinUI order: Scale -> Skew -> Rotate -> Translate about (center_x, center_y).
   Returns false without mutating out on singular skew or coefficient overflow. */
bool astra_transform_composite(astra_fixed center_x, astra_fixed center_y,
                            astra_fixed scale_x, astra_fixed scale_y,
                            astra_fixed skew_x_deg, astra_fixed skew_y_deg,
                            astra_fixed rotation_deg,
                            astra_fixed translate_x, astra_fixed translate_y,
                            astra_transform *out);

/* Multiply a * b (row-vector convention: applies a first, then b). Returns false without mutating out on overflow. */
bool astra_transform_multiply(const astra_transform *a, const astra_transform *b, astra_transform *out);

/* Invert t using 128-bit determinant and adjugate math. Returns false without mutating out if singular or unrepresentable. */
bool astra_transform_invert(const astra_transform *t, astra_transform *out);

/* Transform a 16.16 point (x, y) through t with round-to-nearest. Returns false without mutating outputs on overflow. */
bool astra_transform_point(const astra_transform *t, astra_fixed x, astra_fixed y, astra_fixed *out_x, astra_fixed *out_y);

/* Transform a Q30 point (qx, qy) through t into Q30 outputs. Returns false without mutating outputs on overflow. */
bool astra_transform_point_q30(const astra_transform *t, int64_t qx, int64_t qy, int64_t *out_qx, int64_t *out_qy);

/* Compute the outward-rounded axis-aligned bounding astra_rect of all 4 corners of rect transformed by t.
   Returns false without mutating out on overflow or empty input rect. */
bool astra_transform_rect_bounds(const astra_transform *t, astra_rect rect, astra_rect *out);

/* Compute viewport-clipped integer pixel bounds [from, to) x [top, bottom) for a Q30 local rectangle
   transformed by t (or identity if t == NULL) using unbounded __int128 arithmetic before clamping
   to [bound_l, bound_r) x [bound_t, bound_b). Returns false if the clipped bounds are empty. */
bool astra_transform_viewport_bounds_q30(const astra_transform *t,
                                      int64_t l_q30, int64_t t_q30, int64_t r_q30, int64_t b_q30,
                                      int bound_l, int bound_t, int bound_r, int bound_b,
                                      int *out_from, int *out_top, int *out_to, int *out_bottom);

#ifdef __cplusplus
}
#endif
