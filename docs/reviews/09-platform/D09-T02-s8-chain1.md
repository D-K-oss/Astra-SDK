## Plan review: none

- Writer: agy
- Run: 2026-12-01T18:53:56Z
- Candidate: 7a75082ec4a84a0166adf9e54aec8a4dcd9256c3
- Effort: medium
- Lenses: plan
- Skipped: astra (incomplete: no final plan verdict line)
- Lines: 22
- Digest: faf5a5b289b7a6c4

**Revise the plan before implementation.** An app source can receive the same receipt identity as a trusted SDK source. The proposed archive policy also rejects inputs used by every shipping sample.

1. **P1. The source string does not establish Windows-layer ownership.** Path: An out-of-tree app builds against a separately installed SDK and has its own `sdk/` source directory. Evidence: ran `python3 -B` against `_normalize_source` with separate app and SDK roots. The app’s `sdk/src/start.c` and the SDK’s `src/start.c` both returned `sdk/src/start.c`. Comparing `rec["source"]` to the proposed allowlist grants both objects the exemption. Record the resolved source root and relative path as distinct receipt fields at compile time, carry that identity through archiving, and test two identically named sources from different roots. The public `objects.json` schema can stay unchanged. (`tools/link_check.py:252`, `tools/link_check.py:825`)

2. **P1. The archive lookup rejects legitimate portable and generated members.** Path: `hello-console` links ordinary portable libraries and the generated `libastra_win.a`. Evidence: ran the pinned `llvm-nm -u build/linux/generated/libastra_win.a`. It emitted repeated `bcrypt.dll:` headers, including members with zero undefined symbols. The generator records one archive receipt sourced from `sdk/abi/tiers.json`, with no member map. As written, the missing-basename rule rejects that archive, and the non-Windows-source rule rejects ordinary portable members before finding a prohibited reference. Inspect every member, but require proof of Windows-layer ownership only when a member actually has an undefined private symbol. Test the real generated archive and a mixed archive containing a clean portable member. (`cmake/AstraSDK.cmake:105`, `cmake/AstraSDK.cmake:146`, `cmake/AstraSDK.cmake:467`)

3. **P1. Normal archive indexing discards the proposed member provenance.** Path: Ninja runs `llvm-ar qc` followed by `llvm-ranlib` for an SDK static library. Evidence: traced the generated rule in `build/linux/CMakeFiles/rules.ninja` to `tools/link_check.py:687`, where `_handle_ranlib` rewrites the receipt with only its path, source and new hash. The pinned `llvm-nm -u build/linux/libAstraSDK.a` reports `__imp_astra$ExitProcess` under `start.c.obj`, so losing that map prevents an ordinary shipping link. Preserve member identities across `ranlib`, bind them to the resulting archive hash, and verify read-back after indexing. Cover existing receipts without the new field and accepted append or replace operations, where the current command’s operands may represent only part of the resulting archive. (`tools/link_check.py:78`, `tools/link_check.py:641`, `tools/link_check.py:687`)

4. **P1. Changing the allowlist does not invalidate an existing shipping executable.** Path: A maintainer removes a source from `windows_layer` and rebuilds the same target without changing C code. Evidence: traced `cmake/AstraSDK.cmake:446`. The shipping link depends on `link_check.py`, and the proposed launcher change adds no dependency on `parts.json`. Ninja can keep the previously approved executable without running the new policy. Add both policy manifests to the shipping link dependencies. Test a successful build, removal of an exemption, a rejected incremental rebuild naming the object and symbol, and a successful rebuild after restoring the exemption.

5. **P2. The archive negative test can pass with the entire final-link archive check disabled.** Path: The planned planted library goes through `_handle_ar`, which rejects it before the final link ever sees it. Evidence: traced the separate dispatch and staging paths at `tools/link_check.py:989` and `tools/link_check.py:1004`. Keep the archive-creation and direct-object negatives. For the final-link negative, build and index an archive while its source is allowed, then withdraw the exemption and relink against those same recorded bytes. Require the `archive(member)` diagnostic and exact private symbol. Include an unreferenced member so the test proves inspection extends beyond members the linker would extract.

