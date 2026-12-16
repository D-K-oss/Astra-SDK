---
schema_version: 1
id: gpu-tier
domain: 09-platform
status: active
title: "TODO-03 -- The GPU Tier"
---

# TODO-03 -- The GPU Tier

> **Goal:** A program that needs the GPU gets a Direct3D 11 and DXGI subset through a `gpu` part, listed in a GPU tier as functions, resolved names and methods; it still starts and still draws on the CPU when there is no GPU, and it survives losing the device while running.

> **Current state:** Measured 2026-11-27 at `8d5bf9a`. `abi/tiers.json` has tiers 0 to 5 and no Direct3D or DXGI entry, no `gpu` part exists in `parts.json`, and no code in `src/` or `ui/` touches the GPU. Recto's page tiles use Direct3D and DirectComposition today (9 source files include Direct2D, DirectWrite, Direct3D or DirectComposition headers), and Isotone plans a layered canvas. Astra-OS owns the Direct3D 11 implementation; this file publishes the list it must implement and never implements a call for it.

## Inputs

- `docs/specs/2026-11-27-sdk-as-platform-design.md`: "What does the SDK add?" item 2, rules 7 and 8, and the GPU planted cases.
- `todo/09-platform/TODO-02-boundary.md` §5 (record kinds), §6 (private import library), §8 (private names), §13 (effective tier).
- `src/window.c`: the pattern for a run-time lookup (`LoadLibraryW`, `GetProcAddress`) listed in `resolved`.
- -> XREF: D09 T02 §5 -- the `resolved` and `methods` record kinds this tier uses
- -> XREF: D09 T02 §13 -- the effective tier that makes a Desktop-tier program linking `gpu` fail
- -> XREF: D09 T05 §6 -- the guide that shows the GPU sample
- `Astra-OS` `todo/10-platform-services/TODO-13-program-needs.md` §7, §8, §9 -- Astra-OS implements this tier's functions, resolved names and methods, shared with Inkeys; it reads them from `abi/tiers.json` and never edits the list
- Consumers: Recto `todo/00-workspace/TODO-06-astra-sdk-platform.md` §9 (page tiles), Isotone `todo/01-core/TODO-28-foundation-sdk-platform.md` §2 and §3 (the canvas)

## Outcome

- A GPU sample draws a canvas on the GPU, and the same executable reaches the same canvas on the CPU in three start-up failure cases and two device-loss cases.
- Astra-OS has the tier's functions, resolved names and methods in `abi/tiers.json` and the page that explains them, and a `gpu` call never needs a Windows header.

**Adjacency:** all=not-applicable (a graphics subset holds no records, settings, reports or notices)

**Adjacency rationale:** Programs own their canvases; the part draws and presents and keeps nothing.

## Implementation Order

| Order | Section | Deliverable | Depends On | Status |
| ----- | ------- | ----------- | ---------- | ------ |
| 1 | §1 | The GPU tier entry in the tier list | D09 T02 §5 | [x] |
| 2 | §2 | Method list set by the two workloads | §1 | [x] |
| 3 | §3 | Shader bytecode format and its compiler | §1 | [x] |
| 4 | §4 | Generated header of the listed methods | §2, D09 T02 §6 | [x] |
| 5 | §5 | The `gpu` part and its run-time loading | §4, D09 T02 §8 | [x] |
| 6 | §6 | GPU devices, resources and draw calls | §3, §5 | [ ] |
| 7 | §7 | Lost status on every call that can see it | §6 | [ ] |
| 8 | §8 | Test hook for removing the device | §6 | [ ] |
| 9 | §9 | GPU proof sample and start-up failures | §6, §7, D01 T01 §9 | [ ] |
| 10 | §10 | Device loss at present and on resize | §8, §9 | [ ] |
| 11 | §11 | Effective tier and the GPU planted cases | §5, §10, D09 T02 §13, D09 T02 §14 | [ ] |
| 12 | §12 | GPU tier docs and the OS need | §2, §11 | [ ] |

