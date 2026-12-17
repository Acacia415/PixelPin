#pragma once

#include <functional>
#include <memory>
#include <optional>

#include <QByteArray>
#include <QImage>
#include <QString>

#include "swooframe/contracts/image_buffer.hpp"
#include "ui/overlay/save_pdf_export.hpp"

namespace swooframe::ui {

struct SaveExportOptions {
    QString format;
    QSize size;
    int quality = 100;
    bool writeExif = false;
    std::optional<SavePdfOptions> pdf;

    bool operator==(const SaveExportOptions&) const = default;
};

struct PreparedSaveExport {
    QByteArray bytes;
    QImage preview;
    std::optional<SavePdfPlan> pdf;
};

PreparedSaveExport prepareSaveExport(const QImage& source, const SaveExportOptions& options,
                                     const std::shared_ptr<const contracts::IImageCodec>& codec,
                                     bool preparePreview, const std::function<bool()>& cancelled);
QString writePreparedSaveExport(const QString& path, const QByteArray& bytes, bool replaceExisting);
void copySavedExportToClipboard(const QString& path, int actions);

}  // namespace swooframe::ui
