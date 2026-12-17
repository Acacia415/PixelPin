#pragma once

#include "swooframe/contracts/i_ocr_engine.hpp"
#include <QColor>
#include <QImage>
#include <QStringList>

namespace swooframe::ui {

QImage renderPinColor(const QColor& color);
QImage renderPinText(const QString& text, contracts::OcrResult* layout = nullptr);
QString formatPinFormulaText(const QString& raw);
QImage renderPinFormula(const QString& raw);
QImage renderPinFiles(const QStringList& paths);

}  // namespace swooframe::ui
