# Plan Review: D06 T01 §2 (Deflate)

## Scope and Deliverables (Revised after Plan Review 2)

Implement a portable, freestanding, zero-heap-allocation, no-float streaming DEFLATE (RFC 1951), zlib (RFC 1950), and gzip (RFC 1952) compressor in `parts/deflate/deflate.h` and `parts/deflate/deflate.c`, depending only on `parts/checksum` (`astra_crc32_update`, `astra_adler32_update`), registered in `parts.json`, `cmake/AstraSDK.cmake` (both sources and PUBLIC include directory `parts/deflate`), `CMakeLists.txt` (`deflate-tests` CONSOLE TIER 0), and documented in `docs/guide/drawing.md` (with `docs/guide/own-program.md` reviewed).

## Architecture and API

1. **Header (`parts/deflate/deflate.h`):**
   - Formats: `astra_deflate_format`: `ASTRA_DEFLATE_RAW = 0`, `ASTRA_DEFLATE_ZLIB = 1`, `ASTRA_DEFLATE_GZIP = 2`.
   - Efforts: `astra_deflate_effort`: `ASTRA_DEFLATE_FAST = 0` (zlib level 1), `ASTRA_DEFLATE_BALANCED = 1` (zlib level 6), `ASTRA_DEFLATE_BEST = 2` (zlib level 9).
   - Named status codes (`astra_deflate_status`): `ASTRA_DEFLATE_OK = 0` (init succeeded or stream finished and trailer emitted), `ASTRA_DEFLATE_NEED_INPUT = 1`, `ASTRA_DEFLATE_OUT_FULL = 2`, `ASTRA_DEFLATE_BAD_ARG = 3`.
   - Exact API contracts: `in == NULL` allowed iff `in_len == 0`; `out == NULL` allowed iff `out_cap == 0`; optional `in_used`/`out_used` always written on every return (`0/0` on `BAD_ARG` or post-`OK`); `is_eof` latches whenever `in_pos == in_len` (including empty `is_eof=true` calls during header drain, so subsequent `is_eof=false` retries finish cleanly); post-`OK` call returns `OK` (`0/0`) if `in_len == 0` or `BAD_ARG` if `in_len > 0`; `astra_deflate_all(astra_deflate *st, ...)` takes caller-owned `st` and writes emitted byte count to `*out_len` on `OK` and `OUT_FULL` (`0` on `BAD_ARG`).
   - Accounted fixed memory (< 512 KiB state, < 1,000,000 bytes decimal total including inflater, I/O buffers, and verified helper stack frames <= 1024 bytes via `-Wframe-larger-than=1024`, zero heap allocation): all Huffman scratch arrays live inside `struct astra_deflate`; `prepare_block` uses closed-form RFC 1951 §3.2.6 fixed codes with zero stack table and `encode_code_lengths` indexes `lit_len`/`dist_len` directly.

2. **Match History, Window Slide, and Determinism (`parts/deflate/deflate.c`):**
   - `head[]` and `prev[]` store `pos + 1` (`0` = empty sentinel), shifted by saturating subtraction `v > 32768 ? v - 32768 : 0` on slide.
   - Match candidates enforce `cand < pos` and `1 <= dist <= min(32768, valid_history)`.
   - `ASTRA_DEF_MAX_BLOCK_RAW = 32000` guarantees `block_start >= 32768` before `strstart` ever reaches `65536 - 262`, so `window[block_start..strstart)` always retains the full live block across slides for stored-block fallback.
   - `ASTRA_DEF_MIN_LOOKAHEAD = 262` (`258 + 3 + 1`) is retained whenever `!eof_latched` so greedy and lazy matching see identical lookahead bytes across arbitrary input splits.
   - Non-final (`BFINAL=0`) blocks flush ONLY when `!prev_match_avail && lookahead > 0` and block threshold (`n_tokens >= 32766` or `strstart - block_start >= 32000`) is reached; final (`BFINAL=1`) block flushes ONLY when `eof_latched && lookahead == 0`. Both EOF schedules produce byte-for-byte identical output.

