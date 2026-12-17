#pragma once

#include <QColor>
#include <QDateTime>
#include <QImage>
#include <QString>
#include <optional>

#include "swooframe/contracts/annotation_types.hpp"

class QPainter;
class QWidget;

namespace swooframe::contracts { class ISettingsStore; }
namespace swooframe::ui {

struct WatermarkPreferences {
    QString text, fontFamily;
    QColor color{QStringLiteral("#ff0f00")};
    int fontSize = 18, opacity = 30, gap = 20, position = 0;
    double angle = 315.0;
    bool outline = false;
    bool operator==(const WatermarkPreferences&) const = default;
};

[[nodiscard]] WatermarkPreferences loadWatermarkPreferences(const contracts::ISettingsStore* store);
bool saveWatermarkPreferences(const contracts::ISettingsStore& store, const WatermarkPreferences& preferences);
[[nodiscard]] contracts::AnnotationPrimitive makeWatermarkAnnotation(const WatermarkPreferences& preferences,
                                                                      int64_t createdAtEpochMs);
std::optional<QString> editWatermarkText(QWidget* parent, const QString& effect, const QString& text);
[[nodiscard]] QString watermarkTemplate(const contracts::ISettingsStore& store);
bool saveWatermarkTemplate(const contracts::ISettingsStore& store, const QString& text);
[[nodiscard]] QString expandWatermarkTemplate(const QString& text, const QDateTime& time = QDateTime::currentDateTime());

class WatermarkStamp {
public:
    [[nodiscard]] static WatermarkStamp fromAnnotation(const contracts::AnnotationPrimitive& watermark);
    [[nodiscard]] bool isEmpty() const noexcept { return tile_.isNull(); }
    void paint(QPainter& painter, const QRectF& area) const;

private:
    QImage tile_;
    double angle_ = 315.0;
    int position_ = 0;
};

}  // namespace swooframe::ui
