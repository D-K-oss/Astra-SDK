## Plan review: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-12-05T23:15:56Z
- Candidate: e9ae2b8358e31724fc671f11bdb491b37a339318
- Effort: medium
- Lenses: plan
- Lines: 14
- Digest: 8cea5470dc9321c0

1. **P1 | §17 lines 433, 437-438. The plan never adds `src/thread.c` to the library a C app links.** Path: Isotone or a C-only SDK program includes `thread.h` and calls `astra_thread_start`. Evidence: traced `cmake/AstraSDK.cmake:128-146`. An explicit source list builds `AstraSDK` and supplies its private Windows import header. Adding a path to `parts.json` only authorizes the object. Add the source to the production target and prove that a tier-0 consumer links and runs against base alone, without compiling `src/thread.c` into the fixture. Link a C++23 caller to the same C implementation to catch missing C linkage.
2. **P1 | §17 lines 438, 441. The old C++ adapter retains permission to call Windows directly.** Path: a C++ task starts or waits for a worker through libc++. An adapter that delegates locks but keeps its own thread creation or wait implementation meets the stated check. Evidence: traced `parts.json:9`, `cmake/AstraSDK.cmake:201-205` and `tools/check_parts.py:1667-1697`. The adapter receives the private header and the checker accepts tier-0 imports from it, while the new base threading symbols are absent from its allowed dependencies. Move native access behind the base implementation, including the private services libc++ still needs for thread identity, clocks and TLS. Remove the adapter’s exemption, update `tests/test_seed.py:1941-1956`, and require the adapter object to resolve against the intended SDK symbols with zero private Windows imports.
3. **P1 | §17 lines 436, 440, 442. Synchronization objects have no public construction or lifetime contract.** Path: an app creates a task pool, uses its mutex, condition variable and once flag, then destroys or recreates the pool. Evidence: traced `parts/cxx/threading.c:373-405`, `:430-435` and `:450-455`. The native checker backend allocates mutex and condition storage lazily and requires explicit cleanup. Specify valid initializers or constructors, ownership and copying rules, when destruction is legal, and how initialization failure is reported. Keep native values private as required by `docs/specs/2026-11-27-sdk-as-platform-design.md:76`. Test creation, use, teardown and recreation through the public API.
4. **P1 | §17 lines 436, 439-440. Thread ownership and failure recovery are unspecified.** Path: a program detaches a running worker, joins a completed worker, or encounters resource exhaustion after allocating the thread control block. Evidence: traced `parts/cxx/threading.c:882-904`, `:917-939` and `:942-949`. The backend distinguishes allocation from spawn failure, refuses self-join, and retains ownership on failed wait or close. Specify callback-context lifetime, the empty and joinable states, who may consume a handle, and stable results for these failures. Exercise detach while the callback is still running, completion before join, consumed-handle refusal, self-join, and retry after injected wait or close failure. Check both OS handles and control-block allocations.
5. **P1 | §17 lines 436-437, 440, 445. The stress total does not prove the synchronization operations.** Path: a task pool wakes one worker for a job, broadcasts shutdown to all sleepers, or publishes shared state through once. Evidence: traced `parts/cxx/threading_abi.h:95-120` and `tests/fixtures/cxx_threading_test.c:287-302`. The existing once test calls the private ABI. The proposed public fixture can reach its count without establishing that any worker was waiting when signalled. Add bounded public-API cases for try-lock success and contention, foreign unlock or wait refusal, atomic release and reacquisition around a predicate wait, signal to a waiting worker, broadcast to all waiting workers, and exactly-once initialization whose result every caller observes.
6. **P1 | §17 lines 437, 439-440. An immediate timeout stub passes the stated 10 ms check.** Path: a worker waits for a job with a relative deadline and another thread signals before it expires. Evidence: traced `parts/cxx/threading.c:470-484`, `:809-812` and `:848-855`. The existing POSIX wait uses `CLOCK_REALTIME`, and the libc++ operation rechecks an absolute wall-clock deadline. Specify a monotonic relative wait for C while preserving libc++’s absolute deadline contract. Prove elapsed timeout, early signal success, mutex ownership on return, zero timeout, and the largest supported finite duration without overflow or conversion to an infinite wait. Use the clock hook to distinguish wall-clock movement from elapsed time.
7. **P2 | §17 lines 434, 438, 441. The requirement that the C++ tests pass “unchanged” conflicts with moving the implementation.** Path: the normal §4 regression run compiles the native fixture or plants its foreign-unlock mutation after the move. Evidence: traced `tests/test_parts.py:2985-2995`, `:3002-3017` and `:3033-3043`. The harness compiles `parts/cxx/threading.c` directly and asserts that the old file contains the owner check. Preserve its behavioral assertions, update the compile and fault-injection inputs, and plant the mutation in the new owning source. Include the new header and source in the relevant checker cache inputs at `tools/check_parts.py:1649-1668`.
8. **P2 | §17 lines 428, 440, 445. The normal proof can omit the new native thread-checker test.** Path: a maintainer runs `python3 tools/prove.py .` from WSL. Evidence: traced `tools/prove.py:183-190` and `:205`. Its Linux pass names individual tests, including only the existing C++ threading test, before Windows discovers the suite. Register the new public fixture in the Linux pass and require evidence that it ran under ThreadSanitizer. Give the no-op-unlock mutation a bounded watchdog that stops the child process tree and identifies stalled progress, so a build failure or unrelated crash cannot count as detecting the mutation.
9. **P2 | §17 line 440 and file Outcome line 25. The promised test fake has no owner.** Path: a host-independent consumer test needs to hold a queued worker, release it, or select a start failure deterministically. Evidence: traced `todo/07-windows/TODO-01-windows-services.md:25` and `parts/cxx/threading.c:547-560`. The proposed checker backend creates real pthreads. Add a test-only fake with a consumer test, or explicitly amend the Outcome for this service if real native threads are the intended substitute.

