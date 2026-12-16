/* Tier-0 freestanding verification fixture for ui/transition.{h,c} (D01 T01 s15). */
#include <astra-os/base.h>
#include <windows.h>
#include "dirty.h"
#include "draw.h"
#include "frame.h"
#include "input.h"
#include "layer.h"
#include "layout.h"
#include "path.h"
#include "states.h"
#include "template_data.h"
#include "transition.h"
#include "tree.h"

#define FX(n) ((astra_fixed)((int64_t)(n) * ASTRA_ONE))

static int g_failures = 0;

static void write_str(DWORD handle_id, const char *s) {
    HANDLE h = GetStdHandle(handle_id);
    DWORD len = 0;
    while (s[len]) len++;
    DWORD written = 0;
    WriteFile(h, s, len, &written, NULL);
}

static void write_i64(DWORD handle_id, int64_t v) {
    char buf[32], out[32];
    int n = 0;
    uint64_t u;
    if (v < 0) { write_str(handle_id, "-"); u = (uint64_t)(-(v + 1)) + 1u; }
    else u = (uint64_t)v;
    if (u == 0) buf[n++] = '0';
    else while (u > 0) { buf[n++] = (char)('0' + (u % 10u)); u /= 10u; }
    for (int i = 0; i < n; i++) out[i] = buf[n - 1 - i];
    out[n] = 0;
    write_str(handle_id, out);
}

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        write_str(STD_ERROR_HANDLE, "FAIL: " msg "\n"); \
        g_failures++; \
    } \
} while (0)

typedef struct heap_ctx {
    HANDLE heap;
    size_t used;
    bool fail_next;
} heap_ctx;

static void *h_alloc(void *vctx, size_t size) {
    heap_ctx *c = (heap_ctx *)vctx;
    if (c->fail_next) {
        c->fail_next = false;
        return NULL;
    }
    void *p = HeapAlloc(c->heap, 0, size ? size : 1);
    if (p) c->used += size;
    return p;
}

static void *h_realloc(void *vctx, void *ptr, size_t old_size, size_t new_size) {
    heap_ctx *c = (heap_ctx *)vctx;
    if (c->fail_next) {
        c->fail_next = false;
        return NULL;
    }
    void *p = ptr ? HeapReAlloc(c->heap, 0, ptr, new_size ? new_size : 1)
                  : HeapAlloc(c->heap, 0, new_size ? new_size : 1);
    if (p) c->used = c->used - old_size + new_size;
    return p;
}

static void h_free(void *vctx, void *ptr, size_t size) {
    heap_ctx *c = (heap_ctx *)vctx;
    if (ptr) {
        HeapFree(c->heap, 0, ptr);
        if (c->used >= size) c->used -= size;
        else c->used = 0;
    }
}

