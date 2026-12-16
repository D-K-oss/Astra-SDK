---
schema_version: 1
id: first-controls
domain: 01-interface
status: active
title: "TODO-01 -- Interface Engine and First Controls"
---

# TODO-01 -- Interface Engine and First Controls

> **Goal:** Astra UI draws and runs the first four Windows 11 controls from WinUI's own templates, in portable C that uses no floating point and calls no operating system function.

> **Current state:** **Groomed 2026-11-23:** `windows-host` was never met in WSL, so §1, §6 and §7 could not start; `todo/plan.json` now proves it with a probe. §8 to §18 were missing. Measured 2026-11-23 at `237b2e9`. `ui/theme.c` resolves every WinUI brush and number for three themes, `ui/draw.c` draws rounded shapes, `ui/button.c` draws the standard, accent and subtle button directly, and `reference/` draws the same cases with real WinUI. 16 cases at 100 percent compare: straight edges within 1 of 255, standard corners within 3, accent corners within 27. There is no element tree, layout, text, input or animation.

## Inputs

- `docs/specs/2026-11-23-interface-and-apps-design.md`: the approved design.
- `tools/winui/pin.json`: the WinUI commit (MIT) that every value and behaviour comes from.
- `abi/tiers.json`: the only Windows functions the Windows layer may call.
- `todo/01-interface/TODO-02-text.md`: the text engine beyond the first lines of §5.
- -> XREF: D09 T05 §1 -- the stable draw interface for outside toolkits, over the engine built here

## Outcome

- The four controls match real WinUI in every state, theme and scale within the limits of `tests/test_ui.py`.
- `tests/test_ui.py` compiles `ui/` with the OS flags and finds no undefined symbol beyond four memory routines.

**Adjacency:** all=not-applicable (a drawing and control library holds no records, settings or reports)

**Adjacency rationale:** Programs own data and settings; this library owns only how controls look and behave.

## Implementation Order

| Order | Section | Deliverable | Depends On | Status |
| ----- | ------- | ----------- | ---------- | ------ |
| 1 | §1 | Exact corner smoothing | -- | [x] |
| 2 | §2 | Template compiler | -- | [x] |
| 3 | §3 | Element tree and layout | §2, §17 | [x] |
| 4 | §4 | Visual states and animation | §3 | [x] |
| 5 | §5 | Text in fixed point | §1, §17 | [x] |
| 6 | §6 | Input, focus and the Windows layer | §4, §5 | [x] |
| 7 | §7 | Button, toggle switch, text box and list view | §6, §8, §9, §14, §17, T02 §2, T02 §5, T02 §6, D07 T01 §2 | [ ] |
| 8 | §8 | Host callback table | §3 | [x] |
| 9 | §9 | Dirty rectangles and frame timing | §4, §8 | [x] |
| 10 | §10 | Clips, opacity and layers | §1, §17 | [x] |
| 11 | §11 | Transforms and pictures | §10 | [x] |
| 12 | §12 | Shadows and materials | §8, §10 | [x] |
| 13 | §13 | Paths, arcs and gradients | §1, §17 | [x] |
| 14 | §14 | Theme, accent and contrast changes while running | §4, §8 | [x] |
| 15 | §15 | Theme transitions | §4, §11 | [x] |
| 16 | §16 | Remaining panels | §3 | [x] |
| 17 | §17 | Reference program for any control | -- | [x] |
| 18 | §18 | Drawing speed budgets | §9, §10, §12 | [x] |
| 19 | §19 | Corner smoothing doc polish | §1 | [x] |
| 20 | §20 | Native 150% DPI fractional layout | §17 | [ ] |
| 21 | §21 | Transition and bench P3 polish | §15, §18 | [x] |

## 1. Exact corner smoothing

> **Started:** 2026-11-24T00:16Z

**Corrected 2026-11-24:** re-planned with `todo-graph.py replan`; the build first began at 2026-11-23T23:55:00Z; its review chain is kept as `docs/reviews/01-interface/D01-T01-s1-chain1.md`.

The accent button differs from real WinUI by up to 27 of 255 at corner pixels, while straight edges differ by at most 1. WinUI's outer radius is the corner plus half the border; its curve smoothing is softer than the exact area.

**Corrected 2026-11-24:** Direct measurement of real WinUI 3 on Windows 11 (`reference/App.xaml.cs` probes at radii 4, 8, 16 and scales 1, 1.5, 2) proved that WinUI 3 / Direct2D per-primitive GPU antialiasing is itself asymmetric on symmetric shapes: on a 48x48 white-on-black `Border`, the four corners differ from each other by 8 to 24 of 255 (4-way reflection lower bound 4 to 12); on `accent Normal Dark/Light`, the measured corner error under horizontal and vertical reflection symmetry is 14 of 255 (down from 27 of 255 with an exact circle). The actual WinUI geometry rule is `CGeometryBuilder::CalculateRoundedCornersRectangle` (`dxaml/xcp/core/core/elements/geometry.cpp`, edge-wise proportional corner clamping and ±thickness/2 offsets) combined with Direct2D cubic-bezier quarter-circle chord flattening by Wang's formula at `D2D1_DEFAULT_FLATTENING_TOLERANCE = 0.25` px (`N=2` for `r<=2.9`, `N=4` for `r<=11.6`, `N=8` for `r<=46.4`, `N=16` for `r<=185.6`, up to `N=256` for signed 16.16 radii `< 32,768` px). `**Needs:**` includes `display-session` for WinUI capture. `tests/fixtures/control_shots.c` accepts the 7 accent shades from `cases.json["accents"]` (falling back to `tests/fixtures/accents.h`) and renders all 26 cases (16 standard/accent buttons + 9 symmetric probes + 1 asymmetric 40x20 probe). `tests/test_ui.py` verifies exact expected case identities independently of `cases.json` (rejecting duplicates, omissions, or mismatched pixel dimensions for each case's scale), enforces edge <= 1, standard button corner <= 6, accent button corner <= 14 (down from 27; exact circle fails at 27), and probes <= 40 (exact circle fails on r=8 at 47, r=16 at 44, r=32 at 58; old clamping fails on `probe-asym-s1` at 255). Subtle button reference coverage belongs to `D01 T01 §7`, while `ui_tests.c` checks subtle corners. `docs/guide/button.md` is updated and verified with `python3 tools/site/build.py --check`.

**Phase:** 1
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Add the 9 symmetric radius probes (4, 8, 16, white on black, no border, at scales 1, 1.5, and 2) and 1 asymmetric corner-radii probe (40x20, top-left radius 16, other corners 0) to `reference/App.xaml.cs`, run `reference/run.py`, and compress the frames into `tests/reference/` with `cases.json` recording `scale`, `width`, `height`, and `radii` per case. Done when: all 26 `.bgra.z` frames (16 button/accent + 10 probes) and updated `cases.json` are in `tests/reference/`.
2. Inspect `dxaml/xcp/core/core/elements/geometry.cpp` (`CGeometryBuilder::ClampCornerRadii` / `CalculateRoundedCornersRectangle`) and the probe frames, update `ui/draw.c` (edge-wise proportional corner fitting and D2D Wang-formula chord flattening) and `ui/draw.h` (public fitting contract), document separately what comes from `CGeometryBuilder` and what coverage rule was inferred from measured frames, and update `tests/fixtures/control_shots.c` to consume `cases.json["accents"]` and render all 26 cases. Done when: `tests/test_ui.py` passes with edge <= 1, standard corner <= 6, accent corner <= 14, and probes <= 40.
3. Update `docs/guide/button.md` with the verified limits and probe coverage and verify `python3 tools/site/build.py --check`. Done when: the site check passes.

- [x] Draw the 9 symmetric radius probe frames (radii 4, 8, 16, white on black, no border) at scales 1, 1.5 and 2 and 1 asymmetric probe (40x20, top-left 16, other corners 0) in `reference/App.xaml.cs` and store compressed `.bgra.z` frames in `tests/reference/`. Done when: all 10 probe frames are in `tests/reference/` and `tests/reference/cases.json` records `scale`, `width`, `height`, and corner radii per case. Cheaper substitute: scaling one bitmap.
- [x] Update `fit()` in `ui/draw.c` and the contract in `ui/draw.h` to match WinUI's edge-wise proportional corner clamping (`CGeometryBuilder::CalculateRoundedCornersRectangle`), implement D2D Wang-formula chord flattening in fixed point in `ui/draw.c`, and comment separately what comes from `CGeometryBuilder` and what coverage rule was inferred from measured frames. Done when: `ui/draw.c` predicts every symmetric and asymmetric probe pixel within 40 of 255 in `tests/test_ui.py` (beating the exact circle's 44 to 58 and old clamping's 255) and `ui_tests.c` checks asymmetric fitting and subtle corners. Cheaper substitute: a per-control lookup table.
- [x] Update `tests/fixtures/control_shots.c` to take the captured accent palette from `tests/reference/cases.json` and render all button and probe cases, and tighten `tests/test_ui.py` to require the exact 26 case identities independently of the manifest, verify pixel dimensions against logical bounds and scale, enforce edge <= 1, standard corner <= 6, accent corner <= 14, and probes <= 40 (subtle button reference coverage belongs to `D01 T01 §7`). Done when: `python3 tools/build.py` passes, restoring the old curve fails, and unit tests prove missing probes, relabelled scales, or different host accent palettes are caught. Cheaper substitute: excluding corner pixels.
- [x] Update `docs/guide/button.md` with the verified limits and probe coverage and check its source excerpt. Done when: `python3 tools/site/build.py --check` exits 0. Cheaper substitute: leaving stale tolerance numbers in the guide.
- [x] Commit: `ui: corners match WinUI`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-11-24 | §1 | 78ed5edee4701fa53bda6fe762efb225b579fc36
> **Review:** `docs/reviews/d01-t01-s1.json`

## 2. Template compiler

> **Started:** 2026-11-24T00:46Z

WinUI's control templates hold the element tree, bindings, visual states and timings. `tools/winui/resources.py` already resolves 1,934 brushes and 444 numbers; this compiles the templates themselves.

**Corrected 2026-11-24:** The compiler inputs are the four controls in the pinned WinUI `git archive` commit (`tools/winui/pin.json`): `DefaultButtonStyle`, `AccentButtonStyle`, and `SubtleButtonStyle` (`Button_themeresources.xaml`); `DefaultToggleSwitchStyle` (`ToggleSwitch_themeresources.xaml`); `DefaultTextBoxStyle` including nested `DeleteButtonStyle` (`TextBox_themeresources.xaml`); `ListView` default style including `ItemsPanel` (`ItemsStackPanel`), `ItemContainerTransitions`, and `Border > ScrollViewer > ItemsPresenter` (`dxaml/xcp/dxaml/themes/generic.xaml:9284-9346`); and `DefaultListViewItemStyle` + `ListViewItemExpanded` (`ListViewItem_themeresources.xaml`). `tools/winui/templates.py` resolves timing and key-spline string resources (`Common_themeresources_any.xaml` etc.) into typed millisecond durations and 16.16 fixed-point splines (failing on unresolved references), maps private-use `SymbolThemeFontFamily` glyphs (`&#xE711;`, `&#xE73E;`) to portable `enum astra_icon_id` values (refusing unmapped glyphs), tracks exact attribute/element `<file>:<line>` including multiline attributes, refuses unknown elements, properties, animations, binding modes, and converters, and emits portable fixed-point C tables in `ui/template.h`, `ui/template_data.h`, and `ui/template_data.c` (with MIT notice and doc comments). `.github/workflows/build.yml` (`ubuntu-latest`) fetches the pinned sparse WinUI checkout (cached by `tools/winui/pin.json`) so CI executes `--check` drift tests. `tests/fixtures/ui_tests.c` and `tests/test_ui.py` verify decoded C tables (hierarchy, nested templates, bindings/TargetNullValue, state groups, exact brush/value/timing/spline/icon values), independent drift on `.h` and `.c` without auto-repair, all 5 refusal categories with exact multiline line numbers, and guide pages `docs/guide/button.md` and `docs/guide/testing.md` are reviewed with `python3 tools/site/build.py --check`.

**Phase:** 1
**Needs:** none
**Surface:** no

**Build order:**

1. Write portable template types in `ui/template.h` and the compiler in `tools/winui/templates.py` over the pinned checkout. Done when: Button (`DefaultButtonStyle`, `AccentButtonStyle`, `SubtleButtonStyle`), ToggleSwitch (`DefaultToggleSwitchStyle`), TextBox (`DefaultTextBoxStyle` + `DeleteButtonStyle`), ListView (`ListView`), and ListViewItem (`DefaultListViewItemStyle`, `ListViewItemExpanded`) compile with resolved timings, splines, and SDK icon IDs, and `--list` names every element and state.
2. Emit C tables in `ui/template_data.h` and `ui/template_data.c`, wire sparse WinUI checkout in `.github/workflows/build.yml`, add C and Python verification tests in `tests/fixtures/ui_tests.c` and `tests/test_ui.py`, and review `docs/guide/button.md` and `docs/guide/testing.md`. Done when: `python3 tools/build.py` and `python3 tools/site/build.py --check` pass.

- [x] Parse `ControlTemplate`, `ItemsPanelTemplate`, setters, bindings (including `TargetNullValue`), visual states, transitions, storyboards, timing/spline resources, and SDK icon mappings in `tools/winui/templates.py` and emit portable fixed-point C tables in `ui/template.h`, `ui/template_data.h`, and `ui/template_data.c`. Done when: all 8 styles (including `ListView`, nested `DeleteButtonStyle` and `Thumb.Template`, resolved timing/spline values, and portable `astra_icon_id` values) compile, `--list` round-trips every element and state, and `tests/fixtures/ui_tests.c` plus `tests/test_ui.py` verify decoded C table values (failing on value-only corruption such as swapped brush IDs or dropped fallbacks). Cheaper substitute: hand-written C for each control.
- [x] Refuse an unknown element, unknown property, unknown animation, unknown binding mode, or unknown converter with exact `<file>:<line>` (including multiline attributes) in `tools/winui/templates.py`. Done when: five separate fixture templates in `tests/test_ui.py` (including a multiline attribute case) each fail with non-zero exit and the exact offending file and line. Cheaper substitute: ignoring unknown items.
- [x] Add `--check` drift tests (verifying `.h` and `.c` independently in scratch without auto-repair) in `tests/test_ui.py`, provision the pinned sparse WinUI checkout in `.github/workflows/build.yml`, and review `docs/guide/button.md` and `docs/guide/testing.md`. Done when: `python3 tools/build.py` and `python3 tools/site/build.py --check` pass and portable OS compilation passes. Cheaper substitute: skipping drift checks on CI.
- [x] Commit: `ui: compile WinUI control templates`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-11-24 | §2 | c04706def209d5a16e3391476b178e10eaf46a9d
> **Review:** `docs/reviews/d01-t01-s2.json`

## 3. Element tree and layout

> **Started:** 2026-11-24T22:57Z

The engine that measures and arranges the compiled elements: Grid, StackPanel, Border, ContentPresenter, with layout rounding as WinUI does it.

