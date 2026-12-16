---
schema_version: 1
id: text-engine
domain: 01-interface
status: active
title: "TODO-02 -- Text Engine"
---

# TODO-02 -- Text Engine

> **Goal:** Text of every script that Windows shows is shaped, broken, drawn, measured and selected in portable fixed point, and icons come from our own set.

> **Current state:** Updated 2026-12-10 at `d25127f`. `TODO-01-first-controls.md` §5 reads outlines and draws single lines of left-to-right text; §1 (bundled fonts, `ui/fontset.c`, `src/fonts.c`, type ramp) and §3 (`ui/breaks.c`, WinUI-aligned breaking and streaming) are built and verified.

## Inputs

- `docs/specs/2026-11-23-interface-and-apps-design.md`: fixed point, Selawik and Cascadia Code, Segoe only where it is installed.
- `todo/01-interface/TODO-01-first-controls.md` §5: font reading and the rasteriser this file builds on.
- `todo/06-shared/TODO-01-shared-parts.md` §5: Unicode data.
- -> XREF: D09 T05 §1 -- the stable text interface for outside toolkits, over the engine built here

## Outcome

- The published Unicode test sets pass, and the same paragraph breaks at the same places as a WinUI TextBlock.
- `ui/` still calls no system function and uses no floating point.

**Adjacency:** all=not-applicable (a text engine holds no records, settings or reports)

**Adjacency rationale:** Programs own the text; this file draws, measures and breaks it.

## Implementation Order

| Order | Section | Deliverable | Depends On | Status |
| ----- | ------- | ----------- | ---------- | ------ |
| 1 | §1 | Bundled fonts and font lookup | T01 §5, T01 §8 | [x] |
| 2 | §2 | Glyph cache | §1, T01 §10, T01 §11 | [x] |
| 3 | §3 | Line, word and grapheme breaking | T01 §5, D06 T01 §5 | [x] |
| 4 | §4 | Paragraph layout | §1, §3 | [x] |
| 5 | §5 | Caret, hit testing and selection | §4 | [x] |
| 6 | §6 | Icon set | T01 §13 | [x] |
| 7 | §7 | Variable fonts | §1 | [ ] |
| 8 | §8 | Font fallback | §1, D06 T01 §5 | [ ] |
| 9 | §9 | Right-to-left and mixed direction text | §4, §5, D06 T01 §5 | [ ] |
| 10 | §10 | Glyph substitution | §4 | [ ] |
| 11 | §11 | Glyph positioning | §10 | [ ] |
| 12 | §12 | Joining scripts | §9, §10, §11 | [ ] |
| 13 | §13 | Indic and Southeast Asian scripts | §10, §11 | [ ] |
| 14 | §14 | Colour glyphs and emoji | §8, T01 §11, T01 §13 | [ ] |
| 15 | §15 | Astra Symbols Phase B and font build | §6 | [ ] |
| 16 | §16 | Astra Symbols Phase C (Fluent breadth) | §15 | [ ] |

## 1. Bundled fonts and font lookup

> **Started:** 2026-12-10T05:54Z

Selawik and Cascadia Code ship with the SDK under their open licences; Segoe is used only where Windows has it.

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `fonts/` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [x] Add pinned Selawik and Cascadia Code files with their licences to `fonts/`. Done when: `tools/bootstrap.py` verifies the hashes and the notices are in `licenses/`. Cheaper substitute: a download at run time.
- [x] Match family, weight, stretch and slope in `ui/fontset.c`. Done when: 200 requests choose the face DirectWrite chooses from the same files. Cheaper substitute: the first face.
- [x] Ask the host for an installed family in `src/fonts.c`. Done when: Segoe UI Variable is found on Windows 11 and its absence falls back to Selawik. Cheaper substitute: a fixed path.
- [x] Refuse a damaged font and use the next one, in `ui/fontset.c`. Done when: every prefix of each bundled font ends in the fallback. Cheaper substitute: a crash.
- [x] Carry the type ramp (caption, body, body strong, body large, subtitle, title, title large, display) in `ui/theme_data.c`. Done when: sizes and line heights equal the WinUI styles. Cheaper substitute: typed-in sizes.
- [x] Commit: `ui: bundled fonts and lookup`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-10 | §1 | 580a897061c10572216f69269e7007df28341ceb
> **Review:** `docs/reviews/d01-t02-s1.json`

## 2. Glyph cache

> **Started:** 2026-12-10T11:12Z

Glyphs are drawn once per size and position step and kept within a limit.

**Phase:** 1
**Needs:** none
**Surface:** no

**Corrected 2026-12-10:** Folded all 7 Plan Review findings (`docs/reviews/01-interface/D01-T02-s2.md` pass 1) and all 5 follow-up Plan Review findings (`D01-T02-s2.md` pass 2): (1) update all positional `astra_surface` initializers across `ui/`, `src/`, `samples/`, and `tests/` for the trailing `struct astra_glyph_cache *glyphs` field and document the ABI rebuild requirement; (2) compute `astra_font.face_id` during `astra_font_init_face` by hashing the full `data[0..size-1]` font bytes plus `face_index` (distinguishing TTC faces and identical-directory/same-checksum replacement fonts loaded into the same `astra_font` object) plus `astra_glyph_cache_invalidate_face` and `astra_glyph_cache_clear` (tested for selective face invalidation, full clear memory release, and continued drawing); (3) look up the cache BEFORE outline extraction/rasterization (tracking `stats.rasterizations` and verifying zero rasterizations and zero temporary outline allocations on warm hits), compute unclipped glyph bbox and overflow-checked byte size BEFORE allocating any coverage buffer, count ALL cache-owned allocations (buckets, entries, owned axis arrays, coverage) against `max_bytes` under the cache's own `astra_allocator`, cache empty glyphs as zero-payload entries (cold space = 1 miss, warm space = 1 hit, unchanged pixels), bypass oversized/zero-capacity draws to the bounded outline path, and test allocator-observed bytes, oversized glyph under a small clip, and OOM-then-retry; (4) canonicalize `astra_glyph_axis` arrays by ascending `tag` into owned storage, refusing `axis_count > 0 && axes == NULL` and duplicate axis tags without mutating destination or cache, and verifying miss/miss/hit on A/B/A while mutating caller memory between calls and repeating A from another address; (5) specify exact 64-bit Q30 translation + snap order (`qx = floor((x_q30 + ASTRA_TR_ONE/8) / (ASTRA_TR_ONE/4))`, `cell_x = qx >> 2`, `phase_x = qx & 3`, `cell_y = floor((y_q30 + ASTRA_TR_ONE/2) / ASTRA_TR_ONE)`, ties toward +infinity), tested on both sides of zero and across carry boundaries against explicit device-origin outlines, plus scale/rotation/skew against original unsnapped outlines; (6) rasterize full unclipped glyph bbox in `astra_path_rasterize_coverage` with known-answer `uint32_t` coverage inspection (`ASTRA_ONE` and sub-8-bit fractional values) and post-clip reuse at a new origin/clip/tint; (7) drive `tests/fixtures/scroll.txt` through production `astra_text_layout_draw`, independently counting pass-2 glyph draws and verifying `hits + misses + bypasses == total`, `bypasses == 0`, strict `< max_miss_ratio` from `tests/budgets.json`, and at-threshold refusal.

**Build order:**

