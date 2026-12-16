---
schema_version: 1
id: windows-services
domain: 07-windows
status: active
title: "TODO-01 -- Windows Services"
---

# TODO-01 -- Windows Services

> **Goal:** The Windows layer gives Astra UI and programs every service they need from the system, each through one small header and only through functions in `abi/tiers.json`.

> **Current state:** Measured 2026-12-11 at `b369cc1`. `src/window.c` runs one window at a time via `astra_window_run` (handling pointer move/down/up/cancel/wheel, touch, key down/up, text input, DPI changes, system theme changes, and DWM backdrops), and `src/host.c` binds `astra_host` (v3) to one `astra_window` with no pop-up callbacks. Tiers 2 and 3 name clipboard, dropped files, file watching, starting programs and sound functions, and no code uses them yet.

## Inputs

- `abi/tiers.json`: each function added here is a deliberate change, and work for Astra-OS.
- `todo/01-interface/TODO-01-first-controls.md` §8: the callback table these services fill.
- -> XREF: D09 T05 §2 -- the input method interface an outside toolkit uses, delivered by `src/ime.c`
- -> XREF: D09 T05 §3 -- the provider an outside toolkit fills, read by the screen reader bridge

## Outcome

- Every service works in a program built for its tier and is refused below it.
- Each service has a fake in the tests, so that controls are tested without Windows.

**Adjacency:** all=not-applicable (services hold no records of their own; program settings belong to each program)

**Adjacency rationale:** The settings part keeps what a program gives it; the program decides what that is.

## Implementation Order

| Order | Section | Deliverable | Depends On | Status |
| ----- | ------- | ----------- | ---------- | ------ |
| 1 | §1 | Several windows and pop-up windows | D01 T01 §6 | [x] |
| 2 | §2 | Clipboard | D01 T01 §8 | [x] |
| 3 | §3 | System appearance and user settings | D01 T01 §8, D01 T01 §14 | [x] |
| 4 | §4 | Touch, pen and touchpad | D01 T01 §6 | [ ] |
| 5 | §5 | Input methods | D01 T01 §7 | [ ] |
| 6 | §6 | Dropping into a window | §1 | [ ] |
| 7 | §7 | Dragging out of a window | §2, §6 | [ ] |
| 8 | §8 | Screen reader bridge | D05 T01 §5 | [ ] |
| 9 | §9 | Screen reader text | §8, D05 T01 §9 | [ ] |
| 10 | §10 | Worker threads | D01 T01 §6, §17 | [ ] |
| 11 | §11 | Watching files | §10 | [ ] |
| 12 | §12 | Sound playback | §10 | [ ] |
| 13 | §13 | Sound recording | §12 | [ ] |
| 14 | §14 | Program settings | D03 T01 §5 | [ ] |
| 15 | §15 | Starting programs and opening links | D01 T01 §8 | [ ] |
| 16 | §16 | Pictures on the clipboard and in drags | §2, §6, §7, D02 T01 §3, D02 T01 §5, D06 T01 §10 | [ ] |
| 17 | §17 | Threads and locks for C programs | -- | [x] |
| 18 | §18 | Durable document saving | D06 T01 §3 | [ ] |
| 19 | §19 | Services sample program | §18 | [ ] |
| 20 | §20 | Streaming file reader with sharing-violation status | -- | [x] |
| 21 | §21 | Clipboard fixture P3 polish | §2 | [ ] |

## 1. Several windows and pop-up windows

> **Started:** 2026-12-11T14:55Z

Menus, tooltips and dialogs leave their window, so the layer runs more than one.

**Corrected 2026-12-11 (plan review):** Folded all 11 Astra plan-review findings into the build order below: register `src/popup.c` in `_astra_sdk_win_sources` (`cmake/AstraSDK.cmake`) and hand-linked fixtures; defer window teardown when `astra_window_close` is called inside `paint`/`event`/`tick`; give pop-ups `paint`/`event`/`on_dismiss` callbacks and owner-bound generational handles; keep per-window draw failure isolated from shared-loop termination; read destination-monitor DPI via `GetDpiForWindow` on the positioned hidden pop-up under `PerMonitorV2` (zero `shcore.dll` dependency); specify exact screen-pixel/client-DIP placement, oversized work-area clamping, and resize/move/focus/close dismissal; gate v4 `astra_host` callbacks strictly by version and size; promote `gdi32!DeleteObject` from Tier 5 to Tier 1 and test each new import individually; verify observable min-client-size, native state read-back, `WM_NCHITTEST` custom title-bar strip, and `HICON` replacement/clear/leak-free ownership; and assign distinct `astra_window_error` codes with post-allocation rollback + retry testing.

**Phase:** 2
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Update `abi/tiers.json` Tier 1 (`functions`: `user32.dll` `ClientToScreen`, `CreateIconIndirect`, `DestroyIcon`, `GetActiveWindow`, `GetWindow`, `MonitorFromPoint`, `MonitorFromRect`, `SendMessageW`; `gdi32.dll` `CreateBitmap`, and promote `DeleteObject` from Tier 5 to Tier 1; zero `shcore.dll` dependency because `PerMonitorV2` provides destination-monitor DPI via already-allowed `GetDpiForWindow`), register `src/popup.c` in `_astra_sdk_win_sources` (`cmake/AstraSDK.cmake`) and `parts.json` `windows_layer`, register `ui/popup.c` in `parts.json` `ui`, and update hand-linked fixtures (`tests/test_boundary.py`, `tests/test_ui.py`) and `tests/fixtures/header_cxx.cpp`. Done when: `tools/check_parts.py` passes and each new Tier 1 import is individually refused at Tier 0 and accepted at Tier 1.
2. Extend `include/astra-os/window.h` and `src/window.c` for multi-window lifecycle on one thread (`astra_window_open`, `astra_window_close`, `astra_window_run_loop`, `astra_window_open_count`, keeping `astra_window_run` as a compatible one-window wrapper so `samples/window/main.c`, `docs/guide/first-window.md`, `docs/guide/drawing.md`, and `tests/fixtures/reopen.c` stay intact), callback-reentrant close (`dispatch_depth` defers `DestroyWindow` + `HeapFree(state)` + `VirtualFree(buffer)` until `paint`/`event`/`tick` unwinds), isolated per-window draw failure (never posting thread-wide quit while siblings run; `astra_window_run_loop` returns `false` on empty/nested/`GetMessageW < 0`/non-zero external quit and only posts quit when the last open window closes while in the loop), distinct named errors (`astra_window_error`, `astra_window_error_name`, `astra_window_last_error`, `window->last_error` cleared on open/close, distinct codes for null window, invalid size, missing paint, already open, class register, OOM, create failed, draw failed, not open, owner not open, loop active), and observable per-window frame controls (`min_width`/`min_height` client DIPs converted to outer tracking size in `WM_GETMINMAXINFO`, `astra_window_set_state`/`astra_window_get_state` reading native `WS_MINIMIZE`/`WS_MAXIMIZE`, `title_bar_height` via `WM_NCHITTEST` only upgrading `HTCLIENT` so resize borders/caption buttons/client input stay intact, and `astra_window_set_icon_rgba` updating `ICON_SMALL`+`ICON_BIG` with `HICON` ownership, failure preservation, clear-to-default, and leak-free replacement). Done when: 100 simultaneous windows open/close cleanly, self-close in `paint`/`event` and draw failure in window A leave sibling B running, post-allocation creation failure rolls back and retries, and frame/icon checks pass.
3. Implement portable integer pop-up placement in `ui/popup.{h,c}` (zero floats, zero OS calls, zero libc; `astra_popup_place` over arbitrary monitor arrays with negative origins, taskbar work areas, per-monitor DPI scales, round-to-nearest sizing, largest-overlap/nearest-center monitor selection, opposite-side flip, and oversized work-area clamping), native owned non-activating pop-ups in `src/popup.c` (`astra_popup_open`/`astra_popup_move`/`astra_popup_close` with `paint`/`event`/`on_dismiss` callbacks, owner-bound generational `astra_popup_handle` rejecting stale moves/closes, `WS_POPUP` + `WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW`, hidden pre-position `GetDpiForWindow` destination-DPI query, `SW_SHOWNOACTIVATE`, `WM_MOUSEACTIVATE -> MA_NOACTIVATE`, and automatic dismissal on owner `WM_MOVE`, `WM_SIZE`, `WM_ACTIVATE(WA_INACTIVE)`, `WM_CLOSE`, or `WM_DESTROY`), and version/size-gated v4 `astra_host` pop-up callbacks in `ui/host.{h,c}` and `src/host.c` (`ASTRA_HOST_VERSION = 4u`, `popup_open`/`popup_move`/`popup_close` appended after `system_palette`, exact `astra_host_require` names, safe zero-handle failure outputs, open refused when `popup_close` absent, per-window `astra_host` context, and fake-host coverage in `tests/fixtures/test_host.c`), updating `docs/guide/first-window.md` and `docs/guide/drawing.md`. Done when: clicking inside a pop-up delivers pointer events to the pop-up while `GetActiveWindow()` stays the owner, stale handles cannot affect new pop-ups, owner move/resize/focus-loss/close dismisses every pop-up, `ui/popup.c` matches exact multi-monitor mixed-DPI rectangles, and `tools/site/build.py --check` passes.
4. Add `tests/fixtures/test_windows.c` (`test-windows` in `CMakeLists.txt`), extend `tests/fixtures/test_host.c` and `tests/fixtures/header_cxx.cpp`, and wire tests into `tests/test_boundary.py`, `tests/test_seed.py`, and `tests/test_ui.py` covering every requirement above plus planted reversions. Done when: `tools/check_parts.py`, `tools/site/build.py --check`, targeted suites, `bosun run -- python3 tools/build.py`, and CI `build.yml` exit 0.

