/* Astra SDK: portable Unicode 16.0.0 data, breaking, bidi, normalization, and case folding.
   Freestanding C23: no OS calls, no floating point, no libc, no heap allocation. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Named status codes returned by Unicode APIs that write caller buffers or validate codepoints. */
typedef enum astra_unicode_error {
    /* Operation completed without error. */
    ASTRA_UNICODE_OK = 0,
    /* A required pointer, length, range, or enum argument was invalid. */
    ASTRA_UNICODE_BAD_ARG,
    /* Codepoint exceeded the Unicode scalar limit 0x10FFFF. */
    ASTRA_UNICODE_OUT_OF_RANGE,
    /* Codepoint is in 0x0000..0x10FFFF but has no assigned Unicode Name. */
    ASTRA_UNICODE_NOT_FOUND,
    /* Caller output or scratch buffer is too small; required size was written to out_len (nothing written past capacity). */
    ASTRA_UNICODE_BUFFER_TOO_SMALL
} astra_unicode_error;

/* Unicode General_Category values (30 standard categories, matching UCD DerivedGeneralCategory.txt). */
typedef enum astra_general_category {
    ASTRA_GC_CN = 0,
    ASTRA_GC_LU,
    ASTRA_GC_LL,
    ASTRA_GC_LT,
    ASTRA_GC_LM,
    ASTRA_GC_LO,
    ASTRA_GC_MN,
    ASTRA_GC_MC,
    ASTRA_GC_ME,
    ASTRA_GC_ND,
    ASTRA_GC_NL,
    ASTRA_GC_NO,
    ASTRA_GC_PC,
    ASTRA_GC_PD,
    ASTRA_GC_PS,
    ASTRA_GC_PE,
    ASTRA_GC_PI,
    ASTRA_GC_PF,
    ASTRA_GC_PO,
    ASTRA_GC_SM,
    ASTRA_GC_SC,
    ASTRA_GC_SK,
    ASTRA_GC_SO,
    ASTRA_GC_ZS,
    ASTRA_GC_ZL,
    ASTRA_GC_ZP,
    ASTRA_GC_CC,
    ASTRA_GC_CF,
    ASTRA_GC_CS,
    ASTRA_GC_CO
} astra_general_category;

/* Unicode East_Asian_Width values (UAX #11). */
typedef enum astra_east_asian_width {
    ASTRA_EAW_N = 0,
    ASTRA_EAW_A,
    ASTRA_EAW_F,
    ASTRA_EAW_H,
    ASTRA_EAW_NA,
    ASTRA_EAW_W
} astra_east_asian_width;

/* Unicode Bidi_Class values (UAX #9). */
typedef enum astra_bidi_class {
    ASTRA_BIDI_L = 0,
    ASTRA_BIDI_R,
    ASTRA_BIDI_AL,
    ASTRA_BIDI_EN,
    ASTRA_BIDI_ES,
    ASTRA_BIDI_ET,
    ASTRA_BIDI_AN,
    ASTRA_BIDI_CS,
    ASTRA_BIDI_NSM,
    ASTRA_BIDI_BN,
    ASTRA_BIDI_B,
    ASTRA_BIDI_S,
    ASTRA_BIDI_WS,
    ASTRA_BIDI_ON,
    ASTRA_BIDI_LRE,
    ASTRA_BIDI_LRO,
    ASTRA_BIDI_RLE,
    ASTRA_BIDI_RLO,
    ASTRA_BIDI_PDF,
    ASTRA_BIDI_LRI,
    ASTRA_BIDI_RLI,
    ASTRA_BIDI_FSI,
    ASTRA_BIDI_PDI
} astra_bidi_class;

/* Unicode Bidi_Paired_Bracket_Type values (UAX #9). */
typedef enum astra_bidi_bracket_type {
    ASTRA_BPT_NONE = 0,
    ASTRA_BPT_OPEN,
    ASTRA_BPT_CLOSE
} astra_bidi_bracket_type;

/* Break classification emitted at each boundary position 0..len. */
typedef enum astra_break_type {
    /* Break is prohibited at this boundary. */
    ASTRA_BREAK_NONE = 0,
    /* Break is allowed at this boundary (grapheme, word, or line opportunity). */
    ASTRA_BREAK_ALLOW = 1,
    /* Mandatory line break (BK/CR/LF/NL/EOT) in UAX #14. */
    ASTRA_BREAK_MUST = 2
} astra_break_type;

/* Segmentation algorithm selector for the streaming chunked breaker. */
typedef enum astra_unicode_break_kind {
    ASTRA_BREAK_KIND_GRAPHEME = 0,
    ASTRA_BREAK_KIND_WORD,
    ASTRA_BREAK_KIND_LINE
} astra_unicode_break_kind;

/* Unicode Normalization Form selector (UAX #15). */
typedef enum astra_norm_form {
    ASTRA_NORM_NFD = 0,
    ASTRA_NORM_NFC,
    ASTRA_NORM_NFKD,
    ASTRA_NORM_NFKC
} astra_norm_form;

