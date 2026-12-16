/* D07 T01 s1: multi-window lifecycle, callback-reentrant close, isolated draw failure,
   owned non-activating pop-ups, multi-monitor mixed-DPI placement, named errors, frame controls, and icons. */
#include <astra-os/base.h>
#include <astra-os/window.h>
#include <astra-os/win_host.h>
#include "../../src/window_state.h"
#include "../../ui/popup.h"
#include <windows.h>

static void write_str(const char *s) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD n = 0;
    while (s[n]) n++;
    DWORD written = 0;
    WriteFile(out, s, n, &written, NULL);
}

#define CHECK(cond, msg) do { if (!(cond)) { write_str("FAIL: " msg "\n"); return 1; } } while (0)

static bool str_eq(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) { if (*a != *b) return false; a++; b++; }
    return *a == *b;
}

/* ---------- 1. Portable multi-monitor mixed-DPI placement oracle (ui/popup.c) ---------- */

static int test_popup_placement_oracle(void) {
    /* Left monitor: negative origin [-1920, 0) x [0, 1040) (40 px bottom taskbar) at 150% (144 DPI).
       Right monitor: [0, 1920) x [40, 1080) (40 px top taskbar) at 100% (96 DPI).
       Third monitor above right: [0, 2560) x [-1440, 0) at 200% (192 DPI). */
    astra_popup_monitor mons[3] = {
        { .work_area = { -1920, 0, 0, 1040 }, .dpi = 144 },
        { .work_area = { 0, 40, 1920, 1080 }, .dpi = 96 },
        { .work_area = { 0, -1440, 2560, 0 }, .dpi = 192 },
    };
    astra_popup_rect out = {0};
    int32_t dpi = 0;

    /* Scale helper rounding: 101 DIPs at 144 DPI = (101*144+48)/96 = 152 px; 100 DIPs at 144 DPI = 150 px. */
    CHECK(astra_popup_scale_dip(100, 144) == 150, "scale 100 DIP @ 150% == 150");
    CHECK(astra_popup_scale_dip(101, 144) == 152, "scale 101 DIP @ 150% == 152 (round-to-nearest)");
    CHECK(astra_popup_scale_dip(100, 192) == 200, "scale 100 DIP @ 200% == 200");

    /* Left monitor (150%, negative X): bottom-right edge flips ABOVE and clamps right edge to 0. */
    CHECK(astra_popup_place((astra_popup_rect){ -120, 960, -20, 1000 }, 200, 100, ASTRA_POPUP_BELOW, mons, 3, &out, &dpi),
          "left monitor bottom-right placement");
    CHECK(dpi == 144, "left monitor selects 144 DPI");
    /* 200*1.5 = 300 wide, 100*1.5 = 150 tall; below 1000 overflows 1040 -> flips above to 960-150=810; X clamped to -300..0. */
    CHECK(out.left == -300 && out.top == 810 && out.right == 0 && out.bottom == 960,
          "left monitor bottom-right exact rect [-300,810,0,960)");

    /* Left monitor top-left edge with ASTRA_POPUP_ABOVE flips BELOW. */
    CHECK(astra_popup_place((astra_popup_rect){ -1920, 10, -1800, 40 }, 100, 80, ASTRA_POPUP_ABOVE, mons, 3, &out, &dpi),
          "left monitor top-left placement");
    CHECK(dpi == 144 && out.left == -1920 && out.top == 40 && out.right == -1770 && out.bottom == 160,
          "left monitor top-left flips below to [-1920,40,-1770,160)");

    /* Right monitor (100%, top taskbar y=40): ASTRA_POPUP_ABOVE near top taskbar flips BELOW. */
    CHECK(astra_popup_place((astra_popup_rect){ 50, 50, 150, 80 }, 120, 60, ASTRA_POPUP_ABOVE, mons, 3, &out, &dpi),
          "right monitor top taskbar flip");
    CHECK(dpi == 96 && out.left == 50 && out.top == 80 && out.right == 170 && out.bottom == 140,
          "right monitor top taskbar flips below to [50,80,170,140)");

    /* Right monitor right edge with ASTRA_POPUP_RIGHT flips LEFT. */
    CHECK(astra_popup_place((astra_popup_rect){ 1850, 200, 1910, 240 }, 200, 100, ASTRA_POPUP_RIGHT, mons, 3, &out, &dpi),
          "right monitor right edge flip left");
    CHECK(dpi == 96 && out.left == 1650 && out.top == 200 && out.right == 1850 && out.bottom == 300,
          "right monitor right edge flips left to [1650,200,1850,300)");

    /* Left edge of right monitor with ASTRA_POPUP_LEFT flips RIGHT inside right monitor (never bleeds into left monitor). */
    CHECK(astra_popup_place((astra_popup_rect){ 10, 200, 80, 240 }, 200, 100, ASTRA_POPUP_LEFT, mons, 3, &out, &dpi),
          "right monitor left seam flips right");
    CHECK(dpi == 96 && out.left == 80 && out.top == 200 && out.right == 280 && out.bottom == 300,
          "right monitor left seam exact rect [80,200,280,300)");

    /* Straddling seam where center and largest overlap DISAGREE:
       monitor 0 is [-1920, 0) x [0, 1040) (144 DPI), monitor 1 is [0, 1920) x [40, 1080) (96 DPI).
       Anchor [-10, 0, 20, 40]: center is (+5, 20) which is above monitor 1's work_area top=40,
       while overlap with monitor 0 is 10x40=400 vs monitor 1 is 0 -> selects monitor 0 (144 DPI). */
    CHECK(astra_popup_place((astra_popup_rect){ -10, 0, 20, 40 }, 100, 50, ASTRA_POPUP_BELOW, mons, 3, &out, &dpi),
          "center-vs-overlap disagreement selects largest overlap monitor 0");
    CHECK(dpi == 144 && out.left == -150 && out.top == 40 && out.right == 0 && out.bottom == 115,
          "overlap winner monitor 0 exact rect [-150,40,0,115)");

    /* Straddling seam [-40, 120) x [200, 240): overlap with monitor 1 (120*40=4800) > monitor 0 (40*40=1600) -> monitor 1 (96 DPI). */
    CHECK(astra_popup_place((astra_popup_rect){ -40, 200, 120, 240 }, 100, 50, ASTRA_POPUP_BELOW, mons, 3, &out, &dpi),
          "straddling seam selects monitor with largest overlap");
    CHECK(dpi == 96 && out.left == 0 && out.top == 240 && out.right == 100 && out.bottom == 290,
          "straddling seam clamped wholly inside right monitor [0,240,100,290)");

    /* Off-screen anchor far left (-3000, 500) picks nearest monitor 0 (144 DPI) and clamps wholly inside it. */
    CHECK(astra_popup_place((astra_popup_rect){ -3000, 500, -2950, 520 }, 100, 100, ASTRA_POPUP_AT_POINT, mons, 3, &out, &dpi),
          "off-screen anchor selects nearest monitor");
    CHECK(dpi == 144 && out.left == -1920 && out.top == 500 && out.right == -1770 && out.bottom == 650,
          "off-screen anchor clamped inside left monitor");

    /* Oversized pop-up (3000x2000 DIPs on 200% monitor 2) clamps wholly to monitor 2 work area [0,-1440,2560,0). */
    CHECK(astra_popup_place((astra_popup_rect){ 100, -500, 200, -450 }, 3000, 2000, ASTRA_POPUP_BELOW, mons, 3, &out, &dpi),
          "oversized popup clamps to work area");
    CHECK(dpi == 192 && out.left == 0 && out.top == -1440 && out.right == 2560 && out.bottom == 0,
          "oversized popup exact clamped rect [0,-1440,2560,0)");

    /* Reopened-twice class regression: 1-pixel anchor inside a right-docked taskbar on left monitor [-1920,-40)
       with adjacent right monitor work area starting at x=0 -> nearest work area is right monitor (96 DPI). */
    astra_popup_monitor seam_mons[2] = {
        { .work_area = { -1920, 0, -40, 1080 }, .dpi = 144 },
        { .work_area = { 0, 0, 1920, 1080 }, .dpi = 96 },
    };
    CHECK(astra_popup_select_monitor((astra_popup_rect){ -1, 500, 0, 501 }, seam_mons, 2) == 1,
          "1-px anchor in right-docked taskbar selects nearest work area on adjacent right monitor");
    CHECK(astra_popup_place((astra_popup_rect){ -1, 500, 0, 501 }, 100, 60, ASTRA_POPUP_BELOW, seam_mons, 2, &out, &dpi),
          "taskbar seam placement succeeds on adjacent right monitor");
    CHECK(dpi == 96 && out.left == 0 && out.top == 501 && out.right == 100 && out.bottom == 561,
          "taskbar seam exact rect [0,501,100,561) at 96 DPI");

    /* Invalid arguments refused. */
    CHECK(!astra_popup_place((astra_popup_rect){0, 0, 10, 10}, 0, 10, ASTRA_POPUP_BELOW, mons, 3, &out, &dpi),
          "zero width refused");
    CHECK(!astra_popup_place((astra_popup_rect){0, 0, 10, 10}, 10, 10, ASTRA_POPUP_BELOW, NULL, 3, &out, &dpi),
          "null monitors refused");
    return 0;
}

