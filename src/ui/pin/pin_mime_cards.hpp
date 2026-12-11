#pragma once

#include <QColor>
#include <QImage>
#include <QStringList>

namespace pixelpin::ui {

QImage renderPinColor(const QColor& color);
QImage renderPinText(const QString& text);
QImage renderPinFormula(const QString& raw);
QImage renderPinFiles(const QStringList& paths);

}  // namespace pixelpin::ui
