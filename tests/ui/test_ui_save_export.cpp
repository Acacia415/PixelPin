#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtTest>

#include "ui/overlay/overlay_save_dialog.hpp"

using namespace pixelpin::ui;

class SaveExportTest final : public QObject {
    Q_OBJECT

private slots:
    void pdfPaginationUsesMatchingPreviewAndPageContent() {
        pixelpin::contracts::ImageBuffer image(96, 430);
        image.fillRgba(20, 126, 211, 255);
        const QImage view(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
        SavePdfOptions options;
        options.paginated = true;
        const auto plan = planSavePdf(view, options);
        QVERIFY(plan);
        QVERIFY(plan->canPaginate);
        QVERIFY(plan->pageCount > 1);
        QCOMPARE(plan->slice(plan->pageCount - 1).bottom(), image.height() - 1);
        QCOMPARE(plan->target(0, true).top(), plan->content.top());
        const auto preview = renderSavePdfPreview(view, *plan);
        QVERIFY(!preview.isNull());
        QCOMPARE(preview.pixelColor(preview.width() / 2, preview.height() / 2), QColor(20, 126, 211));

        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("save-pdf-XXXXXX")));
        QVERIFY(dir.isValid());
        OverlaySaveDialog dialog(image, {}, dir.path());
        dialog.openForSettings();
        dialog.filenameEdit()->setText(QStringLiteral("pages"));
        dialog.formatCombo()->setCurrentIndex(dialog.formatCombo()->findData(QStringLiteral("pdf")));
        auto* pages = dialog.findChild<QComboBox*>(QStringLiteral("savePdfPagination"));
        auto* pagePreview = dialog.findChild<QSpinBox*>(QStringLiteral("savePdfPreviewPage"));
        QVERIFY(pages && pagePreview);
        QVERIFY(pages->isVisible());
        pages->setCurrentIndex(1);
        QVERIFY(pagePreview->isVisible());
        QCOMPARE(pagePreview->maximum(), plan->pageCount);
        pagePreview->setValue(plan->pageCount);
        QVERIFY(dialog.saveToTargetPath());
        QFile pdf(dir.filePath(QStringLiteral("pages.pdf")));
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        const auto bytes = pdf.readAll();
        QVERIFY(bytes.startsWith("%PDF-"));
        QVERIFY(bytes.contains("/Count " + QByteArray::number(plan->pageCount)));
    }
};

QTEST_MAIN(SaveExportTest)
#include "test_ui_save_export.moc"
