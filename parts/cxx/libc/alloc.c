/* C allocation routines mapped strictly onto astra_alloc and astra_free.
   No <windows.h>, no HeapAlloc, no C runtime. */
#include "astra_libc.h"
#include <astra-os/base.h>

#define ASTRA_ALLOC_MAGIC 0x494D414C4C4F4331ULL /* "IMALLOC1" */
#define ASTRA_MIN_ALIGN   16u

typedef struct {
    void *raw;
    size_t size;
    size_t align;
    uint64_t magic;
} astra_alloc_hdr;

static bool astra_is_pow2(size_t x) {
    return x != 0 && (x & (x - 1u)) == 0;
}

static void *astra_alloc_aligned_impl(size_t alignment, size_t size) {
    if (!astra_is_pow2(alignment)) {
        *ASTRA_LIBC_SYM(_errno)() = ASTRA_EINVAL;
        return NULL;
    }
    size_t eff_align = alignment < ASTRA_MIN_ALIGN ? ASTRA_MIN_ALIGN : alignment;
    size_t alloc_size = size == 0 ? 1u : size;
    size_t overhead = sizeof(astra_alloc_hdr) + (eff_align - 1u);
    if (overhead < sizeof(astra_alloc_hdr) || alloc_size > (SIZE_MAX - overhead)) {
        *ASTRA_LIBC_SYM(_errno)() = ASTRA_ENOMEM;
        return NULL;
    }
    size_t total = alloc_size + overhead;
    void *raw = astra_alloc(total);
    if (!raw) {
        *ASTRA_LIBC_SYM(_errno)() = ASTRA_ENOMEM;
        return NULL;
    }
    uintptr_t base = (uintptr_t)raw + sizeof(astra_alloc_hdr);
    uintptr_t aligned = (base + (eff_align - 1u)) & ~(uintptr_t)(eff_align - 1u);
    astra_alloc_hdr *hdr = ((astra_alloc_hdr *)aligned) - 1;
    hdr->raw = raw;
    hdr->size = size;
    hdr->align = eff_align;
    hdr->magic = ASTRA_ALLOC_MAGIC;
    return (void *)aligned;
}

void *ASTRA_LIBC_SYM(malloc)(size_t size) {
    return astra_alloc_aligned_impl(ASTRA_MIN_ALIGN, size);
}

void ASTRA_LIBC_SYM(free)(void *ptr) {
    if (!ptr) return;
    astra_alloc_hdr *hdr = ((astra_alloc_hdr *)ptr) - 1;
    if (hdr->magic != ASTRA_ALLOC_MAGIC) {
        __builtin_trap();
    }
    void *raw = hdr->raw;
    hdr->magic = 0;
    hdr->raw = NULL;
    hdr->size = 0;
    hdr->align = 0;
    astra_free(raw);
}

void *ASTRA_LIBC_SYM(calloc)(size_t nmemb, size_t size) {
    if (nmemb != 0 && size > SIZE_MAX / nmemb) {
        *ASTRA_LIBC_SYM(_errno)() = ASTRA_ENOMEM;
        return NULL;
    }
    /* astra_alloc returns zero-initialized storage per <astra-os/base.h>. */
    return astra_alloc_aligned_impl(ASTRA_MIN_ALIGN, nmemb * size);
}

void *ASTRA_LIBC_SYM(realloc)(void *ptr, size_t size) {
    if (!ptr) {
        return ASTRA_LIBC_SYM(malloc)(size);
    }
    if (size == 0) {
        ASTRA_LIBC_SYM(free)(ptr);
        return NULL;
    }
    astra_alloc_hdr *hdr = ((astra_alloc_hdr *)ptr) - 1;
    if (hdr->magic != ASTRA_ALLOC_MAGIC) {
        __builtin_trap();
    }
    void *next = astra_alloc_aligned_impl(hdr->align, size);
    if (!next) {
        /* Preserve the existing allocation and its contents on failure. */
        return NULL;
    }
    size_t keep = hdr->size < size ? hdr->size : size;
    if (keep > 0) {
        memcpy(next, ptr, keep);
    }
    ASTRA_LIBC_SYM(free)(ptr);
    return next;
}

void *ASTRA_LIBC_SYM(aligned_alloc)(size_t alignment, size_t size) {
    if (!astra_is_pow2(alignment)) {
        *ASTRA_LIBC_SYM(_errno)() = ASTRA_EINVAL;
        return NULL;
    }
    return astra_alloc_aligned_impl(alignment, size);
}

void *ASTRA_LIBC_SYM(_aligned_malloc)(size_t size, size_t alignment) {
    return ASTRA_LIBC_SYM(aligned_alloc)(alignment, size);
}

void ASTRA_LIBC_SYM(_aligned_free)(void *ptr) {
    ASTRA_LIBC_SYM(free)(ptr);
}

int ASTRA_LIBC_SYM(posix_memalign)(void **memptr, size_t alignment, size_t size) {
    if (!memptr || alignment < sizeof(void *) || !astra_is_pow2(alignment)) {
        return ASTRA_EINVAL;
    }
    void *p = astra_alloc_aligned_impl(alignment, size);
    if (!p) {
        return ASTRA_ENOMEM;
    }
    *memptr = p;
    return 0;
}
