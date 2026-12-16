<!-- page: group="Start here" order=3 sources=tools/new_app.py,tools/app_build.py,tools/app_json.py,cmake/AstraSDK.cmake reviewed=2026-12-12 -->
# A program of your own

Where does your program live? In its own folder and repository, pinned to one commit of the SDK.

## What is in it?

Two files are enough. `astra_main` is where the program starts, and its result is the exit code.

```c project=Hello
#include <astra-os/base.h>

int astra_main(void) {
    return astra_print("Hello from Astra SDK\n") ? 0 : 1;
}
```

```cmake project=Hello
cmake_minimum_required(VERSION 4.0)
project(Hello LANGUAGES C)
include("${ASTRA_SDK_DIR}/cmake/AstraSDK.cmake")
astra_add_program(Hello CONSOLE TIER 0 SOURCES src/main.c)
```

`astra_add_program` takes `CONSOLE` or `WINDOW`, optional `CXX` for C++23 programs, the highest [tier](site:tiers.html) (validated through `tools/tiers.py`) the program needs, and its source files.

## C++ programs and MSVC developer tools

Add `CXX` to `astra_add_program` to build a C++23 program (including `.cppm` C++23 modules, in-tree or nested out-of-tree, via the pinned `clang-scan-deps`) against `AstraOSCxx` (`-std=c++23 -fexceptions -frtti -femulated-tls -nostdinc++`) with the same `check_imports.py` tier gate and pinned `llvm-mingw` compiler enforcement as C programs. See `samples/cxx/` for a complete Tier 0 C++23 proof sample.

An app may keep a separate MSVC build (for example in its own `build/msvc/` folder or IDE preset) for its own developer tools, tests, or debugging, but the MSVC build never ships. Shipping targets require `cmake/toolchain.cmake` and the pinned `llvm-mingw` toolchain (including `x86_64-w64-mingw32-clang++`, `llvm-dlltool`, and its verified compiler libraries), link only the SDK's generated private-name import library (`generated/libastra_win.a`, never system import libraries), and `tools/app_build.py` builds and outputs only the SDK toolchain target (default `<program>/build/<host>/<target>.exe`), ignoring any sibling MSVC build and refusing any `.imtest`-marked test-only PE executable in its output tree regardless of filename.

## Third-party libraries

Build every third-party library from source inside the same CMake build (for example with `add_library(mylib STATIC ...)` linked by your shipping target), using the pinned toolchain just like the app itself. Prebuilt vendor archives (`.lib` or `.a`), prebuilt objects (`.obj` or `.o`), thin archives, and external `-l`/`-L` library searches are refused before the linker runs by `tools/link_check.py`, because every object linked into a shipping program must be compiled in the current build and recorded with its source and SHA-256 in `build/<host>/objects.json` so opaque binaries cannot smuggle unlisted Windows imports or bypass the SDK boundary.

## How do you start one?

`new_app.py` makes the repository: the two files, an engine with its own tests, `sdk.json` with the commit of the SDK, and `app.json`.

```sh
python tools/new_app.py ../Hello --label Hello --tier 1 --window --license gpl-3.0.txt
python tools/app_build.py ../Hello
```

`--license` is the GPL-3.0 text to copy: programs of the Astra-OS project are GPL-3.0-only, and `new_app.py` writes that into the new repository. For a program of your own under another license, change the license and the README afterwards. Leave out `--window` for a console program. [Commands](site:commands.html) has every option.

## What is sdk.json?

The commit the program is built with. `app_build.py` uses exactly that one: when your SDK checkout has moved on or has local changes, it copies the pinned commit out of the history and builds with the copy. Change the commit in `sdk.json` to move to a newer SDK. `--any-sdk` builds with the checkout as it is, for working on both at once.

## What is app.json?

What the program says about itself: its `name`, `label`, `version`, `tier`, the file types in `opens`, what it declares in `needs` (each with `id`, `what`, and an optional `fallback`), and optional `entry`, `icon`, and `publisher`. A package that ships more than one executable (such as a GUI and a CLI) declares a `programs` array instead of a top-level `tier`, giving each executable its own `name`, `entry`, `tier`, and `opens`. `tools/app_json.py` checks one manifest or every immediate program folder under a directory (`--all <folder>`), and `tools/app_build.py` validates `app.json` under the selected SDK pin and checks that each built executable's effective tier (`tools/tiers.py` `effective_tier(imports, parts)`: the highest of its static PE imports and its linked parts' declared tiers in `parts.json`) equals its declared `tier` (`docs/app-json.md`). `new_app.py` writes `TIER <n>` to `CMakeLists.txt` as the build ceiling and `"tier": 0` to `app.json` so a freshly generated starter passes `app_build.py` immediately.

```json
{
  "name": "Photos",
  "label": "Photos",
  "version": "0.0.0",
  "tier": 2,
  "opens": [],
  "needs": []
}
```

## What is different from an ordinary C program?

There is no C runtime: no `printf`, no `malloc`, no `main`. Use [base.h](site:api-base.html), [text.h](site:api-text.html), [file.h](site:api-file.html), and any portable part header exported by `AstraOSParts` (such as `deflate.h`, `inflate.h`, `png.h`, `bmp.h`, and `ico.h`). The compiler may still call `memcpy`, `memmove`, `memset` and `memcmp`; the kit supplies them alongside the on-demand static `AstraOSCxx` C++23 runtime (`AstraOSCxxThreading` with emulated TLS, PE `.pdata`/`.xdata` unwind validation, and `atexit`/`__cxa_atexit` teardown, plus `AstraOSCxxLibc`, built with flags single-sourced from `parts/cxx/runtime_sources.json`), and builds every translation unit with function and data sections so `--gc-sections` drops unused SDK helpers. Every shipping executable runs `tools/link_check.py prepare-link` before linking (clearing any prior link receipt and checking `CMakeFiles/rules.ninja` so a deferred launcher override fails before the linker starts), stages only inputs recorded in `objects.json` (with versioned compile receipts and pinned SHA-256 verification of LLVM runtime `windows_sources`), scans every input with `llvm-nm -u` so private `astra$` Windows import names appear only in files listed in `parts.json`'s `windows_layer` (or `parts/cxx/runtime_sources.json`'s `windows_sources`), and runs `tools/link_check.py verify-link` post-build against its `.objects/.link-verified/` receipt. Tier 6 GPU programs opt into the `gpu` part via `astra_add_program(... GPU TIER 6 ...)` (linking `AstraOSGpu` so `include/astra-os/gpu.h` loads `d3d11.dll` and `dxgi.dll` from System32 at run time without static imports) and compile `.hlsl` shaders at build time via `astra_add_shader(<target> SOURCE ... PROFILE <vs_5_0|ps_5_0> SYMBOL ... [ENTRY ...])`, which invokes `tools/shaders.py` to emit validated DXBC Shader Model 5.0 C byte arrays (only rewriting the output on byte change so Ninja `restat` catches shadowing includes and retargeted symlinks without unnecessary relinks) and records them in `objects.json`.
