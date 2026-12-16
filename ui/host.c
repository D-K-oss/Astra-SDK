/* Astra UI: versioned, sized host callback table wrappers and safe defaults. Portable. */
#include "host.h"

static bool str_eq(const char *a, const char *b) {
    if (a == b) return true;
    if (!a || !b) return false;
    while (*a && *b) {
        if (*a != *b) return false;
        a++;
        b++;
    }
    return *a == *b;
}

static bool host_header_ok(const astra_host *host) {
    return host != NULL && host->version >= 1u && host->version <= ASTRA_HOST_VERSION && host->size >= ASTRA_HOST_MIN_SIZE;
}

static uint32_t host_effective_size(const astra_host *host) {
    if (!host_header_ok(host)) return 0u;
    uint32_t cap = host->size;
    if (host->version == 1u && cap > ASTRA_HOST_V1_SIZE) cap = ASTRA_HOST_V1_SIZE;
    else if (host->version == 2u && cap > ASTRA_HOST_V2_SIZE) cap = ASTRA_HOST_V2_SIZE;
    else if (host->version == 3u && cap > ASTRA_HOST_V3_SIZE) cap = ASTRA_HOST_V3_SIZE;
    else if (host->version == 4u && cap > ASTRA_HOST_V4_SIZE) cap = ASTRA_HOST_V4_SIZE;
    else if (host->version == 5u && cap > ASTRA_HOST_V5_SIZE) cap = ASTRA_HOST_V5_SIZE;
    return cap;
}

#define HOST_HAS(h, field) \
    (host_effective_size(h) >= (uint32_t)(offsetof(astra_host, field) + sizeof((h)->field)) && (h)->field != NULL)

static bool host_has_memory_unit(const astra_host *host) {
    return HOST_HAS(host, alloc) && HOST_HAS(host, realloc) && HOST_HAS(host, free);
}

astra_host_result astra_host_accept(const astra_host *host, const char **out_reason) {
    if (!host) {
        if (out_reason) *out_reason = "host is NULL";
        return ASTRA_HOST_INVALID;
    }
    if (host->version == 0u || host->version > ASTRA_HOST_VERSION) {
        if (out_reason) *out_reason = "incompatible host version";
        return ASTRA_HOST_INVALID;
    }
    if (host->size < ASTRA_HOST_MIN_SIZE) {
        if (out_reason) *out_reason = "host size smaller than minimum header";
        return ASTRA_HOST_INVALID;
    }
    if (out_reason) *out_reason = NULL;
    return ASTRA_HOST_OK;
}

astra_host_result astra_host_require(const astra_host *host, const char *callback_name, const char **out_missing_name) {
    if (!callback_name) {
        if (out_missing_name) *out_missing_name = NULL;
        return ASTRA_HOST_INVALID;
    }
    if (astra_host_accept(host, NULL) != ASTRA_HOST_OK) {
        if (out_missing_name) *out_missing_name = callback_name;
        return ASTRA_HOST_INVALID;
    }

    bool ok = false;
    const char *missing = callback_name;

    if (str_eq(callback_name, "memory")) {
        if (!HOST_HAS(host, alloc)) missing = "alloc";
        else if (!HOST_HAS(host, realloc)) missing = "realloc";
        else if (!HOST_HAS(host, free)) missing = "free";
        else ok = true;
    } else if (str_eq(callback_name, "alloc")) {
        ok = host_has_memory_unit(host);
        if (!ok && HOST_HAS(host, alloc)) missing = !HOST_HAS(host, realloc) ? "realloc" : "free";
    } else if (str_eq(callback_name, "realloc")) {
        ok = host_has_memory_unit(host);
        if (!ok && HOST_HAS(host, realloc)) missing = !HOST_HAS(host, alloc) ? "alloc" : "free";
    } else if (str_eq(callback_name, "free")) {
        ok = host_has_memory_unit(host);
        if (!ok && HOST_HAS(host, free)) missing = !HOST_HAS(host, alloc) ? "alloc" : "realloc";
    } else if (str_eq(callback_name, "now_ms")) {
        ok = HOST_HAS(host, now_ms);
    } else if (str_eq(callback_name, "clipboard_get_utf8")) {
        ok = HOST_HAS(host, clipboard_get_utf8);
    } else if (str_eq(callback_name, "clipboard_set_utf8")) {
        ok = HOST_HAS(host, clipboard_set_utf8);
    } else if (str_eq(callback_name, "set_cursor")) {
        ok = HOST_HAS(host, set_cursor);
    } else if (str_eq(callback_name, "caret_blink_ms")) {
        ok = HOST_HAS(host, caret_blink_ms);
    } else if (str_eq(callback_name, "ime_set_rect")) {
        ok = HOST_HAS(host, ime_set_rect);
    } else if (str_eq(callback_name, "open_url")) {
        ok = HOST_HAS(host, open_url);
    } else if (str_eq(callback_name, "play_sound")) {
        ok = HOST_HAS(host, play_sound);
    } else if (str_eq(callback_name, "file_pick")) {
        ok = HOST_HAS(host, file_pick);
    } else if (str_eq(callback_name, "announce")) {
        ok = HOST_HAS(host, announce);
    } else if (str_eq(callback_name, "present_materials")) {
        ok = HOST_HAS(host, present_materials);
    } else if (str_eq(callback_name, "transparency_enabled")) {
        ok = HOST_HAS(host, transparency_enabled);
    } else if (str_eq(callback_name, "system_palette")) {
        ok = HOST_HAS(host, system_palette);
    } else if (str_eq(callback_name, "popup_open")) {
        ok = HOST_HAS(host, popup_open) && HOST_HAS(host, popup_close);
        if (!ok && HOST_HAS(host, popup_open)) missing = "popup_close";
    } else if (str_eq(callback_name, "popup_move")) {
        ok = HOST_HAS(host, popup_move);
    } else if (str_eq(callback_name, "popup_close")) {
        ok = HOST_HAS(host, popup_close);
    } else if (str_eq(callback_name, "appearance")) {
        ok = HOST_HAS(host, appearance);
    } else {
        if (out_missing_name) *out_missing_name = callback_name;
        return ASTRA_HOST_INVALID;
    }

    if (!ok) {
        if (out_missing_name) *out_missing_name = missing;
        return ASTRA_HOST_UNSUPPORTED;
    }
    if (out_missing_name) *out_missing_name = NULL;
    return ASTRA_HOST_OK;
}