6. **P2. The plan leaves some admitted inputs and scanner failures without a verdict.** Path: A build can pass a recorded compiler output with a custom suffix, directly or through `-Xlinker`. A missing or failing `llvm-nm` can also produce no usable symbol listing. Evidence: traced `tools/link_check.py:519`, `tools/link_check.py:759`, and `tools/link_check.py:799`. These paths accept inputs independently of the five suffixes in the plan. Inspect every staged input, including allowed direct objects as §8 requires, and fail closed with the input name when inspection fails. Test a recorded COFF object with a nonstandard suffix, a missing sibling `llvm-nm`, and a scanner that exits nonzero. Keep a positive empty-output case: the pinned `llvm-nm -u` succeeded with no output on the actual `hello-window` resource object.

7. **P2. Existing manifest tests need migration to keep testing their original conditions.** Path: The full suite constructs minimal manifests and partial SDK trees. Evidence: traced `tests/test_parts.py:160`, which writes only `parts`, and `tests/test_parts.py:3301`, which copies the production manifest without `src/`. Its positive case at `tests/test_parts.py:3332` supplies only one runtime header. Mandatory validation would reject these fixtures before their intended checks. Give the fixtures valid Windows-layer inputs and resolve the pinned runtime tree explicitly. Add negative cases for a missing or empty `windows_layer` and an invalid `windows_sources` entry, alongside the proposed SDK path tests.

8. **P3. The toolchain pin already exists on both hosts.** `toolchain.json:4` and `toolchain.json:9` already pin the Windows and Linux `llvm-nm` digests under `runs`. `tools/bootstrap.py:391` verifies those entries. Drop the proposed `verify` edit and export the already verified binary from `cmake/toolchain.cmake`.

9. **P3. An unrestricted substring match can reject an unrelated symbol.** A name such as `trim$helper` contains `astra$` without using the private prefix. Match the complete symbol token against the private namespace and its supported COFF decorations. Pair the decorated positive cases with an unrelated substring control.

LENS plan: findings  
HIGHEST: P1

## Plan review: none

- Writer: agy
- Run: 2026-12-01T19:06:27Z
- Candidate: 7a75082ec4a84a0166adf9e54aec8a4dcd9256c3
- Effort: medium
- Lenses: plan
- Skipped: astra (incomplete: no final plan verdict line)
- Lines: 15
- Digest: 13bc0e3deb38b1b0

`D09 T02 §8` has plan gaps. Commit `283b1e3` already implements much of the closing note. The following issues remain even when that note takes precedence over the numbered steps.

1. **P2. Existing build trees need a receipt upgrade.** **Path:** A developer with a successful §7 build updates the SDK and runs an incremental build. The compile launcher command is unchanged, so Ninja can reuse Windows-layer objects whose receipts predate `source_origin` and `source_rel`. The new archive or final-link check then refuses legitimate SDK objects. **Evidence:** Traced `413f64a:tools/link_check.py:831`, which wrote the old receipt, `cmake/AstraSDK.cmake:35`, which still emits the same compile command, and `tools/link_check.py:716`, which requires both new fields. Make the receipt-format change invalidate the producing compile steps, and test an incremental §7-to-§8 build without deleting the build directory.

2. **P1. An archive update can certify stale member provenance.** **Path:** A build tool updates an existing archive through the supported `ar` launcher. If the archive has been replaced since its receipt was written, the launcher carries the old member identities forward and publishes a fresh hash for the changed archive. The final check can consequently authorize a member using another object's provenance. **Evidence:** Traced `tools/link_check.py:758`, which imports provenance on file existence and receipt lookup alone, `tools/link_check.py:788`, which records the resulting hash, and `tools/link_check.py:709`, which trusts the inherited entries. Verify the prior archive against its receipt before retaining any member identity. Cover both a valid incremental update and refusal after the archive bytes change.

