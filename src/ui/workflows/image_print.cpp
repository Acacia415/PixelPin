#include "ui/workflows/image_print.hpp"

#include <filesystem>

#include <QApplication>
#include <QPageLayout>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::ui {

bool renderImageToPrinter(const QImage& image, QPrinter& printer, const contracts::ISettingsStore* settings) {
    if (image.isNull()) return false;
    const QString filename = printer.outputFileName();
    if (!filename.isEmpty() && settings && !settings->isStoragePathAllowed(std::filesystem::path(filename.toStdU16String()), true))
        return false;
    auto layout = printer.pageLayout();
    layout.setMode(QPageLayout::StandardMode);
    QRectF printable = layout.paintRectPixels(printer.resolution());
    if (printable.isEmpty()) printable = QRectF(0, 0, std::max(1, printer.width()), std::max(1, printer.height()));
    const qreal scale = std::min(printable.width() / image.width(), printable.height() / image.height());
    const QSizeF fitted = QSizeF(image.size()) * scale;
    QRectF target(printable.center() - QPointF(fitted.width() * 0.5, fitted.height() * 0.5), fitted);
    if (!printer.fullPage()) target.translate(-printable.topLeft());
    QPainter painter;
    if (!painter.begin(&printer)) return false;
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(target, image);
    return painter.end();
}

bool openImagePrintDialog(const QImage& image, QWidget* owner, const contracts::ISettingsStore* settings) {
    if (image.isNull() || QApplication::platformName() == QStringLiteral("offscreen")) return false;
    QPrinter printer(QPrinter::HighResolution);
    QPrintDialog dialog(&printer, owner);
    dialog.setWindowTitle(QStringLiteral("Swooframe 打印图像"));
    return dialog.exec() == QDialog::Accepted && renderImageToPrinter(image, printer, settings);
}

}  // namespace swooframe::ui
