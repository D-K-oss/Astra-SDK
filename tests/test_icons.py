"""Unit tests for the Astra Symbols CI gate (tools/check_icons.py)."""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import check_icons


class IconGateTests(unittest.TestCase):
    def test_repo_manifest_verdicts_and_final_calls_pass(self):
        self.assertEqual(check_icons.check_verdicts(ROOT / "icons"), [])

    def test_unreviewed_glyph_is_refused(self):
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            (d / "review").mkdir()
            (d / "manifest.json").write_text(json.dumps([
                {"name": "GoodGlyph"},
                {"name": "FinalCallGlyph"},
                {"name": "UnreviewedGlyph"},
            ]), encoding="utf-8")
            (d / "review" / "astra-verdicts.json").write_text(json.dumps({
                "GoodGlyph": {"verdict": "PASS", "defects": []},
                "FinalCallGlyph": {"verdict": "FAIL", "defects": ["cap"]},
            }), encoding="utf-8")
            (d / "README.md").write_text(
                "# Icons\n\n## Review record\n\n- **FinalCallGlyph:** kept.\n",
                encoding="utf-8",
            )
            errors = check_icons.check_verdicts(d)
            self.assertEqual(len(errors), 1)
            self.assertIn("UnreviewedGlyph", errors[0])


if __name__ == "__main__":
    unittest.main()
