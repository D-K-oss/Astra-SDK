## Round 1: none

- Writer: claude
- Run: 2026-11-30T05:06:39Z
- Candidate: 8a86733d2b86e21628beeb72c27070ea8d8b7b0a
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Skipped: astra (incomplete: no final round verdict line)
- Lines: 24
- Digest: fab9a8dc9743db19

The read retry preserves the accumulated bytes and reuses the same synchronous handle. I found one deadline discrepancy on the non-replacing write path and several gaps in what the Windows tests prove.

| Severity | Finding | Path | Evidence |
|---|---|---|---|
| P2 | `src/file.c:125` starts the write deadline late. | A publisher using `replace=false` gets a sharing refusal during the rename, then queries the destination on a slow or remote volume. | **traced** `MoveFileExW` fails at line 120. `GetFileAttributesW` runs at line 125 before `passing` records the first refusal at line 34. If the lookup takes two seconds and finds no destination, the code can still sleep and issue another rename. Capture the refusal time before the lookup while preserving the immediate `ASTRA_EXISTS` branch. |
| P2 | `tests/test_seed.py:124` uses elapsed time as proof that the operation encountered a refusal. | On a busy Windows host, the fixture thread can be descheduled before its first open, the write can spend the hold flushing its temporary file, or the reader can reach the locked range after the Python timer releases it. | **traced** The release thread starts at `tests/fixtures/held_file.c:54`, and the range timer starts before launching the reader at `tests/test_seed.py:160`. A successful first attempt can satisfy the 450 or 500 ms lower bound. The opposite timing error is possible too: an ordinary slow launch can shorten the measured range wait below 500 ms. Also, the 500 ms sharing test can pass the old loop on the writer’s reported host: 50 tries lasted 753 to 807 ms there. |
| P2 | `tests/test_seed.py:146` cannot distinguish neighboring read chunks. | A regression after a range refusal substitutes the previous 4 KiB chunk for the refused chunk while preserving the total length. An archive with distinct records would be corrupted. | **ran** a `python3 -B` probe using `HeldFiles.fnv` and the exact fixture bytes. Replacing the chunk containing offset 600,000 with its predecessor yielded `True` for both byte equality and digest equality. Give each chunk distinct deterministic content. |
| P2 | `tests/test_seed.py:134` does not detect a retry after the final sleep crosses the deadline. | A Windows reader or publisher wakes just after two seconds and the target becomes available before its next attempt. | **traced** Changing `src/file.c:37` to `return true` permits that late attempt. In the test the target stays held for three seconds, so the extra attempt fails, the next deadline check stops the loop, and all assertions at lines 135 to 139 still pass. The range test likewise keeps its long lock until the reader returns. A controlled clock and attempt count would distinguish the two implementations. |
| P3 | `tests/fixtures/held_file.c:64` cannot establish whether release preceded return. | Windows schedules either fixture thread between closing the held handle, returning from the SDK call, and sampling `released`. | **traced** Lines 16 and 17 close the handle and then set the flag. Lines 62 to 64 sample the flag after the call. Either gap can reverse the reported ordering. `volatile` cannot make those events coincide. For the long-hold assertion, retaining the handle until the call returns would establish the ordering directly. |
| P3 | `include/astra-os/file.h:13` and `docs/guide/text-and-files.md:51` overpromise “at once.” | A caller publishes a large payload to an already-taken name, or fills the disk while staging that payload. | **traced** `src/file.c:104` creates the temporary file and lines 111 to 117 write, flush, and close it before the destination collision is checked. Staging can take time or return `ASTRA_FAILED`. The guarantee the code provides is that a detected collision returns `ASTRA_EXISTS` without a retry sleep. |

For `astra_read`, the open loop passes its existing deadline into `take_all` at `src/file.c:84`. A range refusal retries before the append at line 59, with the handle and accumulated prefix intact. `astra_read_input` has its own deadline and retains the broken-pipe EOF behavior. This agrees with Windows’ synchronous read and byte-range locking semantics. [Microsoft ReadFile documentation](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile)

**Verification.** HEAD and its parent matched the requested commits. `python3 -B tools/check_imports.py --tier 0 build/linux/held-file.exe` exited 0 for the available binary. WSL blocked Windows Python startup with `UtilBindVsockAnyPort: socket failed 1`, and the site checker could not acquire its reference lock on the read-only filesystem. I could not independently reproduce the writer’s four native test results, mutation results, or full site check.

