#pragma once

#include "swooframe/contracts/core_factories.hpp"

namespace swooframe::core::config {

// Take one snapshot per operation. A standalone service has no open dialog
// and still observes profile changes between requests.
inline contracts::SettingsData runtimeSettings(const std::shared_ptr<const contracts::ISettingsStore>& active) {
    if (active) return active->current();
    const auto store = createSettingsStore();
    return store->load().ok ? store->current() : store->defaults();
}

}  // namespace swooframe::core::config
