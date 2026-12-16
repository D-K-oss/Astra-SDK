/* Astra UI: compiled WinUI control template tables. Portable, no floats, no OS calls. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "theme.h"
#include "icon_data.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Stretch mode matching WinUI Stretch (shared by Picture, Viewbox, and Path). */
typedef enum astra_stretch {
    ASTRA_STRETCH_NONE = 0,
    ASTRA_STRETCH_FILL = 1,
    ASTRA_STRETCH_UNIFORM = 2,
    ASTRA_STRETCH_UNIFORM_TO_FILL = 3
} astra_stretch;

/* Element kinds supported by compiled WinUI control templates. */
typedef enum astra_element_kind {
    ASTRA_ELEM_GRID = 0,
    ASTRA_ELEM_BORDER,
    ASTRA_ELEM_CONTENT_PRESENTER,
    ASTRA_ELEM_RECTANGLE,
    ASTRA_ELEM_TEXT_BLOCK,
    ASTRA_ELEM_BUTTON,
    ASTRA_ELEM_SCROLL_VIEWER,
    ASTRA_ELEM_THUMB,
    ASTRA_ELEM_FONT_ICON,
    ASTRA_ELEM_LIST_VIEW_ITEM_PRESENTER,
    ASTRA_ELEM_ITEMS_STACK_PANEL,
    ASTRA_ELEM_ITEMS_PRESENTER,
    ASTRA_ELEM_ROW_DEFINITION,
    ASTRA_ELEM_COLUMN_DEFINITION,
    ASTRA_ELEM_TRANSLATE_TRANSFORM,
    ASTRA_ELEM_SCALE_TRANSFORM,
    ASTRA_ELEM_COMPOSITE_TRANSFORM,
    ASTRA_ELEM_RECTANGLE_GEOMETRY,
    ASTRA_ELEM_BRUSH_TRANSITION,
    ASTRA_ELEM_ADD_DELETE_THEME_TRANSITION,
    ASTRA_ELEM_CONTENT_THEME_TRANSITION,
    ASTRA_ELEM_REORDER_THEME_TRANSITION,
    ASTRA_ELEM_ENTRANCE_THEME_TRANSITION,
    ASTRA_ELEM_POPUP_THEME_TRANSITION,
    ASTRA_ELEM_REPOSITION_THEME_TRANSITION,
    ASTRA_ELEM_NAVIGATION_THEME_TRANSITION,
    ASTRA_ELEM_DRILL_IN_NAV_INFO,
    ASTRA_ELEM_SLIDE_NAV_INFO,
    ASTRA_ELEM_SUPPRESS_NAV_INFO,
    ASTRA_ELEM_STACK_PANEL,
    ASTRA_ELEM_PATH,
    ASTRA_ELEM_CANVAS,
    ASTRA_ELEM_VIEWBOX,
    ASTRA_ELEM_UNIFORM_GRID,
    ASTRA_ELEM_WRAP_PANEL,
    ASTRA_ELEM_RELATIVE_PANEL,
    ASTRA_ELEM_VARIABLE_SIZED_WRAP_GRID,
    ASTRA_ELEM_ITEMS_WRAP_GRID,
    ASTRA_ELEM_COUNT
} astra_element_kind;

/* Discriminator for a compiled template property, setter or keyframe value. */
typedef enum astra_value_kind {
    ASTRA_TVAL_NONE = 0,
    ASTRA_TVAL_BRUSH,
    ASTRA_TVAL_COLOR,
    ASTRA_TVAL_THEME_VALUE,
    ASTRA_TVAL_FIXED,
    ASTRA_TVAL_POINT,
    ASTRA_TVAL_QUAD,
    ASTRA_TVAL_BOOL,
    ASTRA_TVAL_INT,
    ASTRA_TVAL_DURATION_MS,
    ASTRA_TVAL_SPLINE,
    ASTRA_TVAL_ICON,
    ASTRA_TVAL_ICON_FONT,
    ASTRA_TVAL_TEMPLATE_BINDING,
    ASTRA_TVAL_BINDING,
    ASTRA_TVAL_ENUM_STR,
    ASTRA_TVAL_NULL,
    ASTRA_TVAL_NESTED_TEMPLATE,
    ASTRA_TVAL_PATH,
    ASTRA_TVAL_DASH_ARRAY
} astra_value_kind;

/* Binding source for ASTRA_TVAL_BINDING values (stored in value.a). */
typedef enum astra_binding_source {
    ASTRA_BIND_DATA = 0,
    ASTRA_BIND_TEMPLATED_PARENT
} astra_binding_source;

/* Binding mode for ASTRA_TVAL_BINDING values (stored in value.b). */
typedef enum astra_binding_mode {
    ASTRA_BIND_ONE_WAY = 0,
    ASTRA_BIND_TWO_WAY,
    ASTRA_BIND_ONE_TIME
} astra_binding_mode;

/* Direction for directional theme animations (e.g. DragOverThemeAnimation). */
typedef enum astra_anim_direction {
    ASTRA_DIR_NONE = 0,
    ASTRA_DIR_LEFT,
    ASTRA_DIR_RIGHT,
    ASTRA_DIR_TOP,
    ASTRA_DIR_BOTTOM
} astra_anim_direction;

