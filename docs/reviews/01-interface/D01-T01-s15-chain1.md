## Plan review: none

- Writer: agy
- Run: 2026-11-25T10:42:13Z
- Candidate: df2b7ff9153d5fc2e6bc2c2b50670761201fbedb
- Effort: medium
- Lenses: plan
- Skipped: astra (incomplete: no final plan verdict line)
- Lines: 21
- Digest: 3d91dea316b68883

§15 can pass its proposed tests while a real ListView still adds, removes, and reorders items without animating. The plan also names the wrong WinUI type for drill-in navigation.

1. **P1. Connect compiled collections to the operations that start them.** Path: an app instantiates the pinned ListView style and inserts, moves, or replaces an item. Evidence: traced `ui/template_data.c:109`, where `ItemContainerTransitions` is a nested-template setter, through `ui/tree.c:1372`, where instantiation applies setters, to `ui/tree.c:218` and `ui/tree.c:262`, where mutations change the tree. §15 lines 441–443 specify a lookup and runner but no caller on these paths. Require an ordered collection on its owning control, selection of the transition for the actual operation, old and new layout rectangles for movement, and frame scheduling through settlement. Exercise item entrance, batched staggered and unstaggered insertion, reposition, reorder, popup opening, content replacement, and forward/back navigation through their normal entry points. A refused mutation must start no animation.

2. **P1. Define who owns an outgoing visual.** Path: a caller removes or replaces an item and immediately destroys the detached subtree while its exit animation would still be visible. Evidence: traced `ui/tree.c:240`, which unlinks the child immediately, `ui/tree.c:273`, which returns the replaced node, and `ui/tree.c:161`, which permits immediate recursive destruction. Specify how the exit visual survives safely, when it stops participating in hit testing, and when its last painted bounds are cleared. Test immediate destruction, removal followed by reinsertion, and cancellation during exit. Sampling a standalone delete curve cannot detect a disappearing item or a stale node reference.

3. **P1. Correct the drill-in contract and per-type properties.** Path: a template selects drill-in navigation or sets offsets on a content transition. Evidence: traced the pinned WinUI `dxaml/phone/lib/ThemeTransitions.cpp:217` and `:2830`. `NavigationThemeTransition` reads `DefaultNavigationTransitionInfo`, and `DrillInNavigationTransitionInfo` creates trigger-specific scale and opacity tracks around the element center. The pinned `Microsoft.UI.Xaml.Media.Animation.cs:1937` declares `ContentThemeTransition.HorizontalOffset` and `.VerticalOffset`, distinct from the `From…` properties at `:1961`. Replace `DrillInThemeTransition` in the acceptance inventory, test the actual navigation-info declaration and direction, and validate properties per type. Assert scale and origin as well as position and opacity.

4. **P1. Cover both collection syntaxes and preserve each declaration’s values.** Path: the pinned GridView declares an explicit `TransitionCollection`, while a pinned `ItemsControl.ItemContainerTransitions` contains transition children directly. Evidence: traced pinned `dxaml/xcp/dxaml/themes/generic.xaml:9364` and `:11914`. `tools/winui/templates.py:2000` compiles selected styles, and its corpus-wide pass at `:1908` checks paths. The proposed refusal test exercises only an explicit wrapper. Require a corpus inventory plus acceptance and exact `file:line` refusal tests for both forms, including a known non-transition child. Round-trip two declarations of the same kind with different offsets or staggering through generated data and instantiation. A table indexed only by kind or name can pass the current checks while losing those values. Also reject malformed booleans and unrepresentable offsets at the attribute line. The generic value parser falls back to a string at `tools/winui/templates.py:1412`, and `parse_fixed` at `:661` does not bound the result.