static void *null_alloc(void *ctx, size_t size) {
    (void)ctx;
    (void)size;
    return NULL;
}

static void *null_realloc(void *ctx, void *ptr, size_t old_size, size_t new_size) {
    (void)ctx;
    (void)ptr;
    (void)old_size;
    (void)new_size;
    return NULL;
}

static void null_free(void *ctx, void *ptr, size_t size) {
    (void)ctx;
    (void)ptr;
    (void)size;
}

astra_allocator astra_host_allocator(const astra_host *host) {
    if (host_has_memory_unit(host)) {
        return (astra_allocator){host->alloc, host->realloc, host->free, host->ctx};
    }
    return (astra_allocator){null_alloc, null_realloc, null_free, NULL};
}

void *astra_host_alloc(const astra_host *host, size_t size) {
    if (!host_has_memory_unit(host) || size == 0u) return NULL;
    return host->alloc(host->ctx, size);
}

void *astra_host_realloc(const astra_host *host, void *ptr, size_t old_size, size_t new_size) {
    if (!host_has_memory_unit(host)) return NULL;
    return host->realloc(host->ctx, ptr, old_size, new_size);
}

void astra_host_free(const astra_host *host, void *ptr, size_t size) {
    if (!ptr || !host_has_memory_unit(host)) return;
    host->free(host->ctx, ptr, size);
}

uint32_t astra_host_now_ms(const astra_host *host) {
    if (!HOST_HAS(host, now_ms)) return 0u;
    return host->now_ms(host->ctx);
}

astra_host_result astra_host_clipboard_get_utf8(const astra_host *host, char *buf, size_t cap, size_t *out_len) {
    if (out_len) *out_len = 0u;
    if (buf && cap > 0u) buf[0] = '\0';
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, clipboard_get_utf8)) return ASTRA_HOST_UNSUPPORTED;
    astra_host_result res = host->clipboard_get_utf8(host->ctx, buf, cap, out_len);
    if (res != ASTRA_HOST_OK) {
        if (out_len) *out_len = 0u;
        if (buf && cap > 0u) buf[0] = '\0';
    }
    return res;
}

astra_host_result astra_host_clipboard_set_utf8(const astra_host *host, const char *utf8, size_t len) {
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!utf8 && len > 0u) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, clipboard_set_utf8)) return ASTRA_HOST_UNSUPPORTED;
    return host->clipboard_set_utf8(host->ctx, utf8, len);
}

astra_host_result astra_host_set_cursor(const astra_host *host, astra_cursor cursor) {
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, set_cursor)) return ASTRA_HOST_UNSUPPORTED;
    return host->set_cursor(host->ctx, cursor);
}

astra_host_result astra_host_caret_blink_ms(const astra_host *host, uint32_t *out_ms) {
    if (out_ms) *out_ms = ASTRA_HOST_DEFAULT_CARET_BLINK_MS;
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, caret_blink_ms)) return ASTRA_HOST_UNSUPPORTED;
    return host->caret_blink_ms(host->ctx, out_ms);
}

astra_host_result astra_host_ime_set_rect(const astra_host *host, astra_rect rect) {
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, ime_set_rect)) return ASTRA_HOST_UNSUPPORTED;
    return host->ime_set_rect(host->ctx, rect);
}

astra_host_result astra_host_open_url(const astra_host *host, const char *utf8_url) {
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!utf8_url) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, open_url)) return ASTRA_HOST_UNSUPPORTED;
    return host->open_url(host->ctx, utf8_url);
}

