#include "app_controller.hpp"

#include <utility>

#include <QDir>
#include <QTimer>

#include "ui/pin/pin_window.hpp"
#include "ui/workflows/ocr_split_window.hpp"
#include "ui/workflows/table_markdown_dialog.hpp"

namespace swooframe::app {

ui::OcrSplitWindow* AppController::openOcrWindow(
    const contracts::ImageBuffer& image, std::optional<contracts::OcrResult> cachedResult) {
    if (image.empty()) return nullptr;
    auto* win = new ui::OcrSplitWindow(image, currentSettings(), services_.ocr.get(),
                                       std::move(cachedResult), nullptr, ocrWorker_.get());
    win->setAttribute(Qt::WA_DeleteOnClose, true);
    win->loadWindowPreferences(services_.settings.get());
    lastOcrWindow_ = win;
    trackManagedWindow(win);
    if (interactiveUi_) {
        win->show();
        win->raise();
    }
    return win;
}

void AppController::openPinOcrConfirmation(ui::PinWindow* pin, int flag, const QString& text) {
    if (!pin || !interactiveUi_ || pin->isClosed()) return;
    const auto children = pin->findChildren<ui::OcrSplitWindow*>(QStringLiteral("pinOcrConfirmation"), Qt::FindDirectChildrenOnly);
    for (auto* previous : children) previous->close();
    const bool selectedOnly = flag == 2;
    const auto buffer = selectedOnly ? contracts::ImageBuffer{} : pin->exportImageBuffer();
    const auto cached = selectedOnly ? std::nullopt : std::optional(pin->ocrLayer().rawResult());
    auto* window = new ui::OcrSplitWindow(buffer, currentSettings(), services_.ocr.get(), cached, pin, ocrWorker_.get());
    window->setAttribute(Qt::WA_DeleteOnClose, true);
    window->setObjectName(QStringLiteral("pinOcrConfirmation"));
    window->configureCopyConfirmation(flag, text, services_.settings.get());
    if (!selectedOnly) {
        connect(window, &ui::OcrSplitWindow::recognitionUpdated, pin, &ui::PinWindow::setOcrResult);
        connect(window, &ui::OcrSplitWindow::closeSourcePinRequested, pin,
                [pin]() { QTimer::singleShot(0, pin, [pin]() { pin->requestClose(); }); });
    }
    connect(window, &QDialog::finished, this, [this]() {
        const auto cfg = currentSettings();
        for (const auto& open : openPins_) if (open) open->applySettings(cfg);
    });
    trackManagedWindow(window);
    lastOcrWindow_ = window;
    window->show();
    window->raise();
    window->activateWindow();
}

ui::TableMarkdownDialog* AppController::openAiRecognitionDialog(
    const contracts::ImageBuffer& image, ui::AiRecognitionMode mode) {
    if (image.empty()) return nullptr;
    auto* dlg = new ui::TableMarkdownDialog(
        image, mode, currentSettings(), services_.aiToolbox, services_.settings.get());
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(dlg, &ui::TableMarkdownDialog::pinRequested, this, [this](const QImage& result) {
        (void)pinResolvedPayload(result);
    });
    connect(dlg, &ui::TableMarkdownDialog::contentCopied, this, [this] {
        invalidateClipboardIntent();
        showTrayMessage(QStringLiteral("已复制识别结果"));
    });
    connect(dlg, &ui::TableMarkdownDialog::fileExported, this, [this](const QString& path) {
        showTrayMessage(QStringLiteral("已导出文件：%1").arg(QDir::toNativeSeparators(path)));
        quickSaveNotice_ = QuickSaveNotice{path, currentSettings().save_quick_notification_action, {}};
        quickSaveNotice_->shown.start();
    });
    connect(dlg, &ui::TableMarkdownDialog::exportFailed, this, [this](const QString& message) {
        showTrayMessage(message, QSystemTrayIcon::Warning);
    });
    lastAiDialog_ = dlg;
    trackManagedWindow(dlg);
    if (interactiveUi_) {
        dlg->show();
        dlg->raise();
        dlg->activateWindow();
    }
    return dlg;
}

ui::OcrSplitWindow* AppController::lastOcrWindow() const noexcept { return lastOcrWindow_.data(); }
ui::TableMarkdownDialog* AppController::lastAiDialog() const noexcept { return lastAiDialog_.data(); }

}  // namespace swooframe::app
