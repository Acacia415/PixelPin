#include "app_controller.hpp"

#include <algorithm>
#include <memory>

#include <QSignalBlocker>
#include <QTimer>

#include "ui/overlay/overlay_translate_layer.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/workflows/translation_window.hpp"
#include "ui/workflows/translation_worker.hpp"

namespace swooframe::app {
namespace {

QString inPlaceTranslationError(const contracts::TranslationOutcome& result, const QImage& source) {
    if (!result.ok) return result.errorMessage.empty() ? QStringLiteral("翻译失败，已保留原图")
                                                       : QString::fromStdString(result.errorMessage);
    if (ui::hasRenderedTranslation(source.size(), result)) return {};
    const contracts::PixelRect pixels{0, 0, source.width(), source.height()};
    bool hasText = false;
    for (const auto& block : result.blocks) {
        if (QString::fromStdString(block.translatedText).trimmed().isEmpty()) continue;
        hasText = true;
        if (!block.bounds.isValid()) return QStringLiteral("译文缺少文字位置，无法在原图中覆盖，已保留原图。");
        if (!pixels.intersection(block.bounds)) return QStringLiteral("译文位置超出图像范围，已保留原图。");
    }
    return hasText ? QString{} : QStringLiteral("翻译结果为空，已保留原图。");
}

}  // namespace

bool AppController::openTranslation(const contracts::ImageBuffer& image, const contracts::PixelRect& selection) {
    if (image.empty() || !translationWorker_) return false;
    const auto settings = currentSettings();
    if (settings.translate_mode == 1) {
        auto* window = new ui::TranslationWindow(image, settings, *translationWorker_);
        connect(window, &ui::TranslationWindow::pinRequested, this, [this](const QImage& result) {
            spawnPinFromImage(result);
        });
        connect(window, &ui::TranslationWindow::settingsRequested, this, [this]() { openSettingsCenter(); });
        connect(this, &AppController::applicationSettingsChanged, window, &ui::TranslationWindow::applySettings);
        trackManagedWindow(window);
        if (interactiveUi_) {
            window->show();
            window->raise();
            window->activateWindow();
        }
        window->startTranslation();
        return true;
    }

    const auto origin = selection.isValid() ? std::optional(selection) : std::nullopt;
    const QImage input(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
    auto* pin = spawnPinFromImage(input.copy(), origin, false, false);
    if (!pin) return false;
    pin->setProperty("translationPreview", true);
    if (interactiveUi_ && pin->isVisible()) {
        // The screenshot overlay just closed. Hand its keyboard focus to the preview once,
        // never when an asynchronous result arrives after the user has moved on.
        pin->activateWindow();
        pin->setFocus(Qt::OtherFocusReason);
    }
    const QImage source = pin->exportImage(true);

    auto* timer = new QTimer(pin);
    timer->setInterval(32);
    timer->setSingleShot(true);
    auto partial = std::make_shared<std::vector<contracts::TranslatedBlock>>();
    connect(timer, &QTimer::timeout, pin, [pin, source, partial] {
        if (pin->isClosed() || !pin->property("translationPreview").toBool()) return;
        const QSignalBlocker disabledSignals(pin);
        pin->setDisplayImage(ui::renderInPlaceTranslatedImage(source, *partial));
    });
    pin->setTranslationStatus(QStringLiteral("正在识别并翻译…"));
    const auto request = translationWorker_->submit(*pin, image, settings,
        [this, pin, source, timer](contracts::TranslationOutcome result) {
            timer->stop();
            timer->deleteLater();
            if (pin->isClosed() || !pin->property("translationPreview").toBool()) return;
            const auto error = inPlaceTranslationError(result, source);
            pin->setTranslationStatus(error);
            if (!error.isEmpty()) {
                pin->setDisplayImage({});
                showTrayMessage(error, QSystemTrayIcon::Warning);
                return;
            }
            pin->setDisplayImage(ui::renderTranslationOverlay(source, result));
            pin->saveOpenArchive();
        },
        [timer, partial](const contracts::TranslatedBlock& block) {
            if (!block.bounds.isValid()) return;
            const auto found = std::ranges::find(*partial, block.blockIndex, &contracts::TranslatedBlock::blockIndex);
            if (found != partial->end()) *found = block;
            else partial->push_back(block);
            if (!timer->isActive()) timer->start();
        });
    connect(pin, &QObject::destroyed, this, [pending = std::weak_ptr(request)] {
        if (const auto active = pending.lock()) active->request_stop();
    });
    return true;
}

}  // namespace swooframe::app
