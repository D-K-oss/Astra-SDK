## Round 1: none

- Writer: claude
- Run: 2026-12-12T19:00:26Z
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Skipped: astra (incomplete: no final round verdict line)
- Lines: 42
- Digest: 66d1a46601700b8a

## Findings

1. **P2 | `.agents/skills/process-phase/SKILL.md:54`, `.claude/skills/process-phase/SKILL.md:52`, `.codex/skills/process-phase/SKILL.md:52`**  
   All three skills still send claims and withdrawals to `astra-os/`.  
   **Path:** Antigravity claims an SDK row during an unattended run. Brand receives the announcement, while the SDK runner's inbox misses it.  
   **Evidence:** Traced the copied `helio tell astra-os/` commands against `helio.conf:1-3` and `docs/codex-runner-prompt.md:11`. Change every destination to `astra-os/`.

2. **P2 | `docs/codex-runner-prompt.md:12`**  
   Claim arbitration matches unrelated repositories' rows. The three phase skills share this defect.  
   **Path:** Brand claims `D02 T01 §4` while SDK needs its own `D02 T01 §4`. The SDK runner treats Brand's earlier claim as ownership of its JPEG decoder section and withdraws.  
   **Evidence:** Ran `helio help`, which identifies `log` as project-wide. Both repositories declare project `astra`. `todo/implementation-plan.md:175` and `../Brand/todo/implementation-plan.md:34` contain those distinct open rows. Scope claim events to the SDK lane before comparing row identifiers.

3. **P2 | `scripts/codex-runner.sh:148-152`**  
   A fresh start attaches with an empty session ID.  
   **Path:** The operator opens the SDK shortcut while another tmux session exists. The new runner starts detached, but the attach command has no explicit target and can select another session.  
   **Evidence:** Traced `SID=` at line 35. Only the existing-session branch assigns it at line 39. The fresh-start branch creates a session without capturing its ID, then invokes `T attach -t "$SID"`. Capture the new session's ID with `new-session -P -F '#{session_id}'`. The fake at `scripts/tests/test_codex_runner.py:121-122` accepts every attach without verifying its target.

4. **P2 | `docs/codex-runner-prompt.md:27`**  
   The inherited no-CI instruction permits proceeding without required SDK evidence.  
   **Path:** Workflow discovery returns nothing after an accidental workflow deletion or incomplete checkout. The runner follows the instruction to report that there is nothing to wait for and continues shipping.  
   **Evidence:** Traced `scripts/ci_status.py:438-439`, which treats absent workflows as a successful status, against `AGENTS.md:12`, which requires the stamped commit's green `build.yml` jobs, including `live`. Missing workflow discovery must leave the row unstamped.

5. **P3 | `.codex/skills/independent-review/SKILL.md:12-16`, `.codex/skills/review-todo-section/SKILL.md:10` and their mirrors**  
   The instructions identify GPT-6.2 Astra as the installed reviewer. `.conclave/reviewers.toml:24` actually selects GPT-6.3 Astra. A writer following the documentation can record the wrong reviewer version.

6. **P3 | `scripts/campaign-icon.py:535`**  
   The copied docstring identifies this project's launcher number as 16. The SDK launcher correctly uses 15 at `scripts/codex-runner.sh:28`. A maintainer following the docstring would reproduce Brand's number.

## Verification

The launcher syntax, reviewer pin validation, bundled-font verification and `git diff HEAD --check` passed. Both SDK icon source files exist. I found no defect in the Inter notice or README licence link.

The site check stopped at `reference/run.py:1082` because the read-only filesystem refused its temporary lock directory. The launcher integration tests also require writable temporary worktrees. Neither is verified green here.

LENS adversarial: findings
LENS integration: findings
LENS source-defect: findings
LENS consistency: findings
LENS quality: findings
LENS optimization: clean
HIGHEST: P2
OVERALL: changes

## Round 2: none

- Writer: claude
- Run: 2026-12-12T19:03:14Z
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Skipped: astra (incomplete: no final round verdict line)
- Lines: 16
- Digest: 634527304433514b

1. **P2 | `docs/codex-runner-prompt.md:27`**  
   **Path:** The runner reads a green candidate run, then restarts before stamping. Its next `--since-last` read omits that already-reported run, triggering the new stop instruction despite valid CI evidence.  
   **Evidence:** Ran `scripts.ci_status.since_last()` twice with the same successful run and persisted cursor in memory. The first returned `build.yml: green at aaaaaaaaaaaa run/1`, the second `build.yml: nothing new since the last read`. Verify the exact commit independently before declaring its run missing.

2. **P2 | `scripts/tests/test_codex_runner.py:122`**  
   **Path:** A launcher change accidentally removes `-P -F '#{session_id}'` while retaining command substitution. Real tmux returns no session ID and fresh starts fail, but the regression test still passes.  
   **Evidence:** Traced the fake at lines 121-123. It unconditionally prints `$9` for every `new-session` invocation. The assertion at line 192 checks the resulting attachment without checking whether the launcher requested the ID.

LENS adversarial: findings
LENS integration: findings
LENS source-defect: clean
LENS consistency: clean
LENS quality: findings
LENS optimization: clean
HIGHEST: P2
OVERALL: changes

## Fixes

- Round 1: process-phase skills tell `astra-os/`; claim lookups filter `helio log` to ` to astra-os/ ` (Brand shares row ids); a fresh start attaches to the id `new-session -P -F '#{session_id}'` returns (test `test_a_fresh_start_attaches_to_the_session_it_made`); the brief requires the stamped commit's green `build.yml` run; skills and `review_pin.py` name `gpt-6.3-astra`; the number pill docstring names 15.
- Round 2: the brief finds the stamped commit's run with `gh run list --workflow build.yml --commit <sha>`, not `--since-last`; the fake tmux prints a session id only when the launcher asks for it, so the test fails if `-P -F` is dropped.
- The empty-session attach and the project-wide claim log also hold in Astra Brand's runner: sent there as a Lyen finding.
