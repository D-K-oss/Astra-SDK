/* Astra UI: WinUI PVL theme transitions (entrance, popup, add/delete, reposition, reorder, content, drill). Portable. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "animate.h"
#include "dirty.h"
#include "draw.h"
#include "frame.h"
#include "template.h"
#include "transform.h"
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Named WinUI theme transition operations. */
typedef enum astra_transition_kind {
    ASTRA_TRANS_ENTRANCE = 0,
    ASTRA_TRANS_POPUP_OPEN,
    ASTRA_TRANS_POPUP_CLOSE,
    ASTRA_TRANS_ADD,
    ASTRA_TRANS_DELETE,
    ASTRA_TRANS_REPOSITION,
    ASTRA_TRANS_REORDER,
    ASTRA_TRANS_CONTENT,
    ASTRA_TRANS_DRILL_IN,
    ASTRA_TRANS_DRILL_OUT,
    ASTRA_TRANS_DRILL_IN_AWAY,
    ASTRA_TRANS_DRILL_OUT_AWAY,
    ASTRA_TRANS_NAV_ENTRANCE_TO,
    ASTRA_TRANS_NAV_ENTRANCE_AWAY,
    ASTRA_TRANS_NAV_ENTRANCE_BACK_TO,
    ASTRA_TRANS_NAV_ENTRANCE_BACK_AWAY,
    ASTRA_TRANS_KIND_COUNT
} astra_transition_kind;

/* Static WinUI PVL timing and curve specification (Q30 control points) for one named theme transition. */
typedef struct astra_transition_spec {
    astra_transition_kind kind;
    const char *xaml_name;
    uint32_t initial_delay_ms;
    uint32_t move_duration_ms;
    uint32_t opacity_duration_ms;
    uint32_t stagger_delay_ms;
    uint32_t stagger_max_items;
    astra_fixed default_from_x;
    astra_fixed default_from_y;
    astra_fixed default_to_x;
    astra_fixed default_to_y;
    astra_fixed from_scale;
    astra_fixed to_scale;
    astra_fixed from_opacity;
    astra_fixed to_opacity;
    astra_fixed origin_x;
    astra_fixed origin_y;
    int64_t spline_x1_q30, spline_y1_q30, spline_x2_q30, spline_y2_q30;
    bool has_opacity_spline;
    int64_t op_spline_x1_q30, op_spline_y1_q30, op_spline_x2_q30, op_spline_y2_q30;
    bool discrete_opacity_at_end;
} astra_transition_spec;

/* Sampled presentation values of a theme transition at one instant. */
typedef struct astra_transition_sample {
    astra_fixed translate_x;
    astra_fixed translate_y;
    astra_fixed scale;
    astra_fixed opacity;
    astra_fixed origin_x;
    astra_fixed origin_y;
    bool active;
} astra_transition_sample;

/* In-flight theme transition state with Q30 spline precision, endpoint-pair reversal, and live reduced-motion snapping. */
typedef struct astra_transition {
    astra_transition_kind kind;
    bool active;
    bool reduced_motion;
    uint32_t start_ms;
    uint32_t delay_ms;
    uint32_t move_duration_ms;
    uint32_t opacity_duration_ms;
    astra_fixed from_x, to_x;
    astra_fixed from_y, to_y;
    astra_fixed from_scale, to_scale;
    astra_fixed from_opacity, to_opacity;
    astra_fixed anchor_from_x, anchor_to_x;
    astra_fixed anchor_from_y, anchor_to_y;
    astra_fixed anchor_from_scale, anchor_to_scale;
    astra_fixed anchor_from_opacity, anchor_to_opacity;
    astra_fixed origin_x, origin_y;
    int64_t spline_x1_q30, spline_y1_q30, spline_x2_q30, spline_y2_q30;
    bool has_opacity_spline;
    int64_t op_spline_x1_q30, op_spline_y1_q30, op_spline_x2_q30, op_spline_y2_q30;
    bool discrete_opacity_at_end;
} astra_transition;

/* Maximum simultaneous outgoing exit visuals (detached/destroyed nodes finishing a delete or content-exit transition). */
#define ASTRA_MAX_EXIT_GHOSTS 16

/* Self-contained exit-visual snapshot that owns its rendered BGRA pixels independently of the detached astra_node. */
typedef struct astra_transition_ghost {
    bool active;
    uint64_t tag_id;
    astra_rect base_bounds;
    bool has_snap_rect;
    int32_t snap_x0, snap_y0, snap_x1, snap_y1;
    uint32_t fill_argb;
    astra_fixed authored_opacity;
    uint32_t *pixels;
    uint32_t pix_w;
    uint32_t pix_h;
    bool pixels_have_alpha;
    astra_allocator alloc;
    bool had_prev_dev_rect;
    int32_t prev_dev_left, prev_dev_top, prev_dev_right, prev_dev_bottom;
    astra_transition transition;
} astra_transition_ghost;

