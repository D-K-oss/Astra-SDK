/* Astra SDK: portable freestanding BMP decoder and encoder (OS/2 1.x/2.x and Windows V3/V4/V5). No floats, no OS calls. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "image.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Marks an untyped pointer to bytes the program owns or asked for; expands to nothing in C and C++. */
#ifndef ASTRA_MEMORY
#define ASTRA_MEMORY
#endif

/* Marks an untyped context pointer the caller or SDK passes back to itself; expands to nothing in C and C++. */
#ifndef ASTRA_CONTEXT
#define ASTRA_CONTEXT
#endif

/* Caller-supplied memory allocator for BMP decoding and encoding (both callbacks required). */
typedef struct astra_bmp_alloc {
    /* Allocate size bytes, returning NULL on failure. */
    ASTRA_MEMORY void *(*alloc)(ASTRA_CONTEXT void *ctx, size_t size);
    /* Release a buffer previously returned by alloc with its original size. */
    void (*free)(ASTRA_CONTEXT void *ctx, ASTRA_MEMORY void *ptr, size_t size);
    /* Opaque caller context passed to alloc and free. */
    ASTRA_CONTEXT void *ctx;
} astra_bmp_alloc;

/* Header metadata returned by astra_bmp_probe without allocating pixel storage. */
typedef struct astra_bmp_info {
    /* Image width in pixels (1..0x7FFFFFFF). */
    uint32_t width;
    /* Image height in pixels (1..0x7FFFFFFF). */
    uint32_t height;
    /* Bits per pixel declared by the DIB header (1, 2, 4, 8, 16, 24, or 32). */
    uint16_t bit_count;
    /* Compression method code declared by the DIB header (0=RGB, 1=RLE8, 2=RLE4, 3=BITFIELDS, 6=ALPHABITFIELDS). */
    uint32_t compression;
    /* Size in bytes of the DIB header (12, 16, 40, 52, 56, 64, 108, or 124). */
    uint32_t header_size;
    /* True when the DIB header declares top-down row order (negative height). */
    bool top_down;
    /* Decoded 32-bit pixel buffer size in bytes (width * height * 4). */
    size_t byte_size;
} astra_bmp_info;

/* Validate the 14-byte BITMAPFILEHEADER, DIB header (14 + header_size bytes, plus 12 bytes for
   v3 BI_BITFIELDS or 16 bytes for v3 BI_ALPHABITFIELDS when header_size == 40), bitfield masks,
   and header-declared ranges against limits (NULL applies SDK defaults) without requiring pixel
   payload bytes and without allocating. A non-NULL buffer with len == 0 returns ASTRA_IMAGE_TRUNCATED.
   On any non-OK return, *out_info (if non-NULL) is zero-initialized. */
astra_image_error astra_bmp_probe(const uint8_t *data, size_t len,
                            const astra_image_limits *limits,
                            astra_bmp_info *out_info);

/* Decode a complete BMP buffer into a gamma-free 32-bit astra_image (preserving encoded 8-bit sample
   values without gamma or color-profile conversion; linked V5 ICC profiles are never opened) in
   ASTRA_PIXEL_BGRA8 or ASTRA_PIXEL_RGBA8 order. Passing NULL for limits applies SDK defaults. On entry,
   *out_image is overwritten (the caller must have already freed any previous pixel buffer). On any
   non-OK return, all allocations made during decoding are freed and *out_image is zero-initialized
   so no partial picture is exposed. On ASTRA_IMAGE_OK, only out_image->pixels remains live and the
   caller frees it via alloc->free(alloc->ctx, out_image->pixels, out_image->byte_size). */
astra_image_error astra_bmp_decode(const uint8_t *data, size_t len,
                             astra_pixel_format format,
                             const astra_image_limits *limits,
                             const astra_bmp_alloc *alloc,
                             astra_image *out_image);

/* Pixel encoding mode for astra_bmp_encode. */
typedef enum astra_bmp_write_mode {
    /* Write 24-bpp BI_RGB when all pixels are opaque, or 32-bpp V5 BI_BITFIELDS when any pixel has alpha < 255. */
    ASTRA_BMP_WRITE_AUTO = 0,
    /* Force 24-bpp BI_RGB (40-byte BITMAPINFOHEADER); refuses translucent pixels with ASTRA_IMAGE_INVALID. */
    ASTRA_BMP_WRITE_24 = 1,
    /* Force 32-bpp V5 BI_BITFIELDS (124-byte BITMAPV5HEADER with explicit BGRA masks for Windows WIC alpha preservation). */
    ASTRA_BMP_WRITE_32 = 2
} astra_bmp_write_mode;

/* Losslessly encode img (ASTRA_PIXEL_BGRA8 or ASTRA_PIXEL_RGBA8) into a standard bottom-up Windows BMP
   with zero ancillary metadata. Each non-NULL output pointer is cleared independently on entry.
   On ASTRA_IMAGE_OK, *out_data points to a buffer allocated with exact size *out_len, which the caller
   frees via alloc->free(alloc->ctx, *out_data, *out_len). On any non-OK return, no allocation
   remains live. */
astra_image_error astra_bmp_encode(const astra_image *img,
                             astra_bmp_write_mode mode,
                             const astra_bmp_alloc *alloc,
                             uint8_t **out_data,
                             size_t *out_len);

#ifdef __cplusplus
}
#endif