## 1. The GPU tier entry in the tier list

> **Started:** 2026-12-01T12:22Z

**Corrected 2026-12-01:** re-planned with `todo-graph.py replan`; the build first began at 2026-12-01T11:46Z; its review chain is kept as `docs/reviews/09-platform/D09-T03-s1-chain1.md`.

A new tier after Desktop that lists the Direct3D 11 and DXGI calls allowed. The tier's number is the next free one in `abi/tiers.json`.

**Phase:** 7
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Add the tier to `abi/tiers.json` with empty `functions`, `resolved` and `methods` kinds. Done when: `tools/tiers.py` reads it. **Corrected 2026-12-01:** §1 populates Tier 6's `functions` (`kernel32.dll`: `GetProcAddress`, `LoadLibraryW`) and `resolved` (`d3d11.dll`: `D3D11CreateDevice`, `dxgi.dll`: `CreateDXGIFactory1`) while leaving `methods` empty for §2; any additional workload-derived resolved entry points and methods belong to §2.
2. Fill the kinds in §2. Done when: the first sample's calls are all listed. **Corrected 2026-12-01:** §2 fills `methods` (and any extra workload-derived entry points) from Recto and the layered canvas sample.

- [x] Add a tier named GPU after Desktop in `abi/tiers.json`. Done when: `tools/check_imports.py --tier` accepts its number and the tiers before it still pass unchanged. Cheaper substitute: adding the calls to Desktop.
- [x] List `LoadLibraryW` and `GetProcAddress` as the tier's `functions`, and `D3D11CreateDevice`, `CreateDXGIFactory1` and the other entry points in `resolved`. Done when: `tools/tiers.py` reports each under its kind and DLL. Cheaper substitute: importing `d3d11.dll`.
- [x] State in the tier's `about` that programs never import `d3d11.dll` or `dxgi.dll` and that every GPU feature has a CPU path. Done when: `tools/site/build.py` shows the text. Cheaper substitute: a comment.
- [x] Index declared export and resolved names in `docs/search.json` independently of the 240-character display excerpt and match them in `site/app.js`. Done when: `tests/test_site.py` runs `D3D11CreateDevice` and `CreateDXGIFactory1` through the search handler and both return `docs/tiers.html#tier-6`. Cheaper substitute: relying on the truncated excerpt.
- [x] Test that a program importing `d3d11.dll` fails at every tier in `tests/test_seed.py`, and that `tools/check_imports.py --tier 6` passes on both `hello-console.exe` and `hello-window.exe`. Done when: the diagnostic names the DLL and the tier and both built samples exit 0 at Tier 6. Cheaper substitute: reading the table.
- [x] Commit: `abi: the GPU tier`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the import test fails when `d3d11.dll` is added to the tier's `functions`.

> **Verified:** 2026-12-01 | §1 | 4ebce2fa17a7898ad0569052906594a24c44082a
> **Review:** `docs/reviews/d09-t03-s1.json`

## 2. Method list set by the two workloads

> **Started:** 2026-12-01T12:56Z

The exact method list is the union of what two workloads need and nothing more: Recto's page tiles (its Direct3D and DirectComposition use) and a layered canvas sample shaped like Isotone's planned one.

**Phase:** 7
**Needs:** none
**Surface:** no

**Build order:**

1. Measure each workload's calls. Done when: `docs/gpu-workloads.md` lists them with a source for each.
2. Write the union into `methods` in `abi/tiers.json`. Done when: every method has a workload that needs it.

