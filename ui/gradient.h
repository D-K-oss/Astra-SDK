/* Astra UI: fixed-point linear and radial gradients matching WinUI 3 brushes. Portable. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "draw.h"
#include "path.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Gradient spread behavior outside [0, 1] matching WinUI GradientSpreadMethod. */
typedef enum astra_spread_method {
    ASTRA_SPREAD_PAD = 0,
    ASTRA_SPREAD_REFLECT = 1,
    ASTRA_SPREAD_REPEAT = 2
} astra_spread_method;

/* Coordinate mapping mode matching WinUI BrushMappingMode. */
typedef enum astra_mapping_mode {
    ASTRA_MAPPING_RELATIVE = 0, /* RelativeToBoundingBox: (0,0)=top-left, (1,1)=bottom-right of local bounds */
    ASTRA_MAPPING_ABSOLUTE = 1  /* Absolute: local DIPs from (0,0) scaled by surface->scale */
} astra_mapping_mode;

/* Color interpolation space for gradients (straight-alpha sRGB matching WinUI SRgbLinearInterpolation default). */
typedef enum astra_gradient_space {
    ASTRA_GRAD_SPACE_SRGB = 0
} astra_gradient_space;

/* One color stop of a linear or radial gradient. */
typedef struct astra_gradient_stop {
    astra_fixed offset; /* 16.16 in [0, ASTRA_ONE] (stops outside [0, 1] are supported and sorted stably) */
    uint32_t argb;   /* straight 0xAARRGGBB */
} astra_gradient_stop;

/* Linear gradient brush matching WinUI LinearGradientBrush. */
typedef struct astra_linear_gradient {
    astra_fixed start_x, start_y;
    astra_fixed end_x, end_y;
    astra_mapping_mode mapping;
    astra_spread_method spread;
    astra_gradient_space space;
    const astra_gradient_stop *stops;
    uint32_t stop_count;
} astra_linear_gradient;

/* Radial gradient brush matching pinned WinUI RadialGradientBrush.
   Center, RadiusX, RadiusY and GradientOrigin are all expressed in the same mapping coordinate space
   (element-relative [0..1] in ASTRA_MAPPING_RELATIVE, or local DIPs in ASTRA_MAPPING_ABSOLUTE). */
typedef struct astra_radial_gradient {
    astra_fixed center_x, center_y;
    astra_fixed radius_x, radius_y;
    astra_fixed origin_x, origin_y;
    astra_mapping_mode mapping;
    astra_spread_method spread;
    astra_gradient_space space;
    const astra_gradient_stop *stops;
    uint32_t stop_count;
} astra_radial_gradient;

/* Construct an astra_radial_gradient initialized with WinUI 3 defaults:
   Center=(0.5, 0.5), RadiusX=0.5, RadiusY=0.5, GradientOrigin=(0.5, 0.5),
   ASTRA_MAPPING_RELATIVE, ASTRA_SPREAD_PAD, ASTRA_GRAD_SPACE_SRGB. */
astra_radial_gradient astra_radial_gradient_default(const astra_gradient_stop *stops, uint32_t stop_count);

/* Sample a gradient stop array at Q30 parameter t_q30 with the given spread method,
   returning straight 0xAARRGGBB (straight-alpha sRGB interpolation between adjacent stops). */
uint32_t astra_gradient_sample_stops(const astra_gradient_stop *stops, uint32_t stop_count,
                                  astra_spread_method spread, int64_t t_q30);

/* Evaluate a linear gradient at local-space Q30 point (lx_q30, ly_q30) against local_bounds and scale,
   returning straight 0xAARRGGBB. */
uint32_t astra_linear_gradient_eval(const astra_linear_gradient *grad, astra_rect local_bounds, astra_fixed scale,
                                 int64_t lx_q30, int64_t ly_q30);

/* Evaluate a radial gradient at local-space Q30 point (lx_q30, ly_q30) against local_bounds and scale,
   using freestanding normalized __int128 ray-ellipse math. Returns straight 0xAARRGGBB. */
uint32_t astra_radial_gradient_eval(const astra_radial_gradient *grad, astra_rect local_bounds, astra_fixed scale,
                                 int64_t lx_q30, int64_t ly_q30);

/* Fill a rounded rectangle with a linear gradient, honouring surface->transform and surface->layers. */
void astra_gradient_fill_rect_linear(astra_surface *surface, astra_rect rect, astra_radii radii,
                                  const astra_linear_gradient *grad);

/* Fill a rounded rectangle with a radial gradient, honouring surface->transform and surface->layers. */
void astra_gradient_fill_rect_radial(astra_surface *surface, astra_rect rect, astra_radii radii,
                                  const astra_radial_gradient *grad);

/* Fill a vector path with a linear gradient, honouring surface->transform and surface->layers. */
bool astra_gradient_fill_path_linear(astra_surface *surface, astra_allocator alloc, const astra_path_data *path,
                                  const astra_linear_gradient *grad);

/* Fill a vector path with a radial gradient, honouring surface->transform and surface->layers. */
bool astra_gradient_fill_path_radial(astra_surface *surface, astra_allocator alloc, const astra_path_data *path,
                                  const astra_radial_gradient *grad);

/* Stroke a vector path with a linear gradient, honouring surface->transform and surface->layers. */
bool astra_gradient_stroke_path_linear(astra_surface *surface, astra_allocator alloc, const astra_path_data *path,
                                    const astra_stroke_style *style, const astra_linear_gradient *grad);

/* Stroke a vector path with a radial gradient, honouring surface->transform and surface->layers. */
bool astra_gradient_stroke_path_radial(astra_surface *surface, astra_allocator alloc, const astra_path_data *path,
                                    const astra_stroke_style *style, const astra_radial_gradient *grad);

#ifdef __cplusplus
}
#endif
