/* Astra UI: compiled WinUI visual state groups, transitions and setters. Portable. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "animate.h"
#include "draw.h"
#include "template.h"
#include "theme.h"
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Maximum number of independent visual state groups in a single control template. */
#define ASTRA_MAX_STATE_GROUPS 8

/* Maximum number of caller-supplied binding values (e.g. TemplateSettings.* or PlaceholderForeground). */
#define ASTRA_MAX_STATE_BINDINGS 16

/* Maximum number of simultaneously active state/transition property tracks across all groups. */
#define ASTRA_MAX_STATE_ENTRIES 64

/* External table bundle used when initializing a state machine on a custom compiled template. */
typedef struct astra_template_tables {
    const astra_template_setter *setters;
    const astra_template_element *elements;
    const astra_template_prop *props;
    const astra_template_group *groups;
    const astra_template_state *states;
    const astra_template_transition *transitions;
    const astra_template_anim *anims;
    const astra_template_keyframe *keyframes;
    const astra_template_path_seg *path_segs;
    uint32_t path_seg_count;
    const astra_fixed *dash_values;
    uint32_t dash_value_count;
} astra_template_tables;

/* One caller-supplied binding value attached to a state machine. */
typedef struct astra_state_binding {
    const char *name;
    astra_template_value value;
} astra_state_binding;

/* Kind of active property entry held by a visual state machine. */
typedef enum astra_state_entry_kind {
    ASTRA_SENTRY_SETTER = 0,
    ASTRA_SENTRY_ANIM,
    ASTRA_SENTRY_GEN_FIXED,
    ASTRA_SENTRY_GEN_COLOR
} astra_state_entry_kind;

/* One active setter, storyboard track, or generated return interpolation owned by a state group. */
typedef struct astra_state_entry {
    astra_state_entry_kind kind;
    uint8_t group_index;
    bool from_transition;
    bool snapped;
    const char *target;
    const char *property;
    const astra_template_anim *anim;
    astra_template_value setter_val;
    astra_fixed start_fixed;
    astra_fixed end_fixed;
    uint32_t start_argb;
    uint32_t end_argb;
    uint32_t start_ms;
    uint32_t duration_ms;
} astra_state_entry;

/* Runtime visual state machine for a compiled WinUI control template. */
typedef struct astra_state_machine {
    const astra_template *tmpl;
    astra_template_tables tables;
    astra_palette palette;
    bool reduced_motion;

    int32_t group_state[ASTRA_MAX_STATE_GROUPS];
    uint32_t group_start_ms[ASTRA_MAX_STATE_GROUPS];
    uint32_t group_trans_dur_ms[ASTRA_MAX_STATE_GROUPS];
    bool group_trans_snapped[ASTRA_MAX_STATE_GROUPS];

    astra_state_entry entries[ASTRA_MAX_STATE_ENTRIES];
    uint32_t entry_count;

    astra_state_binding bindings[ASTRA_MAX_STATE_BINDINGS];
    uint32_t binding_count;

    bool has_bg_transition;
    const char *bg_target;
    astra_brush_transition bg_transition;

    /* Optional subtree resource context (node + value-copied window palette) for per-subtree theme and named overrides. */
    const astra_node *res_node;
    bool has_window_palette;
    astra_palette window_palette_copy;
} astra_state_machine;

/* Initialize a state machine for a compiled template from ui/template_data.c. */
void astra_states_init(astra_state_machine *sm, astra_template_id id, const astra_palette *palette);

/* Initialize a state machine for a custom template and tables (for custom fixtures and tests). */
void astra_states_init_custom(astra_state_machine *sm, const astra_template *tmpl, const astra_template_tables *tables, const astra_palette *palette);

/* Attach a subtree node and window palette so every state brush/value resolves through ui/resources.c. */
void astra_states_set_resource_context(astra_state_machine *sm, const astra_node *node, const astra_palette *window_palette);

/* Refresh a state machine's effective palette and any in-flight BrushTransition target after a theme or override change.
   Returns true if the effective palette or active transition target changed. */