astra_host_result astra_host_play_sound(const astra_host *host, astra_sound_id sound) {
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, play_sound)) return ASTRA_HOST_UNSUPPORTED;
    return host->play_sound(host->ctx, sound);
}

astra_host_result astra_host_file_pick(const astra_host *host, astra_file_pick_kind kind, char *utf8_path, size_t cap, size_t *out_len) {
    if (out_len) *out_len = 0u;
    if (utf8_path && cap > 0u) utf8_path[0] = '\0';
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, file_pick)) return ASTRA_HOST_UNSUPPORTED;
    astra_host_result res = host->file_pick(host->ctx, kind, utf8_path, cap, out_len);
    if (res != ASTRA_HOST_OK) {
        if (out_len) *out_len = 0u;
        if (utf8_path && cap > 0u) utf8_path[0] = '\0';
    }
    return res;
}

astra_host_result astra_host_announce(const astra_host *host, const char *utf8_text) {
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!utf8_text) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, announce)) return ASTRA_HOST_UNSUPPORTED;
    return host->announce(host->ctx, utf8_text);
}

astra_host_result astra_host_present_materials(const astra_host *host, const astra_material_list *list) {
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!list || (list->count > 0u && !list->items)) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, present_materials)) return ASTRA_HOST_UNSUPPORTED;
    return host->present_materials(host->ctx, list->items, list->count);
}

astra_host_result astra_host_transparency_enabled(const astra_host *host, bool *out_enabled) {
    if (!out_enabled) return ASTRA_HOST_INVALID;
    *out_enabled = true; /* Windows' default: transparency effects on */
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, transparency_enabled)) return ASTRA_HOST_UNSUPPORTED;
    bool value = true;
    astra_host_result res = host->transparency_enabled(host->ctx, &value);
    if (res == ASTRA_HOST_OK) *out_enabled = value;
    return res;
}

astra_host_result astra_host_system_palette(const astra_host *host, astra_palette *out_palette) {
    if (!out_palette) return ASTRA_HOST_INVALID;
    *out_palette = (astra_palette){.theme = ASTRA_DARK};
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, system_palette)) return ASTRA_HOST_UNSUPPORTED;
    astra_palette value = {.theme = ASTRA_DARK};
    astra_host_result res = host->system_palette(host->ctx, &value);
    if (res == ASTRA_HOST_OK) *out_palette = value;
    return res;
}

astra_host_result astra_host_popup_open(const astra_host *host, const astra_host_popup_desc *desc, astra_host_popup_handle *out_handle) {
    if (out_handle) *out_handle = 0u;
    if (!host_header_ok(host) || !desc || !out_handle) return ASTRA_HOST_INVALID;
    if (desc->width_dip <= 0 || desc->height_dip <= 0) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, popup_open) || !HOST_HAS(host, popup_close)) return ASTRA_HOST_UNSUPPORTED;
    astra_host_popup_handle h = 0u;
    astra_host_result res = host->popup_open(host->ctx, desc, &h);
    if (res == ASTRA_HOST_OK && h != 0u) {
        *out_handle = h;
        return ASTRA_HOST_OK;
    }
    *out_handle = 0u;
    return res == ASTRA_HOST_OK ? ASTRA_HOST_FAILED : res;
}

astra_host_result astra_host_popup_move(const astra_host *host, astra_host_popup_handle handle, astra_rect anchor_dip,
                                  int32_t width_dip, int32_t height_dip, astra_popup_placement placement) {
    if (!host_header_ok(host) || handle == 0u || width_dip <= 0 || height_dip <= 0) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, popup_move)) return ASTRA_HOST_UNSUPPORTED;
    return host->popup_move(host->ctx, handle, anchor_dip, width_dip, height_dip, placement);
}

astra_host_result astra_host_popup_close(const astra_host *host, astra_host_popup_handle handle) {
    if (!host_header_ok(host) || handle == 0u) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, popup_close)) return ASTRA_HOST_UNSUPPORTED;
    return host->popup_close(host->ctx, handle);
}

astra_host_result astra_host_appearance(const astra_host *host, astra_appearance *out) {
    if (!out) return ASTRA_HOST_INVALID;
    astra_appearance_defaults(out);
    if (!host_header_ok(host)) return ASTRA_HOST_INVALID;
    if (!HOST_HAS(host, appearance)) return ASTRA_HOST_UNSUPPORTED;
    astra_appearance tmp;
    astra_appearance_defaults(&tmp);
    astra_host_result res = host->appearance(host->ctx, &tmp);
    if (res != ASTRA_HOST_OK) return res;
    if (tmp.text_scale_percent < ASTRA_APPEARANCE_TEXT_SCALE_MIN) tmp.text_scale_percent = ASTRA_APPEARANCE_TEXT_SCALE_MIN;
    if (tmp.text_scale_percent > ASTRA_APPEARANCE_TEXT_SCALE_MAX) tmp.text_scale_percent = ASTRA_APPEARANCE_TEXT_SCALE_MAX;
    *out = tmp;
    return ASTRA_HOST_OK;
}
