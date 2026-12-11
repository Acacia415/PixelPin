#include "ui/workflows/ocr_split_window.hpp"

#include <algorithm>
#include <utility>

#include <QComboBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>

#include "ui/foundation/ocr_application_language.hpp"
#include "ui/foundation/ocr_worker.hpp"

namespace pixelpin::ui {

void OcrSplitWindow::setOcrEngine(contracts::IOcrEngine* ocrEngine) {
    if (ocrEngine) {
        ocrEngine_ = ocrEngine;
        fallbackOcr_.reset();
    } else {
        if (!fallbackOcr_) fallbackOcr_ = std::make_unique<fakes::FakeOcrEngine>();
        ocrEngine_ = fallbackOcr_.get();
    }
    if (languageCombo_) refreshRecognitionLanguages();
}

void OcrSplitWindow::refreshRecognitionLanguages() {
    const QSignalBlocker blocker(languageCombo_);
    const auto preferred = languageCombo_->count() == 0 ? QString::fromStdString(settings_.ocr_language)
                                                       : languageCombo_->currentData().toString();
    languageCombo_->clear();
    languageCombo_->addItem(QStringLiteral("跟随软件"), QStringLiteral("follow_software"));
    for (const auto& language : ocrEngine_->languageCatalog()) {
        if (language.source == contracts::OcrLanguageSource::Unavailable) continue;
        languageCombo_->addItem(QString::fromStdString(language.displayName), QString::fromStdString(language.tag));
    }
    auto index = languageCombo_->findData(preferred, Qt::UserRole, Qt::MatchFixedString);
    if (index < 0 && !preferred.isEmpty()) {
        languageCombo_->addItem(preferred, preferred);
        index = languageCombo_->count() - 1;
    }
    languageCombo_->setCurrentIndex(std::max(0, index));
}

bool OcrSplitWindow::runRecognition() {
    if (!ocrEngine_ || sourceBuffer_.empty()) return false;
    contracts::OcrOptions opts;
    opts.language = languageCombo_ ? languageCombo_->currentData().toString().toStdString() : settings_.ocr_language;
    opts.applicationLanguage = ocrApplicationLanguage(settings_.app_language);
    opts.mergeParagraphs = (layoutMode_ != 2);
    opts.removeSpaces = removeSpaces_;
    opts.detectQrCodes = (settings_.capture_qrcode_detect > 0);
    if (worker_) {
        if (request_) request_->request_stop();
        statusLabel_->setText(QStringLiteral("正在识别…"));
        copyButton_->setEnabled(false);
        request_ = worker_->submit(*this, sourceBuffer_, std::move(opts), [this](contracts::OcrResult result) {
            request_.reset();
            applyOcrResult(result);
        });
        return bool(request_);
    }
    const contracts::OcrResult result = ocrEngine_->recognize(sourceBuffer_, opts);
    applyOcrResult(result);
    return result.ok;
}

void OcrSplitWindow::applyOcrResult(const contracts::OcrResult& result) {
    currentResult_ = result;
    imagePane_->setOcrResult(result);
    rebuildFormattedDocument();
    rightStack_->setCurrentIndex((result.ok && !imagePane_->textLayer().cells().empty()) ? 0 : 1);
    statusLabel_->setText(result.ok
                              ? QStringLiteral("%1 行 · %2 ms").arg(result.lines.size()).arg(result.elapsedMs)
                              : QString::fromStdString(result.errorMessage));
    copyButton_->setEnabled(result.ok && !editor_->toPlainText().isEmpty());
    if (!result.qrCodes.empty()) {
        showReferenceBanner(QString::fromStdString(result.qrCodes.front().payload), true);
    }
    emit recognitionUpdated(currentResult_);
}

}  // namespace pixelpin::ui