1. Split `ui/path.c`'s analytic rasterizer into two portable helpers declared in `ui/path.h`: `astra_path_rasterize_coverage` (rasterizing the full unclipped outline bbox into a tight integer device-pixel box and exact 17-bit `[0, ASTRA_ONE]` `uint32_t` coverage buffer) and `astra_path_blend_coverage` (blending that `[0, ASTRA_ONE]` coverage into `astra_surface` through `astra_layer_blend_pixel` when `surface->layers != NULL` or `blend_direct` otherwise, honouring surface bounds, clips, and opacity layers byte-for-byte identically to `astra_path_fill_argb`). Add `uint64_t face_id` to `astra_font` (`ui/font.{h,c}`, computed from SFNT header/table-directory/head/name checksums + `face_index`), add optional `struct astra_glyph_cache *glyphs` to `astra_surface` (`ui/draw.h`), and update all positional `astra_surface` initializers across `ui/`, `src/`, `samples/`, and `tests/`. Done when: everything builds cleanly under `-Werror -Wmissing-field-initializers`, `astra_path_rasterize_coverage` produces verified `ASTRA_ONE` and sub-8-bit fractional `uint32_t` coverage, and `astra_path_rasterize_coverage` + `astra_path_blend_coverage` matches `astra_path_fill_argb` byte-for-byte.
2. Implement portable fixed-point `ui/glyphs.{h,c}` (registered in `parts.json` under `ui`, `tests/fixtures/header_cxx.cpp`, and `docs/guide/drawing.md`): O(1) hash table + intrusive doubly-linked LRU backed by its own `astra_allocator` (caller detaches `surface->glyphs = NULL` before `astra_glyph_cache_destroy`), strictly accounting for ALL cache-owned allocations (bucket table, entry nodes, canonicalized owned `astra_glyph_axis` copies sorted ascending by `tag`, and coverage buffers) against `max_bytes`, checking outline bbox + overflow-safe byte size BEFORE allocating any coverage buffer and bypassing oversized or zero-capacity requests to the bounded outline path while returning `true` for empty glyphs. Implement exact 64-bit Q30 device-space snapping (`cell_x = qx >> 2`, `phase_x = qx & 3`, `cell_y = round_half_up_pos(y_q30)`) shared by both cached and uncached draws in `astra_font_draw_glyph` (`ui/font.c`) for identity/pure-translation transforms, bypassing to the unsnapped outline path on scale/rotate/skew (`stats.bypasses++`). Expose `astra_glyph_cache_draw_axes`, `astra_glyph_cache_invalidate_face`, and `astra_glyph_cache_clear`. Done when: `ui/glyphs.c` compiles freestanding with zero OS calls, zero floats, and zero libc, and `tools/check_parts.py` passes.
3. Add `tests/fixtures/scroll.txt` (1,000+ lines of varied prose), `tests/fixtures/test_glyphs.c` (`test-glyphs` in `CMakeLists.txt`), a `glyph_cache_scroll` max-miss-ratio budget in `tests/budgets.json` (keeping `tools/bench.py` untouched), and `tests/test_text.py` checks verifying: (a) known-answer `uint32_t` coverage values (`ASTRA_ONE` and sub-8-bit fractional), post-clip cache hit at a different integer origin/clip/tint with full-outline parity, and two visibly different faces loaded into the same `astra_font` object; (b) exact Q30 snap boundaries on both sides of zero and across carry boundaries vs explicit device-origin outlines, plus scale/rotation/skew bypasses vs original unsnapped outlines; (c) axis-key miss/miss/hit on A/B/A with caller-array mutation and distinct address, canonical unsorted-tag equivalence, and NULL-pointer refusal; (d) known-answer LRU eviction order, oversized glyph under small clip, OOM-then-retry, empty-glyph success, and 1,000,000 random requests strictly within allocator-observed `max_bytes` with zero leaks; (e) `tests/fixtures/scroll.txt` driven through production `astra_text_layout_draw` (4 MB cache, warm-up + 1,000 lines down and back), independently counting pass-2 glyph draws, verifying `hits + misses + bypasses == total`, `bypasses == 0`, strict `< max_miss_ratio`, at-threshold failure, and planted key/eviction fault failure. Done when: `tests/test_text.py`, `tools/check_parts.py`, `tools/site/build.py --check`, `bosun run -- python3 tools/build.py`, and `build.yml` exit 0.

- [x] Cache coverage by face with its resolved axis values, size, glyph and quarter-pixel step in `ui/glyphs.c`. Done when: cached and uncached frames are equal byte for byte, with two sets of axis values drawn in turn. Cheaper substitute: face and size.
- [x] Keep to a byte limit by least recent use in `ui/glyphs.c`. Done when: a million random requests stay under the limit and are right. Cheaper substitute: growing without end.
- [x] Draw through clips, layers and transforms in `ui/glyphs.c`. Done when: frames equal the uncached draw. Cheaper substitute: no clip.
- [x] Measure hits for a fixed workload in `tests/budgets.json`: `tests/fixtures/scroll.txt`, a 4 MB cache, one pass to warm it, then 1,000 lines down and back. Done when: under 1 percent of the glyphs drawn in the second pass are new. Cheaper substitute: any page.
- [x] Commit: `ui: glyph cache`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-10 | §2 | 1a778613b3eb393a2830a48d0f2b785e7b972d7a
> **Review:** `docs/reviews/d01-t02-s2.json`

## 3. Line, word and grapheme breaking

> **Started:** 2026-12-10T07:29Z

Where a line may break, where a word ends and what counts as one character.

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Corrected 2026-12-10:** Folded all 5 Plan Review findings (`docs/reviews/01-interface/D01-T02-s3.md`): (1) route production `ui/text.c` (`astra_text_layout_build` and `astra_text_layout_measure`) through `ui/breaks.c` across `NoWrap`, `Wrap`, and `WrapWholeWords` (consuming `ASTRA_BREAK_MUST` from `ui/breaks.c` rather than duplicating mandatory-separator classification in `ui/text.c`), and exercise `astra_text_layout_build` directly in the 500-paragraph comparison; (2) add bounded incremental draining (`astra_unicode_breaker_feed_bounded` / drainable pending output) in `parts/unicode/unicode.{h,c}` so an arbitrarily long deferred combining-mark run (larger than scratch) makes progress in fixed scratch memory on both letter resolution and EOF; (3) compare all 200 grapheme/word key scripts against a real WinUI 3 `TextBox` caret-position oracle and all 500 paragraphs against real WinUI 3 `TextBlock` exact source ranges (explicitly converting UTF-16 positions to UTF-8 byte offsets, preserving trailing spaces); (4) specify exact navigation and stream edge contracts (byte 0, end-of-text, interior-scalar/interior-cluster offsets, out-of-range clamping, empty input, empty intermediate chunks, final flush, and EOF truncated UTF-8 maximal-subpart U+FFFD replacement verified against explicit `(byte_offset, break_class)` pairs); (5) make `tests/test_text.py`'s ownership check reject both UAX #14/#29 tables and table-free conditional rules in `ui/`, proven with a planted table-free conditional rule.

**Build order:**

