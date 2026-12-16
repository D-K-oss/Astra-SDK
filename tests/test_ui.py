"""Astra UI draws what it should, and stays something the OS can take."""
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("ASTRA_BUILD", ROOT / "build" / ("windows" if os.name == "nt" else "linux")))
sys.path.insert(0, str(ROOT / "tools"))
import bootstrap

sys.path.insert(0, str(ROOT / "tests"))
from frames import compare_frames_with_layout_mask, dump_visual_case, extract_mask_rects, validate_script_log, visual_dump_index_path

LLVM = next(bootstrap.home(p) for p in bootstrap.components() if p["name"] == "llvm-mingw") / "bin"
EXE = ".exe" if os.name == "nt" else ""
WINUI = Path(os.environ.get("ASTRA_WINUI", Path.home() / ".cache/astra-sdk/winui"))


@unittest.skipUnless((LLVM / f"clang{EXE}").is_file(), "the pinned compiler is not installed here: the build in WSL runs this")
class Portable(unittest.TestCase):
    @staticmethod
    def _portable_unresolved_symbols(ui_dir: Path) -> set[str]:
        allowed = {"memcpy", "memmove", "memset", "memcmp"}
        parts_manifest = json.loads((ROOT / "parts.json").read_text(encoding="utf-8"))
        parts_by_name = {p["name"]: p for p in parts_manifest["parts"]}
        dep_dirs = []
        dep_sources = []
        seen = set()
        queue = list(parts_by_name.get("ui", {}).get("depends", []))
        while queue:
            name = queue.pop(0)
            if name in seen or name not in parts_by_name:
                continue
            seen.add(name)
            part = parts_by_name[name]
            dep_dirs.append(ROOT / part["folder"])
            dep_sources.extend(ROOT / s for s in part["sources"])
            queue.extend(part.get("depends", []))
        inc_flags = [f"-I{ui_dir}", *(f"-I{d}" for d in dep_dirs)]
        with tempfile.TemporaryDirectory() as temp:
            objects = []
            for idx, source in enumerate([*sorted(ui_dir.glob("*.c")), *dep_sources]):
                objects.append(Path(temp, f"{idx}_{source.stem}.o"))
                subprocess.run([str(LLVM / f"clang{EXE}"), "--target=x86_64-elf", "-std=gnu23", "-ffreestanding", "-O2",
                                "-Wall", "-Wextra", "-Werror", "-mno-red-zone", "-mno-mmx", "-mno-sse", "-mno-sse2", "-mno-80387",
                                *inc_flags, "-c", str(source), "-o", str(objects[-1])], check=True, timeout=120)
            defined, wanted = set(), set()
            for line in subprocess.run([str(LLVM / f"llvm-nm{EXE}"), *map(str, objects)], capture_output=True, text=True,
                                       check=True, timeout=60).stdout.splitlines():
                words = line.split()
                if len(words) == 2 and words[0] == "U":
                    wanted.add(words[1])
                elif len(words) == 3 and words[1].isupper():  # a small letter is local to its own object
                    defined.add(words[2])
            return wanted - defined - allowed

    def test_it_builds_as_the_os_builds_and_calls_nothing(self):
        self.assertEqual(self._portable_unresolved_symbols(ROOT / "ui"), set())

    def test_planted_system_call_in_ui_is_refused(self):
        with tempfile.TemporaryDirectory() as temp:
            ui_copy = Path(temp) / "ui"
            shutil.copytree(ROOT / "ui", ui_copy)
            # Clean copy compiles and has zero unresolved external symbols.
            self.assertEqual(self._portable_unresolved_symbols(ui_copy), set())
            # Plant a Windows/OS system call into ui/ and verify it compiles cleanly but fails symbol refusal.
            (ui_copy / "host.c").write_text(
                (ui_copy / "host.c").read_text(encoding="utf-8")
                + "\nextern void ExitProcess(unsigned code);\nvoid astra_planted_os_call(void) { ExitProcess(0u); }\n",
                encoding="utf-8",
            )
            unresolved = self._portable_unresolved_symbols(ui_copy)
            self.assertIn("ExitProcess", unresolved)

    def test_win_host_header_compiles_with_sdk_include_only(self):
        with tempfile.TemporaryDirectory() as temp:
            src = Path(temp) / "consumer.c"
            obj = Path(temp) / "consumer.o"
            src.write_text(
                "#include <astra-os/win_host.h>\n"
                "void check_decl(struct astra_host *h, astra_window *w) { astra_win_host_init(h, w); }\n",
                encoding="utf-8",
            )
            subprocess.run([str(LLVM / f"clang{EXE}"), "--target=x86_64-w64-mingw32", "-std=gnu23", "-ffreestanding",
                            "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'include'}", "-c", str(src), "-o", str(obj)],
                           check=True, timeout=60)


@unittest.skipUnless((WINUI / "LICENSE").is_file(), f"no WinUI checkout at {WINUI}")
class Generated(unittest.TestCase):
    def test_the_theme_data_is_what_the_pinned_winui_gives(self):
        result = subprocess.run([sys.executable, str(ROOT / "tools/winui/resources.py"), str(WINUI), "--check"],
                                capture_output=True, text=True, timeout=120)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_the_compiled_templates_match_the_pinned_winui(self):
        script = str(ROOT / "tools/winui/templates.py")
        res = subprocess.run([sys.executable, script, str(WINUI), "--check"], capture_output=True, text=True, timeout=120)
        self.assertEqual(res.returncode, 0, res.stderr)

        # Round-trip listing must match the complete ordered element, state, and transition inventory for all 12 templates.
        listed = subprocess.run([sys.executable, script, str(WINUI), "--list"], capture_output=True, text=True, timeout=120, check=True).stdout
        blocks = {}
        current = None
        for line in listed.splitlines():
            if line.startswith("TEMPLATE["):
                current = line.split("] ", 1)[1].split(":", 1)[0]
                blocks[current] = []
            elif current is not None:
                blocks[current].append(line.strip())
        expected_inventory = {
            "DefaultButtonStyle (Button)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_CONTENT_PRESENTER name=ContentPresenter",
                "ELEM[1] parent=0 ASTRA_ELEM_BRUSH_TRANSITION name=-",
                "GROUP CommonStates: states=4 transitions=0",
                "STATE Normal: setters=0 anims=0",
                "STATE PointerOver: setters=1 anims=3",
                "STATE Pressed: setters=1 anims=3",
                "STATE Disabled: setters=1 anims=3",
            ],
            "AccentButtonStyle (Button)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_CONTENT_PRESENTER name=ContentPresenter",
                "ELEM[1] parent=0 ASTRA_ELEM_BRUSH_TRANSITION name=-",
                "GROUP CommonStates: states=4 transitions=0",
                "STATE Normal: setters=0 anims=0",
                "STATE PointerOver: setters=0 anims=3",
                "STATE Pressed: setters=0 anims=3",
                "STATE Disabled: setters=0 anims=3",
            ],
            "SubtleButtonStyle (Button)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_CONTENT_PRESENTER name=ContentPresenter",
                "ELEM[1] parent=0 ASTRA_ELEM_BRUSH_TRANSITION name=-",
                "GROUP CommonStates: states=4 transitions=0",
                "STATE Normal: setters=0 anims=0",
                "STATE PointerOver: setters=1 anims=3",
                "STATE Pressed: setters=1 anims=3",
                "STATE Disabled: setters=1 anims=3",
            ],
            "SwitchThumb.Template (Thumb)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_RECTANGLE name=-",
            ],
            "DefaultToggleSwitchStyle (ToggleSwitch)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_GRID name=-",
                "ELEM[1] parent=0 ASTRA_ELEM_ROW_DEFINITION name=-",
                "ELEM[2] parent=0 ASTRA_ELEM_ROW_DEFINITION name=-",
                "ELEM[3] parent=0 ASTRA_ELEM_CONTENT_PRESENTER name=HeaderContentPresenter",
                "ELEM[4] parent=0 ASTRA_ELEM_GRID name=-",
                "ELEM[5] parent=4 ASTRA_ELEM_ROW_DEFINITION name=-",
                "ELEM[6] parent=4 ASTRA_ELEM_ROW_DEFINITION name=-",
                "ELEM[7] parent=4 ASTRA_ELEM_ROW_DEFINITION name=-",
                "ELEM[8] parent=4 ASTRA_ELEM_COLUMN_DEFINITION name=-",
                "ELEM[9] parent=4 ASTRA_ELEM_COLUMN_DEFINITION name=-",
                "ELEM[10] parent=4 ASTRA_ELEM_COLUMN_DEFINITION name=-",
                "ELEM[11] parent=4 ASTRA_ELEM_GRID name=SwitchAreaGrid",
                "ELEM[12] parent=4 ASTRA_ELEM_CONTENT_PRESENTER name=OffContentPresenter",
                "ELEM[13] parent=4 ASTRA_ELEM_CONTENT_PRESENTER name=OnContentPresenter",
                "ELEM[14] parent=4 ASTRA_ELEM_RECTANGLE name=OuterBorder",
                "ELEM[15] parent=4 ASTRA_ELEM_RECTANGLE name=SwitchKnobBounds",
                "ELEM[16] parent=4 ASTRA_ELEM_GRID name=SwitchKnob",
                "ELEM[17] parent=16 ASTRA_ELEM_BORDER name=SwitchKnobOn",
                "ELEM[18] parent=17 ASTRA_ELEM_COMPOSITE_TRANSFORM name=-",
                "ELEM[19] parent=16 ASTRA_ELEM_RECTANGLE name=SwitchKnobOff",
                "ELEM[20] parent=19 ASTRA_ELEM_COMPOSITE_TRANSFORM name=-",
                "ELEM[21] parent=16 ASTRA_ELEM_TRANSLATE_TRANSFORM name=KnobTranslateTransform",
                "ELEM[22] parent=4 ASTRA_ELEM_THUMB name=SwitchThumb",
                "GROUP CommonStates: states=4 transitions=0",
                "STATE Normal: setters=0 anims=11",
                "STATE PointerOver: setters=0 anims=11",
                "STATE Pressed: setters=4 anims=11",
                "STATE Disabled: setters=0 anims=14",
                "GROUP ToggleStates: states=3 transitions=5",
                "STATE Dragging: setters=0 anims=0",
                "STATE Off: setters=0 anims=0",
                "STATE On: setters=0 anims=5",
                "TRANSITION Dragging -> On dur=0ms anims=5",
                "TRANSITION On -> Dragging dur=0ms anims=3",
                "TRANSITION Dragging -> Off dur=0ms anims=4",
                "TRANSITION On -> Off dur=0ms anims=1",
                "TRANSITION Off -> On dur=0ms anims=5",
                "GROUP ContentStates: states=2 transitions=0",
                "STATE OffContent: setters=0 anims=2",
                "STATE OnContent: setters=0 anims=2",
            ],
            "DeleteButtonStyle (Button)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_GRID name=ButtonLayoutGrid",
                "ELEM[1] parent=0 ASTRA_ELEM_TEXT_BLOCK name=GlyphElement",
                "GROUP CommonStates: states=4 transitions=0",
                "STATE Normal: setters=0 anims=0",
                "STATE PointerOver: setters=0 anims=3",
                "STATE Pressed: setters=0 anims=3",
                "STATE Disabled: setters=0 anims=1",
            ],
            "DefaultTextBoxStyle (TextBox)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_GRID name=-",
                "ELEM[1] parent=0 ASTRA_ELEM_ROW_DEFINITION name=-",
                "ELEM[2] parent=0 ASTRA_ELEM_ROW_DEFINITION name=-",
                "ELEM[3] parent=0 ASTRA_ELEM_ROW_DEFINITION name=-",
                "ELEM[4] parent=0 ASTRA_ELEM_COLUMN_DEFINITION name=-",
                "ELEM[5] parent=0 ASTRA_ELEM_COLUMN_DEFINITION name=-",
                "ELEM[6] parent=0 ASTRA_ELEM_CONTENT_PRESENTER name=HeaderContentPresenter",
                "ELEM[7] parent=0 ASTRA_ELEM_BORDER name=BorderElement",
                "ELEM[8] parent=0 ASTRA_ELEM_SCROLL_VIEWER name=ContentElement",
                "ELEM[9] parent=0 ASTRA_ELEM_TEXT_BLOCK name=PlaceholderTextContentPresenter",
                "ELEM[10] parent=0 ASTRA_ELEM_BUTTON name=DeleteButton",
                "ELEM[11] parent=0 ASTRA_ELEM_CONTENT_PRESENTER name=DescriptionPresenter",
                "GROUP CommonStates: states=4 transitions=0",
                "STATE Normal: setters=0 anims=0",
                "STATE Disabled: setters=0 anims=5",
                "STATE PointerOver: setters=0 anims=4",
                "STATE Focused: setters=0 anims=5",
                "GROUP ButtonStates: states=2 transitions=0",
                "STATE ButtonVisible: setters=0 anims=1",
                "STATE ButtonCollapsed: setters=0 anims=0",
            ],
            "ListView.ItemContainerTransitions (ListView)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_ADD_DELETE_THEME_TRANSITION name=-",
                "ELEM[1] parent=-1 ASTRA_ELEM_CONTENT_THEME_TRANSITION name=-",
                "ELEM[2] parent=-1 ASTRA_ELEM_REORDER_THEME_TRANSITION name=-",
                "ELEM[3] parent=-1 ASTRA_ELEM_ENTRANCE_THEME_TRANSITION name=-",
            ],
            "ListView.ItemsPanel (ListView)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_ITEMS_STACK_PANEL name=-",
            ],
            "ListView (ListView)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_BORDER name=-",
                "ELEM[1] parent=0 ASTRA_ELEM_SCROLL_VIEWER name=ScrollViewer",
                "ELEM[2] parent=1 ASTRA_ELEM_ITEMS_PRESENTER name=-",
            ],
            "DefaultListViewItemStyle (ListViewItem)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_LIST_VIEW_ITEM_PRESENTER name=Root",
            ],
            "ListViewItemExpanded (ListViewItem)": [
                "ELEM[0] parent=-1 ASTRA_ELEM_GRID name=ContentBorder",
                "ELEM[1] parent=0 ASTRA_ELEM_SCALE_TRANSFORM name=ContentBorderScale",
                "ELEM[2] parent=0 ASTRA_ELEM_RECTANGLE name=BorderBackground",
                "ELEM[3] parent=0 ASTRA_ELEM_GRID name=ContentPresenterGrid",
                "ELEM[4] parent=3 ASTRA_ELEM_TRANSLATE_TRANSFORM name=ContentPresenterTranslateTransform",
                "ELEM[5] parent=3 ASTRA_ELEM_CONTENT_PRESENTER name=ContentPresenter",
                "ELEM[6] parent=0 ASTRA_ELEM_TEXT_BLOCK name=PlaceholderTextBlock",
                "ELEM[7] parent=0 ASTRA_ELEM_RECTANGLE name=PlaceholderRect",
                "ELEM[8] parent=0 ASTRA_ELEM_BORDER name=MultiSelectSquare",
                "ELEM[9] parent=8 ASTRA_ELEM_RECTANGLE_GEOMETRY name=-",
                "ELEM[10] parent=9 ASTRA_ELEM_TRANSLATE_TRANSFORM name=MultiSelectClipTransform",
                "ELEM[11] parent=8 ASTRA_ELEM_TRANSLATE_TRANSFORM name=MultiSelectCheckBoxTransform",
                "ELEM[12] parent=8 ASTRA_ELEM_FONT_ICON name=MultiSelectCheck",
                "ELEM[13] parent=0 ASTRA_ELEM_BORDER name=MultiArrangeOverlayTextBorder",
                "ELEM[14] parent=13 ASTRA_ELEM_TEXT_BLOCK name=MultiArrangeOverlayText",
                "GROUP CommonStates: states=6 transitions=0",
                "STATE Normal: setters=0 anims=0",
                "STATE PointerOver: setters=0 anims=5",
                "STATE Pressed: setters=0 anims=5",
                "STATE Selected: setters=0 anims=6",
                "STATE PointerOverSelected: setters=0 anims=6",
                "STATE PressedSelected: setters=0 anims=6",
                "GROUP DisabledStates: states=2 transitions=0",
                "STATE Enabled: setters=0 anims=0",
                "STATE Disabled: setters=0 anims=1",
                "GROUP MultiSelectStates: states=2 transitions=0",
                "STATE MultiSelectDisabled: setters=0 anims=4",
                "STATE MultiSelectEnabled: setters=0 anims=6",
                "GROUP DataVirtualizationStates: states=2 transitions=0",
                "STATE DataAvailable: setters=0 anims=0",
                "STATE DataPlaceholder: setters=0 anims=2",
                "GROUP ReorderHintStates: states=5 transitions=1",
                "STATE NoReorderHint: setters=0 anims=0",
                "STATE BottomReorderHint: setters=0 anims=1",
                "STATE TopReorderHint: setters=0 anims=1",
                "STATE RightReorderHint: setters=0 anims=1",
                "STATE LeftReorderHint: setters=0 anims=1",
                "TRANSITION * -> NoReorderHint dur=200ms anims=0",
                "GROUP DragStates: states=11 transitions=1",
                "STATE NotDragging: setters=0 anims=0",
                "STATE Dragging: setters=0 anims=2",
                "STATE DraggingTarget: setters=0 anims=0",
                "STATE MultipleDraggingPrimary: setters=0 anims=8",
                "STATE MultipleDraggingSecondary: setters=0 anims=0",
                "STATE DraggedPlaceholder: setters=0 anims=0",
                "STATE Reordering: setters=0 anims=1",
                "STATE ReorderingTarget: setters=0 anims=3",
                "STATE MultipleReorderingPrimary: setters=0 anims=7",
                "STATE ReorderedPlaceholder: setters=0 anims=1",
                "STATE DragOver: setters=0 anims=1",
                "TRANSITION * -> NotDragging dur=200ms anims=0",
            ],
        }
        self.assertEqual(blocks, expected_inventory)

        # Compiled templates must never emit Microsoft font names (Segoe).
        h_orig = (ROOT / "ui/template_data.h").read_text(encoding="utf-8")
        c_orig = (ROOT / "ui/template_data.c").read_text(encoding="utf-8")
        self.assertNotIn("Segoe", h_orig)
        self.assertNotIn("Segoe", c_orig)

        # Independently corrupt template_data.h and template_data.c in scratch: --check must fail without repairing.
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            (tdir / "template_data.h").write_text(h_orig, encoding="utf-8")
            (tdir / "template_data.c").write_text(c_orig, encoding="utf-8")
            ok = subprocess.run([sys.executable, script, str(WINUI), "--check", "--out-dir", str(tdir)], capture_output=True, text=True, timeout=120)
            self.assertEqual(ok.returncode, 0, ok.stderr)

            mut_h = h_orig + "\n/* drift */\n"
            (tdir / "template_data.h").write_text(mut_h, encoding="utf-8")
            bad_h = subprocess.run([sys.executable, script, str(WINUI), "--check", "--out-dir", str(tdir)], capture_output=True, text=True, timeout=120)
            self.assertNotEqual(bad_h.returncode, 0)
            self.assertEqual((tdir / "template_data.h").read_text(encoding="utf-8"), mut_h)

            (tdir / "template_data.h").write_text(h_orig, encoding="utf-8")
            mut_c = c_orig.replace("ASTRA_BRUSH_ButtonBorderBrushPointerOver", "ASTRA_BRUSH_ButtonBorderBrushPressed", 1)
            (tdir / "template_data.c").write_text(mut_c, encoding="utf-8")
            bad_c = subprocess.run([sys.executable, script, str(WINUI), "--check", "--out-dir", str(tdir)], capture_output=True, text=True, timeout=120)
            self.assertNotEqual(bad_c.returncode, 0)
            self.assertEqual((tdir / "template_data.c").read_text(encoding="utf-8"), mut_c)


class TemplateCompiler(unittest.TestCase):
    def _run_fixture(self, xaml, name="fixture.xaml"):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / name
            path.write_text(xaml, encoding="utf-8")
            res = subprocess.run([sys.executable, str(ROOT / "tools/winui/templates.py"), "--parse-file", str(path)],
                                 capture_output=True, text=True, timeout=30)
            return res, path

    def test_refuses_unknown_element_with_file_and_line(self):
        xaml = '<ControlTemplate TargetType="Button">\n  <Grid>\n    <BogusWidget />\n  </Grid>\n</ControlTemplate>\n'
        res, path = self._run_fixture(xaml)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn(f"{path}:3:", res.stderr)
        self.assertIn("unknown element", res.stderr)

    def test_refuses_unknown_property_on_multiline_element_with_exact_line(self):
        xaml = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Border\n'
            '    Width="10"\n'
            '    BogusProp="42"\n'
            '    Height="20" />\n'
            '</ControlTemplate>\n'
        )
        res, path = self._run_fixture(xaml)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn(f"{path}:4:", res.stderr)
        self.assertIn("BogusProp", res.stderr)

    def test_refuses_unknown_converter_with_file_and_line(self):
        xaml = (
            '<ControlTemplate TargetType="TextBox">\n'
            '  <TextBlock\n'
            '    Text="{Binding Value, Converter={StaticResource MyConv}}" />\n'
            '</ControlTemplate>\n'
        )
        res, path = self._run_fixture(xaml)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn(f"{path}:3:", res.stderr)
        self.assertIn("converter", res.stderr.lower())

    def test_refuses_unknown_animation_with_file_and_line(self):
        xaml = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid>\n'
            '    <VisualStateManager.VisualStateGroups>\n'
            '      <VisualStateGroup Name="CommonStates">\n'
            '        <VisualState Name="Pressed">\n'
            '          <Storyboard>\n'
            '            <BogusAnimation TargetName="Root" />\n'
            '          </Storyboard>\n'
            '        </VisualState>\n'
            '      </VisualStateGroup>\n'
            '    </VisualStateManager.VisualStateGroups>\n'
            '  </Grid>\n'
            '</ControlTemplate>\n'
        )
        res, path = self._run_fixture(xaml)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn(f"{path}:7:", res.stderr)
        self.assertIn("unknown animation", res.stderr)

    def test_refuses_unknown_binding_mode_with_file_and_line(self):
        xaml = (
            '<ControlTemplate TargetType="TextBox">\n'
            '  <TextBlock\n'
            '    Text="{Binding Value, Mode=Sideways}" />\n'
            '</ControlTemplate>\n'
        )
        res, path = self._run_fixture(xaml)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn(f"{path}:3:", res.stderr)
        self.assertIn("binding mode", res.stderr.lower())

    def test_refuses_unknown_keyframe_attr_and_child_and_root(self):
        xaml_attr = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimationUsingKeyFrames Storyboard.TargetName="R" Storyboard.TargetProperty="Opacity">\n'
            '      <LinearDoubleKeyFrame Bogus="1" Value="1" />\n'
            '    </DoubleAnimationUsingKeyFrames>\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res, path = self._run_fixture(xaml_attr)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn(f"{path}:4:", res.stderr)

        xaml_child = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimationUsingKeyFrames Storyboard.TargetName="R" Storyboard.TargetProperty="Opacity">\n'
            '      <LinearDoubleKeyFrame Value="1"><Unknown /></LinearDoubleKeyFrame>\n'
            '    </DoubleAnimationUsingKeyFrames>\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res2, path2 = self._run_fixture(xaml_child)
        self.assertNotEqual(res2.returncode, 0)
        self.assertIn(f"{path2}:4:", res2.stderr)

        res3, path3 = self._run_fixture("<Unknown />\n")
        self.assertNotEqual(res3.returncode, 0)
        self.assertIn(f"{path3}:1:", res3.stderr)

    def test_exact_attr_line_on_multiline_target_property_and_quoted_gt(self):
        xaml_tp = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimation\n'
            '      Storyboard.TargetName="R"\n'
            '      Storyboard.TargetProperty="BogusProp" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res, path = self._run_fixture(xaml_tp)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn(f"{path}:5:", res.stderr)

        xaml_gt = (
            '<ControlTemplate TargetType="Button">\n'
            '  <TextBlock Text="a > b"\n'
            '    BogusAfterGt="1" />\n'
            '</ControlTemplate>\n'
        )
        res2, path2 = self._run_fixture(xaml_gt)
        self.assertNotEqual(res2.returncode, 0)
        self.assertIn(f"{path2}:3:", res2.stderr)

    def test_grid_resources_do_not_leak_to_sibling_styles(self):
        xaml = (
            '<ResourceDictionary xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">\n'
            '  <Style x:Key="S1" TargetType="Button"><Setter Property="Template"><Setter.Value><ControlTemplate TargetType="Button">\n'
            '    <Grid><Grid.Resources><Style x:Key="Local" TargetType="Button"><Setter Property="Template"><Setter.Value><ControlTemplate TargetType="Button"><Border /></ControlTemplate></Setter.Value></Setter></Style></Grid.Resources></Grid>\n'
            '  </ControlTemplate></Setter.Value></Setter></Style>\n'
            '  <Style x:Key="S2" TargetType="Button"><Setter Property="Template"><Setter.Value><ControlTemplate TargetType="Button">\n'
            '    <Button Style="{StaticResource Local}" />\n'
            '  </ControlTemplate></Setter.Value></Setter></Style>\n'
            '</ResourceDictionary>\n'
        )
        res, path = self._run_fixture(xaml)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn(f"{path}:6:", res.stderr)

    def test_refuses_unknown_visual_state_property_with_exact_line(self):
        xaml = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid>\n'
            '    <VisualStateManager.VisualStateGroups>\n'
            '      <VisualStateGroup Name="CommonStates">\n'
            '        <VisualState\n'
            '          Name="Normal"\n'
            '          BogusStateAttr="1" />\n'
            '      </VisualStateGroup>\n'
            '    </VisualStateManager.VisualStateGroups>\n'
            '  </Grid>\n'
            '</ControlTemplate>\n'
        )
        res, path = self._run_fixture(xaml)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn(f"{path}:7:", res.stderr)
        self.assertIn("BogusStateAttr", res.stderr)

        xaml_ns = (
            '<ControlTemplate xmlns:vendor="urn:vendor" TargetType="Button">\n'
            '  <Grid>\n'
            '    <VisualStateManager.VisualStateGroups>\n'
            '      <VisualStateGroup Name="CommonStates">\n'
            '        <VisualState Name="Normal"\n'
            '          vendor:Name="Foreign" />\n'
            '      </VisualStateGroup>\n'
            '    </VisualStateManager.VisualStateGroups>\n'
            '  </Grid>\n'
            '</ControlTemplate>\n'
        )
        res_ns, path_ns = self._run_fixture(xaml_ns)
        self.assertNotEqual(res_ns.returncode, 0)
        self.assertIn(f"{path_ns}:6:", res_ns.stderr)
        self.assertIn("namespace", res_ns.stderr.lower())

        # Reverse order (vendor:Name before Name) must still report vendor:Name's exact line (line 5).
        xaml_rev = (
            '<ControlTemplate xmlns:vendor="urn:vendor" TargetType="Button">\n'
            '  <Grid>\n'
            '    <VisualStateManager.VisualStateGroups>\n'
            '      <VisualStateGroup Name="CommonStates">\n'
            '        <VisualState vendor:Name="Foreign"\n'
            '          Name="Normal" />\n'
            '      </VisualStateGroup>\n'
            '    </VisualStateManager.VisualStateGroups>\n'
            '  </Grid>\n'
            '</ControlTemplate>\n'
        )
        res_rev, path_rev = self._run_fixture(xaml_rev)
        self.assertNotEqual(res_rev.returncode, 0)
        self.assertIn(f"{path_rev}:5:", res_rev.stderr)

        # mc:Name (unsupported attribute in markup-compatibility namespace) must be rejected on its exact line (line 6).
        xaml_mc = (
            '<ControlTemplate xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006" TargetType="Button">\n'
            '  <Grid>\n'
            '    <VisualStateManager.VisualStateGroups>\n'
            '      <VisualStateGroup Name="CommonStates">\n'
            '        <VisualState\n'
            '          mc:Name="Foreign" />\n'
            '      </VisualStateGroup>\n'
            '    </VisualStateManager.VisualStateGroups>\n'
            '  </Grid>\n'
            '</ControlTemplate>\n'
        )
        res_mc, path_mc = self._run_fixture(xaml_mc)
        self.assertNotEqual(res_mc.returncode, 0)
        self.assertIn(f"{path_mc}:6:", res_mc.stderr)

        # Conditional XAML namespace (presentation?UnknownPredicate()) and implicit xml: prefix must be rejected on exact lines.
        xaml_cond = (
            '<ControlTemplate xmlns:q="http://schemas.microsoft.com/winfx/2006/xaml/presentation?UnknownPredicate()" TargetType="Button">\n'
            '  <Grid>\n'
            '    <VisualStateManager.VisualStateGroups>\n'
            '      <VisualStateGroup Name="CommonStates">\n'
            '        <VisualState\n'
            '          q:Name="Foreign" />\n'
            '      </VisualStateGroup>\n'
            '    </VisualStateManager.VisualStateGroups>\n'
            '  </Grid>\n'
            '</ControlTemplate>\n'
        )
        res_cond, path_cond = self._run_fixture(xaml_cond)
        self.assertNotEqual(res_cond.returncode, 0)
        self.assertIn(f"{path_cond}:6:", res_cond.stderr)

        xaml_xml = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid>\n'
            '    <VisualStateManager.VisualStateGroups>\n'
            '      <VisualStateGroup Name="CommonStates">\n'
            '        <VisualState Name="Normal"\n'
            '          xml:lang="en" />\n'
            '      </VisualStateGroup>\n'
            '    </VisualStateManager.VisualStateGroups>\n'
            '  </Grid>\n'
            '</ControlTemplate>\n'
        )
        res_xml, path_xml = self._run_fixture(xaml_xml)
        self.assertNotEqual(res_xml.returncode, 0)
        self.assertIn(f"{path_xml}:6:", res_xml.stderr)

        # controls:Name, VisualState.Setters attributes, and non-ASCII attribute names must all be rejected on exact lines.
        xaml_ctrl = (
            '<ControlTemplate xmlns:c="using:Microsoft.UI.Xaml.Controls" TargetType="Button">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G">\n'
            '    <VisualState\n'
            '      c:Name="Foreign" />\n'
            '  </VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_ctrl, path_ctrl = self._run_fixture(xaml_ctrl)
        self.assertNotEqual(res_ctrl.returncode, 0)
        self.assertIn(f"{path_ctrl}:4:", res_ctrl.stderr)

        xaml_wrap = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S">\n'
            '    <VisualState.Setters\n'
            '      Bogus="1" />\n'
            '  </VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_wrap, path_wrap = self._run_fixture(xaml_wrap)
        self.assertNotEqual(res_wrap.returncode, 0)
        self.assertIn(f"{path_wrap}:4:", res_wrap.stderr)

        xaml_uni = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G">\n'
            '    <VisualState Name="Normal"\n'
            '      \u00e9chec="1" />\n'
            '  </VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_uni, path_uni = self._run_fixture(xaml_uni)
        self.assertNotEqual(res_uni.returncode, 0)
        self.assertIn(f"{path_uni}:4:", res_uni.stderr)

        # Bare Key on VisualState, Setter.Value attributes inside VisualState.Setters, and foreign-namespace elements must be rejected.
        xaml_key = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G">\n'
            '    <VisualState\n'
            '      Key="Foreign" />\n'
            '  </VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_key, path_key = self._run_fixture(xaml_key)
        self.assertNotEqual(res_key.returncode, 0)
        self.assertIn(f"{path_key}:4:", res_key.stderr)

        xaml_sv = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="Box.Width"><Setter.Value\n'
            '      Bogus="1" /></Setter>\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_sv, path_sv = self._run_fixture(xaml_sv)
        self.assertNotEqual(res_sv.returncode, 0)
        self.assertIn(f"{path_sv}:4:", res_sv.stderr)

        xaml_f_el = (
            '<ControlTemplate xmlns:vendor="urn:vendor" TargetType="Button">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S">\n'
            '    <vendor:Storyboard />\n'
            '  </VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_fe, path_fe = self._run_fixture(xaml_f_el)
        self.assertNotEqual(res_fe.returncode, 0)
        self.assertIn(f"{path_fe}:3:", res_fe.stderr)

        # x:Storyboard, VisualState Setter with both Target+Property, and multiline Property="Bogus" must be rejected on exact lines.
        xaml_xsb = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="Button">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S">\n'
            '    <x:Storyboard />\n'
            '  </VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_xsb, path_xsb = self._run_fixture(xaml_xsb)
        self.assertNotEqual(res_xsb.returncode, 0)
        self.assertIn(f"{path_xsb}:3:", res_xsb.stderr)

        xaml_both = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="Box.Width"\n'
            '      Property="Bogus" Value="1" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_both, path_both = self._run_fixture(xaml_both)
        self.assertNotEqual(res_both.returncode, 0)
        self.assertIn(f"{path_both}:4:", res_both.stderr)

        xaml_prop = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter\n'
            '      Property="Bogus" Value="1" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_prop, path_prop = self._run_fixture(xaml_prop)
        self.assertNotEqual(res_prop.returncode, 0)
        self.assertIn(f"{path_prop}:4:", res_prop.stderr)

        # Keyframe scalar value elements must reject attributes, child elements, and presentation-namespace Boolean.
        xaml_kf_attr = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <ObjectAnimationUsingKeyFrames Storyboard.TargetName="R" Storyboard.TargetProperty="IsHitTestVisible">\n'
            '      <DiscreteObjectKeyFrame KeyTime="0"><DiscreteObjectKeyFrame.Value><x:Boolean Bogus="1">True</x:Boolean></DiscreteObjectKeyFrame.Value></DiscreteObjectKeyFrame>\n'
            '    </ObjectAnimationUsingKeyFrames>\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_kfa, path_kfa = self._run_fixture(xaml_kf_attr)
        self.assertNotEqual(res_kfa.returncode, 0)
        self.assertIn(f"{path_kfa}:4:", res_kfa.stderr)

        xaml_kf_child = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <ObjectAnimationUsingKeyFrames Storyboard.TargetName="R" Storyboard.TargetProperty="IsHitTestVisible">\n'
            '      <DiscreteObjectKeyFrame KeyTime="0"><DiscreteObjectKeyFrame.Value><x:Boolean>True<Unknown /></x:Boolean></DiscreteObjectKeyFrame.Value></DiscreteObjectKeyFrame>\n'
            '    </ObjectAnimationUsingKeyFrames>\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_kfc, path_kfc = self._run_fixture(xaml_kf_child)
        self.assertNotEqual(res_kfc.returncode, 0)
        self.assertIn(f"{path_kfc}:4:", res_kfc.stderr)

        xaml_pres_bool = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <ObjectAnimationUsingKeyFrames Storyboard.TargetName="R" Storyboard.TargetProperty="IsHitTestVisible">\n'
            '      <DiscreteObjectKeyFrame KeyTime="0"><DiscreteObjectKeyFrame.Value><Boolean xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">True</Boolean></DiscreteObjectKeyFrame.Value></DiscreteObjectKeyFrame>\n'
            '    </ObjectAnimationUsingKeyFrames>\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_pb, path_pb = self._run_fixture(xaml_pres_bool)
        self.assertNotEqual(res_pb.returncode, 0)
        self.assertIn(f"{path_pb}:4:", res_pb.stderr)

        # Conflicting animation alias attrs, unqualified <Boolean>, and extra child in Style Setter.Value must all be rejected.
        xaml_alias = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimation Storyboard.TargetName="R" Storyboard.TargetProperty="IsHitTestVisible"\n'
            '      TargetProperty="Bogus" To="1" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_al, path_al = self._run_fixture(xaml_alias)
        self.assertNotEqual(res_al.returncode, 0)
        self.assertIn(f"{path_al}:4:", res_al.stderr)

        xaml_unq_bool = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <ObjectAnimationUsingKeyFrames Storyboard.TargetName="R" Storyboard.TargetProperty="IsHitTestVisible">\n'
            '      <DiscreteObjectKeyFrame KeyTime="0"><DiscreteObjectKeyFrame.Value><Boolean>True</Boolean></DiscreteObjectKeyFrame.Value></DiscreteObjectKeyFrame>\n'
            '    </ObjectAnimationUsingKeyFrames>\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_ub, path_ub = self._run_fixture(xaml_unq_bool)
        self.assertNotEqual(res_ub.returncode, 0)
        self.assertIn(f"{path_ub}:4:", res_ub.stderr)

        xaml_extra_sv = (
            '<Style TargetType="Button">\n'
            '  <Setter Property="Template">\n'
            '    <Setter.Value>\n'
            '      <ControlTemplate TargetType="Button"><Grid /></ControlTemplate>\n'
            '      <Unknown Bogus="1" />\n'
            '    </Setter.Value>\n'
            '  </Setter>\n'
            '</Style>\n'
        )
        res_esv, path_esv = self._run_fixture(xaml_extra_sv)
        self.assertNotEqual(res_esv.returncode, 0)
        self.assertIn(f"{path_esv}:5:", res_esv.stderr)

        # Compound TargetProperty with unknown intermediate segment and duplicate keyframe value wrappers must be rejected on exact lines.
        xaml_compound = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <ColorAnimationUsingKeyFrames Storyboard.TargetName="R"\n'
            '      Storyboard.TargetProperty="(Border.Bogus).(SolidColorBrush.Color)" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_cmp, path_cmp = self._run_fixture(xaml_compound)
        self.assertNotEqual(res_cmp.returncode, 0)
        self.assertIn(f"{path_cmp}:4:", res_cmp.stderr)

        xaml_dup_kf = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <ObjectAnimationUsingKeyFrames Storyboard.TargetName="R" Storyboard.TargetProperty="IsHitTestVisible">\n'
            '      <DiscreteObjectKeyFrame KeyTime="0">\n'
            '        <DiscreteObjectKeyFrame.Value><x:Boolean>True</x:Boolean></DiscreteObjectKeyFrame.Value>\n'
            '        <DiscreteObjectKeyFrame.Value><x:Boolean>False</x:Boolean></DiscreteObjectKeyFrame.Value>\n'
            '      </DiscreteObjectKeyFrame>\n'
            '    </ObjectAnimationUsingKeyFrames>\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_dkf, path_dkf = self._run_fixture(xaml_dup_kf)
        self.assertNotEqual(res_dkf.returncode, 0)
        self.assertIn(f"{path_dkf}:6:", res_dkf.stderr)

        # Invalid owner/member pairing, vendor-prefixed TargetProperty, and unknown first child before valid ControlTemplate must fail on exact lines.
        xaml_bad_pair = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <ColorAnimationUsingKeyFrames Storyboard.TargetName="R"\n'
            '      Storyboard.TargetProperty="(SolidColorBrush.Padding).(SolidColorBrush.Color)" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_bp, path_bp = self._run_fixture(xaml_bad_pair)
        self.assertNotEqual(res_bp.returncode, 0)
        self.assertIn(f"{path_bp}:4:", res_bp.stderr)

        xaml_vtp = (
            '<ControlTemplate xmlns:vendor="urn:vendor" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <ColorAnimationUsingKeyFrames Storyboard.TargetName="R"\n'
            '      Storyboard.TargetProperty="(vendor:Border.Background).(SolidColorBrush.Color)" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_vtp, path_vtp = self._run_fixture(xaml_vtp)
        self.assertNotEqual(res_vtp.returncode, 0)
        self.assertIn(f"{path_vtp}:4:", res_vtp.stderr)

        xaml_first_bad = (
            '<Style TargetType="Button">\n'
            '  <Setter Property="Template">\n'
            '    <Setter.Value>\n'
            '      <Unknown />\n'
            '      <ControlTemplate TargetType="Button"><Grid /></ControlTemplate>\n'
            '    </Setter.Value>\n'
            '  </Setter>\n'
            '</Style>\n'
        )
        res_fb, path_fb = self._run_fixture(xaml_first_bad)
        self.assertNotEqual(res_fb.returncode, 0)
        self.assertIn(f"{path_fb}:4:", res_fb.stderr)

        # Vendor-prefixed VisualState Setter Target must be rejected on its exact line, while valid (Border.Background) is accepted.
        xaml_vs_pfx = (
            '<ControlTemplate xmlns:vendor="urn:vendor" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter\n'
            '      Target="R.vendor:Opacity" Value="0" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_vsp, path_vsp = self._run_fixture(xaml_vs_pfx)
        self.assertNotEqual(res_vsp.returncode, 0)
        self.assertIn(f"{path_vsp}:4:", res_vsp.stderr)

        xaml_border_bg = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Border Name="B"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <ObjectAnimationUsingKeyFrames Storyboard.TargetName="B" Storyboard.TargetProperty="(Border.Background)">\n'
            '      <DiscreteObjectKeyFrame KeyTime="0" Value="{x:Null}" />\n'
            '    </ObjectAnimationUsingKeyFrames>\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Border>\n'
            '</ControlTemplate>\n'
        )
        res_bbg, _ = self._run_fixture(xaml_border_bg)
        self.assertEqual(res_bbg.returncode, 0, res_bbg.stderr)

        # Keyframe-only property (KeyTime) must be rejected on VisualState Setter Target, while attached (Grid.Row) is accepted.
        xaml_kt = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter\n'
            '      Target="R.KeyTime" Value="0" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_kt, path_kt = self._run_fixture(xaml_kt)
        self.assertNotEqual(res_kt.returncode, 0)
        self.assertIn(f"{path_kt}:4:", res_kt.stderr)

        xaml_grid_row = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(Grid.Row)" Value="1" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_gr, _ = self._run_fixture(xaml_grid_row)
        self.assertEqual(res_gr.returncode, 0, res_gr.stderr)

        # Element-incompatible properties (R.Text, R.Duration), XAML directives (R.Load), missing target parts (Missing.Text), and brush paths (R.(Fill.Color)) must fail on line 4.
        for bad_target in ("R.Text", "R.Duration", "R.Load", "R.DeferLoadStrategy", "Missing.Text", "R.(Fill.Color)"):
            xaml_incompat = (
                '<ControlTemplate TargetType="Button">\n'
                '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
                '    <Setter\n'
                f'      Target="{bad_target}" Value="0" />\n'
                '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
                '</ControlTemplate>\n'
            )
            res_inc, path_inc = self._run_fixture(xaml_incompat)
            self.assertNotEqual(res_inc.returncode, 0, f"{bad_target} should be rejected on Grid")
            self.assertIn(f"{path_inc}:4:", res_inc.stderr)

        # Inherited Control/ContentControl/Panel properties on Thumb, ScrollViewer, ItemsStackPanel, and Button must be accepted.
        res_thumb, _ = self._run_fixture('<ControlTemplate TargetType="Button"><Thumb Padding="0" /></ControlTemplate>\n')
        self.assertEqual(res_thumb.returncode, 0, res_thumb.stderr)
        res_sv_c, _ = self._run_fixture('<ControlTemplate TargetType="Button"><ScrollViewer Content="hello" /></ControlTemplate>\n')
        self.assertEqual(res_sv_c.returncode, 0, res_sv_c.stderr)
        res_isp, _ = self._run_fixture('<ControlTemplate TargetType="Button"><ItemsStackPanel Background="Red" /></ControlTemplate>\n')
        self.assertEqual(res_isp.returncode, 0, res_isp.stderr)
        res_btn_ts, _ = self._run_fixture('<ControlTemplate TargetType="Button"><Button IsTextScaleFactorEnabled="True" /></ControlTemplate>\n')
        self.assertEqual(res_btn_ts.returncode, 0, res_btn_ts.stderr)

        # Property-only VisualState.Setters must reject directives, Duration, and owner-incompatible properties; unqualified Load/Key must be rejected.
        for bad_prop in ("Load", "Duration", "RadiusX", "Glyph", "Rect"):
            xaml_vp = (
                '<ControlTemplate TargetType="Button">\n'
                '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
                '    <Setter\n'
                f'      Property="{bad_prop}" Value="1" />\n'
                '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
                '</ControlTemplate>\n'
            )
            res_vp, path_vp = self._run_fixture(xaml_vp)
            self.assertNotEqual(res_vp.returncode, 0, f"Property={bad_prop} should be rejected")
            self.assertIn(f"{path_vp}:4:", res_vp.stderr)

        xaml_unq_load = '<ControlTemplate TargetType="Button">\n  <Grid\n    Load="True" />\n</ControlTemplate>\n'
        res_ul, path_ul = self._run_fixture(xaml_unq_load)
        self.assertNotEqual(res_ul.returncode, 0)
        self.assertIn(f"{path_ul}:3:", res_ul.stderr)

        xaml_unq_key = (
            '<Style\n'
            '  Key="Bogus" TargetType="Button">\n'
            '  <Setter Property="Template"><Setter.Value><ControlTemplate TargetType="Button"><Grid /></ControlTemplate></Setter.Value></Setter>\n'
            '</Style>\n'
        )
        res_uk, path_uk = self._run_fixture(xaml_unq_key)
        self.assertNotEqual(res_uk.returncode, 0)
        self.assertIn(f"{path_uk}:2:", res_uk.stderr)

        # Unqualified Name on Style and storyboard animating RadiusX on a Grid must be rejected; ListViewItem.Content and TextBox.Text setters must be accepted.
        xaml_unq_sname = (
            '<Style\n'
            '  Name="Bogus" TargetType="Button">\n'
            '  <Setter Property="Template"><Setter.Value><ControlTemplate TargetType="Button"><Grid /></ControlTemplate></Setter.Value></Setter>\n'
            '</Style>\n'
        )
        res_usn, path_usn = self._run_fixture(xaml_unq_sname)
        self.assertNotEqual(res_usn.returncode, 0)
        self.assertIn(f"{path_usn}:2:", res_usn.stderr)

        xaml_anim_owner = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimation Storyboard.TargetName="R"\n'
            '      Storyboard.TargetProperty="RadiusX" To="4" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_ao, path_ao = self._run_fixture(xaml_anim_owner)
        self.assertNotEqual(res_ao.returncode, 0)
        self.assertIn(f"{path_ao}:4:", res_ao.stderr)

        for target_type, prop_name in (
            ("ListViewItem", "Content"),
            ("TextBox", "Text"),
            ("TextBox", "MaxHeight"),
            ("TextBox", "PlaceholderForeground"),
            ("TextBox", "DataContext"),
        ):
            xaml_ok_setter = (
                f'<ControlTemplate TargetType="{target_type}">\n'
                '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
                f'    <Setter Property="{prop_name}" Value="hi" />\n'
                '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
                '</ControlTemplate>\n'
            )
            res_ok, _ = self._run_fixture(xaml_ok_setter)
            self.assertEqual(res_ok.returncode, 0, res_ok.stderr)

        # Unqualified Name on Storyboard, stale Storyboard.TargetName, and wrong-owner compound TargetProperty must be rejected.
        xaml_unq_sb_name = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S">\n'
            '    <Storyboard Name="Test" />\n'
            '  </VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_sbn, path_sbn = self._run_fixture(xaml_unq_sb_name)
        self.assertNotEqual(res_sbn.returncode, 0)
        self.assertIn(f"{path_sbn}:3:", res_sbn.stderr)

        xaml_stale_target = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimation Storyboard.TargetName="Missing"\n'
            '      Storyboard.TargetProperty="Opacity" To="0" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_st, path_st = self._run_fixture(xaml_stale_target)
        self.assertNotEqual(res_st.returncode, 0)
        self.assertIn(f"{path_st}:3:", res_st.stderr)

        xaml_wrong_compound = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimation Storyboard.TargetName="R"\n'
            '      Storyboard.TargetProperty="(TranslateTransform.X)" To="4" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_wc, path_wc = self._run_fixture(xaml_wrong_compound)
        self.assertNotEqual(res_wc.returncode, 0)
        self.assertIn(f"{path_wc}:4:", res_wc.stderr)

        # Wrong animation attribute by kind, unqualified Ignorable, cross-control Style setter, and dotted brush TargetProperty.
        xaml_bad_anim_attr = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimation Storyboard.TargetName="R" Storyboard.TargetProperty="Opacity"\n'
            '      Direction="Left" To="0" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_baa, path_baa = self._run_fixture(xaml_bad_anim_attr)
        self.assertNotEqual(res_baa.returncode, 0)
        self.assertIn(f"{path_baa}:4:", res_baa.stderr)

        xaml_unq_ignorable = (
            '<ResourceDictionary Ignorable="d">\n'
            '  <Style TargetType="Button">\n'
            '    <Setter Property="Template"><Setter.Value><ControlTemplate TargetType="Button"><Grid /></ControlTemplate></Setter.Value></Setter>\n'
            '  </Style>\n'
            '</ResourceDictionary>\n'
        )
        res_ui, path_ui = self._run_fixture(xaml_unq_ignorable)
        self.assertNotEqual(res_ui.returncode, 0)
        self.assertIn(f"{path_ui}:1:", res_ui.stderr)

        xaml_style_cross = (
            '<Style TargetType="Button">\n'
            '  <Setter Property="MaxLength" Value="1" />\n'
            '  <Setter Property="Template"><Setter.Value><ControlTemplate TargetType="Button"><Grid /></ControlTemplate></Setter.Value></Setter>\n'
            '</Style>\n'
        )
        res_sc, path_sc = self._run_fixture(xaml_style_cross)
        self.assertNotEqual(res_sc.returncode, 0)
        self.assertIn(f"{path_sc}:2:", res_sc.stderr)

        xaml_dotted_brush_ok = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Border Name="B"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <ColorAnimationUsingKeyFrames Storyboard.TargetName="B" Storyboard.TargetProperty="Background.Color" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Border>\n'
            '</ControlTemplate>\n'
        )
        res_dbo, _ = self._run_fixture(xaml_dotted_brush_ok)
        self.assertEqual(res_dbo.returncode, 0, res_dbo.stderr)

        # KeySpline on LinearDoubleKeyFrame must be rejected; Grid.ChildrenTransitions and RepositionThemeAnimation.FromVerticalOffset must be accepted.
        xaml_bad_kf_spline = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimationUsingKeyFrames Storyboard.TargetName="R" Storyboard.TargetProperty="Opacity">\n'
            '      <LinearDoubleKeyFrame KeyTime="0" Value="1" KeySpline="0,0 1,1" />\n'
            '    </DoubleAnimationUsingKeyFrames>\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_bks, path_bks = self._run_fixture(xaml_bad_kf_spline)
        self.assertNotEqual(res_bks.returncode, 0)
        self.assertIn(f"{path_bks}:4:", res_bks.stderr)

        xaml_grid_ct = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.ChildrenTransitions" Value="{x:Null}" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_gct, _ = self._run_fixture(xaml_grid_ct)
        self.assertEqual(res_gct.returncode, 0, res_gct.stderr)

        xaml_reposition_v = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <RepositionThemeAnimation TargetName="R" FromVerticalOffset="4" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_rv, _ = self._run_fixture(xaml_reposition_v)
        self.assertEqual(res_rv.returncode, 0, res_rv.stderr)

        # ListViewItemPresenter derives from ContentPresenter (not Panel): reject ChildrenTransitions, accept CharacterSpacing.
        xaml_lvip_bad = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="ListViewItem">\n'
            '  <ListViewItemPresenter Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.ChildrenTransitions" Value="{x:Null}" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></ListViewItemPresenter>\n'
            '</ControlTemplate>\n'
        )
        res_lvb, path_lvb = self._run_fixture(xaml_lvip_bad)
        self.assertNotEqual(res_lvb.returncode, 0)
        self.assertIn(f"{path_lvb}:3:", res_lvb.stderr)

        xaml_lvip_ok = (
            '<ControlTemplate TargetType="ListViewItem">\n'
            '  <ListViewItemPresenter Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.CharacterSpacing" Value="10" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></ListViewItemPresenter>\n'
            '</ControlTemplate>\n'
        )
        res_lvo, _ = self._run_fixture(xaml_lvip_ok)
        self.assertEqual(res_lvo.returncode, 0, res_lvo.stderr)

        # RepositionThemeAnimation must preserve horizontal and vertical axes in emitted C for both literal and bound offsets, including mixed pairs.
        sys.path.insert(0, str(ROOT / "tools" / "winui"))
        import templates as tpl_mod

        def compile_reposition(attrs):
            c = tpl_mod.Compiler()
            c.compile_control_template(
                tpl_mod.parse_xaml(
                    '<ControlTemplate TargetType="Button"><Grid Name="R"><VisualStateManager.VisualStateGroups>'
                    '<VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>'
                    f'<RepositionThemeAnimation TargetName="R" {attrs} />'
                    '</Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid></ControlTemplate>',
                    "rep.xaml",
                ),
                "rep",
                "Button",
                (0, 0),
                None,
            )
            return c

        c_h = compile_reposition('FromHorizontalOffset="4"')
        c_v = compile_reposition('FromVerticalOffset="4"')
        emitted_h = tpl_mod.emit(c_h)["template_data.c"]
        emitted_v = tpl_mod.emit(c_v)["template_data.c"]
        self.assertIn(
            'true, false, false, {ASTRA_TVAL_FIXED, 262144, 0, 0, 0, NULL, NULL}, {ASTRA_TVAL_NONE, 0, 0, 0, 0, NULL, NULL}',
            emitted_h,
        )
        self.assertIn(
            'false, true, false, {ASTRA_TVAL_NONE, 0, 0, 0, 0, NULL, NULL}, {ASTRA_TVAL_FIXED, 262144, 0, 0, 0, NULL, NULL}',
            emitted_v,
        )

        c_bh = compile_reposition('FromHorizontalOffset="{Binding Offset}"')
        c_bv = compile_reposition('FromVerticalOffset="{Binding Offset}"')
        emitted_bh = tpl_mod.emit(c_bh)["template_data.c"]
        emitted_bv = tpl_mod.emit(c_bv)["template_data.c"]
        self.assertIn(
            'true, false, false, {ASTRA_TVAL_BINDING, ASTRA_BIND_DATA, ASTRA_BIND_ONE_WAY, 0, 0, "Offset", NULL}, {ASTRA_TVAL_NONE, 0, 0, 0, 0, NULL, NULL}',
            emitted_bh,
        )
        self.assertIn(
            'false, true, false, {ASTRA_TVAL_NONE, 0, 0, 0, 0, NULL, NULL}, {ASTRA_TVAL_BINDING, ASTRA_BIND_DATA, ASTRA_BIND_ONE_WAY, 0, 0, "Offset", NULL}',
            emitted_bv,
        )

        c_mix = compile_reposition('FromHorizontalOffset="{Binding Offset}" FromVerticalOffset="4"')
        emitted_mix = tpl_mod.emit(c_mix)["template_data.c"]
        self.assertIn(
            'true, true, false, {ASTRA_TVAL_BINDING, ASTRA_BIND_DATA, ASTRA_BIND_ONE_WAY, 0, 0, "Offset", NULL}, {ASTRA_TVAL_FIXED, 262144, 0, 0, 0, NULL, NULL}',
            emitted_mix,
        )

        # Read-only TextBox.ProofingMenuFlyout must be rejected; inherited (FrameworkElement.Width) animation on Grid must be accepted.
        xaml_ro_prop = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="TextBox">\n'
            '  <Grid><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Property="ProofingMenuFlyout" Value="{x:Null}" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_ro, path_ro = self._run_fixture(xaml_ro_prop)
        self.assertNotEqual(res_ro.returncode, 0)
        self.assertIn(f"{path_ro}:3:", res_ro.stderr)

        xaml_fe_width = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimation Storyboard.TargetName="R" Storyboard.TargetProperty="(FrameworkElement.Width)" EnableDependentAnimation="True" To="40" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_fw, _ = self._run_fixture(xaml_fe_width)
        self.assertEqual(res_fw.returncode, 0, res_fw.stderr)

        # (UIElement.Width) must be rejected (Width is declared on FrameworkElement, not UIElement) in both animations and setters, while R.(FrameworkElement.Width) setter must be accepted.
        xaml_uie_width = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimation Storyboard.TargetName="R" Storyboard.TargetProperty="(UIElement.Width)" EnableDependentAnimation="True" To="40" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_uw, path_uw = self._run_fixture(xaml_uie_width)
        self.assertNotEqual(res_uw.returncode, 0)
        self.assertIn(f"{path_uw}:3:", res_uw.stderr)

        xaml_uie_width_setter = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(UIElement.Width)" Value="40" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_uws, path_uws = self._run_fixture(xaml_uie_width_setter)
        self.assertNotEqual(res_uws.returncode, 0)
        self.assertIn(f"{path_uws}:3:", res_uws.stderr)

        xaml_fe_width_setter = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(FrameworkElement.Width)" Value="40" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_fws, _ = self._run_fixture(xaml_fe_width_setter)
        self.assertEqual(res_fws.returncode, 0, res_fws.stderr)

        # Panel does not declare Grid-only Padding/BorderBrush/CornerRadius, while Grid does; Geometry declares Transform inherited by RectangleGeometry.
        xaml_panel_pad = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(Panel.Padding)" Value="4" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_pp, path_pp = self._run_fixture(xaml_panel_pad)
        self.assertNotEqual(res_pp.returncode, 0)
        self.assertIn(f"{path_pp}:3:", res_pp.stderr)

        xaml_grid_pad = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(Grid.Padding)" Value="4" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_gp, _ = self._run_fixture(xaml_grid_pad)
        self.assertEqual(res_gp.returncode, 0, res_gp.stderr)

        xaml_geom_tf = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="Button">\n'
            '  <Border><Border.Clip><RectangleGeometry x:Name="ClipGeometry" Rect="0,0,10,10" /></Border.Clip><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="ClipGeometry.(Geometry.Transform)" Value="{x:Null}" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Border>\n'
            '</ControlTemplate>\n'
        )
        res_gt, _ = self._run_fixture(xaml_geom_tf)
        self.assertEqual(res_gt.returncode, 0, res_gt.stderr)

        # Class-level schema invariant: base types and concrete types must exclude non-XAML/descendant-only members.
        self.assertFalse({"Padding", "BorderBrush", "CornerRadius"} & tpl_mod.TYPE_PROPS["Panel"])
        self.assertFalse({"Width", "Height", "Margin"} & tpl_mod.TYPE_PROPS["UIElement"])
        self.assertIn("Transform", tpl_mod.TYPE_PROPS["Geometry"])
        self.assertFalse({"RadiusX", "RadiusY"} & tpl_mod.TYPE_PROPS["RectangleGeometry"])

        # CoreOnly RectangleGeometry.RadiusX must be rejected; namespace-qualified R.(c:Panel.Background) must be accepted for valid WinUI ns and rejected for foreign ns.
        xaml_rg_rx = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="Button">\n'
            '  <Border><Border.Clip><RectangleGeometry x:Name="R" Rect="0,0,10,10" /></Border.Clip><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(RectangleGeometry.RadiusX)" Value="4" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Border>\n'
            '</ControlTemplate>\n'
        )
        res_rgrx, path_rgrx = self._run_fixture(xaml_rg_rx)
        self.assertNotEqual(res_rgrx.returncode, 0)
        self.assertIn(f"{path_rgrx}:3:", res_rgrx.stderr)

        xaml_ns_panel_ok = (
            '<ControlTemplate xmlns:c="using:Microsoft.UI.Xaml.Controls" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(c:Panel.Background)" Value="Red" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_npo, _ = self._run_fixture(xaml_ns_panel_ok)
        self.assertEqual(res_npo.returncode, 0, res_npo.stderr)

        xaml_ns_panel_bad = (
            '<ControlTemplate xmlns:v="urn:vendor" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(v:Panel.Background)" Value="Red" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_npb, path_npb = self._run_fixture(xaml_ns_panel_bad)
        self.assertNotEqual(res_npb.returncode, 0)
        self.assertIn(f"{path_npb}:3:", res_npb.stderr)

        # Full OWNER_NAMESPACE table invariant: changing any owner's WinUI namespace must fail this test.
        expected_owner_ns = {
            "UIElement": "using:Microsoft.UI.Xaml",
            "FrameworkElement": "using:Microsoft.UI.Xaml",
            "BrushTransition": "using:Microsoft.UI.Xaml",
            "Panel": "using:Microsoft.UI.Xaml.Controls",
            "Grid": "using:Microsoft.UI.Xaml.Controls",
            "Canvas": "using:Microsoft.UI.Xaml.Controls",
            "Viewbox": "using:Microsoft.UI.Xaml.Controls",
            "UniformGrid": "using:Microsoft.UI.Xaml.Controls",
            "WrapPanel": "using:Microsoft.UI.Xaml.Controls",
            "RelativePanel": "using:Microsoft.UI.Xaml.Controls",
            "VariableSizedWrapGrid": "using:Microsoft.UI.Xaml.Controls",
            "ItemsWrapGrid": "using:Microsoft.UI.Xaml.Controls",
            "Border": "using:Microsoft.UI.Xaml.Controls",
            "ContentPresenter": "using:Microsoft.UI.Xaml.Controls",
            "TextBlock": "using:Microsoft.UI.Xaml.Controls",
            "Button": "using:Microsoft.UI.Xaml.Controls",
            "ScrollViewer": "using:Microsoft.UI.Xaml.Controls",
            "ToggleSwitch": "using:Microsoft.UI.Xaml.Controls",
            "TextBox": "using:Microsoft.UI.Xaml.Controls",
            "ListView": "using:Microsoft.UI.Xaml.Controls",
            "ListViewItem": "using:Microsoft.UI.Xaml.Controls",
            "FontIcon": "using:Microsoft.UI.Xaml.Controls",
            "IconElement": "using:Microsoft.UI.Xaml.Controls",
            "ItemsStackPanel": "using:Microsoft.UI.Xaml.Controls",
            "ItemsPresenter": "using:Microsoft.UI.Xaml.Controls",
            "RowDefinition": "using:Microsoft.UI.Xaml.Controls",
            "ColumnDefinition": "using:Microsoft.UI.Xaml.Controls",
            "Control": "using:Microsoft.UI.Xaml.Controls",
            "ContentControl": "using:Microsoft.UI.Xaml.Controls",
            "ItemsControl": "using:Microsoft.UI.Xaml.Controls",
            "ListViewBase": "using:Microsoft.UI.Xaml.Controls",
            "Canvas": "using:Microsoft.UI.Xaml.Controls",
            "AnimatedIcon": "using:Microsoft.UI.Xaml.Controls",
            "ButtonBase": "using:Microsoft.UI.Xaml.Controls.Primitives",
            "Selector": "using:Microsoft.UI.Xaml.Controls.Primitives",
            "SelectorItem": "using:Microsoft.UI.Xaml.Controls.Primitives",
            "Thumb": "using:Microsoft.UI.Xaml.Controls.Primitives",
            "ListViewItemPresenter": "using:Microsoft.UI.Xaml.Controls.Primitives",
            "Shape": "using:Microsoft.UI.Xaml.Shapes",
            "Rectangle": "using:Microsoft.UI.Xaml.Shapes",
            "Path": "using:Microsoft.UI.Xaml.Shapes",
            "Geometry": "using:Microsoft.UI.Xaml.Media",
            "RectangleGeometry": "using:Microsoft.UI.Xaml.Media",
            "Transform": "using:Microsoft.UI.Xaml.Media",
            "TranslateTransform": "using:Microsoft.UI.Xaml.Media",
            "ScaleTransform": "using:Microsoft.UI.Xaml.Media",
            "CompositeTransform": "using:Microsoft.UI.Xaml.Media",
            "SolidColorBrush": "using:Microsoft.UI.Xaml.Media",
            "Transition": "using:Microsoft.UI.Xaml.Media.Animation",
            "AddDeleteThemeTransition": "using:Microsoft.UI.Xaml.Media.Animation",
            "ContentThemeTransition": "using:Microsoft.UI.Xaml.Media.Animation",
            "ReorderThemeTransition": "using:Microsoft.UI.Xaml.Media.Animation",
            "EntranceThemeTransition": "using:Microsoft.UI.Xaml.Media.Animation",
            "PopupThemeTransition": "using:Microsoft.UI.Xaml.Media.Animation",
            "RepositionThemeTransition": "using:Microsoft.UI.Xaml.Media.Animation",
            "NavigationThemeTransition": "using:Microsoft.UI.Xaml.Media.Animation",
            "NavigationTransitionInfo": "using:Microsoft.UI.Xaml.Media.Animation",
            "DrillInNavigationTransitionInfo": "using:Microsoft.UI.Xaml.Media.Animation",
            "SlideNavigationTransitionInfo": "using:Microsoft.UI.Xaml.Media.Animation",
            "SuppressNavigationTransitionInfo": "using:Microsoft.UI.Xaml.Media.Animation",
            "AutomationProperties": "using:Microsoft.UI.Xaml.Automation",
        }
        self.assertEqual(tpl_mod.OWNER_NAMESPACE, expected_owner_ns)
        self.assertTrue(tpl_mod.ALL_OWNER_TYPES <= set(tpl_mod.OWNER_NAMESPACE))

        # Double-dotted R.(c:Grid.Grid.Row) must be rejected; R.(c:TextBlock.TextTrimming) must be accepted.
        xaml_double_dot = (
            '<ControlTemplate xmlns:c="using:Microsoft.UI.Xaml.Controls" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(c:Grid.Grid.Row)" Value="1" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_dd, path_dd = self._run_fixture(xaml_double_dot)
        self.assertNotEqual(res_dd.returncode, 0)
        self.assertIn(f"{path_dd}:3:", res_dd.stderr)

        xaml_tb_trim = (
            '<ControlTemplate xmlns:c="using:Microsoft.UI.Xaml.Controls" TargetType="Button">\n'
            '  <TextBlock Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(c:TextBlock.TextTrimming)" Value="CharacterEllipsis" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></TextBlock>\n'
            '</ControlTemplate>\n'
        )
        res_tbt, _ = self._run_fixture(xaml_tb_trim)
        self.assertEqual(res_tbt.returncode, 0, res_tbt.stderr)

        xaml_sv_attached = (
            '<ControlTemplate xmlns:c="using:Microsoft.UI.Xaml.Controls" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(c:ScrollViewer.IsZoomChainingEnabled)" Value="False" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_sva, _ = self._run_fixture(xaml_sv_attached)
        self.assertEqual(res_sva.returncode, 0, res_sva.stderr)

        xaml_ap_id = (
            '<ControlTemplate xmlns:c="using:Microsoft.UI.Xaml.Automation" TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(c:AutomationProperties.AutomationId)" Value="SubmitButton" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_api, _ = self._run_fixture(xaml_ap_id)
        self.assertEqual(res_api.returncode, 0, res_api.stderr)
        xaml_bt_ok = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" xmlns:c="using:Microsoft.UI.Xaml" TargetType="Button">\n'
            '  <ContentPresenter><ContentPresenter.BackgroundTransition><BrushTransition x:Name="R" /></ContentPresenter.BackgroundTransition><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(c:BrushTransition.Duration)" Value="0:0:0.1" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></ContentPresenter>\n'
            '</ControlTemplate>\n'
        )
        res_bto, _ = self._run_fixture(xaml_bt_ok)
        self.assertEqual(res_bto.returncode, 0, res_bto.stderr)

        xaml_bt_bad = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" xmlns:c="using:Microsoft.UI.Xaml.Media" TargetType="Button">\n'
            '  <ContentPresenter><ContentPresenter.BackgroundTransition><BrushTransition x:Name="R" /></ContentPresenter.BackgroundTransition><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.(c:BrushTransition.Duration)" Value="0:0:0.1" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></ContentPresenter>\n'
            '</ControlTemplate>\n'
        )
        res_btb, path_btb = self._run_fixture(xaml_bt_bad)
        self.assertNotEqual(res_btb.returncode, 0)
        self.assertIn(f"{path_btb}:3:", res_btb.stderr)

        # Unqualified TargetName on DoubleAnimation must be rejected; UIElement.AccessKeyScopeOwner on ListViewItemPresenter must be accepted.
        xaml_unq_tn = (
            '<ControlTemplate TargetType="Button">\n'
            '  <Grid Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><Storyboard>\n'
            '    <DoubleAnimation TargetName="R" Storyboard.TargetProperty="Opacity" To="0" />\n'
            '  </Storyboard></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></Grid>\n'
            '</ControlTemplate>\n'
        )
        res_utn, path_utn = self._run_fixture(xaml_unq_tn)
        self.assertNotEqual(res_utn.returncode, 0)
        self.assertIn(f"{path_utn}:3:", res_utn.stderr)

        xaml_akso = (
            '<ControlTemplate xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="ListViewItem">\n'
            '  <ListViewItemPresenter Name="R"><VisualStateManager.VisualStateGroups><VisualStateGroup Name="G"><VisualState Name="S"><VisualState.Setters>\n'
            '    <Setter Target="R.AccessKeyScopeOwner" Value="{x:Null}" />\n'
            '  </VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups></ListViewItemPresenter>\n'
            '</ControlTemplate>\n'
        )
        res_akso, _ = self._run_fixture(xaml_akso)
        self.assertEqual(res_akso.returncode, 0, res_akso.stderr)


EDGE_LIMIT = 1
STANDARD_DARK_CORNER_LIMIT = 3
STANDARD_LIGHT_CORNER_LIMIT = 6
ACCENT_CORNER_LIMIT = 14
PROBE_LIMIT = 40

ACCENT_KEYS = (
    "Accent", "AccentLight1", "AccentLight2", "AccentLight3",
    "AccentDark1", "AccentDark2", "AccentDark3",
)

EXPECTED_CASES = [
    *[
        ("button_case", control, state, theme, 1.0, 160, 64, None, f"{control}-{state}-{theme}.bgra")
        for theme in ("Dark", "Light")
        for control in ("button", "accent")
        for state in ("Normal", "PointerOver", "Pressed", "Disabled")
    ],
    ("probe", "probe-r4-s1", None, None, 1.0, 64, 64, [4, 4, 4, 4], "probe-r4-s1.bgra"),
    ("probe", "probe-r4-s15", None, None, 1.5, 64, 64, [4, 4, 4, 4], "probe-r4-s15.bgra"),
    ("probe", "probe-r4-s2", None, None, 2.0, 64, 64, [4, 4, 4, 4], "probe-r4-s2.bgra"),
    ("probe", "probe-r8-s1", None, None, 1.0, 64, 64, [8, 8, 8, 8], "probe-r8-s1.bgra"),
    ("probe", "probe-r8-s15", None, None, 1.5, 64, 64, [8, 8, 8, 8], "probe-r8-s15.bgra"),
    ("probe", "probe-r8-s2", None, None, 2.0, 64, 64, [8, 8, 8, 8], "probe-r8-s2.bgra"),
    ("probe", "probe-r16-s1", None, None, 1.0, 64, 64, [16, 16, 16, 16], "probe-r16-s1.bgra"),
    ("probe", "probe-r16-s15", None, None, 1.5, 64, 64, [16, 16, 16, 16], "probe-r16-s15.bgra"),
    ("probe", "probe-r16-s2", None, None, 2.0, 64, 64, [16, 16, 16, 16], "probe-r16-s2.bgra"),
    ("probe", "probe-asym-s1", None, None, 1.0, 64, 64, [16, 0, 0, 0], "probe-asym-s1.bgra"),
]


LEGACY_CASE_IDS = [
    *[
        f"{control}-{state}-{theme}"
        for theme in ("Dark", "Light")
        for control in ("button", "accent")
        for state in ("Normal", "PointerOver", "Pressed", "Disabled")
    ],
    "probe-r4-s1", "probe-r4-s15", "probe-r4-s2",
    "probe-r8-s1", "probe-r8-s15", "probe-r8-s2",
    "probe-r16-s1", "probe-r16-s15", "probe-r16-s2",
    "probe-asym-s1",
]


def select_legacy_cases(manifest):
    """Select the 26 legacy button + probe cases in control-shots.exe emission order by stable ID."""
    by_id = {}
    for c in manifest.get("cases", []):
        cid = c.get("id") or (c.get("name") if c.get("control") == "probe" else f"{c.get('control')}-{c.get('state')}-{c.get('theme')}")
        if cid in by_id:
            raise ValueError(f"duplicate case id in manifest: {cid!r}")
        by_id[cid] = c
    missing = [cid for cid in LEGACY_CASE_IDS if cid not in by_id]
    if missing:
        raise ValueError(f"manifest missing required legacy cases: {missing}")
    return [by_id[cid] for cid in LEGACY_CASE_IDS]


def validate_manifest(manifest):
    """Verify the reference manifest independently of its own count and ordering."""
    accents = manifest.get("accents", {})
    accent_args = []
    for key in ACCENT_KEYS:
        val = accents.get(key)
        if not isinstance(val, str) or len(val) != 8 or any(ch not in "0123456789abcdefABCDEF" for ch in val):
            raise ValueError(f"missing or malformed accent shade {key}: {val!r}")
        accent_args.append(val)
    cases = manifest.get("cases", [])
    files = []
    ids = []
    for case in cases:
        if case.get("basis") == "compiled-template":
            cid = case.get("id")
            if not cid or not case.get("template") or "verified_elements" not in case or "verified_states" not in case:
                raise ValueError(f"compiled-template case missing required fields: {case}")
            ids.append(cid)
            continue
        scale = case.get("scale")
        lw, lh = case.get("logical_width"), case.get("logical_height")
        w, h = case.get("width"), case.get("height")
        fn = case.get("file")
        if scale is None or lw is None or lh is None or w is None or h is None or not fn:
            raise ValueError(f"case missing scale, file or dimensions: {case}")
        if w != round(lw * scale) or h != round(lh * scale):
            raise ValueError(
                f"dimension/scale mismatch for {fn}: "
                f"{w}x{h} != round({lw}x{lh} * {scale})"
            )
        cid = case.get("id") or (case.get("name") if case.get("control") == "probe" else f"{case.get('control')}-{case.get('state')}-{case.get('theme')}")
        ids.append(cid)
        files.append(fn)
    if len(files) != len(set(files)):
        raise ValueError("duplicate reference filename in manifest")
    if len(ids) != len(set(ids)):
        raise ValueError("duplicate case identity in manifest")
    legacy = select_legacy_cases(manifest)
    legacy_idents = []
    for case in legacy:
        scale, lw, lh, fn = case["scale"], case["logical_width"], case["logical_height"], case["file"]
        if case.get("control") == "probe":
            legacy_idents.append(("probe", case.get("name"), None, None, float(scale), lw, lh, case.get("radii"), fn))
        else:
            legacy_idents.append(("button_case", case.get("control"), case.get("state"), case.get("theme"), float(scale), lw, lh, None, fn))
    if legacy_idents != EXPECTED_CASES:
        raise ValueError("legacy 26 cases differ from expected identities")
    return accent_args


def nearest_upscale(raw, sw, sh, dw, dh):
    """Nearest-neighbour upscale a BGRA buffer from sw x sh to dw x dh."""
    out = bytearray(dw * dh * 4)
    for dy in range(dh):
        sy = min(sh - 1, int(dy * sh / dh))
        for dx in range(dw):
            sx = min(sw - 1, int(dx * sw / dw))
            dst = (dy * dw + dx) * 4
            src = (sy * sw + sx) * 4
            out[dst:dst + 4] = raw[src:src + 4]
    return bytes(out)


def check_scaled_control_capture(case, raw):
    """Verify a scaled button capture was vector-rasterized rather than bilinearly or nearest-neighbour enlarged."""
    w, h = case["width"], case["height"]
    scale = float(case["scale"])
    if scale <= 1.0:
        return
    # 1. Straight vertical edge at x = round(20 * scale), y = h // 2 must jump cleanly from background
    #    (Dark: 32 -> >= 46; Light: 243 -> <= 235) with zero bilinear pre-edge blur at x - 1.
    y_mid = h // 2
    x_edge = round(20 * scale)
    bg_before = raw[(y_mid * w + (x_edge - 1)) * 4]
    edge_px = raw[(y_mid * w + x_edge) * 4]
    is_light = case.get("theme") == "Light"
    if is_light:
        if bg_before != 243 or edge_px > 235:
            raise ValueError(f"{case['id']}: blurry edge at ({x_edge},{y_mid}): before={bg_before}, edge={edge_px}")
    else:
        if bg_before != 32 or edge_px < 46:
            raise ValueError(f"{case['id']}: blurry edge at ({x_edge},{y_mid}): before={bg_before}, edge={edge_px}")

    # 2. Catch nearest-neighbour block enlargement:
    #    - At 1.5x, a 1px logical border has fractional 1.5px coverage at x_edge+1 (between 45 and 48, not solid 48).
    #    - At integer scales k >= 2, the top-left rounded corner (x in [x_edge, x_edge+4*k), y in [y_top, y_top+4*k))
    #      must NOT consist solely of uniform k x k duplicated blocks.
    if abs(scale - 1.5) < 1e-6:
        next_px = raw[(y_mid * w + (x_edge + 1)) * 4]
        if next_px == edge_px:
            raise ValueError(f"{case['id']}: 1.5x border shows nearest-neighbour duplication ({edge_px}, {next_px})")
    elif abs(scale - round(scale)) < 1e-6 and round(scale) >= 2:
        k = int(round(scale))
        y_top = round(16 * scale)
        non_block = 0
        for by in range(4):
            for bx in range(4):
                x0, y0 = x_edge + bx * k, y_top + by * k
                vals = {raw[((y0 + dy) * w + (x0 + dx)) * 4] for dy in range(k) for dx in range(k)}
                if len(vals) > 1:
                    non_block += 1
        if non_block == 0:
            raise ValueError(f"{case['id']}: {k}x corner consists purely of uniform {k}x{k} nearest-neighbour blocks")


def check_probe_crispness(case, raw):
    """Catch bilinearly upscaled captures by requiring crisp 0->255 transitions on straight edges.

    Nearest-neighbour enlargement is caught separately by the full-frame pixel comparison against the SDK.
    """
    w, h = case["width"], case["height"]
    scale = case["scale"]
    bw = round(case["box_width"] * scale)
    bh = round(case["box_height"] * scale)
    bx0 = (w - bw) // 2
    by0 = (h - bh) // 2
    bx1 = bx0 + bw
    by1 = by0 + bh
    mid_x = w // 2
    mid_y = h // 2
    # Top and bottom midpoints must transition cleanly 0 -> 255 without bilinear blur.
    checks = [
        ("top-out", mid_x, by0 - 1, 0),
        ("top-in", mid_x, by0, 255),
        ("bot-in", mid_x, by1 - 1, 255),
        ("bot-out", mid_x, by1, 0),
        ("right-in", bx1 - 1, mid_y, 255),
        ("right-out", bx1, mid_y, 0),
    ]
    if case["radii"][0] == case["radii"][3]:
        checks.extend([("left-out", bx0 - 1, mid_y, 0), ("left-in", bx0, mid_y, 255)])
    for label, x, y, expected in checks:
        got = raw[(y * w + x) * 4]
        if got != expected:
            raise ValueError(f"{case['name']} {label} at ({x},{y}): expected {expected}, got {got}")


def bilinear_upscale(raw, sw, sh, dw, dh):
    """Bilinearly upscale a BGRA buffer from sw x sh to dw x dh (simulating the cheaper substitute)."""
    out = bytearray(dw * dh * 4)
    for dy in range(dh):
        sy = (dy + 0.5) * sh / dh - 0.5
        y0 = max(0, min(sh - 1, int(sy)))
        y1 = min(sh - 1, y0 + 1)
        fy = max(0.0, min(1.0, sy - y0))
        for dx in range(dw):
            sx = (dx + 0.5) * sw / dw - 0.5
            x0 = max(0, min(sw - 1, int(sx)))
            x1 = min(sw - 1, x0 + 1)
            fx = max(0.0, min(1.0, sx - x0))
            dst = (dy * dw + dx) * 4
            for k in range(4):
                v00 = raw[(y0 * sw + x0) * 4 + k]
                v10 = raw[(y0 * sw + x1) * 4 + k]
                v01 = raw[(y1 * sw + x0) * 4 + k]
                v11 = raw[(y1 * sw + x1) * 4 + k]
                top = v00 * (1.0 - fx) + v10 * fx
                bot = v01 * (1.0 - fx) + v11 * fx
                out[dst + k] = round(top * (1.0 - fy) + bot * fy)
    return bytes(out)


class GuideDocs(unittest.TestCase):
    def test_guide_documents_verified_limits(self):
        guide = (ROOT / "docs/guide/button.md").read_text(encoding="utf-8")
        self.assertIn(f"{EDGE_LIMIT} of 255", guide)
        self.assertIn(f"{STANDARD_DARK_CORNER_LIMIT} of 255", guide)
        self.assertIn(f"{STANDARD_LIGHT_CORNER_LIMIT} of 255", guide)
        self.assertIn(f"{ACCENT_CORNER_LIMIT} of 255", guide)
        self.assertIn(f"{PROBE_LIMIT} of 255", guide)

        # Wang chord sentence must state exact N = 256 for signed 16.16 radii under 32,768 px and smoothing section must not carry 1024 or 1,024.
        smoothing = guide.split("## How are corners smoothed?", 1)[1].split("\n## ", 1)[0]
        sentences = [s.strip() for s in re.split(r"(?<=\.)\s+", smoothing) if s.strip()]
        wang_sentences = [s for s in sentences if "Wang's formula" in s]
        self.assertEqual(len(wang_sentences), 1)
        self.assertIsNotNone(re.search(r"\bN\s*=\s*256\b", wang_sentences[0]))
        self.assertIsNotNone(re.search(r"\bsigned 16\.16 radii under 32,768 px\b", wang_sentences[0]))
        self.assertIsNone(re.search(r"1,?024", smoothing))

        # Accent-button explanation sentence must preserve both the measured qualification and horizontal/vertical (not diagonal) symmetry basis.
        accent_sentences = [s for s in sentences if "accent button" in s.lower() and f"{ACCENT_CORNER_LIMIT} of 255" in s]
        self.assertEqual(len(accent_sentences), 1)
        self.assertIn(
            f"measured corner limit of {ACCENT_CORNER_LIMIT} of 255 stands on horizontal and vertical reflection symmetry (not diagonal symmetry)",
            accent_sentences[0],
        )

        # The §1 correction paragraph in TODO-01-first-controls.md must stay aligned with docs/guide/button.md.
        todo_rel = "todo/01-interface/TODO-01-first-controls.md"
        todo_text = (ROOT / todo_rel).read_text(encoding="utf-8")
        s1_body = todo_text.split("## 1. Exact corner smoothing", 1)[1].split("\n## 2. ", 1)[0]
        self.assertIsNotNone(re.search(r"\bN\s*=\s*256\b", s1_body), f"{todo_rel}: missing N=256 in §1")
        self.assertIsNotNone(re.search(r"\bsigned 16\.16 radii `< 32,768` px\b", s1_body), f"{todo_rel}: missing signed 16.16 radius range in §1")
        self.assertIsNone(re.search(r"1,?024", s1_body), f"{todo_rel}: stale 1024/1,024 cap in §1")
        self.assertIn(
            f"measured corner error under horizontal and vertical reflection symmetry is {ACCENT_CORNER_LIMIT} of 255",
            s1_body,
            f"{todo_rel}: missing measured 4-way reflection accent error in §1",
        )
        self.assertIsNone(re.search(r"6-unit|six-unit|<=\s*4 on accent", s1_body), f"{todo_rel}: superseded accent floor claim in §1")


class ReferenceHarness(unittest.TestCase):
    """Store, package, dump, masking, and script-log checks that run on any host without a display session."""

    def _ref_modules(self):
        sys.path.insert(0, str(ROOT / "reference"))
        sys.path.insert(0, str(ROOT / "tools/winui"))
        import run as ref_run
        import check_package
        return ref_run, check_package

    def test_store_integrity_and_negative_faults(self):
        ref_run, _ = self._ref_modules()
        specs = ref_run.load_case_specs(ROOT / "reference/cases")
        manifest = ref_run.validate_store_dir(ROOT / "tests/reference", specs)
        self.assertEqual(len(manifest["cases"]), len(specs))

        # Reordered index + extra 100% LTR button still selects the exact 26 legacy cases in emission order.
        reordered = {**manifest, "cases": list(reversed(manifest["cases"])) + [{
            "id": "button-Extra-Dark",
            "control": "button",
            "state": "Normal",
            "theme": "Dark",
            "scale": 1.0,
            "flow_direction": "LeftToRight",
            "logical_width": 160,
            "logical_height": 64,
            "file": "button-Extra-Dark.bgra",
            "width": 160,
            "height": 64,
        }]}
        validate_manifest(reordered)
        self.assertEqual(len(select_legacy_cases(reordered)), 26)

        with tempfile.TemporaryDirectory() as tmp:
            tstore = Path(tmp) / "ref"
            shutil.copytree(ROOT / "tests/reference", tstore)

            # 1. Missing compressed frame fails.
            dropped = tstore / "button-Normal-Dark.bgra.z"
            saved = dropped.read_bytes()
            dropped.unlink()
            with self.assertRaises(ValueError):
                ref_run.validate_store_dir(tstore, specs)
            dropped.write_bytes(saved)

            # 2. Extra unindexed file fails.
            extra = tstore / "stray.bgra.z"
            extra.write_bytes(b"stray")
            with self.assertRaises(ValueError):
                ref_run.validate_store_dir(tstore, specs)
            extra.unlink()

            # 3. Stale/corrupted frame fails digest check.
            dropped.write_bytes(zlib.compress(b"\x00" * (160 * 64 * 4), 9))
            with self.assertRaises(ValueError):
                ref_run.validate_store_dir(tstore, specs)
            dropped.write_bytes(saved)

            # 4. Case-only edit without refreshing the store fails case_sha256 check.
            mut_specs = {k: dict(v) for k, v in specs.items()}
            mut_specs["button-Normal-Dark"] = {**mut_specs["button-Normal-Dark"], "theme": "Light"}
            with self.assertRaises(ValueError):
                ref_run.validate_store_dir(tstore, mut_specs)

            # 5. Failed publish_store leaves previous store index and every frame intact.
            bad_fresh = Path(tmp) / "bad_fresh"
            bad_fresh.mkdir()
            (bad_fresh / "cases.json").write_text(json.dumps({"accents": manifest["accents"], "cases": [manifest["cases"][0]]}), encoding="utf-8")
            with self.assertRaises(Exception):
                ref_run.publish_store(bad_fresh, tstore, specs)
            ref_run.validate_store_dir(tstore, specs)

        # 6. --cases combined with --update-store is refused without touching the store.
        res = subprocess.run(
            [sys.executable, str(ROOT / "reference/run.py"), "--cases", str(ROOT / "reference/cases/button.json"), "--update-store"],
            capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(res.returncode, 2)
        self.assertIn("refuses --cases", res.stderr)

        # 7. Prohibited Microsoft font, FontIcon, ListView items, reflected displayable props (OnContent string or numeric),
        #    or case-colliding keys fail; non-text numeric/layout properties (Opacity: 0.5, RowSpacing: 4, SelectedIndex: 1) pass.
        ref_run.check_no_prohibited_assets({"id": "num-prop", "control": "Button", "properties": {"Opacity": 0.5}})
        ref_run.check_no_prohibited_assets({"id": "grid-row-spacing", "control": "Grid", "properties": {"RowSpacing": 4}})
        ref_run.check_no_prohibited_assets({"id": "cap-prop", "control": "ComboBox", "Properties": {"SelectedIndex": 1}})
        with self.assertRaises(ValueError):
            ref_run.check_no_prohibited_assets({"id": "bad-text", "control": "Button", "properties": {"Content": "Hi"}})
        with self.assertRaises(ValueError):
            ref_run.check_no_prohibited_assets({"id": "bad-icon", "control": "FontIcon"})
        with self.assertRaises(ValueError):
            ref_run.check_no_prohibited_assets({"id": "bad-list", "control": "ListView", "items": ["Alpha"]})
        with self.assertRaises(ValueError):
            ref_run.check_no_prohibited_assets({"id": "bad-reflected", "control": "ToggleSwitch", "properties": {"OnContent": "Enabled"}})
        with self.assertRaises(ValueError):
            ref_run.check_no_prohibited_assets({"id": "bad-reflected-num", "control": "ToggleSwitch", "properties": {"IsOn": True, "OnContent": 123}})
        with self.assertRaises(ValueError):
            ref_run.check_no_prohibited_assets({"id": "label", "Control": "TextBlock", "Properties": {"Text": "Sample"}})
        with self.assertRaises(ValueError):
            ref_run.check_no_prohibited_assets({"id": "label", "Control": "Border", "control": "TextBlock"})

        # 7b. load_case_specs accepts unambiguous uppercase top-level/case keys ("Cases", "Id") and rejects identical/case-folded duplicates.
        with tempfile.TemporaryDirectory() as tmp:
            cap_file = Path(tmp) / "caps.json"
            cap_file.write_text(
                json.dumps({"Cases": [{"Id": "cap-case", "Control": "ComboBox", "Properties": {"SelectedIndex": 1}}]}),
                encoding="utf-8",
            )
            loaded = ref_run.load_case_specs(cap_file)
            self.assertIn("cap-case", loaded)
            self.assertEqual(loaded["cap-case"]["control"], "ComboBox")
            self.assertEqual(loaded["cap-case"]["properties"], {"SelectedIndex": 1})

            bad_top = Path(tmp) / "bad_top.json"
            bad_top.write_text(json.dumps({"Cases": [], "cases": []}), encoding="utf-8")
            with self.assertRaises(ValueError):
                ref_run.load_case_specs(bad_top)

            dup_exact = Path(tmp) / "dup_exact.json"
            dup_exact.write_text(
                '{"cases": [{"id": "first", "control": "Button"}], "cases": [{"id": "second", "control": "Button"}]}',
                encoding="utf-8",
            )
            with self.assertRaises(ValueError):
                ref_run.load_case_specs(dup_exact)

        # 8. --out refuses unrelated files, foreign capture-like dirs, unrelated .<name>.backup siblings, and handles empty --out cleanly.
        with tempfile.TemporaryDirectory() as tmp:
            out_dir = Path(tmp) / "out"
            out_dir.mkdir()
            sentinel = out_dir / "keep-me.txt"
            sentinel.write_text("important", encoding="utf-8")
            with self.assertRaises(ValueError):
                ref_run._ensure_safe_capture_dir(out_dir)
            self.assertEqual(sentinel.read_text(encoding="utf-8"), "important")

            foreign = Path(tmp) / "foreign_out"
            foreign.mkdir()
            (foreign / "cases.json").write_text("{}", encoding="utf-8")
            with self.assertRaises(ValueError):
                ref_run._ensure_safe_capture_dir(foreign)

            sibling = Path(tmp) / ".fresh.backup"
            sibling.mkdir()
            sib_sentinel = sibling / "precious.txt"
            sib_sentinel.write_text("do not delete", encoding="utf-8")
            with self.assertRaises(ValueError):
                ref_run._ensure_safe_capture_dir(Path(tmp) / "fresh")
            self.assertEqual(sib_sentinel.read_text(encoding="utf-8"), "do not delete")

            # Empty --out publishes cleanly without creating an unmarked backup.
            empty_out = Path(tmp) / "empty_out"
            empty_out.mkdir()
            src_cap = Path(tmp) / "src_cap"
            src_cap.mkdir()
            (src_cap / "cases.json").write_text("{}", encoding="utf-8")
            ref_run._publish_capture_output(src_cap, empty_out)
            self.assertTrue((empty_out / ref_run.OUT_MARKER).is_file())
            self.assertFalse((Path(tmp) / ".empty_out.backup").exists())

            # Unrelated raw capture inside .reference.backup (without STORE_MARKER) must be refused, never deleted or restored.
            fake_raw_bak = Path(tmp) / ".mystore.backup"
            fake_raw_bak.mkdir()
            (fake_raw_bak / "cases.json").write_text(json.dumps({"accents": {}, "cases": []}), encoding="utf-8")
            (fake_raw_bak / "extra.txt").write_text("user notes", encoding="utf-8")
            with self.assertRaises(ValueError):
                ref_run.read_reference_snapshot(Path(tmp) / "mystore")
            self.assertEqual((fake_raw_bak / "extra.txt").read_text(encoding="utf-8"), "user notes")

            # Refreshing a store containing an unrelated file (diagnostic.txt or unindexed trial.bgra.z) must be refused without deleting it.
            mixed_store = Path(tmp) / "mixed_store"
            shutil.copytree(ROOT / "tests/reference", mixed_store)
            (mixed_store / "diagnostic.txt").write_text("keep me", encoding="utf-8")
            prev_cases = (mixed_store / "cases.json").read_text(encoding="utf-8")
            fake_fresh = Path(tmp) / "fake_fresh"
            fake_fresh.mkdir()
            bm, bf = ref_run.read_reference_snapshot(ROOT / "tests/reference")
            (fake_fresh / "cases.json").write_text(json.dumps(bm), encoding="utf-8")
            for fn, raw in bf.items():
                (fake_fresh / fn).write_bytes(raw)
            with self.assertRaises(ValueError):
                ref_run.publish_store(fake_fresh, mixed_store, specs)
            self.assertEqual((mixed_store / "diagnostic.txt").read_text(encoding="utf-8"), "keep me")
            self.assertEqual((mixed_store / "cases.json").read_text(encoding="utf-8"), prev_cases)
            (mixed_store / "diagnostic.txt").unlink()
            (mixed_store / "trial.bgra.z").write_bytes(b"unindexed-diagnostic-frame")
            with self.assertRaises(ValueError):
                ref_run.publish_store(fake_fresh, mixed_store, specs)
            self.assertEqual((mixed_store / "trial.bgra.z").read_bytes(), b"unindexed-diagnostic-frame")

            # Baseline 26-frame comparison passes on matching frames and names the exact frame when 1 pixel byte changes.
            self.assertEqual(ref_run.compare_baseline_frames(fake_fresh, ROOT / "tests/reference"), 26)
            tampered = bytearray((fake_fresh / "button-Normal-Dark.bgra").read_bytes())
            tampered[0] ^= 1
            (fake_fresh / "button-Normal-Dark.bgra").write_bytes(bytes(tampered))
            with self.assertRaises(ValueError) as cm_base:
                ref_run.compare_baseline_frames(fake_fresh, ROOT / "tests/reference")
            self.assertIn("button-Normal-Dark", str(cm_base.exception))

            # Package provenance binding: validate_store_dir accepts matching provenance and rejects drift.
            prov = ref_run.compute_package_fingerprint()
            ref_run.validate_store_dir(ROOT / "tests/reference", expected_specs=specs, expected_provenance=prov)
            drifted_prov = {**prov, "winui_component": "0.0.0.0"}
            with self.assertRaises(ValueError):
                ref_run.validate_store_dir(ROOT / "tests/reference", expected_specs=specs, expected_provenance=drifted_prov)

        # 9. Interrupted swap (store missing, owned .<name>.backup present) is recovered atomically across all
        #    dead lock formats: current tok-*, legacy tokenless owner.json, legacy tokenized owner.json,
        #    legacy two-file (owner.json + plain tok-*), legacy b78e066 hyphenated .lockv2, empty .lockv2,
        #    and .tok-*.tmp residue in .lockv2.
        for mode in (
            "current",
            "legacy-tokenless",
            "legacy-tokenized",
            "legacy-two-file",
            "legacy-v2",
            "legacy-v2-empty",
            "legacy-v2-tmp-residue",
        ):
            with tempfile.TemporaryDirectory() as tmp:
                tstore = Path(tmp) / "reference"
                tbackup = Path(tmp) / ".reference.backup"
                shutil.copytree(ROOT / "tests/reference", tbackup)
                key = hashlib.sha256(str(tstore.resolve()).encode("utf-8")).hexdigest()[:16]
                suffix = ".lockv2" if mode in ("legacy-v2", "legacy-v2-empty", "legacy-v2-tmp-residue") else ".lockdir"
                stale_lock = Path(tempfile.gettempdir()) / f"astra-sdk-ref-{key}{suffix}"
                stale_lock.mkdir(exist_ok=True)
                host = "nt" if os.name == "nt" else "posix"
                distro = os.environ.get("WSL_DISTRO_NAME", "") if host == "posix" else ""
                if mode == "current":
                    dead_tok = f"{host}.99999999.{ref_run._encode_distro(distro)}.0"
                    (stale_lock / f"tok-{dead_tok}").write_text(json.dumps({
                        "pid": 99999999, "host": host, "distro": distro, "token": dead_tok, "created": 0,
                    }), encoding="utf-8")
                elif mode == "legacy-v2":
                    # Actual b78e066 hyphenated token format with matching JSON owner record.
                    dtag = (distro or "none").replace("-", "_") if host == "posix" else "win"
                    dead_tok = f"{host}-99999999-{dtag}-0"
                    (stale_lock / f"tok-{dead_tok}").write_text(json.dumps({
                        "pid": 99999999, "host": host, "distro": distro, "token": dead_tok, "created": 0,
                    }), encoding="utf-8")
                elif mode == "legacy-v2-tmp-residue":
                    (stale_lock / ".tok-posix-99999999-none-1.tmp").write_text("{", encoding="utf-8")
                elif mode == "legacy-tokenless":
                    (stale_lock / "owner.json").write_text(json.dumps({
                        "pid": 99999999, "host": host, "distro": distro, "created": 0,
                    }), encoding="utf-8")
                elif mode == "legacy-tokenized":
                    (stale_lock / "owner.json").write_text(json.dumps({
                        "pid": 99999999, "host": host, "distro": distro, "token": "legacy-tok-999", "created": 0,
                    }), encoding="utf-8")
                elif mode == "legacy-two-file":
                    (stale_lock / "owner.json").write_text(json.dumps({
                        "pid": 99999999, "host": host, "distro": distro, "token": "99999999-0", "created": 0,
                    }), encoding="utf-8")
                    (stale_lock / "tok-99999999-0").write_text("99999999-0", encoding="utf-8")
                self.assertFalse(tstore.exists())
                recovered, rframes = ref_run.read_reference_snapshot(tstore, filenames=["button-Normal-Dark.bgra"])
                self.assertTrue(tstore.is_dir())
                self.assertFalse(stale_lock.exists())
                self.assertEqual(len(recovered["cases"]), len(specs))
                self.assertEqual(len(rframes["button-Normal-Dark.bgra"]), 160 * 64 * 4)

        # 9b. Fault-injection tests: empty legacy .lockdir blocks entry (never overwritten by rename), ambiguous
        #     mid-takeover hyphenated token is conservatively preserved, claim rollback + release-error preservation work,
        #     and live .lockv2 blocks entry.
        from unittest import mock
        with tempfile.TemporaryDirectory() as tmp:
            tstore = Path(tmp) / "lock_fault_store"
            tstore.mkdir()
            key = hashlib.sha256(str(tstore.resolve()).encode("utf-8")).hexdigest()[:16]
            host = "nt" if os.name == "nt" else "posix"
            distro = os.environ.get("WSL_DISTRO_NAME", "") if host == "posix" else ""
            dead_dir = Path(tempfile.gettempdir()) / f"astra-sdk-ref-{key}.lockdir"
            # Empty .lockdir (held by older mkdir-only publisher for the entire critical section) must always
            # block acquisition regardless of age and never be overwritten or removed.
            dead_dir.mkdir(exist_ok=True)
            try:
                old_ts = ref_run.time.time() - 3600.0
                os.utime(dead_dir, (old_ts, old_ts))
                self.assertFalse(ref_run._try_clear_dead_lock(dead_dir, "claim-aged-empty"))
                with self.assertRaises(TimeoutError):
                    with ref_run._store_lock(tstore, timeout=0.15):
                        pass
                self.assertTrue(dead_dir.is_dir())
            finally:
                dead_dir.rmdir()
            # Mid-takeover mismatched-JSON legacy token: test explicit POSIX and Windows reader identities
            # with command-dispatched subprocess mocks so the test is host-independent on Linux and windows-latest.
            mid_dir = Path(tempfile.gettempdir()) / f"astra-sdk-ref-{key}.midtest"
            mid_dir.mkdir(exist_ok=True)
            try:
                (mid_dir / "tok-posix-99999999-Ubuntu_24.04-1").write_text(
                    json.dumps({"pid": 88888888, "host": "posix", "distro": "Ubuntu-24.04", "token": "old"}),
                    encoding="utf-8",
                )
                def _wsl_dispatch(distros, pid_state="DEAD\n"):
                    def _run(cmd, **kw):
                        if "-l" in cmd:
                            return subprocess.CompletedProcess(cmd, 0, ("\n".join(distros) + "\n").encode("utf-16-le"), b"")
                        return subprocess.CompletedProcess(cmd, 0, pid_state, "")
                    return _run
                with mock.patch.object(ref_run.os, "name", "posix"), \
                     mock.patch.object(ref_run, "_pid_is_alive_same_host", return_value=False), \
                     mock.patch.dict(os.environ, {"WSL_DISTRO_NAME": "Ubuntu_24.04"}), \
                     mock.patch.object(ref_run.shutil, "which", return_value="wsl.exe"), \
                     mock.patch.object(ref_run.subprocess, "run", side_effect=_wsl_dispatch(["Ubuntu-24.04", "Ubuntu_24.04"])):
                    self.assertFalse(ref_run._try_clear_dead_lock(mid_dir, "claim-ambig"))
                with mock.patch.object(ref_run.os, "name", "posix"), \
                     mock.patch.object(ref_run, "_pid_is_alive_same_host", return_value=False), \
                     mock.patch.dict(os.environ, {"WSL_DISTRO_NAME": "Debian"}), \
                     mock.patch.object(ref_run.shutil, "which", return_value="wsl.exe"), \
                     mock.patch.object(ref_run.subprocess, "run", side_effect=_wsl_dispatch(["Ubuntu-24.04"])):
                    self.assertFalse(ref_run._try_clear_dead_lock(mid_dir, "claim-deb"))
                self.assertTrue(mid_dir.is_dir())
                with mock.patch.object(ref_run.os, "name", "posix"), \
                     mock.patch.object(ref_run, "_pid_is_alive_same_host", return_value=False), \
                     mock.patch.dict(os.environ, {"WSL_DISTRO_NAME": "Ubuntu-24.04"}), \
                     mock.patch.object(ref_run.shutil, "which", return_value="wsl.exe"), \
                     mock.patch.object(ref_run.subprocess, "run", side_effect=_wsl_dispatch(["Ubuntu-24.04"])):
                    self.assertTrue(ref_run._try_clear_dead_lock(mid_dir, "claim-ubu"))
                self.assertFalse(mid_dir.exists())

                mid_dir.mkdir(exist_ok=True)
                (mid_dir / "tok-posix-99999999-Ubuntu_24.04-1").write_text(
                    json.dumps({"pid": 88888888, "host": "posix", "distro": "Ubuntu-24.04", "token": "old"}),
                    encoding="utf-8",
                )
                with mock.patch.object(ref_run.os, "name", "nt"), \
                     mock.patch.object(ref_run.shutil, "which", return_value="wsl.exe"), \
                     mock.patch.object(ref_run.subprocess, "run", side_effect=_wsl_dispatch(["Ubuntu-24.04"], "DEAD\n")):
                    self.assertTrue(ref_run._try_clear_dead_lock(mid_dir, "claim-win-ubu"))
                self.assertFalse(mid_dir.exists())

                mid_dir.mkdir(exist_ok=True)
                (mid_dir / "tok-posix-99999999-none-1").write_text(
                    json.dumps({"pid": 88888888, "host": "posix", "distro": "none", "token": "old"}),
                    encoding="utf-8",
                )
                with mock.patch.object(ref_run.os, "name", "posix"), \
                     mock.patch.object(ref_run, "_pid_is_alive_same_host", return_value=False), \
                     mock.patch.dict(os.environ, {"WSL_DISTRO_NAME": "none"}):
                    self.assertTrue(ref_run._try_clear_dead_lock(mid_dir, "claim-none"))
                self.assertFalse(mid_dir.exists())
            finally:
                shutil.rmtree(mid_dir, ignore_errors=True)

            win_probe_dir = Path(tempfile.gettempdir()) / f"astra-sdk-ref-{key}.wintest"
            win_probe_dir.mkdir(exist_ok=True)
            try:
                wtok = "posix-99999999-Ubuntu_24.04-2"
                (win_probe_dir / f"tok-{wtok}").write_text(
                    json.dumps({"pid": 99999999, "host": "posix", "distro": "Ubuntu-24.04", "token": wtok}),
                    encoding="utf-8",
                )
                seen_cmds = []
                def _fake_run(cmd, **kw):
                    seen_cmds.append(cmd)
                    return subprocess.CompletedProcess(cmd, 0, "DEAD\n", "")
                with mock.patch.object(ref_run.os, "name", "nt"), \
                     mock.patch.object(ref_run.shutil, "which", return_value="wsl.exe"), \
                     mock.patch.object(ref_run.subprocess, "run", side_effect=_fake_run):
                    self.assertTrue(ref_run._try_clear_dead_lock(win_probe_dir, "claim-win"))
                self.assertTrue(any("-d" in c and "Ubuntu-24.04" in c for c in seen_cmds), msg=seen_cmds)
            finally:
                shutil.rmtree(win_probe_dir, ignore_errors=True)

            # Force directory rename failure during dead-lock reclamation -> original dead marker must be restored.
            dead_dir.mkdir(exist_ok=True)
            dead_tok = f"{host}.99999999.{ref_run._encode_distro(distro)}.0"
            (dead_dir / f"tok-{dead_tok}").write_text(json.dumps({
                "pid": 99999999, "host": host, "distro": distro, "token": dead_tok, "created": 0,
            }), encoding="utf-8")
            with mock.patch.object(ref_run, "_rename_dir_with_retry", return_value=False):
                self.assertFalse(ref_run._try_clear_dead_lock(dead_dir, "my-claim-tok"))
                self.assertTrue((dead_dir / f"tok-{dead_tok}").is_file())
            shutil.rmtree(dead_dir, ignore_errors=True)

            # Force directory rename failure during release -> raises OSError and leaves tok-* intact (never an empty dir).
            live_v2 = Path(tempfile.gettempdir()) / f"astra-sdk-ref-{key}.lockv2"
            try:
                with mock.patch.object(ref_run, "_rename_dir_with_retry", return_value=False):
                    with self.assertRaises(OSError):
                        with ref_run._store_lock(tstore, timeout=5.0):
                            self.assertTrue(dead_dir.is_dir())
                            self.assertTrue(live_v2.is_dir())
                self.assertTrue(any(p.name.startswith("tok-") for p in dead_dir.iterdir()))
            finally:
                shutil.rmtree(dead_dir, ignore_errors=True)
                shutil.rmtree(live_v2, ignore_errors=True)

            # PermissionError while releasing .lockv2 must still release .lockdir so the primary lock is never stranded.
            real_rel = ref_run._release_single_lock_dir
            def _fail_v2_release(root, ldir, tok):
                if ldir == live_v2:
                    raise PermissionError("injected v2 release failure")
                return real_rel(root, ldir, tok)
            try:
                with mock.patch.object(ref_run, "_release_single_lock_dir", side_effect=_fail_v2_release):
                    with self.assertRaises(PermissionError):
                        with ref_run._store_lock(tstore, timeout=5.0):
                            self.assertTrue(dead_dir.is_dir())
                            self.assertTrue(live_v2.is_dir())
                self.assertFalse(dead_dir.exists(), ".lockdir must be released even when .lockv2 release fails")
            finally:
                shutil.rmtree(live_v2, ignore_errors=True)

            # Live .lockv2 owner blocks _store_lock acquisition (and _store_lock holds both .lockdir and .lockv2).
            live_v2.mkdir(exist_ok=True)
            live_tok = f"{host}.{os.getpid()}.{ref_run._encode_distro(distro)}.1"
            (live_v2 / f"tok-{live_tok}").write_text(json.dumps({
                "pid": os.getpid(), "host": host, "distro": distro, "token": live_tok, "created": 0,
            }), encoding="utf-8")
            try:
                with self.assertRaises(TimeoutError):
                    with ref_run._store_lock(tstore, timeout=0.15):
                        pass
            finally:
                shutil.rmtree(live_v2, ignore_errors=True)

        # 10. Cross-host _store_lock contention: Windows prints READY after import, then blocks on _store_lock
        #     until WSL releases it, with a bounded READY deadline and clean process-tree teardown.
        if ref_run.is_wsl() and shutil.which("python.exe"):
            import select
            import time
            win_ref = ref_run.to_win_path(ROOT / "reference")
            win_store = ref_run.to_win_path(ROOT / "tests/reference")
            probe_code = (
                "import sys\n"
                "sys.path.insert(0, sys.argv[1])\n"
                "import run\n"
                "print('READY', flush=True)\n"
                "with run._store_lock(sys.argv[2]):\n"
                "    print('WIN_LOCKED', flush=True)\n"
            )
            proc = None
            try:
                with ref_run._store_lock(ROOT / "tests/reference"):
                    proc = subprocess.Popen(
                        ["python.exe", "-c", probe_code, win_ref, win_store],
                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                        start_new_session=True,
                    )
                    readable, _, _ = select.select([proc.stdout], [], [], 15.0)
                    self.assertTrue(readable, "Windows python.exe timed out before printing READY")
                    ready_line = proc.stdout.readline().strip()
                    self.assertEqual(ready_line, "READY", msg=f"unexpected probe startup: {ready_line!r}")
                    time.sleep(0.5)
                    rc = proc.poll()
                    if rc is not None:
                        out, err = proc.communicate(timeout=10)
                        self.fail(f"Windows python.exe exited early ({rc}) while WSL held _store_lock: out={out!r} err={err!r}")
                out, err = proc.communicate(timeout=30)
                self.assertEqual(proc.returncode, 0, msg=err)
                self.assertIn("WIN_LOCKED", out)
            finally:
                if proc is not None:
                    if proc.poll() is None:
                        ref_run._kill_process_tree(proc)
                        proc.communicate()
                    if proc.stdout:
                        proc.stdout.close()
                    if proc.stderr:
                        proc.stderr.close()

    def test_package_provenance_and_missing_controls(self):
        ref_run, check_pkg = self._ref_modules()
        _, _, ver, comp, _, _ = check_pkg.verify_manifest_links(ROOT)
        self.assertEqual(ver, "1.8.260921001")
        self.assertEqual(comp["version"], "1.8.260803003")

        with tempfile.TemporaryDirectory() as tmp:
            fake = Path(tmp) / "repo"
            for rel in ("reference/package.json", "reference/Reference.csproj", "reference/packages.lock.json",
                        "tools/winui/pin.json", "ui/template_data.c",
                        "reference/templates/WrapPanel.xaml", "reference/templates/UniformGrid.xaml",
                        "reference/templates/DataGrid.xaml", "reference/templates/DockPanel.xaml"):
                dst = fake / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(ROOT / rel, dst)

            # 1. Moving Reference.csproj version without package.json fails.
            csproj = fake / "reference/Reference.csproj"
            orig_csproj = csproj.read_text(encoding="utf-8")
            csproj.write_text(orig_csproj.replace("1.8.260921001", "1.9.0"), encoding="utf-8")
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.verify_manifest_links(fake)
            csproj.write_text(orig_csproj, encoding="utf-8")

            # 2. Moving WinUI component version in packages.lock.json without package.json fails.
            lock = fake / "reference/packages.lock.json"
            orig_lock = lock.read_text(encoding="utf-8")
            lock.write_text(orig_lock.replace("1.8.260803003", "1.8.999999999"), encoding="utf-8")
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.verify_manifest_links(fake)
            lock.write_text(orig_lock, encoding="utf-8")

            # 3. Moving tools/winui/pin.json commit without package.json fails.
            pin = fake / "tools/winui/pin.json"
            orig_pin = pin.read_text(encoding="utf-8")
            pin.write_text(orig_pin.replace("5417e89b32818cfd85f757e9d1290203dc3cfecb", "0" * 40), encoding="utf-8")
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.verify_manifest_links(fake)
            pin.write_text(orig_pin, encoding="utf-8")

            # 4. Tampering with package_source_commit or template_diffs fails provenance_sha256 even offline.
            pkg_file = fake / "reference/package.json"
            orig_pkg = json.loads(pkg_file.read_text(encoding="utf-8"))
            pkg_file.write_text(json.dumps({**orig_pkg, "package_source_commit": "a" * 40}), encoding="utf-8")
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.verify_manifest_links(fake)

            # 5. Missing-controls fallback: every declared entry must target its own compiled template (unrelated or hollow fails).
            unrelated_mc = {
                **orig_pkg,
                "missing_controls": [{
                    "control": "WrapPanel",
                    "basis": "compiled-template",
                    "compiled_template": "DefaultButtonStyle",
                    "expected_elements": 2,
                    "expected_states": 4,
                }],
            }
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.verify_missing_controls(unrelated_mc, fake / "ui/template_data.c")

            hollow_mc = {**orig_pkg, "missing_controls": [{"control": "WrapPanel", "basis": "compiled-template", "compiled_template": None}]}
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.verify_missing_controls(hollow_mc, fake / "ui/template_data.c")

            # 5b. All four committed missing controls (WrapPanel, UniformGrid, DataGrid, DockPanel) route end-to-end
            #     through reference/run.py (including store publication + validation) against their own compiled templates.
            committed_pkg = json.loads((ROOT / "reference/package.json").read_text(encoding="utf-8"))
            real_missing_cases = [
                {"id": "mc-wrap", "control": "WrapPanel", "expected_elements": 2, "expected_states": 0, "expected_setters": 3},
                {"id": "mc-ugrid", "control": "UniformGrid", "expected_elements": 3, "expected_states": 0, "expected_setters": 3},
                {"id": "mc-dgrid", "control": "DataGrid", "expected_elements": 4, "expected_states": 2, "expected_setters": 4},
                {"id": "mc-dock", "control": "DockPanel", "expected_elements": 3, "expected_states": 0, "expected_setters": 3},
            ]
            mc_cases_path = Path(tmp) / "real_mc_cases.json"
            mc_cases_path.write_text(json.dumps({"cases": real_missing_cases}), encoding="utf-8")
            mc_out = Path(tmp) / "mc_out"
            mc_store = Path(tmp) / "mc_store"
            mc_specs = ref_run.load_case_specs(mc_cases_path)
            ref_run.run_reference("unused-exe", mc_out, snapshotted_specs=mc_specs, store_dir=mc_store)
            mc_manifest = ref_run.validate_store_dir(mc_store, expected_specs=mc_specs)
            self.assertEqual(len(mc_manifest["cases"]), 4)
            by_mc_id = {c["id"]: c for c in mc_manifest["cases"]}
            self.assertEqual(by_mc_id["mc-wrap"]["basis"], "compiled-template")
            self.assertEqual(by_mc_id["mc-wrap"]["template"], "DefaultWrapPanelStyle")
            self.assertEqual(by_mc_id["mc-dgrid"]["verified_states"], 2)
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.check_missing_control_case(
                    {"id": "mc-wrap-bad", "control": "WrapPanel", "expected_elements": 99},
                    committed_pkg, ROOT / "ui/template_data.c",
                )
            # Unknown visual state on a fallback control must stop with the state name; valid state on DataGrid passes.
            dg_ok = check_pkg.check_missing_control_case(
                {"id": "mc-dgrid-normal", "control": "DataGrid", "state": "Normal"},
                committed_pkg, ROOT / "ui/template_data.c",
            )
            self.assertEqual(dg_ok["basis"], "compiled-template")
            with self.assertRaises(check_pkg.PackageDrift) as cm_state:
                check_pkg.check_missing_control_case(
                    {"id": "mc-wrap-missing-state", "control": "WrapPanel", "state": "MissingState"},
                    committed_pkg, ROOT / "ui/template_data.c",
                )
            self.assertIn("MissingState", str(cm_state.exception))
            # Unsupported properties (e.g. Width) and unsupported fields (e.g. script) must be explicitly refused with case ID and field.
            with self.assertRaises(check_pkg.PackageDrift) as cm_width:
                check_pkg.check_missing_control_case(
                    {"id": "mc-dg-width", "control": "DataGrid", "properties": {"Width": 32}},
                    committed_pkg, ROOT / "ui/template_data.c",
                )
            self.assertIn("mc-dg-width", str(cm_width.exception))
            self.assertIn("Width", str(cm_width.exception))
            with self.assertRaises(check_pkg.PackageDrift) as cm_script:
                check_pkg.check_missing_control_case(
                    {"id": "mc-dg-script", "control": "DataGrid", "script": [{"action": "focus"}]},
                    committed_pkg, ROOT / "ui/template_data.c",
                )
            self.assertIn("mc-dg-script", str(cm_script.exception))
            self.assertIn("script", str(cm_script.exception))
            for bad_case in (
                {"id": "mc-dg-style", "control": "DataGrid", "style": "NoSuchStyle"},
                {"id": "mc-dg-trans", "control": "DataGrid", "use_transitions": True},
                {"id": "mc-dg-theme", "control": "DataGrid", "theme": "typo"},
                {"id": "mc-dg-scale", "control": "DataGrid", "scale": -1},
            ):
                with self.assertRaises(check_pkg.PackageDrift):
                    check_pkg.check_missing_control_case(bad_case, committed_pkg, ROOT / "ui/template_data.c")
            # Stock-label controls (ToggleSwitch omitting OnContent/OffContent, DatePicker without permitted font) are refused,
            # and unverified/Microsoft fonts (Aptos, NoSuchFamily_For_Reference) are refused by the permitted-font allowlist.
            with self.assertRaises(ValueError) as cm_ts:
                ref_run.check_no_prohibited_assets({"id": "ts-stock", "control": "ToggleSwitch", "properties": {"IsOn": True}})
            self.assertIn("OnContent/OffContent", str(cm_ts.exception))
            with self.assertRaises(ValueError):
                ref_run.check_no_prohibited_assets({"id": "date-stock", "control": "DatePicker"})
            for bad_font in ("Aptos", "NoSuchFamily_For_Reference"):
                with self.assertRaises(ValueError):
                    ref_run.check_no_prohibited_assets({"id": "tb-bad-font", "control": "TextBlock", "properties": {"Text": "Hi", "FontFamily": bad_font}})
            ref_run.check_no_prohibited_assets({"id": "tb-ok-font", "control": "TextBlock", "properties": {"Text": "Hi", "FontFamily": "Inter"}})
            ref_run.check_no_prohibited_assets({
                "id": "ts-empty", "control": "ToggleSwitch", "properties": {"IsOn": True, "OnContent": "", "OffContent": ""}
            })
            # Nested missing-package control (DockPanel inside StackPanel) must be refused before launching WinUI with follow-up ref.
            nested_mc = {"nested-dock": {"id": "nested-dock", "control": "StackPanel", "children": [{"id": "ch-dock", "control": "DockPanel"}]}}
            with self.assertRaises(ValueError) as cm_nmc:
                ref_run.run_reference("unused-exe", Path(tmp) / "nmc_out", snapshotted_specs=nested_mc)
            self.assertIn("DockPanel", str(cm_nmc.exception))
            self.assertIn("D01 T01", str(cm_nmc.exception))
            # Malformed non-list children must fail during normalization naming case ID and field.
            with self.assertRaises(ValueError) as cm_ch:
                ref_run.normalize_case_spec({"id": "bad-ch", "control": "StackPanel", "children": {"control": "Button"}})
            self.assertIn("bad-ch", str(cm_ch.exception))
            self.assertIn("children", str(cm_ch.exception))
            # Allowlisted-but-uninstalled font, distinct prefix-sharing family ("DejaVu Sans Mono" != "DejaVu Sans"),
            # and uncovered codepoints (including PasswordChar="\uE700" and Text="\uE700") must all fail publish_store
            # while preserving the prior store; accented text covered by the font's cmap ("café") must pass.
            uninst_store = Path(tmp) / "uninst_store"
            shutil.copytree(ROOT / "tests/reference", uninst_store)
            prev_uninst = (uninst_store / "cases.json").read_text(encoding="utf-8")
            uninst_fresh = Path(tmp) / "uninst_fresh"
            uninst_fresh.mkdir()
            latin_ranges = [[0x20, 0x7E], [0xA0, 0xFF]]
            (uninst_fresh / "cases.json").write_text(json.dumps({
                "installed_fonts": ["dejavu sans mono"],
                "installed_font_ranges": {"dejavu sans mono": latin_ranges},
                "cases": [],
            }), encoding="utf-8")
            for bad_spec, want_msg in (
                ({"tb-inter": {"id": "tb-inter", "control": "TextBlock", "properties": {"Text": "Hi", "FontFamily": "Inter"}}}, "not an exact installed font family"),
                ({"tb-prefix": {"id": "tb-prefix", "control": "TextBlock", "properties": {"Text": "Hi", "FontFamily": "DejaVu Sans"}}}, "not an exact installed font family"),
                ({"tb-glyph": {"id": "tb-glyph", "control": "TextBlock", "properties": {"Text": "\uE700", "FontFamily": "DejaVu Sans Mono"}}}, "not covered by installed FontFamily"),
                ({"pw-glyph": {"id": "pw-glyph", "control": "PasswordBox", "properties": {"Password": "a", "PasswordChar": "\uE700", "FontFamily": "DejaVu Sans Mono"}}}, "not covered by installed FontFamily"),
            ):
                with self.assertRaises(ValueError) as cm_uf:
                    ref_run.publish_store(uninst_fresh, uninst_store, bad_spec)
                self.assertIn(want_msg, str(cm_uf.exception))
                self.assertEqual((uninst_store / "cases.json").read_text(encoding="utf-8"), prev_uninst)
            # Exact installed family with cmap-covered accented text ("café") and masked PasswordBox ("漢" masked by "*") pass;
            # numeric displayable content (OnContent=123) against an A-Z-only cmap fails.
            ref_run.check_no_prohibited_assets(
                {"id": "tb-cafe-ok", "control": "TextBlock", "properties": {"Text": "caf\u00e9", "FontFamily": "DejaVu Sans Mono"}},
                require_installed=True, installed_fonts=["dejavu sans mono"],
                installed_font_ranges={"dejavu sans mono": latin_ranges},
            )
            ref_run.check_no_prohibited_assets(
                {"id": "pw-masked-ok", "control": "PasswordBox", "properties": {"Password": "\u6f22", "PasswordChar": "*", "FontFamily": "DejaVu Sans Mono"}},
                require_installed=True, installed_fonts=["dejavu sans mono"],
                installed_font_ranges={"dejavu sans mono": latin_ranges},
            )
            ref_run.check_no_prohibited_assets(
                {"id": "pw-visible-ok", "control": "PasswordBox", "properties": {"Password": "abc", "PasswordRevealMode": "Visible", "FontFamily": "DejaVu Sans Mono"}},
                require_installed=True, installed_fonts=["dejavu sans mono"],
                installed_font_ranges={"dejavu sans mono": latin_ranges},
            )
            for bad_num_case in (
                {"id": "ts-num-uncovered", "control": "ToggleSwitch", "properties": {"OnContent": 123, "OffContent": 123, "FontFamily": "Inter"}},
                {"id": "nb-num-uncovered", "control": "NumberBox", "properties": {"Value": 123, "FontFamily": "Inter"}},
            ):
                with self.assertRaises(ValueError) as cm_num_lbl:
                    ref_run.check_no_prohibited_assets(
                        bad_num_case,
                        require_installed=True, installed_fonts=["inter"],
                        installed_font_ranges={"inter": [[0x41, 0x5A]]},
                    )
                self.assertIn("not covered by installed FontFamily", str(cm_num_lbl.exception))
            # Scripted TextBox typing uncovered letter 'A' and RichEditBox typing Shift+1 ('!') against digit-only cmap must fail;
            # masked PasswordBox typing 'A' with PasswordChar='*' covered by cmap must pass; nested DatePicker in Grid must preserve captured_frame.
            with self.assertRaises(ValueError) as cm_scr_tb:
                ref_run.check_no_prohibited_assets(
                    {"id": "tb-script-key", "control": "TextBox", "properties": {"FontFamily": "Inter"},
                     "script": [{"action": "focus"}, {"action": "key_press", "key": "A"}]},
                    require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x30, 0x39]]},
                )
            self.assertIn("not covered by installed FontFamily", str(cm_scr_tb.exception))
            with self.assertRaises(ValueError) as cm_scr_reb:
                ref_run.check_no_prohibited_assets(
                    {"id": "tb-shift-bang", "control": "TextBox", "properties": {"FontFamily": "Inter"},
                     "script": [{"action": "focus"}, {"action": "key_press", "key": "Number1", "modifiers": ["Shift"]}]},
                    require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x31, 0x31]]},
                    captured_frame={"id": "tb-shift-bang", "rendered_text": []},
                )
            self.assertIn("U+0021", str(cm_scr_reb.exception))
            ref_run.check_no_prohibited_assets(
                {"id": "pw-masked-script", "control": "PasswordBox", "properties": {"PasswordChar": "*", "FontFamily": "Inter"},
                 "script": [{"action": "focus"}, {"action": "key_press", "key": "A"}]},
                require_installed=True, installed_fonts=["inter"],
                installed_font_ranges={"inter": [[0x2A, 0x2A]]},
                captured_frame={"id": "pw-masked-script", "rendered_text": [{"element": "PasswordBox", "font": "Inter", "text": "*"}]},
            )
            # Locale-formatted DatePicker without captured rendered_text fails; with localized 'März' fails ASCII-only cmap and passes Latin-1 cmap.
            dp_case = {"id": "dp-locale", "control": "DatePicker", "properties": {"FontFamily": "Inter"}}
            with self.assertRaises(ValueError) as cm_dp_nocap:
                ref_run.check_no_prohibited_assets(
                    dp_case, require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x20, 0x7E]]},
                )
            self.assertIn("requires captured rendered_text", str(cm_dp_nocap.exception))
            dp_cap = {"id": "dp-locale", "rendered_text": [{"element": "TextBlock", "font": "Inter", "text": "M\u00e4rz 2026"}]}
            with self.assertRaises(ValueError) as cm_dp_de:
                ref_run.check_no_prohibited_assets(
                    dp_case, require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x20, 0x7E]]}, captured_frame=dp_cap,
                )
            self.assertIn("U+00E4", str(cm_dp_de.exception))
            ref_run.check_no_prohibited_assets(
                dp_case, require_installed=True, installed_fonts=["inter"],
                installed_font_ranges={"inter": latin_ranges}, captured_frame=dp_cap,
            )
            ref_run.check_no_prohibited_assets(
                {"id": "grid-dp", "control": "Grid", "children": [dp_case]},
                require_installed=True, installed_fonts=["inter"],
                installed_font_ranges={"inter": [[0x20, 0x7E]]},
                captured_frame={"id": "grid-dp", "rendered_text": [{"element": "TextBlock", "font": "Inter", "text": "March"}]},
            )
            # TextTrimming=CharacterEllipsis requires captured rendered_text; fitting text without U+2026 passes ASCII-only cmap,
            # while trimmed text carrying U+2026 fails without U+2026 coverage and passes with it.
            trim_case = {"id": "tb-trim", "control": "TextBlock", "properties": {
                "Text": "A" * 80, "Width": 40, "TextTrimming": "CharacterEllipsis", "FontFamily": "Inter",
            }}
            with self.assertRaises(ValueError) as cm_trim_nocap:
                ref_run.check_no_prohibited_assets(
                    trim_case, require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x20, 0x7E]]},
                )
            self.assertIn("requires captured rendered_text", str(cm_trim_nocap.exception))
            with self.assertRaises(ValueError) as cm_trim:
                ref_run.check_no_prohibited_assets(
                    trim_case, require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x20, 0x7E]]},
                    captured_frame={"id": "tb-trim", "rendered_text": [{"element": "TextBlock", "font": "Inter", "text": "A" * 80 + "\u2026"}]},
                )
            self.assertIn("U+2026", str(cm_trim.exception))
            ref_run.check_no_prohibited_assets(
                trim_case, require_installed=True, installed_fonts=["inter"],
                installed_font_ranges={"inter": [[0x20, 0x7E], [0x2026, 0x2026]]},
                captured_frame={"id": "tb-trim", "rendered_text": [{"element": "TextBlock", "font": "Inter", "text": "A" * 80 + "\u2026"}]},
            )
            fit_case = {"id": "tb-trim-fit", "control": "TextBlock", "properties": {
                "Text": "A", "Width": 400, "TextTrimming": "CharacterEllipsis", "FontFamily": "Inter",
            }}
            ref_run.check_no_prohibited_assets(
                fit_case, require_installed=True, installed_fonts=["inter"],
                installed_font_ranges={"inter": [[0x41, 0x41]]},
                captured_frame={"id": "tb-trim-fit", "rendered_text": [{"element": "TextBlock", "font": "Inter", "text": "A"}]},
            )
            # Plain RichEditBox with Inter 'A' passes; unverified tab leader or rich decoration is refused.
            ref_run.check_no_prohibited_assets(
                {"id": "reb-plain", "control": "RichEditBox", "properties": {"FontFamily": "Inter"}},
                require_installed=True, installed_fonts=["inter"],
                installed_font_ranges={"inter": [[0x41, 0x41]]},
                captured_frame={"id": "reb-plain", "rendered_text": [{"element": "RichEditBox", "font": "Inter", "text": "A"}]},
            )
            with self.assertRaises(ValueError) as cm_reb_tab:
                ref_run.check_no_prohibited_assets(
                    {"id": "reb-tab", "control": "RichEditBox", "properties": {"FontFamily": "Inter"}},
                    require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x41, 0x42]]},
                    captured_frame={"id": "reb-tab", "rendered_text": [{"element": "RichEditBox", "font": "Inter", "text": "A\tB"}]},
                )
            self.assertIn("tab leader", str(cm_reb_tab.exception))
            with self.assertRaises(ValueError) as cm_reb_dec:
                ref_run.check_no_prohibited_assets(
                    {"id": "reb-dec", "control": "RichEditBox", "properties": {"FontFamily": "Inter"}},
                    require_installed=True, installed_fonts=["inter"],
                    installed_font_ranges={"inter": [[0x20, 0x7E]]},
                    captured_frame={"id": "reb-dec", "rendered_text": [
                        {"element": "RichEditBox", "font": "__unverified_rich_decoration__", "text": "TabLeader"},
                        {"element": "RichEditBox", "font": "Inter", "text": "A"},
                    ]},
                )
            self.assertIn("permitted non-Microsoft FontFamily", str(cm_reb_dec.exception))
            # Clipboard paste chords (Control+V / Shift+Insert) are disallowed in reference scripts.
            for bad_paste in (
                [{"action": "focus"}, {"action": "key_press", "key": "V", "modifiers": ["Control"]}],
                [{"action": "focus"}, {"action": "key_down", "key": "Shift"}, {"action": "key_press", "key": "Insert"}],
            ):
                with self.assertRaises(ValueError) as cm_paste:
                    ref_run.check_no_prohibited_assets(
                        {"id": "reb-paste", "control": "RichEditBox", "properties": {"FontFamily": "Inter"}, "script": bad_paste},
                        require_installed=True, installed_fonts=["inter"],
                        installed_font_ranges={"inter": [[0x20, 0x7E]]},
                        captured_frame={"id": "reb-paste", "rendered_text": []},
                    )
                self.assertIn("clipboard paste", str(cm_paste.exception))
            # key_press Control releases a previously held Control, so a subsequent plain key_press V is allowed;
            # same-script Control+C followed by Control+V is also allowed.
            ref_run.check_no_prohibited_assets(
                {"id": "reb-plain-v-after-ctrl-press", "control": "RichEditBox", "properties": {"FontFamily": "Inter"},
                 "script": [
                     {"action": "key_down", "key": "Control"},
                     {"action": "key_press", "key": "Control"},
                     {"action": "key_press", "key": "V"},
                 ]},
                require_installed=True, installed_fonts=["inter"],
                installed_font_ranges={"inter": [[0x56, 0x56], [0x76, 0x76]]},
                captured_frame={"id": "reb-plain-v-after-ctrl-press", "rendered_text": [{"element": "RichEditBox", "font": "Inter", "text": "v"}]},
            )
            ref_run.check_no_prohibited_assets(
                {"id": "tb-copy-paste-ok", "control": "TextBox", "properties": {"FontFamily": "Inter"},
                 "script": [
                     {"action": "focus"},
                     {"action": "key_press", "key": "A"},
                     {"action": "key_press", "key": "C", "modifiers": ["Control"]},
                     {"action": "key_press", "key": "V", "modifiers": ["Control"]},
                 ]},
                require_installed=True, installed_fonts=["inter"],
                installed_font_ranges={"inter": [[0x20, 0x7E]]},
                captured_frame={"id": "tb-copy-paste-ok", "rendered_text": [{"element": "TextBox", "font": "Inter", "text": "AA"}]},
            )
            # Grid RowDefinitions/ColumnDefinitions and attached layout props are non-text and publish without FontFamily;
            # custom template_xaml is refused from committed store publication.
            ref_run.check_no_prohibited_assets(
                {"id": "row-grid", "control": "Grid", "properties": {"RowDefinitions": [40, 40], "ColumnDefinitions": ["*", "Auto"]}},
                require_installed=True, installed_fonts=[], installed_font_ranges={},
            )
            with self.assertRaises(ValueError) as cm_tpl:
                ref_run.check_no_prohibited_assets(
                    {"id": "tpl-img", "control": "Button", "template_xaml": "<ControlTemplate><Image/></ControlTemplate>"},
                    require_installed=True, installed_fonts=[], installed_font_ranges={},
                    captured_frame={"id": "tpl-img", "rendered_text": []},
                )
            self.assertIn("template_xaml", str(cm_tpl.exception))
            # RTL compiled-template fallback must mirror asymmetric horizontal insets (Padding [2, 0, 8, 0] -> X=2 LTR vs X=8 RTL).
            dg_ltr = check_pkg.check_missing_control_case(
                {"id": "mc-dg-ltr", "control": "DataGrid", "flow_direction": "LeftToRight", "properties": {"Padding": [2, 0, 8, 0]}},
                committed_pkg, ROOT / "ui/template_data.c",
            )
            dg_rtl = check_pkg.check_missing_control_case(
                {"id": "mc-dg-rtl", "control": "DataGrid", "flow_direction": "RightToLeft", "properties": {"Padding": [2, 0, 8, 0]}},
                committed_pkg, ROOT / "ui/template_data.c",
            )
            ltr_scroll = dg_ltr["layout"]["Children"][0]["Children"][0]["Children"][0]["Rect"]
            rtl_scroll = dg_rtl["layout"]["Children"][0]["Children"][0]["Children"][0]["Rect"]
            self.assertEqual(ltr_scroll["X"], 3)  # 1px border + 2px left padding
            self.assertEqual(rtl_scroll["X"], 9)  # 1px border + 8px mirrored right padding
            self.assertEqual(dg_rtl["flow_direction"], "RightToLeft")
            # Scale metadata consistency: works for both 100%-host viewbox-vector captures and genuine 150%-host native-dpi captures.
            s150_committed = next(c for c in ref_run.open_reference_manifest(ROOT / "tests/reference")["cases"] if c["id"] == "button-Normal-Dark-s150")
            self.assertIn(s150_committed.get("scale_mode"), ("viewbox-vector", "native-dpi"))
            self.assertEqual(s150_committed.get("effective_rasterization_scale"), s150_committed.get("host_rasterization_scale"))
            def _require_native_dpi_capture(entry):
                req_s = float(entry.get("scale", 1.0))
                eff_s = float(entry.get("effective_rasterization_scale", 1.0))
                if entry.get("scale_mode") != "native-dpi" or abs(eff_s - req_s) > 1e-6:
                    raise ValueError(f"{entry.get('id')}: not a native-dpi capture (mode={entry.get('scale_mode')}, eff={eff_s}, req={req_s})")
            if s150_committed.get("scale_mode") == "native-dpi":
                _require_native_dpi_capture(s150_committed)
            else:
                self.assertEqual(s150_committed.get("host_rasterization_scale"), 1.0)
                with self.assertRaises(ValueError):
                    _require_native_dpi_capture(s150_committed)
            # Committed probe-r4-s15 layout child and automation root must agree in normalized logical coordinates.
            probe15 = next(c for c in ref_run.open_reference_manifest(ROOT / "tests/reference")["cases"] if c["id"] == "probe-r4-s15")
            self.assertEqual(probe15["layout"]["Children"][0]["Rect"], probe15["automation"]["Rect"])
            # Alpha difference outside mask must fail compare_frames_with_layout_mask (4-channel BGRA check).
            with self.assertRaises(ValueError):
                compare_frames_with_layout_mask(bytes([0, 0, 0, 0]), bytes([0, 0, 0, 255]), 1, 1, 1.0, [], [], limit=0)
            # Downstream drawing manifest validator and unfiltered per-case dump assertions must both accept fallbacks,
            # verifying real nested hierarchy, border inset, case-insensitive frame dimensions, and ControlType.
            committed_manifest = ref_run.open_reference_manifest(ROOT / "tests/reference")
            combined_manifest = {
                **committed_manifest,
                "cases": list(committed_manifest["cases"]) + [by_mc_id["mc-wrap"], by_mc_id["mc-dgrid"]],
            }
            validate_manifest(combined_manifest)
            for c in combined_manifest["cases"]:
                self.assertIsInstance(c.get("layout"), dict)
                self.assertIsInstance(c["layout"].get("Rect"), dict)
                self.assertIsInstance(c["layout"].get("Children"), list)
                self.assertIsInstance(c.get("automation"), dict)
                self.assertTrue(isinstance(c["automation"].get("ControlType"), str) and c["automation"]["ControlType"])
                self.assertIsInstance(c["automation"].get("Rect"), dict)
                self.assertIsInstance(c["automation"].get("IsEnabled"), bool)
            # WrapPanel nests ItemsHost inside RootBorder (1 immediate child, 1 grandchild).
            self.assertEqual(len(by_mc_id["mc-wrap"]["layout"]["Children"]), 1)
            self.assertEqual(by_mc_id["mc-wrap"]["layout"]["Children"][0]["Name"], "RootBorder")
            self.assertEqual(by_mc_id["mc-wrap"]["layout"]["Children"][0]["Children"][0]["Name"], "ItemsHost")
            # DataGrid nests RootGrid -> RootBorder (1px inset) -> ScrollHost -> RowsHost and nests RowsHost inside ScrollHost in automation.
            dg_grid = by_mc_id["mc-dgrid"]["layout"]["Children"][0]
            dg_border = dg_grid["Children"][0]
            dg_scroll = dg_border["Children"][0]
            self.assertEqual((dg_grid["Name"], dg_border["Name"], dg_scroll["Name"]), ("RootGrid", "RootBorder", "ScrollHost"))
            self.assertEqual(dg_scroll["Rect"], {"X": 1, "Y": 1, "Width": 158, "Height": 62})
            self.assertIn("Scroll", by_mc_id["mc-dgrid"]["automation"]["Patterns"])
            dg_auto_children = by_mc_id["mc-dgrid"]["automation"]["Children"]
            self.assertEqual(len(dg_auto_children), 1)
            self.assertEqual(dg_auto_children[0]["Name"], "ScrollHost")
            self.assertEqual(len(dg_auto_children[0]["Children"]), 1)
            self.assertEqual(dg_auto_children[0]["Children"][0]["Name"], "RowsHost")
            # Configured BorderThickness=4 + Padding=3 -> (7, 7, 146, 50); asymmetric array Padding=[1,2,3,4] -> (2, 3, 154, 56).
            dg_custom = check_pkg.check_missing_control_case(
                {"id": "mc-dgrid-custom", "control": "DataGrid", "properties": {"BorderThickness": 4, "Padding": 3}},
                committed_pkg, ROOT / "ui/template_data.c",
            )
            dg_c_scroll = dg_custom["layout"]["Children"][0]["Children"][0]["Children"][0]
            self.assertEqual(dg_c_scroll["Rect"], {"X": 7, "Y": 7, "Width": 146, "Height": 50})
            dg_asym = check_pkg.check_missing_control_case(
                {"id": "mc-dgrid-asym", "control": "DataGrid", "properties": {"Padding": [1, 2, 3, 4]}},
                committed_pkg, ROOT / "ui/template_data.c",
            )
            dg_a_scroll = dg_asym["layout"]["Children"][0]["Children"][0]["Children"][0]
            self.assertEqual(dg_a_scroll["Rect"], {"X": 2, "Y": 3, "Width": 154, "Height": 56})
            # Fractional DIP padding preserves exact fractional coordinates.
            dg_frac = check_pkg.check_missing_control_case(
                {"id": "mc-dgrid-frac", "control": "DataGrid", "properties": {"Padding": [0.5, 1.5, 2.5, 3.5]}},
                committed_pkg, ROOT / "ui/template_data.c",
            )
            dg_f_scroll = dg_frac["layout"]["Children"][0]["Children"][0]["Children"][0]
            self.assertEqual(dg_f_scroll["Rect"], {"X": 1.5, "Y": 2.5, "Width": 155, "Height": 57})
            # Unknown frame key ("Widht"), fractional width (0.5), 32-bit overflow, and non-string background must fail.
            with self.assertRaises(ValueError):
                ref_run.normalize_case_spec({"id": "bad-frame", "control": "DataGrid", "frame": {"Widht": 80}})
            for bad_frame in ({"Widht": 80}, {"width": 0.5}, {"width": 2147483648}, {"background": 42}):
                with self.assertRaises(check_pkg.PackageDrift):
                    check_pkg.check_missing_control_case(
                        {"id": "bad-frame", "control": "DataGrid", "frame": bad_frame},
                        committed_pkg, ROOT / "ui/template_data.c",
                    )
            # Case-insensitive frame dimensions ({"Width": 80, "Height": 40}) and IsEnabled: False must be honored.
            wrap_sized = check_pkg.check_missing_control_case(
                {"id": "mc-wrap-sized", "control": "WrapPanel", "frame": {"Width": 80, "Height": 40}, "properties": {"IsEnabled": False}},
                committed_pkg, ROOT / "ui/template_data.c",
            )
            self.assertEqual(wrap_sized["layout"]["Rect"], {"X": 0, "Y": 0, "Width": 80, "Height": 40})
            self.assertFalse(wrap_sized["automation"]["IsEnabled"])

            # Real compiled-template fallback routed end-to-end through reference/run.py (ToggleSwitch -> DefaultToggleSwitchStyle).
            sim_ok = {
                **orig_pkg,
                "missing_controls": [{
                    "control": "ToggleSwitch",
                    "reason": "Simulated absent control",
                    "basis": "compiled-template",
                    "compiled_template": "DefaultToggleSwitchStyle",
                    "expected_elements": 23,
                    "expected_states": 9,
                    "expected_setters": 11,
                }],
            }
            check_pkg.verify_missing_controls(sim_ok, fake / "ui/template_data.c")
            sim_pkg_path = Path(tmp) / "sim_package.json"
            sim_pkg_path.write_text(json.dumps(sim_ok), encoding="utf-8")
            sim_cases_path = Path(tmp) / "sim_cases.json"
            sim_cases_path.write_text(json.dumps({"cases": [{
                "id": "ts-fallback", "control": "ToggleSwitch",
                "expected_elements": 23, "expected_states": 9, "expected_setters": 11,
            }]}), encoding="utf-8")
            sim_out = Path(tmp) / "sim_out"
            ref_run.run_reference("unused-exe", sim_out, cases_path=sim_cases_path, pkg_manifest_path=sim_pkg_path)
            sim_manifest = json.loads((sim_out / "cases.json").read_text(encoding="utf-8"))
            self.assertEqual(len(sim_manifest["cases"]), 1)
            res_case = sim_manifest["cases"][0]
            self.assertEqual(
                (res_case["basis"], res_case["template"], res_case["verified_elements"], res_case["verified_states"], res_case["verified_setters"]),
                ("compiled-template", "DefaultToggleSwitchStyle", 23, 9, 11),
            )
            sim_bad_cases = Path(tmp) / "sim_bad_cases.json"
            sim_bad_cases.write_text(json.dumps({"cases": [{
                "id": "ts-bad", "control": "ToggleSwitch", "expected_states": 999,
            }]}), encoding="utf-8")
            with self.assertRaises(check_pkg.PackageDrift):
                ref_run.run_reference("unused-exe", Path(tmp) / "sim_bad_out", cases_path=sim_bad_cases, pkg_manifest_path=sim_pkg_path)

            # 6. Nonexistent --nuget-pkg path must fail explicitly.
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.verify_package(ROOT, nuget_pkg=Path(tmp) / "nonexistent")

            # 7. Synthetic live DLL + generic.xaml + WinUI checkout verification runs unconditionally on every host.
            syn_commit = "b" * 40
            syn_nuget = Path(tmp) / "syn_nuget"
            (syn_nuget / "runtimes-framework/win-x64/native").mkdir(parents=True)
            (syn_nuget / "lib/native/Microsoft.UI/Themes").mkdir(parents=True)
            (syn_nuget / "runtimes-framework/win-x64/native/Microsoft.ui.xaml.dll").write_bytes(
                f"FileVersion\x003.1.8.2608 (syn-{syn_commit})\x00".encode("utf-16-le")
            )
            syn_gx_xml = (
                '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" '
                'xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">'
                '<Style x:Key="DefaultButtonStyle" TargetType="Button"><Setter Property="Template"><Setter.Value><ControlTemplate><Grid/></ControlTemplate></Setter.Value></Setter></Style>'
                '<Style x:Key="PkgOnlyStyle" TargetType="ToggleSwitch"><Setter Property="Template"><Setter.Value><ControlTemplate><Border/></ControlTemplate></Setter.Value></Setter></Style>'
                '<Style x:Key="DefaultTextBoxStyle" TargetType="TextBox"><Setter Property="Template"><Setter.Value><ControlTemplate><Grid/></ControlTemplate></Setter.Value></Setter></Style>'
                '<Style x:Key="DefaultListViewStyle" TargetType="ListView"><Setter Property="Template"><Setter.Value><ControlTemplate><Grid/></ControlTemplate></Setter.Value></Setter></Style>'
                '<Style x:Key="DefaultListViewItemStyle" TargetType="ListViewItem"><Setter Property="Template"><Setter.Value><ControlTemplate><Grid/></ControlTemplate></Setter.Value></Setter></Style>'
                '<Style x:Key="DefaultThumbStyle" TargetType="Thumb"><Setter Property="Template"><Setter.Value><ControlTemplate><Grid/></ControlTemplate></Setter.Value></Setter></Style>'
                '</ResourceDictionary>'
            )
            syn_gx = syn_nuget / "lib/native/Microsoft.UI/Themes/generic.xaml"
            syn_gx.write_text(syn_gx_xml, encoding="utf-8")
            syn_winui = Path(tmp) / "syn_winui"
            (syn_winui / "dxaml/xcp/dxaml/themes").mkdir(parents=True)
            (syn_winui / "LICENSE").write_text("MIT\n", encoding="utf-8")
            (syn_winui / "dxaml/xcp/dxaml/themes/generic.xaml").write_text(
                '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" '
                'xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">'
                '<Style x:Key="DefaultButtonStyle" TargetType="Button"><Setter Property="Template"><Setter.Value><ControlTemplate><Border/></ControlTemplate></Setter.Value></Setter></Style>'
                '<Style x:Key="PinOnlyStyle" TargetType="Button"><Setter Property="Template"><Setter.Value><ControlTemplate><Grid/></ControlTemplate></Setter.Value></Setter></Style>'
                '</ResourceDictionary>',
                encoding="utf-8",
            )
            syn_pkg = json.loads(json.dumps(orig_pkg))
            syn_pkg["package_source_commit"] = syn_commit
            syn_pkg["generic_xaml_sha256"] = hashlib.sha256(syn_gx.read_bytes()).hexdigest()
            syn_pkg["template_diffs"] = {
                "changed": ["DefaultButtonStyle"],
                "pin_only": ["PinOnlyStyle"],
                "package_only": ["DefaultListViewItemStyle", "DefaultListViewStyle", "DefaultTextBoxStyle", "DefaultThumbStyle", "PkgOnlyStyle"],
            }
            syn_pkg["provenance_sha256"] = check_pkg.compute_provenance_sha256(syn_pkg)
            pkg_file.write_text(json.dumps(syn_pkg), encoding="utf-8")
            syn_info = check_pkg.verify_package(fake, winui_checkout=syn_winui, nuget_pkg=syn_nuget, require_live=True)
            self.assertTrue(syn_info["checked_live"])

            bad_commit = {**syn_pkg, "package_source_commit": "c" * 40}
            bad_commit["provenance_sha256"] = check_pkg.compute_provenance_sha256(bad_commit)
            pkg_file.write_text(json.dumps(bad_commit), encoding="utf-8")
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.verify_package(fake, winui_checkout=syn_winui, nuget_pkg=syn_nuget, require_live=True)

            bad_diff = json.loads(json.dumps(syn_pkg))
            bad_diff["template_diffs"]["changed"] = []
            bad_diff["provenance_sha256"] = check_pkg.compute_provenance_sha256(bad_diff)
            pkg_file.write_text(json.dumps(bad_diff), encoding="utf-8")
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.verify_package(fake, winui_checkout=syn_winui, nuget_pkg=syn_nuget, require_live=True)

    def test_package_provenance_live_dll_and_template_diffs(self):
        _, check_pkg = self._ref_modules()
        info = check_pkg.verify_package(ROOT, require_live=True)
        self.assertTrue(info["checked_live"])
        self.assertEqual(info["template_diffs"], {"changed": 25, "pin_only": 32, "package_only": 73})
        with tempfile.TemporaryDirectory() as tmp:
            fake = Path(tmp) / "repo"
            for rel in ("reference/package.json", "reference/Reference.csproj", "reference/packages.lock.json",
                        "tools/winui/pin.json", "ui/template_data.c", "ui/theme_data.c",
                        "reference/templates/WrapPanel.xaml", "reference/templates/UniformGrid.xaml",
                        "reference/templates/DataGrid.xaml", "reference/templates/DockPanel.xaml"):
                dst = fake / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(ROOT / rel, dst)
            pkg_file = fake / "reference/package.json"
            orig_pkg = json.loads(pkg_file.read_text(encoding="utf-8"))
            for bucket in ("changed", "pin_only", "package_only"):
                bad = json.loads(json.dumps(orig_pkg))
                bad["template_diffs"][bucket] = bad["template_diffs"][bucket][:-1]
                bad["provenance_sha256"] = check_pkg.compute_provenance_sha256(bad)
                pkg_file.write_text(json.dumps(bad), encoding="utf-8")
                with self.assertRaises(check_pkg.PackageDrift):
                    check_pkg.verify_package(fake, require_live=True)
            bad_commit = {**orig_pkg, "package_source_commit": "a" * 40}
            bad_commit["provenance_sha256"] = check_pkg.compute_provenance_sha256(bad_commit)
            pkg_file.write_text(json.dumps(bad_commit), encoding="utf-8")
            with self.assertRaises(check_pkg.PackageDrift):
                check_pkg.verify_package(fake, require_live=True)

    def test_layout_automation_scale_rtl_and_script_dumps(self):
        ref_run, _ = self._ref_modules()
        folder = ROOT / "tests/reference"
        manifest, frames = ref_run.read_reference_snapshot(folder)
        # Every stored case (including compiled-template fallbacks) must include structured layout and automation dumps.
        for c in manifest["cases"]:
            self.assertIsInstance(c.get("layout"), dict)
            self.assertIsInstance(c["layout"].get("Rect"), dict)
            self.assertIsInstance(c["layout"].get("Children"), list)
            self.assertIsInstance(c.get("automation"), dict)
            self.assertTrue(isinstance(c["automation"].get("ControlType"), str) and c["automation"]["ControlType"])
            self.assertIsInstance(c["automation"].get("Rect"), dict)
            self.assertIsInstance(c["automation"].get("IsEnabled"), bool)
        by_id = {c["id"]: c for c in manifest["cases"]}

        # 1. Button layout + automation dumps have frame-relative coords, Invoke pattern, and correct hierarchy.
        btn = by_id["button-Normal-Dark"]
        layout = btn["layout"]
        self.assertEqual(layout["Type"], "Grid")
        self.assertEqual((layout["Rect"]["X"], layout["Rect"]["Y"], layout["Rect"]["Width"], layout["Rect"]["Height"]), (0, 0, 160, 64))
        btn_node = layout["Children"][0]
        self.assertEqual(btn_node["Type"], "Button")
        self.assertEqual(btn_node["Name"], "TargetButton")
        self.assertEqual((btn_node["Rect"]["X"], btn_node["Rect"]["Y"], btn_node["Rect"]["Width"], btn_node["Rect"]["Height"]), (20, 16, 120, 32))
        auto = btn["automation"]
        self.assertEqual(auto["ControlType"], "Button")
        self.assertTrue(auto["IsEnabled"])
        self.assertFalse(auto["HasKeyboardFocus"])
        self.assertIn("Invoke", auto["Patterns"])
        self.assertEqual((auto["Rect"]["X"], auto["Rect"]["Y"], auto["Rect"]["Width"], auto["Rect"]["Height"]), (20, 16, 120, 32))

        # 2. Visually forced Disabled vs actually disabled (IsEnabled=false).
        self.assertTrue(by_id["button-Disabled-Dark"]["automation"]["IsEnabled"])
        self.assertFalse(by_id["button-ReallyDisabled-Dark"]["automation"]["IsEnabled"])

        # 3. Scaled captures at 150%, 200%, 300% (both Dark and Light) pass crispness/anti-stairstep checks, while bilinear & nearest fail.
        s100_dark = frames["button-Normal-Dark.bgra"]
        s100_light = frames["button-Normal-Light.bgra"]
        for cid, theme, base100, scale, w, h in [
            ("button-Normal-Dark-s150", "Dark", s100_dark, 1.5, 240, 96),
            ("button-Normal-Dark-s200", "Dark", s100_dark, 2.0, 320, 128),
            ("button-Normal-Dark-s300", "Dark", s100_dark, 3.0, 480, 192),
            ("button-Normal-Light-s150", "Light", s100_light, 1.5, 240, 96),
            ("button-Normal-Light-s200", "Light", s100_light, 2.0, 320, 128),
            ("button-Normal-Light-s300", "Light", s100_light, 3.0, 480, 192),
        ]:
            case = by_id[cid]
            self.assertEqual((case["theme"], case["scale"], case["width"], case["height"]), (theme, scale, w, h))
            self.assertIn(case["scale_mode"], ("viewbox-vector", "native-dpi"))
            ar = case["automation"]["Rect"]
            self.assertEqual((ar["X"], ar["Y"], ar["Width"], ar["Height"]), (20, 16, 120, 32))
            real = frames[case["file"]]
            check_scaled_control_capture(case, real)
            with self.assertRaises(ValueError):
                check_scaled_control_capture(case, bilinear_upscale(base100, 160, 64, w, h))
            with self.assertRaises(ValueError):
                check_scaled_control_capture(case, nearest_upscale(base100, 160, 64, w, h))

        # 4. RTL capture mirrors HorizontalAlignment=Left to the right edge of the 160px frame.
        rtl_case = by_id["button-Normal-Dark-RTL"]
        self.assertEqual(rtl_case["flow_direction"], "RightToLeft")
        rtl_px = frames[rtl_case["file"]]
        xs = [x for x in range(160) if any(rtl_px[(32 * 160 + x) * 4 + k] != 32 for k in range(3))]
        self.assertEqual((min(xs), max(xs)), (40, 159))

        # 5. Scripted button log covers pointer, keyboard, and touch with real routed events and focus.
        slog = by_id["button-Script-Dark"]["script_log"]
        validate_script_log(slog)
        # Dropping any modality must fail.
        for drop_ev in ("Mouse", "KeyDown:", "Touch"):
            filtered = {
                **slog,
                "Events": [e for e in slog["Events"] if drop_ev not in e.get("PointerType", "") and drop_ev not in e.get("Event", "")],
            }
            with self.assertRaises(ValueError):
                validate_script_log(filtered)

        # Stripping PointerReleased or emptying Events must fail BOTH validate_script_log AND production store validation.
        no_rel = {**slog, "Events": [e for e in slog["Events"] if e.get("Event") != "PointerReleased"]}
        with self.assertRaises(ValueError):
            validate_script_log(no_rel)
        expected_specs = ref_run.load_case_specs(ref_run.CASES_DIR)
        for bad_label, bad_events in (("missing-release", no_rel["Events"]), ("empty-events", [])):
            with tempfile.TemporaryDirectory() as tmp_store_root:
                tmp_store = Path(tmp_store_root) / "reference"
                shutil.copytree(folder, tmp_store)
                idx = json.loads((tmp_store / "cases.json").read_text(encoding="utf-8"))
                for item in idx["cases"]:
                    if item.get("id") == "button-Script-Dark":
                        item["script_log"]["Events"] = bad_events
                (tmp_store / "cases.json").write_text(json.dumps(idx, indent=2), encoding="utf-8")
                with self.assertRaises(ValueError, msg=f"production store validator must reject {bad_label}"):
                    ref_run._validate_store_dir_unlocked(tmp_store, expected_specs)
        # Shift+Delete counts as a same-script cut in Python's script validator (matching Script.cs).
        ref_run._check_no_clipboard_paste("sd-case", [
            {"action": "key_press", "key": "Delete", "modifiers": ["Shift"]},
            {"action": "key_press", "key": "V", "modifiers": ["Control"]},
        ])
        # Unindexed .bgra in a marked raw capture output directory OR its .out.backup must be refused and survive byte-for-byte.
        with tempfile.TemporaryDirectory() as tmp_raw:
            raw_out = Path(tmp_raw) / "out"
            raw_src = Path(tmp_raw) / "src"
            raw_out.mkdir()
            raw_src.mkdir()
            (raw_out / ref_run.OUT_MARKER).write_text("astra-sdk-reference-output\n", encoding="utf-8")
            (raw_out / "cases.json").write_text(json.dumps({"cases": [{"id": "a", "file": "a.bgra"}]}), encoding="utf-8")
            (raw_out / "a.bgra").write_bytes(b"\x01\x02\x03\x04")
            keep_bytes = b"KEEP_ME_UNINDEXED_RAW_FRAME_BYTES"
            (raw_out / "keep_me.bgra").write_bytes(keep_bytes)
            (raw_src / "cases.json").write_text(json.dumps({"cases": []}), encoding="utf-8")
            with self.assertRaises(ValueError):
                ref_run._ensure_safe_capture_dir(raw_out)
            with self.assertRaises(ValueError):
                ref_run._publish_capture_output(raw_src, raw_out)
            self.assertEqual((raw_out / "keep_me.bgra").read_bytes(), keep_bytes)
            # Same ownership rule applies to a leftover .out.backup sibling alongside raw_out.
            (raw_out / "keep_me.bgra").unlink()
            raw_bak = Path(tmp_raw) / ".out.backup"
            raw_bak.mkdir()
            (raw_bak / ref_run.OUT_MARKER).write_text("astra-sdk-reference-output\n", encoding="utf-8")
            (raw_bak / "cases.json").write_text(json.dumps({"cases": [{"id": "a", "file": "a.bgra"}]}), encoding="utf-8")
            (raw_bak / "a.bgra").write_bytes(b"\x01\x02\x03\x04")
            bak_keep_bytes = b"KEEP_ME_IN_BACKUP_RAW_FRAME_BYTES"
            (raw_bak / "keep_bak.bgra").write_bytes(bak_keep_bytes)
            with self.assertRaises(ValueError):
                ref_run._ensure_safe_capture_dir(raw_out)
            with self.assertRaises(ValueError):
                ref_run._publish_capture_output(raw_src, raw_out)
            self.assertEqual((raw_bak / "keep_bak.bgra").read_bytes(), bak_keep_bytes)

    def test_rectangle_masking_for_text_and_icon_at_fractional_scale(self):
        ref_run, _ = self._ref_modules()
        folder = ROOT / "tests/reference"
        manifest, frames = ref_run.read_reference_snapshot(folder, filenames=["button-Icon-Dark-s150.bgra"])
        icon_case = next(c for c in manifest["cases"] if c["id"] == "button-Icon-Dark-s150")
        real = frames[icon_case["file"]]
        w, h, scale = icon_case["width"], icon_case["height"], float(icon_case["scale"])
        ref_rects = extract_mask_rects(icon_case["layout"])
        self.assertEqual(len(ref_rects), 1)
        # Candidate geometry is computed independently from the case spec (12x12 icon centered in 160x64 frame: x=74, y=26),
        # never copied from ref_rects, so a Dump.cs coordinate regression fails immediately.
        independent_icon = ("SdkIcon", 74.0, 26.0, 12.0, 12.0)
        independent_text = ("LabelText", 30.0, 24.0, 30.0, 14.0)
        ref_both = [*ref_rects, independent_text]
        cand_both = [independent_icon, independent_text]

        # Mutating pixels strictly inside the independently specified icon AND text rects must pass.
        mut = bytearray(real)
        for _, rx, ry, rw, rh in cand_both:
            px, py = round((rx + rw * 0.5) * scale), round((ry + rh * 0.5) * scale)
            mut[(py * w + px) * 4:(py * w + px) * 4 + 3] = bytes([255, 0, 255])
        compare_frames_with_layout_mask(
            bytes(mut), real, w, h, scale, cand_both, ref_both, limit=0,
            test_name="test_rectangle_masking_for_text_and_icon_at_fractional_scale",
            case_name="masked-button-s15",
        )

        # Moving a candidate rectangle by 1 device pixel at EVERY required scale (100%, 150%, 200%, 300%),
        # including half-pixel origins where ties-to-even rounding would otherwise collide (1.5 -> 2.5), must fail.
        for req_scale in (1.0, 1.5, 2.0, 3.0):
            one_px_dip = 1.0 / req_scale
            buf_s = bytes(round(60 * req_scale) * round(40 * req_scale) * 4)
            for base_x in (10.0, 1.5 / req_scale):
                ref_s = [("Lbl", base_x, 10.0, 2.0 / req_scale, 10.0)]
                cand_s_moved = [("Lbl", base_x + one_px_dip, 10.0, 2.0 / req_scale, 10.0)]
                with self.assertRaises(ValueError, msg=f"1-device-pixel move must fail at scale={req_scale} base_x={base_x}"):
                    compare_frames_with_layout_mask(
                        buf_s, buf_s, round(60 * req_scale), round(40 * req_scale), req_scale, cand_s_moved, ref_s, limit=0
                    )

        # Moving a candidate rectangle by 2 DIPs must fail even though its pixels are masked.
        moved = [(independent_icon[0], independent_icon[1] + 2.0, independent_icon[2], independent_icon[3], independent_icon[4]), independent_text]
        with self.assertRaises(ValueError):
            compare_frames_with_layout_mask(bytes(mut), real, w, h, scale, moved, ref_both, limit=0)

        # Missing a masked element must fail.
        with self.assertRaises(ValueError):
            compare_frames_with_layout_mask(bytes(mut), real, w, h, scale, [independent_icon], ref_both, limit=0)

        # Mutating a pixel immediately outside a masked rect must fail.
        outside = bytearray(real)
        out_x = round(independent_icon[1] * scale) - 2
        out_y = round(independent_icon[2] * scale)
        outside[(out_y * w + out_x) * 4] ^= 0x40
        with self.assertRaises(ValueError):
            compare_frames_with_layout_mask(bytes(outside), real, w, h, scale, cand_both, ref_both, limit=0)


class BenchmarkStability(unittest.TestCase):
    def test_drawing_speed_budgets_parity_and_scroll_stability(self):
        from contextlib import redirect_stderr, redirect_stdout
        from io import StringIO
        from itertools import chain, repeat
        from unittest.mock import call, patch
        import bench

        boundary = [13, 13.65, 13, 13] * 5 + [13]
        above = [13, 13.66, 13, 13] * 5 + [13]
        exe = Path(bench.__file__)
        args = ["bench.py", "--check-stability", "--exe", str(exe)]
        for initial, subsequent, expected in ((boundary, boundary, 0), (above, boundary, 0), (above, above, 1)):
            with self.subTest(first=initial[1], retry=subsequent[1]):
                samples = {scene: [13] * 21 for scene in bench.EXPECTED_SCENES}
                samples["fill"] = initial
                readings = chain([samples], repeat({"fill": subsequent}))
                with (patch.object(sys, "argv", args), patch.object(bench.time, "sleep"),
                      patch.object(bench, "run_bench", side_effect=readings) as measure,
                      redirect_stdout(StringIO()) as output, redirect_stderr(StringIO()) as errors):
                    self.assertEqual(bench.main(), expected, errors.getvalue())
                if expected:
                    self.assertIn("FAIL: fill: unstable spread 5.08%", errors.getvalue())
                else:
                    calls = [call(exe, [])]
                    if initial == above:
                        calls.append(call(exe, ["--scene", "fill"], scenes=("fill",)))
                    self.assertEqual(measure.call_args_list, calls)
                    self.assertRegex(output.getvalue(), r"fill\s+13\.000 cyc/px  \(spread 5\.00%\)")

        with (patch.dict(os.environ, COLUMNS="160"),
              patch.object(sys, "argv", ["bench.py", "--check-stability", "--help"]),
              redirect_stdout(StringIO()) as help_text, self.assertRaises(SystemExit) as exit_code):
            bench.main()
        self.assertEqual(exit_code.exception.code, 0)
        self.assertIn("half-to-half drift or the 5th-largest trial deviation from median exceeds 5 percent",
                      help_text.getvalue())


@unittest.skipUnless(os.name == "nt" or "microsoft" in platform.release().lower(), "needs Windows, directly or through WSL")
class Drawing(unittest.TestCase):
    def test_drawing(self):
        self.assertEqual(subprocess.run([str(BUILD / "ui-tests.exe")], stdin=subprocess.DEVNULL, capture_output=True, timeout=60).returncode, 0)

    def test_host_callback_table(self):
        self.assertEqual(subprocess.run([str(BUILD / "test" / "test-host.exe")], stdin=subprocess.DEVNULL, capture_output=True, timeout=60).returncode, 0)

    def test_five_scale_panel_layout_matches_winui_oracle(self):
        sys.path.insert(0, str(ROOT / "tests"))
        import layout_cases
        oracle_path = ROOT / "tests/fixtures/layout_reference.json"
        oracle = json.loads(oracle_path.read_text(encoding="utf-8"))
        proc = subprocess.run([str(BUILD / "layout-dump.exe")], stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        actual = json.loads(proc.stdout)

        # Verify every required base case at all 5 scales independently of whichever entries appear in the file.
        for scale in layout_cases.SCALES:
            tag = layout_cases.scale_tag(scale)
            for base_name in layout_cases.REQUIRED_NODES:
                cid = f"{base_name}-{tag}"
                self.assertIn(cid, oracle, f"oracle missing {cid}")
                self.assertIn(cid, actual, f"layout-dump missing {cid}")
                diffs = layout_cases.compare_named_layouts(
                    cid, base_name, oracle[cid]["nodes"], actual[cid]["nodes"], tol=0.05
                )
                self.assertEqual(diffs, [], "\n".join(diffs))

        # Verify fractional plateau rounding actually differs from unrounded coordinates at 100%, 125%, 150%, 300%.
        for tag in ("s100", "s125", "s150", "s300"):
            nodes = actual[f"border-round-{tag}"]["nodes"]
            rx = nodes["RoundedChild"]["Rect"]["X"]
            ux = nodes["UnroundedChild"]["Rect"]["X"] - 60.0
            self.assertNotAlmostEqual(rx, ux, places=2, msg=f"expected rounding difference at {tag}: rounded={rx} unrounded={ux}")

        # Verify stored reference Button (120x32 centered in 160x64) against tests/reference/cases.json button-Normal-Dark.
        ref_manifest = json.loads((ROOT / "tests/reference/cases.json").read_text(encoding="utf-8"))
        ref_btn = next(c for c in ref_manifest["cases"] if c["id"] == "button-Normal-Dark")
        def _find_type(node, typ):
            if node.get("Type") == typ:
                return node
            for ch in node.get("Children", []):
                hit = _find_type(ch, typ)
                if hit is not None:
                    return hit
            return None
        ref_btn_node = _find_type(ref_btn["layout"], "Button")
        self.assertIsNotNone(ref_btn_node, "button-Normal-Dark missing Button node in layout")
        ref_rect = ref_btn_node["Rect"]
        sdk_rect = actual["stored-button-s100"]["nodes"]["StoredButton"]["Rect"]
        for k in ("X", "Y", "Width", "Height"):
            self.assertAlmostEqual(sdk_rect[k], ref_rect[k], places=2, msg=f"stored button {k}: sdk={sdk_rect[k]} ref={ref_rect[k]}")

        # Verify compiled StackPanel XAML template end-to-end: compile real XAML via tools/winui/templates.py,
        # build and execute a freestanding C harness linked against libAstraOSUI.a, and assert child layout.
        sys.path.insert(0, str(ROOT / "tools/winui"))
        import templates as tpl_mod
        xaml = (
            '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"'
            ' xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">'
            '<ControlTemplate TargetType="ContentControl">'
            '<StackPanel Orientation="Horizontal" Spacing="8">'
            '<Border x:Name="TplA" Width="20" Height="10"/>'
            '<Border x:Name="TplB" Width="30" Height="10"/>'
            '</StackPanel>'
            '</ControlTemplate>'
            '</ResourceDictionary>'
        )
        doc = tpl_mod.parse_xaml(xaml, "stack_test.xaml")
        comp = tpl_mod.Compiler(res_dict={}, brushes={}, values={})
        comp.compile_control_template(doc.children[0], key="StackTestTpl", target_type="ContentControl", style_setters=(0, 0), enum_id="ASTRA_TEMPLATE_STACK_TEST")
        tpl_mod.verify_fully_consumed(doc.children[0])
        emitted = tpl_mod.emit(comp)
        h_text, c_text = emitted["template_data.h"], emitted["template_data.c"]
        self.assertIn("ASTRA_ELEM_STACK_PANEL", c_text)
        self.assertIn('"Horizontal"', c_text)
        self.assertIn('"Spacing"', c_text)
        cc = None
        for comp_cmake in sorted((BUILD / "CMakeFiles").glob("*/CMakeCCompiler.cmake")):
            for line in comp_cmake.read_text(encoding="utf-8", errors="ignore").splitlines():
                if line.startswith('set(CMAKE_C_COMPILER "') and line.endswith('")'):
                    cand = line[len('set(CMAKE_C_COMPILER "'):-2]
                    if Path(cand).is_file():
                        cc = cand
                        break
            if cc:
                break
        if cc is None and (BUILD / "CMakeCache.txt").is_file():
            for line in (BUILD / "CMakeCache.txt").read_text(encoding="utf-8", errors="ignore").splitlines():
                if line.startswith("CMAKE_C_COMPILER:FILEPATH="):
                    cand = line.split("=", 1)[1].strip()
                    if Path(cand).is_file():
                        cc = cand
                        break
        if cc is None:
            for cand in (LLVM / f"x86_64-w64-mingw32-clang{EXE}", LLVM / f"clang{EXE}"):
                if cand.is_file():
                    cc = str(cand)
                    break
        self.assertIsNotNone(cc, f"C compiler not found in {BUILD}")
        with tempfile.TemporaryDirectory() as tmp:
            tp = Path(tmp)
            (tp / "tpl_stack.h").write_text(h_text, encoding="utf-8")
            (tp / "tpl_stack.c").write_text(
                c_text.replace("const astra_template astra_templates[ASTRA_TEMPLATE_COUNT]", "static const astra_template test_templates[]")
                      .replace("const astra_template_setter astra_template_setters[]", "static const astra_template_setter test_setters[]")
                      .replace("const astra_template_element astra_template_elements[]", "static const astra_template_element test_elements[]")
                      .replace("const astra_template_prop astra_template_props[]", "static const astra_template_prop test_props[]")
                      .replace("const astra_template_group astra_template_groups[]", "static const astra_template_group test_groups[]")
                      .replace("const astra_template_state astra_template_states[]", "static const astra_template_state test_states[]")
                      .replace("const astra_template_transition astra_template_transitions[]", "static const astra_template_transition test_transitions[]")
                      .replace("const astra_template_anim astra_template_anims[]", "static const astra_template_anim test_anims[]")
                      .replace("const astra_template_keyframe astra_template_keyframes[]", "static const astra_template_keyframe test_keyframes[]"),
                encoding="utf-8",
            )
            (tp / "main.c").write_text(
                '#include <stdint.h>\n#include <stddef.h>\n#include "tree.h"\n#include "layout.h"\n'
                '#include "tpl_stack.c"\n'
                'static uint8_t mem[65536]; static size_t used = 0;\n'
                'static void *al(void *c, size_t n){(void)c; n=(n+7u)&~7u; if(used+n>sizeof(mem))return NULL; void *p=&mem[used]; used+=n; return p;}\n'
                'static void *rl(void *c, void *p, size_t o, size_t n){void *q=al(c,n); if(!q)return NULL; if(p){for(size_t i=0;i<(o<n?o:n);i++)((uint8_t*)q)[i]=((uint8_t*)p)[i];} return q;}\n'
                'static void fr(void *c, void *p, size_t n){(void)c;(void)p;(void)n;}\n'
                'int main(void){\n'
                '  astra_tree t; astra_palette pal={ASTRA_DARK,{0}}; astra_allocator a={al,rl,fr,NULL};\n'
                '  if(!astra_tree_init(&t,a)) return 1;\n'
                '  astra_node *r=astra_tree_instantiate_custom_template(&t,&pal,&test_templates[0],test_setters,test_elements,test_props,"H");\n'
                '  if(!r) return 2;\n'
                '  t.root=r; astra_layout_run(&t,r,100*ASTRA_ONE,40*ASTRA_ONE,ASTRA_ONE);\n'
                '  astra_node *b=astra_tree_find_by_name(r,"TplB");\n'
                '  if(!b || b->absolute_rect.left!=28*ASTRA_ONE || (b->absolute_rect.right-b->absolute_rect.left)!=30*ASTRA_ONE) return 3;\n'
                '  astra_tree_destroy(&t); return 0;\n'
                '}\n',
                encoding="utf-8",
            )
            exe = tp / "stack_tpl_test.exe"
            comp_res = subprocess.run(
                [cc, "-std=gnu23", "-I", str(ROOT / "ui"), str(tp / "main.c"),
                 str(ROOT / "ui/tree.c"), str(ROOT / "ui/layout.c"), str(ROOT / "ui/panels.c"),
                 str(ROOT / "ui/transform.c"), str(ROOT / "ui/theme.c"),
                 str(ROOT / "ui/theme_data.c"), str(ROOT / "ui/template_data.c"),
                 str(ROOT / "ui/icon.c"), str(ROOT / "ui/icon_data.c"),
                 str(ROOT / "ui/path.c"), str(ROOT / "ui/draw.c"),
                 str(ROOT / "ui/layer.c"), str(ROOT / "ui/clip.c"),
                 "-o", str(exe)],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(comp_res.returncode, 0, f"compile failed: {comp_res.stderr}")
            res = subprocess.run([str(exe)], stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=30)
            self.assertEqual(res.returncode, 0, f"compiled StackPanel template failed rc={res.returncode}")

    def test_rounded_clips_and_group_opacity_100_to_300(self):
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run
        raw = subprocess.run([str(BUILD / "test" / "control-shots.exe"), "--clip-shots"], stdin=subprocess.DEVNULL, capture_output=True, check=True, timeout=60).stdout
        scales = [(1.0, 64), (1.5, 96), (2.0, 128), (3.0, 192)]
        off = 0
        clipped_probes = {}
        for sc, dim in scales:
            nbytes = dim * dim * 4
            clipped_probes[sc] = raw[off:off + nbytes]
            off += nbytes
        scenes = {}
        for sc, dim in scales:
            nbytes = dim * dim * 4
            scenes[sc] = raw[off:off + nbytes]
            off += nbytes
        winui_scenes = {}
        for sc, dim in scales:
            nbytes = dim * dim * 4
            winui_scenes[sc] = raw[off:off + nbytes]
            off += nbytes
        self.assertEqual(off, len(raw))

        # 1. Rounded clip of oversized white fill matches committed WinUI probe-r8 at 100%, 150%, 200% (within probe limit 40).
        _, ref_frames = ref_run.read_reference_snapshot(
            ROOT / "tests/reference", filenames=["probe-r8-s1.bgra", "probe-r8-s15.bgra", "probe-r8-s2.bgra"]
        )
        for sc, fname, dim in ((1.0, "probe-r8-s1.bgra", 64), (1.5, "probe-r8-s15.bgra", 96), (2.0, "probe-r8-s2.bgra", 128)):
            mine = clipped_probes[sc]
            real = ref_frames[fname]
            self.assertEqual(len(mine), len(real))
            worst = 0
            for idx in range(0, len(mine), 4):
                for c in range(3):
                    d = abs(mine[idx + c] - real[idx + c])
                    if d > worst:
                        worst = d
            dump_visual_case(
                "test_rounded_clips_and_group_opacity_100_to_300",
                f"probe-r8-s{str(sc).replace('.', '_')}",
                mine,
                real,
                dim,
                dim,
                passed=(worst <= 40),
                detail=f"worst={worst} limit=40 scale={sc}",
                limit=40,
            )
            self.assertLessEqual(worst, 40, f"rounded clip at scale {sc} exceeded probe limit: worst={worst}")
        # At 300% (192x192): outside clip (0,0) and rounded corner (24,24) are black, center (96,96) is white, symmetric.
        p300 = clipped_probes[3.0]
        self.assertEqual(p300[0:3], bytes([0, 0, 0]))
        self.assertEqual(p300[(24 * 192 + 24) * 4:(24 * 192 + 24) * 4 + 3], bytes([0, 0, 0]))
        self.assertEqual(p300[(96 * 192 + 96) * 4:(96 * 192 + 96) * 4 + 3], bytes([255, 255, 255]))

        # 2. Clip + group-opacity scene at all 4 scales (100%, 150%, 200%, 300%):
        #    outside clip stays #202020; overlap pixel (32*sc, 32*sc) is pure blue at 0.5 over #183048 (zero red bleed-through!).
        for sc, dim in scales:
            buf = scenes[sc]
            self.assertEqual(buf[0:3], bytes([0x20, 0x20, 0x20]), f"outside clip changed at {sc}")
            cx, cy = int(round(32 * sc)), int(round(32 * sc))
            b, g, r = buf[(cy * dim + cx) * 4:(cy * dim + cx) * 4 + 3]
            # Expected: 0x00183048 blended with blue (0,0,255) at alpha=128 -> R=(0x18*127+127)//255=12, G=(0x30*127+127)//255=24, B=128+(0x48*127+127)//255=164.
            self.assertEqual((r, g, b), (12, 24, 164), f"group opacity overlap wrong at scale {sc}: RGB=({r},{g},{b})")

    def test_manifest_validation_catches_faults(self):
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run
        folder = ROOT / "tests/reference"
        manifest, frames = ref_run.read_reference_snapshot(folder, filenames=["probe-r4-s1.bgra"])
        validate_manifest(manifest)

        # Removing one probe must fail.
        dropped = {**manifest, "cases": [c for c in manifest["cases"] if c.get("name") != "probe-r8-s15"]}
        with self.assertRaises(ValueError):
            validate_manifest(dropped)

        # Relabelling a 100% capture (64x64) as 150% (scale=1.5) must fail.
        relabelled_cases = [dict(c) for c in manifest["cases"]]
        for c in relabelled_cases:
            if c.get("name") == "probe-r4-s15":
                c["width"] = 64
                c["height"] = 64
        with self.assertRaises(ValueError):
            validate_manifest({**manifest, "cases": relabelled_cases})

        # Duplicating a case or pointing two cases to the same reference file must fail.
        duped = {**manifest, "cases": [*manifest["cases"], manifest["cases"][-1]]}
        with self.assertRaises(ValueError):
            validate_manifest(duped)
        shared_file = [dict(c) for c in manifest["cases"]]
        for c in shared_file:
            if c.get("control") == "button" and c.get("state") == "Disabled" and c.get("theme") == "Light":
                c["file"] = "button-Pressed-Light.bgra"
        with self.assertRaises(ValueError):
            validate_manifest({**manifest, "cases": shared_file})

        # Missing or malformed accent shade must fail.
        missing_accent = {**manifest, "accents": {k: v for k, v in manifest["accents"].items() if k != "AccentDark1"}}
        with self.assertRaises(ValueError):
            validate_manifest(missing_accent)
        bad_accent = {**manifest, "accents": {**manifest["accents"], "Accent": "ZZZZZZZZ"}}
        with self.assertRaises(ValueError):
            validate_manifest(bad_accent)

        # Upscaling a 100% probe to 96x96 and labelling it as 150% must fail crispness check.
        r4_s1 = frames["probe-r4-s1.bgra"]
        r4_s15_case = next(c for c in manifest["cases"] if c.get("name") == "probe-r4-s15")
        upscaled = bilinear_upscale(r4_s1, 64, 64, 96, 96)
        with self.assertRaises(ValueError):
            check_probe_crispness(r4_s15_case, upscaled)

    def test_control_shots_honours_accent_palette_and_rejects_malformed(self):
        custom = ["FF11AA22", "FF22BB33", "FF33CC44", "FF44DD55", "FF556677", "FF667788", "FF778899"]
        ours = subprocess.run([str(BUILD / "test" / "control-shots.exe"), *custom], capture_output=True, timeout=60, check=True).stdout
        # Case 4 is accent Normal Dark (uses AccentLight2 = 0xFF33CC44); center pixel (80, 32).
        dark_offset = 4 * 160 * 64 * 4 + (32 * 160 + 80) * 4
        self.assertEqual((ours[dark_offset + 2], ours[dark_offset + 1], ours[dark_offset]), (0x33, 0xCC, 0x44))
        # Case 12 is accent Normal Light (uses AccentDark1 = 0xFF556677); center pixel (80, 32).
        light_offset = 12 * 160 * 64 * 4 + (32 * 160 + 80) * 4
        self.assertEqual((ours[light_offset + 2], ours[light_offset + 1], ours[light_offset]), (0x55, 0x66, 0x77))
        # Malformed accent argument must be refused with non-zero exit code.
        bad = subprocess.run([str(BUILD / "test" / "control-shots.exe"), "NOTHEX"], capture_output=True, timeout=60)
        self.assertNotEqual(bad.returncode, 0)

    def test_buttons_match_real_winui(self):
        """Straight edges and fills may differ by rounding only; corners and probes have verified limits."""
        sys.path.insert(0, str(ROOT / "reference"))
        import run as ref_run
        folder = ROOT / "tests/reference"
        manifest, frames = ref_run.read_reference_snapshot(folder)
        accent_args = validate_manifest(manifest)
        cases = select_legacy_cases(manifest)
        ours = subprocess.run([str(BUILD / "test" / "control-shots.exe"), *accent_args], capture_output=True, timeout=60, check=True).stdout
        expected_bytes = sum(c["width"] * c["height"] * 4 for c in cases)
        self.assertEqual(len(ours), expected_bytes)
        offset = 0
        for case in cases:
            w, h = case["width"], case["height"]
            size = w * h * 4
            mine = ours[offset:offset + size]
            offset += size
            real = frames[case["file"]]
            self.assertEqual(len(real), size, case["file"])
            if case["control"] == "probe":
                check_probe_crispness(case, real)
                worst = 0
                for p in range(w * h):
                    off = max(abs(mine[p * 4 + k] - real[p * 4 + k]) for k in range(3))
                    if off > worst:
                        worst = off
                dump_visual_case(
                    "test_buttons_match_real_winui",
                    case.get("id") or case["name"],
                    mine,
                    real,
                    w,
                    h,
                    passed=(worst <= PROBE_LIMIT),
                    detail=f"worst={worst} limit={PROBE_LIMIT}",
                    limit=PROBE_LIMIT,
                )
                self.assertLessEqual(worst, PROBE_LIMIT, case["name"])
            else:
                edge = corner = 0
                for p in range(w * h):
                    x, y = p % w, p // w
                    off = max(abs(mine[p * 4 + k] - real[p * 4 + k]) for k in range(3))
                    if (x < 25 or x >= 135) and (y < 21 or y >= 43):
                        corner = max(corner, off)
                    else:
                        edge = max(edge, off)
                name = f"{case['control']} {case['state']} {case['theme']}"
                if case["control"] == "accent":
                    limit = ACCENT_CORNER_LIMIT
                else:
                    limit = STANDARD_DARK_CORNER_LIMIT if case["theme"] == "Dark" else STANDARD_LIGHT_CORNER_LIMIT
                dump_visual_case(
                    "test_buttons_match_real_winui",
                    case.get("id") or name,
                    mine,
                    real,
                    w,
                    h,
                    passed=(edge <= EDGE_LIMIT and corner <= limit),
                    detail=f"edge={edge}/{EDGE_LIMIT} corner={corner}/{limit}",
                    limit=EDGE_LIMIT,
                    pixel_limit_fn=lambda x, y, cl=limit: cl if ((x < 25 or x >= 135) and (y < 21 or y >= 43)) else EDGE_LIMIT,
                )
                self.assertLessEqual(edge, EDGE_LIMIT, name)
                self.assertLessEqual(corner, limit, name)

    def test_visual_dump_opt_in_writes_three_pngs_and_index_and_nothing_when_off(self):
        """Opt-in ASTRA_VISUAL_DUMP=1 writes decoded opaque ours.png, reference.png, diff.png and index.html; off writes nothing."""
        import struct
        import zlib
        from unittest import mock

        def decode_png_rgba(data: bytes):
            self.assertEqual(data[:8], b"\x89PNG\r\n\x1a\n")
            pos = 8
            w = h = 0
            idat = bytearray()
            while pos < len(data):
                length = struct.unpack(">I", data[pos:pos + 4])[0]
                tag = data[pos + 4:pos + 8]
                payload = data[pos + 8:pos + 8 + length]
                pos += 12 + length
                if tag == b"IHDR":
                    w, h = struct.unpack(">II", payload[:8])
                elif tag == b"IDAT":
                    idat.extend(payload)
                elif tag == b"IEND":
                    break
            raw = zlib.decompress(bytes(idat))
            px = bytearray()
            stride = w * 4
            for y in range(h):
                self.assertEqual(raw[y * (stride + 1)], 0)
                px.extend(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
            return w, h, bytes(px)

        with tempfile.TemporaryDirectory(prefix="visual_dump_test_") as td:
            bdir = Path(td)
            w, h = 8, 4
            # Use 0x00RRGGBB (alpha=0) for SDK-style RGB-only frames to verify opaque alpha encoding.
            ref_rgb = bytes([32, 64, 96, 0] * (w * h))
            mine_rgb = bytearray(ref_rgb)
            # Plant a 10-level diff inside corner (x=0,y=0) where region limit is 14 (must be amber, NOT magenta).
            mine_rgb[0:4] = bytes([42, 64, 96, 0])
            env_off = {"ASTRA_BUILD": str(bdir)}
            dump_visual_case(
                "demo_rgb", "off_case", bytes(mine_rgb), ref_rgb, w, h,
                passed=True, limit=2, build_dir=bdir, env=env_off,
            )
            self.assertFalse((bdir / "visual").exists())

            env_run1 = {"ASTRA_BUILD": str(bdir), "ASTRA_VISUAL_DUMP": "1", "ASTRA_VISUAL_DUMP_RUN_ID": "run-1"}
            dump_visual_case(
                "demo_rgb", "opaque_corner", bytes(mine_rgb), ref_rgb, w, h,
                passed=True, detail="corner=10/14", limit=2,
                pixel_limit_fn=lambda x, y: 14 if (x == 0 and y == 0) else 2,
                build_dir=bdir, env=env_run1,
            )
            ow, oh, opx = decode_png_rgba((bdir / "visual" / "demo_rgb" / "opaque_corner" / "ours.png").read_bytes())
            self.assertEqual((ow, oh), (w, h))
            # (4, 0) must decode opaque RGBA=(96, 64, 32, 255) despite 0x00 high byte in BGRA input.
            self.assertEqual(tuple(opx[4 * 4:4 * 4 + 4]), (96, 64, 32, 255))
            _, _, dpx = decode_png_rgba((bdir / "visual" / "demo_rgb" / "opaque_corner" / "diff.png").read_bytes())
            # (0, 0) diff=10 <= corner limit 14 -> warm amber (not magenta 255,0,128).
            self.assertNotEqual(tuple(dpx[0:4]), (255, 0, 128, 255))
            self.assertGreater(dpx[0], 100)
            self.assertGreater(dpx[1], 100)

            # New run_id clears stale entries from run-1, and exercises masked 4-channel comparison.
            env_run2 = {"ASTRA_BUILD": str(bdir), "ASTRA_VISUAL_DUMP": "1", "ASTRA_VISUAL_DUMP_RUN_ID": "run-2"}
            ref = bytes([32, 64, 96, 255] * (w * h))
            mine = bytearray(ref)
            mine[(1 * w + 1) * 4: (1 * w + 1) * 4 + 4] = bytes([255, 255, 255, 255])  # inside mask (0..2, 0..2)
            mine[(2 * w + 6) * 4: (2 * w + 6) * 4 + 4] = bytes([200, 10, 10, 255])   # outside mask -> FAIL
            rect = [("Label", 0.0, 0.0, 2.0, 2.0)]
            with self.assertRaises(ValueError):
                compare_frames_with_layout_mask(
                    bytes(mine), ref, w, h, 1.0, rect, rect, limit=0,
                    test_name="demo_test", case_name="case_fail", build_dir=bdir, env=env_run2,
                )
            mine_pass = bytearray(ref)
            mine_pass[(1 * w + 1) * 4: (1 * w + 1) * 4 + 4] = bytes([255, 255, 255, 255])
            compare_frames_with_layout_mask(
                bytes(mine_pass), ref, w, h, 1.0, rect, rect, limit=0,
                test_name="demo_test", case_name="case_pass", build_dir=bdir, env=env_run2,
            )

            _, _, fdiff = decode_png_rgba((bdir / "visual" / "demo_test" / "case_fail" / "diff.png").read_bytes())
            # Masked pixel (1,1) has blue > red; failing pixel (6,2) is bright magenta (255,0,128,255); identical (4,0) is gray.
            m_px = tuple(fdiff[(1 * w + 1) * 4:(1 * w + 1) * 4 + 4])
            self.assertGreater(m_px[2], m_px[0])
            self.assertEqual(tuple(fdiff[(2 * w + 6) * 4:(2 * w + 6) * 4 + 4]), (255, 0, 128, 255))
            id_px = tuple(fdiff[4 * 4:4 * 4 + 4])
            self.assertEqual(id_px[0], id_px[1])
            self.assertEqual(id_px[1], id_px[2])

            idx_path = visual_dump_index_path(build_dir=bdir, env=env_run2)
            self.assertEqual(idx_path, bdir / "visual" / "index.html")
            html_text = idx_path.read_text(encoding="utf-8")
            self.assertNotIn("opaque_corner", html_text, "stale run-1 entry must be cleared on run-2")
            self.assertIn("<tr class='fail'><td><span class='badge fail'>FAIL</span></td><td><code>demo_test</code><br><strong>case_fail</strong>", html_text)
            self.assertIn("<tr class='pass'><td><span class='badge pass'>PASS</span></td><td><code>demo_test</code><br><strong>case_pass</strong>", html_text)
            self.assertIn("demo_test/case_fail/ours.png", html_text)
            self.assertIn("demo_test/case_fail/reference.png", html_text)
            self.assertIn("demo_test/case_fail/diff.png", html_text)

            # Verify tools/build.py --visual-dump propagates ASTRA_VISUAL_DUMP=1 and RUN_ID into test_env.
            sys.path.insert(0, str(ROOT / "tools"))
            import build as build_mod
            seen_envs = []
            def fake_subproc(cmd, **kwargs):
                if "unittest" in cmd:
                    seen_envs.append(dict(kwargs.get("env") or {}))
                return mock.Mock(returncode=0)
            with mock.patch.object(build_mod.subprocess, "run", side_effect=fake_subproc):
                build_mod.build(ROOT, bdir, test=True, visual_dump=True)
            self.assertEqual(len(seen_envs), 1)
            self.assertEqual(seen_envs[0].get("ASTRA_VISUAL_DUMP"), "1")
            self.assertTrue(bool(seen_envs[0].get("ASTRA_VISUAL_DUMP_RUN_ID")))

    @staticmethod
    def _exact_bezier(x1: float, y1: float, x2: float, y2: float, t: float) -> float:
        if t <= 0.0:
            return 0.0
        if t >= 1.0:
            return 1.0
        lo, hi = 0.0, 1.0
        for _ in range(80):
            u = 0.5 * (lo + hi)
            om = 1.0 - u
            bx = 3.0 * om * om * u * x1 + 3.0 * om * u * u * x2 + u * u * u
            if bx < t:
                lo = u
            else:
                hi = u
        u = 0.5 * (lo + hi)
        om = 1.0 - u
        return 3.0 * om * om * u * y1 + 3.0 * om * u * u * y2 + u * u * u

    def test_spline_and_track_match_exact_double_precision_bezier(self):
        out = subprocess.run(
            [str(BUILD / "anim-dump.exe")],
            check=True, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60,
        ).stdout
        asc_count = desc_count = pvl_count = 0
        for line in out.strip().splitlines():
            parts = line.split()
            if parts[0] == "ASC":
                t_ms, got_s, got_v = int(parts[1]), int(parts[2]), int(parts[3])
                exact_p = self._exact_bezier(0.0, 0.0, 0.0, 1.0, t_ms / 83.0)
                want_s = round(exact_p * 65536.0)
                want_v = round((12.0 + 5.0 * exact_p) * 65536.0)
                self.assertLessEqual(abs(got_s - want_s), 1, f"S83 spline at {t_ms} ms: got={got_s} want={want_s}")
                self.assertLessEqual(abs(got_v - want_v), 1, f"ToggleSwitch 12->17 at {t_ms} ms: got={got_v} want={want_v}")
                asc_count += 1
            elif parts[0] == "DESC":
                t_ms, got_v = int(parts[1]), int(parts[2])
                exact_p = self._exact_bezier(0.0, 0.0, 0.0, 1.0, t_ms / 83.0)
                want_v = round((17.0 - 5.0 * exact_p) * 65536.0)
                self.assertLessEqual(abs(got_v - want_v), 1, f"ToggleSwitch 17->12 at {t_ms} ms: got={got_v} want={want_v}")
                desc_count += 1
            elif parts[0] == "PVL":
                t_ms, got_s = int(parts[1]), int(parts[2])
                exact_p = self._exact_bezier(6554 / 65536.0, 58982 / 65536.0, 13107 / 65536.0, 1.0, t_ms / 367.0)
                want_s = round(exact_p * 65536.0)
                self.assertLessEqual(abs(got_s - want_s), 1, f"PVL spline at {t_ms} ms: got={got_s} want={want_s}")
                pvl_count += 1
        self.assertEqual(asc_count, 14)
        self.assertEqual(desc_count, 14)
        self.assertEqual(pvl_count, 12)

    def test_dirty_rectangles_and_frame_timing(self):
        res = subprocess.run(
            [str(BUILD / "test" / "test-dirty.exe")],
            stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60,
        )
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("ALL PASSED", res.stdout)

    def test_transforms_pictures_and_input_match_exact_oracle(self):
        import math
        res = subprocess.run(
            [str(BUILD / "test" / "test-transform.exe")],
            stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60,
        )
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("ALL PASSED", res.stdout)

        rot30_seen = False
        sin_count = 0
        tr_count = 0
        hit_count = 0
        pic_modes = {}
        for line in res.stdout.splitlines():
            parts = line.split()
            if not parts:
                continue
            if parts[0] == "ROT30":
                gx, gy = int(parts[1]) / 65536.0, int(parts[2]) / 65536.0
                wx = 1920.0 * math.cos(math.radians(30.0))
                wy = 1920.0 * math.sin(math.radians(30.0))
                self.assertLessEqual(abs(gx - wx), 1.0 / 256.0, f"ROT30 x: got={gx} want={wx}")
                self.assertLessEqual(abs(gy - wy), 1.0 / 256.0, f"ROT30 y: got={gy} want={wy}")
                rot30_seen = True
            elif parts[0] == "SIN":
                deg_fx, got_q30 = int(parts[1]), int(parts[2])
                exact_q30 = math.sin(math.radians(deg_fx / 65536.0)) * (1 << 30)
                self.assertLess(abs(got_q30 - exact_q30), 2.0, f"SIN({deg_fx}/65536): got={got_q30} want={exact_q30}")
                sin_count += 1
            elif parts[0] == "HIT":
                rot, sc, tx, ty, px, py, got_hit, got_lx, got_ly = [int(v) for v in parts[1:]]
                rot_d = rot / 65536.0
                sc_d = sc / 65536.0
                tx_d, ty_d = tx / 65536.0, ty / 65536.0
                # Independent double-precision inverse of ht_box (40x30 at (20,15), origin 0.5,0.5, scale 1.5):
                # device -> logical (/1.5) -> subtract (20,15) -> subtract (20,15) origin -> inverse(scale->rot->trans) -> +origin
                dx = (px / 65536.0) / 1.5 - 20.0 - 20.0 - tx_d
                dy = (py / 65536.0) / 1.5 - 15.0 - 15.0 - ty_d
                rad = math.radians(-rot_d)
                c, s = math.cos(rad), math.sin(rad)
                lx = (dx * c - dy * s) / sc_d + 20.0
                ly = (dx * s + dy * c) / sc_d + 15.0
                # Skip points within 1e-4 of exact boundary to avoid float vs Q30 tie ambiguity.
                near_edge = min(abs(lx), abs(lx - 40.0), abs(ly), abs(ly - 30.0)) < 1e-3
                if not near_edge:
                    want_hit = 1 if (0.0 <= lx < 40.0 and 0.0 <= ly < 30.0) else 0
                    self.assertEqual(got_hit, want_hit, f"HIT#{hit_count}: got={got_hit} want={want_hit} local=({lx},{ly})")
                    if want_hit:
                        self.assertLessEqual(abs(got_lx / 65536.0 - lx), 1.0 / 256.0)
                        self.assertLessEqual(abs(got_ly / 65536.0 - ly), 1.0 / 256.0)
                hit_count += 1
            elif parts[0] == "TR":
                vals = [int(v) / 65536.0 for v in parts[1:]]
                cx, cy, sx, sy, skx, sky, rot, tx, ty, px, py, gx, gy = vals
                # WinUI CompositeTransform order: Translate(-c) -> Scale -> Skew -> Rotate -> Translate(+c) -> Translate(t)
                x = (px - cx) * sx
                y = (py - cy) * sy
                x_sk = x + y * math.tan(math.radians(skx))
                y_sk = x * math.tan(math.radians(sky)) + y
                rad = math.radians(rot)
                c, s = math.cos(rad), math.sin(rad)
                wx = (x_sk * c - y_sk * s) + cx + tx
                wy = (x_sk * s + y_sk * c) + cy + ty
                self.assertLessEqual(abs(gx - wx), 1.0 / 256.0, f"TR#{tr_count} x: got={gx} want={wx}")
                self.assertLessEqual(abs(gy - wy), 1.0 / 256.0, f"TR#{tr_count} y: got={gy} want={wy}")
                tr_count += 1
            elif parts[0] == "PIC":
                mode = int(parts[1])
                pic_modes[mode] = [int(h, 16) for h in parts[2:]]

        self.assertTrue(rot30_seen, "ROT30 oracle line missing")
        self.assertEqual(sin_count, 6, "expected 6 SIN precision oracle lines")
        self.assertEqual(tr_count, 1000, "expected 1000 TR oracle lines")
        self.assertEqual(hit_count, 1000, "expected 1000 HIT oracle lines")
        self.assertEqual(sorted(pic_modes.keys()), [0, 1, 2, 3], "expected all 4 picture stretch modes")

        # Independent double-precision bilinear premultiplied oracle for the 6x4 translucent image at 150% DPI.
        sw, sh = 6, 4
        cw, ch = 18, 14
        dl, dt, dr, db = 2.0, 2.0, 16.0, 12.0
        dw, dh = dr - dl, db - dt
        scale = 1.5
        sentinel = 0x00192837
        sr, sg, sb = (sentinel >> 16) & 255, (sentinel >> 8) & 255, sentinel & 255

        src = []
        for y in range(sh):
            row = []
            for x in range(sw):
                b = 20 + x * 35 + y * 15
                g = 40 + x * 18 + y * 35
                r = 180 - x * 20 + y * 20
                a = 110 + x * 18 + y * 12
                row.append((a, r * a / 255.0, g * a / 255.0, b * a / 255.0))
            src.append(row)

        for mode in range(4):
            if mode == 0:
                mw, mh = sw * scale, sh * scale
            elif mode == 1:
                mw, mh = dw, dh
            elif mode == 2:
                k = min(dw / sw, dh / sh)
                mw, mh = sw * k, sh * k
            else:
                k = max(dw / sw, dh / sh)
                mw, mh = sw * k, sh * k
            ml = dl + (dw - mw) / 2.0
            mt = dt + (dh - mh) / 2.0
            cl, ct = max(dl, ml), max(dt, mt)
            cr, cb = min(dr, ml + mw), min(db, mt + mh)
            got = pic_modes[mode]
            self.assertEqual(len(got), cw * ch)
            for y in range(ch):
                for x in range(cw):
                    px_c, py_c = x + 0.5, y + 0.5
                    gval = got[y * cw + x]
                    if not (cl <= px_c < cr and ct <= py_c < cb):
                        self.assertEqual(gval, sentinel, f"mode {mode} outside sentinel modified at ({x},{y})")
                        continue
                    u = (px_c - ml) * sw / mw - 0.5
                    v = (py_c - mt) * sh / mh - 0.5
                    u = max(0.0, min(sw - 1.0, u))
                    v = max(0.0, min(sh - 1.0, v))
                    x0, y0 = int(math.floor(u)), int(math.floor(v))
                    x1, y1 = min(sw - 1, x0 + 1), min(sh - 1, y0 + 1)
                    fx, fy = u - x0, v - y0
                    sa = sr_p = sg_p = sb_p = 0.0
                    for iy, wy in ((y0, 1.0 - fy), (y1, fy)):
                        for ix, wx in ((x0, 1.0 - fx), (x1, fx)):
                            w = wx * wy
                            pa, pr, pg, pb = src[iy][ix]
                            sa += pa * w
                            sr_p += pr * w
                            sg_p += pg * w
                            sb_p += pb * w
                    inv_a = (255.0 - sa) / 255.0
                    wr = min(255.0, sr_p + sr * inv_a)
                    wg = min(255.0, sg_p + sg * inv_a)
                    wb = min(255.0, sb_p + sb * inv_a)
                    gr, gg, gb = (gval >> 16) & 255, (gval >> 8) & 255, gval & 255
                    self.assertLessEqual(abs(gr - wr), 2.0, f"mode {mode} R at ({x},{y}): got={gr} want={wr}")
                    self.assertLessEqual(abs(gg - wg), 2.0, f"mode {mode} G at ({x},{y}): got={gg} want={wg}")
                    self.assertLessEqual(abs(gb - wb), 2.0, f"mode {mode} B at ({x},{y}): got={gb} want={wb}")

    def test_paths_arcs_and_gradients_match_oracles(self):
        import math
        exe = BUILD / "test" / "test-path.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test_path: ALL PASSED", res.stdout)

        # Independent Python 16-subscanline analytic horizontal interval oracle + converged curve flattening
        # for ALL 1,000 random cubic and quadratic paths (500 EvenOdd, 500 NonZero), tolerance <= 4/255.
        def flatten_poly(kind, pts, steps=64):
            poly = [(pts[0][0], pts[0][1])]
            if kind == 3:
                triples = [(pts[0], pts[1], pts[2], pts[3]), (pts[3], pts[4], pts[5], pts[6]), (pts[6], pts[7], pts[8], pts[0])]
                for p0, p1, p2, p3 in triples:
                    for i in range(1, steps + 1):
                        t = i / steps
                        mt = 1.0 - t
                        x = mt**3 * p0[0] + 3 * mt**2 * t * p1[0] + 3 * mt * t**2 * p2[0] + t**3 * p3[0]
                        y = mt**3 * p0[1] + 3 * mt**2 * t * p1[1] + 3 * mt * t**2 * p2[1] + t**3 * p3[1]
                        poly.append((x, y))
            else:
                pairs = [(pts[0], pts[1], pts[2]), (pts[2], pts[3], pts[4]), (pts[4], pts[5], pts[0])]
                for p0, p1, p2 in pairs:
                    for i in range(1, steps + 1):
                        t = i / steps
                        mt = 1.0 - t
                        x = mt**2 * p0[0] + 2 * mt * t * p1[0] + t**2 * p2[0]
                        y = mt**2 * p0[1] + 2 * mt * t * p1[1] + t**2 * p2[1]
                        poly.append((x, y))
            return poly

        def eval_rows(poly, rule, rows):
            edges = []
            n = len(poly)
            for i in range(n):
                x0, y0 = poly[i]
                x1, y1 = poly[(i + 1) % n]
                if y0 == y1:
                    continue
                if y0 < y1:
                    edges.append((x0, y0, x1, y1, 1))
                else:
                    edges.append((x1, y1, x0, y0, -1))
            out = {}
            for y in rows:
                cov = [0.0] * 16
                for s in range(16):
                    sy = y + (2 * s + 1) / 32.0
                    xs = []
                    for x0, y0, x1, y1, d in edges:
                        if y0 <= sy < y1:
                            xs.append((x0 + (x1 - x0) * (sy - y0) / (y1 - y0), d))
                    if len(xs) < 2:
                        continue
                    xs.sort(key=lambda t: t[0])
                    w = 0
                    inside = False
                    sx = 0.0
                    for ix, d in xs:
                        w += d
                        now_in = (w != 0) if rule == 1 else ((w & 1) != 0)
                        if not inside and now_in:
                            sx = ix
                            inside = True
                        elif inside and not now_in:
                            sl = max(0.0, sx)
                            sr = min(16.0, ix)
                            inside = False
                            if sr > sl:
                                px0 = int(math.floor(sl))
                                px1 = min(15, int(math.floor(sr - 1e-12)))
                                for px in range(px0, px1 + 1):
                                    ol = max(sl, float(px))
                                    or_ = min(sr, float(px + 1))
                                    if or_ > ol:
                                        cov[px] += (or_ - ol)
                out[y] = [int(round(255.0 * min(1.0, c / 16.0))) for c in cov]
            return out

        def sample_stops_oracle(stops, spread, t):
            if spread == 0:
                t = max(0.0, min(1.0, t))
            elif spread == 2:
                t = t - math.floor(t)
            else:
                t = t % 2.0
                if t > 1.0:
                    t = 2.0 - t
            for i in range(len(stops) - 1):
                o0, c0 = stops[i]
                o1, c1 = stops[i + 1]
                if t <= o1 or i == len(stops) - 2:
                    w = 0.0 if o1 == o0 else max(0.0, min(1.0, (t - o0) / (o1 - o0)))
                    a0, r0, g0, b0 = (c0 >> 24) & 255, (c0 >> 16) & 255, (c0 >> 8) & 255, c0 & 255
                    a1, r1, g1, b1 = (c1 >> 24) & 255, (c1 >> 16) & 255, (c1 >> 8) & 255, c1 & 255
                    a = a0 * (1.0 - w) + a1 * w
                    if a < 0.5:
                        return (0, 0, 0, 0)
                    r = r0 * (1.0 - w) + r1 * w
                    g = g0 * (1.0 - w) + g1 * w
                    b = b0 * (1.0 - w) + b1 * w
                    return (int(round(a)), int(round(r)), int(round(g)), int(round(b)))
            return (0, 0, 0, 0)

        rpath_count = 0
        glin_count = 0
        grad_count = 0
        probe = [34, 53, 88, 119, 136, 170, 201, 220]
        probe_rows = sorted({p // 16 for p in probe})
        stops3 = [(0.0, 0xFFFF1020), (0.5, 0x8020E040), (1.0, 0xFF1040F0)]

        for line in res.stdout.splitlines():
            if line.startswith("RPATH "):
                left, right = line.split(" : ")
                toks = left.split()
                rule = int(toks[1])
                kind = int(toks[2])
                npts = int(toks[3])
                pts = [(int(toks[4 + 2 * k]) / 65536.0, int(toks[5 + 2 * k]) / 65536.0) for k in range(npts)]
                got = [int(v) for v in right.split()]
                self.assertEqual(len(got), 256, f"RPATH #{rpath_count} must emit all 256 pixels")
                poly = flatten_poly(kind, pts, steps=64)
                want_rows = eval_rows(poly, rule, range(16))
                if rpath_count < 20:
                    # Verify reference oracle convergence (64 vs 128 steps agree within 1/255).
                    poly128 = flatten_poly(kind, pts, steps=128)
                    want128 = eval_rows(poly128, rule, range(16))
                    for y in range(16):
                        for x in range(16):
                            self.assertLessEqual(abs(want_rows[y][x] - want128[y][x]), 1,
                                                 f"oracle not converged at RPATH #{rpath_count} ({x},{y})")
                for y in range(16):
                    for x in range(16):
                        g = got[y * 16 + x]
                        w = want_rows[y][x]
                        self.assertLessEqual(abs(g - w), 4, f"RPATH #{rpath_count} ({x},{y}): got={g} want={w}")
                rpath_count += 1
            elif line.startswith("GLIN "):
                _, sx, sy, scol = line.split()
                x, y, col = float(sx), float(sy), int(scol) & 0xFFFFFFFF
                # box [10,90] x [20,60], start=(10,20), end=(90,60), Reflect
                vx, vy = 80.0, 40.0
                t = ((x - 10.0) * vx + (y - 20.0) * vy) / (vx * vx + vy * vy)
                wa, wr, wg, wb = sample_stops_oracle(stops3, 1, t)
                ga, gr, gg, gb = (col >> 24) & 255, (col >> 16) & 255, (col >> 8) & 255, col & 255
                for ch, g, w in (("A", ga, wa), ("R", gr, wr), ("G", gg, wg), ("B", gb, wb)):
                    self.assertLessEqual(abs(g - w), 2, f"GLIN ({x},{y}) {ch}: got={g} want={w}")
                glin_count += 1
            elif line.startswith("GRAD "):
                _, sx, sy, scol = line.split()
                x, y, col = float(sx), float(sy), int(scol) & 0xFFFFFFFF
                # box [10,90] x [20,60], center=(0.35,0.40), origin=(0.50,0.50), rx=0.55, ry=0.60, Repeat
                cx, cy = 10.0 + 0.35 * 80.0, 20.0 + 0.40 * 40.0
                ox, oy = 10.0 + 0.50 * 80.0, 20.0 + 0.50 * 40.0
                rx, ry = 0.55 * 80.0, 0.60 * 40.0
                px, py = (x - cx) / rx, (y - cy) / ry
                fx, fy = (ox - cx) / rx, (oy - cy) / ry
                dx, dy = px - fx, py - fy
                f2 = fx * fx + fy * fy
                fd = fx * dx + fy * dy
                d2 = dx * dx + dy * dy
                t = (math.sqrt(fd * fd + d2 * (1.0 - f2)) + fd) / (1.0 - f2)
                wa, wr, wg, wb = sample_stops_oracle(stops3, 2, t)
                ga, gr, gg, gb = (col >> 24) & 255, (col >> 16) & 255, (col >> 8) & 255, col & 255
                for ch, g, w in (("A", ga, wa), ("R", gr, wr), ("G", gg, wg), ("B", gb, wb)):
                    self.assertLessEqual(abs(g - w), 2, f"GRAD ({x},{y}) {ch}: got={g} want={w}")
                grad_count += 1

        self.assertEqual(rpath_count, 1000)
        self.assertEqual(glin_count, 20)
        self.assertEqual(grad_count, 20)

    def test_path_markup_compiler_corpus_and_refusals(self):
        import xml.etree.ElementTree as ET
        sys.path.insert(0, str(ROOT / "tools" / "winui"))
        import templates as tpl_mod

        # 1. Exact decoded-command fixtures: implicit L after M, relative after Z, S/T reflection & reset,
        # adjacent 1-char arc flags, unsigned radii, scientific notation, glued signs.
        p_ml = tpl_mod.parse_path_markup("F1 M 10,20 30,40 l 5-5 z l 1,2", "fx.xaml", 10)
        self.assertEqual(p_ml["fill_rule"], 1)
        self.assertEqual([s["cmd"] for s in p_ml["segs"]], [0, 1, 1, 5, 1])
        # After z, current point returned to subpath start (10, 20), so l 1,2 lands at (11, 22).
        self.assertEqual((p_ml["segs"][4]["x1"], p_ml["segs"][4]["y1"]), (11 * 65536, 22 * 65536))

        p_st = tpl_mod.parse_path_markup("M0,0 C1,2 3,4 5,6 S7,8 9,10 L12,12 S14,14 16,16 Q18,20 22,20 T26,20", "fx.xaml", 11)
        # First S reflects (3,4) across (5,6) -> (7,8); second S after L resets c1 to cur (12,12).
        self.assertEqual((p_st["segs"][2]["x1"], p_st["segs"][2]["y1"]), (7 * 65536, 8 * 65536))
        self.assertEqual((p_st["segs"][4]["x1"], p_st["segs"][4]["y1"]), (12 * 65536, 12 * 65536))
        # T reflects Q's control (18,20) across (22,20) -> (26,20).
        self.assertEqual((p_st["segs"][6]["x1"], p_st["segs"][6]["y1"]), (26 * 65536, 20 * 65536))

        p_arc = tpl_mod.parse_path_markup("M0,0 a10,5.5e0 30 1110,10", "fx.xaml", 12)
        self.assertEqual(p_arc["segs"][1]["cmd"], 4)
        self.assertEqual((p_arc["segs"][1]["x1"], p_arc["segs"][1]["y1"]), (10 * 65536, int(5.5 * 65536)))
        self.assertEqual((p_arc["segs"][1]["large_arc"], p_arc["segs"][1]["sweep"]), (True, True))
        self.assertEqual((p_arc["segs"][1]["x2"], p_arc["segs"][1]["y2"]), (10 * 65536, 10 * 65536))

        # Literal hex colors on Fill and Stroke must compile to ASTRA_TVAL_COLOR (not ASTRA_TVAL_ENUM_STR).
        hex_comp = tpl_mod.Compiler()
        for prop_n in ("Fill", "Stroke"):
            cv = hex_comp.parse_value("#FF112233", prop_n, "s.xaml", 7)
            self.assertEqual(cv["kind"], "ASTRA_TVAL_COLOR")
            self.assertEqual(cv["a"], 0xFF112233)

        # 2. Malformed path markup refusals with exact file:line (including signed arc radii and 1e999 overflow).
        bad_cases = [
            ("", "empty"),
            ("M0,0 F1 L1,1", "misplaced fill rule"),
            ("M0,0 L1", "incomplete tuple"),
            ("M0,0 A10,10 0 2 1 20,20", "invalid arc flag"),
            ("M0,0 A-5 5 0 0 1 10,0", "negative arc radius refused by WinUI"),
            ("M0,0 A+5 5 0 0 1 10,0", "plus-signed arc radius refused by WinUI"),
            ("M1e999,0", "overflowing scientific notation"),
            ("M0,0 X1,1", "unknown command"),
            ("L10,10", "before initial MoveTo"),
            ("M30000,0 l5000,0", "overflow after relative addition"),
        ]
        for bad, desc in bad_cases:
            with self.assertRaises(tpl_mod.TemplateError, msg=desc) as ctx:
                tpl_mod.parse_path_markup(bad, "bad_path.xaml", 42)
            self.assertIn("bad_path.xaml:42:", str(ctx.exception), desc)

        # 3. Independent scan of pin-filtered WinUI XAML corpus (pin.json base + controls minus skip):
        # verify all 9 path geometry occurrences (7 <Path Data="..."> + 2 <Setter Target="Path.Data" Value="...">)
        # compile, and verify Microsoft checkmark and caption glyph coordinates are NOT emitted into ui/template_data.c.
        pin = json.loads((ROOT / "tools" / "winui" / "pin.json").read_text(encoding="utf-8"))
        winui = Path(os.environ.get("ASTRA_WINUI", Path.home() / ".cache" / "astra-sdk" / "winui"))
        self.assertTrue(winui.is_dir(), f"missing pinned WinUI checkout at {winui}; cannot verify 9 corpus path occurrences")
        if True:
            files = [winui / pin["base"]] + [
                p for p in sorted(winui.glob(pin["controls"]))
                if not any(sk in p.name for sk in pin.get("skip", []))
            ]
            compiler = tpl_mod.Compiler()
            literals = 0
            bindings = 0
            setter_literals = 0
            for xf in files:
                root_el = ET.fromstring(xf.read_text(encoding="utf-8-sig"))
                parent_map = {c: p for p in root_el.iter() for c in p}
                for el in root_el.iter():
                    tag = el.tag.rsplit("}", 1)[-1]
                    if tag == "Path" and "Data" in el.attrib:
                        val = el.attrib["Data"]
                        res_v = compiler.parse_value(val, "Data", str(xf.name), 1)
                        if val.strip().startswith("{"):
                            self.assertEqual(res_v["kind"], "ASTRA_TVAL_TEMPLATE_BINDING")
                            bindings += 1
                        else:
                            self.assertIn(res_v["kind"], ("ASTRA_TVAL_PATH", "ASTRA_TVAL_ICON"))
                            literals += 1
                    elif tag == "Setter" and el.attrib.get("Target", "").endswith(".Data") and "Value" in el.attrib:
                        val = el.attrib["Value"]
                        res_v = compiler.parse_value(val, "Data", str(xf.name), 1)
                        self.assertEqual(res_v["kind"], "ASTRA_TVAL_ICON")
                        # Walk up to owning VisualState and assert exact state -> icon mapping.
                        cur = el
                        state_name = None
                        while cur is not None:
                            if cur.tag.rsplit("}", 1)[-1] == "VisualState":
                                state_name = cur.attrib.get("{http://schemas.microsoft.com/winfx/2006/xaml}Name") or cur.attrib.get("Name")
                                break
                            cur = parent_map.get(cur)
                        if state_name == "WindowStateNormal":
                            self.assertEqual(res_v["text"], "ASTRA_ICON_WINDOW_MAXIMIZE")
                        elif state_name == "WindowStateMaximized":
                            self.assertEqual(res_v["text"], "ASTRA_ICON_WINDOW_RESTORE")
                        else:
                            self.fail(f"unexpected VisualState {state_name!r} for Target=Path.Data")
                        setter_literals += 1
            self.assertEqual(literals, 6, "pin-filtered corpus must have 6 literal Path.Data elements")
            self.assertEqual(bindings, 1, "pin-filtered corpus must have 1 bound Path.Data element")
            self.assertEqual(setter_literals, 2, "pin-filtered corpus must have 2 Target=Path.Data visual-state setters")
            # Production compile_checkout validator must visit all 9 occurrences directly.
            self.assertEqual(tpl_mod.validate_corpus_paths(winui), 9)

            # Verify validate_corpus_paths refuses a malformed out-of-target setter with exact file:line.
            with tempfile.TemporaryDirectory() as td_c:
                td_root = Path(td_c)
                base_p = td_root / pin["base"]
                base_p.parent.mkdir(parents=True, exist_ok=True)
                base_p.write_text(
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"'
                    ' xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">\n'
                    '  <Style TargetType="Button">\n'
                    '    <VisualState x:Name="Bad"><VisualState.Setters>\n'
                    '      <Setter Target="Path.Data" Value="M0,0 C1,2" />\n'
                    '    </VisualState.Setters></VisualState>\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    encoding="utf-8",
                )
                with self.assertRaises(tpl_mod.TemplateError) as ctx:
                    tpl_mod.validate_corpus_paths(td_root)
                self.assertIn("generic.xaml:4:", str(ctx.exception))

        # Verify Microsoft checkmark & caption literal coordinates are never emitted in ui/template_data.c.
        tpl_c = (ROOT / "ui" / "template_data.c").read_text(encoding="utf-8")
        self.assertNotIn("123 * 65536", tpl_c)
        self.assertNotIn("8060928", tpl_c)  # 123 * 65536
        self.assertNotIn("488309", tpl_c)   # 7.451 * 65536 (caption glyph)

        # 4. Malformed Path literal in a standalone style (both direct attribute and visual-state Setter)
        # outside TARGET_STYLES is refused with file:line.
        with tempfile.TemporaryDirectory() as td:
            bad_xaml = Path(td) / "extra_style.xaml"
            bad_xaml.write_text(
                '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"'
                ' xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">\n'
                '  <Style x:Key="ExtraStyle" TargetType="Button">\n'
                '    <Setter Property="Template">\n'
                '      <Setter.Value>\n'
                '        <ControlTemplate TargetType="Button">\n'
                '          <Grid>\n'
                '            <Path Data="M0,0 Q10" />\n'
                '          </Grid>\n'
                '        </ControlTemplate>\n'
                '      </Setter.Value>\n'
                '    </Setter>\n'
                '  </Style>\n'
                '</ResourceDictionary>\n',
                encoding="utf-8",
            )
            p_bad = subprocess.run(
                [sys.executable, str(ROOT / "tools" / "winui" / "templates.py"), "--parse-file", str(bad_xaml)],
                capture_output=True, text=True,
            )
            self.assertNotEqual(p_bad.returncode, 0)
            self.assertIn("extra_style.xaml:7:", p_bad.stderr + p_bad.stdout)

            bad_setter = Path(td) / "bad_setter.xaml"
            bad_setter.write_text(
                '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"'
                ' xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">\n'
                '  <Style x:Key="BadSetterStyle" TargetType="Button">\n'
                '    <Setter Property="Template">\n'
                '      <Setter.Value>\n'
                '        <ControlTemplate TargetType="Button">\n'
                '          <Grid>\n'
                '            <VisualStateManager.VisualStateGroups>\n'
                '              <VisualStateGroup x:Name="G">\n'
                '                <VisualState x:Name="S">\n'
                '                  <VisualState.Setters>\n'
                '                    <Setter Target="P.Data" Value="M0,0 Q10" />\n'
                '                  </VisualState.Setters>\n'
                '                </VisualState>\n'
                '              </VisualStateGroup>\n'
                '            </VisualStateManager.VisualStateGroups>\n'
                '            <Path x:Name="P" Data="M0,0 L1,1" />\n'
                '          </Grid>\n'
                '        </ControlTemplate>\n'
                '      </Setter.Value>\n'
                '    </Setter>\n'
                '  </Style>\n'
                '</ResourceDictionary>\n',
                encoding="utf-8",
            )
            p_bs = subprocess.run(
                [sys.executable, str(ROOT / "tools" / "winui" / "templates.py"), "--parse-file", str(bad_setter)],
                capture_output=True, text=True,
            )
            self.assertNotEqual(p_bs.returncode, 0)
            self.assertIn("bad_setter.xaml:11:", p_bs.stderr + p_bs.stdout)

            # Refuse malformed StrokeDashArray, StrokeDashOffset, and StrokeDashCap (including bool literals and
            # signed 16.16 range overflows) with exact file:line.
            comp_bad = tpl_mod.Compiler()
            for prop, bad_val, ln_no in (
                ("StrokeDashArray", "-1,2", 19),
                ("StrokeDashArray", "True", 20),
                ("StrokeDashArray", "65536,1", 21),
                ("StrokeDashOffset", "bogus", 22),
                ("StrokeDashOffset", "True", 23),
                ("StrokeDashOffset", "65536", 24),
                ("StrokeDashOffset", "-65536", 25),
                ("StrokeDashCap", "BogusCap", 26),
                ("StrokeDashCap", "True", 27),
            ):
                with self.assertRaises(tpl_mod.TemplateError) as ctx_d:
                    comp_bad.parse_value(bad_val, prop, "dash.xaml", ln_no)
                self.assertIn(f"dash.xaml:{ln_no}:", str(ctx_d.exception))

            # Production validate_corpus_paths MUST refuse malformed out-of-target bindings and dash attributes
            # (not only literal geometry) with exact file:line, AND accept valid nested RelativeSource bindings.
            for tag_case, bad_xml, expect_line in (
                (
                    "malformed_binding",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{TemplateBinding Content" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "missing_template_binding_arg",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="M0,0 L8,8" StrokeDashArray="{TemplateBinding}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "invalid_template_binding_ident",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{TemplateBinding !!!}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "missing_theme_resource_key",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="M0,0 L8,8" StrokeDashArray="{ThemeResource}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "invalid_theme_resource_key",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="M0,0 L8,8" StrokeDashArray="{ThemeResource !!!}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "unbalanced_nested_binding",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=Content, RelativeSource={RelativeSource TemplatedParent}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_unclosed_indexer",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=Content[}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_empty_segment",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=Content..Name}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_leading_dot",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=.Name}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_trailing_dot",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=Name.}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_empty_indexer",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=Content[]}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_unclosed_attached_prop",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=(Grid.Row}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_empty_path_value",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_trailing_comma",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=Content,}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_duplicate_path_malformed_first",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=Bad[, Path=Content}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_duplicate_path_valid_both",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=First, Path=Second}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_positional_plus_path",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding First, Path=Second}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_duplicate_mode",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=Content, Mode=OneWay, Mode=TwoWay}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "binding_crossed_delimiters",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="{Binding Path=Content, TargetNullValue={[(}])}" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "quoted_gt_before_bad_attr_line",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Path Tag="Data=fake>"\n'
                    '        Data="{TemplateBinding !!!}" />\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "malformed_setter_binding",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Setter Target="Path.Data" Value="{TemplateBinding Content" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    3,
                ),
                (
                    "malformed_out_of_target_dash",
                    '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                    '  <Style TargetType="CheckBox">\n'
                    '    <Path Data="M0,0 L8,8"\n'
                    '          StrokeDashArray="bogus" />\n'
                    '  </Style>\n'
                    '</ResourceDictionary>\n',
                    4,
                ),
            ):
                fake_root = Path(td) / f"corpus_{tag_case}"
                base_file = fake_root / tpl_mod.PIN["base"]
                base_file.parent.mkdir(parents=True, exist_ok=True)
                base_file.write_text(bad_xml, encoding="utf-8")
                with self.assertRaises(tpl_mod.TemplateError, msg=tag_case) as ctx_c:
                    tpl_mod.validate_corpus_paths(fake_root)
                self.assertIn(f":{expect_line}:", str(ctx_c.exception), tag_case)

            # Nested RelativeSource TemplatedParent and valid structured property paths (dot, indexer, attached)
            # MUST be accepted by validate_corpus_paths.
            nested_root = Path(td) / "corpus_valid_nested_binding"
            nested_base = nested_root / tpl_mod.PIN["base"]
            nested_base.parent.mkdir(parents=True, exist_ok=True)
            nested_base.write_text(
                '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">\n'
                '  <Style TargetType="CheckBox">\n'
                '    <Path Data="{Binding Path=Content, RelativeSource={RelativeSource TemplatedParent}}" />\n'
                '    <Path Data="{Binding Path=Items[0].Name}" />\n'
                '    <Path Data="{Binding Path=Items[0,1]}" />\n'
                '    <Path Data="{Binding Path=(Canvas.Left)}" />\n'
                '  </Style>\n'
                '</ResourceDictionary>\n',
                encoding="utf-8",
            )
            self.assertEqual(tpl_mod.validate_corpus_paths(nested_root), 4)

            # Verify live-golden theme-brush <Path> header tests/fixtures/path_theme_shots.h matches
            # tools/winui/templates.py compilation of tests/fixtures/path_theme_shots.xaml byte-for-byte.
            theme_hdr_text = (ROOT / "ui" / "theme_data.h").read_text(encoding="utf-8")
            theme_brushes = set(re.findall(r"\bIM_BRUSH_([A-Za-z0-9_]+)\b", theme_hdr_text))
            compiled_shots_h = tpl_mod.compile_fixture_header(
                ROOT / "tests" / "fixtures" / "path_theme_shots.xaml",
                "path_theme_shots",
                brushes=theme_brushes,
            )
            committed_shots_bytes = (ROOT / "tests" / "fixtures" / "path_theme_shots.h").read_bytes()
            self.assertEqual(
                committed_shots_bytes,
                compiled_shots_h.encode("utf-8"),
                "tests/fixtures/path_theme_shots.h drifted from tools/winui/templates.py compilation of path_theme_shots.xaml",
            )
            self.assertIn(b"ASTRA_BRUSH_AccentButtonBorderBrush", committed_shots_bytes)

            # Compiler and runtime share one fixed-point representation (0.0000077 -> 1) and allow >16 dash entries.
            comp_ok = tpl_mod.Compiler()
            v_tiny = comp_ok.parse_value("0.0000077,1", "StrokeDashArray", "dash.xaml", 25)
            self.assertEqual(v_tiny["kind"], "ASTRA_TVAL_DASH_ARRAY")
            self.assertEqual(v_tiny["b"], 2)
            self.assertEqual(comp_ok.dash_values[v_tiny["a"]], tpl_mod.parse_fixed("0.0000077", "dash.xaml", 25))
            self.assertEqual(comp_ok.dash_values[v_tiny["a"]], 1)
            v_long = comp_ok.parse_value(",".join(["1"] * 17), "StrokeDashArray", "dash.xaml", 26)
            self.assertEqual(v_long["kind"], "ASTRA_TVAL_DASH_ARRAY")
            self.assertEqual(v_long["b"], 17)

            # 5. End-to-end compiler-to-pixels proof: compile real XAML <Path> templates through
            # templates.py emit(), link generated tables directly as default astra_template_* tables with
            # libAstraOSUI.a (exercising production astra_states_init with tables=NULL), execute the
            # Windows binary, and verify rendered pixels directly (including offset/round-cap/closed-seam
            # dashes and >16-entry dash arrays).
            dash17 = ",".join(["1"] * 17)
            e2e_xaml = (
                '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"'
                ' xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">\n'
                '  <Style x:Key="E2EPathStyle" TargetType="Button">\n'
                '    <Setter Property="Template">\n'
                '      <Setter.Value>\n'
                '        <ControlTemplate TargetType="Button">\n'
                '          <Grid>\n'
                '            <Path x:Name="CheckGlyph" Width="16" Height="16" Stretch="Fill" Fill="#FFFFFFFF"'
                ' Data="M0,123 L39,93 L124,164 L256,18 L295,49 L124,240 z" />\n'
                '            <Path Width="16" Height="16" Fill="#FF112233" Data="M2,2 L14,2 L14,14 L2,14 Z" />\n'
                '            <Path Width="16" Height="16" Stroke="#FFFF0000" Data="M2,2 L14,2 L14,14 L2,14 Z" />\n'
                '            <Path Width="40" Height="40" Stroke="#FF00FF00" StrokeThickness="4"'
                ' StrokeDashArray="3,2" StrokeDashOffset="1" StrokeDashCap="Round" StrokeLineJoin="Miter"'
                ' Data="M6,6 L32,6 L32,32 L6,32 Z" />\n'
                f'            <Path Width="40" Height="40" Stroke="#FF0080FF" StrokeThickness="2"'
                f' StrokeDashArray="{dash17}" StrokeDashOffset="0" StrokeDashCap="Flat"'
                ' Data="M2,10 L38,10" />\n'
                '          </Grid>\n'
                '        </ControlTemplate>\n'
                '      </Setter.Value>\n'
                '    </Setter>\n'
                '  </Style>\n'
                '</ResourceDictionary>\n'
            )
            doc = tpl_mod.parse_xaml(e2e_xaml, "e2e_path.xaml")
            comp = tpl_mod.Compiler()
            comp.compile_style(doc.children[0], enum_id="ASTRA_TPL_E2E_PATH")
            emitted = tpl_mod.emit(comp)
            self.assertIn("astra_template_path_segs", emitted["template_data.c"])
            self.assertIn("astra_template_path_seg_count", emitted["template_data.c"])
            self.assertIn("astra_template_dash_values", emitted["template_data.c"])
            self.assertIn("astra_template_dash_value_count", emitted["template_data.c"])

            cc = None
            for comp_cmake in sorted((BUILD / "CMakeFiles").glob("*/CMakeCCompiler.cmake")):
                for ln in comp_cmake.read_text(encoding="utf-8", errors="ignore").splitlines():
                    if ln.startswith('set(CMAKE_C_COMPILER "') and ln.endswith('")'):
                        cand = ln[len('set(CMAKE_C_COMPILER "'):-2]
                        if Path(cand).is_file():
                            cc = cand
                            break
                if cc:
                    break
            if cc is None and (BUILD / "CMakeCache.txt").is_file():
                for ln in (BUILD / "CMakeCache.txt").read_text(encoding="utf-8", errors="ignore").splitlines():
                    if ln.startswith("CMAKE_C_COMPILER:FILEPATH="):
                        cand = ln.split("=", 1)[1].strip()
                        if Path(cand).is_file():
                            cc = cand
                            break
            if cc is None:
                for cand in (LLVM / f"x86_64-w64-mingw32-clang{EXE}", LLVM / f"clang{EXE}"):
                    if cand.is_file():
                        cc = str(cand)
                        break
            self.assertIsNotNone(cc, f"C compiler not found in {BUILD}")
            self.assertTrue((BUILD / "libAstraOSUI.a").is_file(), f"missing {BUILD / 'libAstraOSUI.a'}")

            # Write generated template_data.{h,c} alongside a temp copy of ui/states.{h,c} so #include "template_data.h"
            # resolves to the generated header (activating ASTRA_TEMPLATE_DATA_HAS_PATH_SEGS / ASTRA_TEMPLATE_DATA_HAS_DASH_VALUES)
            # and production astra_states_init(&sm, ASTRA_TPL_E2E_PATH, &pal) (tables=NULL) installs both generated tables!
            (Path(td) / "template_data.h").write_text(emitted["template_data.h"], encoding="utf-8")
            (Path(td) / "template_data.c").write_text(emitted["template_data.c"], encoding="utf-8")
            for hdr in (ROOT / "ui").glob("*.h"):
                if hdr.name != "template_data.h":
                    shutil.copy2(hdr, Path(td) / hdr.name)
            shutil.copy2(ROOT / "ui" / "states.c", Path(td) / "states.c")
            driver_c = (
                '#include <windows.h>\n'
                '#include "layout.h"\n#include "path.h"\n#include "states.h"\n#include "tree.h"\n'
                'static void *a_alloc(void *c, size_t n){return HeapAlloc((HANDLE)c,0,n?n:1);}\n'
                'static void *a_realloc(void *c, void *p, size_t o, size_t n){(void)o;return p?HeapReAlloc((HANDLE)c,0,p,n?n:1):HeapAlloc((HANDLE)c,0,n?n:1);}\n'
                'static void a_free(void *c, void *p, size_t o){(void)o;if(p)HeapFree((HANDLE)c,0,p);}\n'
                'int mainCRTStartup(void){\n'
                '  astra_allocator al={a_alloc,a_realloc,a_free,GetProcessHeap()};\n'
                '  astra_palette pal; for(size_t i=0;i<sizeof(pal);i++)((uint8_t*)&pal)[i]=0;\n'
                '  astra_tree tr; astra_tree_init(&tr, al);\n'
                '  astra_node *root=astra_tree_instantiate_custom_template(&tr,&pal,&astra_templates[0],astra_template_setters,astra_template_elements,astra_template_props,"root");\n'
                '  if(!root) ExitProcess(1);\n'
                '  /* Exercise production astra_states_init (tables=NULL) installing generated path_segs and dash_values! */\n'
                '  astra_state_machine sm; astra_states_init(&sm, ASTRA_TPL_E2E_PATH, &pal);\n'
                '  if(sm.tables.path_segs != astra_template_path_segs || sm.tables.path_seg_count != astra_template_path_seg_count) ExitProcess(15);\n'
                '  if(sm.tables.dash_values != astra_template_dash_values || sm.tables.dash_value_count != astra_template_dash_value_count) ExitProcess(16);\n'
                '  astra_states_apply_to_tree(&sm,root,0);\n'
                '  astra_layout_run(&tr,root,40*ASTRA_ONE,40*ASTRA_ONE,ASTRA_ONE);\n'
                '  astra_node *g=root->children[0];\n'
                '  uint32_t pix[40*40]; astra_surface s={pix,40,40,40,pal,ASTRA_ONE,NULL,NULL};\n'
                '  for(int i=0;i<1600;i++) pix[i]=0;\n'
                '  if(!astra_states_draw_path_node(&sm,g->children[0],&s,al,NULL,0)) ExitProcess(2);\n'
                '  int chk=0; for(int i=0;i<1600;i++) if(pix[i]) chk++;\n'
                '  if(chk<=20) ExitProcess(3);\n'
                '  for(int i=0;i<1600;i++) pix[i]=0;\n'
                '  if(!astra_states_draw_path_node(&sm,g->children[1],&s,al,NULL,0)) ExitProcess(4);\n'
                '  if(pix[20*40+20]!=0x00112233u) ExitProcess(5);\n'
                '  for(int i=0;i<1600;i++) pix[i]=0;\n'
                '  if(!astra_states_draw_path_node(&sm,g->children[2],&s,al,NULL,0)) ExitProcess(6);\n'
                '  int red=0; for(int i=0;i<1600;i++) if((pix[i]>>16)>100u && (pix[i]&0xFFu)==0u) red++;\n'
                '  if(red<=20) ExitProcess(7);\n'
                '  /* Child 3: 40x40 closed square (perimeter 104px, T=4, dash={3,2}->12px on/8px gap, offset=1->4px shift,\n'
                '     StrokeDashCap=Round, StrokeLineJoin=Miter). Closing corner (6,6) is ON on BOTH incoming (s=100..104)\n'
                '     and outgoing (s=0..8) legs, forming a sharp miter outer corner at (4,4)! */\n'
                '  for(int i=0;i<1600;i++) pix[i]=0;\n'
                '  if(!astra_states_draw_path_node(&sm,g->children[3],&s,al,NULL,0)) ExitProcess(8);\n'
                '  /* (4,4) outer miter corner across closed seam (fails if closed seam renders separate caps): */\n'
                '  if(((pix[4*40+4]>>8)&0xFFu)<200u) ExitProcess(9);\n'
                '  /* (15,6) round dash cap past s=8 (x=14) (fails if StrokeDashCap=Round regresses to Flat): */\n'
                '  if(((pix[6*40+15]>>8)&0xFFu)<180u) ExitProcess(10);\n'
                '  /* (18,6) center of offset-shifted gap [14..22] (fails if StrokeDashOffset=1 regresses to 0 or solid): */\n'
                '  if(((pix[6*40+18]>>8)&0xFFu)!=0u) ExitProcess(11);\n'
                '  /* (25,6) second dash ON after gap: */\n'
                '  if(((pix[6*40+25]>>8)&0xFFu)<200u) ExitProcess(12);\n'
                '  /* Child 4: 17-entry StrokeDashArray renders both drawn dashes and empty gaps: */\n'
                '  for(int i=0;i<1600;i++) pix[i]=0;\n'
                '  if(!astra_states_draw_path_node(&sm,g->children[4],&s,al,NULL,0)) ExitProcess(13);\n'
                '  int d17_on=0, d17_off=0;\n'
                '  for(int x=3;x<=36;x++){ uint32_t b=pix[10*40+x]&0xFFu; if(b>200u) d17_on++; else if(b==0u) d17_off++; }\n'
                '  if(d17_on<8 || d17_off<8) ExitProcess(14);\n'
                '  astra_tree_destroy_subtree(&tr,root);\n'
                '  ExitProcess(0);\n'
                '}\n'
            )
            src_p = Path(td) / "e2e_path.c"
            exe_p = Path(td) / "e2e_path.exe"
            src_p.write_text(driver_c, encoding="utf-8")
            c_res = subprocess.run(
                [cc, "-std=gnu23", "-O2", "-ffreestanding", "-fno-stack-protector", "-mno-stack-arg-probe",
                 "-I", str(td), "-I", str(ROOT / "ui"), "-I", str(ROOT / "include"),
                 "-I", str(ROOT / "parts" / "image"), "-I", str(ROOT / "parts" / "unicode"),
                 str(src_p), str(Path(td) / "template_data.c"), str(Path(td) / "states.c"),
                 str(BUILD / "libAstraOSUI.a"), str(BUILD / "libAstraOSParts.a"), str(BUILD / "libAstraSDK.a"),
                 "-nostdlib", "-Wl,--gc-sections", "-Wl,-emainCRTStartup", "-lkernel32", "-o", str(exe_p)],
                capture_output=True, text=True,
            )
            self.assertEqual(c_res.returncode, 0, c_res.stdout + c_res.stderr)
            r_res = subprocess.run([str(exe_p)], capture_output=True, text=True, stdin=subprocess.DEVNULL)
            self.assertEqual(r_res.returncode, 0, f"e2e compiled Path driver exited {r_res.returncode}")

    def test_remaining_panels_oracles_and_rtl(self):
        exe = BUILD / "test" / "test-panels.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test_panels: ALL PASSED", res.stdout)

        def layout_round(val_fx, scale_fx):
            if scale_fx == 65536:
                return ((val_fx + 32768) >> 16) * 65536
            px = (val_fx * scale_fx + (1 << 31)) >> 32
            num = px * 65536 * 65536
            half = scale_fx // 2
            return (num + half) // scale_fx if num >= 0 else -((-num + half) // scale_fx)

        # 1. Independent UniformGrid 5-scale oracle (2x3, FirstColumn=1, RowSpacing=4, ColSpacing=6, Pad=2, 120x60).
        ugrid_scales = 0
        for line in res.stdout.splitlines():
            if line.startswith("UGRID "):
                toks = [int(x) for x in line.split()[1:]]
                sc = toks[0]
                ugrid_scales += 1
                pad = 2 * 65536
                inner_w = 120 * 65536 - 2 * pad
                inner_h = 60 * 65536 - 2 * pad
                cell_w = (inner_w - 2 * 6 * 65536) // 3
                cell_h = (inner_h - 4 * 65536) // 2
                for k in range(6):
                    gl, gt, gr, gb = toks[1 + 4 * k: 5 + 4 * k]
                    slot = 1 + k
                    if slot >= 6:
                        self.assertEqual((gl, gt, gr, gb), (0, 0, 0, 0))
                    else:
                        r, c = divmod(slot, 3)
                        ex = layout_round(pad + c * (cell_w + 6 * 65536), sc)
                        ey = layout_round(pad + r * (cell_h + 4 * 65536), sc)
                        ew = layout_round(cell_w, sc)
                        eh = layout_round(cell_h, sc)
                        self.assertEqual((gl, gt, gr - gl, gb - gt), (ex, ey, ew, eh), f"UGRID sc={sc} k={k}")
        self.assertEqual(ugrid_scales, 5)

        # 2. Independent WrapPanel oracle for ALL 200 random children (Horizontal, ItemSpacing=4, LineSpacing=6, Pad=(5,3,5,3), W=180).
        wrap_items = []
        for line in res.stdout.splitlines():
            if line.startswith("WRAP200 "):
                toks = [int(x) for x in line.split()[1:]]
                wrap_items.append(toks)
        self.assertEqual(len(wrap_items), 200)
        pad_l, pad_t, pad_r = 5 * 65536, 3 * 65536, 5 * 65536
        sp_u, sp_v, max_u = 4 * 65536, 6 * 65536, 180 * 65536
        pos_u, pos_v, row_v = pad_l, pad_t, 0
        row_items = []
        expected_wrap = {}
        for idx, vis, w, h, gl, gt, gr, gb in wrap_items:
            if vis != 0:
                expected_wrap[idx] = (0, 0, 0, 0)
                continue
            if row_items and pos_u + w + pad_r > max_u:
                au = pad_l
                for ridx, rw in row_items:
                    expected_wrap[ridx] = (au, pos_v, au + rw, pos_v + row_v)
                    au += rw + sp_u
                pos_u = pad_l
                pos_v += row_v + sp_v
                row_v = 0
                row_items = []
            if h > row_v:
                row_v = h
            row_items.append((idx, w))
            pos_u += w + sp_u
        if row_items:
            au = pad_l
            for ridx, rw in row_items:
                expected_wrap[ridx] = (au, pos_v, au + rw, pos_v + row_v)
                au += rw + sp_u
        for idx, vis, w, h, gl, gt, gr, gb in wrap_items:
            ex_l, ex_t, ex_r, ex_b = expected_wrap[idx]
            if vis != 0:
                self.assertEqual((gl, gt, gr, gb), (0, 0, 0, 0))
            else:
                # Child has Alignment=Start so its arranged width/height is its desired (w, h) inside the row slot.
                self.assertEqual((gl, gt, gr - gl, gb - gt), (ex_l, ex_t, w, h), f"WRAP200 idx={idx}")

        # 2b. Independent five-scale WrapPanel narrower-arrange reflow oracle (5 scales x 200 children = 1,000 rows).
        wrap5_by_scale = {}
        for line in res.stdout.splitlines():
            if line.startswith("WRAP5 "):
                toks = [int(x) for x in line.split()[1:]]
                wrap5_by_scale.setdefault(toks[0], []).append(toks[1:])
        self.assertEqual(len(wrap5_by_scale), 5)
        for sc, rows in wrap5_by_scale.items():
            self.assertEqual(len(rows), 200)
            p_l = 5 * 65536
            p_t = 3 * 65536
            p_r = 5 * 65536
            s_u = 4 * 65536
            s_v = 6 * 65536
            max_u = layout_round(90 * 65536, sc)
            pos_u = p_l
            pos_v = p_t
            line_v = 0
            line_items = []
            exp5 = {}
            for idx, vis, w, h, gl, gt, gr, gb in rows:
                if vis != 0:
                    exp5[idx] = (0, 0, 0, 0)
                    continue
                rw = layout_round(w, sc)
                rh = layout_round(h, sc)
                if line_items and pos_u + rw + p_r > max_u:
                    au = p_l
                    for ridx, r_w, r_h in line_items:
                        exp5[ridx] = (layout_round(au, sc), layout_round(pos_v, sc), r_w, r_h)
                        au += r_w + s_u
                    pos_v += line_v + s_v
                    pos_u = p_l
                    line_v = 0
                    line_items = []
                if rh > line_v:
                    line_v = rh
                line_items.append((idx, rw, rh))
                pos_u += rw + s_u
            if line_items:
                au = p_l
                for ridx, r_w, r_h in line_items:
                    exp5[ridx] = (layout_round(au, sc), layout_round(pos_v, sc), r_w, r_h)
                    au += r_w + s_u
            for idx, vis, w, h, gl, gt, gr, gb in rows:
                if vis != 0:
                    self.assertEqual((gl, gt, gr, gb), (0, 0, 0, 0))
                else:
                    self.assertEqual((gl, gt, gr - gl, gb - gt), exp5[idx], f"WRAP5 sc={sc} idx={idx}")

        # 3. Independent VariableSizedWrapGrid occupancy-map oracle for ALL 200 random span lists.
        vswg_count = 0
        for line in res.stdout.splitlines():
            if line.startswith("VSWG200 "):
                left_s, right_s = line.split(" : ")
                lt = [int(x) for x in left_s.split()[1:]]
                rt = [int(x) for x in right_s.split()]
                _li, ori, max_rc, cnt = lt[0], lt[1], lt[2], lt[3]
                spans = [(lt[4 + 2 * k], lt[5 + 2 * k]) for k in range(cnt)]
                horiz = (ori == 1)
                iw, ih = 20 * 65536, 15 * 65536
                main_cell = iw if horiz else ih
                cross_cell = ih if horiz else iw
                sum_is = sum(max(1, cs if horiz else rs) for rs, cs in spans)
                sum_ls = sum(max(1, rs if horiz else cs) for rs, cs in spans)
                items_per_line = min(sum_is, max(1, (200 * 65536) // main_cell), max_rc)
                max_lines = min(sum_ls, max(1, (200 * 65536) // cross_cell))
                occ = set()
                cur_line, cur_item = 0, 0
                full = False
                for k, (rs, cs) in enumerate(spans):
                    raw_rs = rs if rs > 0 else 1
                    raw_cs = cs if cs > 0 else 1
                    raw_ispan = raw_cs if horiz else raw_rs
                    raw_lspan = raw_rs if horiz else raw_cs
                    ispan = min(raw_ispan, items_per_line)
                    lspan = min(raw_lspan, max_lines)
                    placed = False
                    if not full:
                        while cur_line + lspan <= max_lines:
                            if cur_item + ispan > items_per_line:
                                cur_line += 1
                                cur_item = 0
                                continue
                            if all((cur_line + dl, cur_item + di) not in occ for dl in range(lspan) for di in range(ispan)):
                                placed = True
                                break
                            cur_item += 1
                        if not placed:
                            full = True
                    got = tuple(rt[4 * k: 4 * k + 4])
                    if not placed:
                        self.assertEqual(got, (0, 0, 0, 0), f"VSWG200 overflow list={_li} k={k}")
                        continue
                    for dl in range(lspan):
                        for di in range(ispan):
                            occ.add((cur_line + dl, cur_item + di))
                    draw_ispan = ispan
                    if cur_item == 0 and raw_ispan > items_per_line:
                        max_draw = (200 * 65536) // main_cell
                        if max_draw > draw_ispan:
                            draw_ispan = min(raw_ispan, max_draw)
                    col = cur_item if horiz else cur_line
                    row = cur_line if horiz else cur_item
                    cw = (draw_ispan if horiz else lspan) * iw
                    ch = (lspan if horiz else draw_ispan) * ih
                    ex = (col * iw, row * ih, col * iw + cw, row * ih + ch)
                    self.assertEqual(got, ex, f"VSWG200 list={_li} k={k}")
                    cur_item += ispan
                vswg_count += 1
        self.assertEqual(vswg_count, 200)

        # 4. Template compiler accepts all new panel elements/properties AND instantiating/running the compiled C template works!
        sys.path.insert(0, str(ROOT / "tools" / "winui"))
        import templates as tpl_mod
        panel_xaml = (
            '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"'
            ' xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">\n'
            '  <Style x:Key="PanelStyle" TargetType="Button">\n'
            '    <Setter Property="Template">\n'
            '      <Setter.Value>\n'
            '        <ControlTemplate TargetType="Button">\n'
            '          <RelativePanel Padding="4">\n'
            '            <Canvas x:Name="C" Width="40" Height="20" RelativePanel.AlignLeftWithPanel="True">\n'
            '              <Border x:Name="CB" Canvas.Left="5" Canvas.Top="6" Canvas.ZIndex="3" Width="10" Height="10" />\n'
            '            </Canvas>\n'
            '            <Viewbox Stretch="Uniform" StretchDirection="DownOnly" RelativePanel.RightOf="C">\n'
            '              <UniformGrid Rows="2" Columns="2" FirstColumn="1" />\n'
            '            </Viewbox>\n'
            '            <WrapPanel Orientation="Horizontal" ItemSpacing="4" LineSpacing="6" ItemsStretch="Last" />\n'
            '            <VariableSizedWrapGrid x:Name="VSWG" Width="100" Height="60" ItemWidth="20" ItemHeight="15" MaximumRowsOrColumns="3" HorizontalChildrenAlignment="Center" VerticalChildrenAlignment="Bottom">\n'
            '              <Border x:Name="Tile" VariableSizedWrapGrid.RowSpan="1" VariableSizedWrapGrid.ColumnSpan="1" />\n'
            '            </VariableSizedWrapGrid>\n'
            '            <ItemsWrapGrid ItemWidth="20" ItemHeight="20" GroupPadding="4" />\n'
            '          </RelativePanel>\n'
            '        </ControlTemplate>\n'
            '      </Setter.Value>\n'
            '    </Setter>\n'
            '  </Style>\n'
            '</ResourceDictionary>\n'
        )
        doc = tpl_mod.parse_xaml(panel_xaml, "panels_tpl.xaml")
        comp = tpl_mod.Compiler()
        comp.compile_style(doc.children[0], enum_id="ASTRA_TPL_PANELS")
        tpl_mod.verify_fully_consumed(doc.children[0])
        self.assertGreaterEqual(len(comp.elements), 9)
        emitted = tpl_mod.emit(comp)
        cc = None
        for comp_cmake in sorted((BUILD / "CMakeFiles").glob("*/CMakeCCompiler.cmake")):
            for line in comp_cmake.read_text(encoding="utf-8", errors="ignore").splitlines():
                if line.startswith('set(CMAKE_C_COMPILER "') and line.endswith('")'):
                    cand = line[len('set(CMAKE_C_COMPILER "'):-2]
                    if Path(cand).is_file():
                        cc = cand
                        break
            if cc:
                break
        if cc is None:
            for cand in (LLVM / f"x86_64-w64-mingw32-clang{EXE}", LLVM / f"clang{EXE}"):
                if cand.is_file():
                    cc = str(cand)
                    break
        self.assertIsNotNone(cc, f"C compiler not found in {BUILD}")
        with tempfile.TemporaryDirectory() as tmp:
            tp = Path(tmp)
            gen_c = emitted["template_data.c"].replace('#include "template.h"', "").replace(
                "const astra_template astra_templates[ASTRA_TEMPLATE_COUNT]", "static const astra_template p_templates[1]"
            )
            for sym in (
                "astra_template_setters", "astra_template_elements", "astra_template_props",
                "astra_template_groups", "astra_template_states", "astra_template_transitions",
                "astra_template_anims", "astra_template_keyframes", "astra_template_path_segs",
            ):
                gen_c = gen_c.replace(sym, "p_" + sym[len("astra_"):])
            (tp / "tpl_panels.c").write_text(gen_c, encoding="utf-8")
            (tp / "main.c").write_text(
                '#include <stdint.h>\n#include <stddef.h>\n#include "tree.h"\n#include "layout.h"\n'
                '#include "tpl_panels.c"\n'
                'static uint8_t mem[131072]; static size_t used = 0; static int alloc_calls = 0; static int fail_at = -1; static int live_allocs = 0;\n'
                'static void *al(void *c, size_t n){(void)c; alloc_calls++; if(fail_at==alloc_calls) return NULL; n=(n+7u)&~7u; if(used+n>sizeof(mem))return NULL; void *p=&mem[used]; used+=n; live_allocs++; return p;}\n'
                'static void *rl(void *c, void *p, size_t o, size_t n){void *q=al(c,n); if(!q)return NULL; if(p){for(size_t i=0;i<(o<n?o:n);i++)((uint8_t*)q)[i]=((uint8_t*)p)[i]; live_allocs--;} return q;}\n'
                'static void fr(void *c, void *p, size_t n){(void)c;(void)n; if(p) live_allocs--;}\n'
                'int main(void){\n'
                '  astra_tree t; astra_palette pal={ASTRA_DARK,{0}}; astra_allocator a={al,rl,fr,NULL};\n'
                '  if(!astra_tree_init(&t,a)) return 1;\n'
                '  astra_node *r=astra_tree_instantiate_custom_template(&t,&pal,&p_templates[0],p_template_setters,p_template_elements,p_template_props,"P");\n'
                '  if(!r) return 2;\n'
                '  int total_allocs = alloc_calls;\n'
                '  t.root=r; astra_layout_run(&t,r,200*ASTRA_ONE,120*ASTRA_ONE,ASTRA_ONE);\n'
                '  astra_node *cb=astra_tree_find_by_name(r,"CB");\n'
                '  astra_node *vswg=astra_tree_find_by_name(r,"VSWG");\n'
                '  astra_node *tile=astra_tree_find_by_name(r,"Tile");\n'
                '  if(!cb || cb->absolute_rect.left != 9*ASTRA_ONE || cb->absolute_rect.top != 10*ASTRA_ONE) return 3;\n'
                '  if(!vswg || !tile) return 4;\n'
                '  /* Tile (20x15) inside VSWG (100x60) with HorizontalChildrenAlignment=Center & VerticalChildrenAlignment=Bottom -> offset (40,45) */\n'
                '  if(tile->absolute_rect.left - vswg->absolute_rect.left != 40*ASTRA_ONE) return 5;\n'
                '  if(tile->absolute_rect.top - vswg->absolute_rect.top != 45*ASTRA_ONE) return 6;\n'
                '  astra_tree_destroy(&t);\n'
                '  if(live_allocs != 0) return 7;\n'
                '  /* R2-2: fail every single allocation (including RelativePanel.RightOf name copy) and verify NULL + zero leaks. */\n'
                '  for(int k=1; k<=total_allocs; k++){\n'
                '    used=0; alloc_calls=0; live_allocs=0; fail_at=k;\n'
                '    astra_tree tf; astra_tree_init(&tf,a);\n'
                '    astra_node *rf=astra_tree_instantiate_custom_template(&tf,&pal,&p_templates[0],p_template_setters,p_template_elements,p_template_props,"P");\n'
                '    if(rf) return 100 + k;\n'
                '    astra_tree_destroy(&tf);\n'
                '    if(live_allocs != 0) return 200 + k;\n'
                '  }\n'
                '  return 0;\n'
                '}\n',
                encoding="utf-8",
            )
            exe_p = tp / "panels_tpl_test.exe"
            comp_res = subprocess.run(
                [cc, "-std=gnu23", "-I", str(ROOT / "ui"), str(tp / "main.c"),
                 str(ROOT / "ui/tree.c"), str(ROOT / "ui/layout.c"), str(ROOT / "ui/panels.c"),
                 str(ROOT / "ui/transform.c"), str(ROOT / "ui/theme.c"),
                 str(ROOT / "ui/theme_data.c"), str(ROOT / "ui/template_data.c"),
                 str(ROOT / "ui/icon.c"), str(ROOT / "ui/icon_data.c"),
                 str(ROOT / "ui/path.c"), str(ROOT / "ui/draw.c"),
                 str(ROOT / "ui/layer.c"), str(ROOT / "ui/clip.c"),
                 "-o", str(exe_p)],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(comp_res.returncode, 0, f"compile failed: {comp_res.stderr}")
            r_res = subprocess.run([str(exe_p)], stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=30)
            self.assertEqual(r_res.returncode, 0, f"compiled panel template failed rc={r_res.returncode}")

    def test_theme_resources_accent_and_contrast(self):
        exe = BUILD / "test" / "test-resources.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test_resources: ALL PASSED", res.stdout)

        # Independent double-precision HSL oracle for all 1,000 derived accent colors.
        import colorsys

        def hsl_step_rgb(r8, g8, b8, dl):
            h, l, s = colorsys.rgb_to_hls(r8 / 255.0, g8 / 255.0, b8 / 255.0)
            tl = max(0.0, min(1.0, l + dl))
            rr, gg, bb = colorsys.hls_to_rgb(h, tl, s)
            return (int(round(rr * 255.0)), int(round(gg * 255.0)), int(round(bb * 255.0)))

        hsl_steps = (0.055, 0.190, 0.270, -0.055, -0.130, -0.210)
        accent_count = 0
        worst_err = 0
        a9_checked = False
        d7_checked = False
        win11_a9 = (0xFFB764CB, 0xFFDB9FE5, 0xFFF0C1F4, 0xFF8E3AA7, 0xFF692782, 0xFF3F0E59)
        win11_d7 = (0xFF0093FC, 0xFF61CCFF, 0xFF9AEBFF, 0xFF005FBA, 0xFF003F95, 0xFF001A6A)
        for line in res.stdout.splitlines():
            if line.startswith("ACCENT "):
                vals = [int(x) for x in line.split()[1:]]
                base = vals[0]
                r, g, b = (base >> 16) & 255, (base >> 8) & 255, base & 255
                for si, dl in enumerate(hsl_steps):
                    wr, wg, wb = hsl_step_rgb(r, g, b, dl)
                    got = vals[1 + si]
                    gr, gg, gb = (got >> 16) & 255, (got >> 8) & 255, got & 255
                    err = max(abs(gr - wr), abs(gg - wg), abs(gb - wb))
                    if err > worst_err:
                        worst_err = err
                    self.assertLessEqual(err, 1, f"ACCENT base={base:#08x} shade={si} got=({gr},{gg},{gb}) want=({wr},{wg},{wb})")
                if (base & 0xFFFFFF) == 0xA94DC1:
                    a9_checked = True
                    a9_err = 0
                    for si in range(6):
                        got, ref = vals[1 + si], win11_a9[si]
                        for sh in (0, 8, 16):
                            a9_err = max(a9_err, abs(((got >> sh) & 255) - ((ref >> sh) & 255)))
                    self.assertLessEqual(a9_err, 45, f"#A94DC1 family drifted by {a9_err}/255")
                if (base & 0xFFFFFF) == 0x0078D7:
                    d7_checked = True
                    d7_err = 0
                    for si in range(6):
                        got, ref = vals[1 + si], win11_d7[si]
                        for sh in (0, 8, 16):
                            d7_err = max(d7_err, abs(((got >> sh) & 255) - ((ref >> sh) & 255)))
                    self.assertLessEqual(d7_err, 60, f"#0078D7 family drifted by {d7_err}/255")
                accent_count += 1
        self.assertEqual(accent_count, 1000)
        self.assertTrue(a9_checked, "#A94DC1 Windows 11 family was not checked")
        self.assertTrue(d7_checked, "#0078D7 Windows 11 family was not checked")

        # Verify --derive-corpus matches all 8 captured Windows 11 normalized accent families within <= 60/255.
        captured_win11 = [
            (0x3F3F3F, (0x4C4C4C, 0x595959, 0x6B6B6B, 0x333333, 0x262626, 0x141414)),
            (0xBFBFBF, (0xCCCCCC, 0xD8D8D8, 0xEAEAEA, 0xB2B2B2, 0xA5A5A5, 0x939393)),
            (0xF40000, (0xFF150B, 0xFF6545, 0xFF9267, 0xD20000, 0xA80000, 0x770000)),
            (0x009200, (0x03AE00, 0x13F800, 0x39FF23, 0x007A00, 0x005B00, 0x003800)),
            (0x6C3EFF, (0x8455FF, 0xC191FF, 0xE5B3FF, 0x481CFF, 0x1F00F0, 0x0900BE)),
            (0xA94DC1, (0xB764CB, 0xDB9FE5, 0xF0C1F4, 0x8E3AA7, 0x692782, 0x3F0E59)),
            (0x0078D7, (0x0093FC, 0x61CCFF, 0x9AEBFF, 0x005FBA, 0x003F95, 0x001A6A)),
            (0x737E00, (0x8E9900, 0xDAE000, 0xFDFF09, 0x616400, 0x4B4300, 0x311C00)),
        ]
        with tempfile.TemporaryDirectory() as td_dc:
            dc_file = Path(td_dc) / "bases.txt"
            dc_file.write_text("\n".join(f"{b:06X}" for b, _ in captured_win11) + "\n", encoding="utf-8")
            dc_arg = str(dc_file)
            if os.name != "nt":
                dc_arg = subprocess.check_output(["wslpath", "-w", dc_arg], text=True).strip()
            r_dc = subprocess.run([str(exe), f"--derive-corpus={dc_arg}"], capture_output=True, text=True, stdin=subprocess.DEVNULL)
            self.assertEqual(r_dc.returncode, 0, r_dc.stdout + r_dc.stderr)
            dc_lines = [ln for ln in r_dc.stdout.splitlines() if ln.startswith("DERIVE ")]
            self.assertEqual(len(dc_lines), len(captured_win11))
            for (exp_base, win_shades), ln in zip(captured_win11, dc_lines):
                vals = [int(x) for x in ln.split()[1:]]
                self.assertEqual(vals[0], exp_base)
                fam_max = max(
                    abs(((vals[1 + si] >> sh) & 255) - ((win_shades[si] >> sh) & 255))
                    for si in range(6) for sh in (0, 8, 16)
                )
                self.assertLessEqual(fam_max, 60, f"captured Win11 family #{exp_base:06X} drifted by {fam_max}/255")

        # Verify --check-os-accent enforces its tolerance bound (passes on real families, fails non-zero on drifted shades).
        good_a9 = "FFA94DC1,FFB763CB,FFDB9EE5,FFF0C0F4,FF8E3AA7,FF692782,FF400E59"
        r_good = subprocess.run([str(exe), f"--check-os-accent={good_a9}"], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(r_good.returncode, 0, r_good.stdout + r_good.stderr)
        self.assertIn("OS_ACCENT_WORST=", r_good.stdout)
        bad_a9 = "FFA94DC1,FFFFFFFF,FFFFFFFF,FFFFFFFF,FF000000,FF000000,FF000000"
        r_bad = subprocess.run([str(exe), f"--check-os-accent={bad_a9}"], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(r_bad.returncode, 7, f"expected out-of-tolerance OS accent to fail with rc=7, got {r_bad.returncode}: {r_bad.stdout}")

        # Verify --live-contrast renders 4 distinct 280x104 BGRA frames for the 4 built-in Windows contrast presets.
        hc_presets = [
            "FF202020,FFFFFFFF,FF202020,FFFFFFFF,FF8EE3F0,FF263B50,FF75E9FC,FFA6A6A6",  # Aquatic (hcblack)
            "FFFFFAEF,FF3D3D3D,FFFFFAEF,FF202020,FF903909,FFFFF5E3,FF1C5E75,FF676767",  # Desert (hcwhite)
            "FF2D3236,FFFFFFFF,FF2D3236,FFB6F6F0,FFA1BFDE,FF212D3B,FF70EBDE,FFA6A6A6",  # Dusk (hc1)
            "FF000000,FFFFFFFF,FF000000,FFFFEE32,FFD6B4FD,FF2B2B2B,FF8080FF,FFA6A6A6",  # Night Sky (hc2)
        ]
        hc_frames = []
        for csv in hc_presets:
            buf = subprocess.check_output([str(exe), f"--live-contrast={csv}"], stdin=subprocess.DEVNULL)
            self.assertEqual(len(buf), 280 * 104 * 4)
            hc_frames.append(buf)
        self.assertEqual(len(set(hc_frames)), 4, "all 4 built-in contrast presets must render distinct frames")

        # Verify --live-shots emits 2 exact 160x64 BGRA frames where Light-panel Button differs from Dark sibling.
        raw = subprocess.check_output([str(exe), "--live-shots"], stdin=subprocess.DEVNULL)
        self.assertEqual(len(raw), 2 * 160 * 64 * 4)
        self.assertNotEqual(raw[:160 * 64 * 4], raw[160 * 64 * 4:])

        # Verify generated theme_data.{h,c} matches pinned WinUI checkout when cached locally.
        winui_cache = Path.home() / ".cache/astra-sdk/winui"
        if (winui_cache / ".git").exists():
            chk = subprocess.run(
                [sys.executable, str(ROOT / "tools/winui/resources.py"), str(winui_cache), "--check"],
                capture_output=True, text=True,
            )
            self.assertEqual(chk.returncode, 0, chk.stdout + chk.stderr)

        # Regression: sync_window_palette retains whole complete snapshot on partial accent fallback
        # (even when mode changes simultaneously), and forces full-client invalidation on transparency change
        # even when the ASTRA_THEME_CHANGED handler records partial control damage.
        cc = None
        for cand in (LLVM / f"x86_64-w64-mingw32-clang{EXE}", LLVM / f"clang{EXE}"):
            if cand.exists():
                cc = str(cand)
                break
        self.assertIsNotNone(cc, "missing llvm-mingw clang")
        with tempfile.TemporaryDirectory() as td:
            tp = Path(td)
            (tp / "win_sync_test.c").write_text(
                '#include <windows.h>\n'
                'static int g_inval_full = 0;\n'
                'static BOOL fake_inval(HWND h, const RECT *r, BOOL e) { (void)h; (void)e; if (!r) g_inval_full++; return TRUE; }\n'
                '#define InvalidateRect fake_inval\n'
                '#include "window.c"\n'
                '#undef InvalidateRect\n'
                'static astra_palette g_next_pal;\n'
                'static bool g_next_trans = true;\n'
                'static bool g_next_fb = false;\n'
                'static bool g_next_ok = true;\n'
                'bool astra_win_read_appearance_with_ops(const astra_win_appearance_ops *ops, astra_appearance *out, bool *out_fb) {\n'
                '    (void)ops;\n'
                '    if (!g_next_ok) return false;\n'
                '    memset(out, 0, sizeof(*out));\n'
                '    out->palette = g_next_pal;\n'
                '    out->transparency_enabled = g_next_trans;\n'
                '    out->text_scale_percent = 100u;\n'
                '    out->caret_blink_ms = 530u;\n'
                '    out->double_click_ms = 500u;\n'
                '    out->scroll_lines = 3u;\n'
                '    if (out_fb) *out_fb = g_next_fb;\n'
                '    return true;\n'
                '}\n'
                'HCURSOR astra_win_cursor_for_kind(int k) { (void)k; return NULL; }\n'
                'void astra_win_popup_dismiss_for_owner(astra_window *o) { (void)o; }\n'
                'bool astra_win_popup_is_owned_hwnd(const astra_window *o, HWND h) { (void)o; (void)h; return false; }\n'
                'bool astra_win_pointer_decode_message(void *h, uint32_t m, uintptr_t w, intptr_t l, uint32_t mo, astra_event *e) {\n'
                '    (void)h; (void)m; (void)w; (void)l; (void)mo; (void)e; return false;\n'
                '}\n'
                'static int g_events = 0;\n'
                'static bool g_partial_dmg = false;\n'
                'static bool on_ev(astra_window *w, const astra_event *ev) {\n'
                '    if (ev->kind == ASTRA_THEME_CHANGED) {\n'
                '        g_events++;\n'
                '        if (g_partial_dmg) astra_window_invalidate(w, 0, 0, 10, 10);\n'
                '        return true;\n'
                '    }\n'
                '    return false;\n'
                '}\n'
                'int main(void) {\n'
                '    astra_window_state st = {0};\n'
                '    astra_window w = { .width = 100, .height = 100, .event = on_ev, .state = &st };\n'
                '    HWND fake_hwnd = (HWND)(uintptr_t)1;\n'
                '    /* 1. Initial complete Dark snapshot. */\n'
                '    g_next_pal = (astra_palette){ .theme = ASTRA_DARK };\n'
                '    g_next_pal.slot[ASTRA_SLOT_ACCENT] = 0xFF112233u;\n'
                '    g_next_trans = true; g_next_fb = false; g_next_ok = true;\n'
                '    if (!sync_window_palette(&w, fake_hwnd, false)) return 1;\n'
                '    if (!st.has_palette || st.last_palette.theme != ASTRA_DARK || st.last_palette.slot[ASTRA_SLOT_ACCENT] != 0xFF112233u) return 2;\n'
                '    /* 2. Mode switches to Light AND accent falls back (partial refresh): must retain whole Dark snapshot. */\n'
                '    g_next_pal.theme = ASTRA_LIGHT;\n'
                '    g_next_pal.slot[ASTRA_SLOT_ACCENT] = 0xFF445566u;\n'
                '    g_next_fb = true;\n'
                '    if (sync_window_palette(&w, fake_hwnd, true)) return 3;\n'
                '    if (st.last_palette.theme != ASTRA_DARK || st.last_palette.slot[ASTRA_SLOT_ACCENT] != 0xFF112233u) return 4;\n'
                '    if (!st.palette_retry_pending || g_events != 0) return 5;\n'
                '    /* 3. Retry recovers complete Light snapshot: publishes atomically and fires ASTRA_THEME_CHANGED. */\n'
                '    g_next_fb = false;\n'
                '    if (!sync_window_palette(&w, fake_hwnd, true)) return 6;\n'
                '    if (st.last_palette.theme != ASTRA_LIGHT || st.last_palette.slot[ASTRA_SLOT_ACCENT] != 0xFF445566u) return 7;\n'
                '    if (st.palette_retry_pending || g_events != 1) return 8;\n'
                '    /* 4. Transparency toggle with partial control damage still forces full-client invalidation. */\n'
                '    g_partial_dmg = true; g_next_trans = false; g_inval_full = 0;\n'
                '    if (!sync_window_palette(&w, fake_hwnd, true)) return 9;\n'
                '    if (!w.pending_overflow || g_inval_full != 1 || g_events != 2) return 10;\n'
                '    /* 5. Fallback startup -> equal-value complete recovery clears last_accent_fallback with zero damage,\n'
                '          so a later mode change + accent fallback retains the complete snapshot. */\n'
                '    astra_window_state st2 = {0};\n'
                '    astra_window w2 = { .width = 100, .height = 100, .event = on_ev, .state = &st2 };\n'
                '    g_events = 0; g_inval_full = 0; g_partial_dmg = false;\n'
                '    g_next_pal = (astra_palette){ .theme = ASTRA_DARK };\n'
                '    g_next_pal.slot[ASTRA_SLOT_ACCENT] = 0xFF778899u;\n'
                '    g_next_trans = true; g_next_fb = true; g_next_ok = true;\n'
                '    if (!sync_window_palette(&w2, fake_hwnd, false)) return 11;\n'
                '    if (!st2.last_accent_fallback || !st2.palette_retry_pending) return 12;\n'
                '    g_next_fb = false;\n'
                '    if (sync_window_palette(&w2, fake_hwnd, true)) return 13;\n'
                '    if (st2.last_accent_fallback || st2.palette_retry_pending || g_events != 0 || g_inval_full != 0) return 14;\n'
                '    g_next_pal.theme = ASTRA_LIGHT; g_next_pal.slot[ASTRA_SLOT_ACCENT] = 0xFFAABBCCu; g_next_fb = true;\n'
                '    if (sync_window_palette(&w2, fake_hwnd, true)) return 15;\n'
                '    if (st2.last_palette.theme != ASTRA_DARK || st2.last_palette.slot[ASTRA_SLOT_ACCENT] != 0xFF778899u) return 16;\n'
                '    if (!st2.palette_retry_pending || g_events != 0) return 17;\n'
                '    return 0;\n'
                '}\n',
                encoding="utf-8",
            )
            exe_ws = tp / "win_sync_test.exe"
            comp_ws = subprocess.run(
                [cc, "-std=gnu23", "-DUNICODE", "-D_UNICODE", "-DWIN32_LEAN_AND_MEAN", "-DNOMINMAX",
                 "-DWINVER=0x0A00", "-D_WIN32_WINNT=0x0A00",
                 "-I", str(ROOT / "include"), "-I", str(ROOT / "ui"), "-I", str(ROOT / "src"),
                 str(tp / "win_sync_test.c"), str(ROOT / "ui/theme.c"), str(ROOT / "ui/theme_data.c"),
                 "-lgdi32", "-luser32", "-ldwmapi", "-o", str(exe_ws)],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(comp_ws.returncode, 0, f"win_sync_test compile failed: {comp_ws.stderr}")
            r_ws = subprocess.run([str(exe_ws)], stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=30)
            self.assertEqual(r_ws.returncode, 0, f"win_sync_test failed rc={r_ws.returncode}")

    def test_theme_transitions_pvl_interruptions_and_compiler(self):
        exe = BUILD / "test" / "test-transition.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test_transition: ALL PASSED", res.stdout)

        # Independent source-precision double PVL + DrillIn + EntranceNavigation oracle for all 16 kinds x 10 fixed timestamps (<= 1 raw 16.16 unit).
        pvl_curve = (0.1, 0.9, 0.2, 1.0)
        drill_out_curve = (0.12, 0.0, 0.0, 1.0)
        dop_curve = (0.17, 0.17, 0.0, 1.0)
        nav_out_curve = (0.7, 0.0, 1.0, 0.5)
        # (delay_ms, move_dur, op_dur, fx, fy, ty, fs, ts, fo, to, ox, oy, move_curve, op_curve, discrete_op, ref_times)
        specs = [
            (0, 367, 167, 0.0, 28.0, 0.0, 1.0, 1.0, 0.0, 1.0, 0.0, 0.0, pvl_curve, None, False, (0, 20, 40, 80, 120, 167, 220, 280, 330, 367)),
            (0, 167, 83, 0.0, 40.0, 0.0, 1.0, 1.0, 0.0, 1.0, 0.0, 0.0, pvl_curve, None, False, (0, 15, 30, 45, 60, 83, 105, 130, 150, 167)),
            (0, 83, 83, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0, pvl_curve, None, False, (0, 9, 18, 27, 36, 45, 55, 65, 75, 83)),
            (0, 167, 167, 0.0, 0.0, 0.0, 55706 / 65536.0, 1.0, 0.0, 1.0, 0.5, 0.5, pvl_curve, None, False, (0, 18, 36, 54, 72, 90, 110, 130, 150, 167)),
            (0, 167, 167, 0.0, 0.0, 0.0, 1.0, 55706 / 65536.0, 1.0, 0.0, 0.5, 0.5, pvl_curve, None, False, (0, 18, 36, 54, 72, 90, 110, 130, 150, 167)),
            (0, 367, 0, 80.0, -40.0, 0.0, 1.0, 1.0, 1.0, 1.0, 0.0, 0.0, pvl_curve, None, False, (0, 40, 80, 120, 160, 200, 240, 280, 320, 367)),
            (0, 200, 0, 80.0, -40.0, 0.0, 1.0, 1.0, 1.0, 1.0, 0.0, 0.0, pvl_curve, None, False, (0, 22, 44, 66, 88, 110, 132, 155, 178, 200)),
            (0, 367, 167, 0.0, 28.0, 0.0, 1.0, 1.0, 0.0, 1.0, 0.0, 0.0, pvl_curve, None, False, (0, 20, 40, 80, 120, 167, 220, 280, 330, 367)),
            (0, 783, 333, 0.0, 0.0, 0.0, 61604 / 65536.0, 1.0, 0.0, 1.0, 0.5, 0.5, pvl_curve, dop_curve, False, (0, 40, 80, 167, 250, 333, 450, 580, 700, 783)),
            (0, 333, 333, 0.0, 0.0, 0.0, 69468 / 65536.0, 1.0, 0.0, 1.0, 0.5, 0.5, drill_out_curve, dop_curve, False, (0, 33, 66, 100, 133, 167, 200, 240, 290, 333)),
            (0, 100, 100, 0.0, 0.0, 0.0, 1.0, 68157 / 65536.0, 1.0, 0.0, 0.5, 0.5, pvl_curve, dop_curve, False, (0, 10, 20, 30, 40, 50, 60, 75, 90, 100)),
            (0, 100, 100, 0.0, 0.0, 0.0, 1.0, 62915 / 65536.0, 1.0, 0.0, 0.5, 0.5, pvl_curve, dop_curve, False, (0, 10, 20, 30, 40, 50, 60, 75, 90, 100)),
            (150, 300, 0, 0.0, 140.0, 0.0, 1.0, 1.0, 0.0, 1.0, 0.0, 0.0, pvl_curve, None, False, (0, 75, 150, 180, 210, 250, 300, 350, 400, 450)),
            (0, 0, 150, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0, nav_out_curve, nav_out_curve, False, (0, 15, 30, 45, 60, 75, 95, 115, 135, 150)),
            (150, 0, 300, 0.0, 0.0, 0.0, 1.0, 1.0, 0.0, 1.0, 0.0, 0.0, pvl_curve, pvl_curve, False, (0, 75, 150, 180, 210, 250, 300, 350, 400, 450)),
            (0, 150, 0, 0.0, 0.0, 140.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0, nav_out_curve, None, True, (0, 15, 30, 45, 60, 75, 95, 115, 135, 150)),
        ]
        seen_pairs = set()
        for line in res.stdout.splitlines():
            if line.startswith("TRANS "):
                toks = [int(x) for x in line.split()[1:]]
                ki, dt, gx, gy, gsc, gop, gox, goy = toks
                seen_pairs.add((ki, dt))
                delay_ms, md, od, fx, fy, ty, fs, ts, fo, to, ox, oy, mcurve, ocurve, disc_op, _times = specs[ki]
                if dt < delay_ms:
                    wx, wy, wsc, wop = fx, fy, fs, fo
                else:
                    eff = dt - delay_ms
                    if md == 0 or eff >= md:
                        wx, wy, wsc = 0.0, ty, ts
                    else:
                        p = self._exact_bezier(*mcurve, eff / float(md))
                        wx = fx + (0.0 - fx) * p
                        wy = fy + (ty - fy) * p
                        wsc = fs + (ts - fs) * p
                    if disc_op:
                        wop = to if eff >= max(md, od) else fo
                    elif od == 0 or eff >= od:
                        wop = to
                    elif ocurve is not None:
                        op_p = self._exact_bezier(*ocurve, eff / float(od))
                        wop = fo + (to - fo) * op_p
                    else:
                        wop = fo + (to - fo) * (eff / float(od))
                # Q30 spline interpolation must agree with source-precision double oracle within 1 raw 16.16 unit on all channels.
                self.assertLessEqual(abs(gx - round(wx * 65536.0)), 1, f"TRANS ki={ki} dt={dt} x got={gx} want={round(wx * 65536.0)}")
                self.assertLessEqual(abs(gy - round(wy * 65536.0)), 1, f"TRANS ki={ki} dt={dt} y got={gy} want={round(wy * 65536.0)}")
                self.assertLessEqual(abs(gsc - round(wsc * 65536.0)), 1, f"TRANS ki={ki} dt={dt} scale got={gsc} want={round(wsc * 65536.0)}")
                self.assertLessEqual(abs(gop - round(wop * 65536.0)), 1, f"TRANS ki={ki} dt={dt} opacity got={gop} want={round(wop * 65536.0)}")
                self.assertEqual(gox, round(ox * 65536.0))
                self.assertEqual(goy, round(oy * 65536.0))
        expected_pairs = {(ki, dt) for ki, sp in enumerate(specs) for dt in sp[15]}
        self.assertEqual(seen_pairs, expected_pairs)

        # Verify template compiler accepts both explicit TransitionCollection and direct property-element syntaxes,
        # preserves distinct values/scopes on duplicate kinds, inventories the pinned corpus, and refuses invalid forms with exact file:line.
        sys.path.insert(0, str(ROOT / "tools" / "winui"))
        import templates as tpl_mod
        good_xaml = (
            '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"'
            ' xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">\n'
            '  <Style x:Key="TransStyle" TargetType="ListView">\n'
            '    <Setter Property="Template">\n'
            '      <Setter.Value>\n'
            '        <ControlTemplate TargetType="ListView">\n'
            '          <Grid>\n'
            '            <Grid.Transitions>\n'
            '              <EntranceThemeTransition FromHorizontalOffset="80" IsStaggeringEnabled="False" />\n'
            '              <NavigationThemeTransition>\n'
            '                <NavigationThemeTransition.DefaultNavigationTransitionInfo>\n'
            '                  <DrillInNavigationTransitionInfo />\n'
            '                </NavigationThemeTransition.DefaultNavigationTransitionInfo>\n'
            '              </NavigationThemeTransition>\n'
            '            </Grid.Transitions>\n'
            '            <Grid.ChildrenTransitions>\n'
            '              <TransitionCollection>\n'
            '                <EntranceThemeTransition FromHorizontalOffset="20" IsStaggeringEnabled="True" />\n'
            '                <RepositionThemeTransition IsStaggeringEnabled="False" />\n'
            '              </TransitionCollection>\n'
            '            </Grid.ChildrenTransitions>\n'
            '            <Border>\n'
            '              <Border.Transitions>\n'
            '                <PopupThemeTransition FromVerticalOffset="32" />\n'
            '                <ContentThemeTransition HorizontalOffset="24" VerticalOffset="0" />\n'
            '              </Border.Transitions>\n'
            '            </Border>\n'
            '          </Grid>\n'
            '        </ControlTemplate>\n'
            '      </Setter.Value>\n'
            '    </Setter>\n'
            '    <Setter Property="ItemContainerTransitions">\n'
            '      <Setter.Value>\n'
            '        <TransitionCollection>\n'
            '          <AddDeleteThemeTransition />\n'
            '          <ReorderThemeTransition />\n'
            '        </TransitionCollection>\n'
            '      </Setter.Value>\n'
            '    </Setter>\n'
            '  </Style>\n'
            '</ResourceDictionary>\n'
        )
        doc = tpl_mod.parse_xaml(good_xaml, "good_trans.xaml")
        comp = tpl_mod.Compiler()
        comp.compile_style(doc.children[0], enum_id="ASTRA_TPL_TRANS")
        tpl_mod.verify_fully_consumed(doc.children[0])
        ent_elems = [e for e in comp.elements if e["kind"] == "ASTRA_ELEM_ENTRANCE_THEME_TRANSITION"]
        self.assertEqual(len(ent_elems), 2)
        ent_props = [
            {comp.props[e["prop_start"] + p]["name"]: comp.props[e["prop_start"] + p]["value"] for p in range(e["prop_count"])}
            for e in ent_elems
        ]
        self.assertEqual(ent_props[0]["TransitionScope"]["text"], "Self")
        self.assertEqual(ent_props[0]["FromHorizontalOffset"]["a"], 80 * 65536)
        self.assertEqual(ent_props[0]["IsStaggeringEnabled"]["a"], 0)
        self.assertEqual(ent_props[1]["TransitionScope"]["text"], "Children")
        self.assertEqual(ent_props[1]["FromHorizontalOffset"]["a"], 20 * 65536)
        self.assertEqual(ent_props[1]["IsStaggeringEnabled"]["a"], 1)

        bad_cases = [
            ("unknown transition", good_xaml.replace("<ReorderThemeTransition />", "<BogusThemeTransition />"), "<BogusThemeTransition />"),
            ("non-transition in TransitionCollection", good_xaml.replace("<AddDeleteThemeTransition />", "<Border />"), "<Border />"),
            ("bad bool", good_xaml.replace('IsStaggeringEnabled="False"', 'IsStaggeringEnabled="maybe"', 1), 'IsStaggeringEnabled="maybe"'),
            ("overflow offset", good_xaml.replace('FromHorizontalOffset="80"', 'FromHorizontalOffset="40000"'), 'FromHorizontalOffset="40000"'),
            ("unsupported Slide nav info", good_xaml.replace("<DrillInNavigationTransitionInfo />", "<SlideNavigationTransitionInfo />"), "<SlideNavigationTransitionInfo />"),
            ("non-transition in direct property element", good_xaml.replace('<PopupThemeTransition FromVerticalOffset="32" />', "<Border />"), "<Border />"),
            ("invalid ItemContainerTransitions on Grid", good_xaml.replace("<Grid.ChildrenTransitions>", "<Grid.ItemContainerTransitions>").replace("</Grid.ChildrenTransitions>", "</Grid.ItemContainerTransitions>"), "<Grid.ItemContainerTransitions>"),
            ("invalid child inside EntranceThemeTransition", good_xaml.replace('<EntranceThemeTransition FromHorizontalOffset="80" IsStaggeringEnabled="False" />', '<EntranceThemeTransition FromHorizontalOffset="80" IsStaggeringEnabled="False"><Border /></EntranceThemeTransition>'), '<EntranceThemeTransition FromHorizontalOffset="80" IsStaggeringEnabled="False"><Border />'),
        ]
        for label, bx, needle in bad_cases:
            want_ln = next(i + 1 for i, ln in enumerate(bx.splitlines()) if needle in ln and (needle != "<Border />" or i > 20 or "TransitionCollection" in bx.splitlines()[i - 1]))
            bad_doc = tpl_mod.parse_xaml(bx, "bad_trans.xaml")
            bad_comp = tpl_mod.Compiler()
            with self.assertRaises(tpl_mod.TemplateError, msg=label) as ctx:
                bad_comp.compile_style(bad_doc.children[0], enum_id="ASTRA_TPL_BAD_TRANS")
            self.assertIn(f"bad_trans.xaml:{want_ln}:", str(ctx.exception), label)

        winui_cache = Path.home() / ".cache/astra-sdk/winui"
        self.assertTrue(
            (winui_cache / ".git").exists(),
            f"missing pinned WinUI checkout at {winui_cache}; run tools/winui/fetch.py first",
        )
        inv = tpl_mod.validate_corpus_transitions(winui_cache)
        self.assertEqual(len(inv), 12)
        self.assertEqual(
            {t for _rel, _ln, t in inv},
            {"AddDeleteThemeTransition", "ContentThemeTransition", "EntranceThemeTransition", "ReorderThemeTransition"},
        )
        # Cross-check exact per-track RegisterSplineKeyFrame bindings in pinned ThemeTransitions.cpp
        # so SDK and C# reference cannot swap scale vs opacity curves or share a wrong mapping.
        tt_src = subprocess.run(
            ["git", "-C", str(winui_cache), "show", f"{tpl_mod.PIN['commit']}:dxaml/phone/lib/ThemeTransitions.cpp"],
            capture_output=True, text=True, check=True,
        ).stdout
        drill_idx = tt_src.index("DrillInNavigationTransitionInfo::CreateStoryboards(")
        ent_idx = tt_src.index("EntranceNavigationTransitionInfo::CreateStoryboards(")
        drill_body = tt_src[drill_idx:ent_idx]
        ent_body = tt_src[ent_idx:ent_idx + 4500]
        # DrillIn BackNavigatingTo binds scaleCurveControlPoint1=(0.12,0.0) to spScaleXAnimation/spScaleYAnimation
        # and opacityCurveControlPoint1=(0.17,0.17) to spOpacityAnimation.
        back_to_idx = drill_body.index("NavigationTrigger_BackNavigatingTo")
        back_to_body = drill_body[back_to_idx:back_to_idx + 4500]
        for needle in (
            "scaleCurveControlPoint1 = { 0.12f, 0.0f }",
            "opacityCurveControlPoint1 = { 0.17f, 0.17f }",
            "RegisterSplineKeyFrame(spScaleXAnimation.Get(), 1.0, DrillInNavigationTransitionInfo::s_BackNavigatingToScaleDuration, scaleCurveControlPoint1, scaleCurveControlPoint2)",
            "RegisterSplineKeyFrame(spOpacityAnimation.Get(), 1.0, DrillInNavigationTransitionInfo::s_BackNavigatingToOpacityDuration, opacityCurveControlPoint1, opacityCurveControlPoint2)",
        ):
            self.assertIn(needle, back_to_body, f"DrillIn BackNavigatingTo missing {needle!r}")
        # EntranceNavigationTransitionInfo binds outControlPoint1/2 to spOpacityAnimation on NavigatingAway
        # and inControlPoint1/2 to spTranslateYAnimation on NavigatingTo.
        for needle in (
            "translationOffset = 140",
            "inControlPoint1 = { 0.1f, 0.9f }",
            "inControlPoint2 = { 0.2f, 1.0f }",
            "outControlPoint1 = { 0.7f, 0.0f }",
            "outControlPoint2 = { 1.0f, .5f }",
            "outDuration = 150",
            "inDuration = 300",
            "RegisterSplineKeyFrame(spOpacityAnimation.Get(), 0.0, outDuration, outControlPoint1, outControlPoint2)",
        ):
            self.assertIn(needle, ent_body, f"EntranceNavigationTransitionInfo missing {needle!r}")

    def test_drawing_speed_budgets_parity_and_scroll(self):
        exe = BUILD / "test" / "bench.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        p = subprocess.run([str(exe), "--verify-parity"], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn("PARITY: OK", p.stdout)
        sc = subprocess.run([str(exe), "--verify-scroll"], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(sc.returncode, 0, sc.stdout + sc.stderr)
        self.assertIn("SCROLL: OK", sc.stdout)

        # Verify tools/bench.py --check passes against tests/budgets.json.
        b_ok = subprocess.run(
            [sys.executable, str(ROOT / "tools/bench.py"), "--exe", str(exe), "--check"],
            capture_output=True, text=True, stdin=subprocess.DEVNULL,
        )
        self.assertEqual(b_ok.returncode, 0, b_ok.stdout + b_ok.stderr)
        for scene in ("fill", "rounded", "shadow", "layers", "buttons_100"):
            self.assertIn(scene, b_ok.stdout)

        # Verify a planted slow path inside a measured scene fails against unchanged tests/budgets.json.
        b_slow = subprocess.run(
            [sys.executable, str(ROOT / "tools/bench.py"), "--exe", str(exe), "--check", "--plant-slow", "fill"],
            capture_output=True, text=True, stdin=subprocess.DEVNULL,
        )
        self.assertNotEqual(b_slow.returncode, 0, "planted slow fill unexpectedly passed budget check")
        self.assertIn("FAIL: fill:", b_slow.stderr)
        self.assertIn("cyc/px > budget", b_slow.stderr)

        # Verify tools/bench.py --check enforces the explicit MAX_OUTLIER_TRIALS=4 boundary:
        # 4 slow trials out of 21 pass; 5 slow trials ([10, 14, 10, 10]*5 + [10]), drifting, and bimodal over-budget fail.
        with tempfile.TemporaryDirectory() as td:
            fake = Path(td) / ("fake_bench.bat" if os.name == "nt" else "fake_bench.sh")
            lines = []
            for s in ("fill", "rounded", "shadow", "layers", "buttons_100"):
                for t in range(21):
                    if s == "rounded":
                        # Drift-only rejection: every trial is within 4% of full median (10.0),
                        # while half-to-half median drift is 8% (> 5%).
                        cyc = 960000 if t < 10 else (1000000 if t == 10 else 1040000)
                    elif s == "fill":
                        cyc = 2000000 if t < 3 else 4000000  # bimodal over-budget (median 40 > 25)
                    elif s == "shadow":
                        cyc = 1400000 if (t < 20 and t % 4 == 1) else 1000000  # 5 slow trials (MAX_OUTLIER_TRIALS + 1)
                    elif s == "layers":
                        cyc = 1000000 if (t % 2 == 0) else 3000000  # 10 slow trials
                    else:
                        cyc = 1400000 if t in (1, 5, 9, 13) else 1000000  # 4 slow trials (exact MAX_OUTLIER_TRIALS)
                    lines.append(f"SCENE {s} {t} {cyc} 100000 {cyc // 100}")
            if os.name == "nt":
                fake.write_text("@echo off\r\n" + "\r\n".join(f"echo {l}" for l in lines) + "\r\n", encoding="utf-8")
            else:
                fake.write_text("#!/bin/sh\n" + "\n".join(f"echo '{l}'" for l in lines) + "\n", encoding="utf-8")
                fake.chmod(0o755)
            b_uns = subprocess.run(
                [sys.executable, str(ROOT / "tools/bench.py"), "--exe", str(fake), "--check"],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertNotEqual(b_uns.returncode, 0, "unstable/bimodal measurement unexpectedly passed --check")
            self.assertIn("FAIL: rounded: unstable spread 8.00%", b_uns.stderr)
            self.assertIn("FAIL: shadow: unstable spread", b_uns.stderr)
            self.assertIn("FAIL: layers: unstable spread", b_uns.stderr)
            self.assertIn("FAIL: fill: 40.000 cyc/px > budget 25.000", b_uns.stderr)
            self.assertNotIn("FAIL: buttons_100:", b_uns.stderr)

            # Malformed budgets JSON (e.g. {"scenes": []}) must fail cleanly with filename, never AttributeError.
            bad_b = Path(td) / "bad_budgets.json"
            bad_b.write_text('{"scenes": []}\n', encoding="utf-8")
            b_mal = subprocess.run(
                [sys.executable, str(ROOT / "tools/bench.py"), "--exe", str(fake), "--check", "--budgets", str(bad_b)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertNotEqual(b_mal.returncode, 0)
            self.assertIn("bad_budgets.json", b_mal.stderr)
            self.assertNotIn("Traceback", b_mal.stderr)

            # Explicit ASTRA_BUILD must be authoritative and never fall back to build/linux/test/bench.exe.
            empty_build = Path(td) / "empty_build"
            empty_build.mkdir()
            env_empty = {**os.environ, "ASTRA_BUILD": str(empty_build)}
            b_env = subprocess.run(
                [sys.executable, str(ROOT / "tools/bench.py"), "--check"],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, env=env_empty,
            )
            self.assertNotEqual(b_env.returncode, 0, "ASTRA_BUILD fell back to default build/ bench.exe")
            self.assertIn("ASTRA_BUILD", b_env.stderr)

        # Verify parts.json names ui/simd/draw_sse2.c as optional (not in portable sources).
        parts_doc = json.loads((ROOT / "parts.json").read_text(encoding="utf-8"))
        ui_part = next(p for p in parts_doc["parts"] if p["name"] == "ui")
        self.assertIn("ui/simd/draw_sse2.c", ui_part.get("optional", []))
        self.assertNotIn("ui/simd/draw_sse2.c", ui_part.get("sources", []))

    def test_shadows_and_materials_cache_and_fallbacks(self):
        exe = BUILD / "test" / "test-shadow-material.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test_shadow_material: ALL PASSED", res.stdout)

    def test_six_elevation_shadows_match_a_double_precision_gaussian(self):
        """D01 T01 s12: every pixel on the four centre lines leaving a caster, at Translation.Z 2, 4, 8, 16, 32 and
        128, at 100% and 200%, in Light and Dark, is within 3 of 255 of WinUI's drop-shadow pipeline computed in
        double precision: the pinned DropShadowRecipe; per layer a 64 DIP square inset by one pixel, offset down,
        blurred by a Gaussian of standard deviation (radius + 1) / 3 on a surface padded by the recipe insets
        (pinned HWCompNodeWinRT.cpp CreateDropShadowVisual and MakeDropShadow); ambient under directional; a nine-grid
        stretch to the element plus insets with bilinear sampling; the element inset by one pixel cut out. The live
        test test_live_theme_shadow_elevations_match_sdk holds the same pixels against real WinUI."""
        import math

        exe = BUILD / "test" / "test-shadow-material.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")

        def recipe(z, dark):
            elev = min(64.0, z / 2)
            if elev < 2:
                amb_r, amb_dy, a8, d8 = 2.0, 0.0, 0, 0
            elif elev <= 16:
                op_d = min(elev / 100 + 0.06, 0.14) if not dark else 0.26
                amb_r, amb_dy, a8, d8 = 2.0, 0.0, 0, int(op_d * 255)
            else:
                op_a, op_d = (0.37, 0.37) if dark else (0.15, 0.19)
                amb_r, amb_dy, a8, d8 = elev / 3, 2.0, int(op_a * 255), int(op_d * 255)
            dir_r, dir_dy = elev, elev / 2
            ins = (math.ceil(max(amb_r, dir_r)), math.ceil(max(amb_r - amb_dy, dir_r - dir_dy)),
                   math.ceil(max(amb_r, dir_r)), math.ceil(max(amb_r + amb_dy, dir_r + dir_dy)))
            return ins, [(a8, amb_r, amb_dy), (d8, dir_r, dir_dy)]

        def gauss_box(sigma, lo, hi, at):
            # Fraction of a unit Gaussian around pixel centre `at` that falls on the box [lo, hi), sampled per pixel.
            if sigma <= 0:
                return 1.0 if lo <= at < hi else 0.0
            reach = int(math.ceil(6 * sigma))
            ws = [math.exp(-k * k / (2 * sigma * sigma)) for k in range(-reach, reach + 1)]
            total = sum(ws)
            return sum(w for k, w in zip(range(-reach, reach + 1), ws) if lo <= at - k < hi) / total

        def nine(d, dest, src, lo, hi):
            if dest <= lo + hi or src <= lo + hi:
                return d * src / dest
            if d < lo:
                return d
            if d >= dest - hi:
                return d - (dest - hi) + (src - hi)
            return lo + (d - lo) * (src - lo - hi) / (dest - lo - hi)

        worst = 0.0
        for z in (2, 4, 8, 16, 32, 128):
            for pct in (100, 200):
                for dark in (0, 1):
                    res = subprocess.run([str(exe), "--shadow-dump", str(z), str(pct), str(dark)],
                                         capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=120)
                    self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                    lines = {ln.split()[0]: [int(v) for v in ln.split()[1:]] for ln in res.stdout.splitlines() if ln}
                    w, h, x0, y0, x1, y1, ok = lines["size"]
                    self.assertEqual(ok, 1)
                    ground = 0x20 if dark else 0xF3
                    sc = pct / 100
                    ins_dip, layers = recipe(z, dark)
                    L, T, R, B = (math.ceil(v * sc) for v in ins_dip)
                    side = max(round(64 * sc), 4)
                    sw, sh = side + L + R, side + T + B
                    srcs = []
                    for a8, rad, dy in layers:
                        if not a8:
                            continue
                        sigma = (rad + 1) * sc / 3
                        dyp = dy * sc
                        col = [gauss_box(sigma, L + 1, L + side - 1, x + 0.5 - 0.5) for x in range(sw)]
                        row = [gauss_box(sigma, T + 1 + dyp, T + side - 1 + dyp, y + 0.5 - 0.5) for y in range(sh)]
                        srcs.append((a8, col, row))
                    dw, dh = (x1 - x0) + L + R, (y1 - y0) + T + B
                    ox, oy = x0 - L, y0 - T

                    def sample(vals, n, f):
                        f -= 0.5
                        i = math.floor(f)
                        a = f - i
                        get = lambda k: vals[k] if 0 <= k < n else 0.0
                        return get(i) * (1 - a) + get(i + 1) * a

                    def want(x, y):
                        lx, ly = x - ox + 0.5, y - oy + 0.5
                        if not (0 <= lx < dw and 0 <= ly < dh):
                            return float(ground)
                        if x0 + 1 <= x < x1 - 1 and y0 + 1 <= y < y1 - 1:
                            return float(ground)
                        sx, sy = nine(lx, dw, sw, L + 1, R + 1), nine(ly, dh, sh, T + 1, B + 1)
                        keep = 1.0
                        for a8, col, row in srcs:
                            keep *= 1 - (a8 / 255) * sample(col, sw, sx) * sample(row, sh, sy)
                        return ground * keep

                    paths = {
                        "right": [(x, y0 + (y1 - y0) // 2) for x in range(x1, w)],
                        "left": [(x, y0 + (y1 - y0) // 2) for x in range(x0 - 1, -1, -1)],
                        "bottom": [(x0 + (x1 - x0) // 2, y) for y in range(y1, h)],
                        "top": [(x0 + (x1 - x0) // 2, y) for y in range(y0 - 1, -1, -1)],
                    }
                    for name, pts in paths.items():
                        got = lines[name]
                        self.assertEqual(len(got), len(pts), name)
                        for (x, y), g in zip(pts, got):
                            exp = want(x, y)
                            err = abs(g - exp)
                            worst = max(worst, err)
                            self.assertLessEqual(
                                err, 3.0,
                                f"Z={z} {pct}% {'Dark' if dark else 'Light'} {name} pixel ({x},{y}): "
                                f"got {g}, WinUI pipeline model {exp:.2f}")
        self.assertLess(worst, 3.0)

    def test_bundled_fonts_lookup_host_and_type_ramp(self):
        """D01 T02 s1: bundled Selawik/Cascadia Code hash verification, 200-request DirectWrite matching,
        Windows host lookup + Selawik fallback, every-prefix damage refusal, and WinUI 3 type ramp."""
        import re
        import shutil
        import sys
        sys.path.insert(0, str(ROOT / "tools"))
        import bootstrap

        # 1. Bundled fonts/ and licenses/ hash verification + tamper refusal.
        n_verified = bootstrap.verify_bundled_fonts(ROOT)
        self.assertEqual(n_verified, 10)
        with tempfile.TemporaryDirectory() as td:
            td_p = Path(td)
            shutil.copytree(ROOT / "fonts", td_p / "fonts")
            shutil.copytree(ROOT / "licenses", td_p / "licenses")
            self.assertEqual(bootstrap.verify_bundled_fonts(td_p), 10)
            # Tamper one byte of a bundled font and confirm bootstrap refuses it.
            tampered = td_p / "fonts" / "selawk.ttf"
            raw = bytearray(tampered.read_bytes())
            raw[0] ^= 0xFF
            tampered.write_bytes(bytes(raw))
            with self.assertRaises(ValueError):
                bootstrap.verify_bundled_fonts(td_p)
            # Removing the entire fonts/ directory must fail with the missing-manifest diagnostic.
            shutil.rmtree(td_p / "fonts")
            with self.assertRaisesRegex(ValueError, "missing bundled font manifest"):
                bootstrap.verify_bundled_fonts(td_p)
            (td_p / "tools").mkdir()
            shutil.copy2(ROOT / "tools" / "bootstrap.py", td_p / "tools" / "bootstrap.py")
            shutil.copy2(ROOT / "toolchain.json", td_p / "toolchain.json")
            br = subprocess.run(
                [sys.executable, "-B", str(td_p / "tools" / "bootstrap.py"), "--verify-fonts"],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertNotEqual(br.returncode, 0, "bootstrap --verify-fonts accepted missing fonts/ dir")
            self.assertIn("missing bundled font manifest", br.stderr)

        exe = BUILD / "test" / "test-fontset.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")

        def win_path(p: Path) -> str:
            if os.name == "nt":
                return str(p)
            return subprocess.run(["wslpath", "-w", str(p)], capture_output=True, text=True, check=True).stdout.strip()

        w_fonts = win_path(ROOT / "fonts")

        # 2. 200 (family, weight, stretch, slope) requests match Windows DirectWrite/WPF 200/200.
        bundled_files = [
            "selawk.ttf", "selawkb.ttf", "selawkl.ttf", "selawksb.ttf", "selawksl.ttf",
            "CascadiaCode-Regular.ttf", "CascadiaCode-Italic.ttf", "CascadiaCode-SemiBold.ttf",
            "CascadiaCode-Bold.ttf", "CascadiaCode-BoldItalic.ttf",
        ]
        m_res = subprocess.run(
            [str(exe), "--dump-matches", w_fonts],
            capture_output=True, text=True, stdin=subprocess.DEVNULL,
        )
        self.assertEqual(m_res.returncode, 0, m_res.stdout + m_res.stderr)
        reqs = []
        for line in m_res.stdout.splitlines():
            mm = re.match(r'^MATCH (\d+) "([^"]+)" (\d+) (\d+) (\d+) -> (\d+) (\d+) (\d+) (\d+) (\d+)$', line)
            if mm:
                reqs.append((
                    int(mm.group(1)), mm.group(2), int(mm.group(3)), int(mm.group(4)), int(mm.group(5)),
                    bundled_files[int(mm.group(7))],
                ))
        self.assertEqual(len(reqs), 200)

        pwsh = "powershell.exe" if os.name != "nt" else "powershell"
        ps = (
            'Add-Type -AssemblyName PresentationCore\n'
            f'$uri = New-Object System.Uri ((Get-Item "{w_fonts}").FullName + "\\")\n'
            '$fams = @{\n'
            '    "Selawik" = New-Object System.Windows.Media.FontFamily ($uri, "./#Selawik");\n'
            '    "Cascadia Code" = New-Object System.Windows.Media.FontFamily ($uri, "./#Cascadia Code");\n'
            '}\n'
            '$styles = @([System.Windows.FontStyles]::Normal, [System.Windows.FontStyles]::Oblique, [System.Windows.FontStyles]::Italic)\n'
            '$weights = @(100,200,300,350,400,500,600,700,800,900)\n'
            '$stretches = @(1,3,5,7,9)\n'
            '$idx = 0\n'
            'foreach ($fam in @("Selawik","Cascadia Code")) {\n'
            '  for ($wi = 0; $wi -lt 10; $wi++) {\n'
            '    $w = $weights[$wi]\n'
            '    foreach ($s in $stretches) {\n'
            '      for ($pi = 0; $pi -lt 2; $pi++) {\n'
            '        $p = if ($pi -eq 0) { 0 } elseif (($wi % 2) -eq 1) { 1 } else { 2 }\n'
            '        $tf = New-Object System.Windows.Media.Typeface ($fams[$fam], $styles[$p], [System.Windows.FontWeight]::FromOpenTypeWeight($w), [System.Windows.FontStretch]::FromOpenTypeStretch($s))\n'
            '        $gt = $null\n'
            '        if ($tf.TryGetGlyphTypeface([ref]$gt)) {\n'
            '          Write-Output ("DW " + $idx + " " + [System.IO.Path]::GetFileName($gt.FontUri.LocalPath))\n'
            '        }\n'
            '        $idx++\n'
            '      }\n'
            '    }\n'
            '  }\n'
            '}\n'
        )
        dw_res = subprocess.run([pwsh, "-NoProfile", "-NonInteractive", "-Command", ps], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(dw_res.returncode, 0, dw_res.stdout + dw_res.stderr)
        dw_map = {}
        for line in dw_res.stdout.splitlines():
            parts = line.split()
            if len(parts) == 3 and parts[0] == "DW":
                dw_map[int(parts[1])] = parts[2]
        self.assertEqual(len(dw_map), 200)
        for idx, fam, w, s, p, sdk_file in reqs:
            self.assertEqual(
                sdk_file.lower(), dw_map[idx].lower(),
                f"req #{idx} ({fam} w={w} s={s} slope={p}): sdk={sdk_file} != DirectWrite={dw_map[idx]}",
            )

        # 3. Host lookup: Segoe UI Variable, TTC face-index > 0 (Cambria Math), localized UTF-8 (MS Gothic JP),
        #    deterministic absence fallback to Selawik, and mixed-dir renamed target (non-first file).
        with tempfile.TemporaryDirectory() as empty_td, tempfile.TemporaryDirectory() as mixed_td:
            mixed_p = Path(mixed_td)
            shutil.copy2(ROOT / "fonts" / "CascadiaCode-Regular.ttf", mixed_p / "00_aaa_other.ttf")
            shutil.copy2(ROOT / "fonts" / "selawk.ttf", mixed_p / "zz_renamed_target.ttf")
            h_res = subprocess.run(
                [str(exe), "--check-host", w_fonts, win_path(Path(empty_td)), win_path(mixed_p)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(h_res.returncode, 0, h_res.stdout + h_res.stderr)
            self.assertIn("HOST_FALLBACK=OK", h_res.stdout)
            win_fonts = Path(r"C:\Windows\Fonts") if os.name == "nt" else Path("/mnt/c/Windows/Fonts")
            if (win_fonts / "SegUIVar.ttf").is_file():
                self.assertIn("HOST_SEGOE_VAR=FOUND", h_res.stdout)
            if (win_fonts / "cambria.ttc").is_file():
                self.assertIn("HOST_CAMBRIA_MATH=FOUND", h_res.stdout)
            if (win_fonts / "msgothic.ttc").is_file():
                self.assertIn("HOST_MSGOTHIC_JP=FOUND", h_res.stdout)

        # 3b. Competing-width faces (Condensed=3 vs Expanded=7) compared directly against Windows DirectWrite/WPF.
        with tempfile.TemporaryDirectory() as w_td:
            w_p = Path(w_td)
            base_ttf = (ROOT / "fonts" / "selawk.ttf").read_bytes()
            def patch_width(raw: bytes, width_class: int) -> bytes:
                b = bytearray(raw)
                nt = (b[4] << 8) | b[5]
                for ti in range(nt):
                    off = 12 + ti * 16
                    if b[off:off+4] == b"OS/2":
                        ooff = int.from_bytes(b[off+8:off+12], "big")
                        b[ooff+6] = 0
                        b[ooff+7] = width_class
                return bytes(b)
            (w_p / "selawk_exp.ttf").write_bytes(patch_width(base_ttf, 7))
            (w_p / "selawk_cond.ttf").write_bytes(patch_width(base_ttf, 3))
            w_dir_win = win_path(w_p)
            wm_res = subprocess.run(
                [str(exe), "--check-width-dir", w_dir_win],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(wm_res.returncode, 0, wm_res.stdout + wm_res.stderr)
            sdk_w = {}
            for line in wm_res.stdout.splitlines():
                parts = line.split()
                if len(parts) == 3 and parts[0] == "WMATCH":
                    sdk_w[int(parts[1])] = int(parts[2])
            self.assertEqual(len(sdk_w), 9)
            ps_w = (
                'Add-Type -AssemblyName PresentationCore\n'
                f'$uri = New-Object System.Uri ((Get-Item "{w_dir_win}").FullName + "\\")\n'
                '$fam = New-Object System.Windows.Media.FontFamily ($uri, "./#Selawik")\n'
                'for ($s = 1; $s -le 9; $s++) {\n'
                '  $tf = New-Object System.Windows.Media.Typeface ($fam, [System.Windows.FontStyles]::Normal, [System.Windows.FontWeights]::Normal, [System.Windows.FontStretch]::FromOpenTypeStretch($s))\n'
                '  $gt = $null\n'
                '  if ($tf.TryGetGlyphTypeface([ref]$gt)) { Write-Output ("DWW " + $s + " " + $gt.Stretch.ToOpenTypeStretch()) }\n'
                '}\n'
            )
            dww_res = subprocess.run([pwsh, "-NoProfile", "-NonInteractive", "-Command", ps_w], capture_output=True, text=True, stdin=subprocess.DEVNULL)
            self.assertEqual(dww_res.returncode, 0, dww_res.stdout + dww_res.stderr)
            dw_w = {}
            for line in dww_res.stdout.splitlines():
                parts = line.split()
                if len(parts) == 3 and parts[0] == "DWW":
                    dw_w[int(parts[1])] = int(parts[2])
            self.assertEqual(sdk_w, dw_w, f"competing-width mismatch: sdk={sdk_w} != DirectWrite={dw_w}")

        # 3c. Unconditional controlled WINDIR (empty) + LOCALAPPDATA (per-user Fonts) child process test
        #     using a synthetic 2-face TTC built from bundled CascadiaCode-Regular (face 0) + Selawik (face 1).
        def build_two_face_ttc(ttf0: bytes, ttf1: bytes) -> bytes:
            import struct
            def parse_tables(raw: bytes):
                sfnt_ver, nt, sr, es, rsh = struct.unpack_from(">IHHHH", raw, 0)
                tabs = []
                for i in range(nt):
                    tag, csum, off, ln = struct.unpack_from(">4sIII", raw, 12 + i * 16)
                    tabs.append((tag, csum, raw[off:off+ln]))
                return (sfnt_ver, nt, sr, es, rsh), tabs
            h0, t0 = parse_tables(ttf0)
            h1, t1 = parse_tables(ttf1)
            dir0_off = 20  # 12-byte TTC header + 2 * 4-byte offsets
            dir1_off = dir0_off + 12 + len(t0) * 16
            data_off = dir1_off + 12 + len(t1) * 16
            out = bytearray()
            out += struct.pack(">4sIIII", b"ttcf", 0x00010000, 2, dir0_off, dir1_off)
            body = bytearray()
            for hdr, tabs in ((h0, t0), (h1, t1)):
                out += struct.pack(">IHHHH", *hdr)
                for tag, csum, payload in tabs:
                    while (data_off + len(body)) % 4 != 0:
                        body.append(0)
                    off = data_off + len(body)
                    out += struct.pack(">4sIII", tag, csum, off, len(payload))
                    body += payload
            out += body
            return bytes(out)

        with tempfile.TemporaryDirectory() as env_td:
            env_p = Path(env_td)
            sys_dir = env_p / "sys"
            (sys_dir / "Fonts").mkdir(parents=True)
            user_dir = env_p / "user"
            user_fonts = user_dir / "Microsoft" / "Windows" / "Fonts"
            user_fonts.mkdir(parents=True)
            synth_ttc = build_two_face_ttc(
                (ROOT / "fonts" / "CascadiaCode-Regular.ttf").read_bytes(),
                (ROOT / "fonts" / "selawk.ttf").read_bytes(),
            )
            (user_fonts / "user_only.ttc").write_bytes(synth_ttc)
            child_env = os.environ.copy()
            child_env["WINDIR"] = win_path(sys_dir)
            child_env["LOCALAPPDATA"] = win_path(user_dir)
            if os.name != "nt":
                prev_wslenv = child_env.get("WSLENV", "")
                extra_wsl = "WINDIR:LOCALAPPDATA"
                child_env["WSLENV"] = f"{prev_wslenv}:{extra_wsl}" if prev_wslenv else extra_wsl
            eh_res = subprocess.run(
                [str(exe), "--check-env-host", "Selawik", "1"],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, env=child_env,
            )
            self.assertEqual(eh_res.returncode, 0, eh_res.stdout + eh_res.stderr)
            self.assertIn("ENV_HOST=OK", eh_res.stdout)

        # 3d. Deterministic MacRoman accented family ("Café") and >200-byte shared-prefix family regression.
        def build_ttf_with_name(base_raw: bytes, records: list[tuple[int, int, int, int, bytes]]) -> bytes:
            import struct
            sfnt_ver, nt, sr, es, rsh = struct.unpack_from(">IHHHH", base_raw, 0)
            tabs = []
            for i in range(nt):
                tag, csum, off, ln = struct.unpack_from(">4sIII", base_raw, 12 + i * 16)
                tabs.append((tag, csum, base_raw[off:off+ln]))
            # Build new 'name' table
            str_data = bytearray()
            rec_bytes = bytearray()
            for plat, enc, lang, nid, raw_s in records:
                soff = len(str_data)
                str_data += raw_s
                rec_bytes += struct.pack(">HHHHHH", plat, enc, lang, nid, len(raw_s), soff)
            new_name = struct.pack(">HHH", 0, len(records), 6 + len(rec_bytes)) + rec_bytes + str_data
            tabs = [(tag, csum, new_name if tag == b"name" else payload) for tag, csum, payload in tabs]
            data_off = 12 + len(tabs) * 16
            out = bytearray(struct.pack(">IHHHH", sfnt_ver, len(tabs), sr, es, rsh))
            body = bytearray()
            for tag, csum, payload in tabs:
                while (data_off + len(body)) % 4 != 0:
                    body.append(0)
                off = data_off + len(body)
                out += struct.pack(">4sIII", tag, csum, off, len(payload))
                body += payload
            out += body
            return bytes(out)

        with tempfile.TemporaryDirectory() as loc_td:
            loc_p = Path(loc_td)
            base_sel = (ROOT / "fonts" / "selawk.ttf").read_bytes()
            # MacRoman 0x8E is 'é' (U+00E9).
            (loc_p / "macroman_cafe.ttf").write_bytes(build_ttf_with_name(base_sel, [(1, 0, 0, 1, b"Caf\x8e")]))
            long_a = ("L" * 200 + "Alpha").encode("utf-16-be")
            long_b = ("L" * 200 + "Beta").encode("utf-16-be")
            (loc_p / "long_alpha.ttf").write_bytes(build_ttf_with_name(base_sel, [(3, 1, 0x0409, 1, long_a)]))
            (loc_p / "long_beta.ttf").write_bytes(build_ttf_with_name(base_sel, [(3, 1, 0x0409, 1, long_b)]))
            (loc_p / "fallback_selawk.ttf").write_bytes(base_sel)
            loc_res = subprocess.run(
                [str(exe), "--check-localized-names", win_path(loc_p)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(loc_res.returncode, 0, loc_res.stdout + loc_res.stderr)
            self.assertIn("LOCALIZED_NAMES=OK", loc_res.stdout)

        # 4. Every prefix (0..size-1) of every bundled font is refused and falls back cleanly.
        p_res = subprocess.run(
            [str(exe), "--check-prefixes", w_fonts],
            capture_output=True, text=True, stdin=subprocess.DEVNULL,
        )
        self.assertEqual(p_res.returncode, 0, p_res.stdout + p_res.stderr)
        pm = re.search(r"PREFIXES: total=(\d+) refused=(\d+)", p_res.stdout)
        self.assertIsNotNone(pm, p_res.stdout)
        self.assertEqual(pm.group(1), pm.group(2), f"some truncated font prefix was accepted: {p_res.stdout}")
        self.assertGreater(int(pm.group(1)), 2_000_000)

        # 5. WinUI 3 Fluent type ramp (Caption through Display): verify independently against pinned
        #    TextBlock_themeresources.xaml (resolved BasedOn inheritance for FontSize, FontWeight,
        #    OpticalMarginAlignment) and real Windows WPF TextBlock / GlyphTypeface single-line height.
        r_res = subprocess.run([str(exe), "--check-type-ramp"], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(r_res.returncode, 0, r_res.stdout + r_res.stderr)
        got_ramp = {}
        for line in r_res.stdout.splitlines():
            rm = re.match(r"^RAMP (\S+) size=(\d+) lh=(\d+) weight=(\d+) trim=(\d+)$", line)
            if rm:
                got_ramp[rm.group(1)] = (int(rm.group(2)), int(rm.group(3)), int(rm.group(4)), int(rm.group(5)))
        self.assertEqual(len(got_ramp), 8, f"expected 8 type ramp styles, got {got_ramp}")

        # Independent check against pinned TextBlock_themeresources.xaml (required; matches build.yml:63).
        winui_env = os.environ.get("ASTRA_WINUI")
        winui_dir = Path(winui_env) if winui_env else (Path.home() / ".cache/astra-sdk/winui")
        tb_xaml = winui_dir / "controls/dev/CommonStyles/TextBlock_themeresources.xaml"
        self.assertTrue(tb_xaml.is_file(), f"missing pinned WinUI TextBlock_themeresources.xaml at {tb_xaml}")
        import xml.etree.ElementTree as ET
        xroot = ET.parse(tb_xaml).getroot()
        k_attr = "{http://schemas.microsoft.com/winfx/2006/xaml}Key"
        xdoubles = {el.get(k_attr): float(el.text.strip()) for el in xroot if el.tag.endswith("Double") and el.get(k_attr) and el.text}
        xstyles = {}
        for el in xroot:
            if el.tag.endswith("Style") and el.get(k_attr):
                setters = {}
                for ch in el:
                    if ch.tag.endswith("Setter") and ch.get("Property") and ch.get("Value") is not None:
                        setters[ch.get("Property")] = ch.get("Value").strip()
                bo = el.get("BasedOn") or ""
                bo_m = re.search(r"StaticResource\s+(\w+)", bo)
                xstyles[el.get(k_attr)] = (bo_m.group(1) if bo_m else None, setters)

        def resolve_xaml_style(sk):
            bo, own = xstyles[sk]
            merged = resolve_xaml_style(bo) if bo else {}
            merged.update(own)
            return merged

        fw_map = {"Thin": 100, "ExtraLight": 200, "Light": 300, "SemiLight": 350, "Normal": 400,
                  "Medium": 500, "SemiBold": 600, "Bold": 700, "ExtraBold": 800, "Black": 900}
        # Measure real Windows WPF two-line TextBlock advance (LineStackingStrategy=MaxHeight, TextLineBounds=Full)
        # for each effective pinned style (size AND weight), retained by style name.
        style_specs = []
        resolved_props = {}
        for sname in got_ramp:
            props = resolve_xaml_style(sname)
            fs_raw = props["FontSize"]
            fs_m = re.search(r"StaticResource\s+(\w+)", fs_raw)
            expected_fs_px = xdoubles[fs_m.group(1)] if fs_m else float(fs_raw)
            expected_fw = fw_map[props.get("FontWeight", "Normal")]
            expected_tr = 1 if props.get("OpticalMarginAlignment") == "TrimSideBearings" else 0
            resolved_props[sname] = (expected_fs_px, expected_fw, expected_tr)
            style_specs.append(f"@('{sname}',{expected_fs_px},{expected_fw})")
        ps_ramp = (
            "Add-Type -AssemblyName PresentationCore,PresentationFramework\n"
            "$ff = New-Object System.Windows.Media.FontFamily('Segoe UI Variable Text, Segoe UI')\n"
            f"$specs = @({','.join(style_specs)})\n"
            "foreach ($sp in $specs) {\n"
            "  $sn = $sp[0]; $sz = [double]$sp[1]; $fw = [System.Windows.FontWeight]::FromOpenTypeWeight([int]$sp[2])\n"
            "  $tf = New-Object System.Windows.Media.Typeface($ff, [System.Windows.FontStyles]::Normal, $fw, [System.Windows.FontStretches]::Normal)\n"
            "  $gt = $null; $null = $tf.TryGetGlyphTypeface([ref]$gt)\n"
            "  $tb1 = New-Object System.Windows.Controls.TextBlock\n"
            "  $tb1.FontFamily = $ff; $tb1.FontSize = $sz; $tb1.FontWeight = $fw; $tb1.Text = 'Ag'\n"
            "  $tb1.Measure([System.Windows.Size]::new(2000, 2000))\n"
            "  $tb2 = New-Object System.Windows.Controls.TextBlock\n"
            "  $tb2.FontFamily = $ff; $tb2.FontSize = $sz; $tb2.FontWeight = $fw; $tb2.Text = \"Ag`nAg\"\n"
            "  $tb2.Measure([System.Windows.Size]::new(2000, 2000))\n"
            "  $adv = $tb2.DesiredSize.Height - $tb1.DesiredSize.Height\n"
            "  Write-Output (\"$sn \" + [Math]::Round($gt.Height * $sz, 6) + \" \" + [Math]::Round($adv, 6))\n"
            "}\n"
        )
        ps_r = subprocess.run(
            ["powershell.exe", "-NoProfile", "-Command", ps_ramp],
            capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
        )
        self.assertEqual(ps_r.returncode, 0, ps_r.stdout + ps_r.stderr)
        wpf_by_style = {}
        for ln in ps_r.stdout.splitlines():
            parts = ln.strip().split()
            if len(parts) == 3:
                wpf_by_style[parts[0]] = (float(parts[1]), float(parts[2]))
        self.assertEqual(len(wpf_by_style), 8, f"expected 8 style measurements, got {wpf_by_style}")

        for sname, (fs_fx, lh_fx, fw, tr) in got_ramp.items():
            expected_fs_px, expected_fw, expected_tr = resolved_props[sname]
            self.assertEqual(fs_fx, int(round(expected_fs_px * 65536)), f"{sname} FontSize mismatch vs pinned XAML")
            self.assertEqual(fw, expected_fw, f"{sname} FontWeight mismatch vs pinned XAML")
            self.assertEqual(tr, expected_tr, f"{sname} OpticalMarginAlignment mismatch vs pinned XAML")
            self.assertIn(sname, wpf_by_style, f"missing WPF measurement for {sname}")
            gt_h, two_line_adv = wpf_by_style[sname]
            lh_px = lh_fx / 65536.0
            self.assertLessEqual(abs(lh_px - gt_h), 0.005, f"{sname} line height {lh_px} != WPF GlyphTypeface {gt_h}")
            self.assertLessEqual(abs(lh_px - two_line_adv), 0.01, f"{sname} line height {lh_px} != WPF 2-line advance {two_line_adv}")

        # 6. CMake consumer linking AstraSDK alone resolves <astra-os/fonts.h> cleanly.
        with tempfile.TemporaryDirectory() as ctd:
            cdir = Path(ctd)
            (cdir / "main.c").write_text(
                '#include <astra-os/fonts.h>\n'
                'int astra_main(void) {\n'
                '    astra_win_font_buffer b = {0, 0, 0};\n'
                '    if (astra_win_fonts_find_family("Segoe UI Variable", &b)) astra_win_font_buffer_free(&b);\n'
                '    return 0;\n'
                '}\n',
                encoding="utf-8",
            )
            sdk_cmake = (ROOT / "cmake" / "AstraSDK.cmake").as_posix()
            (cdir / "CMakeLists.txt").write_text(
                'cmake_minimum_required(VERSION 3.24)\n'
                'project(font_consumer C ASM)\n'
                f'include("{sdk_cmake}")\n'
                'add_executable(font_consumer main.c)\n'
                'target_link_libraries(font_consumer PRIVATE AstraSDK)\n'
                'target_link_options(font_consumer PRIVATE -fuse-ld=lld -nostdlib -Wl,-e,astra_start)\n',
                encoding="utf-8",
            )
            cbuild = cdir / "build"
            import build as build_mod
            build_mod.build(cdir, cbuild, test=False, check_headers=False)
            self.assertTrue((cbuild / "font_consumer.exe").is_file(), "font_consumer.exe not produced")

    def test_fixed_point_text_and_fonts(self):
        exe = BUILD / "test" / "test-text.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")

        # 1. Synthetic CFF v1 (gsubr+lsubr+hintmask+cubic), CFF2 refusal, 2-face TTC,
        #    TTF off-curve start & point-attached composite, OOM+retry, UTF-8, UAX #14/#29 breaks.
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test_text: ALL PASSED", res.stdout)

        def win_path(p: Path) -> str:
            if os.name == "nt":
                return str(p)
            return subprocess.run(["wslpath", "-w", str(p)], capture_output=True, text=True, check=True).stdout.strip()

        # 2. Required pinned Selawik and Cascadia Code faces (auto-fetched into cache with SHA-256 check) + Segoe UI.
        import io
        import urllib.request
        import zipfile

        def ensure_pinned_font(filename: str, url: str, zip_sha: str, member: str, font_sha: str) -> Path:
            dest = Path.home() / ".cache/astra-sdk/fonts" / filename
            if not dest.is_file() or hashlib.sha256(dest.read_bytes()).hexdigest() != font_sha:
                dest.parent.mkdir(parents=True, exist_ok=True)
                zip_bytes = urllib.request.urlopen(url, timeout=60).read()
                self.assertEqual(hashlib.sha256(zip_bytes).hexdigest(), zip_sha, f"{filename} release archive SHA-256 mismatch")
                with zipfile.ZipFile(io.BytesIO(zip_bytes)) as zf:
                    font_bytes = zf.read(member)
                self.assertEqual(hashlib.sha256(font_bytes).hexdigest(), font_sha, f"{filename} SHA-256 mismatch")
                tmp_font = dest.with_suffix(".ttf.tmp")
                tmp_font.write_bytes(font_bytes)
                tmp_font.replace(dest)
            self.assertTrue(dest.is_file(), f"missing required test face at {dest}")
            self.assertEqual(hashlib.sha256(dest.read_bytes()).hexdigest(), font_sha)
            return dest

        selawik = ensure_pinned_font(
            "selawk.ttf",
            "https://github.com/microsoft/Selawik/releases/download/1.01/Selawik_Release.zip",
            "3f62c51e05e3b5a1e6241cf92a371f0be2ea1183aa87b30718bbd40832a8d423",
            "selawk.ttf",
            "e9d98518d8ac2817782a9a382430463a2e0793ea68350b695bb727d9a830ee1c",
        )
        cascadia = ensure_pinned_font(
            "CascadiaCode-2407.24.ttf",
            "https://github.com/microsoft/cascadia-code/releases/download/v2407.24/CascadiaCode-2407.24.zip",
            "e67a68ee3386db63f48b9054bd196ea752bc6a4ebb4df35adce6733da50c8474",
            "ttf/CascadiaCode.ttf",
            "54eae6e26961e980eb3e1ec4ee30f6d3ba7a932a2028832baceb91cc65844a65",
        )

        win_selawik = win_path(selawik)
        win_cascadia = win_path(cascadia)
        font_checks = [
            (win_selawik, 352, 3),
            (win_cascadia, None, None),
            (r"C:\Windows\Fonts\segoeui.ttf", None, None),
        ]
        for fpath, expected_total, expected_empty in font_checks:
            r = subprocess.run([str(exe), "--all-glyphs", fpath], capture_output=True, text=True, stdin=subprocess.DEVNULL)
            self.assertEqual(r.returncode, 0, f"{fpath}: {r.stdout}{r.stderr}")
            if expected_total is not None:
                expected_inked = expected_total - expected_empty
                self.assertIn(f"total={expected_total} ok={expected_total} empty={expected_empty} inked={expected_inked}", r.stdout)
            else:
                import re
                m = re.search(r"total=(\d+) ok=(\d+) empty=(\d+) inked=(\d+)", r.stdout)
                self.assertIsNotNone(m, f"{fpath}: missing glyph summary in {r.stdout}")
                tot, ok, emp, ink = (int(m.group(i)) for i in range(1, 5))
                self.assertGreater(tot, 100, f"{fpath}: unexpectedly few glyphs")
                self.assertEqual(ok, tot, f"{fpath}: not all glyphs drew")
                self.assertEqual(emp + ink, tot, f"{fpath}: empty + inked != total")
            self.assertIn("clip_ok=1 leaked=0", r.stdout)

        # 3. DirectWrite / WPF GlyphTypeface exact nominal advance width AND glyph outline bounding box comparison
        #    across Selawik, Cascadia Code, and Segoe UI (14px & 13.5px).
        dw_fonts = [win_selawik, win_cascadia, r"C:\Windows\Fonts\segoeui.ttf"]
        pwsh = "powershell.exe" if os.name != "nt" else "powershell"
        ps_list = ", ".join(f'"{f}"' for f in dw_fonts)
        ps_script = (
            "Add-Type -AssemblyName PresentationCore\n"
            "$inv = [System.Globalization.CultureInfo]::InvariantCulture\n"
            f"foreach ($f in @({ps_list})) {{\n"
            "  $gt = New-Object System.Windows.Media.GlyphTypeface($f)\n"
            "  for ($cp = 32; $cp -le 126; $cp++) {\n"
            "    $gid = $gt.CharacterToGlyphMap[$cp]\n"
            "    $adv = $gt.AdvanceWidths[$gid]\n"
            "    $b = $gt.GetGlyphOutline($gid, 1.0, 1.0).Bounds\n"
            "    if ($b.IsEmpty) { $box = 'EMPTY' } else {\n"
            '      $box = ($b.Left.ToString("R", $inv) + "," + (-$b.Bottom).ToString("R", $inv) + "," + $b.Right.ToString("R", $inv) + "," + (-$b.Top).ToString("R", $inv))\n'
            "    }\n"
            '    Write-Output ("DW|$f|$cp|$gid|" + $adv.ToString("R", $inv) + "|" + $box)\n'
            "  }\n"
            "}\n"
        )
        dw_res = subprocess.run([pwsh, "-NoProfile", "-Command", ps_script], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(dw_res.returncode, 0, dw_res.stderr)
        dw_adv = {}
        for line in dw_res.stdout.splitlines():
            parts = line.strip().split("|")
            if len(parts) == 6 and parts[0] == "DW":
                box_s = parts[5]
                box = None if box_s == "EMPTY" else tuple(float(v) for v in box_s.split(","))
                dw_adv[(parts[1], int(parts[2]))] = (int(parts[3]), float(parts[4]), box)
        self.assertEqual(len(dw_adv), 95 * len(dw_fonts))

        metric_runs = [
            (win_selawik, 14.0),
            (win_cascadia, 14.0),
            (r"C:\Windows\Fonts\segoeui.ttf", 14.0),
            (r"C:\Windows\Fonts\segoeui.ttf", 13.5),
        ]
        for fpath, size_px in metric_runs:
            size_fx = int(round(size_px * 65536.0))
            mr = subprocess.run([str(exe), "--metrics", fpath, str(size_fx)], capture_output=True, text=True, stdin=subprocess.DEVNULL)
            self.assertEqual(mr.returncode, 0, mr.stdout + mr.stderr)
            upem = None
            checked = 0
            inked_dx_sum = 0.0
            inked_dy_sum = 0.0
            inked_count = 0
            for line in mr.stdout.splitlines():
                if line.startswith("FONT "):
                    for tok in line.split()[1:]:
                        if tok.startswith("upem="):
                            upem = int(tok.split("=")[1])
                elif line.startswith("CP "):
                    self.assertIsNotNone(upem, f"{fpath}: missing FONT upem header")
                    kv = line.split()
                    cp = int(kv[1])
                    gid = int(kv[2].split("=")[1])
                    adv_fx = int(kv[4].split("=")[1])
                    sdk_box = tuple(int(v) for v in kv[5].split("=")[1].split(","))
                    ink_s = kv[6].split("=")[1]
                    sdk_ink = None if ink_s == "EMPTY" else tuple(int(v) for v in ink_s.split(","))
                    dw_gid, dw_em, dw_box_em = dw_adv[(fpath, cp)]
                    self.assertEqual(gid, dw_gid, f"{fpath} cp={cp} gid")
                    expected_fx = int(round(dw_em * size_px * 65536.0))
                    self.assertLessEqual(abs(adv_fx - expected_fx), 1, f"{fpath} size={size_px} cp={cp}")
                    if dw_box_em is None:
                        self.assertEqual(sdk_box, (0, 0, 0, 0), f"{fpath} cp={cp} empty box")
                        self.assertIsNone(sdk_ink, f"{fpath} cp={cp} empty glyph drew ink")
                    else:
                        dw_box_u = tuple(int(round(v * upem)) for v in dw_box_em)
                        # TrueType glyf header stores control-point bounds; curve bounds lie within control-point bounds.
                        for i in range(4):
                            self.assertLessEqual(
                                abs(sdk_box[i] - dw_box_u[i]),
                                max(2, upem // 100),
                                f"{fpath} cp={cp} box[{i}] sdk={sdk_box} dw={dw_box_u}",
                            )
                        self.assertIsNotNone(sdk_ink, f"{fpath} cp={cp} non-empty glyph drew no ink")
                        # One-sided geometric enclosure check: anti-aliased coverage can never light a pixel
                        # strictly outside [floor(left), ceil(right)] x [floor(top), ceil(bottom)], and may
                        # shrink an edge inward by 1 px only when the subpixel overhang into the outer pixel
                        # is < 0.05 px. Every rigid 1-px shift (+X, -X, +Y, -Y) of any glyph is therefore refused.
                        import math
                        raw_ink = (
                            dw_box_em[0] * size_px,
                            -dw_box_em[3] * size_px,
                            dw_box_em[2] * size_px,
                            -dw_box_em[1] * size_px,
                        )
                        def ink_matches_outline(ink, raw):
                            l_min = math.floor(raw[0])
                            l_max = l_min + (1 if (l_min + 1 - raw[0]) < 0.05 else 0)
                            t_min = math.floor(raw[1])
                            t_max = t_min + (1 if (t_min + 1 - raw[1]) < 0.05 else 0)
                            r_max = math.ceil(raw[2])
                            r_min = r_max - (1 if (raw[2] - (r_max - 1)) < 0.05 else 0)
                            b_max = math.ceil(raw[3])
                            b_min = b_max - (1 if (raw[3] - (b_max - 1)) < 0.05 else 0)
                            return (
                                l_min <= ink[0] <= l_max
                                and t_min <= ink[1] <= t_max
                                and r_min <= ink[2] <= r_max
                                and b_min <= ink[3] <= b_max
                            )

                        self.assertTrue(
                            ink_matches_outline(sdk_ink, raw_ink),
                            f"{fpath} size={size_px} cp={cp} ink={sdk_ink} raw={raw_ink}",
                        )
                        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                            shifted = (sdk_ink[0] + dx, sdk_ink[1] + dy, sdk_ink[2] + dx, sdk_ink[3] + dy)
                            self.assertFalse(
                                ink_matches_outline(shifted, raw_ink),
                                f"{fpath} size={size_px} cp={cp} accepted 1-px shift ({dx},{dy}): {shifted} raw={raw_ink}",
                            )
                        dw_ink = (math.floor(raw_ink[0]), math.floor(raw_ink[1]), math.ceil(raw_ink[2]), math.ceil(raw_ink[3]))
                        inked_dx_sum += ((sdk_ink[0] - dw_ink[0]) + (sdk_ink[2] - dw_ink[2])) * 0.5
                        inked_dy_sum += ((sdk_ink[1] - dw_ink[1]) + (sdk_ink[3] - dw_ink[3])) * 0.5
                        inked_count += 1
                    checked += 1
            self.assertEqual(checked, 95)
            self.assertGreater(inked_count, 90)
            self.assertLess(abs(inked_dx_sum / inked_count), 0.5, f"{fpath} size={size_px}: systematic X glyph shift")
            self.assertLess(abs(inked_dy_sum / inked_count), 0.5, f"{fpath} size={size_px}: systematic Y glyph shift")
            if fpath.endswith("segoeui.ttf"):
                self.assertIn("KERN AV=", mr.stdout)
                self.assertIn("TAIL ", mr.stdout)

        # 4. Paragraph wrapping & alignment (Left/Center/Right) with Segoe UI:
        #    verify equal line counts across alignments, UAX #14 hyphen break, and alignment origins.
        para = "Fixed-point text shapes Segoe UI paragraphs with self-contained line breaks across narrow widths."
        with tempfile.TemporaryDirectory() as td:
            tf = Path(td) / "para.txt"
            tf.write_text(para, encoding="utf-8")
            win_tf = win_path(tf)
            size_fx = 14 * 65536
            max_w_fx = 220 * 65536
            lines_by_align = {}
            for align in (0, 1, 2):
                lr = subprocess.run(
                    [str(exe), "--layout", r"C:\Windows\Fonts\segoeui.ttf", str(size_fx), str(max_w_fx), str(align), "1", win_tf],
                    capture_output=True, text=True, stdin=subprocess.DEVNULL,
                )
                self.assertEqual(lr.returncode, 0, lr.stdout + lr.stderr)
                lns = []
                for line in lr.stdout.splitlines():
                    if line.startswith("LINE "):
                        toks = {kv.split("=")[0]: int(kv.split("=")[1]) for kv in line.split()[2:]}
                        lns.append(toks)
                self.assertGreaterEqual(len(lns), 3)
                lines_by_align[align] = lns

            # All 3 alignments produce identical line counts, line breaks, and visible widths, with exact Left/Center/Right origins.
            self.assertEqual(len(lines_by_align[0]), len(lines_by_align[1]))
            self.assertEqual(len(lines_by_align[0]), len(lines_by_align[2]))
            for l0, l1, l2 in zip(lines_by_align[0], lines_by_align[1], lines_by_align[2]):
                self.assertEqual((l0["bs"], l0["be"], l0["w"]), (l1["bs"], l1["be"], l1["w"]))
                self.assertEqual((l0["bs"], l0["be"], l0["w"]), (l2["bs"], l2["be"], l2["w"]))
                self.assertEqual(l0["x"], 0)
                self.assertEqual(l1["x"], (max_w_fx - l0["w"]) // 2)
                self.assertEqual(l2["x"], max_w_fx - l0["w"])
                self.assertLessEqual(l0["w"], max_w_fx)
            # Reconstructed slices cover the full paragraph without dropping bytes.
            rebuilt = "".join(para[ln["bs"]:ln["be"]] for ln in lines_by_align[0])
            self.assertEqual(rebuilt, para)
            # Verify UAX #14 breaks after hyphen when a hyphenated word straddles the margin.
            narrow_w = 60 * 65536
            hr = subprocess.run(
                [str(exe), "--layout", r"C:\Windows\Fonts\segoeui.ttf", str(size_fx), str(narrow_w), "0", "1", win_tf],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(hr.returncode, 0, hr.stdout + hr.stderr)
            first_line = next(line for line in hr.stdout.splitlines() if line.startswith("LINE 0 "))
            toks0 = {kv.split("=")[0]: int(kv.split("=")[1]) for kv in first_line.split()[2:]}
            self.assertEqual(para[toks0["bs"]:toks0["be"]], "Fixed-")


@unittest.skipUnless(os.name == "nt" or "microsoft" in platform.release().lower(), "needs Windows, directly or through WSL")
class PngAndBmpWriters(unittest.TestCase):
    @staticmethod
    def _parse_and_verify_png_chunks(
        data: bytes,
        expected_unique_colors: int | None = None,
        expected_translucent_colors: int | None = None,
    ):
        import struct
        import zlib

        if len(data) < 8 or data[:8] != b"\x89PNG\r\n\x1a\n":
            raise AssertionError("bad PNG signature")
        pos = 8
        chunks = []
        while pos < len(data):
            if pos + 12 > len(data):
                raise AssertionError("truncated PNG chunk")
            clen = struct.unpack(">I", data[pos : pos + 4])[0]
            ctype = data[pos + 4 : pos + 8]
            if pos + 12 + clen > len(data):
                raise AssertionError("chunk extends past EOF")
            payload = data[pos + 8 : pos + 8 + clen]
            crc_got = struct.unpack(">I", data[pos + 8 + clen : pos + 12 + clen])[0]
            crc_exp = zlib.crc32(ctype + payload) & 0xFFFFFFFF
            if crc_got != crc_exp:
                raise AssertionError(f"bad CRC on {ctype!r}")
            chunks.append((ctype, payload))
            pos += 12 + clen
        if pos != len(data):
            raise AssertionError("trailing bytes after IEND")
        if not chunks or chunks[0][0] != b"IHDR" or chunks[-1][0] != b"IEND" or chunks[-1][1] != b"":
            raise AssertionError("invalid IHDR/IEND framing")

        w, h, bit_depth, color_type, comp, filt, interlace = struct.unpack(">IIBBBBB", chunks[0][1])
        if (comp, filt, interlace) != (0, 0, 0):
            raise AssertionError("unexpected IHDR compression/filter/interlace")

        names = [c[0] for c in chunks]
        plte = None
        trns = None
        idat_parts = []
        if color_type == 3:
            if len(names) < 4 or names[1] != b"PLTE":
                raise AssertionError(f"indexed PNG missing PLTE: {names}")
            plte = chunks[1][1]
            if len(plte) == 0 or (len(plte) % 3) != 0:
                raise AssertionError("invalid PLTE length")
            if expected_unique_colors is not None and len(plte) != expected_unique_colors * 3:
                raise AssertionError(f"PLTE has {len(plte)//3} entries, expected exact {expected_unique_colors}")
            idx = 2
            if idx < len(names) and names[idx] == b"tRNS":
                trns = chunks[idx][1]
                if not trns or trns[-1] == 255 or len(trns) > len(plte) // 3:
                    raise AssertionError(f"tRNS is not shortest necessary: len={len(trns)}")
                if expected_translucent_colors is not None and len(trns) != expected_translucent_colors:
                    raise AssertionError(f"tRNS len={len(trns)} != distinct translucent count={expected_translucent_colors}")
                idx += 1
            elif expected_translucent_colors is not None and expected_translucent_colors > 0:
                raise AssertionError(f"missing tRNS for {expected_translucent_colors} translucent colors")
            for t, p in chunks[idx:-1]:
                if t != b"IDAT":
                    raise AssertionError(f"unexpected chunk {t!r} in indexed PNG: {names}")
                idat_parts.append(p)
        else:
            for t, p in chunks[1:-1]:
                if t != b"IDAT":
                    raise AssertionError(f"unexpected chunk {t!r} in color_type={color_type} PNG: {names}")
                idat_parts.append(p)
        if not idat_parts:
            raise AssertionError("missing IDAT")

        dec = zlib.decompressobj(15)
        raw_filtered = dec.decompress(b"".join(idat_parts)) + dec.flush()
        if not dec.eof or dec.unused_data != b"" or dec.unconsumed_tail != b"":
            raise AssertionError("IDAT zlib stream has trailing/unconsumed bytes")

        return w, h, bit_depth, color_type, raw_filtered

    @staticmethod
    def _verify_min_sad_filters(w: int, h: int, bit_depth: int, color_type: int, raw_filtered: bytes):
        spp = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color_type]
        row_bytes = (w * spp * bit_depth + 7) // 8
        bpp = max(1, (spp * bit_depth) // 8)
        if len(raw_filtered) != (row_bytes + 1) * h:
            raise AssertionError(f"inflated IDAT size {len(raw_filtered)} != {(row_bytes + 1) * h}")

        def paeth(a: int, b: int, c: int) -> int:
            p = a + b - c
            pa = abs(p - a)
            pb = abs(p - b)
            pc = abs(p - c)
            if pa <= pb and pa <= pc:
                return a
            if pb <= pc:
                return b
            return c

        prev = None
        for y in range(h):
            off = y * (row_bytes + 1)
            f_used = raw_filtered[off]
            if f_used > 4:
                raise AssertionError(f"invalid filter byte {f_used}")
            filt = raw_filtered[off + 1 : off + 1 + row_bytes]
            # Reconstruct unfiltered row
            cur = bytearray(row_bytes)
            for i in range(row_bytes):
                a = cur[i - bpp] if i >= bpp else 0
                b = prev[i] if prev is not None else 0
                c = prev[i - bpp] if (prev is not None and i >= bpp) else 0
                if f_used == 0:
                    cur[i] = filt[i]
                elif f_used == 1:
                    cur[i] = (filt[i] + a) & 0xFF
                elif f_used == 2:
                    cur[i] = (filt[i] + b) & 0xFF
                elif f_used == 3:
                    cur[i] = (filt[i] + ((a + b) >> 1)) & 0xFF
                else:
                    cur[i] = (filt[i] + paeth(a, b, c)) & 0xFF

            # Verify f_used achieves the minimum SAD across all 5 filters
            sads = []
            for f in range(5):
                sad = 0
                for i in range(row_bytes):
                    x = cur[i]
                    a = cur[i - bpp] if i >= bpp else 0
                    b = prev[i] if prev is not None else 0
                    c = prev[i - bpp] if (prev is not None and i >= bpp) else 0
                    if f == 0:
                        v = x
                    elif f == 1:
                        v = (x - a) & 0xFF
                    elif f == 2:
                        v = (x - b) & 0xFF
                    elif f == 3:
                        v = (x - ((a + b) >> 1)) & 0xFF
                    else:
                        v = (x - paeth(a, b, c)) & 0xFF
                    sad += v if v < 128 else (256 - v)
                sads.append(sad)
            if sads[f_used] != min(sads):
                raise AssertionError(f"row {y} filter {f_used} SAD={sads[f_used]} > min={min(sads)} ({sads})")
            prev = cur

    @staticmethod
    def _pillow_reference_png(w: int, h: int, rgba: bytes) -> bytes:
        import io
        from PIL import Image

        im = Image.frombytes("RGBA", (w, h), rgba)
        # Choose Pillow's matching lossless mode (1/L/P/LA/RGB/RGBA) with compress_level=6.
        all_opaque = True
        all_gray = True
        uniq = set()
        for i in range(0, len(rgba), 4):
            r, g, b, a = rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]
            if a != 255:
                all_opaque = False
            if r != g or g != b:
                all_gray = False
            if len(uniq) <= 257:
                uniq.add((r, g, b, a))

        candidates = []
        if all_opaque and all_gray:
            if all(c[0] in (0, 255) for c in uniq):
                buf = io.BytesIO()
                im.convert("L").point(lambda p: 255 if p else 0).convert("1").save(buf, format="PNG", compress_level=6)
                candidates.append(buf.getvalue())
            buf = io.BytesIO()
            im.convert("L").save(buf, format="PNG", compress_level=6)
            candidates.append(buf.getvalue())
        elif all_gray:
            buf = io.BytesIO()
            im.convert("LA").save(buf, format="PNG", compress_level=6)
            candidates.append(buf.getvalue())
        elif all_opaque:
            buf = io.BytesIO()
            im.convert("RGB").save(buf, format="PNG", compress_level=6)
            candidates.append(buf.getvalue())
        else:
            buf = io.BytesIO()
            im.save(buf, format="PNG", compress_level=6)
            candidates.append(buf.getvalue())

        if len(uniq) <= 256:
            # Lossless Pillow indexed P mode for BOTH opaque and translucent palettes (translucent sorted first).
            pal_list = sorted(uniq, key=lambda c: (c[3] == 255, c[3], c[0], c[1], c[2]))
            cmap = {c: idx for idx, c in enumerate(pal_list)}
            idx_bytes = bytes(cmap[(rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3])] for i in range(0, len(rgba), 4))
            pim = Image.frombytes("P", (w, h), idx_bytes)
            flat_pal = []
            for r, g, b, _ in pal_list:
                flat_pal.extend([r, g, b])
            pim.putpalette(flat_pal)
            trns_len = sum(1 for c in pal_list if c[3] < 255)
            buf = io.BytesIO()
            if trns_len > 0:
                pim.save(buf, format="PNG", compress_level=6, transparency=bytes(c[3] for c in pal_list[:trns_len]))
            else:
                pim.save(buf, format="PNG", compress_level=6)
            candidates.append(buf.getvalue())

        return min(candidates, key=len)

    def test_png_and_bmp_writers_color_types_filters_200_corpus_and_windows_wic(self):
        import hashlib
        import io
        import random
        import signal
        import struct
        import threading
        import zlib
        from PIL import Image

        exe = BUILD / "test" / "write-tests.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")

        # 1. Self-contained C unit tests (boundary refusals, 32-bit wrap, non-packed stride, exact-size OOM sweep).
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("write_tests: ALL PASSED", res.stdout)

        proc = subprocess.Popen(
            [str(exe), "--batch"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            start_new_session=(os.name != "nt"),
        )
        killed = False
        timed_out = False
        active_op = ["startup"]

        def reap_proc():
            if os.name == "nt":
                subprocess.run(
                    ["taskkill", "/F", "/T", "/PID", str(proc.pid)],
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    stdin=subprocess.DEVNULL,
                )
            else:
                try:
                    os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
                except ProcessLookupError:
                    pass
                except OSError:
                    proc.kill()

        def on_deadline():
            nonlocal timed_out, killed
            timed_out = True
            killed = True
            reap_proc()

        watchdog = threading.Timer(180.0, on_deadline)
        watchdog.daemon = True
        watchdog.start()

        def win_path(p: Path) -> str:
            if os.name == "nt":
                return str(p)
            return subprocess.run(["wslpath", "-w", str(p)], capture_output=True, text=True, check=True).stdout.strip()

        try:
            def read_exact(n: int) -> bytes:
                buf = bytearray()
                while len(buf) < n:
                    chunk = proc.stdout.read(n - len(buf))
                    if not chunk:
                        if timed_out:
                            raise TimeoutError(f"write-tests timed out during {active_op[0]}")
                        raise RuntimeError(f"EOF from write-tests during {active_op[0]}")
                    buf.extend(chunk)
                return bytes(buf)

            def encode_req(op: int, mode: int, eff: int, fmt: int, w: int, h: int, px: bytes, label: str):
                active_op[0] = label
                proc.stdin.write(struct.pack("<BBBBII", op, mode, eff, fmt, w, h) + px)
                proc.stdin.flush()
                err, leak, out_len = struct.unpack("<III", read_exact(12))
                out = read_exact(out_len) if out_len > 0 else b""
                return err, leak, out

            def rgba_to_bgra(rgba: bytes) -> bytes:
                b = bytearray(len(rgba))
                b[0::4] = rgba[2::4]
                b[1::4] = rgba[1::4]
                b[2::4] = rgba[0::4]
                b[3::4] = rgba[3::4]
                return bytes(b)

            # 2. All 5 PNG color types (0, 2, 3 including 1-bit odd-width, 4, 6) + exact chunks + min-SAD + Pillow + Windows WIC.
            import PIL
            self.assertEqual(getattr(PIL, "__version__", ""), "13.0.0", "Pinned Pillow 13.0.0 reference required")
            w_t, h_t = 32, 24
            def mk_rgba_wh(w_in, h_in, fn):
                buf = bytearray()
                for y in range(h_in):
                    for x in range(w_in):
                        buf.extend(fn(x, y))
                return bytes(buf)

            cases_png = [
                ("gray1", 1, 0, 1, w_t, h_t, mk_rgba_wh(w_t, h_t, lambda x, y: (255, 255, 255, 255) if ((x // 2 + y // 2) & 1) else (0, 0, 0, 255))),
                ("gray8", 1, 0, 8, w_t, h_t, mk_rgba_wh(w_t, h_t, lambda x, y: ((x * 7 + y * 5) & 255, (x * 7 + y * 5) & 255, (x * 7 + y * 5) & 255, 255))),
                ("rgb", 2, 2, 8, w_t, h_t, mk_rgba_wh(w_t, h_t, lambda x, y: ((x * 8) & 255, (y * 10) & 255, ((x + y) * 5) & 255, 255))),
                ("idx1_odd", 3, 3, 1, 31, h_t, mk_rgba_wh(31, h_t, lambda x, y: (220, 30, 40, 255) if ((x + y) & 1) else (30, 180, 70, 255))),
                ("idx_opaque", 3, 3, 2, w_t, h_t, mk_rgba_wh(w_t, h_t, lambda x, y: ([(220, 30, 40, 255), (30, 180, 70, 255), (40, 80, 230, 255), (240, 210, 50, 255)][(x // 4 + y // 4) & 3]))),
                ("idx_trns", 3, 3, 2, w_t, h_t, mk_rgba_wh(w_t, h_t, lambda x, y: ([(220, 30, 40, 0), (30, 180, 70, 127), (40, 80, 230, 255), (240, 210, 50, 255)][(x // 4 + y // 4) & 3]))),
                ("gray_alpha", 4, 4, 8, w_t, h_t, mk_rgba_wh(w_t, h_t, lambda x, y: ((x * 8) & 255, (x * 8) & 255, (x * 8) & 255, [0, 127, 255][(x + y) % 3]))),
                ("rgba", 5, 6, 8, w_t, h_t, mk_rgba_wh(w_t, h_t, lambda x, y: ((x * 8) & 255, (y * 10) & 255, ((x ^ y) * 7) & 255, [0, 127, 255][(x + y) % 3]))),
            ]

            wic_files = []
            with tempfile.TemporaryDirectory() as td:
                tdir = Path(td)
                for name, mode, want_ct, want_bd, cw, ch, rgba in cases_png:
                    uniq_set = {rgba[i : i + 4] for i in range(0, len(rgba), 4)}
                    trans_cnt = sum(1 for c in uniq_set if c[3] < 255)
                    for fmt_id, px_in in ((1, rgba), (0, rgba_to_bgra(rgba))):
                        err, leak, png_bytes = encode_req(0, mode, 1, fmt_id, cw, ch, px_in, f"png:{name}:fmt={fmt_id}")
                        self.assertEqual((err, leak), (0, 0), f"png {name} fmt={fmt_id} failed")
                        pw, ph, bd, ct, raw_f = self._parse_and_verify_png_chunks(
                            png_bytes,
                            expected_unique_colors=(len(uniq_set) if want_ct == 3 else None),
                            expected_translucent_colors=(trans_cnt if want_ct == 3 else None),
                        )
                        self.assertEqual((pw, ph, ct, bd), (cw, ch, want_ct, want_bd), f"{name}: IHDR mismatch")
                        self._verify_min_sad_filters(pw, ph, bd, ct, raw_f)
                        # Verify Pillow decodes to exact straight RGBA bytes.
                        pil_rgba = Image.open(io.BytesIO(png_bytes)).convert("RGBA").tobytes()
                        self.assertEqual(pil_rgba, rgba, f"{name}: Pillow RGBA mismatch")
                    fp = tdir / f"{name}.png"
                    fp.write_bytes(png_bytes)
                    wic_files.append(("png", name, fp, cw, ch, rgba_to_bgra(rgba)))

                # Self-test chunk checker: planting an unnecessary PLTE into an RGB PNG must be rejected!
                _, _, rgb_png = encode_req(0, 2, 1, 1, w_t, h_t, cases_png[2][6], "png:plte_selftest")
                fake_plte = struct.pack(">I", 3) + b"PLTE\x01\x02\x03" + struct.pack(">I", zlib.crc32(b"PLTE\x01\x02\x03") & 0xFFFFFFFF)
                bad_rgb = rgb_png[:33] + fake_plte + rgb_png[33:]
                with self.assertRaises(AssertionError):
                    self._parse_and_verify_png_chunks(bad_rgb)

                # 3. BMP with and without transparency (opaque 24-bpp BI_RGB + translucent 32-bpp V5 BI_BITFIELDS).
                bmp_opaque = cases_png[2][6]
                bmp_alpha = cases_png[7][6]
                for bname, bmode, want_dib, want_bpp, want_comp, rgba in (
                    ("bmp_opaque_auto", 0, 40, 24, 0, bmp_opaque),
                    ("bmp_opaque_24", 1, 40, 24, 0, bmp_opaque),
                    ("bmp_alpha_auto", 0, 124, 32, 3, bmp_alpha),
                    ("bmp_alpha_32", 2, 124, 32, 3, bmp_alpha),
                ):
                    for fmt_id, px_in in ((1, rgba), (0, rgba_to_bgra(rgba))):
                        err, leak, bmp_bytes = encode_req(1, bmode, 1, fmt_id, w_t, h_t, px_in, f"bmp:{bname}:fmt={fmt_id}")
                        self.assertEqual((err, leak), (0, 0), f"bmp {bname} fmt={fmt_id} failed")
                        dib_sz = struct.unpack("<I", bmp_bytes[14:18])[0]
                        bpp = struct.unpack("<H", bmp_bytes[28:30])[0]
                        comp = struct.unpack("<I", bmp_bytes[30:34])[0]
                        self.assertEqual((dib_sz, bpp, comp), (want_dib, want_bpp, want_comp), f"{bname}: DIB mismatch")
                    fp = tdir / f"{bname}.bmp"
                    fp.write_bytes(bmp_bytes)
                    wic_files.append(("bmp", bname, fp, w_t, h_t, rgba_to_bgra(rgba)))

                # Verify ALL PNG color types AND both opaque/translucent BMPs in Windows WIC (straight Bgra32)!
                # Pass paths as JSON data on stdin (never interpolated into single-quoted PowerShell literals).
                pwsh = "powershell.exe" if os.name != "nt" else "powershell"
                wic_payload = json.dumps(
                    [{"kind": kind, "name": name, "path": win_path(fp)} for kind, name, fp, _, _, _ in wic_files]
                )
                ps_script = "\n".join([
                    "Add-Type -AssemblyName PresentationCore",
                    "$sha = [System.Security.Cryptography.SHA256]::Create()",
                    "$items = [Console]::In.ReadToEnd() | ConvertFrom-Json",
                    "foreach ($it in $items) {",
                    "  $fs = [System.IO.File]::OpenRead($it.path)",
                    "  try {",
                    "    if ($it.kind -eq 'png') {",
                    "      $d = New-Object System.Windows.Media.Imaging.PngBitmapDecoder($fs, [System.Windows.Media.Imaging.BitmapCreateOptions]::PreservePixelFormat, [System.Windows.Media.Imaging.BitmapCacheOption]::OnLoad)",
                    "    } else {",
                    "      $d = New-Object System.Windows.Media.Imaging.BmpBitmapDecoder($fs, [System.Windows.Media.Imaging.BitmapCreateOptions]::PreservePixelFormat, [System.Windows.Media.Imaging.BitmapCacheOption]::OnLoad)",
                    "    }",
                    "    $f = $d.Frames[0]",
                    "    $conv = New-Object System.Windows.Media.Imaging.FormatConvertedBitmap($f, [System.Windows.Media.PixelFormats]::Bgra32, $null, 0)",
                    "    $stride = $conv.PixelWidth * 4; $buf = New-Object byte[] ($stride * $conv.PixelHeight)",
                    "    $conv.CopyPixels($buf, $stride, 0)",
                    "    $h = ([BitConverter]::ToString($sha.ComputeHash($buf)) -replace '-', '').ToLower()",
                    "    Write-Output ('WIC ' + $it.name + ' ' + $conv.PixelWidth + ' ' + $conv.PixelHeight + ' ' + $h)",
                    "  } finally { $fs.Dispose() }",
                    "}",
                ])
                wic_res = subprocess.run([pwsh, "-NoProfile", "-Command", ps_script], input=wic_payload, capture_output=True, text=True, timeout=60)
                self.assertEqual(wic_res.returncode, 0, wic_res.stdout + wic_res.stderr)
                wic_map = {}
                for line in wic_res.stdout.splitlines():
                    toks = line.strip().split()
                    if len(toks) == 5 and toks[0] == "WIC":
                        wic_map[toks[1]] = (int(toks[2]), int(toks[3]), toks[4])
                self.assertEqual(len(wic_map), len(wic_files))
                for _, name, _, cw, ch, exp_bgra in wic_files:
                    exp_sha = hashlib.sha256(exp_bgra).hexdigest()
                    self.assertEqual(wic_map[name], (cw, ch, exp_sha), f"Windows WIC Bgra32 mismatch for {name}")

            # 4. 200 strictly distinct deterministic pictures: BOTH min-SAD filter compliance AND
            #    per-picture 100 * sdk_bytes <= 103 * ref_bytes against Pillow (L6, including translucent P).
            rng = random.Random(20261125)
            seen_color_types = set()
            seen_digests = set()
            for idx in range(200):
                kind = idx % 8
                w = rng.choice([24, 32, 48, 64])
                h = rng.choice([24, 32, 48, 64])
                buf = bytearray(w * h * 4)
                if kind == 0:
                    # 1-bit B&W icon with per-idx period, phase, and stripe/checker mode (25 strictly distinct)
                    k = idx // 8
                    p = 2 * (1 + (k % 4))
                    ys = 1 + (k // 4)
                    for y in range(h):
                        for x in range(w):
                            v = 255 if ((((x + k) // p) ^ ((y // (p + ys)))) & 1) else 0
                            o = (y * w + x) * 4
                            buf[o : o + 4] = bytes((v, v, v, 255))
                elif kind == 1:
                    # 2-bit or 4-bit grayscale badge with per-idx slope and phase (25 strictly distinct)
                    k = idx // 8
                    step = 85 if (k % 2 == 0) else 17
                    levels = 255 // step + 1
                    sx = 1 + (k % 5)
                    sy = 1 + ((k // 5) % 5)
                    for y in range(h):
                        for x in range(w):
                            v = (((x // sx) + (y // sy) + k) % levels) * step
                            o = (y * w + x) * 4
                            buf[o : o + 4] = bytes((v, v, v, 255))
                elif kind == 2:
                    # 8-bit smooth grayscale gradient
                    for y in range(h):
                        for x in range(w):
                            v = (x * 4 + y * 3 + idx) & 255
                            o = (y * w + x) * 4
                            buf[o : o + 4] = bytes((v, v, v, 255))
                elif kind == 3:
                    # Grayscale + alpha (type 4)
                    for y in range(h):
                        for x in range(w):
                            v = (x * 5 + y * 2 + idx) & 255
                            a = (x * 7 + y * 4 + idx) & 255
                            o = (y * w + x) * 4
                            buf[o : o + 4] = bytes((v, v, v, a))
                elif kind == 4:
                    # Opaque palette UI sprite (4..32 colors, realistic smooth/banded regions)
                    n_c = rng.choice([4, 8, 16, 32])
                    pal = [(rng.randrange(256), rng.randrange(256), rng.randrange(256), 255) for _ in range(n_c)]
                    for y in range(h):
                        for x in range(w):
                            c = pal[((x // 4) + (y // 4) + (idx // 8)) % n_c]
                            o = (y * w + x) * 4
                            buf[o : o + 4] = bytes(c)
                elif kind == 5:
                    # Translucent palette UI badge/sprite (8..32 colors: translucent outer ring + opaque inner bands)
                    n_c = rng.choice([8, 16, 32])
                    n_t = n_c // 2
                    pal_t = [(rng.randrange(256), rng.randrange(256), rng.randrange(256), rng.choice([0, 64, 128, 192])) for _ in range(n_t)]
                    pal_o = [(rng.randrange(256), rng.randrange(256), rng.randrange(256), 255) for _ in range(n_c - n_t)]
                    for y in range(h):
                        for x in range(w):
                            if y < h // 3:
                                c = pal_t[((x // 4) + (y // 4) + (idx // 8)) % n_t]
                            else:
                                c = pal_o[((x // 4) + (y // 4) + (idx // 8)) % (n_c - n_t)]
                            o = (y * w + x) * 4
                            buf[o : o + 4] = bytes(c)
                elif kind == 6:
                    # Truecolor RGB smooth gradient (>256 colors)
                    for y in range(h):
                        for x in range(w):
                            o = (y * w + x) * 4
                            buf[o : o + 4] = bytes(((x * 7 + idx) & 255, (y * 9 + idx * 3) & 255, ((x + y) * 5) & 255, 255))
                else:
                    # Truecolor RGBA gradient with varying alpha (>256 colors)
                    for y in range(h):
                        for x in range(w):
                            o = (y * w + x) * 4
                            buf[o : o + 4] = bytes(((x * 7 + idx) & 255, (y * 9 + idx) & 255, ((x ^ y) * 5) & 255, (x * 4 + y * 5) & 255))

                rgba = bytes(buf)
                seen_digests.add((w, h, hashlib.sha256(rgba).digest()))
                err, leak, sdk_png = encode_req(0, 0, 1, 1, w, h, rgba, f"corpus200:{idx}")
                self.assertEqual((err, leak), (0, 0), f"pic {idx} failed")
                uniq_set = {rgba[i : i + 4] for i in range(0, len(rgba), 4)}
                trans_cnt = sum(1 for c in uniq_set if c[3] < 255)
                pw, ph, bd, ct, raw_f = self._parse_and_verify_png_chunks(
                    sdk_png,
                    expected_unique_colors=(len(uniq_set) if len(uniq_set) <= 256 else None),
                    expected_translucent_colors=(trans_cnt if len(uniq_set) <= 256 else None),
                )
                self._verify_min_sad_filters(pw, ph, bd, ct, raw_f)
                seen_color_types.add(ct)
                self.assertEqual((pw, ph), (w, h))
                self.assertEqual(Image.open(io.BytesIO(sdk_png)).convert("RGBA").tobytes(), rgba, f"pic {idx} Pillow mismatch")

                ref_png = self._pillow_reference_png(w, h, rgba)
                self.assertLessEqual(
                    len(sdk_png) * 100,
                    len(ref_png) * 103,
                    f"pic {idx} (kind={kind}, {w}x{h}, ct={ct}, bd={bd}): sdk={len(sdk_png)} > 1.03 * ref={len(ref_png)} ({len(sdk_png)/len(ref_png):.4f}x)",
                )

            self.assertEqual(len(seen_digests), 200, f"expected 200 distinct pictures, got {len(seen_digests)}")
            # Confirm AUTO actually exercised Gray (0), RGB (2), Indexed (3), Gray+Alpha (4), and RGBA (6).
            self.assertEqual(seen_color_types, {0, 2, 3, 4, 6}, f"AUTO missed color types: {seen_color_types}")
        except Exception:
            killed = True
            reap_proc()
            raise
        finally:
            watchdog.cancel()
            if proc.stdin:
                proc.stdin.close()
            if proc.stdout:
                proc.stdout.close()
            try:
                proc.wait(timeout=30)
            except subprocess.TimeoutExpired:
                killed = True
                reap_proc()
                proc.wait(timeout=5)
                raise
            err_text = proc.stderr.read().decode("utf-8", "replace") if proc.stderr else ""
            if proc.stderr:
                proc.stderr.close()
            if not killed:
                self.assertEqual(proc.returncode, 0, err_text)


@unittest.skipUnless(
    os.name == "nt" or "microsoft" in platform.release().lower(),
    "needs Windows, directly or through WSL",
)
class IcoAndCur(unittest.TestCase):
    """D02 T01 §11: ICO and CUR decoder, chooser, and writer verified against live Windows Win32 APIs."""

    @staticmethod
    def _build_synthetic_dib(w: int, h: int, bpp: int, zero_alpha_32: bool = False) -> tuple[bytes, bytes]:
        """Build an asymmetric DIB (BITMAPINFOHEADER + palette + XOR + 1-bpp AND) and expected straight BGRA8."""
        import struct
        xor_row = ((w * bpp + 31) // 32) * 4
        and_row = ((w + 31) // 32) * 4
        pal_entries = (1 << bpp) if bpp <= 8 else 0
        pal = bytearray()
        if pal_entries:
            for i in range(pal_entries):
                # Distinct asymmetric BGR palette entries
                r = (i * 53 + 17) & 255
                g = (i * 97 + 41) & 255
                b = (i * 131 + 73) & 255
                if i == 0:
                    r, g, b = 0, 0, 0
                pal.extend(bytes((b, g, r, 0)))

        xor_buf = bytearray(xor_row * h)
        and_buf = bytearray(and_row * h)
        expected = bytearray(w * h * 4)

        for y in range(h):
            dst_y = h - 1 - y
            for x in range(w):
                # Asymmetric pattern: top-left corner transparent, diagonal opaque
                transparent = ((x + y * 2) % 7 == 0)
                eo = (y * w + x) * 4
                if bpp <= 8:
                    idx = 0 if transparent else (1 + ((x * 3 + y * 5) % (pal_entries - 1)))
                    if bpp == 1:
                        if idx:
                            xor_buf[dst_y * xor_row + (x >> 3)] |= 1 << (7 - (x & 7))
                    elif bpp == 4:
                        if x & 1:
                            xor_buf[dst_y * xor_row + (x >> 1)] |= idx & 0x0F
                        else:
                            xor_buf[dst_y * xor_row + (x >> 1)] |= (idx & 0x0F) << 4
                    else:
                        xor_buf[dst_y * xor_row + x] = idx
                    b_c, g_c, r_c = pal[idx * 4], pal[idx * 4 + 1], pal[idx * 4 + 2]
                    a_c = 0 if transparent else 255
                elif bpp == 16:
                    r5 = 0 if transparent else ((x * 3 + 5) & 31)
                    g5 = 0 if transparent else ((y * 5 + 3) & 31)
                    b5 = 0 if transparent else (((x + y) * 2 + 1) & 31)
                    val = (r5 << 10) | (g5 << 5) | b5
                    struct.pack_into("<H", xor_buf, dst_y * xor_row + x * 2, val)
                    r_c = (r5 << 3) | (r5 >> 2)
                    g_c = (g5 << 3) | (g5 >> 2)
                    b_c = (b5 << 3) | (b5 >> 2)
                    a_c = 0 if transparent else 255
                elif bpp == 24:
                    r_c = 0 if transparent else ((x * 19 + 11) & 255)
                    g_c = 0 if transparent else ((y * 23 + 7) & 255)
                    b_c = 0 if transparent else (((x * 7 + y * 13) + 29) & 255)
                    xor_buf[dst_y * xor_row + x * 3 + 0] = b_c
                    xor_buf[dst_y * xor_row + x * 3 + 1] = g_c
                    xor_buf[dst_y * xor_row + x * 3 + 2] = r_c
                    a_c = 0 if transparent else 255
                else:
                    if zero_alpha_32:
                        r_c = 0 if transparent else ((x * 17 + 9) & 255)
                        g_c = 0 if transparent else ((y * 29 + 5) & 255)
                        b_c = 0 if transparent else (((x + y * 3) * 11) & 255)
                        a_raw = 0
                        a_c = 0 if transparent else 255
                    else:
                        r_c = (x * 21 + 13) & 255
                        g_c = (y * 19 + 31) & 255
                        b_c = ((x * 5 + y * 17) + 7) & 255
                        a_raw = 0 if transparent else (128 if ((x + y) & 1) else 255)
                        a_c = a_raw
                    xor_buf[dst_y * xor_row + x * 4 + 0] = b_c
                    xor_buf[dst_y * xor_row + x * 4 + 1] = g_c
                    xor_buf[dst_y * xor_row + x * 4 + 2] = r_c
                    xor_buf[dst_y * xor_row + x * 4 + 3] = a_raw

                if transparent:
                    and_buf[dst_y * and_row + (x >> 3)] |= 1 << (7 - (x & 7))
                expected[eo : eo + 4] = bytes((b_c, g_c, r_c, a_c))

        hdr = struct.pack(
            "<IiiHHIIiiII",
            40, w, h * 2, 1, bpp, 0, len(xor_buf) + len(and_buf), 0, 0, pal_entries, 0
        )
        payload = hdr + bytes(pal) + bytes(xor_buf) + bytes(and_buf)
        ico = struct.pack("<HHH", 0, 1, 1) + struct.pack(
            "<BBBBHHII", w & 255, h & 255, pal_entries & 255 if pal_entries < 256 else 0, 0, 1, bpp, len(payload), 22
        ) + payload
        return ico, bytes(expected)

    def test_ico_and_cur_read_choose_write_50_windows_programs_and_100_sizes(self):
        import base64
        import json
        import signal
        import struct
        import threading

        exe = BUILD / "test" / "ico-tests.exe"
        self.assertTrue(exe.exists(), f"{exe} missing")

        # 1. C self-test (40 malformed files, astra_ico_list short-buffer + guard, 256/257 cap, CUR hotspot bounds, OOM sweeps).
        res = subprocess.run(
            [str(exe)],
            stdin=subprocess.DEVNULL,
            capture_output=True,
            text=True,
            timeout=60,
        )
        self.assertEqual(res.returncode, 0, f"ico-tests self-test failed:\n{res.stdout}\n{res.stderr}")
        self.assertIn("ico_tests: ALL PASSED", res.stdout)

        # Start persistent batch worker with watchdog.
        popen_kw = {"stdin": subprocess.PIPE, "stdout": subprocess.PIPE, "stderr": subprocess.PIPE}
        if os.name == "nt":
            popen_kw["creationflags"] = subprocess.CREATE_NO_WINDOW
        else:
            popen_kw["start_new_session"] = True
        proc = subprocess.Popen([str(exe), "--batch"], **popen_kw)
        killed = False
        timed_out = False

        def reap_proc():
            if proc.poll() is not None:
                return
            if os.name == "nt":
                subprocess.run(["taskkill", "/F", "/T", "/PID", str(proc.pid)], stdin=subprocess.DEVNULL, capture_output=True)
            else:
                try:
                    os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
                except OSError:
                    proc.kill()

        def on_deadline():
            nonlocal timed_out, killed
            timed_out = True
            killed = True
            reap_proc()

        watchdog = threading.Timer(180.0, on_deadline)
        watchdog.daemon = True
        watchdog.start()

        def read_exact(n: int) -> bytes:
            out = bytearray()
            while len(out) < n:
                chunk = proc.stdout.read(n - len(out))
                if not chunk:
                    raise TimeoutError("ico-tests timed out") if timed_out else RuntimeError("ico-tests EOF")
                out.extend(chunk)
            return bytes(out)

        def sdk_list(data: bytes):
            proc.stdin.write(struct.pack("<BI", 0, len(data)) + data)
            proc.stdin.flush()
            err, typ, cnt = struct.unpack("<IHH", read_exact(8))
            entries = []
            for _ in range(cnt):
                entries.append(struct.unpack("<IIHHHIIHHH", read_exact(28)))
            return err, typ, entries

        def sdk_decode(data: bytes, idx: int, fmt: int = 0):
            proc.stdin.write(struct.pack("<BHBI", 1, idx, fmt, len(data)) + data)
            proc.stdin.flush()
            err, w, h, hx, hy, has_inv, px_len, inv_len, mis = struct.unpack("<IIIHHIIII", read_exact(32))
            px = read_exact(px_len) if px_len else b""
            inv = read_exact(inv_len) if inv_len else b""
            return err, w, h, hx, hy, has_inv, px, inv, mis

        def sdk_composite(data: bytes, idx: int, bg: tuple[int, int, int]):
            proc.stdin.write(struct.pack("<BHBBBI", 2, idx, bg[0], bg[1], bg[2], len(data)) + data)
            proc.stdin.flush()
            err, w, h, n = struct.unpack("<IIII", read_exact(16))
            px = read_exact(n) if n else b""
            return err, w, h, px

        def sdk_choose_scaled(entries, lw: int, lh: int, scale: int, sbpp: int = 32) -> int:
            buf = bytearray(struct.pack("<BHIIII", 3, len(entries), lw, lh, scale, sbpp))
            for dw, dh, cc, pl, bpp in entries:
                buf.extend(struct.pack("<IIHHH", dw, dh, cc, pl, bpp))
            proc.stdin.write(buf)
            proc.stdin.flush()
            return struct.unpack("<i", read_exact(4))[0]

        def sdk_encode(typ: int, items) -> tuple[int, int, bytes]:
            buf = bytearray(struct.pack("<BBH", 4, typ, len(items)))
            for w, h, hx, hy, enc, fmt, px, inv in items:
                inv_b = inv or b""
                buf.extend(struct.pack("<IIHHBBI", w, h, hx, hy, enc, fmt, len(inv_b)))
                buf.extend(px)
                buf.extend(inv_b)
            proc.stdin.write(buf)
            proc.stdin.flush()
            err, leak, n = struct.unpack("<III", read_exact(12))
            out = read_exact(n) if n else b""
            return err, leak, out

        # Windows Win32 oracle script executed via Windows python.exe (or in-process on native Windows).
        win_oracle_code = r'''
import base64, ctypes, json, os, struct, sys
from ctypes import wintypes

k32 = ctypes.windll.kernel32
u32 = ctypes.windll.user32
g32 = ctypes.windll.gdi32

LOAD_LIBRARY_AS_DATAFILE = 0x00000002
RT_ICON = 3
RT_GROUP_ICON = 14

k32.LoadLibraryExW.argtypes = [wintypes.LPCWSTR, wintypes.HANDLE, wintypes.DWORD]
k32.LoadLibraryExW.restype = wintypes.HMODULE
k32.FreeLibrary.argtypes = [wintypes.HMODULE]
k32.FindResourceW.argtypes = [wintypes.HMODULE, ctypes.c_void_p, ctypes.c_void_p]
k32.FindResourceW.restype = wintypes.HRSRC
k32.LoadResource.argtypes = [wintypes.HMODULE, wintypes.HRSRC]
k32.LoadResource.restype = wintypes.HGLOBAL
k32.SizeofResource.argtypes = [wintypes.HMODULE, wintypes.HRSRC]
k32.SizeofResource.restype = wintypes.DWORD
k32.LockResource.argtypes = [wintypes.HGLOBAL]
k32.LockResource.restype = ctypes.c_void_p

ENUMRESNAMEPROCW = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HMODULE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p)
k32.EnumResourceNamesW.argtypes = [wintypes.HMODULE, ctypes.c_void_p, ENUMRESNAMEPROCW, ctypes.c_void_p]
k32.EnumResourceNamesW.restype = wintypes.BOOL

u32.CreateIconFromResourceEx.argtypes = [ctypes.c_void_p, wintypes.DWORD, wintypes.BOOL, wintypes.DWORD, ctypes.c_int, ctypes.c_int, wintypes.UINT]
u32.CreateIconFromResourceEx.restype = wintypes.HICON
u32.DestroyIcon.argtypes = [wintypes.HICON]
u32.DrawIconEx.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int, wintypes.HICON, ctypes.c_int, ctypes.c_int, wintypes.UINT, wintypes.HBRUSH, wintypes.UINT]
u32.DrawIconEx.restype = wintypes.BOOL
u32.LoadImageW.argtypes = [wintypes.HINSTANCE, wintypes.LPCWSTR, wintypes.UINT, ctypes.c_int, ctypes.c_int, wintypes.UINT]
u32.LoadImageW.restype = wintypes.HANDLE
u32.LookupIconIdFromDirectoryEx.argtypes = [ctypes.c_void_p, wintypes.BOOL, ctypes.c_int, ctypes.c_int, wintypes.UINT]
u32.LookupIconIdFromDirectoryEx.restype = ctypes.c_int

class ICONINFO(ctypes.Structure):
    _fields_ = [("fIcon", wintypes.BOOL), ("xHotspot", wintypes.DWORD), ("yHotspot", wintypes.DWORD), ("hbmMask", wintypes.HBITMAP), ("hbmColor", wintypes.HBITMAP)]
u32.GetIconInfo.argtypes = [wintypes.HICON, ctypes.POINTER(ICONINFO)]
u32.GetIconInfo.restype = wintypes.BOOL

class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wintypes.DWORD), ("biWidth", wintypes.LONG), ("biHeight", wintypes.LONG),
        ("biPlanes", wintypes.WORD), ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
        ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", wintypes.LONG), ("biYPelsPerMeter", wintypes.LONG),
        ("biClrUsed", wintypes.DWORD), ("biClrImportant", wintypes.DWORD),
    ]

g32.CreateCompatibleDC.argtypes = [wintypes.HDC]
g32.CreateCompatibleDC.restype = wintypes.HDC
g32.DeleteDC.argtypes = [wintypes.HDC]
g32.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
g32.SelectObject.restype = wintypes.HGDIOBJ
g32.DeleteObject.argtypes = [wintypes.HGDIOBJ]
g32.CreateDIBSection.argtypes = [wintypes.HDC, ctypes.c_void_p, wintypes.UINT, ctypes.POINTER(ctypes.c_void_p), wintypes.HANDLE, wintypes.DWORD]
g32.CreateDIBSection.restype = wintypes.HBITMAP

def render_hicon(hicon, w, h, bg):
    hdc = g32.CreateCompatibleDC(None)
    bmi = BITMAPINFOHEADER()
    bmi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bmi.biWidth = w
    bmi.biHeight = -h
    bmi.biPlanes = 1
    bmi.biBitCount = 32
    bmi.biCompression = 0
    bits = ctypes.c_void_p()
    hbmp = g32.CreateDIBSection(hdc, ctypes.byref(bmi), 0, ctypes.byref(bits), None, 0)
    old = g32.SelectObject(hdc, hbmp)
    px = bytes((bg[2], bg[1], bg[0], 255)) * (w * h)
    ctypes.memmove(bits.value, px, len(px))
    u32.DrawIconEx(hdc, 0, 0, hicon, w, h, 0, None, 3)
    out = ctypes.string_at(bits.value, w * h * 4)
    g32.SelectObject(hdc, old)
    g32.DeleteObject(hbmp)
    g32.DeleteDC(hdc)
    return out

def render_entry_payload(payload, is_icon, w, h, bg):
    buf = (ctypes.c_ubyte * len(payload)).from_buffer_copy(payload)
    hicon = u32.CreateIconFromResourceEx(buf, len(payload), is_icon, 0x00030000, w, h, 0)
    if not hicon:
        return None
    try:
        return render_hicon(hicon, w, h, bg)
    finally:
        u32.DestroyIcon(hicon)

def extract_first_ico(pe_path):
    hmod = k32.LoadLibraryExW(pe_path, None, LOAD_LIBRARY_AS_DATAFILE)
    if not hmod:
        return None
    try:
        found = []
        @ENUMRESNAMEPROCW
        def cb(hm, rt, name, lp):
            if name < 0x10000:
                found.append(int(name))
            else:
                found.append(ctypes.wstring_at(name))
            return False
        k32.EnumResourceNamesW(hmod, ctypes.c_void_p(RT_GROUP_ICON), cb, None)
        if not found:
            return None
        gname = found[0]
        g_arg = ctypes.c_void_p(gname) if isinstance(gname, int) else ctypes.c_wchar_p(gname)
        hr = k32.FindResourceW(hmod, g_arg, ctypes.c_void_p(RT_GROUP_ICON))
        if not hr:
            return None
        hg = k32.LoadResource(hmod, hr)
        sz = k32.SizeofResource(hmod, hr)
        ptr = k32.LockResource(hg)
        if not ptr or sz < 6:
            return None
        gdata = ctypes.string_at(ptr, sz)
        resv, typ, cnt = struct.unpack_from("<HHH", gdata, 0)
        if resv != 0 or typ != 1 or cnt == 0 or sz < 6 + cnt * 14:
            return None
        entries = []
        for i in range(cnt):
            w, h, cc, r, pl, bpp, bsz, rid = struct.unpack_from("<BBBBHHIH", gdata, 6 + i * 14)
            ihr = k32.FindResourceW(hmod, ctypes.c_void_p(rid), ctypes.c_void_p(RT_ICON))
            if not ihr:
                return None
            ihg = k32.LoadResource(hmod, ihr)
            isz = k32.SizeofResource(hmod, ihr)
            iptr = k32.LockResource(ihg)
            if not iptr or isz == 0:
                return None
            entries.append((w, h, cc, r, pl, bpp, ctypes.string_at(iptr, isz)))
        ico = bytearray(struct.pack("<HHH", 0, 1, len(entries)))
        off = 6 + len(entries) * 16
        for w, h, cc, r, pl, bpp, payload in entries:
            ico.extend(struct.pack("<BBBBHHII", w, h, cc, r, pl, bpp, len(payload), off))
            off += len(payload)
        for _, _, _, _, _, _, payload in entries:
            ico.extend(payload)
        return bytes(ico), [(w or 256, h or 256, payload) for w, h, _, _, _, _, payload in entries]
    finally:
        k32.FreeLibrary(hmod)

req = json.loads(sys.stdin.read())
cmd = req["cmd"]
if cmd == "extract50":
    sys32 = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32")
    names = sorted(f for f in os.listdir(sys32) if f.lower().endswith((".exe", ".dll")))
    out = []
    for name in names:
        if len(out) >= 50:
            break
        res = extract_first_ico(os.path.join(sys32, name))
        if not res:
            continue
        ico_bytes, entries = res
        renders = []
        ok = True
        for w, h, payload in entries:
            # Resolve true payload size for PNG/DIB so DrawIconEx draws at exact native size
            pw, ph = w, h
            if payload[:8] == b"\x89PNG\r\n\x1a\n" and len(payload) >= 24:
                pw, ph = struct.unpack(">II", payload[16:24])
            elif len(payload) >= 12:
                bi_sz, bw, bh = struct.unpack("<Iii", payload[:12])
                if bi_sz in (40, 108, 124) and bw > 0 and bh >= 2 and (bh & 1) == 0:
                    pw, ph = bw, bh // 2
            r0 = render_entry_payload(payload, True, pw, ph, (0, 0, 0))
            r1 = render_entry_payload(payload, True, pw, ph, (255, 255, 255))
            if r0 is None or r1 is None:
                ok = False
                break
            renders.append({
                "w": pw, "h": ph,
                "black": base64.b64encode(r0).decode("ascii"),
                "white": base64.b64encode(r1).decode("ascii"),
            })
        if ok and renders:
            out.append({"name": name, "ico": base64.b64encode(ico_bytes).decode("ascii"), "entries": renders})
    print(json.dumps(out))
elif cmd == "lookup100":
    ans = []
    for case in req["cases"]:
        is_icon = case["is_icon"]
        entries = case["entries"]
        buf = bytearray(struct.pack("<HHH", 0, 1 if is_icon else 2, len(entries)))
        for idx, (dw, dh, cc, pl, bpp) in enumerate(entries, 1):
            if is_icon:
                buf.extend(struct.pack("<BBBBHHIH", dw & 255, dh & 255, cc & 255, 0, pl, bpp, 100, idx))
            else:
                buf.extend(struct.pack("<HHHHIH", dw, dh * 2, pl, bpp, 100, idx))
        raw = (ctypes.c_ubyte * len(buf)).from_buffer_copy(buf)
        rid = u32.LookupIconIdFromDirectoryEx(raw, is_icon, case["tw"], case["th"], 0)
        ans.append(rid - 1)
    print(json.dumps(ans))
elif cmd == "load_verify":
    results = []
    for item in req["items"]:
        img_type = 1 if item["is_icon"] else 2
        h = u32.LoadImageW(None, item["path"], img_type, item["w"], item["h"], 0x00000010)
        if not h:
            results.append({"ok": False})
            continue
        try:
            ii = ICONINFO()
            got_ii = bool(u32.GetIconInfo(h, ctypes.byref(ii)))
            if got_ii:
                if ii.hbmMask: g32.DeleteObject(ii.hbmMask)
                if ii.hbmColor: g32.DeleteObject(ii.hbmColor)
            r0 = render_hicon(h, item["w"], item["h"], (0, 0, 0))
            r1 = render_hicon(h, item["w"], item["h"], (255, 255, 255))
            results.append({
                "ok": got_ii,
                "fIcon": int(ii.fIcon),
                "hx": int(ii.xHotspot),
                "hy": int(ii.yHotspot),
                "black": base64.b64encode(r0).decode("ascii"),
                "white": base64.b64encode(r1).decode("ascii"),
            })
        finally:
            u32.DestroyIcon(h)
    print(json.dumps(results))
'''

        def call_win_oracle(payload_obj):
            py_cmd = [sys.executable, "-c", win_oracle_code] if os.name == "nt" else ["python.exe", "-c", win_oracle_code]
            cp = subprocess.run(
                py_cmd,
                input=json.dumps(payload_obj),
                capture_output=True,
                text=True,
                timeout=120,
            )
            self.assertEqual(cp.returncode, 0, f"Windows oracle failed:\n{cp.stderr}")
            return json.loads(cp.stdout)

        def assert_rendered_close(sdk_bgra: bytes, win_bgra: bytes, label: str, max_diff: int = 0):
            self.assertEqual(len(sdk_bgra), len(win_bgra), f"{label}: byte length mismatch")
            # Compare RGB channels (GDI DrawIconEx leaves dest alpha as 0 or 255 depending on 24/32-bpp path)
            worst = 0
            for i in range(0, len(sdk_bgra), 4):
                for c in range(3):
                    d = abs(sdk_bgra[i + c] - win_bgra[i + c])
                    if d > worst:
                        worst = d
            side = int(round((len(sdk_bgra) // 4) ** 0.5))
            if side * side * 4 == len(sdk_bgra):
                dump_visual_case(
                    "test_ico_and_cur_oracle",
                    label,
                    sdk_bgra,
                    win_bgra,
                    side,
                    side,
                    passed=(worst <= max_diff),
                    detail=f"worst={worst}/{max_diff}",
                    limit=max_diff,
                )
            self.assertLessEqual(worst, max_diff, f"{label}: max RGB diff {worst} > {max_diff}")

        def win_path(p: Path) -> str:
            if os.name == "nt":
                return str(p)
            return subprocess.run(["wslpath", "-w", str(p)], capture_output=True, text=True, check=True).stdout.strip()

        try:
            # 2. 50 distinct Windows programs: every enumerated entry matches Windows DrawIconEx on black & white.
            prog50 = call_win_oracle({"cmd": "extract50"})
            self.assertEqual(len(prog50), 50, f"expected 50 Windows programs, got {len(prog50)}")
            self.assertEqual(len({p["name"].lower() for p in prog50}), 50)
            total_entries_checked = 0
            for prog in prog50:
                ico_bytes = base64.b64decode(prog["ico"])
                err, typ, listed = sdk_list(ico_bytes)
                self.assertEqual((err, typ, len(listed)), (0, 1, len(prog["entries"])), f"{prog['name']} list mismatch")
                for e_idx, w_ent in enumerate(prog["entries"]):
                    e0, w0, h0, s_blk = sdk_composite(ico_bytes, e_idx, (0, 0, 0))
                    e1, w1, h1, s_wht = sdk_composite(ico_bytes, e_idx, (255, 255, 255))
                    self.assertEqual((e0, e1), (0, 0), f"{prog['name']}[{e_idx}] decode failed")
                    self.assertEqual((w0, h0, w1, h1), (w_ent["w"], w_ent["h"], w_ent["w"], w_ent["h"]))
                    assert_rendered_close(s_blk, base64.b64decode(w_ent["black"]), f"{prog['name']}[{e_idx}] black")
                    assert_rendered_close(s_wht, base64.b64decode(w_ent["white"]), f"{prog['name']}[{e_idx}] white")
                    total_entries_checked += 1
            self.assertGreaterEqual(total_entries_checked, 50)

            # 3. Synthetic asymmetric fixtures for all 6 DIB depths (1, 4, 8, 16, 24, 32-mixed, 32-zero-alpha),
            #    odd width 13x11, both BGRA8 and RGBA8 output formats.
            for bpp, zero32 in [(1, False), (4, False), (8, False), (16, False), (24, False), (32, False), (32, True)]:
                ico_b, exp_bgra = self._build_synthetic_dib(13, 11, bpp, zero_alpha_32=zero32)
                err, w, h, _, _, _, px_bgra, inv, mis = sdk_decode(ico_b, 0, fmt=0)
                self.assertEqual((err, w, h, mis), (0, 13, 11, 0), f"depth {bpp} (zero32={zero32}) BGRA failed")
                self.assertEqual(px_bgra, exp_bgra, f"depth {bpp} (zero32={zero32}) BGRA pixels mismatch")
                err_r, wr, hr, _, _, _, px_rgba, _, mis_r = sdk_decode(ico_b, 0, fmt=1)
                self.assertEqual((err_r, wr, hr, mis_r), (0, 13, 11, 0))
                exp_rgba = bytearray(len(exp_bgra))
                exp_rgba[0::4] = exp_bgra[2::4]
                exp_rgba[1::4] = exp_bgra[1::4]
                exp_rgba[2::4] = exp_bgra[0::4]
                exp_rgba[3::4] = exp_bgra[3::4]
                self.assertEqual(px_rgba, bytes(exp_rgba), f"depth {bpp} RGBA mismatch")

            # 4. Installed inverted cursor aero_link_i.cur: decode, composite on black & white, re-encode with invert_mask,
            #    and verify Windows LoadImageW + GetIconInfo + DrawIconEx matches on both backgrounds.
            cur_path = Path(r"C:\Windows\Cursors\aero_link_i.cur") if os.name == "nt" else Path("/mnt/c/Windows/Cursors/aero_link_i.cur")
            if cur_path.exists():
                cur_bytes = cur_path.read_bytes()
                err, typ, listed = sdk_list(cur_bytes)
                self.assertEqual((err, typ), (0, 2))
                err, cw, ch, chx, chy, has_inv, cpx, cinv, mis = sdk_decode(cur_bytes, 0, fmt=0)
                self.assertEqual((err, mis), (0, 0))
                self.assertEqual(has_inv, 1, "aero_link_i.cur must report has_invert_mask=true")
                self.assertGreater(len(cinv), 0)
                # Composite onto black & white and compare with Windows LoadImageW + DrawIconEx
                _, _, _, s_blk = sdk_composite(cur_bytes, 0, (0, 0, 0))
                _, _, _, s_wht = sdk_composite(cur_bytes, 0, (255, 255, 255))
                # Re-encode with invert_mask into a temp .cur and verify both original and re-encoded in Windows
                enc_err, enc_leak, re_cur = sdk_encode(2, [(cw, ch, chx, chy, 1, 0, cpx, cinv)])
                self.assertEqual((enc_err, enc_leak), (0, 0))
                with tempfile.TemporaryDirectory() as td:
                    re_path = Path(td) / "re_aero_link_i.cur"
                    re_path.write_bytes(re_cur)
                    wres = call_win_oracle({
                        "cmd": "load_verify",
                        "items": [
                            {"path": win_path(cur_path), "is_icon": False, "w": cw, "h": ch},
                            {"path": win_path(re_path), "is_icon": False, "w": cw, "h": ch},
                        ],
                    })
                    for idx_r, wr in enumerate(wres):
                        self.assertTrue(wr["ok"])
                        self.assertEqual((wr["fIcon"], wr["hx"], wr["hy"]), (0, chx, chy))
                        assert_rendered_close(s_blk, base64.b64decode(wr["black"]), f"aero_link_i[{idx_r}] black", max_diff=0)
                        assert_rendered_close(s_wht, base64.b64decode(wr["white"]), f"aero_link_i[{idx_r}] white", max_diff=0)

            # 5. 100-size chooser oracle against live Windows user32!LookupIconIdFromDirectoryEx.
            #    Tests ICO and CUR directories, competing sizes vs depths, repeated sizes, between sizes, rectangular targets, scales.
            dir_sets = [
                (True, [(16, 16, 16, 1, 4), (16, 16, 0, 1, 8), (16, 16, 0, 1, 32), (24, 24, 0, 1, 32),
                        (32, 32, 16, 1, 4), (32, 32, 0, 1, 32), (48, 48, 0, 1, 32), (64, 64, 0, 1, 32), (256, 256, 0, 1, 32)]),
                (True, [(16, 16, 0, 1, 32), (32, 32, 16, 1, 4), (48, 48, 0, 1, 8), (48, 48, 0, 1, 24), (48, 48, 0, 1, 32)]),
                (True, [(32, 16, 0, 1, 32), (16, 32, 0, 1, 32), (32, 32, 0, 1, 8), (32, 32, 0, 1, 32)]),
                (False, [(32, 32, 0, 1, 1), (48, 48, 0, 1, 1), (64, 64, 0, 1, 1), (96, 96, 0, 1, 1), (128, 128, 0, 1, 1)]),
            ]
            scales = [100, 125, 150, 175, 200, 250, 300]
            lookup_cases = []
            seen_targets = set()
            # Generate 100 strictly distinct (tw, th) target sizes across all 4 directories and scales,
            # placing rectangular ICO targets first so non-square dimensions are always exercised.
            cand_pairs = [
                (16, 12), (24, 16), (32, 16), (16, 32), (48, 24), (24, 48), (64, 32), (32, 64), (96, 48), (48, 96),
            ]
            for base in range(8, 220):
                cand_pairs.append((base, base))
            for idx_p, (lw, lh) in enumerate(cand_pairs):
                if len(lookup_cases) >= 100:
                    break
                ds_idx = len(lookup_cases)
                is_icon, ents = dir_sets[ds_idx % len(dir_sets)]
                if not is_icon and lw != lh:
                    # Use the rectangular ICO directory (index 2) for non-square targets
                    is_icon, ents = dir_sets[2]
                sc = scales[ds_idx % len(scales)]
                tw = max(1, (lw * sc + 50) // 100)
                th = max(1, (lh * sc + 50) // 100)
                if (tw, th) in seen_targets:
                    continue
                seen_targets.add((tw, th))
                lookup_cases.append({"is_icon": is_icon, "entries": ents, "lw": lw, "lh": lh, "sc": sc, "tw": tw, "th": th})
            self.assertEqual(len(lookup_cases), 100)
            self.assertEqual(len(seen_targets), 100, "chooser oracle must exercise 100 strictly distinct target sizes")
            self.assertTrue(any(c["tw"] != c["th"] for c in lookup_cases), "chooser oracle must include rectangular targets")
            win_choices = call_win_oracle({"cmd": "lookup100", "cases": lookup_cases})
            self.assertEqual(len(win_choices), 100)
            for i_c, case in enumerate(lookup_cases):
                sdk_c = sdk_choose_scaled(case["entries"], case["lw"], case["lh"], case["sc"], sbpp=32)
                self.assertEqual(sdk_c, win_choices[i_c], f"chooser case {i_c} ({case['lw']}x{case['lh']}@{case['sc']}%): sdk={sdk_c} != win={win_choices[i_c]}")
            # Also verify non-32 screen_bpp preference: equal-size lower-depth wins, while large size match still wins.
            self.assertEqual(sdk_choose_scaled([(32, 32, 0, 1, 32), (32, 32, 0, 1, 8)], 32, 32, 100, sbpp=8), 1)
            self.assertEqual(sdk_choose_scaled([(32, 32, 0, 1, 24), (32, 32, 0, 1, 8)], 32, 32, 100, sbpp=16), 1)
            self.assertEqual(sdk_choose_scaled([(32, 32, 0, 1, 4), (32, 32, 0, 1, 32)], 32, 32, 100, sbpp=24), 0)
            self.assertEqual(sdk_choose_scaled([(256, 256, 0, 1, 32), (32, 32, 0, 1, 24)], 256, 256, 100, sbpp=24), 0)

            # 6. Writer verification: multi-size ICO (distinct patterns per size, DIB + 256x256 opaque low-color PNG +
            #    256x256 translucent PNG with color-type-6 8-bit IHDR), multi-entry CUR with distinct hotspots,
            #    and all-transparent colored source (zero hidden-RGB leak in Windows DrawIconEx).
            def make_pattern_rgba(w: int, h: int, seed: int, opaque: bool = False) -> bytes:
                b = bytearray(w * h * 4)
                for y in range(h):
                    for x in range(w):
                        o = (y * w + x) * 4
                        if opaque:
                            c = (220, 40, 60, 255) if ((x // 8 + y // 8 + seed) & 1) else (30, 140, 210, 255)
                        else:
                            a = 0 if (x < 2 or y < 2) else (160 if ((x + y) & 1) else 255)
                            c = ((x * 9 + seed * 37) & 255, (y * 11 + seed * 53) & 255, ((x ^ y) * 7 + seed * 19) & 255, a)
                        b[o : o + 4] = bytes(c)
                return bytes(b)

            ico_items = [
                (16, 16, 0, 0, 0, 1, make_pattern_rgba(16, 16, 1), None),
                (32, 32, 0, 0, 0, 1, make_pattern_rgba(32, 32, 2), None),
                (48, 48, 0, 0, 0, 1, make_pattern_rgba(48, 48, 3), None),
                (256, 256, 0, 0, 0, 1, make_pattern_rgba(256, 256, 4, opaque=True), None),
                (256, 256, 0, 0, 2, 1, make_pattern_rgba(256, 256, 5, opaque=False), None),
            ]
            e_ico, l_ico, multi_ico = sdk_encode(1, ico_items)
            self.assertEqual((e_ico, l_ico), (0, 0))
            # Verify both 256x256 PNG payloads have 8-bit color-type-6 RGBA IHDR
            for ent_i in (3, 4):
                off = struct.unpack_from("<I", multi_ico, 6 + ent_i * 16 + 12)[0]
                self.assertEqual(multi_ico[off : off + 8], b"\x89PNG\r\n\x1a\n")
                self.assertEqual((multi_ico[off + 24], multi_ico[off + 25]), (8, 6), "PNG icon entry must be 8-bit RGBA (ct=6)")

            cur_items = [
                (16, 16, 3, 5, 1, 1, make_pattern_rgba(16, 16, 11), None),
                (32, 32, 15, 27, 1, 1, make_pattern_rgba(32, 32, 12), None),
            ]
            e_cur, l_cur, multi_cur = sdk_encode(2, cur_items)
            self.assertEqual((e_cur, l_cur), (0, 0))
            # Verify listed & decoded hotspots for every CUR entry
            le, lt, l_cur_ents = sdk_list(multi_cur)
            self.assertEqual((le, lt, len(l_cur_ents)), (0, 2, 2))
            self.assertEqual((l_cur_ents[0][8], l_cur_ents[0][9]), (3, 5))
            self.assertEqual((l_cur_ents[1][8], l_cur_ents[1][9]), (15, 27))

            # All-transparent colored source (RGBA 255, 0, 128, 0)
            trans_px = bytes((255, 0, 128, 0)) * (16 * 16)
            e_tr, l_tr, trans_ico = sdk_encode(1, [(16, 16, 0, 0, 1, 1, trans_px, None)])
            self.assertEqual((e_tr, l_tr), (0, 0))

            with tempfile.TemporaryDirectory() as td:
                p_ico = Path(td) / "multi.ico"
                p_ico_png_op = Path(td) / "png256_opaque.ico"
                p_ico_png_tr = Path(td) / "png256_trans.ico"
                p_cur = Path(td) / "multi.cur"
                p_tr = Path(td) / "trans_colored.ico"
                p_ico.write_bytes(multi_ico)
                _, _, png_op_single = sdk_encode(1, [ico_items[3]])
                _, _, png_tr_single = sdk_encode(1, [ico_items[4]])
                p_ico_png_op.write_bytes(png_op_single)
                p_ico_png_tr.write_bytes(png_tr_single)
                p_cur.write_bytes(multi_cur)
                p_tr.write_bytes(trans_ico)

                w_verify = call_win_oracle({
                    "cmd": "load_verify",
                    "items": [
                        {"path": win_path(p_ico), "is_icon": True, "w": 16, "h": 16},
                        {"path": win_path(p_ico), "is_icon": True, "w": 32, "h": 32},
                        {"path": win_path(p_ico), "is_icon": True, "w": 48, "h": 48},
                        {"path": win_path(p_ico_png_op), "is_icon": True, "w": 256, "h": 256},
                        {"path": win_path(p_ico_png_tr), "is_icon": True, "w": 256, "h": 256},
                        {"path": win_path(p_cur), "is_icon": False, "w": 16, "h": 16},
                        {"path": win_path(p_cur), "is_icon": False, "w": 32, "h": 32},
                        {"path": win_path(p_tr), "is_icon": True, "w": 16, "h": 16},
                    ],
                })
                def expected_bgra_over_bg(src_rgba: bytes, bg: tuple[int, int, int]) -> bytes:
                    out = bytearray(len(src_rgba))
                    for i in range(0, len(src_rgba), 4):
                        sr, sg, sb, sa = src_rgba[i], src_rgba[i + 1], src_rgba[i + 2], src_rgba[i + 3]
                        ia = 255 - sa
                        out[i + 0] = (sb * sa) // 255 + (bg[2] * ia) // 255
                        out[i + 1] = (sg * sa) // 255 + (bg[1] * ia) // 255
                        out[i + 2] = (sr * sa) // 255 + (bg[0] * ia) // 255
                        out[i + 3] = 255
                    return bytes(out)

                # Check multi.ico 16, 32, 48, 256 opaque PNG, 256 trans PNG directly against original source RGBA pixels!
                for i_sz, (src_data, ent_i, orig_rgba) in enumerate([
                    (multi_ico, 0, ico_items[0][6]),
                    (multi_ico, 1, ico_items[1][6]),
                    (multi_ico, 2, ico_items[2][6]),
                    (png_op_single, 0, ico_items[3][6]),
                    (png_tr_single, 0, ico_items[4][6]),
                ]):
                    self.assertTrue(w_verify[i_sz]["ok"])
                    self.assertEqual(w_verify[i_sz]["fIcon"], 1)
                    exp_blk = expected_bgra_over_bg(orig_rgba, (0, 0, 0))
                    exp_wht = expected_bgra_over_bg(orig_rgba, (255, 255, 255))
                    assert_rendered_close(exp_blk, base64.b64decode(w_verify[i_sz]["black"]), f"written_ico[{i_sz}] win vs src black")
                    assert_rendered_close(exp_wht, base64.b64decode(w_verify[i_sz]["white"]), f"written_ico[{i_sz}] win vs src white")
                    _, _, _, s_blk = sdk_composite(src_data, ent_i, (0, 0, 0))
                    _, _, _, s_wht = sdk_composite(src_data, ent_i, (255, 255, 255))
                    assert_rendered_close(s_blk, exp_blk, f"written_ico[{i_sz}] sdk vs src black", max_diff=0)
                    assert_rendered_close(s_wht, exp_wht, f"written_ico[{i_sz}] sdk vs src white", max_diff=0)
                # Check multi.cur 16x16 (3,5) and 32x32 (15,27) directly against original source RGBA pixels!
                for idx_c, (exp_hx, exp_hy, orig_rgba) in enumerate([(3, 5, cur_items[0][6]), (15, 27, cur_items[1][6])]):
                    vr = w_verify[5 + idx_c]
                    self.assertTrue(vr["ok"])
                    self.assertEqual((vr["fIcon"], vr["hx"], vr["hy"]), (0, exp_hx, exp_hy))
                    exp_blk = expected_bgra_over_bg(orig_rgba, (0, 0, 0))
                    exp_wht = expected_bgra_over_bg(orig_rgba, (255, 255, 255))
                    assert_rendered_close(exp_blk, base64.b64decode(vr["black"]), f"written_cur[{idx_c}] win vs src black")
                    assert_rendered_close(exp_wht, base64.b64decode(vr["white"]), f"written_cur[{idx_c}] win vs src white")
                    _, _, _, s_blk = sdk_composite(multi_cur, idx_c, (0, 0, 0))
                    _, _, _, s_wht = sdk_composite(multi_cur, idx_c, (255, 255, 255))
                    assert_rendered_close(s_blk, exp_blk, f"written_cur[{idx_c}] sdk vs src black", max_diff=0)
                    assert_rendered_close(s_wht, exp_wht, f"written_cur[{idx_c}] sdk vs src white", max_diff=0)
                # Check all-transparent colored ICO leaves white background 100% untouched (no XOR leak!)
                tr_vr = w_verify[7]
                self.assertTrue(tr_vr["ok"])
                white_expected = bytes((255, 255, 255, 255)) * (16 * 16)
                assert_rendered_close(white_expected, base64.b64decode(tr_vr["white"]), "all-transparent colored ICO white bg", max_diff=0)
        except Exception:
            killed = True
            reap_proc()
            raise
        finally:
            watchdog.cancel()
            if proc.stdin:
                proc.stdin.close()
            if proc.stdout:
                proc.stdout.close()
            try:
                proc.wait(timeout=30)
            except subprocess.TimeoutExpired:
                killed = True
                reap_proc()
                proc.wait(timeout=5)
                raise
            err_text = proc.stderr.read().decode("utf-8", "replace") if proc.stderr else ""
            if proc.stderr:
                proc.stderr.close()
            if not killed:
                self.assertEqual(proc.returncode, 0, err_text)


@unittest.skipUnless(os.name == "nt" or "microsoft" in platform.release().lower(), "needs Windows, directly or through WSL")
class InputFocus(unittest.TestCase):
    def test_input_focus_and_window_layer(self):
        """D01 T01 s6: portable input/focus/focus-visual suite, rendered BGRA sanity, and Tier 1 window-input imports."""
        exe = BUILD / "test" / "test-input-focus.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test_input_focus: ALL PASSED", res.stdout)

        def win_path(p: Path) -> str:
            if os.name == "nt":
                return str(p)
            return subprocess.run(["wslpath", "-w", str(p)], capture_output=True, text=True, check=True).stdout.strip()

        with tempfile.TemporaryDirectory() as td:
            # WinUI FocusStrokeColorOuter / FocusStrokeColorInner composited over theme ground:
            # Dark (#202020): outer=#FFFFFFFF -> (255,255,255), inner=#B3000000 -> (10,10,10)
            # Light (#F3F3F3): outer=#E4000000 -> (26,26,26), inner=#B3FFFFFF -> (251,251,251)
            for theme, bg_rgb, prim_rgb, sec_rgb in (
                ("dark", (0x20, 0x20, 0x20), (255, 255, 255), (10, 10, 10)),
                ("light", (0xF3, 0xF3, 0xF3), (26, 26, 26), (251, 251, 251)),
            ):
                out_bgra = Path(td) / f"focus_{theme}.bgra"
                rr = subprocess.run(
                    [str(exe), "--render-focus", theme, win_path(out_bgra)],
                    capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30,
                )
                self.assertEqual(rr.returncode, 0, rr.stdout + rr.stderr)
                raw = out_bgra.read_bytes()
                self.assertEqual(len(raw), 160 * 64 * 4)
                # Straight top edge at x=80: outer primary ring is outside button top (y=16), inner secondary ring is between primary and button.
                col = [(raw[(y * 160 + 80) * 4 + 2], raw[(y * 160 + 80) * 4 + 1], raw[(y * 160 + 80) * 4 + 0]) for y in range(10, 18)]
                self.assertTrue(any(c == bg_rgb for c in col), f"{theme}: missing background above ring: {col}")
                self.assertTrue(any(max(abs(c[i] - prim_rgb[i]) for i in range(3)) <= 2 for c in col),
                                f"{theme}: missing primary focus ring above button: {col}")
                self.assertTrue(any(max(abs(c[i] - sec_rgb[i]) for i in range(3)) <= 2 for c in col),
                                f"{theme}: missing secondary focus ring above button: {col}")

        # Tier 1 window-input fixture must be built and stay within abi/tiers.json Tier 1 imports.
        win_exe = BUILD / "test" / "test-window-input.exe"
        self.assertTrue(win_exe.exists(), f"missing {win_exe}; run tools/build.py first")
        chk = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "check_imports.py"),
             "--tier", "1",
             "--allow-test-build",
             str(win_exe)],
            capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30,
        )
        self.assertEqual(chk.returncode, 0, chk.stdout + chk.stderr)


class IconSet(unittest.TestCase):
    def test_icon_generator_drift_and_template_guard(self):
        """D01 T02 s6: icon data drift check, manifest mirror preservation, 216 ICON_GLYPHS, and PINNED_ICON_PATH_SLOTS refusal."""
        chk = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "winui" / "icons.py"), "--check"],
            capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30,
        )
        self.assertEqual(chk.returncode, 0, chk.stdout + chk.stderr)

        manifest = json.loads((ROOT / "icons" / "manifest.json").read_text(encoding="utf-8"))
        aliases = json.loads((ROOT / "icons" / "legacy-aliases.json").read_text(encoding="utf-8"))
        self.assertEqual(len(manifest), 203)
        self.assertEqual(len(aliases), 13)
        for entry in manifest:
            self.assertIsInstance(entry.get("mirror"), bool, f"missing boolean mirror on {entry.get('name')}")

        # Verify templates.py dynamically loads all 216 codepoints and refuses changed icon-slot path literals with file:line.
        import importlib.util
        spec = importlib.util.spec_from_file_location("winui_templates", ROOT / "tools" / "winui" / "templates.py")
        tpl_mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(tpl_mod)
        self.assertEqual(len(tpl_mod.ICON_GLYPHS), 216)
        self.assertIn("CheckGlyph", tpl_mod.PINNED_ICON_PATH_SLOTS)
        self.assertIn("SelectedGlyph", tpl_mod.PINNED_ICON_PATH_SLOTS)
        self.assertIn("Path.Data", tpl_mod.PINNED_ICON_PATH_SLOTS)

        # Planted icon-table drift test: mutating a copy of ui/icon_data.h must make icons.py --check fail non-zero.
        with tempfile.TemporaryDirectory() as td_drift:
            mut_h = Path(td_drift) / "icon_data.h"
            mut_h.write_text((ROOT / "ui" / "icon_data.h").read_text(encoding="utf-8") + "\n/* drift */\n", encoding="utf-8")
            drift_res = subprocess.run(
                [sys.executable, str(ROOT / "tools" / "winui" / "icons.py"), "--check",
                 "--h", str(mut_h), "--c", str(ROOT / "ui" / "icon_data.c")],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30,
            )
            self.assertNotEqual(drift_res.returncode, 0, "planted icon_data.h drift must fail icons.py --check")

        with tempfile.TemporaryDirectory() as td:
            fake_xaml = Path(td) / "dxaml" / "xcp" / "dxaml" / "themes" / "generic.xaml"
            fake_xaml.parent.mkdir(parents=True, exist_ok=True)
            fake_xaml.write_text(
                '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"'
                ' xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">\n'
                '  <Path x:Name="CheckGlyph" Data="M 0,0 L 10,10 Z" />\n'
                '</ResourceDictionary>\n',
                encoding="utf-8",
            )
            with self.assertRaises(tpl_mod.TemplateError) as ctx:
                tpl_mod.validate_corpus_paths(Path(td))
            msg = str(ctx.exception)
            self.assertIn("generic.xaml:2", msg)
            self.assertIn("CheckGlyph", msg)

            # Setter Target="CheckGlyph.Data" must also be caught by PINNED_ICON_PATH_SLOTS.
            fake_xaml.write_text(
                '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"'
                ' xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">\n'
                '  <Setter Target="CheckGlyph.Data" Value="M 0,0 L 10,10 Z" />\n'
                '</ResourceDictionary>\n',
                encoding="utf-8",
            )
            with self.assertRaises(tpl_mod.TemplateError) as ctx2:
                tpl_mod.validate_corpus_paths(Path(td))
            msg2 = str(ctx2.exception)
            self.assertIn("generic.xaml:2", msg2)
            self.assertIn("CheckGlyph.Data", msg2)

            # Ordinary Path with literal empty Data="" is accepted by both validate_corpus_paths and Compiler.parse_value.
            fake_xaml.write_text(
                '<ResourceDictionary xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"'
                ' xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">\n'
                '  <Path Data="" />\n'
                '</ResourceDictionary>\n',
                encoding="utf-8",
            )
            self.assertEqual(tpl_mod.validate_corpus_paths(Path(td)), 1)

        # Literal empty Path.Data="" compiles cleanly to a 0-segment empty path (blank even in debug).
        compiler = tpl_mod.Compiler(ROOT / "ui" / "theme_data.c")
        empty_val = compiler.parse_value("", "Data", "empty.xaml", 2)
        self.assertEqual(empty_val["kind"], "ASTRA_TVAL_PATH")
        self.assertEqual(empty_val["b"], 0)

        # Verify elliptical arcs were lowered to cubics at generation time (0 ASTRA_PATH_ARC segments in icon_data.c).
        icon_data_c = (ROOT / "ui" / "icon_data.c").read_text(encoding="utf-8")
        self.assertEqual(icon_data_c.count("    {4,"), 0, "ui/icon_data.c must contain 0 runtime ARC segments")

    @unittest.skipUnless(os.name == "nt" or "microsoft" in platform.release().lower(), "needs Windows, directly or through WSL")
    def test_icon_renderer_all_818_variants_and_c_suite(self):
        """D01 T02 s6: C icon suite + all 818 authored variants compared to resvg_py over non-black ground with planted-fault checks."""
        import io
        import re
        import struct
        import importlib.util
        import resvg_py
        from PIL import Image

        exe = BUILD / "test" / "test-icons.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test-icons OK", res.stdout)

        def win_path(p: Path) -> str:
            if os.name == "nt":
                return str(p)
            return subprocess.run(["wslpath", "-w", str(p)], capture_output=True, text=True, check=True).stdout.strip()

        spec = importlib.util.spec_from_file_location("winui_icons_gen", ROOT / "tools" / "winui" / "icons.py")
        icon_gen = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(icon_gen)
        manifest = json.loads((ROOT / "icons" / "manifest.json").read_text(encoding="utf-8"))
        ordered, _, _ = icon_gen.build_icon_mapping(manifest)
        id_to_entry = {idx: item[-1] for idx, item in enumerate(ordered, 1)}

        style_names = ("regular", "filled", "accent")
        bg_rgb = (0x24, 0x30, 0x40)
        bg_u32 = 0x00243040
        fg_hex = "#E8EEF5"
        acc_hex = "#0078D4"

        def compare_pixels(sdk_px, ref_rgb):
            tot = 0
            for i, (r2, g2, b2) in enumerate(ref_rgb):
                p = sdk_px[i]
                tot += abs(((p >> 16) & 0xFF) - r2) + abs(((p >> 8) & 0xFF) - g2) + abs((p & 0xFF) - b2)
            return tot / (len(ref_rgb) * 3.0)

        with tempfile.TemporaryDirectory() as td:
            dump_path = Path(td) / "icons_dump.bin"
            dr = subprocess.run(
                [str(exe), "--dump-all", win_path(dump_path)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
            )
            self.assertEqual(dr.returncode, 0, dr.stdout + dr.stderr)
            data = dump_path.read_bytes()

            # Independently verify all 203 manifest + 13 legacy alias codepoints via astra_icon_from_codepoint.
            cp_path = Path(td) / "icons_cp.bin"
            cr = subprocess.run(
                [str(exe), "--dump-codepoints", win_path(cp_path)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30,
            )
            self.assertEqual(cr.returncode, 0, cr.stdout + cr.stderr)
            cp_raw = cp_path.read_bytes()
            got_cp_map = {}
            for i in range(0, len(cp_raw), 8):
                cp_val, id_val = struct.unpack_from("<II", cp_raw, i)
                got_cp_map[cp_val] = id_val
            name_to_id = {item[-1]["name"]: idx for idx, item in enumerate(ordered, 1)}
            want_cp_map = {}
            for entry in manifest:
                want_cp_map[int(entry["codepoint"].removeprefix("U+"), 16)] = name_to_id[entry["name"]]
            aliases = json.loads((ROOT / "icons" / "legacy-aliases.json").read_text(encoding="utf-8"))
            for cp_hex, target_name in aliases.items():
                want_cp_map[int(cp_hex.removeprefix("U+"), 16)] = name_to_id[target_name]
            self.assertEqual(got_cp_map, want_cp_map, "astra_icon_from_codepoint must match all 203 manifest + 13 legacy aliases exactly")

            # Verify debug build (!defined(NDEBUG)) of public astra_icon_draw paints visible missing-icon box.
            cc = next((c for c in (LLVM / f"x86_64-w64-mingw32-clang{EXE}", LLVM / f"clang{EXE}") if c.is_file()), None)
            self.assertIsNotNone(cc, "missing llvm-mingw clang")
            if cc is not None:
                dbg_c = Path(td) / "dbg_icon_probe.c"
                dbg_exe = Path(td) / "dbg_icon_probe.exe"
                dbg_c.write_text(
                    '#include <astra-os/base.h>\n'
                    '#include <windows.h>\n'
                    '#include "icon.h"\n'
                    'static void *pa(void *c, size_t n){return HeapAlloc((HANDLE)c,0,n?n:1);}\n'
                    'static void *pr(void *c, void *p, size_t o, size_t n){(void)o;return p?HeapReAlloc((HANDLE)c,0,p,n?n:1):HeapAlloc((HANDLE)c,0,n?n:1);}\n'
                    'static void pf(void *c, void *p, size_t n){(void)n;if(p)HeapFree((HANDLE)c,0,p);}\n'
                    'int main(void){\n'
                    '  uint32_t buf[20*20]; for(int i=0;i<400;i++) buf[i]=0x00222222u;\n'
                    '  astra_surface s={buf,20,20,20,{ASTRA_DARK,{0}},ASTRA_ONE,NULL,NULL,NULL};\n'
                    '  astra_allocator a={pa,pr,pf,GetProcessHeap()};\n'
                    '  if(!astra_icon_draw(&s,a,ASTRA_ICON_NONE,ASTRA_ICON_REGULAR,(astra_rect){0,0,20*ASTRA_ONE,20*ASTRA_ONE},0xFFFF00FFu,0xFF0078D4u,false)) return 2;\n'
                    '  int ch=0; for(int i=0;i<400;i++) if(buf[i]!=0x00222222u) ch++;\n'
                    '  return (ch > 20) ? 0 : 3;\n'
                    '}\n',
                    encoding="utf-8",
                )
                b_res = subprocess.run(
                    [str(cc), "-UNDEBUG", "-std=gnu23", "-I", str(ROOT / "include"), "-I", str(ROOT / "ui"),
                     str(dbg_c), str(ROOT / "ui" / "icon.c"), str(BUILD / "libAstraOSUI.a"), "-o", str(dbg_exe)],
                    capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30,
                )
                self.assertEqual(b_res.returncode, 0, b_res.stdout + b_res.stderr)
                r_dbg = subprocess.run([str(dbg_exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
                self.assertEqual(r_dbg.returncode, 0, f"debug (!NDEBUG) astra_icon_draw missing box probe failed: rc={r_dbg.returncode}")

        off = 0
        compared = 0
        accent_checked = 0
        knockout_checked = 0
        planted_accent_sample = None
        planted_hole_sample = None
        planted_shift_sample = None

        def render_svg_rgb(svg_str, sz):
            png = bytes(resvg_py.svg_to_bytes(svg_string=svg_str))
            im = Image.open(io.BytesIO(png)).convert("RGBA")
            comp = Image.alpha_composite(Image.new("RGBA", (sz, sz), bg_rgb + (255,)), im).convert("RGB")
            return list(comp.get_flattened_data()) if hasattr(comp, "get_flattened_data") else list(comp.getdata())

        while off < len(data):
            icon_id, st, grid = struct.unpack_from("<HBB", data, off)
            off += 4
            n = grid * grid
            px = struct.unpack_from(f"<{n}I", data, off)
            off += n * 4

            entry = id_to_entry[icon_id]
            suffix = ".20.svg" if grid == 20 else ".svg"
            svg_path = ROOT / "icons" / style_names[st] / f"{entry['name']}{suffix}"
            svg_text = svg_path.read_text(encoding="utf-8").replace("currentColor", fg_hex)
            if st == 2:
                svg_text = re.sub(
                    r'<[^>]*data-layer="accent"[^>]*>',
                    lambda m: m.group(0).replace(fg_hex, acc_hex),
                    svg_text,
                )
            ref_rgb = render_svg_rgb(svg_text, grid)

            mae = compare_pixels(px, ref_rgb)
            self.assertLessEqual(
                mae, 12.0,
                f"{entry['name']} ({style_names[st]} {grid}px) MAE={mae:.2f} > 12.0",
            )

            # Accent variants must paint visible blue-channel-dominant accent pixels.
            if st == 2:
                has_accent_px = any(
                    ((p & 0xFF) > ((p >> 16) & 0xFF) + 40) and (p != bg_u32)
                    for p in px
                )
                self.assertTrue(has_accent_px, f"{entry['name']} accent {grid}px missing accent-colored pixels")
                accent_checked += 1
                if planted_accent_sample is None and grid == 20:
                    planted_accent_sample = (px, ref_rgb, svg_path)

            # Knocked-out glyphs (containing SVG <mask>) must preserve background at the exact cutout pixels
            # where stripping the mask would have painted ink over bg_rgb.
            if "<mask" in svg_text:
                unmasked_svg = re.sub(r'\s+mask="url\([^)]*\)"', "", svg_text)
                unmasked_rgb = render_svg_rgb(unmasked_svg, grid)
                cutout_indices = [
                    idx for idx in range(n)
                    if ref_rgb[idx] == bg_rgb and sum(abs(unmasked_rgb[idx][c] - bg_rgb[c]) for c in range(3)) > 120
                ]
                if cutout_indices:
                    cutout_err = sum(
                        abs(((px[idx] >> 16) & 0xFF) - bg_rgb[0])
                        + abs(((px[idx] >> 8) & 0xFF) - bg_rgb[1])
                        + abs((px[idx] & 0xFF) - bg_rgb[2])
                        for idx in cutout_indices
                    ) / (len(cutout_indices) * 3.0)
                    self.assertLessEqual(
                        cutout_err, 50.0,
                        f"{entry['name']} ({style_names[st]} {grid}px) cutout hole error={cutout_err:.2f} > 50.0",
                    )
                    knockout_checked += 1
                    if planted_hole_sample is None and len(cutout_indices) >= 4:
                        planted_hole_sample = (unmasked_rgb, cutout_indices)

            if entry["name"] == "Settings" and st == 0 and grid == 16:
                planted_shift_sample = (px, ref_rgb, grid)

            compared += 1

        self.assertEqual(compared, 818)
        self.assertGreater(accent_checked, 100)
        self.assertEqual(knockout_checked, 160)

        # Planted-fault 1: 1-pixel horizontal shift must fail the 12.0 MAE gate.
        self.assertIsNotNone(planted_shift_sample)
        s_px, s_ref, s_grid = planted_shift_sample
        shifted_px = [bg_u32 if (i % s_grid == 0) else s_px[i - 1] for i in range(s_grid * s_grid)]
        self.assertGreater(compare_pixels(shifted_px, s_ref), 12.0, "planted 1-px shift must fail MAE gate")

        # Planted-fault 2: filled-in knockout hole (unmasked render) must fail the cutout hole error gate.
        self.assertIsNotNone(planted_hole_sample)
        unmasked_rgb, cutout_indices = planted_hole_sample
        filled_hole_err = sum(
            abs(unmasked_rgb[idx][0] - bg_rgb[0])
            + abs(unmasked_rgb[idx][1] - bg_rgb[1])
            + abs(unmasked_rgb[idx][2] - bg_rgb[2])
            for idx in cutout_indices
        ) / (len(cutout_indices) * 3.0)
        self.assertGreater(filled_hole_err, 50.0, "planted filled-in hole must fail cutout gate")

        # Planted-fault 3: monochrome accent glyph must fail the accent-pixel gate.
        self.assertIsNotNone(planted_accent_sample)
        _, ref_acc, acc_svg = planted_accent_sample
        mono_svg = acc_svg.read_text(encoding="utf-8").replace("currentColor", fg_hex)
        mono_rgb = render_svg_rgb(mono_svg, 20)
        mono_px = [(r << 16) | (g << 8) | b for (r, g, b) in mono_rgb]
        self.assertGreater(compare_pixels(mono_px, ref_acc), 2.0)
        self.assertFalse(
            any(((p & 0xFF) > ((p >> 16) & 0xFF) + 40) and (p != bg_u32) for p in mono_px),
            "planted monochrome render must fail accent-pixel gate",
        )


class ClipboardTests(unittest.TestCase):
    """D07 T01 s2: pure clipboard codecs/40 bad blocks/tier isolation everywhere, and live OS round trips on hosted Windows CI."""

    @staticmethod
    def _build_dir():
        return ROOT / "build" / ("windows" if os.name == "nt" else "linux")

    @staticmethod
    def _can_run_win_exe():
        if os.name == "nt":
            return True
        try:
            return "microsoft" in Path("/proc/version").read_text(encoding="utf-8", errors="ignore").lower()
        except OSError:
            return False

    def test_clipboard_pure_codec_40_bad_blocks_and_tier_boundary(self):
        build_dir = self._build_dir()
        exe = build_dir / "test" / "test-clipboard.exe"
        self.assertTrue(exe.is_file(), f"missing {exe}")

        # Tier boundary: a dedicated linked consumer whose ONLY clipboard dependency is astra_win_host_add_clipboard
        # must pass Tier 2 and fail Tier 1 naming a clipboard import, while Tier 1 host/window binaries remain Tier 1.
        clang = next(c for c in (LLVM / f"x86_64-w64-mingw32-clang{EXE}", LLVM / f"clang{EXE}") if c.is_file())
        with tempfile.TemporaryDirectory(prefix="clip_tier_") as td:
            tdp = Path(td)
            src = tdp / "adapter_only.c"
            out_exe = tdp / "adapter_only.exe"
            src.write_text(
                '#include <astra-os/clipboard.h>\n'
                '#include <astra-os/win_host.h>\n'
                '#include "host.h"\n'
                'int astra_main(void) {\n'
                '    astra_host h = {0};\n'
                '    astra_win_host_init(&h, NULL);\n'
                '    return astra_win_host_add_clipboard(&h) ? 0 : 1;\n'
                '}\n',
                encoding="utf-8",
            )
            rc_c = subprocess.run(
                [
                    str(clang), "-std=c11", "-O2", "-nostdlib",
                    "-I", str(ROOT / "include"), "-I", str(ROOT / "ui"),
                    str(src),
                    str(build_dir / "libAstraSDK.a"),
                    str(build_dir / "libAstraOSUI.a"),
                    str(build_dir / "libAstraOSParts.a"),
                    str(build_dir / "generated" / "libastra_win.a"),
                    "-lkernel32", "-luser32",
                    "-Wl,-e,astra_start", "-Wl,--subsystem,console",
                    "-o", str(out_exe),
                ],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(rc_c.returncode, 0, rc_c.stdout + rc_c.stderr)
            r_t2 = subprocess.run(
                [sys.executable, str(ROOT / "tools/check_imports.py"), str(out_exe), "--tier", "2"],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(r_t2.returncode, 0, r_t2.stdout + r_t2.stderr)
            r_t1 = subprocess.run(
                [sys.executable, str(ROOT / "tools/check_imports.py"), str(out_exe), "--tier", "1"],
                capture_output=True, text=True, timeout=60,
            )
            self.assertNotEqual(r_t1.returncode, 0, "astra_win_host_add_clipboard consumer must be refused at Tier 1")
            self.assertIn("OpenClipboard", r_t1.stdout + r_t1.stderr)

        for tier1_bin, allow_test in ((build_dir / "hello-window.exe", False), (build_dir / "test" / "test-host.exe", True)):
            if tier1_bin.is_file():
                cmd = [sys.executable, str(ROOT / "tools/check_imports.py"), str(tier1_bin), "--tier", "1"]
                if allow_test:
                    cmd.append("--allow-test-build")
                r_ok = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
                self.assertEqual(r_ok.returncode, 0, f"{tier1_bin} leaked Tier 2 import: {r_ok.stdout}{r_ok.stderr}")

        if self._can_run_win_exe():
            # Default mode is strictly pure: zero desktop clipboard access.
            clean_env = {k: v for k, v in os.environ.items() if k != "ASTRA_LIVE_CLIPBOARD"}
            r = subprocess.run([str(exe)], env=clean_env, capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
            self.assertEqual(r.returncode, 0, f"test-clipboard pure failed rc={r.returncode}: {r.stdout}{r.stderr}")
            self.assertIn("test-clipboard pure OK", r.stdout)
            # Direct mutating invocations MUST be refused by the executable when ASTRA_LIVE_CLIPBOARD != 1.
            for bad_args in (["--live-clipboard"], ["--try-set-text", "nope"]):
                r_ref = subprocess.run([str(exe)] + bad_args, env=clean_env, capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
                self.assertEqual(r_ref.returncode, 77, f"{bad_args} must exit 77 without opt-in: {r_ref.stdout}{r_ref.stderr}")
                self.assertIn("REFUSED:", r_ref.stdout)
        else:
            # Ordinary Ubuntu Linux: compile and run the shared pure test body against src/clipboard_parse.h.
            cc = shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
            self.assertIsNotNone(cc, "need a host C compiler on Linux to run pure clipboard codec tests")
            driver = (
                '#include <stdio.h>\n'
                '#include <stdlib.h>\n'
                '#include <string.h>\n'
                '#include "clipboard_parse.h"\n'
                '#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s\\n", msg); return 1; } } while (0)\n'
                '#define CLIP_ALLOC(sz) malloc((sz))\n'
                '#define CLIP_FREE(p) free((p))\n'
                'static bool str_eq(const char *a, const char *b) { return a && b && strcmp(a, b) == 0; }\n'
                'static size_t cstr_len(const char *s) { return s ? strlen(s) : 0u; }\n'
                '#include "clipboard_pure_tests.inc"\n'
                'int main(void) {\n'
                '    if (run_shared_pure_clipboard_tests() != 0) return 1;\n'
                '    puts("linux clipboard pure OK");\n'
                '    return 0;\n'
                '}\n'
            )
            with tempfile.TemporaryDirectory(prefix="clip_linux_") as td:
                c_src = Path(td) / "clip_pure.c"
                c_bin = Path(td) / "clip_pure"
                c_src.write_text(driver, encoding="utf-8")
                rc = subprocess.run(
                    [cc, "-std=c11", "-O2", "-I", str(ROOT / "src"), "-I", str(ROOT / "tests/fixtures"), str(c_src), "-o", str(c_bin)],
                    capture_output=True, text=True, timeout=60,
                )
                self.assertEqual(rc.returncode, 0, rc.stdout + rc.stderr)
                rr = subprocess.run([str(c_bin)], capture_output=True, text=True, timeout=60)
                self.assertEqual(rr.returncode, 0, rr.stdout + rr.stderr)
                self.assertIn("linux clipboard pure OK", rr.stdout)

    def test_clipboard_live_windows_roundtrips(self):
        import time
        if os.name == "nt" and os.environ.get("GITHUB_ACTIONS") == "true":
            self.assertEqual(
                os.environ.get("ASTRA_LIVE_CLIPBOARD"), "1",
                "hosted windows-latest CI must enable ASTRA_LIVE_CLIPBOARD=1 and never skip live clipboard tests",
            )
        if os.name != "nt" or os.environ.get("ASTRA_LIVE_CLIPBOARD") != "1":
            self.skipTest("live clipboard tests run only on hosted windows-latest CI with ASTRA_LIVE_CLIPBOARD=1")
        exe = self._build_dir() / "test" / "test-clipboard.exe"
        self.assertTrue(exe.is_file(), f"missing {exe}")

        # 1. In-process live scenarios (bound/unbound/closed owner, empty vs absent, UTF-8 boundary truncation & retry,
        #    mixed format enumeration with long non-ASCII name + CF_BITMAP + delayed-render owner, live malformed CF_HDROP,
        #    private+text + 3-stage fault injection leaving stage 3 partial publication on clipboard).
        r_live = subprocess.run([str(exe), "--live-clipboard"], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
        self.assertEqual(r_live.returncode, 0, f"--live-clipboard failed: {r_live.stdout}{r_live.stderr}")
        self.assertIn("test-clipboard live OK", r_live.stdout)

        # 1b. Independent child process verifies surviving private payload bytes (and zero padding) + absent text after stage 3.
        r_part = subprocess.run([str(exe), "--verify-partial", "AstraSDK.PrivateTest"], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
        self.assertEqual(r_part.returncode, 0, f"independent partial-publication reader failed: {r_part.stdout}{r_part.stderr}")

        with tempfile.TemporaryDirectory(prefix="clip_ci_") as td:
            tdp = Path(td).resolve()
            # 1c. Independent process reopens clipboard WHILE the malformed-CF_HDROP reader is still alive.
            mal_ready = tdp / "mal_ready.txt"
            mal_done = tdp / "mal_done.txt"
            mal_proc = subprocess.Popen(
                [str(exe), "--reject-malformed-and-wait", str(mal_ready), str(mal_done)],
                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            )
            try:
                deadline = time.monotonic() + 10.0
                while not mal_ready.is_file():
                    self.assertLess(time.monotonic(), deadline, "malformed reader did not signal ready")
                    self.assertIsNone(mal_proc.poll(), "malformed reader exited early")
                    time.sleep(0.01)
                self.assertIsNone(mal_proc.poll(), "malformed reader must still be alive during reopen check")
                r_reopen = subprocess.run([str(exe), "--try-set-text", "reopened-while-alive"], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
                self.assertEqual(r_reopen.returncode, 0, f"independent reopen while malformed reader alive failed: {r_reopen.stdout}{r_reopen.stderr}")
                mal_done.write_text("done", encoding="utf-8")
                m_out, m_err = mal_proc.communicate(timeout=15)
                self.assertEqual(mal_proc.returncode, 0, f"malformed reader exit failed: {m_out}{m_err}")
            finally:
                if mal_proc.poll() is None:
                    subprocess.run(["taskkill", "/T", "/F", "/PID", str(mal_proc.pid)], capture_output=True, timeout=10)
            # 2. Cross-process 10,000,000-character non-BMP round trip through astra_host_clipboard_set_utf8/get_utf8.
            big_text = ("ABCDEFGHIJKLMNOPQRSTUVWXYZ" * 384615) + "ABCDEFGH" + "\U0001F600\U0001F600"
            self.assertEqual(len(big_text), 10_000_000)
            src_f = tdp / "big_in.txt"
            dst_f = tdp / "big_out.txt"
            src_f.write_text(big_text, encoding="utf-8")
            rw = subprocess.run([str(exe), "--write-text-file", str(src_f)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
            self.assertEqual(rw.returncode, 0, f"write 10M failed: {rw.stdout}{rw.stderr}")
            rr = subprocess.run([str(exe), "--read-text-file", str(dst_f)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
            self.assertEqual(rr.returncode, 0, f"read 10M failed: {rr.stdout}{rr.stderr}")
            self.assertEqual(dst_f.read_text(encoding="utf-8"), big_text)

            # 3. Bidirectional Windows PowerShell 5.1 file-list interop with multiple non-ASCII paths in order.
            f1 = tdp / "alpha_caf\u00e9.txt"
            f2 = tdp / "beta_\u6587\u6863.txt"
            f1.write_text("one", encoding="utf-8")
            f2.write_text("two", encoding="utf-8")
            want_paths = [str(f1), str(f2)]

            ps_set = tdp / "set_files.ps1"
            ps_set.write_text(f"Set-Clipboard -Path @('{str(f1)}', '{str(f2)}')\n", encoding="utf-8-sig")
            rp1 = subprocess.run(
                ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(ps_set)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
            )
            self.assertEqual(rp1.returncode, 0, rp1.stdout + rp1.stderr)
            got_list = tdp / "got_files.txt"
            rgf = subprocess.run([str(exe), "--read-files-to", str(got_list)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
            self.assertEqual(rgf.returncode, 0, rgf.stdout + rgf.stderr)
            self.assertEqual(got_list.read_text(encoding="utf-8").splitlines(), want_paths)

            in_list = tdp / "in_files.txt"
            in_list.write_text("\n".join(want_paths) + "\n", encoding="utf-8")
            wsf = subprocess.run([str(exe), "--write-files-from", str(in_list)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
            self.assertEqual(wsf.returncode, 0, wsf.stdout + wsf.stderr)
            ps_out = tdp / "ps_files.txt"
            ps_get = tdp / "get_files.ps1"
            ps_get.write_text(
                f"$items = Get-Clipboard -Format FileDropList\n"
                f"$lines = $items | ForEach-Object {{ $_.FullName }}\n"
                f"[System.IO.File]::WriteAllLines('{str(ps_out)}', $lines, [System.Text.UTF8Encoding]::new($false))\n",
                encoding="utf-8-sig",
            )
            rp2 = subprocess.run(
                ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(ps_get)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
            )
            self.assertEqual(rp2.returncode, 0, rp2.stdout + rp2.stderr)
            self.assertEqual(ps_out.read_text(encoding="utf-8").splitlines(), want_paths)

            # 4. Synchronized cross-process busy-clipboard waits with already-running contender.
            def run_with_holder(hold_ms, ready_name):
                ready_file = tdp / ready_name
                contender = subprocess.Popen(
                    [str(exe), "--wait-then-try-set-text", str(ready_file), "contended"],
                    stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                )
                holder = subprocess.Popen(
                    [str(exe), "--hold-ms", str(hold_ms), str(ready_file)],
                    stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                )
                try:
                    c_out, c_err = contender.communicate(timeout=30)
                    holder.wait(timeout=15)
                    return contender.returncode, c_out, c_err
                finally:
                    for p in (contender, holder):
                        if p.poll() is None:
                            subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], capture_output=True, timeout=10)

            s_rc, s_out, s_err = run_with_holder(200, "ready_short.txt")
            self.assertEqual(s_rc, 0, f"short hold should succeed: {s_out}{s_err}")
            s_toks = s_out.strip().split()
            self.assertEqual(s_toks[0], "OK", s_out)
            self.assertGreaterEqual(int(s_toks[1]), 50, f"contender did not actually wait for holder ({s_out})")

            l_rc, l_out, l_err = run_with_holder(1500, "ready_long.txt")
            self.assertEqual(l_rc, 60, f"sustained hold should fail busy: {l_out}{l_err}")
            l_toks = l_out.strip().split()
            self.assertEqual(l_toks[:2], ["ERR", "busy"], l_out)
            elapsed_ms = int(l_toks[2])
            self.assertGreaterEqual(elapsed_ms, 300, f"returned busy too early ({elapsed_ms} ms)")
            self.assertLess(elapsed_ms, 1000, f"busy wait exceeded 1 second ({elapsed_ms} ms)")

            after_res = subprocess.run([str(exe), "--try-set-text", "after-release"], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
            self.assertEqual(after_res.returncode, 0, after_res.stdout + after_res.stderr)


class AppearanceSampleTests(unittest.TestCase):
    """D07 T01 s3: samples/window/main.c restyles theme, accent, contrast, and text scale live and restores without reopening."""

    def test_sample_window_restyles_and_restores_without_reopening(self):
        build_dir = Path(os.environ.get("ASTRA_BUILD", ROOT / "build" / bootstrap.host()))
        clang = next(c for c in (LLVM / f"x86_64-w64-mingw32-clang{EXE}", LLVM / f"clang{EXE}") if c.is_file())
        with tempfile.TemporaryDirectory(prefix="sample_restyle_") as td:
            tdp = Path(td)
            src = tdp / "sample_restyle.c"
            exe = tdp / "sample_restyle.exe"
            src.write_text(
                '#include <windows.h>\n'
                '#undef near\n'
                '#include <astra-os/appearance.h>\n'
                '#include "window_state.h"\n'
                '#define astra_main sample_window_unused_main\n'
                '#include "main.c"\n'
                '#undef astra_main\n'
                'typedef struct s_mock {\n'
                '    DWORD apps_light;\n'
                '    DWORD scale_val;\n'
                '    bool hc_on;\n'
                '    uint8_t accent_rgb[3];\n'
                '} s_mock;\n'
                'static bool s_weq(LPCWSTR a, LPCWSTR b) { while (*a && *b && *a == *b) { a++; b++; } return *a == *b; }\n'
                'static void s_wcp(PVOID d, LPDWORD cb, LPCWSTR s) {\n'
                '    wchar_t *p = (wchar_t *)d; size_t i = 0; for (; s[i]; i++) p[i] = s[i]; p[i] = 0; *cb = (DWORD)((i + 1) * 2);\n'
                '}\n'
                'static LONG s_reg(void *u, HKEY k, LPCWSTR sk, LPCWSTR v, DWORD f, LPDWORD t, PVOID d, LPDWORD cb) {\n'
                '    (void)k; (void)f; (void)t; s_mock *m = (s_mock *)u;\n'
                '    if (s_weq(v, L"EnableTransparency")) { *(DWORD *)d = 0u; *cb = 4u; return 0; }\n'
                '    if (s_weq(v, L"TextScaleFactor")) { *(DWORD *)d = m->scale_val; *cb = 4u; return 0; }\n'
                '    if (s_weq(sk, L"Control Panel\\\\Accessibility\\\\HighContrast")) { s_wcp(d, cb, m->hc_on ? L"127" : L"126"); return 0; }\n'
                '    if (s_weq(sk, L"Control Panel\\\\Colors")) {\n'
                '        s_wcp(d, cb, s_weq(v, L"Hilight") ? L"142 227 240" : (s_weq(v, L"Window") ? L"32 32 32" : L"255 255 255"));\n'
                '        return 0;\n'
                '    }\n'
                '    if (s_weq(v, L"AppsUseLightTheme")) { *(DWORD *)d = m->apps_light; *cb = 4u; return 0; }\n'
                '    if (s_weq(v, L"AccentPalette")) {\n'
                '        uint8_t *b = (uint8_t *)d;\n'
                '        for (int i = 0; i < 7; i++) { b[i*4]=m->accent_rgb[0]; b[i*4+1]=m->accent_rgb[1]; b[i*4+2]=m->accent_rgb[2]; b[i*4+3]=255; }\n'
                '        *cb = 28u; return 0;\n'
                '    }\n'
                '    return 2;\n'
                '}\n'
                'static BOOL s_spi(void *u, UINT a, UINT p, PVOID pv, UINT w) {\n'
                '    (void)u; (void)p; (void)w;\n'
                '    if (a == 0x1042u) { *(BOOL *)pv = TRUE; return TRUE; }\n'
                '    if (a == 0x0068u) { *(UINT *)pv = 3u; return TRUE; }\n'
                '    return FALSE;\n'
                '}\n'
                'static UINT s_cb(void *u) { (void)u; return 530u; }\n'
                'static UINT s_dc(void *u) { (void)u; return 500u; }\n'
                'static int count_glyphs(const uint32_t *px, uint32_t bg, int x0, int y0, int x1, int y1, int *out_span) {\n'
                '    int n = 0, lo = y1, hi = -1;\n'
                '    for (int y = y0; y < y1; y++) {\n'
                '        for (int x = x0; x < x1; x++) {\n'
                '            if ((px[y * 320 + x] & 0x00FFFFFFu) != (bg & 0x00FFFFFFu)) {\n'
                '                n++;\n'
                '                if (y < lo) lo = y;\n'
                '                if (y > hi) hi = y;\n'
                '            }\n'
                '        }\n'
                '    }\n'
                '    *out_span = (hi >= lo) ? (hi - lo + 1) : 0;\n'
                '    return n;\n'
                '}\n'
                'int astra_main(void) {\n'
                '    s_mock m = { .apps_light = 0u, .scale_val = 100u, .hc_on = false, .accent_rgb = {0x11, 0x22, 0xCC} };\n'
                '    astra_win_appearance_ops ops = { .reg_get_value = s_reg, .system_parameters_info = s_spi, .get_caret_blink_time = s_cb, .get_double_click_time = s_dc, .user = &m };\n'
                '    astra_win_set_appearance_ops(&ops);\n'
                '    state st = { .x = 240, .y = 160 };\n'
                '    astra_window win = { .title = L"SampleRestyle", .width = 320, .height = 200, .user = &st, .paint = paint, .event = event };\n'
                '    astra_win_host_init(&st.host, &win);\n'
                '    if (!astra_window_open(&win, false)) { astra_win_set_appearance_ops(NULL); return 1; }\n'
                '    uint32_t *p1 = (uint32_t *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 320u * 200u * 4u);\n'
                '    uint32_t *p_scale = (uint32_t *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 320u * 200u * 4u);\n'
                '    uint32_t *p_theme = (uint32_t *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 320u * 200u * 4u);\n'
                '    uint32_t *p2 = (uint32_t *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 320u * 200u * 4u);\n'
                '    uint32_t *p3 = (uint32_t *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 320u * 200u * 4u);\n'
                '    uint32_t *p4 = (uint32_t *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 320u * 200u * 4u);\n'
                '    astra_canvas c1 = { .pixels = p1, .width = 320, .height = 200, .scale = 1.0f };\n'
                '    paint(&win, &c1);\n'
                '    if ((p1[0] & 0x00FFFFFFu) != 0x001122CCu) return 2;\n'
                '    if (!st.has_font) return 9;\n'
                '    int panel_bot_100 = (int)(st.panel->absolute_rect.bottom >> 16);\n'
                '    int ix0_100 = (int)(st.panel->absolute_rect.left >> 16) + 2;\n'
                '    int iy0_100 = (int)(st.panel->absolute_rect.top >> 16) + 2;\n'
                '    int ix1_100 = (int)(st.panel->absolute_rect.right >> 16) - 2;\n'
                '    int iy1_100 = panel_bot_100 - 2;\n'
                '    uint32_t dark_bg = p1[iy0_100 * 320 + ix0_100];\n'
                '    uint32_t dark_border = p1[20 * 320 + 20];\n'
                '    int span_100 = 0;\n'
                '    int glyphs_100 = count_glyphs(p1, dark_bg, ix0_100, iy0_100, ix1_100, iy1_100, &span_100);\n'
                '    if (glyphs_100 <= 20 || span_100 < 6) return 10;\n'
                '    /* Scale-only change (100% -> 200%, theme and accent unchanged): must invalidate and grow panel and rendered glyphs. */\n'
                '    win.pending_overflow = false;\n'
                '    m.scale_val = 200u;\n'
                '    SendMessageW(win.state->native, WM_SETTINGCHANGE, 0, 0);\n'
                '    if (!win.pending_overflow) return 7;\n'
                '    astra_canvas cs = { .pixels = p_scale, .width = 320, .height = 200, .scale = 1.0f };\n'
                '    paint(&win, &cs);\n'
                '    if ((p_scale[0] & 0x00FFFFFFu) != 0x001122CCu) return 8;\n'
                '    int panel_bot_200 = (int)(st.panel->absolute_rect.bottom >> 16);\n'
                '    int ix0_200 = (int)(st.panel->absolute_rect.left >> 16) + 2;\n'
                '    int iy0_200 = (int)(st.panel->absolute_rect.top >> 16) + 2;\n'
                '    int ix1_200 = (int)(st.panel->absolute_rect.right >> 16) - 2;\n'
                '    int iy1_200 = panel_bot_200 - 2;\n'
                '    int span_200 = 0;\n'
                '    int glyphs_200 = count_glyphs(p_scale, dark_bg, ix0_200, iy0_200, ix1_200, iy1_200, &span_200);\n'
                '    if (glyphs_200 <= glyphs_100 || span_200 <= span_100 + 4) return 11;\n'
                '    /* Panel tree layout rect and rendered border/interior must extend strictly further down at 200% than at 100%. */\n'
                '    if (panel_bot_200 <= panel_bot_100 + 8) return 16;\n'
                '    int max_y1 = 0, max_ys = 0;\n'
                '    for (int y = 20; y < 180; y++) {\n'
                '        if (p1[y * 320 + 20] != p1[190 * 320 + 20]) max_y1 = y;\n'
                '        if (p_scale[y * 320 + 20] != p_scale[190 * 320 + 20]) max_ys = y;\n'
                '    }\n'
                '    if (max_ys <= max_y1 + 8) return 4;\n'
                '    /* Isolated theme-only change (Dark -> Light, accent unchanged): panel bg and border change while header accent stays. */\n'
                '    m.apps_light = 1u;\n'
                '    SendMessageW(win.state->native, WM_SETTINGCHANGE, 0, 0);\n'
                '    astra_canvas ct = { .pixels = p_theme, .width = 320, .height = 200, .scale = 1.0f };\n'
                '    paint(&win, &ct);\n'
                '    if ((p_theme[0] & 0x00FFFFFFu) != 0x001122CCu) return 12;\n'
                '    if (p_theme[22 * 320 + 22] == dark_bg || p_theme[20 * 320 + 20] == dark_border) return 13;\n'
                '    /* Isolated accent-only change (blue -> green, Light theme unchanged): header changes while panel bg stays. */\n'
                '    m.accent_rgb[0] = 0x22; m.accent_rgb[1] = 0xAA; m.accent_rgb[2] = 0x44;\n'
                '    SendMessageW(win.state->native, 0x0320, 0, 0);\n'
                '    astra_canvas c2 = { .pixels = p2, .width = 320, .height = 200, .scale = 1.0f };\n'
                '    paint(&win, &c2);\n'
                '    if ((p2[0] & 0x00FFFFFFu) != 0x0022AA44u) return 3;\n'
                '    if (p2[22 * 320 + 22] != p_theme[22 * 320 + 22]) return 14;\n'
                '    /* Isolated high-contrast-only change while open: header, panel bg, and panel border all reflect HC system colours. */\n'
                '    m.hc_on = true;\n'
                '    SendMessageW(win.state->native, WM_SYSCOLORCHANGE, 0, 0);\n'
                '    astra_canvas c3 = { .pixels = p3, .width = 320, .height = 200, .scale = 1.0f };\n'
                '    paint(&win, &c3);\n'
                '    if ((p3[0] & 0x00FFFFFFu) != 0x008EE3F0u) return 5;\n'
                '    if ((p3[22 * 320 + 22] & 0x00FFFFFFu) != 0x00202020u || (p3[20 * 320 + 20] & 0x00FFFFFFu) != 0x00FFFFFFu) return 15;\n'
                '    /* Restore original Dark + 100% without reopening: frame 4 must match frame 1 identically. */\n'
                '    m.hc_on = false; m.apps_light = 0u; m.scale_val = 100u; m.accent_rgb[0] = 0x11; m.accent_rgb[1] = 0x22; m.accent_rgb[2] = 0xCC;\n'
                '    SendMessageW(win.state->native, WM_SETTINGCHANGE, 0, 0);\n'
                '    astra_canvas c4 = { .pixels = p4, .width = 320, .height = 200, .scale = 1.0f };\n'
                '    paint(&win, &c4);\n'
                '    if (memcmp(p1, p4, 320u * 200u * 4u) != 0) return 6;\n'
                '    /* Transient font-loading recovery: if tree was initialized before font loaded, next paint attaches text. */\n'
                '    astra_node_set_text(st.label, NULL, NULL, 0u);\n'
                '    st.has_font = false;\n'
                '    astra_win_font_buffer_free(&st.font_buf);\n'
                '    memset(&st.font_buf, 0, sizeof(st.font_buf));\n'
                '    paint(&win, &c4);\n'
                '    if (!st.has_font || !st.label->text_font) return 17;\n'
                '    int span_rec = 0;\n'
                '    int glyphs_rec = count_glyphs(p4, dark_bg, ix0_100, iy0_100, ix1_100, iy1_100, &span_rec);\n'
                '    if (glyphs_rec <= 20 || span_rec < 6) return 18;\n'
                '    HeapFree(GetProcessHeap(), 0, p1); HeapFree(GetProcessHeap(), 0, p_scale); HeapFree(GetProcessHeap(), 0, p_theme);\n'
                '    HeapFree(GetProcessHeap(), 0, p2); HeapFree(GetProcessHeap(), 0, p3); HeapFree(GetProcessHeap(), 0, p4);\n'
                '    if (st.has_font) astra_win_font_buffer_free(&st.font_buf);\n'
                '    astra_window_close(&win);\n'
                '    astra_win_set_appearance_ops(NULL);\n'
                '    return 0;\n'
                '}\n',
                encoding="utf-8",
            )
            rc = subprocess.run(
                [
                    str(clang), "-std=c11", "-O2", "-nostdlib",
                    "-DWIN32_LEAN_AND_MEAN", "-D_WIN32_WINNT=0x0A00",
                    "-I", str(ROOT / "include"), "-I", str(ROOT / "ui"),
                    "-I", str(ROOT / "src"), "-I", str(ROOT / "samples/window"),
                    str(src),
                    str(build_dir / "libAstraSDK.a"),
                    str(build_dir / "libAstraOSUI.a"),
                    str(build_dir / "libAstraOSParts.a"),
                    str(build_dir / "generated" / "libastra_win.a"),
                    "-lkernel32", "-luser32",
                    "-Wl,-e,astra_start", "-Wl,--subsystem,console",
                    "-o", str(exe),
                ],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(rc.returncode, 0, rc.stdout + rc.stderr)
            if os.name == "nt" or ("microsoft" in Path("/proc/version").read_text(encoding="utf-8", errors="ignore").lower() if Path("/proc/version").is_file() else False):
                rr = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
                self.assertEqual(rr.returncode, 0, f"sample restyle failed rc={rr.returncode}: {rr.stdout}{rr.stderr}")


class PointerAndGestureTests(unittest.TestCase):
    """D07 T01 s4: Windows pointer receiver (touch, pen, high-res wheel/touchpad), Tier 0 refusal, and portable gesture/inertia."""

    def test_pointer_fixture_and_tier0_refusal(self):
        build_dir = Path(os.environ.get("ASTRA_BUILD", ROOT / "build" / bootstrap.host()))
        exe = build_dir / "test" / "test-pointer.exe"
        self.assertTrue(exe.is_file(), f"missing {exe}; build test-pointer first")
        # Tier 0 must refuse specifically the new Tier 1 pointer imports on a real consumer binary.
        chk = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "check_imports.py"), str(exe), "--tier", "0", "--allow-test-build"],
            capture_output=True, text=True, timeout=30,
        )
        self.assertNotEqual(chk.returncode, 0, "Tier 0 must refuse test-pointer.exe")
        out = chk.stdout + chk.stderr
        for sym in ("GetPointerInfo", "GetPointerPenInfo", "GetPointerTouchInfo", "GetPointerType"):
            self.assertIn(sym, out, f"Tier 0 refusal must name {sym}: {out}")
        # Run full Windows pointer, pop-up WndProc, pen, high-res wheel, gesture, cancel, and inertia suite.
        if os.name == "nt" or ("microsoft" in Path("/proc/version").read_text(encoding="utf-8", errors="ignore").lower() if Path("/proc/version").is_file() else False):
            rr = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
            self.assertEqual(rr.returncode, 0, f"test-pointer.exe failed rc={rr.returncode}: {rr.stdout}{rr.stderr}")
            self.assertIn("test_pointer: ALL PASSED", rr.stdout)
            tf = subprocess.run([str(exe), "--probe-two-finger"], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=30)
            self.assertEqual(tf.returncode, 0, f"test-pointer.exe --probe-two-finger failed: {tf.stdout}{tf.stderr}")
            self.assertIn("WIN_SEQ DOWN:0 DOWN:1 MOVE:0 MOVE:1 UP:0 UP:1", tf.stdout, tf.stdout)
            self.assertIn("POPUP_SEQ DOWN:0 DOWN:1 MOVE:0 MOVE:1 UP:0 UP:1", tf.stdout, tf.stdout)
            self.assertIn("POPUP_CANCEL_SEQ DOWN:0 DOWN:1 CANCEL:0 MOVE:1 UP:1", tf.stdout, tf.stdout)

    def test_portable_gesture_and_inertia_without_windows(self):
        """Portable src/pointer.c service fake and ui/gesture.c compile and pass acquisition, gestures, cancel, and inertia without Windows."""
        cc = shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
        if not cc:
            self.skipTest("no host C compiler on PATH")
        with tempfile.TemporaryDirectory(prefix="portable_gesture_") as td:
            tdp = Path(td)
            src = tdp / "g.c"
            exe = tdp / ("g.exe" if os.name == "nt" else "g")
            src.write_text(
                '#include <stdio.h>\n'
                '#include <astra-os/pointer.h>\n'
                '#include "gesture.h"\n'
                'static int g_req_count = 0;\n'
                'static bool req_frame(void *ctx, uint32_t d) { (void)ctx; (void)d; g_req_count++; return true; }\n'
                'static bool fake_query(void *u, uint32_t pid, astra_win_pointer_sample *out) {\n'
                '    (void)u;\n'
                '    if (pid == 77u) {\n'
                '        *out = (astra_win_pointer_sample){\n'
                '            .kind = ASTRA_POINTER_KIND_PEN, .pointer_id = 77u, .screen_x = 120, .screen_y = 80,\n'
                '            .timestamp_ms = 555u, .valid_mask = ASTRA_POINTER_HAS_PRESSURE | ASTRA_POINTER_HAS_TILT_X | ASTRA_POINTER_HAS_PEN_FLAGS,\n'
                '            .pressure = 640u, .tilt_x = -20, .pen_flags = ASTRA_PEN_FLAG_ERASER | ASTRA_PEN_FLAG_IN_CONTACT, .in_contact = true,\n'
                '        };\n'
                '        return true;\n'
                '    }\n'
                '    return false;\n'
                '}\n'
                'static bool fake_s2c(void *u, void *h, int32_t *x, int32_t *y) { (void)u; (void)h; *x -= 10; *y -= 20; return true; }\n'
                'static uint32_t fake_now(void *u) { (void)u; return 999u; }\n'
                'int main(void) {\n'
                '    /* 0. Portable pointer acquisition fake without Windows */\n'
                '    astra_win_pointer_ops ops = { .query_pointer = fake_query, .screen_to_client = fake_s2c, .now_ms = fake_now };\n'
                '    astra_win_set_pointer_ops(&ops);\n'
                '    astra_event pev = {0};\n'
                '    if (!astra_win_pointer_decode_message(NULL, 0x0246u, 77u, 0, 0u, &pev)) return 20;\n'
                '    if (pev.kind != ASTRA_TOUCH_DOWN || pev.pointer_kind != ASTRA_POINTER_KIND_PEN || pev.x != 110 || pev.y != 60 ||\n'
                '        pev.pressure != 640u || pev.tilt_x != -20 || (pev.pen_flags & ASTRA_PEN_FLAG_ERASER) == 0u || pev.timestamp_ms != 555u) return 21;\n'
                '    astra_event wev = {0};\n'
                '    if (!astra_win_pointer_decode_message(NULL, 0x024Eu, (uintptr_t)((uint32_t)15 << 16), 0, 0u, &wev)) return 22;\n'
                '    if (wev.kind != ASTRA_POINTER_WHEEL || !wev.wheel_is_precise || wev.dy != 15) return 23;\n'
                '    astra_win_set_pointer_ops(NULL);\n'
                '    /* Verify portable input.h exposes validity and pen flag constants without Windows headers. */\n'
                '    uint32_t mask = ASTRA_POINTER_HAS_PRESSURE | ASTRA_POINTER_HAS_TILT_X | ASTRA_PEN_FLAG_ERASER;\n'
                '    if (mask == 0u) return 10;\n'
                '    astra_gesture_recognizer rec;\n'
                '    astra_gesture_init(&rec, 500u);\n'
                '    astra_gesture_set_frame_requester(&rec, req_frame, NULL);\n'
                '    astra_gesture_event ev = {0};\n'
                '    /* 1. Tap & double-tap */\n'
                '    astra_input_event d1 = {.kind=ASTRA_INPUT_POINTER_DOWN, .device=ASTRA_DEVICE_TOUCH, .pointer_id=1u, .dev_x=20*ASTRA_ONE, .dev_y=20*ASTRA_ONE, .timestamp_ms=100u};\n'
                '    astra_input_event u1 = {.kind=ASTRA_INPUT_POINTER_UP,   .device=ASTRA_DEVICE_TOUCH, .pointer_id=1u, .dev_x=20*ASTRA_ONE, .dev_y=20*ASTRA_ONE, .timestamp_ms=140u};\n'
                '    astra_gesture_process(&rec, &d1, ASTRA_ONE, &ev);\n'
                '    astra_gesture_process(&rec, &u1, ASTRA_ONE, &ev);\n'
                '    if (ev.kind != ASTRA_GESTURE_TAP || g_req_count < 1) return 1;\n'
                '    astra_input_event d2 = {.kind=ASTRA_INPUT_POINTER_DOWN, .device=ASTRA_DEVICE_TOUCH, .pointer_id=2u, .dev_x=20*ASTRA_ONE, .dev_y=20*ASTRA_ONE, .timestamp_ms=250u};\n'
                '    astra_input_event u2 = {.kind=ASTRA_INPUT_POINTER_UP,   .device=ASTRA_DEVICE_TOUCH, .pointer_id=2u, .dev_x=20*ASTRA_ONE, .dev_y=20*ASTRA_ONE, .timestamp_ms=290u};\n'
                '    astra_gesture_process(&rec, &d2, ASTRA_ONE, &ev);\n'
                '    astra_gesture_process(&rec, &u2, ASTRA_ONE, &ev);\n'
                '    if (ev.kind != ASTRA_GESTURE_DOUBLE_TAP) return 2;\n'
                '    /* 2. Stationary hold across 32-bit rollover via astra_gesture_on_frame */\n'
                '    astra_input_event hd = {.kind=ASTRA_INPUT_POINTER_DOWN, .device=ASTRA_DEVICE_TOUCH, .pointer_id=3u, .dev_x=30*ASTRA_ONE, .dev_y=30*ASTRA_ONE, .timestamp_ms=0xFFFFFF00u};\n'
                '    astra_gesture_process(&rec, &hd, ASTRA_ONE, &ev);\n'
                '    if (!astra_gesture_on_frame(&rec, 600u, &ev) || ev.kind != ASTRA_GESTURE_HOLD_START) return 4;\n'
                '    astra_input_event hu = {.kind=ASTRA_INPUT_POINTER_UP, .device=ASTRA_DEVICE_TOUCH, .pointer_id=3u, .dev_x=30*ASTRA_ONE, .dev_y=30*ASTRA_ONE, .timestamp_ms=700u};\n'
                '    astra_gesture_process(&rec, &hu, ASTRA_ONE, &ev);\n'
                '    if (ev.kind != ASTRA_GESTURE_HOLD_END) return 5;\n'
                '    /* 3. Drag + negative coords at 150% DPI + pause-before-lift zero velocity */\n'
                '    astra_input_event dd = {.kind=ASTRA_INPUT_POINTER_DOWN, .device=ASTRA_DEVICE_TOUCH, .pointer_id=4u, .dev_x=-ASTRA_ONE, .dev_y=-ASTRA_ONE, .timestamp_ms=1000u};\n'
                '    astra_input_event dm = {.kind=ASTRA_INPUT_POINTER_MOVE, .device=ASTRA_DEVICE_TOUCH, .pointer_id=4u, .dev_x=45*ASTRA_ONE, .dev_y=-ASTRA_ONE, .timestamp_ms=1020u};\n'
                '    astra_input_event du = {.kind=ASTRA_INPUT_POINTER_UP,   .device=ASTRA_DEVICE_TOUCH, .pointer_id=4u, .dev_x=45*ASTRA_ONE, .dev_y=-ASTRA_ONE, .timestamp_ms=2020u};\n'
                '    astra_gesture_process(&rec, &dd, (3*ASTRA_ONE)/2, &ev);\n'
                '    astra_gesture_process(&rec, &dm, (3*ASTRA_ONE)/2, &ev);\n'
                '    if (ev.kind != ASTRA_GESTURE_DRAG_START) return 6;\n'
                '    astra_gesture_process(&rec, &du, (3*ASTRA_ONE)/2, &ev);\n'
                '    if (ev.kind != ASTRA_GESTURE_DRAG_END || ev.velocity_x != 0) return 7;\n'
                '    /* 4. Two-finger pinch + per-contact cancel */\n'
                '    astra_input_event pa = {.kind=ASTRA_INPUT_POINTER_DOWN, .device=ASTRA_DEVICE_TOUCH, .pointer_id=5u, .dev_x=40*ASTRA_ONE, .dev_y=40*ASTRA_ONE, .timestamp_ms=3000u};\n'
                '    astra_input_event pb = {.kind=ASTRA_INPUT_POINTER_DOWN, .device=ASTRA_DEVICE_TOUCH, .pointer_id=6u, .dev_x=80*ASTRA_ONE, .dev_y=40*ASTRA_ONE, .timestamp_ms=3000u};\n'
                '    astra_gesture_process(&rec, &pa, ASTRA_ONE, &ev);\n'
                '    astra_gesture_process(&rec, &pb, ASTRA_ONE, &ev);\n'
                '    if (ev.kind != ASTRA_GESTURE_PINCH_START) return 8;\n'
                '    if (!astra_gesture_cancel_contact(&rec, 5u, 3020u, &ev) || ev.kind != ASTRA_GESTURE_CANCEL || rec.pinch_active) return 9;\n'
                '    pb.kind = ASTRA_INPUT_POINTER_UP; pb.timestamp_ms = 3040u;\n'
                '    astra_gesture_process(&rec, &pb, ASTRA_ONE, &ev);\n'
                '    /* 5. Scroll inertia + over-scroll bounce + rollover + touch/mouse/wheel interruption */\n'
                '    astra_scroll_inertia in;\n'
                '    astra_scroll_inertia_start(&in, 1950*ASTRA_ONE, 1500*ASTRA_ONE, 0, 2000*ASTRA_ONE, 0xFFFFFFF0u);\n'
                '    astra_fixed p100 = astra_scroll_inertia_eval_at(&in, 84u);\n'
                '    astra_fixed p900 = astra_scroll_inertia_eval_at(&in, 884u);\n'
                '    if (p100 <= 2000*ASTRA_ONE || p900 != 2000*ASTRA_ONE) return 3;\n'
                '    astra_gesture_bind_inertia(&rec, NULL, &in);\n'
                '    astra_input_event stop_m = {.kind=ASTRA_INPUT_POINTER_DOWN, .device=ASTRA_DEVICE_MOUSE, .pointer_id=0u, .dev_x=10*ASTRA_ONE, .dev_y=10*ASTRA_ONE, .timestamp_ms=4000u};\n'
                '    astra_gesture_process(&rec, &stop_m, ASTRA_ONE, &ev);\n'
                '    if (in.active) return 11;\n'
                '    astra_scroll_inertia_start(&in, 0, 1200*ASTRA_ONE, 0, 2000*ASTRA_ONE, 4100u);\n'
                '    astra_input_event stop_w = {.kind=ASTRA_INPUT_POINTER_WHEEL, .device=ASTRA_DEVICE_MOUSE, .wheel_dy=15, .timestamp_ms=4120u};\n'
                '    astra_gesture_process(&rec, &stop_w, ASTRA_ONE, &ev);\n'
                '    if (in.active) return 12;\n'
                '    return 0;\n'
                '}\n',
                encoding="utf-8",
            )
            rc = subprocess.run(
                [cc, "-std=c11", "-O2",
                 "-I", str(ROOT / "include"), "-I", str(ROOT / "ui"),
                 str(src), str(ROOT / "src" / "pointer.c"), str(ROOT / "ui" / "gesture.c"), "-o", str(exe)],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(rc.returncode, 0, rc.stdout + rc.stderr)
            rr = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=15)
            self.assertEqual(rr.returncode, 0, f"portable gesture failed rc={rr.returncode}")


if __name__ == "__main__":
    unittest.main()
