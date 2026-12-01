import os
from pathlib import Path
import tempfile
import unittest
from dataclasses import replace
from PySide6.QtGui import QImage,QColor
from core.clipboard_policy import clipboard_file_format,clipboard_output_path
from utils.settings import Settings


class ClipboardPolicyTests(unittest.TestCase):
    def image(self,format_name=QImage.Format.Format_ARGB32):
        image=QImage(7,5,format_name)
        image.fill(QColor(30,80,120,255))
        return image

    def test_auto_looks_at_actual_alpha_including_last_pixel(self):
        image=self.image()
        self.assertTrue(image.hasAlphaChannel())
        self.assertIsNone(clipboard_file_format(image,4))
        image.setPixelColor(6,4,QColor(30,80,120,254))
        self.assertEqual(clipboard_file_format(image,4),'png')
        self.assertIsNone(clipboard_file_format(self.image(QImage.Format.Format_RGB32),4))

    def test_auto_works_for_rgba_and_odd_stride_without_mutating_source(self):
        image=self.image(QImage.Format.Format_RGBA8888)
        image.setPixelColor(2,1,QColor(11,22,33,77))
        key=image.cacheKey()
        self.assertEqual(clipboard_file_format(image,4),'png')
        self.assertEqual(image.cacheKey(),key)
        self.assertEqual(image.pixelColor(2,1),QColor(11,22,33,77))

    def test_explicit_formats_and_disable_do_not_depend_on_transparency(self):
        image=self.image()
        self.assertIsNone(clipboard_file_format(image,-1))
        for policy,expected in ((0,'png'),(1,'jpg'),(2,'webp'),(3,'bmp'),(7,'avif')):
            self.assertEqual(clipboard_file_format(image,policy),expected)
        for policy in (True,5,6,8):
            with self.assertRaises(ValueError):
                clipboard_file_format(image,policy)
        with self.assertRaises(ValueError):
            clipboard_file_format(QImage(),4)

    @unittest.skipUnless(os.name=='nt','D-drive storage contract')
    def test_cache_path_uses_manual_name_and_dimensions_without_creating_files(self):
        root=Path(__file__).resolve().parents[1]/'work'
        with tempfile.TemporaryDirectory(dir=root,prefix='copy-plan-') as folder:
            assert Path(folder).resolve().is_relative_to(root.resolve())
            settings=Settings(clipboard_image_file_format=1,save_manual_template='Shot_%width%x%height%.png')
            output=clipboard_output_path(self.image(),settings,folder)
            self.assertEqual(output,Path(folder)/'clipboard'/'Shot_7x5.jpg')
            self.assertFalse(output.parent.exists())
            self.assertIsNone(clipboard_output_path(self.image(),replace(settings,clipboard_image_file_format=4),folder))
            with self.assertRaises(ValueError):
                clipboard_output_path(self.image(),settings,'C:/must-not-create')
