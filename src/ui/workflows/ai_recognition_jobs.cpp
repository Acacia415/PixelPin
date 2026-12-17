#include "ui/workflows/table_markdown_dialog.hpp"

#include <optional>
#include <utility>
#include <variant>

#include <QCloseEvent>
#include <QFutureWatcher>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPromise>
#include <QPushButton>
#include <QStackedWidget>
#include <QTextCursor>
#include <QThreadPool>
#include <QVBoxLayout>

#include "swooframe/contracts/i_ai_toolbox_progress.hpp"

namespace swooframe::ui {
namespace {

using Event = std::variant<contracts::AiRecognitionPreview, contracts::AiRecognitionOutcome, QString>;

Event recognize(contracts::IAiToolboxService& service, AiRecognitionMode mode,
                const contracts::ImageBuffer& image, const contracts::IAiToolboxProgress::PreviewCallback& onPreview,
                std::stop_token stop) {
    try {
        if (auto* progressive = dynamic_cast<contracts::IAiToolboxProgress*>(&service)) {
            return progressive->recognizeWithProgress(static_cast<contracts::AiRecognitionTask>(mode),
                                                       image, onPreview, stop);
        }
        switch (mode) {
        case AiRecognitionMode::Table: return contracts::AiRecognitionOutcome{service.recognizeTable(image, stop), {}, 0};
        case AiRecognitionMode::Document: return contracts::AiRecognitionOutcome{service.recognizeDocument(image, stop), {}, 0};
        case AiRecognitionMode::Formula: return contracts::AiRecognitionOutcome{service.recognizeFormula(image, stop), {}, 0};
        }
    } catch (...) {
        return QStringLiteral("识别过程发生错误。");
    }
    return QStringLiteral("无法识别此图像。");
}

}  // namespace

TableMarkdownDialog::~TableMarkdownDialog() {
    stopRecognition();
}

QWidget* TableMarkdownDialog::buildRecognitionStatus() {
    statusPage_ = new QWidget(resultStack_);
    auto* layout = new QVBoxLayout(statusPage_);
    layout->addStretch();

    statusTitle_ = new QLabel(statusPage_);
    statusTitle_->setAlignment(Qt::AlignCenter);
    statusTitle_->setStyleSheet(QStringLiteral("font-size:17px;font-weight:600;color:#1f2329;"));
    layout->addWidget(statusTitle_);
    statusDetail_ = new QLabel(statusPage_);
    statusDetail_->setTextFormat(Qt::PlainText);
    statusDetail_->setWordWrap(true);
    statusDetail_->setAlignment(Qt::AlignCenter);
    statusDetail_->setStyleSheet(QStringLiteral("font-size:13px;color:#646a73;"));
    layout->addWidget(statusDetail_);

    progress_ = new QProgressBar(statusPage_);
    progress_->setRange(0, 0);
    progress_->setTextVisible(false);
    progress_->setFixedHeight(3);
    layout->addWidget(progress_);

    recognitionPreview_ = new QPlainTextEdit(statusPage_);
    recognitionPreview_->setObjectName(QStringLiteral("aiRecognitionStreamPreview"));
    recognitionPreview_->setReadOnly(true);
    recognitionPreview_->setUndoRedoEnabled(false);
    recognitionPreview_->setAccessibleName(QStringLiteral("正在接收的识别内容"));
    layout->addWidget(recognitionPreview_, 4);

    cancelRecognition_ = new QPushButton(QStringLiteral("取消识别"), statusPage_);
    cancelRecognition_->setObjectName(QStringLiteral("cancelAiRecognition"));
    connect(cancelRecognition_, &QPushButton::clicked, this, [this] {
        stopRecognition();
        statusLabel_->setText(QStringLiteral("已取消"));
        setRecognitionStatus(QStringLiteral("已取消识别"), {}, false);
    });
    layout->addWidget(cancelRecognition_, 0, Qt::AlignCenter);

    retryRecognition_ = new QPushButton(QStringLiteral("重新识别"), statusPage_);
    retryRecognition_->setObjectName(QStringLiteral("retryAiRecognition"));
    connect(retryRecognition_, &QPushButton::clicked, this, &TableMarkdownDialog::runRecognition);
    layout->addWidget(retryRecognition_, 0, Qt::AlignCenter);
    layout->addStretch();
    return statusPage_;
}

void TableMarkdownDialog::setRecognitionStatus(const QString& title, const QString& detail, bool working) {
    setResultActionsEnabled(false);
    statusTitle_->setText(title);
    statusDetail_->setText(detail);
    progress_->setVisible(working);
    recognitionPreview_->hide();
    recognitionPreview_->clear();
    cancelRecognition_->setVisible(working);
    retryRecognition_->setVisible(!working);
    resultStack_->setCurrentWidget(statusPage_);
}

void TableMarkdownDialog::showRecognitionPreview(const contracts::AiRecognitionPreview& preview) {
    const QString text = QString::fromStdString(preview.text);
    recognitionPreview_->setPlainText(text);
    recognitionPreview_->setVisible(!text.isEmpty());
    if (text.isEmpty()) {
        statusDetail_->setText(QStringLiteral("正在本地提取结构与内容…"));
        statusLabel_->setText(QStringLiteral("识别中..."));
        return;
    }
    recognitionPreview_->moveCursor(QTextCursor::End);
    statusDetail_->setText(QStringLiteral("正在接收识别内容…"));
    statusLabel_->setText(QStringLiteral("已接收 %1 字 · 预览 %2 行").arg(preview.characters).arg(preview.lines));
}

bool TableMarkdownDialog::runRecognition() {
    stopRecognition();
    engineBadge_->clear();
    if (sourceBuffer_->empty()) {
        statusLabel_->setText(QStringLiteral("识别失败"));
        setRecognitionStatus(QStringLiteral("识别未完成"), QStringLiteral("无法识别此图像。"), false);
        return false;
    }
    const bool vision = settings_.ai_use_vision &&
        (settings_.translate_provider == "ai" || settings_.translate_provider == "local");
    statusLabel_->setText(QStringLiteral("识别中..."));
    setRecognitionStatus(QStringLiteral("正在识别..."), vision ? QStringLiteral("正在准备视觉识别…")
        : QStringLiteral("正在本地提取结构与内容…"), true);

    request_ = std::make_shared<std::stop_source>();
    auto* watcher = new QFutureWatcher<Event>(this);
    connect(watcher, &QFutureWatcher<Event>::resultReadyAt, this, [this, watcher, request = request_](int index) {
        if (request != request_ || request->stop_requested()) return;
        const auto event = watcher->resultAt(index);
        if (const auto* preview = std::get_if<contracts::AiRecognitionPreview>(&event)) showRecognitionPreview(*preview);
    });
    connect(watcher, &QFutureWatcher<Event>::finished, this, [this, watcher, request = request_] {
        watcher->deleteLater();
        if (request != request_ || request->stop_requested()) return;
        request_.reset();
        auto event = watcher->resultAt(watcher->future().resultCount() - 1);
        std::optional<QString> error;
        if (auto* outcome = std::get_if<contracts::AiRecognitionOutcome>(&event)) {
            auto& recognition = outcome->result;
            if (auto* table = std::get_if<contracts::TableRecognitionResult>(&recognition)) {
                if (table->ok) {
                    tableResult_ = std::move(*table);
                    populateTableUi(tableResult_);
                } else error = QString::fromStdString(table->error);
            } else if (auto* document = std::get_if<contracts::DocumentRecognitionResult>(&recognition)) {
                if (document->ok) {
                    docResult_ = std::move(*document);
                    populateDocumentUi(docResult_);
                } else error = QString::fromStdString(document->error);
            } else if (auto* formula = std::get_if<contracts::FormulaRecognitionResult>(&recognition)) {
                if (formula->ok) {
                    formulaResult_ = std::move(*formula);
                    populateFormulaUi(formulaResult_);
                } else error = QString::fromStdString(formula->error);
            }
            if (!error && !outcome->engineLabel.empty()) {
                engineBadge_->setText(QStringLiteral("%1 · %2 ms")
                    .arg(QString::fromStdString(outcome->engineLabel)).arg(outcome->elapsedMs));
            }
        } else if (const auto* message = std::get_if<QString>(&event)) {
            error = *message;
        } else error = QStringLiteral("无法识别此图像。");
        if (!error) {
            progress_->hide();
            recognitionPreview_->hide();
            recognitionPreview_->clear();
            setResultActionsEnabled(true);
            resultStack_->setCurrentWidget(modeStack_);
        } else {
            statusLabel_->setText(QStringLiteral("识别失败"));
            setRecognitionStatus(QStringLiteral("识别未完成"),
                                 error->isEmpty() ? QStringLiteral("无法识别此图像。") : *error, false);
        }
    });

    QPromise<Event> promise;
    watcher->setFuture(promise.future());
    QThreadPool::globalInstance()->start([promise = std::move(promise), service = aiService_,
                                          image = sourceBuffer_, mode = mode_, request = request_]() mutable {
        promise.start();
        const auto stop = request->get_token();
        if (!stop.stop_requested()) {
            const auto update = [&](contracts::AiRecognitionPreview preview) {
                if (!stop.stop_requested()) promise.addResult(std::move(preview));
            };
            promise.addResult(recognize(*service, mode, *image, update, stop));
        }
        promise.finish();
    });
    return true;
}

void TableMarkdownDialog::stopRecognition() {
    if (request_) request_->request_stop();
    request_.reset();
}

void TableMarkdownDialog::closeEvent(QCloseEvent* event) {
    stopRecognition();
    GlassDialog::closeEvent(event);
}

}  // namespace swooframe::ui
