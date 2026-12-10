#pragma once

#include "../config/settings_internal.hpp"
#include "pixelpin/contracts/i_ai_toolbox_and_system.hpp"

namespace pixelpin::core::archive {

using namespace contracts;

QJsonObject writePinMetadata(const PinArchiveItem& item, QJsonObject metadata);
bool readPinMetadata(const QJsonObject& metadata, PinArchiveItem& item);
void recordArea(const StoragePolicyInfo& policy, const PixelRect& area, int maxHistory);
std::vector<PixelRect> readAreas(const StoragePolicyInfo& policy);

}  // namespace pixelpin::core::archive