- [x] Run any number of windows on one thread in `src/window.c`. Done when: opening and closing 100 windows leaves none behind. Cheaper substitute: one window.
- [x] Open an owned pop-up without taking focus in `src/popup.c`. Done when: the owner stays drawn active and the pop-up is above it. Cheaper substitute: a child area.
- [x] Add its functions to tier 1 in `abi/tiers.json` with what the OS must give. Done when: the import check passes and a lower tier is refused. Cheaper substitute: an unchecked call.
- [x] Place it by monitor work area and scale in `src/popup.c`. Done when: a pop-up at each edge of two monitors with different scales is whole. Cheaper substitute: the first monitor.
- [x] Close pop-ups when the owner moves, loses focus or closes, in `src/popup.c`. Done when: a recorded script leaves none. Cheaper substitute: a timer.
- [x] Report a window that could not be made in `include/astra-os/window.h`. Done when: a planted failure reaches the program by name. Cheaper substitute: a silent return.
- [x] Give per-window minimum size, state, icon and title-bar area in `include/astra-os/window.h`. Done when: snapping, maximising and restoring keep the content right. Cheaper substitute: a fixed frame.
- [x] Commit: `windows: several windows and pop-ups`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-11 | §1 | 77ad08e7ef6cb7bf1b66c729b97982a0613057b5
> **Review:** `docs/reviews/d07-t01-s1.json`

## 2. Clipboard

> **Started:** 2026-12-11T20:35Z

Text, file lists and private formats, safely. Pictures are §16.

**Corrected 2026-12-11 (plan review):** Folded all 6 Opus 5.5 pre-plan checks and all 8 Astra plan-review findings into the build order below: (1) validate, register, allocate, fill and unlock both `HGLOBAL` blocks before `EmptyClipboard`, leaving the prior clipboard untouched on preparation failure, freeing only unowned handles on `SetClipboardData` failure, and returning distinct `ASTRA_CLIPBOARD_ERR_PARTIAL` when the first format publishes and the second fails; (2) preserve every enumerated format ID in `astra_clipboard_format_info` with a standard `CF_*` table, `GetClipboardFormatNameW`, deterministic `"Format #<id>"` fallback, and explicit `size_available` distinguishing unavailable non-memory/delayed-render sizes from 0-byte blocks; (3) document and test `astra_host_clipboard_get_utf8` byte-length/NUL/exact/truncation/retry-after-replacement/empty-vs-absent/non-BMP 10M-character contract exchanged via temp file; (4) make `astra_win_host_add_clipboard(struct astra_host *host)` single-owner (deriving owner from `host->ctx`, validating `version >= 2 && size >= ASTRA_HOST_V2_SIZE`, preserving all existing callbacks, falling back to a lazy `HWND_MESSAGE` helper window when unbound or closed); (5) route public `astra_clipboard_get_files` through the strict `GlobalSize`-bounded `DROPFILES` validator supporting both `fWide=1` and `fWide=0` plus CI live malformed-block tests and bidirectional Windows PowerShell 5.1 `Set-Clipboard -Path` / `Get-Clipboard -Format FileDropList` tests; (6) test both short-hold recovery (~150 ms succeeds) and sustained-hold timeout (< 1 s returns `ASTRA_CLIPBOARD_ERR_BUSY`) with explicit ready synchronization; (7) default `test-clipboard` to pure non-mutating mode runnable on Ubuntu and Windows, and gate `--live-clipboard` on explicit `ASTRA_LIVE_CLIPBOARD=1` set only in hosted `windows-latest` CI; and (8) register each file alongside its creation and test a linked `astra_win_host_add_clipboard` consumer accepted at Tier 2 and refused at Tier 1.

**Phase:** 2
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Add the 5 missing Tier 2 functions to `abi/tiers.json` (`user32.dll`: `EnumClipboardFormats`, `GetClipboardFormatNameW`, `RegisterClipboardFormatW`; `kernel32.dll`: `GlobalSize`, `GlobalFree`), create `include/astra-os/clipboard.h` and `src/clipboard.c`, and register them in the same step in `_astra_sdk_win_sources` (`cmake/AstraSDK.cmake`), `parts.json` `windows_layer`, and `tests/fixtures/header_cxx.cpp`, plus document the new public API in `docs/guide/` (and sync `README.md`). Implement pure UTF-8/UTF-16LE conversion, `CF_UNICODETEXT` validation, `DROPFILES` (`fWide=1` and `fWide=0`) bounds-checked parsing/building, standard `CF_*` format name lookup, owner-HWND (`astra_window *` or lazy `HWND_MESSAGE`) management, bounded busy-clipboard retry (< 1 s -> `ASTRA_CLIPBOARD_ERR_BUSY`), pre-empty preparation with `ASTRA_CLIPBOARD_ERR_PARTIAL` handling, `astra_clipboard_list_formats` with `size_available`, and Tier 2 `astra_win_host_add_clipboard(struct astra_host *)`. Done when: `tools/check_parts.py` and `tools/site/build.py --check` pass, Tier 1 host binaries stay Tier 1, and a linked `astra_win_host_add_clipboard` consumer passes Tier 2 and is refused at Tier 1.
2. Create `tests/fixtures/test_clipboard.c` (defaulting to pure mode with 40 planted bad blocks, UTF-8/UTF-16LE edge cases, non-BMP 10M-char conversion, format-name mapping, and `astra_win_host_add_clipboard` validation; plus `--live-clipboard` and `--hold-ms` modes for CI) and register `test-clipboard` (`CONSOLE TIER 2`) in `CMakeLists.txt`. Wire pure tests (executable on both Ubuntu and Windows without touching any desktop clipboard) into `tests/test_ui.py` and per-symbol + linked-consumer Tier 1/2 checks into `tests/test_seed.py`, and enable `ASTRA_LIVE_CLIPBOARD=1` on `windows-latest` in `.github/workflows/build.yml` so CI runs and verifies every live OS clipboard scenario (0 to 10M-char cross-process round trip via `astra_host_clipboard_get_utf8`/`set_utf8`, mixed-clipboard format enumeration including `CF_BITMAP`, bidirectional Windows PowerShell 5.1 file-list interop, live malformed `CF_HDROP` rejection + clipboard reopen, private+text fallback + partial-publication fault injection, and synchronized short-hold + sustained-hold busy-clipboard waits). Done when: targeted tests, `tools/check_parts.py`, `tools/site/build.py --check`, `bosun run -- python3 tools/build.py`, and CI `build.yml` exit 0.

- [x] Read and write Unicode text in `src/clipboard.c`. Done when: text of 0 to 10 million characters round trips with another program. Cheaper substitute: one size.
- [x] Keep every format another program offers readable by name and size in `src/clipboard.c`. Done when: the list equals the one Windows gives. Cheaper substitute: known formats.
- [x] Read and write file lists in `src/clipboard.c`. Done when: files copied in Explorer arrive with their paths. Cheaper substitute: text paths.
- [x] Offer a private format with a plain-text form beside it in `src/clipboard.c`. Done when: a program that knows neither receives the text. Cheaper substitute: one format.
- [x] Add its functions to tier 2 in `abi/tiers.json` with what the OS must give. Done when: the import check passes and a lower tier is refused. Cheaper substitute: an unchecked call.
- [x] Wait a bounded time for a busy clipboard in `src/clipboard.c`. Done when: a program holding it open gives a named error in under a second. Cheaper substitute: an endless loop.
- [x] Refuse sizes and offsets that do not fit in `src/clipboard.c`. Done when: a table of 40 planted bad blocks is refused. Cheaper substitute: trusting the block.
- [x] Commit: `windows: clipboard`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-12 | §2 | c0be7fef7b69b85c54ea7423e4850c5e28107481
> **Review:** `docs/reviews/d07-t01-s2.json`

