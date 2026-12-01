"""Unit tests for Windows HDR scRGB float16 tone-mapping, white-level restoration, and RGBA16->RGB32 channel order."""
import unittest

import numpy as np
from PySide6.QtGui import QColor, QImage

from core.hdr_capture import (
    CONVERT_LINEAR_TO_SRGB,
    CONVERT_NONE,
    CONVERT_TONEMAP_SIMPLE,
    DisplayHdrInfo,
    tone_map_float16_rgba_to_bgra8,
    tone_map_float16_rgba_to_qimage,
)


class HdrCaptureToneMapTests(unittest.TestCase):
    def test_hdr_240nit_sdr_white_restores_mid_gray_and_pure_white_without_blowout(self):
        info = DisplayHdrInfo(
            device_name=r"\\.\DISPLAY1",
            advanced_color=True,
            hdr_enabled=True,
            sdr_white_nits=240.0,
            paper_white_nits=80.0,
            max_luminance_nits=1000.0,
        )
        self.assertEqual(info.convert_type, CONVERT_TONEMAP_SIMPLE)
        self.assertAlmostEqual(info.white_adjust, 3.0)

        # Mid-gray sRGB 128 (~0.21586 linear) boosted 3.0x by DWM to 0.64758 in scRGB,
        # and SDR pure white (1.0 linear) boosted 3.0x by DWM to 3.0 in scRGB:
        rgba16 = np.array(
            [
                [[0.64758, 0.64758, 0.64758, 1.0], [3.0, 3.0, 3.0, 1.0]],
                [[3.0, 0.0, 0.0, 1.0], [0.0, 0.0, 3.0, 1.0]],
            ],
            dtype=np.float16,
        )
        bgra = tone_map_float16_rgba_to_bgra8(rgba16, info)
        img = QImage(bgra.data, 2, 2, bgra.strides[0], QImage.Format.Format_RGB32).copy()

        mid = img.pixelColor(0, 0)
        self.assertAlmostEqual(mid.red(), 128, delta=1)
        self.assertAlmostEqual(mid.green(), 128, delta=1)
        self.assertAlmostEqual(mid.blue(), 128, delta=1)

        white = img.pixelColor(1, 0)
        self.assertEqual((white.red(), white.green(), white.blue()), (255, 255, 255))

        # Verify R16G16B16A16_FLOAT -> Format_RGB32 channel order (Red vs Blue not swapped!).
        red = img.pixelColor(0, 1)
        blue = img.pixelColor(1, 1)
        self.assertEqual(red, QColor(255, 0, 0))
        self.assertEqual(blue, QColor(0, 0, 255))

        fast_img = tone_map_float16_rgba_to_qimage(rgba16, info)
        self.assertEqual(fast_img.pixelColor(0, 0), mid)
        self.assertEqual(fast_img.pixelColor(1, 0), QColor(255, 255, 255))
        self.assertEqual(fast_img.pixelColor(0, 1), QColor(255, 0, 0))
        self.assertEqual(fast_img.pixelColor(1, 1), QColor(0, 0, 255))

    def test_acm_wcg_without_hdr_uses_linear_to_srgb_without_white_division(self):
        acm_info = DisplayHdrInfo(
            device_name=r"\\.\DISPLAY1",
            advanced_color=True,
            hdr_enabled=False,
            sdr_white_nits=240.0,
            paper_white_nits=80.0,
        )
        self.assertEqual(acm_info.convert_type, CONVERT_LINEAR_TO_SRGB)
        self.assertEqual(acm_info.white_adjust, 1.0)

        sdr_info = DisplayHdrInfo(device_name=r"\\.\DISPLAY2", advanced_color=False, hdr_enabled=False)
        self.assertEqual(sdr_info.convert_type, CONVERT_NONE)

        rgba16 = np.array([[[0.21586, 0.21586, 0.21586, 1.0], [1.0, 1.0, 1.0, 1.0]]], dtype=np.float16)
        bgra = tone_map_float16_rgba_to_bgra8(rgba16, acm_info)
        self.assertAlmostEqual(int(bgra[0, 0, 0]), 128, delta=1)
        self.assertEqual(int(bgra[0, 1, 0]), 255)

    def test_super_white_hdr_highlights_preserve_hue_and_special_floats_are_safe(self):
        info = DisplayHdrInfo(
            device_name=r"\\.\DISPLAY1",
            advanced_color=True,
            hdr_enabled=True,
            sdr_white_nits=240.0,
            paper_white_nits=80.0,
            max_luminance_nits=1000.0,
        )
        # (6.0, 2.1, 0.3) / 3.0 = (2.0, 0.7, 0.1) -> scaled by 0.5 to (1.0, 0.35, 0.05) preserving orange hue!
        rgba16 = np.array(
            [[[6.0, 2.1, 0.3, 1.0], [-1.5, float("nan"), float("inf"), 1.0]]],
            dtype=np.float16,
        )
        bgra = tone_map_float16_rgba_to_bgra8(rgba16, info)
        img = QImage(bgra.data, 2, 1, bgra.strides[0], QImage.Format.Format_RGB32).copy()
        orange = img.pixelColor(0, 0)
        self.assertEqual(orange.red(), 255)
        # Without hue-preserving roll-off, 0.7 linear would have mapped to sRGB 218; with roll-off (0.35) it's ~159!
        self.assertGreater(orange.green(), 145)
        self.assertLess(orange.green(), 175)
        self.assertGreater(orange.blue(), 50)
        self.assertLess(orange.blue(), 75)

        special = img.pixelColor(1, 0)
        self.assertEqual((special.red(), special.green(), special.blue()), (0, 0, 255))


if __name__ == "__main__":
    unittest.main()
