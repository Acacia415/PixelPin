#pragma once

#include <vector>

#include <QString>

#include "pixelpin/contracts/i_ocr_engine.hpp"

namespace pixelpin::ui {

struct AutoMosaicCandidate {
    contracts::PixelRect bounds;
    QString group;
    bool privacy = false;
};
std::vector<AutoMosaicCandidate> makeAutoMosaicCandidates(const contracts::OcrResult& result,
                                                        contracts::PixelRect bounds);

}  // namespace pixelpin::ui
