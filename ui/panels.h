/* Astra UI: Canvas, Viewbox, UniformGrid, WrapPanel, RelativePanel,
   VariableSizedWrapGrid, ItemsWrapGrid, and ItemsStackPanel layout. Portable. */
#pragma once
#include "layout.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Measure one of the extended panels (Canvas, Viewbox, UniformGrid, WrapPanel, RelativePanel,
   VariableSizedWrapGrid, ItemsWrapGrid, ItemsStackPanel). Sets *ok = false and records
   tree->layout_error on cycle, missing RelativePanel sibling, or OOM. */
astra_size astra_panels_measure_override(astra_tree *tree, astra_node *node, astra_size avail,
                                   astra_fixed scale, bool rounding, bool *ok);

/* Arrange one of the extended panels within final_size. Sets *ok = false on failure. */
void astra_panels_arrange_override(astra_tree *tree, astra_node *node, astra_size final_size,
                                astra_fixed scale, bool rounding, bool *ok);

#ifdef __cplusplus
}
#endif
