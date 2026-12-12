#pragma once

namespace pixelpin::contracts { class ISettingsStore; }
namespace pixelpin::ui {

void resetGlobalAnnotationSerial(const contracts::ISettingsStore* store);

}  // namespace pixelpin::ui
