## Round 1: astra (`gpt-6.2-astra` via `codex`)

- Writer: claude
- Run: 2026-11-30T06:04:48Z
- Candidate: b7f2db4cbe10346926c84750fe8e422ffa42ff61
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 14
- Digest: 16791c8ccfb6e213

The long-hold test now retries `astra_read` on the same file before replacing it. It fails if the retry returns an error or reads the wrong bytes. The retry runs in a fresh helper process. The 11 passing Windows tests are from the supplied run.

1. **P2 `tests/test_seed.py:222` | A timed-out reader survives teardown.** Path: If a regression leaves `held-file.exe` stuck, `communicate(timeout=60)` raises. The `finally` blocks release the lock and close its descriptor, but leave the child running. A reader that still has the file open can also prevent Windows from removing the temporary directory. Evidence: traced `tests/test_seed.py:216-231`. The previous `subprocess.run` at `tests/test_seed.py:156` killed and waited for the child on timeout. I also ran a minimal Python `Popen.communicate` timeout probe and observed `child alive after TimeoutExpired: True`. Put child cleanup in a `finally` immediately after `Popen` so timer-start failures and timeouts both kill and reap the reader.

2. **P2 `tests/test_seed.py:218` | The native short-hold case can pass without encountering the lock.** Path: On a busy Windows runner, process creation can return before the child reaches the locked range. If the child is delayed for 1.5 seconds, the timer unlocks the file and an ordinary first read satisfies both assertions. Evidence: traced `tests/test_seed.py:213-224` and `:232-234`. The new order does start the process before the timer, but the success case checks only the result and digest. `FileWait` independently proves retries under simulated refusals at `tests/test_seed.py:121-126`. To prove native recovery, start the unlock timer when the reader signals its first range-lock refusal.

LENS adversarial: findings  
LENS integration: findings  
LENS source-defect: clean  
LENS consistency: clean  
LENS quality: findings  
LENS optimization: clean  
HIGHEST: P2  
OVERALL: needs-attention

## Writer note: Round 1

- Finding 1 (a timed-out reader outlives the test): fixed, the reader is killed if still running and reaped in a `finally` right after it is started, before the lock is released and the descriptor closed.
- Finding 2 (the native short lock may never be met): answered, as in the first contribution's Rounds 3 to 5: a black-box test cannot see a refused `ReadFile` without a hook the SDK does not have; `FileWait` (`tests/fixtures/file_wait.c`) proves the refused reads and the read resuming where it stopped, and this native case proves a real lock of another process is waited out end to end.
- Windows' Python, `HeldFiles` and `FileWait`: Ran 11 tests in 17.975s, OK.
