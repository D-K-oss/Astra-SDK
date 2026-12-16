/* Astra UI: portable font collection, metadata parser, and DirectWrite-compatible face matching. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "font.h"
#include "tree.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Font slope matching DirectWrite DWRITE_FONT_STYLE values. */
typedef enum astra_font_slope {
    ASTRA_FONT_SLOPE_NORMAL  = 0,
    ASTRA_FONT_SLOPE_OBLIQUE = 1,
    ASTRA_FONT_SLOPE_ITALIC  = 2
} astra_font_slope;

/* Font stretch matching OpenType OS/2 usWidthClass and DirectWrite DWRITE_FONT_STRETCH (1..9). */
typedef enum astra_font_stretch {
    ASTRA_FONT_STRETCH_ULTRA_CONDENSED = 1,
    ASTRA_FONT_STRETCH_EXTRA_CONDENSED = 2,
    ASTRA_FONT_STRETCH_CONDENSED       = 3,
    ASTRA_FONT_STRETCH_SEMI_CONDENSED  = 4,
    ASTRA_FONT_STRETCH_NORMAL          = 5,
    ASTRA_FONT_STRETCH_SEMI_EXPANDED   = 6,
    ASTRA_FONT_STRETCH_EXPANDED        = 7,
    ASTRA_FONT_STRETCH_EXTRA_EXPANDED  = 8,
    ASTRA_FONT_STRETCH_ULTRA_EXPANDED  = 9
} astra_font_stretch;

/* Metadata for one validated font face in an astra_fontset. */
typedef struct astra_font_face_info {
    char family[64];
    char legacy_family[64];
    uint16_t weight;         /* 1..999 (400 = Regular, 600 = SemiBold, 700 = Bold) */
    uint8_t stretch;         /* 1..9 (5 = Normal) */
    astra_font_slope slope;     /* Normal, Oblique, Italic */
    uint32_t face_index;     /* Face index within a TTC, or 0 for single-face SFNT */
    const uint8_t *data;     /* Caller-owned font bytes */
    size_t size;             /* Byte length of data */
    uint32_t user_id;        /* Caller-assigned identifier */
    bool valid;
} astra_font_face_info;

/* Portable in-memory font set holding validated faces and a designated fallback face. */
typedef struct astra_fontset {
    astra_allocator alloc;
    astra_font_face_info *faces;
    uint32_t count;
    uint32_t capacity;
    int32_t fallback_index;
} astra_fontset;

/* Initialize an empty font set backed by alloc. */
void astra_fontset_init(astra_fontset *fs, astra_allocator alloc);

/* Release face table storage owned by fs (caller-owned font buffers are not freed). */
void astra_fontset_destroy(astra_fontset *fs);

/* Return the number of faces in data[0..size-1] (1 for single SFNT, N for TTC, 0 if invalid header). */
uint32_t astra_fontset_face_count(const uint8_t *data, size_t size);

/* Validate and check whether face_index in data[0..size-1] matches family_utf8 in any localized WWS,
   typographic, or legacy family name record (ASCII case-insensitive, exact UTF-8 for non-ASCII). */
bool astra_fontset_face_has_family(const uint8_t *data, size_t size, uint32_t face_index, const char *family_utf8);

/* Validate and parse metadata (family, weight, stretch, slope) for one face in data[0..size-1].
   Returns false and zeroes *out on any truncated, corrupt, or unsupported font. */
bool astra_fontset_inspect_face(const uint8_t *data, size_t size, uint32_t face_index, astra_font_face_info *out);

/* Validate and register all faces in data[0..size-1] (single SFNT or TTC).
   Refuses damaged faces without crashing. Returns number of valid faces added. */
uint32_t astra_fontset_add_memory(astra_fontset *fs, const uint8_t *data, size_t size, uint32_t user_id);

/* Set the fallback face slot returned when a requested family is absent or a face is damaged. */
bool astra_fontset_set_fallback(astra_fontset *fs, uint32_t slot);

/* Match (family, weight, stretch, slope) using DirectWrite's WWS matching rules.
   Returns a face slot index in [0, fs->count), or -1 if fs has no valid faces. */
int32_t astra_fontset_match(const astra_fontset *fs, const char *family, uint16_t weight,
                         uint8_t stretch, astra_font_slope slope);

/* Open a face by slot into out_font, falling back to the designated fallback or next valid face
   if the requested slot is invalid or damaged. Returns false only if no valid face exists. */
bool astra_fontset_open(const astra_fontset *fs, int32_t slot, astra_font *out_font);

/* Match (family, weight, stretch, slope) and open the winning face into out_font (or fallback). */
bool astra_fontset_open_match(const astra_fontset *fs, const char *family, uint16_t weight,
                           uint8_t stretch, astra_font_slope slope, astra_font *out_font, int32_t *out_slot);

#ifdef __cplusplus
}
#endif
