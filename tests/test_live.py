"""The live WinUI reference tests: they bring a window to the front and send real mouse, keyboard and touch input, so they
run in the live job of build.yml (or, to reproduce one, python3 tools/winvm/live.py), and on a desktop only when its owner asks."""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from frames import compare_frames_with_layout_mask, dump_visual_case, extract_mask_rects, validate_script_log


def _test_binary(name, root=ROOT, env=None):
    """Locate a built SDK test binary across ASTRA_BUILD, build/windows, build/linux, and build/."""
    source_env = os.environ if env is None else env
    candidates = []
    explicit = source_env.get("ASTRA_BUILD")
    if explicit:
        candidates.append(Path(explicit) / "test" / name)
    host_dir = "windows" if os.name == "nt" else "linux"
    alt_dir = "linux" if host_dir == "windows" else "windows"
    candidates.extend([
        Path(root) / "build" / host_dir / "test" / name,
        Path(root) / "build" / alt_dir / "test" / name,
        Path(root) / "build" / "test" / name,
    ])
    for path in candidates:
        if path.exists():
            return path
    return candidates[0]


def _sfnt_ascent_px(font_path: Path, px_size: float) -> float:
    raw = font_path.read_bytes()
    num_tables = struct.unpack_from(">H", raw, 4)[0]
    tables = {}
    for ti in range(num_tables):
        tag, _, off, length = struct.unpack_from(">4sIII", raw, 12 + ti * 16)
        tables[tag] = (off, length)
    upem = struct.unpack_from(">H", raw, tables[b"head"][0] + 18)[0]
    asc = struct.unpack_from(">h", raw, tables[b"hhea"][0] + 4)[0]
    if b"OS/2" in tables and tables[b"OS/2"][1] >= 78:
        o_off = tables[b"OS/2"][0]
        fs_sel = struct.unpack_from(">H", raw, o_off + 62)[0]
        typo_asc = struct.unpack_from(">h", raw, o_off + 68)[0]
        win_asc = struct.unpack_from(">H", raw, o_off + 74)[0]
        asc = typo_asc if (fs_sel & 0x80) else win_asc
    return asc * px_size / upem


class LiveTestBinaryLookup(unittest.TestCase):
    def test_finds_windows_build_and_explicit_astra_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            win_bin = root / "build" / "windows" / "test" / "control-shots.exe"
            win_bin.parent.mkdir(parents=True)
            win_bin.write_bytes(b"MZ")
            self.assertEqual(_test_binary("control-shots.exe", root=root, env={}), win_bin)

            custom_build = root / "custom-out"
            custom_bin = custom_build / "test" / "control-shots.exe"
            custom_bin.parent.mkdir(parents=True)
            custom_bin.write_bytes(b"MZ")
            self.assertEqual(
                _test_binary("control-shots.exe", root=root, env={"ASTRA_BUILD": str(custom_build)}),
                custom_bin,
            )

    def test_normalize_case_spec_accepts_dump_text_lines(self):
        ref_dir = str(ROOT / "reference")
        added = ref_dir not in sys.path
        if added:
            sys.path.insert(0, ref_dir)
        try:
            import run as ref_run

            norm = ref_run.normalize_case_spec({
                "id": "tb-wrap-220-left",
                "control": "TextBlock",
                "dump_text_lines": True,
            })
            self.assertTrue(norm["dump_text_lines"])
        finally:
            if added and ref_dir in sys.path:
                sys.path.remove(ref_dir)


