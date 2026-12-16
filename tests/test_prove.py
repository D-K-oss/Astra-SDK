"""A proof is of a commit."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import prove


class Committed(unittest.TestCase):
    def test_uncommitted_work_is_refused(self):
        clean = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
        with mock.patch.dict(os.environ, clean, clear=True), tempfile.TemporaryDirectory() as folder:
            def git(*arguments):
                subprocess.run(["git", "-C", folder, "-c", "user.name=T", "-c", "user.email=t@example.invalid", "-c", "core.hooksPath=", *arguments],
                               check=True, capture_output=True, timeout=60)
            git("init", "-q")
            Path(folder, "file").write_text("one")
            self.assertRaisesRegex(SystemExit, "uncommitted", prove.committed, folder)
            git("add", "-A")
            git("commit", "-qm", "one")
            self.assertRegex(prove.committed(folder), r"^[0-9a-f]{7,}$")
            Path(folder, "file").write_text("half")
            self.assertRaisesRegex(SystemExit, "uncommitted", prove.committed, folder)


class WindowsLocalStage(unittest.TestCase):
    def test_stage_copies_tree_and_built_programs_and_cleans_up(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            repo = root / "sample-repo"
            (repo / "build/linux/bin").mkdir(parents=True)
            (repo / "build/linux/bin/demo.exe").write_bytes(b"MZdemo")
            (repo / "tests").mkdir()
            (repo / "tests/test_ok.py").write_text("ok = True\n", encoding="utf-8")
            (repo / "__pycache__").mkdir()
            (repo / "__pycache__/junk.pyc").write_bytes(b"pyc")
            ro_dir = repo / ".git/objects/00"
            ro_dir.mkdir(parents=True)
            ro_file = ro_dir / "deadbeef"
            ro_file.write_bytes(b"obj")
            os.chmod(ro_file, 0o444)

            scratch = root / "scratch"
            stage, local_repo, local_sdk = prove.stage_for_windows(repo, repo, scratch, "abc1234")
            try:
                self.assertEqual(stage.parent, scratch)
                self.assertEqual(local_repo, local_sdk)
                self.assertEqual((local_repo / "build/linux/bin/demo.exe").read_bytes(), b"MZdemo")
                self.assertTrue((local_repo / "tests/test_ok.py").is_file())
                self.assertFalse((local_repo / "__pycache__").exists())
            finally:
                os.chmod(ro_file, 0o644)
                prove.cleanup_stage(stage)
            self.assertFalse(stage.exists())

    def test_windows_scratch_root_reads_local_toml(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            repo = root / "repo"
            (repo / ".conclave").mkdir(parents=True)
            custom_scratch = root / "custom-scratch"
            (repo / ".conclave/local.toml").write_text(
                f'[paths]\nscratch = "{custom_scratch.as_posix()}"\n',
                encoding="utf-8",
            )
            resolved = prove.windows_scratch_root(repo)
            self.assertEqual(resolved, custom_scratch)
            self.assertTrue(resolved.is_dir())

    def test_from_windows_path_skips_wslpath_on_native_windows(self):
        with mock.patch.object(prove.os, "name", "nt"), mock.patch.object(
            prove.subprocess, "run", side_effect=AssertionError("wslpath must not run on Windows")
        ):
            self.assertEqual(prove._from_windows_path(r"C:\Users\runneradmin\scratch"), Path(r"C:\Users\runneradmin\scratch"))
            self.assertEqual(prove._from_windows_path("C:/Users/runneradmin/scratch"), Path("C:/Users/runneradmin/scratch"))
            self.assertEqual(prove._from_windows_path(r"\\server\share\scratch"), Path(r"\\server\share\scratch"))

    def test_git_safe_dir_prefixes_only_unc_paths(self):
        self.assertEqual(prove._git_safe_dir(r"R:\scratch\demo"), "R:/scratch/demo")
        self.assertEqual(prove._git_safe_dir(r"\\wsl.localhost\Ubuntu\home\u\SDK"), "%(prefix)///wsl.localhost/Ubuntu/home/u/SDK")


if __name__ == "__main__":
    unittest.main()
