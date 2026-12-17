#pragma once

#include <QColor>
#include <QIcon>
#include <QPoint>
#include <QString>
#include <QWidget>

class QLabel;
class QToolButton;

namespace swooframe::ui {

[[nodiscard]] bool needsGlassCaptionForPlatform(const QString& platformName, int osBuild) noexcept;
[[nodiscard]] bool needsGlassCaption() noexcept;
[[nodiscard]] int glassCaptionResizeBorder(qreal dpr) noexcept;
[[nodiscard]] QIcon buildGlassCaptionIcon(const QString& glyph, const QColor& color);
void showNativeWindowSystemMenu(QWidget* window, const QPoint& globalPos);
bool applyGlassFrameWindowStyle(QWidget* window, bool resizable) noexcept;
bool handleGlassFrameNativeEvent(
    QWidget* window, QWidget* captionBar, bool resizable,
    const QByteArray& eventType, void* message, qintptr* result);

class GlassCaptionBar final : public QWidget {
    Q_OBJECT

public:
    explicit GlassCaptionBar(QWidget* window, bool showMinMaxButtons = true);

    void syncMaximizeButton();
    void syncTheme();
    [[nodiscard]] bool showsMinMaxButtons() const noexcept { return showMinMaxButtons_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    void toggleMaximize();
    void updateCloseButtonIcon(bool hovered);

    QWidget* window_ = nullptr;
    QLabel* iconLabel_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    QToolButton* minimizeButton_ = nullptr;
    QToolButton* maximizeButton_ = nullptr;
    QToolButton* closeButton_ = nullptr;
    bool showMinMaxButtons_ = true;
    bool closeHovered_ = false;
};

}  // namespace swooframe::ui
