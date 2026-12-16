## Plan review: none

- Writer: agy
- Run: 2026-12-10T03:15:26Z
- Candidate: 8cb54bdada20df75c6ca9fd0f98da06755509996
- Effort: medium
- Lenses: plan
- Skipped: astra (incomplete: no final plan verdict line)
- Lines: 18
- Digest: f63c0f9c22541de3

**Revise the plan before implementation.** `parts.json` is the correct manifest. The largest correctness gaps are the blend arithmetic and the distinction between pixels that need redrawing and pixels that need presenting after a scroll.

1. **P1. The two blend formulas in step 1 produce different bytes.** Path: A translucent fill takes the constant-row path. Evidence: `traced` [ui/draw.c:181](ui/draw.c#L181). At full coverage, source channel `1`, destination channel `128`, and alpha `1`, the existing two-stage calculation returns `127`. The proposed single division returns `128`. The existing function also clears the high byte, so an opaque fill must store `color & 0x00ffffff`. Make the existing scalar function the sole arithmetic specification. Add those two known-answer cases and compare all four destination bytes in each mode.

2. **P1. A scroll can produce the correct backing buffer and still display the old frame.** Path: A Windows caller moves pixels in its canvas and passes only the newly exposed strips to `astra_window_invalidate_rects`. Evidence: `traced` [src/window.c:531](src/window.c#L531), [src/window.c:137](src/window.c#L137), and [src/window.c:21](src/window.c#L21). The host presents only the invalidated rectangle. The copied interior therefore stays at its old position on screen, and the proposed buffer comparison passes. Specify both regions in the caller contract: repaint the strips and present the whole clipped scroll area, or move the displayed pixels too. Verify the presented image and independently assert that tree painting touched only the strips.

3. **P1. The scroll plan assumes every copied source pixel is current.** Path: A second scroll arrives before the first scroll’s exposed strip has been painted. That strip can move into the new interior while its pending damage stays at the old coordinates. Evidence: `traced` [ui/dirty.c:82](ui/dirty.c#L82) and [tests/fixtures/test_dirty.c:147](tests/fixtures/test_dirty.c#L147). Damage is stored and consumed in device coordinates. Define the “nothing else changed” decision at the caller or helper. A simple safe rule is to fall back to repainting the clipped area when pending damage intersects the copy source. Preserve unrelated damage. Test two scrolls before paint, both movement signs, and a diagonal move with padded stride. Assert exact strip coverage for the clean case and final-frame equality for the fallback.

4. **P2. The proposed optional manifest field has no build consumer and fails existing validation.** Path: A normal SDK build adds `ui/simd/draw_sse2.c` only to `optional_simd`. Evidence: `traced` [tools/check_parts.py:552](tools/check_parts.py#L552), which rejects recursively discovered sources absent from `sources`, and [cmake/AstraSDK.cmake:309](cmake/AstraSDK.cmake#L309), where `AstraOSUI` uses a nonrecursive glob. The checker also rejects unapproved intrinsic headers, and link provenance reads only `sources`. Update those consumers, scope SSE2 flags and headers to the declared optional source, and name the host call site that installs the operations. Verify an SDK consumer links and draws with the optional object absent, and that an opted-in host invokes it. [tools/check_parts.py:798](tools/check_parts.py#L798) · [tools/link_check.py:1340](tools/link_check.py#L1340)

5. **P2. Three identical renders can pass parity with both fast paths disabled.** Path: A dispatch regression routes every mode through the plain loop. A second gap occurs on fractional top and bottom edges, where a horizontal run can have constant *partial* coverage and the proposed full-coverage-span calculation finds no span. Evidence: `traced` [ui/draw.c:285](ui/draw.c#L285), [ui/draw.c:303](ui/draw.c#L303), and [the constant-row requirement](todo/01-interface/TODO-01-first-controls.md#L582). Keep the independent plain reference, prove each optimized kernel actually runs, and exercise constant partial coverage explicitly. Include fractional edges, stroked holes, and widths with a SIMD tail. Reverting dispatch must make a test fail even when the rendered bytes still match.

6. **P2. Tightening a budget does not prove the benchmark detects slower drawing.** Path: A scene stops drawing its workload or measures the wrong interval. The tightened-budget test can still turn red while the shipped budget passes the regression. Evidence: `traced` [the planted-slow-path requirement](todo/01-interface/TODO-01-first-controls.md#L581) and [the five-scene stability requirement](todo/01-interface/TODO-01-first-controls.md#L580). Plant extra drawing work inside a measured scene, use the unchanged checked-in budgets, and require `--check` to identify that scene as over budget. Define the pixel denominator, use ordered timestamp reads or a calibrated counter with explicit units, and define how repeated runs establish the 5% spread. Require one valid result and budget for every named scene. Missing, non-finite, or unstable measurements must not report a pass.

7. **P3. Carry the manifest correction and public contracts into the section closeout.** Replace the stale `ui/sources.json` acceptance text, document SIMD selection and scroll repaint/presentation semantics, and include the existing checkpoint and commit in the plan. §18 declares `Surface: no`, so it needs no Ctrl+K command, persisted setting, or undo UI. The meaningful reverse-path check is selecting SIMD, passing `NULL`, and observing scalar dispatch again. [Section closeout](todo/01-interface/TODO-01-first-controls.md#L583) · [Drawing guide](docs/guide/drawing.md#L55)

LENS plan: findings  
HIGHEST: P1

## Plan review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-10T03:42:34Z
- Candidate: 9d694b76317171556e0a4077315b4f88e1301718
- Effort: medium
- Lenses: plan
- Lines: 20
- Digest: 9341a90de81dd76d

**Round 1 needs attention on `bcce93a`.** A partially visible stroke can write outside the drawing surface, and the required budget check accepts measurements it reports as unstable. All line references below are to the requested commit.

1. **P1. Clip both ends of the stroke hole before dispatching a row.** Path: A host draws a stroked control partly outside the left or right edge of a surface. Evidence: `traced` `ui/draw.c:498` and `ui/draw.c:424`. The code clamps `h_l` only from below and `h_r` only from above. When the hole lies wholly to the right of the visible row, line 429 draws through `h_l`, past `inner_r`. The mirror case at line 431 starts before `inner_l`. This can overwrite adjacent rows or memory outside the pixel buffer. Intersect the hole with the visible span first, and compare plain, scalar, and SIMD output for strokes crossing either edge, including untouched padding and buffer guards.

2. **P1. `tools/bench.py --check` accepts unstable measurements.** Path: The section checkpoint and `tests/test_ui.py:4862` run `--check` on a WSL or Windows host with variable timing. Evidence: `ran` the pinned `tools/bench.py` entry point with `--check` and 15 injected readings per scene. It printed `spread 33.33%` and `[OK]` for all five scenes and returned `0`. The rejection at `tools/bench.py:100` requires a separate flag. Make `--check` enforce the 5% rule and test that an under-budget but unstable scene fails by name. The reader at `tools/bench.py:47` also accepts three records and ignores trial IDs, so missing or repeated trials can pass as a complete measurement.

3. **P2. The parity test can pass after individual fast paths are disabled.** Path: A renderer change routes fractional-coverage rows through the plain loop or disables only the opaque SIMD callback. Evidence: `traced` `tests/fixtures/bench.c:137`, `:152`, and `:238`. The targeted dispatch assertion exercises a full-coverage translucent row. The opaque case checks bytes only, and the random run pools counters across all operations and compares pixels only after later draws can overwrite earlier differences. Give opaque, constant-full, and constant-partial cases separate dispatch assertions and compare each draw immediately. Disabling any one required path should fail its own case.

4. **P2. The scroll test leaves three acceptance conditions unproved.** Path: A host scrolls diagonally or receives a second scroll before painting the first. Evidence: `traced` `tests/fixtures/bench.c:295`, `:312`, and `:341`. Any dirty region smaller than the full area passes the size assertion, including an exposed strip enlarged into the copied interior. The clean case compares backing buffers, and the double-scroll case ends after checking damage coverage. Neither exercises presentation of the moved interior, and the fallback never paints and compares its final frame. Assert the exact exposed pixel set, update a separate presented frame using `out_present_rect`, and repaint the fallback before comparing it with a full render.

5. **P2. A failed benchmark workload can look faster and pass.** Path: A Windows benchmark run encounters an allocation failure while constructing a shadow or opacity layer. Evidence: `traced` `ui/shadow.c:349`, `ui/layer.h:69`, and `tests/fixtures/bench.c:388`. The fixture ignores `astra_shadow_draw` returning `false` and `astra_layer_push` returning fallback or error. It still emits the full scene denominator at `tests/fixtures/bench.c:423`. Require a successful shadow draw and an active offscreen layer before accepting those readings. Propagate failure with the scene name.

6. **P2. The published drawing guide omits the host contract.** Path: An SDK consumer follows the dirty-rectangle guide to present a scrolled window or enable optional SIMD. Evidence: `ran` `git diff --exit-code bcce93a^ bcce93a -- docs/guide/drawing.md`, which returned `0` with no diff. Section 18 explicitly requires the guide update at `todo/01-interface/TODO-01-first-controls.md:583`. The existing guide at `docs/guide/drawing.md:55` does not explain that the host must repaint the emitted damage and present the entire clipped scroll area. Document that distinction, fallback handling, and how to link, select, and deselect `AstraOSUISimd`.

7. **P3. The 100-button denominator overcounts the declared button area.** At `tests/fixtures/bench.c:368` the denominator uses 30 × 20 pixels per button. The bounds at `:406` are 28 × 20. If the unit is button-bounds pixels, the reported cycles per pixel are about 6.7% low. Derive the denominator from the same dimensions as the bounds, or document the cell-area convention and calibrate the budget to it.

LENS plan: findings  
HIGHEST: P1  
PLAN: gaps  
OVERALL: needs-attention

## Round 1: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-10T03:48:43Z
- Candidate: 12a624e50e496f26e6eeb7fbf2c00452a5adbafb
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 22
- Digest: 931f9ad66d5a0cb2

**`12a624e` needs attention.** The production stroke clamp handles both edges, but its new regression test never creates a stroke hole. The benchmark can also report a stable pass when 12 of 15 trials exceed budget.

1. **P1, adversarial and optimization. Three fast trials can mask twelve over-budget trials.** Path: The section checkpoint runs `tools/bench.py --check` on a host whose drawing speed changes during measurement. Evidence: `ran` `python3 -B` calling `tools.bench.main()` with `--check`, the committed budgets, and injected fill readings of `20` cycles/pixel three times and `40` twelve times. It printed `20.000 cyc/px (spread 0.00%)`, marked fill `[OK]`, and returned `0` against a budget of `25`. The tightest triplet determines both the reported speed and its stability. Use the 15-trial median for the budget and a predefined spread statistic that detects two sustained timing levels. Keep this distribution as a regression. [tools/bench.py:96](/home/d-k-oss/astra-os/SDK/tools/bench.py:96)

2. **P2, quality. Both clipped-stroke tests bypass the repaired branch.** Path: The parity fixture draws each edge case with vertical bounds `[2,14)` and thickness `10`. Evidence: `traced` `astra_stroke_argb` through `astra_inset`. The hole’s vertical bounds become `[12,4)`, so `extent()` rejects every subscanline and `shade_color` takes the `!any_hole` branch. Removing either new clamp would leave both cases green. Give the stroke a height greater than twice its thickness and verify that removing each clamp fails its corresponding edge case. [Fixture geometry](/home/d-k-oss/astra-os/SDK/tests/fixtures/bench.c:209) · [Stroke inset](/home/d-k-oss/astra-os/SDK/ui/draw.c:500) · [Row dispatch](/home/d-k-oss/astra-os/SDK/ui/draw.c:419)

3. **P2, integration. Concurrent draws on independent surfaces now write shared counters.** Path: Two host threads render into separately owned pixel buffers using the default scalar renderer. Neither thread needs to install SIMD or request statistics. Evidence: `traced` both opaque draws through `dispatch_const_span` to the unsynchronized increment of `g_draw_stats.opaque_spans`. This is a C data race even though the surfaces share no pixels. Scope the instrumentation to the benchmark build or give each rendering context its own counters. [Counter storage](/home/d-k-oss/astra-os/SDK/ui/draw.c:181) · [Unconditional increment](/home/d-k-oss/astra-os/SDK/ui/draw.c:231)

4. **P2, quality. Equal strip area and equal rendered bytes still do not prove the exposed pixel set.** Path: The horizontal `dx = -12` fixture exposes columns `[132,144)`, all of which contain background before and after the scroll. Evidence: `traced` the fixture geometry and assertions. Reporting `[131,143)` instead would preserve the pixel count, repaint one copied column, and omit the final exposed column. Both image comparisons would still pass. Compare dirty-list membership at each pixel with the expected exposed region while keeping the presentation check. [Scene geometry](/home/d-k-oss/astra-os/SDK/tests/fixtures/bench.c:335) · [Move and area](/home/d-k-oss/astra-os/SDK/tests/fixtures/bench.c:360) · [Count assertion](/home/d-k-oss/astra-os/SDK/tests/fixtures/bench.c:381)

5. **P2, quality. The planted-slow regression accepts a stability failure as proof of budget enforcement.** Path: A noisy `fill` run emits `FAIL: fill: unstable spread` while the over-budget check is broken. Evidence: `traced` the test’s nonzero-exit and `FAIL: fill:` assertions. A stability failure satisfies both. Require the fill diagnostic to contain `cyc/px > budget`, so this test proves the specific rejection §18 requires. [Regression assertion](/home/d-k-oss/astra-os/SDK/tests/test_ui.py:4875) · [Distinct failure messages](/home/d-k-oss/astra-os/SDK/tools/bench.py:108)

I verified the requested commit was checked out and ran the Python budget probe. WSL interop failed before the Windows parity executable started, and the read-only sandbox prevented `tools/check_parts.py` from writing its cache. I could not independently confirm those two reported passes.

LENS adversarial: findings  
LENS integration: findings  
LENS source-defect: clean  
LENS consistency: clean  
LENS quality: findings  
LENS optimization: findings  
HIGHEST: P1  
OVERALL: needs-attention

## Completion review: none

- Writer: agy
- Run: 2026-12-10T03:58:17Z
- Candidate: effe0e441d240add7d9d42a8fe1dc48af67b27ff
- Effort: low
- Lenses: plan-delivery, record
- Skipped: astra (incomplete: no final completion verdict line)
- Lines: 10
- Digest: 124c8fb2306035fd

**D01 T01 §18 needs attention at `effe0e4`.** The 21-trial median closes the original budget failure. The stability check still accepts a run whose timings repeatedly vary threefold.

1. **P1 · plan-delivery. The benchmark can report 0% spread for unstable readings.** Path: A benchmark host experiences recurring contention during both halves of a scene measurement. Each half contains the same mix of fast and slow trials, so their medians agree. Evidence: `ran` `python3 -B` invoking `tools.bench.main()` with `--check`, the committed budgets, and injected fill readings of `[10, 30] * 10 + [10]`. It printed `10.000 cyc/px (spread 0.00%)`, marked fill `[OK]`, and exited `0`. Keep the full median for budget enforcement and measure dispersion within the 21 readings as well as drift between halves. Add this interleaved case to the regression. [Stability calculation](/home/d-k-oss/astra-os/SDK/tools/bench.py:105)
2. **P2 · record. The evidence supplied for HEAD leaves two required checks unverified.** Path: The section’s completion decision requires a passing site check and full WSL build. Evidence: `traced` the reported targeted test to its `tools/bench.py --check` invocation, so the reported pass covers the benchmark as well as parity and scroll. The handoff also reports `12 parts ok`. It supplies no full-build or site-check result. I ran `python3 -B tools/site/build.py --check`, which stopped because the read-only environment had no writable temporary directory. Site drift and full-build status remain unverified. The checklist is correctly still open. [Required checks](/home/d-k-oss/astra-os/SDK/todo/01-interface/TODO-01-first-controls.md:583) · [Benchmark invocation](/home/d-k-oss/astra-os/SDK/tests/test_ui.py:4863)

LENS plan-delivery: findings  
LENS record: findings  
HIGHEST: P1  
COMPLETION: gaps  
OVERALL: needs-attention

## Completion review: none

- Writer: agy
- Run: 2026-12-10T04:51:26Z
- Candidate: ae66cba9d60b8052031ed16894ab2e3f35a05cc1
- Effort: low
- Lenses: plan-delivery, record
- Skipped: astra (incomplete: no final completion verdict line)
- Lines: 10
- Digest: 937a6565fffe9ad3

**`ae66cba` still has one implementation blocker and one verification gap.**

1. **P1 · plan-delivery. The stability check accepts a sustained 40% swing.** Path: Recurring host contention makes alternate fill trials slower throughout a benchmark run. Evidence: `ran` `python3 -B` invoking `tools.bench.main()` with `--check`, the committed budgets, and injected fill readings. The original `[10, 30] * 10 + [10]` case now reports `20.78%` spread and exits `1`. But `[10, 14] * 10 + [10]` reports `4.16%` and exits `0`. Ten of 21 trials are 40% slower than the median. Dividing the mean absolute deviation by `sqrt(21)` understates the dispersion that §18 requires the check to reject. Keep the full median for budget enforcement and apply the 5% stability threshold to a measure of trial dispersion. [Calculation](</home/d-k-oss/astra-os/SDK/tools/bench.py:71>) · [Section requirement](</home/d-k-oss/astra-os/SDK/todo/01-interface/TODO-01-first-controls.md:585>)

2. **P2 · record. The failed WSL proof still lacks its required module rerun.** Path: The section owner prepares the stamp after the full build failed in `tests.test_ui`. Evidence: `traced` the supplied rerun to `Drawing.test_drawing_speed_budgets_parity_and_scroll`. Its `Ran 1 test` result and five successful benchmark runs establish that the affected scene passed on that host. The post-failure rule calls for the failed test **module**. The missing result is `bosun run -- python3 -m unittest tests.test_ui`, with no new full build required for these fixture and benchmark changes. The supplied site-check result closes the site portion of the prior finding. Exact-candidate `build.yml` status remains unverified because the GitHub CLI could not reach the API. [Proof cadence](</home/d-k-oss/astra-os/SDK/AGENTS.md:12>) · [Benchmark test](</home/d-k-oss/astra-os/SDK/tests/test_ui.py:4863>)

LENS plan-delivery: findings  
LENS record: findings  
HIGHEST: P1  
RECONCILIATION: gaps

## Completion review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-10T04:54:41Z
- Candidate: 05884b7d283a28ea0b24693d4c39c635613467c9
- Effort: low
- Lenses: plan-delivery, record
- Lines: 10
- Digest: eab92d6ff4741418

**P1 · plan-delivery.** The 5% stability gate still accepts recurring 40% slowdowns. **Path:** A benchmark host encounters periodic contention during a fill scene. If every fourth trial slows from 10 to 14 cycles per pixel, five of the 21 trials are slow. Both quartiles and both half-medians remain 10, so the checker reports zero spread. [Stability calculation](/home/d-k-oss/astra-os/SDK/tools/bench.py:72) · [Section requirement](/home/d-k-oss/astra-os/SDK/todo/01-interface/TODO-01-first-controls.md:585)

**Evidence:** `ran` `python3 -B` invoking `tools.bench.main()` with `--check`, the committed budgets, and injected fill readings of `[10, 14, 10, 10] * 5 + [10]`. It printed `10.000 cyc/px (spread 0.00%)` for fill and exited `0`. The two previously reported alternating cases now correctly yield 40% and 200% spread. This recurring gap calls for an explicit rule for how many outlying trials the gate tolerates, with regression coverage at that boundary.

**Record.** The reported 42-test rerun covers the sole failed module under the repository’s proof cadence. The checklist remains open, and the handoff correctly identifies exact-candidate CI as pending.

LENS plan-delivery: findings  
LENS record: clean  
HIGHEST: P1  
COMPLETION: gaps

### Redesign note (stability gate mechanism)

Because quantile and scaled-MAD metrics allowed subsets of trials to exceed 5% without crossing the statistic, replaced the stability statistic in `tools/bench.py` with an explicit outlier-count bound (`MAX_OUTLIER_TRIALS = 4` of `EXPECTED_TRIALS = 21`, checking `devs[16]` alongside half-to-half median drift so at least 17 of 21 trials must lie within 5% of the full median and any pattern with 5 or more outlying trials fails). Added exact boundary regressions in `tests/test_ui.py` (4 slow trials pass; 5 slow trials `[10, 14, 10, 10]*5 + [10]`, 10 slow trials, drifting, and bimodal over-budget fail).

- Implemented: replaced quantile spread with explicit MAX_OUTLIER_TRIALS = 4 bound (devs[16] alongside half-to-half drift) and exact 4-vs-5 outlier boundary tests in 5b467bcb70e58c3c8d4aa607b8a159c7ee3393f7.

## Reconciliation review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-10T04:58:11Z
- Candidate: 5b467bcb70e58c3c8d4aa607b8a159c7ee3393f7
- Effort: low
- Lenses: adversarial, integration, plan-delivery, record
- Lines: 13
- Digest: 9cc33b46db54efc5

The redesign closes the completion finding. On `5b467bcb70e58c3c8d4aa607b8a159c7ee3393f7`, I ran `_scene_stats` against the reported patterns. Four slow trials produced 0% spread, five produced 40%, and the two alternating patterns produced 40% and 200%. The bimodal budget case retained its median of 40 cycles per pixel. The outlier bound applies to each 21-trial batch. The CLI can accept a later batch after retrying an unstable scene.

- **P3, adversarial.** Floating-point rounding can reject a batch exactly at the inclusive 5% limit. I ran `_scene_stats([13, 13.65, 13, 13] * 5 + [13])` and observed `5.000000000000003`. Both readings are expressible as integer cycle counts with the benchmark’s 448,000-pixel `layers` denominator. A repeated batch therefore fails while the diagnostic displays `5.00% > 5.00%`. [Stability calculation](/home/d-k-oss/astra-os/SDK/tools/bench.py:75)
- **P3, integration.** `--check-stability --help` still describes “trimmed spread.” The flag now checks both the fifth-largest deviation from the full median and half-to-half median drift. [CLI help](/home/d-k-oss/astra-os/SDK/tools/bench.py:86)

The recorded four-versus-five regression matches the candidate. The checklist remains open. I independently exercised the statistic and inspected the CLI and assertions. The three live runs, targeted unittest and earlier full proof are reported evidence from the handoff.

LENS adversarial: findings  
LENS integration: findings  
LENS plan-delivery: clean  
LENS record: clean  
HIGHEST: P3  
RECONCILIATION: gaps

- Filed: D01 T01 §21 (both P3s already landed in 20dbccb, 32x --plant-slow in 4865168, Build 48483109698 5/5 green on a366f95c754095d7d980d12c8f6302c1d453c2e5).
