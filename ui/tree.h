/* Astra UI: element tree, properties, template instantiation and invalidation. Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "draw.h"
#include "template.h"
#include "theme.h"
#include "transform.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Marks an untyped pointer to bytes the program owns or asked for; expands to nothing in C and C++. */
#ifndef ASTRA_MEMORY
#define ASTRA_MEMORY
#endif

/* Marks an untyped context pointer the caller or SDK passes back to itself; expands to nothing in C and C++. */
#ifndef ASTRA_CONTEXT
#define ASTRA_CONTEXT
#endif

/* Forward declaration for the optional visual state machine bound to a node (defined in states.h). */
struct astra_state_machine;

/* Sentinel for an unset/Auto dimension (width or height). */
#define ASTRA_FIXED_AUTO ((astra_fixed)INT32_MIN)

/* Sentinel for an unbounded dimension (max width/height or infinite available measure size). */
#define ASTRA_FIXED_INF ((astra_fixed)INT32_MAX)

/* Caller-supplied allocator callbacks used by astra_tree for all dynamic storage. */
typedef ASTRA_MEMORY void *(*astra_alloc_fn)(ASTRA_CONTEXT void *ctx, size_t size);
typedef ASTRA_MEMORY void *(*astra_realloc_fn)(ASTRA_CONTEXT void *ctx, ASTRA_MEMORY void *ptr, size_t old_size, size_t new_size);
typedef void (*astra_free_fn)(ASTRA_CONTEXT void *ctx, ASTRA_MEMORY void *ptr, size_t size);

/* Allocator table passed to astra_tree_init. Every callback must be non-NULL. */
typedef struct astra_allocator {
    astra_alloc_fn alloc;
    astra_realloc_fn realloc;
    astra_free_fn free;
    ASTRA_CONTEXT void *ctx;
} astra_allocator;

/* Two-dimensional size in 16.16 fixed-point logical units. */
typedef struct astra_size {
    astra_fixed width;
    astra_fixed height;
} astra_size;

/* Four-edge thickness (Margin, Padding, BorderThickness) in 16.16 fixed-point logical units. */
typedef struct astra_thickness {
    astra_fixed left;
    astra_fixed top;
    astra_fixed right;
    astra_fixed bottom;
} astra_thickness;

/* Horizontal or vertical alignment of an element within its layout slot. */
typedef enum astra_align {
    ASTRA_ALIGN_STRETCH = 0,
    ASTRA_ALIGN_START,
    ASTRA_ALIGN_CENTER,
    ASTRA_ALIGN_END
} astra_align;

/* Layout visibility (Collapsed occupies zero space and is excluded from StackPanel spacing). */
typedef enum astra_visibility {
    ASTRA_VIS_VISIBLE = 0,
    ASTRA_VIS_COLLAPSED
} astra_visibility;

/* Orientation of a StackPanel, WrapPanel, or WrapGrid. */
typedef enum astra_orientation {
    ASTRA_ORIENT_VERTICAL = 0,
    ASTRA_ORIENT_HORIZONTAL
} astra_orientation;

/* StretchDirection matching WinUI StretchDirection (Viewbox). */
typedef enum astra_stretch_dir {
    ASTRA_STRETCH_DIR_BOTH = 0,
    ASTRA_STRETCH_DIR_UP_ONLY = 1,
    ASTRA_STRETCH_DIR_DOWN_ONLY = 2
} astra_stretch_dir;

/* WrapPanel ItemsStretch matching pinned WinUI WrapPanelItemsStretch. */
typedef enum astra_wrap_stretch {
    ASTRA_WRAP_STRETCH_NONE = 0,
    ASTRA_WRAP_STRETCH_LAST = 1
} astra_wrap_stretch;

/* Per-subtree requested theme (Default inherits from parent/window; High Contrast always overrides Light/Dark). */
typedef enum astra_requested_theme {
    ASTRA_REQ_THEME_DEFAULT = 0,
    ASTRA_REQ_THEME_DARK,
    ASTRA_REQ_THEME_LIGHT,
    ASTRA_REQ_THEME_CONTRAST
} astra_requested_theme;

/* One per-node named resource override (kind 1 = brush ARGB, kind 2 = 4-component value). */
typedef struct astra_resource_override {
    uint8_t kind;
    uint8_t scope;
    uint16_t id;
    uint32_t argb;
    astra_fixed val[4];
} astra_resource_override;

/* Maximum compiled theme transition declarations stored on a single node collection. */
#define ASTRA_NODE_MAX_TRANSITIONS 8

/* Collection scope of a compiled theme transition declaration. */
typedef enum astra_transition_scope {
    ASTRA_TRANS_SCOPE_SELF = 0,          /* UIElement.Transitions */
    ASTRA_TRANS_SCOPE_CHILDREN = 1,      /* Panel.ChildrenTransitions */
    ASTRA_TRANS_SCOPE_ITEM_CONTAINER = 2 /* ItemsControl.ItemContainerTransitions */
} astra_transition_scope;

/* One compiled theme transition declaration attached to a control or panel (preserving per-declaration values). */
typedef struct astra_transition_decl {
    astra_element_kind kind;
    astra_fixed from_h;
    astra_fixed from_v;
    bool has_from_h;
    bool has_from_v;
    bool is_staggering;
    astra_element_kind nav_info; /* ASTRA_ELEM_DRILL_IN_NAV_INFO / SUPPRESS for NavigationThemeTransition */
    astra_transition_scope scope;
} astra_transition_decl;