3. **P2. A basename does not identify an archive member uniquely.** **Path:** A source-built library contains a Windows-layer object and a clean portable object with the same basename. Only the Windows-layer object has a private reference, yet the proposed “any non-Windows-layer source” rule refuses it. An `ar r` replacement can also leave a retired source attached to the replacement. **Evidence:** Traced `tools/link_check.py:774`, which appends identities by basename, and `tools/link_check.py:708`, which evaluates every identity under that name for a single symbol hit. Bind provenance to each actual member occurrence in archive order and update it according to the archive operation. Test a mixed-origin duplicate basename and a replacement.

4. **P2. The manifest checker and the shipping linker disagree on invalid policy.** **Path:** An SDK maintainer saves a malformed `parts.json`, then builds an app through CMake. An empty list passes the linker's policy loader, while a top-level array produces an uncaught `AttributeError`. A symlinked parent directory pointing inside the root also passes the checker's leaf-only symlink test. **Evidence:** Ran a read-only `python3 -B` probe of `_load_windows_layer_allowlist` with mocked manifest reads. `{"windows_layer":[]}` returned `set()` and `[]` raised `AttributeError`. Traced the path checks at `tools/check_parts.py:263` and `tools/check_parts.py:590`. Share policy validation between the checker and the launcher, reject symlinks in every path component, and assert named refusals through the shipping entry point.

5. **P3. The numbered instructions still contradict the accepted corrections.** Step 2 specifies display-string authorization, substring matching, and suffix-specific inspection. The existing tests already require distinct source origins, accept `trim$helper`, and inspect a custom suffix at `tests/test_parts.py:3957`, `tests/test_parts.py:3996`, and `tests/test_parts.py:4079`. Replace the superseded wording and use the existing `member_provenance` receipt field consistently. Step 1 should also retain the existing `llvm-nm` hashes in `toolchain.json`'s `runs` maps on lines 4 and 9.

LENS plan: findings  
HIGHEST: P1  
PLAN: gaps

## Plan review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-01T19:12:59Z
- Candidate: 1775d67831dcfa539725565c6a56e70d768d0b56
- Effort: medium
- Lenses: plan
- Lines: 12
- Digest: 869309258c3c8bc8

**P1. Runtime provenance trusts a directory choice.** Path: An app build supplies `ASTRA_LLVM_RUNTIMES`, or a developer edits a previously verified runtime checkout and rebuilds. Evidence: traced. [AstraSDK.cmake:30](/home/d-k-oss/astra-os/SDK/cmake/AstraSDK.cmake:30) passes the selected directory into the launcher. [link_check.py:257](/home/d-k-oss/astra-os/SDK/tools/link_check.py:257) assigns the runtime origin by directory membership, and [link_check.py:685](/home/d-k-oss/astra-os/SDK/tools/link_check.py:685) admits a listed relative path. The plan validates the manifest against the pinned tree but never binds the source being compiled to that pin. Require pin verification for the selected runtime sources before granting the exemption. Test that the genuine source passes and that changing its contents at the same relative path withdraws the exemption.

**P2. Archive updates can associate a private reference with the wrong member.** Path: A source-built library uses `llvm-ar r` with two inputs from different directories that have the same basename. Evidence: traced. [link_check.py:823](/home/d-k-oss/astra-os/SDK/tools/link_check.py:823) searches the entire evolving receipt from the beginning for each replacement. Even when creating a new archive, the second input overwrites the first provenance entry. The final check relies on the member ordinal at [link_check.py:754](/home/d-k-oss/astra-os/SDK/tools/link_check.py:754). The current test creates duplicates with `q`, replaces one with `r`, and checks only the archiver exit status before tampering with the archive. [test_parts.py:4166](/home/d-k-oss/astra-os/SDK/tests/test_parts.py:4166) Specify occurrence-aware updates for every admitted archiver operation, including deletion, or explicitly refuse unsupported operations before mutation. Compare the persisted order with `llvm-ar t`, then exercise the final-link decision for the second occurrence.

**P2. The two policy readers can disagree on the runtime manifest.** Path: A maintainer edits `windows_sources` and leaves a stale filename or a path through a symlink. Evidence: traced. [check_parts.py:598](/home/d-k-oss/astra-os/SDK/tools/check_parts.py:598) checks path components and file existence. The shipping reader at [link_check.py:679](/home/d-k-oss/astra-os/SDK/tools/link_check.py:679) checks spelling and duplicates, then admits the entry. The proposed malformed-policy link test covers only `parts.json`. Use the same validation for both consumers when a runtime tree is configured. Test malformed `runtime_sources.json` through the shipping link, restore it, and verify the rebuild succeeds. Preserve C-only builds that have no runtime tree configured.