/* Manager for detached exit-visual ghosts (safe across immediate astra_tree_destroy_subtree, reinsertion, and cancellation). */
typedef struct astra_transition_ghosts {
    astra_transition_ghost items[ASTRA_MAX_EXIT_GHOSTS];
} astra_transition_ghosts;

/* Maximum simultaneous active node transitions managed by an astra_transition_controller. */
#define ASTRA_MAX_ACTIVE_TRANSITIONS 32

/* One node-bound active transition slot inside an astra_transition_controller. */
typedef struct astra_transition_entry {
    bool active;
    astra_node *node;
    astra_transition transition;
} astra_transition_entry;

/* Optional isolated-subtree render callback for exit-ghost snapshots: renders only outgoing onto a
   zero-initialized transparent BGRA buffer (alpha in top byte) so no background or sibling pixels are captured. */
typedef void (*astra_transition_render_fn)(const astra_node *outgoing, astra_surface *isolated_dst, ASTRA_CONTEXT void *ctx);

/* Tree-connected transition controller: listens to astra_tree mutations, steps active runners and exit ghosts,
   and drives an optional astra_frame_scheduler and live reduced-motion state across all active and future transitions. */
typedef struct astra_transition_controller {
    astra_tree *tree;
    astra_frame_scheduler *scheduler;
    astra_allocator alloc;
    const astra_surface *snapshot_canvas;
    astra_fixed snapshot_scale;
    astra_transition_render_fn render_node;
    ASTRA_CONTEXT void *render_ctx;
    bool reduced_motion;
    uint32_t now_ms;
    uint32_t batch_stagger_index;
    astra_transition_entry entries[ASTRA_MAX_ACTIVE_TRANSITIONS];
    astra_transition_ghosts ghosts;
} astra_transition_controller;

/* Look up the WinUI PVL specification for a theme transition kind. */
const astra_transition_spec *astra_transition_spec_by_kind(astra_transition_kind kind);

/* Look up the WinUI PVL specification by XAML element name (e.g. "EntranceThemeTransition"). Returns NULL if unknown. */
const astra_transition_spec *astra_transition_spec_by_name(const char *xaml_name);

/* Start a theme transition at now_ms (with optional stagger_index and reduced_motion). */
void astra_transition_start(astra_transition *tr, astra_transition_kind kind, uint32_t now_ms,
                         uint32_t stagger_index, bool reduced_motion);

/* Start a theme transition with explicit from/to translation offsets (e.g. Reposition/Reorder/Entrance/Content/Popup). */
void astra_transition_start_offset(astra_transition *tr, astra_transition_kind kind,
                                astra_fixed from_x, astra_fixed from_y, astra_fixed to_x, astra_fixed to_y,
                                uint32_t now_ms, uint32_t stagger_index, bool reduced_motion);

/* Sample translation, scale, origin, and opacity at now_ms. Returns active status. */
astra_transition_sample astra_transition_sample_at(const astra_transition *tr, uint32_t now_ms);

/* Return true while the transition is still animating at now_ms. */
bool astra_transition_is_active(const astra_transition *tr, uint32_t now_ms);

/* Retarget a running transition smoothly from its exact current sampled state at now_ms (zero jump),
   updating the reversal endpoint pair to (current, new_to). */
void astra_transition_retarget(astra_transition *tr, astra_fixed new_to_x, astra_fixed new_to_y,
                            astra_fixed new_to_scale, astra_fixed new_to_opacity, uint32_t now_ms);

/* Reverse a running transition smoothly from its exact current sampled state toward the opposite anchor endpoint. */
void astra_transition_reverse(astra_transition *tr, uint32_t now_ms);

/* Toggle reduced motion live; enabling snaps an active transition to its endpoint, disabling leaves settled ones settled. */
bool astra_transition_set_reduced_motion(astra_transition *tr, bool reduced_motion, uint32_t now_ms);

/* Sample tr at now_ms and apply its distinct presentation transform and opacity to node.
   On settlement, clears presentation for identity endpoints and preserves exact non-identity endpoints.
   Returns true while active (caller keeps frame scheduler ticking), false when settled or on composition failure. */
bool astra_transition_apply_to_node(astra_transition *tr, astra_node *node, uint32_t now_ms);

