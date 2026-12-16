## Plan review: none

- Writer: agy
- Run: 2026-12-01T11:44:10Z
- Candidate: ee967426c50941f3c110a0fc2296945837b32200
- Effort: medium
- Lenses: plan
- Skipped: astra (incomplete: no final plan verdict line)
- Lines: 12
- Digest: 8743a1b4c42a2d91

Revise the plan before implementation. At `ee96742`, it misses an existing test that will fail when Tier 6 becomes valid and a second function counter that will publish the wrong total.

1. **P2. Preserve the app generator’s unknown-tier refusal test.** Path: `python3 tools/build.py` discovers `tests/test_new_app.py`, which passes `--tier 6` and expects the generator to refuse it and leave the destination absent. Evidence: traced `tools/build.py:53`, `tests/test_new_app.py:19`, and `tools/new_app.py:135`. The generator reads the live tier list, so adding GPU makes that input valid. Use `max(tier_numbers()) + 1` for the refusal case. For the accepted case, generate a Tier 6 app and read back `TIER 6` in `CMakeLists.txt` and `"tier": 6` in `app.json`. The generator writes both at `tools/new_app.py:148`.

2. **P2. Fix the homepage GPU drawer as well as the tiers page.** Path: a visitor selects GPU on the homepage. Evidence: traced `tools/site/build.py:613` and `site/app.js:109`. The browser independently sums every tier’s function rows and labels the selected rows “This drawer adds”. I counted 172 distinct static imports through Desktop at `ee96742`. With the proposed records, the GPU drawer would report 174 and present two inherited loaders as additions. Pass the builder’s distinct cumulative count to the drawer, label the listed functions accurately, and test that selecting GPU shows the same total as Desktop and `docs/tiers.html`.

3. **P2. Test ownership of the declarations in the GPU record.** Path: an ABI editor omits the two loaders from GPU, or puts a GPU export under Desktop. A cumulative Tier 6 lookup can still return all four expected names. Evidence: traced `abi/tiers.json:36`, `abi/tiers.json:45`, `tools/tiers.py:153`, and `tools/tiers.py:165`. Step 5 should explicitly inspect the GPU entry returned by `tiers.load()` for the required DLL/name pairs and assert that `allowed_resolved(5)` excludes both GPU exports. Keep the per-tier PE refusal test. It proves the separate static-import rule.

4. **P3. Reconcile the section’s completion criteria.** `todo/09-platform/TODO-03-gpu.md:62` assigns filling the records to §2 and asks for proof from the first sample. Line 66 requires populated records in §1 and mentions unspecified “other entry points”. Make the two named exports and loaders the explicit §1 deliverable. Assign workload-derived additions and their evidence to the later sections that own them. Include the prescribed `abi: the GPU tier` commit and the full-build and planted-import checkpoints from lines 69 and 71 in the verification plan.

LENS plan: findings  
HIGHEST: P2

## Plan review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-01T11:52:40Z
- Candidate: 76b08d624b728b2a3d9dbbe5b6f4a6acfd7bb26f
- Effort: medium
- Lenses: plan
- Lines: 8
- Digest: 730294085e8e4af6

**P2. The homepage test can pass when the GPU drawer shows the wrong result.** Path: A reader opens the SDK homepage and selects GPU. Evidence: traced `site/app.js:112` and `site/app.js:119`, where the click handler writes the count and renders the resolved exports. `tests/test_site.py:369` reads the JSON payload, and `tests/test_site.py:378` searches the whole tiers page, so Desktop alone can satisfy the count assertion. Require the test to select GPU, assert the visible text `172 functions in all. This drawer lists:` and both resolved export names, then check the count within the GPU section of `docs/tiers.html`. I independently counted 172 distinct static imports through both Desktop and GPU.

**P3. The ownership test leaves the §1 method boundary unchecked.** The correction at `todo/09-platform/TODO-03-gpu.md:64` reserves methods for §2. `tests/test_seed.py:1240` checks the exact `functions` and `resolved` maps. Add `self.assertEqual(gpu["methods"], {})` alongside them so a method added prematurely fails the §1 checkpoint.

LENS plan: findings
HIGHEST: P2
PLAN: gaps
OVERALL: needs-attention

## Round 1: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-01T11:56:55Z
- Candidate: 4dced9bdf813275e31c6b9b724ff5edb066f74eb
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 18
- Digest: aea974bdd8341e41