**P3. The plan omits the section’s full-build checkpoint.** The targeted cases establish the refusal paths, but §8 also requires `python3 tools/build.py` to exit successfully. Include that run in completion evidence so a regression that rejects a legitimate SDK input fails the checkpoint. [TODO-02-boundary.md:249](/home/d-k-oss/astra-os/SDK/todo/09-platform/TODO-02-boundary.md:249)

LENS plan: findings
HIGHEST: P1
PLAN: gaps
OVERALL: needs-attention

## Round 1: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-01T19:20:59Z
- Candidate: a57c0b19405414ced30f7ec906ef32125a1d33c3
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 26
- Digest: 464dfcd8d3a93d3d

**Round 1 needs changes on `a57c0b1`.** I verified that the production policy resolves seven SDK sources and that all six runtime digests match the configured tree. The CMake launcher arguments and both shipping `LINK_DEPENDS` are present. The main remaining defects concern which bytes the receipts certify and how `ar r` handles duplicate names.

1. **P1, adversarial. Archive updates can certify bytes that were never verified.** Path: Another build process replaces an archive while `ar` or `ranlib` is updating it. Evidence: traced. Both handlers verify the existing archive by pathname, then the subprocess reopens that pathname. They publish a new digest with the previously read provenance. A replacement with the same member names and order also passes `llvm-ar t`. Update a verified private copy, derive its receipt from that copy, and publish the result under the lock. [Archiver verification](/home/d-k-oss/astra-os/SDK/tools/link_check.py:837) · [Archiver invocation](/home/d-k-oss/astra-os/SDK/tools/link_check.py:867) · [Ranlib verification and invocation](/home/d-k-oss/astra-os/SDK/tools/link_check.py:912)

2. **P2, adversarial. The runtime source hash can describe a different revision from the object.** Path: A developer restores a modified runtime checkout while a parallel build is compiling it. Evidence: traced. The launcher waits for the compiler to exit, then resolves and hashes the source. If the compiler read the modified revision and the restored file matches the pin, the resulting object receives the pinned digest. The tamper test links an app object against a currently modified runtime tree. It never exercises the digest in a compiled runtime object’s receipt. Bind compilation and hashing to the same source bytes and test the resulting receipt through a link. [Compile and hash order](/home/d-k-oss/astra-os/SDK/tools/link_check.py:1046) · [Runtime authorization](/home/d-k-oss/astra-os/SDK/tools/link_check.py:713) · [Tamper test](/home/d-k-oss/astra-os/SDK/tests/test_parts.py:4223)

3. **P2, integration and source-defect. `ar r` still rejects valid duplicate-basename inputs.** Path: A source-built library creates an archive with `ar r` and supplies two objects with the same basename from different directories. Evidence: traced. The first operand appends a provenance entry. The second can replace that newly appended entry because its index was never marked consumed. The expected list then has one entry for two archive members, and the order check fails after modifying the archive. Match replacements against the original member occurrences. The regression uses `qc` to create duplicates, then `r` with one operand identical to the original. It never exercises the reported case or checks the second occurrence through a final link. [Replacement loop](/home/d-k-oss/astra-os/SDK/tools/link_check.py:854) · [Post-mutation check](/home/d-k-oss/astra-os/SDK/tools/link_check.py:875) · [Regression](/home/d-k-oss/astra-os/SDK/tests/test_parts.py:4162)

