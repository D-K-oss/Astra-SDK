/* Astra SDK: libFuzzer + ASan + UBSan harness for parts/gif/gif.c. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include "gif.h"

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
    astra_image_limits lim = {1024u, 1024u, 4u * 1024u * 1024u};
    astra_gif_alloc alloc = {fuzz_alloc, fuzz_free, NULL};
    astra_gif_info info;
    (void)astra_gif_probe(data, size, &lim, &info);

    astra_image img;
    astra_image_error e1 = astra_gif_decode(data, size, ASTRA_PIXEL_RGBA8, &lim, &alloc, &img);
    if (e1 == ASTRA_IMAGE_OK) {
        if (img.pixels) alloc.free(alloc.ctx, img.pixels, img.byte_size);
        astra_image img_b;
        if (astra_gif_decode(data, size, ASTRA_PIXEL_BGRA8, &lim, &alloc, &img_b) != ASTRA_IMAGE_OK) abort();
        if (img_b.pixels) alloc.free(alloc.ctx, img_b.pixels, img_b.byte_size);
    } else if (img.pixels != NULL || img.width != 0u || img.height != 0u || img.byte_size != 0u) {
        abort();
    }

    astra_gif_anim anim;
    astra_image_error e2 = astra_gif_decode_anim(data, size, ASTRA_PIXEL_RGBA8, &lim, 32u, &alloc, &anim);
    if (e2 == ASTRA_IMAGE_OK) {
        astra_gif_anim_free(&alloc, &anim);
        astra_gif_anim anim_b;
        if (astra_gif_decode_anim(data, size, ASTRA_PIXEL_BGRA8, &lim, 32u, &alloc, &anim_b) != ASTRA_IMAGE_OK) abort();
        astra_gif_anim_free(&alloc, &anim_b);
    } else if (anim.frames != NULL || anim.frame_count != 0u || anim.width != 0u || anim.height != 0u) {
        abort();
    }
    return 0;
}