LENS adversarial: findings  
LENS integration: findings  
LENS source-defect: findings  
LENS consistency: clean  
LENS quality: findings  
LENS optimization: clean  
HIGHEST: P2

**Verdict: changes requested.**

## Writer note: the first reply

- The reply above was recorded as no review: the prompt did not ask for its final `OVERALL:` line. Its findings were verified against the code and acted on in the next commit, and the round is run again on that commit.
- P2 write deadline: fixed, the wait starts at the refusal (`refused`) before the destination lookup.
- P2 elapsed time as proof: fixed, the fixture's thread releases the hold a set time after the call began (an event set at the call's start), so `ASTRA_OK` in at least that long means every try until the release was refused; the short hold is 1 s, past the old count's 750 to 830 ms on this host; the range lock is released 1.5 s after the reader starts and the read must take at least 1 s (a slow start fails the test, never passes it).
- P2 neighbouring chunks: fixed, every 4 bytes of the 1 MiB file are distinct.
- P2 a retry after the deadline: answered. With no clock seam in the SDK, a black-box test cannot place a release between the last sleep's wake and a late try; the upper bound of 2.5 s and the code's check after the sleep are what holds it. A controlled clock would be a test hook the SDK does not have.
- P3 the `released` ordering: fixed, the flag is set before the handle is closed, so a 0 read after the call proves it returned while held.
- P3 "at once": fixed, "without waiting" in the comment and the guide.
- Windows' Python, HeldFiles: Ran 4 tests in 17.262s, OK. Control (50 tries, rebuilt): all five cases failed, the short hold `(4, 0)` and the timing ones at 775 to 827 ms.

## Round 2: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-30T05:10:11Z
- Candidate: 033954aada9fbd6f5fdf7410ea6980c11abeb824
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 26
- Digest: 86f151e122c8afc8

The production retry loop implements the requested deadline. The main outstanding issue is that the short-hold tests can pass without the SDK ever encountering a refusal. The first-round write-deadline and neighboring-chunk findings are fixed.

1. **P2 `tests/fixtures/held_file.c:63` and `tests/test_seed.py:162`. The short-hold tests still infer a refusal from elapsed time.** Path: On a busy Windows runner, the calling thread can be descheduled immediately after `SetEvent`, a write can spend the hold in `FlushFileBuffers`, or a reader can stall before reaching offset 600,000. Evidence: **traced**. The fixture starts its clock at line 62 and signals the release thread before entering the SDK at lines 64 and 65. A one-second pause there allows a successful first attempt to satisfy both short-hold assertions. The range timer starts before the reader process launches. A pause inside the measured read, before the locked chunk, can likewise produce the expected digest and elapsed time without a refused `ReadFile`. Conversely, a slow process launch can make a genuine retry fail the one-second minimum. The longer hold improves the old-loop control on the writer’s host. To establish the claimed behavior, the test needs evidence of an actual refusal followed by success.

2. **P2 `tests/test_seed.py:136`. The deadline test still accepts one forbidden retry.** Path: A reader or publisher wakes after the deadline and finds that the other process has just released the file. Evidence: **traced**. Changing `src/file.c:42` to `return true` allows an extra attempt. The three-second hold makes that attempt fail, the pre-sleep check at `src/file.c:40` then stops the loop, and every assertion at `tests/test_seed.py:137` through `141` still passes. The writer correctly identifies the limit of the wall-clock test. A test build with a controlled `Sleep` and clock could assert the attempt count without changing the public SDK. The production post-sleep check itself is correct.

3. **P2 `src/file.c:135`. A persistent hold on the staging file can prevent a later publish after release.** Path: A scanner opens the completed `.part` file without delete sharing after the publisher closes it and keeps it open through timeout. The same publisher later retries with its existing `unique` value. Evidence: **traced**. The hold that refuses `MoveFileExW` at line 125 also refuses `DeleteFileW` at line 135. Cleanup ignores that result. Even after release, the next call fails at `CREATE_NEW` on lines 109 to 112 because the staging name remains occupied. This behavior predates the change. The recovery test at `tests/test_seed.py:142` exercises a held destination only.

