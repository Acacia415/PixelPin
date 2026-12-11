#pragma once

#include <QString>
#include <QStringList>

class QWidget;

namespace pixelpin::ui {

[[nodiscard]] bool hasNativeSaveDialog();
[[nodiscard]] QString pickNativeSavePath(QWidget* owner, const QString& suggestedPath,
                                        const QStringList& formats, const QString& initialFormat);

}  // namespace pixelpin::ui
