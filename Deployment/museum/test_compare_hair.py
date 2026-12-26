from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import compare_hair


class ComparisonTests(unittest.TestCase):
    def setUp(self):
        work = TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.movie = self.root / "comparison.mp4"

    def test_refuses_to_overwrite(self):
        self.movie.touch()
        with self.assertRaises(FileExistsError):
            compare_hair.edit(self.root, self.movie)

    @patch("compare_hair.COUNT", 2)
    @patch("compare_hair.subprocess.run")
    def test_pairing_and_gap(self, run):
        for i, (style, _) in enumerate(compare_hair.PAIRS):
            for name in ("stock", style):
                folder = self.root / f"{i}-{name}"
                folder.mkdir()
                for n in [0, 1]:
                    (folder / f"frame-{n:04d}.png").touch()
        compare_hair.edit(self.root, self.movie)
        args = run.call_args.args[0]
        self.assertEqual([Path(args[i + 1]).parent.name for i, arg in enumerate(args) if arg == "-i"],
                         ["0-stock", "0-bob", "1-stock", "1-pony", "2-stock", "2-waves"])
        (self.root / "1-pony" / "frame-0001.png").unlink()
        with self.assertRaises(ValueError):
            compare_hair.edit(self.root, self.movie)
        run.assert_called_once()

    @patch("compare_hair.COUNT", 2)
    @patch("compare_hair.subprocess.run")
    def test_physics_has_three_turns_then_two_short_controls(self, run):
        expected = []
        for style in ("bob", "pony", "waves", "contacts", "probe"):
            for side in ("L", "R"):
                folder = self.root / f"{style}-{side}"
                expected.append(folder.name)
                folder.mkdir()
                (folder / "frame-0000.png").touch()
                if style not in ("contacts", "probe"):
                    (folder / "frame-0001.png").touch()
        compare_hair.edit(self.root, self.movie, physics=True)
        args = run.call_args.args[0]
        self.assertEqual([Path(args[i + 1]).parent.name for i, arg in enumerate(args) if arg == "-i"], expected)
        self.assertIn("concat=n=5", args[args.index("-filter_complex") + 1])
        (self.root / "probe-R" / "frame-0001.png").touch()
        with self.assertRaises(ValueError):
            compare_hair.edit(self.root, self.movie, physics=True)
        run.assert_called_once()
