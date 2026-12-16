# CODEX.md

Writers work in the main checkout on main. One writer at a time; no runner worktrees.

Follow [AGENTS.md](./AGENTS.md). This file holds only what is specific to OpenAI Codex (`codex`).

- Skills live in `.codex/skills/<name>/` (with `agents/openai.yaml` metadata) and are mirrored as real files in `.agents/skills/<name>/` and `.claude/skills/<name>/`. Change all three together.
- Use `.codex/skills/local-tool-safety` before local tool, Windows/WSL, connector, mail, cloud, SQL, or outbound work.
- Rules live in `.codex/rules/`.
- Subagents: Codex has no project subagent definitions (Claude uses `.claude/agents/*.md` and Antigravity uses native `Orchestrator (Carbon)` with built-in subagents); run mechanical subtasks in the main session.

## Role

Codex has two roles here, never in one session.

- **Reviewer** (Astra through `scripts/review-dispatch.py`, read-only): inspect, test and report findings; never implement.
- **Writer, as the Codex runner only** (owner, 2026-12-13): the session `bash scripts/codex-runner.sh start` launches in the main checkout `~/astra-os/SDK` on branch `main`, commits there and pushes to `main` as [docs/codex-runner-prompt.md](./docs/codex-runner-prompt.md) says. Astra reviews its sections too, the owner's one exception to the other-family rule. Any other Codex session stays a reviewer unless the owner says otherwise.
