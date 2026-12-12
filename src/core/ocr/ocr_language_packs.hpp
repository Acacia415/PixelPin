#pragma once

#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

#include "pixelpin/contracts/i_ocr_engine.hpp"

namespace pixelpin::core::ocr {

struct LocalOcrPack {
    std::string tag;
    std::string displayName;
    std::filesystem::path weights;
};

[[nodiscard]] std::string canonicalOcrTag(std::string_view tag);
[[nodiscard]] std::vector<LocalOcrPack> discoverLocalOcrPacks();
[[nodiscard]] std::vector<contracts::OcrLanguageComponent> makeOcrCatalog(bool bundledReady, bool localReady,
    std::span<const contracts::OcrLanguageComponent> windowsLanguages);

}  // namespace pixelpin::core::ocr
