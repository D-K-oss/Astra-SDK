/* Astra UI: the button, as WinUI's DefaultButtonStyle and AccentButtonStyle draw it. */
#pragma once
#include "draw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declaration of the portable UI node defined in ui/tree.h. */
struct astra_node;

/* The button's style and the state it is drawn in. */
typedef enum astra_button_style { ASTRA_BUTTON, ASTRA_BUTTON_ACCENT, ASTRA_BUTTON_SUBTLE } astra_button_style;
typedef enum astra_button_state { ASTRA_REST, ASTRA_HOVER, ASTRA_PRESSED, ASTRA_DISABLED } astra_button_state;

/* Compute the scaled fill rectangle, fill radii, border radii, and rounded border thickness for a button. */
void astra_button_geometry(const astra_surface *surface, astra_rect bounds, bool under_border,
    astra_rect *fill_rect, astra_radii *fill_radii, astra_radii *stroke_radii, astra_fixed *thickness);

/* Compute button geometry honouring node's subtree theme and ControlCornerRadius / ButtonBorderThemeThickness overrides. */
void astra_button_geometry_for_node(const astra_surface *surface, const struct astra_node *node, const astra_palette *window_palette,
    astra_rect bounds, bool under_border, astra_rect *fill_rect, astra_radii *fill_radii, astra_radii *stroke_radii, astra_fixed *thickness);

/* Compute the four rounded per-edge border thicknesses [left, top, right, bottom] for a button node. */
void astra_button_border_edges_for_node(const astra_surface *surface, const struct astra_node *node, const astra_palette *window_palette,
    astra_fixed out_edges[4]);

/* Draws the button's ground and border, without text. */
void astra_draw_button(astra_surface *surface, astra_rect bounds, astra_button_style style, astra_button_state state);

/* Draws the button honouring node's effective subtree theme, palette slots, and named resource overrides. */
void astra_draw_button_for_node(astra_surface *surface, const struct astra_node *node, const astra_palette *window_palette,
    astra_rect bounds, astra_button_style style, astra_button_state state);

#ifdef __cplusplus
}
#endif
