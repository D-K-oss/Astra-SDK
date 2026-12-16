# Findings

Unscheduled defects noticed while working on another section. Record each entry with `file:line` and strike it with its `DNN TNN §N` reference once scheduled via `add-todo`.

- `src/file.c` `astra_write` (the temporary `<path>.<unique>.part` made with `CREATE_NEW`, closed, then renamed and on failure deleted by name): found 2026-11-30 in the review of Lyen's contribution (time-bounded waits, `docs/reviews/contributions/lyen-file-wait.md`, Rounds 2 to 5), and older than it. (1) A temporary file whose cleanup another program's hold refused stays, and the next write with the same unique part fails at `CREATE_NEW`. (2) Between the close and the rename the temporary file is reached by name, so a program that replaces it there gets its bytes published, or deleted. A fix needs the temporary file kept open and renamed through its handle (`SetFileInformationByHandle` with `FileRenameInfo`, outside Tier 0 today) or a staging name no other program can take; two attempts inside the contribution (removing a leftover, a name of its own per write) each brought a new defect and were withdrawn.


- `scripts/campaign_guard.py:959` (2026-12-13, D09 T02 §17): A WSL `bosun run` wrapper and its child command inherit the session without the repository argument. In a synthetic process tree with a foreign `bosun.exe acquire --repo /other/repo --guest-pid 82001`, the sibling command still counted as `background task (pid 82003)`. Assess how to associate wrapper descendants with their checkout while preserving unrelated work in the same session.