1. Add bounded incremental drain (`astra_unicode_breaker_feed_partial` / drainable pending count) to `parts/unicode/unicode.{h,c}` so a deferred UAX #29 word-break run (e.g. letter + apostrophe + N combining marks > scratch cap + letter/EOF) drains in bounded scratch chunks without stalling. Done when: `parts/unicode` tests verify pending runs larger than scratch drain cleanly on both letter resolution and `is_end=true` with output identical to whole-buffer breaking.
2. Add portable `ui/breaks.{h,c}` (registered in `parts.json` under `ui`, `tests/fixtures/header_cxx.cpp`, and `docs/guide/drawing.md`) delegating all UAX #14 and UAX #29 segmentation exclusively to `parts/unicode/unicode.h` with zero break tables or UAX #14/#29 rules in `ui/`, and route `ui/text.c` (`astra_text_layout_build`, `astra_text_layout_measure`) through `ui/breaks.c` across `NoWrap`, `Wrap`, and `WrapWholeWords` (consuming `ASTRA_BREAK_MUST` directly). Implement: (a) UTF-8 byte-offset grapheme navigation (`astra_breaks_next_grapheme`, `astra_breaks_prev_grapheme`) and WinUI `TextBox` word navigation (`astra_breaks_next_word`, `astra_breaks_prev_word`) with explicit edge contracts (0 at start, `len` at end, interior scalar/cluster snaps to enclosing start for `prev` and enclosing end for `next`, `pos > len` clamps to `len`); (b) line-break opportunity computation with every WinUI/DirectWrite deviation explicitly named and documented in `ui/breaks.c`; and (c) bounded-memory streaming UTF-8 chunked breaker (`astra_breaks_stream`) carrying partial UTF-8 bytes and bounded `astra_unicode_breaker` state across arbitrary chunk splits, including empty chunks and EOF maximal-subpart U+FFFD flush. Done when: `ui/breaks.c` compiles freestanding with zero OS calls, zero floats, and zero libc, and `tools/check_parts.py` passes.
3. Add `tests/fixtures/test_breaks.c` (`test-breaks` in `CMakeLists.txt`), `reference/App.xaml.cs` live WinUI 3 `TextBox` (200 key scripts) + `TextBlock` (500 paragraphs) probes wired into `tests/test_live.py`, and `tests/test_text.py` verifying: (a) static source scan rejecting both UAX #14/#29 break tables and table-free conditional UAX rules in `ui/` (proven by planting a table-free conditional rule in a temp copy); (b) all 200 grapheme/word key scripts matching real WinUI 3 `TextBox` UTF-16-to-UTF-8 caret positions plus explicit edge-contract assertions; (c) all 500 paragraphs broken through `astra_text_layout_build` matching real WinUI 3 `TextBlock` exact source ranges at matched font/size/width/wrap mode (and failing if a named WinUI adjustment is bypassed); (d) streaming chunked breaking across 1/3/7-byte and random cuts, empty input/chunks, truncated UTF-8 at EOF against explicit `(byte_offset, break_class)` pairs, a combining-mark run larger than scratch, and a multi-megabyte stream in fixed scratch memory. Done when: `tests/test_text.py`, `tools/check_parts.py`, `tools/site/build.py --check`, `bosun run -- python3 tools/build.py`, and `build.yml` (`ubuntu-latest`, `windows-latest`, `live`) exit 0.

- [x] Use the standard breaks of `parts/unicode/` in `ui/breaks.c`. Done when: no break table or rule of UAX 14 or 29 is in `ui/`, checked by `tests/test_text.py`. Cheaper substitute: a second copy.
- [x] Move by word and grapheme through them in `ui/breaks.c`. Done when: 200 recorded key scripts equal real WinUI. Cheaper substitute: code points.
- [x] Match WinUI where it differs, with each difference named in `ui/breaks.c`. Done when: 500 paragraphs break at the words of a WinUI TextBlock with the same font. Cheaper substitute: the standard alone.
- [x] Break text longer than memory allows in pieces in `ui/breaks.c`. Done when: cut text gives the same breaks as whole text. Cheaper substitute: one buffer.
- [x] Commit: `ui: line, word and grapheme breaking`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-10 | §3 | 9bb8dd59e6c5ca98eb00c230820d594d5c132529
> **Review:** `docs/reviews/d01-t02-s3.json`

## 4. Paragraph layout

> **Started:** 2026-12-10T20:04Z

**Corrected 2026-12-10:** re-planned with `todo-graph.py replan`; the build first began at 2026-12-10T13:13Z; its review chain is kept as `docs/reviews/01-interface/D01-T02-s4-chain1.md`.

Runs of different fonts and sizes become lines with alignment, trimming, tabs and white space rules.

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Corrected 2026-12-10:** Folded all 6 Claude Opus 5.5 plan-advice points, all 10 initial Astra Plan Review findings (`docs/reviews/01-interface/D01-T02-s4-chain1.md`), and all 3 re-plan findings (`docs/reviews/01-interface/D01-T02-s4.md`): (1) single portable multi-run layout engine in `ui/paragraph.{h,c}` with `ui/text.c` refactored as a thin 1-run wrapper preserving `ui/text.h`'s API/ABI and source-freeing contract; (2) 64-bit 48.16 fixed-point document Y coordinates (`int64_t`) on `astra_para_line`, `astra_para_glyph`, `astra_para_decor_rect`, and `astra_paragraph.height` with viewport-clipped `astra_paragraph_draw(surface, alloc, para, int64_t origin_x, int64_t origin_y)` so 10,000+ line documents (~160,000 px) never saturate 16.16 `astra_fixed`; (3) `ui/font.{h,c}` parses `post` (`underline_position`, `underline_thickness`) and `OS/2` (`strikeout_position`, `strikeout_size`) with explicit documented fallbacks when absent and strict refusal on truncated tables, documenting rebuild requirements for both `astra_font` and by-value `astra_font_get_metrics`; (4) shaping splits only on `(font, font_size)` changes (paint-only run boundaries preserve kerning) while grapheme clusters crossing run boundaries stay atomic across wrap/trim; (5) explicit two-tier alignment/justification contract (Tier 1 expands inter-word ASCII space gaps up to +1.0x each space's nominal advance via pure-threshold `cap_i <= q` water-filling; Tier 2 distributes any remaining deficit across eligible non-space inter-glyph gaps, deterministic remainder distribution, `WrapWholeWords` effective width, left-aligned final/hard-break/trimmed/zero-gap lines, interior cluster + right-edge verification within 1/64 px); (6) explicit trimming + `MaxLines` contract verified against real WinUI 3 at finite width (`NoWrap` and wrapped) observing actual visible prefix + ellipsis (covering exact fit, narrower than ellipsis, `MaxLines` 0/1, newline hiding text, cross-run word, combining mark, font lacking U+2026, and Char-vs-Word swap failure); (7) explicit whitespace (`Preserve`, `Collapse`, `PreserveNoWrap`) and tab-stop contract (strictly greater next stop, default tab width past last stop, reset on soft wrap, hard breaks honored in `PreserveNoWrap`) with 60-case table asserting byte ranges, widths, and post-tab glyph X; (8) `astra_paragraph` owns copies of text, runs, and tab stops (caller retains only `astra_font*`), rejects interior UTF-8 or overflowing edits, commits edits atomically (leaving prior paragraph intact on OOM/error), tracks per-paragraph `widest_token_w` plus `last_measured_lines` and `last_measured_tokens`, handles CRLF split/join, separator edits, style-boundary paste, `WrapWholeWords` widest-token grow/shrink/tie/remove, and intra-block soft-wrapped tail edits in a single 10,000-line soft-wrapped paragraph with `last_measured_lines < 10` matching a fresh full build; (9) `reference/Dump.cs` walks each `Run`'s own `ContentStart` with vertical-interval grouping and explicit independent SFNT-metric expected baseline verification across mixed-font/mixed-size runs in both orders (catching a uniform +1 px displacement), plus pixel verification of highlight-behind-glyphs and underline/strikethrough; (10) receipt explicitly cites the named `live` paragraph test executing and passing with verified case counts.

**Build order:**