Reviewed `4dced9b`. Desktop and GPU each allow **172 distinct static imports**. I verified that `python3 -B tools/check_imports.py build/linux/hello-console.exe --tier 6` exits 0. The remaining findings concern regression coverage and documentation.

**P2, quality. The drawer test can pass with the wrong visible count or a missing GPU button.** Path: A visitor opens the homepage and selects GPU. Evidence: traced `tools/site/build.py:624`, `tests/test_site.py:378`, `tests/test_site.py:395`, and `tests/test_site.py:412`. The test takes its expected count from the same generated payload that supplies both displays, and the harness creates seven buttons independently of the built HTML. A shared counting error would satisfy every count assertion. Removing the GPU button or changing its visible badge would also pass. Derive the expected total from the ABI’s distinct `(DLL, symbol)` pairs, then assert that the built GPU button exists with badge `0` and use its position for the click.

**P3, quality. The ownership test accepts an omitted `methods` key.** I removed that key from an in-memory copy of the shipped ABI and ran `tiers.load_data()`. It returned `methods: {}` because the reader supplies that default. Check the raw GPU record for the explicit empty object required by §1. [Ownership assertion](/home/d-k-oss/astra-os/SDK/tests/test_seed.py:1242) · [Reader default](/home/d-k-oss/astra-os/SDK/tools/tiers.py:106)

**P3, source-defect. The guide describes the `gpu` part as available today.** Its runtime loader belongs to §5, and `parts.json` has no `gpu` entry. Describe the current Tier 6 import rule in the present tense and the loader as planned. [Guide](/home/d-k-oss/astra-os/SDK/docs/guide/Astra-OS.md:29) · [Section ownership](/home/d-k-oss/astra-os/SDK/todo/09-platform/TODO-03-gpu.md:42)

**P3, consistency. Two tier counts are stale.** The published changelog describes `main` as having tiers 0 to 5, and the stylesheet comment describes six drawers. The candidate has tiers 0 to 6 and seven drawers. [Changelog](/home/d-k-oss/astra-os/SDK/CHANGELOG.md:6) · [Stylesheet](/home/d-k-oss/astra-os/SDK/site/style.css:1)

LENS adversarial: clean  
LENS integration: clean  
LENS source-defect: findings  
LENS consistency: findings  
LENS quality: findings  
LENS optimization: clean  
HIGHEST: P2  
OVERALL: needs-attention

## Completion review: none

- Writer: agy
- Run: 2026-12-01T12:16:31Z
- Candidate: 1da22265b6d28f58f979e3ccaa49b4716728cca4
- Effort: low
- Lenses: plan-delivery, record
- Skipped: astra (incomplete: no final completion verdict line)
- Lines: 8
- Digest: fa11a2e1655991c8

D09 T03 §1 passes completion review at `5fd2b5e`. Tier 6 follows Desktop, preserves tiers 0 through 5, and lists both loader functions and both resolved exports under the required DLLs. The published tier page states the direct-import restriction and CPU fallback requirement. The import test checks the exact DLL and tier diagnostic at every tier. Commit `76b08d6` satisfies the commit checklist item. Section 2 owns the workload-derived additions and methods. [Section checklist and build order](/home/d-k-oss/astra-os/SDK/todo/09-platform/TODO-03-gpu.md:62)

I independently verified the negative checkpoint by adding `d3d11.dll!D3D11CreateDevice` to Tier 6’s `functions` in memory and running the section’s import test. It failed on the altered function map as required. For the full build, I verified the record in `1da2226`, which changes only the run log. It identifies `5fd2b5e` as the tested commit and records 197 tests with 18 skipped, no live pass owed, and a clean site drift check. [Verification record](/home/d-k-oss/astra-os/SDK/docs/phase-runs/2026-11-30-phase-1.md:303)

LENS plan-delivery: clean  
LENS record: clean  
HIGHEST: none  
OVERALL: clean

## Completion review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-01T12:17:15Z
- Candidate: 1da22265b6d28f58f979e3ccaa49b4716728cca4
- Effort: low
- Lenses: plan-delivery, record
- Lines: 5
- Digest: 5ba60961da4b37eb

LENS plan-delivery: clean  
LENS record: clean  
HIGHEST: none  
OVERALL: clean  
COMPLETION: complete
