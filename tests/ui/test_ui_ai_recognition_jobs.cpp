#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>

#include <QCheckBox>
#include <QClipboard>
#include <QFile>
#include <QLabel>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

#include "swooframe/contracts/i_ai_toolbox_progress.hpp"
#include "swooframe/fakes/fake_ai_toolbox.hpp"
#include "ui/workflows/table_markdown_dialog.hpp"

namespace {

using namespace std::chrono_literals;
using namespace swooframe::contracts;
using namespace swooframe::ui;

class ScriptedRecognition final : public IAiToolboxService, public IAiToolboxProgress {
public:
    TableRecognitionResult recognizeTable(const ImageBuffer& image, std::stop_token stop) override {
        const int call = ++calls;
        if (call == 1) {
            std::mutex mutex;
            std::condition_variable_any changed;
            std::unique_lock lock(mutex);
            changed.wait_for(lock, stop, 5s, [] { return false; });
            cancelled = stop.stop_requested();
            return {true, {}, 1, 1, {{0, 0, 1, 1, "stale"}}, {}};
        }
        if (call == 2) return {false, "Controlled recognition failure", 0, 0, {}, {}};
        return fallback.recognizeTable(image, stop);
    }

    DocumentRecognitionResult recognizeDocument(const ImageBuffer& image, std::stop_token stop) override {
        return fallback.recognizeDocument(image, stop);
    }

    FormulaRecognitionResult recognizeFormula(const ImageBuffer& image, std::stop_token stop) override {
        return fallback.recognizeFormula(image, stop);
    }

    AiRecognitionOutcome recognizeWithProgress(AiRecognitionTask task, const ImageBuffer& image,
                                                 const PreviewCallback& onPreview, std::stop_token stop) override {
        switch (task) {
        case AiRecognitionTask::Table:
            onPreview({"incomplete preview", 18, 1});
            return {recognizeTable(image, stop), "Fixture OCR", 1};
        case AiRecognitionTask::Document:
            return {recognizeDocument(image, stop), "Fixture OCR", 1};
        case AiRecognitionTask::Formula:
            return {recognizeFormula(image, stop), "Fixture OCR", 1};
        }
        return {};
    }

    bool exportTableXlsx(const TableRecognitionResult& table, const std::filesystem::path& path) const override {
        return fallback.exportTableXlsx(table, path);
    }

    bool exportDocument(const DocumentRecognitionResult& document, DocumentExportFormat format,
                        const std::filesystem::path& path) const override {
        return fallback.exportDocument(document, format, path);
    }

    std::atomic<int> calls{0};
    std::atomic<bool> cancelled{false};

private:
    swooframe::fakes::FakeAiToolboxService fallback;
};

class AiRecognitionJobsTest final : public QObject {
    Q_OBJECT

private slots:
    void cancellationDiscardsStaleResultsAndAllowsRetry() {
        const auto service = std::make_shared<ScriptedRecognition>();
        TableMarkdownDialog dialog(ImageBuffer(32, 32), AiRecognitionMode::Table, {}, service);
        dialog.show();
        auto* cancel = dialog.findChild<QPushButton*>(QStringLiteral("cancelAiRecognition"));
        auto* retry = dialog.findChild<QPushButton*>(QStringLiteral("retryAiRecognition"));
        auto* preview = dialog.findChild<QPlainTextEdit*>(QStringLiteral("aiRecognitionStreamPreview"));
        QVERIFY(cancel && retry && preview);
        QVERIFY(cancel->isVisible());
        QVERIFY(!retry->isVisible());
        QTRY_COMPARE(service->calls.load(), 1);
        QTRY_VERIFY(preview->isVisible());
        QCOMPARE(preview->toPlainText(), QStringLiteral("incomplete preview"));
        QCOMPARE(dialog.tableWidget()->rowCount(), 0);

        cancel->click();
        QCOMPARE(dialog.statusLabel()->text(), QStringLiteral("已取消"));
        QVERIFY(retry->isVisible());
        QVERIFY(!preview->isVisible());
        QVERIFY(preview->toPlainText().isEmpty());
        QTRY_VERIFY(service->cancelled.load());
        QCOMPARE(dialog.tableWidget()->rowCount(), 0);

        retry->click();
        QTRY_COMPARE(dialog.statusLabel()->text(), QStringLiteral("识别失败"));
        QVERIFY(retry->isVisible());
        QCOMPARE(service->calls.load(), 2);

        retry->click();
        QTRY_COMPARE(dialog.tableWidget()->rowCount(), 2);
        QCOMPARE(dialog.tableWidget()->item(0, 0)->text(), QStringLiteral("Item"));
        QCOMPARE(service->calls.load(), 3);
    }