5. **P1. Preserve authored transforms and opacity during playback.** Path: an item already has a `RenderTransform`, non-unit opacity, or a Viewbox ancestor when a transition starts or reverses. Evidence: traced `ui/tree.h:257`, `ui/tree.h:296`, and `ui/tree.c:319`. The ordinary transform setter replaces the authored matrix. Hit testing composes the existing transforms at `ui/input.c:38`, and damage tracking checks them at `ui/dirty.c:181`. Specify how transition presentation composes with those values and how completion or cancellation removes its contribution. Test rendered bounds, hit coordinates, old and new damage, and preservation of the latest authored values after settlement. Define failure behavior for checked composition at `ui/transform.c:178` so a failed sample cannot leave half-applied presentation state.

6. **P2. Verify reduced motion and reversal through settlement.** Path: the user enables reduced motion midway through a transition, re-enables animation, or reverses a moving item. Evidence: traced `ui/states.c:334`, where the existing state machine consumes a live preference change, and `ui/frame.c:47`, where the scheduler relies on the caller’s `animating` flag to guarantee a final paint. Lines 442–448 test startup snapping and continuity. A runner that freezes at the interruption point passes the jump bound, and a runner that remains active can pass first-frame equality. Require same-timestamp continuity, progress toward the correct new endpoint, exact settlement, inactive status, and the final repaint. Toggling motion back on must leave the settled transition settled.

7. **P2. Make the parity checkpoint measure real WinUI output.** Path: an incorrect duration, stagger delay, scale track, or easing curve ships because the runner and mathematical oracle agree on the same incorrect inputs. Evidence: traced `tests/test_ui.py:3262`, which demonstrates a double-precision check of one supplied PVL curve, and `reference/App.xaml.cs:1071`, which selects visual-state storyboards. Neither supplies the theme-transition observations promised at §15 line 446. `tools/winvm/live.py:224` also builds and packs an explicit executable list. Require pinned reference observations for the named operations and directions, define the ten sample times and the unit for each channel, and compare the SDK fixture against them. Include the fixture and transition inputs in live-pass fingerprinting and pack the executable if the comparison runs in the VM. Keep the mathematical oracle for precision. `ui/animate.c:83` rounds progress to 16.16 before returning, so test a non-unit travel distance if the tolerance is one raw fixed-point position unit.

Ctrl+K reach and persisted preference storage have no entry point in this section. The relevant read-back is the compiled collection on its owner and the live reduced-motion value consumed during playback.

LENS plan: findings  
HIGHEST: P1  
PLAN: gaps

## Plan review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-11-25T11:29:06Z
- Candidate: 6f27c85206c8afdb7b903d82331f799f32a6eb6a
- Effort: medium
- Lenses: plan
- Lines: 30
- Digest: 8d34f4943ea438df

§15 can pass its current checks while a ListView built from the pinned template inserts and removes items without showing a transition. The largest gap is the path from a compiled declaration to a painted frame. The fixture supplies the declarations, starts the runner, and applies the sample itself.

1. **P1. Compiled declarations do not reach their owning control.** Path: an app instantiates the pinned ListView and reads or uses its `ItemContainerTransitions`. Evidence: traced `ui/template_data.c:109` to `ui/tree.c:1421`, where the nested-template setter is passed to `apply_template_prop`. No instantiation path calls `astra_node_add_transition_decl`. The element fallback also skips four transition kinds at `ui/tree.c:34` and can create ordinary child nodes for the newer kinds at `ui/tree.c:1464`. The fixture attaches seven handwritten declarations at `tests/fixtures/test_transition.c:186`. Require generated-table-to-owner read-back of collection scope, order, offsets, staggering, and navigation info, including two declarations of the same kind with different values. Verify that declarations create no visual children and that exceeding the eight-entry limit at `ui/tree.h:95` cannot leave a partially applied collection.