4. **P2, consistency. The two policy readers still disagree on user-edited manifests.** Path: A maintainer enters a drive-prefixed runtime path or saves a JSON array as the runtime manifest. Evidence: ran `python3 -B` read-only probes against both readers. With no runtime tree configured, the shipping loader accepted `C:/src/file.cpp` and the checker raised `PartsError` for the same entry. For an array root, `check_cxx_needs` raised `AttributeError: 'list' object has no attribute 'get'`. The checker also makes `windows_layer` optional when `src/` is absent, and the shipping loader silently skips an absent runtime manifest. Use one policy reader, with only runtime file existence and digest verification conditional on a configured tree. [Checker path rules](/home/d-k-oss/astra-os/SDK/tools/check_parts.py:99) · [Optional SDK list](/home/d-k-oss/astra-os/SDK/tools/check_parts.py:268) · [Unchecked runtime root](/home/d-k-oss/astra-os/SDK/tools/check_parts.py:566) · [Shipping reader](/home/d-k-oss/astra-os/SDK/tools/link_check.py:668)

5. **P2, quality. The required receipt-upgrade regression is missing.** Path: A developer updates an existing §7 Ninja build tree and rebuilds a shipping target. Evidence: traced. The incremental test starts with a fresh §8 tree and changes `parts.json`. It would still pass if the compile receipt-version argument disappeared and existing §7 objects were reused. Build once with the old launcher and receipts, upgrade the same tree, and verify that its Windows-layer receipts are regenerated and the executable links. [Compile launcher](/home/d-k-oss/astra-os/SDK/cmake/AstraSDK.cmake:35) · [Incremental test setup](/home/d-k-oss/astra-os/SDK/tests/test_parts.py:4034)

6. **P3, optimization. Symbol scanning holds the build-wide receipt lock.** I timed the pinned `llvm-nm -u` across the 62 existing `AstraOSCxx` objects. The subprocesses alone took 0.454 seconds on this host. The archive handler holds `.objects.lock` for all of them, blocking unrelated receipt publishers. Verified staged copies allow scanning outside that critical section. I found no measured build-budget violation. [Lock and scan loop](/home/d-k-oss/astra-os/SDK/tools/link_check.py:832)

7. **P3, integration. Missing-scanner diagnostics omit the input name.** The explicit and sibling lookup failures report the tool path or driver. The Plan Review requested the input name for scanner failures, and the missing-tool test asserts only `llvm-nm not found`. [Tool lookup](/home/d-k-oss/astra-os/SDK/tools/link_check.py:719) · [Test assertion](/home/d-k-oss/astra-os/SDK/tests/test_parts.py:4095)

The 212-target build, focused tests, and site check are the supplied HEAD evidence. The full `bosun run -- python3 tools/build.py` checkpoint remains pending for completion review.

LENS adversarial: findings  
LENS integration: findings  
LENS source-defect: findings  
LENS consistency: findings  
LENS quality: findings  
LENS optimization: findings  
HIGHEST: P1  
OVERALL: needs-attention

## Completion review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-01T20:17:16Z
- Candidate: e9fdfe0ea5abf8b57bf2dd63a96538243bd3f164
- Effort: low
- Lenses: plan-delivery, record
- Lines: 14
- Digest: 558bed84af6d1929

Five of the seven Round 1 findings are closed. Finding 1 remains partial, and finding 3 lacks the required clean-link proof.

1. **P2, plan-delivery. Concurrent archive updates can silently lose a member.** Path: Two build processes update the same archive, or `ranlib` overlaps an `ar r` update. Evidence: traced. Both handlers release `.objects.lock` after staging the prior archive. Each later reacquires the lock and publishes its private copy without checking whether the destination changed. Both commands can return success while the last publisher overwrites the other update with a matching receipt for stale contents. The private copy closes the original byte/provenance mismatch. A per-archive lock spanning staging through publication would also preserve concurrent updates while keeping `llvm-nm` outside the build-wide lock. [Archiver staging](/home/d-k-oss/astra-os/SDK/tools/link_check.py:881) · [Archiver publication](/home/d-k-oss/astra-os/SDK/tools/link_check.py:940) · [Ranlib staging and publication](/home/d-k-oss/astra-os/SDK/tools/link_check.py:970)
2. **P2, plan-delivery and record. The duplicate-basename regression passes when the final link fails.** Path: A source-built library creates an archive with `ar r` from two objects sharing a basename, then links an executable using the second member. Evidence: traced. The implementation bounds replacement to `range(orig_len)` and verifies member order. The test checks both archiver exit codes, but discards the final link status `rc_dl` and checks only that the output lacks `link_check:`. A linker error therefore passes the regression. The test needs to require exit zero and the expected `dup_ok.exe`. [Replacement logic](/home/d-k-oss/astra-os/SDK/tools/link_check.py:909) · [Final-link assertion](/home/d-k-oss/astra-os/SDK/tests/test_parts.py:4182)
3. **P3, record. The stated `ranlib` verification exceeds what runs.** `_handle_ranlib` stages a verified archive, runs the indexer on that copy, checks non-thin magic, hashes it, and publishes it atomically. It carries the prior member provenance forward without running `llvm-nm -u` or comparing `llvm-ar t` output with the receipt. The final-link scanner still checks the archive. [Ranlib implementation](/home/d-k-oss/astra-os/SDK/tools/link_check.py:972) · [Final-link scan](/home/d-k-oss/astra-os/SDK/tools/link_check.py:1352)

