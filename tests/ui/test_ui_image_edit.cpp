#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtTest>

#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/foundation/modern_color_picker.hpp"
#include "ui/workflows/image_edit_window.hpp"

using swooframe::ui::ImageEditWindow;
using swooframe::contracts::ImageBuffer;

class ImageEditUiTest final : public QObject {
    Q_OBJECT

private slots:
    void pickerInheritsAndPersistsTheOriginalColorFormat() {
        using swooframe::ui::ColorFormatMode;
        using swooframe::ui::ModernColorPickerDialog;
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QByteArray previousDataDir = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restoreDataDir = qScopeGuard([previousDataDir] {
            if (previousDataDir.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previousDataDir);
        });
        QVERIFY(qputenv("SWOOFRAME_DATA_DIR", data.path().toUtf8()));
        swooframe::fakes::FakeSettingsStore store;
        QFile stateFile(data.filePath(QStringLiteral("color_picker.json")));
        QVERIFY(stateFile.open(QIODevice::WriteOnly));
        QCOMPARE(stateFile.write("{\"format\":2}"), 12);
        stateFile.close();

        const QColor initial(QStringLiteral("#804785c3"));
        ModernColorPickerDialog first(initial, nullptr, QStringLiteral("liquid"), {}, &store);
        QCOMPARE(first.colorFormatMode(), ColorFormatMode::Hsv);
        const auto before = first.currentColor();
        auto* formats = first.findChild<QComboBox*>();
        QVERIFY(formats);
        QCOMPARE(formats->currentIndex(), 2);
        formats->setCurrentIndex(1);
        QCOMPARE(first.currentColor(), before);
        QVERIFY(stateFile.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(stateFile.readAll()).object().value(QStringLiteral("format")).toInt(), 1);
        stateFile.close();
        ModernColorPickerDialog reopened(initial, nullptr, QStringLiteral("liquid"), {}, &store);
        QCOMPARE(reopened.colorFormatMode(), ColorFormatMode::Rgb);

        QVERIFY(stateFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(stateFile.write("{\"format\":true}"), 15);
        stateFile.close();
        ModernColorPickerDialog invalid(initial, nullptr, QStringLiteral("liquid"), {}, &store);
        QCOMPARE(invalid.colorFormatMode(), ColorFormatMode::Hex);

        const auto originalFormat = QSettings::defaultFormat();
        const auto restoreFormat = qScopeGuard([originalFormat] { QSettings::setDefaultFormat(originalFormat); });
        swooframe::ui::configureClassicColorPickerStorage(&store);
        QSettings palette(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SwooframeColorTest"));
        QCOMPARE(QSettings::defaultFormat(), QSettings::IniFormat);
        QVERIFY(palette.fileName().startsWith(data.filePath(QStringLiteral("qt-settings/user/"))));
    }

    void modalResizeAndFourIndependentPaddingEdges() {
        ImageBuffer source(120, 60);
        source.fillRgba(11, 77, 163, 255);
        ImageEditWindow editor(source);
        editor.show();
        QVERIFY(editor.windowFlags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(editor.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        auto* top = editor.findChild<QPushButton*>(QStringLiteral("editorTopmost"));
        QVERIFY(top);
        top->click();
        QVERIFY(!editor.windowFlags().testFlag(Qt::WindowStaysOnTopHint));

        editor.findChild<QPushButton*>(QStringLiteral("editor_resize"))->click();
        auto* resize = editor.findChild<QDialog*>(QStringLiteral("imageEditResizeDialog"));
        QVERIFY(resize && resize->isVisible());
        resize->findChild<QComboBox*>(QStringLiteral("editorResizeUnits"))->setCurrentIndex(1);
        resize->findChild<QSpinBox*>(QStringLiteral("editorResizeWidth"))->setValue(50);
        QCOMPARE(resize->findChild<QSpinBox*>(QStringLiteral("editorResizeHeight"))->value(), 50);
        resize->accept();
        QCOMPARE(editor.currentImage().size(), QSize(60, 30));

        editor.findChild<QPushButton*>(QStringLiteral("editor_padding"))->click();
        auto* pad = editor.findChild<QDialog*>(QStringLiteral("imageEditPaddingDialog"));
        QVERIFY(pad && pad->isVisible());
        pad->findChild<QSpinBox*>(QStringLiteral("editorPadLeft"))->setValue(4);
        pad->findChild<QSpinBox*>(QStringLiteral("editorPadTop"))->setValue(5);
        pad->findChild<QSpinBox*>(QStringLiteral("editorPadRight"))->setValue(6);
        pad->findChild<QSpinBox*>(QStringLiteral("editorPadBottom"))->setValue(7);
        pad->accept();
        QCOMPARE(editor.currentImage().size(), QSize(70, 42));
        QCOMPARE(editor.currentImage().pixelColor(0, 0), QColor(Qt::white));
        QCOMPARE(editor.currentImage().pixelColor(4, 5), QColor(11, 77, 163));

        editor.canvas()->setSelectionBand(2, 9);
        QTest::keyClick(&editor, Qt::Key_Escape);
        QVERIFY(!editor.canvas()->selectionImageRect());
        QVERIFY(editor.isVisible());
        QTest::keyClick(&editor, Qt::Key_Escape);
        QVERIFY(!editor.isVisible());
    }

    void percentageResizeRoundsHalfPixelsUpLikeTheOriginal() {
        ImageBuffer source(15, 25);
        source.fillRgba(11, 77, 163, 255);
        ImageEditWindow editor(source);
        editor.show();
        editor.findChild<QPushButton*>(QStringLiteral("editor_resize"))->click();
        auto* resize = editor.findChild<QDialog*>(QStringLiteral("imageEditResizeDialog"));
        QVERIFY(resize);
        auto* units = resize->findChild<QComboBox*>(QStringLiteral("editorResizeUnits"));
        auto* width = resize->findChild<QSpinBox*>(QStringLiteral("editorResizeWidth"));
        auto* height = resize->findChild<QSpinBox*>(QStringLiteral("editorResizeHeight"));
        QVERIFY(units && width && height);
        units->setCurrentIndex(1);
        width->setValue(410);
        QCOMPARE(height->value(), 410);
        units->setCurrentIndex(0);
        QCOMPARE(width->value(), 62);
        QCOMPARE(height->value(), 103);
        resize->accept();
        QCOMPARE(editor.currentImage().size(), QSize(62, 103));
    }

    void alphaPaddingAndDpiAwareStripDeletionPreservePixels() {
        QImage source(32, 24, QImage::Format_RGBA8888);
        source.fill(QColor(95, 138, 181, 122));
        source.setDevicePixelRatio(2.0);
        source.setDotsPerMeterX(3600);
        source.setDotsPerMeterY(6800);
        const auto cut = swooframe::ui::applyImageStripDelete(source, QRectF(0, 2, 16, 3), swooframe::ui::StripDeleteMode::Horizontal);
        QCOMPARE(cut.size(), QSize(32, 18));
        QCOMPARE(cut.devicePixelRatio(), 2.0);
        QCOMPARE(cut.dotsPerMeterX(), 3600);
        QCOMPARE(cut.dotsPerMeterY(), 6800);
        const auto padded = swooframe::ui::applyImagePadding(source, QMargins(1, 2, 3, 4), QColor(213, 163, 11, 40));
        QCOMPARE(padded.size(), QSize(36, 30));
        QCOMPARE(padded.pixelColor(0, 0), QColor(213, 163, 11, 40));
        QCOMPARE(padded.pixelColor(1, 2), source.pixelColor(0, 0));
    }

    void historyBoundDoesNotDiscardTheOriginalResetTarget() {
        ImageBuffer source(34, 22);
        source.fillRgba(25, 50, 75, 255);
        ImageEditWindow editor(source);
        for (int index = 0; index < 29; ++index) QVERIFY(editor.rotate90(true));
        QCOMPARE(editor.historyDepth(), std::size_t(26));
        QCOMPARE(editor.currentImage().size(), QSize(22, 34));
        QVERIFY(editor.resetToOriginal());
        QCOMPARE(editor.currentImage().size(), QSize(34, 22));
        QVERIFY(editor.undo());
        QCOMPARE(editor.currentImage().size(), QSize(22, 34));
    }
};

QTEST_MAIN(ImageEditUiTest)
#include "test_ui_image_edit.moc"
