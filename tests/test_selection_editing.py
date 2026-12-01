import unittest

from core.geometry import PixelRect
from core.selection import handle_at, move_rect, nudge_rect, resize_rect


class SelectionEditingTests(unittest.TestCase):
    def test_move_preserves_size_and_clamps_negative_desktop_edges(self):
        bounds = PixelRect(-1920, -400, 3840, 1480)
        rect = PixelRect(-500, -100, 400, 300)
        self.assertEqual(move_rect(rect, -5000, -5000, bounds), PixelRect(-1920, -400, 400, 300))
        self.assertEqual(move_rect(rect, 5000, 5000, bounds), PixelRect(1520, 780, 400, 300))

    def test_resize_crosses_opposite_corner_without_losing_endpoint_pixel(self):
        bounds = PixelRect(-100, -100, 600, 600)
        rect = PixelRect(50, 60, 101, 81)
        self.assertEqual(resize_rect(rect, "nw", 150, 120, bounds), PixelRect(150, 140, 51, 41))

    def test_corner_and_edge_hit_regions_are_not_the_interior(self):
        rect = PixelRect(-50, 30, 201, 101)
        self.assertEqual(handle_at(rect, (-52, 28), 5), "nw")
        self.assertEqual(handle_at(rect, (60, 132), 5), "s")
        self.assertIsNone(handle_at(rect, (60, 80), 5))

    def test_shrink_does_not_invert_a_single_pixel_selection(self):
        bounds = PixelRect(0, 0, 1920, 1080)
        rect = PixelRect(100, 100, 1, 1)
        self.assertEqual(nudge_rect(rect, -1, 0, "shrink", bounds), rect)
        self.assertEqual(nudge_rect(rect, 0, 1, "shrink", bounds), rect)
        self.assertEqual(nudge_rect(rect, -1, 0, "expand", bounds), PixelRect(99, 100, 2, 1))


if __name__ == "__main__":
    unittest.main()
