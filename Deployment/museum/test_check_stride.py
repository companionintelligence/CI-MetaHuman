"""Synthetic game-log fixtures. The pass case moves across the actual aisle."""

from math import cos, radians, sin
import unittest

from check_stride import measure


def fixture(*, slide=False, detached=False, stalled=False):
    def xyz(x, y, z):
        return f"X={x:.3f} Y={y:.3f} Z={z:.3f}"

    yield "MUSEUM_STREAM start=3 size=1920x1080"
    for t in range(10):
        distance = max(0, min(324, (t - 1) * 50))
        x = 146 + distance * cos(radians(153))
        y = -79 + distance * sin(radians(153))
        head = xyz(x, y, 152)
        hair = xyz(0, 0, 0) if detached and t == 4 else head
        ankle = xyz(x + (0 if slide else (-1)**t * 16), y, 10)
        count = 10 if stalled else 10 + 60 * t
        yield (f"MUSEUM_STRIDE t={t} eval={count} tick=0 mesh={xyz(x, y, 0)} "
               f"head={head} foot={ankle} hair={hair}")
    yield "MUSEUM_STREAM end=3 time=999"


class StrideTests(unittest.TestCase):
    def test_measures_actual_trajectory(self):
        data = measure(fixture(), 3)
        self.assertAlmostEqual(data['travel_cm'], 324)
        self.assertGreater(data['ankle_forward_range_cm'], 20)
        self.assertEqual(data['max_hair_anchor_error_cm'], 0)

    def test_scopes_one_whole_window(self):
        with self.assertRaisesRegex(ValueError, 'marker'):
            measure(fixture(), 1)
        with self.assertRaisesRegex(ValueError, 'marker'):
            measure(list(fixture())[:-1], 3)
        with self.assertRaisesRegex(ValueError, 'Incomplete stride'):
            measure([s[:100] for s in fixture()], 3)

    def test_rejects_root_motion_without_steps(self):
        with self.assertRaisesRegex(ValueError, 'foot movement'):
            measure(fixture(slide=True), 3)

    def test_rejects_groom_detachment(self):
        with self.assertRaisesRegex(ValueError, 'Hair anchor'):
            measure(fixture(detached=True), 3)

    def test_rejects_stalled_bones(self):
        with self.assertRaisesRegex(ValueError, 'Stalled'):
            measure(fixture(stalled=True), 3)