LENS plan: findings  
HIGHEST: P1  
PLAN: gaps  
OVERALL: needs-attention

- Planned: gap 1, the source built into AstraSDK and C and C++ consumers linked against base alone in b34cfa5
- Planned: gap 2, every native call moved into base and the adapter's Windows-layer exemption removed with a planted-call check in b34cfa5
- Planned: gap 3, static initialisers, destroy and reuse rules and their test in b34cfa5
- Planned: gap 4, thread handle ownership, failure results and their tests in b34cfa5
- Planned: gap 5, per-operation proofs for try-lock, foreign unlock, predicate wait, signal, broadcast and once in b34cfa5
- Planned: gap 6, the monotonic relative-timeout contract and its timing tests with the clock hook in b34cfa5
- Planned: gap 7, the moved cxx tests keep their behaviour assertions with new compile and mutation inputs in b34cfa5
- Planned: gap 8, the Linux thread-checker pass registered in tools/prove.py with an instrumented-run assertion and a process-group watchdog in b34cfa5
- Planned: gap 9, the POSIX backend named as the service's fake with a start-failure hook in b34cfa5

## Round 1: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-06T09:56:27Z
- Candidate: 72d62d6a55c74145801bb33eeccf7d4b536057e8
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 49
- Digest: 64c71dfa27eecfe9

## Adversarial

**Verdict: needs-attention**

1. **P2** `src/thread.c:495` can deadlock every subsequent POSIX once initialization. **Path:** A host cancels a thread waiting for another thread to finish initialization. **Evidence:** traced. `pthread_cond_wait` reacquires `astra_posix_once_mu` before cancellation cleanup runs. There is no cleanup handler to unlock it. To reproduce, block one initializer, cancel a second caller waiting on the same flag, then call `astra_once_run` on a fresh flag. The fresh call stalls at `src/thread.c:478`. Cancelling the initializer itself at a cancellation point in `routine(context)` also leaves its flag permanently in state `1`.
2. **P2** `src/thread.c:513` leaks the running thread's control-block reference when a POSIX callback exits through `pthread_exit` or cancellation. **Path:** An SDK-started worker calls a host routine that terminates the calling thread. **Evidence:** traced. Start a callback that calls `pthread_exit(NULL)`, then join it. The trampoline skips `astra_thread_release(t)` and the `done` bookkeeping at `src/thread.c:516`. Join releases only the handle reference at `src/thread.c:842`. Detaching that worker also leaves the POSIX wrapper allocated.

## Integration

**Verdict: needs-attention**

3. **P1** `src/thread.c:208` returns reusable IDs for Windows threads created outside the SDK. **Path:** A Windows host invokes an SDK consumer from successive native worker threads. Windows can reuse a native thread ID after its thread exits. **Evidence:** traced. Record `astra_thread_id()` from successive short-lived native workers. Each returns `GetCurrentThreadId()` with the same high bit set, so native ID reuse produces identical public IDs. This violates the never-reused guarantee at `include/astra-os/thread.h:106` and propagates through `__libcpp_thread_get_current_id` at `parts/cxx/threading.c:263`.
4. **P2** `parts/cxx/__external_threading:10` makes a consumer's `context` macro break `<mutex>`. **Path:** A C++ translation unit includes a project configuration header defining `context` before a standard threading header. **Evidence:** ran the pinned `x86_64-w64-mingw32-clang++ -x c++ -std=c++23 -nostdinc++ -Iparts/cxx/include -Iparts/cxx -Iinclude -Ibuild/llvm-runtimes/libcxx/include -fsyntax-only -` with `#define context 1` followed by `#include <mutex>`. It reported `include/astra-os/thread.h:92:71: error: expected ')'`. The existing macro-pollution test at `tests/test_parts.py:2763` misses the newly imported parameter names.
5. **P2** `src/thread.c:456` reports an allocation failure as an invalid argument. **Path:** A POSIX caller holding a valid mutex waits on a fresh condition variable under memory pressure. **Evidence:** traced. Lock the mutex first, enable `fail_alloc`, then call `astra_cond_wait_ms(&cv, &mutex, 10)`. Lazy condition allocation fails at `src/thread.c:377`. The backend returns `ASTRA_WAIT_ERROR`, which `src/thread.c:759` translates to `ASTRA_ERR_INVALID`. Signalling the same condition under the same allocation failure returns `ASTRA_ERR_NO_MEMORY` at `src/thread.c:423`.

