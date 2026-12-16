# Astra-OS Symbols, Phase A, version 2 (2026-12-09)

This replaces the Phase A set the operator rejected on 2026-12-09: parts overlapped, curves were segmented, shapes were distorted by point snapping, and some glyphs were off-centre. Every glyph was redrawn one at a time for each grid. Each glyph was reviewed on its own card by GPT-6.2 Astra (read-only `codex exec` with the rendered card attached), and each failure was fixed and reviewed again.

## What is here

- `regular/`, `filled/`, `accent/`: 203 glyphs, 818 SVGs.
  - `Name.svg` is the 16 px drawing and `Name.20.svg` is the 20 px drawing. Each is drawn for its own grid, not scaled.
  - Accent paths carry `data-layer="accent"` (COLR palette entry 1).
  - A style is present only where the glyph has it: Accent only where one part names the action, Filled only where there is a selected state.
- `manifest.json`: each glyph's Segoe name, codepoint, meaning and styles. `legacy-aliases.json`: the 13 old Segoe UI Symbol codepoints the WinUI templates still use.
- `final-regular.png`, `final-filled.png`, `final-accent.png`: every glyph magnified, then at true 16 and 20 px on light and dark.
- `source/`: the generator.
  - `core.py`: exact geometry (true arcs, exact corner fillets, pixel-grid helpers).
  - `glyphs2.py`: one definition per glyph and grid.
  - `checks.py`: the gates. `card.py`: review cards. `review.sh`: the Astra review.
  - `run.py check|review <names|all>`, `export.py`, `sheets.py`.
  - Needs `resvg-py` and `pillow`.
- `review/`: every review round's verdicts (`round*.txt`), the latest verdict per glyph (`astra-verdicts.json`) and the gate run over the final set (`gates.txt`: 203 of 203 pass).

## The gates every glyph passes, at 16 and 20 px

- Curves are true arcs or Beziers, never runs of short segments.
- Horizontal and vertical stroke edges fall on whole pixels.
- 45-degree strokes run through pixel centres, so they are crisp.
- Circle extremes fall on whole pixels.
- Parts never touch unless they are joined by design. Where one part sits in front of another, the back part is cut back by a gap.
- The ink is centred, or sits 1 px above-left of centre for glyphs built on a single centre stroke or apex. It fills the 1..15 (1..19) live area unless the glyph is deliberately small.
- Filled knockouts stop inside the outline and never break the silhouette.

## Review record

- Astra passed 195 of 203 glyphs on their final drawings.
- The last 8 reached the review cap set in the project's review rules: Edit, Feedback, Highlight, Repair, SaveAs, SkipForward30, UpdateRestore and ZipFolder. After the cap, astra-os/main made the final call on each:
  - **Edit, Feedback, SaveAs, SkipForward30, ZipFolder:** Astra's last concrete defects were fixed (shorter nib, lower smile, a 2 px recess in Filled, a tighter bowl on the 3, the zip pull moved left). These final edits were not re-reviewed.
  - **Highlight:** kept as drawn. Astra read a pointed nib as a pencil and a flat one as an eraser. The chisel nib is the deliberate middle.
  - **Repair:** kept, about 0.6 units short of the box at the handle end. Reaching the guide would put the rounded handle end off the pixel grid or outside the box.
  - **UpdateRestore:** kept. Its arrowhead was rebalanced twice. The last change made it symmetric and kept it clear of the inner arrow.
- Rules recorded as fixed decisions, so they are not reported as defects:
  - Single-stroke and single-apex glyphs (plus, arrows, chevrons, brightness, refresh) sit 1 px above-left of true centre, because a 1 px line cannot sit on the centre of an even grid.
  - A round cap on a 1 px stroke renders as a square pixel end.
  - A 0.5-unit centreline corner is Brand's 1-unit outside radius.
  - Status glyphs are filled shapes with a 2 px knocked-out symbol.
  - The Bold glyphs use 2 px strokes.
  - The volume family is left-aligned by design.

## Still owed (SDK)

1. Convert strokes, masks and knockouts to filled outlines.
2. Build the Astra-OS Symbols font: Regular and Filled as outline glyphs, Accent as COLR v0.
3. Wire the manifest codepoints and legacy aliases into `tools/winui/templates.py` `ICON_GLYPHS`.
4. Phases B and C extend `source/glyphs2.py`. Run `source/run.py review` on every new glyph.