1. Extend `ui/font.{h,c}` (`astra_font_metrics`) to parse `post` (`underline_position`, `underline_thickness`, requiring `post_len >= 12` when present) and `OS/2` (`strikeout_position`, `strikeout_size`, requiring `os2_len >= 30` when present) with documented fallbacks when tables are absent (`underline_position = -upem/10`, `underline_thickness = max(1, upem/20)`, `strikeout_position = upem/3`, `strikeout_size = max(1, upem/20)`) and refusal (`false`) on truncated tables; document rebuild requirement for `astra_font` and `astra_font_get_metrics` in `docs/guide/drawing.md`. Done when: bundled fonts match SFNT `post`/`OS/2` fields, synthetic absent-table fonts use exact fallbacks, and truncated `post`/`OS/2` tables are refused.
2. Implement portable `ui/paragraph.{h,c}` (registered in `parts.json`, `tests/fixtures/header_cxx.cpp`, and `docs/guide/drawing.md`) using `int64_t` 48.16 document Y coordinates, zero OS calls, zero floats, and zero libc: (a) multi-run shared-baseline shaping (`max(ascent)`, `max(-descent + line_gap)` per line, kerning across paint-only run boundaries, split on `(font, font_size)` changes, atomic cross-run grapheme clusters); (b) Left, Center, Right, and Justify alignment; (c) `CharacterEllipsis` and `WordEllipsis` trimming with `max_lines` and finite-width `NoWrap` overflow (U+2026 or `"..."` fallback in last visible run style); (d) `Preserve`, `Collapse`, `PreserveNoWrap` whitespace + explicit/default tab stops; (e) `astra_para_decor_rect` emission and viewport-clipped `astra_paragraph_draw` (highlight behind glyphs, underline/strikethrough on top); (f) owned text/runs/tab-stops and atomic `astra_paragraph_edit` (rejecting interior UTF-8 offsets, preserving prior state on OOM, tracking per-paragraph `widest_token_w`, `last_measured_lines`, and `last_measured_tokens`). Refactor `ui/text.c` into a thin 1-run wrapper over `ui/paragraph.c`. Done when: `tools/check_parts.py` and existing `tests/test_text.py` pass with zero regressions, including freeing source text before `astra_text_layout_draw`.
3. Add `tests/fixtures/test_paragraph.c` (`test-paragraph` in `CMakeLists.txt`), `ParagraphLayoutTest` in `tests/test_text.py`, and live WinUI 3 `paragraph_live_batch` probe in `reference/App.xaml.cs` + `reference/Dump.cs` + `tests/test_live.py` covering all 6 criteria, all edge cases from plan review (10,000-line non-saturated baselines + viewport-relative draw, independent visible-prefix trimming check at 100 widths, per-run `ContentStart` mixed-size baseline oracle in both orders, interior-cluster 1/64 px justify parity, 60-case whitespace/tab table, pixel-verified decorations + absent/truncated font tables, OOM-retry + random/deterministic incremental edits with `last_measured_lines < 10` and `last_measured_tokens` bounded), and planted-fault mutation checks. Done when: `tests/test_text.py`, `tools/check_parts.py`, `tools/site/build.py --check`, `bosun run -- python3 tools/build.py`, and `build.yml` (`ubuntu-latest`, `windows-latest`, and the named paragraph test in `live`) exit 0.

- [x] Lay out styled runs on shared baselines in `ui/paragraph.c`. Done when: line rectangles equal real WinUI's for mixed sizes. Cheaper substitute: one style.
- [x] Align left, centre, right and justified in `ui/paragraph.c`. Done when: glyph positions equal real WinUI within 1/64 unit. Cheaper substitute: left only.
- [x] Trim by character and word with an ellipsis and a line limit in `ui/paragraph.c`. Done when: the visible text equals real WinUI's at 100 widths. Cheaper substitute: cutting pixels.
- [x] Keep, collapse and wrap white space, and place tab stops, in `ui/paragraph.c`. Done when: a table of 60 cases passes. Cheaper substitute: collapsing always.
- [x] Draw underline, strikethrough and highlight in `ui/paragraph.c`. Done when: their rectangles equal the font's metrics. Cheaper substitute: fixed offsets.
- [x] Lay out again only what an edit changed, in `ui/paragraph.c`. Done when: random edits equal a full layout, and the counted lines measured stay under 10 for an edit at the end of 10,000. Cheaper substitute: full layout.
- [x] Commit: `ui: paragraph layout`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-11 | §4 | 1ad15fe13adc8c4739776ae42dabbd2c55ac0e05
> **Review:** `docs/reviews/d01-t02-s4.json`

## 5. Caret, hit testing and selection

> **Started:** 2026-12-10T16:24Z

From a point to a text position and back.

**Phase:** 1
**Needs:** windows-host, display-session
**Surface:** no

**Corrected 2026-12-10:** Folded all 6 Claude Opus 5.5 plan-advice points and all 8 Astra Plan Review findings (`docs/reviews/01-interface/D01-T02-s5.md`): (1) `astra_win_host_init` does not yet wire Win32 `GetCaretBlinkTime` (owned by `D07 T01 §3` in Phase 2), so `astra_caret_blink` queries portable `astra_host_caret_blink_ms(host, &ms)` (falling back to `ASTRA_HOST_DEFAULT_CARET_BLINK_MS = 530` when absent/failed, treating `0` and `UINT32_MAX` as steady/never-blink), exposes `astra_caret_blink_next_delay_ms` so callers merge `min(frame_delay, caret_delay)` without displacing pending repaints, and rechecks focus + latest activity deadline before toggling (tested with a fake clock through an actual on/off/on pixel cycle, activity just before expiry, request refusal, pending repaint during focus loss, focus regain, absent/failed host, `0`, and `UINT32_MAX`); (2) block-local navigation converts between document and `astra_para_block` offsets and explicitly crosses hard breaks (`blk->byte_end <-> blk->byte_next`, treating `\r\n` as one crossing), with `Ctrl+Up` moving to current block start (or previous block start when already at start) and `Ctrl+Down` moving to next block start (or `text_len`), tested forward and backward across `a\r\n\r\nb` including Shift extension; (3) represent positions as `astra_caret_pos { uint32_t byte_offset; astra_caret_affinity affinity; }` (`ASTRA_CARET_LEADING` vs `ASTRA_CARET_TRAILING`) with `astra_caret_normalize_pos` after edits, defining separate logical vs visible mapping for collapsed whitespace, soft hyphens, trimming, and `MaxLines` (`Ctrl+End` lands at `text_len`, draws at the end of the last visible line, and `Left` steps back into visible text) and grouping all glyphs of a grapheme cluster (including cross-run combining sequences) before midpoint hit testing (`<= mid` leading, `> mid` trailing) across tabs, trailing spaces, all-whitespace lines, and ellipsis-only lines; (4) declare complete public output/drawing contracts: 48.16 paragraph-local coordinates, `caret_width <= 0` defaulting to `ASTRA_ONE` and `viewport_height <= 0` defaulting to one line height, two-pass count discovery for `astra_caret_selection_rects` (always writes full required count to `*out_count`, returns `true` for `out_rects == NULL` count query, returns `false` if `cap < required`, emits 0 rects for equal byte offsets regardless of opposite wrap affinities, and identical rects when `anchor`/`active` are reversed), and viewport clipping before narrowing 48.16 coordinates in `astra_caret_draw_selection` and `astra_caret_draw_caret` (pixel-tested at nonzero origin and >32,767 px Y); (5) WinUI 3 live oracle maps `Run.ContentStart` to UTF-8 grapheme boundaries (handling surrogate pairs and soft-wrap `LogicalDirection.Backward`/`Forward`), compares 200 distinct strings via `RichTextBlock` `GetCharacterRect` + pixel-by-pixel `GetPositionFromPoint` in control-local DIPs, compares multi-line selection coverage via `RichTextBlock.Select` (including empty middle lines, selected newlines, trailing spaces, and next-line-start end), and verifies recorded key scripts (non-Shift collapse from both directions, Shift reversal through anchor, sticky `preferred_x` across short/mixed-height lines, `PageUp`/`PageDown` near document ends with fixed viewport) against real WinUI 3 keyboard focus + active-endpoint read-back; (6) wire `ui/caret.{h,c}` in `parts.json`, `tests/fixtures/header_cxx.cpp`, `docs/guide/drawing.md`, `tools/winvm/live.py`, `CMakeLists.txt`, and `tests/test_text.py`, and require `test_live_caret_hit_test_and_selection_match_winui` to execute and assert exact sample counts (200 strings, every pixel, every script step, every selection case).