## 3. System appearance and user settings

> **Started:** 2026-12-12T00:43Z

Theme, accent, contrast, text size, reduced animation, caret rate, double-click time and scroll lines, read at start and followed while running.

**Corrected 2026-12-12 (plan review):** Folded all 10 GPT-6.3 Astra plan-review findings and all 6 Opus 5.5 advice points into the build order below: (1) connect `astra_resources_scale_text_size` / `astra_resources_apply_text_scale` end-to-end through `ui/tree.{h,c}`, `ui/text.{h,c}`, and `ui/paragraph.{h,c}` so effective font size drives measurement, wrapping, arrangement, and glyph drawing, invalidating layout on scale change and recomputing from original base `font_size` on return to 100% while leaving icons, padding, margins, and borders unscaled and honouring `IsTextScaleFactorEnabled`; (2) add a live WinUI comparison test `test_live_text_scale_layout_matches_winui` in `tests/test_live.py` (run by the `live` job of `build.yml`) comparing actual text rectangles, wrapping, and baselines at 100%, 125%, 150%, 175%, and 225% independently of display DPI, plus a planted wrong-scaling failure check; (3) update `samples/window/main.c` to render visible accent-coloured chrome, contrast-aware panel/border, and scalable text driven by `astra_host_appearance` on startup and `ASTRA_THEME_CHANGED`, and verify pixel change + restoration without reopening; (4) wire `reduced_animation` to `astra_states_set_reduced_motion` and `astra_transition_set_reduced_motion`, add live focused-caret rate refresh (`astra_caret_blink_refresh_rate`), and translate `ASTRA_THEME_CHANGED` to `ASTRA_INPUT_APPEARANCE_CHANGED` in `src/host.c` (`astra_win_event_to_input`); (5) specify exact startup defaults, absent-key fallbacks (`EnableTransparency=true`, `TextScaleFactor=100` clamped `100..225`), exceptional valid values (`GetCaretBlinkTime()==INFINITE -> UINT32_MAX` steady, `SPI_GETWHEELSCROLLLINES==WHEEL_PAGESCROLL -> UINT32_MAX`, `0 -> 0`), atomic last-complete-snapshot preservation and retry on transient read failures, and shared publication across `astra_host_appearance`, `astra_host_system_palette`, and `astra_host_transparency_enabled`; (6) wire `double_click_ms` and `scroll_lines` into `ui/input.{h,c}` (`astra_input_apply_appearance`, multi-click timing threshold, and wheel line/zero/page-scroll helper) with control-level wiring noted for `D05 T01 §2` and `§20`; (7) enforce full v5 `astra_host` compatibility (`ASTRA_HOST_VERSION=5u`, `ASTRA_HOST_V5_SIZE`, exact-name `astra_host_require("appearance")`, oversized v4 / truncated v5 / absent callback / NULL output refusals, safe defaults on missing/failed callback); (8) register `src/appearance.c` in `cmake/AstraSDK.cmake`, `parts.json` `windows_layer`, `tests/fixtures/header_cxx.cpp`, and hand-linked `tests/test_boundary.py` fixtures, and migrate `tests/test_ui.py`'s direct `window.c` palette-sync harness to the new snapshot interface while keeping all fallback/retry/partial-damage assertions; (9) route `astra_win_appearance_ops` through real Win32 decoding and `WM_SETTINGCHANGE`/`WM_SYSCOLORCHANGE`/`WM_DWMCOLORIZATIONCOLORCHANGED` dispatch, testing each setting independently, unchanged broadcasts, two open windows, cache visibility inside the callback, and reverse changes; and (10) add `GetCaretBlinkTime`, `GetDoubleClickTime`, and `SystemParametersInfoW` to Tier 1 `user32.dll` in `abi/tiers.json` with per-symbol Tier 0 refusal and Tier 1 acceptance tests in `tests/test_seed.py`.

**Phase:** 2
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Add `GetCaretBlinkTime`, `GetDoubleClickTime`, and `SystemParametersInfoW` to Tier 1 `user32.dll` in `abi/tiers.json`. Define portable `astra_appearance`, `astra_appearance_defaults`, and `astra_appearance_equal` in `ui/theme.h`; bump `ASTRA_HOST_VERSION` to `5u` (`ASTRA_HOST_V5_SIZE`, `appearance` callback, `astra_host_appearance`, exact-name `astra_host_require("appearance")`) in `ui/host.{h,c}`; add `astra_resources_scale_text_size`, `astra_resources_type_ramp_scaled`, `astra_resources_apply_text_scale`, and `astra_resources_apply_appearance` in `ui/resources.{h,c}`; add `text_scale_disabled` / `effective_font_size` and `IsTextScaleFactorEnabled` handling in `ui/tree.{h,c}`; connect scaled text styles in `ui/text.{h,c}` and `ui/paragraph.{h,c}`; add `astra_caret_blink_refresh_rate` in `ui/caret.{h,c}`; and add `ASTRA_INPUT_APPEARANCE_CHANGED` + `astra_input_apply_appearance` (double-click threshold and wheel scroll-lines/zero/page-scroll helper) in `ui/input.{h,c}`. Done when: portable `ui/` compiles cleanly with zero OS/float/libc calls and text scaling 100..225 percent reaches measurement, wrapping, arrangement, and glyph drawing without scaling icons, padding, margins, or borders.
2. Create public Tier 1 `include/astra-os/appearance.h` and `src/appearance.c` (registered in `cmake/AstraSDK.cmake`, `parts.json` `windows_layer`, `tests/fixtures/header_cxx.cpp`, and `tests/test_boundary.py`), moving and extending `astra_win_read_system_settings` into `astra_win_read_appearance_with_ops` (`astra_win_appearance_ops` seam in `src/window_state.h`), handling absent keys, clamping `100..225`, `INFINITE` caret blink, `WHEEL_PAGESCROLL`/0 scroll lines, and atomic snapshot preservation + retry. Update `src/window.c` (`sync_window_appearance` on open and on `WM_SETTINGCHANGE`/`WM_SYSCOLORCHANGE`/`WM_DWMCOLORIZATIONCOLORCHANGED`), wire `host->caret_blink_ms`, `host->appearance`, and `ASTRA_THEME_CHANGED -> ASTRA_INPUT_APPEARANCE_CHANGED` in `src/host.c` (sharing one published snapshot with `system_palette` and `transparency_enabled`), update `samples/window/main.c` to render accent, contrast, and scalable text live on startup and `ASTRA_THEME_CHANGED`, and update `docs/guide/drawing.md` and `tests/test_parts.py` `want_hw`. Done when: `tools/header_check.py`, `tools/check_parts.py`, and `tools/site/build.py --check` pass, and each of the 3 new Tier 1 functions is individually refused at Tier 0 and accepted at Tier 1.
3. Extend `tests/fixtures/test_host.c` with fixed-value host defaults, v5 host compatibility/refusal tests, full `astra_win_appearance_ops` native decoding + live `WM_SETTINGCHANGE`/`WM_SYSCOLORCHANGE`/`WM_DWMCOLORIZATIONCOLORCHANGED` dispatch tests (each setting independently, unchanged broadcast, two open windows, in-callback cache visibility, reverse change, transient failure + retry), reduced-animation and live focused-caret refresh tests, double-click timing and scroll-lines tests, text-scale 100..225 percent repeated-change/opt-out/icon-unchanged tests, and live sample pixel-change + restoration test; migrate `tests/test_ui.py`'s direct `window.c` palette-sync harness; add per-symbol Tier 0/1 checks in `tests/test_seed.py`; and add `test_live_text_scale_layout_matches_winui` in `tests/test_live.py` with a planted wrong-scaling failure check. Done when: targeted tests, mutation check, `bosun run -- python3 tools/build.py`, and CI `build.yml` (including `live`) exit 0.

