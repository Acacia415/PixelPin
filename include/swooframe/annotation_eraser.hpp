#pragma once

#include <algorithm>
#include <limits>
#include <utility>
#include <span>
#include <vector>

#include "swooframe/contracts/annotation_types.hpp"

namespace swooframe {

inline bool containsPaddedAnnotationRegion(contracts::PixelRect rect, contracts::PixelPoint point, int pad) {
    return rect.isValid() &&
           point.x >= int64_t(rect.x) - pad && point.x < int64_t(rect.x) + rect.width + pad &&
           point.y >= int64_t(rect.y) - pad && point.y < int64_t(rect.y) + rect.height + pad;
}

template<class HitsItem>
std::vector<contracts::AnnotationPrimitive> eraseAnnotationsAt(
    std::span<const contracts::AnnotationPrimitive> items, contracts::PixelPoint point,
    int radius, bool renumberSerials, HitsItem hitsItem) {
    using namespace contracts;
    std::vector<AnnotationPrimitive> kept;
    kept.reserve(items.size());
    std::vector<int32_t> removedSerials;
    for (const auto& item : items) {
        if (!item.visible || item.kind == AnnotationKind::Watermark || item.kind == AnnotationKind::EraserRectangle) {
            kept.push_back(item);
        } else if (!item.mosaicRegions.empty()) {
            auto updated = item;
            std::erase_if(updated.mosaicRegions, [&](PixelRect rect) {
                return containsPaddedAnnotationRegion(rect, point, std::max(2, radius));
            });
            if (!updated.mosaicRegions.empty()) kept.push_back(std::move(updated));
        } else if (!hitsItem(item, point, radius)) {
            kept.push_back(item);
        } else if (renumberSerials && item.kind == AnnotationKind::SerialNumber) {
            removedSerials.push_back(item.serialNumber);
        }
    }
    if (removedSerials.empty()) return kept;
    std::ranges::sort(removedSerials);
    for (auto& item : kept) {
        if (item.kind == AnnotationKind::SerialNumber) {
            const auto earlier = std::ranges::lower_bound(removedSerials, item.serialNumber) - removedSerials.begin();
            item.serialNumber = static_cast<int32_t>(std::max<int64_t>(std::numeric_limits<int32_t>::min(),
                int64_t(item.serialNumber) - earlier));
        }
    }
    return kept;
}

}  // namespace swooframe
