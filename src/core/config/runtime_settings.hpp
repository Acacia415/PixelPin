#pragma once

#include "pixelpin/contracts/core_factories.hpp"

namespace pixelpin::core::config {

// Take one snapshot per operation. A standalone service has no open dialog
// and still observes profile changes between requests.
inline contracts::SettingsData runtimeSettings(const std::shared_ptr<const contracts::ISettingsStore>& active) {
    if (active) return active->current();
    const auto store = createSettingsStore();
    return store->load().ok ? store->current() : store->defaults();
}

}  // namespace pixelpin::core::config
