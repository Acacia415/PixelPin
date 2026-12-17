#pragma once

#include "pin_archive_format.hpp"

namespace swooframe::core::archive {

bool recordScreenshot(const StoragePolicyInfo& policy, const ImageBuffer& frame, PixelRect frameBounds,
                      PixelRect selection, PixelPoint desktopOrigin, int limit);
std::vector<ScreenshotHistoryEntry> listScreenshots(const StoragePolicyInfo& policy, int limit);
ImageBuffer readScreenshotFrame(const StoragePolicyInfo& policy, const ScreenshotHistoryEntry& entry);
bool removeScreenshot(const StoragePolicyInfo& policy, const std::string& key);
void trimScreenshots(const StoragePolicyInfo& policy, int limit);

}  // namespace swooframe::core::archive
