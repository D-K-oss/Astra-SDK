/* Astra UI: WinUI-compatible layout rounding, measure and arrange. Portable. */
#pragma once
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Round a 16.16 logical coordinate to the nearest physical pixel at scale, matching
   WinUI's CUIElement::LayoutRound (uielement.cpp:4881-4915, XcpRound = XcpFloor(x + 0.5)).
   ASTRA_FIXED_AUTO and ASTRA_FIXED_INF pass through unchanged. */
astra_fixed astra_layout_round(astra_fixed value, astra_fixed scale);

/* Round all four edges of a thickness with astra_layout_round. */
astra_thickness astra_layout_round_thickness(astra_thickness t, astra_fixed scale);

/* Measure node and its subtree within available size at the given 16.16 DPI scale.
   Pass ASTRA_FIXED_INF for either axis to measure unbounded along that axis. */
astra_size astra_layout_measure(astra_tree *tree, astra_node *node, astra_size available, astra_fixed scale);

/* Arrange node and its subtree within final_rect (in parent coordinates) at scale,
   computing layout_rect and root-relative absolute_rect (with RTL mirroring). */
void astra_layout_arrange(astra_tree *tree, astra_node *node, astra_rect final_rect, astra_fixed scale);

/* Convenience wrapper: clears layout_error, measures root in (avail_w, avail_h), and arranges it in
   (0, 0, avail_w, avail_h) only if measure succeeded with no layout error. */
void astra_layout_run(astra_tree *tree, astra_node *root, astra_fixed avail_w, astra_fixed avail_h, astra_fixed scale);

/* Return the last layout error recorded on tree (ASTRA_LAYOUT_OK on success). If out_name is non-NULL,
   stores a pointer to the tree-owned offending node name string (or "" when none). */
astra_layout_error astra_layout_last_error(const astra_tree *tree, const char **out_name);

/* Clear any recorded layout error on tree. */
void astra_layout_clear_error(astra_tree *tree);

#ifdef __cplusplus
}
#endif