/* Sibling-relative constraint slots on RelativePanel children (name-resolved at layout time). */
typedef enum astra_rel_slot {
    ASTRA_REL_LEFT_OF = 0,
    ASTRA_REL_ABOVE = 1,
    ASTRA_REL_RIGHT_OF = 2,
    ASTRA_REL_BELOW = 3,
    ASTRA_REL_ALIGN_LEFT = 4,
    ASTRA_REL_ALIGN_TOP = 5,
    ASTRA_REL_ALIGN_RIGHT = 6,
    ASTRA_REL_ALIGN_BOTTOM = 7,
    ASTRA_REL_ALIGN_HCENTER = 8,
    ASTRA_REL_ALIGN_VCENTER = 9,
    ASTRA_REL_COUNT = 10
} astra_rel_slot;

/* Bitmask flags for RelativePanel panel-edge alignment attached properties. */
typedef enum astra_rel_panel_flags {
    ASTRA_REL_PANEL_NONE = 0u,
    ASTRA_REL_PANEL_LEFT = 1u << 0,
    ASTRA_REL_PANEL_TOP = 1u << 1,
    ASTRA_REL_PANEL_RIGHT = 1u << 2,
    ASTRA_REL_PANEL_BOTTOM = 1u << 3,
    ASTRA_REL_PANEL_HCENTER = 1u << 4,
    ASTRA_REL_PANEL_VCENTER = 1u << 5
} astra_rel_panel_flags;

/* Layout failure code reported on astra_tree (e.g. RelativePanel cycle or missing sibling, VSWG OOM). */
typedef enum astra_layout_error {
    ASTRA_LAYOUT_OK = 0,
    ASTRA_LAYOUT_ERR_CYCLE = 1,
    ASTRA_LAYOUT_ERR_MISSING_TARGET = 2,
    ASTRA_LAYOUT_ERR_OOM = 3
} astra_layout_error;

/* Flow direction controlling horizontal layout mirroring. */
typedef enum astra_flow_dir {
    ASTRA_FLOW_LTR = 0,
    ASTRA_FLOW_RTL
} astra_flow_dir;

/* Grid track sizing unit (Pixel, Auto, or Star). */
typedef enum astra_grid_unit {
    ASTRA_GRID_STAR = 0,
    ASTRA_GRID_AUTO,
    ASTRA_GRID_PIXEL
} astra_grid_unit;

/* One RowDefinition or ColumnDefinition of a Grid. */
typedef struct astra_grid_def {
    astra_grid_unit unit;
    astra_fixed value;
    astra_fixed min_size;
    astra_fixed max_size;
} astra_grid_def;

/* Bitmask of properties that have a local override or template binding on an element. */
typedef enum astra_prop_bit {
    ASTRA_PBIT_PADDING = 1u << 0,
    ASTRA_PBIT_BORDER_THICKNESS = 1u << 1,
    ASTRA_PBIT_H_CONTENT_ALIGN = 1u << 2,
    ASTRA_PBIT_V_CONTENT_ALIGN = 1u << 3,
    ASTRA_PBIT_FLOW_DIR = 1u << 4,
    ASTRA_PBIT_WIDTH = 1u << 5,
    ASTRA_PBIT_HEIGHT = 1u << 6,
    ASTRA_PBIT_MIN_WIDTH = 1u << 7,
    ASTRA_PBIT_MIN_HEIGHT = 1u << 8,
    ASTRA_PBIT_MAX_WIDTH = 1u << 9,
    ASTRA_PBIT_MAX_HEIGHT = 1u << 10,
    ASTRA_PBIT_MARGIN = 1u << 11,
    ASTRA_PBIT_SPACING = 1u << 12
} astra_prop_bit;

/* Bitmask of layout-affecting properties currently overridden by a visual state. */
typedef enum astra_state_prop_bit {
    ASTRA_SBIT_WIDTH = 1u << 0,
    ASTRA_SBIT_HEIGHT = 1u << 1,
    ASTRA_SBIT_MARGIN = 1u << 2,
    ASTRA_SBIT_VISIBILITY = 1u << 3,
    ASTRA_SBIT_H_ALIGN = 1u << 4,
    ASTRA_SBIT_V_ALIGN = 1u << 5,
    ASTRA_SBIT_BORDER_THICKNESS = 1u << 6
} astra_state_prop_bit;

