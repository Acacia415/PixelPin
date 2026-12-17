#pragma once

#include <vector>

#include <QString>

#include "swooframe/contracts/i_ocr_engine.hpp"

namespace swooframe::ui {

struct AutoMosaicCandidate {
    contracts::PixelRect bounds;
    QString group;
    bool privacy = false;
};
std::vector<AutoMosaicCandidate> makeAutoMosaicCandidates(const contracts::OcrResult& result,
                                                        contracts::PixelRect bounds);

}  // namespace swooframe::ui
