#pragma once

#include <QString>
#include <QStringList>

class QWidget;

namespace swooframe::ui {

[[nodiscard]] bool hasNativeSaveDialog();
[[nodiscard]] QString pickNativeSavePath(QWidget* owner, const QString& suggestedPath,
                                        const QStringList& formats, const QString& initialFormat);
[[nodiscard]] QString pickNativeRecordingPath(QWidget* owner, const QString& suggestedPath,
                                              const QString& initialFormat);
[[nodiscard]] QString pickNativeSaveFolder(QWidget* owner, const QString& directory);
[[nodiscard]] bool revealNativeSavedFile(const QString& path);

}  // namespace swooframe::ui