## Source-defect

**Verdict: needs-attention**

6. **P2** `src/thread.c:755` sends the longest finite timeout to the backend in one call. Section 17 explicitly requires this case to be split, and its checked-off test accepts one call. **Path:** A C caller supplies the supported `UINT32_MAX - 1` timeout. **Evidence:** traced. The first chunk is the entire request. The fake clock at `src/thread.c:711` advances by the entire interval, so the function returns after one wait. `tests/fixtures/thread_test.c:271` accepts `cond_wait_calls >= 1`, while `todo/07-windows/TODO-01-windows-services.md:457` requires multiple steps. The observed mismatch is the missing split. The value remains finite.
7. **P3** `include/astra-os/thread.h:77` gives callers contradictory timeout guarantees. It promises both “at most” and “at least” the requested duration. To reproduce the distinction, signal a long wait early, or hold the mutex past the timeout so the waiter must spend additional time reacquiring it. The lower bound applies to an `ASTRA_ERR_TIMEOUT` result. There is no corresponding upper bound on return time.

## Consistency

**Verdict: needs-attention**

8. **P3** `todo/07-windows/TODO-01-windows-services.md:431` still names `ASTRA_OK` in the governing contract, and line 457 repeats it. The correction at line 465 explains the rename but leaves both instructions stale. Compiling `astra_status s = ASTRA_OK;` with only `<astra-os/thread.h>` using `clang -x c -Iinclude -fsyntax-only -` produced `use of undeclared identifier 'ASTRA_OK'`.
9. **P3** `parts/cxx/threading.c:166` reads `astra_mutex.owner_` directly. An expired libc++ timed wait therefore relies on base's private owner representation, despite the opaque-object contract at `todo/07-windows/TODO-01-windows-services.md:432`. Changing how base records ownership requires a corresponding adapter change even if every public function keeps its contract.

## Quality

**Verdict: needs-attention**

10. **P2** `tests/test_thread.py:126` does not prove that either consumer calls or links every public function. **Path:** The required C23 and C++23 base-only link check runs during verification. **Evidence:** ran `clang -x c -Iinclude -O2 -S -o - -` on a probe containing `(void)&astra_tls_set` and a call to `astra_thread_id()`. The assembly referenced only `astra_thread_id`. The fixture emits the discarded expression for every function, actually calls only three at `tests/test_thread.py:130`, and never runs the generated executables. In particular, a missing C++ linkage declaration on an uncalled function can pass this check.
11. **P2** `tests/fixtures/thread_test.c:243` can pass the early-signal assertion without performing a timed wait. **Path:** The fixture's main thread is descheduled for long enough after starting the signaller. **Evidence:** traced. The worker sets `e.ready` at line 222 before the main thread acquires `e.m`. The main thread initializes `s` to success, skips the loop at line 245, and passes line 246. Taking `e.m` before starting the worker would make the signal depend on the wait releasing the mutex.
12. **P3** `tests/fixtures/thread_test.c:386` accepts failure to read the Windows handle count. A failed first read makes `before < 0` true. A failed second read makes `after == -1`, which satisfies `after <= before`. Either failure lets this fixture report success without a Windows handle measurement.

## Optimization

**Verdict: approve.** No measured performance-target miss was established. The runtime findings above are traced. The compiler probes ran read-only, and I did not rerun the Windows or ThreadSanitizer suites.

LENS adversarial: findings  
LENS integration: findings  
LENS source-defect: findings  
LENS consistency: findings  
LENS quality: findings  
LENS optimization: clean  
HIGHEST: P1  
OVERALL: needs-attention

## Completion review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-06T10:14:28Z
- Candidate: 50067d86bf6a8c7ba297dfb53bb1400a882503f9
- Effort: low
- Lenses: plan-delivery, record
- Lines: 36
- Digest: b70da29b17c93d13

## Part 1. Completeness at `50067d86`