- [x] Read each value in `src/appearance.c`. Done when: a table of changed settings reads back equal. Cheaper substitute: defaults.
- [x] Follow changes while running in `src/appearance.c`. Done when: switching theme, accent, contrast and scale in Windows restyles the sample without a restart. Cheaper substitute: at start only.
- [x] Apply the text size setting in `ui/resources.c`. Done when: 100 to 225 percent match real WinUI's layout. Cheaper substitute: a scale of everything.
- [x] Add the functions to `abi/tiers.json`. Done when: a tier 0 program that uses one is refused. Cheaper substitute: an unchecked call.
- [x] Give fixed values to tests in `tests/fixtures/test_host.c`. Done when: no test depends on the machine's settings. Cheaper substitute: the machine.
- [x] Commit: `windows: appearance and user settings`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-12 | §3 | 73002f737636214114ee5ed697983fdd5c8e1af1
> **Review:** `docs/reviews/d07-t01-s3.json`

## 4. Touch, pen and touchpad

Contacts, pressure and precise scrolling reach the engine as one kind of event.

**Phase:** 2
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `abi/tiers.json` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [x] Add `GetPointerType`, `GetPointerInfo`, `GetPointerTouchInfo` and `GetPointerPenInfo` to tier 1 in `abi/tiers.json` with what the OS must give, and register `src/pointer.c` and `ui/gesture.c` in `cmake/AstraSDK.cmake`, `parts.json` and explicit boundary compile lists. Done when: a tier 1 consumer using those imports passes the import check and tier 0 refuses specifically those imports. Cheaper substitute: an unchecked call.
- [x] Receive pointer messages for touch and pen in `src/pointer.c`, wired into both `src/window.c` and `src/popup.c` (returning 0 on handled `WM_POINTER*` to prevent duplicate mouse synthesis, with injectable `astra_win_pointer_ops` portable fake). Done when: a recorded two-finger script gives the events real WinUI gives across windows and pop-ups. Cheaper substitute: mouse messages.
- [x] Carry contact id, device kind (mouse/touch/pen), validity mask, pressure, tilt, eraser/barrel/inverted flags and timestamps append-only in `include/astra-os/window.h` and `ui/input.h`, translated through `astra_win_event_to_input` (gracefully zeroing unavailable pen fields without dropping contacts). Done when: a planted pen script reads back equal at the receiving control. Cheaper substitute: position only.
- [x] Read high-resolution vertical and horizontal wheel and touchpad distances in `src/pointer.c` and accumulate signed fractional distances in `ui/input.c` (honouring direction reversals, `scroll_lines == 0`, and page-scroll). Done when: small steps produce smooth intermediate increments that add up to the same distance as whole detents. Cheaper substitute: whole lines.
- [x] Recognise tap, double tap, hold (with host-scheduled deadline timer), drag and pinch in `ui/gesture.c`, arbitrated with `astra_input_router` so consumed hold/drag/pinch suppress ordinary clicks. Done when: recorded scripts give real WinUI's gestures and times in `tests/test_live.py`. Cheaper substitute: tap only.
- [x] Run scroll inertia and its over-scroll bounce in `ui/gesture.c` driven by host frame callbacks with bounds, interruption on fresh input and clean settle. Done when: positions at 10 instants agree with real WinUI within 2 units in `tests/test_live.py`. Cheaper substitute: stopping at once.
- [x] Cancel a contact cleanly when the system takes it (`POINTER_MESSAGE_FLAG_CANCELED` on update or up, `WM_POINTERCAPTURECHANGED`, or target removal), in `src/pointer.c`, `ui/input.c` and `ui/gesture.c`, preserving any other simultaneous contact. Done when: no control stays pressed, no late click/hold/inertia fires, and the remaining contact and next interaction work. Cheaper substitute: waiting for up.
- [ ] Commit: `windows: touch, pen and touchpad`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 5. Input methods

Japanese, Chinese, Korean and other text that is composed before it is entered.

**Phase:** 3
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `src/ime.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Receive composition text, its clauses and its cursor in `src/ime.c`. Done when: recorded Japanese, Chinese and Korean sessions give the text the user committed. Cheaper substitute: committed text only.
- [ ] Draw composition underlines inline in `ui/controls/textbox.c`. Done when: frames match real WinUI for each clause kind. Cheaper substitute: a separate box.
- [ ] Place the candidate window at the caret in `src/ime.c`. Done when: it follows scrolling, scaling and moving. Cheaper substitute: a corner.
- [ ] Reconvert a selection and cancel a composition in `src/ime.c`. Done when: the text returns exactly. Cheaper substitute: losing it.
- [ ] Turn it off for password boxes in `src/ime.c`. Done when: no composition starts there. Cheaper substitute: on always.
- [ ] Add the functions to `abi/tiers.json` with what the OS must give. Done when: the import check passes at tier 1. Cheaper substitute: an unchecked call.
- [ ] Commit: `windows: input methods`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 6. Dropping into a window

Files and text dropped from other programs, with the effect shown while dragging.

**Phase:** 3
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `src/drop.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Accept dropped files in `src/drop.c`. Done when: 1,000 files with long names arrive whole. Cheaper substitute: the first file.
- [ ] Add the OLE start, drop target and data functions to tier 2 in `abi/tiers.json` with what the OS must give. Done when: a tier 1 program that uses one is refused. Cheaper substitute: an unchecked call.
- [ ] Accept dropped text through an OLE drop target written in C in `src/drop.c`. Done when: text from another program arrives. Cheaper substitute: files only.
- [ ] Route enter, over, leave and drop to elements in `ui/drop.c`. Done when: the element under the pointer decides the effect. Cheaper substitute: the window decides.
- [ ] Refuse what no element accepts in `ui/drop.c`. Done when: the pointer shows it and nothing changes. Cheaper substitute: ignoring it later.
- [ ] Scroll lists while dragging at their edge in `ui/drop.c`. Done when: a script reaches the last row. Cheaper substitute: no scrolling.
- [ ] Commit: `windows: dropping into a window`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 7. Dragging out of a window

Dragging elements inside a program and out to others.

**Phase:** 3
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `ui/drag.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Start a drag after the system distance in `ui/drag.c`. Done when: smaller moves stay clicks. Cheaper substitute: any move.
- [ ] Draw the dragged element and its effect text in `ui/drag.c`. Done when: frames match real WinUI's drag visual. Cheaper substitute: a cursor.
- [ ] Offer files and text through an OLE data object written in C in `src/drag.c`. Done when: Explorer and Notepad receive them. Cheaper substitute: inside only.
- [ ] Render the data when it is asked for in `src/drag.c`. Done when: a file of 1 GB is not read before the drop. Cheaper substitute: reading first.
- [ ] Cancel with Escape and on a lost window in `src/drag.c`. Done when: nothing is moved and no object stays. Cheaper substitute: a half move.
- [ ] Add the OLE drag source functions to `abi/tiers.json` at tier 2 with what the OS must give. Done when: a tier 1 program that uses one is refused. Cheaper substitute: an unchecked call.
- [ ] Commit: `windows: dragging out of a window`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 8. Screen reader bridge

UI Automation providers, written in C over the engine's own automation peers, so that Narrator and other tools read every control.

**Phase:** 3
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `src/uia.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Return the window's root provider in `src/uia.c`. Done when: Inspect shows the tree of the gallery. Cheaper substitute: a title.
- [ ] Give fragments, rectangles, hit tests and focus in `src/uia_fragment.c`. Done when: the dump equals the peers' tree. Cheaper substitute: a flat list.
- [ ] Give the Invoke, Toggle, Value, RangeValue, ExpandCollapse, Selection, SelectionItem, Scroll, ScrollItem, Grid, GridItem, Table, TableItem, ItemContainer, VirtualizedItem, Drag, DropTarget, Window and Transform patterns in `src/uia_patterns.c`. Done when: a Windows client works a fixture of every pattern, a table cell's row, column and header among them. Cheaper substitute: Invoke only.
- [ ] Raise property, structure, focus and notification events in `src/uia_events.c`. Done when: a listening client receives each exactly once. Cheaper substitute: none.
- [ ] Survive a client that keeps an element after its window closes, in `src/uia.c`. Done when: 1,000 random closings give the documented error and no crash. Cheaper substitute: freeing at once.
- [ ] Cost nothing while no client listens, in `src/uia.c`. Done when: the idle program makes no provider. Cheaper substitute: always.
- [ ] Add the functions to `abi/tiers.json` at tier 1 with what the OS must give. Done when: the import check passes. Cheaper substitute: an unchecked call.
- [ ] Commit: `windows: the screen reader bridge`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 9. Screen reader text

Reading, moving and selecting in text by screen reader.

