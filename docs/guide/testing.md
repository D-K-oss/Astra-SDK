<!-- page: group="Guide" order=4 sources=.github/workflows/build.yml,reference/live_job.py,tools/prove.py,tools/build.py,tools/check_imports.py,tools/header_check.py,tests/test_seed.py,tests/test_ui.py,tools/winvm/live.py reviewed=2026-12-13 -->
# Testing on Windows

How do you prove a program works? Build it in WSL or on Windows, and let Windows itself run the tests against the same files.

## What does the build check?

| Check | When |
| --- | --- |
| Exported headers carry no Windows types or unmarked `void *` (`tools/header_check.py`) | Before every SDK build |
| The program's effective tier (imports plus linked parts from `parts.json`) fits its tier (`tools/tiers.py`, `tools/check_imports.py`) | Every program, after linking |
| Every `LoadLibrary*` and `GetProcAddress` call in `src/*.c` is in `resolved` | With the SDK's tests |
| Warnings are errors | Every file |
| `ui/` builds without floating point or system calls | With the SDK's tests |
| `AstraOSCxx` archive members, symbol inventory, pinned compiler and cache-flag isolation, and `ASTRA_LLVM_RUNTIMES` snapshot immutability match | With the SDK's tests |
| Generated WinUI theme and control template tables match the pinned commit | With the SDK's tests |
| Buttons match real WinUI within [stated limits](button.md), pixel by pixel | With the SDK's tests |
| Reference store (`tests/reference/`) digests, layout/automation dumps, scripts, and `reference/package.json` match | With the SDK's tests |

## How do you run the tests?

Run `python3 -m unittest tests.test_ui.BenchmarkStability` to check the benchmark's 5 percent limit without measuring the host. The test supplies fixed readings and checks how the benchmark handles a retry.

```sh
python tools/build.py                  # the SDK
python tools/app_build.py ../Hello     # a program in its own repository
python3 tools/winvm/live.py            # reproduce a red live job, in the test machine (WSL)
```

Live tests move the mouse and press keys, so they run in CI: the `live` job of `.github/workflows/build.yml` runs `reference/live_job.py` on every push. It captures real WinUI, holds it against `tests/reference/`, and runs `tests/test_live.py`; a difference, a failure or a skip turns the build red. To reproduce a red job, `tools/winvm/live.py` runs the same pass in a Hyper-V machine that takes its turn and turns itself off; exit 75 means not now: the machine is busy or memory is short. `[winvm]` in `.conclave/local.toml` names the machine, and `tools/winvm/vm.ps1 -Build` makes it.

Captures that refresh `tests/reference/` use the desktop of the person who asks for them:

```sh
ASTRA_DISPLAY=desktop python3 reference/run.py               # fresh WinUI captures in build/reference/out
ASTRA_DISPLAY=desktop python3 reference/run.py --update-store # refresh tests/reference/ atomically
```

Today the 16 100-percent button cases and 10 corner-radius probes have a matching SDK pixel test (`control-shots.exe`), and the element-tree layout engine (`ui/tree.c`, `ui/layout.c`) is verified offline against `tests/fixtures/layout_reference.json` at five scales (100, 125, 150, 200, and 300 percent) while the `live` job verifies both the stored frames and the five-scale panel layout oracle directly against real WinUI 3.

## What is a proof?

In WSL, `prove.py` builds the committed work, runs the WSL-only portable, toolchain, shader, and Linux ThreadSanitizer suites (`Portable`, `PortableParts`, `CxxThreading.test_cxx_threading_tsan`, `tests.test_thread.ThreadSanitizerHost`, `TestBuildPathToolchain`, and `tests.test_shaders`, which verify the generated private-name import library `generated/libastra_win.a`, per-source `-include` scope, `tools/link_check.py` / `objects.json` gating, and deterministic DXBC Shader Model 5.0 shader builds) with full descendant-tree teardown on every exit path (cooperative `SIGTERM`, pre-exec inherited PGID pipe registration, original process-group `SIGKILL`, and `/proc` cleanup), and then ensures Windows' pinned toolchain is bootstrapped and verified (honouring `ASTRA_WINDOWS_TOOLS` when set to isolate the Windows tool cache) before Windows' own Python runs the full test suite against those programs on WSL's disk. It refuses uncommitted changes, because a proof is of a commit.

```sh
python3 tools/prove.py .
```

## How do you check one program's imports?

```sh
python tools/check_imports.py --tier 1 build/windows/hello-window.exe
python tools/check_imports.py --tier 6 --part gpu build/windows/my-gpu-app.exe
```

It reads the finished file as Windows' loader does and computes the program's effective tier through `tools/tiers.py` (`effective_tier(imports, parts)`), taking the highest of the tier measured from static PE imports and the tiers declared by its linked parts in `parts.json` (during a CMake build, `AstraSDK.cmake` passes `--parts-file <out>/.im-parts/targets.txt --target <name>` with CMake's evaluated `TRANSITIVE_LINK_PROPERTIES` so direct, transitive, and config-conditional part links are included automatically). Besides functions and linked parts outside the tier, it refuses imports by ordinal, delay-loaded DLLs, bound imports, thread-local storage, a DLL that is loaded for nothing, and internal test-only PE builds marked with the `.imtest` section (unless `--allow-test-build` is passed for internal SDK fixtures built under `build/<host>/test/`). Shipping targets also run `tools/link_check.py prepare-link` pre-link (resolving the target's exact Ninja rule in `build.ninja` and `CMakeFiles/rules.ninja`), scan every link input with `llvm-nm -u` against `parts.json`'s `windows_layer` and pinned `windows_sources_sha256` using ordered archive member provenance verified by `llvm-ar t`, and run `verify-link` post-build (against `.objects/.link-verified/`) to prove the executable was linked through the `objects.json` gate with no unrecorded inputs, external library flags, unauthorized private names, or launcher overrides; single-object compiles keep `objects.json` current and fall back to a full authoritative receipt rebuild on malformed manifest reads (`parts.json` and `parts/cxx/runtime_sources.json` are tracked in `LINK_DEPENDS`).