/* ---------- 1b. Native monitor collection & selection regressions (src/popup.c) ---------- */

typedef struct fake_desktop {
    RECT work[48];
    int32_t count;
    int32_t fail_info_at;
    bool fail_enum;
    int32_t enum_calls;
} fake_desktop;

static BOOL fake_enum_monitors(void *user, MONITORENUMPROC proc, LPARAM data) {
    fake_desktop *d = (fake_desktop *)user;
    d->enum_calls++;
    if (d->fail_enum) return FALSE;
    for (int32_t i = 0; i < d->count; i++) {
        HMONITOR hm = (HMONITOR)(uintptr_t)(0x1000u + (uintptr_t)i);
        RECT r = d->work[i];
        if (!proc(hm, NULL, &r, data)) return FALSE;
    }
    return TRUE;
}

static BOOL fake_get_monitor_info(void *user, HMONITOR mon, LPMONITORINFO info) {
    fake_desktop *d = (fake_desktop *)user;
    uintptr_t raw = (uintptr_t)mon;
    if (raw < 0x1000u) return FALSE;
    int32_t idx = (int32_t)(raw - 0x1000u);
    if (idx < 0 || idx >= d->count) return FALSE;
    if (d->fail_info_at == idx) return FALSE;
    info->rcMonitor = d->work[idx];
    info->rcWork = d->work[idx];
    info->dwFlags = (idx == 0) ? MONITORINFOF_PRIMARY : 0u;
    return TRUE;
}

static int test_native_monitor_collection(void) {
    /* 1) Right-docked taskbar 1-px seam through src/popup.c native collector. */
    fake_desktop seam = {
        .work = { { -1920, 0, -40, 1080 }, { 0, 0, 1920, 1080 } },
        .count = 2,
        .fail_info_at = -1,
        .fail_enum = false,
        .enum_calls = 0,
    };
    astra_win_popup_monitor_ops seam_ops = {
        .enum_monitors = fake_enum_monitors,
        .get_monitor_info = fake_get_monitor_info,
        .user = &seam,
    };
    HMONITOR chosen = NULL;
    RECT work = {0};
    CHECK(astra_win_popup_select_native_monitor(&seam_ops, -1, 500, 0, 501, &chosen, &work),
          "native collector succeeds on 1-px right-docked taskbar seam");
    CHECK(seam.enum_calls == 1, "native collector invokes EnumDisplayMonitors");
    CHECK(chosen == (HMONITOR)(uintptr_t)0x1001u,
          "native collector selects adjacent right monitor on 1-px taskbar seam");
    CHECK(work.left == 0 && work.top == 0 && work.right == 1920 && work.bottom == 1080,
          "native collector returns right monitor work area [0,0,1920,1080)");

    /* 2) 40-monitor display wall (> 32 monitors) selects monitor 37 without truncation. */
    fake_desktop wall = { .count = 40, .fail_info_at = -1, .fail_enum = false, .enum_calls = 0 };
    for (int32_t i = 0; i < 40; i++) {
        wall.work[i] = (RECT){ i * 1000, 0, (i + 1) * 1000, 1000 };
    }
    astra_win_popup_monitor_ops wall_ops = {
        .enum_monitors = fake_enum_monitors,
        .get_monitor_info = fake_get_monitor_info,
        .user = &wall,
    };
    chosen = NULL;
    work = (RECT){0};
    CHECK(astra_win_popup_select_native_monitor(&wall_ops, 37100, 200, 37200, 250, &chosen, &work),
          "native collector succeeds on 40-monitor display wall");
    CHECK(chosen == (HMONITOR)(uintptr_t)(0x1000u + 37u),
          "native collector selects 38th monitor (index 37) past 32-monitor threshold");
    CHECK(work.left == 37000 && work.top == 0 && work.right == 38000 && work.bottom == 1000,
          "native collector returns 38th monitor exact work area");

    /* 3) Failed GetMonitorInfoW on any monitor fails explicitly instead of selecting from a partial prefix. */
    fake_desktop fail_info = seam;
    fail_info.fail_info_at = 1;
    astra_win_popup_monitor_ops fail_info_ops = {
        .enum_monitors = fake_enum_monitors,
        .get_monitor_info = fake_get_monitor_info,
        .user = &fail_info,
    };
    CHECK(!astra_win_popup_select_native_monitor(&fail_info_ops, -1, 500, 0, 501, &chosen, &work),
          "native collector refuses partial list when GetMonitorInfoW fails");

    /* 4) Failed EnumDisplayMonitors fails explicitly instead of falling back to a single-monitor probe. */
    fake_desktop fail_enum = seam;
    fail_enum.fail_enum = true;
    astra_win_popup_monitor_ops fail_enum_ops = {
        .enum_monitors = fake_enum_monitors,
        .get_monitor_info = fake_get_monitor_info,
        .user = &fail_enum,
    };
    CHECK(!astra_win_popup_select_native_monitor(&fail_enum_ops, -1, 500, 0, 501, &chosen, &work),
          "native collector refuses failed EnumDisplayMonitors");

    return 0;
}

typedef struct fake_move_desktop {
    fake_desktop base;
    UINT dpi[2];
    RECT cur_rect;
    int fail_set_pos_call;
    int set_pos_calls;
} fake_move_desktop;

