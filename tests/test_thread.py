"""Base's public thread interface, include/astra-os/thread.h (D07 T01 §17).

The fixture tests/fixtures/thread_test.c runs every case through the public interface. On Linux it runs natively
under ThreadSanitizer against src/thread.c's POSIX backend (this service's fake), with and without the fault and
clock hooks; on Windows it runs against the built AstraSDK. A planted no-op astra_mutex_unlock must stall or fail
the fixture: the harness stops the whole process group at a watchdog and names the step that stalled.
"""
import os
import platform
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("ASTRA_BUILD", ROOT / "build" / ("windows" if os.name == "nt" else "linux")))
sys.path.insert(0, str(ROOT / "tools"))
import bootstrap

LLVM = bootstrap.home(next(p for p in bootstrap.components() if p["name"] == "llvm-mingw")) / "bin"
EXE = ".exe" if os.name == "nt" else ""
FIXTURE = ROOT / "tests/fixtures/thread_test.c"
HEADER = ROOT / "include/astra-os/thread.h"
WATCHDOG_SECONDS = 60


def run_with_watchdog(cmd, timeout=WATCHDOG_SECONDS):
    """Runs `cmd` in its own process group and returns (returncode or None on timeout, stdout, stderr). On timeout
    the whole group is killed, so no thread or child outlives the test."""
    if os.name == "nt":
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                                creationflags=subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.CREATE_NO_WINDOW)
    else:
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, start_new_session=True)
    try:
        out, err = proc.communicate(timeout=timeout)
        return proc.returncode, out, err
    except subprocess.TimeoutExpired:
        if os.name == "nt":
            subprocess.run(["taskkill", "/T", "/F", "/PID", str(proc.pid)], capture_output=True, timeout=30, check=False)
        else:
            os.killpg(proc.pid, signal.SIGKILL)
        out, err = proc.communicate()
        return None, out, err


def last_step(out):
    steps = re.findall(r"^step: (\S+)$", out, re.MULTILINE)
    return steps[-1] if steps else "<none>"


def can_run_windows_programs():
    return os.name == "nt" or "microsoft" in platform.release().lower()


def public_functions():
    return sorted(set(re.findall(r"\b(astra_[a-z0-9_]+)\s*\(", re.sub(r"/\*.*?\*/", "", HEADER.read_text(encoding="utf-8"), flags=re.S))))