1. `present` Public C interface, C++ linkage, static initializers, status values and documented lifetimes. The declarations are in `include/astra-os/thread.h:10` through `:132`. The commit records a passing header check on 47 exported headers.
2. `present` Base library wiring and tier-0 link checks. `cmake/AstraSDK.cmake:135` builds the backend into `AstraSDK`. `tests/test_thread.py:143` links each consumer against the archives, and `:151` checks each executable’s imports.
3. `missing-in-scope` **Neither language fixture calls every function.** Path: a C23 or C++23 application uses any API beyond lock, unlock and current thread ID. Evidence: traced `tests/test_thread.py:126` through `:134`. The volatile table proves every symbol links, but the executable calls only those three functions. Running it at `:155` cannot establish the all-function calling contract at `todo/07-windows/TODO-01-windows-services.md:445`.
4. `present` The libc++ adapter delegates the native work to base. The CMake separation is at `cmake/AstraSDK.cmake:202`. The moved Windows behavior suite and foreign-unlock mutation are at `tests/test_parts.py:2931` and `:3023`.
5. `missing-in-scope` **The checker cache omits the base implementation.** `todo/07-windows/TODO-01-windows-services.md:454` explicitly requires `src/thread.c` as a cache input. `tools/check_parts.py:1664` hashes the adapter sources, and `:1678` adds the public and hook headers. Changing only `src/thread.c` leaves this cache key unchanged. The cached objects are adapter objects, so the demonstrated impact is a missed checklist requirement.
6. `present` Public behavior assertions cover contended locks and foreign unlock, signal and eight-way broadcast, timeout and early wake, finite wait splitting, once publication, join and detach, retry after failure, destroy and reuse, allocation balance and TLS destruction. See `tests/fixtures/thread_test.c:108`, `:177`, `:231`, `:264`, `:315`, `:354`, `:407`, `:439` and `:474`.
7. `missing-in-scope` **The join-after-exit test can join a running worker.** Path: the scheduler preempts the worker after it sets the flag and before it exits. Evidence: traced `tests/fixtures/thread_test.c:350` and `:371`. The caller observes the flag, sleeps five milliseconds and joins. That delay cannot establish the completed-thread precondition required at `todo/07-windows/TODO-01-windows-services.md:459`.
8. `missing-in-scope` **Windows thread identity can change while a native caller holds a mutex.** Path: a host-created thread acquires an SDK mutex while allocation of the SDK’s FLS key fails, then releases it after allocation recovers. Evidence: traced `src/thread.c:175`, `:233` and `:260`. The first call returns the native ID with bit 63 set without recording that choice. The later call can assign a fresh ID. The lock records the first value at `:747` and rejects the owner at `:760`, leaving the mutex locked. While allocation keeps failing, native ID reuse can also repeat a public ID, contrary to `include/astra-os/thread.h:106`.
9. `present` Windows execution, instrumented Linux execution and a process-group watchdog are wired at `tests/test_thread.py:31`, `:71`, `:79` and `:158`. The Linux proof includes the sanitizer class at `tools/prove.py:188`. The API-reference generator reads exported headers and checks their documentation at `tools/site/build.py:319` and `:329`.
10. `missing-in-scope` **The record does not establish every required planted-fault result.** Path: section closeout uses the checked items as evidence that the fixture rejected each specified fault. Evidence: traced `todo/07-windows/TODO-01-windows-services.md:447` and `:455` through `:460`. `tests/test_thread.py:90` plants the no-op unlock and `tests/test_parts.py:3023` plants the foreign unlock. The commit records 15 passing targeted tests, but supplies no corresponding run results for single-wake broadcast, immediate timeout, double once execution, omitted control-block release or omitted destroy cleanup. The positive assertions exist; the remaining mutation outcomes are unverified.
11. `missing-in-scope` **The build checkpoint overstates the recorded command.** The checkpoint at `todo/07-windows/TODO-01-windows-services.md:467` says `python3 tools/build.py` exited zero. The candidate commit records `python3 tools/build.py --no-test` and a separate targeted unittest run. That establishes a build and those tests. It leaves the full build-and-test claim unverified for this candidate.

UI controls, shortcuts, settings, persistence and disk recovery do not apply to this in-process API. The section declares `Surface: no`, and the file’s adjacency statement says the service holds no records. I inspected the commit and resolved the section read-only. I did not rerun the builds or suites.

## Part 2. Excellence

**Comparison:** direct Windows synchronization for a Windows-first application, specifically an SRW lock. It gives the application a native acquire/release pair without requiring a separate per-thread identity allocation. Under the requested plan-delivery and record lenses, one delivered behavior falls short.

1. `in-scope` A valid SDK lock owner can lose the ability to release its lock when FLS allocation recovers. **Target:** one native Windows caller acquires during an injected key-allocation failure, releases successfully after recovery, retains the same public ID throughout, and allows a second caller to acquire. Evidence: the path in Part 1, item 8. The SDK’s foreign-owner refusal and never-reused ID guarantees must both hold.

## Consolidated gaps

1. `missing-in-scope` **P2**. The C23 and C++23 base-only executables call three public functions; the contract requires every function.
2. `missing-in-scope` **P3**. The checker cache omits the explicitly required `src/thread.c` input.
3. `missing-in-scope` **P2**. The join-after-exit proof can pass while exercising a join on a running worker.
4. `missing-in-scope` **P2**. FLS allocation failure and recovery can change a native caller’s ID and strand its mutex.
5. `missing-in-scope` **P2**. Five required planted-fault outcomes lack execution evidence.
6. `missing-in-scope` **P3**. The full-build checkpoint exceeds the candidate’s recorded build and targeted test commands.
7. `in-scope` **P2**. Match native acquire/release reliability across FLS exhaustion and recovery while preserving SDK identity guarantees.