/* One element in the portable UI tree. */
typedef struct astra_node {
    astra_element_kind kind;
    const char *name;
    struct astra_node *parent;
    struct astra_node *templated_parent;
    struct astra_node **children;
    uint32_t child_count;
    uint32_t child_cap;

    /* Box and alignment properties. */
    astra_fixed width;
    astra_fixed height;
    astra_fixed min_width;
    astra_fixed min_height;
    astra_fixed max_width;
    astra_fixed max_height;
    astra_fixed intrinsic_width;
    astra_fixed intrinsic_height;
    astra_thickness margin;
    astra_thickness padding;
    astra_thickness default_padding;
    astra_thickness border_thickness;
    astra_thickness default_border_thickness;
    astra_align h_align;
    astra_align v_align;
    astra_align h_content_align;
    astra_align default_h_content_align;
    astra_align v_content_align;
    astra_align default_v_content_align;
    astra_visibility visibility;
    astra_flow_dir flow_direction;
    bool use_layout_rounding;

    /* Property override and TemplateBinding masks. */
    uint32_t local_mask;
    uint32_t bind_mask;

    /* Visual-state presentation overrides and saved underlying local values. */
    uint32_t state_mask;
    astra_fixed base_width;
    astra_fixed base_height;
    astra_thickness base_margin;
    astra_visibility base_visibility;
    astra_align base_h_align;
    astra_align base_v_align;
    astra_thickness base_border_thickness;

    /* StackPanel properties. */
    astra_orientation orientation;
    astra_fixed spacing;

    /* Grid panel and attached child properties. */
    astra_grid_def *rows;
    uint32_t row_count;
    astra_grid_def *cols;
    uint32_t col_count;
    astra_fixed row_spacing;
    astra_fixed col_spacing;
    uint32_t grid_row;
    uint32_t grid_col;
    uint32_t grid_row_span;
    uint32_t grid_col_span;

    /* Layout invalidation and cached pass results. */
    bool measure_dirty;
    bool arrange_dirty;
    bool has_measured;
    bool has_arranged;
    bool measured_inf_w;
    bool measured_inf_h;
    astra_size last_avail;
    astra_rect last_arrange_rect;
    astra_rect last_parent_abs;
    astra_flow_dir last_parent_flow;
    astra_fixed last_measure_scale;
    astra_fixed last_arrange_scale;
    astra_size desired_size;
    astra_size unclipped_desired;
    astra_rect layout_rect;
    astra_rect absolute_rect;
    bool had_prev_abs_rect;
    bool reposition_pending;
    astra_rect prev_abs_rect;
    bool paint_dirty;
    bool had_prev_rect;
    astra_rect prev_absolute_rect;
    bool had_prev_device_rect;
    int32_t prev_dev_left, prev_dev_top, prev_dev_right, prev_dev_bottom;
    astra_thickness paint_outset;

    /* Optional RenderTransform applied around (render_transform_origin_x * w, render_transform_origin_y * h). */
    bool has_render_transform;
    astra_transform render_transform;
    astra_fixed render_transform_origin_x;
    astra_fixed render_transform_origin_y;
    const char *render_transform_name;
    astra_element_kind render_transform_kind;

    /* Distinct ThemeTransition presentation transform & opacity (composed with, never overwriting, authored values). */
    bool has_transition_transform;
    astra_transform transition_transform;
    astra_fixed transition_origin_x;
    astra_fixed transition_origin_y;
    astra_fixed transition_opacity;
    astra_transition_decl transition_decls[ASTRA_NODE_MAX_TRANSITIONS];
    uint32_t transition_decl_count;

    /* Opacity (0..ASTRA_ONE, default ASTRA_ONE) and compiled Path element properties. */
    astra_fixed opacity;
    astra_fixed base_opacity;
    uint32_t path_seg_start;
    uint32_t path_seg_count;
    uint8_t path_fill_rule;
    astra_icon_id path_icon_id;
    int path_stretch;
    astra_fixed path_stroke_thickness;
    uint8_t path_start_cap;
    uint8_t path_end_cap;
    uint8_t path_dash_cap;
    uint8_t path_line_join;
    astra_fixed path_miter_limit;
    astra_fixed path_dash_offset;
    uint32_t path_dash_start;
    uint32_t path_dash_count;
    bool path_has_fill;
    enum astra_brush_id path_fill_brush;
    uint32_t path_fill_argb;
    bool path_has_stroke;
    enum astra_brush_id path_stroke_brush;
    uint32_t path_stroke_argb;
    bool has_foreground;
    enum astra_brush_id foreground_brush;
    uint32_t foreground_argb;
    astra_fixed font_size;
    astra_fixed effective_font_size; /* scaled font size produced by astra_resources_apply_text_scale (0 = use font_size) */
    bool text_scale_disabled;     /* true when IsTextScaleFactorEnabled="False" opts out of OS text scaling */
    const struct astra_font *text_font; /* optional font for ASTRA_ELEM_TEXT_BLOCK measurement and drawing */
    const char *text_utf8;           /* optional borrowed UTF-8 text for ASTRA_ELEM_TEXT_BLOCK */
    size_t text_len;                 /* byte length of text_utf8 */
    bool (*text_measure)(astra_allocator alloc, const struct astra_node *node, astra_fixed max_width,
                         bool wrap, astra_fixed *out_width, astra_fixed *out_height);
    bool path_eff_has_stroke;
    astra_fixed path_eff_stroke_thickness;
    const char *path_data_binding;
    bool path_applied_valid;
    uint8_t path_applied_kind;
    uint32_t path_applied_a;
    uint32_t path_applied_b;
    uint8_t path_applied_c;

    /* Canvas attached properties. */
    astra_fixed canvas_left;
    astra_fixed canvas_top;
    int32_t canvas_z;

    /* Viewbox properties and distinct Viewbox scaling transform (never overwrites child render_transform). */
    astra_stretch viewbox_stretch;
    astra_stretch_dir viewbox_stretch_dir;
    bool has_viewbox_transform;
    astra_transform viewbox_transform;

    /* UniformGrid properties (reuses row_spacing, col_spacing, padding, border_thickness). */
    uint32_t uniform_rows;
    uint32_t uniform_cols;
    uint32_t uniform_first_col;

    /* WrapPanel properties (reuses orientation, padding, border_thickness). */
    astra_fixed item_spacing;
    astra_fixed line_spacing;
    astra_wrap_stretch wrap_stretch;
    astra_fixed wrap_measure_u;

    /* RelativePanel attached properties (node-owned heap strings so any length sibling name survives without truncation). */
    char *rel_target[ASTRA_REL_COUNT];
    size_t rel_target_cap[ASTRA_REL_COUNT];
    uint32_t rel_panel_flags;

    /* VariableSizedWrapGrid, ItemsWrapGrid, and ItemsStackPanel properties. */
    astra_fixed item_width;
    astra_fixed item_height;
    int32_t max_rows_or_cols;
    astra_align h_children_align;
    astra_align v_children_align;
    int32_t vswg_row_span;
    int32_t vswg_col_span;
    astra_fixed vswg_measured_iw;
    astra_fixed vswg_measured_ih;
    uint32_t vswg_measured_ipl;
    uint32_t vswg_measured_max_lines;
    uint32_t vswg_used_lines;
    uint32_t vswg_used_items;
    bool vswg_has_measured_grid;
    bool vswg_placed;
    uint32_t vswg_col;
    uint32_t vswg_row;
    uint32_t vswg_draw_ispan;
    uint32_t vswg_lspan;
    astra_thickness group_padding;
    bool is_group_header;
    bool layout_overflowed;

    /* Cached stable paint order for Canvas children (O(N log N) rebuild on child/Z mutation, O(1) reuse). */
    struct astra_node **paint_order_cache;
    uint32_t paint_order_cap;
    bool paint_order_dirty;
    bool paint_order_cached;

    /* Per-subtree theme, subtree accent, resource overrides, resource-backed bindings, and live interactive state. */
    astra_requested_theme requested_theme;
    bool has_subtree_accent;
    uint32_t subtree_accent_argb;
    bool has_resolved_theme;
    astra_theme resolved_theme;
    uint32_t resolved_palette_hash;
    uint32_t resolved_button_geom_hash;
    astra_resource_override *res_overrides;
    uint32_t res_override_count;
    uint32_t res_override_cap;
    bool has_theme_bg_brush;
    enum astra_brush_id theme_bg_brush;
    uint32_t resolved_bg_argb;
    uint32_t resolved_bg_argb_end;
    bool has_theme_border_brush;
    enum astra_brush_id theme_border_brush;
    uint32_t resolved_border_argb;
    uint32_t resolved_border_argb_end;
    bool has_theme_padding_val;
    enum astra_value_id theme_padding_val;
    bool has_local_padding;
    astra_thickness theme_padding_cache;
    bool has_theme_border_val;
    enum astra_value_id theme_border_val;
    bool has_local_border_thickness;
    astra_thickness theme_border_cache;
    bool has_theme_width_val;
    enum astra_value_id theme_width_val;
    bool has_theme_height_val;
    enum astra_value_id theme_height_val;
    bool has_theme_min_width_val;
    enum astra_value_id theme_min_width_val;
    bool has_theme_min_height_val;
    enum astra_value_id theme_min_height_val;
    bool has_theme_max_width_val;
    enum astra_value_id theme_max_width_val;
    bool has_theme_max_height_val;
    enum astra_value_id theme_max_height_val;
    bool has_theme_margin_val;
    enum astra_value_id theme_margin_val;
    bool has_theme_spacing_val;
    enum astra_value_id theme_spacing_val;
    bool has_resolved_path_paint;
    uint32_t resolved_path_fill_argb;
    uint32_t resolved_path_stroke_argb;
    struct astra_state_machine *bound_sm;

    bool is_focused;
    uint32_t selection_start;
    uint32_t selection_end;
    astra_fixed scroll_x;
    astra_fixed scroll_y;
    char text[64];

    /* Input, focus, and system focus visual properties (D01 T01 s6). */
    struct astra_tree *owner_tree;
    uint64_t node_uid;
    struct astra_node *detached_from_parent;
    bool destroying;
    bool is_enabled;
    bool is_tab_stop;
    bool is_hit_test_visible;
    int32_t tab_index;
    uint8_t tab_navigation;       /* astra_tab_navigation: 0=Local, 1=Cycle, 2=Once */
    uint8_t xy_focus_navigation;  /* astra_xy_focus_nav: 0=Auto, 1=Disabled, 2=Enabled */
    uint8_t xy_focus_strategy;    /* astra_xy_focus_strategy: 0=Auto (Projection), 1=Projection, 2=Distance */
    uint8_t focus_state;          /* astra_focus_state: 0=Unfocused, 1=Pointer, 2=Programmatic, 3=Keyboard */
    bool use_system_focus_visuals;
    char access_key[28];
    bool has_corner_radius;
    astra_radii corner_radius;
    astra_thickness focus_visual_margin;
    astra_thickness focus_visual_primary_thickness;
    astra_thickness focus_visual_secondary_thickness;
    bool has_focus_primary_brush;
    enum astra_brush_id focus_primary_brush;
    bool has_focus_secondary_brush;
    enum astra_brush_id focus_secondary_brush;
} astra_node;