**Build order:**

1. Add portable `ui/caret.{h,c}` (zero OS calls, zero floats, zero libc; registered in `parts.json` under `ui`, `tests/fixtures/header_cxx.cpp`, `docs/guide/drawing.md`, and `tools/winvm/live.py`) over `ui/paragraph.h`, `ui/breaks.h`, `ui/host.h`, and `ui/frame.h`: (a) `astra_caret_pos { uint32_t byte_offset; astra_caret_affinity affinity; }`, `astra_caret_normalize_pos`, and `astra_caret_rect_for_pos(para, pos, caret_width, &out_rect)` (48.16 paragraph-local coords, `caret_width > 0`, handling empty paragraphs, soft-wrap `TRAILING`/`LEADING`, mixed-size lines, collapsed whitespace, soft hyphens, trailing spaces, and trimmed/`MaxLines` tails); (b) `astra_caret_hit_test(para, int64_t x, int64_t y, astra_caret_hit *out)` grouping multi-glyph grapheme clusters before midpoint splitting (`<= mid` leading, `> mid` trailing), clamping above/below/left/right, and mapping synthetic ellipsis glyphs (`byte_len == 0`) to the trimmed boundary; (c) `astra_caret_nav` (`anchor`, `active`, `preferred_x`, `has_preferred_x`) and `astra_caret_move(para, &nav, action, extend_selection, viewport_height)` covering Left/Right (block-local grapheme + hard-break crossing treating `\r\n` as one step), Ctrl+Left/Right (block-local word + hard-break crossing), Up/Down (sticky `preferred_x`), Home/End (visual line), Ctrl+Home/Ctrl+End (document), Ctrl+Up/Ctrl+Down (block start transitions), PageUp/PageDown (by `viewport_height`), non-Shift collapse to min/max endpoint, and Shift extension/reversal; (d) two-pass `astra_caret_selection_rects(para, anchor, active, out_rects, cap, &out_count)` (0 rects when `anchor.byte_offset == active.byte_offset`, symmetric on reversed endpoints, visible newline stub on selected empty/middle lines) plus viewport-clipped `astra_caret_draw_selection` and `astra_caret_draw_caret`; (e) `astra_caret_blink` reading `astra_host_caret_blink_ms` (530 ms fallback on absent/failed, `0`/`UINT32_MAX` steady), exposing `astra_caret_blink_next_delay_ms` for earliest-deadline merging and `astra_caret_blink_step` with focus/activity recheck and request-refusal safety. Done when: `ui/caret.c` compiles freestanding with zero warnings and `tools/check_parts.py` passes.
2. Add `tests/fixtures/test_caret.c` (`test-caret` in `CMakeLists.txt`) with `--self-test` and `--probe <spec> <font1> <font2>` modes, plus `CaretTest` in `tests/test_text.py`, covering: (a) caret rects across empty, soft-wrap (`LEADING` vs `TRAILING`), mixed-size, collapsed-whitespace, soft-hyphen, trimmed/`MaxLines` (`Ctrl+End` + `Left` return), and `astra_caret_normalize_pos` after edit; (b) pixel-by-pixel hit testing across wrapped lines, mixed sizes, cross-run combining sequences, tabs, trailing spaces, all-whitespace lines, ellipsis-only lines, inter-line gaps, and past-bounds clamping; (c) key scripts forward and backward through `a\r\n\r\nb`, non-Shift collapse from both directions, Shift reversal through anchor, sticky `preferred_x` across short/mixed-height lines, `Ctrl+Up/Down`, `Ctrl+Home/End`, `PageUp/PageDown` near document ends, and O(block) scaling; (d) two-pass count discovery + undersized buffer refusal + 0-rect equal-offset opposite-affinity + reversed-endpoint symmetry + viewport-clipped pixel proof of `astra_caret_draw_selection` and `astra_caret_draw_caret` at nonzero origin and >32,767 px Y; (e) fake-clock recording-host blink test covering full on->off->on pixel cycle, activity just before expiry, request refusal, pending repaint preserved across focus loss, focus regain, absent/failed host, `0`, and `UINT32_MAX`. Done when: `tests.test_text.CaretTest` passes and planted faults fail.
3. Add real WinUI 3 `caret_live_batch` probe in `reference/App.xaml.cs` (mapping `Run.ContentStart` to UTF-8 grapheme boundaries for `RichTextBlock` `GetCharacterRect`, `GetPositionFromPoint`, and `RichTextBlock.Select` selection coverage, plus focusable keyboard oracle reading active endpoint + anchor + visual line for recorded key scripts) and `test_live_caret_hit_test_and_selection_match_winui` in `tests/test_live.py` asserting exact counts (200 distinct strings, full pixel-sweep samples, every script step, every selection case). Done when: `tests/test_text.py`, `tools/check_parts.py`, `tools/site/build.py --check`, `bosun run -- python3 tools/build.py`, and `build.yml` (`ubuntu-latest`, `windows-latest`, and the named caret test executing and passing in `live`) exit 0.

- [x] Give the caret rectangle for a position in `ui/caret.c`. Done when: positions equal real WinUI's in 200 strings. Cheaper substitute: average widths.
- [x] Give the position for a point in `ui/caret.c`. Done when: clicking every pixel of a line agrees with real WinUI. Cheaper substitute: nearest start.
- [x] Move by character, word, line, paragraph and page in `ui/caret.c`. Done when: recorded key scripts give equal positions. Cheaper substitute: characters only.
- [x] Give selection rectangles across lines in `ui/caret.c`. Done when: they equal real WinUI's. Cheaper substitute: one box.
- [x] Blink at the host's rate and stop while typing, in `ui/caret.c`. Done when: the recording host sees the rate and the pause. Cheaper substitute: a fixed rate.
- [x] Commit: `ui: caret, hit testing and selection`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-11 | §5 | 122e1527fab895679a4082605e1640d0bc0a157a
> **Review:** `docs/reviews/d01-t02-s5.json`

## 6. Icon set

> **Started:** 2026-12-11T08:55Z

WinUI templates name Segoe Fluent Icons glyphs. Segoe cannot be redistributed, so each glyph a template or program uses has our own drawing in the same rectangle.

**Phase:** 1
**Needs:** windows-host, display-session
**Surface:** no