2. **P1. Normal operations do not start or drive playback.** Path: an app inserts a batch, moves an item after layout, reorders siblings, deletes an item, or replaces content. Evidence: traced `ui/tree.c:219`, `ui/tree.c:241`, and `ui/tree.c:263`. These mutation paths do not dispatch transitions. The fixture appends and lays out an item at `tests/fixtures/test_transition.c:205`, then explicitly starts and applies its entrance at line 211. Popup has an open trigger at `ui/transition.c:299` and a close specification at line 23, without a corresponding close trigger. Require tests through the owning operations for entrance, add/delete and sibling reposition, reorder, popup open/close, content replacement, and forward/back navigation. Verify old and new layout bounds, stagger order, one final paint followed by idle, and no animation after a refused or no-op mutation.

3. **P1. The compiler accepts declarations it must refuse and rejects supported forms.** Path: a template author uses direct property-element syntax, selects drill-in navigation, or supplies a mistyped value or child. Evidence: ran `PYTHONDONTWRITEBYTECODE=1 python3` against `templates.Compiler` using variants of the §15 fixture. `<Border />` inside `TransitionCollection` compiled. `IsStaggeringEnabled="sometimes"` compiled as `ASTRA_TVAL_ENUM_STR`. Offset `40000` compiled as `2621440000`, outside signed 16.16. Direct `Border.Transitions`, `Grid.ChildrenTransitions`, and `NavigationThemeTransition.DefaultNavigationTransitionInfo` were rejected as unknown property elements. `tools/winui/templates.py:2026` compiles selected styles, and line 2043 checks the wider corpus for paths only. Require a pinned transition inventory, successful compilation of both collection forms, and exact offending-line assertions for each refusal. The element-count and filename-prefix assertions at `tests/test_ui.py:4321` and `:4328` miss all five defects.

4. **P1. Authored opacity survives in memory while painted pixels ignore the fade.** Path: a visible Path with authored opacity participates in an entrance or content transition. Evidence: traced `ui/tree.c:974`, which calculates effective opacity, to the drawing path at `ui/states.c:1242`, `:1275`, and `:1352`, which uses `node->opacity` for visibility, fill/stroke, and group compositing. The fixture checks the helper and a translation matrix at `tests/fixtures/test_transition.c:214`, so it can pass with a fully visible first frame. Require pixel, hit-coordinate, and old/new damage assertions on a transitioning subtree, including a noncommuting authored transform, an ancestor transform, and an authored value changed during playback.

5. **P1. The exit manager retains bounds but cannot paint the outgoing visual.** Path: a caller removes and immediately destroys a list item containing text or child shapes, replaces content, or reinserts an item during exit. Evidence: traced `ui/transition.c:346`, which retains an absolute rectangle, one fill, and authored opacity, to `ui/transition.c:372`, where stepping uses only the sample’s active flag and queues damage. The snapshot at `ui/transition.h:77` has no subtree appearance or rendered image. `tests/fixtures/test_transition.c:249` checks a rectangle count, then calls cancel directly instead of reinserting. Require a recognizable outgoing visual to remain painted, fade and scale after destruction, leave hit testing immediately, and clear on natural completion, reinsertion, or cancellation. Exercise same-tag replacement and the seventeenth simultaneous exit. Reusing a tag currently discards its previous damage record at `ui/transition.c:349`.

6. **P1. Settlement discards non-identity endpoints, and repeated reversal loses the intended destination.** Path: an app reverses an entrance, retargets a moving item to a nonzero offset, or reverses direction twice before settlement. Evidence: traced `ui/transition.c:147`, where sampling returns the requested endpoint, to line 231, where applying that same settled sample unconditionally clears presentation. An entrance reversed to its transparent, offset start can therefore reappear at full authored opacity and position on the final frame. At lines 188 and 209, reversal uses `from_*`, which the previous interruption overwrote with its midpoint. Specify who commits or removes the visual at each endpoint. Test both directions and a double reversal through the final **applied and painted** frame.

