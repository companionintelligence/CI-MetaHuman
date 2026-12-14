import json
import tempfile
import unittest
from pathlib import Path

from stage_runtime import stage


class StageRuntime(unittest.TestCase):
    def test_stages_runtime_without_editor_extensions(self):
        with tempfile.TemporaryDirectory() as work:
            parent = Path(work)
            source = parent / "Content"
            source.mkdir()
            target = parent / "staged"
            with self.assertRaises(ValueError):
                stage(target, source)
            (source / "AUTHOR_RESULT.txt").write_text("fixture")
            with self.assertRaises(ValueError):
                stage(source / "recursive", source)
            stage(target, source)
            descriptor = json.loads((target / "MetaHumanLocalLLM.uproject").read_text())
            plugins = {p["Name"] for p in descriptor["Plugins"]}
            self.assertTrue({"CICompanion", "PixelStreaming2", "OpenXR"} <= plugins)
            self.assertFalse({"VibeUE", "VibeMetaHumans"} & plugins)
            self.assertEqual([p.name for p in (target / "Plugins").iterdir()], ["CICompanion"])
            for name in ("LICENSE", "NOTICE.md", "CREDITS.md", "Content/Fonts/OFL-Montserrat.txt",
                         "Deployment/Dockerfile", "Content/AUTHOR_RESULT.txt"):
                self.assertTrue((target / name).is_file(), name)
            with self.assertRaises(FileExistsError):
                stage(target, source)


if __name__ == "__main__":
    unittest.main()
