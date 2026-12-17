#pragma once

#include <array>
#include <vector>

#include <QAbstractButton>
#include <QColor>
#include <QImage>
#include <QString>
#include <QWidget>

#include "ui/toolbar/vector_icon_atlas.hpp"

class QComboBox;
class QHBoxLayout;
class QSlider;

namespace swooframe::ui {

class ToolbarDividerWidget;

class SubPillButton final : public QAbstractButton {
    Q_OBJECT

public:
    explicit SubPillButton(const QString& label, QWidget* parent = nullptr, bool checkablePill = true);

    void setLabel(const QString& label);
    void setIconScale(double scale);
    void setSelectedState(bool selected);
    [[nodiscard]] bool isSelectedState() const noexcept { return selected_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString label_;
    double scale_ = 1.0;
    bool selected_ = false;
    bool checkablePill_ = true;
    bool sizedOnce_ = false;
};

class SizeDotButton final : public QAbstractButton {
    Q_OBJECT

public:
    SizeDotButton(int index, double dotRadius, const QString& tip, QWidget* parent = nullptr);

    [[nodiscard]] int sizeIndex() const noexcept { return index_; }
    void setIconScale(double scale);
    void setSelectedState(bool selected);
    [[nodiscard]] bool isSelectedState() const noexcept { return selected_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int index_ = 0;
    double dotRadius_ = 3.0;
    double scale_ = 1.0;
    bool selected_ = false;
};

class ColorSwatchButton final : public QAbstractButton {
    Q_OBJECT

public:
    explicit ColorSwatchButton(const QColor& color, QWidget* parent = nullptr);

    [[nodiscard]] QColor swatchColor() const noexcept { return color_; }
    void setIconScale(double scale);
    void setSelectedState(bool selected);
    [[nodiscard]] bool isSelectedState() const noexcept { return selected_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QColor color_;
    double scale_ = 1.0;
    bool selected_ = false;
};

class AnnotationSubBar final : public QWidget {
    Q_OBJECT

public:
    explicit AnnotationSubBar(QWidget* parent = nullptr, const QString& glassEffect = QStringLiteral("liquid"));

    void setGlassEffect(const QString& effect);
    void setBackdropImage(const QImage& backdrop);
    void setIconScale(double scale);
    void syncState(const QString& activeSlot, const ToolbarUiStyle& style);
    void refreshThemeStyles();

    [[nodiscard]] const QString& activeSlot() const noexcept { return activeSlot_; }
    [[nodiscard]] const ToolbarUiStyle& uiStyle() const noexcept { return style_; }
    [[nodiscard]] QComboBox* fontSizeCombo() const noexcept { return comboTextSize_; }
    [[nodiscard]] QComboBox* fontFamilyCombo() const noexcept { return comboTextFont_; }
    [[nodiscard]] const std::array<SizeDotButton*, 3>& sizeDotButtons() const noexcept { return sizeDots_; }
    [[nodiscard]] const std::vector<ColorSwatchButton*>& colorSwatches() const noexcept { return swatches_; }
    [[nodiscard]] SubPillButton* clearButton() const noexcept { return btnClear_; }

signals:
    void styleChanged(const ToolbarUiStyle& updated);
    void clearAnnotationsRequested();

protected:
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    void ensureFontFamiliesLoaded();
    void ensureControlStyles(bool activeOnly);
    void emitUpdatedStyle(const ToolbarUiStyle& next);
    void buildAutomaticMosaicControls();
    void syncAutomaticMosaicControls(bool active);
    void scaleMosaicControls();
    void buildEraserControls();
    void syncEraserControls(bool active);
    void buildSpotlightControls();
    void syncSpotlightControls(bool active);
    void scaleSpotlightControls();
    void buildWatermarkControls();
    void syncWatermarkControls(bool active);
    void scaleWatermarkControls();
    void openWatermarkStyle();
    void setToolbarColor(const QColor& color);

    QString effect_ = QStringLiteral("liquid");
    QString themeStyleKey_;
    bool fontFamiliesLoaded_ = false;
    bool hasStyledControls_ = false;
    QImage backdrop_;
    QString activeSlot_;
    ToolbarUiStyle style_{};
    double scale_ = 1.0;
    QHBoxLayout* layout_ = nullptr;

    SubPillButton *btnRect_ = nullptr, *btnEllipse_ = nullptr, *btnFill_ = nullptr;
    SubPillButton *btnPencil_ = nullptr, *btnMarker_ = nullptr;
    SubPillButton *btnArrow_ = nullptr, *btnLine_ = nullptr, *btnPolyline_ = nullptr;
    SubPillButton *btnPixelate_ = nullptr, *btnIndependentTiles_ = nullptr, *btnBlur_ = nullptr;
    SubPillButton *btnAutoMosaic_ = nullptr, *btnMosaicSync_ = nullptr, *btnSmartErase_ = nullptr;
    QComboBox* autoMosaicMode_ = nullptr;
    QSlider *mosaicStrength_ = nullptr, *manualMosaicStrength_ = nullptr;
    ToolbarDividerWidget *mosaicDivider_ = nullptr, *mosaicSyncDivider_ = nullptr;
    SubPillButton *mosaicRect_ = nullptr, *mosaicEllipse_ = nullptr, *mosaicBrush_ = nullptr;
    SubPillButton *btnSpotlight_ = nullptr, *btnMagnify_ = nullptr;
    SubPillButton *spotlightEllipse_ = nullptr, *spotlightRect_ = nullptr, *spotlightShadow_ = nullptr, *spotlightEraseMarks_ = nullptr;
    ToolbarDividerWidget *spotlightModeDivider_ = nullptr, *spotlightShapeDivider_ = nullptr;
    QComboBox* spotlightMagnification_ = nullptr;
    SubPillButton *btnTextBold_ = nullptr, *btnTextItalic_ = nullptr, *btnTextOutline_ = nullptr, *btnTextBackground_ = nullptr;
    SubPillButton *btnPlainText_ = nullptr, *btnWatermark_ = nullptr, *btnWatermarkText_ = nullptr,
                  *btnWatermarkStyle_ = nullptr, *btnWatermarkOutline_ = nullptr;
    QComboBox* watermarkPosition_ = nullptr;
    ToolbarDividerWidget* textModeDivider_ = nullptr;
    SubPillButton *eraserBrush_ = nullptr, *eraserRect_ = nullptr, *btnClear_ = nullptr;
    ToolbarDividerWidget* eraserDivider_ = nullptr;

    QComboBox *comboTextFont_ = nullptr, *comboTextSize_ = nullptr;
    ToolbarDividerWidget *sizeDivider_ = nullptr, *colorDivider_ = nullptr;
    std::array<SizeDotButton*, 3> sizeDots_{nullptr, nullptr, nullptr};
    std::vector<ColorSwatchButton*> swatches_;
};

}  // namespace swooframe::ui
