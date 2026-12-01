import unittest

from core.geometry import PixelRect
from core.toolbar_layout import toolbar_position


class ToolbarLayoutTests(unittest.TestCase):
    def test_below_and_above_selection(self):
        bounds = PixelRect(8, 8, 784, 784)
        self.assertEqual(toolbar_position(PixelRect(100, 100, 200, 100), (180, 40), bounds), (120, 212))
        self.assertEqual(toolbar_position(PixelRect(100, 700, 200, 80), (180, 40), bounds), (120, 648))

    def test_narrow_bottom_selection_avoids_information_panel(self):
        primary = PixelRect(300, 750, 2, 2)
        information = PixelRect(300, 708, 200, 32)
        position = toolbar_position(primary, (420, 48), PixelRect(8, 8, 784, 784), information)
        toolbar = PixelRect(*position, 420, 48)
        self.assertIsNone(toolbar.intersection(information))
        self.assertEqual(toolbar.intersection(PixelRect(8, 8, 784, 784)), toolbar)

    def test_fullscreen_and_negative_coordinates_remain_inside_limit(self):
        for primary, bounds, information in [
            (PixelRect(0, 0, 800, 800), PixelRect(8, 8, 784, 784), PixelRect(8, 8, 200, 32)),
            (PixelRect(-1900, -200, 200, 100), PixelRect(-1912, -292, 1904, 1064), None),
        ]:
            with self.subTest(primary=primary):
                position = toolbar_position(primary, (420, 48), bounds, information)
                toolbar = PixelRect(*position, 420, 48)
                self.assertEqual(toolbar.intersection(bounds), toolbar)
                if information:
                    self.assertIsNone(toolbar.intersection(information))

    def test_fully_obstructed_and_oversized_cases_are_bounded(self):
        bounds = PixelRect(0, 0, 100, 100)
        self.assertEqual(toolbar_position(PixelRect(90, 90, 1, 1), (420, 48), bounds), (0, 30))
        position = toolbar_position(PixelRect(0, 0, 10, 10), (50, 50), bounds, bounds)
        self.assertTrue(bounds.contains(position))