7. **P1. The real-WinUI parity criterion can pass with the wrong timings or curves.** Path: a duration, easing, stagger, or navigation track differs from WinUI while the SDK fixture and its local expectations agree. Evidence: traced `ui/transition.c:11` and `tests/test_ui.py:4248`, which supply corresponding constants. The fixture derives sample times from the implementation’s duration at `tests/fixtures/test_transition.c:104`. The Python test counts 100 rows at `tests/test_ui.py:4287` without requiring the exact set of kind/time pairs. It also permits `0.02` DIP, about 1,311 raw 16.16 units, for translation and two raw units for scale despite the one-unit claim. Require independently sourced pinned observations at fixed times, an explicit unit per channel, and exact coverage of each operation and direction. A green `tools/winvm/live.py --check` receipt alone does not compare those observations.

8. **P2. Live reduced motion has no owner covering active nodes, delayed starts, exits, and future operations.** Path: the user enables reduced motion during a staggered insertion or deletion, then disables it before the next operation. Evidence: traced `ui/transition.c:216`, which updates one runner, `ui/transition.c:96`, where the next start overwrites that flag from its argument, and `ui/transition.c:365`, where active ghosts step without a preference input. The first-frame and toggle checks at `tests/fixtures/test_transition.c:165` inspect standalone samples. Require an owner-level preference change to settle live and delayed nodes, clear ghosts, issue the final repaint through `ui/frame.c:47`, and govern the next operation without reviving settled animations. The guide’s “active and future transitions” claim at `docs/guide/drawing.md:47` needs that consumer.

9. **P2. Fractional exit damage can leave a stale device-pixel edge.** Path: an outgoing item has a fractional right or bottom edge after layout or DPI scaling. Evidence: traced `ui/transition.c:354`. At 100% scale, a right edge of `10.5` becomes exclusive bound `10` after the two shifts. Pixel column 10 is omitted from the cleanup rectangle. The fixture uses integer sizes and checks only `dl.count` at `tests/fixtures/test_transition.c:249`. Require outward-rounded device bounds for the actual transformed outgoing visual and assert the exact cleanup region at fractional scale.

10. **P2. The interruption checkpoint does not exercise 500 interruptions or every animated channel.** Path: a popup, content change, or navigation is interrupted while translation, scale, or opacity is changing. Evidence: ran a Python replay of the deterministic generator and branch conditions at `tests/fixtures/test_transition.c:125`. The 500 frames produced **126 interruptions: 54 reversals and 72 retargets**. The fixture runs only Reposition, checks X and constant opacity at line 144, and checks progress and settlement on a separately restarted transition at line 152. Require the stated number of actual interruptions, check continuity for every changing channel, and retain the chosen destination through settlement. Name the planted reversions for the compiler-to-owner path, drawing, reversal, and reduced-motion consumer so the build checkpoint at `todo/01-interface/TODO-01-first-controls.md:456` can detect their removal.

11. **P2. Accepted navigation choices lack distinct runtime behavior or a refusal.** Path: a template selects slide navigation or suppresses navigation while a prior transition is visible. Evidence: traced `tools/winui/templates.py:381`, which accepts DrillIn, Slide with `Effect`, and Suppress, to `ui/transition.c:323`, where Suppress only clears the runner’s active flag and every other choice starts DrillIn or DrillOut. Define which choices §15 supports, refuse unsupported choices at their source line, and test that suppression clears already-applied presentation. The bare `<NavigationThemeTransition />` at `tests/test_ui.py:4310` cannot distinguish any of these cases.

Ctrl+K and persistent preference storage have no entry point in this section, which declares `Surface: no`. The relevant read-back is the compiled collection on the instantiated owner and the effective reduced-motion value at playback. I ran the compiler probes and deterministic interruption replay. Windows fixture execution was unverified because WSL interop returned `UtilBindVsockAnyPort:317: socket failed 1`.

LENS plan: findings
HIGHEST: P1
PLAN: gaps
OVERALL: needs-attention

## Round 1: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-11-25T11:38:08Z
- Candidate: 78f8c0a40c76478d69aecdddc79cf7608e9548cd
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 36
- Digest: 195ff95fb30d0ea5

