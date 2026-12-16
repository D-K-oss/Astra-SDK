#include "button.h"
#include "resources.h"

#define STATES(name) {ASTRA_BRUSH_##name, ASTRA_BRUSH_##name##PointerOver, ASTRA_BRUSH_##name##Pressed, ASTRA_BRUSH_##name##Disabled}

static const struct {
    enum astra_brush_id background[4], border[4];
    bool under_border; /* BackgroundSizing OuterBorderEdge */
} styles[] = {
    [ASTRA_BUTTON] = {STATES(ButtonBackground), STATES(ButtonBorderBrush), false},
    [ASTRA_BUTTON_ACCENT] = {STATES(AccentButtonBackground), STATES(AccentButtonBorderBrush), true},
    [ASTRA_BUTTON_SUBTLE] = {STATES(SubtleButtonBackground), STATES(SubtleButtonBorderBrush), false},
};

static astra_fixed scaled(astra_fixed value, astra_fixed scale) {
    return (astra_fixed)(((int64_t)value * scale + ASTRA_ONE / 2) >> 16);
}

/* A border is a whole number of pixels, as WinUI's layout rounding makes it. */
static astra_fixed whole(astra_fixed value) {
    return (value + ASTRA_ONE / 2) & ~(ASTRA_ONE - 1);
}

void astra_button_geometry(const astra_surface *surface, astra_rect bounds, bool under_border,
    astra_rect *fill_rect, astra_radii *fill_radii, astra_radii *stroke_radii, astra_fixed *thickness) {
    const astra_fixed *corner = astra_value(&surface->palette, ASTRA_VALUE_ControlCornerRadius);
    astra_fixed thick = whole(scaled(astra_value(&surface->palette, ASTRA_VALUE_ButtonBorderThemeThickness)[0], surface->scale));
    astra_radii corners = {scaled(corner[0], surface->scale), scaled(corner[1], surface->scale), scaled(corner[2], surface->scale), scaled(corner[3], surface->scale)};
    astra_fixed in = under_border ? 0 : thick;
    *fill_rect = astra_inset(bounds, in);
    *fill_radii = astra_grow(corners, under_border ? thick / 2 : -thick / 2);
    *stroke_radii = corners;
    *thickness = thick;
}

void astra_button_border_edges_for_node(const astra_surface *surface, const struct astra_node *node, const astra_palette *window_palette,
    astra_fixed out_edges[4]) {
    if (!surface || !out_edges) return;
    astra_fixed bthick[4];
    const astra_palette *wp = window_palette ? window_palette : &surface->palette;
    astra_resources_resolve_value(node, wp, ASTRA_VALUE_ButtonBorderThemeThickness, bthick);
    for (int i = 0; i < 4; i++) {
        out_edges[i] = whole(scaled(bthick[i], surface->scale));
        if (out_edges[i] < 0) out_edges[i] = 0;
    }
}

void astra_button_geometry_for_node(const astra_surface *surface, const struct astra_node *node, const astra_palette *window_palette,
    astra_rect bounds, bool under_border, astra_rect *fill_rect, astra_radii *fill_radii, astra_radii *stroke_radii, astra_fixed *thickness) {
    astra_fixed corner[4], edges[4];
    const astra_palette *wp = window_palette ? window_palette : &surface->palette;
    astra_resources_resolve_value(node, wp, ASTRA_VALUE_ControlCornerRadius, corner);
    astra_button_border_edges_for_node(surface, node, wp, edges);
    astra_fixed thick = edges[0];
    astra_radii corners = {scaled(corner[0], surface->scale), scaled(corner[1], surface->scale), scaled(corner[2], surface->scale), scaled(corner[3], surface->scale)};
    if (under_border) {
        *fill_rect = bounds;
    } else {
        astra_rect fr = { bounds.left + edges[0], bounds.top + edges[1], bounds.right - edges[2], bounds.bottom - edges[3] };
        if (fr.right < fr.left) fr.right = fr.left;
        if (fr.bottom < fr.top) fr.bottom = fr.top;
        *fill_rect = fr;
    }
    *fill_radii = astra_grow(corners, under_border ? thick / 2 : -thick / 2);
    *stroke_radii = corners;
    *thickness = thick;
}

void astra_draw_button(astra_surface *surface, astra_rect bounds, astra_button_style style, astra_button_state state) {
    astra_rect fill_rect;
    astra_radii fill_radii, stroke_radii;
    astra_fixed thickness;
    astra_button_geometry(surface, bounds, styles[style].under_border, &fill_rect, &fill_radii, &stroke_radii, &thickness);
    astra_fill(surface, fill_rect, fill_radii, styles[style].background[state]);
    astra_stroke(surface, bounds, stroke_radii, thickness, styles[style].border[state]);
}

void astra_draw_button_for_node(astra_surface *surface, const struct astra_node *node, const astra_palette *window_palette,
    astra_rect bounds, astra_button_style style, astra_button_state state) {
    if (!surface) return;
    if (!node && !window_palette) {
        astra_draw_button(surface, bounds, style, state);
        return;
    }
    const astra_palette *wp = window_palette ? window_palette : &surface->palette;
    astra_surface local = *surface;
    local.palette = astra_resources_effective_palette(node, wp);

    astra_fixed edges[4];
    astra_button_border_edges_for_node(&local, node, wp, edges);
    astra_rect fill_rect;
    astra_radii fill_radii, stroke_radii;
    astra_fixed thickness;
    astra_button_geometry_for_node(&local, node, wp, bounds, styles[style].under_border, &fill_rect, &fill_radii, &stroke_radii, &thickness);

    enum astra_brush_id bg_id = styles[style].background[state];
    enum astra_brush_id bd_id = styles[style].border[state];
    uint32_t ov = 0u;
    if (node && astra_resources_lookup_brush_override(node, wp, bg_id, &ov)) {
        astra_fill_argb(&local, fill_rect, fill_radii, ov);
    } else {
        astra_fill(&local, fill_rect, fill_radii, bg_id);
    }
    if (node && astra_resources_lookup_brush_override(node, wp, bd_id, &ov)) {
        astra_stroke_edges_argb(&local, bounds, stroke_radii, edges[0], edges[1], edges[2], edges[3], ov);
    } else {
        astra_stroke_edges(&local, bounds, stroke_radii, edges[0], edges[1], edges[2], edges[3], bd_id);
    }
}
