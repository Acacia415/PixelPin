#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>

#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QtTest>

#include "pixelpin/fakes/fake_ai_toolbox.hpp"
#include "ui/workflows/table_markdown_dialog.hpp"

namespace {

using namespace std::chrono_literals;
using namespace pixelpin::contracts;
using namespace pixelpin::ui;

class ScriptedRecognition final : public IAiToolboxService {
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
    pixelpin::fakes::FakeAiToolboxService fallback;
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
        QVERIFY(cancel && retry);
        QVERIFY(cancel->isVisible());
        QVERIFY(!retry->isVisible());
        QTRY_COMPARE(service->calls.load(), 1);

        cancel->click();
        QCOMPARE(dialog.statusLabel()->text(), QStringLiteral("已取消"));
        QVERIFY(retry->isVisible());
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
};

}  // namespace

QTEST_MAIN(AiRecognitionJobsTest)
#include "test_ui_ai_recognition_jobs.moc"