**Corrected 2026-11-24:** Add `ASTRA_ELEM_STACK_PANEL` to `astra_element_kind` in `ui/template.h` and map `<StackPanel>` (plus `Orientation`, `Spacing`) in `tools/winui/templates.py` (without altering existing `ui/template_data.{h,c}` enum values). Implement the portable freestanding (no floats, no OS calls, no libc) element tree, property storage, live `TemplateBinding` forwarding from templated parent (ignoring non-visual transition records such as `ASTRA_ELEM_BRUSH_TRANSITION`), ancestor-bubbling measure/arrange invalidation, template instantiation (`astra_tree_instantiate_template` from `ui/template_data.c` resolving theme resources via `astra_value(palette, id)` from `ui/theme.h:54`), and transactional caller-supplied allocator (`astra_allocator`) in `ui/tree.h` and `ui/tree.c` so any allocation failure returns failure while leaving the tree unchanged with zero leaks. Implement WinUI plateau layout rounding (`astra_layout_round`, ported from pinned `uielement.cpp:4881-4915` and `inlined.cpp:127-130`: `floor(v * scale + 0.5) / scale` in 16.16 fixed point, honoring `use_layout_rounding` true/false), unbounded measure constraint `ASTRA_FIXED_INF = INT32_MAX`, measure/arrange core (`Margin`, `Min`/`Max`/`Width`/`Height`, `HorizontalAlignment`/`VerticalAlignment`, `Visibility`, `FlowDirection` RTL mirroring), and the four panels (`Grid` including its own `Padding`/`BorderThickness` per `Grid.cpp:986`, `RowDefinitions`/`ColumnDefinitions` Pixel/Auto/Star with `Min`/`Max`, `RowSpacing`/`ColumnSpacing`, `RowSpan`/`ColumnSpan`, and finite vs unbounded measurement; `StackPanel` vertical/horizontal + `Spacing` ignoring `Collapsed` children + `Padding`/`BorderThickness`; `Border` with `BorderThickness`/`Padding`; and `ContentPresenter` with `BorderThickness`/`Padding` + `HorizontalContentAlignment`/`VerticalContentAlignment`) in `ui/layout.h` and `ui/layout.c`. Register `ui/tree.c` and `ui/layout.c` in `parts.json` under `"ui"` and review `docs/guide/drawing.md`, `docs/guide/button.md`, and `docs/guide/testing.md` (documenting what the offline fixture and live Hyper-V receipt each prove). Extend `reference/App.xaml.cs` and `reference/Dump.cs` with an opt-in `layout_at_scale` mode (default `false`, leaving all committed `tests/reference/` frames unchanged) that bypasses `Viewbox` enlargement, scales every logical layout input (`Width`, `Height`, `Min`/`Max`, `Margin`, `Padding`, `BorderThickness`, `Spacing`, `RowSpacing`, `ColumnSpacing`, `GridLength` pixel and row/column min/max) by `scale` at 100% host DPI, records `layout_capture_mode` (`"scaled-inputs"`), `layout_scale`, and `DesiredSize`, and adds support for `ContentPresenter` children/content alignment, `Visibility`, `MaxWidth`/`MaxHeight`, `UseLayoutRounding`, and object `{length, min, max}` row/column definitions. Add a committed WinUI-captured five-scale (`1.0`, `1.25`, `1.5`, `2.0`, `3.0`) panel layout oracle `tests/fixtures/layout_reference.json` with fractional positions distinguishing plateau rounding from enlargement, and include `tests/fixtures/layout_reference.json` in `tools/winvm/live.py` `COVERED` (with a `tests/test_winvm.py` regression proving one altered rectangle makes a pass owed). Verify baseline + per-allocation failure + unchanged state + retry + zero leaks, collapse/restore + child replacement + ancestor remeasurement, instantiated `Button` with sized child + asymmetric local `Padding` override/clear, compiled `<StackPanel>` template instantiation, finite vs unbounded `DesiredSize` + `Rect`, `tests/reference/cases.json` button rects, and explicit required case/node assertions across all 5 scales in `tests/fixtures/ui_tests.c`, `tests/test_ui.py`, and live Hyper-V VM `tests/test_live.py` (`python3 tools/winvm/live.py`).

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Add `ASTRA_ELEM_STACK_PANEL` to `ui/template.h` and `<StackPanel>` to `tools/winui/templates.py`, write `ui/tree.h`, `ui/tree.c`, `ui/layout.h`, and `ui/layout.c`, register the new sources in `parts.json`, and review `docs/guide/drawing.md`, `docs/guide/button.md`, and `docs/guide/testing.md`. Done when: `ASTRA_TEMPLATE_BUTTON` and a compiled `<StackPanel>` template instantiate with verified hierarchy and `astra_value`-resolved properties, and `python3 tools/check_parts.py` + `python3 tools/site/build.py --check` pass.
2. Port WinUI's `LayoutRound` and measure/arrange rules for `Grid` (including own `Padding`/`BorderThickness`), `StackPanel`, `Border`, and `ContentPresenter` from the pinned WinUI source, extend `reference/App.xaml.cs`, `reference/Dump.cs`, and `tools/winvm/live.py` (`COVERED`), capture the 5-scale (`1.0`, `1.25`, `1.5`, `2.0`, `3.0`) WinUI layout oracle `tests/fixtures/layout_reference.json` in the Hyper-V VM, and add C/Python/live-VM geometry and mutation tests in `tests/fixtures/ui_tests.c`, `tests/test_ui.py`, `tests/test_winvm.py`, and `tests/test_live.py`. Done when: `python3 tools/build.py`, `python3 tools/winvm/live.py`, and `python3 tools/site/build.py --check` exit 0.

- [x] Implement the tree, properties, live `TemplateBinding` forwarding, template instantiation (`astra_value`), and invalidation in `ui/tree.h` and `ui/tree.c` with a caller-supplied allocator (`astra_allocator`), plus `<StackPanel>` support in `ui/template.h` and `tools/winui/templates.py`. Done when: `tests/fixtures/ui_tests.c` proves baseline layout, observable failure on every injected allocation with unchanged tree/geometry and successful retry with zero leaks, collapse/restore, child replacement, ancestor remeasurement, `Button` local `Padding` override/clear, and compiled `<StackPanel>` template instantiation. Cheaper substitute: a fixed array.
- [x] Implement WinUI layout rounding (`use_layout_rounding` on/off), `ASTRA_FIXED_INF` unbounded measurement, and measure/arrange for `Grid` (with own `Padding`/`BorderThickness`, Pixel/Auto/Star, `Min`/`Max`, spans, spacing), `StackPanel` (vertical/horizontal, `Spacing`, `Collapsed`), `Border`, and `ContentPresenter` (content alignment, RTL) in `ui/layout.h` and `ui/layout.c` and register in `parts.json`. Done when: desired sizes and element rectangles equal those dumped by `reference/` across `tests/fixtures/layout_reference.json` and `tests/reference/cases.json`. Cheaper substitute: fixed offsets.
- [x] Extend `reference/App.xaml.cs` and `reference/Dump.cs` with `layout_at_scale` (`"scaled-inputs"`, `DesiredSize`, `ContentPresenter`, `Visibility`, `MaxWidth`/`MaxHeight`, `UseLayoutRounding`, row/col `Min`/`Max`), add `tests/fixtures/layout_reference.json` to `tools/winvm/live.py` `COVERED`, capture the 5-scale (`1.0`, `1.25`, `1.5`, `2.0`, `3.0`) WinUI layout oracle in the Hyper-V VM, and verify explicit required cases and nodes in `tests/test_ui.py`, `tests/test_winvm.py`, and `tests/test_live.py`. Done when: `tests/test_ui.py` compares `ui/layout.c` rectangles and desired sizes at all five scales and `python3 tools/winvm/live.py` verifies the oracle against real WinUI.
- [x] Commit: `ui: element tree and layout`

**Test checkpoint:** `python3 tools/build.py`, `python3 tools/winvm/live.py --check`, and `python3 tools/site/build.py --check` exit 0, and the new tests fail when their production change is reverted.

> **Verified:** 2026-11-25 | §3 | 66c68845104c2efa45e9813370571578800b37d1
> **Review:** `docs/reviews/d01-t01-s3.json`

## 4. Visual states and animation

> **Started:** 2026-11-25T02:45Z

States, transitions and storyboards run from a caller-supplied clock, so a frame can be drawn for any instant.

**Corrected 2026-11-25:** Implement portable freestanding (no floats, no OS calls, no libc) fixed-point animation evaluation in `ui/animate.h`/`ui/animate.c`, compiled visual-state execution in `ui/states.h`/`ui/states.c`, and non-destructive visual-state layout override support in `ui/tree.h`/`ui/tree.c`, registering `ui/animate.c` and `ui/states.c` in `parts.json` under `"ui"` (`cmake/AstraSDK.cmake` discovers `ui/*.c` automatically) and adding `ui/animate.h,ui/states.h` to `docs/guide/drawing.md` `sources=` (reviewed `2026-11-25`). `ui/animate.{h,c}` provides: (a) high-precision cubic Bezier `KeySpline` evaluation (`astra_spline_eval(x1, y1, x2, y2, t)` and exact-ratio `astra_spline_eval_ratio(x1, y1, x2, y2, num, den)`) solving `B_x(u) = num / den` in 32.32 / 64-bit integer arithmetic via monotonic bisection without pre-quantizing time to 16.16, so track outputs match exact double-precision XAML cubic Bezier curves within 1 raw 16.16 unit at every millisecond including `1 ms / 83 ms` on `{0,0,0,1}`, endpoints, and descending tracks; (b) unsigned 32-bit wrap-safe elapsed time `(uint32_t)(now_ms - start_ms)` (valid for elapsed `< 2^31` ms), clamping before normalization and widening to `int64_t` before endpoint arithmetic; (c) track evaluators (`astra_anim_eval_fixed`, `astra_anim_eval_color`, `astra_anim_eval_object`) covering `ASTRA_ANIM_OBJECT_KEYFRAMES` (discrete typed values), `ASTRA_ANIM_DOUBLE`, `ASTRA_ANIM_DOUBLE_KEYFRAMES` (`ASTRA_KF_DISCRETE`, `ASTRA_KF_LINEAR_DOUBLE`, `ASTRA_KF_SPLINE_DOUBLE`, `ASTRA_KF_EASING_DOUBLE`), `ASTRA_ANIM_COLOR_KEYFRAMES` (`ASTRA_KF_LINEAR_COLOR` with both `ASTRA_TVAL_COLOR` and `ASTRA_TVAL_BRUSH` endpoints including `ASTRA_CONTRAST` palettes, implicit start before first key, and multi-key tracks from 0), `ASTRA_ANIM_REPOSITION_THEME` (PVL 367 ms, cubic Bezier `0.1, 0.9, 0.2, 1.0`, independently animating `from_val` on X and `from_y_val` on Y to 0, supporting both literal `ASTRA_TVAL_FIXED` and `ASTRA_TVAL_BINDING`), `ASTRA_ANIM_FADE_IN_THEME` / `ASTRA_ANIM_FADE_OUT_THEME` (167 ms linear `Opacity` to `ASTRA_ONE` / `0`), `ASTRA_ANIM_DRAG_OVER_THEME` (200 ms cubic Bezier `0.1, 0.9, 0.2, 1.0` directional offset on `DragOverX`/`DragOverY` with sign `-` for `Left`/`Top` and `+` for `Right`/`Bottom`), `ASTRA_ANIM_DRAG_ITEM_THEME` (240 ms `ScaleX`/`ScaleY` to `1.05` and `Opacity` multiplier `0.65` per pinned `ThemeAnimations.cpp`), and `ASTRA_ANIM_DROP_TARGET_THEME` (240 ms `ScaleX`/`ScaleY` to `0.95` per pinned `ThemeAnimations.cpp`); (d) `astra_brush_transition` (83 ms straight ARGB 4-channel interpolation, including alpha, on Button `ContentPresenter` `Background` only, per `ASTRA_ELEM_BRUSH_TRANSITION`; `BorderBrush` switches immediately at `t = 0`), retargeting seamlessly from the current presentation ARGB on mid-flight interruption even without an intervening draw; (e) `reduced_motion` snapping both newly started and currently in-flight animations/transitions (including both X and Y reposition axes) to their end state on the same tick (`now_ms == start_ms`) with `is_animating == false`, and allowing later transitions to animate when re-enabled. `ui/states.{h,c}` provides `astra_state_machine` over compiled `astra_template` tables (`ui/template_data.c`) supporting up to 8 independent state groups, WinUI transition selection (`VisualStateManager.cpp:219-252`: case-insensitive state name matching, retaining the last default `(NULL,NULL)` transition, and strict-greater-than first-win scoring across exact `(from,to)`=3, destination-only `(NULL,to)`=2, source-only `(from,NULL)`=1), zero-track generated transitions (`duration_ms > 0, anim_count == 0`, interpolating affected outgoing properties smoothly back to destination/base values over `duration_ms`), caller-supplied bindings (`astra_states_set_binding`) with `{ThemeResource ...}` fallback resolution (e.g. TextBox `PlaceholderForeground` resolving caller binding when supplied or `{ThemeResource TextControlPlaceholderForeground*}` fallback when absent, and unbound `TemplateSettings.*` offsets defaulting cleanly to `0`), outgoing-state removal within only the changed group, no-op `false` return on repeating the current state or unknown state, `astra_states_apply_to_tree` connecting layout-affecting presentation values (`Width`, `Height`, `Margin`, `Visibility`, `HorizontalAlignment`, `VerticalAlignment`, `BorderThickness`) to `astra_tree` without losing underlying local values, and `astra_states_draw_button` reading solely the state machine's resolved `Background` (as straight ARGB during transition or brush when settled), `BorderBrush`, and `BackgroundSizing`. Verify in `tests/fixtures/ui_tests.c` and `tests/test_ui.py`: (1) `astra_states_draw_button` on settled frames (`now_ms >= start_ms + 83` or `reduced_motion`) matches `astra_draw_button` byte-for-byte across all 24 Dark/Light x Standard/Accent/Subtle x 4-state frames, PLUS a custom-template test proving changing one compiled brush changes `astra_states_draw_button` pixels and checking `Foreground` + `AnimatedIcon.State` setters; (2) `astra_spline_eval` and `astra_anim_eval_fixed` match exact double-precision Bezier within 1 raw 16.16 unit at 11+ ticks (including `1 ms / 83 ms`, wrap-crossing `0xFFFFFFF0u`, late sample, descending track), ToggleSwitch composed knob position (`KnobTranslateTransform.X + SwitchKnob.RepositionX`) matches for `Off -> On`, `On -> Off`, partial drag release, and unbound default 0, plus a 2D reposition test verifying independent X/Y literal + binding offsets reaching 0 and snapping under `reduced_motion`; (3) Button 83 ms `Background` `BrushTransition` checks straight ARGB alpha + composited center pixel on a dark backdrop on standard Dark Button (`0x0FFFFFFF -> 0x15FFFFFF`) and RGB channels on Accent Button at 21 ms and 62 ms, immediate `BorderBrush` switch at 0 ms, continuous ARGB handoff on interruption at 40 ms without an intervening draw, and settled frame at 83 ms; (4) wildcard scoring `(A->*)` vs `(*->B)` + case-insensitive matching + last-default `(NULL,NULL)` retention, independent groups + mid-flight reversal + repeat/unknown no-op, TextBox `Focused -> Normal` with and without caller `PlaceholderForeground` binding plus nested `DeleteButton` press while TextBox stays `Focused`, ListViewItemExpanded `DisabledStates`/`MultiSelectStates` (visibility either side of 333 ms)/`DataVirtualizationStates`/`ReorderHintStates`/`DragStates` including directional `DragOver`, `DragItem`, `FadeIn`/`FadeOut`, `DropTarget`, and interior + settled values on both 200 ms generated returns (`NoReorderHint`, `NotDragging`), `astra_states_apply_to_tree` proving layout measured/arranged geometry changes on ToggleSwitch `Pressed` and ListViewItem `MultiSelectEnabled` and restores the underlying local value when cleared, `astra_anim_eval_color` (`ASTRA_TVAL_COLOR` + `ASTRA_TVAL_BRUSH` + `ASTRA_CONTRAST`), and `reduced_motion` active/mid-flight/re-enable.

**Phase:** 1
**Needs:** none
**Surface:** no

**Build order:**

1. Write `ui/animate.h`, `ui/animate.c`, `ui/states.h`, `ui/states.c`, add visual-state layout override support in `ui/tree.h`/`ui/tree.c`, register `ui/animate.c` and `ui/states.c` in `parts.json` under `"ui"`, and update `docs/guide/drawing.md`. Done when: `python3 tools/check_parts.py` and `python3 tools/site/build.py --check` pass and Button, ToggleSwitch, TextBox (including nested DeleteButton), and ListViewItemExpanded state machines resolve expected brushes, transforms, visibility, and layout overrides.
2. Add comprehensive spline/clock-wrap/color/object-keyframe, ToggleSwitch composed knob + 2D reposition, Button 83 ms ARGB brush-transition + interruption + custom-brush parity, wildcard/default priority, independent-group, TextBox binding/fallback + nested DeleteButton, ListViewItem multi-select/drag/fade/generated-return, layout-tree integration, and reduced-motion tests in `tests/fixtures/ui_tests.c` and `tests/test_ui.py`. Done when: `python3 tools/build.py` and `python3 tools/site/build.py --check` exit 0.

- [x] Run state groups, transitions, bindings/fallbacks, layout overrides, and setters in `ui/states.h`/`ui/states.c` and `ui/tree.h`/`ui/tree.c`. Done when: every settled state (`Normal`, `PointerOver`, `Pressed`, `Disabled`) of `ASTRA_TEMPLATE_BUTTON`, `ASTRA_TEMPLATE_BUTTON_ACCENT`, and `ASTRA_TEMPLATE_BUTTON_SUBTLE` in Dark and Light themes produces the exact same frame as `astra_draw_button` (0 pixel diffs), and ToggleSwitch, TextBox, and ListViewItemExpanded state values and layout overrides match WinUI. Cheaper substitute: keeping `ui/button.c`.
- [x] Implement high-precision cubic Bezier key splines, keyframe tracks, theme animations (`Reposition`, `FadeIn`, `FadeOut`, `DragOver`, `DragItem`, `DropTarget`), generated transitions, and ARGB `BrushTransition` in `ui/animate.h`/`ui/animate.c`. Done when: values at 10+ instants (including `1 ms / 83 ms`) match the exact XAML-defined cubic Bezier curve within 1 raw 16.16 unit and mid-flight brush transitions interpolate ARGB and retarget cleanly. Cheaper substitute: linear steps.
- [x] Honour the reduced-animation setting (`reduced_motion`) in `ui/animate.c` and `ui/states.c`. Done when: a test sees the exact end state on the first frame (`now_ms == start_ms`) with `astra_states_is_animating == false`, both for newly started and interrupted transitions, and animation resumes when cleared.
- [x] Commit: `ui: visual states and animation`