/* Unicode Case Folding mode selector (CaseFolding.txt statuses C+F, C+S, or C+F+T). */
typedef enum astra_casefold_mode {
    /* Full case folding (statuses C + F). */
    ASTRA_CASEFOLD_FULL = 0,
    /* Simple 1:1 case folding (statuses C + S). */
    ASTRA_CASEFOLD_SIMPLE,
    /* Full case folding with Turkic dotted/dotless I override (statuses C + F + T). */
    ASTRA_CASEFOLD_TURKIC
} astra_casefold_mode;

/* Fixed-size caller-allocated state for streaming chunked grapheme, word, or line breaking.
   Opaque internals; initialize with astra_unicode_breaker_init() before feeding chunks. */
typedef struct astra_unicode_breaker {
    uint8_t kind;
    uint8_t started;
    uint8_t finished;
    uint8_t phase;
    uint32_t prev_cp;
    uint8_t prev_prop;
    uint8_t prev_non_ignorable;
    uint8_t prev_prev_non_ignorable;
    uint8_t ri_odd;
    uint8_t incb_state;
    uint8_t extpic_state;
    uint8_t lb_prev_class;
    uint8_t lb_prev_non_sp;
    uint8_t lb_prev_prev_non_sp;
    uint8_t lb_sp_after;
    uint8_t lb_ri_odd;
    uint8_t lb_brahmic_state;
    uint8_t lb_op_sp;
    uint8_t lb_qu_pi_sp;
    uint8_t lb_is_seen;
    uint8_t lb_nu_state;
    uint8_t lb_hh_after_al;
    uint8_t pending_kind;
    uint8_t pending_first;
    uint32_t pending_cp;
    size_t pending_mid_count;
    uint8_t drain_phase;
    uint8_t drain_first;
    uint8_t drain_tail;
    uint8_t drain_has_tail;
    size_t drain_zeros;
} astra_unicode_breaker;

/* Return the pinned Unicode version string (e.g., "16.0.0"). */
const char *astra_unicode_version(void);

/* Return a stable ASCII name for an astra_unicode_error value. */
const char *astra_unicode_error_name(astra_unicode_error err);

/* Return the General_Category of codepoint cp (ASTRA_GC_CN for unassigned or > 0x10FFFF). */
astra_general_category astra_unicode_general_category(uint32_t cp);

/* Return the 2-letter UCD abbreviation (e.g., "Lu", "Cn") for a General_Category value. */
const char *astra_unicode_general_category_name(astra_general_category gc);

/* Return the East_Asian_Width of codepoint cp (ASTRA_EAW_N for > 0x10FFFF). */
astra_east_asian_width astra_unicode_east_asian_width(uint32_t cp);

/* Return the compact Script identifier of codepoint cp (0 = Unknown). */
uint16_t astra_unicode_script(uint32_t cp);

/* Return the UCD Script name (e.g., "Latin", "Arabic", "Unknown") for a Script identifier. */
const char *astra_unicode_script_name(uint16_t script);

/* Return the Canonical_Combining_Class (0..254) of codepoint cp (0 for > 0x10FFFF). */
uint8_t astra_unicode_ccc(uint32_t cp);

/* Return the UAX #9 Bidi_Class of codepoint cp (including default classes for unassigned ranges; ASTRA_BIDI_L for > 0x10FFFF). */
astra_bidi_class astra_unicode_bidi_class(uint32_t cp);

/* Return the Bidi_Mirroring_Glyph of codepoint cp, or 0 if cp has no mirrored glyph. */
uint32_t astra_unicode_bidi_mirror(uint32_t cp);

/* Return the Bidi_Paired_Bracket_Type of cp and write its canonical paired bracket to *paired_out (0 if none). */
astra_bidi_bracket_type astra_unicode_bidi_bracket(uint32_t cp, uint32_t *paired_out);

/* Write the exact Unicode 16.0.0 character name of cp as a NUL-terminated ASCII string into buf (capacity cap bytes).
   Returns ASTRA_UNICODE_OUT_OF_RANGE for cp > 0x10FFFF, ASTRA_UNICODE_NOT_FOUND for valid unnamed codepoints,
   or ASTRA_UNICODE_BUFFER_TOO_SMALL (setting *out_len to exact byte length excluding NUL without writing past cap). */
astra_unicode_error astra_unicode_name(uint32_t cp, char *buf, size_t cap, size_t *out_len);

/* Compute UAX #29 extended grapheme cluster boundaries for cps[0..len-1], writing len + 1 bytes (0 or 1) into breaks. */
astra_unicode_error astra_unicode_grapheme_breaks(const uint32_t *cps, size_t len, uint8_t *breaks, size_t breaks_cap);

/* Compute UAX #29 word boundaries for cps[0..len-1], writing len + 1 bytes (0 or 1) into breaks. */
astra_unicode_error astra_unicode_word_breaks(const uint32_t *cps, size_t len, uint8_t *breaks, size_t breaks_cap);

/* Compute UAX #14 line break opportunities for cps[0..len-1], writing len + 1 bytes (ASTRA_BREAK_NONE/ALLOW/MUST) into breaks. */
astra_unicode_error astra_unicode_line_breaks(const uint32_t *cps, size_t len, uint8_t *breaks, size_t breaks_cap);

