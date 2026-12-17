#pragma once

namespace swooframe::contracts { class ISettingsStore; }
namespace swooframe::ui {

void resetGlobalAnnotationSerial(const contracts::ISettingsStore* store);

}  // namespace swooframe::ui
