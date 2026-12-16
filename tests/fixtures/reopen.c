/* One astra_window opened twice, after a failed open, and rejecting nested re-entry. */
#include <astra-os/window.h>

typedef struct reopen_ctx {
    int frames;
    bool nested_rejected;
} reopen_ctx;

static void paint(astra_window *window, astra_canvas *canvas) {
    (void)canvas;
    reopen_ctx *ctx = (reopen_ctx *)window->user;
    if (ctx->frames == 0) {
        /* Calling astra_window_run on an already-active window must fail without corrupting outer run. */
        ctx->nested_rejected = !astra_window_run(window, true);
    }
    ++ctx->frames;
}

int astra_main(void) {
    reopen_ctx ctx = {.frames = 0, .nested_rejected = false};
    astra_window window = {.title = L"Reopen", .width = 0x7FFFFFFF, .height = 100, .user = &ctx, .paint = paint};
    /* Failure-then-retry on the same astra_window value leaves state NULL and allows a valid open next. */
    if (astra_window_run(&window, true)) return 3;
    if (window.state != NULL) return 4;
    if (astra_window_run(NULL, true)) return 5;

    window.width = 160;
    if (!astra_window_run(&window, true)) return 1;
    if (window.state != NULL) return 6;
    if (!ctx.nested_rejected) return 7;
    int first = ctx.frames;
    if (!astra_window_run(&window, true)) return 2;
    if (window.state != NULL) return 8;
    return (first > 0 && ctx.frames > first) ? 0 : 9;
}