**`225e725` needs changes.** A ListView instantiated from the pinned template can still insert or remove an item without starting an animation. The fixture passes around that failure by attaching declarations and invoking transition hooks itself. I ran compiler probes against the requested commit and compared its constants with the pinned WinUI source. The Windows fixture and live reference comparison were not run in this review.

1. **P1 · Integration. Compiled transitions never reach the operations that trigger them.** Path: an application instantiates the stock ListView and inserts, removes, or replaces a child. Evidence: traced `ui/template_data.c:109` through `ui/tree.c:1421`, where the nested `ItemContainerTransitions` setter is applied without populating `transition_decls`. The mutation paths at `ui/tree.c:219`, `:241`, and `:263` start no transition or frame scheduling. `tests/fixtures/test_transition.c:193` and `:211` manually perform both missing steps. An acceptance test should instantiate the compiled style, mutate it, and observe a frame without calling either helper.

2. **P1 · Adversarial. The compiler accepts invalid declarations and rejects required valid syntax.** Path: a template author supplies a collection child, an offset, a staggering flag, or a nested navigation-info declaration. Evidence: ran `python3 -B` against the commit’s `Compiler.compile_style` and `verify_fully_consumed` using variants of its own `good_xaml` fixture. `<Border />` inside `TransitionCollection`, `IsStaggeringEnabled="maybe"`, and `FromHorizontalOffset="40000"` all passed. Valid `Grid.Transitions` and `NavigationThemeTransition.DefaultNavigationTransitionInfo` failed with `unknown property element` at lines 5 and 17 respectively. `tools/winui/templates.py:1822` accepts generic elements as collection members, `:1435` accepts unbounded numbers or falls back to strings, and `:1796` rejects the required property elements.

3. **P1 · Integration. The painter ignores transition opacity.** Path: a visible path or icon fades in, including one with authored opacity of 0.5. Evidence: traced `ui/tree.c:959`, where the transition multiplier is stored, to `ui/states.c:1242`, `:1275`, and `:1352`, where visibility, fill, stroke, and group compositing read only `node->opacity`. At the first entrance frame the effective opacity can be zero while the painter still draws the icon at 0.5. The assertion at `tests/fixtures/test_transition.c:214` reads the helper directly and never checks a pixel.

4. **P1 · Integration. A deleted subtree has no drawable exit visual.** Path: an application deletes a list item containing text, an icon, or an authored transform and immediately destroys the detached subtree. Evidence: traced `ui/transition.c:346`, which retains a layout rectangle, one caller-supplied color, and authored opacity. `ui/transition.c:372` samples the animation but uses only its active flag before submitting damage. No painter consumes the ghost, its sampled opacity, or its scale. Destruction avoids retaining a dangling node pointer, but the item disappears immediately. The test at `tests/fixtures/test_transition.c:249` checks only the dirty-rectangle count.

5. **P1 · Source-defect. Default Entrance, Content, and Popup travel differs from the pin.** Path: a template omits explicit offsets, as the pinned `generic.xaml:11915` collection does. Evidence: traced pinned `dxaml/xcp/components/DependencyObject/DependencyProperty.cpp:687`. Entrance and Content default to `(0, 28)` DIPs and Popup’s vertical offset is `40`. The candidate uses `(100, 0)`, `(40, 0)`, and `50` respectively at `ui/transition.c:13`, `:18`, and `:48`. Two default transitions move along the wrong axis.

6. **P1 · Source-defect. Navigation selects the wrong default and the drill tracks differ from WinUI.** Path: a frame navigates forward or back with a bare `NavigationThemeTransition` or explicit drill-in information. Evidence: traced pinned `dxaml/phone/lib/ThemeTransitions.cpp:233`, which selects Entrance when no info is supplied. Explicit drill uses incoming scales `0.94` and `1.06`, distinct opacity splines, and separate outgoing tracks at `:2859`, `:2925`, `:2945`, and `:3009`. The pinned header at `dxaml/phone/lib/ThemeTransitions.h:328` gives forward incoming scale/opacity durations of `783/333` ms and back incoming durations of `333/333` ms. `ui/transition.c:52`, `:175`, and `:327` instead select drill for every non-suppressed declaration, including Slide, with `0.92/1.08` scales, `367/167` ms durations, and linear opacity.