/* Initialize a streaming chunked breaker for grapheme, word, or line segmentation. */
astra_unicode_error astra_unicode_breaker_init(astra_unicode_breaker *st, astra_unicode_break_kind kind);

/* Feed a chunk cps[0..len-1] into a streaming breaker; pass is_end=true on the final chunk to flush trailing boundaries.
   Concatenated outputs across chunks equal the corresponding whole-buffer breaks[0..total_len].
   On ASTRA_UNICODE_BUFFER_TOO_SMALL, *out_written receives the exact minimum breaks_cap needed for this call and nothing is written past breaks_cap. */
astra_unicode_error astra_unicode_breaker_feed(astra_unicode_breaker *st, const uint32_t *cps, size_t len, bool is_end,
                                         uint8_t *breaks, size_t breaks_cap, size_t *out_written);

/* Bounded incremental streaming feed: consumes up to len codepoints from cps (setting *out_consumed)
   and emits up to breaks_cap break bytes into breaks (setting *out_written).
   Never stalls even when a deferred UAX #29 word-break combining-mark run exceeds breaks_cap:
   call repeatedly with remaining input (or len=0, is_end=true) until *out_consumed == len and *out_has_more == false. */
astra_unicode_error astra_unicode_breaker_feed_partial(astra_unicode_breaker *st, const uint32_t *cps, size_t len, bool is_end,
                                                 uint8_t *breaks, size_t breaks_cap,
                                                 size_t *out_consumed, size_t *out_written, bool *out_has_more);

/* Marks an untyped pointer to bytes the program owns or asked for; expands to nothing in C and C++. */
#ifndef ASTRA_MEMORY
#define ASTRA_MEMORY
#endif

/* Return the exact scratch buffer size in bytes required by astra_unicode_bidi_resolve* for a paragraph of len codepoints. */
size_t astra_unicode_bidi_scratch_size(size_t len);

/* Resolve UAX #9 paragraph embedding levels (and optional whole-paragraph visual order) for cps[0..len-1].
   base_level: 0 (LTR), 1 (RTL), or -1 (auto P2/P3). Caller provides scratch[scratch_bytes] (no heap allocation).
   levels_out[levels_cap] receives resolved levels (0..126); order_out (optional, NULL to skip) receives visual-to-logical indices. */
astra_unicode_error astra_unicode_bidi_resolve(const uint32_t *cps, size_t len, int8_t base_level,
                                         ASTRA_MEMORY void *scratch, size_t scratch_bytes,
                                         uint8_t *levels_out, size_t levels_cap,
                                         size_t *order_out, size_t order_cap,
                                         int8_t *resolved_base_out);

/* Resolve UAX #9 embedding levels directly from an array of astra_bidi_class values (for UCD BidiTest.txt verification). */
astra_unicode_error astra_unicode_bidi_resolve_classes(const uint8_t *classes, size_t len, int8_t base_level,
                                                 ASTRA_MEMORY void *scratch, size_t scratch_bytes,
                                                 uint8_t *levels_out, size_t levels_cap,
                                                 size_t *order_out, size_t order_cap,
                                                 int8_t *resolved_base_out);

/* Apply UAX #9 rules L1 (trailing whitespace/separator/isolate reset) and L2 (visual reversal) to soft-wrapped line [line_start, line_end).
   Writes per-line resolved levels into line_levels_out (optional, NULL to skip) and logical paragraph indices into visual_order_out. */
astra_unicode_error astra_unicode_bidi_reorder_line(const uint32_t *cps, const uint8_t *para_levels, size_t para_len,
                                              int8_t resolved_base, size_t line_start, size_t line_end,
                                              uint8_t *line_levels_out, size_t line_levels_cap,
                                              size_t *visual_order_out, size_t visual_order_cap);

/* Normalize src[0..src_len-1] into dst[0..dst_cap-1] (capacity unit: uint32_t codepoints) using UAX #15 form.
   src and dst must not overlap (overlapping buffers return ASTRA_UNICODE_BAD_ARG before writing).
   Always writes the exact required output codepoint count to *out_len; returns ASTRA_UNICODE_BUFFER_TOO_SMALL without writing past dst_cap. */
astra_unicode_error astra_unicode_normalize(astra_norm_form form, const uint32_t *src, size_t src_len,
                                      uint32_t *dst, size_t dst_cap, size_t *out_len);

/* Case-fold src[0..src_len-1] into dst[0..dst_cap-1] (capacity unit: uint32_t codepoints) using mode (unlisted codepoints pass through unchanged).
   src and dst must not overlap (overlapping buffers return ASTRA_UNICODE_BAD_ARG before writing).
   Always writes the exact required output codepoint count to *out_len; returns ASTRA_UNICODE_BUFFER_TOO_SMALL without writing past dst_cap. */
astra_unicode_error astra_unicode_casefold(astra_casefold_mode mode, const uint32_t *src, size_t src_len,
                                     uint32_t *dst, size_t dst_cap, size_t *out_len);

#ifdef __cplusplus
}
#endif