**Phase:** 3
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `src/uia_text.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Give the Text and Text2 patterns in `src/uia_text.c`. Done when: a client reads by character, word, line, paragraph and document. Cheaper substitute: whole text.
- [ ] Give attributes (font, size, weight, colour, link, spelling error) in `src/uia_text.c`. Done when: a table of 30 runs reads back equal. Cheaper substitute: none.
- [ ] Give rectangles and selection, both ways, in `src/uia_text.c`. Done when: a client's selection shows and the user's is read. Cheaper substitute: reading only.
- [ ] Tell typed and composed text as it changes in `src/uia_text.c`. Done when: Narrator's event log equals the one for a WinUI text box. Cheaper substitute: a whole-text event.
- [ ] Hide password text in `src/uia_text.c`. Done when: no pattern returns it. Cheaper substitute: masking on screen only.
- [ ] Commit: `windows: screen reader text`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 10. Worker threads

Work off the window thread, with results posted back and a clean stop.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `abi/tiers.json` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_worker.py`. Done when: the checks fail on a planted fault.

- [ ] Add its functions to tier 1 in `abi/tiers.json` with what the OS must give. Done when: the import check passes and a lower tier is refused. Cheaper substitute: an unchecked call.
- [ ] Start, stop and wait for workers in `src/worker.c`. Done when: 1,000 starts and stops leave no thread. Cheaper substitute: a thread per call.
- [ ] Post a result to the window's thread in order in `src/worker.c`. Done when: 100,000 posts from eight threads arrive once each. Cheaper substitute: a shared variable.
- [ ] Cancel at any moment in `src/worker.c`. Done when: random cancels leave no lock, memory or thread. Cheaper substitute: waiting for the end.
- [ ] Drop results for a closed window in `src/worker.c`. Done when: closing during work never calls a freed window. Cheaper substitute: a flag.
- [ ] Guard runtime DLL loaders in `src/host.c` (`resolve_reg_get_value` and `win_thread_uses_turkic_casing`) with a single-run initializer so concurrent first-use calls load each library once (P3 filed from `D01 T01 §6` Reconciliation 5; publication is already race-free). Done when: concurrent first-use loads the DLL once. Cheaper substitute: per-thread redundant `LoadLibraryW`.
- [ ] Test under a thread checker in `tests/test_worker.py`. Done when: a native build with thread checking finds nothing. Cheaper substitute: one run.
- [ ] Commit: `windows: worker threads`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 11. Watching files

Know when a file or folder changes.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `abi/tiers.json` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Add its functions to tier 2 in `abi/tiers.json` with what the OS must give. Done when: the import check passes and a lower tier is refused. Cheaper substitute: an unchecked call.
- [ ] Watch a folder with and without its children in `src/watch.c`. Done when: 10,000 random changes are all told or an overflow is told. Cheaper substitute: a timer.
- [ ] Join rapid changes in `src/watch.c`. Done when: one save by each of five editors gives one change. Cheaper substitute: every event.
- [ ] Recover when the folder goes away and returns in `src/watch.c`. Done when: removing a drive gives a named state. Cheaper substitute: silence.
- [ ] Stop at once in `src/watch.c`. Done when: closing leaves no handle. Cheaper substitute: at exit.
- [ ] Commit: `windows: watching files`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 12. Sound playback

Sound out through tier 3 with steady buffers.

**Phase:** 4
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `abi/tiers.json` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Add its functions to tier 3 in `abi/tiers.json` with what the OS must give. Done when: the import check passes and a lower tier is refused. Cheaper substitute: an unchecked call.
- [ ] Open a device and format, or name why not, in `src/sound_out.c`. Done when: no device, a busy one and a bad format are told apart. Cheaper substitute: one error.
- [ ] Feed buffers from a callback in `src/sound_out.c`. Done when: a 10 minute sine recorded through a loop has no gap. Cheaper substitute: blocking writes.
- [ ] Pause, resume, stop and seek in `src/sound_out.c`. Done when: positions stay within 10 ms of the clock. Cheaper substitute: restarting.
- [ ] Mix several sources with volume in fixed point in `parts/mix/mix.c`. Done when: the sum equals exact arithmetic with saturation. Cheaper substitute: one source.
- [ ] Change rate in `parts/mix/resample.c`. Done when: noise stays under minus 90 dB for a sweep. Cheaper substitute: nearest sample.
- [ ] Follow a device that is removed in `src/sound_out.c`. Done when: playing goes on with the next one or stops with a name. Cheaper substitute: a hang.
- [ ] Commit: `windows: sound playback`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 13. Sound recording

Sound in through tier 3.

**Phase:** 4
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `src/sound_in.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Open a device and format, or name why not, in `src/sound_in.c`. Done when: no device and a refused permission are told apart. Cheaper substitute: one error.
- [ ] Deliver buffers in order in `src/sound_in.c`. Done when: 10 minutes have no gap or repeat. Cheaper substitute: best effort.
- [ ] Give levels while recording in `parts/mix/level.c`. Done when: a known tone reads its exact peak. Cheaper substitute: a moving average.
- [ ] Stop without losing the last buffer in `src/sound_in.c`. Done when: the recorded length equals the time within one buffer. Cheaper substitute: dropping it.
- [ ] Commit: `windows: sound recording`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 14. Program settings

Where each program keeps its settings, with one safe way to write them.

**Phase:** 4
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `src/settings.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Find the program's own folder in `src/settings.c`. Done when: two programs never share one. Cheaper substitute: beside the program.
- [ ] Read and write typed values with defaults in `src/settings.c`. Done when: every type and an unknown key survive a round trip. Cheaper substitute: text only.
- [ ] Replace the file safely in `src/settings.c`. Done when: killing the program at any moment leaves the old or the new file. Cheaper substitute: writing in place.
- [ ] Set a damaged file aside and start in `src/settings.c`. Done when: every cut-off prefix starts cleanly and the old file is kept. Cheaper substitute: deleting it.
- [ ] Move settings between versions in `src/settings.c`. Done when: a file of each older version loads. Cheaper substitute: starting over.
- [ ] Let two running copies agree in `src/settings.c`. Done when: both copies' changes to different keys remain. Cheaper substitute: the last writer wins.
- [ ] Commit: `windows: program settings`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 15. Starting programs and opening links

Open a file, a folder or a link with the user's own program, and start a program with arguments.

