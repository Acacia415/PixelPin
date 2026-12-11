#include "app_controller.hpp"

#include <QPointer>
#include <QTimer>

#include "ui/overlay/overlay_translate_layer.hpp"
#include "ui/pin/pin_window.hpp"

namespace pixelpin::app {

bool AppController::openTranslatedPin(const contracts::ImageBuffer& image, const contracts::PixelRect& selection) {
    if (image.empty() || !services_.translator) return false;
    const auto origin = selection.isValid() ? std::optional(selection) : std::nullopt;
    const QPointer<ui::PinWindow> pin(spawnPinFromBuffer(image, origin));
    if (!pin) return false;
    auto* translation = new ui::OverlayTranslateLayer(services_.translator.get(), services_.ocr.get(), this);
    connect(pin, &QObject::destroyed, translation, &ui::OverlayTranslateLayer::clear);
    QTimer::singleShot(0, translation, [this, translation, pin, image, settings = currentSettings()]() {
        if (pin && translation->startInPlaceTranslation(image, settings) && pin) {
            const contracts::PixelRect bounds{0, 0, image.width(), image.height()};
            const auto translated = translation->composeTranslatedSelection(image, bounds);
            if (!translated.empty()) {
                const QImage view(translated.data(), translated.width(), translated.height(), translated.stride(), QImage::Format_RGBA8888);
                pin->setDisplayImage(view);
                pin->saveOpenArchive();
            }
        } else if (pin && !translation->statusMessage().isEmpty()) {
            showTrayMessage(translation->statusMessage(), QSystemTrayIcon::Warning);
        }
        translation->deleteLater();
    });
    return true;
}

}  // namespace pixelpin::app