static int fake_best_monitor_index(const fake_move_desktop *d, RECT r) {
    int best = 0;
    int64_t best_area = -1;
    for (int i = 0; i < d->base.count; i++) {
        int32_t l = r.left > d->base.work[i].left ? r.left : d->base.work[i].left;
        int32_t t = r.top > d->base.work[i].top ? r.top : d->base.work[i].top;
        int32_t ri = r.right < d->base.work[i].right ? r.right : d->base.work[i].right;
        int32_t b = r.bottom < d->base.work[i].bottom ? r.bottom : d->base.work[i].bottom;
        int64_t area = (ri > l && b > t) ? (int64_t)(ri - l) * (int64_t)(b - t) : 0;
        if (area > best_area) {
            best_area = area;
            best = i;
        }
    }
    return best;
}

static BOOL fake_get_window_rect(void *user, HWND hwnd, LPRECT rect) {
    (void)hwnd;
    fake_move_desktop *d = (fake_move_desktop *)user;
    *rect = d->cur_rect;
    return TRUE;
}

static HMONITOR fake_monitor_from_window(void *user, HWND hwnd, DWORD flags) {
    (void)hwnd;
    (void)flags;
    fake_move_desktop *d = (fake_move_desktop *)user;
    return (HMONITOR)(uintptr_t)(0x1000u + (uintptr_t)fake_best_monitor_index(d, d->cur_rect));
}

static UINT fake_get_dpi_for_window(void *user, HWND hwnd) {
    (void)hwnd;
    fake_move_desktop *d = (fake_move_desktop *)user;
    return d->dpi[fake_best_monitor_index(d, d->cur_rect)];
}

static BOOL fake_set_window_pos(void *user, HWND hwnd, HWND insert_after, int x, int y, int cx, int cy, UINT flags) {
    (void)hwnd;
    (void)insert_after;
    fake_move_desktop *d = (fake_move_desktop *)user;
    d->set_pos_calls++;
    if (d->fail_set_pos_call > 0 && d->set_pos_calls == d->fail_set_pos_call) return FALSE;
    int w = (flags & SWP_NOSIZE) ? (d->cur_rect.right - d->cur_rect.left) : cx;
    int h = (flags & SWP_NOSIZE) ? (d->cur_rect.bottom - d->cur_rect.top) : cy;
    int nx = (flags & SWP_NOMOVE) ? d->cur_rect.left : x;
    int ny = (flags & SWP_NOMOVE) ? d->cur_rect.top : y;
    d->cur_rect = (RECT){ nx, ny, nx + w, ny + h };
    return TRUE;
}

static int test_native_cross_monitor_dpi_move(void) {
    /* 3,000-px wide pop-up on Monitor 1 ([0,0,3840,2160) @ 192 DPI) moves to Monitor 0 ([-1280,0,0,1080) @ 96 DPI)
       requesting 200x100 DIPs. If the probe kept SWP_NOSIZE, 1,720 px would still overlap Monitor 1 and
       fake_get_dpi_for_window would return 192 DPI (scaling 200 DIPs to 400 px instead of 200 px). */
    fake_move_desktop desk = {
        .base = {
            .work = { { -1280, 0, 0, 1080 }, { 0, 0, 3840, 2160 } },
            .count = 2,
            .fail_info_at = -1,
            .fail_enum = false,
            .enum_calls = 0,
        },
        .dpi = { 96u, 192u },
        .cur_rect = { 0, 100, 3000, 300 },
        .fail_set_pos_call = 0,
        .set_pos_calls = 0,
    };
    astra_win_popup_place_ops ops = {
        .monitor = { .enum_monitors = fake_enum_monitors, .get_monitor_info = fake_get_monitor_info, .user = &desk.base },
        .get_window_rect = fake_get_window_rect,
        .monitor_from_window = fake_monitor_from_window,
        .get_dpi_for_window = fake_get_dpi_for_window,
        .set_window_pos = fake_set_window_pos,
        .user = &desk,
    };
    astra_popup_bounds bounds = {0};
    bool needs_repaint = false;
    CHECK(astra_win_popup_place_with_ops(&ops, (HWND)(uintptr_t)1u, NULL, -1200, 400, -1100, 450,
                                      200, 100, ASTRA_POPUP_EDGE_BELOW, false, &bounds, &needs_repaint),
          "cross-monitor wide-popup move succeeds");
    CHECK(bounds.left == -1200 && bounds.top == 450 && bounds.right == -1000 && bounds.bottom == 550,
          "cross-monitor move scales 200x100 DIPs at destination 96 DPI (200x100 px), not source 192 DPI");
    CHECK(needs_repaint, "cross-monitor DPI change marks repaint needed");

    /* Rollback check 1: invalid placement after DPI probe restores exact original position AND 3000x200 size. */
    desk.cur_rect = (RECT){ 0, 100, 3000, 300 };
    desk.set_pos_calls = 0;
    CHECK(!astra_win_popup_place_with_ops(&ops, (HWND)(uintptr_t)1u, NULL, -1200, 400, -1100, 450,
                                       0, 100, ASTRA_POPUP_EDGE_BELOW, false, &bounds, &needs_repaint),
          "invalid width fails after DPI probe");
    CHECK(desk.cur_rect.left == 0 && desk.cur_rect.top == 100 &&
          desk.cur_rect.right == 3000 && desk.cur_rect.bottom == 300,
          "failed placement rolls back exact original rect [0,100,3000,300)");

    /* Rollback check 2: failed final SetWindowPos restores exact original position AND 3000x200 size. */
    desk.cur_rect = (RECT){ 0, 100, 3000, 300 };
    desk.set_pos_calls = 0;
    desk.fail_set_pos_call = 2; /* 1 = 1x1 probe, 2 = final placement fails, 3 = rollback */
    CHECK(!astra_win_popup_place_with_ops(&ops, (HWND)(uintptr_t)1u, NULL, -1200, 400, -1100, 450,
                                       200, 100, ASTRA_POPUP_EDGE_BELOW, false, &bounds, &needs_repaint),
          "failed final SetWindowPos returns false");
    CHECK(desk.cur_rect.left == 0 && desk.cur_rect.top == 100 &&
          desk.cur_rect.right == 3000 && desk.cur_rect.bottom == 300,
          "failed final SetWindowPos rolls back exact original rect [0,100,3000,300)");
    return 0;
}

/* ---------- 2. Multi-window, 100 simultaneous, self-close, failure isolation, named errors ---------- */

static void simple_paint(astra_window *w, astra_canvas *c) {
    if (w->user) (*(int *)w->user)++;
    if (c->pixels && c->width > 0 && c->height > 0) {
        c->pixels[0] = 0x00112233u;
    }
}

typedef struct self_close_ctx {
    int paints;
    int events;
    bool close_in_paint;
    bool close_in_event;
    bool nested_loop_rejected;
    astra_window *sibling;
} self_close_ctx;

static void self_close_paint(astra_window *w, astra_canvas *c) {
    self_close_ctx *ctx = (self_close_ctx *)w->user;
    ctx->paints++;
    if (c->pixels && c->width > 0 && c->height > 0) c->pixels[0] = 0x00445566u;
    if (ctx->close_in_paint) {
        ctx->nested_loop_rejected = !astra_window_run_loop();
        astra_window_close(w);
    }
}