- [x] Record Recto's page tile calls from its pinned source in `docs/gpu-workloads.md` (interface, method, why). Done when: the list cites the file and line of each use at the pinned commit. Cheaper substitute: a guess from the API. **Corrected 2026-12-01:** at pinned Recto commit `e4cb80a4251714159058d1603ebef0c18ef3c274`, `src/services/presentation.*` and `src/services/tile_cache.*` are not yet compiled C++; citations reference Recto's committed presenter/cache contracts in `docs/plans/2026-10-13-recto-foundation.md`, `todo/02-viewer/TODO-02-document-view.md`, `docs/specs/2026-10-22-recto-ui-toolkit-design.md`, and `docs/reference-machines.md`, and `docs/gpu-workloads.md` documents the boundary where SDK `draw`/`window`/`gpu` replace Direct2D and DirectComposition.
- [x] Record the layered canvas sample's calls from `samples/gpu/` in `docs/gpu-workloads.md`. Done when: each method is one the sample's source calls. Cheaper substitute: the full API. **Corrected 2026-12-01:** `samples/gpu/main.c` is built in §9 after `include/astra-os/gpu.h` and `src/gpu/` exist in §5 and §6; §2 records the planned call site in `src/gpu/` and `samples/gpu/main.c` for every method (citing `docs/specs/2026-11-27-sdk-as-platform-design.md:89` and §6 to §10), and §9 reconciles `docs/gpu-workloads.md` against the compiled sample and backend.
- [x] Write the union into `methods` in `abi/tiers.json`, by interface, with the feature level the tier requires. Done when: `tools/tiers.py` lists each method under its interface and a method with no workload fails the check. Cheaper substitute: all of `ID3D11DeviceContext`.
- [x] Add a test that a method is dropped from `methods` only when no workload needs it, in `tests/test_seed.py`. Done when: removing a needed method fails the test. Cheaper substitute: review.
- [x] Commit: `abi: the GPU tier's method list`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the workload test fails when `methods` lists a method no workload calls.

> **Verified:** 2026-12-01 | §2 | 769062035e80f805aa0cb4c81e83eedf2655bb0d
> **Review:** `docs/reviews/d09-t03-s2.json`

## 3. Shader bytecode format and its compiler

> **Started:** 2026-12-01T21:24Z

Shaders are compiled when the program is built, and the tier fixes the bytecode format, so no compiler runs on the user's machine and Astra-OS knows what to load.

**Phase:** 7
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Choose and record the format in `docs/gpu-workloads.md` and `abi/tiers.json`. Done when: the tier names it.
2. Add `tools/shaders.py` that builds shaders in the program's build. Done when: a `.hlsl` file becomes a checked byte array.

- [x] Fix the bytecode format and shader model in `abi/tiers.json` `about` and `docs/gpu-workloads.md`. Done when: both state the same format and `tools/tiers.py` exposes it. Cheaper substitute: leaving it to the compiler.
- [x] Write `tools/shaders.py` that compiles `.hlsl` with the pinned compiler in `toolchain.json` and writes a generated `.c` array. Done when: the output is identical across two builds and `build/objects.json` records it. Cheaper substitute: a prebuilt blob.
- [x] Add `astra_add_shader` to `cmake/AstraSDK.cmake`. Done when: the sample builds its shaders through it. Cheaper substitute: running the tool by hand. **Corrected 2026-12-01:** `samples/gpu/` is created in §9; §3 proves `astra_add_shader` end to end through a real CMake shipping-target test (reproducibility across two independent build dirs, `build/objects.json` recording, depfile incremental rebuild, and Windows WARP `D3D_FEATURE_LEVEL_11_0` shader creation), and §9 wires `samples/gpu/`'s shaders through `astra_add_shader`.
- [x] Refuse a shader whose bytecode is not in the tier's format in `tools/shaders.py`. Done when: a bytecode of another version fails with the version named. Cheaper substitute: loading and seeing.
- [x] Commit: `tools: build-time shaders in the tier's format`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the shader test fails when the format in `abi/tiers.json` changes.

> **Verified:** 2026-12-02 | §3 | 9ad99403eb8879ae1011d80319a79e2e0d01add3
> **Review:** `docs/reviews/d09-t03-s3.json`

## 4. Generated header of the listed methods

> **Started:** 2026-12-01T23:16Z

The `gpu` part reaches Direct3D only through a generated header that declares the listed methods and no others.

