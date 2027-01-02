"""Check the opt-in player on a blank page, independently of the editor."""
import os
from pathlib import Path
import unittest
from unittest.mock import patch

from patch_pixelstreaming_player import (CREDITS_MARKER, FONT_MARKER, MARKER,
                                         patch_ai_notice, patch_html)


class JunePlayer(unittest.TestCase):
    @patch.dict(os.environ, {"MHLLM_RESIDENT": "june"})
    def test_operator_name_and_controls(self):
        page = patch_ai_notice("<body></body>")
        self.assertIn("June is an AI", page)
        self.assertNotIn("Eliza", page)
        self.assertIn("Privacy", page)
        self.assertIn("#playerUI #controls", page)
        self.assertEqual(patch_ai_notice(page), page)

    @patch.dict(os.environ, {"MHLLM_RESIDENT": "mannequin"})
    def test_default_unchanged(self):
        page = patch_ai_notice("<body></body>")
        self.assertNotIn("June", page)
        self.assertNotIn("#playerUI #controls", page)

    def test_stale_resident_disclosure_rejected_on_already_patched_page(self):
        base = f"<body>{MARKER} {FONT_MARKER} {CREDITS_MARKER}</body>"
        with patch.dict(os.environ, {"MHLLM_RESIDENT": "june"}):
            june = patch_ai_notice(base)
            self.assertEqual(patch_html(june), june)
        with patch.dict(os.environ, {"MHLLM_RESIDENT": "mannequin"}):
            with self.assertRaisesRegex(ValueError, "disclosure"):
                patch_html(june)

    @patch.dict(os.environ, {"MHLLM_RESIDENT": "june", "PRIVACY_POLICY_URL": "https://example.org/policy"})
    def test_wrong_privacy_policy_and_duplicate_notices_rejected(self):
        page = patch_ai_notice("<body></body>")
        for value in (page.replace("example.org", "example.net"), page.replace("</body>", page[6:])):
            with self.assertRaisesRegex(ValueError, "disclosure"):
                patch_ai_notice(value)

    @patch.dict(os.environ, {"MHLLM_RESIDENT": "june"})
    def test_stock_player_and_native_disclosure_agree(self):
        root = Path(__file__).resolve().parents[1]
        native = root / "Plugins/CICompanion/Source/CICompanion/Public/UI/SCompanionAiNotice.h"
        notice = "June is an AI. Her replies are generated and can be wrong."
        page = patch_html("<html><head><title>Pixel Streaming</title></head><body></body></html>")
        self.assertEqual(page.count(notice), 1)
        self.assertEqual(page, patch_html(page))
        self.assertIn(notice, native.read_text(encoding="utf-8"))