@unittest.skipUnless(sys.platform.startswith("linux"), "the native ThreadSanitizer run is on Linux (tools/prove.py)")
class ThreadSanitizerHost(unittest.TestCase):
    """The public interface under ThreadSanitizer on the POSIX backend."""

    def _build(self, out, sources, hooks):
        clang = shutil.which("clang")
        self.assertIsNotNone(clang, "clang with ThreadSanitizer is required on Linux")
        cmd = [clang, "-std=gnu23", "-O1", "-g", "-fsanitize=thread", "-pthread", "-Wall", "-Wextra", "-Werror",
               f"-I{ROOT / 'include'}", *(["-DASTRA_THREADING_TEST_HOOKS"] if hooks else []),
               str(FIXTURE), *map(str, sources), "-o", str(out)]
        comp = subprocess.run(cmd, capture_output=True, text=True, timeout=120, check=False)
        self.assertEqual(comp.returncode, 0, comp.stderr)
        symbols = subprocess.run(["nm", str(out)], capture_output=True, text=True, timeout=60, check=True).stdout
        self.assertIn("__tsan_init", symbols, "the fixture was not built with ThreadSanitizer")

    def test_public_interface_under_thread_sanitizer(self):
        with tempfile.TemporaryDirectory() as td:
            for hooks in (False, True):
                exe = Path(td) / f"thread_tsan_{int(hooks)}"
                self._build(exe, [ROOT / "src/thread.c"], hooks)
                rc, out, err = run_with_watchdog([str(exe)])
                self.assertIsNotNone(rc, f"stalled at step {last_step(out)} (hooks={hooks})")
                self.assertEqual(rc, 0, f"hooks={hooks} step {last_step(out)}\n{out[-2000:]}\n{err[-4000:]}")
                self.assertIn("thread_test: OK 800000", out)
                self.assertNotIn("ThreadSanitizer", err)
                m_wall = re.search(r"^wall_ns: (\d+)$", out, re.MULTILINE)
                self.assertIsNotNone(m_wall, "wall_ns line missing from fixture output")
                self.assertLess(abs(int(m_wall.group(1)) / 1e9 - time.time()), 60.0)

    def test_noop_unlock_is_caught(self):
        src = (ROOT / "src/thread.c").read_text(encoding="utf-8")
        target = ("    __atomic_store_n(&mutex->owner_, 0ULL, __ATOMIC_RELAXED);\n"
                  "    astra_os_unlock(&mutex->state_);\n"
                  "    return ASTRA_STATUS_OK;")
        self.assertEqual(src.count(target), 1)
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            # Keep astra_os_unlock referenced so -Werror does not stop the build before the fixture runs.
            (tmp / "thread.c").write_text(src.replace(target, "    if (0) astra_os_unlock(&mutex->state_);\n    return ASTRA_STATUS_OK;", 1),
                                          encoding="utf-8")
            shutil.copy2(ROOT / "src/thread_hooks.h", tmp / "thread_hooks.h")
            exe = tmp / "thread_mut"
            self._build(exe, [tmp / "thread.c"], hooks=True)
            rc, out, _err = run_with_watchdog([str(exe)], timeout=20)
            self.assertIsNotNone(rc, f"no-op unlock timed out at step {last_step(out)}")
            self.assertNotEqual(rc, 0, "a no-op astra_mutex_unlock passed the fixture")
            self.assertTrue(last_step(out).startswith("mutex"), f"caught at an unexpected step: {last_step(out)}")
            self.assertIn("FAIL: trylock succeeds after unlock", out)

    def test_planted_faults_are_caught(self):
        """Every remaining planted fault named by D07 T01 §17 must fail thread_test.c."""
        src = (ROOT / "src/thread.c").read_text(encoding="utf-8")
        mutations = [
            (
                "broadcast_as_signal",
                "    return (astra_status)astra_os_cond_broadcast(&cond->state_);",
                "    return (astra_status)astra_os_cond_signal(&cond->state_);",
                30,
                ("cond-broadcast",),
                ("FAIL: broadcast woke every waiting worker",),
            ),
            (
                "immediate_timeout",
                "    uint32_t chunk = astra_ns_to_chunk_ms(want);\n    for (;;) {\n        int r = astra_cond_wait_once(cond, mutex, self, chunk);",
                "    return ASTRA_ERR_TIMEOUT;\n    uint32_t chunk = astra_ns_to_chunk_ms(want);\n    for (;;) {\n        int r = astra_cond_wait_once(cond, mutex, self, chunk);",
                30,
                ("cond-signal", "timed"),
                (
                    "FAIL: waiter registered",
                    "FAIL: signal woke the waiting worker",
                    "FAIL: 10 ms wait lasted at least 10 ms",
                    "FAIL: an early signal ends a long wait with ASTRA_STATUS_OK",
                ),
            ),
            (
                "double_once",
                "    return (astra_status)astra_os_once(&once->state_, routine, context);",
                "    routine(context); routine(context); return ASTRA_STATUS_OK;",
                30,
                ("once",),
                ("FAIL: the routine ran once",),
            ),
            (
                "join_leaks_control_block",
                "    *thread = NULL;\n    astra_thread_release(t);\n    return ASTRA_STATUS_OK;\n}\n\nim_status astra_thread_detach",
                "    *thread = NULL;\n    (void)t;\n    return ASTRA_STATUS_OK;\n}\n\nim_status astra_thread_detach",
                30,
                ("posix-cleanup", "control-blocks"),
                ("FAIL: pthread_exit worker leaked nothing", "FAIL: every control block freed"),
            ),
            (
                "destroy_leaks_mutex",
                "    astra_os_mutex_destroy(&mutex->state_);",
                "    mutex->state_ = 0u;",
                30,
                ("destroy-reuse",),
                ("FAIL: destroy freed what use allocated",),
            ),
        ]
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            shutil.copy2(ROOT / "src/thread_hooks.h", tmp / "thread_hooks.h")
            for name, target, replacement, timeout, expected_steps, expected_msgs in mutations:
                self.assertEqual(src.count(target), 1, f"{name}: target not unique in src/thread.c")
                c_path = tmp / f"thread_{name}.c"
                c_path.write_text(src.replace(target, replacement, 1), encoding="utf-8")
                exe = tmp / f"mut_{name}"
                # Compile without -Werror so an unreachable-code or unused-function warning on a mutation never blocks execution.
                clang = shutil.which("clang")
                self.assertIsNotNone(clang)
                cmd = [clang, "-std=gnu23", "-O1", "-g", "-fsanitize=thread", "-pthread",
                       f"-I{ROOT / 'include'}", "-DASTRA_THREADING_TEST_HOOKS",
                       str(FIXTURE), str(c_path), "-o", str(exe)]
                comp = subprocess.run(cmd, capture_output=True, text=True, timeout=120, check=False)
                self.assertEqual(comp.returncode, 0, f"{name} compile failed: {comp.stderr}")
                rc, out, _err = run_with_watchdog([str(exe)], timeout=timeout)
                self.assertIsNotNone(
                    rc,
                    f"planted fault {name} timed out at step {last_step(out)} instead of failing at {expected_steps}",
                )
                self.assertNotEqual(rc, 0, f"planted fault {name} unexpectedly passed thread_test.c")
                self.assertIn(
                    last_step(out),
                    expected_steps,
                    f"planted fault {name} stopped at {last_step(out)}, expected one of {expected_steps}",
                )
                self.assertTrue(
                    any(m in out for m in expected_msgs),
                    f"planted fault {name} missed expected diagnostic {expected_msgs}; out tail:\n{out[-1000:]}",
                )