4. **P3 `tests/fixtures/held_file.c:18`. The release flag still has a C data race.** Path: The release thread writes `released` while the caller samples it after the SDK call. Evidence: **traced**. Moving the store before `CloseHandle` fixes the ordering needed for the one-sided “still held” assertion, but the `volatile LONG` at line 10 provides no C atomic synchronization with the load at line 67. The thread join happens at line 79, after the sample. An atomic flag would preserve the writer’s ordering argument.

5. **P3 `tests/test_seed.py:186`. The immediate-result checks impose limits on unrelated work.** Path: A Windows runner takes more than 100 ms to flush a temporary file or is descheduled for 50 ms during a missing-file lookup. Evidence: **traced**. Lines 186, 190 and 194 time the whole call. `src/file.c:121` flushes before checking the destination, and `src/file.c:84` performs the lookup before classifying a missing file. Correct calls can exceed these limits with zero retry sleeps. Counting retry sleeps would test the contract directly.

6. **P3 `include/astra-os/file.h:13` and `docs/guide/text-and-files.md:51`. “Without waiting” still overstates when `ASTRA_EXISTS` is guaranteed.** Path: A publisher writes to a taken name while the staging volume is full. Evidence: **traced**. A staging write or flush failure at `src/file.c:118` or `121` skips the rename and destination check entirely, returning `ASTRA_FAILED`. The precise guarantee is that once `astra_write` detects a destination collision, it returns `ASTRA_EXISTS` without a retry sleep. The first-round wording issue remains.

**Caller and ABI checks.** `astra_read` passes the same wait from `CreateFileW` into `take_all`. On a range refusal, `take_all` retries on the same synchronous handle before appending anything, preserving the accumulated prefix. `astra_read_input` creates its own wait and retains broken-pipe EOF handling. `astra_write` now records the first refusal before `GetFileAttributesW` and checks `ASTRA_EXISTS` before sleeping. I found no changed caller that resets the deadline or duplicates or drops a read chunk. Windows documents that a synchronous read uses the file position and fails if it overlaps another process’s locked range. [Microsoft ReadFile documentation](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile)

**Verification.** HEAD matched `033954aada9fbd6f5fdf7410ea6980c11abeb824`. The added Windows calls are in Tier 0, and `python3 -B tools/check_imports.py --tier 0 build/linux/held-file.exe` exited 0 for the available binary. I also ran the neighboring-chunk substitution against the revised fixture data. Its digest changed from `7845951491141640997` to `11943952168220050725`, confirming that the test now detects that corruption. Windows Python startup failed with `UtilBindVsockAnyPort: socket failed 1`, and the full site check required writable scratch space. The writer’s native test timings, mutation run and site result therefore remain independently unverified.

LENS adversarial: findings  
LENS integration: findings  
LENS source-defect: findings  
LENS consistency: clean  
LENS quality: findings  
LENS optimization: clean  
HIGHEST: P2  
OVERALL: needs-attention

## Writer note: Round 2

- Findings 1, 2 and 5 share one cause, a black-box test that cannot see a try. Fixed by `tests/fixtures/file_wait.c`: `src/file.c` built with a controlled clock and `Sleep` (each sleep moves the clock 4 ms, no real time passes) and a counted `CreateFileW`, holding its own file with no sharing. `FileWait` in `tests/test_seed.py` asserts the tries: held through the wait, 500 opens and 500 sleeps, none after 2 s; released at 1 s, 251 opens and 250 sleeps, then the bytes; released during the sleep that crosses the wait (7 ms steps, release at 2001), no try after waking; a missing file and a taken name, 0 sleeps; a replace released at 1 s, 250 sleeps and the new bytes. The reviewer's mutation (`return true` after the sleep) fails two of them (`(4, 500, 501)` and `0 != 4`). The black-box `HeldFiles` stay as the real-hold proof; their sub-100 ms and sub-50 ms limits are dropped for the sleep counts.
- Finding 3 (a held staging file blocks a later write with the same unique part): fixed, `astra_write` removes its own leftover temporary file once and makes it again; `replace-leftover` proves it.
- Finding 4: fixed, the flag is an atomic store before the close and an atomic load after the call.
- Finding 6: fixed, "a taken name found is not waited for", in the comment and the guide.
- Windows' Python: `HeldFiles` and `FileWait`, Ran 10 tests in 17.707s, OK. `tools/check_imports.py --tier 0` passes for `file-wait.exe` and `held-file.exe`; `tools/site/build.py --check`: nothing has drifted.

