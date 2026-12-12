#include "ui/workflows/table_markdown_dialog.hpp"

#include <optional>
#include <utility>
#include <variant>

#include <QCloseEvent>
#include <QFutureWatcher>
#include <QLabel>
#include <QProgressBar>
#include <QPromise>
#include <QPushButton>
#include <QStackedWidget>
#include <QThreadPool>
#include <QVBoxLayout>

namespace pixelpin::ui {
namespace {

using Outcome = std::variant<contracts::TableRecognitionResult, contracts::DocumentRecognitionResult,
                             contracts::FormulaRecognitionResult, QString>;

Outcome recognize(contracts::IAiToolboxService& service, AiRecognitionMode mode,
                  const contracts::ImageBuffer& image, std::stop_token stop) {
    try {
        switch (mode) {
        case AiRecognitionMode::Table: return service.recognizeTable(image, stop);
        case AiRecognitionMode::Document: return service.recognizeDocument(image, stop);
        case AiRecognitionMode::Formula: return service.recognizeFormula(image, stop);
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
    cancelRecognition_->setVisible(working);
    retryRecognition_->setVisible(!working);
    resultStack_->setCurrentWidget(statusPage_);
}

bool TableMarkdownDialog::runRecognition() {
    stopRecognition();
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
    auto* watcher = new QFutureWatcher<Outcome>(this);
    connect(watcher, &QFutureWatcher<Outcome>::finished, this, [this, watcher, request = request_] {
        watcher->deleteLater();
        if (request != request_ || request->stop_requested()) return;
        request_.reset();
        auto outcome = watcher->result();
        std::optional<QString> error;
        if (const auto* message = std::get_if<QString>(&outcome)) {
            error = *message;
        } else if (auto* table = std::get_if<contracts::TableRecognitionResult>(&outcome)) {
            if (table->ok) {
                tableResult_ = std::move(*table);
                populateTableUi(tableResult_);
            } else error = QString::fromStdString(table->error);
        } else if (auto* document = std::get_if<contracts::DocumentRecognitionResult>(&outcome)) {
            if (document->ok) {
                docResult_ = std::move(*document);
                populateDocumentUi(docResult_);
            } else error = QString::fromStdString(document->error);
        } else if (auto* formula = std::get_if<contracts::FormulaRecognitionResult>(&outcome)) {
            if (formula->ok) {
                formulaResult_ = std::move(*formula);
                populateFormulaUi(formulaResult_);
            } else error = QString::fromStdString(formula->error);
        }
        if (!error) {
            progress_->hide();
            setResultActionsEnabled(true);
            resultStack_->setCurrentWidget(modeStack_);
        } else {
            statusLabel_->setText(QStringLiteral("识别失败"));
            setRecognitionStatus(QStringLiteral("识别未完成"),
                                 error->isEmpty() ? QStringLiteral("无法识别此图像。") : *error, false);
        }
    });

    QPromise<Outcome> promise;
    watcher->setFuture(promise.future());
    QThreadPool::globalInstance()->start([promise = std::move(promise), service = aiService_,
                                          image = sourceBuffer_, mode = mode_, request = request_]() mutable {
        promise.start();
        const auto stop = request->get_token();
        if (!stop.stop_requested()) promise.addResult(recognize(*service, mode, *image, stop));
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

}  // namespace pixelpin::ui
