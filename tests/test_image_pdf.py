"""PDF geometry, real PDF decoding, page preview and cancellation in memory."""
import os,unittest
from dataclasses import replace
from unittest.mock import patch
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from PySide6.QtCore import QBuffer,QByteArray,QIODevice,QSize
from PySide6.QtGui import QColor,QImage,QPageLayout,QPainter
from PySide6.QtPdf import QPdfDocument
from PySide6.QtWidgets import QApplication
from core.image_pdf import (PDF_RESOLUTION,PdfCancelled,PdfOptions,encode_pdf_bytes,
                             make_pdf_plan,render_pdf_page)


class ImagePdfTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):cls.app=QApplication.instance() or QApplication([])

    def image(self,width=600,height=3500,color='#3388ff'):
        image=QImage(width,height,QImage.Format.Format_ARGB32);image.fill(QColor(color));return image

    def test_paper_dimensions_asymmetric_margin_presets_and_original_dpi_are_preserved(self):
        source=self.image()
        for name,expected in (('none',(0.,0.)),('normal',(31.8,25.4)),('narrow',(12.7,12.7)),
                              ('moderate',(19.1,25.4)),('wide',(50.8,25.4))):
            plan=make_pdf_plan(source,PdfOptions(margins=name))
            self.assertEqual(plan.layout.fullRect(QPageLayout.Unit.Millimeter).size().toTuple(),(210.,297.))
            margins=plan.layout.margins(QPageLayout.Unit.Millimeter)
            self.assertEqual((margins.left(),margins.top(),margins.right(),margins.bottom()),
                             (expected[0],expected[1],expected[0],expected[1]))
        plan=make_pdf_plan(source,PdfOptions(paper='a3',orientation='landscape'))
        self.assertEqual(plan.layout.fullRect(QPageLayout.Unit.Millimeter).size().toTuple(),(420.,297.))
        original=self.image(400,100);original.setDotsPerMeterX(7874);original.setDotsPerMeterY(3937)
        plan=make_pdf_plan(original,PdfOptions(paper='original',orientation='landscape',margins='wide',pagination='multiple'))
        paper=plan.layout.fullRect(QPageLayout.Unit.Millimeter)
        self.assertAlmostEqual(paper.width(),50.8,places=3);self.assertAlmostEqual(paper.height(),25.4,places=3)
        self.assertEqual(plan.layout.margins(QPageLayout.Unit.Millimeter).left(),0)
        self.assertFalse(plan.can_paginate);self.assertEqual(len(plan.slices),1)
        # Qt ignores setDotsPerMeter*(0); inject the missing-metadata reads
        # instead of assuming that setter can construct this boundary case.
        with patch.object(original,'dotsPerMeterX',return_value=0),patch.object(original,'dotsPerMeterY',return_value=-1):
            fallback=make_pdf_plan(original,PdfOptions(paper='original')).layout.fullRect(QPageLayout.Unit.Millimeter)
        self.assertAlmostEqual(fallback.width(),400/96*25.4,places=5)
        self.assertAlmostEqual(fallback.height(),100/96*25.4,places=5)

    def test_long_image_slices_cover_every_row_once_and_last_page_keeps_common_scale(self):
        source=self.image();plan=make_pdf_plan(source,PdfOptions(pagination='multiple'))
        self.assertEqual(len(plan.slices),4)
        self.assertEqual(sum(part.height() for part in plan.slices),3500)
        for previous,current in zip(plan.slices,plan.slices[1:]):
            self.assertEqual(previous.y()+previous.height(),current.y())
        first,last=plan.image_rect(0),plan.image_rect(3)
        self.assertEqual(first.width(),last.width());self.assertLess(last.height(),first.height())
        self.assertEqual(first.top(),last.top());self.assertEqual(last.top(),plan.paint_rect.top())
        self.assertLessEqual(first.height(),plan.paint_rect.height())
        single=make_pdf_plan(source)
        self.assertEqual(len(single.slices),1)
        self.assertAlmostEqual(single.image_rect(0).center().x(),single.paint_rect.x()+single.paint_rect.width()/2)
        self.assertAlmostEqual(single.image_rect(0).center().y(),single.paint_rect.y()+single.paint_rect.height()/2)

    def test_real_encoded_pdf_pages_match_preview_position_color_and_size(self):
        source=self.image();plan=make_pdf_plan(source,PdfOptions(pagination='multiple'))
        painter=QPainter(source)
        colors=('#ee3344','#33bb77','#3366dd','#aa44cc')
        for index,part in enumerate(plan.slices):painter.fillRect(part,QColor(colors[index]))
        painter.end()
        payload=encode_pdf_bytes(source,plan)
        self.assertTrue(payload.startswith(b'%PDF-'))
        buffer=QBuffer();buffer.setData(QByteArray(payload));buffer.open(QIODevice.OpenModeFlag.ReadOnly)
        document=QPdfDocument(None)
        try:
            document.load(buffer);self.app.processEvents()
            self.assertEqual(document.status(),QPdfDocument.Status.Ready)
            self.assertEqual(document.pageCount(),4)
            for index,color in enumerate(colors):
                preview=render_pdf_page(source,plan,index)
                decoded=document.render(index,preview.size())
                self.assertFalse(decoded.isNull())
                paper=QImage(decoded.size(),QImage.Format.Format_RGB32);paper.fill(QColor('white'))
                painter=QPainter(paper);painter.drawImage(0,0,decoded);painter.end()
                point=plan.image_rect(index).center()*plan.preview_scale()
                x,y=round(point.x()),round(point.y())
                self.assertEqual(preview.pixelColor(x,y),QColor(color))
                actual=paper.pixelColor(x,y)
                self.assertLessEqual(max(abs(a-b) for a,b in zip(actual.getRgb()[:3],QColor(color).getRgb()[:3])),3)
                self.assertEqual(preview.pixelColor(5,5),QColor('white'))
                self.assertEqual(paper.pixelColor(5,5),QColor('white'))
                size=document.pagePointSize(index)
                self.assertAlmostEqual(size.width(),210/25.4*72,delta=1)
                self.assertAlmostEqual(size.height(),297/25.4*72,delta=1)
        finally:document.close();buffer.close()

    def test_preview_stays_bounded_and_transparency_is_composited_onto_white_paper(self):
        source=self.image(80,120,'#00000000');plan=make_pdf_plan(source)
        preview=render_pdf_page(source,plan)
        self.assertLessEqual(preview.width()*preview.height(),8388608)
        point=plan.image_rect(0).center()*plan.preview_scale()
        self.assertEqual(preview.pixelColor(round(point.x()),round(point.y())),QColor('white'))
        self.assertEqual(source.pixelColor(5,5).alpha(),0)
        for size in ((1,1),(1,4000),(4000,1)):
            plan=make_pdf_plan(self.image(*size),PdfOptions(paper='original'))
            self.assertLessEqual(plan.preview_size().width()*plan.preview_size().height(),8388608)

    def test_invalid_options_and_cancelled_work_never_publish_a_partial_pdf(self):
        source=self.image();plan=make_pdf_plan(source,PdfOptions(pagination='multiple'))
        with self.assertRaises(ValueError):make_pdf_plan(QImage())
        for field in ('paper','orientation','margins','pagination'):
            with self.assertRaises(ValueError):make_pdf_plan(source,replace(PdfOptions(),**{field:'invalid'}))
        with self.assertRaises(PdfCancelled):render_pdf_page(source,plan,cancelled=lambda:True)
        calls=[]
        def cancel_after_first_page():calls.append(1);return len(calls)>=3
        with self.assertRaises(PdfCancelled):encode_pdf_bytes(source,plan,cancel_after_first_page)
        self.assertGreaterEqual(len(calls),3)
        self.assertTrue(encode_pdf_bytes(source,plan).startswith(b'%PDF-'))
        with self.assertRaises(ValueError):render_pdf_page(source,plan,99)
