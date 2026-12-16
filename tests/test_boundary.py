"""Boundary tests for generated src/gpu/astra_d3d.h, vtable/signature/IID parity, and check_parts scope."""
import ctypes
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT / "tools") not in sys.path:
    sys.path.insert(0, str(ROOT / "tools"))

import bootstrap
import check_parts
import gen_imports
import tiers as tiers_mod


def _run_kill_tree(cmd, *, cwd=None, env=None, timeout=180):
    """Run cmd and kill its entire process tree on timeout or error."""
    popen_kw = {
        "cwd": cwd,
        "env": env,
        "stdin": subprocess.DEVNULL,
        "stdout": subprocess.PIPE,
        "stderr": subprocess.PIPE,
        "text": True,
    }
    if os.name == "nt":
        popen_kw["creationflags"] = subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP
    else:
        parent_pid = os.getpid()
        pgid_fd = None
        pgid_fd_str = os.environ.get("ASTRA_TREE_PGID_FD")
        if pgid_fd_str:
            try:
                cand = int(pgid_fd_str)
                if cand > 2:
                    pgid_fd = cand
            except ValueError:
                pgid_fd = None
        if pgid_fd is not None:
            popen_kw["pass_fds"] = (pgid_fd,)

        def _preexec():
            os.setsid()
            if pgid_fd is not None:
                try:
                    os.write(pgid_fd, f"{os.getpid()}\n".encode("ascii"))
                except OSError:
                    pass
                try:
                    os.close(pgid_fd)
                except OSError:
                    pass
            try:
                libc = ctypes.CDLL("libc.so.6")
                libc.prctl(1, signal.SIGKILL, 0, 0, 0)
                if os.getppid() != parent_pid:
                    os._exit(128 + signal.SIGKILL)
            except OSError:
                pass

        popen_kw["preexec_fn"] = _preexec

    proc = subprocess.Popen(cmd, **popen_kw)
    try:
        out, err = proc.communicate(timeout=timeout)
        return subprocess.CompletedProcess(cmd, proc.returncode, out, err)
    except BaseException:
        try:
            if os.name == "nt":
                subprocess.run(
                    ["taskkill", "/F", "/T", "/PID", str(proc.pid)],
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    creationflags=subprocess.CREATE_NO_WINDOW,
                    timeout=15,
                )
            else:
                os.killpg(proc.pid, signal.SIGKILL)
        except OSError:
            pass
        try:
            proc.wait(timeout=10)
        except Exception:
            pass
        raise


def _pinned_llvm():
    part = next(p for p in bootstrap.components() if p["name"] == "llvm-mingw")
    return bootstrap.home(part)


def _pinned_cc():
    llvm = _pinned_llvm()
    return llvm / ("bin/x86_64-w64-mingw32-clang.exe" if os.name == "nt" else "bin/x86_64-w64-mingw32-clang")


def _clang_builtin_include_dir():
    res = _run_kill_tree([str(_pinned_cc()), "-print-resource-dir"], timeout=30)
    if res.returncode != 0:
        raise AssertionError(f"clang -print-resource-dir failed: {res.stderr}{res.stdout}")
    return Path(res.stdout.strip()) / "include"


def _windows_host_available():
    if os.name == "nt":
        return True
    try:
        res = _run_kill_tree(["cmd.exe", "/c", "exit", "0"], timeout=10)
        return res.returncode == 0
    except OSError:
        return False


# Explicit canonical type map aligning ASTRA_ types in src/gpu/astra_d3d.h with Win32/D3D11/DXGI types in pinned headers.
_TYPE_EQUIV = {
    "ASTRA_D3D_HRESULT": "HRESULT",
    "ASTRA_D3D_BOOL": "BOOL",
    "WINBOOL": "BOOL",
    "ASTRA_D3D_GUID": "GUID",
    "REFIID": "const GUID *",
    "ASTRA_D3D_RECT": "RECT",
    "D3D11_RECT": "RECT",
    "ASTRA_D3D_HWND": "HWND",
    "ASTRA_D3D_HMODULE": "HMODULE",
    "uint32_t": "UINT",
    "ULONG": "UINT",
    "int32_t": "INT",
    "float": "FLOAT",
    "size_t": "SIZE_T",
    "D3D_DRIVER_TYPE": "UINT",
    "D3D_FEATURE_LEVEL": "UINT",
    "D3D11_MAP": "UINT",
    "DXGI_FORMAT": "UINT",
    "D3D11_PRIMITIVE_TOPOLOGY": "UINT",
    "LPCSTR": "const char *",
}


def _canonicalize_param_type(raw_param):
    """Strip parameter name and normalize whitespace/equivalents into a canonical C type signature."""
    s = re.sub(r"/\*.*?\*/", " ", raw_param)
    s = re.sub(r"\s+", " ", s).strip()
    if s in ("void", ""):
        return "void"
    # Handle array parameters like `const FLOAT BlendFactor[4]` -> `const FLOAT [4]`
    arr_suffix = ""
    m_arr = re.search(r"(\[\s*\d+\s*\])$", s)
    if m_arr:
        arr_suffix = re.sub(r"\s+", "", m_arr.group(1))
        s = s[:m_arr.start()].strip()
    # Strip trailing identifier name (after last space or *)
    s = re.sub(r"([*\s])[A-Za-z_][A-Za-z0-9_]*$", r"\1", s).strip()
    # Normalize ASTRA_ interface/struct prefixes
    s = re.sub(r"\bIM_(ID3D11[A-Za-z0-9_]*|IDXGI[A-Za-z0-9_]*|IUnknown|D3D11_[A-Za-z0-9_]*|DXGI_[A-Za-z0-9_]*)\b", r"\1", s)
    # Apply explicit scalar/typedef equivalences
    tokens = re.findall(r"[A-Za-z_][A-Za-z0-9_]*|\*|\S", s)
    mapped = [_TYPE_EQUIV.get(tok, tok) for tok in tokens]
    out = " ".join(mapped)
    # Collapse `const T *` spacing cleanly
    out = re.sub(r"\s*\*\s*", " *", out)
    out = re.sub(r"\s+", " ", out).strip()
    return f"{out}{arr_suffix}"


def _parse_signature_pair(ret_str, params_str):
    ret = _canonicalize_param_type(ret_str + " _r") if ret_str.strip() != "void" else "void"
    params = [_canonicalize_param_type(p) for p in params_str.split(",") if p.strip()]
    return (ret, tuple(params))


def _extract_astra_d3d_signatures(astra_d3d_text):
    """Extract {(iface, method): (ret, params)} and {resolved_name: (ret, params)} from astra_d3d.h."""
    methods = {}
    for m_vt in re.finditer(r"struct\s+ASTRA_([A-Za-z0-9_]+)Vtbl\s*\{(.*?)\};", astra_d3d_text, re.S):
        iface = m_vt.group(1)
        for line in m_vt.group(2).splitlines():
            mm = re.search(r"^\s*(.+?)\s*\(\s*ASTRA_D3D_CALL\s*\*\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)\s*\(([^)]*)\)\s*;", line)
            if mm:
                methods[(iface, mm.group(2))] = _parse_signature_pair(mm.group(1), mm.group(3))
    resolved = {}
    for mr in re.finditer(
        r"typedef\s+([^\n;]+?)\s*\(\s*ASTRA_D3D_CALL\s*\*\s*PFN_astra_([A-Za-z_][A-Za-z0-9_]*)\s*\)\s*\(([^)]*)\)\s*;",
        astra_d3d_text, re.S,
    ):
        resolved[mr.group(2)] = _parse_signature_pair(mr.group(1), mr.group(3))
    return methods, resolved


def _extract_pinned_header_signatures(inc_dir):
    """Extract real COM vtable method signatures and D3D11CreateDevice/CreateDXGIFactory1 from pinned llvm-mingw headers."""
    all_hdr = "\n".join(
        (inc_dir / h).read_text(encoding="utf-8", errors="ignore")
        for h in ("d3d11.h", "dxgi.h", "dxgi1_2.h")
    )
    methods = {}
    for m_vt in re.finditer(r"typedef\s+struct\s+([A-Za-z0-9_]+)Vtbl\s*\{(.*?)\}\s*\1Vtbl;", all_hdr, re.S):
        iface = m_vt.group(1)
        for decl in m_vt.group(2).split(";"):
            if "STDMETHODCALLTYPE" not in decl:
                continue
            flat = re.sub(r"/\*.*?\*/", " ", decl)
            flat = re.sub(r"\bBEGIN_INTERFACE\b|\bEND_INTERFACE\b", " ", flat)
            flat = re.sub(r"\s+", " ", flat).strip()
            mm = re.search(r"^(.+?)\s*\(\s*STDMETHODCALLTYPE\s*\*\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)\s*\(([^)]*)\)$", flat)
            if mm:
                methods[(iface, mm.group(2))] = _parse_signature_pair(mm.group(1), mm.group(3))
    resolved = {}
    for fn in ("D3D11CreateDevice", "CreateDXGIFactory1"):
        m_fn = re.search(
            rf"\b(HRESULT)\s+(?:WINAPI|STDMETHODCALLTYPE|__stdcall)\s+{fn}\s*\(([^)]*)\)\s*;",
            all_hdr, re.S,
        )
        if m_fn:
            resolved[fn] = _parse_signature_pair(m_fn.group(1), m_fn.group(2))
    return methods, resolved


