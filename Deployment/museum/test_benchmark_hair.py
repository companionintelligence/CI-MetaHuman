from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from benchmark_hair import distribution, read


class TimingTests(unittest.TestCase):
    def test_nearest_rank_and_missed_frames(self):
        data = distribution([34.0, 2.0, 12.0, 4.0])
        self.assertEqual(data["p50_ms"], 4.0)
        self.assertEqual(data["p95_ms"], 34.0)
        self.assertEqual(data["over_90hz"], 2)
        self.assertEqual(data["over_60hz"], 1)
        self.assertEqual(data["over_30hz"], 1)

    def test_invalid_samples(self):
        for data in ([], [0, 1], [1, float("nan")], [1, -1]):
            with self.assertRaises(ValueError):
                distribution(data)

    def test_missing_or_disjoint_history_fails(self):
        with TemporaryDirectory() as temp:
            log = Path(temp) / "run.log"
            log.write_text("MUSEUM_HAIR waves rods=1 simulation=1 spheres=7 bind_scale=100.000 spring=0\n"
                           "MUSEUM_BENCH start=1280x720 fixed=0 pictures=2 time=1234567890.000\n"
                           "MUSEUM_BENCH frames=100 seconds=2.000 gpu=99 disjoint=1 saved=1\n")
            with self.assertRaises(ValueError):
                read(Path(temp), "UTC")
