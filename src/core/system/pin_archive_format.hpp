#pragma once

#include "../config/settings_internal.hpp"
#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"

namespace swooframe::core::archive {

using namespace contracts;

inline constexpr int maxHistoryCount = 99999;
bool validRect(PixelRect rect);
bool readRect(const QJsonArray& row, PixelRect& rect);
std::optional<PixelRect> translate(PixelRect rect, int64_t dx, int64_t dy);

QJsonObject writePinMetadata(const PinArchiveItem& item, QJsonObject metadata);
bool readPinMetadata(const QJsonObject& metadata, PinArchiveItem& item);
void recordArea(const StoragePolicyInfo& policy, const PixelRect& area, int maxHistory);
std::vector<PixelRect> readAreas(const StoragePolicyInfo& policy);
void trimAreas(const StoragePolicyInfo& policy, int limit);

}  // namespace swooframe::core::archive