**Phase:** 4
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `src/launch.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Open `https`, `mailto` and files by the user's choice in `src/launch.c`. Done when: each opens and a refused scheme is named. Cheaper substitute: any text.
- [ ] Refuse schemes outside the program's list in `src/launch.c`. Done when: a table of 40 hostile links starts nothing. Cheaper substitute: passing it on.
- [ ] Start a program with arguments quoted exactly in `src/launch.c`. Done when: 10,000 random argument lists arrive equal. Cheaper substitute: joining with spaces.
- [ ] Add its functions to tier 2 in `abi/tiers.json` with what the OS must give. Done when: the import check passes and a lower tier is refused. Cheaper substitute: an unchecked call.
- [ ] Read its output and end, with a time limit, in `src/launch.c`. Done when: a program that never ends is stopped with its children. Cheaper substitute: waiting.
- [ ] Give the opened file to a running copy of the program in `src/instance.c`. Done when: opening a second file shows it in the first window. Cheaper substitute: a second copy always.
- [ ] Commit: `windows: starting programs and links`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 16. Pictures on the clipboard and in drags

Pictures between programs, through the SDK's own readers and writers.

**Phase:** 4
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Write `src/clipboard_picture.c` with its first item. Done when: the first item below passes.
2. Cover it in `tests/test_ui.py`. Done when: the checks fail on a planted fault.

- [ ] Write PNG and bitmap forms in `src/clipboard_picture.c`. Done when: Paint and a browser receive the pixels, transparency where they keep it. Cheaper substitute: a bitmap.
- [ ] Read PNG and every bitmap form Windows gives in `src/clipboard_picture.c`. Done when: 40 recorded blocks give the right pixels. Cheaper substitute: one.
- [ ] Refuse a picture beyond the caller's limit or with wrong sizes in `src/clipboard_picture.c`. Done when: planted blocks are refused before any allocation. Cheaper substitute: trusting the header.
- [ ] Take and give pictures in drags in `src/drag_picture.c`. Done when: another program receives one and gives one. Cheaper substitute: the clipboard only.
- [ ] Make the bytes only when they are asked for in `src/clipboard_picture.c`. Done when: copying a 100 megapixel picture returns at once. Cheaper substitute: at copying.
- [ ] Commit: `windows: pictures on the clipboard and in drags`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 17. Threads and locks for C programs

> **Started:** 2026-12-06T14:44Z

**Corrected 2026-12-06:** re-planned with `todo-graph.py replan`; the build first began at 2026-12-05T23:13Z; its review chain is kept as `docs/reviews/07-windows/D07-T01-s17-chain1.md`.

A C program, and a toolkit such as Isotone's `isotone::core::Tasks`, needs threads, locks, condition variables, one-time initialisation, thread-local keys and clocks from the SDK's base, without a Windows header. Today they exist only inside the `cxx` part (`parts/cxx/threading.c`, `D09 T01 §4`), behind libc++'s private names, and that file calls 20 Windows functions itself. This section moves every native call into base behind a public C interface and makes the `cxx` part a client with no Windows import, so there is one implementation. Requested by Isotone (`D01 T18 §1`, Lyen `1796044187853684-d1e898`); the post to the window's thread is `§10`.

**Corrected 2026-12-05:** the plan review (`docs/reviews/07-windows/D07-T01-s17-chain1.md`) found the first draft left the library wiring, the adapter's Windows access, object lifetimes, thread ownership, the synchronization proofs, the timeout contract, the moved `cxx` tests, the Linux proof pass and the fake unowned. The items below now specify each.

**Contract (defaults, industry standard; changing one later is an interface break):**

- Results are `astra_status` values from `include/astra-os/thread.h`: `ASTRA_STATUS_OK` (0), `ASTRA_ERR_NO_MEMORY`, `ASTRA_ERR_NO_RESOURCES` (the system refused a thread or exhausted TLS keys), `ASTRA_ERR_TIMEOUT`, `ASTRA_ERR_NOT_OWNER`, `ASTRA_ERR_BUSY` (destroying a held mutex), `ASTRA_ERR_DEADLOCK` (self-join), `ASTRA_ERR_INVALID` (an empty or consumed handle, a null argument). No function aborts.
- `astra_mutex`, `astra_cond` and `astra_once` are caller-owned structs of opaque `uintptr_t` words with static initialisers `ASTRA_MUTEX_INIT`, `ASTRA_COND_INIT` and `ASTRA_ONCE_INIT`; no native value is visible and no `void *` is stored. `astra_mutex_destroy` and `astra_cond_destroy` are legal only with no owner and no waiter, free what the backend allocated lazily, and leave the object equal to its initialiser so it may be used again. An object is not copied or moved after first use.
- A mutex is not recursive; unlocking or waiting with a mutex the caller does not hold returns `ASTRA_ERR_NOT_OWNER` and changes nothing.
- `astra_cond_wait_ms` takes a relative timeout in milliseconds on a monotonic clock, `0` meaning poll and `ASTRA_WAIT_FOREVER` (`UINT32_MAX`) meaning no timeout; any finite value up to `UINT32_MAX - 1` waits at least that long when returning `ASTRA_ERR_TIMEOUT`, split into steps so it never becomes an infinite wait. It returns with the mutex held when the caller held it on entry (verified by a foreign wait leaving the original owner able to unlock). libc++'s absolute wall-clock deadline stays in the `cxx` adapter, which converts it and rechecks the wall clock.
- `astra_thread_start` returns an owned `struct astra_thread *` with single-owner exclusive-access semantics: `astra_thread_join` and `astra_thread_detach` require exclusive access, consume the handle, set the caller's pointer to `NULL`, and invalidate any alias; repeated consumption through the cleared owner variable or `NULL` returns `ASTRA_ERR_INVALID`. The callback's `ASTRA_CONTEXT void *` belongs to the caller and must live until the callback returns. A failed start returns `ASTRA_ERR_NO_MEMORY` (control block) or `ASTRA_ERR_NO_RESOURCES` (system thread) and leaks nothing; joining the calling thread returns `ASTRA_ERR_DEADLOCK`; a failed system wait or close keeps the handle owned so the call can be retried.
- Base also gives `astra_thread_id` (a non-zero 64-bit process-unique number that is never reused for every SDK-started thread via `astra_thread_start` and for every host-created thread while FLS is available; on Windows Tier 0, identity and TLS slots are backed by FLS so a host that switches Windows fibers on one OS thread observes per-fiber FLS state; under Tier 0 with no `OpenThread`, `GetThreadTimes`, or PE static `.tls`, host-created threads calling `astra_thread_id` during FLS exhaustion use a zero-allocation static 256-slot fallback table keyed by `(native_tid, TEB StackBase)` with no heap leak, while an exited host thread's slot can match a later host thread reusing both native TID and stack base, and overflow beyond 256 slots uses a high-bit native TID that can change on FLS recovery or match another overflow caller reusing that native TID on any stack, all documented in `include/astra-os/thread.h` and on the site reference; mutex ownership in `astra_mutex` and libc++ `recursive_mutex` uses live native thread identity via `astra_os_mutex_owner_id` and `__astra_mutex_is_owned` and never depends on FLS or `astra_thread_id`, verified across FLS exhaustion and recovery), `astra_thread_yield`, `astra_thread_sleep_ms`, process-lifetime thread-local keys with a destructor run at thread exit (`astra_tls_create`, `astra_tls_get`, `astra_tls_set`, no destroy operation so components create once and reuse, returning `ASTRA_ERR_NO_RESOURCES` when exhausted, tested on both backends), `astra_clock_monotonic_ns` (arbitrary monotonic origin), and `astra_clock_wall_ns` (the only clock using the 1970 UTC Unix epoch, verified against an independent host wall-clock reading within 60 s), because libc++ needs each of them.
- The fake for this service (the file's Outcome) is the POSIX backend moved from `parts/cxx/threading.c`: it runs the same public interface on Linux under the thread checker with no Windows, and it gives tests a one-shot `fail_create` hook so the first start fails with zero leaks and the second succeeds without manual reset.

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `include/astra-os/thread.h` and `src/thread.c`, and build them into `AstraSDK`. Done when: a C program and a C++23 program link against base alone and call every function.
2. Move the `cxx` part onto it. Done when: the `D09 T01 §4` behaviour tests pass and `parts/cxx/threading.c` has no Windows import and no Windows-layer exemption.
3. Prove the public interface in `tests/test_thread.py`, on Windows and under the thread checker on Linux. Done when: each planted fault below fails its test.

- [x] Declare the contract above in `include/astra-os/thread.h` with a comment on every function and type, no Windows type and every untyped pointer marked. Done when: `tools/header_check.py` passes and the header compiles as C23 and C++23 with C linkage. Cheaper substitute: exposing `parts/cxx/threading_abi.h`.
- [x] Move the OS backend of `parts/cxx/threading.c` (its tier 0 Windows calls and its POSIX host) into `src/thread.c` and implement the public functions on it, adding no function to `abi/tiers.json`. Done when: `tools/check_imports.py --tier 0` accepts a C program that uses every function. Cheaper substitute: a new tier.
- [x] Add `src/thread.c` to `_astra_sdk_win_sources` of `AstraSDK` in `cmake/AstraSDK.cmake` and to `windows_layer` in `parts.json`. Done when: a C fixture and a C++23 fixture that do not compile `src/thread.c` themselves link against `AstraSDK` and run, and `python3 tools/check_parts.py` passes. Cheaper substitute: compiling the source into each fixture.
- [x] Rebuild `parts/cxx/threading.c` as an adapter over the public functions: libc++'s mutex, recursive mutex (owner and depth over `astra_mutex`), condition variable (absolute deadline converted, wall clock rechecked), once, thread, thread id, sleep, yield and TLS keys. Done when: `nm` shows `parts/cxx/threading.c` and `parts/cxx/tls.c` import no `__imp_astra$` symbol and every undefined symbol they keep is a base function. Cheaper substitute: delegating locks only.
- [x] Remove `parts/cxx/threading.c` from `windows_layer` in `parts.json`, from the `-include astra_private.h` sources and `AstraOSWinImports` link in `cmake/AstraSDK.cmake`, and from the allowed set in `tools/check_parts.py`, which accepts the base thread symbols instead. Done when: `tests/test_seed.py`'s Windows-layer list drops it and a planted Windows call in it fails `python3 tools/check_parts.py`. Cheaper substitute: keeping the exemption.
- [x] Move the `D09 T01 §4` tests in `tests/test_parts.py` to the new owner: compile `src/thread.c` with the adapter, plant the foreign-unlock mutation in `src/thread.c`, and add `include/astra-os/thread.h` and `src/thread.c` to the checker cache inputs in `tools/check_parts.py`. Done when: every behaviour assertion of those tests is kept and the mutation still fails them. Cheaper substitute: deleting the moved assertions.
- [x] Test `astra_mutex` through the public interface in `tests/fixtures/thread_test.c`: try-lock succeeds when free and fails under contention, a foreign unlock returns `ASTRA_ERR_NOT_OWNER`, and eight threads doing 100,000 lock rounds give the counted total. Done when: making `astra_mutex_unlock` a no-op fails the test within its watchdog. Cheaper substitute: one thread.
- [x] Test `astra_cond` in `tests/fixtures/thread_test.c`: a predicate wait releases and retakes the mutex, a signal wakes a worker known to be waiting, a broadcast wakes all eight waiting workers, and waiting without the mutex returns `ASTRA_ERR_NOT_OWNER`. Done when: replacing broadcast with one signal fails the test. Cheaper substitute: counting totals only.
- [x] Test timed waits in `tests/fixtures/thread_test.c` with the backend's clock hook: a 10 ms wait times out after at least 10 ms of monotonic time, an early signal returns `ASTRA_STATUS_OK`, a zero wait polls, the mutex is held on every return, and a `UINT32_MAX - 1` wait is split into steps, not made infinite. Done when: a wait that returns `ASTRA_ERR_TIMEOUT` at once fails the test. Cheaper substitute: one sleep.
- [x] Test `astra_once` in `tests/fixtures/thread_test.c`: eight threads racing see its routine run once and all observe the value it published. Done when: a once that runs the routine twice fails the test. Cheaper substitute: one caller.
- [x] Test thread ownership in `tests/fixtures/thread_test.c`: detach while the callback still runs, join after it finished, a consumed handle refused, self-join refused, an injected start failure leaking nothing, and 1,000 start and join cycles leaving no handle or control block. Done when: a join that does not free the control block fails the allocation count. Cheaper substitute: start and join only.
- [x] Test destroy and reuse in `tests/fixtures/thread_test.c`: a mutex and condition variable created, used, destroyed and used again from their initialisers, and `astra_tls_create` destructors running at thread exit. Done when: a destroy that leaves lazily allocated memory fails the allocation count. Cheaper substitute: never destroying.
- [x] Run the fixture on Windows in `tests/test_thread.py`, and natively on Linux under ThreadSanitizer, registered in the Linux pass of `tools/prove.py`. Done when: the thread checker reports nothing, the test asserts it ran instrumented, and the mutation runs stop their whole process group at a watchdog and report which step stalled. Cheaper substitute: one run on Windows.
- [x] Document the header on the site's API reference through `tools/site/build.py`. Done when: every function in `include/astra-os/thread.h` is listed with its comment and `python3 tools/site/build.py --check` passes. Cheaper substitute: header comments only.
- [x] Commit: `base: threads and locks for C programs`

**Corrected 2026-12-05 (build):** libc++ headers now include `<astra-os/thread.h>`, so the hand-run libc++ compiles in `tools/check_parts.py` and `tests/test_parts.py` add `include/`, and the C++ public-interface check accepts base's own headers under `include/astra-os/`. The adapter's test hooks moved into base's `astra_cond_wait_ms` and `astra_thread_sleep_ms`, so `parts/cxx/threading.c` includes nothing from `src/`. **Corrected 2026-12-06 (build):** `include/astra-os/file.h` already defines enumerator `ASTRA_OK` in `astra_result`, so `astra_status` in `include/astra-os/thread.h` names its zero value `ASTRA_STATUS_OK` so both headers compile together in C and C++. **Corrected 2026-12-06 (replan):** operator approved scoping host-thread FLS-exhaustion fallback in `astra_thread_id` to Tier 0 limits (no new Tier 0 imports in `abi/tiers.json`) and keeping mutex ownership independent of FLS (`docs/reviews/07-windows/D07-T01-s17-chain1.md`), with outstanding replan work to switch libc++ `recursive_mutex` to `__astra_mutex_is_owned()`, document both Tier 0 fallback limits in `include/astra-os/thread.h`, make `fail_create` one-shot, add `fail_tls_create`, check foreign `astra_cond_wait` and `wall_ns` accuracy, and require specific `FAIL: <msg>` diagnostics for every planted fault in `tests/test_thread.py`.

**Test checkpoint:** `python3 tools/build.py` exits 0 (with execution records for both Windows `WindowsBuild` and Linux `ThreadSanitizerHost` on the candidate), `python3 tools/check_parts.py` passes, and `tests/test_thread.py` fails with the expected `FAIL:` diagnostic when `astra_mutex_unlock` does nothing or any planted fault runs.

> **Verified:** 2026-12-06 | §17 | 684743863f2d816ca3f1a8f02ad46a2001200591
> **Review:** `docs/reviews/d07-t01-s17.json`

## 18. Durable document saving

A document editor saves safely only if base gives it the file operations a crash-safe save is built from, without Windows headers. Requested by Isotone (`D01 T19 §1`, shipping move in `D01 T28 §1`, Lyen `1796044569697899-d99c22`) for `isotone::core::Save`.

**Phase:** 4
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Add the functions to `abi/tiers.json` and declare them in `include/astra-os/file.h`. Done when: the import check accepts a program that uses them.
2. Prove a save survives a crash at every step in `tests/test_save.py`. Done when: the checks fail on a planted fault.

- [ ] Add the file functions a durable save needs (exclusive create, share modes, handle rename, delete on close, flush, volume information) to tier 1 in `abi/tiers.json` with what Astra-OS must give. Done when: `tools/check_imports.py` accepts the fixture at tier 1 and refuses it at tier 0. Cheaper substitute: an unchecked call.
- [ ] Create a file only if it does not exist, with the security of the folder it is made in, in `src/file.c`. Done when: a second create of the same name returns an exists error and the new file's access list equals its folder's inherited one. Cheaper substitute: create-or-truncate.
- [ ] Open a file held for reading by others and writing by no one in `src/file.c`. Done when: a second writer is refused while the handle is open and readers succeed. Cheaper substitute: no sharing control.
- [ ] Rename an open file by its handle without replacing an existing name in `src/file.c`. Done when: a rename onto an existing name returns an exists error and leaves both files intact. Cheaper substitute: rename by path with replace.
- [ ] Mark an open file to be deleted when its last handle closes in `src/file.c`. Done when: the file is gone after close, and still present after the mark is cleared. Cheaper substitute: deleting by path afterwards.
- [ ] Flush a file and its parent folder to stable storage in `src/file.c`. Done when: both calls succeed on NTFS and the folder flush returns a clear unsupported code where Windows refuses it. Cheaper substitute: flushing the file only.
- [ ] Report whether a file's volume is durable (NTFS or ReFS against FAT, exFAT or a network share) in `src/file.c`. Done when: each kind is reported right on a test volume of that kind or its recorded reply. Cheaper substitute: assuming NTFS.
- [ ] Declare these in `include/astra-os/file.h` with no Windows type and error codes for every refusal. Done when: `tools/header_check.py` passes and the header compiles as C23 and C++23. Cheaper substitute: returning bool.
- [ ] Prove a write-new, flush, rename save in `tests/test_save.py` with a process killed at each step, using `D06 T01 §3`'s streaming SHA-256 to check content. Done when: after every kill the document is either the old or the new bytes, never a mix. Cheaper substitute: one uninterrupted save.
- [ ] Commit: `base: durable document saving`

**Test checkpoint:** `python3 tools/build.py` exits 0 and `tests/test_save.py` fails when the flush before rename is removed.

## 19. Services sample program

Filed from `D07 T01 §17` completion review (`docs/reviews/07-windows/D07-T01-s17.md`) so the file-closeout `samples/services/` deliverable has an owned, stampable section.

**Phase:** 4
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Build `samples/services/` exercising each Windows service through public SDK headers at its documented tier. Done when: `tools/check_imports.py` passes and the sample compiles cleanly.
2. Run `samples/services/` on Windows and on the Linux POSIX fakes in `python3 tools/build.py`. Done when: both host runs exit 0.

- [ ] Build a runnable services sample program in `samples/services/` exercising each Windows service (`§1` through `§18`) through the public SDK headers with no Windows import outside `src/`. Done when: `samples/services/` compiles and links at the documented tier and passes `tools/check_imports.py`. Cheaper substitute: header-only compile check.
- [ ] Run `samples/services/` on Windows and run the same service tests against the POSIX fakes on Linux. Done when: both Windows and fake-host runs pass in `python3 tools/build.py`. Cheaper substitute: fake-only run.
- [ ] Commit: `samples: runnable Windows services sample`

**Test checkpoint:** `python3 tools/build.py` exits 0 and `samples/services/` runs cleanly on both Windows and the fakes.

## 20. Streaming file reader with sharing-violation status

Isotone's `isotone::core::count_log_records_at_or_above` needs to open and stream-read log files in bounded chunks through base without Windows headers while distinguishing `ERROR_SHARING_VIOLATION` and `ERROR_ACCESS_DENIED` immediately (without `astra_read`'s 2-second retry loop). Requested by Isotone (`D01 T02 §1`, shipping move in `D01 T28 §1`, Lyen `1796562377610476-92ea42`).

**Phase:** 3
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Declare `ASTRA_SHARING_VIOLATION`, `ASTRA_ACCESS_DENIED`, `astra_file_reader`, `astra_file_reader_open`, `astra_file_reader_read`, and `astra_file_reader_close` in `include/astra-os/file.h` and implement them in `src/file.c` with `docs/guide/text-and-files.md` updated. Done when: `tools/header_check.py`, `tools/check_parts.py`, and `tools/site/build.py --check` pass and `astra_read` / `astra_write` wait behavior is unchanged.
2. Add `file-reader-test` (`CMakeLists.txt`, `tests/fixtures/file_reader_test.c`), `file-reader-wait` instrumentation (extending `tests/fixtures/file_wait.c` pattern), and `tests/test_file_reader.py`. Done when: `python3 tools/prove.py .` on Windows runs the new native cases and `tests/test_seed.py` wait cases (not skipped), proving live-log sharing, bounded streaming, ownership/close, immediate refusal (1 open, 0 sleeps), and independent planted-fault refusal.

- [x] Append `ASTRA_SHARING_VIOLATION` and `ASTRA_ACCESS_DENIED` to `astra_result` (preserving `ASTRA_OK == 0`, `ASTRA_EXISTS == 1`, `ASTRA_MISSING == 2`, `ASTRA_TOO_LARGE == 3`, `ASTRA_FAILED == 4` and making the two new values distinct and `>= 5`) and declare opaque `astra_file_reader`, `astra_file_reader_open(const char *path, astra_file_reader **out)`, `astra_file_reader_read(astra_file_reader *reader, ASTRA_MEMORY void *buffer, size_t capacity, size_t *bytes_read)`, and `astra_file_reader_close(astra_file_reader *reader)` in `include/astra-os/file.h` with `ASTRA_MEMORY` and doc comments. Specify ownership and error contracts: `astra_file_reader_open` zeroes `*out` on entry when non-NULL and leaves `*out == NULL` on every failure; `astra_file_reader_read` sets `*bytes_read = 0` when non-NULL, returns `ASTRA_OK` with `*bytes_read > 0` on data, `ASTRA_OK` with `*bytes_read == 0` on EOF or `capacity == 0`, and non-`ASTRA_OK` with `*bytes_read == 0` on read failure or invalid arguments; `astra_file_reader_close` closes the handle, frees the reader, and treats `NULL` as a no-op. Done when: `tools/header_check.py` passes and compile-time assertions verify all seven `astra_result` values in C23 and C++23. Cheaper substitute: collapsing sharing/access errors into `ASTRA_FAILED` or reordering `astra_result`.
- [x] Implement `why_stream()`, `astra_file_reader_open`, `astra_file_reader_read`, and `astra_file_reader_close` in `src/file.c`, leaving `why()`, `astra_read`, and `astra_write` unchanged. `astra_file_reader_open` uses `CreateFileW` with `GENERIC_READ`, `FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE`, `OPEN_EXISTING`, `FILE_FLAG_SEQUENTIAL_SCAN`, and zero retries, capturing `GetLastError()` before `astra_free` cleanup; `astra_file_reader_read` reads no contents on open, clamps each `ReadFile` to `min(capacity, 0x100000)` into the caller's buffer, returns `ASTRA_OK` with `*bytes_read = 0` on `ERROR_BROKEN_PIPE` or 0 bytes read, and returns `why_stream(GetLastError())` immediately on any other `ReadFile` failure. Done when: live-log reads with an open append writer, rename-while-open, bounded chunking, and immediate refusals pass while `tests/test_seed.py` held-file tests stay green. Cheaper substitute: reusing `astra_read`'s 2-second wait loop, buffering the whole file, or omitting `FILE_SHARE_WRITE | FILE_SHARE_DELETE`.
- [x] Document `ASTRA_SHARING_VIOLATION`, `ASTRA_ACCESS_DENIED`, and the streaming reader in `docs/guide/text-and-files.md` (`reviewed=2026-12-06`): update the whole-file statement at the top, update the result table, show an `astra_file_reader_open` / `astra_file_reader_read` / `astra_file_reader_close` loop that consumes `*bytes_read` bytes and distinguishes read failure from EOF, and explain which operations wait (`astra_read`, `astra_write`) vs fail immediately (`astra_file_reader_open`, `astra_file_reader_read`). Done when: `python3 tools/site/build.py --check` passes. Cheaper substitute: leaving the guide incomplete or stale.
- [x] Add `file-reader-test` (`CMakeLists.txt`, `tests/fixtures/file_reader_test.c`), `ReadFile`/`CreateFileW`/`Sleep` instrumentation (extending `tests/fixtures/file_wait.c` or a sibling `file-reader-wait` fixture), and `tests/test_file_reader.py` verifying: live-log read with append writer open and rename-while-open, empty file, multi-chunk + short final read with `ReadFile` request-size and zero-read-on-open checks, locked second chunk returning `ASTRA_FAILED` with `*bytes_read == 0` immediately, held file (`ASTRA_SHARING_VIOLATION`, 1 open, 0 sleeps), directory (`ASTRA_ACCESS_DENIED`, 1 open, 0 sleeps), missing file (`ASTRA_MISSING`), invalid arguments and `capacity == 0`, early close and close-after-failure releasing the handle for immediate exclusive reopen in the same process, Tier 0 import check, C23/C++23 enum value assertions, and independent planted-fault tests for both `ERROR_SHARING_VIOLATION` and `ERROR_ACCESS_DENIED`. Done when: `python3 tools/prove.py .` runs on Windows without skipping the native or legacy wait suites and fails specifically on each planted fault. Cheaper substitute: WSL-only run or happy-path read only.
- [x] Commit: `base: streaming file reader with sharing-violation status`

**Test checkpoint:** `python3 tools/prove.py .` exits 0 with native Windows execution of `tests/test_file_reader.py` and `tests/test_seed.py` wait tests, `python3 tools/header_check.py` and `python3 tools/site/build.py --check` pass, and each independent planted-fault test (`ERROR_SHARING_VIOLATION -> ASTRA_FAILED` and `ERROR_ACCESS_DENIED -> ASTRA_FAILED`) fails with its expected status diagnostic.

> **Verified:** 2026-12-07 | §20 | c60249eedf635f0fc544d5f5c5b9d130c656b4bd
> **Review:** `docs/reviews/d07-t01-s20.json`

## 21. Clipboard fixture P3 polish

Filed from `D07 T01 §2` reconciliation (`docs/reviews/07-windows/D07-T01-s2.md`, `HIGHEST: P3`) to clean up two fixture error-handling edges and confirm the phase-run record note.

**Phase:** 99
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Check the readiness-file write return value and free the unpublished `HGLOBAL` if `GlobalLock` fails in `tests/fixtures/test_clipboard.c`. Done when: both error paths return failure cleanly with zero handle leak.
2. Confirm `docs/phase-runs/2026-12-12-phase-2.md` attributes `D07 T01 §2`'s completion review to candidate `3d49cdc` (recorded in `4791214`). Done when: the run log matches `docs/reviews/07-windows/D07-T01-s2.md`.

- [ ] Check the readiness-file write result at `tests/fixtures/test_clipboard.c` and return failure immediately if signal creation fails. Done when: a failed ready-file write exits non-zero instead of timing out the parent test. Cheaper substitute: ignoring the return value.
- [ ] Free the `GlobalAlloc` handle when `GlobalLock` returns NULL in `tests/fixtures/test_clipboard.c`. Done when: `GlobalFree` runs on the lock-failure path before returning error. Cheaper substitute: freeing only inside the lock-success branch.
- [ ] Confirm `docs/phase-runs/2026-12-12-phase-2.md` cites candidate `3d49cdc` (recorded in `4791214`) for `D07 T01 §2`'s completion review. Done when: the run log matches the findings file.
- [ ] Commit: `tests: clipboard fixture P3 polish`

**Test checkpoint:** `python3 -B -m unittest tests.test_ui.ClipboardTests` exits 0 and `python3 scripts/todo-graph.py validate` exits 0.

## Verification

- Each service works from `samples/services/` on Windows, and the same tests pass on the fakes.
- `python3 scripts/todo-graph.py validate` and `python3 scripts/todo-graph.py plan --check` pass.