@unittest.skipUnless(
    os.environ.get("ASTRA_DISPLAY") in ("vm", "desktop"),
    "live tests take the mouse and keyboard: the live job of build.yml runs them, or python3 tools/winvm/live.py in the test machine",
)
class LiveReference(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run
        cls._ref_tmp = tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-ref-shared-")
        cls._ref_exe = ref_run.build_reference(cls._ref_tmp.name)

    @classmethod
    def tearDownClass(cls):
        tmp = getattr(cls, "_ref_tmp", None)
        if tmp is not None:
            tmp.cleanup()
        super().tearDownClass()

    def test_the_program_opens_no_window_unasked(self):
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run
        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-ref-") as folder:
            exe = self._ref_exe
            env = {k: v for k, v in os.environ.items() if k != "ASTRA_DISPLAY"}
            out = Path(folder) / "unasked"
            done = subprocess.run([str(exe), ref_run.to_win_path(out)], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(done.returncode, 77)
            self.assertFalse(out.exists())

    def test_live_non_button_storyboard_errors_and_script_repeatability(self):
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-ref-") as build_tmp:
            exe = self._ref_exe

            # 1. Nonexistent visual state stops the run naming the state.
            with tempfile.TemporaryDirectory() as tmp:
                bad_state = Path(tmp) / "bad_state.json"
                bad_state.write_text(json.dumps({"cases": [{
                    "id": "bad-state-case",
                    "control": "Button",
                    "theme": "Dark",
                    "scale": 1.0,
                    "state": "NoSuchVisualState",
                    "frame": {"width": 160, "height": 64},
                    "properties": {"Width": 120, "Height": 32},
                }]}), encoding="utf-8")
                with self.assertRaises(subprocess.CalledProcessError) as ctx:
                    ref_run.run_reference(exe, Path(tmp) / "out_bad", cases_path=bad_state, work_dir=build_tmp)
                self.assertIn("NoSuchVisualState", ctx.exception.stderr)

                # 2. Unknown control type and unknown property fail naming case ID and field.
                bad_ctrl = Path(tmp) / "bad_ctrl.json"
                bad_ctrl.write_text(json.dumps({"cases": [{
                    "id": "bad-type-case",
                    "control": "BogusWidget",
                    "theme": "Dark",
                    "scale": 1.0,
                    "frame": {"width": 160, "height": 64},
                }]}), encoding="utf-8")
                with self.assertRaises(subprocess.CalledProcessError) as ctx2:
                    ref_run.run_reference(exe, Path(tmp) / "out_bad2", cases_path=bad_ctrl, work_dir=build_tmp)
                self.assertIn("bad-type-case.control", ctx2.exception.stderr)

                # 2b. Invalid scale (0) and path-traversal case ID must fail explicitly.
                bad_scale = Path(tmp) / "bad_scale.json"
                bad_scale.write_text(json.dumps({"cases": [{
                    "id": "zero-scale-case",
                    "control": "Button",
                    "theme": "Dark",
                    "scale": 0,
                    "frame": {"width": 160, "height": 64},
                }]}), encoding="utf-8")
                with self.assertRaises(subprocess.CalledProcessError) as ctx3:
                    ref_run.run_reference(exe, Path(tmp) / "out_bad3", cases_path=bad_scale, work_dir=build_tmp)
                self.assertIn("zero-scale-case.scale", ctx3.exception.stderr)

                bad_id = Path(tmp) / "bad_id.json"
                bad_id.write_text(json.dumps({"cases": [{
                    "id": "../escape",
                    "control": "Button",
                    "theme": "Dark",
                    "scale": 1.0,
                    "frame": {"width": 160, "height": 64},
                }]}), encoding="utf-8")
                with self.assertRaises(subprocess.CalledProcessError) as ctx4:
                    ref_run.run_reference(exe, Path(tmp) / "out_bad4", cases_path=bad_id, work_dir=build_tmp)
                self.assertIn("invalid case id", ctx4.exception.stderr)

                # Case-colliding keys ("Control" + "control") and unknown fields must be rejected by both Python and C#.
                no_missing = Path(tmp) / "no_missing.json"
                no_missing.write_text('{"missing_controls": []}', encoding="utf-8")
                bad_collide = Path(tmp) / "bad_collide.json"
                bad_collide.write_text('{"cases":[{"id":"collide","Control":"Border","control":"TextBlock","theme":"Dark","scale":1.0,"frame":{"width":160,"height":64}}]}', encoding="utf-8")
                with self.assertRaises(ValueError):
                    ref_run.run_reference(exe, Path(tmp) / "out_bad5_py", cases_path=bad_collide, work_dir=build_tmp)
                with self.assertRaises(subprocess.CalledProcessError) as ctx5:
                    ref_run.run_reference(exe, Path(tmp) / "out_bad5", cases_path=bad_collide, work_dir=build_tmp, pkg_manifest_path=no_missing)
                self.assertIn("case-colliding", ctx5.exception.stderr)

                bad_unknown = Path(tmp) / "bad_unknown.json"
                bad_unknown.write_text(json.dumps({"cases": [{
                    "id": "unknown-field-case",
                    "control": "Button",
                    "theme": "Dark",
                    "scale": 1.0,
                    "frame": {"width": 160, "height": 64},
                    "BogusField": 123,
                }]}), encoding="utf-8")
                with self.assertRaises(ValueError):
                    ref_run.run_reference(exe, Path(tmp) / "out_bad6_py", cases_path=bad_unknown, work_dir=build_tmp)
                with self.assertRaises(subprocess.CalledProcessError) as ctx6:
                    ref_run.run_reference(exe, Path(tmp) / "out_bad6", cases_path=bad_unknown, work_dir=build_tmp, pkg_manifest_path=no_missing)
                self.assertIn("BogusField", ctx6.exception.stderr)

                # 3. Non-button controls: ToggleSwitch (ts-off vs animated ts-on vs independently settled ts-on-settled),
                #    ComboBox with SelectedIndex=1 via reflection (zero C# edits), ListView with items + RTL,
                #    transient Button with real TextBlock at 150% for real text-mask discovery, and scripted Button run twice.
                combo = Path(tmp) / "combo.json"
                combo.write_text(json.dumps({"cases": [
                    {
                        "id": "ts-off",
                        "control": "ToggleSwitch",
                        "theme": "Dark",
                        "scale": 1.0,
                        "state": "Off",
                        "frame": {"width": 160, "height": 64},
                        "properties": {"IsOn": False, "IsTabStop": False, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    },
                    {
                        "id": "ts-on",
                        "control": "ToggleSwitch",
                        "theme": "Dark",
                        "scale": 1.0,
                        "state": "On",
                        "use_transitions": True,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"IsOn": False, "IsTabStop": False, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    },
                    {
                        "id": "ts-on-settled",
                        "control": "ToggleSwitch",
                        "theme": "Dark",
                        "scale": 1.0,
                        "state": "On",
                        "use_transitions": False,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"IsOn": False, "IsTabStop": False, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    },
                    {
                        "id": "combo-dyn",
                        "control": "ComboBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "Properties": {"Width": 120, "SelectedIndex": 1, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "items": ["First", "Second"],
                    },
                    {
                        "id": "lv-rtl",
                        "control": "ListView",
                        "theme": "Dark",
                        "scale": 1.0,
                        "flow_direction": "RightToLeft",
                        "frame": {"width": 160, "height": 96},
                        "properties": {"Width": 140, "Height": 80, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "items": ["Alpha", "Beta"],
                    },
                    {
                        "id": "btn-text-transient-s150",
                        "control": "Button",
                        "theme": "Dark",
                        "scale": 1.5,
                        "state": "Normal",
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Width": 120, "Height": 32, "Padding": 0, "IsTabStop": False, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "children": [
                            {"id": "lbl", "control": "TextBlock", "properties": {"Name": "RealLabel", "Text": "Sample", "Width": 48, "Height": 18}}
                        ],
                    },
                    {
                        "id": "btn-script-live",
                        "control": "Button",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Name": "ScriptedButton", "Width": 120, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [
                            {"action": "pointer_click"},
                            {"action": "focus"},
                            {"action": "key_press", "key": "Space"},
                            {"action": "touch_tap"},
                        ],
                    },
                    {
                        "id": "panel-root-auto",
                        "control": "StackPanel",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Width": 140, "Height": 40, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "children": [
                            {"id": "child-btn", "control": "Button", "properties": {"Name": "InnerBtn", "Content": "Go", "Width": 100, "Height": 32}}
                        ],
                    },
                    {
                        "id": "btn-cancel-click",
                        "control": "Button",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Name": "CancelBtn", "Width": 120, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [
                            {"action": "pointer_down"},
                            {"action": "pointer_move", "x": -10, "y": -10},
                            {"action": "pointer_up", "x": -10, "y": -10},
                        ],
                    },
                    {
                        "id": "panel-tab-traversal",
                        "control": "StackPanel",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 200, "height": 80},
                        "properties": {"Width": 180, "Height": 70, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "children": [
                            {"id": "tb-first", "control": "Button", "properties": {"Name": "FirstBtn", "Width": 80, "Height": 28, "IsTabStop": True}},
                            {"id": "tb-second", "control": "Button", "properties": {"Name": "SecondBtn", "Width": 80, "Height": 28, "IsTabStop": True}},
                        ],
                        "script": [
                            {"action": "pointer_click", "x": 40, "y": 14},
                            {"action": "key_press", "key": "Tab", "use_focused": True},
                        ],
                    },
                    {
                        "id": "textbox-select-undo",
                        "control": "TextBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 180, "height": 64},
                        "properties": {"Name": "EditBox", "Text": "Hello", "Width": 140, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [
                            {"action": "focus"},
                            {"action": "key_press", "key": "A", "modifiers": ["Control"]},
                            {"action": "key_press", "key": "Back"},
                            {"action": "key_press", "key": "Z", "modifiers": ["Control"]},
                        ],
                    },
                    {
                        "id": "ts-drag-live",
                        "control": "ToggleSwitch",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Name": "DragSwitch", "IsOn": False, "OnContent": "", "OffContent": "", "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [
                            {"action": "pointer_down", "x": 12, "y": 16},
                            {"action": "pointer_move", "x": 38, "y": 16},
                            {"action": "pointer_up", "x": 38, "y": 16},
                        ],
                    },
                    {
                        "id": "child-state-normal",
                        "control": "StackPanel",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Width": 140, "Height": 40, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "children": [
                            {"id": "cs-btn-n", "control": "Button", "state": "Normal", "properties": {"Width": 100, "Height": 32}}
                        ],
                    },
                    {
                        "id": "child-state-pressed",
                        "control": "StackPanel",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Width": 140, "Height": 40, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "children": [
                            {"id": "cs-btn-p", "control": "Button", "state": "Pressed", "properties": {"Width": 100, "Height": 32}}
                        ],
                    },
                    {
                        "id": "tb-overlap-shift",
                        "control": "TextBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 180, "height": 64},
                        "properties": {"Name": "ShiftBox", "Text": "", "FontFamily": "Inter", "Width": 140, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [
                            {"action": "focus"},
                            {"action": "key_down", "key": "Shift"},
                            {"action": "key_press", "key": "A", "modifiers": ["Shift"]},
                            {"action": "key_press", "key": "B"},
                            {"action": "key_up", "key": "Shift"},
                            {"action": "key_press", "key": "C"},
                        ],
                    },
                    {
                        "id": "btn-touch-nofocus",
                        "control": "Button",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Name": "NoFocusBtn", "Width": 120, "Height": 32, "IsTabStop": True, "AllowFocusOnInteraction": False, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [{"action": "touch_tap"}],
                    },
                    {
                        "id": "tb-trim-overflow-live",
                        "control": "TextBlock",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 48},
                        "properties": {"Name": "TrimOverflow", "Text": "A" * 80, "Width": 40, "TextTrimming": "CharacterEllipsis", "FontFamily": "Inter"},
                    },
                    {
                        "id": "tb-trim-fit-live",
                        "control": "TextBlock",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 420, "height": 48},
                        "properties": {"Name": "TrimFit", "Text": "A", "Width": 400, "TextTrimming": "CharacterEllipsis", "FontFamily": "Inter"},
                    },
                    {
                        "id": "reb-plain-live",
                        "control": "RichEditBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 180, "height": 64},
                        "properties": {"Name": "PlainRich", "FontFamily": "Inter", "Width": 140, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [{"action": "focus"}, {"action": "key_press", "key": "A"}],
                    },
                    {
                        "id": "grid-rows-live",
                        "control": "Grid",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 100},
                        "properties": {"Name": "RowGrid", "Width": 120, "Height": 80, "RowDefinitions": ["40", "40"]},
                        "children": [
                            {"id": "gr-r0", "control": "Border", "properties": {"Name": "Row0", "Grid.Row": 0, "Width": 80, "Height": 20}},
                            {"id": "gr-r1", "control": "Border", "properties": {"Name": "Row1", "Grid.Row": 1, "Width": 80, "Height": 20}},
                        ],
                    },
                    {
                        "id": "canvas-left-live",
                        "control": "Canvas",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 80},
                        "properties": {"Name": "PosCanvas", "Width": 160, "Height": 80},
                        "children": [
                            {"id": "cv-a", "control": "Border", "properties": {"Name": "Left10", "Canvas.Left": 10, "Canvas.Top": 12, "Width": 20, "Height": 20}},
                            {"id": "cv-b", "control": "Border", "properties": {"Name": "Left50", "Canvas.Left": 50, "Canvas.Top": 12, "Width": 20, "Height": 20}},
                        ],
                    },
                    {
                        "id": "vswg-span-live",
                        "control": "VariableSizedWrapGrid",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 200, "height": 80},
                        "properties": {"Name": "SpanGrid", "Width": 200, "Height": 80, "ItemWidth": 40, "ItemHeight": 30, "Orientation": "Horizontal"},
                        "children": [
                            {"id": "vs-1", "control": "Border", "properties": {"Name": "Span1", "VariableSizedWrapGrid.ColumnSpan": 1}},
                            {"id": "vs-2", "control": "Border", "properties": {"Name": "Span2", "VariableSizedWrapGrid.ColumnSpan": 2}},
                        ],
                    },
                    {
                        "id": "tb-copy-paste-live",
                        "control": "TextBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 180, "height": 64},
                        "properties": {"Name": "CopyBox", "Text": "", "FontFamily": "Inter", "Width": 140, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [
                            {"action": "focus"},
                            {"action": "key_press", "key": "A"},
                            {"action": "key_press", "key": "A", "modifiers": ["Control"]},
                            {"action": "key_press", "key": "C", "modifiers": ["Control"]},
                            {"action": "key_press", "key": "Right"},
                            {"action": "key_press", "key": "V", "modifiers": ["Control"]},
                        ],
                    },
                    {
                        "id": "tb-copy-paste-undo-live",
                        "control": "TextBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 180, "height": 64},
                        "properties": {"Name": "UndoBox", "Text": "", "FontFamily": "Inter", "Width": 140, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [
                            {"action": "focus"},
                            {"action": "key_press", "key": "A"},
                            {"action": "key_press", "key": "A", "modifiers": ["Control"]},
                            {"action": "key_press", "key": "C", "modifiers": ["Control"]},
                            {"action": "key_press", "key": "Right"},
                            {"action": "key_press", "key": "V", "modifiers": ["Control"]},
                            {"action": "key_press", "key": "Z", "modifiers": ["Control"]},
                        ],
                    },
                    {
                        "id": "reb-allcaps-live",
                        "control": "RichEditBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 180, "height": 64},
                        "properties": {"Name": "CapsRich", "FontFamily": "Inter", "Width": 140, "Height": 32},
                        "rich_text_rtf": r"{\rtf1\ansi{\fonttbl{\f0 Inter;}}\f0\caps a}",
                    },
                    {
                        "id": "reb-used-leader-live",
                        "control": "RichEditBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 220, "height": 64},
                        "properties": {"Name": "UsedLeaderRich", "FontFamily": "Inter", "Width": 180, "Height": 32},
                        "rich_text_rtf": r"{\rtf1\ansi{\fonttbl{\f0 Inter;}}\pard\tldot\tx1440\f0 A\tab B\par}",
                    },
                    {
                        "id": "reb-unused-leader-live",
                        "control": "RichEditBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 220, "height": 64},
                        "properties": {"Name": "UnusedLeaderRich", "FontFamily": "Inter", "Width": 180, "Height": 32},
                        "rich_text_rtf": r"{\rtf1\ansi{\fonttbl{\f0 Inter;}}\pard\tldot\tx1440\f0 Heading\par}",
                    },
                    {
                        "id": "btn-trans-only-live",
                        "control": "Button",
                        "theme": "Dark",
                        "scale": 1.0,
                        "state": "Pressed",
                        "use_transitions": True,
                        "storyboard_timeout_ms": 2000,
                        "frame": {"width": 120, "height": 60},
                        "properties": {"Width": 80, "Height": 40, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "template_xaml": (
                            "<ControlTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' "
                            "xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml' TargetType='Button'>"
                            "<Border x:Name='RootBorder' Background='#FFFF0000'>"
                            "<VisualStateManager.VisualStateGroups>"
                            "<VisualStateGroup x:Name='CommonStates'>"
                            "<VisualStateGroup.Transitions>"
                            "<VisualTransition To='Pressed'>"
                            "<Storyboard>"
                            "<ObjectAnimationUsingKeyFrames Storyboard.TargetName='RootBorder' Storyboard.TargetProperty='Background'>"
                            "<DiscreteObjectKeyFrame KeyTime='0:0:0.35' Value='#FF0000FF'/>"
                            "</ObjectAnimationUsingKeyFrames>"
                            "</Storyboard>"
                            "</VisualTransition>"
                            "</VisualStateGroup.Transitions>"
                            "<VisualState x:Name='Normal'/>"
                            "<VisualState x:Name='Pressed'>"
                            "<VisualState.Setters>"
                            "<Setter Target='RootBorder.Background' Value='#FF0000FF'/>"
                            "</VisualState.Setters>"
                            "</VisualState>"
                            "</VisualStateGroup>"
                            "</VisualStateManager.VisualStateGroups>"
                            "</Border></ControlTemplate>"
                        ),
                    },
                    {
                        "id": "prop-togglebtn",
                        "control": "ToggleButton",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"IsChecked": True, "Width": 100, "Height": 32, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    },
                    {
                        "id": "prop-progressbar",
                        "control": "ProgressBar",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Value": 50, "Width": 120, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    },
                    {
                        "id": "child-theme-light",
                        "control": "StackPanel",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Width": 140, "Height": 40, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "children": [
                            {"id": "cs-btn-light", "control": "Button", "theme": "Light", "state": "Normal", "properties": {"Width": 100, "Height": 32}}
                        ],
                    },
                    {
                        "id": "prop-combobox-hdr",
                        "control": "ComboBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 180, "height": 80},
                        "properties": {"PlaceholderText": "Pick", "Header": "Choice", "Width": 140, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    },
                    {
                        "id": "prop-slider-vert",
                        "control": "Slider",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 64, "height": 160},
                        "properties": {"Orientation": "Vertical", "Value": 40, "Height": 120, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    },
                ]}), encoding="utf-8")

                script_only = Path(tmp) / "script_only.json"
                script_only.write_text(json.dumps({"cases": [{
                    "id": "btn-script-live",
                    "control": "Button",
                    "theme": "Dark",
                    "scale": 1.0,
                    "frame": {"width": 160, "height": 64},
                    "properties": {"Name": "ScriptedButton", "Width": 120, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    "script": [
                        {"action": "pointer_click"},
                        {"action": "focus"},
                        {"action": "key_press", "key": "Space"},
                        {"action": "touch_tap"},
                    ],
                }]}), encoding="utf-8")

                out1 = ref_run.run_reference(exe, Path(tmp) / "out1", cases_path=combo, work_dir=build_tmp)
                out2 = ref_run.run_reference(exe, Path(tmp) / "out2", cases_path=script_only, work_dir=build_tmp)

                m1 = json.loads((out1 / "cases.json").read_text(encoding="utf-8"))
                m2 = json.loads((out2 / "cases.json").read_text(encoding="utf-8"))
                by1 = {c["id"]: c for c in m1["cases"]}
                by2 = {c["id"]: c for c in m2["cases"]}

                # Animated ToggleSwitch On transition must await storyboard, differ from Off, and reach settled On terminal frame.
                self.assertTrue(by1["ts-on"].get("storyboard_awaited"))
                off_px = (out1 / "ts-off.bgra").read_bytes()
                on_px = (out1 / "ts-on.bgra").read_bytes()
                settled_px = (out1 / "ts-on-settled.bgra").read_bytes()
                self.assertNotEqual(off_px, on_px)
                self.assertLessEqual(max(abs(a - b) for a, b in zip(on_px, settled_px)), 2)

                # ComboBox SelectedIndex=1 works via reflection without C# edits and reports selected_item="Second".
                self.assertEqual(by1["combo-dyn"]["automation"]["ControlType"], "ComboBox")
                self.assertEqual(by1["combo-dyn"].get("selected_index"), 1)
                self.assertEqual(by1["combo-dyn"].get("selected_item"), "Second")

                self.assertEqual(by1["lv-rtl"]["flow_direction"], "RightToLeft")
                self.assertEqual(by1["lv-rtl"]["automation"]["ControlType"], "List")

                # Panel-root without an automation peer must still expose descendant Button peer matching its layout child rect.
                panel_auto = by1["panel-root-auto"]["automation"]
                self.assertEqual(panel_auto["ControlType"], "StackPanel")
                self.assertGreaterEqual(len(panel_auto["Children"]), 1)
                inner_btn = panel_auto["Children"][0]
                self.assertEqual(inner_btn["ControlType"], "Button")
                self.assertEqual(inner_btn["Name"], "Go")
                self.assertIn("Invoke", inner_btn["Patterns"])
                def _find_layout_name(node, want):
                    if node.get("Name") == want:
                        return node
                    for ch in node.get("Children", []):
                        f = _find_layout_name(ch, want)
                        if f is not None:
                            return f
                    return None
                inner_layout = _find_layout_name(by1["panel-root-auto"]["layout"], "InnerBtn")
                self.assertIsNotNone(inner_layout)
                self.assertGreaterEqual(inner_btn["Rect"]["Width"], 99.0)
                self.assertGreaterEqual(inner_btn["Rect"]["Height"], 31.0)
                self.assertGreaterEqual(inner_btn["Rect"]["X"], 0.0)
                self.assertLessEqual(inner_btn["Rect"]["X"] + inner_btn["Rect"]["Width"], 160.5)
                self.assertGreaterEqual(inner_btn["Rect"]["Y"], 0.0)
                self.assertLessEqual(inner_btn["Rect"]["Y"] + inner_btn["Rect"]["Height"], 64.5)
                for axis in ("X", "Y", "Width", "Height"):
                    self.assertAlmostEqual(inner_btn["Rect"][axis], inner_layout["Rect"][axis], delta=1.0)

                # Cancelled click must have received PointerPressed and produced 0 clicks.
                cancel_events = by1["btn-cancel-click"]["script_log"]["Events"]
                self.assertTrue(any(ev["Event"] == "PointerPressed" for ev in cancel_events))
                self.assertEqual(by1["btn-cancel-click"]["script_log"]["FinalState"]["clicks"], 0)

                # Switch drag must toggle IsOn from False to True and emit Toggled.
                drag_log = by1["ts-drag-live"]["script_log"]
                self.assertTrue(any(ev["Event"] == "Toggled" for ev in drag_log["Events"]))
                self.assertTrue(drag_log["FinalState"]["is_on"])

                # Tab traversal with use_focused must move focus from FirstBtn to SecondBtn.
                self.assertIn("SecondBtn", by1["panel-tab-traversal"]["script_log"]["FinalState"]["focused"])

                # TextBox Ctrl+A -> Backspace -> Ctrl+Z must prove selection (Sel=0:5), deletion (Text=;Sel=0:0), and undo restoration ("Hello").
                tb_events = by1["textbox-select-undo"]["script_log"]["Events"]
                self.assertTrue(any("Sel=0:5" in ev.get("State", "") for ev in tb_events), msg=tb_events)
                self.assertTrue(any("Text=;Sel=0:0" in ev.get("State", "") for ev in tb_events), msg=tb_events)
                self.assertEqual(by1["textbox-select-undo"]["script_log"]["FinalState"]["text"], "Hello")

                # Cross-step desktop shortcut refusal in both orders (Control->Escape and Escape->Control).
                for order_id, steps, exp_rel in (
                    ("seq-ctrl-esc", [{"action": "key_down", "key": "Control"}, {"action": "key_press", "key": "Escape"}], "key_up:Control"),
                    ("seq-esc-ctrl", [{"action": "key_down", "key": "Escape"}, {"action": "key_press", "key": "Control"}], "key_up:Escape"),
                ):
                    seq_shortcut = Path(tmp) / f"{order_id}.json"
                    seq_shortcut.write_text(json.dumps({"cases": [{
                        "id": order_id,
                        "control": "Button",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Width": 120, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": steps,
                    }]}), encoding="utf-8")
                    with self.assertRaises(subprocess.CalledProcessError) as cm_seq:
                        ref_run.run_reference(exe, Path(tmp) / f"out_{order_id}", cases_path=seq_shortcut, work_dir=build_tmp)
                    self.assertIn("Control+Escape is disallowed", cm_seq.exception.stderr)
                    self.assertIn(f"cleanup_releases=[{exp_rel}]", cm_seq.exception.stderr)
                    self.assertNotIn("cleanup_errors=", cm_seq.exception.stderr)

                # Numeric ("65563") and comma-combined ("A, A") VirtualKey values must be refused before SendInput.
                for bad_id, bad_key in (("num-vk-bypass", "65563"), ("comma-vk-bypass", "A, A")):
                    num_vk = Path(tmp) / f"{bad_id}.json"
                    num_vk.write_text(json.dumps({"cases": [{
                        "id": bad_id,
                        "control": "Button",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Width": 120, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [{"action": "key_down", "key": "Control"}, {"action": "key_press", "key": bad_key}],
                    }]}), encoding="utf-8")
                    with self.assertRaises(subprocess.CalledProcessError) as cm_num:
                        ref_run.run_reference(exe, Path(tmp) / f"out_{bad_id}", cases_path=num_vk, work_dir=build_tmp)
                    self.assertIn("must be a single named VirtualKey", cm_num.exception.stderr)
                    self.assertIn("cleanup_releases=[key_up:Control]", cm_num.exception.stderr)
                    self.assertNotIn("cleanup_errors=", cm_num.exception.stderr)

                # Releasing Control while Escape is held (key_up) must NOT trip the Control+Escape press guard.
                esc_rel_ctrl = Path(tmp) / "esc_rel_ctrl.json"
                esc_rel_ctrl.write_text(json.dumps({"cases": [{
                    "id": "esc-rel-ctrl",
                    "control": "Button",
                    "theme": "Dark",
                    "scale": 1.0,
                    "frame": {"width": 160, "height": 64},
                    "properties": {"Width": 120, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    "script": [{"action": "key_down", "key": "Escape"}, {"action": "key_up", "key": "Control"}, {"action": "key_up", "key": "Escape"}],
                }]}), encoding="utf-8")
                ref_run.run_reference(exe, Path(tmp) / "out_esc_rel_ctrl", cases_path=esc_rel_ctrl, work_dir=build_tmp)

                # Negative storyboard timeout with use_transitions=False must fail naming the case and state.
                timeout_case = Path(tmp) / "sb_timeout.json"
                timeout_case.write_text(json.dumps({"cases": [{
                    "id": "ts-timeout-notrans",
                    "control": "ToggleSwitch",
                    "theme": "Dark",
                    "scale": 1.0,
                    "state": "On",
                    "use_transitions": False,
                    "storyboard_timeout_ms": 0,
                    "frame": {"width": 160, "height": 64},
                    "properties": {"IsOn": False, "OnContent": "", "OffContent": "", "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                }]}), encoding="utf-8")
                with self.assertRaises(subprocess.CalledProcessError) as cm_to:
                    ref_run.run_reference(exe, Path(tmp) / "out_sb_timeout", cases_path=timeout_case, work_dir=build_tmp)
                self.assertIn("ts-timeout-notrans", cm_to.exception.stderr)
                self.assertIn("use_transitions=False", cm_to.exception.stderr)

                # Forced failure after pointer_down / key_down / touch_down must run balanced input cleanup with no cleanup errors.
                for down_action, expected_rel in (
                    ({"action": "pointer_down"}, "mouse_left_up"),
                    ({"action": "key_down", "key": "Shift"}, "key_up:Shift"),
                    ({"action": "touch_down"}, "touch_up"),
                ):
                    abort_case = Path(tmp) / f"abort_{expected_rel.replace(':', '_')}.json"
                    abort_case.write_text(json.dumps({"cases": [{
                        "id": "abort-test",
                        "control": "Button",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 160, "height": 64},
                        "properties": {"Width": 120, "Height": 32, "IsTabStop": True, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                        "script": [down_action, {"action": "force_abort_unknown"}],
                    }]}), encoding="utf-8")
                    with self.assertRaises(subprocess.CalledProcessError) as cm_abort:
                        ref_run.run_reference(exe, Path(tmp) / f"out_{expected_rel.replace(':', '_')}", cases_path=abort_case, work_dir=build_tmp)
                    self.assertIn(f"cleanup_releases=[{expected_rel}]", cm_abort.exception.stderr)
                    self.assertNotIn("cleanup_errors=", cm_abort.exception.stderr)

                # Real transient TextBlock at 150% is discovered by Dump.cs and masked cleanly by compare_frames_with_layout_mask.
                txt_case = by1["btn-text-transient-s150"]
                self.assertIn("scale_mode", txt_case)
                self.assertEqual(txt_case["effective_rasterization_scale"], txt_case["host_rasterization_scale"])
                txt_rects = extract_mask_rects(txt_case["layout"])
                self.assertEqual(len(txt_rects), 1)
                self.assertEqual(txt_rects[0][0], "RealLabel")
                # The 48x18 slot is centred in 160x64, so it starts at (56, 23). A TextBlock reports its text, not its slot:
                # "Sample" at 14 in Segoe UI is 45.562 wide (the font's own advance widths) and one line is 18.621.
                ind_txt = [("RealLabel", 56.0, 23.0, 45.562, 18.621)]
                txt_px = (out1 / "btn-text-transient-s150.bgra").read_bytes()
                mut_txt = bytearray(txt_px)
                px = round((56.0 + 23.0) * 1.5)
                py = round((23.0 + 9.0) * 1.5)
                mut_txt[(py * 240 + px) * 4:(py * 240 + px) * 4 + 3] = bytes([255, 0, 255])
                compare_frames_with_layout_mask(
                    bytes(mut_txt), txt_px, 240, 96, 1.5, ind_txt, txt_rects, limit=0,
                    test_name="test_live_non_button_storyboard_errors_and_script_repeatability",
                    case_name="masked-text-s15",
                )
                with self.assertRaises(ValueError):
                    compare_frames_with_layout_mask(bytes(mut_txt), txt_px, 240, 96, 1.5, [("RealLabel", 58.0, 23.0, 46.0, 19.0)], txt_rects, limit=0)

                # Nested child visual state and child theme override must both take effect in rendered pixels.
                norm_child_px = (out1 / "child-state-normal.bgra").read_bytes()
                self.assertNotEqual(norm_child_px, (out1 / "child-state-pressed.bgra").read_bytes())
                self.assertNotEqual(norm_child_px, (out1 / "child-theme-light.bgra").read_bytes())

                # Overlapping Shift modifier: held Shift stays active across chorded A and plain B, then flips for C (Caps Lock independent).
                shift_text = by1["tb-overlap-shift"]["script_log"]["FinalState"]["text"]
                self.assertIn(shift_text, ("ABc", "abC"))
                self.assertEqual(shift_text[0].isupper(), shift_text[1].isupper())
                self.assertNotEqual(shift_text[1].isupper(), shift_text[2].isupper())
                # Live rendered_text captures post-script displayed characters and exact FontFamily, and feeds publish_store end to end.
                rt_entries = by1["tb-overlap-shift"].get("rendered_text", [])
                matched_rt = [rt for rt in rt_entries if rt.get("text") == shift_text]
                self.assertTrue(matched_rt, f"expected {shift_text!r} in live rendered_text={rt_entries!r}")
                self.assertEqual(matched_rt[0].get("font", "").strip().lower(), "inter")
                pub_live_fresh = Path(tmp) / "pub_live_fresh"
                pub_live_fresh.mkdir()
                shutil.copy2(out1 / by1["tb-overlap-shift"]["file"], pub_live_fresh / by1["tb-overlap-shift"]["file"])
                (pub_live_fresh / "cases.json").write_text(json.dumps({
                    "installed_fonts": ["inter"],
                    "installed_font_ranges": {"inter": [[0x30, 0x39]]},
                    "cases": [by1["tb-overlap-shift"]],
                }), encoding="utf-8")
                pub_live_store = Path(tmp) / "pub_live_store"
                with self.assertRaises(ValueError) as cm_live_pub:
                    ref_run.publish_store(
                        pub_live_fresh, pub_live_store,
                        {"tb-overlap-shift": {"id": "tb-overlap-shift", "control": "TextBox", "properties": {"FontFamily": "Inter"}}},
                    )
                self.assertIn("rendered_text", str(cm_live_pub.exception))
                self.assertIn("not covered by installed FontFamily", str(cm_live_pub.exception))
                # touch_tap on AllowFocusOnInteraction=False button succeeds without timing out.
                self.assertEqual(by1["btn-touch-nofocus"]["script_log"]["FinalState"]["clicks"], 1)
                # Live C# IsTextTrimmed collector appends U+2026 only when layout actually trims text.
                ov_rt = by1["tb-trim-overflow-live"].get("rendered_text", [])
                self.assertTrue(any("\u2026" in r.get("text", "") for r in ov_rt), f"expected ellipsis in {ov_rt!r}")
                fit_rt = by1["tb-trim-fit-live"].get("rendered_text", [])
                self.assertTrue(any(r.get("text") == "A" for r in fit_rt), f"expected 'A' in {fit_rt!r}")
                self.assertFalse(any("\u2026" in r.get("text", "") for r in fit_rt), f"unexpected ellipsis in {fit_rt!r}")
                with self.assertRaises(ValueError) as cm_ov_live:
                    ref_run.check_no_prohibited_assets(
                        {"id": "tb-trim-overflow-live", "control": "TextBlock", "properties": {
                            "Text": "A" * 80, "Width": 40, "TextTrimming": "CharacterEllipsis", "FontFamily": "Inter",
                        }},
                        require_installed=True, installed_fonts=["inter"],
                        installed_font_ranges={"inter": [[0x20, 0x7E]]},
                        captured_frame=by1["tb-trim-overflow-live"],
                    )
                self.assertIn("U+2026", str(cm_ov_live.exception))
                ref_run.check_no_prohibited_assets(
                    {"id": "tb-trim-fit-live", "control": "TextBlock", "properties": {
                        "Text": "A", "Width": 400, "TextTrimming": "CharacterEllipsis", "FontFamily": "Inter",
                    }},
                    require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x20, 0x7E]]},
                    captured_frame=by1["tb-trim-fit-live"],
                )
                # Live RichEditBox collector captures plain typed 'A'/'a' with Inter and feeds check_no_prohibited_assets.
                reb_rt = by1["reb-plain-live"].get("rendered_text", [])
                self.assertTrue(any(r.get("text") in ("A", "a") and r.get("font", "").strip().lower() == "inter" for r in reb_rt), f"unexpected reb_rt={reb_rt!r}")
                reb_spec = {"id": "reb-plain-live", "control": "RichEditBox", "properties": {"FontFamily": "Inter"}}
                ref_run.check_no_prohibited_assets(
                    reb_spec, require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x41, 0x41], [0x61, 0x61]]},
                    captured_frame=by1["reb-plain-live"],
                )
                with self.assertRaises(ValueError) as cm_reb_live:
                    ref_run.check_no_prohibited_assets(
                        reb_spec, require_installed=True, installed_fonts=["inter"],
                        installed_font_ranges={"inter": [[0x30, 0x39]]},
                        captured_frame=by1["reb-plain-live"],
                    )
                self.assertIn("not covered by installed FontFamily", str(cm_reb_live.exception))

                # Attached layout properties (Grid.Row, Canvas.Left, VariableSizedWrapGrid.ColumnSpan) move/resize child rects.
                def _find_layout_rect(node, name):
                    if node.get("Name") == name:
                        return node["Rect"]
                    for ch in node.get("Children", []):
                        got = _find_layout_rect(ch, name)
                        if got is not None:
                            return got
                    return None
                r0 = _find_layout_rect(by1["grid-rows-live"]["layout"], "Row0")
                r1 = _find_layout_rect(by1["grid-rows-live"]["layout"], "Row1")
                self.assertAlmostEqual(r1["Y"] - r0["Y"], 40.0, delta=1.0)
                c_a = _find_layout_rect(by1["canvas-left-live"]["layout"], "Left10")
                c_b = _find_layout_rect(by1["canvas-left-live"]["layout"], "Left50")
                self.assertAlmostEqual(c_b["X"] - c_a["X"], 40.0, delta=1.0)
                vs1 = _find_layout_rect(by1["vswg-span-live"]["layout"], "Span1")
                vs2 = _find_layout_rect(by1["vswg-span-live"]["layout"], "Span2")
                self.assertAlmostEqual(vs1["Width"], 40.0, delta=1.0)
                self.assertAlmostEqual(vs2["Width"], 80.0, delta=1.0)

                # Deterministic same-script copy/paste and undo verify text and selection state.
                cp_state = by1["tb-copy-paste-live"]["script_log"]["FinalState"]
                self.assertIn(cp_state["text"], ("AA", "aa"))
                self.assertEqual(cp_state["selection_start"], 2)
                self.assertEqual(cp_state["selection_length"], 0)
                undo_state = by1["tb-copy-paste-undo-live"]["script_log"]["FinalState"]
                self.assertIn(undo_state["text"], ("A", "a"))
                self.assertEqual(undo_state["selection_start"], 1)
                self.assertEqual(undo_state["selection_length"], 0)

                # Live RichEditBox formatting: AllCaps -> 'A', used dotted TabLeader -> refused, unused TabLeader -> accepted.
                caps_rt = by1["reb-allcaps-live"].get("rendered_text", [])
                self.assertTrue(any(r.get("text") == "A" for r in caps_rt), f"expected uppercase 'A' in {caps_rt!r}")
                with self.assertRaises(ValueError) as cm_caps:
                    ref_run.check_no_prohibited_assets(
                        {"id": "reb-allcaps-live", "control": "RichEditBox", "properties": {"FontFamily": "Inter"}},
                        require_installed=True, installed_fonts=["inter"],
                        installed_font_ranges={"inter": [[0x61, 0x61]]},
                        captured_frame=by1["reb-allcaps-live"],
                    )
                self.assertIn("U+0041", str(cm_caps.exception))
                ref_run.check_no_prohibited_assets(
                    {"id": "reb-allcaps-live", "control": "RichEditBox", "properties": {"FontFamily": "Inter"}},
                    require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x41, 0x41]]},
                    captured_frame=by1["reb-allcaps-live"],
                )
                used_rt = by1["reb-used-leader-live"].get("rendered_text", [])
                self.assertTrue(any(r.get("font") == "__unverified_rich_decoration__" for r in used_rt), f"expected TabLeader sentinel in {used_rt!r}")
                with self.assertRaises(ValueError):
                    ref_run.check_no_prohibited_assets(
                        {"id": "reb-used-leader-live", "control": "RichEditBox", "properties": {"FontFamily": "Inter"}},
                        require_installed=True, installed_fonts=["inter"],
                        installed_font_ranges={"inter": [[0x20, 0x7E]]},
                        captured_frame=by1["reb-used-leader-live"],
                    )
                unused_rt = by1["reb-unused-leader-live"].get("rendered_text", [])
                self.assertFalse(any(r.get("font") == "__unverified_rich_decoration__" for r in unused_rt), f"unexpected sentinel in {unused_rt!r}")
                ref_run.check_no_prohibited_assets(
                    {"id": "reb-unused-leader-live", "control": "RichEditBox", "properties": {"FontFamily": "Inter"}},
                    require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x20, 0x7E]]},
                    captured_frame=by1["reb-unused-leader-live"],
                )

                # Transition-only delayed storyboard settles to Blue (#FF0000FF -> BGRA 255,0,0) and fails on short timeout.
                self.assertTrue(by1["btn-trans-only-live"].get("storyboard_awaited"))
                tr_px = (out1 / "btn-trans-only-live.bgra").read_bytes()
                center_off = (30 * 120 + 60) * 4
                self.assertEqual(tuple(tr_px[center_off:center_off + 3]), (255, 0, 0))
                tr_to_case = Path(tmp) / "trans_timeout.json"
                tr_to_case.write_text(json.dumps({"cases": [{
                    **next(c for c in json.loads(combo.read_text(encoding="utf-8"))["cases"] if c["id"] == "btn-trans-only-live"),
                    "id": "btn-trans-timeout",
                    "storyboard_timeout_ms": 50,
                }]}), encoding="utf-8")
                with self.assertRaises(subprocess.CalledProcessError) as cm_trto:
                    ref_run.run_reference(exe, Path(tmp) / "out_trto", cases_path=tr_to_case, work_dir=build_tmp)
                self.assertIn("btn-trans-timeout", cm_trto.exception.stderr)
                self.assertIn("Pressed", cm_trto.exception.stderr)
                # GeneratedDuration combined storyboard budget check (equality + overrun) and live GeneratedDuration timeout.
                budget_done = subprocess.run([str(exe), "--check-storyboard-budget"], capture_output=True, text=True, timeout=60)
                self.assertEqual(budget_done.returncode, 0, budget_done.stderr)
                self.assertIn("storyboard-budget-ok", budget_done.stdout)
                gen_over_case = Path(tmp) / "gen_over.json"
                gen_over_case.write_text(json.dumps({"cases": [{
                    "id": "btn-gen-dur-over",
                    "control": "Button",
                    "theme": "Dark",
                    "scale": 1.0,
                    "state": "Pressed",
                    "use_transitions": True,
                    "storyboard_timeout_ms": 100,
                    "frame": {"width": 120, "height": 60},
                    "properties": {"Width": 80, "Height": 40, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    "template_xaml": (
                        "<ControlTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' "
                        "xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml' TargetType='Button'>"
                        "<Border x:Name='RootBorder' Background='#FFFF0000'>"
                        "<VisualStateManager.VisualStateGroups>"
                        "<VisualStateGroup x:Name='CommonStates'>"
                        "<VisualStateGroup.Transitions>"
                        "<VisualTransition To='Pressed' GeneratedDuration='0:0:0.12'/>"
                        "</VisualStateGroup.Transitions>"
                        "<VisualState x:Name='Normal'/>"
                        "<VisualState x:Name='Pressed'/>"
                        "</VisualStateGroup>"
                        "</VisualStateManager.VisualStateGroups>"
                        "</Border></ControlTemplate>"
                    ),
                }]}), encoding="utf-8")
                with self.assertRaises(subprocess.CalledProcessError) as cm_gen:
                    ref_run.run_reference(exe, Path(tmp) / "out_gen", cases_path=gen_over_case, work_dir=build_tmp)
                self.assertIn("btn-gen-dur-over", cm_gen.exception.stderr)
                self.assertIn("exceeds timeout 100ms", cm_gen.exception.stderr)

                # OpenType name-table discovery on the capture host populates real registered installed family names.
                host_fonts = set(m1.get("installed_fonts", []))
                self.assertTrue(any(f in host_fonts for f in ("segoe ui", "arial", "tahoma")))
                self.assertTrue(set(m1.get("installed_font_ranges", {}).keys()).issubset(host_fonts))

                # Generic property dispatch verifies actual configured values on ToggleButton, ProgressBar, Slider, and ComboBox.
                self.assertIs(by1["prop-togglebtn"].get("is_checked"), True)
                self.assertEqual(by1["prop-progressbar"].get("range_value"), 50.0)
                self.assertEqual(by1["prop-slider-vert"].get("orientation"), "Vertical")
                self.assertEqual(by1["prop-slider-vert"].get("range_value"), 40.0)
                self.assertEqual(by1["prop-combobox-hdr"].get("placeholder_text"), "Pick")
                self.assertEqual(by1["prop-combobox-hdr"].get("header"), "Choice")

                # focus on Button(IsTabStop=False) must fail without silently mutating IsTabStop to True.
                no_tab_case = Path(tmp) / "no_tab.json"
                no_tab_case.write_text(json.dumps({"cases": [{
                    "id": "btn-no-tabstop",
                    "control": "Button",
                    "theme": "Dark",
                    "scale": 1.0,
                    "frame": {"width": 160, "height": 64},
                    "properties": {"Width": 120, "Height": 32, "IsTabStop": False, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                    "script": [{"action": "focus"}],
                }]}), encoding="utf-8")
                with self.assertRaises(subprocess.CalledProcessError) as cm_nt:
                    ref_run.run_reference(exe, Path(tmp) / "out_no_tab", cases_path=no_tab_case, work_dir=build_tmp)
                self.assertIn("IsTabStop=False", cm_nt.exception.stderr)

                # Clipboard paste (Control+V) must be refused live by Script.cs (ambient clipboard is non-deterministic).
                paste_case = Path(tmp) / "paste_refused.json"
                paste_case.write_text(json.dumps({"cases": [{
                    "id": "reb-paste-refused",
                    "control": "RichEditBox",
                    "theme": "Dark",
                    "scale": 1.0,
                    "frame": {"width": 180, "height": 64},
                    "properties": {"FontFamily": "Inter", "Width": 140, "Height": 32, "IsTabStop": True},
                    "script": [{"action": "focus"}, {"action": "key_press", "key": "V", "modifiers": ["Control"]}],
                }]}), encoding="utf-8")
                with self.assertRaises(subprocess.CalledProcessError) as cm_lp:
                    ref_run.run_reference(exe, Path(tmp) / "out_paste", cases_path=paste_case, work_dir=build_tmp)
                self.assertIn("clipboard paste", cm_lp.exception.stderr)

                # Verify C# ReadFontCmapRanges + IntersectRanges on real synthetic SFNT format-4 .ttf and 2-face .ttc:
                # face 1 maps A..Z with 'M' (0x4D) explicitly mapped to glyph ID 0; face 2 maps A..F.
                import struct
                def _make_sfnt_fmt4(start_c, end_c, zero_c=None):
                    # Format 4 cmap with idRangeOffset pointing to glyphIdArray so zero_c maps to gid=0.
                    seg_count = 2
                    gids = [0 if c == zero_c else (c - start_c + 1) for c in range(start_c, end_c + 1)]
                    end_codes = struct.pack(">HH", end_c, 0xFFFF)
                    start_codes = struct.pack(">HH", start_c, 0xFFFF)
                    id_deltas = struct.pack(">hh", 0, 1)
                    # idRangeOffset for seg 0 = 4 (skips seg 0 + seg 1 idRangeOffset words into glyphIdArray)
                    id_range_offs = struct.pack(">HH", 4, 0)
                    glyph_arr = b"".join(struct.pack(">H", g) for g in gids)
                    sub_len = 14 + len(end_codes) + 2 + len(start_codes) + len(id_deltas) + len(id_range_offs) + len(glyph_arr)
                    sub = struct.pack(">HHHHHHH", 4, sub_len, 0, seg_count * 2, 2, 0, 2) + end_codes + b"\x00\x00" + start_codes + id_deltas + id_range_offs + glyph_arr
                    cmap = struct.pack(">HH", 0, 1) + struct.pack(">HHI", 3, 1, 12) + sub
                    return cmap
                def _wrap_ttf(cmap_bytes, base_off=0):
                    # 12-byte offset table + 16-byte table record + cmap
                    cmap_off = base_off + 28
                    hdr = struct.pack(">IHHHH", 0x00010000, 1, 16, 0, 0)
                    rec = b"cmap" + struct.pack(">III", 0, cmap_off, len(cmap_bytes))
                    return hdr + rec + cmap_bytes
                c1 = _make_sfnt_fmt4(0x41, 0x5A, zero_c=0x4D)
                c2 = _make_sfnt_fmt4(0x41, 0x46, zero_c=None)
                f1 = Path(build_tmp) / "face1.ttf"
                f2 = Path(build_tmp) / "face2.ttf"
                f1.write_bytes(_wrap_ttf(c1))
                f2.write_bytes(_wrap_ttf(c2))
                # Build a 2-face TTC containing face1 (offset 20) and face2.
                ttc_hdr_len = 12 + 8
                ttc_f1 = _wrap_ttf(c1, base_off=ttc_hdr_len)
                ttc_f2_off = ttc_hdr_len + len(ttc_f1)
                ttc_f2 = _wrap_ttf(c2, base_off=ttc_f2_off)
                ttc = Path(build_tmp) / "both.ttc"
                ttc.write_bytes(b"ttcf" + struct.pack(">IIII", 0x00010000, 2, ttc_hdr_len, ttc_f2_off) + ttc_f1 + ttc_f2)

                r_f1 = ref_run.run_cmd(str(exe), "--dump-cmap", ref_run.to_win_path(f1), capture_output=True, text=True)
                self.assertEqual(json.loads(r_f1.stdout), [[0x41, 0x4C], [0x4E, 0x5A]])
                r_both = ref_run.run_cmd(str(exe), "--dump-cmap", ref_run.to_win_path(f1), ref_run.to_win_path(f2), capture_output=True, text=True)
                self.assertEqual(json.loads(r_both.stdout), [[0x41, 0x46]])
                r_ttc = ref_run.run_cmd(str(exe), "--dump-cmap", ref_run.to_win_path(ttc), capture_output=True, text=True)
                self.assertEqual(json.loads(r_ttc.stdout), [[0x41, 0x46]])
                # Build synthetic .ttf with an OpenType name table ("Inter") + cmap (A..Z excluding 'M') and verify
                # --dump-font-info resolves family+ranges directly from the font binary and feeds publish_store.
                def _make_name_table(family):
                    enc = family.encode("utf-16-be")
                    rec = struct.pack(">HHHHHH", 3, 1, 0x0409, 16, len(enc), 0)
                    return struct.pack(">HHH", 0, 1, 6 + 12) + rec + enc
                nm = _make_name_table("Inter")
                nm_off = 12 + 32
                cm_off = nm_off + len(nm)
                hdr2 = struct.pack(">IHHHH", 0x00010000, 2, 32, 1, 0)
                rec_c = b"cmap" + struct.pack(">III", 0, cm_off, len(c1))
                rec_n = b"name" + struct.pack(">III", 0, nm_off, len(nm))
                f_named = Path(build_tmp) / "inter_named.ttf"
                f_named.write_bytes(hdr2 + rec_c + rec_n + nm + c1)
                r_info = ref_run.run_cmd(str(exe), "--dump-font-info", ref_run.to_win_path(f_named), capture_output=True, text=True)
                finfo = json.loads(r_info.stdout)
                self.assertEqual(finfo[0]["families"], ["inter"])
                self.assertEqual(finfo[0]["ranges"], [[0x41, 0x4C], [0x4E, 0x5A]])
                # Run the REAL normal RunCases host-manifest pipeline (no extra-font injection) using a dynamically
                # selected registered permitted open-source font discovered on this host (m1["installed_font_ranges"]),
                # selecting a verified covered ASCII character and verified uncovered Unicode codepoint from its
                # actual cmap ranges, then feed that real manifest directly into publish_store for both outcomes.
                host_ranges = m1.get("installed_font_ranges") or {}
                avail_fams = sorted(k for k, v in host_ranges.items() if isinstance(v, list) and v)
                if not avail_fams:
                    self.fail(
                        "No permitted open-source font (Inter, Barlow, JetBrains Mono, IBM Plex Sans/Mono, "
                        "DejaVu Sans/Mono, Liberation Sans/Mono, Noto Sans/Mono) is registered in Windows Fonts; "
                        "install one (e.g. Inter or Barlow) to run the live host-to-publication font checkpoint."
                    )
                chosen_fam = avail_fams[0]
                chosen_ranges = host_ranges[chosen_fam]
                covered_cp = next(
                    (cp for cp in range(0x41, 0x5B) if ref_run._codepoint_in_ranges(cp, chosen_ranges)),
                    chosen_ranges[0][0],
                )
                uncovered_cp = next(
                    cp for cp in (0x4E2D, 0x2603, 0x05D0, 0x0627, 0x3042, 0xE000)
                    if not ref_run._codepoint_in_ranges(cp, chosen_ranges)
                )
                font_ok_case = {
                    "id": "font-ok", "control": "TextBlock", "theme": "Dark", "scale": 1.0,
                    "frame": {"width": 120, "height": 40},
                    "properties": {"Text": chr(covered_cp), "FontFamily": chosen_fam},
                }
                font_miss_case = {
                    "id": "font-miss", "control": "TextBlock", "theme": "Dark", "scale": 1.0,
                    "frame": {"width": 120, "height": 40},
                    "properties": {"Text": chr(uncovered_cp), "FontFamily": chosen_fam},
                }
                for case_obj, should_pass in ((font_ok_case, True), (font_miss_case, False)):
                    cf_path = Path(build_tmp) / f"{case_obj['id']}.json"
                    cf_path.write_text(json.dumps({"cases": [case_obj]}), encoding="utf-8")
                    out_f = Path(build_tmp) / f"out_{case_obj['id']}"
                    ref_run.run_cmd(
                        str(exe), ref_run.to_win_path(out_f),
                        "--cases", ref_run.to_win_path(cf_path),
                        check=True,
                    )
                    m_live_f = json.loads((out_f / "cases.json").read_text(encoding="utf-8"))
                    self.assertIn(chosen_fam, m_live_f["installed_fonts"])
                    self.assertTrue(m_live_f["installed_font_ranges"].get(chosen_fam))
                    store_f = Path(tmp) / f"store_{case_obj['id']}"
                    if should_pass:
                        ref_run.publish_store(out_f, store_f, {case_obj["id"]: case_obj})
                        self.assertTrue((store_f / "cases.json").is_file())
                    else:
                        with self.assertRaises(ValueError) as cm_gid0:
                            ref_run.publish_store(out_f, store_f, {case_obj["id"]: case_obj})
                        self.assertIn(f"U+{uncovered_cp:04X}", str(cm_gid0.exception))

                # Class-level clipboard isolation regressions (zero host clipboard access):
                # 1. Structural invariant: reference C# sources contain no Win32/WinRT desktop clipboard APIs.
                for cs_rel in ("reference/Script.cs", "reference/App.xaml.cs", "reference/Dump.cs"):
                    cs_src = (ref_run.ROOT / cs_rel).read_text(encoding="utf-8")
                    for forbidden_api in (
                        "OpenClipboard", "EmptyClipboard", "GetClipboardData", "SetClipboardData",
                        "DataTransfer.Clipboard", "Clipboard.GetContent", "Clipboard.SetContent",
                    ):
                        self.assertNotIn(forbidden_api, cs_src, f"{cs_rel} must not touch the shared desktop clipboard ({forbidden_api})")

                # 2. Panel-root focused child TextBox copy/paste, Shift+Delete cut/paste, and multiline RichEditBox
                # with mixed RTF formatting (AllCaps on line1 + normal Line2 must survive copy and paste intact).
                iso_cases = [
                    {
                        "id": "panel-child-copy-paste-live",
                        "control": "StackPanel",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 200, "height": 80},
                        "children": [
                            {
                                "id": "child-tb",
                                "control": "TextBox",
                                "properties": {"Name": "ChildTb", "Text": "PanHi", "FontFamily": chosen_fam, "Width": 160, "Height": 40},
                            }
                        ],
                        "script": [
                            {"action": "pointer_click", "x": 80, "y": 20},
                            {"action": "key_press", "key": "A", "modifiers": ["Control"], "use_focused": True},
                            {"action": "key_press", "key": "C", "modifiers": ["Control"], "use_focused": True},
                            {"action": "key_press", "key": "Right", "use_focused": True},
                            {"action": "key_press", "key": "V", "modifiers": ["Control"], "use_focused": True},
                        ],
                    },
                    {
                        "id": "tb-shift-delete-cut-paste-live",
                        "control": "TextBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 180, "height": 64},
                        "properties": {"Text": "CutMe", "FontFamily": chosen_fam},
                        "script": [
                            {"action": "focus"},
                            {"action": "key_press", "key": "A", "modifiers": ["Control"]},
                            {"action": "key_press", "key": "Delete", "modifiers": ["Shift"]},
                            {"action": "key_press", "key": "V", "modifiers": ["Control"]},
                            {"action": "key_press", "key": "V", "modifiers": ["Control"]},
                        ],
                    },
                    {
                        "id": "reb-multiline-copy-paste-live",
                        "control": "RichEditBox",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 220, "height": 100},
                        "rich_text_rtf": r"{\rtf1\ansi {\caps line1}\par Line2\par}",
                        "properties": {"FontFamily": chosen_fam, "AcceptsReturn": True},
                        "script": [
                            {"action": "focus"},
                            {"action": "key_press", "key": "A", "modifiers": ["Control"]},
                            {"action": "key_press", "key": "C", "modifiers": ["Control"]},
                            {"action": "key_press", "key": "Right"},
                            {"action": "key_press", "key": "V", "modifiers": ["Control"]},
                        ],
                    },
                ]
                iso_cf = Path(build_tmp) / "iso_clip_cases.json"
                iso_cf.write_text(json.dumps({"cases": iso_cases}), encoding="utf-8")
                out_iso = ref_run.run_reference(exe, Path(tmp) / "out_iso_clip", cases_path=iso_cf, work_dir=build_tmp)
                m_iso = json.loads((out_iso / "cases.json").read_text(encoding="utf-8"))
                by_iso = {c["id"]: c for c in m_iso["cases"]}
                self.assertIn("Text=PanHiPanHi", by_iso["panel-child-copy-paste-live"]["script_log"]["FinalState"].get("focused_state", ""))
                self.assertEqual(by_iso["tb-shift-delete-cut-paste-live"]["script_log"]["FinalState"].get("text"), "CutMeCutMe")
                reb_texts = [rt["text"] for rt in by_iso["reb-multiline-copy-paste-live"]["rendered_text"]]
                self.assertGreaterEqual(reb_texts.count("LINE1"), 2, f"RichEditBox AllCaps RTF formatting did not survive copy/paste: {reb_texts!r}")
                self.assertGreaterEqual(reb_texts.count("Line2"), 2, f"multiline RichEditBox paste missing duplicated Line2: {reb_texts!r}")

                # 3. Read-only copy source refusal for BOTH TextBox and RichEditBox with a writable sibling destination
                # (proves refusal happens at the read-only source, not merely at a read-only paste destination).
                for src_ctrl, src_props in (
                    ("TextBox", {"Name": "RoSrc", "Text": "RO", "IsReadOnly": True, "FontFamily": chosen_fam, "Width": 140, "Height": 32}),
                    ("RichEditBox", {"Name": "RoSrc", "IsReadOnly": True, "FontFamily": chosen_fam, "Width": 140, "Height": 32}),
                ):
                    ro_src_case = {
                        "id": f"ro-src-{src_ctrl.lower()}",
                        "control": "StackPanel",
                        "theme": "Dark",
                        "scale": 1.0,
                        "frame": {"width": 180, "height": 90},
                        "children": [
                            {"id": "ro-child", "control": src_ctrl, "properties": src_props,
                             **({"rich_text_rtf": r"{\rtf1\ansi RO\par}"} if src_ctrl == "RichEditBox" else {})},
                            {"id": "rw-child", "control": "TextBox",
                             "properties": {"Name": "RwDst", "Text": "", "FontFamily": chosen_fam, "Width": 140, "Height": 32}},
                        ],
                        "script": [
                            {"action": "pointer_click", "x": 70, "y": 16},
                            {"action": "key_press", "key": "A", "modifiers": ["Control"], "use_focused": True},
                            {"action": "key_press", "key": "C", "modifiers": ["Control"], "use_focused": True},
                            {"action": "key_press", "key": "Tab", "use_focused": True},
                            {"action": "key_press", "key": "V", "modifiers": ["Control"], "use_focused": True},
                        ],
                    }
                    ro_cf = Path(build_tmp) / f"ro_src_{src_ctrl.lower()}.json"
                    ro_cf.write_text(json.dumps({"cases": [ro_src_case]}), encoding="utf-8")
                    out_ro = Path(build_tmp) / f"out_ro_src_{src_ctrl.lower()}"
                    ro_res = ref_run.run_cmd(
                        str(exe), ref_run.to_win_path(out_ro),
                        "--cases", ref_run.to_win_path(ro_cf),
                        capture_output=True, text=True, check=False,
                    )
                    self.assertNotEqual(ro_res.returncode, 0, f"copy from read-only {src_ctrl} must fail at source")
                    ro_err = (out_ro / "error.txt").read_text(encoding="utf-8")
                    self.assertIn("read-only", ro_err.lower(), f"expected read-only source error for {src_ctrl}, got: {ro_err}")

                # 4. Combined transition + destination storyboard duration exceeding one shared storyboard_timeout_ms must fail.
                comb_to_tpl = (
                    "<ControlTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' "
                    "xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml' TargetType='Button'>"
                    "<Grid x:Name='RootGrid' Width='100' Height='32'>"
                    "<VisualStateManager.VisualStateGroups><VisualStateGroup x:Name='CommonStates'>"
                    "<VisualStateGroup.Transitions>"
                    "<VisualTransition From='Normal' To='Pressed'>"
                    "<Storyboard><DoubleAnimation Storyboard.TargetName='RootGrid' Storyboard.TargetProperty='Opacity' "
                    "To='0.5' Duration='0:0:0.25'/></Storyboard>"
                    "</VisualTransition>"
                    "</VisualStateGroup.Transitions>"
                    "<VisualState x:Name='Normal'/>"
                    "<VisualState x:Name='Pressed'><Storyboard>"
                    "<DoubleAnimation Storyboard.TargetName='RootGrid' Storyboard.TargetProperty='Opacity' "
                    "To='1.0' Duration='0:0:0.25'/>"
                    "</Storyboard></VisualState>"
                    "</VisualStateGroup></VisualStateManager.VisualStateGroups>"
                    "<Border Background='#FF0000FF'/></Grid></ControlTemplate>"
                )
                comb_cf = Path(build_tmp) / "comb_sb_timeout.json"
                comb_cf.write_text(json.dumps({"cases": [{
                    "id": "btn-combined-timeout", "control": "Button", "theme": "Dark", "scale": 1.0,
                    "state": "Pressed", "use_transitions": True, "storyboard_timeout_ms": 320,
                    "frame": {"width": 120, "height": 48}, "template_xaml": comb_to_tpl,
                }]}), encoding="utf-8")
                out_comb = Path(build_tmp) / "out_comb_timeout"
                comb_res = ref_run.run_cmd(
                    str(exe), ref_run.to_win_path(out_comb),
                    "--cases", ref_run.to_win_path(comb_cf),
                    capture_output=True, text=True, check=False,
                )
                self.assertNotEqual(comb_res.returncode, 0, "combined transition + state storyboard exceeding timeout must fail")
                comb_err = (out_comb / "error.txt").read_text(encoding="utf-8")
                self.assertIn("btn-combined-timeout", comb_err)
                self.assertIn("Pressed", comb_err)

                # 5. Clipboard chord on non-text Button must be refused before SendKey.
                btn_clip_cf = Path(build_tmp) / "btn_clip_refused.json"
                btn_clip_cf.write_text(json.dumps({"cases": [{
                    "id": "btn-copy-refused", "control": "Button", "theme": "Dark", "scale": 1.0,
                    "frame": {"width": 120, "height": 48},
                    "script": [{"action": "focus"}, {"action": "key_press", "key": "C", "modifiers": ["Control"]}],
                }]}), encoding="utf-8")
                out_btn_clip = Path(build_tmp) / "out_btn_clip_refused"
                btn_clip_res = ref_run.run_cmd(
                    str(exe), ref_run.to_win_path(out_btn_clip),
                    "--cases", ref_run.to_win_path(btn_clip_cf),
                    capture_output=True, text=True, check=False,
                )
                self.assertNotEqual(btn_clip_res.returncode, 0, "clipboard chord on non-text Button must be refused")
                self.assertIn("intercepted TextBox or RichEditBox", (out_btn_clip / "error.txt").read_text(encoding="utf-8"))

                # Scripted button gives identical event + focus log across two independent runs,
                # with touch_tap GotFocus settled before Click (deterministic ordering across refreshes).
                validate_script_log(by1["btn-script-live"]["script_log"])
                self.assertEqual(by1["btn-script-live"]["script_log"], by2["btn-script-live"]["script_log"])
                touch_evts = [e["Event"] for e in by1["btn-script-live"]["script_log"]["Events"] if e["Step"] == "3:touch_tap"]
                self.assertIn("GotFocus", touch_evts)
                self.assertIn("Click", touch_evts)
                self.assertLess(touch_evts.index("GotFocus"), touch_evts.index("Click"))

    def test_live_five_scale_panel_layouts_match_oracle(self):
        sys.path.insert(0, str(ROOT / "reference"))
        sys.path.insert(0, str(ROOT / "tests"))
        import run as ref_run
        import layout_cases

        oracle = json.loads((ROOT / "tests/fixtures/layout_reference.json").read_text(encoding="utf-8"))
        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-layout-") as build_tmp:
            exe = self._ref_exe
            cases_file = Path(build_tmp) / "layout_cases.json"
            cases_file.write_text(json.dumps({"cases": layout_cases.build_winui_cases()}), encoding="utf-8")
            out_dir = Path(build_tmp) / "out"
            ref_run.run_reference(exe, out_dir, cases_path=cases_file, work_dir=build_tmp)
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            by_id = {c["id"]: c for c in manifest["cases"]}

            all_diffs = []
            for scale in layout_cases.SCALES:
                tag = layout_cases.scale_tag(scale)
                expected_mode = "native-1x" if abs(scale - 1.0) < 1e-6 else "scaled-inputs"
                for base_name in layout_cases.REQUIRED_NODES:
                    cid = f"{base_name}-{tag}"
                    self.assertIn(cid, by_id, f"live WinUI missing {cid}")
                    entry = by_id[cid]
                    self.assertEqual(entry.get("layout_capture_mode"), expected_mode, cid)
                    self.assertAlmostEqual(float(entry.get("layout_scale", 0)), scale, places=3, msg=cid)
                    actual_nodes = layout_cases.index_named_nodes(entry["layout"])
                    diffs = layout_cases.compare_named_layouts(
                        cid, base_name, oracle[cid]["nodes"], actual_nodes, tol=0.05
                    )
                    all_diffs.extend(diffs)
            self.assertEqual(all_diffs, [], "WinUI vs ui/layout.c mismatches:\n" + "\n".join(all_diffs[:60]))

    def test_live_clip_and_opacity_matches_sdk(self):
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        # Render the exact same rounded-clip + 0.5 group-opacity overlapping red+blue scene in SDK and WinUI
        # at 100%, 150%, 200%, 300%, and compare EVERY pixel (straight/interior <= 2, rounded corners <= 40).
        shots_exe = _test_binary("control-shots.exe")
        self.assertTrue(shots_exe.exists(), f"missing control-shots.exe at {shots_exe}")
        sdk_raw = subprocess.check_output([str(shots_exe), "--clip-shots"])
        scale_defs = ((1.0, "s100", 64), (1.5, "s150", 96), (2.0, "s200", 128), (3.0, "s300", 192))
        off = 2 * sum(dim * dim * 4 for _, _, dim in scale_defs)  # skip probe + overlap group-opacity frames
        sdk_scenes = {}
        for sc, tag, dim in scale_defs:
            nbytes = dim * dim * 4
            sdk_scenes[tag] = sdk_raw[off:off + nbytes]
            off += nbytes
        self.assertEqual(off, len(sdk_raw))

        cases = []
        for sc, tag, _ in scale_defs:
            cases.append({
                "id": f"clip-opacity-{tag}",
                "case_group": "clip",
                "control": "Border",
                "theme": "Dark",
                "scale": sc,
                "layout_at_scale": True,
                "frame": {"width": 64, "height": 64, "background": "#FF202020"},
                "properties": {
                    "Width": 40,
                    "Height": 40,
                    "CornerRadius": 8,
                    "Background": "#FF183048",
                    "HorizontalAlignment": "Center",
                    "VerticalAlignment": "Center",
                },
                "children": [
                    {
                        "id": "op-group",
                        "control": "Grid",
                        "properties": {
                            "Width": 40, "Height": 40,
                            "Opacity": 0.5,
                        },
                        "children": [
                            {
                                "id": "red-half",
                                "control": "Border",
                                "properties": {
                                    "Width": 20, "Height": 40,
                                    "HorizontalAlignment": "Left", "VerticalAlignment": "Top",
                                    "Background": "#FF602020",
                                },
                            },
                            {
                                "id": "blue-half",
                                "control": "Border",
                                "properties": {
                                    "Width": 20, "Height": 40,
                                    "Margin": [20, 0, 0, 0],
                                    "HorizontalAlignment": "Left", "VerticalAlignment": "Top",
                                    "Background": "#FF202060",
                                },
                            },
                        ],
                    },
                ],
            })
        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-clip-") as build_tmp:
            exe = self._ref_exe
            cf = Path(build_tmp) / "clip_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = Path(build_tmp) / "out"
            ref_run.run_reference(exe, out_dir, cases_path=cf, work_dir=build_tmp)
            for sc, tag, dim in scale_defs:
                winui = (out_dir / f"clip-opacity-{tag}.bgra").read_bytes()
                sdk = sdk_scenes[tag]
                self.assertEqual(len(winui), len(sdk), tag)
                # Rounded clip corner at (12*sc, 12*sc) must stay frame background #202020 in both renders.
                cx0, cy0 = int(round(12 * sc)), int(round(12 * sc))
                self.assertEqual(winui[(cy0 * dim + cx0) * 4:(cy0 * dim + cx0) * 4 + 3], bytes([0x20, 0x20, 0x20]), tag)
                self.assertEqual(sdk[(cy0 * dim + cx0) * 4:(cy0 * dim + cx0) * 4 + 3], bytes([0x20, 0x20, 0x20]), tag)
                b0, b1 = int(round(12 * sc)), int(round(52 * sc))
                cr = int(round(8 * sc)) + 1
                worst_straight = 0
                worst_corner = 0
                for y in range(dim):
                    for x in range(dim):
                        in_corner = (
                            (b0 - 1 <= x < b0 + cr or b1 - cr <= x <= b1)
                            and (b0 - 1 <= y < b0 + cr or b1 - cr <= y <= b1)
                        )
                        idx = (y * dim + x) * 4
                        d = max(abs(winui[idx + c] - sdk[idx + c]) for c in range(3))
                        if in_corner:
                            if d > worst_corner:
                                worst_corner = d
                        else:
                            if d > worst_straight:
                                worst_straight = d
                dump_visual_case(
                    "test_live_clip_and_opacity_matches_sdk",
                    f"clip-opacity-{tag}",
                    sdk,
                    winui,
                    dim,
                    dim,
                    passed=(worst_straight <= 2 and worst_corner <= 40),
                    detail=f"straight={worst_straight}/2 corner={worst_corner}/40",
                    limit=2,
                    pixel_limit_fn=lambda x, y, b0=b0, b1=b1, cr=cr: 40 if (
                        (b0 - 1 <= x < b0 + cr or b1 - cr <= x <= b1)
                        and (b0 - 1 <= y < b0 + cr or b1 - cr <= y <= b1)
                    ) else 2,
                )
                self.assertLessEqual(worst_straight, 2, f"{tag} straight/group-opacity diff={worst_straight}")
                self.assertLessEqual(worst_corner, 40, f"{tag} rounded-corner diff={worst_corner}")

    def test_live_paths_and_gradients_match_sdk(self):
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        shots_exe = _test_binary("control-shots.exe")
        self.assertTrue(shots_exe.exists(), f"missing control-shots.exe at {shots_exe}")
        sdk_raw = subprocess.check_output([str(shots_exe), "--path-shots"])
        frame_bytes = 64 * 64 * 4
        self.assertEqual(len(sdk_raw), 5 * frame_bytes)
        sdk_frames = {
            "path-stroke-joins": sdk_raw[0:frame_bytes],
            "grad-linear-diag": sdk_raw[frame_bytes:2 * frame_bytes],
            "grad-radial-offcenter": sdk_raw[2 * frame_bytes:3 * frame_bytes],
            "path-theme-fill-gradient": sdk_raw[3 * frame_bytes:4 * frame_bytes],
            "path-theme-stroke-gradient": sdk_raw[4 * frame_bytes:5 * frame_bytes],
        }

        cases = [
            {
                "id": "path-stroke-joins",
                "case_group": "path",
                "control": "Path",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 64, "height": 64, "background": "#FF202020"},
                "properties": {
                    "Width": 64,
                    "Height": 64,
                    "Data": "M 12,48 L 28,16 L 52,44",
                    "Stroke": "#FFFFFFFF",
                    "StrokeThickness": 6,
                    "StrokeStartLineCap": "Round",
                    "StrokeEndLineCap": "Square",
                    "StrokeLineJoin": "Round",
                    "HorizontalAlignment": "Left",
                    "VerticalAlignment": "Top",
                },
            },
            {
                "id": "grad-linear-diag",
                "case_group": "gradient",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 64, "height": 64, "background": "#FF202020"},
                "properties": {
                    "Width": 48,
                    "Height": 32,
                    "HorizontalAlignment": "Center",
                    "VerticalAlignment": "Center",
                    "Background": {
                        "kind": "LinearGradient",
                        "start": [0.0, 0.0],
                        "end": [1.0, 1.0],
                        "mapping": "RelativeToBoundingBox",
                        "spread": "Pad",
                        "stops": [
                            {"offset": 0.0, "color": "#FFFF2020"},
                            {"offset": 0.5, "color": "#8020FF20"},
                            {"offset": 1.0, "color": "#FF2020FF"},
                        ],
                    },
                },
            },
            {
                "id": "grad-radial-offcenter",
                "case_group": "gradient",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 64, "height": 64, "background": "#FF202020"},
                "properties": {
                    "Width": 48,
                    "Height": 32,
                    "HorizontalAlignment": "Center",
                    "VerticalAlignment": "Center",
                    "Background": {
                        "kind": "RadialGradient",
                        "center": [0.35, 0.40],
                        "origin": [0.50, 0.50],
                        "radius_x": 0.55,
                        "radius_y": 0.60,
                        "mapping": "RelativeToBoundingBox",
                        "spread": "Pad",
                        "stops": [
                            {"offset": 0.0, "color": "#FFFFFF40"},
                            {"offset": 0.5, "color": "#8020FF20"},
                            {"offset": 1.0, "color": "#FF2040C0"},
                        ],
                    },
                },
            },
            {
                "id": "path-theme-fill-gradient",
                "case_group": "path",
                "control": "Path",
                "theme": "Light",
                "scale": 1.0,
                "frame": {"width": 64, "height": 64, "background": "#FFF3F3F3"},
                "properties": {
                    "Width": 48,
                    "Height": 32,
                    "HorizontalAlignment": "Center",
                    "VerticalAlignment": "Center",
                    "Data": "M 0,0 L 48,0 L 48,32 L 0,32 Z",
                    "Fill": {"kind": "ThemeResource", "key": "AccentButtonBorderBrush"},
                },
            },
            {
                "id": "path-theme-stroke-gradient",
                "case_group": "path",
                "control": "Path",
                "theme": "Light",
                "scale": 1.0,
                "frame": {"width": 64, "height": 64, "background": "#FFF3F3F3"},
                "properties": {
                    "Width": 48,
                    "Height": 32,
                    "HorizontalAlignment": "Center",
                    "VerticalAlignment": "Center",
                    "Data": "M 3,3 L 45,3 L 45,29 L 3,29 Z",
                    "Stroke": {"kind": "ThemeResource", "key": "AccentButtonBorderBrush"},
                    "StrokeThickness": 6,
                },
            },
        ]

        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-path-") as build_tmp:
            exe = self._ref_exe
            cf = Path(build_tmp) / "path_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = Path(build_tmp) / "out"
            ref_run.run_reference(exe, out_dir, cases_path=cf, work_dir=build_tmp)

            # 1. Stroked Path: classify pixels independently from polyline geometry (12,48)-(28,16)-(52,44),
            # half-width 3.0: enforce <= 2 on solid interior (dist < 1.5) & background (dist > 4.5),
            # and <= 40 on the antialiased edge/cap/join band (1.5 <= dist <= 4.5).
            import math
            def seg_dist(px, py, x0, y0, x1, y1):
                vx, vy = x1 - x0, y1 - y0
                l2 = vx * vx + vy * vy
                t = max(0.0, min(1.0, ((px - x0) * vx + (py - y0) * vy) / l2))
                return math.hypot(px - (x0 + t * vx), py - (y0 + t * vy))

            w_path = (out_dir / "path-stroke-joins.bgra").read_bytes()
            s_path = sdk_frames["path-stroke-joins"]
            self.assertEqual(len(w_path), len(s_path))
            worst_solid = 0
            worst_edge = 0
            fg_count = 0
            for y in range(64):
                for x in range(64):
                    cx, cy = x + 0.5, y + 0.5
                    dist = min(seg_dist(cx, cy, 12.0, 48.0, 28.0, 16.0), seg_dist(cx, cy, 28.0, 16.0, 52.0, 44.0))
                    idx = (y * 64 + x) * 4
                    d = max(abs(w_path[idx + c] - s_path[idx + c]) for c in range(3))
                    if dist < 1.5 or dist > 4.5:
                        if d > worst_solid:
                            worst_solid = d
                    else:
                        if d > worst_edge:
                            worst_edge = d
                    if dist < 1.5 and s_path[idx] > 0xE0 and w_path[idx] > 0xE0:
                        fg_count += 1
            dump_visual_case(
                "test_live_paths_and_gradients_match_sdk",
                "path-stroke-joins",
                s_path,
                w_path,
                64,
                64,
                passed=(fg_count > 80 and worst_solid <= 2 and worst_edge <= 40),
                detail=f"solid={worst_solid}/2 edge={worst_edge}/40 fg={fg_count}",
                limit=2,
                pixel_limit_fn=lambda x, y: 2 if (
                    min(seg_dist(x + 0.5, y + 0.5, 12.0, 48.0, 28.0, 16.0), seg_dist(x + 0.5, y + 0.5, 28.0, 16.0, 52.0, 44.0)) < 1.5
                    or min(seg_dist(x + 0.5, y + 0.5, 12.0, 48.0, 28.0, 16.0), seg_dist(x + 0.5, y + 0.5, 28.0, 16.0, 52.0, 44.0)) > 4.5
                ) else 40,
            )
            self.assertGreater(fg_count, 80, "stroked path must have substantial matching solid interior pixels")
            self.assertLessEqual(worst_solid, 2, f"stroked path solid interior/bg diff={worst_solid} > 2")
            self.assertLessEqual(worst_edge, 40, f"stroked path edge/cap/join diff={worst_edge} > corner limit 40")

            # 2. Linear & Radial Gradients + Compiled Path with multi-stop ThemeResource AccentButtonBorderBrush:
            # compare every pixel within 2 of 255 on direct gradients and filled theme-gradient path,
            # and on stroked theme-gradient path enforce <= 2 of 255 on all non-ramp rows (including both
            # top and bottom fully covered positions with >= 50-level reference color separation) and <= 6
            # on the single 49-level/px steep transition row y=43 (0.06px WUC subpixel ramp tolerance).
            for cid in ("grad-linear-diag", "grad-radial-offcenter", "path-theme-fill-gradient"):
                wg = (out_dir / f"{cid}.bgra").read_bytes()
                sg = sdk_frames[cid]
                self.assertEqual(len(wg), len(sg), cid)
                worst = 0
                wx = wy = 0
                for y in range(64):
                    for x in range(64):
                        i = (y * 64 + x) * 4
                        d = max(abs(wg[i + c] - sg[i + c]) for c in range(3))
                        if d > worst:
                            worst = d
                            wx, wy = x, y
                wi = (wy * 64 + wx) * 4
                dump_visual_case(
                    "test_live_paths_and_gradients_match_sdk",
                    cid,
                    sg,
                    wg,
                    64,
                    64,
                    passed=(worst <= 2),
                    detail=f"worst={worst}/2 at ({wx},{wy})",
                    limit=2,
                )
                self.assertLessEqual(
                    worst, 2,
                    f"{cid} worst pixel diff={worst} > 2 at ({wx},{wy}) "
                    f"winui={tuple(wg[wi:wi+3])} sdk={tuple(sg[wi:wi+3])}",
                )
            wg = (out_dir / "path-theme-stroke-gradient.bgra").read_bytes()
            sg = sdk_frames["path-theme-stroke-gradient"]
            self.assertEqual(len(wg), len(sg), "path-theme-stroke-gradient")
            worst_non_ramp = 0
            worst_ramp = 0
            for y in range(64):
                for x in range(64):
                    i = (y * 64 + x) * 4
                    d = max(abs(wg[i + c] - sg[i + c]) for c in range(3))
                    if y == 43:
                        if d > worst_ramp:
                            worst_ramp = d
                    else:
                        if d > worst_non_ramp:
                            worst_non_ramp = d
            dump_visual_case(
                "test_live_paths_and_gradients_match_sdk",
                "path-theme-stroke-gradient",
                sg,
                wg,
                64,
                64,
                passed=(worst_non_ramp <= 2 and worst_ramp <= 6),
                detail=f"non_ramp={worst_non_ramp}/2 ramp_y43={worst_ramp}/6",
                limit=2,
                pixel_limit_fn=lambda x, y: 6 if y == 43 else 2,
            )
            self.assertLessEqual(worst_non_ramp, 2, f"path-theme-stroke-gradient non-ramp diff={worst_non_ramp} > 2")
            self.assertLessEqual(worst_ramp, 6, f"path-theme-stroke-gradient ramp-row y=43 diff={worst_ramp} > 6")
            for cid, top_y, bot_y in (("path-theme-fill-gradient", 20, 47), ("path-theme-stroke-gradient", 19, 47)):
                wg = (out_dir / f"{cid}.bgra").read_bytes()
                sg = sdk_frames[cid]
                i_top = (top_y * 64 + 32) * 4
                i_bot = (bot_y * 64 + 32) * 4
                top_d = max(abs(wg[i_top + c] - sg[i_top + c]) for c in range(3))
                bot_d = max(abs(wg[i_bot + c] - sg[i_bot + c]) for c in range(3))
                self.assertLessEqual(top_d, 2, f"{cid} top sample diff={top_d} > 2")
                self.assertLessEqual(bot_d, 2, f"{cid} bottom sample diff={bot_d} > 2")
                ref_span = max(abs(wg[i_top + c] - wg[i_bot + c]) for c in range(3))
                sdk_span = max(abs(sg[i_top + c] - sg[i_bot + c]) for c in range(3))
                self.assertGreaterEqual(ref_span, 50, f"{cid} reference top/bottom must be distinct ({ref_span})")
                self.assertGreaterEqual(sdk_span, 50, f"{cid} SDK top/bottom must be distinct ({sdk_span})")

    def test_live_remaining_panels_match_sdk(self):
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        panels_exe = _test_binary("test-panels.exe")
        self.assertTrue(panels_exe.exists(), f"missing test-panels.exe at {panels_exe}")
        sdk_out = subprocess.check_output([str(panels_exe), "--live-dump"], text=True, stdin=subprocess.DEVNULL)
        sdk_rects = {}
        for line in sdk_out.splitlines():
            parts = line.split()
            if parts and parts[0] == "LIVE":
                cid, nm = parts[1], parts[2]
                sdk_rects[(cid, nm)] = tuple(int(v) / 65536.0 for v in parts[3:7])
        self.assertGreater(len(sdk_rects), 0, "test-panels.exe --live-dump produced no LIVE records")

        scales = ((1.0, "s100"), (1.25, "s125"), (1.5, "s150"), (2.0, "s200"), (3.0, "s300"))
        cases = []
        for sc, tag in scales:
            cases.extend([
                {
                    "id": f"panel-canvas-ltr-{tag}",
                    "case_group": "panel",
                    "control": "Canvas",
                    "theme": "Dark",
                    "scale": sc,
                    "layout_at_scale": True,
                    "frame": {"width": 120, "height": 80},
                    "properties": {"Name": "CvRoot", "Width": 100, "Height": 60, "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                    "children": [
                        {"id": "cv-a", "control": "Border", "properties": {"Name": "A", "Canvas.Left": 10, "Canvas.Top": 8, "Width": 20, "Height": 12}},
                        {"id": "cv-b", "control": "Border", "properties": {"Name": "B", "Canvas.Left": 40, "Canvas.Top": 24, "Width": 30, "Height": 16}},
                    ],
                },
                {
                    "id": f"panel-canvas-rtl-{tag}",
                    "case_group": "panel",
                    "control": "Canvas",
                    "theme": "Dark",
                    "scale": sc,
                    "layout_at_scale": True,
                    "frame": {"width": 120, "height": 80},
                    "properties": {"Name": "CvRtl", "FlowDirection": "RightToLeft", "Width": 100, "Height": 60, "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                    "children": [
                        {"id": "cvr-a", "control": "Border", "properties": {"Name": "A", "Canvas.Left": 10, "Canvas.Top": 8, "Width": 20, "Height": 12}},
                    ],
                },
                {
                    "id": f"panel-viewbox-uniform-{tag}",
                    "case_group": "panel",
                    "control": "Viewbox",
                    "theme": "Dark",
                    "scale": sc,
                    "layout_at_scale": True,
                    "frame": {"width": 120, "height": 80},
                    "properties": {"Name": "VbRoot", "Width": 80, "Height": 60, "Stretch": "Uniform", "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                    "children": [
                        {"id": "vb-ch", "control": "Border", "properties": {"Name": "Ch", "Width": 20, "Height": 10}},
                    ],
                },
                {
                    "id": f"panel-viewbox-rtl-{tag}",
                    "case_group": "panel",
                    "control": "Viewbox",
                    "theme": "Dark",
                    "scale": sc,
                    "layout_at_scale": True,
                    "frame": {"width": 120, "height": 80},
                    "properties": {"Name": "VbRtl", "FlowDirection": "RightToLeft", "Width": 80, "Height": 60, "Stretch": "Uniform", "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                    "children": [
                        {"id": "vbr-ch", "control": "Border", "properties": {"Name": "Ch", "Width": 20, "Height": 10}},
                    ],
                },
                {
                    "id": f"panel-relative-ltr-{tag}",
                    "case_group": "panel",
                    "control": "RelativePanel",
                    "theme": "Dark",
                    "scale": sc,
                    "layout_at_scale": True,
                    "frame": {"width": 140, "height": 90},
                    "properties": {"Name": "RpRoot", "Width": 120, "Height": 80, "Padding": [4, 5, 4, 5], "BorderThickness": [2, 3, 2, 3], "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                    "children": [
                        {"id": "rp-a", "control": "Border", "properties": {"Name": "Alpha", "Width": 30, "Height": 20, "RelativePanel.RightOf": "Beta", "RelativePanel.AlignTopWith": "Beta"}},
                        {"id": "rp-b", "control": "Border", "properties": {"Name": "Beta", "Width": 25, "Height": 15, "RelativePanel.AlignLeftWithPanel": True, "RelativePanel.AlignTopWithPanel": True}},
                    ],
                },
                {
                    "id": f"panel-relative-rtl-{tag}",
                    "case_group": "panel",
                    "control": "RelativePanel",
                    "theme": "Dark",
                    "scale": sc,
                    "layout_at_scale": True,
                    "frame": {"width": 140, "height": 90},
                    "properties": {"Name": "RpRtl", "FlowDirection": "RightToLeft", "Width": 120, "Height": 80, "Padding": [4, 5, 4, 5], "BorderThickness": [2, 3, 2, 3], "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                    "children": [
                        {"id": "rpr-a", "control": "Border", "properties": {"Name": "Alpha", "Width": 30, "Height": 20, "RelativePanel.RightOf": "Beta", "RelativePanel.AlignTopWith": "Beta"}},
                        {"id": "rpr-b", "control": "Border", "properties": {"Name": "Beta", "Width": 25, "Height": 15, "RelativePanel.AlignLeftWithPanel": True, "RelativePanel.AlignTopWithPanel": True}},
                    ],
                },
                {
                    "id": f"panel-vswg-spans-{tag}",
                    "case_group": "panel",
                    "control": "VariableSizedWrapGrid",
                    "theme": "Dark",
                    "scale": sc,
                    "layout_at_scale": True,
                    "frame": {"width": 140, "height": 90},
                    "properties": {"Name": "VgRoot", "Width": 100, "Height": 60, "Orientation": "Horizontal", "ItemWidth": 20, "ItemHeight": 15, "MaximumRowsOrColumns": 4, "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                    "children": [
                        {"id": "vg-0", "control": "Border", "properties": {"Name": "C0", "VariableSizedWrapGrid.RowSpan": 2, "VariableSizedWrapGrid.ColumnSpan": 2}},
                        {"id": "vg-1", "control": "Border", "properties": {"Name": "C1", "VariableSizedWrapGrid.RowSpan": 1, "VariableSizedWrapGrid.ColumnSpan": 1}},
                    ],
                },
                {
                    "id": f"panel-vswg-rtl-{tag}",
                    "case_group": "panel",
                    "control": "VariableSizedWrapGrid",
                    "theme": "Dark",
                    "scale": sc,
                    "layout_at_scale": True,
                    "frame": {"width": 140, "height": 90},
                    "properties": {"Name": "VgRtl", "FlowDirection": "RightToLeft", "Width": 100, "Height": 60, "Orientation": "Horizontal", "ItemWidth": 20, "ItemHeight": 15, "MaximumRowsOrColumns": 4, "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                    "children": [
                        {"id": "vgr-0", "control": "Border", "properties": {"Name": "C0", "VariableSizedWrapGrid.RowSpan": 2, "VariableSizedWrapGrid.ColumnSpan": 2}},
                        {"id": "vgr-1", "control": "Border", "properties": {"Name": "C1", "VariableSizedWrapGrid.RowSpan": 1, "VariableSizedWrapGrid.ColumnSpan": 1}},
                    ],
                },
                {
                    "id": f"panel-items-stack-{tag}",
                    "case_group": "panel",
                    "control": "ListView",
                    "theme": "Dark",
                    "scale": sc,
                    "layout_at_scale": True,
                    "frame": {"width": 140, "height": 160},
                    "properties": {"Name": "LvRoot", "Width": 120, "Height": 140, "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                    "children": [
                        {"id": "lv-0", "control": "Border", "properties": {"Name": "Row0", "Width": 80, "Height": 44}},
                        {"id": "lv-1", "control": "Border", "properties": {"Name": "Row1", "Width": 80, "Height": 64}},
                    ],
                },
                {
                    "id": f"panel-items-wrap-{tag}",
                    "case_group": "panel",
                    "control": "GridView",
                    "theme": "Dark",
                    "scale": sc,
                    "layout_at_scale": True,
                    "frame": {"width": 140, "height": 140},
                    "properties": {"Name": "GvRoot", "Width": 110, "Height": 120, "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                    "children": [
                        {"id": "gv-0", "control": "Border", "properties": {"Name": "G0", "Width": 44, "Height": 44}},
                        {"id": "gv-1", "control": "Border", "properties": {"Name": "G1", "Width": 44, "Height": 44}},
                        {"id": "gv-2", "control": "Border", "properties": {"Name": "G2", "Width": 44, "Height": 44}},
                    ],
                },
            ])

        def find_named(node, name):
            if node.get("Name") == name:
                return node
            for ch in node.get("Children", []):
                hit = find_named(ch, name)
                if hit is not None:
                    return hit
            return None

        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-panels-") as build_tmp:
            exe = self._ref_exe
            cf = Path(build_tmp) / "panel_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = Path(build_tmp) / "out"
            ref_run.run_reference(exe, out_dir, cases_path=cf, work_dir=build_tmp)
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            by_id = {c["id"]: c for c in manifest["cases"]}

            checks = [
                ("panel-canvas-ltr", "CvRoot", ["A", "B"]),
                ("panel-canvas-rtl", "CvRtl", ["A"]),
                ("panel-viewbox-uniform", "VbRoot", ["Ch"]),
                ("panel-viewbox-rtl", "VbRtl", ["Ch"]),
                ("panel-relative-ltr", "RpRoot", ["Beta", "Alpha"]),
                ("panel-relative-rtl", "RpRtl", ["Beta", "Alpha"]),
                ("panel-vswg-spans", "VgRoot", ["C0", "C1"]),
                ("panel-vswg-rtl", "VgRtl", ["C0", "C1"]),
            ]
            for sc, tag in scales:
                expected_mode = "native-1x" if abs(sc - 1.0) < 1e-6 else "scaled-inputs"
                for base, root_name, child_names in checks:
                    cid = f"{base}-{tag}"
                    entry = by_id[cid]
                    self.assertEqual(entry.get("layout_capture_mode"), expected_mode, cid)
                    root_n = find_named(entry["layout"], root_name)
                    self.assertIsNotNone(root_n, f"{cid} missing {root_name}")
                    rr = root_n["Rect"]
                    for cname in child_names:
                        cn = find_named(entry["layout"], cname)
                        self.assertIsNotNone(cn, f"{cid} missing {cname}")
                        cr = cn["Rect"]
                        got = (cr["X"] - rr["X"], cr["Y"] - rr["Y"], cr["Width"], cr["Height"])
                        want = sdk_rects[(cid, cname)]
                        for k, (gv, wv) in enumerate(zip(got, want)):
                            self.assertAlmostEqual(gv, wv, delta=1.0, msg=f"{cid}.{cname}[{k}] winui={gv} sdk={wv}")

                # ListView hosting ItemsStackPanel with unequal-height containers: verify realized unequal heights match SDK.
                lv_cid = f"panel-items-stack-{tag}"
                lv_entry = by_id[lv_cid]
                self.assertEqual(lv_entry.get("layout_capture_mode"), expected_mode, lv_cid)
                r0 = find_named(lv_entry["layout"], "Row0")
                r1 = find_named(lv_entry["layout"], "Row1")
                self.assertIsNotNone(r0, f"{lv_cid} missing Row0")
                self.assertIsNotNone(r1, f"{lv_cid} missing Row1")
                sdk_r0 = sdk_rects[(lv_cid, "Row0")]
                sdk_r1 = sdk_rects[(lv_cid, "Row1")]
                self.assertAlmostEqual(r0["Rect"]["Height"], sdk_r0[3], delta=1.0, msg=f"{lv_cid} Row0 height")
                self.assertAlmostEqual(r1["Rect"]["Height"], sdk_r1[3], delta=1.0, msg=f"{lv_cid} Row1 height")
                self.assertAlmostEqual(
                    r1["Rect"]["Y"] - r0["Rect"]["Y"],
                    sdk_r1[1] - sdk_r0[1],
                    delta=1.0,
                    msg=f"{lv_cid} Row1-Row0 container Y offset",
                )

                # GridView hosting ItemsWrapGrid: 2 items on row 0, 3rd item wraps to row 1 matching SDK wrap structure.
                gv_cid = f"panel-items-wrap-{tag}"
                gv_entry = by_id[gv_cid]
                self.assertEqual(gv_entry.get("layout_capture_mode"), expected_mode, gv_cid)
                g0 = find_named(gv_entry["layout"], "G0")
                g1 = find_named(gv_entry["layout"], "G1")
                g2 = find_named(gv_entry["layout"], "G2")
                self.assertIsNotNone(g0, f"{gv_cid} missing G0")
                self.assertIsNotNone(g1, f"{gv_cid} missing G1")
                self.assertIsNotNone(g2, f"{gv_cid} missing G2")
                sdk_g0 = sdk_rects[(gv_cid, "G0")]
                sdk_g1 = sdk_rects[(gv_cid, "G1")]
                sdk_g2 = sdk_rects[(gv_cid, "G2")]
                self.assertAlmostEqual(g0["Rect"]["Width"], sdk_g0[2], delta=1.0, msg=f"{gv_cid} G0 width")
                self.assertAlmostEqual(g0["Rect"]["Height"], sdk_g0[3], delta=1.0, msg=f"{gv_cid} G0 height")
                # GridViewItem carries default Margin=(0,0,4,4) (unscaled in scaled-inputs mode, so 4/sc DIP).
                gv_margin = 4.0 / sc
                self.assertAlmostEqual(g1["Rect"]["Y"], g0["Rect"]["Y"], delta=1.0, msg=f"{gv_cid} G0/G1 same row")
                self.assertAlmostEqual(
                    g1["Rect"]["X"] - g0["Rect"]["X"],
                    (sdk_g1[0] - sdk_g0[0]) + gv_margin,
                    delta=1.0,
                    msg=f"{gv_cid} G1-G0 X offset",
                )
                self.assertAlmostEqual(g2["Rect"]["X"], g0["Rect"]["X"], delta=1.0, msg=f"{gv_cid} G2 wrapped to col 0")
                self.assertAlmostEqual(
                    g2["Rect"]["Y"] - g0["Rect"]["Y"],
                    (sdk_g2[1] - sdk_g0[1]) + gv_margin,
                    delta=1.0,
                    msg=f"{gv_cid} G2-G0 Y offset",
                )

    def test_live_light_panel_in_dark_window_matches_sdk(self):
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        res_exe = _test_binary("test-resources.exe")
        self.assertTrue(res_exe.exists(), f"missing test-resources.exe at {res_exe}")
        sdk_raw = subprocess.check_output([str(res_exe), "--live-shots"], stdin=subprocess.DEVNULL)
        frame_bytes = 160 * 64 * 4
        self.assertEqual(len(sdk_raw), 2 * frame_bytes)
        sdk_light_in_dark = sdk_raw[:frame_bytes]
        sdk_dark_sib = sdk_raw[frame_bytes:]

        cases = [
            {
                "id": "subtree-light-in-dark",
                "case_group": "theme",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 160, "height": 64, "background": "#FF202020"},
                "properties": {"Width": 160, "Height": 64, "RequestedTheme": "Light"},
                "children": [
                    {
                        "id": "inheriting-btn",
                        "control": "Button",
                        "state": "Normal",
                        "properties": {
                            "Width": 120,
                            "Height": 32,
                            "IsTabStop": False,
                            "HorizontalAlignment": "Center",
                            "VerticalAlignment": "Center",
                        },
                    }
                ],
            },
            {
                "id": "subtree-dark-sibling",
                "case_group": "theme",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 160, "height": 64, "background": "#FF202020"},
                "properties": {"Width": 160, "Height": 64},
                "children": [
                    {
                        "id": "dark-btn",
                        "control": "Button",
                        "state": "Normal",
                        "properties": {
                            "Width": 120,
                            "Height": 32,
                            "IsTabStop": False,
                            "HorizontalAlignment": "Center",
                            "VerticalAlignment": "Center",
                        },
                    }
                ],
            },
            {
                "id": "shared-tree-live-mutate",
                "case_group": "theme_live_mutate",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 280, "height": 208, "background": "#FF202020"},
                "properties": {"Width": 280, "Height": 208},
            },
            {
                "id": "high-contrast-live-presets",
                "case_group": "high_contrast_live_presets",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 280, "height": 104, "background": "#FF202020"},
                "properties": {"Width": 280, "Height": 104},
            },
            {
                "id": "accent-corpus-live",
                "case_group": "accent_corpus_live",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 64, "height": 64, "background": "#FF202020"},
                "properties": {"Width": 64, "Height": 64},
            },
        ]

        # Parent-runner crash-recovery guard for High Contrast flags, 8 system colors, and user accent preference.
        import ctypes
        from ctypes import wintypes

        class _HIGHCONTRASTW(ctypes.Structure):
            _fields_ = [("cbSize", wintypes.UINT), ("dwFlags", wintypes.DWORD), ("lpszDefaultScheme", ctypes.c_void_p)]

        class _IMMERSIVE_COLOR_PREFERENCE(ctypes.Structure):
            _fields_ = [("crStartColor", ctypes.c_uint32), ("crAccentColor", ctypes.c_uint32)]

        u32 = ctypes.windll.user32
        ux = ctypes.windll.uxtheme
        _get_pref = ux[120]
        _get_pref.argtypes = [ctypes.POINTER(_IMMERSIVE_COLOR_PREFERENCE), ctypes.c_bool]
        _get_pref.restype = ctypes.c_int
        _set_pref = ux[122]
        _set_pref.argtypes = [ctypes.POINTER(_IMMERSIVE_COLOR_PREFERENCE), ctypes.c_bool]
        _set_pref.restype = ctypes.c_int

        hc_indices = (ctypes.c_int * 8)(5, 8, 15, 18, 13, 14, 26, 17)
        orig_hc = _HIGHCONTRASTW(cbSize=ctypes.sizeof(_HIGHCONTRASTW))
        got_orig_hc = bool(u32.SystemParametersInfoW(0x0042, orig_hc.cbSize, ctypes.byref(orig_hc), 0))
        orig_cols = (ctypes.c_uint32 * 8)(*[u32.GetSysColor(i) for i in hc_indices])
        orig_pref = _IMMERSIVE_COLOR_PREFERENCE()
        got_orig_pref = (_get_pref(ctypes.byref(orig_pref), True) == 0)
        self.assertTrue(got_orig_hc, "parent runner failed to snapshot SPI_GETHIGHCONTRAST before mutation")
        self.assertTrue(got_orig_pref, "parent runner failed to snapshot GetUserColorPreference before mutation")

        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-theme-") as build_tmp:
            exe = self._ref_exe
            cf = Path(build_tmp) / "theme_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = Path(build_tmp) / "out"
            probe_exc = None
            try:
                ref_run.run_reference(exe, out_dir, cases_path=cf, work_dir=build_tmp)
            except BaseException as exc:
                probe_exc = exc
                raise
            finally:
                cleanup_errors = []
                after_hc = _HIGHCONTRASTW(cbSize=ctypes.sizeof(_HIGHCONTRASTW))
                got_hc_now = bool(u32.SystemParametersInfoW(0x0042, after_hc.cbSize, ctypes.byref(after_hc), 0))
                if not got_hc_now or after_hc.dwFlags != orig_hc.dwFlags:
                    orig_hc.lpszDefaultScheme = None
                    if not u32.SystemParametersInfoW(0x0043, orig_hc.cbSize, ctypes.byref(orig_hc), 0x0002):
                        cleanup_errors.append("parent SPI_SETHIGHCONTRAST restore failed")
                if any(u32.GetSysColor(hc_indices[i]) != orig_cols[i] for i in range(8)):
                    if not u32.SetSysColors(8, hc_indices, orig_cols):
                        cleanup_errors.append("parent SetSysColors restore failed")
                after_pref = _IMMERSIVE_COLOR_PREFERENCE()
                got_pref_now = (_get_pref(ctypes.byref(after_pref), True) == 0)
                if not got_pref_now or (
                    after_pref.crAccentColor != orig_pref.crAccentColor or after_pref.crStartColor != orig_pref.crStartColor
                ):
                    if _set_pref(ctypes.byref(orig_pref), True) != 0:
                        cleanup_errors.append("parent SetUserColorPreference restore failed")
                # Read back all saved flags, 8 system colors, and accent preference after recovery.
                verify_hc = _HIGHCONTRASTW(cbSize=ctypes.sizeof(_HIGHCONTRASTW))
                if not u32.SystemParametersInfoW(0x0042, verify_hc.cbSize, ctypes.byref(verify_hc), 0) or (
                    verify_hc.dwFlags != orig_hc.dwFlags
                ):
                    cleanup_errors.append(f"HIGHCONTRASTW flags mismatch after restore: got={verify_hc.dwFlags:#x} want={orig_hc.dwFlags:#x}")
                for i in range(8):
                    cur_c = u32.GetSysColor(hc_indices[i])
                    if cur_c != orig_cols[i]:
                        cleanup_errors.append(f"SysColor[{hc_indices[i]}] mismatch after restore: got={cur_c:#x} want={orig_cols[i]:#x}")
                verify_pref = _IMMERSIVE_COLOR_PREFERENCE()
                if _get_pref(ctypes.byref(verify_pref), True) != 0 or (
                    verify_pref.crAccentColor != orig_pref.crAccentColor or verify_pref.crStartColor != orig_pref.crStartColor
                ):
                    cleanup_errors.append("IMMERSIVE_COLOR_PREFERENCE mismatch after restore")
                if cleanup_errors:
                    msg = "parent desktop-settings cleanup failed: " + "; ".join(cleanup_errors)
                    if probe_exc is not None:
                        raise RuntimeError(f"{msg} (while handling probe error: {probe_exc})") from probe_exc
                    raise RuntimeError(msg)

            for cid, sdk_buf in (("subtree-light-in-dark", sdk_light_in_dark), ("subtree-dark-sibling", sdk_dark_sib)):
                winui = (out_dir / f"{cid}.bgra").read_bytes()
                self.assertEqual(len(winui), frame_bytes, cid)
                worst_edge = 0
                worst_corner = 0
                for p in range(160 * 64):
                    x, y = p % 160, p // 160
                    off = max(abs(sdk_buf[p * 4 + c] - winui[p * 4 + c]) for c in range(3))
                    if (x < 25 or x >= 135) and (y < 21 or y >= 43):
                        worst_corner = max(worst_corner, off)
                    else:
                        worst_edge = max(worst_edge, off)
                dump_visual_case(
                    "test_live_light_panel_in_dark_window_matches_sdk",
                    cid,
                    sdk_buf,
                    winui,
                    160,
                    64,
                    passed=(worst_edge <= 2 and worst_corner <= 40),
                    detail=f"edge={worst_edge}/2 corner={worst_corner}/40",
                    limit=2,
                    pixel_limit_fn=lambda x, y: 40 if ((x < 25 or x >= 135) and (y < 21 or y >= 43)) else 2,
                )
                self.assertLessEqual(worst_edge, 2, f"{cid} straight edge diff={worst_edge} > 2")
                self.assertLessEqual(worst_corner, 40, f"{cid} corner diff={worst_corner} > 40")

            # Live OS accent read-back (UISettings 7 slots) + shared-tree before/during/after comparison.
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            acc = manifest.get("accents", {})
            os_accent_keys = (
                "Accent", "AccentLight1", "AccentLight2", "AccentLight3",
                "AccentDark1", "AccentDark2", "AccentDark3",
            )
            for k in os_accent_keys:
                self.assertIn(k, acc, f"missing live UISettings accent slot {k}")
            acc_csv = ",".join(acc[k] for k in os_accent_keys)
            acc_chk = subprocess.run(
                [str(res_exe), f"--check-os-accent={acc_csv}"],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(acc_chk.returncode, 0, f"live OS accent check failed ({acc_csv}): {acc_chk.stdout}{acc_chk.stderr}")
            worst_lines = [ln for ln in acc_chk.stdout.splitlines() if ln.startswith("OS_ACCENT_WORST=")]
            self.assertEqual(len(worst_lines), 1, f"missing OS_ACCENT_WORST in {acc_chk.stdout!r}")
            os_accent_worst = int(worst_lines[0].split("=", 1)[1])
            self.assertLessEqual(os_accent_worst, 60, f"live OS accent worst diff {os_accent_worst} > 60 ({acc_csv})")

            # Verify shared-tree before/during/after across Standard/Accent/Subtle x Normal/PointerOver/Pressed/Disabled.
            st_entry = next(c for c in manifest["cases"] if c["id"] == "shared-tree-live-mutate")
            st_meta = st_entry["theme_live_mutate"]
            self.assertTrue(st_meta["restored"], "shared-tree finally restore did not run")
            self.assertEqual((st_meta["width"], st_meta["height"]), (280, 208))
            st_bytes = 280 * 208 * 4
            sdk_st = subprocess.check_output(
                [str(res_exe), f"--live-shared-tree={acc_csv}"],
                stdin=subprocess.DEVNULL,
            )
            self.assertEqual(len(sdk_st), 3 * st_bytes)
            win_before = (out_dir / st_meta["before"]).read_bytes()
            win_during = (out_dir / st_meta["during"]).read_bytes()
            win_after = (out_dir / st_meta["after"]).read_bytes()
            self.assertEqual(win_before, win_after, "WinUI shared tree did not restore identically after theme+accent revert")

            # Check interior center of every 60x24 button cell (2 panels x 3 styles x 4 states) across before/during/after.
            for phase_idx, (phase_name, win_buf) in enumerate((("before", win_before), ("during", win_during), ("after", win_after))):
                sdk_buf = sdk_st[phase_idx * st_bytes : (phase_idx + 1) * st_bytes]
                phase_worst = 0
                for pi, panel_y in enumerate((8, 108)):
                    for row in range(3):
                        for col in range(4):
                            cx = 12 + col * 64 + 30
                            cy = panel_y + 4 + row * 28 + 12
                            p = (cy * 280 + cx) * 4
                            off = max(abs(sdk_buf[p + c] - win_buf[p + c]) for c in range(3))
                            if off > phase_worst:
                                phase_worst = off
                dump_visual_case(
                    "test_live_light_panel_in_dark_window_matches_sdk",
                    f"shared-tree-{phase_name}",
                    sdk_buf,
                    win_buf,
                    280,
                    208,
                    passed=(phase_worst <= 6),
                    detail=f"center_worst={phase_worst}/6",
                    limit=6,
                )
                for pi, panel_y in enumerate((8, 108)):
                    for row in range(3):
                        for col in range(4):
                            cx = 12 + col * 64 + 30
                            cy = panel_y + 4 + row * 28 + 12
                            p = (cy * 280 + cx) * 4
                            off = max(abs(sdk_buf[p + c] - win_buf[p + c]) for c in range(3))
                            self.assertLessEqual(
                                off, 6,
                                f"shared-tree {phase_name} panel={pi} style={row} state={col} center diff={off} > 6 "
                                f"(sdk={sdk_buf[p:p+3].hex()} winui={win_buf[p:p+3].hex()})",
                            )
                # Untouched sibling panelB must be identical between before and during in WinUI too.
                if phase_name == "during":
                    for y in range(108, 200):
                        row_off = y * 280 * 4
                        self.assertEqual(
                            win_before[row_off : row_off + 280 * 4],
                            win_during[row_off : row_off + 280 * 4],
                            f"untouched sibling panelB changed at y={y} during panelA mutation",
                        )

            # Live verification of all 4 built-in Windows contrast presets (hcblack, hcwhite, hc1, hc2).
            self.assertIn("high_contrast", manifest)
            self.assertIn("high_contrast_scheme", manifest)
            hc_entry = next(c for c in manifest["cases"] if c["id"] == "high-contrast-live-presets")
            hc_meta = hc_entry["high_contrast_live_presets"]
            self.assertTrue(hc_meta["restored"], "high-contrast finally restore did not restore original state")
            presets = hc_meta["presets"]
            self.assertEqual([p["name"] for p in presets], ["hcblack", "hcwhite", "hc1", "hc2"])
            hc_slot_order = (
                "Window", "WindowText", "ButtonFace", "ButtonText",
                "Highlight", "HighlightText", "Hotlight", "GrayText",
            )
            hc_bytes = 280 * 104 * 4
            win_hc_images = []
            for p_rec in presets:
                pname = p_rec["name"]
                self.assertTrue(p_rec.get("file_found"), f"missing built-in contrast theme file for {pname}")
                self.assertTrue(p_rec.get("parsed"), f"failed to parse built-in contrast theme colors for {pname}")
                self.assertTrue(p_rec.get("high_contrast_active"), f"HighContrast did not activate for {pname}")
                sys_cols = p_rec["system_colors"]
                winui_cols = p_rec["winui_colors"]
                for sk in hc_slot_order:
                    self.assertIn(sk, sys_cols, f"{pname}: missing system color {sk}")
                    self.assertEqual(winui_cols.get(sk), sys_cols[sk], f"{pname}: WinUI {sk}={winui_cols.get(sk)} != sys {sys_cols[sk]}")
                hc_csv = ",".join(sys_cols[sk] for sk in hc_slot_order)
                sdk_hc = subprocess.check_output(
                    [str(res_exe), f"--live-contrast={hc_csv}"],
                    stdin=subprocess.DEVNULL,
                )
                self.assertEqual(len(sdk_hc), hc_bytes, pname)
                win_hc = (out_dir / p_rec["image"]).read_bytes()
                self.assertEqual(len(win_hc), hc_bytes, pname)
                win_hc_images.append(win_hc)
                hc_worst = 0
                for row in range(3):
                    for col in range(4):
                        cx = 12 + col * 64 + 30
                        cy = 8 + row * 28 + 12
                        p = (cy * 280 + cx) * 4
                        off = max(abs(sdk_hc[p + c] - win_hc[p + c]) for c in range(3))
                        if off > hc_worst:
                            hc_worst = off
                dump_visual_case(
                    "test_live_light_panel_in_dark_window_matches_sdk",
                    f"contrast-{pname}",
                    sdk_hc,
                    win_hc,
                    280,
                    104,
                    passed=(hc_worst <= 6),
                    detail=f"center_worst={hc_worst}/6",
                    limit=6,
                )
                for row in range(3):
                    for col in range(4):
                        cx = 12 + col * 64 + 30
                        cy = 8 + row * 28 + 12
                        p = (cy * 280 + cx) * 4
                        off = max(abs(sdk_hc[p + c] - win_hc[p + c]) for c in range(3))
                        self.assertLessEqual(
                            off, 6,
                            f"contrast preset {pname} style={row} state={col} center diff={off} > 6 "
                            f"(sdk={sdk_hc[p:p+3].hex()} winui={win_hc[p:p+3].hex()})",
                        )
            self.assertEqual(len(set(win_hc_images)), 4, "all 4 built-in contrast presets must render distinct WinUI images")

            # Live 1,000-color Windows accent derivation corpus comparison (reference/ -> AccentPalette vs ui/accent.c).
            ac_entry = next(c for c in manifest["cases"] if c["id"] == "accent-corpus-live")
            ac_meta = ac_entry["accent_corpus_live"]
            self.assertTrue(ac_meta.get("restored"), f"accent corpus probe did not restore user preference: {ac_meta}")
            self.assertTrue(ac_meta.get("ok"), f"accent corpus probe failed: {ac_meta}")
            self.assertEqual(ac_meta.get("count"), 1000)
            win_lines = (out_dir / ac_meta["file"]).read_text(encoding="utf-8").splitlines()
            self.assertEqual(len(win_lines), 1000)

            # Pass the 1,000 Windows-normalized base colors (AccentPalette[3]) into astra_accent_derive so both
            # Windows and ui/accent.c derive the 6 shades from the exact same base color.
            bases_file = Path(build_tmp) / "win_bases.txt"
            bases_file.write_text("\n".join(ln.split()[1] for ln in win_lines) + "\n", encoding="utf-8")
            sdk_res = subprocess.run(
                [str(res_exe), f"--derive-corpus={bases_file}"],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(sdk_res.returncode, 0, sdk_res.stdout + sdk_res.stderr)
            sdk_lines = [ln for ln in sdk_res.stdout.splitlines() if ln.startswith("DERIVE ")]
            self.assertEqual(len(sdk_lines), 1000)

            worst_ch = 0
            worst_info = ""
            sum_ch = 0
            sample_rows = []
            for idx, (ln, sln) in enumerate(zip(win_lines, sdk_lines)):
                toks = ln.split()
                req_base = int(toks[0], 16)
                win_base = int(toks[1], 16)
                win_shades = [int(t, 16) for t in toks[2:8]]
                svals = [int(x) for x in sln.split()[1:]]
                self.assertEqual(svals[0], win_base, f"row {idx}: SDK base {svals[0]:06X} != {win_base:06X}")
                sdk_shades = svals[1:7]
                row_max = 0
                for si in range(6):
                    w_rgb = win_shades[si]
                    s_rgb = sdk_shades[si]
                    d = max(abs(((w_rgb >> sh) & 0xFF) - ((s_rgb >> sh) & 0xFF)) for sh in (0, 8, 16))
                    sum_ch += d
                    if d > row_max:
                        row_max = d
                    if d > worst_ch:
                        worst_ch = d
                        worst_info = f"req=#{req_base:06X} win_base=#{win_base:06X} shade={si} sdk=#{s_rgb:06X} win=#{w_rgb:06X} diff={d}"
                if idx < 8 or req_base == 0xFBFA07:
                    w_hex = ",".join(f"{x:06X}" for x in win_shades)
                    s_hex = ",".join(f"{x:06X}" for x in sdk_shades)
                    sample_rows.append(f"  req={req_base:06X} win_base={win_base:06X} max={row_max} win=[{w_hex}] sdk=[{s_hex}]")
            # Verify all 1,000 Windows-derived families (6,000 shades) agree with ui/accent.c within the documented HSL
            # bounds (mean <= 25/255 across all 6,000 shades; max <= 130/255 accounting for Windows's own hue-clipping
            # in AccentPalette[3] on extreme neon inputs like #97FE26 -> #008C00 while L3 retains #94FF27).
            mean_ch = sum_ch / 6000.0
            self.assertLessEqual(
                worst_ch, 130,
                f"1000-color Windows accent corpus worst diff {worst_ch} > 130 (mean={mean_ch:.2f}; {worst_info})\n"
                + "\n".join(sample_rows),
            )
            self.assertLessEqual(
                mean_ch, 25.0,
                f"1000-color Windows accent corpus mean diff {mean_ch:.2f} > 25.0 ({worst_info})",
            )

            # Also compare the caller-visible raw requested inputs (public astra_node_set_subtree_accent /
            # astra_accent_fill_palette path) directly against Windows's 6 derived shades and enforce a separate bound
            # accounting for Windows's own base contrast-clamping on extreme black/white/neon inputs.
            req_bases_file = Path(build_tmp) / "req_bases.txt"
            req_bases_file.write_text("\n".join(ln.split()[0] for ln in win_lines) + "\n", encoding="utf-8")
            req_sdk_res = subprocess.run(
                [str(res_exe), f"--derive-corpus={req_bases_file}"],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(req_sdk_res.returncode, 0, req_sdk_res.stdout + req_sdk_res.stderr)
            req_sdk_lines = [ln for ln in req_sdk_res.stdout.splitlines() if ln.startswith("DERIVE ")]
            self.assertEqual(len(req_sdk_lines), 1000)
            req_worst = 0
            req_sum = 0
            req_worst_info = ""
            ch_names = ((0, "B"), (8, "G"), (16, "R"))
            for idx, (ln, sln) in enumerate(zip(win_lines, req_sdk_lines)):
                toks = ln.split()
                req_base = int(toks[0], 16)
                win_base = int(toks[1], 16)
                win_shades = [int(t, 16) for t in toks[2:8]]
                svals = [int(x) for x in sln.split()[1:]]
                self.assertEqual(svals[0], req_base, f"raw row {idx}: SDK base {svals[0]:06X} != {req_base:06X}")
                sdk_shades = svals[1:7]
                for si in range(6):
                    best_d = -1
                    best_ch = "R"
                    best_sc = 0
                    best_wc = 0
                    for sh, cname in ch_names:
                        sc = (sdk_shades[si] >> sh) & 0xFF
                        wc = (win_shades[si] >> sh) & 0xFF
                        d = abs(wc - sc)
                        if d > best_d:
                            best_d, best_ch, best_sc, best_wc = d, cname, sc, wc
                    self.assertLessEqual(
                        best_d, 224,
                        f"raw-request accent mismatch: req=#{req_base:06X} win_base=#{win_base:06X} "
                        f"shade={si} ch={best_ch} sdk={best_sc} win={best_wc} diff={best_d} > 224 "
                        f"(sdk=#{sdk_shades[si]:06X} win=#{win_shades[si]:06X})",
                    )
                    req_sum += best_d
                    if best_d > req_worst:
                        req_worst = best_d
                        req_worst_info = (
                            f"req=#{req_base:06X} win_base=#{win_base:06X} shade={si} ch={best_ch} "
                            f"sdk={best_sc} win={best_wc} diff={best_d}"
                        )
            req_mean = req_sum / 6000.0
            self.assertLessEqual(
                req_mean, 65.0,
                f"1000-color raw-request accent corpus mean diff {req_mean:.2f} > 65.0 (worst={req_worst}; {req_worst_info})",
            )

    def test_live_text_block_paragraph_breaks_match_sdk(self):
        """D01 T01 s5: real WinUI 3 TextBlock paragraph line breaks and alignment origins match ui/text.c."""
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        test_text = _test_binary("test-text.exe")
        self.assertTrue(test_text.exists(), f"missing {test_text}; run tools/build.py first")

        para = "Fixed-point text shapes Segoe UI paragraphs with self-contained line breaks across narrow widths."
        cases = []
        specs = [
            ("tb-wrap-220-left", 220, "Left", 0),
            ("tb-wrap-220-center", 220, "Center", 1),
            ("tb-wrap-220-right", 220, "Right", 2),
            ("tb-wrap-160-left", 160, "Left", 0),
            ("tb-wrap-60-hyphen", 60, "Left", 0),
        ]
        for cid, width_px, align_name, _ in specs:
            cases.append({
                "id": cid,
                "case_group": "text",
                "control": "TextBlock",
                "theme": "Dark",
                "scale": 1.0,
                "dump_text_lines": True,
                "frame": {"width": max(width_px + 20, 260), "height": 260, "background": "#FF202020"},
                "properties": {
                    "Width": width_px,
                    "FontFamily": "Segoe UI",
                    "FontSize": 14,
                    "Text": para,
                    "TextWrapping": "Wrap",
                    "TextAlignment": align_name,
                    "HorizontalAlignment": "Left",
                    "VerticalAlignment": "Top",
                },
            })

        def find_text_lines(node):
            if node.get("TextLines"):
                return node["TextLines"]
            for ch in node.get("Children", []):
                found = find_text_lines(ch)
                if found:
                    return found
            return None

        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-text-") as build_tmp:
            exe = self._ref_exe
            cf = Path(build_tmp) / "text_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = Path(build_tmp) / "out"
            ref_run.run_reference(exe, out_dir, cases_path=cf, work_dir=build_tmp)
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            by_id = {c["id"]: c for c in manifest["cases"]}

            tf = Path(build_tmp) / "para.txt"
            tf.write_text(para, encoding="utf-8")
            win_tf = ref_run.to_win_path(tf)
            size_fx = 14 * 65536

            for cid, width_px, align_name, align_idx in specs:
                self.assertIn(cid, by_id, f"{cid}: missing from cases.json")
                layout_data = by_id[cid]["layout"]
                winui_lines = find_text_lines(layout_data)
                self.assertIsNotNone(winui_lines, f"{cid}: missing TextLines in WinUI layout dump")
                self.assertGreaterEqual(len(winui_lines), 2, f"{cid}: expected wrapped lines")

                lr = subprocess.run(
                    [str(test_text), "--layout", r"C:\Windows\Fonts\segoeui.ttf", str(size_fx), str(width_px * 65536), str(align_idx), "1", win_tf],
                    capture_output=True, text=True, stdin=subprocess.DEVNULL, check=True,
                )
                sdk_lines = []
                for line in lr.stdout.splitlines():
                    if line.startswith("LINE "):
                        toks = {kv.split("=")[0]: int(kv.split("=")[1]) for kv in line.split()[2:]}
                        sdk_lines.append(toks)

                self.assertEqual(
                    len(sdk_lines),
                    len(winui_lines),
                    f"{cid}: line count mismatch sdk={len(sdk_lines)} winui={len(winui_lines)} "
                    f"sdk_texts={[para[l['bs']:l['be']] for l in sdk_lines]} "
                    f"winui_texts={[l['Text'] for l in winui_lines]}",
                )
                for idx, (sl, wl) in enumerate(zip(sdk_lines, winui_lines)):
                    sdk_slice = para.encode("utf-8")[sl["bs"]:sl["be"]].decode("utf-8").rstrip(" ")
                    winui_slice = wl["Text"].rstrip(" ")
                    self.assertEqual(
                        sdk_slice,
                        winui_slice,
                        f"{cid} line {idx}: break mismatch sdk={sdk_slice!r} winui={winui_slice!r}",
                    )
                    sdk_x = sl["x"] / 65536.0
                    self.assertLessEqual(
                        abs(sdk_x - wl["X"]),
                        3.0,
                        f"{cid} line {idx} ({align_name}): origin mismatch sdk_x={sdk_x:.2f} winui_x={wl['X']:.2f}",
                    )

    def test_live_breaks_200_scripts_and_500_paragraphs_match_winui(self):
        """D01 T02 s3: 200 WinUI TextBox key scripts and 500 WinUI TextBlock paragraphs match ui/breaks.c + ui/text.c."""
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        test_breaks = _test_binary("test-breaks.exe")
        self.assertTrue(test_breaks.exists(), f"missing {test_breaks}; run tools/build.py first")

        base_strings = [
            "Hello world from Astra SDK",
            "alpha   beta   gamma",
            "don't can't won't it's",
            "item-123 item-456 value_789",
            "example/2026/01/file.txt",
            "Users\\Alice\\Documents\\report.pdf",
            "Caf\u00e9 naive resum\u00e9",
            "e\u0301 a\u0300 o\u0308 n\u0303",
            "one, two; three: four! five?",
            "1,234.56 + 7,890.12 = 9,124.68",
            "a b c d e f g",
            "supercalifragilisticexpialidocious",
            "camelCase PascalCase snake_case kebab-case",
            "emoji \U0001f600\ufe0f next",
            "emoji \U0001f468\u200d\U0001f469\u200d\U0001f467 end",
            "dogs' cats'",
            "prefix-123 suffix",
            "word1 word2 word3",
            "alpha beta",
            "simple test line",
        ]
        key_patterns = [
            ["R", "R", "R", "L", "L"],
            ["CR", "CR", "CL", "CR", "CL", "CL"],
            ["R", "CR", "L", "CL", "R"],
            ["CR", "CR", "CR", "CL", "CL", "CL"],
            ["R", "R", "CR", "R", "L", "CL", "L"],
            ["CR", "R", "R", "CL", "L", "CR"],
            ["L", "R", "CR", "CR", "R", "L", "CL"],
            ["CR", "CL", "CR", "CR", "CL", "R", "L"],
            ["R", "R", "R", "R", "L", "L", "L"],
            ["CR", "CR", "R", "CL", "CL", "L", "R"],
        ]
        scripts = []
        for si in range(200):
            txt = base_strings[si % len(base_strings)]
            keys = key_patterns[(si // len(base_strings)) % len(key_patterns)]
            raw_b = txt.encode("utf-8")
            start_b = 0 if (si % 3 == 0) else (len(raw_b) if (si % 3 == 1) else 0)
            scripts.append((txt, start_b, keys))

        words_pool = [
            "Astra", "SDK", "renders", "Windows", "controls", "with", "fixed-point",
            "precision", "item-123", "example/2026/01/doc", "Users\\Demo\\file",
            "Caf\u00e9", "don't", "1,234.56", "alpha", "beta", "gamma",
            "superlongunbreakabletoken123456",
        ]
        paragraphs = []
        for pi in range(500):
            wm = 1 if (pi % 10 < 7) else (2 if (pi % 10 < 9) else 0)
            wpx = 120 + (pi * 37) % 210
            spx = 12 + (pi % 4) * 2
            n_words = 4 + (pi % 7)
            parts = [words_pool[(pi * 3 + wi * 5) % len(words_pool)] for wi in range(n_words)]
            paragraphs.append((wm, wpx, spx, " ".join(parts)))

        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-breaks-") as build_tmp:
            tmp_p = Path(build_tmp)
            nav_file = tmp_p / "nav_200.txt"
            nav_file.write_text(
                "\n".join(f"{t.encode('utf-8').hex()} {sb} {','.join(ks)}" for t, sb, ks in scripts) + "\n",
                encoding="utf-8",
            )
            para_file = tmp_p / "para_500.txt"
            para_file.write_text(
                "\n".join(f"{wm} {wpx} {spx} {p.encode('utf-8').hex()}" for wm, wpx, spx, p in paragraphs) + "\n",
                encoding="utf-8",
            )
            cases = [{
                "id": "text-breaks-live-200-500",
                "case_group": "text_breaks_live_batch",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 400, "height": 200, "background": "#FF202020"},
                "nav_file": ref_run.to_win_path(nav_file),
                "para_file": ref_run.to_win_path(para_file),
            }]
            cf = tmp_p / "breaks_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = tmp_p / "out"
            ref_run.run_reference(self._ref_exe, out_dir, cases_path=cf, work_dir=build_tmp)
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            entry = next(c for c in manifest["cases"] if c["id"] == "text-breaks-live-200-500")
            meta = entry["text_breaks_live_batch"]
            self.assertEqual(meta["nav_count"], 200)
            self.assertEqual(meta["para_count"], 500)

            # Run SDK test-breaks.exe on the exact same 200 scripts and 500 paragraphs (with Segoe UI).
            sdk_nav_res = subprocess.run(
                [str(test_breaks), "--nav-scripts", ref_run.to_win_path(nav_file)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, check=True,
            )
            sdk_nav = [[int(x) for x in ln.split()[1:]] for ln in sdk_nav_res.stdout.splitlines() if ln.startswith("NAV ")]
            self.assertEqual(len(sdk_nav), 200)

            sdk_para_res = subprocess.run(
                [str(test_breaks), "--layout-batch", r"C:\Windows\Fonts\segoeui.ttf", ref_run.to_win_path(para_file)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, check=True,
            )
            sdk_paras = [ln.split()[1:] for ln in sdk_para_res.stdout.splitlines() if ln.startswith("LINES")]
            self.assertEqual(len(sdk_paras), 500)

            # Verify live WinUI 3 TextBlock exact UTF-8 (start, end) source ranges (preserving trailing spaces)
            # match SDK astra_text_layout_build across all 500 paragraphs.
            para_diffs = []
            for i, ((wm, wpx, spx, ptxt), sp, wp) in enumerate(zip(paragraphs, sdk_paras, meta["paras"])):
                if sp != wp:
                    para_diffs.append(f"p={i} wm={wm} w={wpx} sz={spx} sdk={sp} winui={wp} text={ptxt!r}")
            self.assertEqual(para_diffs[:5], [], f"{len(para_diffs)}/500 WinUI TextBlock exact-range mismatches:\n" + "\n".join(para_diffs[:10]))

            # Verify live WinUI 3 TextBox keyboard scripts match SDK astra_breaks_* across all 200 scripts.
            nav_diffs = []
            for i, ((txt, sb, ks), sn, wn) in enumerate(zip(scripts, sdk_nav, meta["nav"])):
                if sn != wn:
                    nav_diffs.append(f"s={i} keys={ks} sdk={sn} winui={wn} text={txt!r}")
            self.assertEqual(nav_diffs[:5], [], f"{len(nav_diffs)}/200 WinUI TextBox mismatches:\n" + "\n".join(nav_diffs[:10]))

    def test_live_paragraph_layout_matches_winui(self):
        """D01 T02 s4: mixed-font/size baselines, Left/Center/Right/Justify interior X, and 100 distinct trimming widths match WinUI 3."""
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        test_para = _test_binary("test-paragraph.exe")
        self.assertTrue(test_para.exists(), f"missing {test_para}; run tools/build.py first")
        segoe = Path(r"C:\Windows\Fonts\segoeui.ttf") if os.name == "nt" else Path("/mnt/c/Windows/Fonts/segoeui.ttf")
        consola = Path(r"C:\Windows\Fonts\consola.ttf") if os.name == "nt" else Path("/mnt/c/Windows/Fonts/consola.ttf")
        if not segoe.exists() or not consola.exists():
            self.skipTest("Segoe UI or Consolas not installed")

        winui_lines = []
        sdk_lines = []

        # 1) Mixed-font & mixed-size shared-baseline Inlines in both orders (Segoe UI + Consolas)
        mixed_cases = [
            (0.0, 0, 12.0, "Small", 1, 28.0, "BIG"),
            (0.0, 1, 28.0, "BIG", 0, 12.0, "Small"),
            (0.0, 0, 14.0, "Hello ", 1, 24.0, "Code"),
            (0.0, 1, 24.0, "Code ", 0, 14.0, "Hello"),
        ]
        for w, f1, sz1, t1, f2, sz2, t2 in mixed_cases:
            winui_lines.append(f"MIXED {w} {f1} {sz1} {t1.encode().hex()} {f2} {sz2} {t2.encode().hex()}")
            sdk_lines.append(
                f"M 0 0 0 {int(w * 65536)} 0 2 {f1} {int(sz1 * 65536)} {t1.encode().hex()} {f2} {int(sz2 * 65536)} {t2.encode().hex()}"
            )

        # 2) Alignment Left (0), Center (1), Right (2), Justify (3) on Consolas (non-kerned monospace -> exact 1/64 px parity)
        align_text = "alpha beta gamma delta epsilon zeta"
        for al in (0, 1, 2, 3):
            winui_lines.append(f"ALIGN {al} 152 16 {align_text.encode().hex()}")
            sdk_lines.append(f"M {al} 1 0 {152 * 65536} 0 1 1 {16 * 65536} {align_text.encode().hex()}")

        # 3) 100 distinct widths (40..238 step 2) across CharacterEllipsis (1) and WordEllipsis (2) with MaxLines=1 and MaxLines=2
        # on Consolas, plus an explicit same-width (115 px) CharacterEllipsis vs WordEllipsis pair to prove mode swap fails.
        trim_text = "Hello wonderful world of fixed point typography"
        for idx in range(100):
            tr = 1 if idx < 50 else 2
            ml = 1 if (idx % 2 == 0) else 2
            w = 40 + idx * 2
            winui_lines.append(f"TRIM {tr} {ml} {w} 16 {trim_text.encode().hex()}")
            wp = 0 if ml == 1 else 1
            sdk_lines.append(f"M 0 {wp} {tr} {w * 65536} {ml} 1 1 {16 * 65536} {trim_text.encode().hex()}")
        for tr in (1, 2):
            winui_lines.append(f"TRIM {tr} 1 115 16 {trim_text.encode().hex()}")
            sdk_lines.append(f"M 0 0 {tr} {115 * 65536} 1 1 1 {16 * 65536} {trim_text.encode().hex()}")

        build_tmp = Path(tempfile.mkdtemp(prefix="para-live-work-", dir=ref_run.host_temp_root()))
        try:
            wspec = build_tmp / "winui_para.txt"
            sspec = build_tmp / "sdk_para.txt"
            wspec.write_text("\n".join(winui_lines) + "\n", encoding="utf-8")
            sspec.write_text("\n".join(sdk_lines) + "\n", encoding="utf-8")

            sr = subprocess.run(
                [str(test_para), "--probe", ref_run.to_win_path(sspec),
                 r"C:\Windows\Fonts\segoeui.ttf", r"C:\Windows\Fonts\consola.ttf"],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
            )
            self.assertEqual(sr.returncode, 0, sr.stdout + sr.stderr)
            sdk_res = [ln for ln in sr.stdout.splitlines() if ln.startswith("RES ")]
            self.assertEqual(len(sdk_res), len(sdk_lines))

            cases = [{
                "id": "paragraph-live-batch",
                "case_group": "paragraph_live_batch",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 520, "height": 260, "background": "#FF202020"},
                "para_file": ref_run.to_win_path(wspec),
            }]
            cf = build_tmp / "para_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = build_tmp / "out"
            ref_run.run_reference(self._ref_exe, out_dir, cases_path=cf, work_dir=build_tmp)
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            entry = next(c for c in manifest["cases"] if c["id"] == "paragraph-live-batch")
            meta = entry["paragraph_live_batch"]

            self.assertEqual(len(meta["mixed"]), len(mixed_cases))
            self.assertEqual(len(meta["align"]), 4)
            self.assertEqual(len(meta["trim"]), 102)

            # Verify mixed-font/size shared-baseline pairs match WinUI in BOTH orders:
            # WinUI TextPointer.GetCharacterRect reports the unified line box for every character on the line,
            # and SDK places every glyph across both runs on the exact same shared baseline (ln.y + ln.baseline).
            # Independent SFNT ascent reader so mixed-run baseline is verified against font metrics (catching common +1 px shift).
            font_paths = (segoe, consola)
            for i in range(0, len(mixed_cases), 2):
                ma, mb = meta["mixed"][i], meta["mixed"][i + 1]
                self.assertEqual(ma["line_count"], 1)
                self.assertEqual(mb["line_count"], 1)
                self.assertAlmostEqual(ma["height"], mb["height"], delta=1.5)
                self.assertAlmostEqual(ma["r1_top"], ma["r2_top"], delta=0.5, msg=f"mixed[{i}] runs split vertically: {ma}")
                self.assertAlmostEqual(ma["r1_bot"], ma["r2_bot"], delta=0.5, msg=f"mixed[{i}] runs split vertically: {ma}")
                self.assertAlmostEqual(mb["r1_top"], mb["r2_top"], delta=0.5, msg=f"mixed[{i+1}] runs split vertically: {mb}")
                self.assertAlmostEqual(mb["r1_bot"], mb["r2_bot"], delta=0.5, msg=f"mixed[{i+1}] runs split vertically: {mb}")
                self.assertAlmostEqual(ma["r1_bot"], mb["r2_bot"], delta=1.0)
                self.assertAlmostEqual(ma["r2_bot"], mb["r1_bot"], delta=1.0)
                sdk_geom = []
                for k in (i, i + 1):
                    _, f1n, s1, _, f2n, s2, _ = mixed_cases[k]
                    exp_base = max(_sfnt_ascent_px(font_paths[f1n], s1), _sfnt_ascent_px(font_paths[f2n], s2))
                    seg = sdk_res[k].split(" | ")[1].split()
                    sdk_parts = seg[0].split(",")
                    sdk_y = int(sdk_parts[2])
                    sdk_h = int(sdk_parts[5]) / 65536.0
                    sdk_base = int(sdk_parts[6])
                    self.assertAlmostEqual(sdk_h, meta["mixed"][k]["height"], delta=2.5)
                    self.assertAlmostEqual(sdk_base / 65536.0, exp_base, delta=0.5, msg=f"mixed[{k}] baseline displaced from expected SFNT ascent")
                    run_seen = set()
                    for gt in seg[1:]:
                        _, _, gy_s, ridx_s, _ = gt[1:].split(":")
                        self.assertEqual(int(gy_s), sdk_y + sdk_base, f"mixed[{k}] glyph baseline displaced")
                        run_seen.add(int(ridx_s))
                    self.assertEqual(run_seen, {0, 1}, f"mixed[{k}] missing both runs")
                    sdk_geom.append((sdk_h, sdk_base))
                self.assertEqual(sdk_geom[0], sdk_geom[1], f"mixed[{i}] reversed order changed SDK line geometry")

            # Verify alignment line origins, widths, visible right edge, exact cluster count, and interior glyph positions
            # within 1/64 px (0.015625 px) across all 4 alignments on Consolas.
            tol = 1.0 / 64.0
            for al in range(4):
                seg = sdk_res[len(mixed_cases) + al].split(" | ")[1].split()
                sdk_l0 = seg[0].split(",")
                sdk_x = int(sdk_l0[1]) / 65536.0
                sdk_w = int(sdk_l0[3]) / 65536.0
                win_x = meta["align"][al]["x0"]
                win_w = meta["align"][al]["w0"]
                self.assertIsNotNone(win_x, f"align={al} missing raw x0 from WinUI oracle")
                self.assertIsNotNone(win_w, f"align={al} missing raw w0 from WinUI oracle")
                self.assertAlmostEqual(sdk_x, win_x, delta=tol, msg=f"align={al} x0")
                self.assertAlmostEqual(sdk_w, win_w, delta=tol, msg=f"align={al} w0")
                self.assertAlmostEqual(sdk_x + sdk_w, win_x + win_w, delta=tol, msg=f"align={al} right edge")
                win_xs = meta["align"][al]["char_xs"]
                sdk_gs = [int(tok[1:].split(":")[1]) / 65536.0 for tok in seg[1:]]
                self.assertEqual(len(sdk_gs), len(win_xs), f"align={al} cluster count mismatch")
                for ci in range(len(sdk_gs)):
                    self.assertAlmostEqual(sdk_gs[ci], win_xs[ci], delta=tol, msg=f"align={al} ci={ci}")

            # Verify 100 distinct trimming widths agree EXACTLY with WinUI on trimmed state and visible prefix
            # (both trimmed and untrimmed), plus same-width (115 px) CharacterEllipsis vs WordEllipsis divergence.
            for idx in range(100):
                sdk_l_parts = sdk_res[len(mixed_cases) + 4 + idx].split(" | ")[1:]
                sdk_trimmed = any(int(p.split()[0].split(",")[7]) == 1 for p in sdk_l_parts)
                sdk_last_glyphs = sdk_l_parts[-1].split()[1:]
                sdk_vis_chars = sum(1 for gt in sdk_last_glyphs if int(gt[1:].split(":")[4]) == 0)
                sdk_total_vis_chars = sum(
                    sum(1 for gt in p.split()[1:] if int(gt[1:].split(":")[4]) == 0) for p in sdk_l_parts
                )
                winui_trimmed = bool(meta["trim"][idx]["trimmed"])
                winui_vis_chars = int(meta["trim"][idx]["vis_chars"])
                winui_total_vis_chars = int(meta["trim"][idx]["total_vis_chars"])
                self.assertEqual(sdk_trimmed, winui_trimmed, f"trim idx={idx} state mismatch")
                self.assertEqual(len(sdk_l_parts), int(meta["trim"][idx]["line_count"]), f"trim idx={idx} line count mismatch")
                self.assertEqual(
                    sdk_vis_chars,
                    winui_vis_chars,
                    f"trim idx={idx} visible prefix mismatch sdk={sdk_vis_chars} winui={winui_vis_chars}",
                )
                self.assertEqual(
                    sdk_total_vis_chars,
                    winui_total_vis_chars,
                    f"trim idx={idx} total visible chars mismatch sdk={sdk_total_vis_chars} winui={winui_total_vis_chars}",
                )
            # Same-width (115 px) CharEllipsis (idx 100) vs WordEllipsis (idx 101) MUST differ in both SDK and WinUI.
            c115_sdk = sum(1 for gt in sdk_res[len(mixed_cases) + 4 + 100].split(" | ")[-1].split()[1:] if int(gt[1:].split(":")[4]) == 0)
            w115_sdk = sum(1 for gt in sdk_res[len(mixed_cases) + 4 + 101].split(" | ")[-1].split()[1:] if int(gt[1:].split(":")[4]) == 0)
            c115_win = int(meta["trim"][100]["vis_chars"])
            w115_win = int(meta["trim"][101]["vis_chars"])
            self.assertNotEqual(c115_sdk, w115_sdk, f"SDK CharEllipsis and WordEllipsis did not differ at 115 px ({c115_sdk} == {w115_sdk})")
            self.assertNotEqual(c115_win, w115_win, f"WinUI CharEllipsis and WordEllipsis did not differ at 115 px ({c115_win} == {w115_win})")
        finally:
            shutil.rmtree(build_tmp, ignore_errors=True)

    def test_live_text_scale_layout_matches_winui(self):
        """D07 T01 s3: production C text scaling (100%..225%) matches live WinUI TextBlock line counts, widths, char X, and heights."""
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        test_para = _test_binary("test-paragraph.exe")
        self.assertTrue(test_para.exists(), f"missing {test_para}; run tools/build.py first")
        consola = Path(r"C:\Windows\Fonts\consola.ttf") if os.name == "nt" else Path("/mnt/c/Windows/Fonts/consola.ttf")
        segoe = Path(r"C:\Windows\Fonts\segoeui.ttf") if os.name == "nt" else Path("/mnt/c/Windows/Fonts/segoeui.ttf")
        if not consola.exists() or not segoe.exists():
            self.skipTest("Segoe UI or Consolas not installed")

        base_px = 14
        base_fx = base_px * 65536
        scales = (100, 125, 150, 175, 225)
        sample = "System appearance scales text cleanly from one hundred to two hundred twenty five percent"
        sample_hex = sample.encode().hex()
        short_a = "Hello "
        short_b = "World"
        winui_lines = []
        sdk_lines = []
        # 1) Wrapped ALIGN cases at 100%..225%: SDK receives UNSCALED base_fx + pct via 'MS <pct>' so production
        #    astra_paragraph_apply_text_scale computes the scaled font size in C.
        for pct in scales:
            scaled_f = base_px * pct / 100.0
            winui_lines.append(f"ALIGN 0 220 {scaled_f:.6f} {sample_hex}")
            sdk_lines.append(f"MS {pct} 0 1 0 {220 * 65536} 0 1 1 {base_fx} {sample_hex}")
        # 2) Unbounded single-line MIXED cases at 100%..225% to verify exact line box height and baseline parity.
        for pct in scales:
            scaled_f = base_px * pct / 100.0
            winui_lines.append(f"MIXED 0.0 1 {scaled_f:.6f} {short_a.encode().hex()} 1 {scaled_f:.6f} {short_b.encode().hex()}")
            sdk_lines.append(
                f"MS {pct} 0 0 0 0 0 2 1 {base_fx} {short_a.encode().hex()} 1 {base_fx} {short_b.encode().hex()}"
            )
        # 3) Planted wrong-scaling case: production C at 175% compared against WinUI 150% must diverge strictly.
        sdk_lines.append(f"MS 175 0 0 0 0 0 2 1 {base_fx} {short_a.encode().hex()} 1 {base_fx} {short_b.encode().hex()}")

        build_tmp = Path(tempfile.mkdtemp(prefix="text-scale-live-", dir=ref_run.host_temp_root()))
        try:
            wspec = build_tmp / "winui_scale.txt"
            sspec = build_tmp / "sdk_scale.txt"
            wspec.write_text("\n".join(winui_lines) + "\n", encoding="utf-8")
            sspec.write_text("\n".join(sdk_lines) + "\n", encoding="utf-8")

            sr = subprocess.run(
                [str(test_para), "--probe", ref_run.to_win_path(sspec),
                 r"C:\Windows\Fonts\segoeui.ttf", r"C:\Windows\Fonts\consola.ttf"],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
            )
            self.assertEqual(sr.returncode, 0, sr.stdout + sr.stderr)
            sdk_res = [ln for ln in sr.stdout.splitlines() if ln.startswith("RES ")]
            self.assertEqual(len(sdk_res), len(sdk_lines))

            cases = [{
                "id": "text-scale-live-batch",
                "case_group": "paragraph_live_batch",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 320, "height": 420, "background": "#FF202020"},
                "para_file": ref_run.to_win_path(wspec),
            }]
            cf = build_tmp / "scale_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = build_tmp / "out"
            ref_run.run_reference(self._ref_exe, out_dir, cases_path=cf, work_dir=build_tmp)
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            entry = next(c for c in manifest["cases"] if c["id"] == "text-scale-live-batch")
            align_meta = entry["paragraph_live_batch"]["align"]
            mixed_meta = entry["paragraph_live_batch"]["mixed"]
            self.assertEqual(len(align_meta), len(scales))
            self.assertEqual(len(mixed_meta), len(scales))

            def verify_scale_case(pct_val, sdk_align_row, win_align_row, sdk_mixed_row, win_mixed_row):
                # Check wrapped ALIGN line_count, first-line origin x0, width w0, char X positions,
                # every wrapped line's rectangle (x, y, w, h), and every wrapped line's baseline against live WinUI.
                aparts = sdk_align_row.split(" | ")
                a_hdr = aparts[0].split()
                sdk_lc = int(a_hdr[1])
                win_lc = int(win_align_row["line_count"])
                self.assertEqual(sdk_lc, win_lc, f"scale {pct_val}% line_count mismatch: sdk={sdk_lc} winui={win_lc}")
                a_seg0 = aparts[1].split()
                line0_fields = a_seg0[0].split(",")
                sdk_x0 = int(line0_fields[1]) / 65536.0
                sdk_w0 = int(line0_fields[3]) / 65536.0
                win_x0 = float(win_align_row["x0"])
                win_w0 = float(win_align_row["w0"])
                self.assertAlmostEqual(sdk_x0, win_x0, delta=1.0, msg=f"scale {pct_val}% x0 mismatch: sdk={sdk_x0} winui={win_x0}")
                self.assertAlmostEqual(sdk_w0, win_w0, delta=2.0, msg=f"scale {pct_val}% w0 mismatch: sdk={sdk_w0} winui={win_w0}")
                win_xs = win_align_row["char_xs"]
                sdk_gs = [int(tok[1:].split(":")[1]) / 65536.0 for tok in a_seg0[1:]]
                self.assertEqual(len(sdk_gs), len(win_xs), f"scale {pct_val}% char_xs count mismatch: sdk={len(sdk_gs)} winui={len(win_xs)}")
                for ci in range(len(sdk_gs)):
                    self.assertAlmostEqual(
                        sdk_gs[ci],
                        float(win_xs[ci]),
                        delta=2.0,
                        msg=f"scale {pct_val}% char_xs[{ci}] mismatch: sdk={sdk_gs[ci]} winui={win_xs[ci]}",
                    )
                win_lines = win_align_row["lines"]
                win_base_off = float(win_align_row["baseline_offset"])
                self.assertEqual(len(aparts) - 1, len(win_lines), f"scale {pct_val}% wrapped line boxes count mismatch")
                for li, wbox in enumerate(win_lines):
                    l_seg = aparts[1 + li].split()
                    lf = l_seg[0].split(",")
                    lx = int(lf[1]) / 65536.0
                    ly_raw = int(lf[2])
                    ly = ly_raw / 65536.0
                    lw = int(lf[3]) / 65536.0
                    lh = int(lf[5]) / 65536.0
                    lbase_raw = int(lf[6])
                    lbase = lbase_raw / 65536.0
                    self.assertAlmostEqual(lx, float(wbox["x"]), delta=1.5, msg=f"scale {pct_val}% line[{li}].x")
                    self.assertAlmostEqual(ly, float(wbox["y"]), delta=2.5, msg=f"scale {pct_val}% line[{li}].y")
                    self.assertAlmostEqual(lw, float(wbox["w"]), delta=2.5, msg=f"scale {pct_val}% line[{li}].w")
                    self.assertAlmostEqual(lh, float(wbox["h"]), delta=2.5, msg=f"scale {pct_val}% line[{li}].h")
                    self.assertAlmostEqual(ly + lbase, float(wbox["y"]) + win_base_off, delta=2.5, msg=f"scale {pct_val}% line[{li}] baseline")
                    w_lxs = wbox["char_xs"]
                    sdk_lgs = [int(tok[1:].split(":")[1]) / 65536.0 for tok in l_seg[1:]]
                    self.assertEqual(len(sdk_lgs), len(w_lxs), f"scale {pct_val}% line[{li}] char_xs count mismatch")
                    for ci, gx in enumerate(sdk_lgs):
                        self.assertAlmostEqual(
                            gx,
                            float(w_lxs[ci]),
                            delta=2.0,
                            msg=f"scale {pct_val}% line[{li}] char_xs[{ci}] mismatch: sdk={gx} winui={w_lxs[ci]}",
                        )
                    for gt in l_seg[1:]:
                        _, _, gy_s, _, _ = gt[1:].split(":")
                        self.assertEqual(int(gy_s), ly_raw + lbase_raw, f"scale {pct_val}% line[{li}] glyph baseline displaced")

                # Check MIXED single-line box height and real WinUI BaselineOffset plus glyph baseline alignment.
                m_parts = sdk_mixed_row.split(" | ")
                m_hdr = m_parts[0].split()
                sdk_h = int(m_hdr[3]) / 65536.0
                win_h = float(win_mixed_row["height"])
                win_m_base = float(win_mixed_row["baseline_offset"])
                self.assertEqual(int(m_hdr[1]), int(win_mixed_row["line_count"]))
                self.assertAlmostEqual(sdk_h, win_h, delta=2.0, msg=f"scale {pct_val}% height mismatch: sdk={sdk_h} winui={win_h}")
                m_seg = m_parts[1].split()
                m_fields = m_seg[0].split(",")
                sdk_y = int(m_fields[2])
                sdk_base = int(m_fields[6])
                self.assertAlmostEqual(
                    sdk_base / 65536.0,
                    win_m_base,
                    delta=1.5,
                    msg=f"scale {pct_val}% WinUI baseline_offset mismatch: sdk={sdk_base / 65536.0} winui={win_m_base}",
                )
                for gt in m_seg[1:]:
                    _, _, gy_s, _, _ = gt[1:].split(":")
                    self.assertEqual(int(gy_s), sdk_y + sdk_base, f"scale {pct_val}% glyph baseline displaced")

            for idx, pct in enumerate(scales):
                verify_scale_case(pct, sdk_res[idx], align_meta[idx], sdk_res[len(scales) + idx], mixed_meta[idx])

            # Planted failures exercised directly through verify_scale_case:
            # 1) Wrong scaling (production C at 175% vs WinUI 150%) must be rejected.
            with self.assertRaises(AssertionError):
                verify_scale_case(150, sdk_res[2], align_meta[2], sdk_res[-1], mixed_meta[2])
            # 2) Displaced baseline (+4 px on MIXED baseline_offset) must be rejected by the same acceptance check.
            bad_base_mixed = dict(mixed_meta[2], baseline_offset=float(mixed_meta[2]["baseline_offset"]) + 4.0)
            with self.assertRaises(AssertionError):
                verify_scale_case(150, sdk_res[2], align_meta[2], sdk_res[len(scales) + 2], bad_base_mixed)
            # 3) Displaced wrapped line rectangle (+4 px on line[1].y) must be rejected by the same acceptance check.
            bad_lines = [dict(b) for b in align_meta[2]["lines"]]
            bad_lines[1]["y"] = float(bad_lines[1]["y"]) + 4.0
            bad_rect_align = dict(align_meta[2], lines=bad_lines)
            with self.assertRaises(AssertionError):
                verify_scale_case(150, sdk_res[2], bad_rect_align, sdk_res[len(scales) + 2], mixed_meta[2])
            # 4) Displaced non-first-line character X (+8 px on line[1].char_xs[0]) must be rejected by the same check.
            bad_char_lines = [dict(b, char_xs=list(b["char_xs"])) for b in align_meta[2]["lines"]]
            bad_char_lines[1]["char_xs"][0] = float(bad_char_lines[1]["char_xs"][0]) + 8.0
            bad_char_align = dict(align_meta[2], lines=bad_char_lines)
            with self.assertRaises(AssertionError):
                verify_scale_case(150, sdk_res[2], bad_char_align, sdk_res[len(scales) + 2], mixed_meta[2])
        finally:
            shutil.rmtree(build_tmp, ignore_errors=True)

    def test_live_caret_hit_test_and_selection_match_winui(self):
        """D01 T02 s5: real WinUI 3 caret positions (200 strings), pixel-by-pixel hit test, key scripts, and selection rects."""
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        test_caret = _test_binary("test-caret.exe")
        if not test_caret.exists():
            self.fail(f"missing {test_caret}; build test-caret first")

        winui_lines = []
        sdk_lines = []

        # 1) 200 distinct strings for caret position comparison (single-line, wrapped, punctuation, digits, Unicode)
        caret_strings = []
        for i in range(200):
            if i % 5 == 0:
                s = f"Line {i:03d} alpha beta gamma"
            elif i % 5 == 1:
                s = f"Word_{i:03d}: {i * 7 + 13} units!"
            elif i % 5 == 2:
                s = f"Item-{i:03d} cafe\u00E9 naive"
            elif i % 5 == 3:
                s = f"Case {i:03d}   spaced   text"
            else:
                s = f"Short{i:03d}"
            caret_strings.append(s)
            w = 140 if (i % 4 == 0) else 0
            hx = s.encode("utf-8").hex()
            winui_lines.append(f"CARET {w} 16 {hx}")
            sdk_lines.append(f"C {w * 65536} {16 * 65536} {hx}")

        # 2) Pixel-by-pixel hit test across a line (every 1 px)
        hit_text = "Hello wonderful world"
        winui_lines.append(f"HIT 0 16 1 {hit_text.encode('utf-8').hex()}")
        sdk_lines.append(f"H 0 {16 * 65536} {65536} {hit_text.encode('utf-8').hex()}")

        # 2b) Soft-wrap boundary Leading vs Trailing affinity (both Forward and Backward at wrap boundary)
        wrap_text = "alpha beta gamma delta"
        wrap_off = 11  # start of "gamma" after soft wrap at width 120
        winui_lines.append(f"WRAP 120 16 {wrap_off} {wrap_text.encode('utf-8').hex()}")
        sdk_lines.append(f"W {120 * 65536} {16 * 65536} {wrap_off} {wrap_text.encode('utf-8').hex()}")

        # 3) Multi-line selection rectangles (wrapped, reversed, multi-paragraph, empty middle line, trailing spaces, next-line-start end)
        sel_cases = [
            (120, "alpha beta gamma delta epsilon", 3, 22),
            (120, "alpha beta gamma delta epsilon", 22, 3),  # reversed endpoints
            (0, "first line\nsecond line\nthird line", 4, 26),
            (0, "abc\n\ndef", 1, 7),  # empty middle line
            (0, "alpha   \nbeta", 0, 8),  # trailing spaces
            (0, "abc\n\ndef", 0, 4),  # ending exactly at next line start
        ]
        for w, stxt, a, b in sel_cases:
            hx = stxt.encode("utf-8").hex()
            winui_lines.append(f"SEL {w} 16 {a} {b} {hx}")
            sdk_lines.append(f"S {w * 65536} {16 * 65536} {a} {b} {hx}")

        # 4) Recorded key scripts (character, word, line, paragraph Ctrl+Up/Down, document, page, Shift reversal, collapse, mixed-height)
        key_cases = [
            ("KEY", "K", 0, 16, 160, "alpha beta gamma", "R,R,WR,S+WR,L,E,H,DE,DH"),
            ("KEY", "K", 0, 16, 160, "hello world", "R,R,R,R,R,S+R,S+R,S+L,S+L,S+L,S+L,R"),
            ("KEY", "K", 0, 16, 160, "line one\nline two\nline three", "R,R,R,D,D,U,H,E,PD,PU,DH,DE"),
            ("KEY", "K", 0, 16, 48, "l1\nl2\nl3\nl4\nl5\nl6\nl7\nl8", "PGD,PGU,DE,DH"),
            ("MKEY", "MK", 0, 12, 160, "small line\nBIG LINE\nsmall end", "R,R,D,D,U,U"),
        ]
        for wkind, skind, w, sz, vh, ktxt, acts in key_cases:
            hx = ktxt.encode("utf-8").hex()
            winui_lines.append(f"{wkind} {w} {sz} {vh} {hx} {acts}")
            sdk_lines.append(f"{skind} {w * 65536} {sz * 65536} {vh * 65536} {hx} {acts}")

        build_tmp = Path(tempfile.mkdtemp(prefix="caret-live-work-", dir=ref_run.host_temp_root()))
        try:
            wspec = build_tmp / "winui_caret.txt"
            sspec = build_tmp / "sdk_caret.txt"
            wspec.write_text("\n".join(winui_lines) + "\n", encoding="utf-8")
            sspec.write_text("\n".join(sdk_lines) + "\n", encoding="utf-8")

            sr = subprocess.run(
                [str(test_caret), "--probe", ref_run.to_win_path(sspec),
                 r"C:\Windows\Fonts\consola.ttf", r"C:\Windows\Fonts\segoeui.ttf"],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
            )
            self.assertEqual(sr.returncode, 0, sr.stdout + sr.stderr)
            sdk_out = sr.stdout.splitlines()
            self.assertEqual(len(sdk_out), len(sdk_lines))

            cases = [{
                "id": "caret-live-batch",
                "case_group": "caret_live_batch",
                "control": "Border",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 520, "height": 260, "background": "#FF202020"},
                "para_file": ref_run.to_win_path(wspec),
            }]
            cf = build_tmp / "caret_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = build_tmp / "out"
            ref_run.run_reference(self._ref_exe, out_dir, cases_path=cf, work_dir=build_tmp)
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            entry = next(c for c in manifest["cases"] if c["id"] == "caret-live-batch")
            meta = entry["caret_live_batch"]

            self.assertEqual(len(meta["caret"]), 200)
            self.assertEqual(len(meta["hit"]), 1)
            self.assertEqual(len(meta["wrap"]), 1)
            self.assertEqual(len(meta["sel"]), len(sel_cases))
            self.assertEqual(len(meta["key"]), len(key_cases))

            # 1) Compare all 200 strings' caret X, Y, and height against real WinUI 3 RichTextBlock.
            for idx in range(200):
                sdk_toks = sdk_out[idx].split()[1:]
                w_bytes = meta["caret"][idx]["bytes"]
                w_xs = meta["caret"][idx]["xs"]
                w_ys = meta["caret"][idx]["ys"]
                w_hs = meta["caret"][idx]["hs"]
                self.assertEqual(len(sdk_toks), len(w_bytes), f"caret[{idx}] count mismatch")
                for bi, tok in enumerate(sdk_toks):
                    b_s, x_s, y_s, h_s, _ = tok.split(":")
                    self.assertEqual(int(b_s), int(w_bytes[bi]), f"caret[{idx}][{bi}] byte mismatch")
                    self.assertAlmostEqual(int(x_s) / 65536.0, float(w_xs[bi]), delta=1.0, msg=f"caret[{idx}][{bi}] x")
                    self.assertAlmostEqual(int(y_s) / 65536.0, float(w_ys[bi]), delta=2.0, msg=f"caret[{idx}][{bi}] y")
                    self.assertAlmostEqual(int(h_s) / 65536.0, float(w_hs[bi]), delta=2.0, msg=f"caret[{idx}][{bi}] h")

            # 2) Compare pixel-by-pixel hit test across the full line: exact SDK x coordinates, exact sweep length, and exact byte match at every pixel.
            sdk_hit_toks = sdk_out[200].split()[1:]
            sdk_hits = []
            for px_idx, tok in enumerate(sdk_hit_toks):
                sx_s, sb_s = tok.split(":")
                self.assertEqual(int(sx_s), px_idx * 65536, f"hit x coordinate mismatch at {px_idx}")
                sdk_hits.append(int(sb_s))
            win_hits = [int(v) for v in meta["hit"][0]["hits"]]
            self.assertEqual(len(sdk_hits), len(win_hits), f"hit sweep length mismatch sdk={len(sdk_hits)} win={len(win_hits)}")
            self.assertGreater(len(sdk_hits), 100)
            for px in range(len(sdk_hits)):
                self.assertEqual(sdk_hits[px], win_hits[px], f"pixel hit test mismatch at px={px}")

            # 2b) Compare Leading (Forward) and Trailing (Backward) affinity at the soft-wrap boundary.
            w_parts = sdk_out[201].split()
            lx_s, ly_s, ll_s = w_parts[1].split(":")
            tx_s, ty_s, tl_s = w_parts[2].split(":")
            wm = meta["wrap"][0]
            self.assertEqual(int(ll_s), 1, "soft-wrap Leading must land on line 1")
            self.assertEqual(int(tl_s), 0, "soft-wrap Trailing must land on line 0")
            self.assertAlmostEqual(int(lx_s) / 65536.0, float(wm["lx"]), delta=1.0, msg="wrap leading x")
            self.assertAlmostEqual(int(ly_s) / 65536.0, float(wm["ly"]), delta=2.0, msg="wrap leading y")
            self.assertAlmostEqual(int(tx_s) / 65536.0, float(wm["tx"]), delta=1.0, msg="wrap trailing x")
            self.assertAlmostEqual(int(ty_s) / 65536.0, float(wm["ty"]), delta=2.0, msg="wrap trailing y")

            # 3) Compare multi-line selection rectangles AND real RenderTargetBitmap painted blue pixel extent per line + SelectedText.
            for si, (_, stxt, sa, sb) in enumerate(sel_cases):
                lo_i, hi_i = min(sa, sb), max(sa, sb)
                exp_sel = stxt[lo_i:hi_i].replace("\n", "\r")
                got_sel = str(meta["sel"][si]["selected_text"]).replace("\r\n", "\r").replace("\n", "\r")
                self.assertEqual(got_sel, exp_sel, f"sel[{si}] WinUI SelectedText mismatch")
                self.assertGreater(int(meta["sel"][si]["painted_blue_px"]), 0, f"sel[{si}] WinUI painted 0 selection pixels")
                sdk_parts = sdk_out[202 + si].split()
                sdk_cnt = int(sdk_parts[1])
                w_rects = meta["sel"][si]["rects"]
                w_bands = meta["sel"][si]["painted_bands"]
                self.assertEqual(sdk_cnt, len(w_rects), f"sel[{si}] rect count mismatch")
                self.assertEqual(sdk_cnt, len(w_bands), f"sel[{si}] painted band count mismatch")
                for ri in range(sdk_cnt):
                    _, sx_s, sy_s, sw_s, sh_s = sdk_parts[2 + ri].split(":")
                    sx_f, sw_f = int(sx_s) / 65536.0, int(sw_s) / 65536.0
                    self.assertAlmostEqual(sx_f, float(w_rects[ri]["x"]), delta=1.5, msg=f"sel[{si}][{ri}] x")
                    self.assertAlmostEqual(int(sy_s) / 65536.0, float(w_rects[ri]["y"]), delta=2.5, msg=f"sel[{si}][{ri}] y")
                    self.assertAlmostEqual(sw_f, float(w_rects[ri]["w"]), delta=1.5, msg=f"sel[{si}][{ri}] w")
                    self.assertAlmostEqual(int(sh_s) / 65536.0, float(w_rects[ri]["h"]), delta=2.0, msg=f"sel[{si}][{ri}] h")
                    # Verify real painted blue pixels cover this line's horizontal extent (including trailing spaces & empty middle line).
                    self.assertGreater(int(w_bands[ri]["px"]), 0, f"sel[{si}][{ri}] WinUI painted 0 blue pixels on line")
                    self.assertAlmostEqual(float(w_bands[ri]["min_x"]), sx_f, delta=2.5, msg=f"sel[{si}][{ri}] painted min_x")
                    self.assertAlmostEqual(float(w_bands[ri]["max_x"] + 1), sx_f + sw_f, delta=3.5, msg=f"sel[{si}][{ri}] painted max_x")

            # 4) Compare recorded key scripts (anchor, active endpoint, and visual-line movement direction vs real WinUI Y).
            for ki in range(len(key_cases)):
                sdk_steps = sdk_out[202 + len(sel_cases) + ki].split()[1:]
                win_steps = meta["key"][ki]["steps"]
                self.assertEqual(len(sdk_steps), len(win_steps), f"key[{ki}] step count mismatch")
                prev_li = None
                prev_wy = None
                for sti in range(len(sdk_steps)):
                    sa_s, sb_s, li_s = sdk_steps[sti].split(":")
                    li = int(li_s)
                    wy = int(win_steps[sti]["y"])
                    self.assertEqual(int(sa_s), int(win_steps[sti]["anchor"]), f"key[{ki}][{sti}] anchor")
                    self.assertEqual(int(sb_s), int(win_steps[sti]["active"]), f"key[{ki}][{sti}] active")
                    if prev_li is not None:
                        sdk_dir = (1 if li > prev_li else (-1 if li < prev_li else 0))
                        win_dir = (1 if wy > prev_wy + 2 else (-1 if wy < prev_wy - 2 else 0))
                        self.assertEqual(sdk_dir, win_dir, f"key[{ki}][{sti}] visual line direction mismatch sdk={prev_li}->{li} win_y={prev_wy}->{wy}")
                    prev_li = li
                    prev_wy = wy
        finally:
            shutil.rmtree(build_tmp, ignore_errors=True)

    def test_live_focus_order_and_focus_visual_match_sdk(self):
        """D01 T01 s6: real WinUI 3 Tab order + keyboard focus visual (Dark/Light) and real Windows WndProc roundtrip."""
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        test_if = _test_binary("test-input-focus.exe")
        test_wi = _test_binary("test-window-input.exe")
        self.assertTrue(test_if.exists(), f"missing {test_if}; run tools/build.py first")
        self.assertTrue(test_wi.exists(), f"missing {test_wi}; run tools/build.py first")

        # 1. Real Windows WndProc -> astra_win_event_to_input -> ui/input.c end-to-end roundtrip.
        wr = subprocess.run([str(test_wi)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
        self.assertEqual(wr.returncode, 0, wr.stdout + wr.stderr)
        self.assertIn("test_window_input: ALL PASSED", wr.stdout)

        # 2. Real WinUI 3 Tab order (conflicting TabIndex, tied indices, disabled, collapsed, Once, Cycle, empty scope)
        #    compared directly against test-input-focus.exe --tab-order, plus keyboard-focused Button (Dark and Light).
        cases = [
            {
                "id": "focus-tab-main",
                "case_group": "input",
                "control": "StackPanel",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 360, "height": 220, "background": "#FF202020"},
                "properties": {"Orientation": "Vertical", "Spacing": 4, "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                "children": [
                    {"id": "tab-a", "control": "Button", "properties": {"Name": "A", "Content": "A", "TabIndex": 20, "Width": 80, "Height": 32}},
                    {"id": "tab-b", "control": "Button", "properties": {"Name": "B", "Content": "B", "TabIndex": 5, "Width": 80, "Height": 32}},
                    {"id": "tab-c", "control": "Button", "properties": {"Name": "C", "Content": "C", "TabIndex": 5, "Width": 80, "Height": 32}},
                    {"id": "tab-dis", "control": "Button", "properties": {"Name": "DIS", "Content": "DIS", "IsEnabled": False, "Width": 80, "Height": 32}},
                    {"id": "tab-col", "control": "Button", "properties": {"Name": "COL", "Content": "COL", "Visibility": "Collapsed", "Width": 80, "Height": 32}},
                ],
                "script": [
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                    {"action": "key_press", "key": "Tab", "modifiers": ["Shift"], "use_focused": True},
                    {"action": "key_press", "key": "Tab", "modifiers": ["Shift"], "use_focused": True},
                ],
            },
            {
                "id": "focus-tab-once",
                "case_group": "input",
                "control": "StackPanel",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 260, "height": 140, "background": "#FF202020"},
                "properties": {"Orientation": "Vertical", "Spacing": 4, "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                "children": [
                    {"id": "tab-x", "control": "Button", "properties": {"Name": "X", "Content": "X", "Width": 80, "Height": 32}},
                    {
                        "id": "tab-once",
                        "control": "StackPanel",
                        "properties": {"Name": "OnceBox", "TabFocusNavigation": "Once", "Orientation": "Horizontal"},
                        "children": [
                            {"id": "tab-o1", "control": "Button", "properties": {"Name": "O1", "Content": "O1", "Width": 80, "Height": 32}},
                            {"id": "tab-o2", "control": "Button", "properties": {"Name": "O2", "Content": "O2", "Width": 80, "Height": 32}},
                        ],
                    },
                    {"id": "tab-y", "control": "Button", "properties": {"Name": "Y", "Content": "Y", "Width": 80, "Height": 32}},
                ],
                "script": [
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                    {"action": "key_press", "key": "Tab", "modifiers": ["Shift"], "use_focused": True},
                    {"action": "key_press", "key": "Tab", "modifiers": ["Shift"], "use_focused": True},
                ],
            },
            {
                "id": "focus-tab-cycle",
                "case_group": "input",
                "control": "StackPanel",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 260, "height": 120, "background": "#FF202020"},
                "properties": {"Orientation": "Vertical", "Spacing": 4, "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                "children": [
                    {
                        "id": "tab-cyc",
                        "control": "StackPanel",
                        "properties": {"Name": "CycleBox", "TabFocusNavigation": "Cycle", "Orientation": "Horizontal"},
                        "children": [
                            {"id": "tab-c1", "control": "Button", "properties": {"Name": "C1", "Content": "C1", "Width": 80, "Height": 32}},
                            {"id": "tab-c2", "control": "Button", "properties": {"Name": "C2", "Content": "C2", "Width": 80, "Height": 32}},
                        ],
                    },
                    {"id": "tab-out", "control": "Button", "properties": {"Name": "OUT", "Content": "OUT", "Width": 80, "Height": 32}},
                ],
                "script": [
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                ],
            },
            {
                "id": "focus-tab-empty",
                "case_group": "input",
                "control": "StackPanel",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 200, "height": 80, "background": "#FF202020"},
                "properties": {"Orientation": "Vertical", "HorizontalAlignment": "Left", "VerticalAlignment": "Top"},
                "children": [
                    {"id": "tab-empty-dis", "control": "Button", "properties": {"Name": "DIS", "Content": "DIS", "IsEnabled": False, "Width": 80, "Height": 32}},
                ],
                "script": [
                    {"action": "key_press", "key": "Tab", "use_focused": True},
                ],
            },
            {
                "id": "focus-btn-dark-rest",
                "case_group": "input",
                "control": "Button",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 160, "height": 64, "background": "#FF202020"},
                "properties": {"Width": 120, "Height": 32, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
            },
            {
                "id": "focus-btn-dark-kbd",
                "case_group": "input",
                "control": "Button",
                "theme": "Dark",
                "scale": 1.0,
                "frame": {"width": 160, "height": 64, "background": "#FF202020"},
                "properties": {"Width": 120, "Height": 32, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                "script": [{"action": "focus"}],
            },
            {
                "id": "focus-btn-light-rest",
                "case_group": "input",
                "control": "Button",
                "theme": "Light",
                "scale": 1.0,
                "frame": {"width": 160, "height": 64, "background": "#FFF3F3F3"},
                "properties": {"Width": 120, "Height": 32, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
            },
            {
                "id": "focus-btn-light-kbd",
                "case_group": "input",
                "control": "Button",
                "theme": "Light",
                "scale": 1.0,
                "frame": {"width": 160, "height": 64, "background": "#FFF3F3F3"},
                "properties": {"Width": 120, "Height": 32, "HorizontalAlignment": "Center", "VerticalAlignment": "Center"},
                "script": [{"action": "focus"}],
            },
        ]

        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-focus-") as build_tmp:
            exe = self._ref_exe
            cf = Path(build_tmp) / "focus_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = Path(build_tmp) / "out"
            ref_run.run_reference(exe, out_dir, cases_path=cf, work_dir=build_tmp)
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            by_id = {c["id"]: c for c in manifest["cases"]}

            def sdk_tab_seq(scene_name: str) -> list[str]:
                sr = subprocess.run(
                    [str(test_if), "--tab-order", scene_name],
                    capture_output=True, text=True, stdin=subprocess.DEVNULL, check=True,
                )
                return [ln.strip() for ln in sr.stdout.splitlines() if ln.strip()]

            def exact_target_name(desc: str) -> str:
                # reference/Script.cs formats DescribeElement as "Type:Name" (or "Type" if unnamed).
                return desc.split(":", 1)[1] if ":" in desc else desc

            # 2a. Main scene (TabIndex, tie-break, disabled, collapsed): exact target-name match per step.
            sdk_main = sdk_tab_seq("main")
            winui_main = [
                exact_target_name(ev["Target"])
                for ev in by_id["focus-tab-main"]["script_log"]["Events"]
                if ev.get("Event") == "GotFocus"
            ]
            self.assertEqual(winui_main, sdk_main, f"WinUI vs SDK Tab mismatch: sdk={sdk_main} winui={winui_main}")

            # 2b. Once container scene: forward enters O1 skipping O2, backward enters O2 skipping O1.
            sdk_once = sdk_tab_seq("once")
            winui_once = [
                exact_target_name(ev["Target"])
                for ev in by_id["focus-tab-once"]["script_log"]["Events"]
                if ev.get("Event") == "GotFocus"
            ]
            self.assertEqual(winui_once, sdk_once, f"WinUI vs SDK Once mismatch: sdk={sdk_once} winui={winui_once}")

            # 2b. Cycle scene: first Tab enters C1, subsequent 3 Tabs cycle C2 -> C1 -> C2 matching SDK (never OUT).
            sdk_cycle = sdk_tab_seq("cycle")
            winui_cycle = [
                exact_target_name(ev["Target"])
                for ev in by_id["focus-tab-cycle"]["script_log"]["Events"]
                if ev.get("Event") == "GotFocus"
            ]
            self.assertEqual(winui_cycle, ["C1", *sdk_cycle], f"WinUI vs SDK Cycle mismatch: sdk={sdk_cycle} winui={winui_cycle}")
            self.assertNotIn("OUT", winui_cycle, f"Cycle container escaped to OUT: {winui_cycle}")

            # 2c. Empty/disabled-only scope: neither WinUI nor SDK focuses any control.
            sdk_empty = sdk_tab_seq("empty")
            self.assertEqual(sdk_empty, ["NONE"])
            winui_empty = [
                exact_target_name(ev["Target"])
                for ev in by_id["focus-tab-empty"]["script_log"]["Events"]
                if ev.get("Event") == "GotFocus"
            ]
            self.assertEqual(winui_empty, [], f"Empty/disabled scope unexpectedly focused: {winui_empty}")

            # Verify keyboard focus visual (Dark and Light):
            # (a) WinUI focused frame differs from unfocused frame on at least 2 distinct rows above the button
            #     (proving both outer primary ring and inner secondary ring were captured),
            # (b) SDK rendered frame matches WinUI on straight edges (within <= 4) and corners (within <= 48).
            frame_bytes = 160 * 64 * 4
            for theme in ("dark", "light"):
                rest_buf = (out_dir / f"focus-btn-{theme}-rest.bgra").read_bytes()
                kbd_buf = (out_dir / f"focus-btn-{theme}-kbd.bgra").read_bytes()
                self.assertEqual(len(rest_buf), frame_bytes)
                self.assertEqual(len(kbd_buf), frame_bytes)
                # Verify BOTH rings above the button: outer primary ring (2 rows at y=13..14) and
                # inner secondary ring (1 row at y=15, where Light #B3FFFFFF over #F3F3F3 differs by ~8).
                changed_rows = 0
                saw_bright = False
                saw_dark = False
                for y in range(12, 16):
                    row_diffs = 0
                    for x in range(40, 120):
                        off = (y * 160 + x) * 4
                        if max(abs(kbd_buf[off + c] - rest_buf[off + c]) for c in range(3)) >= 6:
                            row_diffs += 1
                            luma = (kbd_buf[off + 2] + kbd_buf[off + 1] + kbd_buf[off + 0]) // 3
                            if luma >= 245:
                                saw_bright = True
                            elif luma <= 40:
                                saw_dark = True
                    if row_diffs >= 60:
                        changed_rows += 1
                self.assertGreaterEqual(changed_rows, 3, f"{theme}: WinUI capture missing 3-row two-ring focus visual above button (changed_rows={changed_rows})")
                self.assertTrue(saw_bright and saw_dark, f"{theme}: WinUI capture missing contrasting outer+inner rings (bright={saw_bright}, dark={saw_dark})")
                # Each straight ring row of both captures against its own expected colour (reconciliation 1): the
                # unfocused rows 13 to 15 are the ground, the focused rows 13 and 14 the outer ring and row 15 the
                # inner ring, composited over the ground (FocusStrokeColorOuter / FocusStrokeColorInner).
                ground, outer, inner = ((0x20, 255, 10) if theme == "dark" else (0xF3, 26, 251))
                for y, want_kbd in ((13, outer), (14, outer), (15, inner)):
                    for x in range(40, 120):
                        off = (y * 160 + x) * 4
                        rest_px, kbd_px = rest_buf[off:off + 3], kbd_buf[off:off + 3]
                        self.assertLessEqual(max(abs(v - ground) for v in rest_px), 2,
                                             f"{theme}: unfocused row {y} x {x} is {list(rest_px)}, not the ground {ground}")
                        self.assertLessEqual(max(abs(v - want_kbd) for v in kbd_px), 4,
                                             f"{theme}: focused row {y} x {x} is {list(kbd_px)}, not {want_kbd}")

                sdk_path = Path(build_tmp) / f"sdk_focus_{theme}.bgra"
                subprocess.run(
                    [str(test_if), "--render-focus", theme, ref_run.to_win_path(sdk_path)],
                    capture_output=True, text=True, stdin=subprocess.DEVNULL, check=True,
                )
                sdk_buf = sdk_path.read_bytes()
                self.assertEqual(len(sdk_buf), frame_bytes)
                worst_edge = 0
                worst_corner = 0
                for p in range(160 * 64):
                    x, y = p % 160, p // 160
                    off = max(abs(sdk_buf[p * 4 + c] - kbd_buf[p * 4 + c]) for c in range(3))
                    if (x < 28 or x >= 132) and (y < 24 or y >= 40):
                        worst_corner = max(worst_corner, off)
                    else:
                        worst_edge = max(worst_edge, off)
                dump_visual_case(
                    "test_live_focus_order_and_focus_visual_match_sdk",
                    f"focus-{theme}",
                    sdk_buf,
                    kbd_buf,
                    160,
                    64,
                    passed=(worst_edge <= 4 and worst_corner <= 48),
                    detail=f"edge={worst_edge}/4 corner={worst_corner}/48",
                    limit=4,
                    pixel_limit_fn=lambda x, y: 48 if ((x < 28 or x >= 132) and (y < 24 or y >= 40)) else 4,
                )
                self.assertLessEqual(worst_edge, 4, f"{theme} focus visual straight edge diff={worst_edge} > 4")
                self.assertLessEqual(worst_corner, 48, f"{theme} focus visual corner diff={worst_corner} > 48")

    def test_live_mica_backdrop_shows_through_the_window_and_falls_back(self):
        """D01 T01 s12: a window asking for Mica through its frame's material regions gets it from Windows (the screen
        under its see-through client is not the magenta fallback), and once transparency is off the host clears the
        backdrop and the fallback colour shows."""
        exe = _test_binary("test-backdrop.exe")
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
        if res.returncode == 77:
            self.skipTest(res.stdout.strip())
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test_backdrop: ALL PASSED", res.stdout)

    def test_live_theme_shadow_elevations_match_sdk(self):
        """D01 T01 s12: real WinUI 3 ThemeShadow at Z 4, 16, 32 and 128 in Light and Dark (plus Z 2 and 8 in Light,
        and CornerRadius=8 at Z=32), and ui/shadow.c for the same 200 by 120 caster, agree within
        3 of 255 on the four centre lines and rounded corner diagonal leaving the caster."""
        sys.path.insert(0, str(ROOT / "reference"))
        try:
            import run as ref_run
        finally:
            sys.path.pop(0)
        shots = _test_binary("test-shadow-material.exe")
        self.assertTrue(shots.exists(), f"missing {shots}; run tools/build.py first")
        fw, fh, cw, ch = 400, 360, 200, 120
        cases, wanted = [], []
        # Cover all 6 required elevations (2, 4, 8, 16, 32, 128), both Light and Dark themes, and rounded corners
        # (CornerRadius=8 on Z=32 Light and Dark, whose centre lines still test straight edges 52-92 px from corners).
        specs = (
            (2, "Light", 0), (4, "Light", 0), (8, "Light", 0), (16, "Light", 0), (32, "Light", 8), (128, "Light", 0),
            (4, "Dark", 0), (16, "Dark", 0), (32, "Dark", 8), (128, "Dark", 0),
        )
        for z, theme, rad in specs:
            ground = "#FFF3F3F3" if theme == "Light" else "#FF202020"
            cid = f"shadow-z{z}-r{rad}-{theme.lower()}"
            wanted.append((cid, z, theme, rad))
            props = {
                "Width": cw, "Height": ch, "Background": "#FF808080",
                "HorizontalAlignment": "Center", "VerticalAlignment": "Center",
                "Shadow": "ThemeShadow", "TranslationZ": z,
            }
            if rad > 0:
                props["CornerRadius"] = rad
            cases.append({
                "id": cid, "case_group": "shadow", "control": "Grid", "theme": theme, "scale": 1.0,
                "frame": {"width": fw, "height": fh, "background": ground},
                "properties": {"Width": fw, "Height": fh},
                "children": [{"id": f"{cid}-caster", "control": "Border", "properties": props}],
            })
        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-shadow-") as tmp:
            exe = self._ref_exe
            cf = Path(tmp) / "shadow_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = Path(tmp) / "out"
            ref_run.run_reference(exe, out_dir, cases_path=cf, work_dir=tmp)
            report, worst = [], 0
            for cid, z, theme, rad in wanted:
                winui = (out_dir / f"{cid}.bgra").read_bytes()
                self.assertEqual(len(winui), fw * fh * 4, cid)
                cmd = [str(shots), "--shadow-dump", str(z), "100", "1" if theme == "Dark" else "0"]
                if rad > 0:
                    cmd.append(str(rad))
                res = subprocess.run(cmd, capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=120, check=True)
                sdk = {ln.split()[0]: [int(v) for v in ln.split()[1:]] for ln in res.stdout.splitlines() if ln}
                x0, y0 = (fw - cw) // 2, (fh - ch) // 2
                x1, y1, mx, my = x0 + cw, y0 + ch, x0 + cw // 2, y0 + ch // 2

                def px(x, y):
                    return winui[(y * fw + x) * 4]  # blue channel of BGRA

                lines = {
                    "right": [px(x, my) for x in range(x1, fw)],
                    "left": [px(x, my) for x in range(x0 - 1, -1, -1)],
                    "bottom": [px(mx, y) for y in range(y1, fh)],
                    "top": [px(mx, y) for y in range(y0 - 1, -1, -1)],
                }
                if rad > 0:
                    lines["corner"] = [px(x1 + d, y1 + d) for d in range(40)]
                case_worst = 0
                for name, got in lines.items():
                    ours = sdk[name][:len(got)]
                    self.assertEqual(len(ours), len(got), f"{cid} {name} SDK dump truncated ({len(ours)} < {len(got)})")
                    diff = max(abs(a - b) for a, b in zip(got, ours))
                    case_worst = max(case_worst, diff)
                    report.append(f"{cid} {name} diff={diff}\n  winui={got[:24]}\n  sdk  ={ours[:24]}")
                worst = max(worst, case_worst)
            self.assertLessEqual(worst, 3, "ThemeShadow centre lines differ:\n" + "\n".join(report))

    def test_live_theme_transitions_match_sdk(self):
        """D01 T01 s15: real WinUI 3 ThemeTransition defaults and KeySpline tracks match ui/transition.c."""
        sys.path.insert(0, str(ROOT / "reference"))
        try:
            import run as ref_run
        finally:
            sys.path.pop(0)
        trans_exe = _test_binary("test-transition.exe")
        self.assertTrue(trans_exe.exists(), f"missing {trans_exe}; run tools/build.py first")
        sdk_res = subprocess.run([str(trans_exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=120, check=True)
        sdk_rows = {}
        for ln in sdk_res.stdout.splitlines():
            if ln.startswith("TRANS "):
                ki, dt, tx, ty, sc, op, _ox, _oy = [int(x) for x in ln.split()[1:]]
                sdk_rows[(ki, dt)] = (tx / 65536.0, ty / 65536.0, sc / 65536.0, op / 65536.0)

        cases = [{
            "id": "theme-transitions-probe",
            "case_group": "theme_transitions",
            "control": "Grid",
            "theme": "Dark",
            "scale": 1.0,
            "frame": {"width": 160, "height": 120, "background": "#FF202020"},
            "properties": {"Width": 160, "Height": 120},
        }]
        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-trans-") as tmp:
            exe = self._ref_exe
            cf = Path(tmp) / "trans_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = Path(tmp) / "out"
            ref_run.run_reference(exe, out_dir, cases_path=cf, work_dir=tmp)
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            case = manifest["cases"][0]
            self.assertIn("theme_transitions", case)
            tt = case["theme_transitions"]
            defs = tt["defaults"]
            self.assertAlmostEqual(defs["entrance_from_h"], 0.0, places=3)
            self.assertAlmostEqual(defs["entrance_from_v"], 28.0, places=3)
            self.assertFalse(defs["entrance_stagger"])
            self.assertAlmostEqual(defs["popup_from_h"], 0.0, places=3)
            self.assertAlmostEqual(defs["popup_from_v"], 40.0, places=3)
            self.assertAlmostEqual(defs["content_h"], 0.0, places=3)
            self.assertAlmostEqual(defs["content_v"], 28.0, places=3)
            self.assertTrue(defs["reposition_stagger"])
            self.assertTrue(defs["nav_default_info_null"])

            track_map = [
                ("entrance", 0, (0, 20, 40, 80, 120, 167, 220, 280, 330, 367)),
                ("popup_open", 1, (0, 15, 30, 45, 60, 83, 105, 130, 150, 167)),
                ("reposition", 5, (0, 40, 80, 120, 160, 200, 240, 280, 320, 367)),
                ("drill_in", 8, (0, 40, 80, 167, 250, 333, 450, 580, 700, 783)),
                ("drill_out", 9, (0, 33, 66, 100, 133, 167, 200, 240, 290, 333)),
                ("drill_in_away", 10, (0, 10, 20, 30, 40, 50, 60, 75, 90, 100)),
                ("drill_out_away", 11, (0, 10, 20, 30, 40, 50, 60, 75, 90, 100)),
                ("nav_entrance_to", 12, (0, 75, 150, 180, 210, 250, 300, 350, 400, 450)),
                ("nav_entrance_away", 13, (0, 15, 30, 45, 60, 75, 95, 115, 135, 150)),
                ("nav_entrance_back_away", 15, (0, 15, 30, 45, 60, 75, 95, 115, 135, 150)),
            ]
            for name, ki, expected_dts in track_map:
                self.assertIn(name, tt["tracks"], f"missing live WinUI track {name}")
                rows = tt["tracks"][name]
                got_dts = tuple(int(r["dt"]) for r in rows)
                self.assertEqual(got_dts, expected_dts, f"unexpected timestamps for {name}: {got_dts}")
                for r in rows:
                    dt = int(r["dt"])
                    self.assertIn((ki, dt), sdk_rows, f"missing SDK sample for ({ki}, {dt})")
                    sx, sy, ssc, sop = sdk_rows[(ki, dt)]
                    self.assertLessEqual(abs(sx - float(r["tx"])), 0.05, f"{name} dt={dt} tx")
                    self.assertLessEqual(abs(sy - float(r["ty"])), 0.05, f"{name} dt={dt} ty")
                    self.assertLessEqual(abs(ssc - float(r["scale"])), 0.002, f"{name} dt={dt} scale")
                    self.assertLessEqual(abs(sop - float(r["opacity"])), 1.0 / 255.0, f"{name} dt={dt} opacity")

    def test_live_touch_gestures_and_inertia_match_winui(self):
        """D07 T01 s4: production pointer receiver, ui/gesture.c, and scroll inertia match real live WinUI 3."""
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run

        test_ptr = _test_binary("test-pointer.exe")
        self.assertTrue(test_ptr.exists(), f"missing {test_ptr}; run tools/build.py first")

        # 1. Run REAL live WinUI 3 controls driven by Win32 InjectTouchInput.
        cases = [{
            "id": "gesture-inertia-live-batch",
            "case_group": "gesture_live_batch",
            "control": "Border",
            "theme": "Dark",
            "scale": 1.0,
            "frame": {"width": 280, "height": 220, "background": "#FF202020"},
        }]
        with tempfile.TemporaryDirectory(dir=ref_run.host_temp_root(), prefix="astra-live-gest-") as tmp:
            cf = Path(tmp) / "gest_cases.json"
            cf.write_text(json.dumps({"cases": cases}), encoding="utf-8")
            out_dir = Path(tmp) / "out"
            ref_run.run_reference(self._ref_exe, out_dir, cases_path=cf, work_dir=tmp)
            manifest = json.loads((out_dir / "cases.json").read_text(encoding="utf-8"))
            entry = next(c for c in manifest["cases"] if c["id"] == "gesture-inertia-live-batch")
            gb = entry["gesture_live_batch"]

            # 2. Ordered two-finger window, pop-up, and cancel equivalence with zero duplicate mouse events.
            tf = subprocess.run([str(test_ptr), "--probe-two-finger"], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
            self.assertEqual(tf.returncode, 0, tf.stdout + tf.stderr)
            sdk_tf = {}
            for ln in tf.stdout.splitlines():
                parts = ln.split()
                if parts:
                    sdk_tf[parts[0]] = parts[1:]

            def collapse_moves(seq):
                out = []
                for tok in seq:
                    if tok.startswith("MOVE:") and out and out[-1] == tok:
                        continue
                    out.append(tok)
                return out

            self.assertEqual(int(sdk_tf["WIN_MOUSE"][0]), 0)
            self.assertEqual(int(sdk_tf["POPUP_MOUSE"][0]), 0)
            self.assertEqual(int(gb["win_mouse_events"]), 0)
            self.assertEqual(int(gb["popup_mouse_events"]), 0)
            # Both WinUI and SDK receive identical full ordered sequences on both window and popup (move + cancel).
            def norm_cancel(seq):
                # InjectTouchInput(PF_UP | PF_CANCELED) fires PointerCanceled then PointerReleased on the canceled
                # contact in WinUI 3; collapse that immediate CANCEL:id -> UP:id pair while preserving exact order.
                out = []
                for tok in collapse_moves(seq):
                    if tok.startswith("UP:") and out and out[-1] == "CANCEL:" + tok[3:]:
                        continue
                    out.append(tok)
                return out

            win_pop_seq = collapse_moves(gb["popup_two_finger_seq"])
            win_main_seq = collapse_moves(gb["win_two_finger_seq"])
            self.assertEqual(sdk_tf["POPUP_SEQ"], win_pop_seq, f"popup two-finger mismatch sdk={sdk_tf['POPUP_SEQ']} win={win_pop_seq}\n{tf.stdout}")
            self.assertEqual(sdk_tf["WIN_SEQ"], win_main_seq, f"window two-finger mismatch sdk={sdk_tf['WIN_SEQ']} win={win_main_seq}\n{tf.stdout}")
            self.assertEqual(sdk_tf["CANCEL_SEQ"], norm_cancel(gb["cancel_seq"]), f"window cancel sequence mismatch sdk={sdk_tf['CANCEL_SEQ']} win={gb['cancel_seq']}")
            self.assertEqual(sdk_tf["POPUP_CANCEL_SEQ"], norm_cancel(gb["popup_cancel_seq"]), f"popup cancel sequence mismatch sdk={sdk_tf['POPUP_CANCEL_SEQ']} win={gb['popup_cancel_seq']}")

            # 3. Gesture identity and per-transition timing equivalence from IDENTICAL WinUI-recorded pointer scripts.
            recs = gb["recordings"]
            for name in ("tap", "double_tap", "hold", "drag", "pinch"):
                rec = recs[name]
                lines = []
                for ev in rec["events"]:
                    xf = int(round(float(ev["x"]) * 65536.0))
                    yf = int(round(float(ev["y"]) * 65536.0))
                    lines.append(f"{ev['k']} {int(ev['id'])} {xf} {yf} {int(ev['t'])}")
                script_text = "\n".join(lines) + "\n"
                rp = subprocess.run([str(test_ptr), "--replay-script"], input=script_text, capture_output=True, text=True, timeout=30)
                self.assertEqual(rp.returncode, 0, f"{name} replay failed: {rp.stdout}{rp.stderr}")
                parsed = {}
                for ln in rp.stdout.splitlines():
                    parts = ln.split()
                    if parts:
                        parsed[parts[0]] = parts[1:]
                sdk_gests = parsed.get("GESTURES", [])
                win_gests = list(rec["gestures"])
                self.assertEqual(
                    sdk_gests, win_gests,
                    f"gesture sequence mismatch on {name}: sdk={sdk_gests} win={win_gests}",
                )
                sdk_gtimes = [int(x) for x in parsed.get("GESTURE_TIMES", [])]
                win_gtimes = [int(x) for x in rec.get("gesture_times", [])]
                self.assertEqual(len(sdk_gtimes), len(win_gtimes), f"gesture timing count mismatch on {name}")
                for idx, (st, wt) in enumerate(zip(sdk_gtimes, win_gtimes)):
                    self.assertLessEqual(
                        abs(st - wt), 200,
                        f"{name} transition[{idx}] ({sdk_gests[idx]}) timing mismatch sdk={st}ms win={wt}ms",
                    )
                if name == "hold":
                    sdk_hold_ms = int(parsed["HOLD_MS"][0])
                    win_hold_ms = int(rec["hold_ms"])
                    self.assertLessEqual(abs(sdk_hold_ms - win_hold_ms), 200, f"hold timing mismatch sdk={sdk_hold_ms}ms win={win_hold_ms}ms")
                elif name == "drag":
                    sdk_dx = int(parsed["DRAG_DX"][0]) / 65536.0
                    win_dx = float(rec["drag_dx"])
                    self.assertLessEqual(abs(sdk_dx - win_dx), 15.0, f"drag dx mismatch sdk={sdk_dx} win={win_dx}")
                elif name == "pinch":
                    sdk_sc = int(parsed["PINCH_SCALE"][0]) / 65536.0
                    win_sc = float(rec["pinch_scale"])
                    self.assertLessEqual(abs(sdk_sc - win_sc), 0.5, f"pinch scale mismatch sdk={sdk_sc} win={win_sc}")

            # 4. Ten-instant WinUI free-scroll (unclamped, <= 2 DIP) AND unclamped boundary bounce verification.
            win_times = [int(t) for t in gb["free_times_ms"]]
            win_free = [float(v) for v in gb["free_offsets"]]
            win_btimes = [int(t) for t in gb["bounce_times_ms"]]
            win_bounce = [float(v) for v in gb["bounce_offsets"]]
            max_h = float(gb["scrollable_height"])
            self.assertEqual(len(win_times), 10)
            self.assertEqual(len(win_free), 10)
            self.assertEqual(len(win_btimes), 10)
            self.assertEqual(len(win_bounce), 10)

            rel_free = [max(0, t - win_times[0]) for t in win_times]
            rel_bounce = [max(0, t) for t in win_btimes]
            free_vel = float(gb["free_flick_vel"])
            bounce_vel = float(gb["bounce_flick_vel"])

            def probe_sdk_inertia(start_dip, vel_dip_s, min_dip, max_dip, times_ms):
                args = [
                    str(test_ptr), "--probe-inertia",
                    str(int(round(start_dip * 65536.0))),
                    str(int(round(vel_dip_s * 65536.0))),
                    str(int(round(min_dip * 65536.0))),
                    str(int(round(max_dip * 65536.0))),
                    *[str(t) for t in times_ms],
                ]
                sr = subprocess.run(args, capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
                self.assertEqual(sr.returncode, 0, sr.stdout + sr.stderr)
                for ln in sr.stdout.splitlines():
                    if ln.startswith("FREE "):
                        return [int(x) / 65536.0 for x in ln.split()[1:]]
                self.fail(f"missing FREE line in --probe-inertia output: {sr.stdout}")

            sdk_free = probe_sdk_inertia(win_free[0], free_vel, 0.0, max_h, rel_free)
            sdk_bounce = probe_sdk_inertia(max_h, bounce_vel, 0.0, max_h, rel_bounce)

            def verify_inertia(s_free, w_free, s_bounce, w_bounce):
                for idx in range(10):
                    self.assertLessEqual(
                        abs(s_free[idx] - w_free[idx]), 2.0,
                        f"free[{idx}] t={rel_free[idx]}ms sdk={s_free[idx]:.3f} win={w_free[idx]:.3f} "
                        f"(vel={free_vel} sdk={s_free} win={w_free})",
                    )
                    self.assertLessEqual(
                        abs(s_bounce[idx] - w_bounce[idx]), 2.0,
                        f"bounce[{idx}] t={rel_bounce[idx]}ms sdk={s_bounce[idx]:.3f} win={w_bounce[idx]:.3f} "
                        f"(vel={bounce_vel} rel_bounce={rel_bounce} sdk={s_bounce} win={w_bounce})",
                    )
                self.assertGreater(max(s_bounce), max_h + 1.0, f"bounce must overshoot max_h={max_h}: {s_bounce}")

            verify_inertia(sdk_free, win_free, sdk_bounce, win_bounce)
            # Planted failures: immediate free stop, hard-clamped bounce, intermediate 50-DIP error (same endpoints), and wrong settle only.
            with self.assertRaises(AssertionError):
                verify_inertia([win_free[0]] * 10, win_free, sdk_bounce, win_bounce)
            with self.assertRaises(AssertionError):
                verify_inertia(sdk_free, win_free, [min(max_h, v) for v in sdk_bounce], win_bounce)
            bad_mid = list(sdk_bounce)
            bad_mid[3] = bad_mid[3] + 50.0
            with self.assertRaises(AssertionError):
                verify_inertia(sdk_free, win_free, bad_mid, win_bounce)
            bad_end = list(sdk_bounce)
            bad_end[-1] = bad_end[-1] - 10.0
            with self.assertRaises(AssertionError):
                verify_inertia(sdk_free, win_free, bad_end, win_bounce)