bool astra_states_refresh_theme(astra_state_machine *sm, const astra_palette *window_palette, uint32_t now_ms);

/* Set or update a caller-supplied binding (e.g. TemplateSettings.KnobOffToOnOffset or PlaceholderForeground). */
bool astra_states_set_binding(astra_state_machine *sm, const char *name, astra_template_value value);

/* Remove a caller-supplied binding so fallback resolution applies. */
void astra_states_clear_binding(astra_state_machine *sm, const char *name);

/* Enable or disable reduced-motion mode; enabling immediately snaps in-flight animations and transitions. */
void astra_states_set_reduced_motion(astra_state_machine *sm, bool reduced_motion, uint32_t now_ms);

/* Transition the matching state group to state_name at now_ms; returns false on unknown or unchanged state. */
bool astra_states_go_to(astra_state_machine *sm, const char *state_name, uint32_t now_ms);

/* Return the active state name in group_index, or NULL if no state has been entered in that group. */
const char *astra_states_current(const astra_state_machine *sm, uint32_t group_index);

/* Return true if any storyboard track, generated transition, or brush transition is active at now_ms. */
bool astra_states_is_animating(const astra_state_machine *sm, uint32_t now_ms);

/* Sample a typed template value for (target, property) at now_ms, resolving bindings and fallbacks. */
bool astra_states_sample_value(const astra_state_machine *sm, const char *target, const char *property,
    uint32_t now_ms, astra_template_value *out_val);

/* Sample a 16.16 fixed-point property for (target, property) at now_ms, or fallback if absent. */
astra_fixed astra_states_sample_fixed(const astra_state_machine *sm, const char *target, const char *property,
    uint32_t now_ms, astra_fixed fallback);

/* Sample a straight 0xAARRGGBB color for (target, property) at now_ms, or fallback if absent. */
uint32_t astra_states_sample_color(const astra_state_machine *sm, const char *target, const char *property,
    uint32_t now_ms, uint32_t fallback);

/* Sample a brush property for (target, property) at now_ms, reporting whether a BrushTransition is active. */
bool astra_states_sample_brush(const astra_state_machine *sm, const char *target, const char *property,
    uint32_t now_ms, enum astra_brush_id *out_brush, uint32_t *out_argb, bool *out_is_transitioning);

/* Apply active layout-affecting visual-state overrides to a template element tree without losing local values. */
void astra_states_apply_to_tree(const astra_state_machine *sm, astra_node *root, uint32_t now_ms);

/* Draw a Button using solely the state machine's resolved Background, BorderBrush, and BackgroundSizing. */
void astra_states_draw_button(const astra_state_machine *sm, astra_surface *surface, astra_rect bounds, uint32_t now_ms);

/* Draw a compiled ASTRA_ELEM_PATH node using its arranged bounds, Stretch, Fill/Stroke brushes, dashes,
   Opacity, Visibility, and node device transform (mapping ASTRA_ICON_CHECKMARK to astra_path_sdk_checkmark).
   path_segs, if non-NULL, must match sm->tables.path_segs so bounds validation against path_seg_count holds. */
bool astra_states_draw_path_node(const astra_state_machine *sm, const astra_node *node, astra_surface *surface,
                              astra_allocator alloc, const astra_template_path_seg *path_segs, uint32_t now_ms);

/* Walk a node subtree in stable back-to-front paint order (ascending Canvas.ZIndex for Canvas children
   via astra_node_sorted_children, insertion order otherwise) and draw each visible Path, icon, and text node onto surface. */
bool astra_states_draw_tree(const astra_state_machine *sm, astra_node *root, astra_surface *surface,
                         astra_allocator alloc, uint32_t now_ms);

/* Draw one ASTRA_ELEM_TEXT_BLOCK node onto surface using its effective_font_size (set by astra_resources_apply_text_scale)
   and resolved foreground color under palette. Returns true on draw or when node has no text. */
bool astra_states_draw_text_node(const astra_palette *palette, const astra_node *node, astra_surface *surface, astra_allocator alloc);

#ifdef __cplusplus
}
#endif