**Phase:** 7
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Extend `tools/gen_imports.py` to emit `src/gpu/astra_d3d.h`. Done when: it declares each listed method.
2. Make the header the only declaration the part sees. Done when: the part builds without the Windows SDK headers.

- [x] Emit the interfaces, vtable layouts and GUIDs of the listed methods into `src/gpu/astra_d3d.h` from `abi/tiers.json`. Done when: calling a method not in `methods` does not compile. Cheaper substitute: including `<d3d11.h>`.
- [x] Check each vtable slot against the real layout in `tests/test_boundary.py` on a Windows host. Done when: every slot index equals the one in the pinned headers. Cheaper substitute: trusting the generator.
- [x] Keep the header out of every part but the Windows half of `gpu`, in `tools/check_parts.py`. Done when: including it elsewhere fails. Cheaper substitute: a comment.
- [x] Commit: `gpu: the generated method header`

**Test checkpoint:** `python3 tools/build.py` exits 0 and a call to an unlisted method fails to compile.

> **Verified:** 2026-12-02 | §4 | 9ff1f513ef91f709ba31963fa21d5784f988149b
> **Review:** `docs/reviews/d09-t03-s4.json`

## 5. The `gpu` part and its run-time loading

> **Started:** 2026-12-08T01:33Z

The `gpu` part loads `d3d11.dll` and `dxgi.dll` at run time, so a system without them still starts the program.

**Phase:** 7
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `include/astra-os/gpu.h`, `parts/gpu/gpu.c`, and `src/gpu/gpu_win.c` (with ABI-correct `__declspec(dllimport)` `__stdcall` declarations for `LoadLibraryW` and `GetProcAddress`, bounded process-lifetime module/export caching, and balanced COM `Release()` ownership), then declare `gpu` in `parts.json` with `tier: 6` and `src/gpu/gpu_win.c` in `windows_layer`. Done when: `tools/check_parts.py` accepts `parts.json`, `tools/header_check.py` passes, and `tests/test_parts.py` stages virtual `base` headers and compiles `parts/gpu/gpu.c` alone with OS portable flags.
2. Wire optional `AstraOSGpu` / `AstraOSGpuTest` and the `GPU` keyword in `cmake/AstraSDK.cmake`, update `tests/test_seed.py` to scan `src/**/*.c` and require both GPU resolved pairs, and prove the loader, status helpers, ownership/reopen, and C++23 shipping consumer in `tests/test_gpu.py`. Done when: all failure and success paths pass and a C++23 shipping caller linking `GPU` passes `check_imports.py --tier 6` with no `d3d11.dll` or `dxgi.dll` static import.

