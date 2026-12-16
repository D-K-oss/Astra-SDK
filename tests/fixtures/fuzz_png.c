/* Astra SDK: libFuzzer + ASan + UBSan harness for parts/png/png.c. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include "png.h"

static void *fuzz_alloc(void *ctx, size_t size) {
    (void)ctx;
    return malloc(size ? size : 1u);
}

static void fuzz_free(void *ctx, void *ptr, size_t size) {
    (void)ctx;
    (void)size;
    free(ptr);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    astra_image_limits lim = {2048u, 2048u, 4u * 1024u * 1024u};
    astra_png_alloc alloc = {fuzz_alloc, fuzz_free, NULL};
    astra_png_info info;
    (void)astra_png_probe(data, size, &lim, &info);

    astra_image img;
    astra_image_error err = astra_png_decode(data, size, ASTRA_PIXEL_RGBA8, &lim, &alloc, &img);
    if (err == ASTRA_IMAGE_OK) {
        if (img.pixels) alloc.free(alloc.ctx, img.pixels, img.byte_size);
        astra_image img_bgra;
        astra_image_error err2 = astra_png_decode(data, size, ASTRA_PIXEL_BGRA8, &lim, &alloc, &img_bgra);
        if (err2 != ASTRA_IMAGE_OK) abort();
        if (img_bgra.pixels) alloc.free(alloc.ctx, img_bgra.pixels, img_bgra.byte_size);
    } else {
        if (img.pixels != NULL || img.width != 0u || img.height != 0u || img.byte_size != 0u) {
            abort();
        }
    }
    return 0;
}
