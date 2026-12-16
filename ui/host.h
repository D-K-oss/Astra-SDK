/* Astra UI: versioned, sized host callback table for all system-owned services. Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "draw.h"
#include "input.h"
#include "material.h"
#include "popup.h"
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Current host callback table ABI version (v1: memory + time; v2: 10-domain table; v3: backdrop materials; v4: pop-ups; v5: appearance). */
#define ASTRA_HOST_VERSION 5u

/* Default WinUI/Windows caret blink period in milliseconds when host does not supply caret_blink_ms. */
#define ASTRA_HOST_DEFAULT_CARET_BLINK_MS 530u

/* Result status returned by host callback wrappers and astra_host_require. */
typedef enum astra_host_result {
    ASTRA_HOST_OK = 0,
    ASTRA_HOST_UNSUPPORTED,
    ASTRA_HOST_INVALID,
    ASTRA_HOST_FAILED,
    ASTRA_HOST_CANCELLED
} astra_host_result;

/* Standard pointer cursor shapes requested by portable controls. */
typedef enum astra_cursor {
    ASTRA_CURSOR_ARROW = 0,
    ASTRA_CURSOR_IBEAM,
    ASTRA_CURSOR_HAND,
    ASTRA_CURSOR_SIZE_WE,
    ASTRA_CURSOR_SIZE_NS,
    ASTRA_CURSOR_WAIT
} astra_cursor;

/* System UI sound cues requested by portable controls. */
typedef enum astra_sound_id {
    ASTRA_SOUND_NONE = 0,
    ASTRA_SOUND_INVOKE,
    ASTRA_SOUND_FOCUS,
    ASTRA_SOUND_SHOW,
    ASTRA_SOUND_HIDE,
    ASTRA_SOUND_GO_BACK
} astra_sound_id;

/* File picker mode requested by portable controls or dialogs. */
typedef enum astra_file_pick_kind {
    ASTRA_FILE_PICK_OPEN = 0,
    ASTRA_FILE_PICK_SAVE,
    ASTRA_FILE_PICK_FOLDER
} astra_file_pick_kind;

/* Opaque generational handle for an owned host pop-up window (0 means invalid or closed). */
typedef uint64_t astra_host_popup_handle;

/* Description of an owned non-activating pop-up requested by portable UI controls. */
typedef struct astra_host_popup_desc {
    astra_rect anchor_dip; /* anchor rectangle in owner client DIPs (16.16 fixed point) */
    int32_t width_dip;  /* requested logical width in 96-DPI DIPs (> 0) */
    int32_t height_dip; /* requested logical height in 96-DPI DIPs (> 0) */
    astra_popup_placement placement;
    ASTRA_CONTEXT void *user;
    void (*paint)(astra_host_popup_handle handle, ASTRA_CONTEXT void *user, astra_surface *surface); /* may be NULL */
    bool (*event)(astra_host_popup_handle handle, ASTRA_CONTEXT void *user, const astra_input_event *event); /* may be NULL */
    void (*on_dismiss)(ASTRA_CONTEXT void *user, astra_host_popup_handle handle); /* may be NULL */
} astra_host_popup_desc;

/* Versioned and sized host callback table filled by Windows (src/host.c) or Astra-OS.
   Caller owns output buffers passed to clipboard_get_utf8 and file_pick; host borrows input
   UTF-8 strings (clipboard_set_utf8, open_url, announce) only for the duration of the call. */
