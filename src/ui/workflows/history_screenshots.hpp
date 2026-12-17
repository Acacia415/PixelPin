#pragma once

#include <QSize>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"

namespace swooframe::ui {

inline constexpr QSize historyThumbnailSize(128, 88);
contracts::ImageBuffer historySelectionImage(const contracts::IPinArchiveStore& store,
                                             const contracts::ScreenshotHistoryEntry& entry);

}  // namespace swooframe::ui