**Test checkpoint:** `python3 tools/build.py`, `python3 tools/check_parts.py`, and `python3 tools/site/build.py --check` exit 0, and the new tests fail when their production change is reverted.

> **Verified:** 2026-11-25 | §4 | 2e0fa09c93330d9c301539ba1b543a871f0860f9
> **Review:** `docs/reviews/d01-t01-s4.json`

## 5. Text in fixed point

> **Started:** 2026-11-25T11:06Z

Glyph outlines, hinting-free smoothing, shaping order for left-to-right text and line layout, with no floating point.

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `ui/font.c` reading TrueType and OpenType outlines. Done when: every glyph of Selawik and Cascadia Code draws.
2. Write `ui/text.c`. Done when: advance widths equal DirectWrite's for the same font.

- [x] Parse tables with bounds checks in `ui/font.c`. Done when: a libFuzzer run of 60 seconds on native Linux finds nothing. Cheaper substitute: trusting the file.
- [x] Rasterise outlines with the coverage code of `ui/draw.c`. Done when: glyph boxes and advances equal `reference/` output. Cheaper substitute: floating point.
- [x] Break and align lines in `ui/text.c`. Done when: the same paragraph breaks at the same words as a WinUI TextBlock using Segoe UI. Cheaper substitute: breaking on spaces only.
- [x] Commit: `ui: text without floating point`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-09 | §5 | 6f9649303261977983421ca68b9b55e63d939320
> **Review:** `docs/reviews/d01-t01-s5.json`

## 6. Input, focus and the Windows layer

> **Started:** 2026-12-09T12:25Z

Pointer, keyboard, text input and focus move through the tree; `src/window.c` becomes the thin Windows layer.

**Corrected 2026-12-09:** `ui/input.h` and `ui/input.c` already provide `astra_node_device_transform`, `astra_node_transformed_logical_bounds`, `astra_input_to_local`, and `astra_input_hit_test`; `ui/tree.h` already carries `bool is_focused`. Extend `ui/tree.h`/`ui/tree.c` with focus and input properties (`is_enabled`, `is_tab_stop`, `is_hit_test_visible`, `tab_index` default `INT32_MAX`, `tab_navigation` Local/Cycle/Once, `access_key` scalar, `focus_state` Unfocused/Pointer/Programmatic/Keyboard, `use_system_focus_visuals`, `focus_visual_margin` default `-3` DIPs, `focus_visual_primary_thickness` default `2` DIPs, `focus_visual_secondary_thickness` default `1` DIP) with clean setters and `astra_node_is_effectively_enabled`. Extend `ui/input.h`/`ui/input.c` with `astra_input_state`, pointer hit-testing (skipping disabled, non-hit-test-visible, or collapsed subtrees), pointer capture, press-leave-release click cancellation (and press-leave-reenter-release click firing), cancel/removal cleanup (`astra_input_notify_node_removed` clearing dangling pointers), wheel/key/text bubbling from target to root, and WinUI 3 two-ring keyboard focus visual rendering (`astra_input_draw_focus_visual`, ported from pinned `FocusRectManager.cpp`: outer ring expanded by `-focus_visual_margin` with `ASTRA_BRUSH_FocusStrokeColorOuterBrush` and `r_outer = r_ctrl - margin`, inner ring inset by `primary_thickness` with `ASTRA_BRUSH_FocusStrokeColorInnerBrush` and `r_inner = max(0, r_outer - primary_thickness)`, drawn ONLY when `focus_state == ASTRA_FOCUS_KEYBOARD && use_system_focus_visuals`, supporting Dark, Light, Contrast, DPI 100%-300%, transforms, and clips). Add `ui/focus.h`/`ui/focus.c` (registered in `parts.json` under `"ui"` and `docs/guide/drawing.md` `sources=`) implementing WinUI 3 focus traversal: `Tab`/`Shift+Tab` ascending `tab_index` with tree-preorder tie-break and `Local`/`Cycle`/`Once` container modes, `XYFocus` directional arrow movement (`Left`/`Right`/`Up`/`Down`, RTL-aware, shadow-band overlap + Euclidean distance scoring per `XYFocusAlgorithms.cpp`), `AccessKey` case-insensitive activation, pointer vs keyboard vs programmatic focus transitions, and `astra_focus_notify_node_removed` cleanup. Extend `include/astra-os/window.h` and `src/window.c` inside Tier 1 (`abi/tiers.json`, zero new DLL imports) with `ASTRA_POINTER_WHEEL` (`WM_MOUSEWHEEL`/`WM_MOUSEHWHEEL` + `ScreenToClient`), `ASTRA_POINTER_CANCEL` (`WM_CAPTURECHANGED`/`WM_POINTERCAPTURECHANGED`), `ASTRA_KEY_UP` (`WM_KEYUP`/`WM_SYSKEYUP`), `ASTRA_TEXT_INPUT` (`WM_CHAR`/`WM_UNICHAR` with UTF-16 surrogate pair assembly into `uint32_t codepoint`), `ASTRA_TOUCH_DOWN`/`ASTRA_TOUCH_MOVE`/`ASTRA_TOUCH_UP`/`ASTRA_TOUCH_CANCEL` (`WM_POINTERDOWN`/`WM_POINTERUPDATE`/`WM_POINTERUP`/`WM_POINTERCAPTURECHANGED`), `ASTRA_DPI_CHANGED` (`WM_DPICHANGED`), and modifier flags (`GetKeyState`). Verify with `tests/fixtures/test_input_focus.c` (`test-input-focus` Tier 0), `tests/test_ui.py` (portable OS compile check, Tier 1 import check, recorded event sequences, focus order, two-ring focus visual pixel checks in Dark/Light/Contrast and pointer-focus suppression), and real WinUI 3 live comparison in `tests/test_live.py` (`test_live_focus_order_and_focus_visual_match_sdk` comparing Tab order across a gallery page and keyboard-focused Button two-ring pixels against `reference/`).

**Corrected 2026-12-09 (plan review):** Addresses all 13 Plan Review findings:
(1) Voluntary capture release vs stolen capture: `astra_window_state` tracks `releasing_capture` during `WM_LBUTTONUP` (delivering `ASTRA_POINTER_UP` before `ReleaseCapture()`) so normal inside release fires exactly one click and only external `WM_CAPTURECHANGED` emits `ASTRA_POINTER_CANCEL`.
(2) Full `astra_event` payload (`x`, `y`, `dx`, `dy`, `key`, `codepoint`, `pointer_id`, `mods` bitmask `ASTRA_MOD_SHIFT`/`CTRL`/`ALT`, `dpi`, `scale`, `device` mouse/touch) plus portable adapter `astra_input_from_window_event` tested end-to-end through `src/window.c`'s `WndProc` (wheel axis/delta, client coords, modifiers on down/up, DPI change + hit position).
(3) Per-contact touch capture table (up to 16 simultaneous contacts by `pointer_id`) in `ui/input.c`, `WM_POINTERDOWN`/`UPDATE`/`UP`/`CAPTURECHANGED` converting screen coords via `ScreenToClient` and returning `0` so Windows suppresses synthesized compatibility mouse messages; cancelling one contact leaves another intact.
(4) Automatic subtree detach/destroy/disable/collapse cleanup wired directly inside `ui/tree.c` (`astra_tree_remove_child`, `astra_tree_replace_child`, `astra_tree_destroy`, `astra_node_set_enabled`, `astra_node_set_visibility`) via tree observer hooks registered by `astra_input_state` and `astra_focus_state`, safe during in-progress event bubbling and clearing dangling targets/focus without caller-issued cleanup.
(5) WinUI `XYFocus` arrow navigation (`ASTRA_XY_FOCUS_AUTO`/`DISABLED`/`ENABLED`, default `AUTO` = disabled unless opted in) with projection + navigation history + distance strategy per pinned `XYFocus.cpp` and `XYFocusKeyboardNavigationTests.cs`, respecting consumed arrows and RTL mirroring.
(6) Access keys: `WM_SYSKEYDOWN` / `WM_SYSKEYUP` routed with `ASTRA_MOD_ALT` (passing unhandled Windows shortcuts like `Alt+F4` to `DefWindowProcW`), multi-char access key strings (`char access_key[8]`, matching `AccessKey.cpp:46-55`) activated only in Alt access-key mode so ordinary typing is never consumed, with prefix/tooltip display deferred to `D05 T01 §4`.
(7) Explicit routed-event contract (`astra_routed_event` with `original_target`, `current_target`, `handled` bubbling child->root, template-child press targeting owning control, default focus/activation running only when unhandled).
(8) Per-window UTF-16 `pending_high_surrogate` in `astra_window_state`, `WM_UNICHAR` returning `TRUE` on `UNICODE_NOCHAR` (`0xFFFF`), invalid-scalar rejection, and surrogate reset on `WM_KILLFOCUS`/`WM_DESTROY`.
(9) Matched SDK/WinUI focus scene in `§6` (conflicting insertion vs `TabIndex`, tied indices, nested `Local`/`Cycle`/`Once`, disabled/collapsed controls, empty focus scope); full gallery walk stays in `§7`.
(10) Per-edge `astra_thickness focus_visual_margin` and `FocusRectManager.cpp:68-89` corner adjustment (preserving zero-radius corners, `r -= (m1 + m2) / 2` for nonzero corners) plus reading effective styled `FocusVisualPrimaryBrush`/`SecondaryBrush` and `PrimaryThickness`/`SecondaryThickness` overrides.
(11) Padded WinUI reference scene with keyboard-vs-unfocused pixel diff proving both rings are captured, plus successive SDK paint-path frames proving dirty-rect erasure of A's outer ring when moving focus to B, pointer/programmatic suppression, `use_system_focus_visuals=false`, transform, clip, Dark/Light/Contrast, and scale.
(12) Register `ui/focus.h`, `ui/focus.c`, `ui/input.h`, `ui/input.c`, and `tests/fixtures/test_input_focus.c` in `tools/winvm/live.py` `COVERED`, register `test-input-focus` (Tier 0) and `test-window-input` (Tier 1) in `CMakeLists.txt`, and run the live comparison in CI `live` job.
(13) Update `docs/guide/first-window.md` and `docs/guide/drawing.md` (`sources=` + `reviewed=2026-12-09`) and pass `python3 tools/site/build.py --check`.

**Phase:** 1
**Needs:** windows-host
**Surface:** yes
**Fidelity:** real WinUI at the pinned commit, drawn by `reference/`; the limits are in `tests/test_ui.py`.
**Job:** the user reads and operates the control exactly as on Windows 11.
**Treatment:** WinUI's own states, sizes, timings and focus visual; Selawik or Segoe text in the same rectangle.
**Chrome:** none of its own; the gallery window hosts it.

**Build order:**

1. Write `ui/input.c` and `ui/focus.c`. Done when: a recorded event list gives the expected states.
2. Extend `src/window.c` with wheel, text input, touch and DPI changes inside tier 1. Done when: the import check passes.

- [x] Hit-test, capture and route pointer events in `ui/input.c`. Done when: press, leave and release cancels a click. Cheaper substitute: per-control hit tests.
- [x] Tab, arrow and access-key movement in `ui/focus.c` ported from WinUI's focus rules. Done when: the order equals real WinUI for the gallery page. Cheaper substitute: creation order.
- [x] Draw the two-ring focus visual only for keyboard focus in `ui/input.c`. Done when: the frame equals `reference/`. Cheaper substitute: a single outline.
- [x] Commit: `ui: input, focus and the Windows layer`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-10 | §6 | eb5ae0133513ce87a1a5d1ef9c4b01c0eb933445
> **Review:** `docs/reviews/d01-t01-s6.json`

## 7. Button, toggle switch, text box and list view

The first four controls from compiled templates, with behaviour ported from the pinned MIT source and the file named beside it.

**Phase:** 2
**Needs:** windows-host, display-session
**Surface:** yes
**Fidelity:** real WinUI at the pinned commit, drawn by `reference/`; the limits are in `tests/test_ui.py`.
**Job:** the user reads and operates the control exactly as on Windows 11.
**Treatment:** WinUI's own states, sizes, timings and focus visual; Selawik or Segoe text in the same rectangle.
**Chrome:** none of its own; the gallery window hosts it.

**Build order:**

1. Write `ui/controls/` for the four. Done when: every state equals `reference/` in dark, light and contrast at 100 to 300 percent.
2. Write `samples/gallery/main.c`. Done when: the four work by keyboard alone.

- [ ] Replace `ui/button.c` with the compiled button and its click, repeat and key rules. Done when: the old comparison still passes. Cheaper substitute: keeping both.
- [ ] Build the toggle switch with drag in `ui/controls/toggle.c`. Done when: drag, click and Space give WinUI's results. Cheaper substitute: click only.
- [ ] Build the text box with caret, selection, clipboard and undo in `ui/controls/textbox.c`. Done when: a recorded key script gives the same text and selection as WinUI. Cheaper substitute: append-only input.
- [ ] Build the list view with selection modes and virtual rows in `ui/controls/listview.c`. Done when: 100,000 rows scroll with at most the visible rows drawn. Cheaper substitute: drawing all rows.
- [ ] Name every `.c` below `ui/` in `ui/sources.json` as portable or optional, read by `cmake/AstraSDK.cmake` and the portable test of `tests/test_ui.py`; both read only `ui/*.c` today. Done when: an unnamed file is refused, optional files stay out of the portable build, a Windows call planted in `ui/controls/` and one in `ui/dialogs/` each fail the portable test. Cheaper substitute: a folder at a time.
- [ ] Show the list view's hover, pressed, selected and focus states in `ui/controls/listview.c`. Done when: every state of the pinned ListViewItem template matches. Cheaper substitute: hover and selected.
- [ ] Add the gallery page and its keyboard walk to `tests/test_ui.py`. Done when: the walk passes on Windows.
- [ ] Commit: `ui: the first four controls`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

## 8. Host callback table

> **Started:** 2026-11-25T03:48Z

The portable engine asks its host for everything the system owns: memory, time, clipboard, cursor, caret timing, input method, opening a link, sound, files and the screen reader. One table of callbacks, filled in by the Windows layer here and by the OS there.