/* Trigger EntranceThemeTransition from owner's compiled transition_decls (matching scope); returns false if undeclared. */
bool astra_transition_on_enter_scoped(const astra_node *owner, astra_transition_scope scope, astra_transition *tr,
                                   uint32_t now_ms, uint32_t stagger_index, bool reduced_motion);

/* Trigger EntranceThemeTransition from owner's compiled transition_decls; returns false if undeclared. */
bool astra_transition_on_enter(const astra_node *owner, astra_transition *tr, uint32_t now_ms, uint32_t stagger_index, bool reduced_motion);

/* Trigger AddDeleteThemeTransition (add) from owner's compiled transition_decls; returns false if undeclared. */
bool astra_transition_on_add(const astra_node *owner, astra_transition *tr, uint32_t now_ms, uint32_t stagger_index, bool reduced_motion);

/* Trigger RepositionThemeTransition (or AddDelete reposition) from old_rect to new_rect; returns false if undeclared. */
bool astra_transition_on_reposition(const astra_node *owner, astra_transition *tr, astra_rect old_rect, astra_rect new_rect,
                                 uint32_t now_ms, uint32_t stagger_index, bool reduced_motion);

/* Trigger ReorderThemeTransition from old_rect to new_rect; returns false if undeclared. */
bool astra_transition_on_reorder(const astra_node *owner, astra_transition *tr, astra_rect old_rect, astra_rect new_rect,
                              uint32_t now_ms, bool reduced_motion);

/* Trigger PopupThemeTransition (open) from owner's compiled transition_decls; returns false if undeclared. */
bool astra_transition_on_popup_open(const astra_node *owner, astra_transition *tr, uint32_t now_ms, bool reduced_motion);

/* Trigger PopupThemeTransition (close) from owner's compiled transition_decls; returns false if undeclared. */
bool astra_transition_on_popup_close(const astra_node *owner, astra_transition *tr, uint32_t now_ms, bool reduced_motion);

/* Trigger ContentThemeTransition from owner's compiled transition_decls; returns false if undeclared. */
bool astra_transition_on_content_change(const astra_node *owner, astra_transition *tr, uint32_t now_ms, bool reduced_motion);

/* Trigger NavigationThemeTransition (bare -> EntranceNavigationTransitionInfo per ThemeTransitions.cpp:233,3180,
   DrillIn -> DrillIn/DrillOut + outgoing track, Suppress -> clears target presentation and returns false). */
bool astra_transition_on_navigate_ex(const astra_node *owner, astra_transition *incoming_tr, astra_transition *outgoing_tr,
                                  astra_node *target_node, bool is_back, uint32_t now_ms, bool reduced_motion);

/* Trigger NavigationThemeTransition from owner's declarations (convenience wrapper over astra_transition_on_navigate_ex). */
bool astra_transition_on_navigate(const astra_node *owner, astra_transition *tr, bool is_back, uint32_t now_ms, bool reduced_motion);

/* Snapshot an outgoing node (with optional BGRA surface clone) into ghosts for a delete/exit transition.
   Preserves prior dirty damage when reusing an active tag_id; returns false cleanly on pool exhaustion or OOM. */
bool astra_transition_on_delete_snapshot(const astra_node *owner, astra_transition_ghosts *ghosts, const astra_node *outgoing,
                                      uint64_t tag_id, uint32_t fill_argb, const astra_surface *source_surface,
                                      astra_fixed scale, astra_allocator alloc, astra_dirty_list *dl,
                                      uint32_t now_ms, bool reduced_motion);

/* Snapshot an outgoing node into ghosts for a delete/exit transition (safe even if outgoing is immediately destroyed). */
bool astra_transition_on_delete(const astra_node *owner, astra_transition_ghosts *ghosts, const astra_node *outgoing,
                             uint64_t tag_id, uint32_t fill_argb, uint32_t now_ms, bool reduced_motion);

/* Advance all active exit ghosts at now_ms, appending old/new device-pixel dirty rects to dl. Returns true if any active. */
bool astra_transition_ghosts_step(astra_transition_ghosts *ghosts, astra_dirty_list *dl, astra_fixed scale, uint32_t now_ms);

/* Paint all active exit ghosts scaled and faded onto dst at now_ms. */
void astra_transition_ghosts_draw(const astra_transition_ghosts *ghosts, astra_surface *dst, astra_fixed scale, uint32_t now_ms);

/* Cancel an exit ghost by tag_id (e.g. on item reinsertion or explicit cancellation), emitting its cleanup dirty rect. */
bool astra_transition_ghosts_cancel(astra_transition_ghosts *ghosts, uint64_t tag_id, astra_dirty_list *dl);