class GpuMethodHeaderBoundary(unittest.TestCase):
    def test_d3d_header_generation_check_and_refusals(self):
        d3d_h = ROOT / "src" / "gpu" / "astra_d3d.h"
        self.assertTrue(d3d_h.is_file(), "src/gpu/astra_d3d.h must be generated and committed")

        # --check passes on committed header.
        res_ok = _run_kill_tree([
            sys.executable, "-B", str(ROOT / "tools/gen_imports.py"),
            "--d3d-header", str(d3d_h), "--check",
        ])
        self.assertEqual(res_ok.returncode, 0, res_ok.stderr + res_ok.stdout)

        with tempfile.TemporaryDirectory() as tmp_str:
            tmp = Path(tmp_str)
            # Drifted header fails --check and leaves file untouched.
            drifted = tmp / "astra_d3d.h"
            drifted_text = d3d_h.read_text(encoding="utf-8") + "\n/* drift */\n"
            drifted.write_text(drifted_text, encoding="utf-8")
            res_drift = _run_kill_tree([
                sys.executable, "-B", str(ROOT / "tools/gen_imports.py"),
                "--d3d-header", str(drifted), "--check",
            ])
            self.assertNotEqual(res_drift.returncode, 0)
            self.assertEqual(drifted.read_text(encoding="utf-8"), drifted_text)

            raw_tiers = json.loads((ROOT / "abi/tiers.json").read_text(encoding="utf-8"))

            def write_mut(name, mutator):
                data = json.loads(json.dumps(raw_tiers))
                mutator(data)
                p = tmp / f"{name}.json"
                p.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
                return p

            # Unknown COM interface refused.
            t_iface = write_mut("bad_iface", lambda d: d["tiers"][6]["methods"].__setitem__("ID3D11Bogus", ["Release"]))
            with self.assertRaises(gen_imports.GenImportsError):
                gen_imports.collect_gpu_contract(t_iface)

            # Unknown COM method refused.
            t_meth = write_mut("bad_meth", lambda d: d["tiers"][6]["methods"]["ID3D11Device"].append("CreateGeometryShader"))
            with self.assertRaises(gen_imports.GenImportsError):
                gen_imports.collect_gpu_contract(t_meth)

            # Added unknown GPU resolved export refused.
            t_add_res = write_mut("add_res", lambda d: d["tiers"][6]["resolved"]["d3d11.dll"].append("D3D11CreateDeviceAndSwapChain"))
            with self.assertRaises(gen_imports.GenImportsError):
                gen_imports.collect_gpu_contract(t_add_res)

            # Wrong DLL owner for D3D11CreateDevice refused.
            def move_export(d):
                del d["tiers"][6]["resolved"]["d3d11.dll"]
                d["tiers"][6]["resolved"]["dxgi.dll"].append("D3D11CreateDevice")
            t_wrong_dll = write_mut("wrong_dll", move_export)
            with self.assertRaises(gen_imports.GenImportsError):
                gen_imports.collect_gpu_contract(t_wrong_dll)

            # Removal of each required resolved export individually must be refused (P1 #3).
            t_no_dxgi = write_mut("no_dxgi", lambda d: d["tiers"][6]["resolved"].pop("dxgi.dll"))
            with self.assertRaises(gen_imports.GenImportsError):
                gen_imports.collect_gpu_contract(t_no_dxgi)
            t_no_d3d = write_mut("no_d3d", lambda d: d["tiers"][6]["resolved"].pop("d3d11.dll"))
            with self.assertRaises(gen_imports.GenImportsError):
                gen_imports.collect_gpu_contract(t_no_d3d)

            # --check combined with --header or --lib must fail without writing (P2 #5).
            hdr_out = tmp / "should_not_exist.h"
            res_chk_hdr = _run_kill_tree([
                sys.executable, "-B", str(ROOT / "tools/gen_imports.py"),
                "--header", str(hdr_out), "--check",
            ])
            self.assertNotEqual(res_chk_hdr.returncode, 0)
            self.assertFalse(hdr_out.exists())
            res_chk_both = _run_kill_tree([
                sys.executable, "-B", str(ROOT / "tools/gen_imports.py"),
                "--header", str(hdr_out), "--d3d-header", str(d3d_h), "--check",
            ])
            self.assertNotEqual(res_chk_both.returncode, 0)
            self.assertFalse(hdr_out.exists())

    def test_vtable_slots_struct_layouts_signatures_and_iids_match_pinned_headers(self):
        by_iface, resolved_pairs = gen_imports.collect_gpu_contract()
        total_methods = sum(len(v) for v in by_iface.values())
        self.assertEqual(total_methods, 57)

        # 1. Verify ALL 57 COM method signatures and BOTH resolved prototypes against pinned llvm-mingw headers.
        llvm_root = _pinned_llvm()
        inc_dir = next(
            d for d in (llvm_root / "x86_64-w64-mingw32/include", llvm_root / "include")
            if (d / "d3d11.h").is_file()
        )
        astra_text = (ROOT / "src/gpu/astra_d3d.h").read_text(encoding="utf-8")
        astra_methods, astra_resolved = _extract_astra_d3d_signatures(astra_text)
        pin_methods, pin_resolved = _extract_pinned_header_signatures(inc_dir)

        self.assertEqual(len(astra_methods), total_methods)
        for iface, mlist in by_iface.items():
            for mname in mlist:
                self.assertIn((iface, mname), astra_methods, f"missing {iface}::{mname} in astra_d3d.h")
                self.assertIn((iface, mname), pin_methods, f"missing {iface}::{mname} in pinned headers")
                self.assertEqual(
                    astra_methods[(iface, mname)],
                    pin_methods[(iface, mname)],
                    f"signature mismatch for {iface}::{mname}",
                )
        for _, sym in resolved_pairs:
            self.assertIn(sym, astra_resolved)
            self.assertIn(sym, pin_resolved)
            self.assertEqual(astra_resolved[sym], pin_resolved[sym], f"resolved prototype mismatch for {sym}")

        # Negative mutation test: alter one parameter of ID3D11DeviceContext::Map (same slot & pointer size).
        mutated_text = astra_text.replace(
            "ASTRA_D3D11_MAPPED_SUBRESOURCE *pMappedResource",
            "void *pMappedResource",
            1,
        )
        self.assertNotEqual(mutated_text, astra_text)
        mut_methods, _ = _extract_astra_d3d_signatures(mutated_text)
        self.assertNotEqual(
            mut_methods[("ID3D11DeviceContext", "Map")],
            pin_methods[("ID3D11DeviceContext", "Map")],
            "signature verifier failed to catch mutated Map parameter",
        )

        # 2. Compile-time _Static_assert over ALL 57 vtable slot offsets, ALL struct sizes/offsets, and runtime IID check.
        checks = [
            "#include <stddef.h>",
            "#include <string.h>",
            "#include <initguid.h>",
            "#include <d3d11.h>",
            "#include <dxgi1_2.h>",
            f'#include "{(ROOT / "src/gpu/astra_d3d.h").as_posix()}"',
            "",
            "_Static_assert(sizeof(ASTRA_D3D_GUID) == sizeof(GUID), \"GUID size\");",
            "_Static_assert(offsetof(ASTRA_D3D_GUID, Data1) == offsetof(GUID, Data1), \"GUID.Data1\");",
            "_Static_assert(offsetof(ASTRA_D3D_GUID, Data2) == offsetof(GUID, Data2), \"GUID.Data2\");",
            "_Static_assert(offsetof(ASTRA_D3D_GUID, Data3) == offsetof(GUID, Data3), \"GUID.Data3\");",
            "_Static_assert(offsetof(ASTRA_D3D_GUID, Data4) == offsetof(GUID, Data4), \"GUID.Data4\");",
            "_Static_assert(sizeof(ASTRA_D3D_RECT) == sizeof(RECT), \"RECT size\");",
            "_Static_assert(offsetof(ASTRA_D3D_RECT, left) == offsetof(RECT, left), \"RECT.left\");",
            "_Static_assert(offsetof(ASTRA_D3D_RECT, top) == offsetof(RECT, top), \"RECT.top\");",
            "_Static_assert(offsetof(ASTRA_D3D_RECT, right) == offsetof(RECT, right), \"RECT.right\");",
            "_Static_assert(offsetof(ASTRA_D3D_RECT, bottom) == offsetof(RECT, bottom), \"RECT.bottom\");",
            "_Static_assert(sizeof(ASTRA_DXGI_SAMPLE_DESC) == sizeof(DXGI_SAMPLE_DESC), \"DXGI_SAMPLE_DESC size\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SAMPLE_DESC, Count) == offsetof(DXGI_SAMPLE_DESC, Count), \"SAMPLE.Count\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SAMPLE_DESC, Quality) == offsetof(DXGI_SAMPLE_DESC, Quality), \"SAMPLE.Quality\");",
            "_Static_assert(sizeof(ASTRA_DXGI_RATIONAL) == sizeof(DXGI_RATIONAL), \"DXGI_RATIONAL size\");",
            "_Static_assert(offsetof(ASTRA_DXGI_RATIONAL, Numerator) == offsetof(DXGI_RATIONAL, Numerator), \"RAT.Num\");",
            "_Static_assert(offsetof(ASTRA_DXGI_RATIONAL, Denominator) == offsetof(DXGI_RATIONAL, Denominator), \"RAT.Den\");",
            "_Static_assert(sizeof(ASTRA_DXGI_SWAP_CHAIN_DESC1) == sizeof(DXGI_SWAP_CHAIN_DESC1), \"DXGI_SWAP_CHAIN_DESC1 size\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, Width) == offsetof(DXGI_SWAP_CHAIN_DESC1, Width), \"SC.Width\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, Height) == offsetof(DXGI_SWAP_CHAIN_DESC1, Height), \"SC.Height\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, Format) == offsetof(DXGI_SWAP_CHAIN_DESC1, Format), \"SC.Format\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, Stereo) == offsetof(DXGI_SWAP_CHAIN_DESC1, Stereo), \"SC.Stereo\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, SampleDesc) == offsetof(DXGI_SWAP_CHAIN_DESC1, SampleDesc), \"SC.SampleDesc\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, BufferUsage) == offsetof(DXGI_SWAP_CHAIN_DESC1, BufferUsage), \"SC.BufferUsage\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, BufferCount) == offsetof(DXGI_SWAP_CHAIN_DESC1, BufferCount), \"SC.BufferCount\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, Scaling) == offsetof(DXGI_SWAP_CHAIN_DESC1, Scaling), \"SC.Scaling\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, SwapEffect) == offsetof(DXGI_SWAP_CHAIN_DESC1, SwapEffect), \"SC.SwapEffect\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, AlphaMode) == offsetof(DXGI_SWAP_CHAIN_DESC1, AlphaMode), \"SC.AlphaMode\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_DESC1, Flags) == offsetof(DXGI_SWAP_CHAIN_DESC1, Flags), \"SC.Flags\");",
            "_Static_assert(sizeof(ASTRA_DXGI_SWAP_CHAIN_FULLSCREEN_DESC) == sizeof(DXGI_SWAP_CHAIN_FULLSCREEN_DESC), \"FULLSCREEN_DESC size\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_FULLSCREEN_DESC, RefreshRate) == offsetof(DXGI_SWAP_CHAIN_FULLSCREEN_DESC, RefreshRate), \"FS.RefreshRate\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_FULLSCREEN_DESC, ScanlineOrdering) == offsetof(DXGI_SWAP_CHAIN_FULLSCREEN_DESC, ScanlineOrdering), \"FS.Scanline\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_FULLSCREEN_DESC, Scaling) == offsetof(DXGI_SWAP_CHAIN_FULLSCREEN_DESC, Scaling), \"FS.Scaling\");",
            "_Static_assert(offsetof(ASTRA_DXGI_SWAP_CHAIN_FULLSCREEN_DESC, Windowed) == offsetof(DXGI_SWAP_CHAIN_FULLSCREEN_DESC, Windowed), \"FS.Windowed\");",
            "_Static_assert(sizeof(ASTRA_D3D11_BUFFER_DESC) == sizeof(D3D11_BUFFER_DESC), \"BUFFER_DESC size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BUFFER_DESC, ByteWidth) == offsetof(D3D11_BUFFER_DESC, ByteWidth), \"BUF.ByteWidth\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BUFFER_DESC, Usage) == offsetof(D3D11_BUFFER_DESC, Usage), \"BUF.Usage\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BUFFER_DESC, BindFlags) == offsetof(D3D11_BUFFER_DESC, BindFlags), \"BUF.BindFlags\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BUFFER_DESC, CPUAccessFlags) == offsetof(D3D11_BUFFER_DESC, CPUAccessFlags), \"BUF.CPUAccessFlags\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BUFFER_DESC, MiscFlags) == offsetof(D3D11_BUFFER_DESC, MiscFlags), \"BUF.MiscFlags\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BUFFER_DESC, StructureByteStride) == offsetof(D3D11_BUFFER_DESC, StructureByteStride), \"BUF.Stride\");",
            "_Static_assert(sizeof(ASTRA_D3D11_SUBRESOURCE_DATA) == sizeof(D3D11_SUBRESOURCE_DATA), \"SUBRESOURCE_DATA size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SUBRESOURCE_DATA, pSysMem) == offsetof(D3D11_SUBRESOURCE_DATA, pSysMem), \"SRD.pSysMem\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SUBRESOURCE_DATA, SysMemPitch) == offsetof(D3D11_SUBRESOURCE_DATA, SysMemPitch), \"SRD.Pitch\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SUBRESOURCE_DATA, SysMemSlicePitch) == offsetof(D3D11_SUBRESOURCE_DATA, SysMemSlicePitch), \"SRD.SlicePitch\");",
            "_Static_assert(sizeof(ASTRA_D3D11_MAPPED_SUBRESOURCE) == sizeof(D3D11_MAPPED_SUBRESOURCE), \"MAPPED_SUBRESOURCE size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_MAPPED_SUBRESOURCE, pData) == offsetof(D3D11_MAPPED_SUBRESOURCE, pData), \"MAP.pData\");",
            "_Static_assert(offsetof(ASTRA_D3D11_MAPPED_SUBRESOURCE, RowPitch) == offsetof(D3D11_MAPPED_SUBRESOURCE, RowPitch), \"MAP.RowPitch\");",
            "_Static_assert(offsetof(ASTRA_D3D11_MAPPED_SUBRESOURCE, DepthPitch) == offsetof(D3D11_MAPPED_SUBRESOURCE, DepthPitch), \"MAP.DepthPitch\");",
            "_Static_assert(sizeof(ASTRA_D3D11_TEXTURE2D_DESC) == sizeof(D3D11_TEXTURE2D_DESC), \"TEXTURE2D_DESC size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEXTURE2D_DESC, Width) == offsetof(D3D11_TEXTURE2D_DESC, Width), \"TEX.Width\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEXTURE2D_DESC, Height) == offsetof(D3D11_TEXTURE2D_DESC, Height), \"TEX.Height\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEXTURE2D_DESC, MipLevels) == offsetof(D3D11_TEXTURE2D_DESC, MipLevels), \"TEX.MipLevels\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEXTURE2D_DESC, ArraySize) == offsetof(D3D11_TEXTURE2D_DESC, ArraySize), \"TEX.ArraySize\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEXTURE2D_DESC, Format) == offsetof(D3D11_TEXTURE2D_DESC, Format), \"TEX.Format\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEXTURE2D_DESC, SampleDesc) == offsetof(D3D11_TEXTURE2D_DESC, SampleDesc), \"TEX.SampleDesc\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEXTURE2D_DESC, Usage) == offsetof(D3D11_TEXTURE2D_DESC, Usage), \"TEX.Usage\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEXTURE2D_DESC, BindFlags) == offsetof(D3D11_TEXTURE2D_DESC, BindFlags), \"TEX.BindFlags\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEXTURE2D_DESC, CPUAccessFlags) == offsetof(D3D11_TEXTURE2D_DESC, CPUAccessFlags), \"TEX.CPUAccessFlags\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEXTURE2D_DESC, MiscFlags) == offsetof(D3D11_TEXTURE2D_DESC, MiscFlags), \"TEX.MiscFlags\");",
            "_Static_assert(sizeof(ASTRA_D3D11_TEX2D_SRV) == sizeof(D3D11_TEX2D_SRV), \"TEX2D_SRV size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEX2D_SRV, MostDetailedMip) == offsetof(D3D11_TEX2D_SRV, MostDetailedMip), \"TEX2D_SRV.MostDetailedMip\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEX2D_SRV, MipLevels) == offsetof(D3D11_TEX2D_SRV, MipLevels), \"TEX2D_SRV.MipLevels\");",
            "_Static_assert(sizeof(ASTRA_D3D11_SHADER_RESOURCE_VIEW_DESC) == sizeof(D3D11_SHADER_RESOURCE_VIEW_DESC), \"SRV_DESC size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SHADER_RESOURCE_VIEW_DESC, Format) == offsetof(D3D11_SHADER_RESOURCE_VIEW_DESC, Format), \"SRV.Format\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SHADER_RESOURCE_VIEW_DESC, ViewDimension) == offsetof(D3D11_SHADER_RESOURCE_VIEW_DESC, ViewDimension), \"SRV.Dim\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SHADER_RESOURCE_VIEW_DESC, Texture2D) == offsetof(D3D11_SHADER_RESOURCE_VIEW_DESC, Texture2D), \"SRV.Tex2D\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SHADER_RESOURCE_VIEW_DESC, Texture2D.MostDetailedMip) == offsetof(D3D11_SHADER_RESOURCE_VIEW_DESC, Texture2D.MostDetailedMip), \"SRV.Tex2D.MostDetailedMip\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SHADER_RESOURCE_VIEW_DESC, Texture2D.MipLevels) == offsetof(D3D11_SHADER_RESOURCE_VIEW_DESC, Texture2D.MipLevels), \"SRV.Tex2D.MipLevels\");",
            "_Static_assert(sizeof(ASTRA_D3D11_TEX2D_RTV) == sizeof(D3D11_TEX2D_RTV), \"TEX2D_RTV size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_TEX2D_RTV, MipSlice) == offsetof(D3D11_TEX2D_RTV, MipSlice), \"TEX2D_RTV.MipSlice\");",
            "_Static_assert(sizeof(ASTRA_D3D11_RENDER_TARGET_VIEW_DESC) == sizeof(D3D11_RENDER_TARGET_VIEW_DESC), \"RTV_DESC size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_VIEW_DESC, Format) == offsetof(D3D11_RENDER_TARGET_VIEW_DESC, Format), \"RTV.Format\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_VIEW_DESC, ViewDimension) == offsetof(D3D11_RENDER_TARGET_VIEW_DESC, ViewDimension), \"RTV.Dim\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_VIEW_DESC, Texture2D) == offsetof(D3D11_RENDER_TARGET_VIEW_DESC, Texture2D), \"RTV.Tex2D\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_VIEW_DESC, Texture2D.MipSlice) == offsetof(D3D11_RENDER_TARGET_VIEW_DESC, Texture2D.MipSlice), \"RTV.Tex2D.MipSlice\");",
            "_Static_assert(sizeof(ASTRA_D3D11_INPUT_ELEMENT_DESC) == sizeof(D3D11_INPUT_ELEMENT_DESC), \"INPUT_ELEMENT_DESC size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_INPUT_ELEMENT_DESC, SemanticName) == offsetof(D3D11_INPUT_ELEMENT_DESC, SemanticName), \"IE.SemanticName\");",
            "_Static_assert(offsetof(ASTRA_D3D11_INPUT_ELEMENT_DESC, SemanticIndex) == offsetof(D3D11_INPUT_ELEMENT_DESC, SemanticIndex), \"IE.SemanticIndex\");",
            "_Static_assert(offsetof(ASTRA_D3D11_INPUT_ELEMENT_DESC, Format) == offsetof(D3D11_INPUT_ELEMENT_DESC, Format), \"IE.Format\");",
            "_Static_assert(offsetof(ASTRA_D3D11_INPUT_ELEMENT_DESC, InputSlot) == offsetof(D3D11_INPUT_ELEMENT_DESC, InputSlot), \"IE.InputSlot\");",
            "_Static_assert(offsetof(ASTRA_D3D11_INPUT_ELEMENT_DESC, AlignedByteOffset) == offsetof(D3D11_INPUT_ELEMENT_DESC, AlignedByteOffset), \"IE.Offset\");",
            "_Static_assert(offsetof(ASTRA_D3D11_INPUT_ELEMENT_DESC, InputSlotClass) == offsetof(D3D11_INPUT_ELEMENT_DESC, InputSlotClass), \"IE.Class\");",
            "_Static_assert(offsetof(ASTRA_D3D11_INPUT_ELEMENT_DESC, InstanceDataStepRate) == offsetof(D3D11_INPUT_ELEMENT_DESC, InstanceDataStepRate), \"IE.StepRate\");",
            "_Static_assert(sizeof(ASTRA_D3D11_RENDER_TARGET_BLEND_DESC) == sizeof(D3D11_RENDER_TARGET_BLEND_DESC), \"RT_BLEND_DESC size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_BLEND_DESC, BlendEnable) == offsetof(D3D11_RENDER_TARGET_BLEND_DESC, BlendEnable), \"RTB.Enable\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_BLEND_DESC, SrcBlend) == offsetof(D3D11_RENDER_TARGET_BLEND_DESC, SrcBlend), \"RTB.Src\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_BLEND_DESC, DestBlend) == offsetof(D3D11_RENDER_TARGET_BLEND_DESC, DestBlend), \"RTB.Dest\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_BLEND_DESC, BlendOp) == offsetof(D3D11_RENDER_TARGET_BLEND_DESC, BlendOp), \"RTB.Op\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_BLEND_DESC, SrcBlendAlpha) == offsetof(D3D11_RENDER_TARGET_BLEND_DESC, SrcBlendAlpha), \"RTB.SrcA\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_BLEND_DESC, DestBlendAlpha) == offsetof(D3D11_RENDER_TARGET_BLEND_DESC, DestBlendAlpha), \"RTB.DestA\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_BLEND_DESC, BlendOpAlpha) == offsetof(D3D11_RENDER_TARGET_BLEND_DESC, BlendOpAlpha), \"RTB.OpA\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RENDER_TARGET_BLEND_DESC, RenderTargetWriteMask) == offsetof(D3D11_RENDER_TARGET_BLEND_DESC, RenderTargetWriteMask), \"RTB.Mask\");",
            "_Static_assert(sizeof(ASTRA_D3D11_BLEND_DESC) == sizeof(D3D11_BLEND_DESC), \"BLEND_DESC size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BLEND_DESC, AlphaToCoverageEnable) == offsetof(D3D11_BLEND_DESC, AlphaToCoverageEnable), \"BL.A2C\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BLEND_DESC, IndependentBlendEnable) == offsetof(D3D11_BLEND_DESC, IndependentBlendEnable), \"BL.Indep\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BLEND_DESC, RenderTarget) == offsetof(D3D11_BLEND_DESC, RenderTarget), \"BL.RT\");",
            "_Static_assert(sizeof(ASTRA_D3D11_RASTERIZER_DESC) == sizeof(D3D11_RASTERIZER_DESC), \"RASTERIZER_DESC size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RASTERIZER_DESC, FillMode) == offsetof(D3D11_RASTERIZER_DESC, FillMode), \"RS.Fill\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RASTERIZER_DESC, CullMode) == offsetof(D3D11_RASTERIZER_DESC, CullMode), \"RS.Cull\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RASTERIZER_DESC, FrontCounterClockwise) == offsetof(D3D11_RASTERIZER_DESC, FrontCounterClockwise), \"RS.CCW\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RASTERIZER_DESC, DepthBias) == offsetof(D3D11_RASTERIZER_DESC, DepthBias), \"RS.Bias\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RASTERIZER_DESC, DepthBiasClamp) == offsetof(D3D11_RASTERIZER_DESC, DepthBiasClamp), \"RS.Clamp\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RASTERIZER_DESC, SlopeScaledDepthBias) == offsetof(D3D11_RASTERIZER_DESC, SlopeScaledDepthBias), \"RS.Slope\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RASTERIZER_DESC, DepthClipEnable) == offsetof(D3D11_RASTERIZER_DESC, DepthClipEnable), \"RS.DepthClip\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RASTERIZER_DESC, ScissorEnable) == offsetof(D3D11_RASTERIZER_DESC, ScissorEnable), \"RS.Scissor\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RASTERIZER_DESC, MultisampleEnable) == offsetof(D3D11_RASTERIZER_DESC, MultisampleEnable), \"RS.MSAA\");",
            "_Static_assert(offsetof(ASTRA_D3D11_RASTERIZER_DESC, AntialiasedLineEnable) == offsetof(D3D11_RASTERIZER_DESC, AntialiasedLineEnable), \"RS.AA\");",
            "_Static_assert(sizeof(ASTRA_D3D11_SAMPLER_DESC) == sizeof(D3D11_SAMPLER_DESC), \"SAMPLER_DESC size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SAMPLER_DESC, Filter) == offsetof(D3D11_SAMPLER_DESC, Filter), \"SMP.Filter\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SAMPLER_DESC, AddressU) == offsetof(D3D11_SAMPLER_DESC, AddressU), \"SMP.U\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SAMPLER_DESC, AddressV) == offsetof(D3D11_SAMPLER_DESC, AddressV), \"SMP.V\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SAMPLER_DESC, AddressW) == offsetof(D3D11_SAMPLER_DESC, AddressW), \"SMP.W\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SAMPLER_DESC, MipLODBias) == offsetof(D3D11_SAMPLER_DESC, MipLODBias), \"SMP.Bias\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SAMPLER_DESC, MaxAnisotropy) == offsetof(D3D11_SAMPLER_DESC, MaxAnisotropy), \"SMP.Aniso\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SAMPLER_DESC, ComparisonFunc) == offsetof(D3D11_SAMPLER_DESC, ComparisonFunc), \"SMP.Cmp\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SAMPLER_DESC, BorderColor) == offsetof(D3D11_SAMPLER_DESC, BorderColor), \"SMP.Border\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SAMPLER_DESC, MinLOD) == offsetof(D3D11_SAMPLER_DESC, MinLOD), \"SMP.MinLOD\");",
            "_Static_assert(offsetof(ASTRA_D3D11_SAMPLER_DESC, MaxLOD) == offsetof(D3D11_SAMPLER_DESC, MaxLOD), \"SMP.MaxLOD\");",
            "_Static_assert(sizeof(ASTRA_D3D11_VIEWPORT) == sizeof(D3D11_VIEWPORT), \"VIEWPORT size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_VIEWPORT, TopLeftX) == offsetof(D3D11_VIEWPORT, TopLeftX), \"VP.X\");",
            "_Static_assert(offsetof(ASTRA_D3D11_VIEWPORT, TopLeftY) == offsetof(D3D11_VIEWPORT, TopLeftY), \"VP.Y\");",
            "_Static_assert(offsetof(ASTRA_D3D11_VIEWPORT, Width) == offsetof(D3D11_VIEWPORT, Width), \"VP.W\");",
            "_Static_assert(offsetof(ASTRA_D3D11_VIEWPORT, Height) == offsetof(D3D11_VIEWPORT, Height), \"VP.H\");",
            "_Static_assert(offsetof(ASTRA_D3D11_VIEWPORT, MinDepth) == offsetof(D3D11_VIEWPORT, MinDepth), \"VP.MinD\");",
            "_Static_assert(offsetof(ASTRA_D3D11_VIEWPORT, MaxDepth) == offsetof(D3D11_VIEWPORT, MaxDepth), \"VP.MaxD\");",
            "_Static_assert(sizeof(ASTRA_D3D11_BOX) == sizeof(D3D11_BOX), \"BOX size\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BOX, left) == offsetof(D3D11_BOX, left), \"BOX.left\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BOX, top) == offsetof(D3D11_BOX, top), \"BOX.top\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BOX, front) == offsetof(D3D11_BOX, front), \"BOX.front\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BOX, right) == offsetof(D3D11_BOX, right), \"BOX.right\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BOX, bottom) == offsetof(D3D11_BOX, bottom), \"BOX.bottom\");",
            "_Static_assert(offsetof(ASTRA_D3D11_BOX, back) == offsetof(D3D11_BOX, back), \"BOX.back\");",
            "_Static_assert(ASTRA_D3D11_SDK_VERSION == D3D11_SDK_VERSION, \"SDK_VERSION\");",
            "_Static_assert(ASTRA_D3D_FEATURE_LEVEL_11_0 == D3D_FEATURE_LEVEL_11_0, \"FL 11_0\");",
            "_Static_assert(ASTRA_DXGI_ERROR_DEVICE_REMOVED == DXGI_ERROR_DEVICE_REMOVED, \"DEVICE_REMOVED\");",
            "_Static_assert(ASTRA_DXGI_ERROR_DEVICE_RESET == DXGI_ERROR_DEVICE_RESET, \"DEVICE_RESET\");",
        ]
        for iface, mlist in sorted(by_iface.items()):
            for mname in mlist:
                checks.append(
                    f'_Static_assert(offsetof(ASTRA_{iface}Vtbl, {mname}) == offsetof({iface}Vtbl, {mname}), '
                    f'"{iface}::{mname} vtable slot mismatch");'
                )
        checks.append("int main(void) {")
        for idx, iface in enumerate(sorted(by_iface), 1):
            checks.append(f"    if (memcmp(&ASTRA_IID_{iface}, &IID_{iface}, 16) != 0) return {idx};")
        checks.append("    return 0;")
        checks.append("}")

        with tempfile.TemporaryDirectory() as tmp_str:
            tmp = Path(tmp_str)
            src = tmp / "abi_check.c"
            exe = tmp / "abi_check.exe"
            src.write_text("\n".join(checks) + "\n", encoding="utf-8")
            res_cc = _run_kill_tree([str(_pinned_cc()), "-std=c11", "-Wall", "-Wextra", "-Werror", str(src), "-o", str(exe)])
            self.assertEqual(res_cc.returncode, 0, res_cc.stderr + res_cc.stdout)
            if _windows_host_available():
                res_run = _run_kill_tree([str(exe)], timeout=30)
                self.assertEqual(res_run.returncode, 0, f"IID verification failed rc={res_run.returncode}: {res_run.stderr}{res_run.stdout}")

    def test_standalone_header_unlisted_method_refusal_and_separate_tu_warp(self):
        cc = str(_pinned_cc())
        freestanding_inc = str(_clang_builtin_include_dir())
        d3d_h = (ROOT / "src/gpu/astra_d3d.h").as_posix()

        with tempfile.TemporaryDirectory() as tmp_str:
            tmp = Path(tmp_str)

            # 1. Standalone compile with -nostdinc + Clang freestanding headers ONLY (zero Windows SDK headers).
            standalone = tmp / "standalone.c"
            standalone.write_text(
                f'#include "{d3d_h}"\n'
                'ASTRA_D3D_HRESULT probe_listed(ASTRA_ID3D11Device *dev, ASTRA_ID3D11DeviceContext *ctx) {\n'
                '    ASTRA_ID3D11DeviceContext_ClearState(ctx);\n'
                '    return ASTRA_ID3D11Device_GetDeviceRemovedReason(dev);\n'
                '}\n',
                encoding="utf-8",
            )
            res_sa = _run_kill_tree([cc, "-std=c11", "-nostdinc", "-isystem", freestanding_inc, "-c", str(standalone), "-o", str(tmp / "standalone.o")])
            self.assertEqual(res_sa.returncode, 0, res_sa.stderr + res_sa.stdout)

            # 2. Unlisted methods fail to compile.
            for label, code in (
                ("CreateGeometryShader", f'#include "{d3d_h}"\nvoid bad(ASTRA_ID3D11Device *d) {{ d->lpVtbl->CreateGeometryShader(d, 0, 0, 0, 0); }}\n'),
                ("Dispatch", f'#include "{d3d_h}"\nvoid bad(ASTRA_ID3D11DeviceContext *c) {{ c->lpVtbl->Dispatch(c, 1, 1, 1); }}\n'),
            ):
                bad_c = tmp / f"bad_{label}.c"
                bad_c.write_text(code, encoding="utf-8")
                res_bad = _run_kill_tree([cc, "-std=c11", "-nostdinc", "-isystem", freestanding_inc, "-c", str(bad_c), "-o", str(tmp / f"bad_{label}.o")])
                self.assertNotEqual(res_bad.returncode, 0, f"unlisted method {label} unexpectedly compiled")

            # 3. Dropping CreateBuffer from tiers.json and regenerating astra_d3d.h makes CreateBuffer fail to compile.
            raw_tiers = json.loads((ROOT / "abi/tiers.json").read_text(encoding="utf-8"))
            raw_tiers["tiers"][6]["methods"]["ID3D11Device"].remove("CreateBuffer")
            mut_tiers = tmp / "tiers_no_cb.json"
            mut_tiers.write_text(json.dumps(raw_tiers, indent=2) + "\n", encoding="utf-8")
            mut_h = tmp / "astra_d3d_no_cb.h"
            by_iface, res_pairs = gen_imports.collect_gpu_contract(mut_tiers)
            gen_imports.write_d3d_header(by_iface, res_pairs, mut_h)
            use_cb = tmp / "use_cb.c"
            use_cb.write_text(
                f'#include "{mut_h.as_posix()}"\n'
                'ASTRA_D3D_HRESULT f(ASTRA_ID3D11Device *d) { return ASTRA_ID3D11Device_CreateBuffer(d, 0, 0, 0); }\n',
                encoding="utf-8",
            )
            res_cb = _run_kill_tree([cc, "-std=c11", "-nostdinc", "-isystem", freestanding_inc, "-c", str(use_cb), "-o", str(tmp / "use_cb.o")])
            self.assertNotEqual(res_cb.returncode, 0, "dropped CreateBuffer unexpectedly compiled")

            # 3b. Removing an interface's sole listed method (ID3D11Buffer) while keeping ID3D11Device::CreateBuffer
            # still produces a syntactically valid header with opaque forward-declared ASTRA_ID3D11Buffer (P2 #4).
            raw_no_buf = json.loads((ROOT / "abi/tiers.json").read_text(encoding="utf-8"))
            del raw_no_buf["tiers"][6]["methods"]["ID3D11Buffer"]
            t_no_buf = tmp / "tiers_no_buf.json"
            t_no_buf.write_text(json.dumps(raw_no_buf, indent=2) + "\n", encoding="utf-8")
            h_no_buf = tmp / "astra_d3d_no_buf.h"
            bi_nb, rp_nb = gen_imports.collect_gpu_contract(t_no_buf)
            gen_imports.write_d3d_header(bi_nb, rp_nb, h_no_buf)
            use_nb = tmp / "use_nb.c"
            use_nb.write_text(f'#include "{h_no_buf.as_posix()}"\nint ok(void) {{ return 0; }}\n', encoding="utf-8")
            res_nb = _run_kill_tree([cc, "-std=c11", "-nostdinc", "-isystem", freestanding_inc, "-c", str(use_nb), "-o", str(tmp / "use_nb.o")])
            self.assertEqual(res_nb.returncode, 0, res_nb.stderr + res_nb.stdout)

            # 4. Separate-TU WARP proof with compatible cross-TU signature (P3 #8) and single-evaluation
            # receiver check on static inline wrappers (P2 #6).
            warp_use = tmp / "warp_use.c"
            warp_use.write_text(
                f'#include "{d3d_h}"\n'
                'static int g_eval_count = 0;\n'
                'static ASTRA_ID3D11Device *take_once(ASTRA_ID3D11Device *d) { g_eval_count++; return d; }\n'
                'int run_warp_via_generated_header(void (*raw_create_fn)(void)) {\n'
                '    PFN_astra_D3D11CreateDevice create_fn = (PFN_astra_D3D11CreateDevice)raw_create_fn;\n'
                '    uint32_t want = ASTRA_D3D_FEATURE_LEVEL_11_0;\n'
                '    uint32_t got = 0;\n'
                '    ASTRA_ID3D11Device *dev = 0;\n'
                '    ASTRA_ID3D11DeviceContext *ctx = 0;\n'
                '    ASTRA_D3D_HRESULT hr = create_fn(0, ASTRA_D3D_DRIVER_TYPE_WARP, 0, 0, &want, 1, ASTRA_D3D11_SDK_VERSION, &dev, &got, &ctx);\n'
                '    if (ASTRA_D3D_FAILED(hr) || !dev || !ctx) return 10;\n'
                '    if (got != ASTRA_D3D_FEATURE_LEVEL_11_0) { ASTRA_ID3D11DeviceContext_Release(ctx); ASTRA_ID3D11Device_Release(dev); return 11; }\n'
                '    ASTRA_D3D_HRESULT rem = ASTRA_ID3D11Device_GetDeviceRemovedReason(dev);\n'
                '    ASTRA_ID3D11DeviceContext_Release(ctx);\n'
                '    ASTRA_ID3D11Device_Release(take_once(dev));\n'
                '    if (g_eval_count != 1) return 13;\n'
                '    return (rem == ASTRA_D3D_S_OK) ? 0 : 12;\n'
                '}\n',
                encoding="utf-8",
            )
            warp_use_o = tmp / "warp_use.o"
            r_wu = _run_kill_tree([cc, "-std=c11", "-nostdinc", "-isystem", freestanding_inc, "-c", str(warp_use), "-o", str(warp_use_o)])
            self.assertEqual(r_wu.returncode, 0, r_wu.stderr + r_wu.stdout)

            warp_main = tmp / "warp_main.c"
            warp_main.write_text(
                '#include <windows.h>\n'
                'extern int run_warp_via_generated_header(void (*raw_create_fn)(void));\n'
                'int main(void) {\n'
                '    HMODULE mod = LoadLibraryW(L"d3d11.dll");\n'
                '    if (!mod) return 2;\n'
                '    void (*fn)(void) = (void (*)(void))GetProcAddress(mod, "D3D11CreateDevice");\n'
                '    if (!fn) return 3;\n'
                '    int rc = run_warp_via_generated_header(fn);\n'
                '    FreeLibrary(mod);\n'
                '    return rc;\n'
                '}\n',
                encoding="utf-8",
            )
            warp_exe = tmp / "warp_sep_tu.exe"
            r_link = _run_kill_tree([cc, "-O2", str(warp_main), str(warp_use_o), "-o", str(warp_exe)])
            self.assertEqual(r_link.returncode, 0, r_link.stderr + r_link.stdout)
            if _windows_host_available():
                r_run = _run_kill_tree([str(warp_exe)], timeout=30)
                self.assertEqual(r_run.returncode, 0, f"separate-TU WARP failed rc={r_run.returncode}: {r_run.stderr}{r_run.stdout}")

    def test_check_parts_enforces_astra_d3d_h_and_d3d_sdk_header_boundaries(self):
        with tempfile.TemporaryDirectory() as tmp_str:
            tmp = Path(tmp_str)

            def make_mini_repo(name):
                repo = tmp / name
                for sub in ("include", "src/gpu", "ui", "parts/demo", "samples/demo"):
                    (repo / sub).mkdir(parents=True)
                shutil.copy2(ROOT / "src/gpu/astra_d3d.h", repo / "src/gpu/astra_d3d.h")
                (repo / "parts/demo/demo.h").write_text("#pragma once\n", encoding="utf-8")
                (repo / "parts/demo/demo.c").write_text('#include "demo.h"\n', encoding="utf-8")
                (repo / "src/win_base.c").write_text("int win_base_dummy(void) { return 0; }\n", encoding="utf-8")
                manifest = {
                    "windows_layer": ["src/win_base.c"],
                    "parts": [{"name": "demo", "folder": "parts/demo", "sources": ["parts/demo/demo.c"], "depends": [], "portable": True}],
                }
                (repo / "parts.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
                return repo

            # 1. Including astra_d3d.h outside src/gpu/ fails in parts/, ui/, src/, include/, and samples/.
            for label, rel, inc in (
                ("parts", "parts/demo/demo.c", '#include "../../src/gpu/astra_d3d.h"\n'),
                ("ui", "ui/bad.c", '#include "../src/gpu/astra_d3d.h"\n'),
                ("src_other", "src/other.c", '#include "gpu/astra_d3d.h"\n'),
                ("include", "include/bad.h", '#include "../src/gpu/astra_d3d.h"\n'),
                ("samples", "samples/demo/main.c", '#include "../../src/gpu/astra_d3d.h"\n'),
                ("samples_import", "samples/demo/main.c", '#import "../../src/gpu/astra_d3d.h"\n'),
                ("samples_bom_import", "samples/demo/main.c", '\ufeff#import "../../src/gpu/astra_d3d.h"\n'),
                ("samples_digraph", "samples/demo/main.c", '%:include "../../src/gpu/astra_d3d.h"\n'),
                ("samples_trigraph", "samples/demo/main.c", '??=include "../../src/gpu/astra_d3d.h"\n'),
                ("samples_trigraph_splice", "samples/demo/main.c", '??=in??/\nclude "../../src/gpu/astra_d3d.h"\n'),
                ("samples_ws_splice", "samples/demo/main.c", '#in\\   \nclude "../../src/gpu/astra_d3d.h"\n'),
                ("samples_warning_quote", "samples/demo/main.c", "#warning don't\n#include \"../../src/gpu/astra_d3d.h\"\n"),
                ("samples_commented_dir", "samples/demo/main.c", '/* a */ # /* b */ include /* c */ "../../src/gpu/astra_d3d.h"\n'),
                ("samples_multiline_comment_dir", "samples/demo/main.c", '# /* header\n */ include /* path\n */ "../../src/gpu/astra_d3d.h"\n'),
                ("samples_spliced_comment_dir", "samples/demo/main.c", '/\\\n* comment\n*\\\n/ #include "../../src/gpu/astra_d3d.h"\n'),
                ("samples_c11_macro_R_not_raw_string", "samples/demo/main.c", '#define R\nconst char *s = R"(example";\n#include "../../src/gpu/astra_d3d.h"\n'),
                ("samples_cxx23_comment_trigraph_no_splice", "samples/demo/main.cpp", '// comment ??/\n#include "../../src/gpu/astra_d3d.h"\n'),
            ):
                repo = make_mini_repo(f"out_{label}")
                (repo / rel).write_text(inc, encoding="utf-8")
                with self.assertRaises(check_parts.PartsError, msg=f"{label} should fail") as ctx:
                    check_parts.check_parts(repo / "parts.json")
                self.assertIn(rel, str(ctx.exception))

            # 1b. Outside source reaching astra_d3d.h transitively through a src/gpu/ helper header fails with exact file:line.
            repo_trans = make_mini_repo("out_trans_helper")
            (repo_trans / "src/gpu/helper.h").write_text("/* line 1 */\n#include \"astra_d3d.h\"\n", encoding="utf-8")
            (repo_trans / "samples/demo/main.c").write_text('#include "../../src/gpu/helper.h"\n', encoding="utf-8")
            with self.assertRaises(check_parts.PartsError) as ctx:
                check_parts.check_parts(repo_trans / "parts.json")
            self.assertIn("src/gpu/helper.h:2:", str(ctx.exception))
            self.assertIn("samples/demo/main.c", str(ctx.exception))

            # 2. Computed #include GPU_HEADER in samples/ and src/ fails with file and physical line (P2 #4).
            for label, rel in (("samples", "samples/demo/main.c"), ("src", "src/other.c")):
                repo = make_mini_repo(f"comp_{label}")
                (repo / rel).write_text("/* line 1 */\n#define GPU_HEADER \"gpu/astra_d3d.h\"\n#include GPU_HEADER\n", encoding="utf-8")
                with self.assertRaises(check_parts.PartsError) as ctx:
                    check_parts.check_parts(repo / "parts.json")
                self.assertIn(f"{rel}:3:", str(ctx.exception))

            # 3. Declared vs undeclared src/gpu/probe.c reaching astra_d3d.h via private helper header (P1 #2).
            repo_undecl = make_mini_repo("gpu_undecl")
            (repo_undecl / "src/gpu/helper.h").write_text('#include "astra_d3d.h"\n', encoding="utf-8")
            (repo_undecl / "src/gpu/probe.c").write_text('#include "helper.h"\n', encoding="utf-8")
            with self.assertRaises(check_parts.PartsError) as ctx:
                check_parts.check_parts(repo_undecl / "parts.json")
            self.assertIn("src/gpu/probe.c", str(ctx.exception))

            repo_decl = make_mini_repo("gpu_decl")
            (repo_decl / "src/gpu/helper.h").write_text('#include "astra_d3d.h"\n', encoding="utf-8")
            (repo_decl / "src/gpu/probe.c").write_text('#include "helper.h"\n', encoding="utf-8")
            m_decl = json.loads((repo_decl / "parts.json").read_text(encoding="utf-8"))
            m_decl["windows_layer"] = ["src/gpu/probe.c"]
            (repo_decl / "parts.json").write_text(json.dumps(m_decl, indent=2) + "\n", encoding="utf-8")
            check_parts.check_parts(repo_decl / "parts.json")

            # 4. Declared src/gpu/ source including or importing <d3d11.h> or <unknwnbase.h> (direct or via helper) fails.
            for label, helper_inc, src_inc, needle in (
                ("direct", "", "#include <d3d11.h>\nvoid f(ID3D11DeviceContext *c) { c->lpVtbl->Dispatch(c,1,1,1); }\n", "d3d11.h"),
                ("import", "", "#import <d3d11.h>\nvoid f(ID3D11DeviceContext *c) { c->lpVtbl->Dispatch(c,1,1,1); }\n", "d3d11.h"),
                ("bom_import", "", "\ufeff#import <d3d11.h>\nvoid f(ID3D11DeviceContext *c) { c->lpVtbl->Dispatch(c,1,1,1); }\n", "d3d11.h"),
                ("trigraph_splice", "", "#in??/\nclude <d3d11.h>\nvoid f(ID3D11DeviceContext *c) { c->lpVtbl->Dispatch(c,1,1,1); }\n", "d3d11.h"),
                ("multiline_comment_inc", "", "# /* select\n */ include <d3d11.h>\nvoid f(ID3D11DeviceContext *c) { c->lpVtbl->Dispatch(c,1,1,1); }\n", "d3d11.h"),
                ("digraph_import", "", "%:import <d3d11.h>\nvoid f(ID3D11DeviceContext *c) { c->lpVtbl->Dispatch(c,1,1,1); }\n", "d3d11.h"),
                ("helper", "#include <d3d11.h>\n", '#include "helper.h"\n', "d3d11.h"),
                ("unknwnbase", "", "#include <unknwnbase.h>\n", "unknwnbase.h"),
            ):
                repo_sdk = make_mini_repo(f"gpu_sdk_{label}")
                if helper_inc:
                    (repo_sdk / "src/gpu/helper.h").write_text(helper_inc, encoding="utf-8")
                (repo_sdk / "src/gpu/gpu_win.c").write_text(src_inc, encoding="utf-8")
                m_sdk = json.loads((repo_sdk / "parts.json").read_text(encoding="utf-8"))
                m_sdk["windows_layer"] = ["src/gpu/gpu_win.c"]
                (repo_sdk / "parts.json").write_text(json.dumps(m_sdk, indent=2) + "\n", encoding="utf-8")
                with self.assertRaises(check_parts.PartsError) as ctx:
                    check_parts.check_parts(repo_sdk / "parts.json")
                self.assertIn(needle, str(ctx.exception))

            # 5. Multiline C++ raw string literals (including spliced opener and false spliced terminators) and
            # C++ digit separators before block comments are NOT treated as include directives.
            repo_raw = make_mini_repo("cpp_raw_string")
            (repo_raw / "samples/demo/doc.cpp").write_text(
                'const char *example = R"doc(\n)do\\\nc"\n#include <d3d11.h>\n#include "../../src/gpu/astra_d3d.h"\n)doc";\n'
                'const char *spliced = R\\\n"(\n#include "../../src/gpu/astra_d3d.h"\n)";\n'
                'int count = 1\'000; /* Example to avoid:\n#include "../../src/gpu/astra_d3d.h"\n*/\n',
                encoding="utf-8",
            )
            check_parts.check_parts(repo_raw / "parts.json")


class OpaqueWindowBoundary(unittest.TestCase):
    def test_window_header_opaque_c11_cxx23_and_planted_native_refusal(self):
        # 1. Production include/ passes the build's public window header check.
        check_parts.check_public_window_header(ROOT)

        # 2. Planting native, cursor, HWND, or a full struct astra_window_state definition fails the same check.
        with tempfile.TemporaryDirectory() as tmp_str:
            tmp = Path(tmp_str)
            orig_win_h = (ROOT / "include/astra-os/window.h").read_text(encoding="utf-8")

            def make_inc(name, win_text, extra=None):
                repo = tmp / name
                (repo / "include/astra").mkdir(parents=True)
                (repo / "include/astra-os/window.h").write_text(win_text, encoding="utf-8")
                if extra:
                    for rel, body in extra.items():
                        p = repo / rel
                        p.parent.mkdir(parents=True, exist_ok=True)
                        p.write_text(body, encoding="utf-8")
                return repo

            bad_native = orig_win_h.replace(
                "struct astra_window_state *state;",
                "struct astra_window_state *state;\n    void *native;",
            )
            with self.assertRaises(check_parts.PartsError):
                check_parts.check_public_window_header(make_inc("planted_native", bad_native))

            bad_native_comma = orig_win_h.replace(
                "void *user;",
                "void *native, *user;",
            )
            with self.assertRaises(check_parts.PartsError):
                check_parts.check_public_window_header(make_inc("planted_native_comma", bad_native_comma))

            bad_cursor = orig_win_h.replace(
                "struct astra_window_state *state;",
                "struct astra_window_state *state;\n    void *cursor;",
            )
            with self.assertRaises(check_parts.PartsError):
                check_parts.check_public_window_header(make_inc("planted_cursor", bad_cursor))

            bad_cursor_comma = orig_win_h.replace(
                "void *user;",
                "void *cursor, *user;",
            )
            with self.assertRaises(check_parts.PartsError):
                check_parts.check_public_window_header(make_inc("planted_cursor_comma", bad_cursor_comma))

            bad_def = orig_win_h.replace(
                "struct astra_window_state;",
                "struct astra_window_state { int leaked; };",
            )
            with self.assertRaises(check_parts.PartsError):
                check_parts.check_public_window_header(make_inc("planted_def", bad_def))

            with self.assertRaises(check_parts.PartsError):
                check_parts.check_public_window_header(
                    make_inc("planted_hwnd", orig_win_h, {"include/astra-os/other.h": "typedef HWND bad_h;\n"})
                )

            # 3. Consumer TU compiles by-value astra_window in C11 and C++23, links C++23 against C impl,
            #    and refuses sizeof(*w.state) because astra_window_state is opaque.
            cc = str(_pinned_cc())
            cxx = str(Path(cc).with_name(Path(cc).name.replace("clang", "clang++")))
            c_ok = tmp / "consumer.c"
            c_ok.write_text(
                '#include <astra-os/window.h>\n'
                'static void p(astra_window *w, astra_canvas *c) { (void)w; (void)c; }\n'
                'static bool e(astra_window *w, const astra_event *ev) { (void)w; (void)ev; return false; }\n'
                'int use_win(void) {\n'
                '    astra_window w = {.title = L"C", .width = 160, .height = 100, .user = 0, .paint = p, .event = e};\n'
                '    return w.state == 0 ? 0 : 1;\n'
                '}\n',
                encoding="utf-8",
            )
            r_c = _run_kill_tree([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'include'}", "-fsyntax-only", str(c_ok)])
            self.assertEqual(r_c.returncode, 0, r_c.stderr + r_c.stdout)

            c_opaque = tmp / "opaque_fail.c"
            c_opaque.write_text(
                '#include <astra-os/window.h>\n'
                'size_t bad(astra_window *w) { return sizeof(*w->state); }\n',
                encoding="utf-8",
            )
            r_op = _run_kill_tree([cc, "-std=c11", f"-I{ROOT / 'include'}", "-fsyntax-only", str(c_opaque)])
            self.assertNotEqual(r_op.returncode, 0, "sizeof(*w->state) must fail for opaque astra_window_state")

            # Compile C++23 caller and link against compiled C src/window.c + src/host.c to verify extern "C" linkage.
            win_flags = ["-DWIN32_LEAN_AND_MEAN", "-D_WIN32_WINNT=0x0A00", "-DNTDDI_VERSION=0x0A000002"]
            win_obj = tmp / "window.o"
            app_obj = tmp / "appearance.o"
            ptr_obj = tmp / "pointer.o"
            popup_obj = tmp / "popup.o"
            ui_popup_obj = tmp / "ui_popup.o"
            host_obj = tmp / "host.o"
            accent_obj = tmp / "accent.o"
            theme_obj = tmp / "theme.o"
            theme_data_obj = tmp / "theme_data.o"
            r_w = _run_kill_tree([cc, "-std=c11", "-O2", *win_flags, f"-I{ROOT / 'include'}", "-c", str(ROOT / "src/window.c"), "-o", str(win_obj)])
            self.assertEqual(r_w.returncode, 0, r_w.stderr + r_w.stdout)
            r_ap = _run_kill_tree([cc, "-std=c11", "-O2", *win_flags, f"-I{ROOT / 'include'}", f"-I{ROOT / 'ui'}", "-c", str(ROOT / "src/appearance.c"), "-o", str(app_obj)])
            self.assertEqual(r_ap.returncode, 0, r_ap.stderr + r_ap.stdout)
            r_pt = _run_kill_tree([cc, "-std=c11", "-O2", *win_flags, f"-I{ROOT / 'include'}", f"-I{ROOT / 'ui'}", "-c", str(ROOT / "src/pointer.c"), "-o", str(ptr_obj)])
            self.assertEqual(r_pt.returncode, 0, r_pt.stderr + r_pt.stdout)
            r_p = _run_kill_tree([cc, "-std=c11", "-O2", *win_flags, f"-I{ROOT / 'include'}", f"-I{ROOT / 'ui'}", "-c", str(ROOT / "src/popup.c"), "-o", str(popup_obj)])
            self.assertEqual(r_p.returncode, 0, r_p.stderr + r_p.stdout)
            r_up = _run_kill_tree([cc, "-std=c11", "-O2", f"-I{ROOT / 'ui'}", "-c", str(ROOT / "ui/popup.c"), "-o", str(ui_popup_obj)])
            self.assertEqual(r_up.returncode, 0, r_up.stderr + r_up.stdout)
            r_h = _run_kill_tree([cc, "-std=c11", "-O2", *win_flags, f"-I{ROOT / 'include'}", f"-I{ROOT / 'ui'}", "-c", str(ROOT / "src/host.c"), "-o", str(host_obj)])
            self.assertEqual(r_h.returncode, 0, r_h.stderr + r_h.stdout)
            r_a = _run_kill_tree([cc, "-std=c11", "-O2", f"-I{ROOT / 'ui'}", "-c", str(ROOT / "ui/accent.c"), "-o", str(accent_obj)])
            self.assertEqual(r_a.returncode, 0, r_a.stderr + r_a.stdout)
            r_t = _run_kill_tree([cc, "-std=c11", "-O2", f"-I{ROOT / 'ui'}", "-c", str(ROOT / "ui/theme.c"), "-o", str(theme_obj)])
            self.assertEqual(r_t.returncode, 0, r_t.stderr + r_t.stdout)
            r_td = _run_kill_tree([cc, "-std=c11", "-O2", f"-I{ROOT / 'ui'}", "-c", str(ROOT / "ui/theme_data.c"), "-o", str(theme_data_obj)])
            self.assertEqual(r_td.returncode, 0, r_td.stderr + r_td.stdout)
            cpp_ok = tmp / "consumer.cpp"
            cpp_ok.write_text(
                '#include <astra-os/window.h>\n'
                'static void p(astra_window *w, astra_canvas *c) { (void)w; (void)c; }\n'
                'int main() {\n'
                '    astra_window w = {.title = L"C++", .width = 0, .height = 0, .user = nullptr, .paint = p, .event = nullptr};\n'
                '    if (astra_window_run(&w, true)) return 1;\n'
                '    if (astra_window_last_error(&w) != ASTRA_WINDOW_ERR_INVALID_SIZE) return 2;\n'
                '    if (!astra_window_error_name(astra_window_last_error(&w))) return 3;\n'
                '    if (astra_window_open_count() != 0) return 4;\n'
                '    if (astra_popup_is_open(0u)) return 5;\n'
                '    return 0;\n'
                '}\n',
                encoding="utf-8",
            )
            cpp_exe = tmp / "consumer_cpp.exe"
            r_cpp = _run_kill_tree([cxx, "-std=c++23", "-O2", f"-I{ROOT / 'include'}", str(cpp_ok), str(win_obj), str(app_obj), str(ptr_obj), str(popup_obj), str(ui_popup_obj), str(host_obj), str(accent_obj), str(theme_obj), str(theme_data_obj), "-lgdi32", "-luser32", "-o", str(cpp_exe)])
            self.assertEqual(r_cpp.returncode, 0, r_cpp.stderr + r_cpp.stdout)
            if _windows_host_available():
                r_run = _run_kill_tree([str(cpp_exe)], timeout=30)
                self.assertEqual(r_run.returncode, 0, r_run.stderr + r_run.stdout)

    def test_window_reopen_1000_cycles_no_heap_or_gui_leak(self):
        if not _windows_host_available():
            self.skipTest("needs Windows host")
        cc = str(_pinned_cc())
        with tempfile.TemporaryDirectory() as tmp_str:
            tmp = Path(tmp_str)
            # Compile src/window.c with exact allocation wrappers so every SDK HeapAlloc/HeapFree/VirtualAlloc/VirtualFree
            # is counted with zero tolerance (unaffected by Windows internal process-heap noise).
            wrap_hdr = tmp / "alloc_wrap.h"
            wrap_hdr.write_text(
                '#include <windows.h>\n'
                'LPVOID test_sdk_heap_alloc(HANDLE h, DWORD f, SIZE_T sz);\n'
                'BOOL test_sdk_heap_free(HANDLE h, DWORD f, LPVOID p);\n'
                'LPVOID test_sdk_virt_alloc(LPVOID a, SIZE_T sz, DWORD t, DWORD p);\n'
                'BOOL test_sdk_virt_free(LPVOID a, SIZE_T sz, DWORD t);\n'
                '#define HeapAlloc test_sdk_heap_alloc\n'
                '#define HeapFree test_sdk_heap_free\n'
                '#define VirtualAlloc test_sdk_virt_alloc\n'
                '#define VirtualFree test_sdk_virt_free\n',
                encoding="utf-8",
            )
            win_obj = tmp / "window_wrapped.o"
            r_w = _run_kill_tree([
                cc, "-std=c11", "-O2", "-DWIN32_LEAN_AND_MEAN", "-D_WIN32_WINNT=0x0A00", "-DNTDDI_VERSION=0x0A000002",
                f"-I{ROOT / 'include'}", "-include", str(wrap_hdr),
                "-c", str(ROOT / "src/window.c"), "-o", str(win_obj),
            ])
            self.assertEqual(r_w.returncode, 0, r_w.stderr + r_w.stdout)

            harness = tmp / "reopen_leak_1000.c"
            harness.write_text(
                '#include <astra-os/window.h>\n'
                '#include <windows.h>\n'
                '#include <stdio.h>\n'
                'static long long g_heap_allocs = 0, g_heap_frees = 0, g_heap_live = 0;\n'
                'static long long g_virt_allocs = 0, g_virt_frees = 0, g_virt_live = 0;\n'
                'LPVOID test_sdk_heap_alloc(HANDLE h, DWORD f, SIZE_T sz) {\n'
                '    LPVOID p = HeapAlloc(h, f, sz);\n'
                '    if (p) { g_heap_allocs++; g_heap_live++; }\n'
                '    return p;\n'
                '}\n'
                'BOOL test_sdk_heap_free(HANDLE h, DWORD f, LPVOID p) {\n'
                '    BOOL ok = HeapFree(h, f, p);\n'
                '    if (p && ok) { g_heap_frees++; g_heap_live--; }\n'
                '    return ok;\n'
                '}\n'
                'LPVOID test_sdk_virt_alloc(LPVOID a, SIZE_T sz, DWORD t, DWORD p) {\n'
                '    LPVOID ptr = VirtualAlloc(a, sz, t, p);\n'
                '    if (ptr) { g_virt_allocs++; g_virt_live++; }\n'
                '    return ptr;\n'
                '}\n'
                'BOOL test_sdk_virt_free(LPVOID a, SIZE_T sz, DWORD t) {\n'
                '    BOOL ok = VirtualFree(a, sz, t);\n'
                '    if (a && ok) { g_virt_frees++; g_virt_live--; }\n'
                '    return ok;\n'
                '}\n'
                'static void paint(astra_window *w, astra_canvas *c) {\n'
                '    (void)c;\n'
                '    ++*(int *)w->user;\n'
                '}\n'
                'static HHOOK g_cbt_hook = NULL;\n'
                'static LRESULT CALLBACK deny_create_cbt(int code, WPARAM wp, LPARAM lp) {\n'
                '    if (code == HCBT_CREATEWND) return 1;\n'
                '    return CallNextHookEx(g_cbt_hook, code, wp, lp);\n'
                '}\n'
                'int main(void) {\n'
                '    int frames = 0;\n'
                '    astra_window w = {.title = L"Leak1000", .width = 64, .height = 64, .user = &frames, .paint = paint};\n'
                '    /* Warmup: settle window class registration and one-time system caches. */\n'
                '    if (!astra_window_run(&w, true) || w.state != NULL || frames != 1) return 10;\n'
                '    if (g_heap_live != 0 || g_virt_live != 0) return 11;\n'
                '    HANDLE proc = GetCurrentProcess();\n'
                '    /* Exercise CreateWindowExW failure AFTER HeapAlloc via WH_CBT hook: exact 0 live allocs and retry. */\n'
                '    long long allocs_before_fail = g_heap_allocs;\n'
                '    g_cbt_hook = SetWindowsHookExW(WH_CBT, deny_create_cbt, NULL, GetCurrentThreadId());\n'
                '    if (!g_cbt_hook) return 14;\n'
                '    for (int i = 0; i < 100; i++) {\n'
                '        if (astra_window_run(&w, true)) { UnhookWindowsHookEx(g_cbt_hook); return 15; }\n'
                '        if (w.state != NULL || g_heap_live != 0 || g_virt_live != 0) { UnhookWindowsHookEx(g_cbt_hook); return 16; }\n'
                '    }\n'
                '    UnhookWindowsHookEx(g_cbt_hook);\n'
                '    g_cbt_hook = NULL;\n'
                '    if (g_heap_allocs - allocs_before_fail != 100 || g_heap_live != 0 || g_virt_live != 0) return 18;\n'
                '    if (!astra_window_run(&w, true) || w.state != NULL || frames != 2 || g_heap_live != 0 || g_virt_live != 0) return 19;\n'
                '    /* 1,000 open/paint/close cycles: exact 0 live SDK heap/virtual allocs and exact 0 GDI/USER handle delta. */\n'
                '    long long allocs_before = g_heap_allocs;\n'
                '    DWORD gdi_before = GetGuiResources(proc, GR_GDIOBJECTS);\n'
                '    DWORD user_before = GetGuiResources(proc, GR_USEROBJECTS);\n'
                '    for (int i = 0; i < 1000; i++) {\n'
                '        int prev = frames;\n'
                '        if (!astra_window_run(&w, true)) { printf("run fail at %d\\n", i); return 20; }\n'
                '        if (w.state != NULL) { printf("non-null state at %d\\n", i); return 21; }\n'
                '        if (frames <= prev) { printf("no paint at %d\\n", i); return 22; }\n'
                '        if (g_heap_live != 0 || g_virt_live != 0) { printf("live alloc at %d: heap=%lld virt=%lld\\n", i, g_heap_live, g_virt_live); return 23; }\n'
                '    }\n'
                '    DWORD gdi_after = GetGuiResources(proc, GR_GDIOBJECTS);\n'
                '    DWORD user_after = GetGuiResources(proc, GR_USEROBJECTS);\n'
                '    printf("cycles_allocs=%lld heap_live=%lld virt_live=%lld gdi=%lu->%lu user=%lu->%lu\\n", g_heap_allocs - allocs_before, g_heap_live, g_virt_live, (unsigned long)gdi_before, (unsigned long)gdi_after, (unsigned long)user_before, (unsigned long)user_after);\n'
                '    if (g_heap_allocs - allocs_before != 1000) return 29;\n'
                '    if (g_heap_live != 0 || g_virt_live != 0) return 30;\n'
                '    if (gdi_after != gdi_before) return 31;\n'
                '    if (user_after != user_before) return 32;\n'
                '    /* Warmup icon subsystem once, then 100 repeated per-window icon replacements + clear must leak 0 GDI/USER handles. */\n'
                '    if (!astra_window_open(&w, false)) return 33;\n'
                '    uint32_t ipx[16 * 16];\n'
                '    for (int i = 0; i < 16 * 16; i++) ipx[i] = 0xFF224466u;\n'
                '    if (!astra_window_set_icon_rgba(&w, ipx, 16, 16) || !astra_window_set_icon_rgba(&w, NULL, 0, 0)) return 33;\n'
                '    DWORD gdi_icon_before = GetGuiResources(proc, GR_GDIOBJECTS);\n'
                '    DWORD user_icon_before = GetGuiResources(proc, GR_USEROBJECTS);\n'
                '    for (int i = 0; i < 100; i++) {\n'
                '        ipx[0] = 0xFF000000u | (uint32_t)(i * 17);\n'
                '        if (!astra_window_set_icon_rgba(&w, ipx, 16, 16)) return 34;\n'
                '    }\n'
                '    if (!astra_window_set_icon_rgba(&w, NULL, 0, 0)) return 35;\n'
                '    DWORD gdi_icon_after = GetGuiResources(proc, GR_GDIOBJECTS);\n'
                '    DWORD user_icon_after = GetGuiResources(proc, GR_USEROBJECTS);\n'
                '    if (!astra_window_close(&w)) return 36;\n'
                '    if (gdi_icon_after != gdi_icon_before) return 37;\n'
                '    if (user_icon_after != user_icon_before) return 38;\n'
                '    if (g_heap_live != 0 || g_virt_live != 0) return 39;\n'
                '    return 0;\n'
                '}\n',
                encoding="utf-8",
            )
            exe = tmp / "reopen_leak_1000.exe"
            r_build = _run_kill_tree([
                cc, "-std=c11", "-O2", "-DWIN32_LEAN_AND_MEAN", "-D_WIN32_WINNT=0x0A00", "-DNTDDI_VERSION=0x0A000002",
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'ui'}",
                str(harness), str(win_obj), str(ROOT / "src/appearance.c"), str(ROOT / "src/pointer.c"), str(ROOT / "src/popup.c"), str(ROOT / "ui/popup.c"),
                str(ROOT / "src/host.c"), str(ROOT / "ui/accent.c"), str(ROOT / "ui/theme.c"), str(ROOT / "ui/theme_data.c"),
                "-lgdi32", "-luser32", "-o", str(exe),
            ])
            self.assertEqual(r_build.returncode, 0, r_build.stderr + r_build.stdout)
            r_run = _run_kill_tree([str(exe)], timeout=180)
            self.assertEqual(r_run.returncode, 0, f"1000-cycle leak check failed rc={r_run.returncode}: {r_run.stdout}{r_run.stderr}")

    def test_multi_window_popups_errors_frame_and_icons(self):
        if not _windows_host_available():
            self.skipTest("needs Windows host")
        build_dir = Path(os.environ.get("ASTRA_BUILD", ROOT / "build" / bootstrap.host()))
        exe = build_dir / "test" / "test-windows.exe"
        self.assertTrue(exe.is_file(), f"missing {exe}; build test-windows first")
        r_imp = _run_kill_tree([sys.executable, str(ROOT / "tools/check_imports.py"), "--allow-test-build", "--tier", "1", str(exe)], timeout=60)
        self.assertEqual(r_imp.returncode, 0, r_imp.stdout + r_imp.stderr)
        r_run = _run_kill_tree([str(exe)], timeout=120)
        self.assertEqual(r_run.returncode, 0, f"test-windows failed rc={r_run.returncode}: {r_run.stdout}{r_run.stderr}")
        self.assertIn("test-windows OK", r_run.stdout)


class UntypedPointerMarkers(unittest.TestCase):
    def test_markers_expand_to_nothing_and_headers_compile_standalone_and_both_orders(self):
        cc = str(_pinned_cc())
        cxx = str(Path(cc).with_name(Path(cc).name.replace("clang", "clang++")))
        with tempfile.TemporaryDirectory() as tmp_str:
            tmp = Path(tmp_str)
            # 1. Both ASTRA_MEMORY and ASTRA_CONTEXT expand to nothing in C11 and C++23 (exact line equality).
            probe = tmp / "expand.c"
            probe.write_text("#include <astra-os/base.h>\nIM_MEMORY int a;\nIM_CONTEXT int b;\n", encoding="utf-8")
            for lang, compiler, std in (("c", cc, "-std=c11"), ("c++", cxx, "-std=c++23")):
                r = _run_kill_tree([compiler, std, "-E", "-P", "-x", lang, f"-I{ROOT / 'include'}", str(probe)], timeout=30)
                self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
                non_empty = [ln.strip() for ln in r.stdout.splitlines() if ln.strip()]
                self.assertEqual(non_empty[-2:], ["int a;", "int b;"], f"non-empty macro expansion in {lang}: {non_empty[-4:]}")

            # 2. Standalone and both include orders (base.h before part, part before base.h) compile warning-free.
            part_specs = [
                ("png", "png.h", [f"-I{ROOT / 'parts/png'}", f"-I{ROOT / 'parts/deflate'}", f"-I{ROOT / 'parts/image'}"]),
                ("host", "host.h", [f"-I{ROOT / 'ui'}"]),
                ("unicode", "unicode.h", [f"-I{ROOT / 'parts/unicode'}"]),
            ]
            for pname, hdr, pflags in part_specs:
                arrangements = [
                    ("standalone", pflags, f'#include "{hdr}"\n'),
                    ("after_base", [f"-I{ROOT / 'include'}", *pflags], f'#include <astra-os/base.h>\n#include "{hdr}"\n'),
                    ("before_base", [f"-I{ROOT / 'include'}", *pflags], f'#include "{hdr}"\n#include <astra-os/base.h>\n'),
                ]
                for arr_name, inc_flags, src_text in arrangements:
                    f = tmp / f"{pname}_{arr_name}.c"
                    f.write_text(src_text + "int ok(void) { return 0; }\n", encoding="utf-8")
                    for lang, compiler, std in (("c", cc, "-std=c11"), ("c++", cxx, "-std=c++23")):
                        r = _run_kill_tree([compiler, std, "-Wall", "-Wextra", "-Werror", "-x", lang, *inc_flags, "-fsyntax-only", str(f)], timeout=30)
                        self.assertEqual(r.returncode, 0, f"{pname}_{arr_name} ({lang}) failed: {r.stderr}{r.stdout}")

    def test_exported_headers_marked_and_png_ctx_removal_fails_at_exact_line(self):
        # 1. Production repo passes check_untyped_pointer_markers.
        check_parts.check_untyped_pointer_markers(ROOT)

        # 2. Removing ASTRA_CONTEXT from ctx in parts/png/png.h (while ASTRA_MEMORY remains on the same line) fails at exact line.
        with tempfile.TemporaryDirectory() as tmp_str:
            tmp = Path(tmp_str)
            png_dir = tmp / "parts/png"
            png_dir.mkdir(parents=True)
            orig = (ROOT / "parts/png/png.h").read_text(encoding="utf-8")
            mutated = orig.replace(
                "ASTRA_MEMORY void *(*alloc)(ASTRA_CONTEXT void *ctx, size_t size);",
                "ASTRA_MEMORY void *(*alloc)(void *ctx, size_t size);",
                1,
            )
            self.assertNotEqual(orig, mutated)
            expected_line = next(i for i, ln in enumerate(mutated.splitlines(), 1) if "(*alloc)(void *ctx" in ln)
            (png_dir / "png.h").write_text(mutated, encoding="utf-8")
            with self.assertRaises(check_parts.PartsError) as ctx:
                check_parts.check_untyped_pointer_markers(tmp)
            self.assertIn(f"parts/png/png.h:{expected_line}:", str(ctx.exception))

            # 3. Qualifier-after-void (void const *), wrapped (void\n*), and nested ui/detail/*.h are rejected;
            #    wrapped marked (ASTRA_CONTEXT\nvoid *) and string literal ("void *") are accepted.
            for label, rel, body, exp_line in (
                ("void_const_star", "parts/png/png.h", "void const *astra_probe(void);\n", 1),
                ("void_newline_star", "parts/png/png.h", "void\n*astra_probe(void);\n", 1),
                ("macro_unmarked_void_ptr", "parts/png/png.h", "#define ASTRA_DECLARE_CONTEXT(name) void *name\n", 1),
                ("macro_no_space_after_paren", "parts/png/png.h", "#define DECL(n)void *n\n", 1),
                ("macro_marker_no_bleed", "parts/png/png.h", "#define CTX ASTRA_CONTEXT\nvoid *opaque;\n", 2),
                ("ui_nested_subhdr", "ui/detail/alloc.h", "void *astra_nested(void);\n", 1),
            ):
                case_dir = tmp / label
                p = case_dir / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text(body, encoding="utf-8")
                with self.assertRaises(check_parts.PartsError, msg=f"{label} should fail") as c2:
                    check_parts.check_untyped_pointer_markers(case_dir)
                self.assertIn(f"{rel}:{exp_line}:", str(c2.exception))

            ok_dir = tmp / "valid_multiline_and_literal"
            (ok_dir / "ui/detail").mkdir(parents=True)
            (ok_dir / "ui/detail/ok.h").write_text(
                '#define ASTRA_NOTE "void *"\n'
                '#define ASTRA_DECLARE_CONTEXT(name) ASTRA_CONTEXT void *name\n'
                'ASTRA_CONTEXT\nvoid *astra_wrapped_ok(void);\n'
                'const char *astra_note_str(void) { return "void const *"; }\n',
                encoding="utf-8",
            )
            check_parts.check_untyped_pointer_markers(ok_dir)

    def test_site_publishes_astra_memory_and_astra_context_headings_and_fresh_first_window(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("site_build_mod", ROOT / "tools/site/build.py")
        site_build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(site_build)
        built = Path(os.environ.get("ASTRA_BUILD", ROOT / "build" / bootstrap.host())).resolve()
        site = site_build.Site(ROOT, built, run=False)
        site.assemble(build_examples=False)
        self.assertEqual(site.faults, [], "\n".join(site.faults))
        base_html = site.files["docs/api-base.html"]
        for sym in ("ASTRA_MEMORY", "ASTRA_CONTEXT"):
            m = re.search(rf'<section class="fn"><h2 id="{sym}">.*?</section>', base_html, re.S)
            self.assertIsNotNone(m, f"missing dedicated {sym} section in api-base.html")
            self.assertIn("expands to nothing in C and C++", m.group(0))
        fw_html = site.files["docs/first-window.html"]
        self.assertIn("Up to date", fw_html)
        self.assertNotIn("Review needed", fw_html)


if __name__ == "__main__":
    unittest.main()