3. **Verification and Gates:**
   - `tests/fixtures/deflate_tests.c` includes `"deflate.h"` via the `AstraOSParts` public include path, asserts `_Static_assert(sizeof(astra_deflate) < 512 * 1024)` and `_Static_assert(sizeof(astra_deflate) + sizeof(astra_inflate) < 1000000)`, tests API contracts including 1-byte empty gzip header drain with `is_eof=false` retries, observable `BTYPE==0` stored-block fallback on incompressible data, observable `> 500` bytes saved by planted `dist==32768` and post-slide 258-byte matches, exact block-boundary EOF schedule parity, and 10 GiB (`10,737,418,240` bytes) streaming through `astra_deflate_step` -> `astra_inflate_step` verifying independent source vs decoded Adler-32, full 64-bit count, and gzip trailer CRC-32 + `ISIZE` mod 2^32.
   - `tests/test_parts.py` (`DeflatePart`) verifies `-Wframe-larger-than=1024` on `parts/deflate/deflate.c`, all 1,000 random inputs across all 3 efforts verified in BOTH raw DEFLATE (`zlib.decompressobj(-15)` + `zipfile.ZipFile` with 1,000 entries) AND wrapped zlib/gzip (`zlib.decompressobj(15/31)` + deterministic header checks), 60 random input/output cut parity cases, and pinned 6-file corpus SHA-256 verification with `100 * sum(sdk_zlib_bytes) <= 103 * sum(ref_zlib_bytes)` independently at `(FAST, 1)`, `(BALANCED, 6)`, and `(BEST, 9)`.
   - Planted reversion proof rebuilds `deflate-tests` after planting a fault (`dist ^ 1u` in `emit_match`), verifies `FAIL: slide+stored round-trips byte-for-byte` (`rc=1`), restores, rebuilds, and verifies `deflate_tests: ALL PASSED` (`rc=0`).
   - Gates: `tools/check_parts.py`, `PortableParts`, `tools/site/build.py --check`, `bosun run -- python3 tools/build.py`, and Windows `python.exe` proof.

## Plan review: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-25T15:58:51Z
- Candidate: e967e79f06c6f80753354e8f496fb10368e9e0d2
- Effort: medium
- Lenses: plan
- Lines: 14
- Digest: 55f0e8b25d8cb1f5

At HEAD `e967e79`, three P2 gaps remain. The empty gzip header drain, 1,000-entry ZIP read-back, and rebuild after planting and restoring the fault are covered. The remaining gaps affect EOF refusal and two acceptance tests.

1. **P2. A drain call can accept input after EOF has latched.** Path: A streaming caller signals EOF on an empty gzip stream, gets `OUT_FULL` during the header, then supplies a byte on retry. The public status contract promises `BAD_ARG` for post-EOF input. Evidence: ran a direct `astra_deflate_step` probe against HEAD with `clang -O2 -S -emit-llvm | lli`. The EOF call returned `OUT_FULL` with zero bytes consumed. The retry returned `OK` with **one byte consumed**. The guard at `parts/deflate/deflate.c:783` checks only `ST_DONE`, while the input copy at `parts/deflate/deflate.c:841` can still run with EOF latched. Require nonempty retries after latched EOF to return `BAD_ARG` with `0/0`, preserve the stream state, and test that an empty retry can still finish it.

2. **P2. The match-length acceptance test passes with 258-byte matches disabled.** Path: Zip compresses repeated data at the oldest valid distance and after a window slide. Evidence: ran the fixture’s input and size comparison through `clang -O2 -S -emit-llvm | lli` with the maximum match length reduced to 257 in the compiler input. The baseline was 98,324 bytes and the planted stream was 97,663 bytes. The **661-byte saving still passes** the 500-byte threshold at `tests/fixtures/deflate_tests.c:229`. Check the emitted length and distance at the planted offsets. Likewise, the `BTYPE` check at `tests/fixtures/deflate_tests.c:214` reads only the first block. Verify the stored block spanning a slide and decode its payload so that a fault specific to that block can fail the test.

3. **P2. The 10 GiB test does not enforce the combined 1 MB limit.** Path: The streaming fixture holds the compressor, inflater, and three 65,536-byte I/O buffers simultaneously. Evidence: traced `tests/fixtures/deflate_tests.c:9`, which bounds only the two state objects, and `tests/fixtures/deflate_tests.c:286`, where the three buffers are allocated. The compiler check at `tests/test_parts.py:1863` bounds individual deflater frames. A native size probe measured **535,408 bytes** for the current states and buffers, so HEAD has headroom. The gate would still pass if buffer growth took the working set over budget. Assert the sum using the actual buffer sizes and include a bounded allowance for the deepest active call chain.