static bool self_close_event(astra_window *w, const astra_event *ev) {
    self_close_ctx *ctx = (self_close_ctx *)w->user;
    ctx->events++;
    if (ctx->close_in_event && ev->kind == ASTRA_POINTER_DOWN) {
        astra_window_close(w);
        return true;
    }
    return false;
}

typedef struct sib_ctx {
    int paints;
    int close_after;
} sib_ctx;

static void sibling_paint(astra_window *w, astra_canvas *c) {
    sib_ctx *ctx = (sib_ctx *)w->user;
    ctx->paints++;
    if (c->pixels && c->width > 0 && c->height > 0) c->pixels[0] = 0x00778899u;
    if (ctx->paints >= ctx->close_after) {
        astra_window_close(w);
    } else {
        astra_window_invalidate(w, 0, 0, c->width, c->height);
    }
}

static int test_multi_window_and_errors(void) {
    /* Empty run loop returns false. */
    CHECK(astra_window_open_count() == 0, "starts with 0 open windows");
    CHECK(!astra_window_run_loop(), "astra_window_run_loop returns false when 0 windows open");

    /* Distinct named errors. */
    CHECK(astra_window_last_error(NULL) == ASTRA_WINDOW_ERR_NULL_WINDOW, "NULL window error code");
    CHECK(str_eq(astra_window_error_name(ASTRA_WINDOW_ERR_NULL_WINDOW), "null_window"), "null_window name");

    astra_window bad_size = { .title = L"BadSize", .width = 0, .height = 50, .paint = simple_paint };
    CHECK(!astra_window_open(&bad_size, false), "zero width open refused");
    CHECK(astra_window_last_error(&bad_size) == ASTRA_WINDOW_ERR_INVALID_SIZE, "invalid_size error code");
    CHECK(str_eq(astra_window_error_name(bad_size.last_error), "invalid_size"), "invalid_size name");

    astra_window no_paint = { .title = L"NoPaint", .width = 80, .height = 60, .paint = NULL };
    CHECK(!astra_window_open(&no_paint, false), "missing paint open refused");
    CHECK(astra_window_last_error(&no_paint) == ASTRA_WINDOW_ERR_MISSING_PAINT, "missing_paint error code");
    CHECK(str_eq(astra_window_error_name(no_paint.last_error), "missing_paint"), "missing_paint name");

    CHECK(!astra_window_close(&no_paint), "closing unopened window refused");
    CHECK(astra_window_last_error(&no_paint) == ASTRA_WINDOW_ERR_NOT_OPEN, "not_open error code");

    /* 100 simultaneous windows on one thread. */
    static astra_window w100[100];
    static int paints100[100];
    for (int i = 0; i < 100; i++) {
        paints100[i] = 0;
        w100[i] = (astra_window){ .title = L"W100", .width = 48, .height = 48, .user = &paints100[i], .paint = simple_paint };
        CHECK(astra_window_open(&w100[i], false), "open window in 100-window batch");
    }
    CHECK(astra_window_open_count() == 100, "100 windows open simultaneously");

    /* Already-open refusal on w100[0]. */
    CHECK(!astra_window_open(&w100[0], false), "already-open window refused");
    CHECK(astra_window_last_error(&w100[0]) == ASTRA_WINDOW_ERR_ALREADY_OPEN, "already_open error code");

    /* Closing one leaves the other 99 running and able to paint. */
    CHECK(astra_window_close(&w100[0]), "close w100[0]");
    CHECK(astra_window_open_count() == 99, "99 windows still open");
    CHECK(w100[0].state == NULL, "closed window state is NULL");
    CHECK(w100[50].state != NULL && w100[50].state->native != NULL, "sibling w100[50] stays open");

    /* Planted post-allocation CreateWindowExW failure rolls back count & state while 99 stay open, then retry succeeds. */
    astra_window retry_w = { .title = L"Retry", .width = 64, .height = 64, .paint = simple_paint };
    astra_win_test_fail_next_create(1);
    CHECK(!astra_window_open(&retry_w, false), "planted create failure returns false");
    CHECK(astra_window_last_error(&retry_w) == ASTRA_WINDOW_ERR_CREATE_FAILED, "create_failed error code");
    CHECK(str_eq(astra_window_error_name(retry_w.last_error), "create_failed"), "create_failed name");
    CHECK(retry_w.state == NULL, "failed create rolled back state to NULL");
    CHECK(astra_window_open_count() == 99, "failed create rolled back open count");
    CHECK(astra_window_open(&retry_w, false), "retry open after planted failure succeeds");
    CHECK(astra_window_last_error(&retry_w) == ASTRA_WINDOW_OK, "last_error cleared on successful retry");
    CHECK(astra_window_open_count() == 100, "open count incremented on retry");
    CHECK(astra_window_close(&retry_w), "close retry window");

    /* Close all remaining 99 windows before entering loop (verifies closing last window before loop does NOT poison next loop). */
    for (int i = 1; i < 100; i++) {
        CHECK(astra_window_close(&w100[i]), "close remaining w100");
    }
    CHECK(astra_window_open_count() == 0, "0 windows left after closing all 100");

    /* Reopen two windows: A self-closes inside paint (and verifies nested run_loop refused), B keeps painting 3 frames then closes. */
    self_close_ctx actx = { .close_in_paint = true };
    sib_ctx bctx = { .close_after = 3 };
    astra_window wa = { .title = L"SelfClosePaint", .width = 64, .height = 64, .user = &actx, .paint = self_close_paint };
    astra_window wb = { .title = L"SiblingB", .width = 64, .height = 64, .user = &bctx, .paint = sibling_paint };
    CHECK(astra_window_open(&wa, false) && astra_window_open(&wb, false), "open A and B");
    CHECK(astra_window_run_loop(), "shared run loop completes cleanly after A self-closes in paint and B finishes");
    CHECK(actx.paints == 1 && actx.nested_loop_rejected && wa.state == NULL, "A self-closed in paint and rejected nested loop");
    CHECK(bctx.paints >= 3 && wb.state == NULL && astra_window_open_count() == 0, "B painted >=3 frames after A closed");

    /* Self-close inside event (WM_LBUTTONDOWN) while sibling stays alive. */
    self_close_ctx ectx = { .close_in_event = true };
    astra_window we = { .title = L"SelfCloseEvent", .width = 64, .height = 64, .user = &ectx, .paint = simple_paint, .event = self_close_event };
    int sp = 0;
    astra_window ws = { .title = L"SiblingS", .width = 64, .height = 64, .user = &sp, .paint = simple_paint };
    CHECK(astra_window_open(&we, false) && astra_window_open(&ws, false), "open E and S");
    SendMessageW(we.state->native, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
    CHECK(ectx.events == 1 && we.state == NULL, "E self-closed safely on pointer down");
    CHECK(ws.state != NULL && astra_window_open_count() == 1, "S stays open after E self-closes in event");
    CHECK(astra_window_close(&ws), "close S");

    /* External non-zero WM_QUIT makes astra_window_run_loop return false. */
    astra_window wq = { .title = L"ExtQuit", .width = 64, .height = 64, .paint = simple_paint };
    CHECK(astra_window_open(&wq, false), "open ExtQuit");
    PostQuitMessage(2);
    CHECK(!astra_window_run_loop(), "external non-zero WM_QUIT returns false");
    CHECK(astra_window_close(&wq), "close ExtQuit after external quit");
    CHECK(astra_window_open_count() == 0, "0 open windows after ExtQuit cleanup");

    /* Planted draw failure on window A while sibling B continues painting and closes cleanly. */
    int da_paints = 0;
    sib_ctx db_ctx = { .close_after = 3 };
    astra_window wda = { .title = L"DrawFailA", .width = 64, .height = 64, .user = &da_paints, .paint = simple_paint };
    astra_window wdb = { .title = L"DrawOkB", .width = 64, .height = 64, .user = &db_ctx, .paint = sibling_paint };
    CHECK(astra_window_open(&wda, false) && astra_window_open(&wdb, false), "open DrawFailA and DrawOkB");
    astra_win_test_fail_next_draw(1);
    SendMessageW(wda.state->native, WM_PAINT, 0, 0);
    CHECK(wda.failed && astra_window_last_error(&wda) == ASTRA_WINDOW_ERR_DRAW_FAILED && wda.state == NULL,
          "DrawFailA closed cleanly with draw_failed");
    CHECK(astra_window_open_count() == 1 && wdb.state != NULL, "DrawOkB stays open after DrawFailA fails");
    CHECK(astra_window_run_loop(), "shared loop finishes cleanly after DrawOkB closes");
    CHECK(db_ctx.paints >= 3 && astra_window_open_count() == 0, "DrawOkB painted >=3 frames");

    /* Planted draw failure through single-window astra_window_run wrapper preserves ASTRA_WINDOW_ERR_DRAW_FAILED. */
    astra_window wsolo = { .title = L"SoloFail", .width = 64, .height = 64, .paint = simple_paint };
    astra_win_test_fail_next_draw(1);
    CHECK(!astra_window_run(&wsolo, false), "astra_window_run returns false on draw failure");
    CHECK(wsolo.failed && astra_window_last_error(&wsolo) == ASTRA_WINDOW_ERR_DRAW_FAILED && wsolo.state == NULL,
          "astra_window_run preserved ASTRA_WINDOW_ERR_DRAW_FAILED after cleanup");

    return 0;
}

typedef struct worker_thread_result {
    int count;
    bool loop_ok;
    bool open_ok;
    astra_window_error open_err;
} worker_thread_result;

static DWORD WINAPI non_owner_thread_proc(LPVOID arg) {
    worker_thread_result *res = (worker_thread_result *)arg;
    res->count = astra_window_open_count();
    res->loop_ok = astra_window_run_loop();
    astra_window wt = { .title = L"WrongThread", .width = 64, .height = 64, .paint = simple_paint };
    res->open_ok = astra_window_open(&wt, false);
    res->open_err = astra_window_last_error(&wt);
    return 0;
}

/* ---------- 3. Owned non-activating pop-ups (src/popup.c) ---------- */

typedef struct popup_test_ctx {
    int paints;
    int downs;
    int ups;
    int cancels;
    int dismisses;
    int last_x, last_y;
    astra_popup_handle dismissed_handle;
} popup_test_ctx;

static void test_popup_paint_cb(astra_popup_handle h, void *user, astra_canvas *c) {
    (void)h;
    popup_test_ctx *ctx = (popup_test_ctx *)user;
    ctx->paints++;
    if (c->pixels && c->width > 0 && c->height > 0) c->pixels[0] = 0x00AABBCCu;
}

static bool test_popup_event_cb(astra_popup_handle h, void *user, const astra_event *ev) {
    (void)h;
    popup_test_ctx *ctx = (popup_test_ctx *)user;
    if (ev->kind == ASTRA_POINTER_DOWN) { ctx->downs++; ctx->last_x = ev->x; ctx->last_y = ev->y; return true; }
    if (ev->kind == ASTRA_POINTER_UP) { ctx->ups++; return true; }
    if (ev->kind == ASTRA_POINTER_CANCEL) { ctx->cancels++; return true; }
    return false;
}

static void test_popup_dismiss_cb(astra_popup_handle h, void *user) {
    popup_test_ctx *ctx = (popup_test_ctx *)user;
    ctx->dismisses++;
    ctx->dismissed_handle = h;
}

typedef struct reentrant_dismiss_ctx {
    astra_window *owner;
    int dismisses;
    bool close_reenter_ok;
    astra_popup_handle reopen_handle;
} reentrant_dismiss_ctx;

static void reentrant_dismiss_cb(astra_popup_handle h, void *user) {
    (void)h;
    reentrant_dismiss_ctx *ctx = (reentrant_dismiss_ctx *)user;
    ctx->dismisses++;
    ctx->close_reenter_ok = astra_window_close(ctx->owner);
    astra_popup_config rep = { .anchor = {0, 0, 10, 10}, .width_dip = 40, .height_dip = 40, .placement = ASTRA_POPUP_EDGE_BELOW };
    ctx->reopen_handle = astra_popup_open(ctx->owner, &rep);
}

static int test_native_popups(void) {
    /* Refused on unopened owner. */
    astra_window closed_owner = { .title = L"Closed", .width = 100, .height = 100, .paint = simple_paint };
    astra_popup_config bad_cfg = { .anchor = {0, 0, 10, 10}, .width_dip = 80, .height_dip = 40, .placement = ASTRA_POPUP_EDGE_BELOW };
    CHECK(astra_popup_open(&closed_owner, &bad_cfg) == 0u, "popup on unopened owner refused");
    CHECK(astra_window_last_error(&closed_owner) == ASTRA_WINDOW_ERR_OWNER_NOT_OPEN, "owner_not_open error");

    /* Open two owners: owner1 (activated) and owner2. */
    astra_window owner1 = { .title = L"Owner1", .width = 200, .height = 160, .paint = simple_paint };
    astra_window owner2 = { .title = L"Owner2", .width = 200, .height = 160, .paint = simple_paint };
    CHECK(astra_window_open(&owner1, true) && astra_window_open(&owner2, false), "open two owners");
    HWND h_o1 = owner1.state->native;
    HWND h_o2 = owner2.state->native;

    /* Non-owner thread check while owner1/owner2 are open on UI thread. */
    worker_thread_result wt_res = {0};
    HANDLE wt_h = CreateThread(NULL, 0, non_owner_thread_proc, &wt_res, 0, NULL);
    CHECK(wt_h != NULL, "create non-owner worker thread");
    WaitForSingleObject(wt_h, 5000);
    CloseHandle(wt_h);
    CHECK(wt_res.count == 0 && !wt_res.loop_ok && !wt_res.open_ok && wt_res.open_err == ASTRA_WINDOW_ERR_LOOP_ACTIVE,
          "non-owner thread sees 0 open windows and refuses run_loop/open without blocking");

    /* Verify owner1 is explicitly the active window BEFORE opening pop-up. */
    CHECK(GetActiveWindow() == h_o1, "owner1 is active before opening popup");

    /* Open pop-up p1 on owner1. */
    popup_test_ctx p1ctx = {0};
    astra_popup_config cfg1 = {
        .anchor = { 10, 10, 60, 30 },
        .width_dip = 120,
        .height_dip = 80,
        .placement = ASTRA_POPUP_EDGE_BELOW,
        .anchor_is_client_dip = true,
        .user = &p1ctx,
        .paint = test_popup_paint_cb,
        .event = test_popup_event_cb,
        .on_dismiss = test_popup_dismiss_cb,
    };
    astra_popup_handle h1 = astra_popup_open(&owner1, &cfg1);
    CHECK(h1 != 0u && astra_popup_is_open(h1) && astra_popup_open_count(&owner1) == 1, "p1 opened on owner1");
    CHECK(GetActiveWindow() == h_o1, "owner1 stays active immediately after opening popup");
    astra_popup_bounds b1 = {0};
    CHECK(astra_popup_get_bounds(h1, &b1) && b1.right > b1.left && b1.bottom > b1.top, "p1 bounds valid");

    /* Find popup HWND, verify actual HWND rect matches placed bounds and scaled DPI size. */
    HWND p1_hwnd = NULL;
    for (HWND cur = GetWindow(h_o1, GW_HWNDPREV); cur != NULL; cur = GetWindow(cur, GW_HWNDPREV)) {
        if (GetWindow(cur, GW_OWNER) == h_o1 && astra_win_popup_is_owned_hwnd(&owner1, cur)) {
            p1_hwnd = cur;
            break;
        }
    }
    CHECK(p1_hwnd != NULL, "p1 HWND is owned by owner1 and stacked above owner1 in Z-order");
    /* Verify actual popup HWND rect lies wholly inside owner monitor work area and matches scaled owner DPI. */
    RECT actual_p1 = {0};
    GetWindowRect(p1_hwnd, &actual_p1);
    HMONITOR o1_mon = MonitorFromWindow(h_o1, MONITOR_DEFAULTTONEAREST);
    MONITORINFO o1_mi = { .cbSize = sizeof(o1_mi) };
    CHECK(o1_mon != NULL && GetMonitorInfoW(o1_mon, &o1_mi), "read owner1 monitor work area");
    int o1_dpi = (int)GetDpiForWindow(h_o1);
    if (o1_dpi <= 0) o1_dpi = 96;
    CHECK(actual_p1.left == b1.left && actual_p1.top == b1.top && actual_p1.right == b1.right && actual_p1.bottom == b1.bottom,
          "actual popup HWND rect equals reported placed bounds");
    CHECK(actual_p1.left >= o1_mi.rcWork.left && actual_p1.top >= o1_mi.rcWork.top &&
          actual_p1.right <= o1_mi.rcWork.right && actual_p1.bottom <= o1_mi.rcWork.bottom,
          "actual popup HWND lies wholly inside destination monitor work area");
    CHECK((actual_p1.right - actual_p1.left) == astra_popup_scale_dip(120, o1_dpi) &&
          (actual_p1.bottom - actual_p1.top) == astra_popup_scale_dip(80, o1_dpi),
          "actual popup HWND size matches scaled owner monitor DPI dimensions");
    LRESULT ma = SendMessageW(p1_hwnd, WM_MOUSEACTIVATE, (WPARAM)h_o1, MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN));
    CHECK(ma == MA_NOACTIVATE, "clicking popup returns MA_NOACTIVATE");
    SendMessageW(p1_hwnd, WM_PAINT, 0, 0);
    SendMessageW(p1_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(22, 18));
    SendMessageW(p1_hwnd, WM_LBUTTONUP, 0, MAKELPARAM(22, 18));
    CHECK(p1ctx.paints >= 1, "popup paint callback executed");
    CHECK(p1ctx.downs == 1 && p1ctx.ups == 1 && p1ctx.last_x == 22 && p1ctx.last_y == 18,
          "popup received pointer down/up at exact client coordinates");
    /* Press assigns real Win32 capture to p1_hwnd; transferring capture to h_o1 delivers real WM_CAPTURECHANGED -> ASTRA_POINTER_CANCEL. */
    SendMessageW(p1_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(22, 18));
    HWND prev_cap = SetCapture(h_o1);
    ReleaseCapture();
    CHECK(prev_cap == p1_hwnd, "Windows assigned native mouse capture to popup HWND on press");
    CHECK(p1ctx.cancels == 1, "popup received ASTRA_POINTER_CANCEL when native capture moved to owner");
    CHECK(GetActiveWindow() == h_o1, "owner1 stays active after clicking popup");

    /* Native WM_CLOSE on a live popup HWND dismisses it cleanly and invalidates its handle. */
    popup_test_ctx pclose_ctx = {0};
    astra_popup_config cfg_close = cfg1;
    cfg_close.user = &pclose_ctx;
    astra_popup_handle h_close = astra_popup_open(&owner1, &cfg_close);
    astra_popup_bounds bc = {0};
    CHECK(h_close != 0u && astra_popup_get_bounds(h_close, &bc), "open popup for WM_CLOSE test");
    HWND pc_hwnd = NULL;
    for (HWND cur = GetWindow(h_o1, GW_HWNDPREV); cur != NULL; cur = GetWindow(cur, GW_HWNDPREV)) {
        RECT r = {0};
        if (GetWindow(cur, GW_OWNER) == h_o1 && cur != p1_hwnd && GetWindowRect(cur, &r) &&
            r.left == bc.left && r.top == bc.top && r.right == bc.right && r.bottom == bc.bottom) {
            pc_hwnd = cur;
            break;
        }
    }
    CHECK(pc_hwnd != NULL, "found WM_CLOSE popup HWND");
    SendMessageW(pc_hwnd, WM_CLOSE, 0, 0);
    CHECK(!astra_popup_is_open(h_close) && pclose_ctx.dismisses == 1 && astra_popup_open_count(&owner1) == 1,
          "native WM_CLOSE dismissed popup exactly once and invalidated handle");

    /* Move p1 without activating. */
    CHECK(astra_popup_move(h1, (astra_popup_bounds){ 40, 40, 90, 60 }, 140, 90, ASTRA_POPUP_EDGE_RIGHT, true), "move p1");
    CHECK(GetActiveWindow() == h_o1, "owner1 stays active after moving popup");

    /* Close p1, open p2 (reusing slot 0 with bumped generation), verify stale h1 cannot move/close p2. */
    CHECK(astra_popup_close(h1), "close p1");
    CHECK(!astra_popup_is_open(h1) && p1ctx.dismisses == 1 && p1ctx.dismissed_handle == h1, "p1 dismissed once");
    popup_test_ctx p2ctx = {0};
    astra_popup_config cfg2 = cfg1;
    cfg2.user = &p2ctx;
    astra_popup_handle h2 = astra_popup_open(&owner1, &cfg2);
    CHECK(h2 != 0u && h2 != h1 && astra_popup_is_open(h2), "p2 got distinct generational handle");
    CHECK(!astra_popup_move(h1, (astra_popup_bounds){0, 0, 10, 10}, 50, 50, ASTRA_POPUP_EDGE_BELOW, true), "stale h1 move refused");
    CHECK(!astra_popup_close(h1), "stale h1 close refused");
    CHECK(astra_popup_is_open(h2) && p2ctx.dismisses == 0, "p2 unaffected by stale h1 calls");

    /* Open second popup p3 on owner1 and popup q1 on owner2; owner1 resize-only dismisses p2+p3 but NOT q1. */
    popup_test_ctx p3ctx = {0}, q1ctx = {0};
    astra_popup_config cfg3 = cfg1; cfg3.user = &p3ctx;
    astra_popup_config cfgq = cfg1; cfgq.user = &q1ctx;
    astra_popup_handle h3 = astra_popup_open(&owner1, &cfg3);
    astra_popup_handle hq = astra_popup_open(&owner2, &cfgq);
    CHECK(h3 != 0u && astra_popup_is_open(h3) && hq != 0u && astra_popup_is_open(hq), "h3 and hq opened");
    CHECK(astra_popup_open_count(&owner1) == 2 && astra_popup_open_count(&owner2) == 1, "2 on owner1, 1 on owner2");

    /* Resize owner1 without moving it -> dismisses both p2 and p3, leaves q1 open. */
    SetWindowPos(h_o1, NULL, 0, 0, 260, 200, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(astra_popup_open_count(&owner1) == 0 && p2ctx.dismisses == 1 && p3ctx.dismisses == 1,
          "owner1 resize alone dismissed both owner1 popups");
    CHECK(astra_popup_is_open(hq) && q1ctx.dismisses == 0, "owner2 popup untouched by owner1 resize");

    /* Open p4 on owner1; owner1 move without activation dismisses p4. */
    popup_test_ctx p4ctx = {0};
    astra_popup_config cfg4 = cfg1; cfg4.user = &p4ctx;
    astra_popup_handle h4 = astra_popup_open(&owner1, &cfg4);
    CHECK(h4 != 0u, "open p4");
    RECT r1 = {0};
    GetWindowRect(h_o1, &r1);
    SetWindowPos(h_o1, NULL, r1.left + 25, r1.top + 15, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(!astra_popup_is_open(h4) && p4ctx.dismisses == 1, "owner1 move dismissed p4");

    /* Open p5 on owner1; owner1 deactivation (WM_ACTIVATE WA_INACTIVE to unrelated HWND) dismisses p5. */
    popup_test_ctx p5ctx = {0};
    astra_popup_config cfg5 = cfg1; cfg5.user = &p5ctx;
    astra_popup_handle h5 = astra_popup_open(&owner1, &cfg5);
    CHECK(h5 != 0u, "open p5");
    SendMessageW(h_o1, WM_ACTIVATE, MAKEWPARAM(WA_INACTIVE, 0), (LPARAM)h_o2);
    CHECK(!astra_popup_is_open(h5) && p5ctx.dismisses == 1, "owner1 focus loss dismissed p5");

    /* Closing owner2 dismisses q1; also test on_dismiss re-entering astra_window_close + astra_popup_open on owner1. */
    reentrant_dismiss_ctx rctx = { .owner = &owner1, .close_reenter_ok = true, .reopen_handle = 1u };
    astra_popup_config rcfg = cfg1;
    rcfg.user = &rctx;
    rcfg.on_dismiss = reentrant_dismiss_cb;
    astra_popup_handle hr = astra_popup_open(&owner1, &rcfg);
    CHECK(hr != 0u, "open reentrant-dismiss popup on owner1");
    CHECK(astra_window_close(&owner1), "close owner1 with reentrant on_dismiss");
    CHECK(rctx.dismisses == 1 && !rctx.close_reenter_ok && rctx.reopen_handle == 0u && astra_popup_open_count(&owner1) == 0,
          "reentrant on_dismiss fired once, refused re-close and replacement popup");
    CHECK(astra_popup_is_open(hq), "owner2 popup unaffected by owner1 reentrant close");
    CHECK(astra_window_close(&owner2), "close owner2");
    CHECK(!astra_popup_is_open(hq) && q1ctx.dismisses == 1, "closing owner2 dismissed q1");
    CHECK(astra_window_open_count() == 0, "all owners closed");
    return 0;
}

/* ---------- 4. Per-window min size, state, title-bar strip, and icon ownership ---------- */

static int test_frame_and_icons(void) {
    astra_window wa = { .title = L"FrameA", .width = 300, .height = 240, .min_width = 240, .min_height = 180, .title_bar_height = 32, .paint = simple_paint };
    astra_window wb = { .title = L"FrameB", .width = 200, .height = 150, .min_width = 0, .min_height = 0, .title_bar_height = 0, .paint = simple_paint };
    CHECK(astra_window_open(&wa, false) && astra_window_open(&wb, false), "open FrameA and FrameB");
    HWND ha = wa.state->native;
    HWND hb = wb.state->native;

    /* Min size check via WM_GETMINMAXINFO on A vs B. */
    MINMAXINFO mmi_a = {0}, mmi_b = {0};
    SendMessageW(ha, WM_GETMINMAXINFO, 0, (LPARAM)&mmi_a);
    SendMessageW(hb, WM_GETMINMAXINFO, 0, (LPARAM)&mmi_b);
    int dpi_a = (int)GetDpiForWindow(ha);
    if (dpi_a <= 0) dpi_a = 96;
    RECT oa = {0}, ia = {0};
    GetWindowRect(ha, &oa);
    GetClientRect(ha, &ia);
    int want_min_x = (240 * dpi_a + 48) / 96 + ((oa.right - oa.left) - ia.right);
    int want_min_y = (180 * dpi_a + 48) / 96 + ((oa.bottom - oa.top) - ia.bottom);
    CHECK(mmi_a.ptMinTrackSize.x == want_min_x && mmi_a.ptMinTrackSize.y == want_min_y,
          "FrameA WM_GETMINMAXINFO reflects scaled min client size + frame overhead");
    CHECK(mmi_b.ptMinTrackSize.x == 0 && mmi_b.ptMinTrackSize.y == 0,
          "FrameB has unconstrained min track size");
    /* Clearing one axis (min_width=0) while keeping min_height=180, plus error-clear on retry. */
    CHECK(!astra_window_set_min_size(&wa, -5, 180) && astra_window_last_error(&wa) == ASTRA_WINDOW_ERR_INVALID_SIZE,
          "negative min size refused");
    CHECK(astra_window_set_min_size(&wa, 0, 180) && astra_window_last_error(&wa) == ASTRA_WINDOW_OK,
          "valid min size clears last_error");
    MINMAXINFO mmi_a2 = {0};
    SendMessageW(ha, WM_GETMINMAXINFO, 0, (LPARAM)&mmi_a2);
    CHECK(mmi_a2.ptMinTrackSize.x == 0 && mmi_a2.ptMinTrackSize.y == want_min_y,
          "clearing min_width keeps min_height");

    /* Custom title-bar strip hit testing on A vs B, native resize border preserved, plus disabling strip. */
    POINT pt_strip = { 50, 10 };
    POINT pt_body = { 50, (32 * dpi_a + 48) / 96 + 16 };
    ClientToScreen(ha, &pt_strip);
    ClientToScreen(ha, &pt_body);
    CHECK(SendMessageW(ha, WM_NCHITTEST, 0, MAKELPARAM(pt_strip.x, pt_strip.y)) == HTCAPTION,
          "FrameA top strip returns HTCAPTION");
    CHECK(SendMessageW(ha, WM_NCHITTEST, 0, MAKELPARAM(pt_body.x, pt_body.y)) == HTCLIENT,
          "FrameA below strip returns HTCLIENT");
    /* Left resize border on FrameA remains HTLEFT even with custom title-bar strip enabled. */
    LRESULT border_hit = SendMessageW(ha, WM_NCHITTEST, 0, MAKELPARAM(oa.left + 1, (oa.top + oa.bottom) / 2));
    CHECK(border_hit == HTLEFT, "FrameA left resize border preserved as HTLEFT");
    POINT pt_b = { 50, 10 };
    ClientToScreen(hb, &pt_b);
    CHECK(SendMessageW(hb, WM_NCHITTEST, 0, MAKELPARAM(pt_b.x, pt_b.y)) == HTCLIENT,
          "FrameB with title_bar_height=0 returns HTCLIENT");
    CHECK(astra_window_set_title_bar_height(&wa, 0) && astra_window_last_error(&wa) == ASTRA_WINDOW_OK,
          "disable FrameA title bar strip");
    CHECK(SendMessageW(ha, WM_NCHITTEST, 0, MAKELPARAM(pt_strip.x, pt_strip.y)) == HTCLIENT,
          "FrameA after disabling strip returns HTCLIENT");

    /* Native display state transitions (both SDK setter and direct ShowWindow) + paint/geometry read-back. */
    CHECK(astra_window_get_state(&wa) == ASTRA_WINDOW_NORMAL, "FrameA starts NORMAL");
    CHECK(astra_window_set_state(&wa, ASTRA_WINDOW_MAXIMIZED), "maximize FrameA");
    CHECK(astra_window_get_state(&wa) == ASTRA_WINDOW_MAXIMIZED, "FrameA reads MAXIMIZED");
    RECT max_client = {0};
    GetClientRect(ha, &max_client);
    SendMessageW(ha, WM_PAINT, 0, 0);
    CHECK(wa.last_width == max_client.right && wa.last_height == max_client.bottom,
          "FrameA painted at maximized client geometry");
    CHECK(astra_window_set_state(&wa, ASTRA_WINDOW_MINIMIZED), "minimize FrameA");
    CHECK(astra_window_get_state(&wa) == ASTRA_WINDOW_MINIMIZED, "FrameA reads MINIMIZED");
    CHECK(astra_window_set_state(&wa, ASTRA_WINDOW_NORMAL), "restore FrameA");
    CHECK(astra_window_get_state(&wa) == ASTRA_WINDOW_NORMAL, "FrameA reads NORMAL after restore");
    RECT rest_client = {0};
    GetClientRect(ha, &rest_client);
    SendMessageW(ha, WM_PAINT, 0, 0);
    CHECK(wa.last_width == rest_client.right && wa.last_height == rest_client.bottom,
          "FrameA painted at restored client geometry");
    /* Direct OS-driven ShowWindow state change read-back. */
    ShowWindow(ha, SW_MAXIMIZE);
    CHECK(astra_window_get_state(&wa) == ASTRA_WINDOW_MAXIMIZED, "direct OS SW_MAXIMIZE reflected by astra_window_get_state");
    ShowWindow(ha, SW_SHOWNORMAL);
    CHECK(astra_window_get_state(&wa) == ASTRA_WINDOW_NORMAL, "direct OS SW_SHOWNORMAL reflected by astra_window_get_state");

    /* Snapped half-monitor geometry + restore paint read-back. */
    HMONITOR ma_mon = MonitorFromWindow(ha, MONITOR_DEFAULTTONEAREST);
    MONITORINFO ma_mi = { .cbSize = sizeof(ma_mi) };
    CHECK(ma_mon != NULL && GetMonitorInfoW(ma_mon, &ma_mi), "read FrameA monitor for snap check");
    int snap_w = (ma_mi.rcWork.right - ma_mi.rcWork.left) / 2;
    int snap_h = ma_mi.rcWork.bottom - ma_mi.rcWork.top;
    SetWindowPos(ha, NULL, ma_mi.rcWork.left, ma_mi.rcWork.top, snap_w, snap_h, SWP_NOZORDER | SWP_NOACTIVATE);
    RECT snap_client = {0};
    GetClientRect(ha, &snap_client);
    SendMessageW(ha, WM_PAINT, 0, 0);
    CHECK(wa.last_width == snap_client.right && wa.last_height == snap_client.bottom && snap_client.right > 0,
          "FrameA painted at snapped half-monitor client geometry");
    SetWindowPos(ha, NULL, oa.left, oa.top, oa.right - oa.left, oa.bottom - oa.top, SWP_NOZORDER | SWP_NOACTIVATE);
    RECT unsnap_client = {0};
    GetClientRect(ha, &unsnap_client);
    SendMessageW(ha, WM_PAINT, 0, 0);
    CHECK(wa.last_width == unsnap_client.right && wa.last_height == unsnap_client.bottom,
          "FrameA painted at restored pre-snap client geometry");

    /* Per-window icon set, native read-back, sibling isolation, failed-replacement preservation, replacement, and clear. */
    uint32_t icon_px1[16 * 16], icon_px2[16 * 16];
    for (int i = 0; i < 16 * 16; i++) { icon_px1[i] = 0xFF0078D4u; icon_px2[i] = 0xFF107C10u; }
    CHECK(astra_window_set_icon_rgba(&wa, icon_px1, 16, 16), "set FrameA icon 1");
    HICON small1 = (HICON)SendMessageW(ha, WM_GETICON, ICON_SMALL, 0);
    HICON big1 = (HICON)SendMessageW(ha, WM_GETICON, ICON_BIG, 0);
    CHECK(small1 != NULL && big1 == small1, "FrameA small and big icons set natively");
    CHECK(SendMessageW(hb, WM_GETICON, ICON_SMALL, 0) == 0, "FrameB icon untouched");

    /* Invalid replacement preserves existing icon. */
    CHECK(!astra_window_set_icon_rgba(&wa, icon_px2, 0, 16), "zero-width icon refused");
    CHECK(!astra_window_set_icon_rgba(&wa, icon_px2, 300, 16), "oversized icon refused");
    CHECK((HICON)SendMessageW(ha, WM_GETICON, ICON_SMALL, 0) == small1, "failed replacement preserved prior icon");

    /* Valid replacement updates HICON; clear restores default NULL. */
    CHECK(astra_window_set_icon_rgba(&wa, icon_px2, 16, 16), "replace FrameA icon 2");
    HICON small2 = (HICON)SendMessageW(ha, WM_GETICON, ICON_SMALL, 0);
    CHECK(small2 != NULL && small2 != small1, "replacement installed a new HICON");
    CHECK(astra_window_set_icon_rgba(&wa, NULL, 0, 0), "clear FrameA icon");
    CHECK(SendMessageW(ha, WM_GETICON, ICON_SMALL, 0) == 0 && SendMessageW(ha, WM_GETICON, ICON_BIG, 0) == 0,
          "clear removed both small and big icons");

    CHECK(astra_window_close(&wa) && astra_window_close(&wb), "close FrameA and FrameB");
    CHECK(astra_window_open_count() == 0, "0 windows open after frame/icon test");
    return 0;
}

int astra_main(void) {
    if (test_popup_placement_oracle() != 0) return 1;
    if (test_native_monitor_collection() != 0) return 5;
    if (test_native_cross_monitor_dpi_move() != 0) return 6;
    if (test_multi_window_and_errors() != 0) return 2;
    if (test_native_popups() != 0) return 3;
    if (test_frame_and_icons() != 0) return 4;
    write_str("test-windows OK\n");
    return 0;
}
