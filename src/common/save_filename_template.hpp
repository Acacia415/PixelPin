#pragma once

#include <QDateTime>
#include <QSize>
#include <QString>

namespace swooframe {

struct SaveFilenameContext {
    QString title;
    QString process;
    QSize imageSize;
};

QString expandSaveTemplate(const QString& text, const QString& extension, const SaveFilenameContext& context = {},
                           const QDateTime& now = QDateTime::currentDateTime(), QString* error = nullptr);
[[nodiscard]] bool isValidSaveFilename(const QString& name);

}  // namespace swooframe
