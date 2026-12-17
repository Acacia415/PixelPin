#pragma once

#include <QImage>

class QPrinter;
class QWidget;

namespace swooframe::contracts { class ISettingsStore; }

namespace swooframe::ui {

bool renderImageToPrinter(const QImage& image, QPrinter& printer, const contracts::ISettingsStore* settings = nullptr);
bool openImagePrintDialog(const QImage& image, QWidget* owner = nullptr, const contracts::ISettingsStore* settings = nullptr);

}  // namespace swooframe::ui
