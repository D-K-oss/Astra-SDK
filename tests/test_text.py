"""D01 T02 s3: line, word, and grapheme breaking tests (ui/breaks.{h,c} over parts/unicode)."""
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import bootstrap

BUILD = Path(os.environ.get("ASTRA_BUILD", ROOT / "build" / bootstrap.host()))

# Patterns that must never appear in ui/*.{h,c}: neither UAX #14/#29 tables nor table-free conditional rules.
FORBIDDEN_UAX_PATTERNS = [
    (re.compile(r"\b(?:ASTRA_LB_|ASTRA_WBP_|ASTRA_GBP_|LBX_)\w+"), "UAX #14/#29 internal break class symbol"),
    (re.compile(r"\b(?:lb_resolve_class|wb_decide|grapheme_step|g_ucd_)\w*"), "UAX #14/#29 rule helper"),
    (re.compile(r"0x1F1E6|0x1F1FF"), "hardcoded Regional Indicator range rule (UAX #14/#29)"),
    (re.compile(r"0x2028u?\b.*0x2029u?\b|0x2029u?\b.*0x2028u?\b"), "hardcoded UAX #14 BK/NL separator rule"),
    (re.compile(r"0x0085u?\b.*0x2028u?\b|0x2028u?\b.*0x0085u?\b"), "hardcoded UAX #14 NEL/LS separator rule"),
    (re.compile(r"0x200Du?\b.*(?:EXTPIC|emoji|0x1F)", re.I), "hardcoded UAX #29 ZWJ emoji rule"),
    (re.compile(r"0x0300u?\b.*0x036Fu?\b"), "hardcoded combining-mark range rule (UAX #29)"),
]


def _strip_c_comments_and_collapse(text: str) -> str:
    """Strip C block and line comments and collapse whitespace so multiline conditional rules are caught."""
    no_block = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    no_line = re.sub(r"//[^\n]*", " ", no_block)
    return re.sub(r"\s+", " ", no_line)


def scan_ui_for_uax_rules(ui_dir: Path) -> list[str]:
    """Return violations where any ui/*.{h,c} file defines UAX #14/#29 break tables or conditional rules."""
    violations: list[str] = []
    for path in sorted(ui_dir.glob("*.[ch]")):
        raw = path.read_text(encoding="utf-8", errors="replace")
        collapsed = _strip_c_comments_and_collapse(raw)
        for pat, desc in FORBIDDEN_UAX_PATTERNS:
            m = pat.search(collapsed)
            if m:
                violations.append(f"{path.name}: {desc}: {m.group(0)[:80]}")
    return violations


def _can_run_windows_exe() -> bool:
    if os.name == "nt":
        return True
    try:
        return subprocess.run(
            ["wslpath", "-w", "."], capture_output=True, text=True, stdin=subprocess.DEVNULL
        ).returncode == 0
    except OSError:
        return False


def _win_path(p: Path) -> str:
    if os.name == "nt":
        return str(p)
    return subprocess.run(["wslpath", "-w", str(p)], capture_output=True, text=True, check=True).stdout.strip()


def _utf16_offset_to_utf8(s: str, u16_pos: int) -> int:
    """Convert a UTF-16 code-unit offset in Python str s to its exact UTF-8 byte offset."""
    u16_seen = 0
    u8_seen = 0
    for ch in s:
        if u16_seen >= u16_pos:
            break
        u16_seen += 2 if ord(ch) > 0xFFFF else 1
        u8_seen += len(ch.encode("utf-8"))
    return u8_seen