    void closingCancelsPendingRecognition() {
        const auto service = std::make_shared<ScriptedRecognition>();
        TableMarkdownDialog dialog(ImageBuffer(32, 32), AiRecognitionMode::Table, {}, service);
        dialog.show();
        QTRY_COMPARE(service->calls.load(), 1);
        QVERIFY(dialog.close());
        QTRY_VERIFY(service->cancelled.load());
        QCOMPARE(dialog.tableWidget()->rowCount(), 0);
    }

    void originalPaneAndFormulaPinFollowLegacyControls() {
        TableMarkdownDialog dialog(ImageBuffer(32, 32), AiRecognitionMode::Formula);
        dialog.show();
        QCOMPARE(dialog.windowTitle(), QStringLiteral("Swooframe 公式识别"));
        QVERIFY(dialog.windowFlags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(dialog.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        auto* original = dialog.findChild<QWidget*>(QStringLiteral("aiOriginalPane"));
        auto* toggle = dialog.findChild<QCheckBox*>();
        QVERIFY(original && toggle && original->isVisible());
        toggle->click();
        QVERIFY(!original->isVisible());
        toggle->click();
        QVERIFY(original->isVisible());

        QTRY_VERIFY(dialog.currentFormulaResult().ok);
        auto* pin = dialog.findChild<QPushButton*>(QStringLiteral("pinRecognizedFormula"));
        QVERIFY(pin && pin->isVisible() && pin->isEnabled());
        QSignalSpy pinned(&dialog, &TableMarkdownDialog::pinRequested);
        pin->click();
        QCOMPARE(pinned.size(), 1);
        QVERIFY(!qvariant_cast<QImage>(pinned.front().front()).isNull());
    }

    void editedTableCopiesTsvAndHtmlAndExportsLegacyCsv() {
        QTemporaryDir output;
        QVERIFY(output.isValid());
        TableMarkdownDialog dialog(ImageBuffer(32, 32));
        QTRY_COMPARE(dialog.tableWidget()->rowCount(), 2);
        dialog.tableWidget()->item(1, 1)->setText(QStringLiteral("中\t<text>|\nsecond"));
        QCOMPARE(dialog.copyTable(), QStringLiteral("Item\tValue\nSwooframe\t中 <text>| second"));
        const auto* mime = QApplication::clipboard()->mimeData();
        QVERIFY(mime && mime->html().contains(QStringLiteral("中\t&lt;text&gt;|<br>second")));
        QVERIFY(dialog.copyPrimaryContent().contains(QStringLiteral("中\t<text>\\|<br>second")));

        const auto path = output.filePath(QStringLiteral("table.csv"));
        QVERIFY(dialog.exportTableToCsv(path));
        QFile csv(path);
        QVERIFY(csv.open(QIODevice::ReadOnly));
        const auto expected = QByteArray("\xEF\xBB\xBF") +
            QStringLiteral("Item,Value\r\nSwooframe,\"中\t<text>|\nsecond\"\r\n").toUtf8();
        QCOMPARE(csv.readAll(), expected);
    }

    void editedFormulaReplacesMathMlAndSvg() {
        QTemporaryDir output;
        QVERIFY(output.isValid());
        TableMarkdownDialog dialog(ImageBuffer(32, 32), AiRecognitionMode::Formula);
        QTRY_VERIFY(dialog.currentFormulaResult().ok);
        dialog.latexEditor()->setPlainText(QStringLiteral("$$\\frac{x}{y}$$"));
        QCOMPARE(dialog.formulaCard()->latex(), QStringLiteral("\\frac{x}{y}"));
        const auto math = dialog.copyFormulaMathMl();
        QVERIFY(math.contains(QStringLiteral("<mfrac>")));
        QCOMPARE(QApplication::clipboard()->mimeData()->data(QStringLiteral("application/mathml+xml")), math.toUtf8());
        QCOMPARE(dialog.copyWrappedFormula(), QStringLiteral("$$\\frac{x}{y}$$"));

        const auto path = output.filePath(QStringLiteral("formula.svg"));
        QVERIFY(dialog.exportFormulaToSvg(path));
        QFile svg(path);
        QVERIFY(svg.open(QIODevice::ReadOnly));
        QCOMPARE(svg.readAll(), dialog.formulaCard()->svgXml().toUtf8());
        QVERIFY(dialog.exportFormulaToDocx(output.filePath(QStringLiteral("formula.docx"))));
    }
};

}  // namespace

QTEST_MAIN(AiRecognitionJobsTest)
#include "test_ui_ai_recognition_jobs.moc"