typedef struct astra_host {
    uint32_t version;
    uint32_t size;
    ASTRA_CONTEXT void *ctx;

    /* v1 prefix: memory (all three must be present as a unit) and monotonic millisecond clock. */
    ASTRA_MEMORY void *(*alloc)(ASTRA_CONTEXT void *ctx, size_t size);
    ASTRA_MEMORY void *(*realloc)(ASTRA_CONTEXT void *ctx, ASTRA_MEMORY void *ptr, size_t old_size, size_t new_size);
    void (*free)(ASTRA_CONTEXT void *ctx, ASTRA_MEMORY void *ptr, size_t size);
    uint32_t (*now_ms)(ASTRA_CONTEXT void *ctx);

    /* v2 additions: clipboard, cursor, caret timing, IME, links, sound, files, screen reader. */
    astra_host_result (*clipboard_get_utf8)(ASTRA_CONTEXT void *ctx, char *buf, size_t cap, size_t *out_len);
    astra_host_result (*clipboard_set_utf8)(ASTRA_CONTEXT void *ctx, const char *utf8, size_t len);
    astra_host_result (*set_cursor)(ASTRA_CONTEXT void *ctx, astra_cursor cursor);
    astra_host_result (*caret_blink_ms)(ASTRA_CONTEXT void *ctx, uint32_t *out_ms);
    astra_host_result (*ime_set_rect)(ASTRA_CONTEXT void *ctx, astra_rect rect);
    astra_host_result (*open_url)(ASTRA_CONTEXT void *ctx, const char *utf8_url);
    astra_host_result (*play_sound)(ASTRA_CONTEXT void *ctx, astra_sound_id sound);
    astra_host_result (*file_pick)(ASTRA_CONTEXT void *ctx, astra_file_pick_kind kind, char *utf8_path, size_t cap, size_t *out_len);
    astra_host_result (*announce)(ASTRA_CONTEXT void *ctx, const char *utf8_text);

    /* v3 additions: the frame's material regions, transparency-effects preference, and active system palette.
       present_materials borrows regions only for the duration of the call. */
    astra_host_result (*present_materials)(ASTRA_CONTEXT void *ctx, const astra_material_region *regions, uint32_t count);
    astra_host_result (*transparency_enabled)(ASTRA_CONTEXT void *ctx, bool *out_enabled);
    astra_host_result (*system_palette)(ASTRA_CONTEXT void *ctx, astra_palette *out_palette);

    /* v4 additions: owned non-activating pop-up lifecycle (anchor in owner client DIPs). */
    astra_host_result (*popup_open)(ASTRA_CONTEXT void *ctx, const astra_host_popup_desc *desc, astra_host_popup_handle *out_handle);
    astra_host_result (*popup_move)(ASTRA_CONTEXT void *ctx, astra_host_popup_handle handle, astra_rect anchor_dip,
                                 int32_t width_dip, int32_t height_dip, astra_popup_placement placement);
    astra_host_result (*popup_close)(ASTRA_CONTEXT void *ctx, astra_host_popup_handle handle);

    /* v5 additions: complete system appearance and user settings snapshot. */
    astra_host_result (*appearance)(ASTRA_CONTEXT void *ctx, astra_appearance *out);
} astra_host;

/* Minimum readable table prefix (header: version, size, ctx). */
#define ASTRA_HOST_MIN_SIZE ((uint32_t)(offsetof(astra_host, ctx) + sizeof(((astra_host *)0)->ctx)))

/* Byte size of the v1 host prefix (header + alloc, realloc, free, now_ms). */
#define ASTRA_HOST_V1_SIZE ((uint32_t)(offsetof(astra_host, now_ms) + sizeof(((astra_host *)0)->now_ms)))

/* Byte size of the v2 host prefix (through announce). */
#define ASTRA_HOST_V2_SIZE ((uint32_t)(offsetof(astra_host, announce) + sizeof(((astra_host *)0)->announce)))

/* Byte size of the v3 host prefix (through system_palette). */
#define ASTRA_HOST_V3_SIZE ((uint32_t)(offsetof(astra_host, system_palette) + sizeof(((astra_host *)0)->system_palette)))

/* Byte size of the v4 host prefix (through popup_close). */
#define ASTRA_HOST_V4_SIZE ((uint32_t)(offsetof(astra_host, popup_close) + sizeof(((astra_host *)0)->popup_close)))

/* Byte size of the v5 host prefix (through appearance). */
#define ASTRA_HOST_V5_SIZE ((uint32_t)(offsetof(astra_host, appearance) + sizeof(((astra_host *)0)->appearance)))

/* Validate that host has a supported version (1..ASTRA_HOST_VERSION) and readable header size. */
astra_host_result astra_host_accept(const astra_host *host, const char **out_reason);

/* Check whether a named callback (or "memory" unit) is present within host->size and non-NULL.
   On refusal, sets *out_missing_name to the missing callback name and returns ASTRA_HOST_UNSUPPORTED or ASTRA_HOST_INVALID. */
astra_host_result astra_host_require(const astra_host *host, const char *callback_name, const char **out_missing_name);

/* Return an astra_allocator backed by host's memory callbacks; fails safely if any of alloc/realloc/free is absent. */
astra_allocator astra_host_allocator(const astra_host *host);

