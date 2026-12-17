#pragma once

#include <optional>

#include <QColor>
#include <QDialog>
#include <QFrame>
#include <QImage>
#include <QRectF>
#include <QString>

#include "ui/foundation/ui_theme_tokens.hpp"

class QPainter;
class QWidget;

namespace swooframe::ui {

[[nodiscard]] bool isFrostedGlassEffect(const QString& effect) noexcept;

[[nodiscard]] bool isEffectiveAppDark(std::optional<bool> explicitDark = std::nullopt) noexcept;

[[nodiscard]] int queryWindowsBuildNumber() noexcept;

[[nodiscard]] QString buildGlassStylesheet(
    const QColor& accentColor = {},
    std::optional<bool> dark = std::nullopt,
    const QString& effect = QStringLiteral("liquid"));

void paintGlassSurface(
    QPainter& painter,
    const QRectF& rect,
    GlassSurfaceRole role,
    const QString& effect = QStringLiteral("liquid"),
    qreal radius = 12.0,
    std::optional<bool> dark = std::nullopt,
    const QColor& accentColor = {});

void paintGlass(
    QPainter& painter,
    const QRectF& rect,
    const QString& effect = QStringLiteral("liquid"),
    qreal radius = 16.0,
    bool card = false,
    std::optional<bool> dark = std::nullopt);

[[nodiscard]] QImage blurImagePatch(const QImage& srcPatch);

void paintFrostedOverlayPanel(
    QPainter& painter,
    const QImage& backdropImage,
    const QRect& sourceRect,
    const QRectF& localRect,
    const QString& effect = QStringLiteral("liquid"),
    qreal radius = 9.0,
    std::optional<bool> dark = std::nullopt);

bool applyNativeBackdrop(
    QWidget* widget,
    const QString& effect,
    std::optional<bool> dark = std::nullopt,
    bool themedCaption = false);

class GlassDialog : public QDialog {
    Q_OBJECT

public:
    explicit GlassDialog(
        QWidget* parent = nullptr,
        QString effect = QStringLiteral("liquid"),
        QColor accentColor = {},
        std::optional<bool> dark = std::nullopt,
        bool manageRootStylesheet = true);

    void setGlassEffect(const QString& effect);
    void setGlassAppearance(const QString& effect, const QColor& accent, std::optional<bool> dark);
    [[nodiscard]] const QString& glassEffect() const noexcept { return effect_; }
    [[nodiscard]] const QColor& glassAccentColor() const noexcept { return accentColor_; }
    [[nodiscard]] std::optional<bool> explicitDark() const noexcept { return dark_; }
    [[nodiscard]] bool isNativeBackdropEnabled() const noexcept { return nativeBackdropEnabled_; }

    void setThemedCaption(bool enabled) noexcept { themedCaption_ = enabled; }
    void enableGlassWindowFrame(QWidget* captionBar, bool resizable = true);
    [[nodiscard]] bool hasGlassWindowFrame() const noexcept { return captionBar_ != nullptr; }
    [[nodiscard]] QWidget* glassCaptionBar() const noexcept { return captionBar_; }
    [[nodiscard]] bool usesDirectNativeGlass() const noexcept;
    [[nodiscard]] virtual qreal glassCornerRadius() const noexcept;

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
    virtual void onGlassAppearanceChanged() {}
    void refreshNativeBackdrop();

private:
    QString effect_;
    QColor accentColor_;
    std::optional<bool> dark_;
    bool themedCaption_ = false;
    bool nativeBackdropEnabled_ = false;
    bool resizableFrame_ = true;
    bool frameStyled_ = false;
    bool manageRootStylesheet_ = true;
    QWidget* captionBar_ = nullptr;
};

class GlassCard : public QFrame {
    Q_OBJECT

public:
    explicit GlassCard(
        QWidget* parent = nullptr,
        QString effect = QStringLiteral("liquid"),
        std::optional<bool> dark = std::nullopt);

    void setGlassEffect(const QString& effect);
    void setGlassAppearance(const QString& effect, std::optional<bool> dark);
    [[nodiscard]] const QString& glassEffect() const noexcept { return effect_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString effect_;
    std::optional<bool> dark_;
};

}  // namespace swooframe::ui
