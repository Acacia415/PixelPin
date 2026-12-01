"""Check user-visible pixel boundaries and hotkey configuration invariants."""
import unittest

from PySide6.QtGui import QColor, QImage

from core.capture import ScreenFrame, compose_selection
from core.geometry import PixelRect, ScreenMapping
from core.hotkeys import Hotkey


def frame(name, rect, logical, color, dpr):
    image = QImage(rect.width, rect.height, QImage.Format.Format_RGB32)
    image.fill(QColor(color))
    return ScreenFrame(ScreenMapping(name, rect, logical, dpr), image, "synthetic")


class PixelGeometryTests(unittest.TestCase):
    def test_rectangles_touch_without_sharing_a_pixel(self):
        left, right = PixelRect(-200, 0, 200, 100), PixelRect(0, 0, 150, 100)
        self.assertIsNone(left.intersection(right))
        self.assertTrue(left.contains((-1, 0)))
        self.assertFalse(left.contains((0, 0)))
        self.assertTrue(right.contains((0, 0)))

    def test_reverse_drag_and_single_pixel_click(self):
        self.assertEqual(PixelRect.from_drag((70, 90), (-30, 10)), PixelRect(-30, 10, 101, 81))
        self.assertEqual(PixelRect.from_drag((-1, 5), (-1, 5)), PixelRect(-1, 5, 1, 1))

    def test_full_screen_drag_includes_last_row_and_column(self):
        self.assertEqual(PixelRect.from_drag((0, 0), (1919, 1079)), PixelRect(0, 0, 1920, 1080))

    def test_negative_monitor_origin_is_not_scaled(self):
        mapping = ScreenMapping("left", PixelRect(-1920, -300, 1920, 1080),
                                PixelRect(-1920, -300, 1280, 720), 1.5)
        self.assertEqual(mapping.local_to_physical(64, 40), (-1824, -240))
        self.assertEqual(mapping.physical_to_local(-1824, -240), (64, 40))
        self.assertEqual(mapping.local_rect(PixelRect(-1920, -300, 1920, 1080)), (0, 0, 1280, 720))

    def test_cross_screen_crop_keeps_original_pixel_density(self):
        frames = [frame("left", PixelRect(-200, 0, 200, 100), PixelRect(-200, 0, 100, 50), "red", 2),
                  frame("right", PixelRect(0, 0, 150, 100), PixelRect(0, 0, 100, 67), "blue", 1.5)]
        image = compose_selection(frames, PixelRect(-30, 20, 60, 40))
        self.assertEqual((image.width(), image.height()), (60, 40))
        self.assertEqual(image.pixelColor(29, 10), QColor("red"))
        self.assertEqual(image.pixelColor(30, 10), QColor("blue"))

    def test_desktop_gap_stays_transparent(self):
        frames = [frame("left", PixelRect(-30, 0, 30, 20), PixelRect(-30, 0, 30, 20), "red", 1),
                  frame("right", PixelRect(20, 0, 30, 20), PixelRect(20, 0, 30, 20), "blue", 1)]
        image = compose_selection(frames, PixelRect(-10, 0, 40, 10))
        self.assertEqual(image.pixelColor(9, 5).alpha(), 255)
        self.assertEqual(image.pixelColor(10, 5).alpha(), 0)
        self.assertEqual(image.pixelColor(29, 5).alpha(), 0)
        self.assertEqual(image.pixelColor(30, 5), QColor("blue"))

    def test_pixel_budget_is_checked_before_allocation(self):
        with self.assertRaisesRegex(ValueError, "像素上限"):
            compose_selection([], PixelRect(0, 0, 10000, 10000), maximum_pixels=1000)


class HotkeyTests(unittest.TestCase):
    def test_function_and_modified_keys(self):
        self.assertEqual(Hotkey.parse("F1"), Hotkey(0, 0x70))
        self.assertEqual(Hotkey.parse("Ctrl+Shift+A"), Hotkey(6, ord("A")))
        self.assertEqual(Hotkey.parse("control+shift+a"), Hotkey.parse("Ctrl+Shift+A"))

    def test_reserved_and_unmodified_typing_keys_are_rejected(self):
        for value in ["F12", "F25", "A", "Ctrl+", "Win+F1", ""]:
            with self.subTest(value=value), self.assertRaises(ValueError):
                Hotkey.parse(value)


if __name__ == "__main__":
    unittest.main()
