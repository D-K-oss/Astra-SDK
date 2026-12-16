/* Astra UI: perceptual fixed-point accent shade derivation. Portable: integers only, no system calls. */
#pragma once
#include <stdint.h>
#include "theme.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The seven accent colours: the base accent and its three lighter and three darker shades (0xAARRGGBB). */
typedef struct astra_accent_shades {
    uint32_t accent;
    uint32_t light1;
    uint32_t light2;
    uint32_t light3;
    uint32_t dark1;
    uint32_t dark2;
    uint32_t dark3;
} astra_accent_shades;

/* Derive the six HSL accent shades (Light1..3, Dark1..3) from one 0xAARRGGBB colour using integer Q24
   fixed-point sRGB <-> HSL lightness stepping with preserved hue and saturation. Preserves alpha = 0xFF. */
void astra_accent_derive(uint32_t accent_argb, astra_accent_shades *out);

/* Populate the seven accent slots (and ASTRA_SLOT_COLOR_CONTROL_ACCENT) of palette from one derived accent colour. */
void astra_accent_fill_palette(astra_palette *palette, uint32_t accent_argb);

/* Install seven OS-provided accent shades (e.g. from Windows UISettings.GetColorValue) verbatim into palette. */
void astra_accent_set_os_shades(astra_palette *palette, const astra_accent_shades *shades);

#ifdef __cplusplus
}
#endif
