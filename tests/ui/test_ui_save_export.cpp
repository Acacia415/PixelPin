#include <atomic>

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

#include "pixelpin/fakes/fake_image_codec.hpp"
#include "ui/overlay/overlay_save_dialog.hpp"

using namespace pixelpin::ui;

namespace {

class DelayedSaveCodec final : public pixelpin::contracts::IImageCodec {
public:
    std::vector<uint8_t> encode(const pixelpin::contracts::ImageBuffer& buffer,
                                pixelpin::contracts::EncodedImageFormat format, int quality) const override {
        encodedOnUiThread = QThread::currentThread() == qApp->thread();
        if (calls++ == 0) QThread::msleep(250);
        return fake_.encode(buffer, format, quality);
    }

    std::optional<pixelpin::contracts::ImageBuffer> decode(std::span<const uint8_t> bytes) const override {
        return fake_.decode(bytes);
    }

    mutable std::atomic<int> calls = 0;
    mutable std::atomic<bool> encodedOnUiThread = false;

private:
    pixelpin::fakes::FakeImageCodec fake_;
};

}  // namespace

class SaveExportTest final : public QObject {
    Q_OBJECT

private slots:
    void editedDimensionsReplaceInFlightEncodingAndDoNotRepeatWorkOnSave() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("save-worker-XXXXXX")));
        QVERIFY(dir.isValid());
        pixelpin::contracts::ImageBuffer image(80, 35);
        image.fillRgba(42, 51, 89, 155);
        const auto codec = std::make_shared<DelayedSaveCodec>();
        OverlaySaveDialog dialog(image, {}, dir.path(), nullptr, codec);
        dialog.openForSettings();
        dialog.filenameEdit()->setText(QStringLiteral("latest"));
        QTRY_COMPARE(codec->calls.load(), 1);
        QVERIFY(!codec->encodedOnUiThread.load());
        QVERIFY(!dialog.saveButton()->isEnabled());
        auto* width = dialog.findChild<QSpinBox*>(QStringLiteral("saveWidth"));
        QVERIFY(width);
        width->setValue(63);
        QTRY_VERIFY(dialog.saveButton()->isEnabled());
        QCOMPARE(codec->calls.load(), 2);
        QVERIFY(dialog.saveToTargetPath());
        QTRY_VERIFY(!dialog.savedFilePath().isEmpty());
        QCOMPARE(codec->calls.load(), 2);
        QFile file(dialog.savedFilePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes = file.readAll();
        const auto output = codec->decode({reinterpret_cast<const uint8_t*>(bytes.constData()), static_cast<size_t>(bytes.size())});
        QVERIFY(output);
        QCOMPARE(output->width(), 63);
        QCOMPARE(output->height(), 35);
    }

    void unexpectedOutputFileSurvivesAWriteWithoutOverwriteConsent() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("save-conflict-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(QStringLiteral("expected.png"));
        QVERIFY(writePreparedSaveExport(path, QByteArrayLiteral("first file"), false).isEmpty());
        QVERIFY(!writePreparedSaveExport(path, QByteArrayLiteral("unexpected overwrite"), false).isEmpty());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArrayLiteral("first file"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList{QStringLiteral("expected.png")});
    }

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
        QTRY_VERIFY(pages->isVisible());
        pages->setCurrentIndex(1);
        QTRY_VERIFY(pagePreview->isVisible());
        QCOMPARE(pagePreview->maximum(), plan->pageCount);
        pagePreview->setValue(plan->pageCount);
        QTRY_VERIFY(dialog.saveButton()->isEnabled());
        QVERIFY(dialog.saveToTargetPath());
        QTRY_VERIFY(!dialog.savedFilePath().isEmpty());
        QFile pdf(dir.filePath(QStringLiteral("pages.pdf")));
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        const auto bytes = pdf.readAll();
        QVERIFY(bytes.startsWith("%PDF-"));
        QVERIFY(bytes.contains("/Count " + QByteArray::number(plan->pageCount)));
    }
};

QTEST_MAIN(SaveExportTest)
#include "test_ui_save_export.moc"