7. **P2 · Quality. The parity check can pass the wrong curves and misses the required precision.** Path: an incorrect timing table or an interpolation regression goes through the section’s acceptance checks. Evidence: traced `tests/test_ui.py:4233`, which supplies expected constants matching the SDK table, and `tools/winvm/live.py:227`, which neither builds nor packs the transition fixture for comparison. `ui/transition.c:170` rounds progress to 16.16 before multiplying by travel. For the fixture’s 100-DIP entrance at 40 ms, the double-precision position rounds to `2535175` raw units, while that calculation produces `2535200`. The 25-unit error passes `tests/test_ui.py:4264`, whose `0.02` DIP tolerance permits about 1,311 raw units. Compare against captured WinUI tracks for fidelity and retain higher-precision progress through interpolation for the one-unit numerical check.

8. **P2 · Integration. Settlement discards nonidentity endpoints, and repeated reversal loses the destination.** Path: a caller reverses an entrance, toggles reduced motion during that reversal, or changes direction twice before settlement. Evidence: traced `ui/transition.c:207` through `:188`. The first reversal overwrites `from_x` with the interruption position, so a second reversal targets that intermediate position. Separately, `ui/transition.c:231` clears presentation whenever sampling returns inactive. A reversed entrance that ends offset and transparent therefore reappears at its authored position and opacity. The reversal test at `tests/fixtures/test_transition.c:152` uses a zero endpoint and never applies its terminal sample to a node.

9. **P2 · Adversarial. Retargeting can jump at the interruption timestamp.** Path: a caller retargets a moving Reposition or Reorder to a different opacity through the public `astra_transition_retarget` API. Evidence: traced `ui/transition.c:37`, `:175`, and `:192`. Those kinds have zero opacity duration, so the very first sample returns `new_to_opacity` even though the retarget captured the old opacity. The 500-interruption fixture at `tests/fixtures/test_transition.c:141` always requests opacity `ASTRA_ONE`, leaving this channel untested.

10. **P2 · Adversarial. Valid rectangles can overflow signed arithmetic.** Path: an application moves an item between two representable canvas positions, for example from `-20000` to `+20000` DIPs. Evidence: traced `ui/transition.c:281` and `:292`. Both helpers subtract signed 16.16 coordinates before widening. Each endpoint fits, but their 40,000-DIP difference does not, giving undefined C behavior. Compute the delta in 64 bits and handle an unrepresentable transition before starting it. The new ancestor-transform path at `ui/input.c:85` likewise admits `INT32_MIN` and then negates it at `:86`.

11. **P2 · Consistency. Ghost damage omits fractional edge pixels and can lose prior damage on tag reuse.** Path: deletion occurs at fractional DPI, or the same item tag starts a new exit at a different location while its previous exit is active. Evidence: traced `ui/transition.c:355`. At scale 1, a right edge of `10.5` yields exclusive device edge `10` instead of `11`. The shared conversion at `ui/dirty.c:153` already performs the required outward rounding. On tag reuse, `ui/transition.c:337` selects the live slot and `:349` clears its previous-rectangle flag before cleanup, losing the old bounds.

12. **P3 · Consistency. The compiler and tree disagree about which elements are visual.** `tools/winui/templates.py:252` classifies the new transition and navigation-info types as nonvisual. The runtime switch at `ui/tree.c:25` recognizes only the older transition kinds. When the instantiator encounters the new records as elements, they can enter the visual tree as ordinary children.

13. **P3 · Optimization. Unchanged stagger samples still cause redraws.** During the entrance delay, `ui/transition.c:156` returns identical presentation values on each tick for up to 198 ms. Each application nevertheless constructs a composite transform at `:237` and marks the node paint-dirty at `ui/tree.c:960`. After the initial presentation, the additional damage during that delay can be zero. No frame-time budget overrun was measured.

