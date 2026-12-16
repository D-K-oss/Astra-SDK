/* Astra SDK: Windows host font lookup with bundled fallback (Tier 0). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <astra-os/base.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Heap-allocated font file bytes returned by astra_win_fonts_* lookups; release with astra_win_font_buffer_free. */
typedef struct astra_win_font_buffer {
    ASTRA_MEMORY uint8_t *data;
    size_t size;
    uint32_t face_index; /* Matched face index within a TrueType Collection, or 0 for single-face SFNT. */
} astra_win_font_buffer;

/* Release a font buffer returned by astra_win_fonts_* and zero its fields. */
void astra_win_font_buffer_free(astra_win_font_buffer *buf);

/* Search a single directory for an installed TrueType/OpenType font matching family_utf8 (case-insensitive).
   Returns true and populates out_buf on match; returns false if absent or damaged. */
bool astra_win_fonts_find_family_in_dir(const wchar_t *dir_path, const char *family_utf8, astra_win_font_buffer *out_buf);

/* Search Windows system and per-user Fonts directories (%WINDIR%\Fonts and %LOCALAPPDATA%\Microsoft\Windows\Fonts)
   for an installed font matching family_utf8 (e.g. "Segoe UI Variable"). Returns true on match. */
bool astra_win_fonts_find_family(const char *family_utf8, astra_win_font_buffer *out_buf);

/* Resolve family_utf8 from override_dir (if non-NULL) or Windows Fonts directories; when absent or damaged,
   fall back to a validated copy of fallback_data[0..fallback_size-1] (e.g. bundled Selawik) and set *out_used_fallback. */
bool astra_win_fonts_resolve_or_fallback(const wchar_t *override_dir, const char *family_utf8,
                                      const uint8_t *fallback_data, size_t fallback_size,
                                      astra_win_font_buffer *out_buf, bool *out_used_fallback);

#ifdef __cplusplus
}
#endif