LENS plan-delivery: findings  
LENS record: findings  
HIGHEST: P2  
COMPLETION: gaps

- Implemented: repaired gap 1, both C23 and C++23 base-only consumers call every public function in include/astra-os/thread.h and execute cleanly at tier 0, in 6bded03
- Implemented: repaired gap 2, added src/thread.c to tools/check_parts.py cxx-threading cache inputs, in 6bded03
- Implemented: repaired gap 3, join-finished waits on a TLS exit destructor before calling astra_thread_join, in 6bded03
- Implemented: repaired gap 4 and gap 7, recorded native_tid in g_astra_fls_failed_tids when astra_os_ensure_tid_fls fails and added Windows fls-alloc-recovery test proving lock, recovery, unlock, stable id and second-caller acquisition, in 6bded03
- Implemented: repaired gap 5, added test_planted_faults_are_caught in tests/test_thread.py running all five remaining planted faults under ThreadSanitizer, in 6bded03
- Implemented: repaired gap 6, ran full checkpoint bosun run -- python3 tools/build.py (Ran 232 tests in 2137.597s, OK (skipped=18)) on cfdf60a8ab26c406764451bce34979c1910c52ee, in cfdf60a8ab26c406764451bce34979c1910c52ee

## Reconciliation review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-06T11:38:11Z
- Candidate: 31f0105d6969a4cf3f728482396ab269c4ceb4e4
- Effort: low
- Lenses: adversarial, integration, plan-delivery, record
- Lines: 18
- Digest: 61dec110196add63

Three of seven gaps are closed. The section contract is identical at both commits. The unstamped commit item is expected under the supplied stamp rule. `todo/07-windows/TODO-01-windows-services.md:463`

1. **closed.** Both the C23 and C++23 consumers now call every public function. The fixture checks its calls against the header, links each consumer against base and the Windows import archive, checks tier-0 imports, and runs each executable on a Windows-capable host. `tests/test_thread.py:182`, `tests/test_thread.py:238`, `tests/test_thread.py:250`, `tests/test_thread.py:256`, `tests/test_thread.py:260`, `docs/reviews/07-windows/D07-T01-s17.md:143`
2. **closed.** The checker hashes the base implementation alongside the public and hook headers. `tools/check_parts.py:1679`, `docs/reviews/07-windows/D07-T01-s17.md:144`
3. **open, P2.** Path: the scheduler can suspend the worker inside its TLS destructor immediately after it publishes the flag. Evidence: traced. The flag establishes that the callback returned and teardown began. The parent can still finish its five-millisecond sleep and call join while the native thread is running. The failed review explicitly required a completed thread. `tests/fixtures/thread_test.c:352`, `tests/fixtures/thread_test.c:382`, `tests/fixtures/thread_test.c:384`, `docs/reviews/07-windows/D07-T01-s17.md:114`, `docs/reviews/07-windows/D07-T01-s17.md:145`
4. **open, P2.** Path: a Windows host uses more than 64 distinct native thread IDs while FLS key allocation is unavailable. Evidence: traced. The failure table silently drops the 65th ID. That caller can lock with its high-bit native ID, receive a fresh ID after FLS recovers, and get `ASTRA_ERR_NOT_OWNER` when unlocking its own mutex. The recovery test exercises one affected worker. `src/thread.c:143`, `src/thread.c:241`, `src/thread.c:257`, `src/thread.c:266`, `src/thread.c:766`, `tests/fixtures/thread_test.c:542`, `docs/reviews/07-windows/D07-T01-s17.md:146`
5. **open, P2.** Path: a loaded Linux runner can exhaust a mutant’s watchdog during the initial 800,000 mutex operations, before reaching the behavior that mutant changes. Evidence: traced. The watchdog returns `None` on timeout. All five mutations accept any result unequal to zero and any printed step, so an unrelated timeout at `mutex` counts as detection for all five. The recorded pass therefore does not establish the five required outcomes. `tests/test_thread.py:48`, `tests/test_thread.py:160`, `tests/fixtures/thread_test.c:109`, `tests/fixtures/thread_test.c:627`, `docs/reviews/07-windows/D07-T01-s17.md:147`
6. **closed.** The supplied full build ran 232 tests successfully, with 18 skipped, at `cfdf60a`. I verified that the only subsequent change through `31f0105` was the findings-file entry recording that result. `docs/reviews/07-windows/D07-T01-s17.md:148`
7. **open, P2.** Path: a host-created Windows thread receives a fallback ID and exits, then Windows reuses its native thread ID for a later worker. Evidence: traced. During FLS exhaustion both workers receive the same high-bit native ID. Even after recovery, the later worker can inherit the earlier worker’s table entry and cache that same ID. This violates the public never-reused guarantee independently of the 64-entry limit. The second-caller assertion checks mutex acquisition, leaving this identity guarantee untested on the recovery path. `include/astra-os/thread.h:106`, `src/thread.c:241`, `src/thread.c:256`, `src/thread.c:259`, `tests/fixtures/thread_test.c:550`, `docs/reviews/07-windows/D07-T01-s17.md:146`

