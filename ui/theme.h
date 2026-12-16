/* Astra UI: theme values. Portable: integers only, no system calls. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "theme_data.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A number in 16.16 fixed point; ASTRA_ONE is 1. */
typedef int32_t astra_fixed;
#define ASTRA_ONE 65536

/* Which set of values to draw with. */
typedef enum astra_theme { ASTRA_DARK, ASTRA_LIGHT, ASTRA_CONTRAST } astra_theme;

/* How a brush gives its colour. */
typedef enum astra_brush_kind {
    ASTRA_SOLID,
    ASTRA_GRADIENT,          /* runs down from the top; end is in 96 DPI units */
    ASTRA_GRADIENT_FLIPPED,  /* the same from the bottom up */
    ASTRA_GRADIENT_RELATIVE, /* end is a share of the height */
    ASTRA_GRADIENT_RELATIVE_FLIPPED
} astra_brush_kind;

/* One brush of the theme data. */
typedef struct astra_brush {
    uint8_t kind, count;
    uint16_t first; /* in astra_theme_stops */
    astra_fixed end;
} astra_brush;

/* One colour of a brush. */
typedef struct astra_stop {
    astra_fixed offset;
    int32_t slot; /* an astra_color_slot, or -1 for argb */
    uint32_t argb;
    astra_fixed opacity;
} astra_stop;

/* The colours the user chooses: the accent family and the contrast theme. */
typedef struct astra_palette {
    astra_theme theme;
    uint32_t slot[ASTRA_SLOT_COUNT];
} astra_palette;

/* Bounds and sentinel constants for portable system appearance and user settings. */
#define ASTRA_APPEARANCE_TEXT_SCALE_MIN 100u
#define ASTRA_APPEARANCE_TEXT_SCALE_MAX 225u
#define ASTRA_APPEARANCE_DEFAULT_CARET_BLINK_MS 530u
#define ASTRA_APPEARANCE_DEFAULT_DOUBLE_CLICK_MS 500u
#define ASTRA_APPEARANCE_DEFAULT_SCROLL_LINES 3u
#define ASTRA_APPEARANCE_CARET_STEADY 0xFFFFFFFFu
#define ASTRA_APPEARANCE_SCROLL_PAGE  0xFFFFFFFFu

/* Complete system appearance and user settings snapshot read at startup and on live OS changes. */
typedef struct astra_appearance {
    astra_palette palette;        /* theme (Light, Dark, Contrast), 7 accent shades, and 8 system colors */
    bool transparency_enabled; /* user transparency effects preference */
    uint32_t text_scale_percent; /* Ease of Access text scale factor in percent, clamped to [100, 225] */
    bool reduced_animation;    /* true when client-area animations are disabled */
    uint32_t caret_blink_ms;   /* caret blink period in ms; 0 or ASTRA_APPEARANCE_CARET_STEADY means steady */
    uint32_t double_click_ms;  /* maximum interval in ms between clicks of a double-click */
    uint32_t scroll_lines;     /* wheel scroll lines per detent; 0 = off, ASTRA_APPEARANCE_SCROLL_PAGE = page */
} astra_appearance;

/* Fill out with deterministic host-independent defaults (Dark theme, 100% text, animations on, 530ms caret, 500ms dblclick, 3 lines). */
void astra_appearance_defaults(astra_appearance *out);

/* Return true when a and b have identical palette and user-setting fields. */
bool astra_appearance_equal(const astra_appearance *a, const astra_appearance *b);

/* Scale a 16.16 fixed-point text size by text_scale_percent (clamped to [100, 225]).
   Returns 0 when base_size <= 0. Single canonical integer round-to-nearest implementation. */
astra_fixed astra_scale_text_size(astra_fixed base_size, uint32_t text_scale_percent);

/* One WinUI Fluent type ramp style: size and line height in 16.16 DIPs, weight 100..900. */
typedef struct astra_type_ramp_style {
    const char *name;
    astra_fixed font_size;
    astra_fixed line_height;
    uint16_t font_weight;
    uint8_t trim_side_bearings;
} astra_type_ramp_style;

/* The theme data, generated from WinUI. Use astra_brush_over, astra_value and astra_type_ramp. */
extern const astra_brush astra_theme_brushes[3][ASTRA_BRUSH_COUNT];
extern const astra_stop astra_theme_stops[];
extern const int32_t astra_theme_values[3][ASTRA_VALUE_COUNT][4];
extern const astra_type_ramp_style astra_theme_type_ramp[ASTRA_TYPE_RAMP_COUNT];

/* The colour of a brush at y pixels below the top of a shape; y and height are
   16.16, and scale is 16.16 with 1.0 at 96 DPI. */
uint32_t astra_brush_over(const astra_palette *palette, enum astra_brush_id id, int64_t y, int64_t height, astra_fixed scale);

/* One number, or the left, top, right, bottom of a thickness or the four corners of a radius. */
static inline const astra_fixed *astra_value(const astra_palette *palette, enum astra_value_id id) {
    return astra_theme_values[palette->theme][id];
}

/* Return one of the 8 WinUI Fluent type ramp styles (Caption through Display). */
static inline const astra_type_ramp_style *astra_type_ramp(enum astra_type_ramp_id id) {
    return (id < ASTRA_TYPE_RAMP_COUNT) ? &astra_theme_type_ramp[id] : &astra_theme_type_ramp[ASTRA_TYPE_BODY];
}

#ifdef __cplusplus
}
#endif
