"""Regression tests for scripts/campaign_guard.py heartbeat-still live work detection."""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import unittest
import unittest.mock
from pathlib import Path

from scripts import campaign_guard as cg


def _git(root: Path, *args: str) -> None:
    subprocess.run(["git", *args], cwd=root, check=True, capture_output=True, text=True)


def _write_proc_entry(proc_root: Path, pid: int, *, state: str = "S", ppid: int = 1,
                      cmdline: list[str], environ: dict[str, str] | None = None) -> None:
    entry = proc_root / str(pid)
    entry.mkdir(parents=True, exist_ok=True)
    (entry / "stat").write_text(f"{pid} (proc) {state} {ppid} 1 1 0 -1 0 0 0 0 0 0 0 0 20 0 1 0 1 0 0\n",
                                encoding="utf-8")
    (entry / "cmdline").write_bytes(b"\0".join(a.encode("utf-8") for a in cmdline) + b"\0")
    env_items = [f"{k}={v}".encode("utf-8") for k, v in (environ or {}).items()]
    (entry / "environ").write_bytes(b"\0".join(env_items) + (b"\0" if env_items else b""))


class HeartbeatStillLiveWorkTests(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        base = Path(self._tmp.name)
        self.root = base / "repo"
        self.root.mkdir()
        self.proc = base / "proc"
        self.proc.mkdir()
        _git(self.root, "init", "-q")
        _git(self.root, "config", "user.email", "test@example.com")
        _git(self.root, "config", "user.name", "Test")
        run_dir = self.root / "docs" / "phase-runs"
        run_dir.mkdir(parents=True)
        (run_dir / "run.md").write_text("# Run\n", encoding="utf-8")
        _git(self.root, "add", ".")
        _git(self.root, "commit", "-qm", "init")
        self.session = "sess-live-work-test"
        cg.acquire(str(self.root), self.session, 1, "docs/phase-runs/run.md", "job-1")
        # Prime the baseline fingerprint on the first heartbeat.
        first = cg.heartbeat_still(str(self.root), self.session)
        self.assertIn("progress", first)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_heartbeat_still_counts_live_session_background_task_as_progress(self) -> None:
        _write_proc_entry(
            self.proc,
            42001,
            cmdline=["python3", "tools/prove.py", "."],
            environ={"ANTIGRAVITY_CONVERSATION_ID": self.session},
        )
        for _ in range(cg.MAX_HEARTBEAT_STILLS * 2 + 2):
            out = cg.heartbeat_still(str(self.root), self.session, proc_root=str(self.proc))
            self.assertIn("progress", out)
        self.assertIsNotNone(cg.read_guard(str(self.root)))
        state = cg._read_state(str(self.root))
        self.assertEqual(state.get("trips", 0), 0)
        self.assertEqual(state.get("hb_still", 0), 0)

    def test_heartbeat_still_counts_live_bosun_job_for_repo_as_progress(self) -> None:
        _write_proc_entry(
            self.proc,
            42002,
            cmdline=["/init", "bosun.exe", "acquire", "--side", "wsl", "--repo", str(self.root)],
            environ={"ANTIGRAVITY_CONVERSATION_ID": self.session},
        )
        for _ in range(cg.MAX_HEARTBEAT_STILLS * 2 + 2):
            out = cg.heartbeat_still(str(self.root), self.session, proc_root=str(self.proc))
            self.assertIn("progress", out)
            self.assertIn("bosun job", out)
        self.assertIsNotNone(cg.read_guard(str(self.root)))
        state = cg._read_state(str(self.root))
        self.assertEqual(state.get("trips", 0), 0)
        self.assertEqual(state.get("hb_still", 0), 0)

    def test_foreign_bosun_job_in_same_session_does_not_delay_stall(self) -> None:
        _write_proc_entry(
            self.proc, 42006,
            cmdline=["bosun", "acquire", "--repo", "/other/repo"],
            environ={"ANTIGRAVITY_CONVERSATION_ID": self.session},
        )
        for _ in range(cg.MAX_HEARTBEAT_STILLS * 2):
            out = cg.heartbeat_still(str(self.root), self.session, proc_root=str(self.proc))
            self.assertNotIn("progress", out)
        self.assertIn("second trip", out)
        self.assertIsNone(cg.read_guard(str(self.root)))

    def test_foreign_bosun_job_does_not_hide_later_local_job(self) -> None:
        for pid, repo in ((42006, "/other/repo"), (42007, str(self.root))):
            _write_proc_entry(
                self.proc, pid,
                cmdline=["/init", "bosun.exe", "acquire", "--repo", repo],
                environ={"ANTIGRAVITY_CONVERSATION_ID": self.session},
            )
        listdir = os.listdir

        def foreign_first(path):
            return ["42006", "42007"] if path == str(self.proc) else listdir(path)

        with unittest.mock.patch.object(cg.os, "listdir", side_effect=foreign_first):
            for _ in range(cg.MAX_HEARTBEAT_STILLS * 2 + 1):
                out = cg.heartbeat_still(str(self.root), self.session, proc_root=str(self.proc))
                self.assertIn("bosun job (pid 42007)", out)
        self.assertIsNotNone(cg.read_guard(str(self.root)))

    def test_heartbeat_still_caps_live_work_and_stalls_hung_process(self) -> None:
        _write_proc_entry(
            self.proc,
            42006,
            cmdline=["python3", "tools/prove.py", "."],
            environ={"ANTIGRAVITY_CONVERSATION_ID": self.session},
        )
        for _ in range(cg.MAX_LIVE_WORK_HEARTBEATS):
            out = cg.heartbeat_still(str(self.root), self.session, proc_root=str(self.proc))
            self.assertIn("progress", out)
        self.assertIsNotNone(cg.read_guard(str(self.root)))
        ended = ""
        for _ in range(cg.MAX_HEARTBEAT_STILLS * 2):
            ended = cg.heartbeat_still(str(self.root), self.session, proc_root=str(self.proc))
        self.assertIn("second trip", ended)
        self.assertIsNone(cg.read_guard(str(self.root)))

    def test_stop_hook_preserves_hb_live_across_interleaved_heartbeats(self) -> None:
        _write_proc_entry(
            self.proc,
            42007,
            cmdline=["python3", "tools/prove.py", "."],
            environ={"ANTIGRAVITY_CONVERSATION_ID": self.session},
        )
        with unittest.mock.patch.object(cg, "ready_rows", return_value=(1, "D01 T01 §5")):
            for i in range(cg.MAX_LIVE_WORK_HEARTBEATS):
                out = cg.heartbeat_still(str(self.root), self.session, proc_root=str(self.proc))
                self.assertIn("progress", out)
                if i < 2:
                    decision = cg.stop_decision(str(self.root), self.session)
                    self.assertIsNotNone(decision)
                state = cg._read_state(str(self.root))
                self.assertEqual(state.get("hb_live", 0), i + 1)
            # Next heartbeat exceeds MAX_LIVE_WORK_HEARTBEATS and must count as still even after stop_decision.
            after_cap = cg.heartbeat_still(str(self.root), self.session, proc_root=str(self.proc))
            self.assertIn("still 1 of", after_cap)

    def test_live_helper_does_not_erase_second_trip_from_stop_hook(self) -> None:
        _write_proc_entry(
            self.proc,
            42008,
            cmdline=["python3", "tools/prove.py", "."],
            environ={"ANTIGRAVITY_CONVERSATION_ID": self.session},
        )
        _, state_path = cg._paths(str(self.root))
        state = cg._read_state(str(self.root))
        state.update(trips=2, hb_live=1)
        cg._write_json(state_path, state)
        out = cg.heartbeat_still(str(self.root), self.session, proc_root=str(self.proc))
        self.assertIn("second trip", out)
        self.assertIsNone(cg.read_guard(str(self.root)))

    def test_heartbeat_still_ignores_zombie_self_and_other_repo_and_stalls(self) -> None:
        _write_proc_entry(
            self.proc,
            42003,
            state="Z",
            cmdline=["python3", "tools/prove.py", "."],
            environ={"ANTIGRAVITY_CONVERSATION_ID": self.session},
        )
        _write_proc_entry(
            self.proc,
            42004,
            cmdline=["python3", "scripts/campaign_guard.py", "heartbeat-still", "--session", self.session],
            environ={"ANTIGRAVITY_CONVERSATION_ID": self.session},
        )
        _write_proc_entry(
            self.proc,
            42005,
            cmdline=["/init", "bosun.exe", "acquire", "--side", "wsl", "--repo", str(self.root)],
            environ={"ANTIGRAVITY_CONVERSATION_ID": "some-other-session"},
        )
        ended = ""
        for _ in range(cg.MAX_HEARTBEAT_STILLS * 2):
            ended = cg.heartbeat_still(str(self.root), self.session, proc_root=str(self.proc))
        self.assertIn("second trip", ended)
        self.assertIsNone(cg.read_guard(str(self.root)))


class ProcessPlanResumePhaseTests(unittest.TestCase):
    def test_all_three_process_plan_skills_rechoose_first_ready_phase_on_resume(self) -> None:
        repo = Path(__file__).resolve().parent.parent.parent
        for rel in (
            ".agents/skills/process-plan/SKILL.md",
            ".claude/skills/process-plan/SKILL.md",
            ".codex/skills/process-plan/SKILL.md",
        ):
            text = (repo / rel).read_text(encoding="utf-8")
            self.assertIn("re-chooses the first ready phase", text, rel)
            self.assertIn("never inherits the old phase", text, rel)

    def test_no_wildcard_git_safe_directory_in_tools(self) -> None:
        repo = Path(__file__).resolve().parent.parent.parent
        for path in (repo / "tools").rglob("*.py"):
            text = path.read_text(encoding="utf-8")
            self.assertNotIn("safe.directory=*", text, str(path))
            self.assertNotIn('"GIT_CONFIG_VALUE_0": "*"', text, str(path))


if __name__ == "__main__":
    unittest.main()