- [x] Write `include/astra-os/gpu.h` (opaque `astra_gpu`, `astra_gpu_status` enum `ASTRA_GPU_OK`, `ASTRA_GPU_NO_DLL`, `ASTRA_GPU_NO_EXPORT`, `ASTRA_GPU_NO_FEATURE_LEVEL`, `ASTRA_GPU_NO_MEMORY`, `ASTRA_GPU_INVALID`, `astra_gpu_open`, `astra_gpu_close`, and portable helpers `astra_gpu_status_name` and `astra_gpu_status_is_no_gpu`, with `extern "C"` guards, `D09 T02 §10` pointer discipline, and doc comments) and `parts/gpu/gpu.c` (portable helper implementations with zero OS calls or FP). Done when: `tools/header_check.py` and `tools/site/build.py --check` pass, the header compiles as C23 and C++23, and `tests/test_gpu.py` exercises `astra_gpu_status_name` and `astra_gpu_status_is_no_gpu` for every declared status (plus an out-of-range value). Cheaper substitute: handles in the header or untested helpers. **Corrected 2026-12-08:** incorporated Plan review P1 #3 and P3 #7 (create sources before manifest check; test both helpers for every status).
- [x] Write `src/gpu/gpu_win.c` including `<astra-os/gpu.h>` and `"astra_d3d.h"` (never `<windows.h>` or `FreeLibrary`), declaring ABI-correct `__declspec(dllimport)` `__stdcall` prototypes for `LoadLibraryW` and `GetProcAddress` (remapped via `-include astra_private.h` applied only to `src/gpu/gpu_win.c`), caching loaded `d3d11.dll`/`dxgi.dll` modules and resolved `D3D11CreateDevice`/`CreateDXGIFactory1` pointers for bounded process lifetime, acquiring an `ASTRA_ID3D11Device` and `ASTRA_ID3D11DeviceContext` at `ASTRA_D3D_FEATURE_LEVEL_11_0` (plus verifying `CreateDXGIFactory1` produces an `ASTRA_IDXGIFactory2` owned by `astra_gpu`), releasing owned COM objects on `astra_gpu_close` and partial failure, and clearing `*out = NULL` on every error path (`ASTRA_GPU_INVALID` on `out == NULL`, `ASTRA_GPU_NO_MEMORY` on alloc failure, `ASTRA_GPU_NO_DLL`, `ASTRA_GPU_NO_EXPORT`, `ASTRA_GPU_NO_FEATURE_LEVEL`), with no-op `astra_gpu_close(NULL)`. Done when: `tests/test_seed.py` scans `src/**/*.c`, requires both `("d3d11.dll", "D3D11CreateDevice")` and `("dxgi.dll", "CreateDXGIFactory1")`, and passes. Cheaper substitute: import-table linking, leaking module/COM references, or stubbing creation. **Corrected 2026-12-08:** incorporated Plan review P1 #1, P2 #5, and P2 #6.
- [x] Declare `gpu` in `parts.json` with `"tier": 6`, `"folder": "parts/gpu"`, `"depends": ["base"]`, `"sources": ["parts/gpu/gpu.c"]`, and `"src/gpu/gpu_win.c"` in `windows_layer`; validate optional `tier` against `abi/tiers.json` in `tools/check_parts.py`; teach `tests/test_parts.py` `_dependency_closure` / isolated staging to stage `include/` for virtual `base`; and add optional `AstraOSGpu` (shipping, no test hooks) / `AstraOSGpuTest` (`ASTRA_GPU_TEST_HOOKS`) + `GPU` keyword in `cmake/AstraSDK.cmake` (with `-include astra_private.h` only on `src/gpu/gpu_win.c`, never `parts/gpu/gpu.c`). Done when: `tools/check_parts.py` accepts `parts.json` and rejects an invalid part `tier`, `tests/test_parts.py` compiles real `parts/gpu/gpu.c` alone with OS portable flags, and non-GPU targets omit `AstraOSGpu` from their link inputs. Cheaper substitute: one folder or linking `gpu` into every program. **Corrected 2026-12-08:** incorporated Plan review P2 #4 and P2 #6.
- [x] Prove all loader, ownership, retry, and shipping-consumer contracts in `tests/test_gpu.py` and `tests/fixtures/gpu_loader_test.c`: inject faults at the load, lookup, device-create, factory-create, and alloc operations (via `ASTRA_GPU_TEST_HOOKS` compiled only into `AstraOSGpuTest`), exercising `d3d11.dll` and `dxgi.dll` load failures, `D3D11CreateDevice` and `CreateDXGIFactory1` lookup failures, feature-level/device-create failure, factory-create partial failure, `astra_gpu_open(NULL)`, alloc failure, and `astra_gpu_close(NULL)`; assert every error clears a pre-set non-null `*out` to `NULL` and stops before the next operation; assert balanced COM `Release()` counts on close and partial failure; assert real Windows `D3D11CreateDevice` (`ASTRA_D3D_FEATURE_LEVEL_11_0`, hardware or WARP) produces an owned device+context+factory and repeated open/close + reopen after device-creation failure succeed with bounded module loads; and build a real C++23 shipping caller via `astra_add_program(... CXX GPU ...)` calling `astra_gpu_open` and `astra_gpu_close`, proving it passes `check_imports.py --tier 6` with no `d3d11.dll`/`dxgi.dll` import and fails to link naming the hook symbol when calling the test hook. Done when: `tests/test_gpu.py` passes all cases. Cheaper substitute: early-return hooks or shipping fixture that drops `gpu` under `--gc-sections`. **Corrected 2026-12-08:** incorporated Plan review P1 #1, P1 #2, P1 #3, and P2 #5.
- [x] Commit: `gpu: the part and its run-time loading`

