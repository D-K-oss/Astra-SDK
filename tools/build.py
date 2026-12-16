#!/usr/bin/env python3
"""Build the SDK and its samples with the pinned toolchain, then run the tests.

The same command works on Windows and in WSL; output goes to build/windows or
build/linux. Both build Windows programs.
"""
import argparse
import os
import subprocess
import sys
import uuid
from pathlib import Path

sys.dont_write_bytecode = True
import bootstrap

ROOT = Path(__file__).resolve().parents[1]


def _is_sdk_root(path):
    p = Path(path).resolve()
    return p == ROOT.resolve() or (
        (p / "parts.json").is_file()
        and (p / "abi/tiers.json").is_file()
        and (p / "include/astra-os/base.h").is_file()
    )


def _shard_modules(tests_dir, shard):
    """Return sorted test module names belonging to 1-based shard 'K/N'."""
    parts = shard.split("/")
    if len(parts) != 2 or not parts[0].isdigit() or not parts[1].isdigit():
        raise ValueError(f"invalid --shard {shard!r}; expected K/N (e.g. 1/2)")
    idx, total = int(parts[0]), int(parts[1])
    if total < 1 or idx < 1 or idx > total:
        raise ValueError(f"invalid --shard {shard!r}; K must be in 1..N")
    modules = sorted(p.stem for p in Path(tests_dir).glob("test_*.py"))
    return [m for i, m in enumerate(modules) if (i % total) == (idx - 1)]


def build(source, out, test=True, definitions=None, check_headers=None, shard=None, visual_dump=False):
    """Configure, build and test one source folder with the pinned toolchain."""
    src_path = Path(source).resolve()
    is_sdk = src_path == ROOT.resolve()
    is_sdk_tree = _is_sdk_root(src_path)
    consumed_sdk = None
    if not is_sdk_tree and definitions and definitions.get("ASTRA_SDK_DIR"):
        cand = Path(definitions["ASTRA_SDK_DIR"]).resolve()
        if _is_sdk_root(cand):
            consumed_sdk = cand
    boot_flags = ["--no-checkout"] if not is_sdk else []
    subprocess.run([sys.executable, str(ROOT / "tools/bootstrap.py"), *boot_flags], check=True)
    subprocess.run([sys.executable, str(ROOT / "tools/bootstrap.py"), "--check", *boot_flags], check=True)
    hdr_root = src_path if is_sdk_tree else consumed_sdk
    should_check = (hdr_root is not None) if check_headers is None else bool(check_headers)
    if should_check:
        subprocess.run(
            [sys.executable, str(ROOT / "tools/header_check.py"), "--root", str(hdr_root or src_path)],
            check=True,
        )
    part = {p["name"]: p for p in bootstrap.components()}
    src_part = {p["name"]: p for p in bootstrap.sources()}
    exe = {name: str(bootstrap.home(p) / p["probe"]) for name, p in part.items()}
    clean_env = {k: v for k, v in os.environ.items()
                 if k.upper() not in ("CC", "CXX", "CFLAGS", "CXXFLAGS", "LDFLAGS",
                                      "CMAKE_TOOLCHAIN_FILE", "CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER")}
    subprocess.run([exe["cmake"], "-S", str(source), "-B", str(out), "-G", "Ninja",
                    f"-DCMAKE_MAKE_PROGRAM={exe['ninja']}",
                    f"-DCMAKE_TOOLCHAIN_FILE={ROOT / 'cmake/toolchain.cmake'}",
                    f"-DASTRA_LLVM={bootstrap.home(part['llvm-mingw'])}",
                    f"-DASTRA_LLVM_RUNTIMES={bootstrap.home(src_part['llvm-runtimes'])}",
                    f"-DPython3_EXECUTABLE={sys.executable}",
                    "-DCMAKE_BUILD_TYPE=Release",
                    "-DCMAKE_C_FLAGS=",
                    "-DCMAKE_CXX_FLAGS=",
                    "-DCMAKE_EXE_LINKER_FLAGS=",
                    "-DCMAKE_MODULE_LINKER_FLAGS=",
                    "-DCMAKE_SHARED_LINKER_FLAGS=",
                    "-DCMAKE_STATIC_LINKER_FLAGS=",
                    "-DCMAKE_C_FLAGS_RELEASE=-O3 -DNDEBUG",
                    "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG",
                    "-DCMAKE_EXE_LINKER_FLAGS_RELEASE=",
                    "-DCMAKE_MODULE_LINKER_FLAGS_RELEASE=",
                    "-DCMAKE_SHARED_LINKER_FLAGS_RELEASE=",
                    "-DCMAKE_STATIC_LINKER_FLAGS_RELEASE=",
                    *(f"-D{name}={value}" for name, value in (definitions or {}).items())],
                   check=True, env=clean_env)
    subprocess.run([exe["cmake"], "--build", str(out)], check=True)
    if test:
        test_env = {**os.environ, "ASTRA_BUILD": str(out), "ASTRA_SDK_DIR": str(ROOT)}
        if visual_dump:
            test_env["ASTRA_VISUAL_DUMP"] = "1"
        if str(test_env.get("ASTRA_VISUAL_DUMP", "")).strip().lower() in ("1", "true", "yes", "on"):
            test_env.setdefault("ASTRA_VISUAL_DUMP_RUN_ID", uuid.uuid4().hex)
        if shard:
            mods = _shard_modules(source / "tests", shard)
            print(f"shard {shard}: {', '.join(mods)}", flush=True)
            if mods:
                subprocess.run([sys.executable, "-B", "-m", "unittest", "-v", *mods],
                               check=True, cwd=str(source / "tests"), env=test_env)
        else:
            subprocess.run([sys.executable, "-B", "-m", "unittest", "discover", "-s", str(source / "tests"), "-v"],
                           check=True, env=test_env)
        if visual_dump or str(test_env.get("ASTRA_VISUAL_DUMP", "")).strip().lower() in ("1", "true", "yes", "on"):
            index_path = Path(out) / "visual" / "index.html"
            if index_path.is_file():
                print(f"visual dump index: {index_path}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--no-test", action="store_true")
    parser.add_argument("--out", type=Path, help="build folder (default build/<host>)")
    parser.add_argument("--shard", help="run 1-based test shard K/N (e.g. 1/2)")
    parser.add_argument("--visual-dump", action="store_true", help="dump compared visual-test PNGs and index.html into <out>/visual/")
    args = parser.parse_args()
    build(
        ROOT,
        (args.out or ROOT / "build" / bootstrap.host()).resolve(),
        test=not args.no_test,
        shard=args.shard,
        visual_dump=args.visual_dump,
    )
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except subprocess.CalledProcessError as error:
        raise SystemExit(error.returncode)