class WindowsBuild(unittest.TestCase):
    """The public interface built into AstraSDK for Windows."""

    def _archives(self):
        sdk_a = BUILD / "libAstraSDK.a"
        win_a = BUILD / "generated" / "libastra_win.a"
        private_h = BUILD / "generated" / "astra_private.h"
        for p in (sdk_a, win_a, private_h):
            self.assertTrue(p.is_file(), f"missing {p}: run python3 tools/build.py")
        return sdk_a, win_a, private_h

    def test_c_and_cxx_programs_link_against_base_alone_at_tier_0(self):
        """Every function, called from C23 and from C++23, links against AstraSDK without src/thread.c."""
        sdk_a, win_a, _ = self._archives()
        fns = public_functions()
        self.assertGreaterEqual(len(fns), 20, "the header parse found too few functions")
        body = (
            "#include <astra-os/thread.h>\n"
            "typedef struct { astra_mutex m; astra_cond cv; int ready; } call_state;\n"
            "static void once_cb(ASTRA_CONTEXT void *ctx) { *(int *)ctx = 1; }\n"
            "static void wake_worker(ASTRA_CONTEXT void *ctx) {\n"
            "    call_state *st = (call_state *)ctx;\n"
            "    (void)astra_mutex_lock(&st->m);\n"
            "    st->ready = 1;\n"
            "    (void)astra_cond_signal(&st->cv);\n"
            "    (void)astra_mutex_unlock(&st->m);\n"
            "}\n"
            "static void detach_worker(ASTRA_CONTEXT void *ctx) {\n"
            "    call_state *st = (call_state *)ctx;\n"
            "    (void)astra_mutex_lock(&st->m);\n"
            "    st->ready = 2;\n"
            "    (void)astra_cond_broadcast(&st->cv);\n"
            "    (void)astra_mutex_unlock(&st->m);\n"
            "}\n"
            "static void tls_dtor(ASTRA_CONTEXT void *v) { (void)v; }\n"
            "int astra_main(void) {\n"
            "    call_state st = {ASTRA_MUTEX_INIT, ASTRA_COND_INIT, 0};\n"
            "    if (!astra_mutex_trylock(&st.m)) return 1;\n"
            "    if (astra_cond_wait_ms(&st.cv, &st.m, 0u) != ASTRA_ERR_TIMEOUT) return 2;\n"
            "    astra_thread *t1 = NULL;\n"
            "    if (astra_thread_start(&t1, wake_worker, &st) != ASTRA_STATUS_OK) return 3;\n"
            "    if (astra_thread_handle_id(t1) == 0u) return 4;\n"
            "    while (st.ready == 0) {\n"
            "        if (astra_cond_wait(&st.cv, &st.m) != ASTRA_STATUS_OK) return 5;\n"
            "    }\n"
            "    if (astra_mutex_unlock(&st.m) != ASTRA_STATUS_OK) return 6;\n"
            "    if (astra_thread_join(&t1) != ASTRA_STATUS_OK) return 7;\n"
            "    astra_thread *t2 = NULL;\n"
            "    if (astra_mutex_lock(&st.m) != ASTRA_STATUS_OK) return 8;\n"
            "    if (astra_thread_start(&t2, detach_worker, &st) != ASTRA_STATUS_OK) return 9;\n"
            "    if (astra_thread_detach(&t2) != ASTRA_STATUS_OK) return 10;\n"
            "    while (st.ready < 2) {\n"
            "        if (astra_cond_wait(&st.cv, &st.m) != ASTRA_STATUS_OK) return 11;\n"
            "    }\n"
            "    if (astra_mutex_unlock(&st.m) != ASTRA_STATUS_OK) return 12;\n"
            "    if (astra_cond_destroy(&st.cv) != ASTRA_STATUS_OK) return 13;\n"
            "    if (astra_mutex_destroy(&st.m) != ASTRA_STATUS_OK) return 14;\n"
            "    astra_once once = ASTRA_ONCE_INIT;\n"
            "    int once_val = 0;\n"
            "    if (astra_once_run(&once, once_cb, &once_val) != ASTRA_STATUS_OK || once_val != 1) return 15;\n"
            "    if (astra_thread_id() == 0u) return 16;\n"
            "    astra_thread_yield();\n"
            "    astra_thread_sleep_ms(1u);\n"
            "    astra_tls_key key = 0u;\n"
            "    if (astra_tls_create(&key, tls_dtor) != ASTRA_STATUS_OK) return 17;\n"
            "    if (astra_tls_set(key, &once_val) != ASTRA_STATUS_OK) return 18;\n"
            "    if (astra_tls_get(key) != &once_val) return 19;\n"
            "    if (astra_tls_set(key, NULL) != ASTRA_STATUS_OK) return 20;\n"
            "    if (astra_clock_monotonic_ns() <= 0) return 21;\n"
            "    if (astra_clock_wall_ns() <= 0) return 22;\n"
            "    return 0;\n"
            "}\n"
        )
        for fn in fns:
            self.assertIn(f"{fn}(", body, f"all-function consumer fixture does not call {fn}")
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            for lang, compiler, std, name in (("c", "clang", "-std=c23", "every.c"),
                                              ("c++", "clang++", "-std=c++23", "every.cpp")):
                src = tmp / name
                src.write_text(body if lang == "c" else body.replace("int astra_main", 'extern "C" int astra_main'),
                               encoding="utf-8")
                exe = tmp / f"every_{lang.replace('+', 'x')}.exe"
                cmd = [str(LLVM / f"x86_64-w64-mingw32-{compiler}{EXE}"), std, "-O2", "-ffreestanding",
                       "-fno-builtin", "-fno-stack-protector", "-Wall", "-Wextra", "-Werror",
                       f"-I{ROOT / 'include'}", str(src), str(sdk_a), str(win_a),
                       "-nostdlib", "-Wl,--entry=astra_start", "-Wl,--subsystem,console", "-o", str(exe)]
                if lang == "c++":
                    cmd[cmd.index("-ffreestanding")] = "-fno-exceptions"
                link = subprocess.run(cmd, capture_output=True, text=True, timeout=120, check=False)
                self.assertEqual(link.returncode, 0, f"{lang}: {link.stderr}")
                imp = subprocess.run([sys.executable, str(ROOT / "tools/check_imports.py"), str(exe), "--tier", "0"],
                                     capture_output=True, text=True, timeout=60, check=False)
                self.assertEqual(imp.returncode, 0, f"{lang}: {imp.stdout}{imp.stderr}")
                if not can_run_windows_programs():
                    self.skipTest("Windows execution requires a Windows or WSL host")
                rc, out, err = run_with_watchdog([str(exe)])
                self.assertEqual(rc, 0, f"{lang} runtime failed: {out}{err}")

    def test_fixture_runs_on_windows(self):
        sdk_a, win_a, private_h = self._archives()
        cc = LLVM / f"x86_64-w64-mingw32-clang{EXE}"
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            builds = {
                "thread_test.exe": [str(FIXTURE), str(sdk_a), str(win_a)],
                # The hooked build compiles its own src/thread.c; the archive's copy is then never pulled in.
                "thread_hooks.exe": ["-DASTRA_THREADING_TEST_HOOKS", "-include", str(private_h),
                                     str(FIXTURE), str(ROOT / "src/thread.c"), str(sdk_a), str(win_a)],
            }
            for name, inputs in builds.items():
                exe = tmp / name
                cmd = [str(cc), "-std=c23", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
                       "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'include'}", *inputs, "-lkernel32",
                       "-nostdlib", "-Wl,--entry=astra_start", "-Wl,--subsystem,console", "-o", str(exe)]
                link = subprocess.run(cmd, capture_output=True, text=True, timeout=120, check=False)
                self.assertEqual(link.returncode, 0, f"{name}: {link.stderr}")
                if not can_run_windows_programs():
                    self.skipTest("Windows execution requires a Windows or WSL host")
                rc, out, err = run_with_watchdog([str(exe)])
                self.assertIsNotNone(rc, f"{name} stalled at step {last_step(out)}")
                self.assertEqual(rc, 0, f"{name} step {last_step(out)}\n{out[-2000:]}\n{err[-2000:]}")
                self.assertIn("thread_test: OK 800000", out)
                m_wall = re.search(r"^wall_ns: (\d+)$", out, re.MULTILINE)
                self.assertIsNotNone(m_wall, f"{name}: wall_ns line missing from fixture output")
                self.assertLess(abs(int(m_wall.group(1)) / 1e9 - time.time()), 60.0)


if __name__ == "__main__":
    unittest.main()