**Test checkpoint:** `python3 tools/build.py` exits 0, `tests/test_gpu.py` proves every status, operation-boundary failure, balanced release/reopen, and C++23 shipping consumer, and `tools/check_imports.py --tier 6` on that shipping executable shows no `d3d11.dll` or `dxgi.dll` import.

> **Verified:** 2026-12-08 | §5 | 4929000a3aaa384e431fb3c5fa5cbf265e999dac
> **Review:** `docs/reviews/d09-t03-s5.json`

## 6. GPU devices, resources and draw calls

What the workloads use, behind a small C interface in `include/astra-os/gpu.h`.

**Phase:** 7
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `src/gpu/device.c`. Done when: a device and swap chain are created on a window.
2. Write `src/gpu/resources.c` and `src/gpu/draw.c`. Done when: a textured quad is drawn.

- [ ] Create the device and a swap chain for an `astra_window` through its Windows half in `src/gpu/device.c`. Done when: a cleared window presents its colour, read back by pixels. Cheaper substitute: a hidden device.
- [ ] Create vertex, index and constant buffers and 2D textures in `src/gpu/resources.c`. Done when: uploaded bytes read back equal. Cheaper substitute: one buffer kind.
- [ ] Load compiled shaders from the bytes of §3 in `src/gpu/resources.c`. Done when: a shader of the wrong format is refused with a status. Cheaper substitute: running it.
- [ ] Draw and present in `src/gpu/draw.c`. Done when: a textured quad equals its CPU rendering within the sample's tolerance. Cheaper substitute: a clear.
- [ ] Resize the swap chain in `src/gpu/device.c`. Done when: resizing 1,000 times leaves no leaked resource. Cheaper substitute: recreating the window.
- [ ] Commit: `gpu: devices, resources and draw calls`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the pixel-compare test fails when `src/gpu/draw.c` swaps two channels.

## 7. Lost status on every call that can see it

Any `gpu` call that can see the device lost (presenting, resizing the swap chain, creating a resource) returns a lost status on the calling thread; the device and everything made on it are then invalid.

**Phase:** 7
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Define `ASTRA_GPU_LOST` in `include/astra-os/gpu.h`. Done when: it is documented with the recovery rule.
2. Return it from each call. Done when: a table of calls and loss points is covered.

- [ ] Map the device-removed and device-reset results to `ASTRA_GPU_LOST` in `src/gpu/device.c`, `src/gpu/resources.c` and `src/gpu/draw.c`. Done when: each call that can see them returns it on the calling thread. Cheaper substitute: a flag read later.
- [ ] Mark every `astra_gpu` object invalid after a loss in `src/gpu/device.c`. Done when: using one after a loss returns `ASTRA_GPU_LOST` and never touches the dead device. Cheaper substitute: undefined behaviour.
- [ ] Add `astra_gpu_recreate` in `src/gpu/device.c`. Done when: a new device and resources are made after a loss and the program draws again. Cheaper substitute: restarting the program.
- [ ] Document that the program recreates or carries on with its CPU path, in `include/astra-os/gpu.h`. Done when: the site build shows the rule above the function. Cheaper substitute: the design record.
- [ ] Commit: `gpu: a lost status on every call`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the loss test fails when `src/gpu/draw.c` returns success after a removed device.

## 8. Test hook for removing the device

The Windows half of the `gpu` part carries a test hook that removes the device on demand, so loss can be tested at presentation and during a resize.

**Phase:** 7
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `src/gpu/test_hook.c` compiled into test programs only. Done when: a shipping target referencing it fails to link.
2. Use it in `tests/fixtures/test_gpu.c`. Done when: the device is removed on request.