static uint32_t rng_next(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static int64_t abs64(int64_t v) { return v < 0 ? -v : v; }

static void clear_surface(astra_surface *s, uint32_t rgb) {
    for (int y = 0; y < s->height; y++) {
        uint32_t *row = s->pixels + (size_t)y * (size_t)s->stride;
        for (int x = 0; x < s->width; x++) row[x] = rgb;
    }
}

static bool surfaces_equal(const astra_surface *a, const astra_surface *b) {
    if (a->width != b->width || a->height != b->height) return false;
    for (int y = 0; y < a->height; y++) {
        const uint32_t *ra = a->pixels + (size_t)y * (size_t)a->stride;
        const uint32_t *rb = b->pixels + (size_t)y * (size_t)b->stride;
        for (int x = 0; x < a->width; x++) {
            if (ra[x] != rb[x]) return false;
        }
    }
    return true;
}

static void render_dirty_scene(
    astra_surface *s_dirty,
    const astra_dirty_list *dl,
    uint32_t bg_rgb,
    astra_allocator alloc,
    astra_state_machine *sm,
    astra_node *pnode,
    const astra_path_seg *segs,
    const astra_transition_ghosts *ghosts,
    uint32_t now_ms)
{
    astra_layer_ctx lc;
    if (!astra_layer_init(&lc, s_dirty, alloc, 0u)) return;
    for (uint32_t i = 0; i < dl->count; i++) {
        astra_irect r = dl->rects[i];
        int x0 = r.left < 0 ? 0 : r.left;
        int y0 = r.top < 0 ? 0 : r.top;
        int x1 = r.right > s_dirty->width ? s_dirty->width : r.right;
        int y1 = r.bottom > s_dirty->height ? s_dirty->height : r.bottom;
        for (int y = y0; y < y1; y++) {
            uint32_t *dr = s_dirty->pixels + (size_t)y * (size_t)s_dirty->stride;
            for (int x = x0; x < x1; x++) dr[x] = bg_rgb;
        }
        if (astra_layer_push_clip_irect(&lc, r.left, r.top, r.right, r.bottom)) {
            if (pnode && sm && segs) {
                astra_states_draw_path_node(sm, pnode, s_dirty, alloc, segs, 0u);
            }
            if (ghosts) {
                astra_transition_ghosts_draw(ghosts, s_dirty, ASTRA_ONE, now_ms);
            }
            astra_layer_pop_clip(&lc);
        }
    }
    astra_layer_destroy(&lc);
    s_dirty->layers = NULL;
}

typedef struct sched_probe {
    int requests;
    int cancels;
} sched_probe;

static bool probe_req(ASTRA_CONTEXT void *ctx, uint32_t delay_ms) {
    (void)delay_ms;
    ((sched_probe *)ctx)->requests++;
    return true;
}

static void probe_cancel(ASTRA_CONTEXT void *ctx) {
    ((sched_probe *)ctx)->cancels++;
}

/* Fixed reference-defined sample timestamps (independent of the runner's own duration fields!). */
static const uint32_t k_ref_times[ASTRA_TRANS_KIND_COUNT][10] = {
    [ASTRA_TRANS_ENTRANCE]               = { 0, 20, 40, 80, 120, 167, 220, 280, 330, 367 },
    [ASTRA_TRANS_POPUP_OPEN]             = { 0, 15, 30, 45, 60, 83, 105, 130, 150, 167 },
    [ASTRA_TRANS_POPUP_CLOSE]            = { 0, 9, 18, 27, 36, 45, 55, 65, 75, 83 },
    [ASTRA_TRANS_ADD]                    = { 0, 18, 36, 54, 72, 90, 110, 130, 150, 167 },
    [ASTRA_TRANS_DELETE]                 = { 0, 18, 36, 54, 72, 90, 110, 130, 150, 167 },
    [ASTRA_TRANS_REPOSITION]             = { 0, 40, 80, 120, 160, 200, 240, 280, 320, 367 },
    [ASTRA_TRANS_REORDER]                = { 0, 22, 44, 66, 88, 110, 132, 155, 178, 200 },
    [ASTRA_TRANS_CONTENT]                = { 0, 20, 40, 80, 120, 167, 220, 280, 330, 367 },
    [ASTRA_TRANS_DRILL_IN]               = { 0, 40, 80, 167, 250, 333, 450, 580, 700, 783 },
    [ASTRA_TRANS_DRILL_OUT]              = { 0, 33, 66, 100, 133, 167, 200, 240, 290, 333 },
    [ASTRA_TRANS_DRILL_IN_AWAY]          = { 0, 10, 20, 30, 40, 50, 60, 75, 90, 100 },
    [ASTRA_TRANS_DRILL_OUT_AWAY]         = { 0, 10, 20, 30, 40, 50, 60, 75, 90, 100 },
    [ASTRA_TRANS_NAV_ENTRANCE_TO]        = { 0, 75, 150, 180, 210, 250, 300, 350, 400, 450 },
    [ASTRA_TRANS_NAV_ENTRANCE_AWAY]      = { 0, 15, 30, 45, 60, 75, 95, 115, 135, 150 },
    [ASTRA_TRANS_NAV_ENTRANCE_BACK_TO]   = { 0, 75, 150, 180, 210, 250, 300, 350, 400, 450 },
    [ASTRA_TRANS_NAV_ENTRANCE_BACK_AWAY] = { 0, 15, 30, 45, 60, 75, 95, 115, 135, 150 },
};

typedef struct destructive_obs_ctx {
    astra_tree *tree;
    astra_node *target_to_destroy;
    int detach_calls;
    int replace_calls;
} destructive_obs_ctx;

static void isolated_item_renderer(const astra_node *outgoing, astra_surface *dst, ASTRA_CONTEXT void *ctx) {
    (void)outgoing;
    (void)ctx;
    /* Paint an isolated 10x10 opaque red core in the center; leave outer border alpha=0 with nonzero RGB
       (0x0011FF11u) to prove transparent pixels with nonzero RGB are NEVER painted! */
    for (int y = 0; y < dst->height; y++) {
        uint32_t *row = dst->pixels + (size_t)y * (size_t)dst->stride;
        for (int x = 0; x < dst->width; x++) {
            if (x >= 10 && x < 20 && y >= 10 && y < 20) row[x] = 0xFFFF0000u;
            else row[x] = 0x0011FF11u;
        }
    }
}

static void destructive_obs_cb(
    astra_tree *tree,
    astra_node *node,
    astra_tree_obs_kind ev,
    ASTRA_CONTEXT void *vctx)
{
    destructive_obs_ctx *c = (destructive_obs_ctx *)vctx;
    (void)tree;
    (void)node;
    if (ev == ASTRA_TREE_OBS_DETACH || ev == ASTRA_TREE_OBS_REPOSITION) {
        c->detach_calls++;
        if (c->target_to_destroy) {
            astra_node *kill = c->target_to_destroy;
            c->target_to_destroy = NULL;
            astra_tree_destroy_subtree(c->tree, kill);
        }
    } else if (ev == ASTRA_TREE_OBS_REPLACE) {
        c->replace_calls++;
    }
}

typedef struct whole_tree_obs_ctx {
    astra_tree *tree;
    bool call_tree_destroy;
    bool call_subtree_destroy_on_destroy;
    bool call_tree_destroy_on_destroy;
    int nested_depth_left;
    astra_node *depth_node;
    int repo_calls;
    int destroy_calls;
    bool saw_valid_root_name;
} whole_tree_obs_ctx;

static void whole_tree_obs_cb(astra_tree *tree, astra_node *node, astra_tree_obs_kind ev, ASTRA_CONTEXT void *vctx) {
    whole_tree_obs_ctx *c = (whole_tree_obs_ctx *)vctx;
    if (ev == ASTRA_TREE_OBS_REPOSITION) {
        c->repo_calls++;
        if (c->call_tree_destroy) {
            c->call_tree_destroy = false;
            astra_tree_destroy(c->tree);
        }
    } else if (ev == ASTRA_TREE_OBS_STATE_CHANGE && c->nested_depth_left > 0 && c->depth_node) {
        c->nested_depth_left--;
        if (c->nested_depth_left == 0) {
            astra_tree_destroy(c->tree);
        } else {
            astra_node_set_enabled(c->depth_node, true);
            astra_node_set_enabled(c->depth_node, false);
        }
    } else if (ev == ASTRA_TREE_OBS_DESTROY) {
        c->destroy_calls++;
        if (node && node->name && node->name[0] == 'W') c->saw_valid_root_name = true;
        if (c->call_tree_destroy_on_destroy) {
            c->call_tree_destroy_on_destroy = false;
            astra_tree_destroy(tree);
        }
        if (c->call_subtree_destroy_on_destroy && node) {
            c->call_subtree_destroy_on_destroy = false;
            astra_tree_destroy_subtree(tree, node);
        }
    }
}

int astra_main(void) {
    heap_ctx hctx = { GetProcessHeap(), 0u, false };
    astra_allocator alloc = { h_alloc, h_realloc, h_free, &hctx };

    /* 1. Lookup by name and kind; unknown name returns NULL. */
    CHECK(astra_transition_spec_by_name("EntranceThemeTransition") != NULL, "EntranceThemeTransition lookup succeeds");
    CHECK(astra_transition_spec_by_name("PopupThemeTransition") != NULL, "PopupThemeTransition lookup succeeds");
    CHECK(astra_transition_spec_by_name("AddDeleteThemeTransition") != NULL, "AddDeleteThemeTransition lookup succeeds");
    CHECK(astra_transition_spec_by_name("RepositionThemeTransition") != NULL, "RepositionThemeTransition lookup succeeds");
    CHECK(astra_transition_spec_by_name("ReorderThemeTransition") != NULL, "ReorderThemeTransition lookup succeeds");
    CHECK(astra_transition_spec_by_name("ContentThemeTransition") != NULL, "ContentThemeTransition lookup succeeds");
    CHECK(astra_transition_spec_by_name("NavigationThemeTransition") != NULL, "NavigationThemeTransition lookup succeeds");
    CHECK(astra_transition_spec_by_name("BogusThemeTransition") == NULL, "Unknown ThemeTransition name returns NULL");

    /* 2. Dump all 12 transition kinds at 10 fixed reference-defined instants each for Q30 1-unit PVL oracle check. */
    for (int ki = 0; ki < ASTRA_TRANS_KIND_COUNT; ki++) {
        astra_transition tr;
        if (ki == ASTRA_TRANS_REPOSITION || ki == ASTRA_TRANS_REORDER) {
            astra_transition_start_offset(&tr, (astra_transition_kind)ki, FX(80), FX(-40), 0, 0, 1000u, 0u, false);
        } else {
            astra_transition_start(&tr, (astra_transition_kind)ki, 1000u, 0u, false);
        }
        for (uint32_t step = 0; step < 10u; step++) {
            uint32_t dt = k_ref_times[ki][step];
            astra_transition_sample s = astra_transition_sample_at(&tr, 1000u + dt);
            write_str(STD_OUTPUT_HANDLE, "TRANS ");
            write_i64(STD_OUTPUT_HANDLE, ki);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, dt);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, s.translate_x);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, s.translate_y);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, s.scale);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, s.opacity);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, s.origin_x);
            write_str(STD_OUTPUT_HANDLE, " "); write_i64(STD_OUTPUT_HANDLE, s.origin_y);
            write_str(STD_OUTPUT_HANDLE, "\n");
        }
    }

    /* 3. 500 ACTUAL mid-flight interruptions (reversals & retargets) across X, Y, scale, and opacity! */
    {
        astra_transition tr;
        astra_transition_start_offset(&tr, ASTRA_TRANS_ENTRANCE, FX(0), FX(0), FX(100), FX(50), 0u, 0u, false);
        uint32_t seed = 0x72A45115u;
        uint32_t t = 0u;
        int interruptions = 0;
        astra_transition_sample prev = astra_transition_sample_at(&tr, t);
        int64_t max_frame_step = FX(35);
        while (interruptions < 500) {
            uint32_t dt = 8u + (rng_next(&seed) % 9u);
            t += dt;
            astra_transition_sample cur = astra_transition_sample_at(&tr, t);
            CHECK(abs64((int64_t)cur.translate_x - (int64_t)prev.translate_x) <= max_frame_step &&
                  abs64((int64_t)cur.translate_y - (int64_t)prev.translate_y) <= max_frame_step,
                  "Random transition frame step stays bounded within single-frame distance");
            astra_fixed nx = FX((int32_t)(rng_next(&seed) % 101u));
            astra_fixed ny = FX((int32_t)(rng_next(&seed) % 61u));
            astra_fixed nsc = (astra_fixed)(55706 + (int32_t)(rng_next(&seed) % 14000u)); /* 0.85..1.06 */
            astra_fixed nop = (astra_fixed)(rng_next(&seed) % (uint32_t)(ASTRA_ONE + 1));
            if ((rng_next(&seed) & 1u) == 0u) {
                astra_transition_reverse(&tr, t);
            } else {
                astra_transition_retarget(&tr, nx, ny, nsc, nop, t);
            }
            interruptions++;
            astra_transition_sample after = astra_transition_sample_at(&tr, t);
            CHECK(after.translate_x == cur.translate_x &&
                  after.translate_y == cur.translate_y &&
                  after.scale == cur.scale &&
                  after.opacity == cur.opacity,
                  "Mid-flight interruption/reversal preserves zero discontinuity across X, Y, scale, and opacity");
            prev = after;
        }
        CHECK(interruptions == 500, "Executed all 500 actual mid-flight interruptions");
    }

    /* 4. Retarget -> double reversal -> exact non-identity painted settlement on the SAME runner & node! */
    {
        astra_tree t; astra_tree_init(&t, alloc);
        astra_node *node = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "RevNode");
        astra_transition tr;
        /* Start A(0,0,1,1) -> B(100,0,1,1), retarget at 60ms to C(40, 20, 0.9, 0.5), reverse twice, settle! */
        astra_transition_start_offset(&tr, ASTRA_TRANS_REPOSITION, FX(0), FX(0), FX(100), FX(0), 1000u, 0u, false);
        astra_transition_sample s1 = astra_transition_sample_at(&tr, 1060u);
        astra_transition_retarget(&tr, FX(40), FX(20), (astra_fixed)58982, ASTRA_ONE / 2, 1060u);
        astra_transition_reverse(&tr, 1110u); /* now heading back toward s1 */
        astra_transition_sample r1_mid = astra_transition_sample_at(&tr, 1140u);
        astra_transition_reverse(&tr, 1140u); /* second reverse: heading back toward C(40, 20, 0.9, 0.5)! */
        astra_transition_sample r2_at = astra_transition_sample_at(&tr, 1140u);
        CHECK(r2_at.translate_x == r1_mid.translate_x && r2_at.opacity == r1_mid.opacity,
              "Double reversal preserves exact continuity at second reversal instant");
        /* Apply terminal settled sample to node: must preserve non-identity endpoint C rather than clearing! */
        CHECK(!astra_transition_apply_to_node(&tr, node, 2000u), "Double-reversed runner settles inactive");
        CHECK(node->has_transition_transform &&
              node->transition_transform.dx == astra_fixed_to_q30(FX(40)) &&
              node->transition_transform.dy == astra_fixed_to_q30(FX(20)) &&
              node->transition_opacity == ASTRA_ONE / 2 &&
              s1.translate_x > 0,
              "Settled non-identity endpoint C stays applied on node after retarget + double reversal");
        astra_tree_destroy_subtree(&t, node);
        astra_tree_destroy(&t);
    }

    /* 5. Stock compiled ASTRA_TEMPLATE_LIST_VIEW instantiation, scope separation, ordinary tree ops, and scheduler idle! */
    {
        astra_tree t; astra_tree_init(&t, alloc);
        astra_palette pal = { ASTRA_DARK, { 0 } };
        astra_frame_scheduler sched; astra_frame_init(&sched, 16u);
        astra_transition_controller ctrl;
        CHECK(astra_transition_controller_init(&ctrl, &t, &sched, alloc), "Controller initializes cleanly");

        astra_node *lv = astra_tree_instantiate_template(&t, &pal, ASTRA_TEMPLATE_LIST_VIEW, "StockListView");
        CHECK(lv != NULL, "Stock ASTRA_TEMPLATE_LIST_VIEW instantiates cleanly");
        CHECK(lv->transition_decl_count == 4u, "Stock ListView reads back all 4 ItemContainerTransitions declarations");
        bool has_add = false, has_ent = false, has_reo = false, has_cnt = false, all_item_scope = true;
        for (uint32_t i = 0; i < lv->transition_decl_count; i++) {
            if (lv->transition_decls[i].scope != ASTRA_TRANS_SCOPE_ITEM_CONTAINER) all_item_scope = false;
            if (lv->transition_decls[i].kind == ASTRA_ELEM_ADD_DELETE_THEME_TRANSITION) has_add = true;
            if (lv->transition_decls[i].kind == ASTRA_ELEM_ENTRANCE_THEME_TRANSITION) has_ent = true;
            if (lv->transition_decls[i].kind == ASTRA_ELEM_REORDER_THEME_TRANSITION) has_reo = true;
            if (lv->transition_decls[i].kind == ASTRA_ELEM_CONTENT_THEME_TRANSITION) has_cnt = true;
        }
        CHECK(has_add && has_ent && has_reo && has_cnt && all_item_scope,
              "Stock ListView declarations preserve all 4 kinds and ASTRA_TRANS_SCOPE_ITEM_CONTAINER");

        /* Atomic overflow refusal on astra_node_set_transition_decls leaves existing declarations untouched! */
        astra_transition_decl nine[9];
        for (int i = 0; i < 9; i++) {
            nine[i] = (astra_transition_decl){ ASTRA_ELEM_ENTRANCE_THEME_TRANSITION, 0, 0, false, false, true, 0, ASTRA_TRANS_SCOPE_SELF };
        }
        CHECK(!astra_node_set_transition_decls(lv, nine, 9u) && lv->transition_decl_count == 4u,
              "Exceeding 8 transition declarations fails atomically without mutating existing collection");

        t.root = lv;
        /* Ordinary batch insertion via astra_tree_append_child automatically starts staggered Entrance transitions! */
        astra_transition_controller_set_context(&ctrl, 100u, NULL, ASTRA_ONE);
        astra_transition_controller_begin_batch(&ctrl);
        astra_node *it0 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "It0");
        astra_node *it1 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "It1");
        CHECK(astra_tree_append_child(&t, lv, it0) && astra_tree_append_child(&t, lv, it1),
              "Ordinary astra_tree_append_child succeeds on stock ListView");
        CHECK(astra_transition_controller_active_count(&ctrl) == 2u && it0->has_transition_transform && it1->has_transition_transform,
              "Stock ListView append automatically starts transitions without manual trigger calls");

        /* Step scheduler while animating so a frame request is armed, then verify idle cancel after settlement! */
        astra_dirty_list dl; astra_dirty_init(&dl, 200, 200);
        sched_probe sp = { 0, 0 };
        CHECK(astra_frame_step(&sched, &dl, true, 100u, probe_req, probe_cancel, &sp) && sp.requests == 1,
              "Frame scheduler requests a frame while transitions are active");

        /* Delayed-sample optimization (R1 #13): during an active stagger delay, unchanged sample does not re-dirty paint_dirty! */
        {
            astra_transition dtr;
            astra_transition_start(&dtr, ASTRA_TRANS_ENTRANCE, 100u, 1u, false); /* delay_ms = 33ms */
            CHECK(dtr.delay_ms == 33u && astra_transition_apply_to_node(&dtr, it1, 105u), "Staggered item active at 5ms");
            it1->paint_dirty = false;
            CHECK(astra_transition_apply_to_node(&dtr, it1, 120u) && !it1->paint_dirty,
                  "Unchanged delayed stagger sample does not re-invalidate paint_dirty");
        }

        /* Refused mutation starts NO transition! */
        astra_node *bad = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "Bad");
        CHECK(!astra_tree_insert_child(&t, lv, 999u, bad) && astra_transition_controller_active_count(&ctrl) == 2u,
              "Refused out-of-range insert starts no transition");
        astra_tree_destroy_subtree(&t, bad);

        /* Step through settlement: first idle step requests the final settled paint, then after painting goes idle! */
        astra_dirty_init(&dl, 200, 200);
        bool anim = astra_transition_controller_step(&ctrl, &dl, ASTRA_ONE, 1000u);
        CHECK(!anim && astra_transition_controller_active_count(&ctrl) == 0u, "Stock ListView transitions settle inactive");
        CHECK(astra_frame_step(&sched, &dl, false, 1000u, probe_req, probe_cancel, &sp),
              "Frame scheduler schedules final settled paint when animation finishes");
        uint64_t tok = astra_frame_begin_paint(&sched);
        astra_frame_on_painted(&sched, tok, 1000u);
        astra_dirty_init(&dl, 200, 200);
        int reqs_before_idle = sp.requests;
        CHECK(!astra_frame_step(&sched, &dl, false, 1016u, probe_req, probe_cancel, &sp) && sp.requests == reqs_before_idle,
              "Frame scheduler transitions cleanly to idle after final settled paint with zero extra requests");

        /* Scope separation: panel with SELF offset=80 and CHILDREN offset=20 plays distinct offsets on panel vs child! */
        astra_node *panel = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "ScopedPanel");
        astra_transition_decl d_self = { ASTRA_ELEM_ENTRANCE_THEME_TRANSITION, FX(80), 0, true, false, false, 0, ASTRA_TRANS_SCOPE_SELF };
        astra_transition_decl d_chld = { ASTRA_ELEM_ENTRANCE_THEME_TRANSITION, FX(20), 0, true, false, false, 0, ASTRA_TRANS_SCOPE_CHILDREN };
        CHECK(astra_node_add_transition_decl(panel, &d_self) && astra_node_add_transition_decl(panel, &d_chld),
              "Panel accepts both SELF and CHILDREN scoped Entrance declarations");
        astra_transition_controller_set_context(&ctrl, 2000u, NULL, ASTRA_ONE);
        CHECK(astra_transition_controller_enter_node(&ctrl, panel, 2000u) && panel->transition_transform.dx == astra_fixed_to_q30(FX(80)),
              "SELF-scoped Entrance plays panel offset +80");
        astra_node *sub = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "ScopedChild");
        CHECK(astra_tree_append_child(&t, panel, sub) && sub->transition_transform.dx == astra_fixed_to_q30(FX(20)),
              "CHILDREN-scoped Entrance plays child offset +20 (not panel's +80)");

        /* Direct destruction of attached subtree with active descendant while unrelated sibling is animating! */
        astra_node *sub2 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "SiblingAnim");
        CHECK(astra_tree_append_child(&t, panel, sub2) && astra_transition_controller_active_count(&ctrl) == 3u,
              "Unrelated sibling also animating");
        astra_tree_destroy_subtree(&t, sub); /* Destroys active descendant directly! */
        CHECK(astra_transition_controller_active_count(&ctrl) == 2u,
              "Direct astra_tree_destroy_subtree unregisters destroyed descendant runner before freeing");
        CHECK(astra_transition_controller_step(&ctrl, &dl, ASTRA_ONE, 2050u),
              "Ticking after direct subtree destruction succeeds safely while sibling continues animating");

        /* Owner-level live reduced motion settles active/delayed nodes, clears ghosts, and governs future ops! */
        CHECK(astra_transition_controller_set_reduced_motion(&ctrl, true, &dl, 2060u) &&
              astra_transition_controller_active_count(&ctrl) == 0u &&
              !sub2->has_transition_transform,
              "Controller live reduced motion settles active runners immediately");
        astra_node *sub3 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "NoAnim");
        CHECK(astra_tree_append_child(&t, panel, sub3) && astra_transition_controller_active_count(&ctrl) == 0u,
              "Future operations under controller reduced motion start settled");
        CHECK(!astra_transition_controller_set_reduced_motion(&ctrl, false, &dl, 2080u) &&
              astra_transition_controller_active_count(&ctrl) == 0u,
              "Disabling reduced motion leaves settled transitions settled");

        astra_tree_destroy_subtree(&t, panel);
        astra_transition_controller_destroy(&ctrl);
        astra_tree_destroy(&t);
    }

    /* 6. Navigation (bare -> Entrance, DrillIn incoming+outgoing, Suppress clears presentation) + PopupClose. */
    {
        astra_tree t; astra_tree_init(&t, alloc);
        astra_node *host = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "NavHost");
        astra_node *page = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "Page");
        astra_transition_decl d_bare = { ASTRA_ELEM_NAVIGATION_THEME_TRANSITION, 0, 0, false, false, false, 0, ASTRA_TRANS_SCOPE_SELF };
        astra_node_set_transition_decls(host, &d_bare, 1u);
        astra_transition in_tr, out_tr;
        CHECK(astra_transition_on_navigate_ex(host, &in_tr, &out_tr, page, false, 0u, false) &&
              in_tr.kind == ASTRA_TRANS_NAV_ENTRANCE_TO && out_tr.kind == ASTRA_TRANS_NAV_ENTRANCE_AWAY &&
              in_tr.active && out_tr.active,
              "Bare NavigationThemeTransition forward dispatches EntranceNavigationTransitionInfo To+Away");
        CHECK(astra_transition_on_navigate_ex(host, &in_tr, &out_tr, page, true, 0u, false) &&
              in_tr.kind == ASTRA_TRANS_NAV_ENTRANCE_BACK_TO && out_tr.kind == ASTRA_TRANS_NAV_ENTRANCE_BACK_AWAY &&
              in_tr.active && out_tr.active,
              "Bare NavigationThemeTransition back dispatches EntranceNavigationTransitionInfo BackTo+BackAway");

        astra_transition_decl d_drill = { ASTRA_ELEM_NAVIGATION_THEME_TRANSITION, 0, 0, false, false, false, ASTRA_ELEM_DRILL_IN_NAV_INFO, ASTRA_TRANS_SCOPE_SELF };
        astra_node_set_transition_decls(host, &d_drill, 1u);
        CHECK(astra_transition_on_navigate_ex(host, &in_tr, &out_tr, page, false, 0u, false) &&
              in_tr.kind == ASTRA_TRANS_DRILL_IN && out_tr.kind == ASTRA_TRANS_DRILL_IN_AWAY &&
              in_tr.has_opacity_spline && out_tr.has_opacity_spline,
              "DrillIn forward starts both incoming DrillIn and outgoing DrillInAway with opacity splines");
        CHECK(astra_transition_on_navigate_ex(host, &in_tr, &out_tr, page, true, 0u, false) &&
              in_tr.kind == ASTRA_TRANS_DRILL_OUT && out_tr.kind == ASTRA_TRANS_DRILL_OUT_AWAY,
              "DrillIn back starts both incoming DrillOut and outgoing DrillOutAway");

        astra_transition_apply_to_node(&in_tr, page, 50u);
        CHECK(page->has_transition_transform, "Page has active drill presentation before suppress");
        astra_transition_decl d_sup = { ASTRA_ELEM_NAVIGATION_THEME_TRANSITION, 0, 0, false, false, false, ASTRA_ELEM_SUPPRESS_NAV_INFO, ASTRA_TRANS_SCOPE_SELF };
        astra_node_set_transition_decls(host, &d_sup, 1u);
        CHECK(!astra_transition_on_navigate_ex(host, &in_tr, &out_tr, page, false, 60u, false) &&
              !page->has_transition_transform && page->transition_opacity == ASTRA_ONE,
              "SuppressNavigationTransitionInfo returns false and clears existing node presentation");

        astra_transition_decl d_pop = { ASTRA_ELEM_POPUP_THEME_TRANSITION, 0, FX(32), false, true, false, 0, ASTRA_TRANS_SCOPE_SELF };
        astra_node_set_transition_decls(host, &d_pop, 1u);
        astra_transition pop_c;
        CHECK(astra_transition_on_popup_close(host, &pop_c, 0u, false) && pop_c.kind == ASTRA_TRANS_POPUP_CLOSE &&
              pop_c.from_opacity == ASTRA_ONE && pop_c.to_opacity == 0,
              "PopupClose starts fade-out transition from 1 to 0");

        astra_tree_destroy_subtree(&t, host);
        astra_tree_destroy_subtree(&t, page);
        astra_tree_destroy(&t);
    }

    /* 7. Painted Path pixels (authored opacity + noncommuting transform + ancestor transform), hit-test,
          dirty-only == full-render, drawable BGRA exit ghost after destruction, reinsertion, tag reuse,
          17th exit exhaustion, and snapshot OOM! */
    {
        const int W = 128, H = 96;
        uint32_t *pix_full = (uint32_t *)alloc.alloc(alloc.ctx, (size_t)W * (size_t)H * sizeof(uint32_t));
        uint32_t *pix_dirty = (uint32_t *)alloc.alloc(alloc.ctx, (size_t)W * (size_t)H * sizeof(uint32_t));
        CHECK(pix_full != NULL && pix_dirty != NULL, "Allocated test surfaces");

        astra_palette pal = { ASTRA_DARK, { 0 } };
        astra_surface s_full = { pix_full, W, H, W, pal, ASTRA_ONE, NULL, NULL, NULL };
        astra_surface s_dirty = { pix_dirty, W, H, W, pal, ASTRA_ONE, NULL, NULL, NULL };
        clear_surface(&s_full, 0x00101010u);
        clear_surface(&s_dirty, 0x00101010u);

        astra_tree t; astra_tree_init(&t, alloc);
        astra_node *root = astra_tree_create_node(&t, ASTRA_ELEM_CANVAS, "Root");
        astra_node_set_size(root, FX(W), FX(H));
        astra_transform anc_tr = astra_transform_translate(FX(10), FX(10));
        astra_node_set_render_transform(root, &anc_tr, 0, 0);

        /* Path child: 20x20 square M0,0 L20,0 L20,20 L0,20 Z, fill #FFFF0000, authored opacity 0.5, scale 1.5 + tx +4! */
        astra_node *pnode = astra_tree_create_node(&t, ASTRA_ELEM_PATH, "AnimPath");
        astra_node_set_size(pnode, FX(20), FX(20));
        static const astra_path_seg k_sq[5] = {
            { ASTRA_PATH_MOVE, 0, 0, 0, 0, 0, 0, 0, false, false },
            { ASTRA_PATH_LINE, FX(20), 0, 0, 0, 0, 0, 0, false, false },
            { ASTRA_PATH_LINE, FX(20), FX(20), 0, 0, 0, 0, 0, false, false },
            { ASTRA_PATH_LINE, 0, FX(20), 0, 0, 0, 0, 0, false, false },
            { ASTRA_PATH_CLOSE, 0, 0, 0, 0, 0, 0, 0, false, false },
        };
        pnode->path_seg_start = 0u;
        pnode->path_seg_count = 5u;
        pnode->path_has_fill = true;
        pnode->path_fill_brush = ASTRA_BRUSH_COUNT;
        pnode->path_fill_argb = 0xFFFF0000u;
        pnode->opacity = ASTRA_ONE / 2;
        astra_transform auth_tr;
        astra_transform_composite(0, 0, (astra_fixed)(ASTRA_ONE + ASTRA_ONE / 2), (astra_fixed)(ASTRA_ONE + ASTRA_ONE / 2), 0, 0, 0, FX(4), 0, &auth_tr);
        astra_node_set_render_transform(pnode, &auth_tr, 0, 0);
        astra_tree_append_child(&t, root, pnode);
        t.root = root;
        astra_layout_run(&t, root, FX(W), FX(H), ASTRA_ONE);

        /* Initial render into both surfaces before transition. */
        astra_state_machine sm;
        for (size_t si = 0; si < sizeof(sm); si++) ((uint8_t *)&sm)[si] = 0u;
        sm.palette = pal;
        sm.tables.path_segs = k_sq;
        sm.tables.path_seg_count = 5u;
        astra_states_draw_path_node(&sm, pnode, &s_full, alloc, k_sq, 0u);
        astra_states_draw_path_node(&sm, pnode, &s_dirty, alloc, k_sq, 0u);
        astra_dirty_list dl; astra_dirty_init(&dl, W, H);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE); /* baseline last_dev_rect */

        /* Start Entrance transition (+30, 0) and apply at t=50ms (mid-flight!). */
        astra_transition tr;
        astra_transition_start_offset(&tr, ASTRA_TRANS_ENTRANCE, FX(30), 0, 0, 0, 0u, 0u, false);
        CHECK(astra_transition_apply_to_node(&tr, pnode, 50u), "Path transition active at 50ms");
        astra_transition_sample mid_s = astra_transition_sample_at(&tr, 50u);

        /* Hit-test at moved coordinates vs vacated coordinates! */
        astra_fixed moved_x = FX(10) + FX(4) + mid_s.translate_x + FX(10);
        astra_fixed moved_y = FX(10) + FX(10);
        CHECK(astra_input_hit_test(root, ASTRA_ONE, moved_x, moved_y, NULL, NULL) == pnode,
              "Mid-flight hit-test hits transitioning Path at moved coordinates under ancestor transform");
        CHECK(astra_input_hit_test(root, ASTRA_ONE, FX(15), FX(15), NULL, NULL) == root,
              "Mid-flight hit-test misses vacated coordinates");

        /* Dirty-only clipped repaint vs full render at mid-flight + verify faded red pixel! */
        astra_dirty_init(&dl, W, H);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        clear_surface(&s_full, 0x00101010u);
        astra_states_draw_path_node(&sm, pnode, &s_full, alloc, k_sq, 0u);
        render_dirty_scene(&s_dirty, &dl, 0x00101010u, alloc, &sm, pnode, k_sq, NULL, 50u);
        CHECK(surfaces_equal(&s_full, &s_dirty), "Mid-flight clipped dirty-only repaint equals full render");
        uint32_t mid_px = s_full.pixels[(size_t)(moved_y >> 16) * (size_t)W + (size_t)(moved_x >> 16)];
        uint32_t mid_r = (mid_px >> 16) & 0xFFu;
        CHECK(mid_r > 0x10u && mid_r < 0x80u, "Mid-flight painted pixel reflects composed authored(0.5) * transition opacity");

        /* Dirty-only clipped repaint vs full render at settlement (R1 #12)! */
        CHECK(!astra_transition_apply_to_node(&tr, pnode, 500u), "Path transition settles inactive at 500ms");
        astra_dirty_init(&dl, W, H);
        astra_dirty_collect_tree(&dl, &t, root, ASTRA_ONE);
        clear_surface(&s_full, 0x00101010u);
        astra_states_draw_path_node(&sm, pnode, &s_full, alloc, k_sq, 0u);
        render_dirty_scene(&s_dirty, &dl, 0x00101010u, alloc, &sm, pnode, k_sq, NULL, 500u);
        CHECK(surfaces_equal(&s_full, &s_dirty), "Settlement clipped dirty-only repaint equals full render");

        /* Snapshot outgoing visual from s_full, immediately destroy pnode, paint ghost, verify pixels + cleanup! */
        astra_transition_decl d_ad = { ASTRA_ELEM_ADD_DELETE_THEME_TRANSITION, 0, 0, false, false, false, 0, ASTRA_TRANS_SCOPE_CHILDREN };
        astra_node_add_transition_decl(root, &d_ad);
        /* Set pnode bounds to the rendered region [20..50, 10..40] for ghost snapshot test. */
        pnode->absolute_rect = (astra_rect){ FX(20), FX(10), FX(50), FX(40) };
        pnode->opacity = ASTRA_ONE / 2; /* Non-unit authored opacity must NOT be applied twice on cloned snapshot (R1 #5). */
        astra_transition_ghosts ghosts;
        for (size_t gi = 0; gi < sizeof(ghosts); gi++) ((uint8_t *)&ghosts)[gi] = 0u;
        CHECK(astra_transition_on_delete_snapshot(root, &ghosts, pnode, 77u, 0xFF00FF00u, &s_full, ASTRA_ONE, alloc, NULL, 0u, false),
              "Snapshot exit ghost clones BGRA pixels from rendered surface");
        CHECK(ghosts.items[0].authored_opacity == ASTRA_ONE,
              "Cloned snapshot ghost sets authored_opacity=ASTRA_ONE to avoid double opacity");
        astra_tree_destroy_subtree(&t, pnode); /* Immediate destruction! */

        clear_surface(&s_full, 0x00101010u);
        clear_surface(&s_dirty, 0x00101010u);
        astra_dirty_init(&dl, W, H);
        CHECK(astra_transition_ghosts_step(&ghosts, &dl, ASTRA_ONE, 40u) && dl.count > 0u,
              "Exit ghost steps after node destruction and emits dirty rect");
        astra_transition_ghosts_draw(&ghosts, &s_full, ASTRA_ONE, 40u);
        /* Prove astra_transition_ghosts_draw honors layer clip bounds directly (two non-merging clipped passes,
           checking that left-only clip leaves x>=35 untouched before right pass completes exact equivalence)! */
        {
            astra_layer_ctx glc;
            CHECK(astra_layer_init(&glc, &s_dirty, alloc, 0u), "Ghost clip layer ctx");
            CHECK(astra_layer_push_clip_irect(&glc, 0, 0, 35, H), "Left half clip");
            astra_transition_ghosts_draw(&ghosts, &s_dirty, ASTRA_ONE, 40u);
            astra_layer_pop_clip(&glc);
            CHECK(s_dirty.pixels[(size_t)25 * (size_t)W + 40] == 0x00101010u,
                  "Left-clipped ghost draw leaves pixels at x>=35 completely untouched");
            CHECK(astra_layer_push_clip_irect(&glc, 35, 0, W, H), "Right half clip");
            astra_transition_ghosts_draw(&ghosts, &s_dirty, ASTRA_ONE, 40u);
            astra_layer_pop_clip(&glc);
            astra_layer_destroy(&glc);
            s_dirty.layers = NULL;
        }
        CHECK(surfaces_equal(&s_full, &s_dirty), "Exit ghost split-clip dirty-only repaint equals full render without double-blending");
        bool saw_ghost_px = false;
        for (int y = 10; y < 40; y++) {
            for (int x = 20; x < 50; x++) {
                if (s_full.pixels[(size_t)y * (size_t)W + (size_t)x] != 0x00101010u) saw_ghost_px = true;
            }
        }
        CHECK(saw_ghost_px, "Destroyed outgoing visual renders recognizable faded/scaled snapshot pixels");

        /* Dirty-only clipped repaint vs full render at final ghost cleanup (R1 #12)! */
        astra_dirty_init(&dl, W, H);
        CHECK(!astra_transition_ghosts_step(&ghosts, &dl, ASTRA_ONE, 500u) && dl.count > 0u,
              "Exit ghost finishes at 500ms and emits final cleanup dirty rect");
        clear_surface(&s_full, 0x00101010u);
        astra_transition_ghosts_draw(&ghosts, &s_full, ASTRA_ONE, 500u);
        render_dirty_scene(&s_dirty, &dl, 0x00101010u, alloc, NULL, NULL, NULL, &ghosts, 500u);
        CHECK(surfaces_equal(&s_full, &s_dirty), "Final ghost cleanup clipped dirty-only repaint equals full render");

        /* Isolated exit-ghost renderer captures ONLY outgoing subtree with per-pixel alpha (zero sibling/background pixels,
           and zero-alpha pixels with nonzero RGB 0x0011FF11u are skipped cleanly). */
        {
            astra_node *iso_item = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "IsoItem");
            iso_item->absolute_rect = (astra_rect){ FX(20), FX(10), FX(50), FX(40) };
            astra_transition_ghosts iso_ghosts;
            for (size_t gi = 0; gi < sizeof(iso_ghosts); gi++) ((uint8_t *)&iso_ghosts)[gi] = 0u;
            CHECK(astra_transition_on_delete_isolated(root, &iso_ghosts, iso_item, 555u, 0xFF0000FFu,
                                                   isolated_item_renderer, NULL, ASTRA_ONE, alloc, NULL, 0u, false),
                  "Isolated exit-ghost capture succeeds");
            clear_surface(&s_full, 0x00101010u);
            astra_transition_ghosts_draw(&iso_ghosts, &s_full, ASTRA_ONE, 40u);
            /* Center pixel (35, 25) gets red core; outer pixel (21, 11) had alpha=0 (0x0011FF11u) so MUST stay 0x00101010u! */
            uint32_t center_px = s_full.pixels[(size_t)25 * (size_t)W + 35];
            uint32_t outer_px = s_full.pixels[(size_t)11 * (size_t)W + 21];
            CHECK(((center_px >> 16) & 0xFFu) > 0x40u && outer_px == 0x00101010u,
                  "Isolated ghost paints opaque core and skips zero-alpha nonzero-RGB background pixels");
            /* Over-4096px isolated exit refuses cleanly instead of falling back to a solid rectangle! */
            astra_node *huge_item = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "HugeItem");
            huge_item->absolute_rect = (astra_rect){ 0, 0, FX(5000), FX(100) };
            CHECK(!astra_transition_on_delete_isolated(root, &iso_ghosts, huge_item, 556u, 0xFF0000FFu,
                                                    isolated_item_renderer, NULL, ASTRA_ONE, alloc, NULL, 0u, false),
                  "Over-4096px isolated exit refuses cleanly without activating solid fallback ghost");
            astra_transition_ghosts_destroy(&iso_ghosts);
            astra_tree_destroy_subtree(&t, huge_item);
            astra_tree_destroy_subtree(&t, iso_item);
        }

        /* Offscreen-clipped snapshot stores exact snap rect and does not stretch across base_bounds (R1 #5). */
        astra_node *off = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "OffClip");
        off->absolute_rect = (astra_rect){ FX(-10), FX(10), FX(20), FX(30) };
        CHECK(astra_transition_on_delete_snapshot(root, &ghosts, off, 77u, 0xFF00FF00u, &s_full, ASTRA_ONE, alloc, NULL, 0u, false),
              "Partially offscreen snapshot succeeds");
        CHECK(ghosts.items[0].has_snap_rect && ghosts.items[0].snap_x0 == 0 && ghosts.items[0].snap_x1 == 20,
              "Partially offscreen snapshot records clipped device rect without stretching");
        astra_tree_destroy_subtree(&t, off);
        astra_transition_ghosts_destroy(&ghosts);

        /* Tag reuse preserves previous damage! Re-seed slot 77 at [20..50, 10..40], then move to [70..90, 50..70]. */
        astra_node *dummy = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "Dummy");
        dummy->absolute_rect = (astra_rect){ FX(20), FX(10), FX(50), FX(40) };
        CHECK(astra_transition_on_delete_snapshot(root, &ghosts, dummy, 77u, 0xFF00FF00u, NULL, ASTRA_ONE, alloc, NULL, 0u, false),
              "Seed slot 77 for tag reuse test");
        astra_dirty_init(&dl, W, H);
        CHECK(astra_transition_ghosts_step(&ghosts, &dl, ASTRA_ONE, 40u), "Step slot 77 so prev_dev_* is populated");
        dummy->absolute_rect = (astra_rect){ FX(70), FX(50), FX(90), FX(70) };
        astra_dirty_init(&dl, W, H);
        CHECK(astra_transition_on_delete_snapshot(root, &ghosts, dummy, 77u, 0xFF0000FFu, NULL, ASTRA_ONE, alloc, &dl, 50u, false),
              "Tag reuse succeeds");
        CHECK(dl.count == 1u && dl.rects[0].left == 20 && dl.rects[0].right == 50,
              "Tag reuse flushes prior location damage before overwriting slot");

        /* Snapshot OOM fails cleanly without disturbing existing slot or leaking! */
        hctx.fail_next = true;
        CHECK(!astra_transition_on_delete_snapshot(root, &ghosts, dummy, 88u, 0xFF0000FFu, &s_full, ASTRA_ONE, alloc, NULL, 50u, false),
              "Snapshot allocation failure returns false cleanly without leaking");

        /* Fill remaining 15 slots -> 17th simultaneous exit returns false cleanly while 16 survive; freeing 1 allows reuse! */
        for (uint32_t k = 1u; k < ASTRA_MAX_EXIT_GHOSTS; k++) {
            CHECK(astra_transition_on_delete(root, &ghosts, dummy, 100u + k, 0xFF224466u, 50u, false),
                  "Filling 16 ghost slots succeeds");
        }
        CHECK(!astra_transition_on_delete(root, &ghosts, dummy, 999u, 0xFF224466u, 50u, false),
              "17th simultaneous exit returns false cleanly when pool is full");
        CHECK(astra_transition_ghosts_cancel(&ghosts, 101u, &dl), "Cancelling one ghost frees its slot");
        CHECK(astra_transition_on_delete(root, &ghosts, dummy, 999u, 0xFF224466u, 50u, false),
              "Freed ghost slot is reused cleanly");

        /* Natural completion frees all ghost pixel buffers and clears active state. */
        astra_dirty_init(&dl, W, H);
        CHECK(!astra_transition_ghosts_step(&ghosts, &dl, ASTRA_ONE, 500u), "All ghosts finish cleanly at 500ms");
        astra_transition_ghosts_destroy(&ghosts);

        astra_tree_destroy_subtree(&t, dummy);
        astra_tree_destroy(&t);
        alloc.free(alloc.ctx, pix_full, (size_t)W * (size_t)H * sizeof(uint32_t));
        alloc.free(alloc.ctx, pix_dirty, (size_t)W * (size_t)H * sizeof(uint32_t));
    }

    /* 8. R1 regressions (#1 pool overflow visibility, #2 self-Transitions & Content replace, #3 destructive detach,
          #4 detach/destroy settlement, #6 monotonic node_uid & pending_dev_damage, #7 cross-tree refusal). */
    {
        astra_tree t; astra_tree_init(&t, alloc);
        astra_tree other; astra_tree_init(&other, alloc);
        astra_frame_scheduler sched; astra_frame_init(&sched, 16u);
        astra_transition_controller ctrl;
        CHECK(astra_transition_controller_init(&ctrl, &t, &sched, alloc), "R1 controller init");

        /* #7: cross-tree node refused by explicit controller calls. */
        astra_node *foreign = astra_tree_create_node(&other, ASTRA_ELEM_BORDER, "Foreign");
        astra_transition_decl d_self = { ASTRA_ELEM_ENTRANCE_THEME_TRANSITION, FX(40), 0, true, false, false, 0, ASTRA_TRANS_SCOPE_SELF };
        astra_node_add_transition_decl(foreign, &d_self);
        CHECK(!astra_transition_controller_enter_node(&ctrl, foreign, 0u) && !foreign->has_transition_transform,
              "R1 #7: cross-tree node refused on enter_node");

        /* #1: 33rd simultaneous entrance under controller stays visible (snapped to settled endpoint, never opacity 0). */
        astra_node *list_parent = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "BigList");
        astra_transition_decl d_ent_ch = { ASTRA_ELEM_ENTRANCE_THEME_TRANSITION, 0, FX(28), false, true, false, 0, ASTRA_TRANS_SCOPE_CHILDREN };
        astra_node_add_transition_decl(list_parent, &d_ent_ch);
        t.root = list_parent;
        astra_transition_controller_set_context(&ctrl, 10u, NULL, ASTRA_ONE);
        astra_node *extra = NULL;
        for (int i = 0; i < 33; i++) {
            astra_node *ch = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "Item");
            CHECK(astra_tree_append_child(&t, list_parent, ch), "Append item to 33-item list");
            if (i == 32) extra = ch;
        }
        CHECK(astra_transition_controller_active_count(&ctrl) == ASTRA_MAX_ACTIVE_TRANSITIONS,
              "R1 #1: controller caps active runners at 32");
        CHECK(extra != NULL && extra->transition_opacity == ASTRA_ONE && !extra->has_transition_transform,
              "R1 #1: 33rd simultaneous entrance snaps to visible settled endpoint instead of freezing invisible");

        /* #4: detaching an animating child settles its presentation so it never stays frozen at opacity 0. */
        astra_node *first = list_parent->children[0];
        CHECK(first->transition_opacity == 0, "First item starts at opacity 0 before detach");
        CHECK(astra_tree_remove_child(&t, list_parent, first), "Remove animating first item");
        CHECK(first->transition_opacity == ASTRA_ONE && !first->has_transition_transform,
              "R1 #4: detaching animating node settles its transition presentation");
        astra_tree_destroy_subtree(&t, first);

        /* #2: child with SELF-scoped Entrance on plain parent + astra_tree_replace_child triggering ContentThemeTransition. */
        astra_node *plain = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "PlainHost");
        astra_transition_decl d_cnt = { ASTRA_ELEM_CONTENT_THEME_TRANSITION, FX(24), 0, true, false, false, 0, ASTRA_TRANS_SCOPE_SELF };
        astra_node_add_transition_decl(plain, &d_cnt);
        astra_tree_append_child(&t, list_parent, plain);
        /* Settle the 31 remaining runners so slots are free. */
        astra_dirty_list dl; astra_dirty_init(&dl, 200, 200);
        astra_transition_controller_step(&ctrl, &dl, ASTRA_ONE, 2000u);
        astra_transition_controller_set_context(&ctrl, 2100u, NULL, ASTRA_ONE);

        astra_node *self_ch = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "SelfEnt");
        astra_node_add_transition_decl(self_ch, &d_self);
        CHECK(astra_tree_append_child(&t, plain, self_ch) && self_ch->has_transition_transform &&
              self_ch->transition_transform.dx == astra_fixed_to_q30(FX(40)),
              "R1 #2: append_child triggers child's own SELF-scoped EntranceThemeTransition");

        astra_node *rep_ch = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "ContentNew");
        CHECK(astra_tree_replace_child(&t, plain, 0u, rep_ch) == self_ch && rep_ch->has_transition_transform &&
              rep_ch->transition_transform.dx == astra_fixed_to_q30(FX(24)),
              "R1 #2: astra_tree_replace_child triggers host ContentThemeTransition on replacement");
        astra_tree_destroy_subtree(&t, self_ch);

        /* #6: monotonic node_uid across create/destroy + pending_dev_damage queued when ghost cancelled with dl==NULL. */
        astra_node *del_host = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "DelHost");
        astra_transition_decl d_ad2 = { ASTRA_ELEM_ADD_DELETE_THEME_TRANSITION, 0, 0, false, false, false, 0, ASTRA_TRANS_SCOPE_CHILDREN };
        astra_node_add_transition_decl(del_host, &d_ad2);
        astra_tree_append_child(&t, list_parent, del_host);
        astra_node *reins = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "Reins");
        reins->absolute_rect = (astra_rect){ FX(10), FX(10), FX(40), FX(30) };
        uint64_t uid1 = reins->node_uid;
        astra_node *uid_probe = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "UidProbe");
        CHECK(uid_probe->node_uid > uid1, "R1 #6: node_uid is strictly monotonic");
        astra_tree_destroy_subtree(&t, uid_probe);

        /* Ordinary detach with astra_transition_controller_set_renderer captures isolated per-pixel-alpha ghost! */
        astra_transition_controller_set_renderer(&ctrl, isolated_item_renderer, NULL);
        astra_tree_append_child(&t, del_host, reins);
        astra_tree_remove_child(&t, del_host, reins); /* creates exit ghost keyed by reins->node_uid using isolated_item_renderer */
        CHECK(ctrl.ghosts.items[0].active && ctrl.ghosts.items[0].pixels_have_alpha,
              "Ordinary detach with controller renderer captures isolated per-pixel-alpha ghost");
        astra_dirty_init(&dl, 200, 200);
        CHECK(astra_transition_controller_step(&ctrl, &dl, ASTRA_ONE, 2120u), "Ghost active after remove");
        uint32_t pend_before = t.pending_dev_damage_count;
        CHECK(astra_tree_append_child(&t, del_host, reins), "Reinsert same node cancels ghost and queues pending_dev_damage");
        CHECK(t.pending_dev_damage_count > pend_before,
              "R1 #6: ghost cancellation on reinsertion with dl==NULL queues cleanup damage into tree->pending_dev_damage");

        /* Ordinary astra_layout_run automatically triggers RepositionThemeTransition when a child moves! */
        {
            astra_node *sp_host = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "RepositionStack");
            astra_transition_decl d_rep = { ASTRA_ELEM_REPOSITION_THEME_TRANSITION, 0, 0, false, false, false, 0, ASTRA_TRANS_SCOPE_CHILDREN };
            astra_node_add_transition_decl(sp_host, &d_rep);
            astra_node *top_box = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "TopBox");
            astra_node *bot_box = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "BotBox");
            astra_node_set_size(top_box, FX(80), FX(20));
            astra_node_set_size(bot_box, FX(80), FX(20));
            astra_tree_append_child(&t, sp_host, top_box);
            astra_tree_append_child(&t, sp_host, bot_box);
            astra_tree_append_child(&t, list_parent, sp_host);
            astra_transition_controller_set_context(&ctrl, 2125u, NULL, ASTRA_ONE);
            astra_layout_run(&t, sp_host, FX(100), FX(100), ASTRA_ONE);
            CHECK(!bot_box->has_transition_transform, "Initial layout does not reposition child");
            astra_node_set_size(top_box, FX(80), FX(50)); /* pushes bot_box down by +30 DIP */
            astra_layout_run(&t, sp_host, FX(100), FX(100), ASTRA_ONE);
            CHECK(bot_box->has_transition_transform && bot_box->transition_transform.dy == astra_fixed_to_q30(FX(-30)),
                  "Completion fix: ordinary astra_layout_run automatically starts RepositionThemeTransition on moved child");
        }

        /* #4: navigate with no NavigationThemeTransition on owner settles active entrance instead of freezing it. */
        astra_node *no_nav_owner = astra_tree_create_node(&t, ASTRA_ELEM_GRID, "NoNavOwner");
        astra_tree_append_child(&t, list_parent, no_nav_owner);
        CHECK(astra_transition_controller_active_count(&ctrl) > 0u && rep_ch->has_transition_transform,
              "Active runner exists before no-nav navigate");
        CHECK(!astra_transition_controller_navigate(&ctrl, no_nav_owner, rep_ch, NULL, false, 2130u) &&
              !rep_ch->has_transition_transform && rep_ch->transition_opacity == ASTRA_ONE,
              "Completion fix: navigate without NavigationThemeTransition settles active presentation");
        CHECK(!astra_transition_controller_navigate(&ctrl, foreign, rep_ch, NULL, false, 2130u),
              "Completion fix: foreign owner rejected by explicit controller navigate");

        /* #4: controller destroy settles remaining active runners cleanly. */
        astra_node *ent_before_destroy = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "EntBeforeDestroy");
        astra_node_add_transition_decl(ent_before_destroy, &d_self);
        astra_tree_append_child(&t, plain, ent_before_destroy);
        CHECK(astra_transition_controller_active_count(&ctrl) > 0u, "Active runner exists before controller destroy");
        astra_transition_controller_destroy(&ctrl);
        CHECK(!ent_before_destroy->has_transition_transform && ent_before_destroy->transition_opacity == ASTRA_ONE,
              "R1 #4: astra_transition_controller_destroy settles active presentation");

        /* #3: destructive ASTRA_TREE_OBS_DETACH destroying parent of replacement (and stopping subsequent observers) is safe. */
        astra_node *obs_parent = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "ObsParent");
        astra_node *obs_old = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "ObsOld");
        astra_node *obs_new = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "ObsNew");
        astra_tree_append_child(&t, list_parent, obs_parent);
        astra_tree_append_child(&t, obs_parent, obs_old);
        destructive_obs_ctx dctx = { &t, obs_parent, 0, 0 };
        astra_tree_add_observer(&t, destructive_obs_cb, &dctx);
        CHECK(astra_tree_replace_child(&t, obs_parent, 0u, obs_new) == obs_old,
              "Replace succeeds when detach destroys containing parent");
        CHECK(dctx.detach_calls == 1 && dctx.replace_calls == 0,
              "Completion fix: recursive mark_subtree_destroying clears replacing_new when parent is destroyed");
        astra_tree_remove_observer(&t, destructive_obs_cb, &dctx);
        astra_tree_destroy_subtree(&t, obs_old);

        /* Second observer does not run if first observer destroyed notified node! */
        astra_node *obs_p2 = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "ObsP2");
        astra_node *obs_c2 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "ObsC2");
        astra_tree_append_child(&t, list_parent, obs_p2);
        astra_tree_append_child(&t, obs_p2, obs_c2);
        destructive_obs_ctx d1 = { &t, obs_c2, 0, 0 };
        destructive_obs_ctx d2 = { &t, NULL, 0, 0 };
        astra_tree_add_observer(&t, destructive_obs_cb, &d1);
        astra_tree_add_observer(&t, destructive_obs_cb, &d2);
        CHECK(astra_tree_remove_child(&t, obs_p2, obs_c2), "Remove child with two observers");
        CHECK(d1.detach_calls == 1 && d2.detach_calls == 0,
              "Completion fix: notify_tree_observers stops after an earlier observer destroys the notified node");
        astra_tree_remove_observer(&t, destructive_obs_cb, &d1);
        astra_tree_remove_observer(&t, destructive_obs_cb, &d2);

        /* Destructive ASTRA_TREE_OBS_REPOSITION observer destroying the CONTAINING StackPanel during astra_layout_run is safe! */
        astra_node *rp_host = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "RepKillHost");
        astra_node *rp_top = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "RepKillTop");
        astra_node *rp_bot = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "RepKillBot");
        astra_node_set_size(rp_top, FX(40), FX(10));
        astra_node_set_size(rp_bot, FX(40), FX(10));
        astra_tree_append_child(&t, rp_host, rp_top);
        astra_tree_append_child(&t, rp_host, rp_bot);
        astra_tree_append_child(&t, list_parent, rp_host);
        astra_layout_run(&t, rp_host, FX(100), FX(100), ASTRA_ONE);
        destructive_obs_ctx rkill = { &t, rp_host, 0, 0 };
        astra_tree_add_observer(&t, destructive_obs_cb, &rkill);
        astra_node_set_size(rp_top, FX(40), FX(30));
        astra_layout_run(&t, rp_host, FX(100), FX(100), ASTRA_ONE);
        CHECK(rkill.detach_calls == 1 && !t.has_pending_repositions,
              "Post-layout reposition flush safely survives observer destroying containing StackPanel");
        astra_tree_remove_observer(&t, destructive_obs_cb, &rkill);

        /* Unbounded reposition count (>64 moved rows) + nested observer destroying outer notified node! */
        {
            astra_node *big_sp = astra_tree_create_node(&t, ASTRA_ELEM_STACK_PANEL, "BigRepStack");
            astra_transition_decl d_rep2 = { ASTRA_ELEM_REPOSITION_THEME_TRANSITION, 0, 0, false, false, false, 0, ASTRA_TRANS_SCOPE_CHILDREN };
            astra_node_add_transition_decl(big_sp, &d_rep2);
            astra_node *row0 = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "Row0");
            astra_node_set_size(row0, FX(40), FX(10));
            astra_tree_append_child(&t, big_sp, row0);
            astra_node *row65 = NULL;
            for (int r = 1; r <= 66; r++) {
                astra_node *rn = astra_tree_create_node(&t, ASTRA_ELEM_BORDER, "RowN");
                astra_node_set_size(rn, FX(40), FX(10));
                astra_tree_append_child(&t, big_sp, rn);
                if (r == 66) row65 = rn;
            }
            astra_tree_append_child(&t, list_parent, big_sp);
            astra_layout_run(&t, big_sp, FX(100), FX(1000), ASTRA_ONE);
            /* Count all 66 moved rows without hitting any 64-entry queue cap! */
            destructive_obs_ctx cnt_ctx = { &t, NULL, 0, 0 };
            astra_tree_add_observer(&t, destructive_obs_cb, &cnt_ctx);
            astra_node_set_size(row0, FX(40), FX(25));
            astra_layout_run(&t, big_sp, FX(100), FX(1000), ASTRA_ONE);
            CHECK(cnt_ctx.detach_calls == 66 && row65 != NULL && row65->absolute_rect.top == FX(675),
                  "Post-layout reposition delivers all 66 moved rows with zero 64-entry cap");
            astra_tree_remove_observer(&t, destructive_obs_cb, &cnt_ctx);
        }

        /* Whole-tree astra_tree_destroy inside an ASTRA_TREE_OBS_REPOSITION observer invalidates outer slot safely,
           and astra_tree_destroy_subtree inside an ASTRA_TREE_OBS_DESTROY observer never frees root before later observers! */
        {
            astra_tree wt; astra_tree_init(&wt, alloc);
            astra_node *wsp = astra_tree_create_node(&wt, ASTRA_ELEM_STACK_PANEL, "Wsp");
            astra_node *wa = astra_tree_create_node(&wt, ASTRA_ELEM_BORDER, "Wa");
            astra_node *wb = astra_tree_create_node(&wt, ASTRA_ELEM_BORDER, "Wb");
            astra_node_set_size(wa, FX(20), FX(10));
            astra_node_set_size(wb, FX(20), FX(10));
            astra_tree_append_child(&wt, wsp, wa);
            astra_tree_append_child(&wt, wsp, wb);
            wt.root = wsp;
            astra_layout_run(&wt, wsp, FX(80), FX(80), ASTRA_ONE);
            /* First observer literally calls astra_tree_destroy(&wt) during reposition AND tries both
               re-entrant astra_tree_destroy(tree) and astra_tree_destroy_subtree(tree, node) during destroy;
               second observer reads node->name on the still-live root and NEVER gets stale reposition! */
            whole_tree_obs_ctx w1 = { &wt, true, true, true, 0, NULL, 0, 0, false };
            whole_tree_obs_ctx w2 = { &wt, false, false, false, 0, NULL, 0, 0, false };
            astra_tree_add_observer(&wt, whole_tree_obs_cb, &w1);
            astra_tree_add_observer(&wt, whole_tree_obs_cb, &w2);
            astra_node_set_size(wa, FX(20), FX(25));
            astra_layout_run(&wt, wsp, FX(80), FX(80), ASTRA_ONE);
            CHECK(w1.repo_calls == 1 && w2.repo_calls == 0 && w1.destroy_calls == 1 &&
                  w2.destroy_calls == 1 && w2.saw_valid_root_name && wt.root == NULL,
                  "Whole-tree astra_tree_destroy during reposition and re-entrant destroy keep single ownership and protect later observers");
            astra_tree_destroy(&wt);

            /* Deterministic pre-init dirty-stack regression: astra_tree_init must clear destroying=true! */
            astra_tree dt;
            dt.destroying = true;
            astra_tree_init(&dt, alloc);
            astra_node *dr = astra_tree_create_node(&dt, ASTRA_ELEM_BORDER, "Winit");
            dt.root = dr;
            whole_tree_obs_ctx d1 = { &dt, false, false, false, 0, NULL, 0, 0, false };
            astra_tree_add_observer(&dt, whole_tree_obs_cb, &d1);
            astra_tree_destroy(&dt);
            CHECK(d1.destroy_calls == 1 && d1.saw_valid_root_name && dt.root == NULL,
                  "astra_tree_init clears destroying flag so ordinary astra_tree_destroy releases root exactly once");

            /* Max-depth (ASTRA_TREE_MAX_NOTIFY_DEPTH) whole-tree destroy with re-entrant destroy observer! */
            astra_tree mt; astra_tree_init(&mt, alloc);
            astra_node *mr = astra_tree_create_node(&mt, ASTRA_ELEM_BORDER, "Wmax");
            mt.root = mr;
            whole_tree_obs_ctx m1 = { &mt, false, true, true, ASTRA_TREE_MAX_NOTIFY_DEPTH, mr, 0, 0, false };
            whole_tree_obs_ctx m2 = { &mt, false, false, false, 0, NULL, 0, 0, false };
            astra_tree_add_observer(&mt, whole_tree_obs_cb, &m1);
            astra_tree_add_observer(&mt, whole_tree_obs_cb, &m2);
            astra_node_set_enabled(mr, false);
            CHECK(m1.destroy_calls == 1 && m2.destroy_calls == 1 && m2.saw_valid_root_name && mt.root == NULL,
                  "Max-depth whole-tree destroy protects root lifetime across re-entrant destroy and later observers");
            astra_tree_destroy(&mt);
        }

        astra_tree_destroy_subtree(&other, foreign);
        astra_tree_destroy(&other);
        astra_tree_destroy(&t);
    }

    CHECK(hctx.used == 0u, "all theme transition tests freed 100% of allocated memory");
    if (g_failures > 0) {
        write_str(STD_ERROR_HANDLE, "test_transition: FAILED\n");
        return 1;
    }
    write_str(STD_OUTPUT_HANDLE, "test_transition: ALL PASSED\n");
    return 0;
}