/* Allocate zeroed bytes through host; returns NULL if host or any of its three memory callbacks is absent. */
ASTRA_MEMORY void *astra_host_alloc(const astra_host *host, size_t size);

/* Resize memory through host (ptr==NULL allocates, new_size==0 frees); returns NULL if memory unit is absent. */
ASTRA_MEMORY void *astra_host_realloc(const astra_host *host, ASTRA_MEMORY void *ptr, size_t old_size, size_t new_size);

/* Release memory through host; safe no-op if host, ptr, or memory unit is absent. */
void astra_host_free(const astra_host *host, ASTRA_MEMORY void *ptr, size_t size);

/* Return monotonic milliseconds from host, or 0 if now_ms is absent. */
uint32_t astra_host_now_ms(const astra_host *host);

/* Read UTF-8 clipboard text into caller buffer (NUL-terminated); sets *out_len=0 on unsupported/error.
   Passing buf == NULL and cap == 0 queries the required UTF-8 byte length (excluding NUL) without decoding.
   When buf != NULL and cap > 0, writes the longest complete UTF-8 prefix fitting in cap - 1 bytes plus NUL
   and sets *out_len to the full byte length so callers can detect truncation (*out_len >= cap) and retry.
   Returns ASTRA_HOST_OK for empty text (*out_len == 0), ASTRA_HOST_INVALID on invalid arguments, and
   ASTRA_HOST_FAILED when text is absent, busy, or malformed (inspect astra_clipboard_last_error on Windows). */
astra_host_result astra_host_clipboard_get_utf8(const astra_host *host, char *buf, size_t cap, size_t *out_len);

/* Write UTF-8 text to host clipboard; returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_clipboard_set_utf8(const astra_host *host, const char *utf8, size_t len);

/* Request pointer cursor shape from host; returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_set_cursor(const astra_host *host, astra_cursor cursor);

/* Query caret blink period in ms; sets *out_ms=ASTRA_HOST_DEFAULT_CARET_BLINK_MS and returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_caret_blink_ms(const astra_host *host, uint32_t *out_ms);

/* Inform host input method of active caret/composition rectangle; returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_ime_set_rect(const astra_host *host, astra_rect rect);

/* Ask host to open a UTF-8 URL; returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_open_url(const astra_host *host, const char *utf8_url);

/* Ask host to play a UI sound cue; returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_play_sound(const astra_host *host, astra_sound_id sound);

/* Ask host to open a file/folder picker into caller buffer; sets *out_len=0 and NUL-terminates on unsupported/cancel. */
astra_host_result astra_host_file_pick(const astra_host *host, astra_file_pick_kind kind, char *utf8_path, size_t cap, size_t *out_len);

/* Send a UTF-8 accessibility announcement to host screen reader; returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_announce(const astra_host *host, const char *utf8_text);

/* Hand the frame's recorded material regions (count may be 0) to the host compositor; ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_present_materials(const astra_host *host, const astra_material_list *list);

/* Read the system transparency-effects preference; sets *out_enabled=true and returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_transparency_enabled(const astra_host *host, bool *out_enabled);

/* Read the active system theme palette (Light, Dark, or Contrast with system window colour);
   defaults *out_palette to Dark and returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_system_palette(const astra_host *host, astra_palette *out_palette);

/* Open an owned non-activating pop-up via host; sets *out_handle=0 on failure and refuses if popup_close is absent. */
astra_host_result astra_host_popup_open(const astra_host *host, const astra_host_popup_desc *desc, astra_host_popup_handle *out_handle);

/* Reposition or resize an open owned pop-up via host; returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_popup_move(const astra_host *host, astra_host_popup_handle handle, astra_rect anchor_dip,
                                  int32_t width_dip, int32_t height_dip, astra_popup_placement placement);

/* Close an open owned pop-up via host; returns ASTRA_HOST_UNSUPPORTED if absent. */
astra_host_result astra_host_popup_close(const astra_host *host, astra_host_popup_handle handle);

/* Read the complete system appearance and user settings snapshot via host;
   fills deterministic defaults and returns ASTRA_HOST_UNSUPPORTED when absent or ASTRA_HOST_FAILED on callback error. */
astra_host_result astra_host_appearance(const astra_host *host, astra_appearance *out);

#ifdef __cplusplus
}
#endif