- [ ] Add `astra_test_gpu_remove_device(astra_gpu *, when)` in `src/gpu/test_hook.c`, built only through `astra_add_test_program` of `D09 T02 §1`. Done when: a shipping target using it fails to link. Cheaper substitute: an environment variable.
- [ ] Choose `when` among next present, next resize and now, in `src/gpu/test_hook.c`. Done when: each fires its loss at that call and no other. Cheaper substitute: now only.
- [ ] Use the supported removal call of the device, listed in `methods`, in `src/gpu/test_hook.c`. Done when: the hook adds no unlisted method. Cheaper substitute: killing the driver. **Corrected 2026-12-01:** Direct3D 11 has no `RemoveDevice` COM method on `ID3D11Device` (only `GetDeviceRemovedReason` to query removal after the fact); `src/gpu/test_hook.c` injects `DXGI_ERROR_DEVICE_REMOVED` at the `src/gpu/` D3D11 call boundary on next present, next resize, or now without adding any unlisted COM method.
- [ ] Commit: `gpu: a test hook to remove the device`

**Test checkpoint:** `python3 tools/build.py` exits 0 and a shipping target that references the hook fails to link.

## 9. GPU proof sample and start-up failures

One executable draws a canvas on the GPU and, through its ordinary start-up path, reaches the same canvas on the CPU in three failure cases made at the start-up boundary.

**Phase:** 7
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `samples/gpu/main.c` (a layered canvas) with a CPU path. Done when: both paths draw the same canvas.
2. Add the three failure cases through the same start-up code. Done when: each reaches the CPU canvas.

- [ ] Draw the canvas on the GPU and on the CPU in `samples/gpu/main.c` from one scene description, building and consuming both its vertex and pixel shaders through `astra_add_shader` from §3. Done when: the two frames are equal within the stated tolerance and `samples/gpu/` carries no hand-embedded shader blobs. Cheaper substitute: two different scenes or embedded blobs.
- [ ] Make the case where `d3d11.dll` cannot be loaded, by a loader hook of the test build in `src/gpu/test_hook.c`. Done when: the sample starts, draws on the CPU and prints which path it took. Cheaper substitute: renaming the DLL on disk.
- [ ] Make the case where it loads but a required export is missing, in the same hook. Done when: the sample starts and draws on the CPU. Cheaper substitute: a fake DLL.
- [ ] Make the case where device creation fails because no adapter offers the required feature level, in the same hook. Done when: the sample starts and draws on the CPU. Cheaper substitute: forcing an error code later in the call.
- [ ] Assert all three in `tests/test_gpu.py` by the sample's printed path and by the canvas bytes. Done when: the canvas equals the CPU canvas in each case and the test fails when the CPU path is removed. Cheaper substitute: checking the exit code.
- [ ] Reconcile `docs/gpu-workloads.md` (both the Shared textured-quad pipeline table and the Workload 2 table) against the compiled `samples/gpu/main.c` and `src/gpu/*.c` call sites, dropping any method neither workload calls while preserving Recto ownership in the union. Done when: every Shared pipeline and Workload 2 row cites a real compiled call site in `samples/gpu/` or `src/gpu/`. Cheaper substitute: leaving §2's planned call sites unverified.
- [ ] Commit: `samples: the GPU proof sample`

**Test checkpoint:** `python3 tests/test_gpu.py` exits 0 and fails when `samples/gpu/main.c` has no CPU path.

## 10. Device loss at present and on resize

The runtime loss case: with the sample's canvas open, the device is removed, once at presentation and once during a resize, and the canvas must keep drawing.

**Phase:** 7
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Add the two cases to `samples/gpu/main.c` and `tests/test_gpu.py`. Done when: each removes the device with §8's hook.
2. Assert the canvas keeps drawing. Done when: the frame after each loss equals the CPU canvas or the recreated GPU canvas.

