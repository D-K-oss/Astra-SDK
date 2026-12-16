/* Astra UI: portable integer multi-monitor pop-up placement. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* An integer device-pixel rectangle [left, right) x [top, bottom), signed for multi-monitor coordinates. */
typedef struct astra_popup_rect {
    int32_t left, top, right, bottom;
} astra_popup_rect;

/* One monitor's usable work area in screen device pixels and its DPI (96 = 100%, 144 = 150%, 192 = 200%). */
typedef struct astra_popup_monitor {
    astra_popup_rect work_area;
    int32_t dpi;
} astra_popup_monitor;

/* Preferred placement of a pop-up relative to its anchor rectangle. */
typedef enum astra_popup_placement {
    ASTRA_POPUP_BELOW = 0,
    ASTRA_POPUP_ABOVE,
    ASTRA_POPUP_RIGHT,
    ASTRA_POPUP_LEFT,
    ASTRA_POPUP_AT_POINT
} astra_popup_placement;

/* Scale a positive 96-DPI logical dimension to integer device pixels using round-to-nearest (minimum 1 px). */
int32_t astra_popup_scale_dip(int32_t dip, int32_t dpi);

/* Choose the destination monitor index for anchor: largest positive overlap area (tie-broken by center containment),
   else monitor containing anchor center, else nearest work area. */
int32_t astra_popup_select_monitor(astra_popup_rect anchor, const astra_popup_monitor *monitors, int32_t monitor_count);

/* Place a pop-up of size (width_dip, height_dip) relative to screen-pixel anchor across monitors with mixed DPI.
   Flips to the opposite side when overflowing, clamps oversized dimensions to the destination monitor work area,
   and guarantees the returned rectangle lies wholly inside the destination monitor work area. */
bool astra_popup_place(astra_popup_rect anchor, int32_t width_dip, int32_t height_dip,
                    astra_popup_placement preferred,
                    const astra_popup_monitor *monitors, int32_t monitor_count,
                    astra_popup_rect *out_rect, int32_t *out_dpi);

#ifdef __cplusplus
}
#endif
