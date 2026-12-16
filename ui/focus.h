/* Astra UI: WinUI-compatible focus manager (Tab, XYFocus arrows, AccessKey). Portable. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Directional focus movement axis matching WinUI FocusNavigationDirection. */
typedef enum astra_focus_dir {
    ASTRA_FOCUS_DIR_NONE = 0,
    ASTRA_FOCUS_DIR_NEXT,
    ASTRA_FOCUS_DIR_PREVIOUS,
    ASTRA_FOCUS_DIR_UP,
    ASTRA_FOCUS_DIR_DOWN,
    ASTRA_FOCUS_DIR_LEFT,
    ASTRA_FOCUS_DIR_RIGHT
} astra_focus_dir;

/* Focus manager attached to one astra_tree via automatic tree observer hooks. */
typedef struct astra_focus_manager {
    astra_tree *tree;
    astra_node *focused;
    astra_focus_state state;
    /* Retained XYFocus history rect for successive perpendicular/ambiguous moves (XYFocus.cpp). */
    bool has_xy_history;
    astra_rect xy_history_rect;
    astra_focus_dir xy_last_dir;
    /* Access-key Alt mode buffer (up to 6 UTF-8 codepoints, matching AccessKey.cpp). */
    bool access_key_mode;
    bool turkic_casefold;
    char access_key_buf[28];
    uint32_t access_key_len;
    /* Optional change callback fired after focus moves (old_node -> new_node). */
    void (*on_focus_changed)(astra_node *old_node, astra_node *new_node, astra_focus_state new_state, ASTRA_CONTEXT void *ctx);
    ASTRA_CONTEXT void *on_focus_ctx;
} astra_focus_manager;

/* Initialize a focus manager and register its automatic detach/destroy/disable observer on tree. */
bool astra_focus_init(astra_focus_manager *fm, astra_tree *tree);

/* Unregister observer hooks and clear focus state cleanly. */
void astra_focus_destroy(astra_focus_manager *fm);

/* Return true if node can currently receive focus (attached, visible, enabled, and is_tab_stop). */
bool astra_focus_is_focusable(const astra_node *node);

/* Return the currently focused node (or NULL). */
astra_node *astra_focus_current(const astra_focus_manager *fm);

/* Move focus directly to target with the given acquisition state (Pointer, Programmatic, Keyboard).
   Passing NULL clears focus. Marks old and new focus visual bounds paint-dirty. */
bool astra_focus_set(astra_focus_manager *fm, astra_node *target, astra_focus_state state);

/* Move focus by Tab (forward=true) or Shift+Tab (forward=false) following WinUI TabIndex and
   Local/Cycle/Once container rules. Returns the newly focused node, or NULL if none exists. */
astra_node *astra_focus_move_tab(astra_focus_manager *fm, bool forward);

/* Move focus directionally (Up/Down/Left/Right) following WinUI XYFocusKeyboardNavigation
   enablement, projection+history, and distance scoring rules. Respects RTL horizontal mirroring.
   Returns the newly focused node, or NULL if XYFocus is disabled or no candidate exists. */
astra_node *astra_focus_move_direction(astra_focus_manager *fm, astra_focus_dir dir);

/* Enter or exit Alt access-key mode (clears any buffered prefix). */
void astra_focus_set_access_key_mode(astra_focus_manager *fm, bool active);

/* Enable or disable Turkic I/ı and İ/i case folding for access keys (Turkish/Azerbaijani locales). */
void astra_focus_set_turkic_casing(astra_focus_manager *fm, bool turkic);

/* Process one ASCII/UTF-8 character while in Alt access-key mode (case-insensitive).
   Returns the activated node on exact match (focusing it with ASTRA_FOCUS_KEYBOARD and exiting mode),
   or NULL when buffering a prefix or when no match exists (exiting mode on mismatch). */
astra_node *astra_focus_feed_access_key(astra_focus_manager *fm, uint32_t codepoint);

/* Same as astra_focus_feed_access_key, using explicit turkic casing without mutating fm->turkic_casefold. */
astra_node *astra_focus_feed_access_key_with_casing(astra_focus_manager *fm, uint32_t codepoint, bool turkic);

/* Direct one-shot access-key lookup and activation (for Alt+<key> shortcuts).
   Returns the activated node (focused with ASTRA_FOCUS_KEYBOARD), or NULL if none matches. */
astra_node *astra_focus_activate_access_key(astra_focus_manager *fm, const char *key);

/* Direct one-shot access-key lookup and activation for one translated Unicode scalar (e.g. WM_SYSCHAR).
   Returns the activated node (focused with ASTRA_FOCUS_KEYBOARD), or NULL if none matches. */
astra_node *astra_focus_activate_access_key_cp(astra_focus_manager *fm, uint32_t codepoint);

/* Same as astra_focus_activate_access_key_cp, using explicit turkic casing without mutating fm->turkic_casefold. */
astra_node *astra_focus_activate_access_key_cp_with_casing(astra_focus_manager *fm, uint32_t codepoint, bool turkic);

#ifdef __cplusplus
}
#endif
