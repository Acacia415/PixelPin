#pragma once

#include <optional>

#include <QImage>

#include "auto_mosaic_candidates.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

class QPainter;

namespace swooframe::contracts { class IAnnotationEngine; class ISettingsStore; struct SettingsData; }
namespace swooframe::ui {

class AutoMosaicLayer {
public:
    AutomaticMosaicStyle bind(contracts::IOcrEngine* ocr, contracts::ISettingsStore* store);
    void save(const AutomaticMosaicStyle& style) const;
    void reset();
    bool prepare(const QImage& source, contracts::PixelPoint cropOffset, const contracts::SettingsData& settings,
                 const AutomaticMosaicStyle& style, contracts::IAnnotationEngine& engine);
    bool updateStyle(const AutomaticMosaicStyle& style, contracts::IAnnotationEngine& engine);
    bool toggle(contracts::PixelPoint point, const AutomaticMosaicStyle& style, contracts::IAnnotationEngine& engine);
    bool hover(contracts::PixelPoint point);
    void paint(QPainter& painter, contracts::PixelPoint origin, int32_t cropTop,
               const contracts::IAnnotationEngine& engine) const;

private:
    [[nodiscard]] std::optional<std::size_t> hit(contracts::PixelPoint point) const;
    contracts::IOcrEngine* ocr_ = nullptr;
    contracts::ISettingsStore* store_ = nullptr;
    qint64 imageKey_ = 0;
    std::optional<std::size_t> hovered_;
    std::vector<AutoMosaicCandidate> candidates_;
};

}  // namespace swooframe::ui