/* Storyboard animation kinds compiled from WinUI visual states and transitions. */
typedef enum astra_anim_kind {
    ASTRA_ANIM_OBJECT_KEYFRAMES = 0,
    ASTRA_ANIM_DOUBLE,
    ASTRA_ANIM_DOUBLE_KEYFRAMES,
    ASTRA_ANIM_COLOR_KEYFRAMES,
    ASTRA_ANIM_REPOSITION_THEME,
    ASTRA_ANIM_FADE_IN_THEME,
    ASTRA_ANIM_FADE_OUT_THEME,
    ASTRA_ANIM_DRAG_ITEM_THEME,
    ASTRA_ANIM_DRAG_OVER_THEME,
    ASTRA_ANIM_DROP_TARGET_THEME
} astra_anim_kind;

/* Keyframe interpolation kinds inside keyframe animations. */
typedef enum astra_keyframe_kind {
    ASTRA_KF_DISCRETE = 0,
    ASTRA_KF_LINEAR_DOUBLE,
    ASTRA_KF_SPLINE_DOUBLE,
    ASTRA_KF_EASING_DOUBLE,
    ASTRA_KF_LINEAR_COLOR
} astra_keyframe_kind;

/* A typed value stored inside a compiled template table. */
typedef struct astra_template_value {
    astra_value_kind kind;
    int32_t a, b, c, d;
    const char *text;
    const char *fallback;
} astra_template_value;

/* Vector path segment command kind shared by compiled template tables and runtime paths. */
typedef enum astra_path_cmd {
    ASTRA_PATH_MOVE = 0,
    ASTRA_PATH_LINE = 1,
    ASTRA_PATH_QUAD = 2,
    ASTRA_PATH_CUBIC = 3,
    ASTRA_PATH_ARC = 4,
    ASTRA_PATH_CLOSE = 5
} astra_path_cmd;

/* One fixed-point vector path segment shared by astra_path_data and astra_template_path_segs
   so static compiled template paths render with zero per-draw allocation or copying. */
typedef struct astra_path_seg {
    astra_path_cmd cmd;
    astra_fixed x1, y1;
    astra_fixed x2, y2;
    astra_fixed x3, y3;
    astra_fixed angle_deg;
    bool large_arc;
    bool sweep;
} astra_path_seg;

/* Compiled template path segment alias sharing exact layout with astra_path_seg. */
typedef astra_path_seg astra_template_path_seg;

/* One named property on a compiled template element. */
typedef struct astra_template_prop {
    const char *name;
    astra_template_value value;
} astra_template_prop;

/* One element in a compiled template tree (pre-order; parent == -1 for root). */
typedef struct astra_template_element {
    astra_element_kind kind;
    const char *name;
    int32_t parent;
    uint16_t prop_start;
    uint16_t prop_count;
} astra_template_element;

/* One style setter or visual-state setter (target is NULL on style setters). */
typedef struct astra_template_setter {
    const char *target;
    const char *property;
    astra_template_value value;
} astra_template_setter;

/* One keyframe in a keyframe animation (key_time_ms in ms, spline in 16.16 fixed point). */
typedef struct astra_template_keyframe {
    astra_keyframe_kind kind;
    uint32_t key_time_ms;
    astra_template_value value;
    astra_fixed spline[4];
} astra_template_keyframe;

/* One animation entry inside a visual state or transition storyboard. */
typedef struct astra_template_anim {
    astra_anim_kind kind;
    const char *target_name;
    const char *target_property;
    uint32_t duration_ms;
    astra_anim_direction direction;
    bool has_from;
    bool has_from_y;
    bool has_to;
    astra_template_value from_val;
    astra_template_value from_y_val;
    astra_template_value to_val;
    uint16_t kf_start;
    uint16_t kf_count;
} astra_template_anim;

/* One named visual state within a visual state group. */
typedef struct astra_template_state {
    const char *name;
    uint16_t setter_start;
    uint16_t setter_count;
    uint16_t anim_start;
    uint16_t anim_count;
} astra_template_state;

/* One visual transition between states within a visual state group. */
typedef struct astra_template_transition {
    const char *from_state;
    const char *to_state;
    uint32_t duration_ms;
    uint16_t anim_start;
    uint16_t anim_count;
} astra_template_transition;

/* One visual state group owned by a compiled template. */
typedef struct astra_template_group {
    const char *name;
    uint16_t state_start;
    uint16_t state_count;
    uint16_t trans_start;
    uint16_t trans_count;
} astra_template_group;

/* Top-level compiled control style and template descriptor. */
typedef struct astra_template {
    const char *key;
    const char *target_type;
    uint16_t style_setter_start;
    uint16_t style_setter_count;
    uint16_t elem_start;
    uint16_t elem_count;
    uint16_t group_start;
    uint16_t group_count;
} astra_template;

#ifdef __cplusplus
}
#endif

#include "template_data.h"