/* Free all pixel buffers owned by active exit ghosts and reset the pool. */
void astra_transition_ghosts_destroy(astra_transition_ghosts *ghosts);

/* Initialize a tree-connected transition controller and register its observer on tree. */
bool astra_transition_controller_init(astra_transition_controller *ctrl, astra_tree *tree, astra_frame_scheduler *scheduler, astra_allocator alloc);

/* Unregister the controller from its tree, settle active node presentations, and free all exit-ghost snapshot buffers. */
void astra_transition_controller_destroy(astra_transition_controller *ctrl);

/* Capture an isolated BGRA+alpha exit-visual snapshot using render_node (no background or sibling pixels). */
bool astra_transition_on_delete_isolated(const astra_node *owner, astra_transition_ghosts *ghosts, const astra_node *outgoing,
                                      uint64_t tag_id, uint32_t fill_argb,
                                      astra_transition_render_fn render_node, ASTRA_CONTEXT void *render_ctx,
                                      astra_fixed scale, astra_allocator alloc, astra_dirty_list *dl,
                                      uint32_t now_ms, bool reduced_motion);

/* Register the isolated-subtree renderer required for automatic exit-ghost capture on detach (per-pixel alpha, no sibling bleed). */
void astra_transition_controller_set_renderer(astra_transition_controller *ctrl,
                                           astra_transition_render_fn render_node,
                                           ASTRA_CONTEXT void *render_ctx);

/* Update the controller's current clock timestamp, palette surface context for isolated exit rendering, and DPI scale. */
void astra_transition_controller_set_context(astra_transition_controller *ctrl, uint32_t now_ms,
                                          const astra_surface *snapshot_surface, astra_fixed snapshot_scale);

/* Reset the batch stagger counter before inserting a new group of items. */
void astra_transition_controller_begin_batch(astra_transition_controller *ctrl);

/* Toggle reduced motion at the controller owner level: settles active/delayed nodes, clears ghosts with damage,
   requests a final repaint through scheduler, and governs all future operations. */
bool astra_transition_controller_set_reduced_motion(astra_transition_controller *ctrl, bool reduced_motion,
                                                 astra_dirty_list *dl, uint32_t now_ms);

/* Advance all active node transitions and exit ghosts at now_ms; returns true while any animation remains active. */
bool astra_transition_controller_step(astra_transition_controller *ctrl, astra_dirty_list *dl, astra_fixed scale, uint32_t now_ms);

/* Draw all active exit ghosts owned by ctrl onto dst at now_ms. */
void astra_transition_controller_draw_ghosts(const astra_transition_controller *ctrl, astra_surface *dst, astra_fixed scale, uint32_t now_ms);

/* Trigger a self-scoped EntranceThemeTransition on node through the controller. */
bool astra_transition_controller_enter_node(astra_transition_controller *ctrl, astra_node *node, uint32_t now_ms);

/* Trigger RepositionThemeTransition on child from old_rect to new_rect using parent's Children/ItemContainer/Self decl. */
bool astra_transition_controller_reposition(astra_transition_controller *ctrl, const astra_node *owner, astra_node *child,
                                         astra_rect old_rect, astra_rect new_rect, uint32_t stagger_index, uint32_t now_ms);

/* Trigger ReorderThemeTransition on child from old_rect to new_rect through the controller. */
bool astra_transition_controller_reorder(astra_transition_controller *ctrl, const astra_node *owner, astra_node *child,
                                      astra_rect old_rect, astra_rect new_rect, uint32_t now_ms);

/* Trigger PopupThemeTransition open or close on popup_node through the controller. */
bool astra_transition_controller_popup(astra_transition_controller *ctrl, const astra_node *owner, astra_node *popup_node,
                                    bool opening, uint32_t now_ms);

/* Trigger ContentThemeTransition on target_node through the controller. */
bool astra_transition_controller_content_replace(astra_transition_controller *ctrl, const astra_node *owner,
                                              astra_node *target_node, uint32_t now_ms);

/* Trigger NavigationThemeTransition on incoming_node (and optional outgoing_node) through the controller. */
bool astra_transition_controller_navigate(astra_transition_controller *ctrl, const astra_node *owner,
                                       astra_node *incoming_node, astra_node *outgoing_node, bool is_back, uint32_t now_ms);

/* Return the number of currently active node transitions in ctrl. */
uint32_t astra_transition_controller_active_count(const astra_transition_controller *ctrl);

#ifdef __cplusplus
}
#endif
