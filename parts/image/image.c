#include "image.h"

astra_image_error astra_image_check_limits(uint32_t width, uint32_t height, const astra_image_limits *limits, size_t *out_bytes) {
    if (!out_bytes) {
        return ASTRA_IMAGE_BAD_ARG;
    }
    *out_bytes = 0;
    if (width == 0 || height == 0) {
        return ASTRA_IMAGE_INVALID;
    }

    uint32_t max_w = (limits && limits->max_width != 0) ? limits->max_width : ASTRA_IMAGE_DEFAULT_MAX_DIM;
    uint32_t max_h = (limits && limits->max_height != 0) ? limits->max_height : ASTRA_IMAGE_DEFAULT_MAX_DIM;
    size_t max_b = (limits && limits->max_bytes != 0) ? limits->max_bytes : ASTRA_IMAGE_DEFAULT_MAX_BYTES;

    if (width > max_w || height > max_h) {
        return ASTRA_IMAGE_TOO_LARGE;
    }

    /* Check stride = width * 4 without overflowing uint32_t or size_t. */
    if ((uint64_t)width > (uint64_t)UINT32_MAX / 4u) {
        return ASTRA_IMAGE_TOO_LARGE;
    }
    size_t row_bytes = (size_t)width * 4u;
    if (row_bytes > max_b || (size_t)height > max_b / row_bytes) {
        return ASTRA_IMAGE_TOO_LARGE;
    }

    *out_bytes = row_bytes * (size_t)height;
    return ASTRA_IMAGE_OK;
}

const char *astra_image_error_name(astra_image_error err) {
    switch (err) {
    case ASTRA_IMAGE_OK: return "ASTRA_IMAGE_OK";
    case ASTRA_IMAGE_BAD_ARG: return "ASTRA_IMAGE_BAD_ARG";
    case ASTRA_IMAGE_INVALID: return "ASTRA_IMAGE_INVALID";
    case ASTRA_IMAGE_TRUNCATED: return "ASTRA_IMAGE_TRUNCATED";
    case ASTRA_IMAGE_UNSUPPORTED: return "ASTRA_IMAGE_UNSUPPORTED";
    case ASTRA_IMAGE_TOO_LARGE: return "ASTRA_IMAGE_TOO_LARGE";
    case ASTRA_IMAGE_NO_MEMORY: return "ASTRA_IMAGE_NO_MEMORY";
    default: return "ASTRA_IMAGE_UNKNOWN";
    }
}