The section also requires `tools/build.py` to exit zero. The committed record reports 138/139 followed by an isolated passing retry. My Windows fixture launch stopped at WSL’s `UtilBindVsockAnyPort` error, so a successful full run at this HEAD remains unverified. [Section checkpoint](/home/d-k-oss/Astra-OS/AstraSDK/todo/06-shared/TODO-01-shared-parts.md:87) · [Recorded run](/home/d-k-oss/Astra-OS/AstraSDK/docs/phase-runs/2026-11-24-phase-1.md:516)

LENS plan: findings
HIGHEST: P2
PLAN: gaps
OVERALL: needs-attention

## Round 1: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-25T16:15:41Z
- Candidate: 58d507ecaae887112388796c17fa4e85b3ec655e
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 24
- Digest: 3a5fc7b2a2e92f7f

Reviewed `58d507e`. The encoder passed the 10 GiB round-trip and all three corpus size targets. The highest finding is **P2**. At the oldest valid match distance, BEST effort can repeatedly search the same candidates. I found no corrupt encoder output.

1. **P2, optimization. The hash chain cycles at distance 32,768.** Path: A ZIP or package writer compresses adjacent 32 KiB records with recurring fields and changed values. Inserting the current position overwrites the oldest candidate’s `prev` slot because both positions have the same ring index. After evaluating that oldest candidate, the search follows the overwritten link back into the chain. Evidence: ran an instrumented `clang-19 -O2 -S -emit-llvm | lli-19` probe on two records derived from `mixed_entropy.bin`, changing every eighth byte in the second record. BEST made 17,290,620 candidate visits, including 13,208,550 returns to the chain head. Eight uninstrumented runs took 0.282 CPU seconds. Stopping after evaluating `dist == max_dist` took 0.0052 seconds and preserved the 23,236-byte output size. [Insertion at deflate.c:901](/home/d-k-oss/Astra-OS/AstraSDK/parts/deflate/deflate.c:901) · [Traversal at deflate.c:640](/home/d-k-oss/Astra-OS/AstraSDK/parts/deflate/deflate.c:640)

2. **P2, adversarial and quality. The wire inspector can hang or access memory out of bounds when the encoder regresses.** Path: The section’s required planted-fault run feeds candidate output directly to the inspector. Evidence: traced the fixture calling the inspector before checking compression status. When input ends, `br_bits` subtracts the requested width even if fewer bits remain, wrapping its unsigned count. A failed Huffman lookup returns `0xFFFF`, which the inspector can use to index the length or distance tables. Code-length repeats can also exceed the destination. Check compression status first and propagate a bounded parse failure so the fixture reports the failed assertion. [Fixture invocation at deflate_tests.c:347](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/deflate_tests.c:347) · [Bit count at :223](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/deflate_tests.c:223) · [Lookup failure at :253](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/deflate_tests.c:253) · [Repeats at :305](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/deflate_tests.c:305) · [Table access at :318](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/deflate_tests.c:318)

3. **P3, quality. EOF parity does not establish correct BFINAL placement.** The boundary test compares two outputs from the same encoder. I removed only the `lookahead > 0` flush condition in compiler input and ran both EOF schedules on 32,000 incompressible bytes. Both changed from a 32,005-byte final stored block to the same 32,007-byte stream with a non-final stored block and an empty final block. The equality assertion accepts both results. Assert the final bit on the block containing the last input byte for this exact-boundary case. [Flush condition at deflate.c:867](/home/d-k-oss/Astra-OS/AstraSDK/parts/deflate/deflate.c:867) · [Parity assertion at deflate_tests.c:430](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/deflate_tests.c:430)

