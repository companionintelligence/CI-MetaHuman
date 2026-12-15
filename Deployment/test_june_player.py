"""Check the opt-in player on a blank page, independently of the editor."""
import os
import unittest
from unittest.mock import patch

from patch_pixelstreaming_player import patch_ai_notice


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
