"""Public streaming file reader interface, include/astra-os/file.h (D07 T01 §20).

Exercises astra_file_reader_open, astra_file_reader_read, and astra_file_reader_close on Windows through
tests/fixtures/file_reader_test.c and tests/fixtures/file_reader_wait.c, checks C23 and C++23 enum compatibility,
checks Tier 0 imports, and verifies independent planted-fault failures when sharing-violation or access-denied
mappings are collapsed to ASTRA_FAILED.
"""
import ctypes
import os
import signal
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("ASTRA_BUILD", ROOT / "build" / ("windows" if os.name == "nt" else "linux")))
sys.path.insert(0, str(ROOT / "tools"))
import bootstrap

LLVM = bootstrap.home(next(p for p in bootstrap.components() if p["name"] == "llvm-mingw")) / "bin"
EXE = ".exe" if os.name == "nt" else ""
WATCHDOG_SECONDS = 60


def run_with_watchdog(cmd, timeout=WATCHDOG_SECONDS, cwd=None):
    """Runs `cmd` in its own process group and kills the tree on timeout."""
    if os.name == "nt":
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, cwd=cwd,
                                creationflags=subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.CREATE_NO_WINDOW)
    else:
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, cwd=cwd,
                                start_new_session=True)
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


class FileReaderHeader(unittest.TestCase):
    """Compile-time ABI compatibility and C23/C++23 header checks for include/astra-os/file.h."""

    def test_c23_and_cxx23_compile_and_enum_values(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            checks = """
#include <astra-os/file.h>
#ifdef __cplusplus
#define ASTRA_STATIC_ASSERT static_assert
#else
#define ASTRA_STATIC_ASSERT _Static_assert
#endif
ASTRA_STATIC_ASSERT(ASTRA_OK == 0, "ASTRA_OK");
ASTRA_STATIC_ASSERT(ASTRA_EXISTS == 1, "ASTRA_EXISTS");
ASTRA_STATIC_ASSERT(ASTRA_MISSING == 2, "ASTRA_MISSING");
ASTRA_STATIC_ASSERT(ASTRA_TOO_LARGE == 3, "ASTRA_TOO_LARGE");
ASTRA_STATIC_ASSERT(ASTRA_FAILED == 4, "ASTRA_FAILED");
ASTRA_STATIC_ASSERT(ASTRA_SHARING_VIOLATION >= 5, "ASTRA_SHARING_VIOLATION");
ASTRA_STATIC_ASSERT(ASTRA_ACCESS_DENIED >= 5, "ASTRA_ACCESS_DENIED");
ASTRA_STATIC_ASSERT(ASTRA_SHARING_VIOLATION != ASTRA_ACCESS_DENIED, "distinct");
int check_sigs(const char *p, astra_file_reader **out, void *buf, size_t cap, size_t *got) {
    astra_result r = astra_file_reader_open(p, out);
    if (r == ASTRA_OK) r = astra_file_reader_read(*out, buf, cap, got);
    astra_file_reader_close(*out);
    return (int)r;
}
"""
            c_src = tmp / "check.c"
            cpp_src = tmp / "check.cpp"
            c_src.write_text(checks, encoding="utf-8")
            cpp_src.write_text(checks, encoding="utf-8")
            cc = str(LLVM / f"x86_64-w64-mingw32-clang{EXE}")
            cxx = str(LLVM / f"x86_64-w64-mingw32-clang++{EXE}")
            for compiler, std, src in ((cc, "-std=c23", c_src), (cxx, "-std=c++23", cpp_src)):
                rc, out, err = run_with_watchdog([compiler, std, "-Wall", "-Wextra", "-Werror", "-fsyntax-only",
                                                  "-I", str(ROOT / "include"), str(src)])
                self.assertEqual(rc, 0, f"{compiler} {std} failed:\n{out}\n{err}")


@unittest.skipUnless(os.name == "nt", "Windows streaming file reader tests require Windows")
class FileReaderWindows(unittest.TestCase):
    """Native Windows verification of astra_file_reader_open/read/close and planted-fault checks."""

    OK, EXISTS, MISSING, TOO_LARGE, FAILED, SHARING_VIOLATION, ACCESS_DENIED = 0, 1, 2, 3, 4, 5, 6

    def _wait_case(self, exe, case_name, target_path):
        rc, out, err = run_with_watchdog([str(exe), case_name, str(target_path)])
        self.assertEqual(rc, 0, f"{exe} {case_name} failed ({rc}):\n{out}\n{err}")
        return tuple(int(x) for x in out.split())

    def test_tier0_imports(self):
        exe = BUILD / "test" / "file-reader-test.exe"
        self.assertTrue(exe.is_file(), f"missing {exe}")
        rc, out, err = run_with_watchdog([sys.executable, str(ROOT / "tools/check_imports.py"),
                                          "--tier", "0", "--allow-test-build", str(exe)])
        self.assertEqual(rc, 0, f"check_imports failed:\n{out}\n{err}")

    def test_native_file_reader_cases(self):
        exe = BUILD / "test" / "file-reader-test.exe"
        with tempfile.TemporaryDirectory() as td:
            rc, out, err = run_with_watchdog([str(exe), td])
            self.assertEqual(rc, 0, f"file-reader-test failed with rc={rc}:\n{out}\n{err}")

    def test_locked_second_chunk_and_close_after_failure(self):
        exe = BUILD / "test" / "file-reader-test.exe"
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)

        class OVERLAPPED(ctypes.Structure):
            _fields_ = [
                ("Internal", ctypes.c_void_p),
                ("InternalHigh", ctypes.c_void_p),
                ("Offset", ctypes.c_uint32),
                ("OffsetHigh", ctypes.c_uint32),
                ("hEvent", ctypes.c_void_p),
            ]

        k32.CreateFileW.restype = ctypes.c_void_p
        k32.CreateFileW.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p,
                                    ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
        k32.LockFileEx.restype = ctypes.c_int
        k32.LockFileEx.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32,
                                   ctypes.c_uint32, ctypes.c_uint32, ctypes.POINTER(OVERLAPPED)]
        k32.UnlockFileEx.restype = ctypes.c_int
        k32.UnlockFileEx.argtypes = [ctypes.c_void_p, ctypes.c_uint32,
                                     ctypes.c_uint32, ctypes.c_uint32, ctypes.POINTER(OVERLAPPED)]
        k32.CloseHandle.argtypes = [ctypes.c_void_p]

        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "locked.bin"
            path.write_bytes(bytes(i & 0xFF for i in range(8192)))
            GENERIC_RW = 0xC0000000
            SHARE_ALL = 0x7
            OPEN_EXISTING = 3
            INVALID_HANDLE = ctypes.c_void_p(-1).value
            h = k32.CreateFileW(str(path), GENERIC_RW, SHARE_ALL, None, OPEN_EXISTING, 0, None)
            self.assertNotEqual(h, INVALID_HANDLE, ctypes.get_last_error())
            ov = OVERLAPPED()
            ov.Offset = 4096
            locked = False
            proc = None
            try:
                ok = k32.LockFileEx(h, 0x3, 0, 4096, 0, ctypes.byref(ov))
                self.assertTrue(ok, ctypes.get_last_error())
                locked = True
                proc = subprocess.Popen(
                    [str(exe), "locked-second-chunk", str(path)],
                    stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                    creationflags=subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.CREATE_NO_WINDOW,
                )
                timed_out = threading.Event()

                def kill_on_timeout():
                    timed_out.set()
                    subprocess.run(["taskkill", "/T", "/F", "/PID", str(proc.pid)],
                                   capture_output=True, timeout=30, check=False)

                timer = threading.Timer(WATCHDOG_SECONDS, kill_on_timeout)
                timer.start()
                try:
                    line = proc.stdout.readline()
                finally:
                    timer.cancel()
                self.assertFalse(timed_out.is_set(), "locked-second-chunk stalled waiting for lock release")
                self.assertEqual(line, b"CLOSED\n")
                k32.UnlockFileEx(h, 0, 4096, 0, ctypes.byref(ov))
                locked = False
                k32.CloseHandle(h)
                h = INVALID_HANDLE
                out, err = proc.communicate(input=b"\n", timeout=WATCHDOG_SECONDS)
                self.assertEqual(proc.returncode, 0, f"locked-second-chunk failed ({proc.returncode}): {out!r} {err!r}")
            except Exception:
                if proc is not None and proc.poll() is None:
                    subprocess.run(["taskkill", "/T", "/F", "/PID", str(proc.pid)],
                                   capture_output=True, timeout=30, check=False)
                    proc.communicate()
                raise
            finally:
                if locked:
                    k32.UnlockFileEx(h, 0, 4096, 0, ctypes.byref(ov))
                if h != INVALID_HANDLE:
                    k32.CloseHandle(h)

    def _assert_stream_held(self, exe, folder):
        self.assertEqual(self._wait_case(exe, "stream-held", folder / "held.txt"),
                         (self.SHARING_VIOLATION, 1, 0, 0, 0, 0, 1))

    def _assert_stream_denied(self, exe, folder):
        self.assertEqual(self._wait_case(exe, "stream-denied", folder),
                         (self.ACCESS_DENIED, 1, 0, 0, 0, 0, 1))

    def test_instrumented_immediate_refusal_and_bounded_streaming(self):
        exe = BUILD / "test" / "file-reader-wait.exe"
        with tempfile.TemporaryDirectory() as td:
            folder = Path(td)
            self._assert_stream_held(exe, folder)
            self._assert_stream_denied(exe, folder)
            self.assertEqual(self._wait_case(exe, "stream-missing", folder / "missing.txt"),
                             (self.MISSING, 1, 0, 0, 0, 0, 1))
            self.assertEqual(self._wait_case(exe, "stream-chunks", folder / "chunks.bin"),
                             (self.OK, 1, 0, 4, 0, 4096, 10000))
            self.assertEqual(self._wait_case(exe, "stream-clamp", folder / "clamp.bin"),
                             (self.OK, 1, 0, 1, 0, 1048576, 10000))
            self.assertEqual(self._wait_case(exe, "stream-locked", folder / "locked.bin"),
                             (self.FAILED, 1, 0, 2, 0, 4096, 0))

    def _build_planted_wait_exe(self, tmp_dir, target_case, replacement):
        src_file = (ROOT / "src/file.c").read_text(encoding="utf-8")
        self.assertIn(target_case, src_file)
        patched_file = tmp_dir / "file.c"
        patched_file.write_text(src_file.replace(target_case, replacement, 1), encoding="utf-8")

        wait_src = (ROOT / "tests/fixtures/file_reader_wait.c").read_text(encoding="utf-8")
        patched_wait = tmp_dir / "file_reader_wait.c"
        patched_wait.write_text(wait_src.replace('#include "../../src/file.c"', '#include "file.c"', 1),
                                encoding="utf-8")

        out_exe = tmp_dir / "planted-wait.exe"
        cc = str(LLVM / f"x86_64-w64-mingw32-clang{EXE}")
        cmd = [
            cc, "-std=c23", "-O2", "-ffreestanding", "-I", str(ROOT / "include"),
            str(patched_wait), str(ROOT / "src/test_marker.c"),
            str(BUILD / "libAstraSDK.a"), str(BUILD / "libAstraOSParts.a"),
            str(BUILD / "generated" / "libastra_win.a"),
            "-nostdlib", "-Wl,--entry=astra_start", "-Wl,--subsystem,console",
            "-Wl,--undefined=astra_test_build_marker", "-lkernel32", "-lshell32", "-o", str(out_exe),
        ]
        rc, out, err = run_with_watchdog(cmd)
        self.assertEqual(rc, 0, f"compile planted wait failed:\n{out}\n{err}")
        return out_exe

    def test_planted_fault_sharing_violation_collapsed_to_failed(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            exe = self._build_planted_wait_exe(
                tmp, "case ERROR_SHARING_VIOLATION: return ASTRA_SHARING_VIOLATION;",
                "case ERROR_SHARING_VIOLATION: return ASTRA_FAILED;")
            with self.assertRaises(AssertionError) as cm:
                self._assert_stream_held(exe, tmp)
            self.assertIn("(4, 1, 0, 0, 0, 0, 1) != (5, 1, 0, 0, 0, 0, 1)", str(cm.exception))

    def test_planted_fault_access_denied_collapsed_to_failed(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            exe = self._build_planted_wait_exe(
                tmp, "case ERROR_ACCESS_DENIED: return ASTRA_ACCESS_DENIED;",
                "case ERROR_ACCESS_DENIED: return ASTRA_FAILED;")
            with self.assertRaises(AssertionError) as cm:
                self._assert_stream_denied(exe, tmp)
            self.assertIn("(4, 1, 0, 0, 0, 0, 1) != (6, 1, 0, 0, 0, 0, 1)", str(cm.exception))