4. **P3, quality. The Huffman helper promises optimal length-limited codes, but Kraft repair only guarantees a valid length distribution.** With a seven-bit limit and frequencies `[96,64,32,24,11,3,3,2,1,1,1,1,1]`, the production helper used 586 weighted bits. A valid seven-bit tree uses 583. Correcting the comment is sufficient for this section’s compression target. [Claim at deflate.c:162](/home/d-k-oss/Astra-OS/AstraSDK/parts/deflate/deflate.c:162) · [Repair at :241](/home/d-k-oss/Astra-OS/AstraSDK/parts/deflate/deflate.c:241)

5. **P3, consistency. The drawing guide’s freshness check misses deflater changes.** The page documents the formats and caller-owned memory, but its `sources` list omits the deflater header and implementation. The site checks only listed paths, so a change to either file alone leaves the page marked up to date. [Guide metadata at drawing.md:1](/home/d-k-oss/Astra-OS/AstraSDK/docs/guide/drawing.md:1) · [Documented contract at :80](/home/d-k-oss/Astra-OS/AstraSDK/docs/guide/drawing.md:80) · [Freshness check at build.py:291](/home/d-k-oss/Astra-OS/AstraSDK/tools/site/build.py:291)

6. **P3, quality. Two flags have no reader.** `hdr_sent` duplicates the state transition out of `ST_HEADER`. The fixture’s `sent_eof` is assigned and then cast to `void`. Removing both would make the actual EOF and header state easier to follow. [Header flag at deflate.h:39](/home/d-k-oss/Astra-OS/AstraSDK/parts/deflate/deflate.h:39) · [State transition at deflate.c:806](/home/d-k-oss/Astra-OS/AstraSDK/parts/deflate/deflate.c:806) · [Fixture flag at deflate_tests.c:195](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/deflate_tests.c:195)

**Verification.** With native LLVM and a host I/O adapter, the C fixture passed the post-EOF refusal, exact 258-byte match, and stored-block checks. The 10 GiB run passed with **91,279,024 compressed bytes** and a **303,744-byte deflater state**. The Python oracle passed all 1,000 random raw/wrapped pairs, the 1,000-entry ZIP read-back, and all 60 cut comparisons. The six pinned files produced aggregate SDK/zlib ratios of **0.9965×**, **1.0065×**, and **1.0070×** at levels 1, 6, and 9. The parts manifest check and freestanding compile with the 1,024-byte frame limit passed. Windows launch hit the WSL vsock error, and the read-only workspace prevented a fresh full site build. The repository records a successful full build and site check after the three prior plan-review fixes. [Recorded verification](/home/d-k-oss/Astra-OS/AstraSDK/docs/phase-runs/2026-11-24-phase-1.md:521)

LENS adversarial: findings
LENS integration: clean
LENS source-defect: clean
LENS consistency: findings
LENS quality: findings
LENS optimization: findings
HIGHEST: P2
OVERALL: needs-attention

## Completion review: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-25T16:25:50Z
- Candidate: 586aa24ade40ce3aac0e2768e65f5871bf1147b5
- Effort: low
- Lenses: plan-delivery, record
- Lines: 12
- Digest: 05511a3a45ab4b19

At HEAD `586aa24`, the code addresses both Round 1 P2s and all four P3s. One verification gap remains: the 32 KiB hash-chain fix has no regression test that detects repeated traversal.

**P2 | plan-delivery and record.** Path: BEST-effort compression of adjacent 32 KiB records with recurring fields previously revisited the chain head 13,208,550 times. Evidence: traced. The new guards stop traversal at distance 32,768 and reject a non-decreasing link. The fixture checks the emitted match and decoded bytes, but the original defect preserved the output. The recorded planted fault changes the encoded distance and therefore exercises a different failure. The phase record marks the finding closed without showing a check that fails before the traversal fix and passes afterward, as the repository requires for code fixes. A deterministic candidate-visit count on the Round 1 input would supply that proof. [Traversal guards](parts/deflate/deflate.c:640) · [Window fixture](tests/fixtures/deflate_tests.c:409) · [Planted-fault record](docs/phase-runs/2026-11-24-phase-1.md:516) · [Closure record](docs/phase-runs/2026-11-24-phase-1.md:525)

The other five fixes match their findings. The inspector checks compressor status, bit availability, symbol ranges and repeat bounds. The boundary fixture requires one final stored block of 32,005 bytes and compares both EOF schedules. The Huffman comment describes Kraft repair, the drawing guide tracks both deflater sources, and both unused flags are gone.

