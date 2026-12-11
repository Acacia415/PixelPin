#pragma once

#include <QDateTime>
#include <QImage>
#include <QString>

class QPainter;

namespace pixelpin::contracts { class ISettingsStore; }
namespace pixelpin::ui {

[[nodiscard]] QString watermarkTemplate(const contracts::ISettingsStore& store);
bool saveWatermarkTemplate(const contracts::ISettingsStore& store, const QString& text);
[[nodiscard]] QString expandWatermarkTemplate(const QString& text, const QDateTime& time = QDateTime::currentDateTime());

class WatermarkStamp {
public:
    [[nodiscard]] static WatermarkStamp load(const contracts::ISettingsStore& store);
    [[nodiscard]] bool isEmpty() const noexcept { return tile_.isNull(); }
    void paint(QPainter& painter, const QRectF& area) const;

private:
    QImage tile_;
    double angle_ = 315.0;
    int position_ = 0;
};

}  // namespace pixelpin::ui