- [ ] Remove the device at presentation in `tests/test_gpu.py`. Done when: the next frame returns `ASTRA_GPU_LOST`, the sample recreates or falls back, and the canvas bytes equal the expected frame. Cheaper substitute: removing between frames.
- [ ] Remove the device during a resize in `tests/test_gpu.py`. Done when: the same holds and no resource leaks. Cheaper substitute: a resize without loss.
- [ ] Prove the program recreates on a loss in `samples/gpu/main.c`. Done when: after `astra_gpu_recreate` succeeds the sample draws on the GPU again. Cheaper substitute: CPU only.
- [ ] Prove the program carries on when recreation fails in `samples/gpu/main.c`. Done when: with creation forced to fail the sample stays on the CPU path. Cheaper substitute: exiting.
- [ ] Commit: `gpu: survive device loss at presentation and resize`

**Test checkpoint:** `python3 tests/test_gpu.py` exits 0 and fails when `samples/gpu/main.c` ignores `ASTRA_GPU_LOST`.

## 11. Effective tier and the GPU planted cases

With the first GPU consumer, a Desktop-tier app linking `gpu` must fail, and a correctly declared GPU program must pass through packaging.

**Phase:** 7
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Declare the GPU tier on the `gpu` part in `parts.json`. Done when: `tools/tiers.py` reports it.
2. Add the two cases to `tests/test_boundary.py`. Done when: both are asserted.

- [ ] Plant a Desktop-tier program that links `gpu` in `tests/fixtures/boundary/gpu_desktop.c`. Done when: the build and `tools/app_build.py` both fail with the effective tier and the part named. Cheaper substitute: checking imports only.
- [ ] Add a correctly declared GPU program to `tests/fixtures/boundary/gpu_ok.c`. Done when: it builds, passes `tools/check_imports.py` at the GPU tier and passes packaging. Cheaper substitute: the sample alone.
- [ ] Plant a GPU-part object that names a private name outside the Windows half. Done when: it fails with the private-name diagnostic. Cheaper substitute: the portable-part case.
- [ ] Commit: `tests: the GPU planted cases`

**Test checkpoint:** `python3 tests/test_boundary.py` exits 0 and the Desktop case fails (the planted program is wrongly accepted) when the tier is removed from the `gpu` entry in `parts.json`.

## 12. GPU tier docs and the OS need

The site documents the tier, and the OS gets what it needs to implement.

**Phase:** 7
**Needs:** none
**Surface:** no

**Build order:**

1. Write `docs/guide/gpu.md`. Done when: the site build compiles its programs.
2. Write the OS need in `docs/Astra-OS-gpu.md`. Done when: it lists functions, resolved names and methods from `abi/tiers.json`.

- [ ] Write `docs/guide/gpu.md` with the tier, its rule that every feature has a CPU path, the lost status and the sample. Done when: `tools/site/build.py --check` passes. Cheaper substitute: the design record.
- [ ] Generate `docs/Astra-OS-gpu.md` from `abi/tiers.json` in `tools/gen_imports.py`. Done when: it lists each function, resolved name and method under its interface and regeneration is clean. Cheaper substitute: a hand list.
- [ ] State in it that reading `resolved` and `methods` is a change to the OS's `scripts/imports.py --needs`, made in the OS import section of the tier and reporting an unprovided method under its interface. Done when: the page says so and the SDK edits nothing in the OS repository. Cheaper substitute: editing the OS repository.
- [ ] Commit: `docs: the GPU tier and the OS need`

**Test checkpoint:** `python3 tools/site/build.py --check` exits 0 and `python3 tools/gen_imports.py --check` fails when `abi/tiers.json` changes without regeneration.

## Verification

- `tests/test_gpu.py` passes: three start-up failure cases and two device-loss cases reach a drawn canvas.
- A Desktop-tier program linking `gpu` fails the build and packaging, and a correctly declared GPU program passes both.
- `python3 scripts/todo-graph.py validate` and `python3 scripts/todo-graph.py plan --check` pass.