**Corrected 2026-12-11:** Folded all 6 Claude Opus 5.5 plan-advice points and all 8 Astra Plan Review findings plus 2 P3 details (`docs/reviews/01-interface/D01-T02-s6.md`): (1) moved Phases B (1,533 Segoe codepoints + `Astra Symbols` TTF/COLR v0 font build) and C (~3,500 Fluent breadth + `icons/index.json`) into Phase 3 sections `§15` and `§16` so Phase 1 and `D05 T02 §2` are unblocked; (2) wire BOTH real template icon consumers (`TextBlock.Text` for TextBox clear button and `FontIcon.Glyph` for ListView selection check) alongside `Path.Data` in `ui/tree.c` and `ui/states.c`, verifying both compiled templates paint through their normal tree entry point (foreground changes on clear button; visible -> hidden -> visible cycle on selection check); (3) audit icon-bearing template slots independently of their `Data` strings in `tools/winui/templates.py` so a changed Microsoft path literal in an icon-bearing slot is refused with `file:line` while ordinary authored `Path.Data` fixtures still compile; (4) preserve existing `astra_icon_id` enum values (`ASTRA_ICON_NONE=0`, `ASTRA_ICON_DISMISS=1` aliased with `ASTRA_ICON_CLEAR` for `U+E894`, `ASTRA_ICON_CHECKMARK=2` aliased with `ASTRA_ICON_CHECK_MARK` for `U+E73E`, `ASTRA_ICON_WINDOW_MAXIMIZE=3`, `ASTRA_ICON_WINDOW_RESTORE=4`, plus distinct `ASTRA_ICON_CANCEL` for `U+E711`/`U+E10A`) and keep the 3 documented `astra_path_sdk_*` functions in `ui/path.h`, testing all 203 manifest codepoints and all 13 legacy aliases; (5) define `astra_icon_has_style` and deterministic fallback to `ASTRA_ICON_REGULAR` for the 400 unavailable `(glyph, style, grid)` combinations while the pixel oracle verifies all 818 authored combinations; (6) select the 16 vs 20 px grid from device-pixel size (`<= 18` dev px -> 16 px grid, `> 18` -> 20 px grid), preserve the full authored `0..16`/`0..20` viewBox centered uniformly inside `bounds` (tested at 12 DIPs clear button, 16 DIPs at 125% scale = 20 dev px, rectangular caption slot, and inherited RTL -> LTR); (7) restore static icon intrinsic size and pixels in `ui/states.c` when a dynamic `Data` override ends, keep intentionally empty `Data=""` blank even in debug, and extend `tests/fixtures/test_path.c` for measure read-back after override exit; (8) provision `resvg-py` in `.github/workflows/build.yml` (matching `icons.yml`) so `icons/source/render.py` runs in every build job with explicit RGBA palette (`fg` + `accent`), prepainted background hole-survival check, numeric tolerance, and planted lost-accent/filled-hole/1-px-shift rejections; (9) `astra_icon_draw` returns `bool`, performs scratch allocations up front or composes off-surface so OOM leaves destination pixels untouched with zero leaks and succeeds on retry; (10) `icons/source/export.py` preserves per-glyph `"mirror"` flags on re-export, and `tools/winui/templates.py <winui-dir> --check` passes with the pinned checkout path.

**Build order:**

1. Add per-glyph `"mirror": true|false` metadata to `icons/manifest.json` and update `icons/source/export.py` (with mirror metadata in `icons/source/glyphs2.py` or a checked table consumed by `export.py`) so re-export preserves every flag. Write `tools/winui/icons.py` to compile all 203 Phase A v2 glyphs (all 818 authored `(glyph, style, grid)` variants across 16 and 20 px and Regular/Filled/Accent, with arcs converted to cubics and mask/hole/inner/cutout/gap roles) into freestanding portable tables `ui/icon_data.{h,c}` (preserving `ASTRA_ICON_NONE=0`, `ASTRA_ICON_DISMISS=1` / `ASTRA_ICON_CLEAR`, `ASTRA_ICON_CHECKMARK=2` / `ASTRA_ICON_CHECK_MARK`, `ASTRA_ICON_WINDOW_MAXIMIZE=3`, `ASTRA_ICON_WINDOW_RESTORE=4`, distinct `ASTRA_ICON_CANCEL`, `astra_icon_style`, `astra_icon_has_style`, intrinsic sizes, `mirror` flags, and `astra_icon_from_codepoint` covering all 203 manifest codepoints + 13 legacy aliases) with `--check` drift mode. Update `tools/winui/templates.py` to load `ICON_GLYPHS` from `icons/manifest.json` + `icons/legacy-aliases.json` and refuse changed/unmapped path literals in known icon-bearing template slots with `file:line` (while keeping ordinary `Path.Data` fixtures working), and update `ui/template.h` to include `ui/icon_data.h`. Done when: `tools/winui/icons.py --check` and `tools/winui/templates.py <winui-dir> --check` pass, re-export preserves `mirror` flags, and planted unmapped private-use glyphs, changed icon-slot literals, or unregenerated tables fail.
2. Implement portable `ui/icon.{h,c}` (zero OS calls, zero floats, zero libc; registered in `parts.json` under `ui`, `tests/fixtures/header_cxx.cpp`, `docs/guide/drawing.md`, and `tools/winvm/live.py`): `astra_icon_lookup_codepoint`, `astra_icon_has_style`, `astra_icon_should_mirror`, `astra_icon_intrinsic_size` (10 DIPs for `ASTRA_ICON_WINDOW_MAXIMIZE`/`ASTRA_ICON_WINDOW_RESTORE` preserving caption layout, 16 DIPs for `ASTRA_ICON_CHECKMARK` and all other Phase A glyphs), and `bool astra_icon_draw(...)` (choosing 16 vs 20 px grid from device-pixel size `<= 18` vs `> 18`, preserving full authored `0..16`/`0..20` viewBox centered uniformly inside `bounds`, falling back to `ASTRA_ICON_REGULAR` when an unauthored style is requested, mirroring X around bounds center when `rtl && should_mirror`, composing masked/knockout/gap parts off-surface so OOM returns `false` with zero leaks and untouched destination pixels and succeeds on retry, and drawing a visible debug box with diagonal X on invalid/missing icon IDs in debug builds vs zero pixels in release builds). Route `ui/tree.c` and `ui/states.c` (covering `ASTRA_ELEM_PATH`, `ASTRA_ELEM_TEXT_BLOCK` icon `Text`, and `ASTRA_ELEM_FONT_ICON` icon `Glyph`, restoring static icon intrinsic size and pixels when a dynamic `Data` override ends, preserving gradient Fill/Stroke brush sampling on icon-backed `Path.Data`, keeping empty `Data=""` blank even in debug, and keeping the 3 documented `astra_path_sdk_*` functions in `ui/path.h`) through `ui/icon.c`. Done when: `tools/check_parts.py` passes and TextBox clear button, ListView selection check, caption icons, and all 203 Phase A glyphs compile and render cleanly.
3. Provision `resvg-py` in `.github/workflows/build.yml` (pinned alongside `Pillow` matching `icons.yml`), add `tests/fixtures/test_icons.c` (`test-icons` in `CMakeLists.txt`), extend `tests/fixtures/test_path.c` (exact DIP measure read-back before and after dynamic `Data` override exit, plus icon-valued `Data` with multi-stop gradient brush asserting distinct colors at two covered positions), and add `tests/test_ui.py` coverage proving: (a) all 818 authored `(glyph, style, grid)` combinations rendered through `ui/icon.c` with explicit `fg`+`accent` palette over a prepainted background match `icons/source/render.py` (`resvg_py`) within numeric RGBA tolerance, holes preserve the prepainted background, and planted lost-accent, filled-hole, and 1-px-shift faults fail; (b) all 400 unavailable style combinations report `astra_icon_has_style == false` and deterministically render `ASTRA_ICON_REGULAR`; (c) real compiled TextBox clear button (12 DIPs, foreground state changes) and ListView selection check (visible -> hidden -> visible cycle plus two compiled states with distinct `MultiSelectCheck.Foreground` values verified on entry and return) render through the normal tree entry point; (d) 16 DIPs at 125% scale picks 20 px grid, rectangular caption slot preserves aspect/viewBox, and inherited RTL -> LTR mirrors directional icons (arrows/chevrons/undo/redo) while leaving non-directional icons (clock/checkmark/add/search/cancel) byte-identical; (e) all 203 manifest codepoints + 13 legacy aliases resolve to their exact named glyph (including distinct `Clear` vs `Cancel`); (f) missing icon draws visible box in debug build and 0 pixels in release build while empty `Data=""` stays blank in debug; (g) late OOM during masked icon composition returns `false` with zero leaks and untouched destination pixels, then succeeds on retry; (h) `tools/winui/icons.py --check` drift test and `templates.py` unmapped glyph/slot refusals fail on planted edits. Done when: `tools/check_parts.py`, `tools/site/build.py --check`, `bosun run -- python3 tools/build.py`, and `build.yml` (`ubuntu-latest`, `windows-latest`, `live`) exit 0.

