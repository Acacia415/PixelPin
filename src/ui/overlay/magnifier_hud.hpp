#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QWidget>

#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/i_capture_backend.hpp"
#include "swooframe/contracts/settings_data.hpp"

namespace swooframe::ui {

class CaptureSession;
class OverlayScreenWidget;

namespace MagnifierContent {
inline constexpr int Grid = 1;
inline constexpr int Cross = 2;
inline constexpr int Center = 4;
inline constexpr int SelectionBorder = 8;
inline constexpr int SelectionHandles = 16;
inline constexpr int Annotations = 32;
inline constexpr int AnnotationGuides = 64;
inline constexpr int Coordinates = 128;
inline constexpr int SceneLayers = SelectionBorder | SelectionHandles | Annotations | AnnotationGuides;
}  // namespace MagnifierContent

struct ColorFormatSpec {
    QString name;
    QString formatTemplate;
    bool enabled = false;

    bool operator==(const ColorFormatSpec&) const = default;
};

struct MagnifierOptions {
    QString colorFormat = QStringLiteral("RGB");
    bool relativeCoordinates = false;
    int content = 239;
    int power = 11;
    bool showShortcutTips = true;
    QString gridColor = QStringLiteral("#80808080");
    bool smoothZoom = false;
    std::vector<ColorFormatSpec> formats;

    [[nodiscard]] static MagnifierOptions fromSettings(const contracts::SettingsData& settings);
    bool operator==(const MagnifierOptions&) const = default;
};

struct MagnifierCoordinateInfo {
    contracts::PixelPoint displayPoint;
    bool isRelative = false;
    bool relativeAvailable = false;
};

[[nodiscard]] const std::vector<ColorFormatSpec>& defaultMagnifierColorFormats();
[[nodiscard]] std::vector<ColorFormatSpec> parseMagnifierColorFormats(const QString& jsonValue);
[[nodiscard]] ColorFormatSpec nextEnabledColorFormat(
    const QString& currentName, const std::vector<ColorFormatSpec>& formats);

[[nodiscard]] QString formatMagnifierColorValue(
    const QColor& rgb,
    const QString& formatOrTemplate,
    contracts::PixelPoint cursor,
    const std::optional<contracts::PixelRect>& selection,
    const std::vector<ColorFormatSpec>& formats);

[[nodiscard]] bool canUseRelativeCoordinates(
    const std::optional<contracts::PixelRect>& selection,
    const std::optional<contracts::PixelRect>& screenPhysical = std::nullopt) noexcept;

[[nodiscard]] MagnifierCoordinateInfo computeMagnifierCoordinates(
    contracts::PixelPoint cursor,
    const std::optional<contracts::PixelRect>& selection,
    const std::optional<contracts::PixelRect>& screenPhysical,
    bool relativeEnabled) noexcept;

[[nodiscard]] QString formatMagnifierCoordinateText(contracts::PixelPoint pt);
[[nodiscard]] std::pair<int, int> magnifierGridDimensions(int power) noexcept;
[[nodiscard]] QStringList magnifierShortcutHints(const MagnifierOptions& options, bool relativeAvailable);
[[nodiscard]] QSize magnifierPanelDimensions(bool relativeAvailable, const MagnifierOptions& options);

[[nodiscard]] QPoint computeMagnifierLocalPosition(
    const QPointF& cursorLocal,
    const QSize& panelSize,
    const QSize& screenSize,
    const std::optional<contracts::PixelRect>& avoidRect = std::nullopt) noexcept;

class MagnifierHud final : public QWidget {
    Q_OBJECT

public:
    explicit MagnifierHud(OverlayScreenWidget* overlayOwner);

    [[nodiscard]] QColor sampleCenterColor() const;
    [[nodiscard]] static QImage samplePhysicalPatch(
        const contracts::CaptureSnapshot& snapshot,
        contracts::PixelPoint center,
        int columns,
        int rows);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    [[nodiscard]] QImage buildScenePatch(int columns, int rows) const;

    OverlayScreenWidget* overlay_ = nullptr;
    QFont valueFont_;
    QFontMetricsF valueMetrics_;
    QFont hintFont_;
};

}  // namespace swooframe::ui