LENS adversarial: findings
LENS integration: findings
LENS source-defect: findings
LENS consistency: findings
LENS quality: findings
LENS optimization: findings
HIGHEST: P1
OVERALL: needs-attention

## Completion review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-12-09T18:09:04Z
- Candidate: 9c26a42bd234d8150da018807d93acf71388ebb1
- Effort: low
- Lenses: plan-delivery, record
- Lines: 42
- Digest: 9d317a0af2ef345b

**Completion gaps at `9c26a42`. Five of the 13 Round 1 findings are closed.** A stock ListView still cannot start the declared transitions through ordinary tree mutations. The section also lacks the required real-WinUI comparison and 500-interruption proof. The checklist should remain open.

### Plan delivery

| Round 1 | Status | Path and evidence at `9c26a42` |
|---|---|---|
| 1 | **Open, P1** | **Path:** An app instantiates a stock ListView and inserts, removes, or replaces an item. **Evidence:** Traced the compiled setter to `ui/tree.c:1907`. It does not populate the owner's declarations. The mutation entry points at `ui/tree.c:318`, `ui/tree.c:323`, and `ui/tree.c:351` do not dispatch playback. The fixture supplies declarations and starts playback itself at `tests/fixtures/test_transition.c:193` and `tests/fixtures/test_transition.c:211`. |
| 2 | **Partly closed, P1** | **Path:** A template author supplies a collection child, staggering flag, offset, or nested navigation info. **Evidence:** Ran `python3 -B` against the candidate compiler using the fixture at `tests/test_ui.py:4634`. `<Border />` and `IsStaggeringEnabled="maybe"` both compiled. Valid `Grid.Transitions` and `NavigationThemeTransition.DefaultNavigationTransitionInfo` failed at probe lines 5 and 17 through `tools/winui/templates.py:1938`. Offset `40000` was correctly refused at probe line 11. The acceptance assertion at `tests/test_ui.py:4663` counts elements without checking declaration values or owner read-back. |
| 3 | **Closed** | The Path painter reads effective opacity at `ui/states.c:1354` and uses it for visibility and painting. The fixture at `tests/fixtures/test_transition.c:214` still checks presentation state rather than painted pixels. |
| 4 | **Open, P1** | **Path:** An app removes and immediately destroys an item containing text or an icon. **Evidence:** Traced `ui/transition.c:352`, which retains bounds, a color and opacity, to `ui/transition.c:380`, which consumes only the sample's active flag and submits damage. No drawable subtree or image survives for the exit frame. The fixture calls cancellation directly at `tests/fixtures/test_transition.c:249`, leaving reinsertion unproved. |
| 5 | **Closed** | The default offsets are Entrance `(0, 28)`, Popup `(0, 40)`, and Content `(0, 28)` at `ui/transition.c:15`, `ui/transition.c:20`, and `ui/transition.c:50`. |
| 6 | **Partly closed, P1** | **Path:** A frame navigates with bare navigation info or an explicit drill selection. **Evidence:** Traced `ui/transition.c:329` and `ui/transition.c:333`. Every nonsuppressed selection dispatches DrillIn or DrillOut, including the bare declaration that requires Entrance. The incoming scales and durations changed at `ui/transition.c:54` and `ui/transition.c:59`, but opacity still uses linear interpolation at `ui/transition.c:179`, and the dispatch starts no outgoing track. |
| 7 | **Open, P2** | **Path:** A timing or interpolation regression goes through the section's acceptance test. **Evidence:** Traced the local oracle at `tests/test_ui.py:4582`. Translation may differ by `0.02` DIP, about 1,311 raw units, at `tests/test_ui.py:4622`, and scale by two units at `tests/test_ui.py:4624`. The row-count assertion at `tests/test_ui.py:4629` does not establish ten distinct observations per operation. The fixture is fingerprinted at `tools/winvm/live.py:50`, but the comparison reads no real-WinUI observations. |
| 8 | **Open, P2** | **Path:** An app reverses twice, or enables reduced motion during a reversed entrance. **Evidence:** Traced `ui/transition.c:188` and `ui/transition.c:213`. The first reversal overwrites the endpoint used by the next reversal. On settlement, `ui/transition.c:235` clears presentation even when the endpoint requires an offset or zero opacity. The reduced-motion setter at `ui/transition.c:220` operates on one runner and leaves final repaint to the caller. |
| 9 | **Closed** | Retargeting Reposition or Reorder to a different opacity now assigns a nonzero opacity duration at `ui/transition.c:197`, preserving the captured opacity at the interruption timestamp. |
| 10 | **Closed** | Reposition and Reorder widen before subtracting and refuse unrepresentable travel at `ui/transition.c:285` and `ui/transition.c:297`. The ancestor-origin negation guards include `INT32_MIN` at `ui/input.c:74` and `ui/input.c:87`. |
| 11 | **Partly closed, P2** | **Path:** An item tag starts a second exit at a different location while its first exit is visible. **Evidence:** Traced `ui/transition.c:343` to `ui/transition.c:355`. Reusing the slot clears its previous damage record before those bounds are submitted. Fractional edge rounding itself is fixed at `ui/transition.c:367`. |
| 12 | **Closed** | The runtime nonvisual switch includes the added transition and navigation-info types at `ui/tree.c:35`. |
| 13 | **Open, P3** | Identical delayed samples still reach the presentation setter at `ui/transition.c:248` and unconditionally invalidate paint at `ui/tree.c:1405`. |

