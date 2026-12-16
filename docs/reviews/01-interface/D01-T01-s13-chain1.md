## Plan review: none

- Writer: agy
- Run: 2026-11-25T07:19:47Z
- Candidate: 4f5f8c63bacfec4d75e4a6e0609b70432e606018
- Effort: medium
- Lenses: plan
- Skipped: astra (incomplete: no final plan verdict line)
- Lines: 23
- Digest: d478f5ec7417b189

**Revise §13 before coding.** The pinned corpus contains a valid `Path.Data` binding that a strict geometry parser must preserve, and the proposed raster oracle can reject an analytically correct pixel. Both affect ordinary inputs.

1. **P1. “Every pinned Path compiles” needs an independent inventory and a binding case.** **Path:** WinUI’s `generic.xaml:15774` contains `Data="{TemplateBinding Content}"`. **Evidence:** ran a Python `ElementTree` scan over the exact two locations named in §13. It found **10** `Path` elements with `Data`: nine literals and one binding. Three literals are in the `perf2026` file excluded by `pin.json`. The production compiler visits eight selected styles, so a test that enumerates only what that compiler visited can pass while missing paths. Specify whether the contract is the stated glob or the pin’s filtered corpus. Enumerate it independently, dispatch bindings before geometry parsing, and verify each expected source occurrence against generated output. Include a malformed literal in a style outside `TARGET_STYLES`. [Compiler traversal](./tools/winui/templates.py#L1505) · [Pin and exclusions](./tools/winui/pin.json#L4) · [Pinned binding](https://github.com/microsoft/microsoft-ui-xaml/blob/5417e89b32818cfd85f757e9d1290203dc3cfecb/dxaml/xcp/dxaml/themes/generic.xaml#L15774)

2. **P1. Emitting the pinned checkmark geometry conflicts with the SDK’s icon rule.** **Path:** `CheckGlyph` and `SelectedGlyph` contain the same Microsoft checkmark outline as literal coordinates. A compiler that emits every literal verbatim puts that artwork in `ui/template_data.c`. **Evidence:** traced the two source elements and the existing compiler precedent that maps font glyphs to SDK icon identifiers. Keep parser coverage for the upstream literals, map the shipped checkmark to SDK-owned artwork, and verify the generated C contains the SDK reference. This preserves both the corpus test and the asset rule. [Pinned checkmark](https://github.com/microsoft/microsoft-ui-xaml/blob/5417e89b32818cfd85f757e9d1290203dc3cfecb/controls/dev/CommonStyles/ListViewItem_themeresources.xaml#L668) · [SDK asset rule](./AGENTS.md#L14) · [Existing icon mapping](./tools/winui/templates.py#L953)

3. **P1. The 16×16 point-sampled oracle cannot enforce a per-pixel tolerance of 4/255 against analytic horizontal coverage.** **Path:** a vertical edge of a filled icon covers the leftmost `7/256` of a pixel. That coordinate is exactly representable in 16.16, and a straight-sided cubic can produce it. **Evidence:** ran `python3 -c 'x=7/256; print(round(255*x),sum((i+.5)/16<x for i in range(16)))'`. Output was `7 0`: analytic coverage rounds to 7, while all 16 horizontal sample centers miss on every row. Keep this as a known-answer case. Use independent horizontal interval integration to test the specified rasterizer, and a separately converged geometric reference to test curve flattening. Define flatness in device pixels after transformation. [Raster acceptance criterion](./todo/01-interface/TODO-01-first-controls.md#L393)

4. **P1. A compiled path can pass every compiler test and still draw nothing at its intended size.** **Path:** the pinned `CheckGlyph` has coordinates up to 295, `Width="18.5"`, `Height="17"`, `Stretch="Fill"`, a theme fill and initial opacity zero. A storyboard makes it visible. **Evidence:** traced the XAML through the proposed generated element/value kinds. The plan stops at emission. The existing layout dispatcher has no `Path` case, and the plan names no consumer that turns compiled geometry and its arranged bounds into pixels. Add one generated-table-to-pixels test using SDK-owned geometry: instantiate it, arrange it, resolve its fill, show it through the state transition, then return to the initial state and verify the pixels clear. Also read back a bound `Data` value through that route. A standalone C path fixture cannot establish this. [Pinned layout and paint properties](https://github.com/microsoft/microsoft-ui-xaml/blob/5417e89b32818cfd85f757e9d1290203dc3cfecb/controls/dev/CommonStyles/ListViewItem_themeresources.xaml#L668) · [Visibility transition](https://github.com/microsoft/microsoft-ui-xaml/blob/5417e89b32818cfd85f757e9d1290203dc3cfecb/controls/dev/CommonStyles/ListViewItem_themeresources.xaml#L597) · [Layout dispatch](./ui/layout.c#L841)

5. **P2. The radial contract should use the available pinned implementation.** **Path:** an app moves `Center`, leaves `GradientOrigin` at its default, or selects a different interpolation space. **Evidence:** ran `git show HEAD:controls/dev/RadialGradientBrush/RadialGradientBrush.cpp` and read the IDL at the pinned commit. Both points independently default to `(0.5, 0.5)`. WinUI sends `GradientOrigin - Center` to Composition in **both** mapping modes and forwards `InterpolationSpace`, whose default is `Auto`. The sparse working tree omits these files, but the local Git object database contains them. Test moving only the center on a non-square, translated shape in each mapping mode. State whether the deliverable covers sRGB alone or the full interpolation property. Define zero radius, coincident linear endpoints, focus on or outside the ellipse, repeated stop offsets, empty/single-stop brushes and translucent stops. For ambiguous pixels, capture WinUI’s result independently of the Python formula. [Pinned origin conversion](https://github.com/microsoft/microsoft-ui-xaml/blob/5417e89b32818cfd85f757e9d1290203dc3cfecb/controls/dev/RadialGradientBrush/RadialGradientBrush.cpp#L164) · [Pinned defaults](https://github.com/microsoft/microsoft-ui-xaml/blob/5417e89b32818cfd85f757e9d1290203dc3cfecb/controls/dev/RadialGradientBrush/RadialGradientBrush.idl#L12) · [Windows App SDK brush documentation](https://learn.microsoft.com/windows/windows-app-sdk/api/winrt/microsoft.ui.xaml.media.radialgradientbrush)

6. **P2. The proposed fixtures leave distinct geometry and parser operations unproved.** **Path:** an app supplies a rotated endpoint ellipse, a dashed closed ring, an open filled figure, or smooth relative commands after a new figure. **Evidence:** traced the quarter-ring checkpoint to the angular API and the corpus to its nine straight-line literals. Neither exercises endpoint arc conversion or smooth command state. Add exact decoded-command fixtures for implicit lines after `M`, relative coordinates after `Z`, `S`/`T` reflection and reset, adjacent one-character arc flags, unsigned radii, misplaced `F`, incomplete repeats and overflow after relative addition. Add rendered cases for the four large-arc/sweep combinations, rotated unequal radii, undersized radii, zero radius and coincident endpoints. For fill and stroke, distinguish implicit fill closure from open stroke caps, use same- and opposite-winding nested contours, and specify dash phase across joins, closed seams and subpaths, including odd arrays, zero-length entries and an all-zero cycle. A 90-degree endpoint alone does not establish the ring’s direction, radius or thickness. [Plan checkpoints](./todo/01-interface/TODO-01-first-controls.md#L393) · [Pinned parser and flag handling](https://github.com/microsoft/microsoft-ui-xaml/blob/5417e89b32818cfd85f757e9d1290203dc3cfecb/dxaml/xcp/core/core/elements/geometry.cpp#L1751) · [Implicit line and reflection handling](https://github.com/microsoft/microsoft-ui-xaml/blob/5417e89b32818cfd85f757e9d1290203dc3cfecb/dxaml/xcp/core/core/elements/geometry.cpp#L1856)

7. **P2. Transform and compositing support have no observable acceptance case.** **Path:** a gradient-stroked path is nonuniformly scaled, partially clipped and painted inside a group-opacity layer. **Evidence:** traced the existing layer API: its blend functions take **target-space** pixels, distinguish straight from premultiplied color, and apply active clips and opacity. §13’s listed gradient comparisons can all run on an identity surface. Specify the local bounds used for relative brush mapping, when stroke expansion and dashing occur, and how absolute brush units scale. Test a translated or rotated non-square gradient with a translucent stop inside a clipped layer. Cropping must preserve the gradient position, the stroke must transform with the geometry, and popping the layer must apply opacity once. Include a singular transform and verify the destination stays intact. [Layer blend contract](./ui/layer.h#L73) · [Transform failure contract](./ui/transform.h#L78) · [Existing absolute brush scaling](./ui/theme.c#L24)

8. **P2. `__int128` and `isqrt128` do not by themselves establish a freestanding or range-safe implementation.** **Path:** the Windows target links a radial gradient using variable-width division, or a large, valid ellipse overflows an intermediate while forming the discriminant. Long chart paths also need storage for flattened edges. **Evidence:** compiled a signed `__int128` division with `clang --target=x86_64-w64-windows-gnu -ffreestanding -O2 -S`. It emitted `callq __divti3`. SDK programs link with `-nostdlib`, and the transform implementation already supplies integer division logic. Specify intermediate bounds and normalization before squaring, reuse suitable freestanding arithmetic, and link a tier-0 fixture that actually evaluates the radial branch. Define scratch ownership, capacity failure and whether failure can partially paint. Test capacity exhaustion and representable coordinates near the public limits. [Link contract](./cmake/AstraSDK.cmake#L68) · [Existing division implementation](./ui/transform.c#L37) · [Public coordinate type](./ui/theme.h#L8)

9. **P2. The WinUI frame comparison has no working reference case, and `--check` cannot produce one.** **Path:** a reviewer runs the listed checks after regenerating `ui/template_data.c`. **Evidence:** traced the reference host: its `Data` handler accepts `PathIcon` only and explicitly refuses `Shapes.Path`. Its generic brush conversion constructs a solid brush. The live runner includes `ui/template_data.c` in `COVERED`, but `--check` returns before `attempt()`. Add named stroke and gradient cases that the reference host can construct, identify the compared channels, pixels and numeric corner tolerance, and run the actual live pass when owed before checking its receipt. Include the new renderer sources in receipt coverage if later changes to them are meant to invalidate these frames. The step-one manifest and site checks establish registration and documentation only. [Reference geometry handler](./reference/App.xaml.cs#L678) · [Reference brush conversion](./reference/App.xaml.cs#L779) · [Receipt inputs](./tools/winvm/live.py#L35) · [Check versus execution](./tools/winvm/live.py#L281)

LENS plan: findings  
HIGHEST: P1  
PLAN: revise

## Plan review: none

- Writer: agy
- Run: 2026-11-25T07:54:01Z
- Candidate: 9bcab953d1779e293404c541c0bca877d7d0ad68
- Effort: medium
- Lenses: plan
- Skipped: astra (incomplete: no final plan verdict line)
- Lines: 15
- Digest: 43ceec7060929c51

**Revise §13 at `9bcab95`.** The seven direct `Path.Data` attributes are the right count for that query. The same pinned template also sets geometry through two visual-state setters and draws its bound path entirely with a stroke. Both routes can break while the proposed acceptance checks pass.

1. **P1. The corpus check misses two geometry setters.** **Path:** Maximizing and restoring a window selects `WindowStateMaximized` and `WindowStateNormal`. Each state supplies a different literal through `<Setter Target="Path.Data" Value="…">`. **Evidence:** ran `git -C ~/.cache/astra-sdk/winui grep -n 'Target="Path.Data"' 5417e89 -- dxaml/xcp/dxaml/themes/generic.xaml`. It returned lines `15758` and `15763`. The compiler has a separate setter-value route at `tools/winui/templates.py:1239`, and §13’s inventory at `TODO-01-first-controls.md:392` counts only direct attributes. Include both setters in the independent inventory and malformed-input check. Exercise normal → maximized → normal with SDK-owned geometry and verify the effective `Data` and pixels at each step. Apply the SDK artwork rule to both caption glyphs before emission.

2. **P1. The bound `Path` can return the correct `Data` and still paint nothing.** **Path:** The pinned `WindowCaptionButton` sets `Stroke`, `StrokeThickness` and round start and end caps. It supplies no `Fill`. Its common states also change `Path.Stroke`. **Evidence:** traced pinned `generic.xaml:15721`, `15735` and `15770–15780` against the runtime contract at `TODO-01-first-controls.md:383`. That contract requires resolved theme fill and bound-data readback. Its standalone stroke frame and filled checkmark transition can both pass with the compiled stroke consumer missing. Require a compiled, stroke-only path to paint from bound geometry, change stroke color on press and restore it on release. Replace and clear the bound content after arrangement and verify the old pixels disappear.

3. **P2. The stated flatness bound permits a curve that fails the pixel tolerance.** **Path:** A filled quadratic has a nearly vertical edge `M0,0 Q0.0625,0.5 0,1 Z`. Its control point is `1/16` pixel from the chord and the curve itself deviates by only `1/32`. Flattening it to that chord gives zero coverage. **Evidence:** ran `python3 -c 't=[(i+.5)/16 for i in range(16)]; print(round(255*sum(2*u*(1-u)/16 for u in t)/16))'`. The independent interval result is **5**, outside the allowed error of **4** at `TODO-01-first-controls.md:395`. Keep the `7/256` straight-edge case and add this curve as a deterministic fixture. Make the coverage tolerance govern subdivision where the geometric flatness test alone would stop too early.

4. **P2. The stroke frame can pass with visibly wrong interior pixels.** **Path:** A fully covered stroke pixel renders 30 channel levels too dark. A whole-frame comparison using the stated “corner limit” accepts it. **Evidence:** traced `TODO-01-first-controls.md:396` against `tests/test_live.py:1364–1373`. The repository’s existing comparison allows 40 only in its defined corner region and 2 elsewhere. Specify the stroke frame’s antialiased edge region independently of the SDK output and enforce the tighter limit on its solid interior and background.

5. **P2. The committed plan omits the decoded-command assertions described in the review request.** **Path:** A parser accepts `S` after a new figure or relative `m` after `Z` but emits the wrong control point or endpoint. The direct-attribute corpus and malformed-input check can still pass. **Evidence:** traced the parser contract and verification list at `TODO-01-first-controls.md:383` and the acceptance gate at line `399`. They name supported syntax and successful compilation, but give no required comparison of decoded commands. Carry the exact-output fixtures into §13, including implicit lines after `M`, current-point restoration after `Z`, and reflection and reset for both `S` and `T`.

LENS plan: findings
HIGHEST: P1
PLAN: revise

## Plan review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-11-25T08:03:33Z
- Candidate: f5c1c33ee7d6463de305898e2da7d36fb1dde818
- Effort: medium
- Lenses: plan
- Lines: 14
- Digest: 9441ece162f90aa3

§13 still has gaps. The `1/128` flatness bound, both exact coverage fixtures, the decoded-command cases and the geometry-based stroke comparison are present. The remaining gaps concern what can pass the compiler, layout and state checkpoints.

1. **P1. The nine-occurrence check can pass while the production compiler skips both caption setters.** **Path:** Regenerating templates from the WinUI pin takes the `compile_checkout` route. **Evidence:** traced the production loop over `TARGET_STYLES`, the corpus test that calls `parse_value` directly, and the malformed-input test that invokes the separate `--parse-file` route. Build step 2 still accepts seven direct attributes. Require the normal generation command to validate all nine source locations and refuse a malformed out-of-target setter at its actual `file:line`. Assert the specific icon for each named state. The current membership assertion accepts both setters mapping to the same icon. [Build step 2](/home/d-k-oss/Astra-OS/AstraSDK/todo/01-interface/TODO-01-first-controls.md:392) · [Production traversal](/home/d-k-oss/Astra-OS/AstraSDK/tools/winui/templates.py:1839) · [Corpus assertion](/home/d-k-oss/Astra-OS/AstraSDK/tests/test_ui.py:3658) · [Fixture-only traversal](/home/d-k-oss/Astra-OS/AstraSDK/tools/winui/templates.py:1969)

2. **P2. Releasing the caption button can leave the pressed stroke color active and still pass.** **Path:** A user presses and releases the caption button while its bound `Content` stays the same. **Evidence:** traced the fixture from `Pressed` back to `Normal`. It replaces `Content` before rendering the release frame, then checks only that the pixels differ from the original. Either the geometry change or a stale red stroke satisfies that assertion. The fixture also hand-writes the tables, substituting a fixed thickness and literal colors for the pinned template’s resource and binding inputs. Require a frame from compiler-emitted tables immediately after release, with unchanged content, that equals the original normal frame. Then replace and clear content in separate frames. [Pinned caption path](https://github.com/microsoft/microsoft-ui-xaml/blob/5417e89b32818cfd85f757e9d1290203dc3cfecb/dxaml/xcp/dxaml/themes/generic.xaml#L15770) · [Fixture inputs](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/test_path.c:619) · [Release assertion](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/test_path.c:684)

3. **P2. Intrinsic sizing has no acceptance case for literal or replaced geometry.** **Path:** A template places a path without explicit dimensions in an auto-sized parent. Replacing its bound geometry changes the size the parent needs. **Evidence:** traced `ASTRA_TVAL_PATH` assignment, which stores segment indices, to measurement, which reads `intrinsic_width` and `intrinsic_height`. The adjacent SDK-icon branch assigns those dimensions explicitly. The caption fixture fixes both dimensions at 16, so it cannot detect a zero natural size or stale measurement after replacement. Require an auto-sized literal path with known bounds, then replace its bound geometry with a different extent and clear it. Check desired size, arranged bounds and pixels at each step. [Geometry assignment](/home/d-k-oss/Astra-OS/AstraSDK/ui/tree.c:920) · [Path measurement](/home/d-k-oss/Astra-OS/AstraSDK/ui/layout.c:849) · [Fixed-size fixture](/home/d-k-oss/Astra-OS/AstraSDK/tests/fixtures/test_path.c:620)

4. **P2. An unnamed compiled path can lose its fill and stroke.** **Path:** A template author supplies a static shape with `Data` and `Fill` or `Stroke`. Such a shape needs no `x:Name` for state targeting. **Evidence:** traced both brush lookups in the path painter. Each requires `node->name`, and the painter returns successfully when neither brush supplies visible paint. Both planned end-to-end examples use named elements. Require one unnamed, compiler-emitted path with a static brush to paint at its arranged location. [Brush resolution](/home/d-k-oss/Astra-OS/AstraSDK/ui/states.c:1102) · [Empty-paint return](/home/d-k-oss/Astra-OS/AstraSDK/ui/states.c:1115)

LENS plan: findings  
HIGHEST: P1  
PLAN: gaps  
OVERALL: needs-attention

## Round 1: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-11-25T08:21:05Z
- Candidate: fea0b78a55a9e8478199a9cf9a941f68e56c0209
- Effort: medium
- Lenses: adversarial, integration, source-defect, consistency, quality, optimization
- Lines: 48
- Digest: b464d81867bd1ad5

`fea0b78` needs attention. Valid inputs can produce a missing stroke, a visibly wrong arc, or square corners on a rounded gradient. The live WinUI comparison is also outstanding. I ran `python3 -B tools/winvm/live.py --check` and it exited 1 with `a live pass is owed`. The corpus validator returned 9. Windows-target `-O2 -ffreestanding` assembly for both new C files contained no `__divti3` or `__udivti3` calls.

### P1 findings

1. **A short endpoint arc can render as a semicircle.** Path: an app draws `M0,20 A20,20 0 0 1 10,20`. The intended arc deviates from its chord by about 0.64 px. Evidence: traced `ui/path.c:527` and `ui/transform.c:58`. For these exact coordinates, the squared center coefficient is `15 × 2^60`, which exceeds `INT64_MAX`. The division helper narrows it to a negative value, and the caller clamps it to zero. That puts the center at the chord midpoint and gives the cubic generator a 180-degree sweep. Keep the quotient wide through the square root.

2. **Compiled paths lose ordinary strokes and literal colors.** Path: a template uses `Stroke="{ThemeResource ...}"` with default thickness, or `Fill="#FF112233"` on an unnamed path. Evidence: traced `ui/tree.c:85`, `ui/tree.c:947` and `ui/states.c:1147`. A new node starts with zero stroke thickness and the draw call suppresses it. Pinned WinUI sets `Shape_StrokeThickness` to `1.0` in `DependencyProperty.cpp:151`. Separately, I ran `Compiler().parse_value('#FF112233','Fill','s.xaml',7)` with the equivalent `Stroke` property and observed `ASTRA_TVAL_ENUM_STR`. The static brush consumer at `ui/tree.c:958` handles brush IDs and colors only. Both paths can compile successfully and paint nothing.

3. **Rounded gradients become rectangular under an identity transform.** Path: a caller draws a rounded rectangle with a linear or radial gradient on a surface whose `transform` points to an identity matrix. Evidence: traced `ui/gradient.c:389` and `ui/gradient.c:401`. The null-transform branch passes `radii` to `astra_shape_coverage`. The transformed branch tests only the rectangle bounds at all 16 samples. For a 20×20 rectangle with radius 10, it fully paints corner pixel `(0,0)`. Use the rounded-shape membership test after inverse mapping.

4. **Auto-sizing and stretch use incompatible geometry bounds.** Path: an auto-sized template contains a filled semicircle `M0,10 A10,10 0 0 1 20,10 Z`, or a horizontal stroked line. Evidence: traced `ui/tree.c:335`, `ui/layout.c:849` and `ui/states.c:1118`. The intrinsic calculation sees only the arc endpoints, gives the semicircle zero height, and drawing exits successfully without painting. It also omits stroke extent. Meanwhile `ui/path.c:725` pads arc endpoints by the maximum radius for stretch and gradient mapping. A quadratic uses its control point as an extremum even when the curve never reaches it. Derive measurement, stretch and relative brush bounds from the actual geometry, with stroke extent applied where the shape contract requires it.

5. **A failed combined fill and stroke leaves pixels behind.** Path: a filled, outlined template path draws into a caller-supplied scratch allocator that runs out of space during stroke expansion. Evidence: traced `ui/path.c:1470` and `ui/path.c:1474`. The fill has already blended into the destination when the stroke allocates. The function returns `false` with a visible fill, and retrying a translucent fill composites it twice. The OOM fixture at `tests/fixtures/test_path.c:523` calls only `astra_path_fill_argb`. Reserve or prepare both passes before the first blend.

6. **The strict compiler accepts signed arc radii that pinned WinUI refuses.** Path: an external XAML template supplies `A-5 5 ...` or `A+5 5 ...`. Evidence: ran `parse_path_markup` for both spellings. Both emitted radius `327680`. Pinned `geometry.cpp:1926` selects unsigned parsing for the first two operands, and `StringConversions.cpp:695` explicitly excludes either leading sign. `tools/winui/templates.py:1088` applies `abs`, and `tests/test_ui.py:3610` requires that divergent behavior. Reject the sign at the token and preserve the source location.

### P2 findings

7. **Closing a figure does not terminate its stored contour.** Path: `M0,0 L10,0 L10,10 Z L0,10` draws a closed triangle followed by an open segment starting at `(0,0)`. Evidence: traced `ui/path.c:681`, `ui/path.c:638` and `ui/path.c:824`. `Z` resets the current coordinate but leaves the closed contour active. The next line appends its endpoint to that contour, turning the fill into a square and losing the open stroke caps. The parser fixture checks the decoded coordinate only.

8. **Dash phase and caps break at vertices and closed seams.** Path: a polyline’s gap ends exactly at a vertex, a dashed ring has an on-run crossing its seam, or a dotted stroke uses `{0,2}` with a nonzero offset. Evidence: traced `ui/path.c:1282`, `ui/path.c:1337` and `ui/path.c:1345`. The offset scan stops at a zero entry with phase still unconsumed. At an exact vertex the `pos < seg_len` guard omits the first point of the next dash. Closed runs are always expanded as open and never joined across the seam. The odd-array test at `tests/fixtures/test_path.c:384` counts painted and empty pixels, so a displaced or missing dash can pass.

9. **Shape stretch scales pen thickness and can draw outside the arranged box.** Path: a template stretches a small outlined icon into a larger rectangle or uses `UniformToFill` on a non-square slot. Evidence: traced `ui/path.c:1442`, `ui/path.c:1468` and `ui/path.c:1474` against pinned `shape.cpp:286` and `shape.cpp:1048`. The SDK fits the centerline to the full destination, then transforms the expanded stroke with that same fit. WinUI reserves the pen width before fitting geometry and clips `UniformToFill`. Keep shape stretch separate from the subsequent render transform, which legitimately scales the whole shape.

10. **Stroke flattening does not meet the device-space tolerance.** Path: a caller strokes a shallow quadratic or scales up a round cap. Evidence: traced `ui/path.c:1373` and `ui/path.c:1008`. Stroke subdivision starts at `1/16` px, versus §13’s `1/128` px. Round joins and caps discard the calculated tolerance entirely. A unit-scale quadratic whose midpoint deviates by `1/32` px can therefore become a straight stroke. Exercise the stroked curve and enlarged caps against a device-space reference.

11. **Path opacity is applied twice where fill and stroke overlap.** Path: an opaque filled and outlined path animates through `Opacity=0.5`. Evidence: traced `ui/states.c:1128`, `ui/states.c:1139` and `ui/path.c:1470`. Fill and stroke each receive half alpha and blend independently. A fully covered overlap reaches about 75% opacity while the rest of the shape remains at 50%. Composite the completed shape through one opacity group.

12. **Bound geometry and incremental repaint depend on the node name or a size change.** Path: an unnamed path uses `Data="{TemplateBinding Content}"`, or an app replaces a named path with different geometry of the same dimensions. Evidence: traced `ui/states.c:990`, `ui/states.c:1005`, `ui/states.c:1157` and `ui/tree.c:355`. An unnamed bound path takes the zero-size fallback even when `Content` is set. For equal-size replacements the intrinsic setter skips invalidation and `astra_states_set_binding` only updates the binding table at `ui/states.c:308`. A direct draw can see the new value while an incremental redraw leaves old pixels. The fixture clears its framebuffer before drawing at `tests/fixtures/test_path.c:793`.

13. **Degenerate repeating gradients select the first stop.** Path: a repeating linear gradient’s endpoints coincide or a repeating radial gradient’s radius becomes zero. Evidence: traced `ui/gradient.c:216`, `ui/gradient.c:250` and `ui/gradient.c:69`. Both degenerate branches request the documented last-stop result by sampling at `t=1`. `Repeat` maps that to zero. Distinct stops at offsets 0 and 1 therefore produce the opposite endpoint color.

14. **Overflowing scientific notation loses the required XAML diagnostic.** Path: a user edits a path coordinate to `1e999`. Evidence: ran `python3 -B -c "from tools.winui.templates import parse_path_markup; parse_path_markup('M1e999,0','bad.xaml',7)"`. It raised `OverflowError: cannot convert float infinity to integer` at `tools/winui/templates.py:815`, without `bad.xaml:7`. Check finiteness and range before rounding.

15. **The claimed end-to-end and coverage proofs leave gaps.** Path: a compiler change emits the wrong path metadata, or a raster regression affects pixels outside the eight fixed probes. Evidence: traced `tests/fixtures/test_path.c:615` and `tests/fixtures/test_path.c:743`. The runtime tests construct C tables by hand, while `tests/test_ui.py:3650` tests parsed values separately. No generated checkmark or caption table crosses that boundary in these tests. The normal state-machine initializer also omits `path_segs` at `ui/states.c:279`. For the raster oracle, `tests/fixtures/test_path.c:185` emits all pixels for only 60 of 1,000 paths. `tests/test_ui.py:3430` uses a fixed 64-step reference without testing convergence. Feed compiler output into the pixel fixture and compare all pixels for the stated corpus.

### P3 finding

16. **Static literal paths allocate and copy their entire segment table on every draw.** Evidence: traced `ui/states.c:1178` through `ui/states.c:1191`. The renderer allocates a second representation, copies every field, and frees it after painting. An opacity animation repeats this work even when geometry is constant. A shared immutable segment representation would remove one allocation and one full traversal per draw. I found no measured frame-time target to grade this higher.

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
- Run: 2026-11-30T10:26:05Z
- Candidate: 509100e82ea1e5f77c5c982cafbfa1e02e17ba58
- Effort: low
- Lenses: plan-delivery, record
- Lines: 29
- Digest: ab8a7c043acf524f

## Part 1. Completeness

1. **`present`** Portable rendering and integration. The run record reports `10 parts ok` and a clean documentation build. The full build on `509100e` passed 152 tests with 18 skipped. `docs/phase-runs/2026-11-30-phase-1.md:40` and `:43`.
2. **`present`** Cubic and quadratic filling under both fill rules. The fixture generates 1,000 paths, and the independent oracle checks all 256 pixels of each within 4/255. It also checks reference convergence on the first 20 paths. `tests/fixtures/test_path.c:141` and `tests/test_ui.py:3571`.
3. **`present`** Stroke, endpoint arcs and allocation failure. The fixtures cover the four endpoint-arc flag combinations, degenerate arcs, dash transitions and all-or-nothing fill plus stroke. The live stroke comparison enforces separate limits for solid pixels and antialiased edges. `tests/fixtures/test_path.c:248`, `:270`, `:952`, `:1011` and `tests/test_live.py:1505`.
4. **`missing-in-scope` · P2** The angular-arc checkbox claims a 90-degree quarter ring at **every size from 8 through 128**. Its test exercises eight even sizes. Even there, a short symmetric arc around 45 degrees can satisfy every assertion while missing both ends. **Path:** an app draws a progress ring at an odd diameter or receives a truncated sweep. **Evidence:** traced `todo/01-interface/TODO-01-first-controls.md:403` to `tests/fixtures/test_path.c:194`, `:203`, `:230` and `:244`. The fixture also uses integer division for the radius, which would round down odd diameters. Verify all 121 diameters, including half-pixel radii, against the expected endpoints and radial band.
5. **`present`** Linear and radial gradient rendering has live WinUI evidence. The first run caught a 29-level color error. After correction, both gradient frames met the 2/255 RGB limit. `docs/phase-runs/2026-11-30-phase-1.md:29`, `:35` and `tests/test_live.py:1509`.
6. **`missing-in-scope` · P3** The binding contract still specifies premultiplied stop interpolation. The live result established straight-alpha sRGB interpolation, which the implementation now uses. A maintainer following the checklist could reintroduce the measured error. Update the contract to preserve the live-verified behavior. `todo/01-interface/TODO-01-first-controls.md:389`, `ui/gradient.c:85` and `docs/phase-runs/2026-11-30-phase-1.md:29`.
7. **`present`** XAML compilation, refusal diagnostics and runtime state changes. The tests inventory six literal attributes, one binding and two setters, assert source locations on malformed markup, and compile emitted C tables for a pixel test. The release check renders before replacing bound content. `tests/test_ui.py:3622`, `:3720`, `:3743`, `:3814` and `tests/fixtures/test_path.c:683`.
8. **`present`** Build, live and reversal evidence. The recorded reversal broke both rounded-gradient corner checks and restoring the production code passed. The phase record identifies the successful full build and live run. I independently ran `python3 -B tools/winvm/live.py --check` at the candidate and observed `no live pass is owed`. `docs/phase-runs/2026-11-24-phase-1.md:384` and `docs/phase-runs/2026-11-30-phase-1.md:40`.

The section declares `Surface: no` and assigns application settings and records to callers. Menus, shortcuts, dialogs, persistence and file recovery therefore have no checklist item here. `todo/01-interface/TODO-01-first-controls.md:28` and `:393`.

## Part 2. Excellence

**Alternative: native WinUI `Shapes.Path`, `LinearGradientBrush` and `RadialGradientBrush`.** The live frames establish parity within specified tolerances for the tested stroke and brushes. The two scheduled lenses provide no basis for claiming superior rendering.

1. **`in-scope` · P2** Quarter-ring fidelity is unproven across the advertised range. **Target:** 121 of 121 diameters checked, with a truncated sweep and an incorrect radius each causing a failure. **Path:** an app chooses any supported ring diameter. **Evidence:** traced the eight-size table and quadrant assertions in `tests/fixtures/test_path.c:194` and `:230`.

## Gap list

1. `missing-in-scope` · **P2** · The checked angular-arc item lacks all-size, endpoint and radial-band proof.
2. `missing-in-scope` · **P3** · The written interpolation contract contradicts the live-verified gradient behavior.
3. `in-scope` · **P2** · Establish quarter-ring fidelity at all 121 diameters with a check that detects a short sweep or wrong radius.

LENS plan-delivery: findings  
LENS record: findings  
HIGHEST: P2  
COMPLETION: gaps

- Implemented: repaired quarter-ring verification to check all 121 integer diameters 8..128 (including exact half-pixel radii for odd diameters), 0/45/90-degree endpoints, flat-cap stops, inner/outer/solid radial bands, and 45-degree symmetry in 4e47b28c106b6dfc93b8b5a916b776609d5134e7
- Implemented: repaired written gradient interpolation contract with dated note recording live-verified WinUI straight-alpha sRGB stop interpolation in 4e47b28c106b6dfc93b8b5a916b776609d5134e7
- Implemented: repaired quarter-ring fidelity falsifiability with 5 negative probes at diameters 33 and 64 proving truncated sweeps (15..75 deg, 0..60 deg), wrong radii (r-3, r+3), and overshoot (-10..110 deg) fail the verifier in 4e47b28c106b6dfc93b8b5a916b776609d5134e7

## Reconciliation review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-11-30T10:43:25Z
- Candidate: 4e47b28c106b6dfc93b8b5a916b776609d5134e7
- Effort: low
- Lenses: adversarial, integration, plan-delivery, record
- Lines: 12
- Digest: 14e7bd2e3140721b

1. **open · P2.** The fixture now checks all 121 diameters with exact half-pixel radii and probes both endpoints. Its radial-band check still allows a broken quarter ring at diameters 8 through 23. **Path:** An app draws a two-pixel-wide progress ring at one of those sizes. **Evidence:** Traced `tests/fixtures/test_path.c:203` and `tests/fixtures/test_path.c:257`. The fixture subtracts a 1.25-pixel margin from each side of a two-pixel stroke, so the required solid band is empty. Symmetric gaps between the 0°, 45° and 90° probes can pass every remaining assertion at `tests/fixtures/test_path.c:284`. The writer’s entry at `docs/reviews/01-interface/D01-T01-s13.md:187` therefore overstates the proof of continuous 90° coverage required by `todo/01-interface/TODO-01-first-controls.md:403`.
2. **closed.** The dated correction at `todo/01-interface/TODO-01-first-controls.md:389` explicitly identifies straight-alpha sRGB as the live-verified interpolation rule. It agrees with `ui/gradient.c:85` and the writer’s entry at `docs/reviews/01-interface/D01-T01-s13.md:188`. I ran the stamp’s `section_contract` comparison on the two specified commits. It returned `True`, confirming the correction preserved the reviewed promise under `scripts/lib/todo_graph.py:943`.
3. **closed.** The repair exercises all 121 diameters and requires the verifier to reject truncated sweeps and radii displaced by three pixels in both directions at diameters 33 and 64. The negative assertions and diameter count are at `tests/fixtures/test_path.c:305` and `tests/fixtures/test_path.c:310`. They substantiate the falsifiability target recorded at `docs/reviews/01-interface/D01-T01-s13.md:174` and the corresponding writer entry at `docs/reviews/01-interface/D01-T01-s13.md:189`. The supplied candidate gate reports the path test passed.

**New finding · P3.** The overshoot probe starts at −10° and sweeps 110°, so its endpoint is 100°. The fixture comment and writer’s entry describe an endpoint of 110°. The probe still overshoots both ends. `tests/fixtures/test_path.c:229`, `ui/path.c:205`, `docs/reviews/01-interface/D01-T01-s13.md:189`.

LENS adversarial: findings  
LENS integration: clean  
LENS plan-delivery: findings  
LENS record: findings  
HIGHEST: P2  
RECONCILIATION: gaps

- Implemented: repaired continuous quarter-ring radial-band verification across all 121 diameters including 8..23 (2 px stroke) by checking every quadrant-1 centerline pixel within inner + 0.5 to outer - 0.5 (c >= 128, band_checked > 0) plus symmetric mid-arc gap negative probes (0..25, 43..47, 65..90 deg) at diameters 16, 33, and 64 in 4f5cd4e2d3d884a39a6ce87c65555abe9b35d85a
- Implemented: repaired overshoot probe comment to state start -10 deg, sweep 110 deg, endpoint 100 deg in 4f5cd4e2d3d884a39a6ce87c65555abe9b35d85a

## Reconciliation review: astra (`gpt-6.2-astra` via `codex`)

- Writer: agy
- Run: 2026-11-30T11:10:07Z
- Candidate: 4f5cd4e2d3d884a39a6ce87c65555abe9b35d85a
- Effort: low
- Lenses: adversarial, integration, plan-delivery, record
- Lines: 11
- Digest: 8504d62eab6d4bec

1. **closed.** The fixture checks all 121 diameters with exact half-pixel radii for odd sizes. Both endpoints must be covered. The two-pixel strokes that failed the earlier review now have a nonempty centerline band, and every sampled pixel in that band must reach 128/255 coverage. A deliberately broken arc retains the endpoints and midpoint while leaving two gaps, and the verifier must reject it. `tests/fixtures/test_path.c:197`, `tests/fixtures/test_path.c:219`, `tests/fixtures/test_path.c:246`, `tests/fixtures/test_path.c:273`, `tests/fixtures/test_path.c:305`, `tests/fixtures/test_path.c:328`, `docs/reviews/01-interface/D01-T01-s13.md:187`, `docs/reviews/01-interface/D01-T01-s13.md:214`
2. **closed.** The dated correction specifies the live-verified straight-alpha sRGB interpolation used by the gradient sampler. I ran the stamp’s `section_contract` comparison between `509100e` and `4f5cd4e`. It returned `True`. `todo/01-interface/TODO-01-first-controls.md:389`, `ui/gradient.c:140`, `scripts/lib/todo_graph.py:928`, `docs/reviews/01-interface/D01-T01-s13.md:188`
3. **closed.** At diameters 16, 33 and 64, the same verifier that accepts the correct ring must reject both truncated sweeps and radius errors of three pixels in either direction. The supplied candidate gate passed the path test. `tests/fixtures/test_path.c:231`, `tests/fixtures/test_path.c:235`, `tests/fixtures/test_path.c:326`, `tests/fixtures/test_path.c:328`, `docs/reviews/01-interface/D01-T01-s13.md:189`
4. **closed.** The overshoot probe and the writer’s correction agree on a start of −10°, a sweep of 110° and an endpoint of 100°. `tests/fixtures/test_path.c:229`, `tests/fixtures/test_path.c:239`, `docs/reviews/01-interface/D01-T01-s13.md:215`

LENS adversarial: clean  
LENS integration: clean  
LENS plan-delivery: clean  
LENS record: clean  
HIGHEST: none  
RECONCILIATION: complete
