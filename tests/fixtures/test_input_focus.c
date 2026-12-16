/* Astra UI: D01 T01 s6 portable input routing, focus traversal, and two-ring focus visual tests. */
#include <astra-os/base.h>
#include <astra-os/file.h>
#include <astra-os/text.h>
#include "button.h"
#include "dirty.h"
#include "draw.h"
#include "focus.h"
#include "input.h"
#include "layer.h"
#include "layout.h"
#include "unicode.h"
#include "resources.h"
#include "tree.h"
#include <windows.h>

static int g_fails = 0;

static void write_out(const char *s, size_t n) {
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)n, &written, NULL);
}

static void print_str(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    write_out(s, n);
}

static void print_i64(int64_t v) {
    char buf[32];
    int n = 0;
    uint64_t u;
    if (v < 0) {
        print_str("-");
        u = (uint64_t)(-(v + 1)) + 1u;
    } else {
        u = (uint64_t)v;
    }
    if (u == 0) buf[n++] = '0';
    while (u > 0) {
        buf[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    for (int i = n - 1; i >= 0; --i) write_out(&buf[i], 1);
}

static void check(bool cond, const char *msg) {
    if (!cond) {
        print_str("FAIL: ");
        print_str(msg);
        print_str("\n");
        g_fails++;
    }
}

typedef struct alloc_ctx {
    size_t live;
} alloc_ctx;

static void *t_alloc(void *ctx, size_t n) {
    alloc_ctx *c = (alloc_ctx *)ctx;
    void *p = astra_alloc(n ? n : 1u);
    if (p && c) c->live++;
    return p;
}

static void *t_realloc(void *ctx, void *p, size_t old_n, size_t n) {
    alloc_ctx *c = (alloc_ctx *)ctx;
    if (!p) return t_alloc(ctx, n);
    void *np = astra_alloc(n ? n : 1u);
    if (!np) return NULL;
    size_t cp = old_n < n ? old_n : n;
    for (size_t i = 0; i < cp; i++) ((uint8_t *)np)[i] = ((const uint8_t *)p)[i];
    astra_free(p);
    (void)c;
    return np;
}

static void t_free(void *ctx, void *p, size_t old_n) {
    (void)old_n;
    if (!p) return;
    alloc_ctx *c = (alloc_ctx *)ctx;
    if (c && c->live > 0) c->live--;
    astra_free(p);
}

static astra_allocator make_alloc(alloc_ctx *c) {
    astra_allocator a = { t_alloc, t_realloc, t_free, c };
    return a;
}

static astra_node *add_btn(astra_tree *tree, astra_node *parent, const char *name,
                        astra_fixed x, astra_fixed y, astra_fixed w, astra_fixed h) {
    astra_node *n = astra_tree_create_node(tree, ASTRA_ELEM_BUTTON, name);
    astra_tree_append_child(tree, parent, n);
    n->absolute_rect = (astra_rect){ x, y, x + w, y + h };
    n->corner_radius = (astra_radii){ 4 * ASTRA_ONE, 4 * ASTRA_ONE, 4 * ASTRA_ONE, 4 * ASTRA_ONE };
    return n;
}

/* ---- Bubbling + self-detaching handler state ---- */
typedef struct bubble_log {
    astra_node *visited[16];
    uint32_t count;
    astra_node *consume_at;
    astra_node *detach_on_event;
    astra_tree *tree;
    uint32_t text_cps[8];
    uint32_t text_count;
    int32_t wheel_dx;
    int32_t wheel_dy;
} bubble_log;

static bool log_handler(astra_routed_event *ev, void *ctx) {
    bubble_log *b = (bubble_log *)ctx;
    if (b->count < 16u) b->visited[b->count++] = ev->current_target;
    if (ev->input.kind == ASTRA_INPUT_TEXT && ev->current_target == ev->original_target && b->text_count < 8u) {
        b->text_cps[b->text_count++] = ev->input.codepoint;
    }
    if (ev->input.kind == ASTRA_INPUT_POINTER_WHEEL && ev->current_target == ev->original_target) {
        b->wheel_dx = ev->input.wheel_dx;
        b->wheel_dy = ev->input.wheel_dy;
    }
    if (b->detach_on_event && ev->current_target == b->detach_on_event && b->tree && b->detach_on_event->parent) {
        astra_tree_remove_child(b->tree, b->detach_on_event->parent, b->detach_on_event);
        b->detach_on_event = NULL;
    }
    if (b->consume_at && ev->current_target == b->consume_at) {
        ev->handled = true;
        return true;
    }
    return false;
}

static void test_pointer_capture_click_touch_and_bubbling(void) {
    alloc_ctx ac = { 0 };
    astra_tree tree;
    astra_tree_init(&tree, make_alloc(&ac));
    astra_node *root = astra_tree_create_node(&tree, ASTRA_ELEM_CANVAS, "root");
    root->absolute_rect = (astra_rect){ 0, 0, 400 * ASTRA_ONE, 300 * ASTRA_ONE };
    tree.root = root;

    astra_node *b1 = add_btn(&tree, root, "b1", 20 * ASTRA_ONE, 20 * ASTRA_ONE, 100 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node *b2 = add_btn(&tree, root, "b2", 140 * ASTRA_ONE, 20 * ASTRA_ONE, 100 * ASTRA_ONE, 32 * ASTRA_ONE);
    /* Template child inside b1 to verify template-child press targets owning control b1 */
    astra_node *b1_inner = astra_tree_create_node(&tree, ASTRA_ELEM_CONTENT_PRESENTER, "b1_cp");
    b1_inner->templated_parent = b1;
    b1_inner->absolute_rect = b1->absolute_rect;
    astra_tree_append_child(&tree, b1, b1_inner);

    astra_focus_manager fm;
    astra_input_router router;
    check(astra_focus_init(&fm, &tree), "focus init");
    check(astra_input_router_init(&router, &tree, &fm, ASTRA_ONE), "router init");

    /* 1. Press inside b1 (hits b1_inner -> resolves owner b1) + release inside -> 1 click + pointer focus (no focus ring) */
    astra_input_event dn = { .kind = ASTRA_INPUT_POINTER_DOWN, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0,
                          .dev_x = 50 * ASTRA_ONE, .dev_y = 35 * ASTRA_ONE };
    astra_input_event up = { .kind = ASTRA_INPUT_POINTER_UP, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0,
                          .dev_x = 50 * ASTRA_ONE, .dev_y = 35 * ASTRA_ONE };
    astra_input_result r1 = astra_input_route(&router, &dn);
    check(r1.outcome == ASTRA_INPUT_OUTCOME_PRESS && r1.original_target == b1_inner && r1.target == b1,
          "Template-child press captures owning control while preserving original_target");
    check(astra_focus_current(&fm) == b1 && b1->focus_state == ASTRA_FOCUS_POINTER,
          "Pointer press sets ASTRA_FOCUS_POINTER");
    check(astra_input_captured_node(&router, 0) == b1 && astra_input_is_pressed_inside(&router, 0),
          "Pointer capture active and inside");
    astra_input_result r2 = astra_input_route(&router, &up);
    check(r2.outcome == ASTRA_INPUT_OUTCOME_CLICK && router.click_count == 1u && router.last_clicked == b1,
          "Inside release fires exactly one click");
    check(astra_input_captured_node(&router, 0) == NULL, "Release clears capture");

    /* 2. Press -> leave -> release cancels click */
    astra_input_route(&router, &dn);
    astra_input_event mv_out = { .kind = ASTRA_INPUT_POINTER_MOVE, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0,
                              .dev_x = 300 * ASTRA_ONE, .dev_y = 200 * ASTRA_ONE };
    astra_input_route(&router, &mv_out);
    check(!astra_input_is_pressed_inside(&router, 0), "Move outside clears pressed-inside flag");
    astra_input_event up_out = { .kind = ASTRA_INPUT_POINTER_UP, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0,
                              .dev_x = 300 * ASTRA_ONE, .dev_y = 200 * ASTRA_ONE };
    astra_input_result rc = astra_input_route(&router, &up_out);
    check(rc.outcome == ASTRA_INPUT_OUTCOME_CANCEL && router.click_count == 1u,
          "Press, leave, and release cancels click");

    /* 3. Press -> leave -> reenter -> release fires click */
    astra_input_route(&router, &dn);
    astra_input_route(&router, &mv_out);
    astra_input_event mv_in = { .kind = ASTRA_INPUT_POINTER_MOVE, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0,
                             .dev_x = 60 * ASTRA_ONE, .dev_y = 35 * ASTRA_ONE };
    astra_input_route(&router, &mv_in);
    check(astra_input_is_pressed_inside(&router, 0), "Re-entering restores pressed-inside");
    astra_input_result rr = astra_input_route(&router, &up);
    check(rr.outcome == ASTRA_INPUT_OUTCOME_CLICK && router.click_count == 2u,
          "Press, leave, re-enter, and release fires click");

    /* 4. Stolen capture cancels press without firing click */
    astra_input_route(&router, &dn);
    astra_input_event cancel = { .kind = ASTRA_INPUT_POINTER_CANCEL, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0 };
    astra_input_result rcan = astra_input_route(&router, &cancel);
    check(rcan.outcome == ASTRA_INPUT_OUTCOME_CANCEL && astra_input_captured_node(&router, 0) == NULL,
          "Stolen capture cancels press cleanly");
    astra_input_result rpost = astra_input_route(&router, &up);
    check(rpost.outcome == ASTRA_INPUT_OUTCOME_NONE && router.click_count == 2u,
          "Subsequent release after cancel produces no click");

    /* 5. Two simultaneous touch contacts: cancelling contact 1 leaves contact 2 intact and clicking */
    astra_input_event t1_dn = { .kind = ASTRA_INPUT_POINTER_DOWN, .device = ASTRA_DEVICE_TOUCH, .pointer_id = 101,
                             .dev_x = 50 * ASTRA_ONE, .dev_y = 35 * ASTRA_ONE };
    astra_input_event t2_dn = { .kind = ASTRA_INPUT_POINTER_DOWN, .device = ASTRA_DEVICE_TOUCH, .pointer_id = 102,
                             .dev_x = 180 * ASTRA_ONE, .dev_y = 35 * ASTRA_ONE };
    astra_input_route(&router, &t1_dn);
    astra_input_route(&router, &t2_dn);
    check(astra_input_captured_node(&router, 101) == b1 && astra_input_captured_node(&router, 102) == b2,
          "Two touch contacts hold independent captures");
    astra_input_event t1_can = { .kind = ASTRA_INPUT_POINTER_CANCEL, .device = ASTRA_DEVICE_TOUCH, .pointer_id = 101 };
    astra_input_route(&router, &t1_can);
    check(astra_input_captured_node(&router, 101) == NULL && astra_input_captured_node(&router, 102) == b2,
          "Cancelling touch contact 1 leaves touch contact 2 intact");
    astra_input_event t2_up = { .kind = ASTRA_INPUT_POINTER_UP, .device = ASTRA_DEVICE_TOUCH, .pointer_id = 102,
                             .dev_x = 180 * ASTRA_ONE, .dev_y = 35 * ASTRA_ONE };
    astra_input_result rt2 = astra_input_route(&router, &t2_up);
    check(rt2.outcome == ASTRA_INPUT_OUTCOME_CLICK && router.last_clicked == b2 && router.click_count == 3u,
          "Touch contact 2 still clicks after contact 1 cancelled");

    /* 6. Bubbling order + handled stops propagation + wheel + text delivery */
    bubble_log blog = { .consume_at = b1, .tree = &tree };
    astra_input_router_set_handler(&router, log_handler, &blog);
    astra_input_event wh = { .kind = ASTRA_INPUT_POINTER_WHEEL, .device = ASTRA_DEVICE_MOUSE,
                          .dev_x = 50 * ASTRA_ONE, .dev_y = 35 * ASTRA_ONE, .wheel_dx = -120, .wheel_dy = 240 };
    astra_input_result rwh = astra_input_route(&router, &wh);
    check(rwh.handled && blog.count == 2u && blog.visited[0] == b1_inner && blog.visited[1] == b1 &&
          blog.wheel_dx == -120 && blog.wheel_dy == 240,
          "Wheel event bubbles child->parent and stops when handled by b1");

    /* 7. Automatic cleanup when a focused & captured subtree is detached inside an event handler */
    blog.count = 0;
    blog.consume_at = NULL;
    astra_focus_set(&fm, b2, ASTRA_FOCUS_KEYBOARD);
    astra_input_event b2_dn = { .kind = ASTRA_INPUT_POINTER_DOWN, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0,
                             .dev_x = 180 * ASTRA_ONE, .dev_y = 35 * ASTRA_ONE };
    astra_input_route(&router, &b2_dn);
    check(astra_input_captured_node(&router, 0) == b2 && astra_focus_current(&fm) == b2, "b2 captured and focused");
    blog.detach_on_event = b2;
    astra_input_event txt = { .kind = ASTRA_INPUT_TEXT, .codepoint = 'Z' };
    astra_input_route(&router, &txt);
    check(astra_focus_current(&fm) == NULL && astra_input_captured_node(&router, 0) == NULL,
          "Detaching node inside event handler automatically clears focus and capture");
    /* Subsequent release, text, and Tab are safe with zero dangling access */
    astra_input_route(&router, &up);
    astra_input_route(&router, &txt);
    astra_node *after_tab = astra_focus_move_tab(&fm, true);
    check(after_tab == b1, "Tab after detaching focused node cleanly focuses remaining b1");
    astra_tree_destroy_subtree(&tree, b2);

    /* 8. Disabling focused node automatically clears focus and capture */
    astra_node_set_enabled(b1, false);
    check(astra_focus_current(&fm) == NULL, "Disabling focused node automatically clears focus");
    astra_node_set_enabled(b1, true);

    astra_input_router_destroy(&router);
    astra_focus_destroy(&fm);
    astra_tree_destroy(&tree);
    check(ac.live == 0, "Zero leaks in pointer/touch/bubbling tests");
}

static void test_tab_xyfocus_and_access_keys(void) {
    alloc_ctx ac = { 0 };
    astra_tree tree;
    astra_tree_init(&tree, make_alloc(&ac));
    astra_node *root = astra_tree_create_node(&tree, ASTRA_ELEM_CANVAS, "root");
    root->absolute_rect = (astra_rect){ 0, 0, 400 * ASTRA_ONE, 300 * ASTRA_ONE };
    tree.root = root;

    /* Conflicting insertion order vs TabIndex + tied indices + disabled + Once + Cycle containers */
    astra_node *a = add_btn(&tree, root, "A", 10 * ASTRA_ONE, 10 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node *b = add_btn(&tree, root, "B", 110 * ASTRA_ONE, 10 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node *c = add_btn(&tree, root, "C", 210 * ASTRA_ONE, 10 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node *dis = add_btn(&tree, root, "DIS", 310 * ASTRA_ONE, 10 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node_set_tab_index(a, 20);
    astra_node_set_tab_index(b, 5);
    astra_node_set_tab_index(c, 5); /* tied with b -> b before c by tree order */
    astra_node_set_enabled(dis, false);

    astra_node *once_box = astra_tree_create_node(&tree, ASTRA_ELEM_STACK_PANEL, "once");
    astra_node_set_tab_navigation(once_box, ASTRA_TAB_NAV_ONCE);
    astra_tree_append_child(&tree, root, once_box);
    astra_node *o1 = add_btn(&tree, once_box, "O1", 10 * ASTRA_ONE, 60 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node *o2 = add_btn(&tree, once_box, "O2", 110 * ASTRA_ONE, 60 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node_set_tab_index(o1, 10);
    astra_node_set_tab_index(o2, 11);

    astra_focus_manager fm;
    astra_input_router router;
    astra_focus_init(&fm, &tree);
    astra_input_router_init(&router, &tree, &fm, ASTRA_ONE);

    /* Forward Tab order: B(5) -> C(5) -> O1(once,10) -> A(20) -> wrap to B(5) (DIS and O2 skipped!) */
    check(astra_focus_move_tab(&fm, true) == b, "Tab 1 -> B (TabIndex 5, first)");
    check(astra_focus_move_tab(&fm, true) == c, "Tab 2 -> C (TabIndex 5, tie broken by tree order)");
    check(astra_focus_move_tab(&fm, true) == o1, "Tab 3 -> O1 (Once container forward entry)");
    check(astra_focus_move_tab(&fm, true) == a, "Tab 4 -> A (Once container exits without visiting O2)");
    check(astra_focus_move_tab(&fm, true) == b, "Tab 5 -> wraps to B (DIS skipped)");
    /* Reverse Shift+Tab: B -> A -> O2 (Once container backward entry!) -> C -> B */
    check(astra_focus_move_tab(&fm, false) == a, "Shift+Tab -> A");
    check(astra_focus_move_tab(&fm, false) == o2, "Shift+Tab -> O2 (Once container backward entry)");
    check(astra_focus_move_tab(&fm, false) == c, "Shift+Tab -> C");
    check(astra_focus_move_tab(&fm, false) == b, "Shift+Tab -> B");

    /* Cycle container traps Tab inside itself */
    astra_node *cyc = astra_tree_create_node(&tree, ASTRA_ELEM_STACK_PANEL, "cycle");
    astra_node_set_tab_navigation(cyc, ASTRA_TAB_NAV_CYCLE);
    astra_tree_append_child(&tree, root, cyc);
    astra_node *c1 = add_btn(&tree, cyc, "C1", 10 * ASTRA_ONE, 120 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node *c2 = add_btn(&tree, cyc, "C2", 110 * ASTRA_ONE, 120 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_focus_set(&fm, c1, ASTRA_FOCUS_KEYBOARD);
    check(astra_focus_move_tab(&fm, true) == c2, "Cycle container: C1 -> C2");
    check(astra_focus_move_tab(&fm, true) == c1, "Cycle container: C2 wraps back to C1");

    /* XYFocus: disabled by default (Auto -> arrow moves nothing) */
    astra_focus_set(&fm, a, ASTRA_FOCUS_KEYBOARD);
    check(astra_focus_move_direction(&fm, ASTRA_FOCUS_DIR_RIGHT) == NULL,
          "XYFocus Auto defaults to disabled for keyboard arrows");

    /* Enable XYFocus on root -> Right: A -> B -> C; Down from B -> O2; RTL reverses Left/Right */
    astra_node_set_xy_focus_navigation(root, ASTRA_XY_FOCUS_ENABLED);
    check(astra_focus_move_direction(&fm, ASTRA_FOCUS_DIR_RIGHT) == b, "XYFocus Right: A -> B");
    check(astra_focus_move_direction(&fm, ASTRA_FOCUS_DIR_RIGHT) == c, "XYFocus Right: B -> C");
    check(astra_focus_move_direction(&fm, ASTRA_FOCUS_DIR_LEFT) == b, "XYFocus Left: C -> B");
    check(astra_focus_move_direction(&fm, ASTRA_FOCUS_DIR_DOWN) == o2, "XYFocus Down: B -> O2");

    /* RTL mirroring on root reverses Left/Right */
    astra_node_set_flow_direction(root, ASTRA_FLOW_RTL);
    astra_focus_set(&fm, b, ASTRA_FOCUS_KEYBOARD);
    check(astra_focus_move_direction(&fm, ASTRA_FOCUS_DIR_LEFT) == c, "RTL XYFocus Left moves right to C");
    astra_node_set_flow_direction(root, ASTRA_FLOW_LTR);

    /* Access keys: single-char Alt+S, multi-char Alt-mode "OP", ordinary typing untouched, Alt+F4 unhandled */
    astra_node_set_access_key(a, "S");
    astra_node_set_access_key(c, "OP");
    astra_focus_set(&fm, b, ASTRA_FOCUS_KEYBOARD);

    bubble_log tlog = { .tree = &tree };
    astra_input_router_set_handler(&router, log_handler, &tlog);
    astra_input_event plain_s = { .kind = ASTRA_INPUT_TEXT, .codepoint = 's' };
    astra_input_route(&router, &plain_s);
    check(astra_focus_current(&fm) == b && tlog.text_count == 1u && tlog.text_cps[0] == 's',
          "Ordinary typing 's' goes to focused control and does NOT trigger AccessKey");

    astra_input_event alt_s = { .kind = ASTRA_INPUT_KEY_DOWN, .key = 'S', .codepoint = 'S', .mods = ASTRA_INPUT_MOD_ALT };
    astra_input_result ras = astra_input_route(&router, &alt_s);
    check(ras.outcome == ASTRA_INPUT_OUTCOME_ACCESS_KEY && astra_focus_current(&fm) == a && a->focus_state == ASTRA_FOCUS_KEYBOARD,
          "Alt+S activates single-char AccessKey with keyboard focus");

    astra_input_event alt_f4 = { .kind = ASTRA_INPUT_KEY_DOWN, .key = 0x73 /* VK_F4 */, .mods = ASTRA_INPUT_MOD_ALT };
    astra_input_result rf4 = astra_input_route(&router, &alt_f4);
    check(!rf4.handled, "Unhandled Alt+F4 stays unhandled so Windows closes window");

    /* Multi-char Alt mode: standalone Alt press+release enters mode -> 'o' buffers -> 'p' activates C */
    astra_input_event alt_dn = { .kind = ASTRA_INPUT_KEY_DOWN, .key = ASTRA_VK_MENU, .mods = ASTRA_INPUT_MOD_ALT };
    astra_input_event alt_up = { .kind = ASTRA_INPUT_KEY_UP, .key = ASTRA_VK_MENU };
    astra_input_route(&router, &alt_dn);
    astra_input_route(&router, &alt_up);
    check(fm.access_key_mode, "Alt release enters access-key mode");
    astra_input_event ch_o = { .kind = ASTRA_INPUT_TEXT, .codepoint = 'o' };
    astra_input_event ch_p = { .kind = ASTRA_INPUT_TEXT, .codepoint = 'p' };
    astra_input_result ro = astra_input_route(&router, &ch_o);
    check(ro.target == NULL && fm.access_key_mode, "Prefix 'o' buffers in access-key mode");
    astra_input_result rp = astra_input_route(&router, &ch_p);
    check(rp.target == c && astra_focus_current(&fm) == c && !fm.access_key_mode,
          "Multi-char AccessKey 'OP' activates C and exits mode");

    astra_input_router_destroy(&router);
    astra_focus_destroy(&fm);
    astra_tree_destroy(&tree);
    check(ac.live == 0, "Zero leaks in focus/XYFocus/AccessKey tests");
}

static uint32_t g_fb[160 * 64];

static void test_two_ring_focus_visual(void) {
    alloc_ctx ac = { 0 };
    astra_tree tree;
    astra_tree_init(&tree, make_alloc(&ac));
    astra_node *root = astra_tree_create_node(&tree, ASTRA_ELEM_CANVAS, "root");
    root->absolute_rect = (astra_rect){ 0, 0, 160 * ASTRA_ONE, 64 * ASTRA_ONE };
    tree.root = root;
    astra_node *btn = add_btn(&tree, root, "btn", 20 * ASTRA_ONE, 16 * ASTRA_ONE, 120 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_focus_manager fm;
    astra_focus_init(&fm, &tree);

    astra_surface surf = { g_fb, 160, 64, 160, { .theme = ASTRA_DARK }, ASTRA_ONE, NULL, NULL, NULL };

    /* 1. Unfocused, Pointer focus, Programmatic focus, and use_system_focus_visuals=false draw ZERO pixels */
    for (int i = 0; i < 160 * 64; i++) g_fb[i] = 0x00202020u;
    check(!astra_input_draw_focus_visual(&surf, btn), "Unfocused button draws no focus visual");
    astra_focus_set(&fm, btn, ASTRA_FOCUS_POINTER);
    check(!astra_input_draw_focus_visual(&surf, btn), "Pointer-focused button draws no focus visual");
    astra_focus_set(&fm, btn, ASTRA_FOCUS_PROGRAMMATIC);
    check(!astra_input_draw_focus_visual(&surf, btn), "Programmatic-focused button draws no focus visual");
    astra_focus_set(&fm, btn, ASTRA_FOCUS_KEYBOARD);
    astra_node_set_use_system_focus_visuals(btn, false);
    check(!astra_input_draw_focus_visual(&surf, btn), "use_system_focus_visuals=false draws no focus visual");
    astra_node_set_use_system_focus_visuals(btn, true);

    /* 2. Keyboard focus draws BOTH distinct rings in Dark theme:
       btn rect = [20..140) x [16..48), margin = -3 => outer ring [17..143) x [13..51),
       primary (outer, white) thickness 2 => y=13,14; secondary (inner, black) thickness 1 => y=15 */
    for (int i = 0; i < 160 * 64; i++) g_fb[i] = 0x00202020u;
    check(astra_input_draw_focus_visual(&surf, btn), "Keyboard-focused button draws focus visual");
    uint32_t outer_px = g_fb[13 * 160 + 80] & 0x00FFFFFFu;
    uint32_t inner_px = g_fb[15 * 160 + 80] & 0x00FFFFFFu;
    uint32_t bg_px = g_fb[5 * 160 + 80] & 0x00FFFFFFu;
    check(outer_px == 0x00FFFFFFu, "Dark outer ring pixel at y=13 is white (FocusStrokeColorOuterBrush)");
    check(inner_px != outer_px && inner_px != bg_px, "Dark inner ring pixel at y=15 differs from outer ring and background");
    check((inner_px & 0xFFu) < 0x20u, "Dark inner ring pixel at y=15 is dark (FocusStrokeColorInnerBrush)");

    /* 3. Light theme reverses outer (dark) vs inner (white) */
    surf.palette.theme = ASTRA_LIGHT;
    for (int i = 0; i < 160 * 64; i++) g_fb[i] = 0x00F3F3F3u;
    check(astra_input_draw_focus_visual(&surf, btn), "Light keyboard focus visual draws");
    uint32_t l_outer = g_fb[13 * 160 + 80] & 0x00FFFFFFu;
    uint32_t l_inner = g_fb[15 * 160 + 80] & 0x00FFFFFFu;
    check((l_outer & 0xFFu) < 0x40u, "Light outer ring is dark");
    check((l_inner & 0xFFu) > 0xD0u, "Light inner ring is bright");

    /* 4. Square zero-radius corners remain square (pixel at corner (17,13) is lit!) */
    surf.palette.theme = ASTRA_DARK;
    astra_node_set_corner_radius(btn, (astra_radii){ 0, 0, 0, 0 });
    for (int i = 0; i < 160 * 64; i++) g_fb[i] = 0x00202020u;
    check(astra_input_draw_focus_visual(&surf, btn), "Square-corner focus visual draws");
    check((g_fb[13 * 160 + 17] & 0x00FFFFFFu) == 0x00FFFFFFu,
          "Square zero-radius control preserves sharp outer focus corner at (17,13)");

    /* 5. Focus move records dirty bounds covering old node A's outer ring so repaint erases it */
    tree.pending_damage_count = 0;
    astra_focus_set(&fm, NULL, ASTRA_FOCUS_UNFOCUSED);
    check(tree.pending_damage_count >= 1u && tree.pending_damage[0].left == 17 * ASTRA_ONE &&
          tree.pending_damage[0].top == 13 * ASTRA_ONE,
          "Clearing focus queues outer focus ring bounds in tree pending_damage");

    astra_focus_destroy(&fm);
    astra_tree_destroy(&tree);
    check(ac.live == 0, "Zero leaks in two-ring focus visual tests");
}

static bool str_eq(const char *a, const char *b) {
    while (*a && *b) { if (*a != *b) return false; a++; b++; }
    return *a == *b;
}

static int parse_args(char argv_buf[4][256]) {
    const wchar_t *cmd = GetCommandLineW();
    int argc = 0;
    while (*cmd && argc < 4) {
        while (*cmd == L' ' || *cmd == L'\t') ++cmd;
        if (!*cmd) break;
        bool q = (*cmd == L'"');
        if (q) ++cmd;
        int wn = 0;
        while (*cmd && wn < 255) {
            if (q && *cmd == L'"') { ++cmd; break; }
            if (!q && (*cmd == L' ' || *cmd == L'\t')) break;
            argv_buf[argc][wn++] = (char)(*cmd & 0x7Fu);
            ++cmd;
        }
        argv_buf[argc][wn] = '\0';
        argc++;
    }
    return argc;
}

static int render_focus_case(const char *theme_name, const char *out_path) {
    alloc_ctx ac = { 0 };
    astra_tree tree;
    astra_tree_init(&tree, make_alloc(&ac));
    astra_node *root = astra_tree_create_node(&tree, ASTRA_ELEM_CANVAS, "root");
    root->absolute_rect = (astra_rect){ 0, 0, 160 * ASTRA_ONE, 64 * ASTRA_ONE };
    tree.root = root;
    astra_node *btn = add_btn(&tree, root, "btn", 20 * ASTRA_ONE, 16 * ASTRA_ONE, 120 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_focus_manager fm;
    astra_focus_init(&fm, &tree);
    astra_focus_set(&fm, btn, ASTRA_FOCUS_KEYBOARD);

    bool is_light = str_eq(theme_name, "light");
    uint32_t bg = is_light ? 0x00F3F3F3u : 0x00202020u;
    for (int i = 0; i < 160 * 64; i++) g_fb[i] = bg;
    astra_surface surf = { g_fb, 160, 64, 160, { .theme = is_light ? ASTRA_LIGHT : ASTRA_DARK }, ASTRA_ONE, NULL, NULL, NULL };
    astra_draw_button(&surf, btn->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
    astra_input_draw_focus_visual(&surf, btn);

    /* Convert 0x00RRGGBB to BGRA bytes (opaque alpha 0xFF) matching reference BGRA files. */
    uint8_t bgra[160 * 64 * 4];
    for (int i = 0; i < 160 * 64; i++) {
        uint32_t c = g_fb[i];
        bgra[i * 4 + 0] = (uint8_t)(c & 0xFFu);
        bgra[i * 4 + 1] = (uint8_t)((c >> 8) & 0xFFu);
        bgra[i * 4 + 2] = (uint8_t)((c >> 16) & 0xFFu);
        bgra[i * 4 + 3] = 0xFFu;
    }
    bool ok = (astra_write(out_path, bgra, sizeof(bgra), true, "focus") == ASTRA_OK);
    astra_focus_destroy(&fm);
    astra_tree_destroy(&tree);
    return ok ? 0 : 2;
}

/* CLI mode for live WinUI 3 oracle comparison: prints the exact SDK Tab sequence for the matched
   Once/Cycle/Collapsed/Empty scene so tests/test_live.py compares WinUI directly against SDK. */
static int run_tab_order_cli(const char *scene) {
    alloc_ctx ac = { 0 };
    astra_tree tree;
    astra_tree_init(&tree, make_alloc(&ac));
    astra_node *root = astra_tree_create_node(&tree, ASTRA_ELEM_STACK_PANEL, "root");
    root->absolute_rect = (astra_rect){ 0, 0, 360 * ASTRA_ONE, 220 * ASTRA_ONE };
    tree.root = root;

    astra_focus_manager fm;
    astra_focus_init(&fm, &tree);

    if (str_eq(scene, "main")) {
        astra_node *a = add_btn(&tree, root, "A", 0, 0, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        astra_node *b = add_btn(&tree, root, "B", 0, 36 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        astra_node *c = add_btn(&tree, root, "C", 0, 72 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        astra_node *dis = add_btn(&tree, root, "DIS", 0, 108 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        astra_node *col = add_btn(&tree, root, "COL", 0, 144 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        astra_node_set_tab_index(a, 20);
        astra_node_set_tab_index(b, 5);
        astra_node_set_tab_index(c, 5);
        astra_node_set_enabled(dis, false);
        astra_node_set_visibility(col, ASTRA_VIS_COLLAPSED);

        bool dirs[6] = { true, true, true, true, false, false };
        for (int i = 0; i < 6; i++) {
            astra_node *n = astra_focus_move_tab(&fm, dirs[i]);
            print_str(n && n->name ? n->name : "NONE");
            print_str("\n");
        }
    } else if (str_eq(scene, "once")) {
        (void)add_btn(&tree, root, "X", 0, 0, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        astra_node *once_box = astra_tree_create_node(&tree, ASTRA_ELEM_STACK_PANEL, "OnceBox");
        astra_node_set_tab_navigation(once_box, ASTRA_TAB_NAV_ONCE);
        astra_tree_append_child(&tree, root, once_box);
        (void)add_btn(&tree, once_box, "O1", 0, 36 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        (void)add_btn(&tree, once_box, "O2", 84 * ASTRA_ONE, 36 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        (void)add_btn(&tree, root, "Y", 0, 72 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);

        bool dirs[5] = { true, true, true, false, false };
        for (int i = 0; i < 5; i++) {
            astra_node *n = astra_focus_move_tab(&fm, dirs[i]);
            print_str(n && n->name ? n->name : "NONE");
            print_str("\n");
        }
    } else if (str_eq(scene, "cycle")) {
        astra_node *cyc = astra_tree_create_node(&tree, ASTRA_ELEM_STACK_PANEL, "CycleBox");
        astra_node_set_tab_navigation(cyc, ASTRA_TAB_NAV_CYCLE);
        astra_tree_append_child(&tree, root, cyc);
        astra_node *c1 = add_btn(&tree, cyc, "C1", 0, 0, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        (void)add_btn(&tree, cyc, "C2", 84 * ASTRA_ONE, 0, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        (void)add_btn(&tree, root, "OUT", 0, 40 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        astra_focus_set(&fm, c1, ASTRA_FOCUS_KEYBOARD);
        for (int i = 0; i < 3; i++) {
            astra_node *n = astra_focus_move_tab(&fm, true);
            print_str(n && n->name ? n->name : "NONE");
            print_str("\n");
        }
    } else if (str_eq(scene, "empty")) {
        astra_node *dis = add_btn(&tree, root, "DIS", 0, 0, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
        astra_node_set_enabled(dis, false);
        astra_node *n = astra_focus_move_tab(&fm, true);
        print_str(n && n->name ? n->name : "NONE");
        print_str("\n");
    }

    astra_focus_destroy(&fm);
    astra_tree_destroy(&tree);
    return 0;
}

typedef struct r1_obs_ctx {
    int destroy_count;
} r1_obs_ctx;

static void r1_count_destroy(astra_tree *tree, astra_node *node, astra_tree_obs_kind kind, ASTRA_CONTEXT void *ctx) {
    (void)tree;
    (void)node;
    r1_obs_ctx *c = (r1_obs_ctx *)ctx;
    if (kind == ASTRA_TREE_OBS_DESTROY) c->destroy_count++;
}

typedef struct r1_dispatch_ctx {
    astra_tree *tree;
    astra_node *destroy_on_down;
    astra_node *collapse_on_up;
    bool consume_up;
    int visits;
    bool saw_null_orig;
    int text_count;
    uint32_t last_text_cp;
    astra_fixed root_lx;
    astra_fixed root_ly;
    astra_node *root_node;
} r1_dispatch_ctx;

static bool r1_handler(astra_routed_event *ev, ASTRA_CONTEXT void *ctx) {
    r1_dispatch_ctx *c = (r1_dispatch_ctx *)ctx;
    c->visits++;
    if (ev->original_target == NULL) c->saw_null_orig = true;
    if (ev->current_target == c->root_node) {
        c->root_lx = ev->local_x;
        c->root_ly = ev->local_y;
    }
    if (ev->input.kind == ASTRA_INPUT_POINTER_DOWN && c->destroy_on_down && ev->current_target == c->destroy_on_down) {
        astra_node *victim = c->destroy_on_down;
        c->destroy_on_down = NULL;
        astra_tree_destroy_subtree(c->tree, victim);
        return false;
    }
    if (ev->input.kind == ASTRA_INPUT_POINTER_UP && c->collapse_on_up && ev->current_target == c->collapse_on_up) {
        astra_node_set_visibility(c->collapse_on_up, ASTRA_VIS_COLLAPSED);
        return false;
    }
    if (ev->input.kind == ASTRA_INPUT_POINTER_UP && c->consume_up) {
        ev->handled = true;
        return true;
    }
    if (ev->input.kind == ASTRA_INPUT_TEXT) {
        c->text_count++;
        c->last_text_cp = ev->input.codepoint;
        return true;
    }
    return false;
}

static uint32_t g_fb_full[160 * 64];
static uint32_t g_fb_dirty[160 * 64];
static uint32_t g_fb_scratch[160 * 64];

static void paint_focus_scene(uint32_t *fb, astra_node *btn, bool is_light, astra_fixed scale, const astra_irect *clip) {
    uint32_t bg = is_light ? 0x00F3F3F3u : 0x00202020u;
    uint32_t *dst = clip ? g_fb_scratch : fb;
    for (int i = 0; i < 160 * 64; i++) dst[i] = bg;
    astra_surface surf = { dst, 160, 64, 160, { .theme = is_light ? ASTRA_LIGHT : ASTRA_DARK }, scale, NULL, NULL, NULL };
    if (btn && astra_node_is_effectively_visible(btn)) {
        astra_rect drawn = btn->absolute_rect;
        if (btn->has_render_transform) {
            astra_rect tb;
            if (astra_node_transformed_logical_bounds(btn, &tb)) drawn = tb;
        }
        astra_rect scaled_r = {
            (astra_fixed)(((int64_t)drawn.left * scale) >> 16),
            (astra_fixed)(((int64_t)drawn.top * scale) >> 16),
            (astra_fixed)(((int64_t)drawn.right * scale) >> 16),
            (astra_fixed)(((int64_t)drawn.bottom * scale) >> 16)
        };
        astra_draw_button(&surf, scaled_r, ASTRA_BUTTON, ASTRA_REST);
        astra_input_draw_focus_visual(&surf, btn);
    }
    if (clip) {
        int x0 = clip->left < 0 ? 0 : clip->left;
        int y0 = clip->top < 0 ? 0 : clip->top;
        int x1 = clip->right > 160 ? 160 : clip->right;
        int y1 = clip->bottom > 64 ? 64 : clip->bottom;
        for (int y = y0; y < y1; y++) {
            for (int x = x0; x < x1; x++) fb[y * 160 + x] = dst[y * 160 + x];
        }
    }
}

static void on_focus_enable_turkic(astra_node *old_n, astra_node *new_n, astra_focus_state st, ASTRA_CONTEXT void *ctx) {
    (void)old_n; (void)new_n; (void)st;
    astra_focus_manager *fm = (astra_focus_manager *)ctx;
    if (fm) astra_focus_set_turkic_casing(fm, true);
}

static void test_round1_regressions(void) {
    /* 1. Poisoned stack-local astra_tree must initialize observer_count=0 cleanly. */
    alloc_ctx ac = { 0 };
    astra_tree tree;
    uint8_t *raw_tree = (uint8_t *)&tree;
    for (size_t i = 0; i < sizeof(tree); i++) raw_tree[i] = 0xA5u;
    check(astra_tree_init(&tree, make_alloc(&ac)) && tree.observer_count == 0u,
          "R1-1: astra_tree_init zeroes observer_count on poisoned stack memory");

    astra_node *root = astra_tree_create_node(&tree, ASTRA_ELEM_CANVAS, "root");
    root->absolute_rect = (astra_rect){ 0, 0, 400 * ASTRA_ONE, 300 * ASTRA_ONE };
    tree.root = root;

    /* 2. Single ASTRA_TREE_OBS_DESTROY per astra_tree_destroy_subtree (P3-1) + detached focusability (P3-4). */
    r1_obs_ctx oc = { 0 };
    check(astra_tree_add_observer(&tree, r1_count_destroy, &oc), "R1: add destroy counter observer");
    astra_node *det = astra_tree_create_node(&tree, ASTRA_ELEM_BUTTON, "det");
    check(!astra_focus_is_focusable(det), "R1-P3-4: detached node is not focusable");
    astra_tree_destroy_subtree(&tree, det);
    check(oc.destroy_count == 1, "R1-P3-1: astra_tree_destroy_subtree notifies DESTROY exactly once");
    astra_tree_remove_observer(&tree, r1_count_destroy, &oc);

    /* 3. Disabled overlay must NOT block enabled control underneath (#5). */
    astra_node *under = add_btn(&tree, root, "under", 20 * ASTRA_ONE, 20 * ASTRA_ONE, 100 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node *over = add_btn(&tree, root, "over", 20 * ASTRA_ONE, 20 * ASTRA_ONE, 100 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node_set_enabled(over, false);
    astra_node *hit_u = astra_input_hit_test(root, ASTRA_ONE, 50 * ASTRA_ONE, 35 * ASTRA_ONE, NULL, NULL);
    check(hit_u == under, "R1-5: disabled overlay lets hit-test reach enabled sibling underneath");

    /* 4. Handled PointerUp and collapsed-during-PointerUp both cancel click (#4). */
    astra_focus_manager fm;
    astra_input_router router;
    astra_focus_init(&fm, &tree);
    astra_input_router_init(&router, &tree, &fm, ASTRA_ONE);
    r1_dispatch_ctx dc = { .tree = &tree, .root_node = root, .consume_up = true };
    astra_input_router_set_handler(&router, r1_handler, &dc);

    astra_input_event dn = { .kind = ASTRA_INPUT_POINTER_DOWN, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0,
                          .dev_x = 50 * ASTRA_ONE, .dev_y = 35 * ASTRA_ONE };
    astra_input_event up = { .kind = ASTRA_INPUT_POINTER_UP, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0,
                          .dev_x = 50 * ASTRA_ONE, .dev_y = 35 * ASTRA_ONE };
    astra_input_route(&router, &dn);
    astra_input_result r_up = astra_input_route(&router, &up);
    check(r_up.outcome == ASTRA_INPUT_OUTCOME_CANCEL && router.click_count == 0u,
          "R1-4a: handled PointerUp cancels click and does not increment click_count");
    check(dc.root_lx == 50 * ASTRA_ONE && dc.root_ly == 35 * ASTRA_ONE,
          "R1-P3-3: bubbled ancestor receives its own local coordinates");

    dc.consume_up = false;
    dc.collapse_on_up = under;
    astra_input_route(&router, &dn);
    r_up = astra_input_route(&router, &up);
    check(r_up.outcome == ASTRA_INPUT_OUTCOME_CANCEL && router.click_count == 0u,
          "R1-4b: collapsing control during PointerUp cancels click");
    astra_node_set_visibility(under, ASTRA_VIS_VISIBLE);
    dc.collapse_on_up = NULL;

    /* 5. Ancestor is_hit_test_visible=false clears descendant capture (#12). */
    astra_node *panel = astra_tree_create_node(&tree, ASTRA_ELEM_CANVAS, "panel");
    panel->absolute_rect = (astra_rect){ 0, 0, 200 * ASTRA_ONE, 100 * ASTRA_ONE };
    astra_tree_append_child(&tree, root, panel);
    astra_node *child = add_btn(&tree, panel, "child", 10 * ASTRA_ONE, 60 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_input_event dn2 = { .kind = ASTRA_INPUT_POINTER_DOWN, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0,
                           .dev_x = 30 * ASTRA_ONE, .dev_y = 75 * ASTRA_ONE };
    astra_input_route(&router, &dn2);
    check(astra_input_captured_node(&router, 0) == child, "R1-12: child captured before ancestor hides hit-test");
    astra_node_set_hit_test_visible(panel, false);
    check(astra_input_captured_node(&router, 0) == NULL, "R1-12: ancestor is_hit_test_visible=false clears descendant capture");
    astra_node_set_hit_test_visible(panel, true);

    /* 6. Handler destroying target during bubble_event must not UAF (#3) and clears last_clicked (#2). */
    astra_input_event up2 = { .kind = ASTRA_INPUT_POINTER_UP, .device = ASTRA_DEVICE_MOUSE, .pointer_id = 0,
                           .dev_x = 30 * ASTRA_ONE, .dev_y = 75 * ASTRA_ONE };
    astra_input_route(&router, &dn2);
    astra_input_route(&router, &up2);
    check(router.last_clicked == child, "R1-2: last_clicked set before destroy");
    dc.destroy_on_down = child;
    dc.saw_null_orig = false;
    astra_input_route(&router, &dn2);
    check(dc.saw_null_orig && router.last_clicked == NULL,
          "R1-2/3: destroying target during dispatch nulls original_target and clears last_clicked without UAF");

    /* 7. Alt+S chord followed by Alt release + typing 'x' delivers 'x' as text, not access-key mode (#9). */
    astra_node_set_access_key(under, "S");
    astra_node *loc_btn = add_btn(&tree, root, "loc", 150 * ASTRA_ONE, 60 * ASTRA_ONE, 80 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node_set_access_key(loc_btn, "\xC3\x89"); /* UTF-8 'É' */
    astra_input_event alt_dn = { .kind = ASTRA_INPUT_KEY_DOWN, .key = ASTRA_VK_MENU, .mods = ASTRA_INPUT_MOD_ALT };
    astra_input_event alt_s  = { .kind = ASTRA_INPUT_KEY_DOWN, .key = 'S', .codepoint = 'S', .mods = ASTRA_INPUT_MOD_ALT };
    astra_input_event alt_up = { .kind = ASTRA_INPUT_KEY_UP, .key = ASTRA_VK_MENU, .mods = 0 };
    astra_input_event txt_x  = { .kind = ASTRA_INPUT_TEXT, .codepoint = 'x' };
    astra_input_route(&router, &alt_dn);
    astra_input_result r_as = astra_input_route(&router, &alt_s);
    check(r_as.outcome == ASTRA_INPUT_OUTCOME_ACCESS_KEY && r_as.target == under, "R1-9: Alt+S activates S");
    astra_input_route(&router, &alt_up);
    check(!fm.access_key_mode, "R1-9: Alt release after Alt+S chord does not toggle access-key mode");
    dc.text_count = 0;
    astra_input_route(&router, &txt_x);
    check(dc.text_count == 1 && dc.last_text_cp == 'x', "R1-9: ordinary 'x' after Alt+S reaches focused control");

    /* 8. Localized UTF-8 access key 'É' typed via 'é' (U+00E9) in standalone Alt mode (#17). */
    astra_input_route(&router, &alt_dn);
    astra_input_route(&router, &alt_up);
    check(fm.access_key_mode, "R1-17: standalone Alt enters access-key mode");
    astra_input_event txt_e = { .kind = ASTRA_INPUT_TEXT, .codepoint = 0xE9u };
    astra_input_result r_loc = astra_input_route(&router, &txt_e);
    check(r_loc.outcome == ASTRA_INPUT_OUTCOME_ACCESS_KEY && r_loc.target == loc_btn,
          "R1-17: localized UTF-8 access key 'É' matches typed 'é' (U+00E9)");

    /* 9. Tree destroy BEFORE focus/router destroy must not UAF (#2). */
    astra_focus_set(&fm, under, ASTRA_FOCUS_KEYBOARD);
    astra_tree_destroy(&tree);
    check(fm.focused == NULL && router.hovered == NULL && router.last_clicked == NULL,
          "R1-2: astra_tree_destroy notifies observers and clears focus/router pointers before freeing");
    astra_input_router_destroy(&router);
    astra_focus_destroy(&fm);
    check(ac.live == 0, "R1-2: zero leaks when tree destroyed before focus/router");

    /* 10. Wide tree (600 buttons, lowest TabIndex at index 599) + deep tree (160 levels) (#7, P3-2). */
    astra_tree wt;
    astra_tree_init(&wt, make_alloc(&ac));
    astra_node *wroot = astra_tree_create_node(&wt, ASTRA_ELEM_CANVAS, "wroot");
    wt.root = wroot;
    astra_node *last_btn = NULL;
    for (int i = 0; i < 600; i++) {
        astra_node *b = add_btn(&wt, wroot, "wb", 0, 0, 10 * ASTRA_ONE, 10 * ASTRA_ONE);
        astra_node_set_tab_index(b, 1000 - i);
        last_btn = b;
    }
    astra_focus_manager wfm;
    astra_focus_init(&wfm, &wt);
    check(astra_focus_move_tab(&wfm, true) == last_btn,
          "R1-7: 600-control wide tree visits 600th control with lowest TabIndex first (no 512 cap)");
    astra_focus_destroy(&wfm);
    astra_tree_destroy(&wt);

    astra_tree dt;
    astra_tree_init(&dt, make_alloc(&ac));
    astra_node *droot = astra_tree_create_node(&dt, ASTRA_ELEM_CANVAS, "droot");
    dt.root = droot;
    astra_node *dcur = droot;
    for (int i = 0; i < 160; i++) {
        astra_node *n = astra_tree_create_node(&dt, ASTRA_ELEM_CANVAS, "d");
        astra_tree_append_child(&dt, dcur, n);
        dcur = n;
    }
    astra_node *dleaf = add_btn(&dt, dcur, "dleaf", 0, 0, 20 * ASTRA_ONE, 20 * ASTRA_ONE);
    astra_focus_manager dfm;
    astra_input_router dr;
    astra_focus_init(&dfm, &dt);
    astra_input_router_init(&dr, &dt, &dfm, ASTRA_ONE);
    check(astra_focus_move_tab(&dfm, true) == dleaf, "R1-7: 160-deep tree Tab traversal succeeds with O(1) stack");
    r1_dispatch_ctx ddc = { .tree = &dt, .root_node = droot };
    astra_input_router_set_handler(&dr, r1_handler, &ddc);
    astra_input_event dk = { .kind = ASTRA_INPUT_KEY_DOWN, .key = 'A' };
    astra_input_route(&dr, &dk);
    check(ddc.visits == 162, "R1-P3-2: bubbling depth > 128 reaches root without truncation");
    astra_input_router_destroy(&dr);
    astra_focus_destroy(&dfm);
    astra_tree_destroy(&dt);

    /* 11. Multi-frame dirty-rect erasure for focus visual (transform, margin shrink, use_system_focus_visuals=false)
           + right-only primary thickness + 150% scale (#10, #11). */
    astra_tree ft;
    astra_tree_init(&ft, make_alloc(&ac));
    astra_node *froot = astra_tree_create_node(&ft, ASTRA_ELEM_CANVAS, "froot");
    froot->absolute_rect = (astra_rect){ 0, 0, 160 * ASTRA_ONE, 64 * ASTRA_ONE };
    ft.root = froot;
    astra_node *fbtn = add_btn(&ft, froot, "fbtn", 20 * ASTRA_ONE, 16 * ASTRA_ONE, 100 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_focus_manager ffm;
    astra_focus_init(&ffm, &ft);
    astra_focus_set(&ffm, fbtn, ASTRA_FOCUS_KEYBOARD);

    astra_dirty_list dl;
    astra_dirty_init(&dl, 160, 64);
    astra_dirty_collect_tree(&dl, &ft, froot, ASTRA_ONE);
    paint_focus_scene(g_fb_full, fbtn, false, ASTRA_ONE, NULL);
    paint_focus_scene(g_fb_dirty, fbtn, false, ASTRA_ONE, NULL);

    /* Translate focused button via RenderTransform -> dirty redraw must equal full redraw byte-for-byte. */
    astra_transform tr = astra_transform_translate(12 * ASTRA_ONE, 0);
    astra_node_set_render_transform(fbtn, &tr, 0, 0);
    astra_dirty_clear(&dl);
    astra_dirty_collect_tree(&dl, &ft, froot, ASTRA_ONE);
    paint_focus_scene(g_fb_full, fbtn, false, ASTRA_ONE, NULL);
    for (uint32_t i = 0; i < dl.count; i++) paint_focus_scene(g_fb_dirty, fbtn, false, ASTRA_ONE, &dl.rects[i]);
    bool match_tr = true;
    for (int i = 0; i < 160 * 64; i++) if (g_fb_full[i] != g_fb_dirty[i]) { match_tr = false; break; }
    check(match_tr, "R1-10a: dirty-rect redraw after RenderTransform on focused button matches full redraw byte-for-byte");

    /* Disable use_system_focus_visuals -> dirty redraw erases outer ring cleanly. */
    astra_node_set_use_system_focus_visuals(fbtn, false);
    astra_dirty_clear(&dl);
    astra_dirty_collect_tree(&dl, &ft, froot, ASTRA_ONE);
    paint_focus_scene(g_fb_full, fbtn, false, ASTRA_ONE, NULL);
    for (uint32_t i = 0; i < dl.count; i++) paint_focus_scene(g_fb_dirty, fbtn, false, ASTRA_ONE, &dl.rects[i]);
    bool match_off = true;
    for (int i = 0; i < 160 * 64; i++) if (g_fb_full[i] != g_fb_dirty[i]) { match_off = false; break; }
    check(match_off, "R1-10b: dirty-rect redraw after disabling system focus visuals erases outer ring byte-for-byte");

    /* Right-only primary thickness draws on right edge instead of disappearing (#11) and preserves rounded corners (R2-5). */
    astra_node_clear_render_transform(fbtn);
    astra_node_set_use_system_focus_visuals(fbtn, true);
    astra_node_set_focus_visual_thickness(fbtn, (astra_thickness){ 0, 0, 2 * ASTRA_ONE, 0 }, (astra_thickness){ 0, 0, 0, 0 });
    paint_focus_scene(g_fb_full, fbtn, false, ASTRA_ONE, NULL);
    /* Right edge of focus visual is at x = 120 + 3 = 123, so x=121,122 at y=32 should be white primary stroke. */
    check(g_fb_full[32 * 160 + 122] == 0x00FFFFFFu, "R1-11: right-only primary focus visual thickness renders on right edge");
    /* Rounded top-right corner of outer box at (122, 13) stays background because outer radius is nonzero! */
    check((g_fb_full[13 * 160 + 122] & 0x00FFFFFFu) == 0x00202020u,
          "R2-5: rounded button with right-only focus thickness preserves rounded outer corner");

    /* Visual-state collapse (astra_node_set_state_visibility) clears focus and queues old ring damage (R2-2). */
    astra_node_set_focus_visual_thickness(fbtn, (astra_thickness){ 2 * ASTRA_ONE, 2 * ASTRA_ONE, 2 * ASTRA_ONE, 2 * ASTRA_ONE },
                                       (astra_thickness){ ASTRA_ONE, ASTRA_ONE, ASTRA_ONE, ASTRA_ONE });
    astra_focus_set(&ffm, fbtn, ASTRA_FOCUS_KEYBOARD);
    astra_node_set_state_visibility(fbtn, true, ASTRA_VIS_COLLAPSED);
    check(astra_focus_current(&ffm) == NULL, "R2-2: visual-state collapse clears focus via tree observer");
    astra_node_set_state_visibility(fbtn, false, ASTRA_VIS_VISIBLE);

    /* Greek 'Σ' (U+03A3), Polish 'Ł' (U+0141), Russian 'Ё' (U+0401), Ukrainian 'Ґ' (U+0490),
       Turkish 'İ' (U+0130), and 6-unit cap on 'ABCDEFG' (R2-7, R3-6/7, R4-6). */
    astra_node_set_access_key(fbtn, "\xCE\xA3");
    astra_focus_set_access_key_mode(&ffm, true);
    check(astra_focus_feed_access_key(&ffm, 0x03C3u) == fbtn, "R2-7: Greek 'Σ' access key matches typed 'σ'");
    astra_node_set_access_key(fbtn, "\xC5\x81"); /* Ł */
    astra_focus_set_access_key_mode(&ffm, true);
    check(astra_focus_feed_access_key(&ffm, 0x0142u) == fbtn, "R3-6: Polish 'Ł' access key matches typed 'ł'");
    astra_node_set_access_key(fbtn, "\xD0\x81"); /* Ё */
    astra_focus_set_access_key_mode(&ffm, true);
    check(astra_focus_feed_access_key(&ffm, 0x0451u) == fbtn, "R3-6: Russian 'Ё' access key matches typed 'ё'");
    astra_node_set_access_key(fbtn, "\xD2\x90"); /* Ґ */
    astra_focus_set_access_key_mode(&ffm, true);
    check(astra_focus_feed_access_key(&ffm, 0x0491u) == fbtn, "R4-6: Ukrainian 'Ґ' access key matches typed 'ґ'");
    astra_node_set_access_key(fbtn, "\xC4\xB0"); /* İ */
    astra_focus_set_access_key_mode(&ffm, true);
    check(astra_focus_feed_access_key(&ffm, 'i') == fbtn, "R4-6: Turkish 'İ' access key matches typed 'i'");
    astra_node_set_access_key(fbtn, "ABCDEFG");
    check(str_eq(fbtn->access_key, "ABCDEF"), "R3-7: AccessKey caps at WinUI 6 UTF-16 code units");

    /* Contrast theme + 150%/200%/300% scale: verify both FocusStrokeColorOuterBrush and InnerBrush pixels
       render AND verify real surface clip prevents any pixel from leaking outside the clip rect (R4-7). */
    astra_focus_set(&ffm, fbtn, ASTRA_FOCUS_KEYBOARD);
    astra_fixed scales[3] = { ASTRA_ONE + ASTRA_ONE / 2, 2 * ASTRA_ONE, 3 * ASTRA_ONE };
    for (int si = 0; si < 3; si++) {
        for (int i = 0; i < 160 * 64; i++) g_fb_full[i] = 0x00112233u;
        astra_surface sc_surf = { g_fb_full, 160, 64, 160, { 0 }, scales[si], NULL, NULL, NULL };
        astra_palette_init_contrast(&sc_surf.palette, ASTRA_CONTRAST_AQUATIC, 0xFF0078D4u);
        uint32_t exp_outer = astra_brush_over(&sc_surf.palette, ASTRA_BRUSH_FocusStrokeColorOuterBrush, 0, ASTRA_ONE, scales[si]) & 0x00FFFFFFu;
        uint32_t exp_inner = astra_brush_over(&sc_surf.palette, ASTRA_BRUSH_FocusStrokeColorInnerBrush, 0, ASTRA_ONE, scales[si]) & 0x00FFFFFFu;
        bool drew = astra_input_draw_focus_visual(&sc_surf, fbtn);
        int outer_hits = 0, inner_hits = 0;
        for (int i = 0; i < 160 * 64; i++) {
            uint32_t px = g_fb_full[i] & 0x00FFFFFFu;
            if (px == exp_outer) outer_hits++;
            if (px == exp_inner) inner_hits++;
        }
        check(drew && outer_hits > 20 && inner_hits > 10,
              "R4-7: Contrast focus visual renders both exact outer and inner theme ring colors at 150-300% scale");
    }

    /* Real surface clip check: clip via astra_layer_ctx to [0..60) x [0..64) and verify ZERO pixels written at x >= 60 (R4-7). */
    for (int i = 0; i < 160 * 64; i++) g_fb_full[i] = 0x00112233u;
    astra_surface clip_surf = { g_fb_full, 160, 64, 160, { .theme = ASTRA_DARK }, ASTRA_ONE, NULL, NULL, NULL };
    astra_layer_ctx lctx;
    astra_layer_init(&lctx, &clip_surf, make_alloc(&ac), 0);
    astra_layer_push_clip_rect(&lctx, (astra_rect){ 0, 0, 60 * ASTRA_ONE, 64 * ASTRA_ONE });
    astra_input_draw_focus_visual(&clip_surf, fbtn);
    astra_layer_pop(&lctx);
    astra_layer_destroy(&lctx);
    int leaked_outside = 0, drawn_inside = 0;
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 160; x++) {
            if ((g_fb_full[y * 160 + x] & 0x00FFFFFFu) != 0x00112233u) {
                if (x >= 60) leaked_outside++;
                else drawn_inside++;
            }
        }
    }
    check(drawn_inside > 20 && leaked_outside == 0,
          "R4-7: real astra_layer_ctx clip prevents focus visual from writing any pixel outside clip");

    /* Layout movement (absolute_rect change) dirty-rect erasure of exterior focus ring (R3-8). */
    fbtn->absolute_rect = (astra_rect){ 20 * ASTRA_ONE, 16 * ASTRA_ONE, 100 * ASTRA_ONE, 48 * ASTRA_ONE };
    astra_dirty_clear(&dl);
    astra_dirty_collect_tree(&dl, &ft, froot, ASTRA_ONE);
    paint_focus_scene(g_fb_full, fbtn, false, ASTRA_ONE, NULL);
    paint_focus_scene(g_fb_dirty, fbtn, false, ASTRA_ONE, NULL);
    fbtn->absolute_rect = (astra_rect){ 40 * ASTRA_ONE, 16 * ASTRA_ONE, 120 * ASTRA_ONE, 48 * ASTRA_ONE };
    astra_dirty_clear(&dl);
    astra_dirty_collect_tree(&dl, &ft, froot, ASTRA_ONE);
    paint_focus_scene(g_fb_full, fbtn, false, ASTRA_ONE, NULL);
    for (uint32_t i = 0; i < dl.count; i++) paint_focus_scene(g_fb_dirty, fbtn, false, ASTRA_ONE, &dl.rects[i]);
    bool match_move = true;
    for (int i = 0; i < 160 * 64; i++) if (g_fb_full[i] != g_fb_dirty[i]) { match_move = false; break; }
    check(match_move, "R3-8: dirty-rect redraw after layout movement erases old exterior focus ring byte-for-byte");

    /* Two-button A-to-B focus-transfer dirty-rect repaint: A's ring disappears and B's ring appears byte-for-byte (R5-10). */
    fbtn->absolute_rect = (astra_rect){ 10 * ASTRA_ONE, 16 * ASTRA_ONE, 65 * ASTRA_ONE, 48 * ASTRA_ONE };
    astra_node *fbtn2 = add_btn(&ft, froot, "fbtn2", 85 * ASTRA_ONE, 16 * ASTRA_ONE, 65 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_focus_set(&ffm, fbtn, ASTRA_FOCUS_KEYBOARD);
    astra_dirty_clear(&dl);
    astra_dirty_collect_tree(&dl, &ft, froot, ASTRA_ONE);
    for (int i = 0; i < 160 * 64; i++) { g_fb_full[i] = 0x00202020u; g_fb_dirty[i] = 0x00202020u; }
    {
        astra_surface s1 = { g_fb_full, 160, 64, 160, { .theme = ASTRA_DARK }, ASTRA_ONE, NULL, NULL, NULL };
        astra_draw_button(&s1, fbtn->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        astra_draw_button(&s1, fbtn2->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        astra_input_draw_focus_visual(&s1, fbtn);
        astra_input_draw_focus_visual(&s1, fbtn2);
        for (int i = 0; i < 160 * 64; i++) g_fb_dirty[i] = g_fb_full[i];
    }
    /* Before transfer: A has both outer (white) and inner (dark) rings at x=35, y=13/15; B has background at x=115, y=13. */
    check((g_fb_full[13 * 160 + 35] & 0x00FFFFFFu) == 0x00FFFFFFu &&
          (g_fb_full[15 * 160 + 35] & 0x000000FFu) < 0x20u &&
          (g_fb_full[13 * 160 + 115] & 0x00FFFFFFu) == 0x00202020u,
          "C-3: before Tab, A displays both focus rings and B is unfocused");
    check(astra_focus_move_tab(&ffm, true) == fbtn2, "R5-10: Tab transfers focus from A to B");
    astra_dirty_clear(&dl);
    astra_dirty_collect_tree(&dl, &ft, froot, ASTRA_ONE);
    {
        for (int i = 0; i < 160 * 64; i++) g_fb_full[i] = 0x00202020u;
        astra_surface s2 = { g_fb_full, 160, 64, 160, { .theme = ASTRA_DARK }, ASTRA_ONE, NULL, NULL, NULL };
        astra_draw_button(&s2, fbtn->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        astra_draw_button(&s2, fbtn2->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        astra_input_draw_focus_visual(&s2, fbtn);
        astra_input_draw_focus_visual(&s2, fbtn2);
    }
    for (uint32_t di = 0; di < dl.count; di++) {
        astra_irect r = dl.rects[di];
        astra_surface sd = { g_fb_dirty, 160, 64, 160, { .theme = ASTRA_DARK }, ASTRA_ONE, NULL, NULL, NULL };
        astra_layer_ctx dctx;
        astra_layer_init(&dctx, &sd, make_alloc(&ac), 0);
        astra_layer_push_clip_rect(&dctx, (astra_rect){ r.left * ASTRA_ONE, r.top * ASTRA_ONE, r.right * ASTRA_ONE, r.bottom * ASTRA_ONE });
        for (int y = r.top; y < r.bottom; y++) {
            for (int x = r.left; x < r.right; x++) g_fb_dirty[y * 160 + x] = 0x00202020u;
        }
        astra_draw_button(&sd, fbtn->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        astra_draw_button(&sd, fbtn2->absolute_rect, ASTRA_BUTTON, ASTRA_REST);
        astra_input_draw_focus_visual(&sd, fbtn);
        astra_input_draw_focus_visual(&sd, fbtn2);
        astra_layer_pop(&dctx);
        astra_layer_destroy(&dctx);
    }
    /* After transfer: A's ring pixels restored to background, B has both outer and inner rings, and dirty == full. */
    check((g_fb_dirty[13 * 160 + 35] & 0x00FFFFFFu) == 0x00202020u &&
          (g_fb_dirty[15 * 160 + 35] & 0x00FFFFFFu) == 0x00202020u &&
          (g_fb_dirty[13 * 160 + 115] & 0x00FFFFFFu) == 0x00FFFFFFu &&
          (g_fb_dirty[15 * 160 + 115] & 0x000000FFu) < 0x20u,
          "C-3: after Tab, A's focus rings are erased to background and B shows both outer and inner rings");
    bool match_ab = true;
    for (int i = 0; i < 160 * 64; i++) if (g_fb_full[i] != g_fb_dirty[i]) { match_ab = false; break; }
    check(match_ab, "R5-10: A-to-B focus transfer dirty repaint erases A's ring and draws B's ring byte-for-byte");

    /* XYFocus strategy choice: uneven grid where Projection picks aligned farther button and Distance picks nearer offset button (C-2). */
    astra_tree xt;
    astra_tree_init(&xt, make_alloc(&ac));
    astra_node *xroot = astra_tree_create_node(&xt, ASTRA_ELEM_CANVAS, "xroot");
    astra_node_set_xy_focus_navigation(xroot, ASTRA_XY_FOCUS_ENABLED);
    xt.root = xroot;
    astra_node *xsrc = add_btn(&xt, xroot, "xsrc", 0, 100 * ASTRA_ONE, 40 * ASTRA_ONE, 32 * ASTRA_ONE);
    astra_node *xnear_off = add_btn(&xt, xroot, "xnear", 50 * ASTRA_ONE, 150 * ASTRA_ONE, 40 * ASTRA_ONE, 32 * ASTRA_ONE); /* gap 10, dy 50 */
    astra_node *xfar_algn = add_btn(&xt, xroot, "xfar", 200 * ASTRA_ONE, 100 * ASTRA_ONE, 40 * ASTRA_ONE, 32 * ASTRA_ONE); /* gap 160, 100% shadow */
    astra_focus_manager xfm;
    astra_focus_init(&xfm, &xt);
    astra_node_set_xy_focus_strategy(xroot, ASTRA_XY_STRATEGY_PROJECTION);
    astra_focus_set(&xfm, xsrc, ASTRA_FOCUS_KEYBOARD);
    check(astra_focus_move_direction(&xfm, ASTRA_FOCUS_DIR_RIGHT) == xfar_algn,
          "C-2: XYFocus Projection strategy chooses shadow-aligned candidate");
    astra_node_set_xy_focus_strategy(xroot, ASTRA_XY_STRATEGY_DISTANCE);
    astra_focus_set(&xfm, xsrc, ASTRA_FOCUS_KEYBOARD);
    check(astra_focus_move_direction(&xfm, ASTRA_FOCUS_DIR_RIGHT) == xnear_off,
          "C-2: XYFocus Distance strategy chooses nearest Euclidean candidate");
    astra_focus_destroy(&xfm);
    astra_tree_destroy(&xt);

    /* Greek tonic vowel 'Ά' (U+0386) matches typed 'ά' (U+03AC) (R5-8). */
    astra_node_set_access_key(fbtn, "\xCE\x86");
    astra_focus_set_access_key_mode(&ffm, true);
    check(astra_focus_feed_access_key(&ffm, 0x03ACu) == fbtn, "R5-8: Greek tonic 'Ά' matches typed 'ά'");

    /* Reconciliation 1 class regression: every scalar Unicode 16 simple case folding moves (Vietnamese Ạ, Armenian,
       Georgian Mtavruli, Cherokee, Deseret and every other pair), set as the access key, is activated by typing the
       scalar it folds to, and the reverse. A hand-written range list missed pairs five times. */
    {
        uint32_t pairs = 0u, misses = 0u, first_miss = 0u;
        for (uint32_t cp = 1u; cp <= 0x10FFFFu; cp++) {
            if (cp >= 0xD800u && cp <= 0xDFFFu) continue;
            uint32_t folded = cp;
            size_t n = 0;
            if (astra_unicode_casefold(ASTRA_CASEFOLD_SIMPLE, &cp, 1u, &folded, 1u, &n) != ASTRA_UNICODE_OK || n != 1u ||
                folded == cp) continue;
            for (int dir = 0; dir < 2; dir++) {
                uint32_t key = dir ? folded : cp, typed = dir ? cp : folded;
                char utf8[5] = {0};
                if (key < 0x80u) utf8[0] = (char)key;
                else if (key < 0x800u) { utf8[0] = (char)(0xC0u | (key >> 6)); utf8[1] = (char)(0x80u | (key & 0x3Fu)); }
                else if (key < 0x10000u) {
                    utf8[0] = (char)(0xE0u | (key >> 12)); utf8[1] = (char)(0x80u | ((key >> 6) & 0x3Fu));
                    utf8[2] = (char)(0x80u | (key & 0x3Fu));
                } else {
                    utf8[0] = (char)(0xF0u | (key >> 18)); utf8[1] = (char)(0x80u | ((key >> 12) & 0x3Fu));
                    utf8[2] = (char)(0x80u | ((key >> 6) & 0x3Fu)); utf8[3] = (char)(0x80u | (key & 0x3Fu));
                }
                astra_node_set_access_key(fbtn, utf8);
                astra_focus_set_access_key_mode(&ffm, true);
                pairs++;
                if (astra_focus_feed_access_key(&ffm, typed) != fbtn) {
                    if (!misses) first_miss = cp;
                    misses++;
                }
                astra_focus_set_access_key_mode(&ffm, false);
            }
        }
        if (misses) { print_str("first missed case pair at U+"); print_i64((int64_t)first_miss); print_str("\n"); }
        check(pairs > 2800u && misses == 0u, "R1-2: every Unicode simple case-folding pair activates its access key");
        astra_node_set_access_key(fbtn, "\xE1\xBA\xA0"); /* Vietnamese Ạ U+1EA0 */
        astra_focus_set_access_key_mode(&ffm, true);
        check(astra_focus_feed_access_key(&ffm, 0x1EA1u) == fbtn, "R1-2: Vietnamese 'Ạ' matches typed 'ạ'");

        /* Reconciliation 2-1 & 3-1..3: astra_focus_init resets turkic_casefold, Turkish locale distinguishes I/ı from İ/i
           even when 'I' precedes 'İ' in tree order, AND Turkic mode preserves other simple pairs like ẞ/ß. */
        astra_node *tr_i = add_btn(&ft, froot, "tr_i", 10 * ASTRA_ONE, 70 * ASTRA_ONE, 40 * ASTRA_ONE, 20 * ASTRA_ONE);
        astra_node *tr_idot = add_btn(&ft, froot, "tr_idot", 60 * ASTRA_ONE, 70 * ASTRA_ONE, 40 * ASTRA_ONE, 20 * ASTRA_ONE);
        astra_node *de_sz = add_btn(&ft, froot, "de_sz", 110 * ASTRA_ONE, 70 * ASTRA_ONE, 40 * ASTRA_ONE, 20 * ASTRA_ONE);
        astra_node_set_access_key(tr_i, "I");
        astra_node_set_access_key(tr_idot, "\xC4\xB0"); /* İ U+0130 */
        astra_node_set_access_key(de_sz, "\xE1\xBA\x9E"); /* ẞ U+1E9E */

        /* R3-1: reinitializing a dirty astra_focus_manager resets turkic_casefold to false (default 'i' picks first 'I'). */
        astra_focus_manager dirty_fm;
        dirty_fm.turkic_casefold = true;
        check(astra_focus_init(&dirty_fm, &ft) && !dirty_fm.turkic_casefold,
              "R3-1: astra_focus_init initializes turkic_casefold to false");
        astra_focus_set_access_key_mode(&dirty_fm, true);
        check(astra_focus_feed_access_key(&dirty_fm, 'i') == tr_i,
              "R3-1: default focus manager folds 'I' to 'i' and picks earlier 'I'");
        astra_focus_destroy(&dirty_fm);

        astra_focus_set_turkic_casing(&ffm, true);
        astra_focus_set_access_key_mode(&ffm, true);
        check(astra_focus_feed_access_key(&ffm, 'i') == tr_idot, "R2-1: Turkish 'i' activates 'İ', not earlier 'I'");
        astra_focus_set_access_key_mode(&ffm, true);
        check(astra_focus_feed_access_key(&ffm, 0x0131u) == tr_i, "R2-1: Turkish dotless 'ı' activates 'I', not 'İ'");
        astra_focus_set_access_key_mode(&ffm, true);
        check(astra_focus_feed_access_key(&ffm, 0x00DFu) == de_sz, "R3-3: Turkish casing still matches simple pair 'ẞ'/'ß'");
        astra_focus_set_turkic_casing(&ffm, false);
        astra_focus_set_access_key_mode(&ffm, true);
        check(astra_focus_feed_access_key(&ffm, 'i') == tr_i, "R3-1: turning Turkish casing off restores default 'I' match");

        /* R4-2: on_focus_changed calling astra_focus_set_turkic_casing during astra_input_route is NOT overwritten. */
        {
            astra_input_router tr_router;
            astra_input_router_init(&tr_router, &ft, &ffm, ASTRA_ONE);
            ffm.on_focus_changed = on_focus_enable_turkic;
            ffm.on_focus_ctx = &ffm;

            astra_focus_set_turkic_casing(&ffm, false);
            astra_focus_set(&ffm, NULL, ASTRA_FOCUS_UNFOCUSED);
            astra_focus_set_turkic_casing(&ffm, false);
            astra_input_event chord = { .kind = ASTRA_INPUT_TEXT, .codepoint = 'i', .mods = ASTRA_INPUT_MOD_ALT };
            astra_input_result r1 = astra_input_route(&tr_router, &chord);
            check(r1.outcome == ASTRA_INPUT_OUTCOME_ACCESS_KEY && r1.target == tr_i && ffm.turkic_casefold,
                  "R4-2: direct Alt chord preserves turkic_casefold set by on_focus_changed");

            astra_focus_set_turkic_casing(&ffm, false);
            astra_focus_set(&ffm, NULL, ASTRA_FOCUS_UNFOCUSED);
            astra_focus_set_turkic_casing(&ffm, false);
            astra_focus_set_access_key_mode(&ffm, true);
            astra_input_event mode_ev = { .kind = ASTRA_INPUT_TEXT, .codepoint = 'i', .mods = 0u };
            astra_input_result r2 = astra_input_route(&tr_router, &mode_ev);
            check(r2.outcome == ASTRA_INPUT_OUTCOME_ACCESS_KEY && r2.target == tr_i && ffm.turkic_casefold,
                  "R4-2: Alt access-key mode preserves turkic_casefold set by on_focus_changed");

            ffm.on_focus_changed = NULL;
            ffm.on_focus_ctx = NULL;
            astra_focus_set_turkic_casing(&ffm, false);
            astra_input_router_destroy(&tr_router);
        }
    }

    astra_focus_destroy(&ffm);
    astra_tree_destroy(&ft);
    check(ac.live == 0, "R1: zero leaks across all Round 1+2 regressions");
}

int astra_main(void) {
    char argv[4][256];
    int argc = parse_args(argv);
    if (argc >= 4 && str_eq(argv[1], "--render-focus")) {
        return render_focus_case(argv[2], argv[3]);
    }
    if (argc >= 3 && str_eq(argv[1], "--tab-order")) {
        return run_tab_order_cli(argv[2]);
    }
    test_pointer_capture_click_touch_and_bubbling();
    test_tab_xyfocus_and_access_keys();
    test_two_ring_focus_visual();
    test_round1_regressions();
    if (g_fails == 0) {
        print_str("test_input_focus: ALL PASSED\n");
        return 0;
    }
    print_str("test_input_focus: FAILED count=");
    print_i64(g_fails);
    print_str("\n");
    return 1;
}
