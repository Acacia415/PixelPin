#include <QComboBox>
#include <QFile>
#include <QJsonDocument>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#include "common/ocr_text_format.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/workflows/ocr_split_window.hpp"

using swooframe::ocr_text::formatOcrClipboardText;
using swooframe::ocr_text::formatOcrText;

class OcrTextCompatibilityTest final : public QObject {
    Q_OBJECT

private slots:
    void contextualPunctuationAndProtectedTokensMatchTheLegacyFormatter() {
        QCOMPARE(formatOcrText(QStringLiteral("中文(English) Test（ABC）"), 0, false),
                 QStringLiteral("中文（English） Test(ABC)"));
        QCOMPARE(formatOcrText(QStringLiteral("3．14，版本 v1。2。3，访问 https：//foo。com/a。b?x=3．4 “OK”…"), 1, false),
                 QStringLiteral("3.14, 版本 v1.2.3,访问 https://foo.com/a.b?x=3.4 \"OK\"..."));
        QCOMPARE(formatOcrText(QStringLiteral("中文, test! 3.14 www.foo.com don't said \"OK\"..."), 2, false),
                 QStringLiteral("中文，test！3.14 www.foo.com don't said “OK”……"));
        QCOMPARE(formatOcrClipboardText(QStringLiteral("A, B\n3.14"), 1, 2, true), QStringLiteral("A，B3.14"));
        QCOMPARE(formatOcrClipboardText(QStringLiteral("A, B\n3.14"), 2, 2, true), QStringLiteral("A，B\n3.14"));
        std::vector<int> origins{0, 1, 2, 3, 4};
        QCOMPARE(formatOcrText(QStringLiteral("文…本，甲"), 1, false, &origins), QStringLiteral("文...本, 甲"));
        QCOMPARE(origins, std::vector<int>({0, 1, 1, 1, 2, 3, -1, 4}));
    }

    void verticalOcrColumnsKeepSourceCoordinatesInEitherReadingOrder() {
        using namespace swooframe::contracts;
        OcrResult result;
        OcrLine left;
        left.text = "左列";
        left.bounds = {38, 24, 18, 70};
        OcrLine right;
        right.text = "右列";
        right.bounds = {133, 20, 18, 70};
        result.lines = {left, right};
        swooframe::ui::PinOcrTextLayer layer;
        layer.setOcrResult(result);
        QCOMPARE(layer.fullText(), QStringLiteral("右列\n左列"));
        QCOMPARE(layer.cells()[0].sourceBounds.x(), 133.0);
        QCOMPARE(layer.cells()[1].sourceBounds.x(), 133.0);
        QVERIFY(layer.cells()[0].sourceBounds.y() < layer.cells()[1].sourceBounds.y());
        QVERIFY(layer.beginSelection(layer.cells()[1].sourceBounds.center()));
        QCOMPARE(layer.selectedText(), QStringLiteral("列"));

        layer.setVerticalOrder(1);
        QCOMPARE(layer.fullText(), QStringLiteral("左列\n右列"));
        QCOMPARE(layer.cells()[0].sourceBounds.x(), 38.0);
        QVERIFY(!layer.hasSelection());
    }

    void sourceSelectionUsesMeasuredCharacterPolygonsAndWholeFallbackWords() {
        using namespace swooframe::contracts;
        OcrResult result;
        OcrLine line;
        line.text = "ab word";
        line.bounds = {95, 8, 152, 22};
        line.words = {
            {"a", {96, 10, 14, 14}, {{{100, 10}, {110, 12}, {106, 24}, {96, 22}}}},
            {"b", {128, 10, 12, 14}},
            {"word", {201, 10, 43, 14}},
        };
        result.lines.push_back(line);
        swooframe::ui::PinOcrTextLayer layer;
        layer.setOcrResult(result);
        QCOMPARE(layer.characterAt(QPointF(97, 11)), -1);
        QCOMPARE(layer.characterAt(QPointF(118, 16)), -1);
        QVERIFY(layer.beginSelection(QPointF(103, 16)));
        QCOMPARE(layer.selectedText(), QStringLiteral("a"));
        QVERIFY(layer.updateSelection(QPointF(134, 16)));
        QCOMPARE(layer.selectedText(), QStringLiteral("ab"));
        QVERIFY(layer.updateSelection(QPointF(220, 16)));
        QCOMPARE(layer.selectedText(), QStringLiteral("ab word"));
        QVERIFY(layer.beginSelection(QPointF(220, 16)));
        QCOMPARE(layer.selectedText(), QStringLiteral("word"));
    }

    void legacyWindowOptionsKeepImageSelectionLinkedToExpandedPunctuation() {
        using namespace swooframe::contracts;
        const QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto original = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([original] {
            if (original.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", original);
        });
        qputenv("SWOOFRAME_DATA_DIR", directory.path().toUtf8());
        QFile file(directory.filePath(QStringLiteral("ocr_window.json")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write(R"({"layout":2,"punctuation":1,"show_original":true,"topmost":false,"font_size":1,"legacy_extra":7})") > 0);
        file.close();
        swooframe::fakes::FakeSettingsStore store;
        SettingsData settings;
        settings.ocr_punctuation = 2;
        OcrResult result;
        result.fullText = "A…B";
        OcrLine line;
        line.bounds = {20, 25, 120, 24};
        line.text = result.fullText;
        result.lines = {line};
        swooframe::ui::OcrSplitWindow dialog(ImageBuffer(180, 100), settings, nullptr, result);
        dialog.loadWindowPreferences(&store);
        QCOMPARE(dialog.paragraphLayoutMode(), 2);
        QVERIFY(!dialog.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        QCOMPARE(dialog.editor()->toPlainText(), QStringLiteral("A...B"));
        QCOMPARE(dialog.editor()->font().pixelSize(), 20);
        auto* pane = dialog.imagePane();
        QCOMPARE(pane->textLayer().cells().size(), std::size_t(3));
        QVERIFY(pane->textLayer().beginSelection(pane->textLayer().cells()[1].sourceBounds.center()));
        emit pane->selectionChanged();
        QCOMPARE(dialog.linkedEditorHighlightSpan(), std::make_pair(1, 4));

        dialog.show();
        auto* button = dialog.findChild<QPushButton*>(QStringLiteral("ocrLayoutOptionsButton"));
        auto* punctuation = dialog.findChild<QComboBox*>(QStringLiteral("ocrPunctuationCombo"));
        QVERIFY(button && punctuation && !punctuation->isVisible());
        button->click();
        QVERIFY(punctuation->isVisible());
        punctuation->setCurrentIndex(punctuation->findData(2));
        QCOMPARE(dialog.editor()->toPlainText(), QStringLiteral("A……B"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto profile = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(profile.value("punctuation").toInt(), 2);
        QCOMPARE(profile.value("legacy_extra").toInt(), 7);
    }
};

QTEST_MAIN(OcrTextCompatibilityTest)
#include "test_ui_ocr_text_compatibility.moc"