/* Focus acquisition source matching WinUI FocusState. */
typedef enum astra_focus_state {
    ASTRA_FOCUS_UNFOCUSED = 0,
    ASTRA_FOCUS_POINTER = 1,
    ASTRA_FOCUS_PROGRAMMATIC = 2,
    ASTRA_FOCUS_KEYBOARD = 3
} astra_focus_state;

/* Container Tab traversal mode matching WinUI KeyboardNavigationMode. */
typedef enum astra_tab_navigation {
    ASTRA_TAB_NAV_LOCAL = 0,
    ASTRA_TAB_NAV_CYCLE = 1,
    ASTRA_TAB_NAV_ONCE = 2
} astra_tab_navigation;

/* Directional XYFocus navigation strategy matching WinUI XYFocusNavigationStrategy. */
typedef enum astra_xy_focus_strategy {
    ASTRA_XY_STRATEGY_AUTO = 0,
    ASTRA_XY_STRATEGY_PROJECTION = 1,
    ASTRA_XY_STRATEGY_DISTANCE = 2
} astra_xy_focus_strategy;

/* Directional XYFocus enablement matching WinUI XYFocusKeyboardNavigationMode. */
typedef enum astra_xy_focus_nav {
    ASTRA_XY_FOCUS_AUTO = 0,
    ASTRA_XY_FOCUS_DISABLED = 1,
    ASTRA_XY_FOCUS_ENABLED = 2
} astra_xy_focus_nav;

