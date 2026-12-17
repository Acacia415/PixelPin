#pragma once

#include <vector>

#include <QString>

namespace swooframe::ocr_text {

QString formatOcrText(QString text, int punctuationMode, bool removeSpaces, std::vector<int>* origins = nullptr);
QString formatOcrClipboardText(QString text, int layout, int punctuationMode, bool removeSpaces);

}  // namespace swooframe::ocr_text
