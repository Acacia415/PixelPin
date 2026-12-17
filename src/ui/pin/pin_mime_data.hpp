#pragma once

#include <QImage>
#include "swooframe/contracts/i_ocr_engine.hpp"

class QMimeData;

namespace swooframe::ui {

// Transient data for type-specific keyboard commands. Never embed clipboard text in an exported image.
struct PinShortcutSource {
    QString text, html, animationPath;
    contracts::OcrResult textLayout;
};

[[nodiscard]] bool canAcceptPinMime(const QMimeData& mime, int mask);
[[nodiscard]] QImage resolvePinMime(const QMimeData* mime, int mask, const QImage& fallbackImage = {},
                                    PinShortcutSource* source = nullptr);

}  // namespace swooframe::ui
