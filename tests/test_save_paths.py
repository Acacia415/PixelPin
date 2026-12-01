import os
from pathlib import Path
import unittest

from PySide6.QtCore import QDateTime,Qt,QUuid

from core.save_paths import expand_save_template,formatted_output_path,validate_filename


class SavePathTests(unittest.TestCase):
    def setUp(self):
        self.now=QDateTime.fromString('2026-11-21T08:09:10.123+08:00',Qt.DateFormat.ISODateWithMs)

    def expand(self,text,**kw):
        return expand_save_template(text,now=self.now,environment={},**kw)

    def test_dates_escapes_and_default_extension(self):
        self.assertEqual(self.expand('shot_$yyyy-MM-dd_HH-mm-ss$_$$%%'),
                         'shot_2026-11-21_08-09-10_$%.png')
        self.assertTrue(self.expand('D:/shots/').endswith('/PixelPin_2026-11-21_08-09-10.png'))
        self.assertEqual(self.expand('image.'),'image.png')

    def test_metadata_fallback_modifiers_and_sanitization(self):
        meta={'title':'a:b?c/file.png','process':'app.exe','width':'640','height':'480'}
        self.assertEqual(self.expand('%title!#5%_%width%x%height%.jpg',variables=meta),'a-b-c_640x480.jpg')
        self.assertEqual(self.expand('%title%.png',variables={'title':'','process':'app.exe'}),'app.exe.png')
        self.assertEqual(self.expand('%process%.png',variables={}),'unknown.png')
        self.assertEqual(self.expand('%folder&%.png',variables={'folder':'D:/foo/bar'}),'D:/foo/bar.png')

    def test_environment_case_and_timestamps(self):
        text=expand_save_template('%my_var%_%USERNAME%_%timestampMS%.png',now=self.now,
                                 environment={'My_Var':'demo','User':'iris'})
        self.assertEqual(text,f'demo_iris_{self.now.toMSecsSinceEpoch()}.png')
        self.assertEqual(self.expand('%timestampS%.png'),f'{self.now.toSecsSinceEpoch()}.png')

    def test_uuid_variants_are_braceless_valid_and_distinct(self):
        a=self.expand('%uuid%.png')[:-4]
        b=self.expand('%uuid%.png')[:-4]
        v7=self.expand('%uuidv7%.png')[:-4]
        self.assertFalse(QUuid(a).isNull())
        self.assertNotEqual(a,b)
        self.assertNotIn('{',a)
        self.assertEqual(v7[14],'7')

    def test_invalid_templates_fail_without_fallback_names(self):
        for value in ('$yyyy','%title','%missing%.png','%title#x%.png','bad\0.png'):
            with self.subTest(value=value),self.assertRaises(ValueError):
                self.expand(value)

    def test_windows_names_rejected(self):
        for value in ('CON.png','com1.jpg','bad:foo.png','..','x.','x ','a/b.png'):
            with self.subTest(value=value),self.assertRaises(ValueError):
                validate_filename(value)
        self.assertEqual(validate_filename('CON-tent.png'),'CON-tent.png')

    @unittest.skipUnless(os.name=='nt','Windows D drive path contract')
    def test_d_drive_checked_after_template_expansion(self):
        root=Path(__file__).resolve().parents[1]/'work'/'save-path-tests'
        target=formatted_output_path('sub/%width%.png',root,variables={'width':'640'})
        self.assertEqual(target,root/'sub'/'640.png')
        self.assertFalse(target.exists())
        for text in ('C:/temp/x.png','%folder&%.png'):
            with self.subTest(text=text),self.assertRaises(ValueError):
                formatted_output_path(text,root,variables={'folder':'C:/temp/x'})
        with self.assertRaises(ValueError):
            formatted_output_path('../outside.png',root,manual=True)


if __name__=='__main__':
    unittest.main()