**Corrected 2026-11-25:** Define the versioned and sized portable host callback table `astra_host` (`ASTRA_HOST_VERSION = 2`, accepting `version` in `[1, ASTRA_HOST_VERSION]` and refusing `version == 0` or `version > ASTRA_HOST_VERSION` with `ASTRA_HOST_INVALID`; minimum readable prefix `offsetof(astra_host, ctx) + sizeof(host->ctx)`; `ASTRA_HOST_V1_SIZE` covering the v1 prefix `{version, size, ctx, alloc, realloc, free, now_ms}`; v2 adding clipboard `clipboard_get_utf8`/`clipboard_set_utf8`, `set_cursor`, `caret_blink_ms`, `ime_set_rect`, `open_url`, `play_sound`, `file_pick`, and screen-reader `announce`; `astra_host_result` with `ASTRA_HOST_OK`, `ASTRA_HOST_UNSUPPORTED`, `ASTRA_HOST_INVALID`, `ASTRA_HOST_FAILED`, `ASTRA_HOST_CANCELLED`) in `ui/host.h` and portable freestanding safe-default wrappers (`astra_host_accept`, `astra_host_require`, `astra_host_allocator`, and one wrapper per callback) in `ui/host.c`. Require a partial memory callback set (missing any of `alloc`, `realloc`, or `free`) to be refused as a unit so allocations always have a matching release. Define explicit output contracts when callbacks are absent (`*out_len = 0` and NUL-terminated buffer for `clipboard_get_utf8`/`file_pick` returning `ASTRA_HOST_UNSUPPORTED`, `*out_ms = 530` returning `ASTRA_HOST_UNSUPPORTED` for `caret_blink_ms`, `0` for `now_ms`, caller-owned output buffers and borrowed `const char *` input strings). Register `ui/host.c` in `parts.json` under `"ui"`. Implement the Windows host initializer `astra_win_host_init` with a distinct header stem `include/astra-os/win_host.h` (forward-declaring `struct astra_host` so consumers need only `AstraSDK`'s `include/` path and `tools/site/build.py` publishes both `api-host.html` and `api-win_host.html`) and `src/host.c` (registered in `cmake/AstraSDK.cmake`), filling memory (`HeapAlloc` when `ptr == NULL` in `realloc`, `HeapFree` when `new_size == 0`, `HeapReAlloc` otherwise), monotonic `now_ms` (`QueryPerformanceCounter`/`QueryPerformanceFrequency`), and cursor (`LoadCursorW`/`SetCursor`, retaining the requested client cursor on `astra_window` across `WM_SETCURSOR` in `src/window.c`), using only Tier 0/1 imports from `abi/tiers.json`. Wire `samples/window/main.c` to use `astra_win_host_init` (driving cursor and monotonic clock through the table) and review `docs/guide/drawing.md` (adding `ui/host.h` to `sources=`), `docs/guide/first-window.md`, and `docs/guide/own-program.md`. Add `tests/fixtures/test_host.c` (`test-host` CONSOLE TIER 1 in `CMakeLists.txt`) implementing a recording host and verifying: (1) genuinely shorter v1 backing struct accepted by `astra_host_accept`, absent trailing slot, present NULL slot, partial memory callback set refused as a unit, and incompatible version (`0` and `99`) refused with exact names/return codes/output states; (2) empty and NULL table safe defaults across all wrappers plus `astra_tree`/`astra_layer_ctx`/`astra_state_machine`; (3) real consumers driven by the recording host (`astra_tree` first child append via `realloc(NULL, ...)`, growth preserving children, refusal preserving children, zero-leak teardown, `astra_layer_ctx`, `astra_state_machine` transition driven by advancing host clock) plus all 10 wrapper domains forwarding `ctx`, arguments, results, and outputs in exact recorded order; (4) live `astra_win_host_init` memory (`realloc(NULL, ...)` first append, resize, free), monotonic clock, and non-arrow cursor selection retained across `WM_SETCURSOR` followed by restoration to arrow. Run `test-host.exe` in `tests/test_ui.py` and refactor `Portable` to run the same freestanding symbol checker on both clean `ROOT/ui` and a planted-import temp copy (asserting clean compilation and that the planted symbol appears in the unresolved set).

**Phase:** 1
**Needs:** none
**Surface:** no

**Build order:**

1. Write `ui/host.h`, `ui/host.c`, `include/astra-os/host.h`, and `src/host.c`, register `ui/host.c` in `parts.json` and `src/host.c` in `cmake/AstraSDK.cmake`, wire `samples/window/main.c` through `astra_win_host_init`, and update `docs/guide/drawing.md`. Done when: `python3 tools/check_parts.py`, `python3 tools/site/build.py --check`, and `cmake --build build/linux --target hello-window` pass.
2. Add `tests/fixtures/test_host.c` (recording host, version/size compatibility, empty-table safety, Windows host callbacks) in `CMakeLists.txt`, and wire `test-host.exe` + the planted-import negative check in `tests/test_ui.py`. Done when: `python3 tools/build.py`, `python3 tools/check_parts.py`, and `python3 tools/site/build.py --check` exit 0.

- [x] Define the table, its version and its size field in `ui/host.h`. Done when: a host built for an older version (smaller `size`) is accepted by `astra_host_accept` and its missing callbacks are refused by exact name via `astra_host_require` without out-of-bounds reads. Cheaper substitute: a global per service.
- [x] Give every callback a defined answer when it is absent in `ui/host.c`. Done when: `test-host.exe` runs every callback wrapper and `astra_tree`/`astra_layer_ctx`/`astra_state_machine` with an empty or NULL table without crashing. Cheaper substitute: requiring all callbacks.
- [x] Fill the memory, time and cursor callbacks in `src/host.c` (`include/astra-os/host.h`). Done when: `samples/window/main.c` runs through `astra_win_host_init` and `test-host.exe` proves Tier 0/1 memory, monotonic time, and cursor callbacks. Cheaper substitute: direct calls from `ui/`.
- [x] Write a recording host in `tests/fixtures/test_host.c`. Done when: `test-host.exe` invokes all 10 callback domains and reads back every call and argument in exact order. Cheaper substitute: a mock per test.
- [x] Refuse a system call from `ui/` in `tests/test_ui.py`. Done when: a planted OS import in a temporary copy of `ui/` fails the portable freestanding build test. Cheaper substitute: review.
- [x] Commit: `ui: the host callback table`

**Test checkpoint:** `python3 tools/build.py`, `python3 tools/check_parts.py`, and `python3 tools/site/build.py --check` exit 0, and the new tests fail when their production change is reverted.

> **Verified:** 2026-11-25 | §8 | d4a96fa3364f8cccac2e8f6f3e14f74cf1f5797a
> **Review:** `docs/reviews/d01-t01-s8.json`

## 9. Dirty rectangles and frame timing

> **Started:** 2026-11-25T04:19Z

A frame redraws only what changed, and nothing runs when nothing changes.

**Corrected 2026-11-25:** Implement portable freestanding (no floats, no OS calls, no libc) dirty-rectangle collection and bounded merging in `ui/dirty.h`/`ui/dirty.c` and demand-driven frame scheduling in `ui/frame.h`/`ui/frame.c`, registering both in `parts.json` under `"ui"` and adding `ui/dirty.h,ui/frame.h` to `docs/guide/drawing.md` `sources=` (`reviewed=2026-11-25`). `ui/tree.{h,c}` adds `paint_dirty`, `had_prev_rect`, and `prev_absolute_rect` on `astra_node` plus a `pending_damage` queue on `astra_tree` so detaching, replacing, or destroying any painted subtree (`astra_tree_remove_child`, `astra_tree_replace_child`, `astra_tree_destroy_subtree`) preserves its old visible bounds before unlinking/freeing. `ui/dirty.{h,c}` provides `astra_irect`, `astra_dirty_list` (capacity `ASTRA_DIRTY_MAX_RECTS = 16`, viewport `[0, width) x [0, height)`, tracking `last_scale` so scale changes automatically dirty the full viewport), `astra_dirty_add` and `astra_dirty_add_scaled` (scaling logical edges by `scale` in 64-bit fixed point before outward pixel rounding `floor(left/top)` / `ceil(right/bottom)` and viewport clipping, discarding empty/offscreen rects), deterministic min-waste-area merging (lowest `(i, j)` pair tie-break) keeping `count <= 16` while covering 100% of all added rects, `astra_dirty_collect_tree` (draining `tree->pending_damage` and walking the live tree with ancestor-collapse tracking to catch appeared, collapsed/reopened, ancestor-moved, resized, and `paint_dirty` nodes), and `astra_dirty_push_clip` (safely handling `astra_layer_push_clip_rect` refusal without corrupting outer clips or losing pending damage). `ui/frame.{h,c}` provides `astra_frame_scheduler` with generation-based acknowledgement (`astra_frame_begin_paint` / `astra_frame_on_painted` preserving damage queued during paint), `needs_final_frame` delivery when an animation settles or snaps via `reduced_motion`, and demand-driven `astra_frame_step` calling the host's frame-request callback only while dirty or animating (0 calls when idle). Extend `include/astra-os/window.h` and `src/window.c` (using only Tier 1 `InvalidateRect`, `BeginPaint`, `SetDIBitsToDevice`, `SetTimer`, `KillTimer`, `PostMessageW` from `abi/tiers.json`) with `astra_dirty_rect dirty` and `bool full_redraw` on `astra_canvas`, optional `void (*tick)(struct astra_window *)` on `astra_window`, `bool astra_window_invalidate` / `bool astra_window_invalidate_rects` (returning `false` before open, after close where `window->native` is cleared to `NULL`, or on empty rect), `astra_window_request_frame` / `astra_window_cancel_frame` (one-shot `SetTimer` waking `GetMessageW` for animations and going silent when settled), `event_damaged` tracking so explicit damage inside `event()` is not overwritten with a full-client `InvalidateRect(NULL)` while existing `return true` callers keep full repaints, and persistent `window->buffer` with exact top-down band blitting (`canvas.pixels + dy * width`, `biHeight = -dh`) plus full redraw on resize/stride/scale change. Update `docs/guide/first-window.md` (`reviewed=2026-11-25`). Add `tests/fixtures/test_dirty.c` (`test-dirty` CONSOLE TIER 1 in `CMakeLists.txt`, run in `tests/test_ui.py` `Drawing`) proving: (1) 10,000 random tree mutations (add, destroy-before-collect, replace, ancestor-move, resize, collapse/reopen, recolor) redrawn partially equal a full redraw byte-for-byte; (2) distant two-control changes leave intervening area untouched, 17-rect known min-waste pair + deterministic tie case, empty/clipped input schedules 0 work, 1,000 random rects merge to `<= 16` covering 100%, fractional partly-offscreen rect at 150% matches independent expected pixel box, and clip-push refusal preserves outer clip and pending damage; (3) `astra_frame_scheduler` makes 0 requests over 10,000 ms idle, preserves damage queued during paint, delivers the final frame on settlement and `reduced_motion` snap, and wakes a real `astra_window` via `astra_window_request_frame` through an `astra_state_machine` transition then stops firing; (4) `WM_MOUSEMOVE` pointer hover on one button invalidates only that button's `canvas.dirty` and visits only those pixels; (5) asymmetric pattern first paint, partial band paint, exposure, stride-changing resize (`full_redraw` checks), and `astra_window_invalidate` refusal before open and after close.

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Add `paint_dirty`/`prev_absolute_rect`/`pending_damage` in `ui/tree.{h,c}`, write `ui/dirty.{h,c}` and `ui/frame.{h,c}`, register both in `parts.json`, extend `include/astra-os/window.h` and `src/window.c`, and update `docs/guide/drawing.md` and `docs/guide/first-window.md`. Done when: `python3 tools/check_parts.py` and `python3 tools/site/build.py --check` pass and `test-dirty.exe` builds.
2. Add `tests/fixtures/test_dirty.c` in `CMakeLists.txt` and wire `test-dirty.exe` in `tests/test_ui.py`. Done when: `python3 tools/build.py`, `python3 tools/check_parts.py`, and `python3 tools/site/build.py --check` exit 0.

- [x] Collect changed rectangles from the tree in `ui/dirty.h`/`ui/dirty.c` and `ui/tree.h`/`ui/tree.c`. Done when: random changes drawn partially equal a full redraw, byte for byte, 10,000 times. Cheaper substitute: redrawing the window.
- [x] Merge rectangles under a fixed limit in `ui/dirty.c`. Done when: 1,000 changes give at most 16 rectangles that cover them all. Cheaper substitute: one bounding box.
- [x] Ask the host for the next frame only while an animation or change is pending, in `ui/frame.h`/`ui/frame.c`. Done when: an idle window makes no call for 10 seconds. Cheaper substitute: a steady timer.
- [x] Pass the rectangles to Windows in `include/astra-os/window.h` and `src/window.c`. Done when: a hover over one button paints only its area, read from the update region. Cheaper substitute: painting everything.
- [x] Bring back a frame after the window is moved, covered or resized, in `src/window.c`. Done when: the pixels equal a fresh draw. Cheaper substitute: waiting for the next change.
- [x] Commit: `ui: dirty rectangles and frame timing`

**Test checkpoint:** `python3 tools/build.py`, `python3 tools/check_parts.py`, and `python3 tools/site/build.py --check` exit 0, and the new tests fail when their production change is reverted.

> **Verified:** 2026-11-25 | §9 | ce0d5b83fe1761976a498a33a61fc079a828bdfe
> **Review:** `docs/reviews/d01-t01-s9.json`

## 10. Clips, opacity and layers

> **Started:** 2026-11-24T23:38Z

Rounded clips, opacity over a group and nested layers, as pop-ups, cards and disabled content need them.

**Corrected 2026-11-24:** Export shared rounded-rectangle coverage (`astra_shape_coverage`) from `ui/draw.h`/`ui/draw.c` and add an optional `struct astra_layer_ctx *layers` field to `astra_surface` (NULL by default, preserving all existing initializers and the opaque `0x00RRGGBB` canvas contract) so `astra_fill`, `astra_stroke`, and `astra_draw_button` automatically honor active clips, active fallback opacity, and active offset premultiplied-RGBA layers. Implement portable freestanding (no floats, no OS calls, no libc) growable rectangular and rounded-rectangle clip stacks in `ui/clip.h`/`ui/clip.c` (caller-supplied `astra_allocator`, intersected integer bounds, `bool` push leaving the stack unchanged on growth failure). Implement portable freestanding bounded premultiplied-RGBA offscreen layers in `ui/layer.h`/`ui/layer.c` with: (a) bounds intersected against parent layer and active clip box BEFORE checking `bytes_used + needed_bytes <= memory_limit`, refusing over-budget buffers before calling `alloc.alloc` and tracking cumulative live buffer bytes across nested layers; (b) `astra_layer_result` (`ASTRA_LAYER_OK`, `ASTRA_LAYER_FALLBACK`, `ASTRA_LAYER_ERR`) where `ASTRA_LAYER_FALLBACK` pushes a direct-draw frame multiplying group opacity into child draws while honoring outer clips and matching `astra_layer_pop`, and `ASTRA_LAYER_ERR` leaves stack state unchanged; (c) growable stacks supporting arbitrary interleaved clip-inside-layer and layer-inside-clip nesting beyond depth 32. Register `ui/clip.c` and `ui/layer.c` in `parts.json` under `"ui"`, add `ui/draw.h`, `ui/draw.c`, `ui/clip.h`, `ui/clip.c`, `ui/layer.h`, and `ui/layer.c` to `tools/winvm/live.py` `COVERED`, and review `docs/guide/drawing.md` (documenting push/pop/fallback contract), `docs/guide/button.md`, and `docs/guide/testing.md`. Verify in `tests/fixtures/ui_tests.c`, `tests/test_ui.py`, `tests/test_winvm.py`, and live Hyper-V VM `tests/test_live.py` (`python3 tools/winvm/live.py`): (1) `astra_draw_button` inside an offset layer with a rounded clip crossing fill and stroke; (2) oversized contrasting child clipped by rect/rounded-rect at 100%, 150%, 200%, 300%, empty clip intersection, and post-pop sibling, plus a real WinUI rounded-clip + group-opacity scene compared in the Hyper-V VM (straight edges <= 2, rounded corners <= 40); (3) group opacity at 0, 128, and 255 over a colored background checking untouched pixel, overlapping opaque children (no bleed-through), and translucent/antialiased child premultiplication; (4) exact-fit, over-budget, cumulative nested over-budget (recording allocator proves refused buffer is never requested), parent-pop capacity reuse, and injected stack-growth/buffer-alloc failures with sibling integrity and retry; (5) deterministic random tree of depth 40 (> 32) with interleaved clip-inside-layer and layer-inside-clip matching an independent plain reference renderer at max depth and after unwinding.

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Export `astra_shape_coverage` and wire `surface->layers` in `ui/draw.{h,c}`, write `ui/clip.{h,c}` and `ui/layer.{h,c}`, register both in `parts.json`, add `ui/{draw,clip,layer}.{h,c}` to `tools/winvm/live.py` `COVERED`, and review `docs/guide/drawing.md`, `docs/guide/button.md`, and `docs/guide/testing.md`. Done when: `python3 tools/check_parts.py` and `python3 tools/site/build.py --check` pass and `ui/` builds freestanding without floats or OS calls.
2. Cover `astra_draw_button` under clip+layer, rounded/rect clips at 100% to 300% + empty intersection + post-pop sibling, group opacity at 0/128/255 with translucent child, cumulative `memory_limit` + recording allocator + allocation-failure stack recovery, depth-40 (> 32) interleaved random tree vs plain reference renderer, and live Hyper-V WinUI clip+opacity comparison in `tests/fixtures/ui_tests.c`, `tests/test_ui.py`, `tests/test_winvm.py`, and `tests/test_live.py`. Done when: `python3 tools/build.py`, `python3 tools/winvm/live.py`, and `python3 tools/site/build.py --check` exit 0.

- [x] Clip drawing (`astra_fill`, `astra_stroke`, `astra_draw_button`) to rectangles and rounded rectangles in `ui/clip.{h,c}` and `ui/draw.{h,c}`. Done when: oversized contrasting children, empty intersections, post-pop siblings, and 100% to 300% rounded-clip frames (including real WinUI clip+opacity in the Hyper-V VM) match within stated limits. Cheaper substitute: rectangles only.
- [x] Draw a group with one opacity through a bounded premultiplied-RGBA layer in `ui/layer.{h,c}`. Done when: group opacity at 0, 128, and 255 over a colored background matches exact source-over math for untouched, overlapping opaque (no bleed-through), and translucent/antialiased child pixels, including `astra_draw_button` in an offset layer. Cheaper substitute: opacity on each child.
- [x] Enforce cumulative `memory_limit` across nested layers and recover cleanly from allocation failure in `ui/layer.{h,c}` and `ui/clip.{h,c}`. Done when: a recording allocator proves over-budget buffers are never requested, parent pop frees budget for reuse, and injected stack-growth or buffer failures leave outer clips intact, draw every element without crashing, preserve subsequent siblings, retry cleanly, and leak zero bytes. Cheaper substitute: a crash.
- [x] Nest clips and layers to arbitrary depth (> 32) in `ui/layer.{h,c}`. Done when: a deterministic random tree of depth 40 with interleaved clip-inside-layer and layer-inside-clip equals a plain independent reference renderer byte-for-byte at max depth and after unwinding. Cheaper substitute: one level or a fixed 32-entry stack.
- [x] Commit: `ui: clips, opacity and layers`

**Test checkpoint:** `python3 tools/build.py`, `python3 tools/winvm/live.py`, `python3 tools/winvm/live.py --check`, and `python3 tools/site/build.py --check` exit 0, and the new tests fail when their production change is reverted.

> **Verified:** 2026-11-25 | §10 | 66c68845104c2efa45e9813370571578800b37d1
> **Review:** `docs/reviews/d01-t01-s10.json`

## 11. Transforms and pictures

> **Started:** 2026-11-25T05:00Z

Moving, scaling and turning elements, and drawing a picture held in memory.

**Corrected 2026-11-25:** Folded all 7 Plan Review findings into the contract. Implement portable freestanding (no floats, no libc, no OS calls) 2D affine transforms in `ui/transform.h`/`ui/transform.c`, premultiplied picture and nine-slice rendering in `ui/picture.h`/`ui/picture.c`, and transform-aware pointer hit-testing in `ui/input.h`/`ui/input.c`, registering all three in `parts.json` under `"ui"` and adding `ui/transform.h,ui/picture.h,ui/input.h` to `docs/guide/drawing.md` `sources=` (`reviewed=2026-11-25`). (1) **Precision & matrix contract (`ui/transform.{h,c}`):** store `astra_transform` coefficients `m11, m12, m21, m22, dx, dy` in signed 64-bit **Q30** fixed point (`ASTRA_TR_ONE = 1LL << 30`, supporting `+/- 2^33` coordinates and linear precision `< 2^-28` so `(1920, 0)` rotated 30 degrees has `< 0.0001 px` error, far below `1/256 px`); use row-vector WinUI/Direct2D convention `x' = x*m11 + y*m21 + dx`, `y' = x*m12 + y*m22 + dy` (`astra_transform_multiply(a, b)` applies `a` then `b`); angles are `astra_fixed` (16.16) degrees with integer Q30 trig (`astra_sin_deg`, `astra_cos_deg`, `astra_tan_deg`); `astra_transform_skew` (refusing undefined `90 + 180k` tangents and overflow without mutating `out`), `astra_transform_multiply`, `astra_transform_invert` (128-bit determinant/adjugate, refusing any singular matrix including zero scale and `(45, 45)` skew or unrepresentable inverse without mutating `out`), `astra_transform_point` (round-to-nearest Q30 -> 16.16), and `astra_transform_rect_bounds` (outward floor/ceil) all return `bool` and leave outputs untouched on failure or overflow. (2) **Shared node-local-to-device transform contract (`ui/tree.{h,c}`, `ui/dirty.c`, `ui/input.{h,c}`):** extend `astra_node` with `bool has_render_transform`, `astra_transform render_transform`, `astra_fixed render_transform_origin_x`, `render_transform_origin_y` (normalized 16.16 `[0..ASTRA_ONE]`, default 0, 0), and setters `astra_node_set_render_transform` / `astra_node_clear_render_transform` (marking paint dirty); define one shared `astra_node_device_transform(node, scale, out)` composing local origin, node `render_transform`, RTL-aware `absolute_rect` offset, ancestor `render_transform` chain, and `scale` to device pixels; `ui/dirty.c` (`astra_dirty_collect_tree`) and `ui/tree.c` (`record_detached_damage`) use this same transform to compute and save transformed bounds so set/replace/clear/detach invalidate both old and new painted bounds; `ui/input.{h,c}` (`astra_input_to_local`, `astra_input_hit_test`) takes device-pixel pointer `(dev_x, dev_y)` + `scale`, inverts `astra_node_device_transform`, tests half-open local `[0, w) x [0, h)`, walks front-to-back, skips collapsed/singular ancestors, handles overlapping siblings, and allows children extending outside their parent to be hit. (3) **Premultiplied compositor path (`ui/layer.{h,c}`):** add `astra_layer_blend_premul_pixel(ctx, x, y, premul_argb, coverage)` multiplying all four premultiplied channels by clip coverage and `fallback_opacity` (without double-premultiplication) before premultiplied source-over blending into the active offscreen layer or opaque target. (4) **General transformed shapes, gradients, and A8 masks (`ui/draw.{h,c}`):** append optional `const astra_transform *transform` to `astra_surface` (updating all existing positional `astra_surface` initializers in `tests/fixtures/` for `-Wmissing-field-initializers`), add `astra_draw_alpha_mask(surface, dst_rect, alpha, width, height, stride_bytes, argb)` for A8 glyph masks, and make `astra_fill`, `astra_fill_argb`, `astra_stroke`, `astra_stroke_argb`, and `astra_draw_alpha_mask` rasterize through any invertible `surface->transform` (4x4 supersampled inverse-mapped coverage, gradient brush `astra_brush_over` sampled in local shape coordinates so gradients rotate/skew with shapes, safe byte-identical no-op on singular transforms, full `surface->layers` clip/opacity support). (5) **Premultiplied pictures and nine-slice (`ui/picture.{h,c}`):** define `astra_picture` (`const uint32_t *pixels` premultiplied `0xAARRGGBB`, `int32_t width, height, stride_pixels`, plus `astra_picture_premultiply_straight` helper for byte-strided straight BGRA/RGBA), rejecting invalid/empty inputs safely; `astra_picture_draw` supports `ASTRA_STRETCH_NONE` (native `src * scale`, centered, clipped to `dst_rect`), `ASTRA_STRETCH_FILL`, `ASTRA_STRETCH_UNIFORM` (centered letterboxed), and `ASTRA_STRETCH_UNIFORM_TO_FILL` (centered, clipped to `dst_rect`) using bilinear premultiplied filtering with half-pixel center mapping `(x + 0.5) * src / dst - 0.5` clamped to source bounds and composited via `astra_layer_blend_premul_pixel`; `astra_picture_draw_nine_slice` takes integer source-pixel insets `{left, top, right, bottom}` (clamping negative to 0 and overlapping insets proportionally), rounds destination corners to `round(inset * scale)` (proportionally shrinking if corners exceed destination, remainder to center), and clamps bilinear taps strictly within each slice's source sub-rect to prevent adjacent-slice bleed. Add `tests/fixtures/test_transform.c` (`test-transform` CONSOLE TIER 0 in `CMakeLists.txt`) + Python double-precision exact-math oracles in `tests/test_ui.py` covering all 5 acceptance criteria and all Plan Review edge cases (including `(1920, 0)` rotated 30 deg, zero scale, finite-angle singular two-axis skew, near-singular overflow, shared scene visible-pixel + hit-test + partial-vs-full redraw, offscreen group + forced fallback over two backdrops, asymmetric translucent padded-stride images across all 4 stretch modes within `2/255`, patterned 9-slice at 5 scales + compressed destination, 90-deg chevron/mask permutation, 30-deg rotated gradient stroke, skewed fill, half-pixel glyph translation, and singular no-op). Run `python3 tools/winvm/live.py` at checkpoint since `ui/draw.{h,c}` is in `COVERED`.

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `ui/transform.{h,c}`, `ui/picture.{h,c}`, `ui/input.{h,c}`, add `astra_layer_blend_premul_pixel` in `ui/layer.{h,c}`, extend `ui/draw.{h,c}`, `ui/tree.{h,c}`, and `ui/dirty.c`, update positional `astra_surface` initializers in `tests/fixtures/`, register new sources in `parts.json`, and update `docs/guide/drawing.md`. Done when: `python3 tools/check_parts.py` and `python3 tools/site/build.py --check` pass and `ui/` builds freestanding without floats or OS calls.
2. Add `tests/fixtures/test_transform.c` in `CMakeLists.txt` and wire `test-transform.exe` + exact double-precision Python oracle checks in `tests/test_ui.py`. Done when: `python3 tools/build.py`, `python3 tools/check_parts.py`, `python3 tools/site/build.py --check`, and `python3 tools/winvm/live.py` exit 0.

- [x] Apply translate, scale, rotate and skew in fixed point in `ui/transform.h`/`ui/transform.c`. Done when: points agree with exact arithmetic within 1/256 pixel. Cheaper substitute: translate only.
- [x] Draw shapes and alpha-mask text glyphs through a transform in `ui/draw.h`/`ui/draw.c`. Done when: a chevron turned 90 degrees equals the reference within the corner limit. Cheaper substitute: a second drawing.
- [x] Draw premultiplied pictures with the filter WinUI uses, in `ui/picture.h`/`ui/picture.c`. Done when: reference frames for none, fill, uniform and uniform-to-fill match within 2 of 255. Cheaper substitute: nearest pixel.
- [x] Cut nine-part pictures in `ui/picture.h`/`ui/picture.c`. Done when: corners keep their size at every scale. Cheaper substitute: stretching.
- [x] Map pointer positions back through transforms in `ui/input.h`/`ui/input.c` and `ui/tree.h`. Done when: random transforms hit the element a plain inverse hits. Cheaper substitute: untransformed hit tests.
- [x] Commit: `ui: transforms and pictures`

**Test checkpoint:** `python3 tools/build.py`, `python3 tools/check_parts.py`, `python3 tools/site/build.py --check`, and `python3 tools/winvm/live.py` exit 0, and the new tests fail when their production change is reverted.

> **Verified:** 2026-11-25 | §11 | 5ea861d386d1d08d17888b8bc8530e835beddcae
> **Review:** `docs/reviews/d01-t01-s11.json`

## 12. Shadows and materials

> **Started:** 2026-12-09T22:51Z

**Corrected 2026-12-10:** re-planned with `todo-graph.py replan`; the build first began at 2026-11-25T10:53Z; its review chain is kept as `docs/reviews/01-interface/D01-T01-s12-chain1.md`.

Elevation shadows, and the solid or see-through grounds of windows, flyouts and menus. The layer behind the window draws Mica and Acrylic; the engine marks where and draws the fallback colour.

**Phase:** 1
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Implement portable integer rounded-shape elevation shadows and LRU shadow caching in `ui/shadow.{h,c}` as WinUI's drop-shadow pipeline (pinned `DropShadowRecipe.h` plus `HWCompNodeWinRT.cpp` `CreateDropShadowVisual`/`MakeDropShadow`: a 64 DIP square inset one pixel per layer, `BlurRadius = recipe radius + 1` with standard deviation `BlurRadius / 3`, a surface padded by the recipe insets, a nine-grid stretch to the caster, the caster inset by one pixel cut out), cached by corner radius, elevation, and scale with caller-supplied `astra_allocator` and a `blur_computations` counter proving zero recomputation on frame 2, honouring `surface->layers` clips/opacity. Done when: `ui/shadow.c` compiles freestanding with zero floats/libc, matches a double-precision model of that pipeline within 3 of 255 across elevations 2/4/8/16/32/128 at 100% and 200%, matches real WinUI 3 `ThemeShadow` captures within 3 of 255 at Translation.Z 4/16/32/128 in Light and Dark (`test_live.LiveReference.test_live_theme_shadow_elevations_match_sdk`), and hits the cache with 0 new blurs on frame 2. **Corrected 2026-12-09 (completion review):** the earlier three-box-pass and sigma = radius / 2 model was 12/255 off real WinUI at Translation.Z 128.
2. Implement portable backdrop region recording and theme-data fallback painting in `ui/material.{h,c}` (Mica, Mica Alt, Acrylic in-app, Acrylic backdrop; records each region with bounds, radii, tint, and fallback into `astra_material_list` for the host; resolves theme fallback colours from `ui/theme_data` and `ui/resources` across Dark, Light, all 4 Contrast themes, and transparency-off); add `astra_backdrop_kind` and `astra_window_set_backdrop` in `include/astra-os/window.h` and `src/window.c` using dynamic `LoadLibraryW(L"dwmapi.dll")` + `GetProcAddress("DwmSetWindowAttribute")` (`DWMWA_SYSTEMBACKDROP_TYPE = 38`, keeping Tier 1 imports clean) with graceful `backdrop_active = false` fallback when unavailable or failing; register `ui/shadow.c` and `ui/material.c` in `parts.json` and `tools/winvm/live.py` `COVERED`; and update `docs/guide/drawing.md`. Done when: recording host receives every Mica/Mica Alt/Acrylic region with tint and fallback, contrast/transparency-off fallbacks match theme brushes, and `astra_window_set_backdrop` activates Mica on Windows 11 and falls back cleanly on failure.
3. Add `tests/fixtures/test_shadow_material.c` (`test-shadow-material` in `CMakeLists.txt`), `tests/test_ui.py` checks (elevations 2/4/8/16/32/128 vs double-precision Gaussian oracle within 3/255, cache hit 0-blur proof + eviction + zero leaks, recording host material list, contrast + transparency-off fallback pixels, and Windows backdrop activation/fallback), and `tests/test_live.py` live WinUI 3 comparison (`test_live_theme_shadow_elevations_match_sdk`) covering the full step-1 matrix (Z 4/16/32/128 in both Light and Dark, plus Z 2/8 Light and rounded Z 32 Light/Dark). Done when: `tools/check_parts.py`, `tools/site/build.py --check`, `tools/build.py`, and `tools/winvm/live.py --check` exit 0 and checks fail on planted reversions.

- [x] Blur a rounded shape in integers in `ui/shadow.c`. Done when: shadows at elevations 2, 4, 8, 16, 32 and 128 match real WinUI within 3 of 255. Cheaper substitute: a dark outline.
- [x] Cache shadows by radius, elevation and scale in `ui/shadow.c` (nine-grid source stretched to any caster size). Done when: the second frame computes no blur (`test_shadow_material.c`; production open-menu paint-path integration is filed in `D05 T01 §3`). Cheaper substitute: blurring each frame.
- [x] Name the Mica, Mica Alt and Acrylic areas in the frame given to the host, in `ui/material.c`. Done when: the recording host receives each area with its tint and fallback. Cheaper substitute: a fixed colour.
- [x] Draw the fallback colours of the theme data in `ui/material.c`. Done when: contrast themes and transparency-off match real WinUI. Cheaper substitute: one colour.
- [x] Ask Windows for its backdrop where it has one, in `src/window.c`. Done when: Mica shows in the window sample and the fallback shows where the call fails. Cheaper substitute: no material.
- [x] Commit: `ui: shadows and materials`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-10 | §12 | 540f0516d4b5c92e5af3f3c9b3bfb7d79e7b6b09
> **Review:** `docs/reviews/d01-t01-s12.json`

## 13. Paths, arcs and gradients

> **Started:** 2026-11-30T11:14Z

**Corrected 2026-11-30:** re-planned with `todo-graph.py replan`; the build first began at 2026-11-25T07:22Z; its review chain is kept as `docs/reviews/01-interface/D01-T01-s13-chain1.md`.

Filled and stroked curves for check marks, rings, icons and charts of any kind, and the radial gradient.

**Corrected 2026-11-25:** Folded all 9 Plan Review findings (`docs/reviews/01-interface/D01-T01-s13-chain1.md`). Implement portable freestanding (no floats, no OS calls, no libc, zero `__divti3`/`__udivti3`) vector paths, strokes, arcs, and gradients in `ui/path.h`/`ui/path.c` and `ui/gradient.h`/`ui/gradient.c`, register both in `parts.json` under `"ui"` and in `tools/winvm/live.py` `COVERED`, add `ui/path.h,ui/gradient.h` to `docs/guide/drawing.md` `sources=` (reviewed `2026-11-25`), and add WinUI Path Mini-Language compilation and `ASTRA_ELEM_PATH`/`ASTRA_TVAL_PATH` runtime support in `tools/winui/templates.py`, `ui/template.h`, `ui/template_data.c`, `ui/tree.{h,c}`, `ui/layout.c`, and `ui/states.c`. Key contracts: (1) Pin-filtered XAML corpus (`pin.json` `base` + `controls` minus `skip`) contains 9 path geometry occurrences: 7 `<Path Data="...">` attributes (6 literals + 1 `{TemplateBinding Content}` at `generic.xaml:15774`) plus 2 `<Setter Target="Path.Data" Value="...">` visual-state setters (`WindowStateNormal`/`WindowStateMaximized` at `generic.xaml:15758,15763`); `tools/winui/templates.py` dispatches `{TemplateBinding}`/`{Binding}` before geometry parsing, validates every literal through strict `parse_path_markup(text, file, line)` (supporting `F0`/`F1`, `M/m`, `L/l`, `H/h`, `V/v`, `C/c`, `S/s`, `Q/q`, `T/t`, `A/a`, `Z/z`, implicit repeats, adjacent 1-char arc flags, unsigned radii, scientific notation, glued signs, and refusing misplaced `F`, incomplete repeats, trailing junk, or 16.16 overflow after relative addition with `file:line`), and maps the pinned Microsoft checkmark (`CheckGlyph`/`SelectedGlyph`) and caption maximize/restore literals (`WindowStateNormal`/`WindowStateMaximized`) to SDK-owned artwork (`ASTRA_ICON_CHECKMARK`, `ASTRA_ICON_WINDOW_MAXIMIZE`, `ASTRA_ICON_WINDOW_RESTORE`) so no Microsoft icon coordinates are emitted in `ui/template_data.c`; (2) `ui/path.{h,c}` flattens cubic/quadratic curves and angular/SVG-endpoint elliptical arcs at `1/128` device-pixel flatness after `surface->transform` (handling subtle curves like `M0,0 Q0.0625,0.5 0,1 Z` -> exact `5/255` coverage) using caller-supplied `astra_allocator` with all-or-nothing failure (returning `false` without partial paint on OOM/overflow), rasterizes via 16-subscanline analytic horizontal interval coverage (`ASTRA_FILL_EVEN_ODD` and `ASTRA_FILL_NON_ZERO`, distinguishing implicit fill closure from open stroke caps), expands strokes in local space before `surface->transform` (Flat/Square/Round/Triangle `start_cap`/`end_cap`/`dash_cap`, Miter+MiterLimit/Bevel/Round joins, DashArray+DashOffset across joins/seams/subpaths including odd arrays, zero-length dots, and all-zero cycle), and honours `surface->layers`; (3) `ui/gradient.{h,c}` matches pinned `HEAD:controls/dev/RadialGradientBrush/RadialGradientBrush.{idl,cpp}` (`Center=(0.5,0.5)`, `RadiusX=0.5`, `RadiusY=0.5`, `GradientOrigin=(0.5,0.5)` with `GradientOrigin - Center` offset in both `RelativeToBoundingBox` and `Absolute` modes, `Pad`/`Reflect`/`Repeat`, straight-alpha sRGB stop interpolation, stable-sorted repeated stops, empty/single-stop/zero-radius/coincident-endpoint/clamped-outside-focus handling, normalized range-safe freestanding `__int128` ray-ellipse solve using `astra_sdiv128_i64` and integer `isqrt128`) for `astra_gradient_fill_rect_linear`, `astra_gradient_fill_rect_radial` (taking `astra_radii`), `astra_gradient_fill_path_linear`, `astra_gradient_fill_path_radial`, `astra_gradient_stroke_path_linear`, and `astra_gradient_stroke_path_radial` honouring `surface->transform` (singular = no-op) and `surface->layers`; (4) `ui/layout.c` + `ui/tree.{h,c}` + `ui/states.{h,c}` support `ASTRA_ELEM_PATH` (`Width`/`Height`/intrinsic bounds + `Stretch` + resolved theme `Fill` and `Stroke`/`StrokeThickness`/caps/joins/dashes + `Opacity` transitions + visual-state `Path.Data`/`Path.Stroke` setters + checked `path_seg_count` bound `Data` dynamic replacement and clearing); (5) `reference/App.xaml.cs` adds `Shapes.Path` and `LinearGradientBrush`/`RadialGradientBrush` support so `tests/test_live.py` + `tests/fixtures/control_shots.c` compare SDK vs live WinUI in Hyper-V (`python3 tools/winvm/live.py`) for stroked `Path` (`<= 2/255` on solid interior and background computed independently from polyline geometry, `<= 40/255` on antialiased edge/cap/join band) and `LinearGradientBrush`/`RadialGradientBrush` (`<= 2/255`, including translucent midpoint stops on both linear and radial frames). Verify in `tests/fixtures/test_path.c` (`test-path` in `CMakeLists.txt`), `tests/test_ui.py`, and `tests/test_live.py`: 1,000 random cubic/quadratic paths vs independent 16-subscanline horizontal interval oracle + converged curve flattening check + `x=7/256` (`7/255`) and `M0,0 Q0.0625,0.5 0,1 Z` (`5/255`) known-answer cases; quarter rings 8..128 px (direction, radius, thickness); all 4 endpoint arc flag combos with side-specific pixel checks + rotated/undersized/coincident + open stroked zero-radius arcs; transactional `astra_path_arc_angles` OOM rollback and retry; caps/joins/dashes including compiled `StrokeDashArray`/`StrokeDashOffset`/`StrokeDashCap` across a closed seam; linear & radial gradients covering `astra_gradient_fill_path_linear`, `astra_gradient_fill_path_radial`, `astra_gradient_stroke_path_linear`, `astra_gradient_stroke_path_radial`, `astra_gradient_fill_rect_linear`, `astra_gradient_fill_rect_radial` (moved `Center`, non-square translated/rotated/scaled shape, translucent stop inside clipped opacity layer, singular transform, OOM no-partial-paint, near-limit coords); exact decoded-command fixtures (`M`->`L`, current-point restoration after `Z`, `S`/`T` reflection and reset, adjacent 1-char arc flags, negative radii); mandatory pinned WinUI corpus inventory (all 9 occurrences, failing if WinUI cache is absent) + SDK-owned checkmark/caption check + malformed non-TARGET_STYLES attribute, setter, and dash refusal + end-to-end compiled `<Path>` filled, dashed, visual-state `Data` (`WindowStateNormal`/`WindowStateMaximized`), checked `path_seg_count` OOB rejection, `Stretch=None` WinUI `shape.cpp:1295` intrinsic sizing with sibling reflow, consecutive-frame dirty-rect shrink/clear repaint, and stroke-only bound-`Data` press/release/replace/clear pixel tests; and reversal proof. **Corrected 2026-11-30:** Folded all 11 fresh Plan Review findings (`docs/reviews/01-interface/D01-T01-s13.md`): added `path_seg_count` range validation on `astra_template_tables`/`astra_states_set_binding`/`astra_states_apply_to_tree`/`astra_states_draw_path_node`; aligned `Stretch=None` intrinsic sizing to pinned `shape.cpp:1295` (`right + stroke/2` by `bottom + stroke/2`, `21x6` for `M0,5 L20,5` thickness 2) with sibling reflow test; wired `StrokeDashArray`, `StrokeDashOffset`, and `StrokeDashCap` through `templates.py`, `tree.{h,c}`, and `states.c` with compiled dashed closed-seam fixture; added translucent midpoint stop (`#8020FF20`) to live `grad-radial-offcenter` and verified via `python3 tools/winvm/live.py` (`Ran 7 tests in 161.508s OK`) that live WinUI `RadialGradientBrush` (`InterpolationSpace=Auto`) also interpolates stops in straight-alpha sRGB within 2/255; added tests for `astra_gradient_fill_path_linear`, `astra_gradient_fill_path_radial`, and `astra_gradient_stroke_path_radial`; added side-specific 4-combo endpoint-arc checks and open stroked zero-radius chord test; made missing WinUI checkout an explicit test failure in `tests/test_ui.py`; made `astra_path_arc_angles` transactional on failure with OOM rollback + retry equivalence test; added consecutive-frame dirty-rect shrink/clear test on persistent framebuffer; clarified Step 1 as registration/boundary check with pixel acceptance at Step 3; updated exported gradient API names and historical review link (`D01-T01-s13-chain1.md`).

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Write `ui/path.h`, `ui/path.c`, `ui/gradient.h`, `ui/gradient.c`, register both in `parts.json` and `tools/winvm/live.py` `COVERED`, and update `docs/guide/drawing.md` (registration and part-boundary gate; functional pixel acceptance runs at step 3). Done when: `python3 tools/check_parts.py` and `python3 tools/site/build.py --check` pass.
2. Add WinUI Path Mini-Language parsing (`parse_path_markup`), `validate_corpus_paths` in `compile_checkout`, SDK-owned checkmark/caption icon mapping, and `ASTRA_ELEM_PATH`/`ASTRA_TVAL_PATH` runtime/layout/state support (including unnamed static `Fill`/`Stroke` and dynamic intrinsic sizing on literal/replaced/cleared `Data`) in `tools/winui/templates.py`, `ui/template.h`, `ui/tree.{h,c}`, `ui/layout.c`, and `ui/states.{h,c}`. Done when: normal `compile_checkout` validates all 9 pin-filtered path occurrences (7 `<Path Data>` + 2 `<Setter Target="Path.Data">`), malformed out-of-target attributes and setters are refused with `file:line`, and compiled filled, unnamed, auto-sized, visual-state `Data`, and stroke-only bound `<Path>` nodes render, resize, restore on release, and clear cleanly.
3. Add `reference/App.xaml.cs` `Shapes.Path` + gradient brush support, `tests/fixtures/test_path.c` (`test-path`), `tests/fixtures/control_shots.c`, `tests/test_ui.py`, and `tests/test_live.py` checks. Done when: `python3 tools/check_parts.py`, `python3 tools/site/build.py --check`, `bosun run -- python3 tools/build.py`, `python3 tools/winvm/live.py`, and `python3 tools/winvm/live.py --check` all exit 0 and reversal proofs pass.

- [x] Fill cubic and quadratic paths with both fill rules in `ui/path.c`. Done when: 1,000 random paths agree with a 16 times oversampled reference within 4 of 255. Cheaper substitute: straight lines.
- [x] Stroke with caps, joins and dashes in `ui/path.c`. Done when: WinUI Path frames match within the corner limit. Cheaper substitute: a polygon.
- [x] Draw arcs given in angles in `ui/path.c`. Done when: a quarter ring covers exactly 90 degrees at every size from 8 to 128 pixels. Cheaper substitute: line pieces.
- [x] Draw the linear and radial gradients of `controls/dev/RadialGradientBrush` in `ui/gradient.c`. Done when: reference frames match within 2 of 255. Cheaper substitute: one colour.
- [x] Read the path markup of WinUI templates in `tools/winui/templates.py`. Done when: every path in the pinned templates compiles and a malformed one is refused with file and line. Cheaper substitute: typed-in points.
- [x] Commit: `ui: paths, arcs and gradients`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-01 | §13 | dd8d5f932c6af4a1ac637b3b50651df130182e01
> **Review:** `docs/reviews/d01-t01-s13.json`

## 14. Theme, accent and contrast changes while running

> **Started:** 2026-12-10T02:48Z

**Corrected 2026-12-10:** re-planned with `todo-graph.py replan`; the build first began at 2026-11-25T10:12Z; its review chain is kept as `docs/reviews/01-interface/D01-T01-s14-chain1.md`.

Light, dark and accent change at any moment on the whole window or on one subtree; contrast changes system-wide on the whole window while preserving each subtree's Light/Dark request for when contrast ends.

**Phase:** 1
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Extend the existing freestanding accent derivation in `ui/accent.{h,c}` (already registered in `parts.json` and `tools/winvm/live.py` `COVERED`): align portable Q24 fixed-point derivation with Windows 11's `AccentPalette` / `UISettings` shade curve (reconciling Q24 intermediates and oracle rounding with the checked-in `#A94DC1` Windows family in `tests/reference/cases.json` and specifying exact per-channel tolerance), while keeping the separate exact 7-slot OS read-back path (`astra_accent_set_os_shades`) tested on all 7 slots. Done when: `ui/accent.c` compiles freestanding with zero floats/libc, passes the 1,000-input Q24 oracle check including black/white/near-neutral/saturated colors, matches Windows `UISettings` accent families within the stated tolerance, and matches all 7 OS-supplied slots verbatim.
2. Harden the existing resource, host, and window theming stack (`ui/resources.{h,c}`, `ui/theme_data.{h,c}`, `tools/winui/resources.py`, `ui/tree.{h,c}`, `ui/states.{h,c}`, `ui/button.{h,c}`, `ui/input.c`, `ui/material.c`, `src/host.c`, `src/window.c`): (a) Host settings & startup/retry (`src/host.c`, `src/window.c`): read app mode (`AppsUseLightTheme`), all 7 accent roles (`Explorer\Accent\AccentPalette` + DWM fallback under Tier 0/1 ABI), and active contrast scheme + all 10 `GetSysColor` / `SPI_GETHIGHCONTRAST` slots; return non-OK on startup failure rather than silently returning Dark `ASTRA_HOST_OK`, retain the last complete snapshot on partial refresh failure, retry on next paint/event without needing another OS notification, suppress full-window invalidation on duplicate/no-op notifications, and publish one complete palette snapshot to tree, surface, and material consumers (copied by value on `astra_states_set_resource_context`, `astra_states_refresh_theme`, and `astra_resources_restyle_tree` so temporary stack palettes may end before deferred paint). (b) Override precedence, tree ownership, and numeric/paint consumers (`ui/resources.c`, `ui/tree.c`, `ui/states.c`, `ui/button.c`): enforce nearest-node first and theme-specific before default on that node, validate `node->owner_tree == tree` before mutating override storage, update all template-consumed numeric values (`ToggleSwitchThemeMinWidth`, `TextControlThemeMinHeight`, `ListViewItemMinHeight`, etc.) on set/replace/clear so next measure/arrange updates consuming controls while leaving siblings untouched, propagate local-geometry clearing cleanly on visual-state exit (including template-bound children and padding), route template `Path` Fill/Stroke overrides through both measure (`ui/states.c:1149`) and paint (`ui/states.c:1390`), render all four independent `Button` border edge thicknesses (`ui/button.c`), isolate shared gradient stops when one brush is overridden, and invalidate keyboard focus rings (`ui/input.c`) and Button border-only overrides cleanly in `astra_resources_restyle_tree`. Done when: `src/host.c`, `src/window.c`, `ui/resources.c`, `ui/tree.c`, `ui/states.c`, and `ui/button.c` compile cleanly and pass all host-retry, override-precedence, numeric-restyle, and paint-fidelity assertions. **Corrected 2026-12-11:** active contrast scheme and all system colour slots are read via `RegGetValueW` (`Control Panel\Colors` and `Control Panel\Accessibility\HighContrast\Flags`) instead of `GetSysColor`/`SPI_GETHIGHCONTRAST`, keeping the Tier 1 ABI clean.
3. Extend `tests/fixtures/test_resources.c` (already in `CMakeLists.txt`), `tests/test_ui.py`, `reference/App.xaml.cs`, `tests/test_live.py`, and `docs/guide/drawing.md` with: (a) startup failure, partial refresh, automatic retry, duplicate notification zero-damage, and reopen tests through the ordinary window path; (b) dirty-rectangle AND dirty-only == full-render pixel checks after draining initial damage (verifying all four edges, distant-sibling exclusion, outer focus-ring coverage, border-only override, unused accent zero-damage, and contrast-masked subtree zero-damage); (c) instantiated `ToggleSwitch` on/off, focused `TextBox` selection, selected + keyboard-focused `ListView` item, `Hotlight` consumer, and `Mica` material contrast entry/Window-color-change/exit checks; (d) focus-manager target, routed-input delivery, node identity, and stored-state preservation across theme change and reversal (full TextBox typing/editing and ListView scroll integration stay assigned to `D01 T01 §7`, which depends on `§14`); (e) full override precedence (child default vs ancestor theme-specific, clear both), refusal (unknown name, wrong kind, invalid scope/ID, absent removal, mismatched tree, OOM + retry), and deferred-paint stack-palette-copy checks; (f) reproducible live WinUI comparison on one shared tree (before/during/after subtree & accent changes across Standard/Accent/Subtle Buttons in Normal/PointerOver/Pressed/Disabled, with accent read-back and cleanup/restore on failure) plus verified high-contrast preset checks (leaving unavailable presets unproved, never passed). Done when: `tools/check_parts.py`, `tools/site/build.py --check`, `bosun run -- python3 tools/build.py`, and `build.yml` (`ubuntu-latest`, `windows-latest`, and `live`) exit 0 and every planted reversion fails its named assertion.

- [x] Resolve theme resources per subtree in `ui/resources.c`. Done when: a light panel inside a dark window matches the reference. Cheaper substitute: one theme for the window.
- [x] Let a program override a named resource in `ui/resources.c`. Done when: the override changes every state that names it and nothing else. Cheaper substitute: editing the table.
- [x] Restyle the tree on change without rebuilding it, in `ui/resources.c`. Done when: focus, selection, scroll position and text stay. Cheaper substitute: a new tree.
- [x] Derive the six accent shades from one colour in `ui/accent.c`. Done when: 1,000 colours agree with the shades Windows gives, read by `reference/`. Cheaper substitute: fixed steps.
- [x] Honour contrast themes' system colours in `ui/resources.c`. Done when: the four built-in contrast themes match real WinUI. Cheaper substitute: one contrast theme.
- [x] Commit: `ui: themes change while running`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-11 | §14 | 2d84766b2f4903d9f7a5dee045b1e4e4a69e11a4
> **Review:** `docs/reviews/d01-t01-s14.json`

## 15. Theme transitions

> **Started:** 2026-12-09T22:59Z

**Corrected 2026-12-10:** re-planned with `todo-graph.py replan`; the build first began at 2026-11-25T10:40Z; its review chain is kept as `docs/reviews/01-interface/D01-T01-s15-chain1.md`.

The entrance, pop-in, add, delete, reposition, reorder, content and drill transitions that WinUI templates and lists name.

**Phase:** 1
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Extend `tools/winui/templates.py` and `ui/template.h` to compile all named WinUI theme transitions (`EntranceThemeTransition`, `PopupThemeTransition`, `AddDeleteThemeTransition`, `RepositionThemeTransition`, `ReorderThemeTransition`, `ContentThemeTransition`, `NavigationThemeTransition` with `DefaultNavigationTransitionInfo` / `DrillInNavigationTransitionInfo`) across both explicit `<TransitionCollection>` and direct `ItemContainerTransitions` / `Transitions` syntaxes, preserving per-declaration properties (`FromHorizontalOffset`, `FromVerticalOffset`, `HorizontalOffset`, `VerticalOffset`, `IsStaggeringEnabled`), and refusing unknown or non-transition children, malformed booleans, and out-of-range offsets with `file:line`. Done when: `tools/winui/templates.py` compiles every transition in pinned WinUI templates, round-trips distinct per-declaration properties, and refuses malformed declarations with `file:line`.
2. Add distinct `transition_transform` / `transition_opacity` (never overwriting authored `RenderTransform` or `Opacity`, composed in `astra_node_device_transform` for rendering, hit-testing, and dirty damage) and compiled `astra_transition_decl` collections on `astra_node` in `ui/tree.{h,c}`, `ui/input.c`, and `ui/dirty.c`; implement portable fixed-point theme transition runner and exit-ghost manager in `ui/transition.{h,c}` (supporting Entrance, Popup, Add, Delete with detached exit-ghost ownership safe across immediate node destruction/reinsertion/cancellation, Reposition, Reorder, Content, and Navigation DrillIn/DrillOut around center origin, connected to tree/collection operations, smooth zero-jump mid-flight retargeting/reversal, and live `reduced_motion` toggling through settlement); register `ui/transition.c` in `parts.json` and `tools/winvm/live.py` `COVERED`; and update `docs/guide/drawing.md`. Done when: `ui/transition.c` compiles freestanding with zero floats/libc, matches exact double-precision PVL curves at 10 instants within 1 unit for non-unit travel distances, preserves authored transforms/opacity, handles immediate exit destruction cleanly, survives 500 random interruptions/reversals without jumping, and settles immediately under `reduced_motion`.
3. Add `tests/fixtures/test_transition.c` (`test-transition` in `CMakeLists.txt`) and `tests/test_ui.py` checks covering all 8 transitions, compiled collections and refusals, outgoing visual destruction/reinsertion/cancellation, authored transform+opacity composition, live reduced-motion toggle and reversal through settlement, and 500-step interruption continuity. Done when: `tools/check_parts.py`, `tools/site/build.py --check`, `tools/build.py`, and `tools/winvm/live.py --check` exit 0 and checks fail on planted reversions.
4. **Corrected 2026-12-09 (completion review `D01-T01-s15-chain1.md` + replan review `D01-T01-s15.md`):** Close all open gaps before shipping: (a) Compiler & corpus inventory (`tools/winui/templates.py`): accept both explicit `<TransitionCollection>` and direct property-element forms (`*.Transitions`, `*.ChildrenTransitions`, `*.ItemContainerTransitions`, `NavigationThemeTransition.DefaultNavigationTransitionInfo`); preserve collection scope (`ASTRA_TRANS_SCOPE_SELF`, `ASTRA_TRANS_SCOPE_CHILDREN`, `ASTRA_TRANS_SCOPE_ITEM_CONTAINER`) and order; refuse any non-transition child (e.g. `<Border />`) inside a transition collection, malformed booleans (e.g. `IsStaggeringEnabled="maybe"`), out-of-range offsets, and unsupported `SlideNavigationTransitionInfo` with exact offending `file:line`; add a corpus-wide `validate_corpus_transitions` inventory over pinned WinUI XAML verifying every pinned transition declaration is compiled or explicitly refused; round-trip two declarations of the same kind with distinct properties and scopes through compiled tables to owning `astra_node->transition_decls` read-back without creating visual children. (b) Tree-to-runtime wiring & destruction safety (`ui/tree.{h,c}`, `ui/transition.{h,c}`): store `astra_transition_scope` on `astra_transition_decl` and filter by scope in `find_decl` so a panel's `Transitions` and `ChildrenTransitions` animate their respective targets with distinct offsets; populate `astra_node->transition_decls` when instantiating compiled setters/elements (atomically refusing >8 declarations without partial mutation); attach `astra_transition_controller` to `astra_tree` so ordinary `astra_tree_insert_child`/`astra_tree_append_child`, `astra_tree_remove_child`, `astra_tree_replace_child`, layout reposition, reorder, popup open/close, content replace, and navigation operations start and step playback through settlement and one final idle paint (starting nothing on refused/no-op mutations); unregister affected runners for the root AND all descendants on `astra_tree_destroy_subtree` and `astra_tree_destroy` before freeing nodes, tested by ticking and painting an unrelated animating sibling. (c) Drawable detached exit visual & exhaustion fallback (`ui/transition.{h,c}`, `ui/states.c`): retain a rendered BGRA pixel snapshot cloned from the outgoing subtree before destruction in `astra_transition_ghost`, paint it scaled and faded via `astra_transition_ghosts_draw` after `astra_tree_destroy_subtree`, flush prior `prev_dev_*` damage on same-tag slot reuse before overwriting, and cancel cleanly on actual item reinsertion; on 17th simultaneous exit (pool full) or snapshot allocation failure, removal still succeeds (`true`), no ghost is retained, the outgoing item's bounds are queued for immediate dirty cleanup, surviving ghosts continue unaffected, no memory leaks, and slots are reused once freed. (d) Navigation parity (`ui/transition.c`): bare `NavigationThemeTransition` (no `DefaultNavigationTransitionInfo`) dispatches `EntranceNavigationTransitionInfo` (`ASTRA_TRANS_NAV_ENTRANCE_TO`/`AWAY` forward, `BACK_TO`/`BACK_AWAY` back, `140` DIP, `150ms` out / `300ms` in) per pinned `ThemeTransitions.cpp:233,3180-3220`; explicit `DrillInNavigationTransitionInfo` uses the pinned cubic-bezier scale (`(0.12,0,0,1)` on `DrillOut`) and opacity splines (`(0.17,0.17,0,1)`) and supports both incoming and outgoing drill tracks; `SuppressNavigationTransitionInfo` clears active presentation on the node. (e) High-precision interpolation & real-WinUI parity (`ui/animate.{h,c}`, `ui/transition.c`, `tests/test_ui.py`, `reference/App.xaml.cs`, `tests/test_live.py`): compute spline progress in Q30/64-bit integer precision before scaling by travel so translation and scale match the double-precision PVL oracle within 1 raw fixed-point unit (`1/65536` DIP) at 10 fixed reference-defined timestamps per operation (not derived from the runner's own duration); compare SDK transition tracks against pinned/live WinUI 3 observations in `tests/test_live.py` with explicit tolerances (position in DIPs, opacity in `1/255`, timing alignment), failing if any required observation is missing. (f) Endpoint-pair reversal, non-identity settlement, owner-level reduced motion, and delayed-sample optimization (`ui/transition.{h,c}`): track endpoint pair `(anchor_from, anchor_to)` so `retarget(C)` sets `(cur, C)` and repeated `reverse()` toggles cleanly between `anchor_from` and `anchor_to` without overwriting the pair (carrying the same runner through `A->B`, retarget `C`, double reverse to exact painted `C`); on settlement, clear presentation only for identity endpoints and otherwise apply the exact non-identity endpoint; provide owner-level `astra_transition_controller_set_reduced_motion` settling active/delayed nodes, clearing ghosts, issuing final repaint via `astra_frame`, and governing future operations; skip redundant `astra_node_set_transition_presentation` / paint invalidation when a delayed sample is unchanged. (g) 500 actual interruptions, hit-testing, and dirty-only equivalence (`tests/fixtures/test_transition.c`, `tests/test_ui.py`): execute 500 actual mid-flight interruptions (reversals and retargets) across translation, scale, and opacity with continuity assertions on every changing channel; on a transitioning Path under a transformed ancestor with authored opacity + noncommuting RenderTransform, assert painted pixels, hit-test at moved vs vacated coordinates, and dirty-only repaint == full render at mid-flight, settlement, and ghost cleanup; verify planted reversions fail. Done when: `tools/check_parts.py`, `tools/site/build.py --check`, `test_theme_transitions_pvl_interruptions_and_compiler`, and `tools/winvm/live.py --check` exit 0 and every planted reversion fails its named assertion.

- [x] Compile the named theme transitions of the pinned source in `tools/winui/templates.py`. Done when: each name used by a pinned template has a table and an unknown one is refused. Cheaper substitute: a fade.
- [x] Run them in `ui/transition.c`. Done when: positions and opacities at 10 instants agree with real WinUI within 1 unit. Cheaper substitute: linear steps.
- [x] Interrupt and reverse a running transition in `ui/transition.c`. Done when: a script of random interruptions never jumps more than one frame's distance. Cheaper substitute: waiting for the end.
- [x] Move straight to the end with reduced animation, in `ui/transition.c`. Done when: the first frame is the last. Cheaper substitute: shorter times.
- [x] Commit: `ui: theme transitions`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-10 | §15 | 9d694b76317171556e0a4077315b4f88e1301718
> **Review:** `docs/reviews/d01-t01-s15.json`

## 16. Remaining panels

> **Started:** 2026-11-25T09:03Z

Canvas, WrapPanel, RelativePanel, VariableSizedWrapGrid, Viewbox, UniformGrid and the ItemsStackPanel and ItemsWrapGrid sizes that lists need.

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Add an independent populated-child reference geometry oracle for `UniformGrid` (using pinned `UniformGrid.xaml` padding + standard CommunityToolkit/WinUI auto rows/cols, `FirstColumn` limits, overflow beyond explicit cells, and `RowSpacing`/`ColumnSpacing`) and `WrapPanel` (exact port of pinned `controls/dev/WrapPanel/WrapPanel.cpp`: `ItemSpacing`, `LineSpacing`, `Padding`, `Orientation`, `ItemsStretch::None|Last`, collapsed-final-child handling, and narrower-arrange reflow), and prove width-reflow onto a new row and distinct grid cell rectangles at all five scales (`100/125/150/200/300%`). Done when: populated `UniformGrid` and `WrapPanel` reference dumps match expected multi-row and distinct-cell geometry.
2. Extend `ui/template.h`, `ui/tree.{h,c}`, `ui/layout.{h,c}`, `ui/input.c`, `ui/dirty.c`, `ui/panels.{h,c}`, `parts.json`, `tools/winui/templates.py`, and `tools/winvm/live.py` (`COVERED` including `ui/panels.{h,c}`, `ui/layout.{h,c}`, `ui/tree.{h,c}`, `tests/fixtures/layout_dump.c`) with explicit mutation setters for every new panel/attached property, stable `Canvas.ZIndex` paint order and reverse hit order, single-child `Viewbox` with distinct `viewbox_transform` preserving child `RenderTransform` and device damage, name-based `RelativePanel` resolution with distinct missing-target vs cycle diagnostics and arrange suppression on failure, `VariableSizedWrapGrid` occupancy-map spans with auto first-item sizing and checked OOM retry, `ItemsStackPanel` variable containers + group headers + `GroupPadding`, `ItemsWrapGrid`, and RTL mirroring across all 8 panels. Done when: `ui/panels.c` compiles freestanding in `parts.json` and passes all layout/hit/damage/OOM/cycle/RTL tests.
3. Extend `reference/App.xaml.cs` (Viewbox single child, RelativePanel sibling-name attached properties, dimensional scale conversion), `tests/fixtures/test_panels.c`, `tests/test_ui.py` (including `ui/panels.c` in the standalone `test_five_scale_panel_layout_matches_winui_oracle` link list), and `tests/test_live.py` (5-scale live WinUI panel dumps for `Canvas`, `Viewbox`, `RelativePanel`, `VariableSizedWrapGrid`, and RTL mirrors, preserving `native-1x` vs `scaled-inputs`). Done when: `tools/build.py`, `tools/winvm/live.py --check`, `tools/check_parts.py`, and `tools/site/build.py --check` exit 0 and checks fail on planted faults.

- [x] Port Canvas, Viewbox and UniformGrid layout to `ui/panels.c`. Done when: rectangles equal those dumped by `reference/` at five scales. Cheaper substitute: fixed offsets.
- [x] Port `controls/dev/WrapPanel` to `ui/panels.c`. Done when: the dumped rectangles of 200 random children are equal. Cheaper substitute: one row.
- [x] Port RelativePanel with its refusal of circular relations to `ui/panels.c`. Done when: a circular layout is refused by name and the others are equal to the dump. Cheaper substitute: ignoring relations.
- [x] Port VariableSizedWrapGrid spans to `ui/panels.c`. Done when: 200 random span lists are equal to the dump. Cheaper substitute: single cells.
- [x] Mirror every panel right to left in `ui/layout.c`. Done when: each mirrored dump is equal. Cheaper substitute: moving the text only.
- [x] Commit: `ui: the remaining panels`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-10 | §16 | 2c57a742f409fe6d5337b1e03e4b5f09b41f02b6
> **Review:** `docs/reviews/d01-t01-s16.json`

## 17. Reference program for any control

> **Started:** 2026-11-24T14:49Z

**Corrected 2026-11-24:** re-planned with `todo-graph.py replan`; the build first began at 2026-11-24T12:29Z; its review chain is kept as `docs/reviews/01-interface/D01-T01-s17-chain4.md`.

**Corrected 2026-11-24:** re-planned with `todo-graph.py replan`; the build first began at 2026-11-24T10:16Z; its review chain is kept as `docs/reviews/01-interface/D01-T01-s17-chain3.md`.

**Corrected 2026-11-24:** re-planned with `todo-graph.py replan`; the build first began at 2026-11-24T09:19Z; its review chain is kept as `docs/reviews/01-interface/D01-T01-s17-chain2.md`.

**Corrected 2026-11-24:** re-planned with `todo-graph.py replan`; the build first began at 2026-11-24T05:45Z; its review chain is kept as `docs/reviews/01-interface/D01-T01-s17-chain1.md`. Clarified the store-lock contract for the compressed store item: current publishers expose `.lockdir` and `.lockv2` atomically with pre-populated `tok-*` owner records and never leave an empty `.lockdir` on release; empty `.lockdir` directories are always preserved regardless of age so mutual exclusion against mkdir-only lock holders is never broken, while dead locks with owner metadata (`tok-*`, `owner.json`) and empty or `.tok-*.tmp`-only `.lockv2` residue are reclaimed automatically on ordinary read-back.

`reference/` has been extended to data-driven `reference/cases/*.json`, `Dump.cs`, `Script.cs`, `reference/package.json`, and compressed `tests/reference/` captures for Light and Dark themes at 100, 150, 200 and 300 percent (`reference/App.xaml.cs` records `host_rasterization_scale`, `effective_rasterization_scale`, and `scale_mode`: native DPI when host matches case scale, or vector `Viewbox` scaling on a 100% host); the fifth scale (125 percent) required by §3 and §16 is added in `D01 T01 §3`, and Windows high-contrast palette capture is added in `D01 T01 §14` before contrast verification.

**Phase:** 1
**Needs:** windows-host, display-session
**Surface:** no

**Build order:**

1. Harden `reference/App.xaml.cs`, `reference/Dump.cs`, `reference/Script.cs`, `reference/run.py`, `reference/cases/button.json`, and `tools/winui/check_package.py` for plan-review findings (Light and Dark captures at 100%, 150%, 200%, and 300% with truthful `scale_mode`; strict storyboard and `VisualTransition` completion waiting under one combined timeout deadline with case+state timeout errors; data-driven attached layout properties `Grid.Row`/`Grid.Column`/`Grid.RowSpan`/`Grid.ColumnSpan`/`Canvas.Left`/`Canvas.Top`/`Canvas.ZIndex`/`VariableSizedWrapGrid.RowSpan`/`VariableSizedWrapGrid.ColumnSpan` plus `Grid` `RowDefinitions`/`ColumnDefinitions`; panel-root automation traversal; nested child states; preserved `IsTabStop`; non-clobbering overlapping modifiers; deterministic in-process clipboard replay via WinUI `CopyingToClipboard`/`CuttingToClipboard`/`Paste` interception with `e.Handled = true` and zero host desktop clipboard access, preserving `RichEditBox` RTF formatting, handling `Shift+Delete` as private cut alongside `Control+X`, and allowing `Control+V`/`Shift+Insert` only after a same-script copy/cut on an intercepted writable text control while refusing read-only sources/destinations, ambient paste, and non-text clipboard chords; deterministic `touch_tap` focus settling honoring `AllowFocusOnInteraction`; multi-monitor placement defaulting to a 96-DPI non-primary monitor with `ASTRA_REFERENCE_MONITOR` override and cursor save/restore; OpenType `name`-table family resolution and all-face non-zero-glyph `cmap` coverage on declared and post-script `rendered_text`; `compiled-template` missing-control template verification with populated `UniformGrid`/`WrapPanel` child geometry assigned to `D01 T01 §16`, and open-popup capture plus `pointer_wheel` input assigned to `D05 T01 §11`; package provenance binding; unindexed-file refusal in both raw output and store directories; complete press-and-release script-event validation at publication and read-back; and 26-frame legacy baseline comparison). Done when: `python3 reference/run.py --update-store` passes on a 100% Windows display host (single-scale `native-dpi` 150% capture is deferred to `D01 T01 §20`).
2. Cover all new invariants in `tests/test_ui.py` (including Light 150/200/300% frames, 4-channel alpha-aware rectangle masking rejecting 1-device-pixel displacement at 100/150/200/300% scales, unindexed `.bgra` preservation in raw capture output, missing `PointerReleased` rejection at publication and read-back, live attached-property rectangle movement, live same-script copy/cut(`Shift+Delete`)/paste/undo + read-only source/destination refusal + ambient paste refusal, live combined transition+destination storyboard timeout, live `RichEditBox` `AllCaps` and used vs unused `TabLeader` detection, and dynamic registered permitted-font host-to-publication `name`+`cmap` verification for covered and uncovered glyphs). Done when: `python3 tools/build.py`, `python3 tools/winvm/live.py --check` (a live pass in the test machine, `python3 tools/winvm/live.py`), `python3 tools/winui/check_package.py --require-live`, and `python3 tools/site/build.py --check` all exit 0.

- [x] Read cases from `reference/cases/*.json`: control, properties, state, theme, scale, flow direction. Done when: the present 16 cases come from a file with equal pixels. Cheaper substitute: C# per control.
- [x] Force a visual state by name and wait for its storyboard in `reference/App.xaml.cs`. Done when: a state that does not exist stops the run with its name. Cheaper substitute: timed delays.
- [x] Draw at 100, 150, 200 and 300 percent in `reference/App.xaml.cs`. Done when: frames and `cases.json` record the scale. Cheaper substitute: scaling one picture.
> **Deferred:** Live native-DPI 150% OS-scaling fractional-DIP layout-rounding capture (WinUI 3 `XamlRoot.RasterizationScale` is read-only and bound to the Windows monitor DPI = 1.0 on this unattended host; `reference/App.xaml.cs` already implements the `native-dpi` path when host DPI matches case scale and truthfully labels 100%-host vector captures as `viewbox-vector` with `effective_rasterization_scale=1.0`) -> XREF: D01 T01 §20
- [x] Dump element rectangles and the automation tree per case in `reference/Dump.cs`. Done when: `tests/test_ui.py` reads both for the button. Cheaper substitute: pixels only.
- [x] Play a recorded pointer, key and touch script and write the events and focus that follow, in `reference/Script.cs`. Done when: the script of a button gives the same log twice. Cheaper substitute: a person.
- [x] Mask text and icon pixels by rectangle in `tests/test_ui.py`. Done when: text differences do not fail and a moved rectangle does. Cheaper substitute: a loose limit for everything.
- [x] Record which source commit the Windows App SDK package of `reference/Reference.csproj` was built from, and every template that differs from `tools/winui/pin.json`, in `reference/package.json`. Done when: moving either without the other fails `tests/test_ui.py`. Cheaper substitute: one version number.
- [x] Name the controls the package lacks in `reference/package.json`. Done when: their cases are checked against the compiled template's own values and say so. Cheaper substitute: leaving them out.
- [x] Store frames compressed with one index in `tests/reference/`. Done when: a missing, extra or stale frame fails the suite. Cheaper substitute: loose files.
- [x] Commit: `reference: any control, any state`

**Test checkpoint:** `python3 tools/build.py`, `python3 tools/winvm/live.py --check` (a live pass in the test machine, `python3 tools/winvm/live.py`), `python3 tools/winui/check_package.py --require-live`, and `python3 tools/site/build.py --check` all exit 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-11-25 | §17 | 8e6ca5b3a0cd97608a6ee58285c9a18289c145f6
> **Review:** `docs/reviews/d01-t01-s17.json`

## 18. Drawing speed budgets

> **Started:** 2026-12-10T07:08Z

**Corrected 2026-12-10:** re-planned with `todo-graph.py replan`; the build first began at 2026-12-10T03:27Z; its review chain is kept as `docs/reviews/01-interface/D01-T01-s18-chain1.md`.

**Corrected 2026-12-10:** Folded all 7 Plan Review findings (`docs/reviews/01-interface/D01-T01-s18-chain1.md`): (1) `ui/sources.json` does not exist; the part manifest is `parts.json`, so optional SIMD sources (`ui/simd/draw_sse2.c`) are declared in `parts.json` and wired through `tools/check_parts.py`, `cmake/AstraSDK.cmake`, and `tools/link_check.py` (scoping `-msse2` and intrinsic headers strictly to optional SIMD units while portable `ui/*.c` keeps `-mno-mmx -mno-sse -mno-sse2 -mno-80387`, verified by linking/drawing with the optional object absent and with host selection enabled and reversed via `NULL`); (2) the existing scalar `blend()` in `ui/draw.c` (two-stage alpha/coverage + clearing high byte `color & 0x00ffffff` on opaque fill) is the sole arithmetic spec for opaque, constant-full, constant-partial, and SSE2 span fast paths, verified on all 4 bytes including known-answer `(src=1, dst=128, a=1) -> 127` and proving each optimized kernel executes (reverting dispatch fails a test); (3) scroll-by-blitting (`ui/dirty.{h,c}`) distinguishes strip repainting from presenting the clipped scroll area, falls back to repainting the clipped area when pending damage intersects the copy source or when a full-page scroll leaves no overlap while preserving unrelated damage, and tests two scrolls before paint, both signs, diagonal padded-stride moves, and full-page fallback; (4) `tests/fixtures/bench.c` and `tools/bench.py` measure all 5 scenes (`fill`, `rounded`, `shadow`, `layers`, `buttons_100`) with explicit pixel denominators and calibrated/ordered counters, enforce at least 17 of 21 trials within 5% of the full median and half-to-half median drift at most 5% (with the exact `5.00%` float-boundary regression assigned to `D01 T01 §21`), and prove a planted slow path inside a measured scene fails `tools/bench.py --check` against unchanged `tests/budgets.json`.

The engine has no floating point and no SIMD, so its speed is measured from the start.

**Phase:** 1
**Needs:** windows-host
**Surface:** no

**Build order:**

1. Add opaque, constant-full, and constant-partial row fast paths in `ui/draw.c` (matching scalar `blend()` on all 4 bytes) plus optional host-selected SSE2 kernels in `ui/simd/draw_sse2.c` registered in `parts.json` and wired through `tools/check_parts.py`, `cmake/AstraSDK.cmake`, and `tools/link_check.py`. Done when: random-scene parity + known-answer `(src=1, dst=128, a=1) -> 127` + dispatch-execution counters pass with and without SIMD and when reverting SIMD to `NULL`.
2. Add overlap-safe scroll pixel-blit (`astra_dirty_scroll_pixels`) in `ui/dirty.{h,c}` with pending-damage source-intersection fallback, full-viewport no-overlap fallback, and repaint-vs-present contract. Done when: clean scroll redraws only the exposed strip while matching a full render, and double-scroll-before-paint, both signs, diagonal padded-stride, and full-page scroll fallback (`false`, damage covering the clipped area, and repainted frame matching a full render) cases pass.
3. Add `tests/fixtures/bench.c`, `tools/bench.py`, `tests/budgets.json`, `docs/guide/drawing.md` updates, and `tests/test_ui.py` checks (enforcing at least 17 of 21 trials within 5% of the full median and half-to-half median drift at most 5%, plus planted slow path against unchanged `tests/budgets.json`; exact `5.00%` float-boundary regression assigned to `D01 T01 §21`). Done when: `tools/check_parts.py`, `tools/site/build.py --check`, `tools/bench.py --check`, and `bosun run -- python3 tools/build.py` exit 0.

- [x] Measure scenes in `tests/fixtures/bench.c`: fills, rounded shapes, shadows, layers and 100 buttons. Done when: `tools/bench.py` prints cycles per pixel for each, stable within 5 percent. Cheaper substitute: a stopwatch.
- [x] Record budgets in `tests/budgets.json` and fail above them. Done when: a planted slow path fails the check. Cheaper substitute: a printed number.
- [x] Add fast paths for opaque and constant rows in `ui/draw.c`. Done when: the bytes are equal to the plain path on random scenes. Cheaper substitute: different rounding.
- [x] Add optional SIMD files in `ui/simd/` chosen by the host. Done when: the bytes are equal with and without, and `parts.json` names them optional. Cheaper substitute: SSE in the portable files.
- [x] Scroll by moving pixels where nothing else changed, in `ui/dirty.c`. Done when: a moved area of a made-up tree redraws only the new strip. Cheaper substitute: full redraw.
- [x] Commit: `ui: drawing speed budgets`

**Test checkpoint:** `python3 tools/build.py` exits 0 and the new tests fail when their production change is reverted.

> **Verified:** 2026-12-10 | §18 | d25127f15842b9bd4ec6503f43b08dd7dfff45b7
> **Review:** `docs/reviews/d01-t01-s18.json`

## 19. Corner smoothing doc polish

> **Started:** 2026-11-24T04:47Z

Follow-up P3 documentation fixes filed from `D01 T01 §1` reconciliation (`docs/reviews/01-interface/D01-T01-s1.md`): fix the max chord count documented in `docs/guide/button.md` (`N = 256` for signed 16.16 max radius < 32,768 px rather than the 1,024 loop cap), clarify that the measured accent limit of 14 stands on horizontal and vertical reflection symmetry rather than diagonal symmetry, and align `todo/01-interface/TODO-01-first-controls.md` §1's note with that measured basis.

**Phase:** 1
**Needs:** none
**Surface:** no

**Build order:**

1. Update `docs/guide/button.md` and `todo/01-interface/TODO-01-first-controls.md` §1, move `test_guide_documents_verified_limits` into an unguarded `TestCase` in `tests/test_ui.py` so it runs on Linux and Windows, assert the Wang sentence (`N = 256`, no `N = 1024`) and the accent-button sentence (`14 of 255` under horizontal and vertical reflection), and verify `docs/guide/testing.md` review freshness. Done when: `python3 tools/build.py && python3 tools/site/build.py --check && python3 -m unittest tests.test_ui -v` passes.

- [x] Update `docs/guide/button.md` to state `N = 256` as the maximum Wang chord count reachable for signed 16.16 radii (< 32,768 px) instead of the `1,024` loop cap, clarify in the accent-button sentence that the 14 of 255 limit is measured under horizontal and vertical reflection symmetry, align §1's note in `todo/01-interface/TODO-01-first-controls.md`, move `test_guide_documents_verified_limits` into an unguarded `TestCase` in `tests/test_ui.py` asserting both sentences, and verify `docs/guide/testing.md` review metadata. Done when: `python3 tools/build.py && python3 tools/site/build.py --check && python3 -m unittest tests.test_ui -v` passes. Cheaper substitute: leaving stale 1,024 or Windows-only doc test.
- [x] Commit: `docs: align corner smoothing chord bound with 16.16 range`

**Test checkpoint:** `python3 tools/build.py && python3 tools/site/build.py --check && python3 -m unittest tests.test_ui -v` exits 0.

> **Verified:** 2026-11-24 | §19 | dd4d4e93a440d5b385372242c67e7cb0afb22abd
> **Review:** `docs/reviews/d01-t01-s19.json`

## 20. Native 150% DPI fractional layout

Operator-only follow-up deferred from `D01 T01 §17` (`docs/reviews/01-interface/D01-T01-s17-chain2.md`): capture and commit a live WinUI `scale_mode="native-dpi"` 150% fractional-DIP layout case on a Windows display session explicitly configured to 150% OS scaling (where `XamlRoot.RasterizationScale == 1.5`), and verify that `tests/test_ui.py` accepts the native 150% rounded rectangle while rejecting its enlarged 100% counterpart.

**Phase:** 99
**Needs:** windows-host, display-session, operator
**Surface:** no

**Build order:**

1. On a Windows display session configured to 150% OS scaling, capture a fractional-DIP layout case (`scale: 1.5`) via `reference/run.py` confirming `scale_mode == "native-dpi"` and `effective_rasterization_scale == 1.5`. Done when: the captured case records a native 150%-rounded rectangle that differs from an enlarged 100% layout.
2. Add a regression test in `tests/test_ui.py` asserting the committed native-DPI 150% rectangle passes while an enlarged 100% layout fails. Done when: `python3 tools/build.py` exits 0 and substituting the enlarged 100% width fails the test.

- [ ] Capture a live `native-dpi` 150% fractional-DIP layout case on a 150%-scaled Windows display session and verify `scale_mode == "native-dpi"` and `effective_rasterization_scale == 1.5`. Done when: the captured layout rectangle reflects native 150% WinUI rounding distinct from enlarged 100% geometry. Cheaper substitute: `viewbox-vector` capture on a 100% host.
- [ ] Add a `tests/test_ui.py` check verifying the native 150% rectangle passes and an enlarged 100% rectangle fails. Done when: `python3 tools/build.py` exits 0 and substituting the enlarged 100% rectangle fails. Cheaper substitute: checking scale metadata without geometry.
- [ ] Commit: `reference: native 150% DPI fractional-layout reference capture`

**Test checkpoint:** `python3 tools/build.py` exits 0 and substituting an enlarged 100% rectangle fails the new test.

## 21. Transition and bench P3 polish

> **Started:** 2026-12-13T10:40:17Z

Non-blocking P3 follow-ups filed from `D01 T01 §15` (`docs/reviews/01-interface/D01-T01-s15.md`) and `D01 T01 §18` (`docs/reviews/01-interface/D01-T01-s18-chain1.md`): verify the corrected receipt wording in `D01-T01-s15.md` (5 findings), the inclusive `5.0 + 1e-9` float tolerance and updated `--check-stability` help text in `tools/bench.py` (landed in `20dbccb`), and close out with a regression test for the exact `5.00%` boundary input `[13, 13.65, 13, 13] * 5 + [13]`.

**Phase:** 99
**Needs:** none
**Surface:** no

**Corrected 2026-12-13:** The §18 findings are in the original chain, not the replacement review. Verify the two wording fixes filed from D01 T02 §3 and §4, check that 5.08% fails and review the button and testing guides. The existing checkpoint runs live timings under a Windows or WSL class guard. Add a portable test selected by the same command so host scheduling cannot mask the boundary result.

**Build order:**

1. Match the five findings in `docs/reviews/01-interface/D01-T01-s15.md:297-305` to the corrected count at line 314. Done when: the result is recorded in the §21 review file.
2. Add a portable unit test in `tests/test_ui.py` covering `[13, 13.65, 13, 13] * 5 + [13]` at the exact inclusive `5.00%` stability limit in `tools/bench.py`, and confirm `--check-stability --help` describes both the 5th-largest deviation and half-to-half drift. Done when: `python3 -m unittest tests.test_ui -k test_drawing_speed_budgets_parity_and_scroll` passes.

- [x] Add exact inclusive `5.00%` float-boundary regression test for `tools/bench.py` in `tests/test_ui.py` and verify `--check-stability --help` wording. Done when: the test passes on `20dbccb` and fails when each of the three tolerances is removed separately. Assert one measurement at the boundary, two after an unstable first sample, successful final verdicts and both help criteria with the 5 percent threshold. Cheaper substitute: skipping the exact-boundary check.
- [x] Commit: `tests: exact 5 percent float-boundary regression for bench stability`

**Test checkpoint:** `python3 -m unittest tests.test_ui -k test_drawing_speed_budgets_parity_and_scroll` exits 0.

> **Verified:** 2026-12-13 | §21 | 8e76ece7f1fe1359ae7f7a8450a6ba1a5373d0d6
> **Review:** `docs/reviews/d01-t01-s21.json`

## Verification

- The gallery runs on Windows and every control works by keyboard alone.
- `python3 scripts/todo-graph.py validate` and `python3 scripts/todo-graph.py plan --check` pass.