- [x] Take in Astra Symbols Phase A version 2 from `/home/d-k-oss/astra-os/handoff/astra-symbols-phase-a-v2/` into `icons/` (replacing the withdrawn v1 set from `a90c2e6`, including `regular/`, `filled/`, `accent/` with 818 SVGs across 203 glyphs at 16 and 20 px, `manifest.json`, `legacy-aliases.json`, `final-*.png`, `source/{core.py,glyphs2.py,checks.py,card.py,review.sh,run.py,export.py,sheets.py}`, and `review/` with 203/203 pixel-gate passes and GPT-6.2 Astra review verdicts: 195 passed by Astra plus 8 final calls recorded in `icons/README.md`). Operator decisions hold (2026-12-09; Brand's `docs/icons.md` "Symbol glyphs" wins on any wording difference): font family `Astra Symbols` (`astra-symbols.*`), three styles (Regular, Filled, and Accent as COLR v0 with foreground base + palette entry 1 accent; tint-plate Color withdrawn), ink fills the 1 to 15 (1 to 19 at 20 px) box, Segoe Fluent Icons names and codepoints preserved; Phase A v2 (~203 glyphs) taken in, Phases B (1,533 Segoe codepoints, moved to `§15`) and C (~3,500 Fluent breadth, moved to `§16`) extend `icons/source/glyphs2.py` using `icons/source/run.py` (`check` and `review`). Done when: `icons/` holds the complete Phase A v2 package, generator, and review record. Cheaper substitute: redrawing from scratch or building on the withdrawn v1 set.
- [x] Wire `icons/manifest.json` codepoints (with per-glyph `mirror` rules) and `icons/legacy-aliases.json` into `tools/winui/templates.py` `ICON_GLYPHS`, and audit every glyph the pinned templates name (private-use codepoints and `PINNED_MICROSOFT_PATH_ICONS`) in `tools/winui/icons.py`. Done when: the list is generated, `ICON_GLYPHS` has no missing template glyph, and a template naming an unmapped glyph fails the check with `file:line`. Cheaper substitute: a hand list or the 3-glyph `ICON_GLYPHS` map.
- [x] Compile all 203 Phase A v2 glyphs (16 and 20 px, Regular/Filled/Accent) from `icons/source/glyphs2.py` to portable tables in `ui/icon_data.{h,c}` and route `ui/states.c` and `ui/tree.c` through `ui/icon.c`. Done when: every template glyph drawn through `ui/icon.c` at 16 and 20 px is non-empty and matches `icons/source/render.py`, and a changed source without its regenerated table fails the drift test in `tests/test_ui.py`. Cheaper substitute: reading SVG at run time or keeping 3 hard-coded paths.
- [x] Mirror directional icons right to left in `ui/icon.c`. Done when: arrows turn and clocks do not. Cheaper substitute: mirroring all.
- [x] Draw a missing icon as a visible box in debug and nothing in release, in `ui/icon.c`. Done when: a test sees both. Cheaper substitute: a wrong icon.
- [x] Add a CI gate (`.github/workflows/icons.yml`, `tools/check_icons.py`, and non-zero exit in `icons/source/run.py`) that runs `python3 icons/source/run.py check all` on any change under `icons/` and fails on any pixel-gate defect or any glyph in `icons/manifest.json` lacking both a `PASS` verdict in `icons/review/astra-verdicts.json` and a recorded final call in `icons/README.md`. Done when: the workflow runs on `icons/**` changes and refuses both a planted gate defect and an unreviewed manifest glyph. Cheaper substitute: manual checks.
- [x] Commit: `ui: our own icon set`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-11 | §6 | 71fce24d68be91df2655919a89d00c292ffdbbb9
> **Review:** `docs/reviews/d01-t02-s6.json`

## 7. Variable fonts

Segoe UI Variable on Windows chooses weight and optical size by axis.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `ui/font_variable.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Read `fvar`, `avar` and `gvar` with bounds checks in `ui/font_variable.c`. Done when: instances equal DirectWrite's outlines within 1 font unit. Cheaper substitute: the default instance.
- [ ] Choose optical size from the text size in `ui/font_variable.c`. Done when: text at 12, 14, 20 and 40 units has DirectWrite's widths. Cheaper substitute: one size.
- [ ] Interpolate advance widths with `HVAR` in `ui/font_variable.c`. Done when: widths are equal for 1,000 glyphs. Cheaper substitute: unchanged widths.
- [ ] Fuzz `ui/font_variable.c`. Done when: a native libFuzzer run of 120 seconds with address checking finds nothing. Cheaper substitute: a few broken files.
- [ ] Commit: `ui: variable fonts`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 8. Font fallback

A character missing from the chosen font is drawn from another that has it.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `ui/fallback.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Split runs by coverage and script in `ui/fallback.c`. Done when: a mixed line names the same font per run as DirectWrite. Cheaper substitute: per character.
- [ ] Keep a grapheme in one font in `ui/fallback.c`. Done when: combining sequences are never split. Cheaper substitute: splitting them.
- [ ] Read the order from `fonts/fallback.json` and the host's installed fonts. Done when: a missing font is skipped without a gap. Cheaper substitute: a fixed list.
- [ ] Draw the missing glyph box with its code when nothing has it, in `ui/fallback.c`. Done when: a private-use character shows its box. Cheaper substitute: nothing.
- [ ] Commit: `ui: font fallback`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 9. Right-to-left and mixed direction text

UAX 9 order for drawing, the caret and selection.

**Phase:** 3
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `ui/bidi.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Use the levels of `parts/unicode/` in `ui/bidi.c`. Done when: 200 mixed paragraphs equal real WinUI's order. Cheaper substitute: a second copy of UAX 9.
- [ ] Order runs and mirror brackets per line in `ui/bidi.c`. Done when: lines equal real WinUI's order. Cheaper substitute: once per paragraph.
- [ ] Move and hit-test the caret at direction changes in `ui/caret.c`. Done when: key scripts equal real WinUI. Cheaper substitute: logical order only.
- [ ] Give selection as several rectangles in `ui/caret.c`. Done when: they equal real WinUI's. Cheaper substitute: one box.
- [ ] Set flow direction per element in `ui/layout.c`. Done when: mirrored control frames match. Cheaper substitute: text only.
- [ ] Commit: `ui: right-to-left text`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 10. Glyph substitution

OpenType GSUB for ligatures, alternates and the shapes other scripts need.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `ui/gsub.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Read every lookup type with bounds checks in `ui/gsub.c`. Done when: the pinned OpenType test fonts give the expected glyphs. Cheaper substitute: single substitution.
- [ ] Choose features by script and language in `ui/gsub.c`. Done when: 300 strings give DirectWrite's glyphs. Cheaper substitute: default features always.
- [ ] Let a program turn features on and off in `ui/paragraph.c`. Done when: Cascadia Code's ligatures appear and disappear. Cheaper substitute: fixed.
- [ ] Keep caret positions inside ligatures in `ui/caret.c`. Done when: the positions equal real WinUI's. Cheaper substitute: before or after only.
- [ ] Fuzz `ui/gsub.c`. Done when: a native run of 120 seconds finds nothing. Cheaper substitute: a few broken files.
- [ ] Commit: `ui: glyph substitution`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 11. Glyph positioning

OpenType GPOS and the older kerning table.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `ui/gpos.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Read every lookup type with bounds checks in `ui/gpos.c`. Done when: the pinned test fonts give the expected positions. Cheaper substitute: pair kerning.
- [ ] Attach marks to bases, ligatures and marks in `ui/gpos.c`. Done when: 300 strings give DirectWrite's positions. Cheaper substitute: stacking by height.
- [ ] Use the `kern` table where there is no GPOS, in `ui/gpos.c`. Done when: widths equal DirectWrite's. Cheaper substitute: no kerning.
- [ ] Fuzz `ui/gpos.c`. Done when: a native run of 120 seconds finds nothing. Cheaper substitute: a few broken files.
- [ ] Commit: `ui: glyph positioning`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 12. Joining scripts

Arabic, Syriac, N'Ko and the other scripts whose letters join.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `ui/shape_joining.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Compute joining forms in `ui/shape_joining.c`. Done when: the shaping tests of the pinned corpus pass. Cheaper substitute: isolated forms.
- [ ] Justify with kashida where WinUI does in `ui/paragraph.c`. Done when: line frames match. Cheaper substitute: spaces.
- [ ] Place marks in the right order in `ui/shape_joining.c`. Done when: 200 vowelled words give DirectWrite's positions. Cheaper substitute: input order.
- [ ] Shape across style changes in `ui/shape_joining.c`. Done when: a bold letter inside a word stays joined. Cheaper substitute: breaking the word.
- [ ] Commit: `ui: joining scripts`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 13. Indic and Southeast Asian scripts

Syllable clusters, reordering and line breaks for scripts that need them.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `ui/shape_indic.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Find syllables and reorder for the Indic scripts in `ui/shape_indic.c`. Done when: the pinned corpus for nine scripts passes. Cheaper substitute: no reordering.
- [ ] Shape Thai, Lao, Khmer and Myanmar in `ui/shape_seasian.c`. Done when: the pinned corpus passes. Cheaper substitute: Thai only.
- [ ] Break Thai, Lao, Khmer and Myanmar lines by a pinned word list in `ui/breaks_dictionary.c`. Done when: 500 sentences break where the pinned reference breaks. Cheaper substitute: between any letters.
- [ ] Fall back to the universal cluster rules for other scripts in `ui/shape_universal.c`. Done when: a table of 10 scripts passes. Cheaper substitute: raw glyphs.
- [ ] Commit: `ui: Indic and Southeast Asian scripts`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 14. Colour glyphs and emoji

COLR glyphs from the installed emoji font, with an open font as fallback.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `ui/font_color.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Read COLR version 0 and 1 and CPAL with limits in `ui/font_color.c`. Done when: frames of 200 emoji match within 4 of 255. Cheaper substitute: one colour.
- [ ] Choose text or emoji form by the variation selector in `ui/fallback.c`. Done when: a table of 50 sequences passes. Cheaper substitute: emoji always.
- [ ] Join sequences with skin tones, flags and families in `ui/gsub.c`. Done when: each published sequence the font has is one glyph. Cheaper substitute: separate glyphs.
- [ ] Draw bitmap emoji at any scale in `ui/font_color.c`. Done when: the pinned font draws within its cell. Cheaper substitute: leaving it out.
- [ ] Bound depth and cost of a colour glyph in `ui/font_color.c`. Done when: a planted endless paint graph is refused. Cheaper substitute: trusting the font.
- [ ] Commit: `ui: colour glyphs and emoji`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 15. Astra Symbols Phase B and font build

Full Segoe Fluent Icons coverage (1,533 codepoints) and the installable `Astra Symbols` outline + COLR v0 font files (`astra-symbols.*`). Moved out of `§6` so Phase 1 controls and `D05 T02 §2` are not blocked on 1,330 individual glyph reviews.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Extend `icons/source/glyphs2.py` for every remaining Segoe Fluent Icons codepoint to 1,533 glyphs total (16 and 20 px grids), passing `icons/source/run.py check` and individual GPT-6.2 Astra review (`icons/source/run.py review`, verdicts in `icons/review/astra-verdicts.json` or final calls in `icons/README.md`). Done when: all 1,533 codepoints pass pixel gates and review.
2. Convert strokes, masks, and knockouts in `icons/` to filled outlines, build the `Astra Symbols` font (`astra-symbols.*`, Regular and Filled as plain outline glyphs, Accent as COLR v0 with foreground base + palette entry 1 accent), and regenerate `ui/icon_data.{h,c}`. Done when: the built font covers all 1,533 manifest codepoints cleanly and `tools/winui/icons.py --check` passes.

- [ ] Phase B (full Segoe Fluent Icons coverage): draw every remaining Segoe Fluent Icons codepoint to 1,533 glyphs in total (generated from `icons/manifest.json` against the Segoe reference). Done when: (a) every new glyph is defined in `icons/source/glyphs2.py` for both the 16 and 20 px grids; (b) `python3 icons/source/run.py check <names>` reports 0 failures; (c) every glyph has its own GPT-6.2 Astra review through `icons/source/run.py review` (one read-only `codex exec` per glyph with its pixel card attached), ending `PASS`, or a final call recorded in `icons/README.md` after the review cap; and (d) all verdicts are kept in `icons/review/astra-verdicts.json`. Cheaper substitute: Segoe's outlines or unreviewed bulk generation.
- [ ] Convert strokes, masks and knockouts in `icons/` to filled outlines and build the `Astra Symbols` font (`astra-symbols.*`, Regular and Filled as plain outline glyphs, Accent as COLR v0). Done when: the built font covers all manifest codepoints cleanly and passes `tools/check_icons.py`. Cheaper substitute: shipping raw stroked SVGs.
- [ ] Commit: `ui: Astra Symbols Phase B and font build`

**Test checkpoint:** `python3 tools/build.py` exits 0 and `python3 tools/check_icons.py` exits 0.

## 16. Astra Symbols Phase C (Fluent breadth)

Extend `icons/` to about 3,500 glyphs covering Fluent UI System Icons breadth and common program roles, with `icons/index.json` naming role, size, and mirror rule for each. Moved out of `§6` so Phase 1 and Phase 2 are not blocked on ~2,000 individual glyph reviews.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Extend `icons/source/glyphs2.py` to ~3,500 glyphs covering Fluent UI System Icons breadth and common program roles (file, edit, navigation, media, status) with `icons/index.json` naming role, size, and mirror rule, passing `icons/source/run.py check` and individual GPT-6.2 Astra review (`icons/source/run.py review`), and regenerate `ui/icon_data.{h,c}` and `astra-symbols.*`. Done when: `python3 tools/check_icons.py`, `tools/winui/icons.py --check`, and `python3 tools/build.py` exit 0.

- [ ] Phase C (Fluent UI System Icons breadth and common program icons): extend `icons/` to about 3,500 glyphs covering Fluent UI System Icons breadth and common program roles (file, edit, navigation, media, status), with `icons/index.json` naming role, size and mirror rule for each. Done when: (a) every new glyph is defined in `icons/source/glyphs2.py` for both the 16 and 20 px grids; (b) `python3 icons/source/run.py check <names>` reports 0 failures; (c) every glyph has its own GPT-6.2 Astra review through `icons/source/run.py review` (one read-only `codex exec` per glyph with its pixel card attached), ending `PASS`, or a final call recorded in `icons/README.md` after the review cap; and (d) all verdicts are kept in `icons/review/astra-verdicts.json`. Cheaper substitute: the WinUI template glyphs only.
- [ ] Commit: `ui: Astra Symbols Phase C`

**Test checkpoint:** `python3 tools/build.py` exits 0 and `python3 tools/check_icons.py` exits 0.

## Verification

- The Unicode test sets and the script corpora pass in `tests/test_text.py`.
- A page of mixed Arabic, Hindi, Japanese, English and emoji draws, selects and edits in the gallery.
- `python3 scripts/todo-graph.py validate` and `python3 scripts/todo-graph.py plan --check` pass.