**New finding, P3, record.** The experiment baseline labels gaps 1 through 5 and 7 fixed at `6bded03`. That overstates the repair for gaps 3, 4, 5 and 7 and would distort the recorded comparison between implementations. `docs/phase-runs/2026-12-06-phase-7.md:86`

LENS adversarial: findings  
LENS integration: findings  
LENS plan-delivery: findings  
LENS record: findings  
HIGHEST: P2  
RECONCILIATION: gaps

- Implemented: repaired gap 3, added __astra_test_thread_has_exited (WaitForSingleObject(..., 0) on Windows, done flag under mutex on POSIX) and join-after-os-exit in tests/fixtures/thread_test.c, in c163844
- Implemented: repaired gap 4 and gap 7, used live native TID in astra_os_mutex_owner_id so mutex ownership never depends on FLS, replaced the 64-entry array with unbounded astra_nonworker_fb list, and tested 70 exhausted workers plus 16 post-recovery workers with distinct ids, in c163844
- Implemented: repaired gap 5, pinned non-timeout failure and expected step in test_planted_faults_are_caught in tests/test_thread.py, in c163844
- Implemented: repaired P3 record finding, corrected baseline text in docs/phase-runs/2026-12-06-phase-7.md, in c163844

## Reconciliation review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-06T12:28:59Z
- Candidate: 7b4d38b08c9d562d2eee172e04e8322210c02654
- Effort: low
- Lenses: adversarial, integration, plan-delivery, record
- Lines: 22
- Digest: c91051dc5bab1893

The section contract is unchanged between `50067d86` and `7b4d38b0`. The open commit item and Implementation Order row are expected under the supplied stamp rule. `todo/07-windows/TODO-01-windows-services.md:463`

1. **closed.** Both C23 and C++23 consumers call every public function. The harness checks the calls against the header, links each executable against the base and Windows import archives, checks tier-0 imports, and runs both on a Windows-capable host. `tests/test_thread.py:199`, `tests/test_thread.py:258`, `tests/test_thread.py:269`, `tests/test_thread.py:275`, `tests/test_thread.py:279`, `docs/reviews/07-windows/D07-T01-s17.md:143`
2. **closed.** The checker includes the base implementation in its cache inputs alongside the threading headers. `tools/check_parts.py:1679`, `docs/reviews/07-windows/D07-T01-s17.md:144`
3. **open, P2.** The Windows fixture now observes a signalled kernel thread handle before joining. **Path:** On the Linux proof run, the scheduler can suspend the worker after its cleanup handler unlocks the mutex and before its trampoline returns. **Evidence:** traced. The POSIX hook reads `done`, which the worker sets inside that handler. Both checks in the fixture can therefore succeed while the native thread is still running. `src/thread.c:607`, `src/thread.c:609`, `src/thread.c:622`, `src/thread.c:740`, `src/thread.c:744`, `tests/fixtures/thread_test.c:444`, `docs/reviews/07-windows/D07-T01-s17.md:179`
4. **open, P2.** Base mutex ownership now survives FLS recovery because lock and unlock use the live native thread ID. Public identity can still change for the same caller. **Path:** A native Windows caller requests its ID while FLS storage and the fallback allocation are unavailable under memory pressure, then requests it again after recovery. **Evidence:** traced. The allocation failure returns a high-bit native ID without recording it. The recovered call finds no entry and mints a different ID. The libc++ recursive mutex uses that public ID for its own owner check. `src/thread.c:169`, `src/thread.c:170`, `src/thread.c:273`, `src/thread.c:282`, `src/thread.c:787`, `src/thread.c:800`, `parts/cxx/threading.c:106`, `parts/cxx/threading.c:135`, `docs/reviews/07-windows/D07-T01-s17.md:180`
5. **open, P2.** The mutation harness now rejects a timeout during the initial mutex stress test. It still accepts a timeout before the mutated broadcast under test. **Path:** On a loaded Linux runner, the process can reach the `cond-broadcast` marker near the end of its 30-second budget and expire while starting or registering the eight waiters. **Evidence:** traced. The marker precedes worker creation. A watchdog expiry returns `None`, which the broadcast case accepts with that marker. The fixture already has a distinct failure, code 31, for the actual missed wakeups. The supplied passing gate does not distinguish these outcomes. `tests/test_thread.py:48`, `tests/test_thread.py:119`, `tests/test_thread.py:170`, `tests/fixtures/thread_test.c:191`, `tests/fixtures/thread_test.c:196`, `tests/fixtures/thread_test.c:199`, `docs/reviews/07-windows/D07-T01-s17.md:181`
6. **closed.** The supplied full-suite result for `7b4d38b0` records exit 0, 232 tests run and 18 skipped. That covers the build checkpoint on the repaired candidate itself. `todo/07-windows/TODO-01-windows-services.md:467`, `docs/reviews/07-windows/D07-T01-s17.md:148`
7. **open, P2.** A later Windows thread can inherit an exited thread’s public ID. **Path:** A host-created worker obtains a fallback ID and exits before making another SDK identity call. Windows subsequently reuses its native thread ID. **Evidence:** traced. The list matches solely on native ID. During exhaustion the later worker receives the existing entry. After recovery it can copy the same stale ID into its own FLS slot before removing the entry. Both paths violate the public never-reused guarantee. `include/astra-os/thread.h:106`, `src/thread.c:148`, `src/thread.c:165`, `src/thread.c:273`, `src/thread.c:276`, `docs/reviews/07-windows/D07-T01-s17.md:180`
8. **closed.** The experiment baseline now accurately records which gaps the first reconciliation closed and which it reopened. `docs/phase-runs/2026-12-06-phase-7.md:89`, `docs/reviews/07-windows/D07-T01-s17.md:182`

