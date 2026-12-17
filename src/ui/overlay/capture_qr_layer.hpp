#pragma once

#include <optional>

#include <QPointF>
#include <QRectF>

#include "swooframe/contracts/i_ocr_engine.hpp"

class QPainter;

namespace swooframe::ui {

class CaptureSession;
class OverlayScreenWidget;

class CaptureQrLayer {
public:
    void bindEngine(contracts::IOcrEngine* engine) { engine_ = engine; }
    void reset(int mode);
    void refresh(const CaptureSession& session);
    bool toggle(const CaptureSession& session);
    [[nodiscard]] bool buttonVisible(const CaptureSession& session) const;
    [[nodiscard]] bool enabled() const noexcept { return enabled_; }

    bool hover(const OverlayScreenWidget& screen, const QPointF& point);
    bool clearHover();
    [[nodiscard]] std::optional<std::size_t> hitAt(const OverlayScreenWidget& screen, const QPointF& point) const;
    [[nodiscard]] QString copyAt(const OverlayScreenWidget& screen, const QPointF& point) const;
    void paint(QPainter& painter, const OverlayScreenWidget& screen) const;

private:
    enum class Mode { Disabled, Manual, Automatic, DirectContent };
    struct Item {
        std::size_t index;
        QRectF marker, card;
        QString text;
    };
    [[nodiscard]] std::vector<Item> layout(const OverlayScreenWidget& screen) const;

    contracts::IOcrEngine* engine_ = nullptr;
    Mode mode_ = Mode::Disabled;
    bool enabled_ = false;
    qint64 imageKey_ = 0;
    std::vector<contracts::QrCodeHit> hits_;
    std::optional<std::size_t> hovered_;
};

}  // namespace swooframe::ui
