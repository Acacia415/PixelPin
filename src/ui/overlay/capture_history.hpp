#pragma once

#include "capture_session.hpp"
#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"

namespace swooframe::ui {

struct CaptureSession::CaptureHistory {
    contracts::IPinArchiveStore* store = nullptr;
    std::vector<contracts::PixelRect> areas;
    std::vector<contracts::ScreenshotHistoryEntry> screenshots;
    int areaCursor = 0;
    int imageCursor = 0;
    std::optional<std::size_t> replacedScreen;
    contracts::ImageBuffer liveImage;
};

}  // namespace swooframe::ui
