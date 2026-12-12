#pragma once

#include <QImage>

class QPrinter;
class QWidget;

namespace pixelpin::contracts { class ISettingsStore; }

namespace pixelpin::ui {

bool renderImageToPrinter(const QImage& image, QPrinter& printer, const contracts::ISettingsStore* settings = nullptr);
bool openImagePrintDialog(const QImage& image, QWidget* owner = nullptr, const contracts::ISettingsStore* settings = nullptr);

}  // namespace pixelpin::ui