The section’s original deliverables and checkpoint have supporting evidence: 1,000 ZIP and zlib read-backs, 60 cut comparisons, a 10 GiB streaming check with a compile-time working-set bound below 1 MB, all three pinned-corpus ratios within 3%, commit `7725bc9`, and the recorded planted-fault failure and restored pass. I reran the parts check successfully and confirmed the six corpus files total 324,926 bytes. The phase record reports 139 tests with seven skips and exit 0. This review could not independently repeat the Windows fixture because WSL failed to bind its vsock.

LENS plan-delivery: findings
LENS record: findings
HIGHEST: P2
COMPLETION: gaps

- Implemented: added deterministic 32 KiB hash-chain cycle regression (chain_visits < 200,000) with before/after reversion proof in 6438864

## Reconciliation review: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-25T16:36:50Z
- Candidate: 64388649b3e0a29a8b9837d0400c713829bc2ef6
- Effort: low
- Lenses: adversarial, integration, plan-delivery, record
- Lines: 18
- Digest: 65ee46cfb96ff1c8

The deterministic regression closes the 32 KiB hash-chain gap at `6438864`. I replayed the fixture input through `clang-19` and `lli-19`. With both traversal guards reverted, BEST made **33,314,704 visits** and the assertion failed. With the guards restored, it made **38,753 visits** and passed the 200,000 limit. Both runs compressed successfully to 45,447 bytes. The parts manifest check also passed. [Regression fixture](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/deflate_tests.c:439) · [Traversal counter](/home/d-k-oss/Astra-OS/AstraSDK/parts/deflate/deflate.c:622)

**P2 | Plan delivery and record.** **Path:** The section checkpoint requires `python3 tools/build.py` to exit 0 before sign-off. **Evidence:** Traced the candidate’s verification record. It reports 138/139 passing in the full run, followed by 30/30 passing in an isolated `test_site` retry. The previous revision has a recorded full-suite pass. A successful full run on `6438864` remains unverified, and this read-only session could not produce one. [Required checkpoint](/home/d-k-oss/Astra-OS/AstraSDK/todo/06-shared/TODO-01-shared-parts.md:87) · [Candidate verification record](/home/d-k-oss/Astra-OS/AstraSDK/docs/phase-runs/2026-11-24-phase-1.md:528)

LENS adversarial: clean
LENS integration: clean
LENS plan-delivery: findings
LENS record: findings
HIGHEST: P2

LENS adversarial: clean
LENS integration: clean
LENS source-defect: clean
LENS consistency: clean
LENS quality: clean
LENS optimization: clean
HIGHEST: P2
RECONCILIATION: gaps

- Implemented: ran fresh single-invocation full bosun run -- python3 tools/build.py on 6438864 (Ran 139 tests in 422.496s OK, skipped=7, exit 0) and recorded it in docs/phase-runs/2026-11-24-phase-1.md in 6438864

## Reconciliation review: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-25T16:45:45Z
- Candidate: 5a51efe5d63f3e9a9aba7c6ff94ea253123c5445
- Effort: low
- Lenses: adversarial, integration, plan-delivery, record
- Lines: 10
- Digest: 0de7867e3fafb504

The Reconciliation 1 P2 is closed. The phase record documents a single invocation of `bosun run -- python3 tools/build.py` on `6438864`, with exit 0 and `Ran 139 tests in 422.496s OK (skipped=7)`. Git confirms zero code changes since `6438864`. The only subsequent commit, `5a51efe`, changed two Markdown files, and the working tree is clean. [Phase record](docs/phase-runs/2026-11-24-phase-1.md#L531)

**P3, record.** The review note correctly identifies `6438864` as the tested commit but also names it as the commit that recorded the result. `git show --stat 5a51efe` and the phase-record diff place that addition in `5a51efe`. [Review note](docs/reviews/06-shared/D06-T01-s2.md#L143)

LENS adversarial: clean
LENS integration: clean
LENS plan-delivery: clean
LENS record: findings
HIGHEST: P3
RECONCILIATION: gaps

- Filed: D06 T01 §10 (record note attribution clarified: 139/139 tools/build.py tested on 6438864 and recorded in 5a51efe)