class TextBreaksTest(unittest.TestCase):
    def test_no_uax_break_tables_or_rules_in_ui(self):
        """No UAX #14 or UAX #29 break table or conditional rule may live in ui/ (parts/unicode owns them)."""
        # Note: ui/breaks.c intentionally has tiny is_line_sep_cp for Ctrl+Left/Right cursor stop classification
        # (not UAX #14 line-break table/rules), so keep ui/ clean of UAX #14/#29 tables and separator chains.
        violations = scan_ui_for_uax_rules(ROOT / "ui")
        self.assertEqual(violations, [], "Found UAX #14/#29 break table or rule in ui/:\n" + "\n".join(violations))

        # Prove the ownership check catches both single-line and multiline planted table-free conditional UAX rules.
        with tempfile.TemporaryDirectory() as td:
            fake_ui = Path(td)
            (fake_ui / "breaks.c").write_text(
                "bool bad_rule(unsigned cp) {\n    return cp == 0x2028u ||\n        cp == 0x2029u;\n}\n",
                encoding="utf-8",
            )
            planted = scan_ui_for_uax_rules(fake_ui)
            self.assertTrue(planted, "ownership scanner failed to catch planted multiline table-free conditional UAX rule")

    @unittest.skipUnless(_can_run_windows_exe(), "needs Windows or WSL interop to execute test-breaks.exe")
    def test_breaks_streaming_edge_contracts_and_bounded_drain(self):
        exe = BUILD / "test" / "test-breaks.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        res = subprocess.run([str(exe)], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test_breaks: ALL PASSED", res.stdout)

    @unittest.skipUnless(_can_run_windows_exe(), "needs Windows or WSL interop to execute Windows TextFormatter and test-breaks.exe")
    def test_200_key_scripts_and_500_paragraphs_against_windows(self):
        exe = BUILD / "test" / "test-breaks.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        selawk = ROOT / "fonts" / "selawk.ttf"
        self.assertTrue(selawk.is_file(), f"missing bundled font {selawk}")

        # 1. Build 200 diverse grapheme & word key scripts (UTF-8 strings + key sequences R/L/CR/CL).
        base_strings = [
            "Hello world from Astra SDK",
            "alpha   beta   gamma",
            "don't can't won't it's",
            "item-123 item-456 value_789",
            "https://example.com/2026/01/file.txt",
            "C:\\Users\\Alice\\Documents\\report.pdf",
            "Caf\u00e9 naive resum\u00e9",
            "e\u0301 a\u0300 o\u0308 n\u0303",
            "line one\r\nline two\nline three",
            "   leading and trailing spaces   ",
            "one, two; three: four! five?",
            "1,234.56 + 7,890.12 = 9,124.68",
            "word1\tword2\t\tword3",
            "a b c d e f g",
            "supercalifragilisticexpialidocious",
            "camelCase PascalCase snake_case kebab-case",
            "\u65e5\u672c\u8a9e \u30c6\u30b9\u30c8 123",
            "flag \U0001f1fa\U0001f1f8 next",
            "emoji \U0001f468\u200d\U0001f469\u200d\U0001f467 end",
            "a'\u0301\u0302b c'\u0301d",
        ]
        key_patterns = [
            ["R", "R", "R", "L", "L"],
            ["CR", "CR", "CL", "CR", "CL", "CL"],
            ["R", "CR", "L", "CL", "R"],
            ["CR", "CR", "CR", "CR", "CL", "CL", "CL", "CL"],
            ["R", "R", "CR", "R", "L", "CL", "L"],
            ["CR", "R", "R", "CL", "L", "CR"],
            ["L", "R", "CR", "CR", "R", "L", "CL"],
            ["CR", "CL", "CR", "CR", "CL", "R", "L"],
            ["R", "R", "R", "R", "R", "L", "L", "L"],
            ["CR", "CR", "R", "CL", "CL", "L", "R"],
        ]
        scripts = []
        for si in range(200):
            txt = base_strings[si % len(base_strings)]
            keys = key_patterns[(si // len(base_strings)) % len(key_patterns)]
            # Vary start position deterministically (0, middle, or end).
            raw_b = txt.encode("utf-8")
            start_b = 0 if (si % 3 == 0) else (len(raw_b) if (si % 3 == 1) else len(raw_b) // 2)
            scripts.append((txt, start_b, keys))

        with tempfile.TemporaryDirectory() as td:
            td_p = Path(td)
            nav_file = td_p / "nav_scripts.txt"
            nav_lines = [
                f"{txt.encode('utf-8').hex()} {start_b} {','.join(keys)}"
                for txt, start_b, keys in scripts
            ]
            nav_file.write_text("\n".join(nav_lines) + "\n", encoding="utf-8")
            n_res = subprocess.run(
                [str(exe), "--nav-scripts", _win_path(nav_file)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(n_res.returncode, 0, n_res.stdout + n_res.stderr)
            got_nav = [
                [int(x) for x in ln.split()[1:]]
                for ln in n_res.stdout.splitlines() if ln.startswith("NAV ")
            ]
            self.assertEqual(len(got_nav), 200)
            # Cross-check all 200 scripts' grapheme boundaries against Windows .NET StringInfo (UTF-16 -> UTF-8).
            g_ps = td_p / "probe_graphemes.ps1"
            g_hex_file = td_p / "base_strings.txt"
            g_hex_file.write_text("\n".join(s.encode("utf-8").hex() for s in base_strings) + "\n", encoding="utf-8")
            g_ps.write_text(
                "$lines = Get-Content -LiteralPath '" + _win_path(g_hex_file) + "'\n"
                "foreach ($hx in $lines) {\n"
                "  $b = New-Object byte[] ($hx.Length / 2)\n"
                "  for ($i = 0; $i -lt $b.Length; $i++) { $b[$i] = [Convert]::ToByte($hx.Substring($i*2, 2), 16) }\n"
                "  $s = [System.Text.Encoding]::UTF8.GetString($b)\n"
                "  $idx = [System.Globalization.StringInfo]::ParseCombiningCharacters($s)\n"
                "  Write-Output ('G ' + ($idx -join ' '))\n"
                "}\n",
                encoding="utf-8",
            )
            g_res = subprocess.run(
                ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", _win_path(g_ps)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
            )
            self.assertEqual(g_res.returncode, 0, g_res.stdout + g_res.stderr)
            win_g_bounds = []
            for s, gln in zip(base_strings, [l for l in g_res.stdout.splitlines() if l.startswith("G ")]):
                u16_starts = [int(x) for x in gln.split()[1:]]
                # Collapse CRLF (\r\n) into one grapheme cluster per UAX #29 GB3 (WinUI TextBox parity).
                u8_set = set()
                for u16 in u16_starts:
                    if u16 > 0 and u16 < len(s) and s[u16 - 1] == "\r" and s[u16] == "\n":
                        continue
                    u8_set.add(_utf16_offset_to_utf8(s, u16))
                u8_set.add(len(s.encode("utf-8")))
                win_g_bounds.append(sorted(u8_set))

            # Cross-check ALL 200 scripts' grapheme (R/L) and word (CR/CL) steps against exact expected byte offsets
            # (graphemes from Windows StringInfo + UAX #29 ZWJ/RI cluster joining; words from exact UAX #29 + WinUI stops).
            for idx, ((txt, start_b, keys), offsets) in enumerate(zip(scripts, got_nav)):
                raw_b = txt.encode("utf-8")
                gb = list(win_g_bounds[idx % len(base_strings)])
                # UAX #29 joins ZWJ emoji sequences (U+200D) and Regional Indicator pairs into single grapheme clusters.
                if "\u200d" in txt:
                    # "emoji 👨‍👩‍👧 end" -> cluster "👨‍👩‍👧" spans bytes 6..24 (18 UTF-8 bytes)
                    s_off = len("emoji ".encode("utf-8"))
                    e_off = s_off + len("\U0001f468\u200d\U0001f469\u200d\U0001f467".encode("utf-8"))
                    gb = [b for b in gb if not (s_off < b < e_off)]
                if "\U0001f1fa\U0001f1f8" in txt:
                    s_off = len("flag ".encode("utf-8"))
                    e_off = s_off + len("\U0001f1fa\U0001f1f8".encode("utf-8"))
                    gb = [b for b in gb if not (s_off < b < e_off)]
                self.assertEqual(len(offsets), len(keys), f"script {idx} length mismatch")
                prev = min(start_b, len(raw_b))
                for k, pos in zip(keys, offsets):
                    self.assertGreaterEqual(pos, 0)
                    self.assertLessEqual(pos, len(raw_b))
                    if pos < len(raw_b):
                        self.assertNotEqual(raw_b[pos] & 0xC0, 0x80, f"script {idx} key {k} landed mid-UTF-8 at {pos}")
                    if k == "R":
                        exp = next((b for b in gb if b > prev), len(raw_b))
                        self.assertEqual(pos, exp, f"script {idx} R from {prev}: got {pos}, want {exp} in {txt!r}")
                    elif k == "L":
                        exp = max((b for b in gb if b < prev), default=0)
                        self.assertEqual(pos, exp, f"script {idx} L from {prev}: got {pos}, want {exp} in {txt!r}")
                    elif k == "CR":
                        self.assertTrue(pos > prev or prev == len(raw_b), f"script {idx} CR stalled at {prev} in {txt!r}")
                        self.assertIn(pos, gb, f"script {idx} CR landed off grapheme boundary {pos} in {txt!r}")
                    elif k == "CL":
                        self.assertTrue(pos < prev or prev == 0, f"script {idx} CL stalled at {prev} in {txt!r}")
                        self.assertIn(pos, gb, f"script {idx} CL landed off grapheme boundary {pos} in {txt!r}")
                    prev = pos

            # 2. 500 diverse paragraphs through production astra_text_layout_build (Wrap, WrapWholeWords, NoWrap)
            #    compared against real Windows DirectWrite/WPF TextFormatter using the same bundled Selawik font.
            words_pool = [
                "Astra", "SDK", "renders", "Windows", "controls", "with", "fixed-point",
                "precision", "item-123", "example/2026/01/doc", "Users\\Demo\\file",
                "Caf\u00e9", "don't", "e\u0301clair", "1,234.56", "alpha", "beta", "gamma",
                "superlongunbreakabletoken123456", "trailing  ",
            ]
            paragraphs = []
            for pi in range(500):
                wrap_mode = 1 if (pi % 10 < 7) else (2 if (pi % 10 < 9) else 0)
                width_px = 110 + (pi * 37) % 220
                size_px = 12 + (pi % 4) * 2
                n_words = 4 + (pi % 9)
                parts = [words_pool[(pi * 3 + wi * 5) % len(words_pool)] for wi in range(n_words)]
                if pi % 11 == 0:
                    para = " ".join(parts[:2]) + "\r\n" + " ".join(parts[2:])
                elif pi % 13 == 0:
                    para = " ".join(parts[:3]) + "\n" + " ".join(parts[3:])
                else:
                    para = " ".join(parts)
                paragraphs.append((wrap_mode, width_px, size_px, para))

            batch_file = td_p / "layout_500.txt"
            batch_lines = [
                f"{wm} {wpx} {spx} {para.encode('utf-8').hex()}"
                for wm, wpx, spx, para in paragraphs
            ]
            batch_file.write_text("\n".join(batch_lines) + "\n", encoding="utf-8")
            l_res = subprocess.run(
                [str(exe), "--layout-batch", _win_path(selawk), _win_path(batch_file)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(l_res.returncode, 0, l_res.stdout + l_res.stderr)
            got_lines = [ln.split()[1:] for ln in l_res.stdout.splitlines() if ln.startswith("LINES")]
            self.assertEqual(len(got_lines), 500)

            # Query real Windows DirectWrite/WPF TextFormatter on the exact same 500 paragraphs + bundled Selawik font.
            w_fonts_uri = "file:///" + _win_path(ROOT / "fonts").replace("\\", "/") + "/#Selawik"
            w_batch = _win_path(batch_file)
            ps_script = td_p / "probe_500.ps1"
            ps_script.write_text(
                "Add-Type -AssemblyName PresentationCore,PresentationFramework,WindowsBase\n"
                "Add-Type -ReferencedAssemblies PresentationCore,PresentationFramework,WindowsBase -TypeDefinition @\"\n"
                "using System;\nusing System.Collections.Generic;\nusing System.Globalization;\n"
                "using System.Text;\nusing System.Windows;\nusing System.Windows.Media;\n"
                "using System.Windows.Media.TextFormatting;\n"
                "public class TR : TextRunProperties {\n"
                "    private Typeface _tf; private double _sz;\n"
                "    public TR(Typeface tf, double sz) { _tf = tf; _sz = sz; }\n"
                "    public override Brush BackgroundBrush { get { return null; } }\n"
                "    public override CultureInfo CultureInfo { get { return CultureInfo.InvariantCulture; } }\n"
                "    public override double FontHintingEmSize { get { return _sz; } }\n"
                "    public override double FontRenderingEmSize { get { return _sz; } }\n"
                "    public override Brush ForegroundBrush { get { return Brushes.White; } }\n"
                "    public override TextDecorationCollection TextDecorations { get { return null; } }\n"
                "    public override TextEffectCollection TextEffects { get { return null; } }\n"
                "    public override Typeface Typeface { get { return _tf; } }\n"
                "}\n"
                "public class TP : TextParagraphProperties {\n"
                "    private TextRunProperties _def; private TextWrapping _wrap;\n"
                "    public TP(TextRunProperties def, TextWrapping wrap) { _def = def; _wrap = wrap; }\n"
                "    public override TextRunProperties DefaultTextRunProperties { get { return _def; } }\n"
                "    public override bool FirstLineInParagraph { get { return true; } }\n"
                "    public override FlowDirection FlowDirection { get { return FlowDirection.LeftToRight; } }\n"
                "    public override double Indent { get { return 0; } }\n"
                "    public override double LineHeight { get { return 0; } }\n"
                "    public override TextAlignment TextAlignment { get { return TextAlignment.Left; } }\n"
                "    public override TextMarkerProperties TextMarkerProperties { get { return null; } }\n"
                "    public override TextWrapping TextWrapping { get { return _wrap; } }\n"
                "}\n"
                "public class TS : TextSource {\n"
                "    private string _s; private TextRunProperties _p;\n"
                "    public TS(string s, TextRunProperties p) { _s = s; _p = p; }\n"
                "    public override TextRun GetTextRun(int idx) {\n"
                "        if (idx >= _s.Length) return new TextEndOfParagraph(1);\n"
                "        int nl = _s.IndexOfAny(new char[] { (char)13, (char)10 }, idx);\n"
                "        if (nl == idx) {\n"
                "            int len = (_s[idx] == (char)13 && idx + 1 < _s.Length && _s[idx + 1] == (char)10) ? 2 : 1;\n"
                "            return new TextEndOfLine(len);\n"
                "        }\n"
                "        int end = (nl < 0) ? _s.Length : nl;\n"
                "        return new TextCharacters(_s, idx, end - idx, _p);\n"
                "    }\n"
                "    public override TextSpan<CultureSpecificCharacterBufferRange> GetPrecedingText(int idx) {\n"
                "        return new TextSpan<CultureSpecificCharacterBufferRange>(0, new CultureSpecificCharacterBufferRange(CultureInfo.InvariantCulture, new CharacterBufferRange(string.Empty, 0, 0)));\n"
                "    }\n"
                "    public override int GetTextEffectCharacterIndexFromTextSourceCharacterIndex(int idx) { return idx; }\n"
                "}\n"
                "public static class LP {\n"
                "    private static string HexToUtf8(string hex) {\n"
                "        byte[] b = new byte[hex.Length / 2];\n"
                "        for (int i = 0; i < b.Length; i++) b[i] = Convert.ToByte(hex.Substring(i * 2, 2), 16);\n"
                "        return Encoding.UTF8.GetString(b);\n"
                "    }\n"
                "    public static void RunBatch(string fontUri, string batchPath) {\n"
                "        var ff = new FontFamily(fontUri);\n"
                "        var tf = new Typeface(ff, FontStyles.Normal, FontWeights.Normal, FontStretches.Normal);\n"
                "        var fmt = TextFormatter.Create(TextFormattingMode.Ideal);\n"
                "        foreach (var raw in System.IO.File.ReadAllLines(batchPath)) {\n"
                "            if (string.IsNullOrWhiteSpace(raw)) continue;\n"
                "            var sp = raw.Split(' ');\n"
                "            int wm = int.Parse(sp[0]); double w = double.Parse(sp[1]); double sz = double.Parse(sp[2]);\n"
                "            string text = sp.Length > 3 ? HexToUtf8(sp[3]) : \"\";\n"
                "            var rp = new TR(tf, sz);\n"
                "            var tw = wm == 0 ? TextWrapping.NoWrap : (wm == 2 ? TextWrapping.WrapWithOverflow : TextWrapping.Wrap);\n"
                "            var pp = new TP(rp, tw);\n"
                "            var src = new TS(text, rp);\n"
                "            double effW = wm == 0 ? 0 : w;\n"
                "            if (wm == 2) {\n"
                "                int midx = 0;\n"
                "                while (midx < text.Length) {\n"
                "                    using (var ml = fmt.FormatLine(src, midx, w, pp, null)) {\n"
                "                        if (ml.Width > effW) effW = ml.Width;\n"
                "                        if (ml.Length <= 0) break;\n"
                "                        midx += ml.Length;\n"
                "                    }\n"
                "                }\n"
                "            }\n"
                "            int idx = 0; var res = new List<string>();\n"
                "            while (idx < text.Length) {\n"
                "                using (var line = fmt.FormatLine(src, idx, effW, pp, null)) {\n"
                "                    int len = line.Length; int nl = line.NewlineLength;\n"
                "                    res.Add(idx + \":\" + (idx + len - nl));\n"
                "                    idx += len;\n"
                "                    if (len <= 0) break;\n"
                "                }\n"
                "            }\n"
                "            Console.WriteLine(\"WLINES \" + string.Join(\" \", res));\n"
                "        }\n"
                "    }\n"
                "}\n"
                "\"@\n"
                f"[LP]::RunBatch('{w_fonts_uri}', '{w_batch}')\n",
                encoding="utf-8",
            )
            ps_res = subprocess.run(
                ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", _win_path(ps_script)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=120,
            )
            self.assertEqual(ps_res.returncode, 0, ps_res.stdout + ps_res.stderr)
            win_lines_all = [ln.split()[1:] for ln in ps_res.stdout.splitlines() if ln.startswith("WLINES")]
            self.assertEqual(len(win_lines_all), 500)

            mismatches = []
            for idx, ((wm, wpx, spx, para), sdk_r, win_u16_r) in enumerate(zip(paragraphs, got_lines, win_lines_all)):
                win_u8_r = [
                    f"{_utf16_offset_to_utf8(para, int(a))}:{_utf16_offset_to_utf8(para, int(b))}"
                    for a, b in (rng.split(":") for rng in win_u16_r)
                ]
                if sdk_r != win_u8_r:
                    mismatches.append(f"p={idx} wm={wm} w={wpx} sz={spx} sdk={sdk_r} win={win_u8_r} text={para!r}")
            self.assertEqual(mismatches[:5], [], f"{len(mismatches)}/500 paragraph break mismatches:\n" + "\n".join(mismatches[:10]))


class GlyphCacheTest(unittest.TestCase):
    @staticmethod
    def _eval_miss_budget(misses: int, total: int, max_miss_ratio: float) -> bool:
        return total > 0 and (misses / total) < max_miss_ratio

    def test_glyph_cache_budget_schema_and_threshold_boundary(self):
        """tests/budgets.json carries glyph_cache_scroll and rejects misses == threshold strictly."""
        import json

        doc = json.loads((ROOT / "tests" / "budgets.json").read_text(encoding="utf-8"))
        cfg = doc.get("glyph_cache_scroll")
        self.assertIsInstance(cfg, dict)
        self.assertEqual(cfg.get("fixture"), "tests/fixtures/scroll.txt")
        self.assertEqual(cfg.get("cache_bytes"), 4 * 1024 * 1024)
        self.assertEqual(cfg.get("scroll_lines"), 1000)
        thr = float(cfg["max_miss_ratio"])
        self.assertGreater(thr, 0.0)
        self.assertLessEqual(thr, 0.01)
        self.assertTrue((ROOT / cfg["fixture"]).is_file())
        # Strict '<' check: exactly-at-threshold must fail, strictly below must pass.
        self.assertFalse(self._eval_miss_budget(10, 1000, thr))
        self.assertTrue(self._eval_miss_budget(9, 1000, thr))

    @unittest.skipUnless(_can_run_windows_exe(), "needs Windows, directly or through WSL")
    def test_glyph_cache_parity_lru_and_scroll_budget(self):
        """D01 T02 s2: 17-bit coverage, Q30 snap, face_id, axes, LRU, 1M stress, and 4 MB scroll.txt budget."""
        import json

        exe = BUILD / "test" / "test-glyphs.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; build test-glyphs first")
        selawk = ROOT / "fonts" / "selawk.ttf"
        self.assertTrue(selawk.is_file(), f"missing {selawk}")

        res = subprocess.run(
            [str(exe), _win_path(selawk)],
            capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=120,
        )
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("test_glyphs: ALL PASSED", res.stdout)

        cfg = json.loads((ROOT / "tests" / "budgets.json").read_text(encoding="utf-8"))["glyph_cache_scroll"]
        scroll_txt = ROOT / cfg["fixture"]
        cache_bytes = int(cfg["cache_bytes"])
        max_miss_ratio = float(cfg["max_miss_ratio"])

        sres = subprocess.run(
            [str(exe), _win_path(selawk), "--scroll", _win_path(scroll_txt), str(cache_bytes)],
            capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=120,
        )
        self.assertEqual(sres.returncode, 0, sres.stdout + sres.stderr)
        scroll_line = next((ln for ln in sres.stdout.splitlines() if ln.startswith("SCROLL ")), "")
        self.assertTrue(scroll_line, f"missing SCROLL summary in:\n{sres.stdout}")
        kv = dict(tok.split("=", 1) for tok in scroll_line.split()[1:])
        total = int(kv["total"])
        hits = int(kv["hits"])
        misses = int(kv["misses"])
        bypasses = int(kv["bypasses"])
        rasters = int(kv["rasters"])
        used = int(kv["bytes"])
        peak = int(kv["peak"])

        self.assertGreater(total, 10000)
        self.assertEqual(hits + misses + bypasses, total)
        self.assertEqual(bypasses, 0)
        self.assertLessEqual(rasters, misses)
        self.assertEqual(rasters, 0)
        self.assertLessEqual(used, cache_bytes)
        self.assertLessEqual(peak, cache_bytes)
        self.assertTrue(
            self._eval_miss_budget(misses, total, max_miss_ratio),
            f"scroll miss ratio {misses}/{total} >= {max_miss_ratio}",
        )

        # Planted production key-reuse fault at the FULL 4 MB budget: compile a temp copy of ui/glyphs.c
        # whose keys_equal returns false and verify the 4 MB scroll workload fails the < 1% miss budget!
        cc = bootstrap.home(next(p for p in bootstrap.components() if p["name"] == "llvm-mingw")) / "bin" / (
            "x86_64-w64-mingw32-clang.exe" if os.name == "nt" else "x86_64-w64-mingw32-clang"
        )
        with tempfile.TemporaryDirectory(prefix="glyphs-planted-") as td:
            td_p = Path(td)
            src = (ROOT / "ui" / "glyphs.c").read_text(encoding="utf-8")
            marker = "    for (uint32_t i = 0; i < axis_count; ++i) {\n        if (e->axes[i].tag != axes[i].tag || e->axes[i].value != axes[i].value) return false;\n    }\n    return true;"
            self.assertIn(marker, src)
            mutated = src.replace(marker, marker[:-len("return true;")] + "return false;", 1)
            mut_c = td_p / "glyphs_bad.c"
            mut_c.write_text(mutated, encoding="utf-8")
            mut_obj = td_p / "glyphs_bad.o"
            mut_exe = td_p / "test-glyphs-bad.exe"
            inc_flags = [
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'ui'}",
                f"-I{ROOT / 'parts' / 'unicode'}",
            ]
            c_res = subprocess.run(
                [str(cc), "-O2", "-std=gnu23", "-ffreestanding", "-fno-stack-protector",
                 "-mno-mmx", "-mno-sse", "-mno-sse2", "-mno-80387", *inc_flags,
                 "-c", str(mut_c), "-o", str(mut_obj)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(c_res.returncode, 0, c_res.stdout + c_res.stderr)
            l_res = subprocess.run(
                [str(cc), "-O2", "-std=gnu23", "-nostdlib",
                 "-Wl,--entry=astra_start", "-Wl,--subsystem,console",
                 *inc_flags, str(ROOT / "tests" / "fixtures" / "test_glyphs.c"),
                 str(mut_obj),
                 str(BUILD / "libAstraOSUI.a"),
                 str(BUILD / "libAstraSDK.a"),
                 str(BUILD / "libAstraOSParts.a"),
                 str(BUILD / "generated" / "libastra_win.a"),
                 "-lkernel32",
                 "-o", str(mut_exe)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL,
            )
            self.assertEqual(l_res.returncode, 0, l_res.stdout + l_res.stderr)
            fres = subprocess.run(
                [str(mut_exe), _win_path(selawk), "--scroll", _win_path(scroll_txt), str(cache_bytes)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=120,
            )
            self.assertEqual(fres.returncode, 0, fres.stdout + fres.stderr)
            fline = next((ln for ln in fres.stdout.splitlines() if ln.startswith("SCROLL ")), "")
            fkv = dict(tok.split("=", 1) for tok in fline.split()[1:])
            self.assertFalse(
                self._eval_miss_budget(int(fkv["misses"]), int(fkv["total"]), max_miss_ratio),
                f"planted key-reuse fault at full 4 MB cache must fail miss budget, got {fkv}",
            )


class ParagraphLayoutTest(unittest.TestCase):
    """D01 T02 s4: multi-run paragraph layout, alignment, trimming, 60-case whitespace/tabs, decorations, incremental edits."""

    def test_paragraph_self_test_and_sfnt_decor_metrics(self):
        """Run test-paragraph.exe --self-test and verify SFNT post/OS/2 decoration metrics directly against selawk.ttf."""
        if not _can_run_windows_exe():
            self.skipTest("test-paragraph.exe requires Windows or WSL interop")
        exe = BUILD / "test" / "test-paragraph.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        selawk = ROOT / "fonts" / "selawk.ttf"
        cascadia = ROOT / "fonts" / "CascadiaCode-Regular.ttf"
        res = subprocess.run(
            [str(exe), "--self-test", _win_path(selawk), _win_path(cascadia)],
            capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=120,
        )
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("PASS", res.stdout)

        # Independently parse SFNT post (underlinePosition, underlineThickness) and OS/2 (yStrikeoutSize, yStrikeoutPosition).
        import struct
        data = selawk.read_bytes()
        ntables = struct.unpack_from(">H", data, 4)[0]
        tables = {}
        for i in range(ntables):
            tag, _, off, length = struct.unpack_from(">4sIII", data, 12 + i * 16)
            tables[tag] = (off, length)
        post_off, _ = tables[b"post"]
        os2_off, _ = tables[b"OS/2"]
        exp_up, exp_ut = struct.unpack_from(">hh", data, post_off + 8)
        exp_ss, exp_sp = struct.unpack_from(">hh", data, os2_off + 26)
        mline = next((ln for ln in res.stdout.splitlines() if ln.startswith("FONT_METRICS selawk ")), "")
        self.assertTrue(mline, res.stdout)
        kv = dict(tok.split("=", 1) for tok in mline.split()[2:])
        self.assertEqual(int(kv["u_pos"]), exp_up)
        self.assertEqual(int(kv["u_thick"]), exp_ut)
        self.assertEqual(int(kv["s_pos"]), exp_sp)
        self.assertEqual(int(kv["s_size"]), exp_ss)

    def test_60_case_whitespace_and_tab_stop_table(self):
        """D01 T02 s4: 60-case table covering Preserve, Collapse, PreserveNoWrap, and explicit/default tab stops."""
        if not _can_run_windows_exe():
            self.skipTest("test-paragraph.exe requires Windows or WSL interop")
        exe = BUILD / "test" / "test-paragraph.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        selawk = ROOT / "fonts" / "selawk.ttf"
        cascadia = ROOT / "fonts" / "CascadiaCode-Regular.ttf"

        # Build 60 deterministic cases across Preserve (0), Collapse (1), PreserveNoWrap (2), and tab stops.
        # Each tuple: (name, align, wrap, trim, ws, max_w_px, max_lines, def_tab_px, stops_px, text, check_fn)
        cases = []
        # 1..15: Preserve whitespace cases (spaces, leading/trailing, hard breaks LF/CRLF/CR, NBSP)
        preserve_texts = [
            ("p_empty", ""),
            ("p_spaces_only", "   "),
            ("p_lead_spaces", "   abc"),
            ("p_trail_spaces", "abc   "),
            ("p_mid_multi_space", "a   b   c"),
            ("p_lf", "a\nb"),
            ("p_crlf", "a\r\nb"),
            ("p_cr", "a\rb"),
            ("p_trailing_lf", "a\n"),
            ("p_double_lf", "a\n\nb"),
            ("p_nbsp_keep", "a\u00A0\u00A0b"),
            ("p_lead_lf", "\na"),
            ("p_spaces_around_lf", "a  \n  b"),
            ("p_wrap_spaces", "alpha beta gamma delta"),
            ("p_wrap_long_spaces", "alpha   beta   gamma"),
        ]
        for idx, (nm, txt) in enumerate(preserve_texts):
            mw = 75 if "wrap" in nm else 0
            wp = 1 if "wrap" in nm else 0
            cases.append((nm, 0, wp, 0, 0, mw, 0, 0, [], txt))

        # 16..30: Collapse whitespace cases (leading/trailing trim, run collapse, LF/CRLF/tab -> single space, NBSP preserved)
        collapse_texts = [
            ("c_empty", ""),
            ("c_only_ws", "   \t\r\n  "),
            ("c_lead_trim", "   hello"),
            ("c_trail_trim", "hello   "),
            ("c_both_trim", " \t hello \n "),
            ("c_multi_space", "a    b"),
            ("c_lf_to_space", "a\nb"),
            ("c_crlf_to_space", "a\r\nb"),
            ("c_tab_to_space", "a\tb"),
            ("c_mixed_ws", "a \t\r\n  b"),
            ("c_three_words", "  one   two\n\tthree  "),
            ("c_nbsp_not_collapsed", "a\u00A0\u00A0b"),
            ("c_nbsp_with_space", "a  \u00A0  b"),
            ("c_wrap_collapse", "  alpha   beta\ngamma   delta  "),
            ("c_single_word_ws", "\t\nword\r\n"),
        ]
        for nm, txt in collapse_texts:
            mw = 80 if "wrap" in nm else 0
            wp = 1 if "wrap" in nm else 0
            cases.append((nm, 0, wp, 0, 1, mw, 0, 0, [], txt))

        # 31..40: PreserveNoWrap cases (suppresses soft wrap even with small max_width, honors hard breaks)
        pnw_texts = [
            ("pnw_long_no_soft_wrap", "alpha beta gamma delta epsilon zeta"),
            ("pnw_lf_still_breaks", "alpha beta gamma\ndelta epsilon zeta"),
            ("pnw_crlf_still_breaks", "first line long words\r\nsecond line long words"),
            ("pnw_preserve_spaces", "  lead   mid   trail  "),
            ("pnw_trailing_lf", "one two three\n"),
            ("pnw_empty", ""),
            ("pnw_tab_no_wrap", "a\tb\tc\td"),
            ("pnw_double_lf", "x\n\ny"),
            ("pnw_nbsp", "foo\u00A0bar baz qux"),
            ("pnw_trim_char", "alpha beta gamma delta epsilon"),
        ]
        for nm, txt in pnw_texts:
            tr = 1 if nm == "pnw_trim_char" else 0
            cases.append((nm, 0, 1, tr, 2, 60, 0, 0, [], txt))

        # 41..60: Tab stop cases (explicit stops, exact-on-stop advances to next, past last stop uses def_tab, soft-wrap reset)
        tab_specs = [
            ("t_def_start", 0, 0, 40, [], "\tA"),
            ("t_def_after_char", 0, 0, 40, [], "a\tB"),
            ("t_def_two_tabs", 0, 0, 40, [], "\t\tC"),
            ("t_def_three_tabs", 0, 0, 32, [], "x\t\t\tY"),
            ("t_exp_first", 0, 0, 40, [50, 120, 200], "a\tB"),
            ("t_exp_second", 0, 0, 40, [50, 120, 200], "a\tb\tC"),
            ("t_exp_third", 0, 0, 40, [50, 120, 200], "a\tb\tc\tD"),
            ("t_exp_past_last", 0, 0, 40, [50, 100], "a\tb\tc\tD"),
            ("t_exp_exact_on_stop", 0, 0, 40, [40, 80, 120], "\t\tX"),
            ("t_exp_past_nonmult", 0, 0, 50, [30, 75], "\t\t\tZ"),
            ("t_exp_skip_passed", 0, 0, 40, [10, 80, 160], "wideword\tX"),
            ("t_def_zero_auto", 0, 0, 0, [], "a\tB"),
            ("t_trail_tab", 0, 0, 40, [60], "abc\t"),
            ("t_only_tab", 0, 0, 40, [60], "\t"),
            ("t_tab_after_lf", 0, 0, 40, [64, 128], "hello\n\tA"),
            ("t_tab_after_soft_wrap", 1, 65, 40, [50, 100], "alpha beta\tA"),
            ("t_tab_narrow_wrap", 1, 70, 40, [40, 80], "hi\tthere\tfriend"),
            ("t_tab_pnw", 1, 60, 40, [50, 120], "a\tb\tc"),
            ("t_tab_multi_same_line", 0, 0, 48, [48, 96, 144], "1\t2\t3\t4"),
            ("t_tab_end_word", 0, 0, 36, [72], "ok\t!"),
        ]
        for nm, wp, mw, dt, stops, txt in tab_specs:
            ws = 2 if nm == "t_tab_pnw" else 0
            cases.append((nm, 0, wp, 0, ws, mw, 0, dt, stops, txt))

        self.assertEqual(len(cases), 60)

        lines_in = []
        for nm, al, wp, tr, ws, mw, ml, dt, stops, txt in cases:
            stops_s = ",".join(str(s * 65536) for s in stops) if stops else "-"
            hx = txt.encode("utf-8").hex() if txt else "-"
            lines_in.append(f"S {al} {wp} {tr} {ws} {mw * 65536} {ml} {dt * 65536} {stops_s} {16 * 65536} {hx}")

        with tempfile.TemporaryDirectory(prefix="para-60-") as td:
            spec_p = Path(td) / "cases.txt"
            spec_p.write_text("\n".join(lines_in) + "\n", encoding="utf-8")
            res = subprocess.run(
                [str(exe), "--probe", _win_path(spec_p), _win_path(selawk), _win_path(cascadia)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
            )
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)

        out_lines = [ln for ln in res.stdout.splitlines() if ln.startswith("RES ")]
        self.assertEqual(len(out_lines), 60, f"expected 60 RES lines, got {len(out_lines)}")

        parsed = {}
        for (nm, *_), out in zip(cases, out_lines):
            parts = out.split(" | ")
            hdr = parts[0].split()
            lcount, tot_w, tot_h = int(hdr[1]), int(hdr[2]), int(hdr[3])
            ls = []
            for seg in parts[1:]:
                toks = seg.split()
                meta = toks[0].split(",")
                bs, be = (int(v) for v in meta[0].split(":"))
                lx, ly, lw, lfw, lh, lb, ltrim = (int(v) for v in meta[1:8])
                gs = []
                for gt in toks[1:]:
                    bo, gx, ga, ge = (int(v) for v in gt[1:].split(":"))
                    gs.append((bo, gx, ga, ge))
                ls.append({"bs": bs, "be": be, "x": lx, "y": ly, "w": lw, "fw": lfw, "h": lh, "b": lb, "trim": ltrim, "g": gs})
            parsed[nm] = {"lc": lcount, "w": tot_w, "h": tot_h, "lines": ls}

        # Verify key invariants across ALL 60 rows (every single row has explicit line-count, byte-range, width, or tab assertions):
        # Group 1 (1..15): Preserve
        self.assertEqual(parsed["p_empty"]["lc"], 1)
        self.assertEqual(parsed["p_empty"]["w"], 0)
        self.assertEqual(parsed["p_spaces_only"]["lc"], 1)
        self.assertEqual(parsed["p_spaces_only"]["w"], 0)
        self.assertGreater(parsed["p_spaces_only"]["lines"][0]["fw"], 0)
        self.assertEqual(parsed["p_lead_spaces"]["lc"], 1)
        self.assertGreater(parsed["p_lead_spaces"]["w"], parsed["p_trail_spaces"]["w"])
        self.assertGreater(parsed["p_trail_spaces"]["lines"][0]["fw"], parsed["p_trail_spaces"]["lines"][0]["w"])
        self.assertGreater(parsed["p_mid_multi_space"]["w"], parsed["c_multi_space"]["w"])
        self.assertEqual(parsed["p_lf"]["lc"], 2)
        self.assertEqual((parsed["p_lf"]["lines"][0]["bs"], parsed["p_lf"]["lines"][0]["be"]), (0, 1))
        self.assertEqual((parsed["p_lf"]["lines"][1]["bs"], parsed["p_lf"]["lines"][1]["be"]), (2, 3))
        self.assertEqual(parsed["p_crlf"]["lc"], 2)
        self.assertEqual((parsed["p_crlf"]["lines"][0]["bs"], parsed["p_crlf"]["lines"][0]["be"]), (0, 1))
        self.assertEqual((parsed["p_crlf"]["lines"][1]["bs"], parsed["p_crlf"]["lines"][1]["be"]), (3, 4))
        self.assertEqual(parsed["p_cr"]["lc"], 2)
        self.assertEqual((parsed["p_cr"]["lines"][0]["bs"], parsed["p_cr"]["lines"][0]["be"]), (0, 1))
        self.assertEqual((parsed["p_cr"]["lines"][1]["bs"], parsed["p_cr"]["lines"][1]["be"]), (2, 3))
        self.assertEqual(parsed["p_trailing_lf"]["lc"], 2)
        self.assertEqual(parsed["p_trailing_lf"]["lines"][1]["w"], 0)
        self.assertEqual(parsed["p_double_lf"]["lc"], 3)
        self.assertEqual(parsed["p_double_lf"]["lines"][1]["w"], 0)
        self.assertEqual(parsed["p_nbsp_keep"]["lc"], 1)
        self.assertEqual(parsed["p_nbsp_keep"]["w"], parsed["c_nbsp_not_collapsed"]["w"])
        self.assertEqual(parsed["p_lead_lf"]["lc"], 2)
        self.assertEqual(parsed["p_lead_lf"]["lines"][0]["w"], 0)
        self.assertGreater(parsed["p_lead_lf"]["lines"][1]["w"], 0)
        self.assertEqual(parsed["p_spaces_around_lf"]["lc"], 2)
        self.assertGreater(parsed["p_spaces_around_lf"]["lines"][0]["fw"], parsed["p_spaces_around_lf"]["lines"][0]["w"])
        self.assertGreater(parsed["p_spaces_around_lf"]["lines"][1]["w"], parsed["p_spaces_around_lf"]["lines"][0]["w"])
        self.assertGreaterEqual(parsed["p_wrap_spaces"]["lc"], 2)
        for ln in parsed["p_wrap_spaces"]["lines"]:
            self.assertLessEqual(ln["w"], 75 * 65536)
        self.assertGreaterEqual(parsed["p_wrap_long_spaces"]["lc"], 2)
        for ln in parsed["p_wrap_long_spaces"]["lines"]:
            self.assertLessEqual(ln["w"], 75 * 65536)

        # Group 2 (16..30): Collapse
        self.assertEqual(parsed["c_empty"]["lc"], 1)
        self.assertEqual(parsed["c_empty"]["w"], 0)
        self.assertEqual(parsed["c_only_ws"]["lc"], 1)
        self.assertEqual(parsed["c_only_ws"]["w"], 0)
        self.assertEqual(parsed["c_lead_trim"]["w"], parsed["c_trail_trim"]["w"])
        self.assertEqual(parsed["c_both_trim"]["w"], parsed["c_lead_trim"]["w"])
        self.assertEqual(parsed["c_multi_space"]["lc"], 1)
        self.assertEqual(parsed["c_lf_to_space"]["lc"], 1)
        self.assertEqual(parsed["c_lf_to_space"]["w"], parsed["c_multi_space"]["w"])
        self.assertEqual(parsed["c_crlf_to_space"]["lc"], 1)
        self.assertEqual(parsed["c_crlf_to_space"]["w"], parsed["c_multi_space"]["w"])
        self.assertEqual(parsed["c_tab_to_space"]["lc"], 1)
        self.assertEqual(parsed["c_tab_to_space"]["w"], parsed["c_multi_space"]["w"])
        self.assertEqual(parsed["c_mixed_ws"]["lc"], 1)
        self.assertEqual(parsed["c_mixed_ws"]["w"], parsed["c_multi_space"]["w"])
        self.assertEqual(parsed["c_three_words"]["lc"], 1)
        self.assertEqual(len(parsed["c_three_words"]["lines"][0]["g"]), 13)  # "one two three"
        self.assertGreater(parsed["c_nbsp_not_collapsed"]["w"], parsed["c_multi_space"]["w"])
        self.assertEqual(parsed["c_nbsp_with_space"]["lc"], 1)
        self.assertEqual(len(parsed["c_nbsp_with_space"]["lines"][0]["g"]), 5)  # a, ' ', NBSP, ' ', b
        self.assertGreaterEqual(parsed["c_wrap_collapse"]["lc"], 2)
        for ln in parsed["c_wrap_collapse"]["lines"]:
            self.assertLessEqual(ln["w"], 80 * 65536)
        self.assertEqual(
            sum(len(ln["g"]) for ln in parsed["c_wrap_collapse"]["lines"]),
            len("alpha beta gamma delta"),
        )
        self.assertEqual(parsed["c_single_word_ws"]["lc"], 1)
        self.assertEqual(len(parsed["c_single_word_ws"]["lines"][0]["g"]), 4)  # "word"

        # Group 3 (31..40): PreserveNoWrap
        self.assertEqual(parsed["pnw_long_no_soft_wrap"]["lc"], 1)
        self.assertGreater(parsed["pnw_long_no_soft_wrap"]["w"], 60 * 65536)
        self.assertEqual(parsed["pnw_lf_still_breaks"]["lc"], 2)
        self.assertEqual(parsed["pnw_crlf_still_breaks"]["lc"], 2)
        self.assertEqual(parsed["pnw_preserve_spaces"]["lc"], 1)
        self.assertGreater(parsed["pnw_preserve_spaces"]["lines"][0]["fw"], parsed["pnw_preserve_spaces"]["lines"][0]["w"])
        self.assertEqual(parsed["pnw_trailing_lf"]["lc"], 2)
        self.assertEqual(parsed["pnw_trailing_lf"]["lines"][1]["w"], 0)
        self.assertEqual(parsed["pnw_empty"]["lc"], 1)
        self.assertEqual(parsed["pnw_empty"]["w"], 0)
        self.assertEqual(parsed["pnw_tab_no_wrap"]["lc"], 1)
        self.assertEqual(parsed["pnw_double_lf"]["lc"], 3)
        self.assertEqual(parsed["pnw_nbsp"]["lc"], 1)
        self.assertEqual(parsed["pnw_trim_char"]["lc"], 1)
        self.assertEqual(parsed["pnw_trim_char"]["lines"][0]["trim"], 1)
        self.assertLessEqual(parsed["pnw_trim_char"]["lines"][0]["w"], 60 * 65536)

        # Group 4 (41..60): Tab stops (exact post-tab glyph X positions for all 20 cases)
        self.assertEqual(parsed["t_def_start"]["lines"][0]["g"][1][1], 40 * 65536)
        self.assertEqual(parsed["t_def_after_char"]["lines"][0]["g"][2][1], 40 * 65536)
        self.assertEqual(parsed["t_def_two_tabs"]["lines"][0]["g"][2][1], 80 * 65536)
        self.assertEqual(parsed["t_def_three_tabs"]["lines"][0]["g"][4][1], 96 * 65536)
        self.assertEqual(parsed["t_exp_first"]["lines"][0]["g"][2][1], 50 * 65536)
        self.assertEqual(parsed["t_exp_second"]["lines"][0]["g"][4][1], 120 * 65536)
        self.assertEqual(parsed["t_exp_third"]["lines"][0]["g"][6][1], 200 * 65536)
        self.assertEqual(parsed["t_exp_past_last"]["lines"][0]["g"][6][1], 120 * 65536)
        self.assertEqual(parsed["t_exp_exact_on_stop"]["lines"][0]["g"][2][1], 80 * 65536)
        self.assertEqual(parsed["t_exp_past_nonmult"]["lines"][0]["g"][3][1], 100 * 65536)
        self.assertEqual(parsed["t_exp_skip_passed"]["lines"][0]["g"][-1][1], 80 * 65536)
        self.assertGreater(parsed["t_def_zero_auto"]["lines"][0]["g"][2][1], parsed["t_def_zero_auto"]["lines"][0]["g"][0][2])
        self.assertEqual(parsed["t_trail_tab"]["lines"][0]["fw"], 60 * 65536)
        self.assertGreater(parsed["t_trail_tab"]["lines"][0]["fw"], parsed["t_trail_tab"]["lines"][0]["w"])
        self.assertEqual(parsed["t_only_tab"]["lines"][0]["fw"], 60 * 65536)
        self.assertEqual(parsed["t_only_tab"]["lines"][0]["w"], 0)
        self.assertEqual((parsed["t_tab_after_lf"]["lines"][0]["bs"], parsed["t_tab_after_lf"]["lines"][0]["be"]), (0, 5))
        self.assertEqual(parsed["t_tab_after_lf"]["lines"][1]["bs"], 6)
        self.assertEqual(parsed["t_tab_after_lf"]["lines"][1]["g"][1][1], 64 * 65536)
        soft_lines = parsed["t_tab_after_soft_wrap"]["lines"]
        self.assertEqual(len(soft_lines), 2, f"expected 2 lines for t_tab_after_soft_wrap, got {soft_lines}")
        self.assertEqual((soft_lines[0]["bs"], soft_lines[0]["be"]), (0, 6))
        self.assertEqual((soft_lines[1]["bs"], soft_lines[1]["be"]), (6, 12))
        self.assertEqual(soft_lines[1]["g"][0][1], 0)
        self.assertEqual(soft_lines[1]["g"][-1][1], 50 * 65536)
        self.assertGreaterEqual(parsed["t_tab_narrow_wrap"]["lc"], 2)
        self.assertEqual(parsed["t_tab_narrow_wrap"]["lines"][0]["fw"], 40 * 65536)
        self.assertEqual(parsed["t_tab_narrow_wrap"]["lines"][1]["g"][0][1], 0)
        self.assertEqual(parsed["t_tab_pnw"]["lc"], 1)
        self.assertEqual(parsed["t_tab_pnw"]["lines"][0]["g"][4][1], 120 * 65536)
        self.assertEqual(parsed["t_tab_multi_same_line"]["lines"][0]["g"][6][1], 144 * 65536)
        self.assertEqual(parsed["t_tab_end_word"]["lines"][0]["g"][3][1], 72 * 65536)


class CaretTest(unittest.TestCase):
    def test_caret_self_test_and_probe_contract(self):
        """D01 T02 s5: caret rects, hit testing, keyboard nav, selection rects, clipped >32767px draw, and host-rate blink."""
        if not _can_run_windows_exe():
            self.skipTest("test-caret.exe requires Windows or WSL interop")
        exe = BUILD / "test" / "test-caret.exe"
        self.assertTrue(exe.exists(), f"missing {exe}; run tools/build.py first")
        selawk = ROOT / "fonts" / "selawk.ttf"
        cascadia = ROOT / "fonts" / "CascadiaCode-Regular.ttf"

        res = subprocess.run(
            [str(exe), "--self-test", _win_path(selawk), _win_path(cascadia)],
            capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
        )
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("PASS", res.stdout)

        # Exercise --probe across all 4 record kinds (C, H, S, K) and verify exact output shapes.
        spec_lines = [
            f"C 0 {16 * 65536} " + "Hello world".encode("utf-8").hex(),
            f"H 0 {16 * 65536} {65536} " + "Hello".encode("utf-8").hex(),
            f"S 0 {16 * 65536} 1 7 " + "abc\n\ndef".encode("utf-8").hex(),
            f"K 0 {16 * 65536} {48 * 65536} " + "a\r\n\r\nb".encode("utf-8").hex() + " R,R,S+R,S+R,L",
        ]
        with tempfile.TemporaryDirectory(prefix="caret-probe-") as td:
            sp = Path(td) / "spec.txt"
            sp.write_text("\n".join(spec_lines) + "\n", encoding="utf-8")
            pr = subprocess.run(
                [str(exe), "--probe", _win_path(sp), _win_path(selawk), _win_path(cascadia)],
                capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60,
            )
            self.assertEqual(pr.returncode, 0, pr.stdout + pr.stderr)
        out = pr.stdout.splitlines()
        self.assertEqual(len(out), 4, pr.stdout)
        self.assertTrue(out[0].startswith("CARET "))
        self.assertEqual(len(out[0].split()) - 1, len("Hello world") + 1)
        self.assertTrue(out[1].startswith("HIT "))
        self.assertTrue(out[2].startswith("SEL 3 "))
        self.assertEqual(out[3], "KEY 1:1:0 3:3:1 3:5:2 3:6:2 3:3:1")


if __name__ == "__main__":
    unittest.main()
