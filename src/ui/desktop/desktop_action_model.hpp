#pragma once

#include <optional>
#include <utility>
#include <vector>

#include <QColor>
#include <QPoint>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QToolButton>

class QPainter;

namespace swooframe::ui {

struct DesktopActionSpec {
    QString key;
    QString label;
    bool available = true;
};

struct DesktopActionGroups {
    QStringList alwaysShow;
    QStringList more;
    QStringList alwaysHide;
};

struct FixedToolbarLayout {
    QSize size;
    QRect body;
    QRect grip;
    QRect logo;
    std::vector<QRect> buttons;
    QRect closeGlyph;
    QRect closeHit;
    QRect closeSensor;

    [[nodiscard]] QPoint moreAnchor(int index = -1) const;
};

struct MorePanelLayout {
    QSize size;
    std::vector<QRect> items;
    QRect adjust;
    QRect body;
    std::optional<int> dividerY;
};

[[nodiscard]] const std::vector<DesktopActionSpec>& standardDesktopActions();
[[nodiscard]] DesktopActionSpec findDesktopAction(const QString& key);

[[nodiscard]] DesktopActionGroups parseDesktopActionGroups(
    const QString& alwaysShowCsv,
    const QString& moreCsv,
    const QString& alwaysHideCsv);

[[nodiscard]] QPoint constrainToWorkArea(const QPoint& point, const QSize& size, const QRect& area) noexcept;
[[nodiscard]] QPoint constrainBallToWorkArea(const QPoint& point, const QRect& area) noexcept;
[[nodiscard]] QPoint popupDrawerPosition(const QRect& anchor, const QSize& popupSize, const QRect& area, int gap = 10) noexcept;

[[nodiscard]] std::optional<std::pair<QPoint, QString>> computeEdgeDockTarget(
    const QPoint& point, const QRect& area);

[[nodiscard]] FixedToolbarLayout computeFixedToolbarLayout(int buttonCount, int shadow = 20);
[[nodiscard]] MorePanelLayout computeMorePanelLayout(int itemCount, int adjustWidth);
[[nodiscard]] QPoint computeMorePanelPosition(
    const QPoint& anchor, const QSize& size, const QRect& area, const QRect& avoid = {}) noexcept;

[[nodiscard]] bool processMatchesHidePatterns(const QString& processPath, const QString& semicolonPatterns);

void drawDesktopSymbol(
    QPainter& painter,
    const QRectF& rect,
    const QString& key,
    const QColor& color = QColor(QStringLiteral("#454545")));

class DesktopActionButton final : public QToolButton {
    Q_OBJECT

public:
    explicit DesktopActionButton(const QString& key, QWidget* parent = nullptr, bool withLabel = false);

    [[nodiscard]] const QString& actionKey() const noexcept { return key_; }
    void setVisualOpacity(qreal opacity);
    [[nodiscard]] qreal visualOpacity() const noexcept { return visualOpacity_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString key_;
    bool withLabel_ = false;
    qreal visualOpacity_ = 1.0;
};

}  // namespace swooframe::ui