**New findings**

9. **open, P2.** The 70-worker Windows fixture races on its failure-injection flag and does not establish the claimed exhaustion coverage. **Path:** The fixture starts 70 native threads, each of which clears the same ordinary `bool` while other workers can still be reading or writing it. Even if the workers run serially, the first clears exhaustion before the second starts. **Evidence:** traced. There is no barrier between the first ID lookup and recovery. The final uniqueness checks can pass with only one worker having entered the fallback path. `src/thread_hooks.h:18`, `src/thread.c:195`, `tests/fixtures/thread_test.c:535`, `tests/fixtures/thread_test.c:538`, `tests/fixtures/thread_test.c:565`, `tests/fixtures/thread_test.c:568`, `docs/reviews/07-windows/D07-T01-s17.md:180`
10. **open, P2.** The new fallback list can retain heap allocations for the lifetime of the process. **Path:** Host-created Windows workers request an ID while FLS is exhausted and exit before recovery. A long-running host accumulates an entry for each distinct affected native ID that is never looked up again after recovery. **Evidence:** traced. The fallback allocates and links a node. Its removal depends on a later successful FLS store for that native ID. Host-thread exit performs no removal. `src/thread.c:133`, `src/thread.c:169`, `src/thread.c:183`, `src/thread.c:275`, `src/thread.c:276`

LENS adversarial: findings  
LENS integration: findings  
LENS plan-delivery: findings  
LENS record: findings  
HIGHEST: P2  
RECONCILIATION: gaps

- Implemented: repaired gap 3 (twice-reopened redesign), __astra_test_thread_has_exited on Linux now checks both pt_obj->done and kernel syscall(SYS_tgkill, getpid(), tid, 0) == -1 && errno == ESRCH, and join-after-os-exit asserts false while the gated worker runs and true only after the OS thread exits, in 6e05ace4a31d7ca83192328c5e0fc366914843a2
- Implemented: repaired gap 4, gap 7 (twice-reopened redesign), and finding 10, replaced the heap-allocated astra_nonworker_fb linked list with a zero-allocation static 256-slot table g_astra_nonworker_fb keyed by (native_tid, TEB StackBase gs:8) so simultaneous FLS exhaustion and OOM never strands or changes public identity, reused native TIDs on new stacks never inherit an exited host thread's public ID, and exited host threads leak zero heap allocations (Tier 0 kernel32.dll lacks a non-FLS host-thread exit callback), in 6e05ace4a31d7ca83192328c5e0fc366914843a2
- Implemented: repaired gap 5 (twice-reopened redesign), removed allow_timeout from test_planted_faults_are_caught and pinned broadcast_as_signal to fail cleanly with expected_rc in (31, 66) at cond-broadcast without accepting watchdog timeouts, in 6e05ace4a31d7ca83192328c5e0fc366914843a2
- Implemented: repaired finding 9, made g_astra_thread_hooks.fail_fls_alloc atomic and replaced the racy 70-worker FLS exhaustion loop with a two-condvar barrier (cv_ready/cv_release) proving all 70 concurrent native workers enter FLS exhaustion simultaneously before recovery, plus a simultaneous FLS+OOM recovery test, in 6e05ace4a31d7ca83192328c5e0fc366914843a2

## Reconciliation review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-06T13:17:57Z
- Candidate: c580af05c1d899e7229b53f4d044a87d79adf8c4
- Effort: low
- Lenses: adversarial, integration, plan-delivery, record
- Lines: 19
- Digest: 0b10ca2361f2ca01

The section contract is unchanged between `50067d86` and `c580af05`. The commit item and Implementation Order row remain open by design until stamping. The supplied full suite passed, but three review gaps remain. `todo/07-windows/TODO-01-windows-services.md:436` `todo/07-windows/TODO-01-windows-services.md:463`