## Round 3: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-30T05:13:54Z
- Candidate: 65d53985feda77d4eb3f3ab9d5835d01bd1da2d5
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 22
- Digest: c815fd68bf595b5e

**P1 at `src/file.c:110`. Staging-file recovery can delete a caller’s existing file.** Path: A user runs the guide’s copy example with source `report.copy.part` and destination `report`. Both are valid filenames, and there is only one writer. Evidence: **traced**. The example reads and closes the source, then calls `astra_write(..., "copy")` at `docs/guide/text-and-files.md:31`. The SDK constructs `report.copy.part` at `src/file.c:104`. When `CREATE_NEW` reports a collision, line 110 deletes that file on the assumption that this caller owns it. A successful copy therefore removes its source. If staging subsequently fails, the source is still gone. The previous implementation preserved the colliding file. The earlier stale-stage finding was real, but the fix needs to choose a fresh staging name on collision and preserve the existing entry.

**P2 at `tests/test_seed.py:204`. The short range-lock case can pass without a refused `ReadFile`.** Path: On a busy Windows runner, the reader starts its clock and is then descheduled before reaching offset 600,000. The timer releases the lock during that pause. Evidence: **traced**. The timer starts at line 204, before the subprocess is launched at line 207. A pause of 1.5 seconds inside the measured call allows every read to succeed on its first attempt, with both the correct digest and the required elapsed time at lines 217 and 218. Conversely, a slow process launch can make a genuine retry miss the one-second minimum. The controlled fixture at `tests/fixtures/file_wait.c:29` observes opens and sleeps, but never a refused `ReadFile`. Its sharing tests close the earlier finding for open and publish retries. The range case still needs to observe `ERROR_LOCK_VIOLATION` after a successful prefix read, then release the lock and verify the full digest.

**P3 at `tests/test_seed.py:231`. The taken-name test still times unrelated work.** Path: A publisher’s temporary-file flush takes two seconds on a loaded disk. Evidence: **traced**. `src/file.c:125` flushes before checking the destination at line 135. The SDK can return `ASTRA_EXISTS` with zero retry sleeps and still fail the elapsed-time assertion. The controlled assertion at `tests/test_seed.py:122` already checks the promised behavior directly. The earlier timing finding is only partially fixed.

**P3 at `tests/fixtures/file_wait.c:17`. The controlled clock ignores the requested sleep duration.** Path: A maintenance change accidentally changes `Sleep(4)` to `Sleep(0)`, increasing retry traffic under contention. Evidence: **traced**. `fake_sleep` discards `ms` and advances by four milliseconds regardless. The assertion at `tests/test_seed.py:107` would still report exactly 500 sleeps and 500 opens. Checking the requested delay would preserve the separate seven-millisecond simulation of a late wake.

**Retry and caller contracts.** `astra_read` carries one deadline from the open loop into `take_all` at `src/file.c:89`. A range refusal retries on the same synchronous handle before the append at line 64, preserving the accumulated prefix. `astra_read_input` gets its own deadline and retains broken-pipe EOF handling. On publication, `src/file.c:134` records the refusal before the destination lookup, a detected collision bypasses sleep, and `src/file.c:42` checks the deadline after waking. The header and guide now describe a *detected* collision accurately. [Microsoft’s `ReadFile` contract](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile)

**Earlier rounds.** The distinct-chunk payload fixes the digest blind spot. The controlled late-release case catches the forbidden final retry. The atomic store before `CloseHandle` makes a sampled zero valid evidence that the call returned while the handle was held. The native short sharing tests can still miss the hold through scheduling, but the controlled sharing tests independently establish refusal followed by success. The remaining issues with the writer’s answers are identified above.

**Verification.** HEAD matched `65d53985feda77d4eb3f3ab9d5835d01bd1da2d5`. I ran `python3 -B tools/check_imports.py --tier 0` against both available fixture executables. Both exited 0. Windows Python startup failed with `UtilBindVsockAnyPort: socket failed 1`, so I could not independently reproduce the native tests or the old-loop mutation results. The site check required writable scratch space and could not complete in this read-only review.