/* Tree observer notification reason for automatic input/focus/transition tracking. */
typedef enum astra_tree_obs_kind {
    ASTRA_TREE_OBS_DETACH = 0,
    ASTRA_TREE_OBS_DESTROY = 1,
    ASTRA_TREE_OBS_STATE_CHANGE = 2,
    ASTRA_TREE_OBS_INSERT = 3,
    ASTRA_TREE_OBS_REPLACE = 4,
    ASTRA_TREE_OBS_REPOSITION = 5
} astra_tree_obs_kind;

/* Callback registered on astra_tree to clean up input/focus references before detachment or state loss. */
typedef void (*astra_tree_observer_fn)(struct astra_tree *tree, astra_node *node, astra_tree_obs_kind kind, ASTRA_CONTEXT void *ctx);

/* Maximum number of observer hooks attached to one astra_tree (e.g., input + focus managers). */
#define ASTRA_TREE_MAX_OBSERVERS 4

/* Registered tree observer entry. */
typedef struct astra_tree_observer {
    astra_tree_observer_fn fn;
    ASTRA_CONTEXT void *ctx;
} astra_tree_observer;

/* Maximum number of detached/destroyed subtree bounds buffered before overflowing to a full repaint. */
#define ASTRA_TREE_PENDING_DAMAGE_CAP 32

/* Maximum nested observer dispatch depth tracked for live-node survival across destructive callbacks. */
#define ASTRA_TREE_MAX_NOTIFY_DEPTH 16

/* Element tree owning the allocator, root pointer, detached-subtree damage queue, and layout diagnostics. */
typedef struct astra_tree {
    astra_allocator alloc;
    astra_node *root;
    uint32_t node_count;
    astra_rect pending_damage[ASTRA_TREE_PENDING_DAMAGE_CAP];
    uint32_t pending_damage_count;
    int32_t pending_dev_damage[ASTRA_TREE_PENDING_DAMAGE_CAP][4];
    uint32_t pending_dev_damage_count;
    bool pending_damage_overflow;
    astra_layout_error layout_error;
    char layout_error_name[128];
    astra_tree_observer observers[ASTRA_TREE_MAX_OBSERVERS];
    uint32_t observer_count;
    bool destroying;
    astra_node *replacing_node;
    astra_node *replacing_new;
    astra_node *notifying_stack[ASTRA_TREE_MAX_NOTIFY_DEPTH];
    uint32_t notifying_depth;
    bool has_pending_repositions;
    uint64_t next_node_uid;
} astra_tree;

/* Initialise an empty element tree with a caller-supplied allocator. Returns false if invalid. */
bool astra_tree_init(astra_tree *tree, astra_allocator alloc);

/* Destroy every node reachable from tree->root and reset the tree to empty. */
void astra_tree_destroy(astra_tree *tree);

/* Create a detached element node with WinUI defaults. Returns NULL on allocation failure. */
astra_node *astra_tree_create_node(astra_tree *tree, astra_element_kind kind, const char *name);

/* Destroy a detached subtree (or detach from parent/root first) and release all memory. */
void astra_tree_destroy_subtree(astra_tree *tree, astra_node *node);

/* Append child to parent. On allocation failure, leaves parent and child unchanged and returns false. */
bool astra_tree_append_child(astra_tree *tree, astra_node *parent, astra_node *child);

/* Insert child at index in parent. On allocation failure, leaves parent and child unchanged and returns false. */
bool astra_tree_insert_child(astra_tree *tree, astra_node *parent, uint32_t index, astra_node *child);

/* Remove child from its parent without destroying it. Invalidates parent measure. */
bool astra_tree_remove_child(astra_tree *tree, astra_node *parent, astra_node *child);

/* Replace existing child at index with replacement, returning the removed child (or NULL on error). */
astra_node *astra_tree_replace_child(astra_tree *tree, astra_node *parent, uint32_t index, astra_node *replacement);

/* Find the first descendant (or self) matching name. */
astra_node *astra_tree_find_by_name(astra_node *root, const char *name);

/* Mark node and its ancestors measure-dirty and arrange-dirty. */
void astra_tree_invalidate_measure(astra_node *node);

/* Mark node and its ancestors arrange-dirty. */
void astra_tree_invalidate_arrange(astra_node *node);

/* Mark node as needing a visual repaint (e.g. brush/color/state change without geometry change). */
void astra_tree_invalidate_paint(astra_node *node);

/* Set optional local-space visual paint outset (e.g. magnified glyph filter overhang, shadow, or stroke)
   so dirty-rectangle collection invalidates pixels painted beyond node->absolute_rect; negative sides clamp to 0. */
void astra_node_set_paint_outset(astra_node *node, astra_thickness outset);

/* Set or replace node's RenderTransform and normalized origin [0..ASTRA_ONE]; marks node and subtree paint-dirty. */
void astra_node_set_render_transform(astra_node *node, const astra_transform *transform, astra_fixed origin_x, astra_fixed origin_y);

/* Clear node's RenderTransform back to identity; marks node and subtree paint-dirty. */
void astra_node_clear_render_transform(astra_node *node);

/* Set Grid row definitions transactionally; on allocation failure, existing rows remain intact. */
bool astra_tree_set_grid_rows(astra_tree *tree, astra_node *grid, const astra_grid_def *defs, uint32_t count);

