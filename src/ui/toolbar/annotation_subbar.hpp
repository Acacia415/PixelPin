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

namespace pixelpin::ui {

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
    explicit AnnotationSubBar(QWidget* parent = nullptr);

    void setGlassEffect(const QString& effect);
    void setBackdropImage(const QImage& backdrop);
    void setIconScale(double scale);
    void syncState(const QString& activeSlot, const ToolbarUiStyle& style);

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
    void paintEvent(QPaintEvent* event) override;

private:
    void emitUpdatedStyle(const ToolbarUiStyle& next);
    void buildAutomaticMosaicControls(const QString& comboStyle);
    void syncAutomaticMosaicControls(bool active);
    void scaleMosaicControls();
    void buildEraserControls();
    void syncEraserControls(bool active);
    void buildSpotlightControls(const QString& comboStyle);
    void syncSpotlightControls(bool active);
    void scaleSpotlightControls();
    void buildWatermarkControls(const QString& comboStyle);
    void syncWatermarkControls(bool active);
    void scaleWatermarkControls();
    void openWatermarkStyle();
    void setToolbarColor(const QColor& color);

    QString effect_ = QStringLiteral("liquid");
    QImage backdrop_;
    QString activeSlot_;
    ToolbarUiStyle style_{};
    double scale_ = 1.0;
    QHBoxLayout* layout_ = nullptr;

    SubPillButton* btnRect_ = nullptr;
    SubPillButton* btnEllipse_ = nullptr;
    SubPillButton* btnFill_ = nullptr;
    SubPillButton* btnPencil_ = nullptr;
    SubPillButton* btnMarker_ = nullptr;
    SubPillButton* btnArrow_ = nullptr;
    SubPillButton* btnLine_ = nullptr;
    SubPillButton* btnPolyline_ = nullptr;
    SubPillButton* btnPixelate_ = nullptr, *btnIndependentTiles_ = nullptr;
    SubPillButton* btnBlur_ = nullptr;
    SubPillButton* btnAutoMosaic_ = nullptr, *btnMosaicSync_ = nullptr, *btnSmartErase_ = nullptr;
    QComboBox* autoMosaicMode_ = nullptr;
    QSlider* mosaicStrength_ = nullptr;
    QSlider* manualMosaicStrength_ = nullptr;
    ToolbarDividerWidget* mosaicDivider_ = nullptr, *mosaicSyncDivider_ = nullptr;
    SubPillButton* mosaicRect_ = nullptr;
    SubPillButton* mosaicEllipse_ = nullptr;
    SubPillButton* mosaicBrush_ = nullptr;
    SubPillButton* btnSpotlight_ = nullptr;
    SubPillButton* btnMagnify_ = nullptr;
    SubPillButton* spotlightEllipse_ = nullptr;
    SubPillButton* spotlightRect_ = nullptr;
    SubPillButton* spotlightShadow_ = nullptr;
    SubPillButton* spotlightEraseMarks_ = nullptr;
    ToolbarDividerWidget* spotlightModeDivider_ = nullptr, *spotlightShapeDivider_ = nullptr;
    QComboBox* spotlightMagnification_ = nullptr;
    SubPillButton* btnTextBold_ = nullptr;
    SubPillButton* btnTextItalic_ = nullptr;
    SubPillButton* btnTextOutline_ = nullptr;
    SubPillButton* btnTextBackground_ = nullptr;
    SubPillButton *btnPlainText_ = nullptr, *btnWatermark_ = nullptr, *btnWatermarkText_ = nullptr,
                  *btnWatermarkStyle_ = nullptr, *btnWatermarkOutline_ = nullptr;
    QComboBox* watermarkPosition_ = nullptr;
    ToolbarDividerWidget* textModeDivider_ = nullptr;
    SubPillButton* eraserBrush_ = nullptr;
    SubPillButton* eraserRect_ = nullptr;
    ToolbarDividerWidget* eraserDivider_ = nullptr;
    SubPillButton* btnClear_ = nullptr;

    QComboBox* comboTextFont_ = nullptr;
    QComboBox* comboTextSize_ = nullptr;
    ToolbarDividerWidget* sizeDivider_ = nullptr;
    ToolbarDividerWidget* colorDivider_ = nullptr;
    std::array<SizeDotButton*, 3> sizeDots_{nullptr, nullptr, nullptr};
    std::vector<ColorSwatchButton*> swatches_;
};

}  // namespace pixelpin::ui