LENS adversarial: findings  
LENS integration: findings  
LENS source-defect: clean  
LENS consistency: clean  
LENS quality: findings  
LENS optimization: clean  
HIGHEST: P1  
OVERALL: needs-attention

## Writer note: Round 3

- P1 (the staging fix could remove a caller's file of that name): fixed. `astra_write` no longer removes anything at its temporary name: a taken `<path>.<unique>.part` makes it try `<path>.<unique>.<n>.part` (up to 16), and a file of the staging name is kept. `FileWait.test_a_file_of_the_staging_name_is_never_removed` proves the leftover and the guide's copy case (a source named `f.txt.w.part`) are both kept.
- P2 (the range lock never observed refused): fixed. The controlled fixture now also stands in for `ReadFile` and `GetLastError` and refuses a read reaching offset 600,000 with `ERROR_LOCK_VIOLATION` until a set clock time: 1 open, 250 refused reads and 250 sleeps, then every byte of the 1 MiB file once and in order; past the wait 500 and 500 and `ASTRA_FAILED`. Removing the locked-read retry fails it (`4 != 0`) and the real-lock `HeldFiles` case.
- P3 (the taken-name test timed unrelated work): fixed, the elapsed-time bound is gone; `FileWait` counts its sleeps (0).
- P3 (the controlled clock ignored the requested sleep): fixed, the fixture counts every sleep not of 4 ms and `FileWait` requires none.
- Windows' Python: `HeldFiles` and `FileWait`, Ran 11 tests in 17.757s, OK. Import checks Tier 0 pass for both fixtures; `tools/site/build.py --check`: nothing has drifted.

## Round 4: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-30T05:17:51Z
- Candidate: db7d8f18dca09bbd1dc602600cc5515864fcbcad
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 22
- Digest: 423d802c3fbe86b0

The retry loop matches the requested deadline and preserves the read position. The remaining production issues are in `astra_write`’s staging-file recovery. One can publish the wrong bytes while returning `ASTRA_OK`. The other can permanently block a publisher after repeated interrupted writes.

1. **P2 `src/file.c:140` | A retry can publish a different writer’s file.** **Path:** Two copy jobs use distinct `unique` values and valid destination names in the same directory. The first stages `report` at `report.copy.1.part` because `report.copy.part` already exists. While a scanner holds `report` and the first job waits, the second job publishes its own output to `report.copy.1.part`. **Evidence:** Traced `src/file.c:119`, `:137`, `:140` and `:150`. `CREATE_NEW` establishes ownership at creation, but the writer closes that handle before publication. The next rename resolves the staging pathname again. It can move the second job’s bytes into `report`, remove the second job’s output, and return `ASTRA_OK`. If the destination stays held, cleanup can instead delete the second job’s output. The previous P1 involving a file already present when staging begins is fixed. The ownership gap is between close and rename. A regression should replace the staging entry during that interval and check both destinations.

2. **P2 `src/file.c:119` | Sixteen leftovers permanently exhaust staging for a destination.** **Path:** A publisher reuses its `unique` value across runs. A process stop after staging, or a scanner that prevents both rename and cleanup, leaves a `.part` file. These accumulate across runs without requiring sixteen simultaneous holds. **Evidence:** Traced `src/file.c:119`, `:123`, `:126` and `:150`. Once the base name and suffixes `1` through `15` exist, every later call returns `ASTRA_FAILED` before reaching the destination, even after all holds clear. The regression at `tests/test_seed.py:139` establishes recovery from one leftover. The earlier staging-recovery finding is only partly closed. A fresh per-operation name would avoid a fixed pool while preserving existing files.

3. **P3 `tests/test_seed.py:221` | The native short-hold tests still draw conclusions that elapsed time cannot establish.** **Path:** A loaded Windows runner delays process startup, stalls the reader before offset 600,000, or spends the short sharing hold flushing the staging file. **Evidence:** Traced `tests/test_seed.py:179`, `:219`, `:223` and `:234`, and `tests/fixtures/held_file.c:63`. The range timer starts before the reader launches. A 700 ms launch delay can leave only 800 ms of genuine contention and fail the one-second minimum. A pause inside the measured call can let the lock expire before the first overlapping read and still pass. The controlled cases now prove actual refusals, retry counts and byte equality, so the earlier coverage gap is closed. The native assertions and comments still make the suite timing-sensitive. The 2.5-second whole-call ceilings have a similar scheduling dependency. [Microsoft `Sleep` scheduling contract](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleep)

4. **P3 `tests/test_seed.py:225` | A fixture failure can leave its unlock timer using a closed descriptor.** **Path:** The reader subprocess fails to start, times out, or returns a fixture error before the 1.5-second timer fires. **Evidence:** Traced `tests/test_seed.py:216` through `:230`. An exception from `self.held()` skips `timer.join()`, and `finally` closes `fd`. The callback can then call `os.lseek` on a closed or reassigned descriptor. Cancel and join the timer in `finally` before closing `fd`.

**Retry and earlier-round checks.** `astra_read` passes one wait from open into `take_all`. A range refusal continues on the same synchronous handle before any append, retaining the prefix. `astra_read_input` starts its own wait and keeps broken-pipe EOF handling. `astra_write` timestamps the rename refusal before probing the destination and returns a detected `ASTRA_EXISTS` without a retry sleep, as the revised guide describes. The post-sleep clock check rejects a late retry. The controlled tests distinguish neighboring chunks, count refused reads, detect an attempt after expiry, and check the requested sleep duration. The C release flag is atomic, and its store before `CloseHandle` makes a sampled zero valid evidence that the call returned while held. [Microsoft `ReadFile` contract](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile)

**Verification.** HEAD matched `db7d8f18dca09bbd1dc602600cc5515864fcbcad`. Both available fixture executables passed `tools/check_imports.py --tier 0`, and all nine `tests.test_seed.ImportCheck` tests passed. Windows Python startup failed with `UtilBindVsockAnyPort: socket failed 1`, so the writer’s native runs and mutation timings remain independently unverified. The full site check required writable temporary storage.

LENS adversarial: findings  
LENS integration: findings  
LENS source-defect: clean  
LENS consistency: clean  
LENS quality: findings  
LENS optimization: clean  
HIGHEST: P2  
OVERALL: needs-attention

## Writer note: Round 4, the staging name redesigned

- The staging-file gap came back three times (Round 2 finding 3, Round 3 P1, Round 4 findings 1 and 2), each time from a fixed name: first one name reused, then a pool of sixteen. Redesigned instead of patched: every write stages under a name of its own, `<path>.<unique>.<number>.part`, the number new for each write of the process (the counter clock plus a count of writes), taking a new number if one is taken. Nothing at an existing name is ever removed, reused or published; no fixed pool can run out; and no other writer can know the name between the close and the rename (finding 1), since callers give different unique parts and the number is this write's. `FileWait.test_a_file_of_the_staging_name_is_never_removed` keeps 21 files at the old names and the guide's copy case, and publishes only the new bytes. Lyen's own check of a staging file (`<id>.post.<unique>.….part`) still holds.
- P3 3: the native `HeldFiles` keep their end-to-end real holds and locks with result and bytes; the lower bounds that elapsed time could not establish are gone (`FileWait` proves the refusals and tries), and the ceilings are 4 s, a gross overrun only.
- P3 4: fixed, the unlock timer is cancelled and joined before the descriptor is closed, and the lock is released once, whoever reaches it first.
- Windows' Python, `HeldFiles` and `FileWait`: Ran 11 tests in 17.873s, OK. Tier 0 import checks pass for both fixtures; `tools/site/build.py --check`: nothing has drifted.

## Round 5: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-30T05:21:17Z
- Candidate: f6b0836d98aef76aadec9d7452780179e98aed64
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 22
- Digest: 00a1801107dda073

The read retry preserves the accumulated bytes and uses one deadline from the first refusal. The blocking issue is in `astra_write`: the new staging name avoids old-name collisions, but another process can still replace the staged file before publication.

1. **P2 `src/file.c:140` | A publisher can return `ASTRA_OK` with another file’s bytes.** **Path:** A publisher waits on a held destination in a shared directory. A directory watcher sees the `.part` entry and replaces it during the wait. **Evidence:** Traced `src/file.c:140`, `:143`, and `:153`. The publisher closes its exclusive handle, then resolves the staging pathname again on every rename attempt and on cleanup. After replacement, it can publish or delete the replacement entry. A watcher can enumerate the name without guessing the counter, as the SDK’s own `astra_list` demonstrates at `src/file.c:202`. The regression at `tests/fixtures/file_wait.c:115` covers entries present *before* creation only. Round 4’s fixed-pool exhaustion finding is resolved, but its ownership finding remains open. The claim at `docs/reviews/contributions/lyen-file-wait.md:169` should be corrected.

2. **P2 `src/file.c:111` | Previously writable destination names now fail during staging.** **Path:** A caller saves a file with a 248-character ASCII basename in a drive root and supplies `unique="w"`. **Evidence:** Traced the old `.w.part` suffix and the new `.w.<number>.part` suffix, and checked their lengths with Python. The old staging component is exactly 255 characters. The new one is at least 257. On a volume with a 255-character component limit, `CreateFileW` at `src/file.c:125` fails before publication, although the destination and old staging name both fit. A short sibling staging basename independent of the destination’s length would preserve this caller. [Microsoft’s Windows path limits](https://learn.microsoft.com/en-us/windows/win32/fileio/maximum-file-path-limitation)

3. **P2 `src/file.c:111` | Concurrent writes introduce a C data race.** **Path:** Two worker threads call `astra_write` in the same process, even for unrelated destinations and with distinct `unique` arguments as the header requires. **Evidence:** Traced `src/file.c:106`, `:111`, and `:124`. Every call increments the same non-atomic static `uint64_t` without synchronization. Concurrent increments have undefined behavior in C. `CREATE_NEW` checks filesystem collisions after the increment and cannot protect this shared state. The fixture already uses atomic operations for its cross-thread counterparty at `tests/fixtures/held_file.c:18`.

4. **P3 `tests/fixtures/held_file.c:3` | The native fixture still overstates what its timing proves.** **Path:** Windows deschedules the caller after `SetEvent`, or the staging flush consumes the short hold before the first rename. Conversely, the caller can return during a long hold and then be descheduled before sampling the release flag. **Evidence:** Traced `tests/fixtures/held_file.c:63` through `:67` and `tests/test_seed.py:194`. A short case can succeed on its first attempt. For the long case, an atomic zero proves the handle was still held at return, but a later sample of one can fail a correct call. The controlled tests establish actual refusals, so the earlier coverage finding is closed. Holding the long-case handle until the caller returns would remove the remaining false failure.

**Earlier rounds and caller contracts.** The candidate timestamps a refused rename before the destination lookup, bypasses sleep for a detected collision, and rechecks the deadline after sleep. `astra_read` passes the same wait from open into `take_all`. A locked `ReadFile` retries on the same synchronous handle before appending anything, preserving the prefix and read position. `astra_read_input` starts its own wait and retains broken-pipe EOF handling. The header and guide accurately describe the retry and detected-collision behavior. The controlled fixture checks the requested sleep duration, counts refusals, distinguishes neighboring chunks, and catches a forbidden late retry. The old deletion of a pre-existing staging file is fixed. The Python unlock timer is now cancelled and joined before descriptor close. [Microsoft’s `ReadFile` contract](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile)

**Verification.** HEAD matched `f6b0836d98aef76aadec9d7452780179e98aed64`. Both available fixture executables passed `tools/check_imports.py --tier 0`, and all nine import-check tests passed. Linux Python skipped the eleven Windows cases. Windows Python startup failed with `UtilBindVsockAnyPort: socket failed 1`, so the native timings and mutation results remain writer-reported. I did not rerun the site check because it requires writable scratch space.

LENS adversarial: findings  
LENS integration: findings  
LENS source-defect: clean  
LENS consistency: clean  
LENS quality: findings  
LENS optimization: clean  
HIGHEST: P2  
OVERALL: needs-attention

## Writer note: Round 5, the staging change withdrawn

- Findings 1 to 3 are all about the temporary file of `astra_write`, which this contribution does not need to change. The ownership gap between the close and the rename, and a leftover that blocks the next write with the same unique part, are older than it (Round 2 said so of the second). Two attempts here to fix them (removing a leftover, a name of its own per write) each brought a new defect: a removed caller's file, a pool that runs out, longer names, a data race. So `astra_write`'s staging is back exactly as it was at `cb046c4` (`git diff cb046c4 -- src/file.c` changes only the wait and the locked read), and both problems are filed in `todo/findings.md` with what a fix needs (renaming through the open handle, `SetFileInformationByHandle`, outside Tier 0 today). The Round 4 note's claim about finding 1 is withdrawn with the code it described.
- P3 4: fixed, a hold longer than the 2 s wait is kept until the call has returned, so the sampled flag can only be 0 for it.
- Windows' Python, `HeldFiles` and `FileWait`: Ran 10 tests in 17.743s, OK; Tier 0 import checks pass; `tools/site/build.py --check`: nothing has drifted.

## Round 6: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-30T05:25:05Z
- Candidate: 5ca4471bf054819eb80660a4169fa6f2eb3dd07a
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 20
- Digest: f139161ee72b2763

The retry change in `cb046c4..5ca4471` is correct. I found two P3 gaps in the tests. Neither changes the production verdict.

1. **P3 `tests/fixtures/file_wait.c:105`. The tests would miss a deadline reset between opening and reading.** **Path:** An archive reader first encounters a sharing refusal, then reaches a locked range after the file opens. **Evidence:** Traced `tests/fixtures/file_wait.c:94` and `:105`. The fixture exercises each kind of refusal in a separate call. Giving `take_all` a fresh wait at `src/file.c:89` would therefore leave every assertion green. A combined case that opens at 1,000 ms and unlocks at 2,500 ms should return `ASTRA_FAILED` at 2,000 ms. The candidate itself correctly passes the original wait into `take_all`.

2. **P3 `tests/fixtures/file_wait.c:89`. The missing-file test counts opens of the wrong path.** **Path:** `FileWait.test_what_is_no_hold_is_not_waited_for` reads `f.txt.missing`. **Evidence:** Traced `tests/fixtures/file_wait.c:44`, `:89`, and `:103`. The counter watches `f.txt`, so `tests/test_seed.py:129` sees zero opens regardless of how many times the SDK opens `f.txt.missing`. The `ASTRA_MISSING` and zero-sleep assertions are valid. Watching the missing path and expecting one open would also detect an immediate retry.

**Caller and contract checks.** All three calls to `passing` use operation-local state. `astra_read` retains the synchronous handle and accumulated prefix across a range refusal, and appends bytes only after a successful `ReadFile`. `astra_read_input` gives redirected input its own wait, preserves broken-pipe EOF, and leaves the borrowed handle open. `astra_write` timestamps a refused rename before the destination lookup, returns `ASTRA_EXISTS` without sleeping when it detects a collision, and checks the clock after sleeping before another attempt. The header and guide describe those behaviors accurately. Windows documents that an overlapping locked read fails and that synchronous file position advances by the bytes read. [ReadFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile) · [NtReadFile](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/nf-ntifs-ntreadfile)

**Earlier rounds.** A native short-hold case can still succeed on its first attempt if scheduling delays the caller. The controlled cases independently establish refusal followed by success, distinguish neighboring chunks, check the requested sleep duration, and detect a retry after expiry. The long-hold release thread now waits for the caller to sample its atomic flag, and the Python timer is joined before its descriptor closes. Withdrawing the staging redesign removed its deletion, name-length, fixed-pool, and data-race regressions. The original pathname-replacement and stale-stage defects remain open and are accurately recorded at `todo/findings.md:5`.

**Verification.** HEAD matched the requested commit. Both available fixture executables passed `tools/check_imports.py --tier 0`, and all nine import-check tests passed. Linux Python skipped the ten native cases. Windows Python failed to start with `UtilBindVsockAnyPort: socket failed 1`, and the full site check required writable temporary storage. The native timings, mutation results, and full site result remain writer-reported.

LENS adversarial: clean  
LENS integration: clean  
LENS source-defect: clean  
LENS consistency: clean  
LENS quality: findings  
LENS optimization: clean  
HIGHEST: P3  
OVERALL: approve

## Writer note: Round 6

- Approved. Both P3 findings fixed: `FileWait.test_one_wait_covers_the_open_and_the_read` (held until 1 s, then a range locked until 2.5 s: `ASTRA_FAILED` after 251 opens, 250 refused reads and 500 sleeps; a fresh wait for the read fails it, `(0, 251, 375, 625)`), and the missing-file case counts opens of the missing path (1 open, no retry).
- Windows' Python, `HeldFiles` and `FileWait`: Ran 11 tests in 17.743s, OK.