/* Set Grid column definitions transactionally; on allocation failure, existing columns remain intact. */
bool astra_tree_set_grid_cols(astra_tree *tree, astra_node *grid, const astra_grid_def *defs, uint32_t count);

/* Set explicit Width/Height (use ASTRA_FIXED_AUTO for Auto). Invalidates measure on change. */
void astra_node_set_size(astra_node *node, astra_fixed width, astra_fixed height);

/* Set MinWidth/MinHeight/MaxWidth/MaxHeight constraints. Invalidates measure on change. */
void astra_node_set_min_max(astra_node *node, astra_fixed min_w, astra_fixed min_h, astra_fixed max_w, astra_fixed max_h);

/* Set intrinsic content size for leaf elements. Invalidates measure on change. */
void astra_node_set_intrinsic_size(astra_node *node, astra_fixed width, astra_fixed height);

/* Set Margin. Invalidates measure on change. */
void astra_node_set_margin(astra_node *node, astra_thickness margin);

/* Set local Padding override (flows to TemplateBinding children). Invalidates measure on change. */
void astra_node_set_padding(astra_node *node, astra_thickness padding);

/* Clear local Padding override back to template/style default. Invalidates measure on change. */
void astra_node_clear_padding(astra_node *node);

/* Set local BorderThickness override (flows to TemplateBinding children). Invalidates measure on change. */
void astra_node_set_border_thickness(astra_node *node, astra_thickness thickness);

/* Clear local BorderThickness override back to template/style default. Invalidates measure on change. */
void astra_node_clear_border_thickness(astra_node *node);

/* Set HorizontalAlignment and VerticalAlignment. Invalidates arrange on change. */
void astra_node_set_alignment(astra_node *node, astra_align h_align, astra_align v_align);

/* Set local HorizontalContentAlignment and VerticalContentAlignment overrides. Invalidates measure on change. */
void astra_node_set_content_alignment(astra_node *node, astra_align h_align, astra_align v_align);

/* Clear local content alignment overrides back to template/style defaults. Invalidates measure on change. */
void astra_node_clear_content_alignment(astra_node *node);

/* Set Visibility (Visible or Collapsed). Invalidates measure on change. */
void astra_node_set_visibility(astra_node *node, astra_visibility visibility);

/* Set explicit FlowDirection override on node. Invalidates arrange on change. */
void astra_node_set_flow_direction(astra_node *node, astra_flow_dir dir);

/* Set UseLayoutRounding (default true). Invalidates measure on change. */
void astra_node_set_layout_rounding(astra_node *node, bool enabled);

/* Set StackPanel orientation and spacing. Invalidates measure on change. */
void astra_node_set_stack(astra_node *node, astra_orientation orientation, astra_fixed spacing);

/* Set Grid RowSpacing and ColumnSpacing. Invalidates measure on change. */
void astra_node_set_grid_spacing(astra_node *node, astra_fixed row_spacing, astra_fixed col_spacing);

/* Set Grid.Row, Grid.Column, Grid.RowSpan, Grid.ColumnSpan attached properties. Invalidates measure on change. */
void astra_node_set_grid_cell(astra_node *node, uint32_t row, uint32_t col, uint32_t row_span, uint32_t col_span);

/* Set Canvas.Left and Canvas.Top attached properties. Invalidates parent arrange and paint on change. */
void astra_node_set_canvas_pos(astra_node *node, astra_fixed left, astra_fixed top);

/* Set Canvas.ZIndex attached property. Invalidates parent and node paint on change. */
void astra_node_set_canvas_z(astra_node *node, int32_t z_index);

/* Fill out_children (up to cap) with parent's children in stable back-to-front paint order
   (sorted ascending by canvas_z preserving insertion order on ASTRA_ELEM_CANVAS). Returns child count. */
uint32_t astra_node_paint_order(const astra_node *parent, astra_node **out_children, uint32_t cap);

/* Return parent's children in stable back-to-front paint order (ascending Canvas.ZIndex for Canvas,
   insertion order otherwise), reusing a lazily updated O(N log N) cache on parent so repeated paint
   and hit-test walks run in O(N). */
astra_node *const *astra_node_sorted_children(astra_node *parent, uint32_t *out_count);

/* Set Viewbox Stretch and StretchDirection. Invalidates measure, arrange, and paint on change. */
void astra_node_set_viewbox_stretch(astra_node *node, astra_stretch stretch, astra_stretch_dir dir);

/* Set UniformGrid Rows, Columns, and FirstColumn (0 = auto rows/cols). Invalidates measure on change. */
void astra_node_set_uniform_grid(astra_node *node, uint32_t rows, uint32_t cols, uint32_t first_col);

/* Set WrapPanel Orientation, ItemSpacing, LineSpacing, and ItemsStretch. Invalidates measure on change. */
void astra_node_set_wrap_panel(astra_node *node, astra_orientation orientation, astra_fixed item_spacing,
                            astra_fixed line_spacing, astra_wrap_stretch stretch);

/* Set or clear one RelativePanel sibling constraint by sibling name (copied into node-owned
   64-byte storage; NULL or empty string clears). Invalidates parent measure on change. */
void astra_node_set_relative_target(astra_node *node, astra_rel_slot slot, const char *target_name);

/* Set RelativePanel panel-edge alignment bitmask (ASTRA_REL_PANEL_*). Invalidates parent measure on change. */
void astra_node_set_relative_panel_flags(astra_node *node, uint32_t flags);

/* Set VariableSizedWrapGrid / ItemsWrapGrid orientation, item size, and MaximumRowsOrColumns. Invalidates measure. */
void astra_node_set_wrap_grid(astra_node *node, astra_orientation orientation, astra_fixed item_width,
                           astra_fixed item_height, int32_t max_rows_or_cols);

