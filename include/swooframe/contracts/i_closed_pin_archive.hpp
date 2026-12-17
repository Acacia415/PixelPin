#pragma once

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"

namespace swooframe::contracts {

struct ClosedPinEntry {
    std::string id;
    std::string groupId;
    std::string title;
    int64_t closedAtEpochNs = 0;
};

class IClosedPinArchive {
public:
    virtual ~IClosedPinArchive() = default;
    [[nodiscard]] virtual std::vector<ClosedPinEntry> listClosedPins(const std::string& groupId = {}) const = 0;
    [[nodiscard]] virtual std::optional<PinArchiveItem> readClosedPin(const ClosedPinEntry& entry) const = 0;
    [[nodiscard]] virtual ImageBuffer readClosedPinThumbnailSource(const ClosedPinEntry& entry) const = 0;
};

}  // namespace swooframe::contracts