Findings **2, 4, 5, 6 and 7** are closed by inspection. I traced the runtime source checks and restored-tree rejection test, shared policy validators, same-directory receipt upgrade, scans outside `.objects.lock`, and missing-scanner diagnostic assertions. The §8 Windows-layer list, planted-library diagnostic, and requested commit `283b1e3` are present.

`HEAD` is `e9fdfe0`. Its only change after `5bd3276` records the supplied verification results: 209 tests passed with 18 skipped, no live pass was owed, and the site check found no drift. I verified the commit range and record. I did not rerun the full suite.

LENS plan-delivery: findings
LENS record: findings
HIGHEST: P2
COMPLETION: gaps

- Implemented: per-archive outer lock spanning staging through atomic publication in _handle_ar and _handle_ranlib while keeping llvm-nm outside .objects.lock in 6533a78
- Implemented: clean-link assertion requiring exit 0 and dup_ok.exe on the duplicate-basename final-link regression in 6533a78

## Reconciliation review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-01T20:22:11Z
- Candidate: 175609cfab7c1f72a9d846b6d3fb993d5d0d81da
- Effort: low
- Lenses: adversarial, integration, plan-delivery, record
- Lines: 14
- Digest: 366cb8d97bf9e027

Both blocking P2 findings are closed in HEAD `175609c`. Commit `6533a78` contains both fixes. HEAD adds the review record.

1. `_handle_ar` and `_handle_ranlib` acquire the same per-archive lock before staging and hold it through archive, receipt, and manifest publication. Both acquire `.objects.lock` only inside the archive lock. A second updater therefore stages the first updater’s published archive. Symbol scanning, archiving, and indexing run outside `.objects.lock`. [Archiver](/home/d-k-oss/astra-os/SDK/tools/link_check.py:881) · [Indexer](/home/d-k-oss/astra-os/SDK/tools/link_check.py:976)
2. The duplicate-basename regression links with `-Wl,--entry=clean_dup_fn -Wl,--subsystem,console -Wl,--gc-sections`. It requires both `rc_dl == 0` and an actual `dup_ok.exe` in the fresh build directory. [Link and assertions](/home/d-k-oss/astra-os/SDK/tests/test_parts.py:4183)
3. The corrected P3 account matches the code. `_handle_ranlib` stages a verified archive, indexes the private copy, checks non-thin magic, hashes the result, carries forward member provenance, and atomically replaces the archive while holding both locks. At final link, `llvm-nm -u` scans the staged archive, and private-symbol hits are checked against provenance by member occurrence. [Ranlib publication](/home/d-k-oss/astra-os/SDK/tools/link_check.py:981) · [Member scan](/home/d-k-oss/astra-os/SDK/tools/link_check.py:774) · [Final-link caller](/home/d-k-oss/astra-os/SDK/tools/link_check.py:1360)

I traced HEAD directly. The supplied full-suite result belongs to `5bd3276` (209 tests, OK, 18 skipped). The supplied post-fix checks report `PrivateNameBoundary` 2/2 OK, no live pass owed, and no site drift. I did not rerun those checks.

LENS adversarial: clean
LENS integration: clean
LENS plan-delivery: clean
LENS record: clean
HIGHEST: none
RECONCILIATION: complete