/* Set VariableSizedWrapGrid.RowSpan and ColumnSpan attached properties. Invalidates parent measure on change. */
void astra_node_set_vswg_span(astra_node *node, int32_t row_span, int32_t col_span);

/* Set VariableSizedWrapGrid HorizontalChildrenAlignment and VerticalChildrenAlignment. Invalidates arrange on change. */
void astra_node_set_vswg_children_alignment(astra_node *node, astra_align h_align, astra_align v_align);

/* Set ItemsStackPanel / ItemsWrapGrid GroupPadding. Invalidates measure on change. */
void astra_node_set_group_padding(astra_node *node, astra_thickness group_padding);

/* Mark a child inside ItemsStackPanel / ItemsWrapGrid as a group header container. Invalidates parent measure. */
void astra_node_set_group_header(astra_node *node, bool is_group_header);

/* Set per-subtree RequestedTheme (DEFAULT, DARK, or LIGHT; ASTRA_REQ_THEME_CONTRAST is rejected on nodes). */
bool astra_node_set_requested_theme(astra_node *node, astra_requested_theme theme);

/* Set or clear a per-subtree accent colour override (derives the 6 shades for this subtree only). */
void astra_node_set_subtree_accent(astra_node *node, bool active, uint32_t accent_argb);

/* Clear local Padding override so any theme-resource Padding value takes effect immediately. */
void astra_node_clear_local_padding(astra_node *node);

/* Clear local BorderThickness override so any theme-resource BorderThickness value takes effect immediately. */
void astra_node_clear_local_border_thickness(astra_node *node);

/* Update a node's themed Padding default and propagate to template-bound children. */
bool astra_node_refresh_theme_padding(astra_node *node, astra_thickness padding);

/* Update a node's themed BorderThickness default and propagate to template-bound children. */
bool astra_node_refresh_theme_border_thickness(astra_node *node, astra_thickness thickness);

/* Bind a node's background and/or border brush IDs for in-place restyling via astra_resources_restyle_tree. */
void astra_node_bind_theme_brushes(astra_node *node, bool has_bg, enum astra_brush_id bg_brush,
                                bool has_border, enum astra_brush_id border_brush);

/* Bind a node's padding and/or border-thickness value IDs for in-place restyling via astra_resources_restyle_tree. */
void astra_node_bind_theme_values(astra_node *node, bool has_padding, enum astra_value_id padding_val,
                               bool has_border, enum astra_value_id border_val);

/* Attach an optional astra_state_machine to node so astra_resources_restyle_tree refreshes it in place. */
void astra_node_bind_state_machine(astra_node *node, struct astra_state_machine *sm);

/* Apply distinct transition presentation transform and opacity without overwriting authored RenderTransform or Opacity. */
void astra_node_set_transition_presentation(astra_node *node, bool has_transform, const astra_transform *transform,
                                         astra_fixed origin_x, astra_fixed origin_y, astra_fixed transition_opacity);

/* Clear transition presentation state, restoring pure authored RenderTransform and Opacity. */
void astra_node_clear_transition_presentation(astra_node *node);

/* Return effective node opacity (authored opacity * transition_opacity) in [0, ASTRA_ONE]. */
astra_fixed astra_node_effective_opacity(const astra_node *node);

/* Append one compiled theme transition declaration to node's transition collection. Returns false if full. */
bool astra_node_add_transition_decl(astra_node *node, const astra_transition_decl *decl);

/* Atomically replace node's transition declarations (returns false without mutating on overflow). */
bool astra_node_set_transition_decls(astra_node *node, const astra_transition_decl *decls, uint32_t count);

/* Apply or clear a visual-state presentation override for Width without losing the local value. */
void astra_node_set_state_width(astra_node *node, bool active, astra_fixed width);

/* Apply or clear a visual-state presentation override for Height without losing the local value. */
void astra_node_set_state_height(astra_node *node, bool active, astra_fixed height);

/* Apply or clear a visual-state presentation override for Margin without losing the local value. */
void astra_node_set_state_margin(astra_node *node, bool active, astra_thickness margin);

/* Apply or clear a visual-state presentation override for Visibility without losing the local value. */
void astra_node_set_state_visibility(astra_node *node, bool active, astra_visibility visibility);

/* Apply or clear a visual-state presentation override for HorizontalAlignment without losing the local value. */
void astra_node_set_state_h_align(astra_node *node, bool active, astra_align align);

/* Apply or clear a visual-state presentation override for VerticalAlignment without losing the local value. */
void astra_node_set_state_v_align(astra_node *node, bool active, astra_align align);

/* Apply or clear a visual-state presentation override for BorderThickness without losing the local value. */
void astra_node_set_state_border_thickness(astra_node *node, bool active, astra_thickness thickness);

/* Resolve effective Padding on node (following TemplateBinding when active). */
astra_thickness astra_node_effective_padding(const astra_node *node);

/* Resolve effective BorderThickness on node (following TemplateBinding when active). */
astra_thickness astra_node_effective_border_thickness(const astra_node *node);

/* Resolve effective HorizontalContentAlignment on node (following TemplateBinding when active). */
astra_align astra_node_effective_h_content_align(const astra_node *node);

/* Resolve effective VerticalContentAlignment on node (following TemplateBinding when active). */
astra_align astra_node_effective_v_content_align(const astra_node *node);

/* Resolve effective FlowDirection on node (inheriting from ancestors if unset). */
astra_flow_dir astra_node_effective_flow_direction(const astra_node *node);

