#pragma once

#include <optional>
#include <string_view>

#include "pixelpin/contracts/i_ocr_engine.hpp"

namespace pixelpin::core::ocr {

std::vector<contracts::OcrLanguageComponent> installedWindowsOcrLanguages();
std::optional<std::vector<contracts::OcrLine>> recognizeWithWindows(
    const contracts::ImageBuffer& image, std::string_view language, std::stop_token stop);

}  // namespace pixelpin::core::ocr