**P2, required interruption coverage.** **Path:** A reversal or retargeting regression reaches the section's randomized acceptance test. **Evidence:** Traced `tests/fixtures/test_transition.c:130`. The loop runs 500 **frames** and interrupts only on the branch at `tests/fixtures/test_transition.c:136`. It exercises Reposition, requests constant scale and opacity at `tests/fixtures/test_transition.c:141`, and checks only X and opacity at `tests/fixtures/test_transition.c:144`. This falls short of the 500 interruptions required at `todo/01-interface/TODO-01-first-controls.md:476`.

### Record

The implementation commit `225e725`, fixture registration at `CMakeLists.txt:20`, portable source registration at `parts.json:46`, live fingerprint at `tools/winvm/live.py:107`, and guide update at `docs/guide/drawing.md:47` are present. The phase log records a successful full build on `ae27a9d` with 134 tests and seven skips, plus passing parts and site checks at `docs/phase-runs/2026-11-24-phase-1.md:442`. Those are historical results. I ran the compiler probes in this pass and traced the runtime and test paths. I did not rerun the full build or live suite.

**P2, acceptance evidence remains incomplete.** **Path:** A maintainer uses the section record to decide whether to mark it complete. **Evidence:** The checkpoint at `todo/01-interface/TODO-01-first-controls.md:485` requires failures on planted reversions. The build result at `docs/phase-runs/2026-11-24-phase-1.md:442` supplies no such results, and the transition test at `tests/test_ui.py:4622` cannot establish the required live precision. The unchecked items at `todo/01-interface/TODO-01-first-controls.md:479` accurately reflect the outstanding work.

**P3, review provenance is ambiguous.** The Round 1 header names `78f8c0a` at `docs/reviews/01-interface/D01-T01-s15.md:79`, while its body identifies `225e725` as the reviewed implementation at `docs/reviews/01-interface/D01-T01-s15.md:85`. The record does not explain which tree the reported probes used.

LENS plan-delivery: findings
LENS record: findings
HIGHEST: P1
LENS adversarial: findings
LENS integration: findings
LENS source-defect: findings
LENS consistency: findings
LENS quality: findings
LENS optimization: findings
LENS design: findings
HIGHEST: P1
COMPLETION: gaps