/* Queue a device-pixel damage rectangle on tree (drained by astra_dirty_collect_tree). */
void astra_tree_add_pending_dev_damage(astra_tree *tree, int32_t left, int32_t top, int32_t right, int32_t bottom);

/* Register an observer callback on tree (called on subtree detach, destroy, disable, or collapse). */
bool astra_tree_add_observer(astra_tree *tree, astra_tree_observer_fn fn, ASTRA_CONTEXT void *ctx);

/* Unregister a previously registered observer callback from tree. */
void astra_tree_remove_observer(astra_tree *tree, astra_tree_observer_fn fn, ASTRA_CONTEXT void *ctx);

/* Queue node for a post-layout ASTRA_TREE_OBS_REPOSITION notification (never fires observers inside layout recursion). */
void astra_tree_queue_reposition(astra_tree *tree, astra_node *node);

/* Drain all queued post-layout ASTRA_TREE_OBS_REPOSITION notifications safely after layout completes. */
void astra_tree_flush_repositions(astra_tree *tree);

/* Set whether node is enabled for input and focus. Notifies tree observers when disabling. */
void astra_node_set_enabled(astra_node *node, bool enabled);

/* Set whether node participates in Tab/keyboard focus traversal. */
void astra_node_set_tab_stop(astra_node *node, bool is_tab_stop);

/* Set whether node participates in pointer hit-testing. */
void astra_node_set_hit_test_visible(astra_node *node, bool visible);

/* Set explicit TabIndex (INT32_MAX means default visual tree order). */
void astra_node_set_tab_index(astra_node *node, int32_t tab_index);

/* Set container Tab traversal mode (Local, Cycle, or Once). */
void astra_node_set_tab_navigation(astra_node *node, astra_tab_navigation mode);

/* Set directional XYFocusKeyboardNavigation mode (Auto, Disabled, or Enabled). */
void astra_node_set_xy_focus_navigation(astra_node *node, astra_xy_focus_nav mode);

/* Set directional XYFocus navigation strategy (Auto/Projection vs Distance). */
void astra_node_set_xy_focus_strategy(astra_node *node, astra_xy_focus_strategy strategy);

/* Set access key string (up to 7 UTF-8/ASCII bytes; NULL or empty clears). */
void astra_node_set_access_key(astra_node *node, const char *key);

/* Enable or disable WinUI two-ring system focus visuals on node. */
void astra_node_set_use_system_focus_visuals(astra_node *node, bool use_visuals);

/* Set per-corner CornerRadius on node (used by border drawing and system focus visual corners). */
void astra_node_set_corner_radius(astra_node *node, astra_radii radii);

/* Set per-edge FocusVisualMargin (negative values expand outward around layout bounds). */
void astra_node_set_focus_visual_margin(astra_node *node, astra_thickness margin);

/* Set primary (outer) and secondary (inner) focus visual ring thicknesses. */
void astra_node_set_focus_visual_thickness(astra_node *node, astra_thickness primary, astra_thickness secondary);

/* Override primary and secondary focus visual brushes (pass false to revert to theme defaults). */
void astra_node_set_focus_visual_brushes(astra_node *node, bool has_primary, enum astra_brush_id primary,
                                      bool has_secondary, enum astra_brush_id secondary);

/* Return true if node and all its ancestors are enabled. */
bool astra_node_is_effectively_enabled(const astra_node *node);

/* Return true if node and all its ancestors are visible (not Collapsed). */
bool astra_node_is_effectively_visible(const astra_node *node);

/* Return true if node and all its ancestors are visible, enabled, and hit-test visible. */
bool astra_node_is_effectively_hit_test_visible(const astra_node *node);

/* Compute the transformed logical outer bounding box of node's two-ring focus visual (for dirty-rect invalidation). */
bool astra_node_focus_visual_bounds(const astra_node *node, astra_rect *out_rect);

/* Queue a logical damage rectangle into tree's pending_damage buffer (sets overflow flag if full). */
void astra_tree_queue_damage(astra_tree *tree, astra_rect rect);

/* Instantiate a compiled WinUI template (ui/template_data.c) into a new control node subtree,
   resolving theme resources with astra_value(palette, id) and wiring TemplateBindings.
   On any allocation failure, frees all partial nodes and returns NULL leaving tree unchanged. */
astra_node *astra_tree_instantiate_template(astra_tree *tree, const astra_palette *palette, enum astra_template_id id, const char *name);

/* Instantiate a caller-supplied compiled template table (also resolving nested templates such as ItemContainerTransitions). */
astra_node *astra_tree_instantiate_custom_template_ex(
    astra_tree *tree,
    const astra_palette *palette,
    const astra_template *all_templates,
    uint32_t template_count,
    uint32_t tpl_index,
    const astra_template_setter *setters,
    const astra_template_element *elems,
    const astra_template_prop *props,
    const char *name);

/* Instantiate an arbitrary astra_template descriptor with custom tables (used for compiled fixture tests).
   On any allocation failure, frees all partial nodes and returns NULL leaving tree unchanged. */
astra_node *astra_tree_instantiate_custom_template(
    astra_tree *tree,
    const astra_palette *palette,
    const astra_template *tpl,
    const astra_template_setter *setters,
    const astra_template_element *elems,
    const astra_template_prop *props,
    const char *name);

/* Return the node's effective font size (scaled when text scaling has been applied, else base font_size). */
static inline astra_fixed astra_node_effective_font_size(const astra_node *node) {
    if (!node) return 0;
    return (node->effective_font_size > 0) ? node->effective_font_size : node->font_size;
}

#ifdef __cplusplus
}
#endif