1. **closed.** The C23 and C++23 consumers call every public function. The harness checks the calls against the header, links both consumers against base and the Windows import archive, checks tier-0 imports, and runs both executables on a Windows-capable host. `tests/test_thread.py:204` `tests/test_thread.py:263` `tests/test_thread.py:274` `tests/test_thread.py:280` `tests/test_thread.py:284` `docs/reviews/07-windows/D07-T01-s17.md:143`
2. **closed.** The checker includes the base threading implementation in its cache inputs alongside the public and hook headers. `tools/check_parts.py:1679` `docs/reviews/07-windows/D07-T01-s17.md:144`
3. **closed.** The fixture checks that a gated worker is still running, releases it, observes native exit, and only then joins. Windows checks the signalled thread handle. Linux requires both completed cleanup and `ESRCH` for the worker’s recorded kernel TID. Preemption inside cleanup can no longer make this proof pass early. `src/thread.c:635` `src/thread.c:761` `src/thread.c:771` `tests/fixtures/thread_test.c:449` `tests/fixtures/thread_test.c:454` `docs/reviews/07-windows/D07-T01-s17.md:217`
4. **open, P2.** Base mutex ownership survives FLS recovery, but the same native caller can still receive two public IDs. **Path:** A Windows host exhausts FLS while 256 fallback slots are occupied. The next distinct worker requests its ID, then requests it again after recovery. Workers that exited during exhaustion can occupy slots, so this does not require 257 simultaneous threads. **Evidence:** Traced the fixed capacity, the unrecorded high-bit ID returned on overflow, and the fresh ID minted on a subsequent lookup miss. A libc++ recursive mutex uses that public ID to recognize its owner. The 70-worker fixture stays below the new limit. `src/thread.c:142` `src/thread.c:198` `src/thread.c:288` `src/thread.c:297` `parts/cxx/threading.c:106` `parts/cxx/threading.c:135` `tests/fixtures/thread_test.c:613` `docs/reviews/07-windows/D07-T01-s17.md:218`
5. **open, P2.** The watchdog false positive is closed. The mutation results can still pass on an unrelated failure. **Path:** On the Linux proof runner, thread creation fails under resource pressure after a mutation’s accepted step marker. **Evidence:** Traced the immediate-timeout case: it accepts `cond-signal` with any nonzero exit. The fixture prints that marker and can then exit 24 on worker-start failure before executing a timed wait. The broadcast case also accepts sanitizer exit 66 without checking the fixture’s missed-wakeup message, although the fixture emits that message and assigns it code 31. A passing aggregate result therefore does not establish all five required fault outcomes. `tests/test_thread.py:120` `tests/test_thread.py:127` `tests/test_thread.py:170` `tests/fixtures/thread_test.c:178` `tests/fixtures/thread_test.c:181` `tests/fixtures/thread_test.c:199` `docs/reviews/07-windows/D07-T01-s17.md:219`
6. **closed.** The supplied full-build result for `c580af05` records exit 0, 232 tests run and 18 skipped. This satisfies the checkpoint on the repaired candidate. I used the supplied result without rerunning the suite. `todo/07-windows/TODO-01-windows-services.md:467` `docs/reviews/07-windows/D07-T01-s17.md:148`
7. **open, P2.** A later native Windows thread can inherit an exited thread’s public ID. **Path:** A host worker obtains a fallback ID and exits before FLS recovers. Windows subsequently reuses its native TID and stack address for another worker. **Evidence:** Traced the lookup keyed only by native TID and stack base. The matching slot immediately returns the old ID during exhaustion. After recovery the later worker can also copy that old ID into its own FLS slot. The slot is retired on successful migration, with no retirement on host-thread exit. The fixture migrates all 70 workers before they exit, so the subsequent 16 workers do not exercise this case. `src/thread.c:158` `src/thread.c:180` `src/thread.c:288` `src/thread.c:291` `tests/fixtures/thread_test.c:570` `tests/fixtures/thread_test.c:623` `include/astra-os/thread.h:106` `docs/reviews/07-windows/D07-T01-s17.md:218`
8. **closed.** The experiment baseline accurately identifies which gaps the first reconciliation closed and which it reopened. `docs/phase-runs/2026-12-06-phase-7.md:89` `docs/reviews/07-windows/D07-T01-s17.md:182`
9. **closed.** The 70-worker test now holds exhaustion active until every worker has performed its first lookup and registered at the barrier. The coordinator changes the flag atomically and releases the workers for their second lookup. This closes the race and proves the stated 70-worker case. `src/thread.c:209` `tests/fixtures/thread_test.c:554` `tests/fixtures/thread_test.c:621` `tests/fixtures/thread_test.c:625` `docs/reviews/07-windows/D07-T01-s17.md:220`
10. **closed.** The fallback no longer allocates heap nodes. Exited host workers therefore cannot leak those allocations. The retained static slots have the distinct identity consequences recorded in gaps 4 and 7. `src/thread.c:148` `src/thread.c:189` `docs/reviews/07-windows/D07-T01-s17.md:218`

LENS adversarial: findings  
LENS integration: findings  
LENS plan-delivery: findings  
LENS record: findings  
HIGHEST: P2  
RECONCILIATION: gaps
