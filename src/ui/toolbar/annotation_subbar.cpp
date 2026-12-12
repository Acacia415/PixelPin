#include "ui/toolbar/annotation_subbar.hpp"

#include <algorithm>
#include <cmath>

#include <QComboBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLayout>
#include <QPainter>
#include <QPen>
#include <QSignalBlocker>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/modern_color_picker.hpp"
#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

namespace {

constexpr std::array<int, 3> kStrokeWidthPresets{2, 4, 7};
constexpr std::array<int, 17> kTextSizePresets{12, 14, 16, 18, 20, 22, 24, 28, 32, 36, 42, 48, 56, 64, 72, 96, 120};
constexpr std::array<const char*, 8> kPresetColors{
    "#ff3b30", "#ff9500", "#ffcc00", "#34c759", "#1677ff", "#af52de", "#ffffff", "#1f2329"};

QString subbarComboStylesheet() {
    ensureFoundationIconsInitialized();
    return QStringLiteral(R"(
        QComboBox { background:#ffffff; color:#303133; border:1px solid #e5e7eb; border-radius:5px; padding:1px 18px 1px 7px; font-size:12px; }
        QComboBox:hover { background:#f8fbff; border-color:#bfd7ff; }
        QComboBox::drop-down { subcontrol-origin:padding; subcontrol-position:top right; width:16px; border:0; }
        QComboBox::down-arrow { image:url(":/pixelpin/ui/icons/spin-down.svg"); width:8px; height:5px; }
        QComboBox QAbstractItemView { background:#ffffff; color:#303133; border:1px solid #dcdfe6; border-radius:5px;
            selection-background-color:#e8f2ff; selection-color:#1677ff; outline:0; padding:2px; }
    )");
}

}  // namespace

SubPillButton::SubPillButton(const QString& label, QWidget* parent, bool checkablePill)
    : QAbstractButton(parent), label_(label), checkablePill_(checkablePill) {
    setText(label_);
    setAccessibleName(label_);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setIconScale(1.0);
}

void SubPillButton::setIconScale(double scale) {
    scale_ = std::clamp(scale, 0.7, 1.5);
    setFont(labelFont(std::max(8.0, std::round(9.0 * scale_))));
    const int w = std::max(static_cast<int>(std::lround(38.0 * scale_)),
                           fontMetrics().horizontalAdvance(label_) + static_cast<int>(std::lround(14.0 * scale_)));
    setFixedSize(w, static_cast<int>(std::lround(24.0 * scale_)));
    update();
}

void SubPillButton::setSelectedState(bool selected) {
    if (selected_ != selected) {
        selected_ = selected;
        update();
    }
}

void SubPillButton::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QColor fg;
    if (checkablePill_ && selected_) {
        painter.setPen(QPen(QColor(QStringLiteral("#bfd7ff")), 1.0));
        painter.setBrush(QColor(QStringLiteral("#e8f2ff")));
        fg = QColor(QLatin1StringView(kToolbarAccentBlueHex));
    } else {
        painter.setPen(QPen(QColor(QStringLiteral("#e5e7eb")), 1.0));
        painter.setBrush(QColor(underMouse() ? QStringLiteral("#f3f4f6") : QStringLiteral("#ffffff")));
        fg = QColor(QStringLiteral("#303133"));
    }
    painter.drawRoundedRect(r, 5.0, 5.0);
    painter.setFont(font());
    painter.setPen(fg);
    painter.drawText(r, Qt::AlignCenter, label_);
}

SizeDotButton::SizeDotButton(int index, double dotRadius, const QString& tip, QWidget* parent)
    : QAbstractButton(parent), index_(index), dotRadius_(dotRadius) {
    setToolTip(tip);
    setAccessibleName(tip);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setFixedSize(24, 24);
}

void SizeDotButton::setIconScale(double scale) {
    scale_ = std::clamp(scale, 0.7, 1.5);
    const int side = static_cast<int>(std::lround(24.0 * scale_));
    setFixedSize(side, side);
    update();
}

void SizeDotButton::setSelectedState(bool selected) {
    if (selected_ != selected) { selected_ = selected; update(); }
}

void SizeDotButton::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (selected_) {
        painter.setPen(QPen(QColor(QStringLiteral("#bfd7ff")), 1.0));
        painter.setBrush(QColor(QStringLiteral("#e8f2ff")));
        painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 5.0, 5.0);
    } else if (underMouse()) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#f2f3f5")));
        painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 5.0, 5.0);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(selected_ ? QColor{QLatin1StringView(kToolbarAccentBlueHex)} : QColor(QStringLiteral("#595959")));
    const qreal r = dotRadius_ * scale_;
    painter.drawEllipse(QPointF(width() * 0.5, height() * 0.5), r, r);
}

ColorSwatchButton::ColorSwatchButton(const QColor& color, QWidget* parent, bool isCustomTrigger)
    : QAbstractButton(parent), color_(color), isCustomTrigger_(isCustomTrigger) {
    setToolTip(isCustomTrigger_ ? QStringLiteral("自定义颜色…") : QStringLiteral("颜色 %1").arg(color_.name()));
    setAccessibleName(toolTip());
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setFixedSize(22, 24);
}

void ColorSwatchButton::setSwatchColor(const QColor& color) {
    if (color.isValid() && color_ != color) { color_ = color; update(); }
}

void ColorSwatchButton::setIconScale(double scale) {
    scale_ = std::clamp(scale, 0.7, 1.5);
    setFixedSize(static_cast<int>(std::lround(22.0 * scale_)), static_cast<int>(std::lround(24.0 * scale_)));
    update();
}

void ColorSwatchButton::setSelectedState(bool selected) {
    if (selected_ != selected) { selected_ = selected; update(); }
}

void ColorSwatchButton::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QPointF c(width() * 0.5, height() * 0.5);
    if (selected_) {
        painter.setPen(QPen(QColor{QLatin1StringView(kToolbarAccentBlueHex)}, 1.6));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(c, 9.2 * scale_, 9.2 * scale_);
    }
    const QColor border = (color_.lightnessF() > 0.85f) ? QColor(QStringLiteral("#c0c4cc")) : color_.darker(115);
    painter.setPen(QPen(border, 1.0));
    painter.setBrush(color_);
    painter.drawEllipse(c, 6.6 * scale_, 6.6 * scale_);
    if (isCustomTrigger_) {
        painter.setPen(QPen(color_.lightnessF() > 0.55f ? Qt::black : Qt::white, 1.2));
        painter.drawLine(QPointF(c.x() - 2.6, c.y()), QPointF(c.x() + 2.6, c.y()));
        painter.drawLine(QPointF(c.x(), c.y() - 2.6), QPointF(c.x(), c.y() + 2.6));
    }
}

AnnotationSubBar::AnnotationSubBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("annotationSubBar"));
    setFocusPolicy(Qt::NoFocus);
    setFixedHeight(36);

    layout_ = new QHBoxLayout(this);
    layout_->setContentsMargins(8, 6, 8, 6);
    layout_->setSpacing(4);
    layout_->setSizeConstraint(QLayout::SetFixedSize);

    btnRect_ = new SubPillButton(QStringLiteral("矩形"), this);
    btnEllipse_ = new SubPillButton(QStringLiteral("椭圆"), this);
    btnFill_ = new SubPillButton(QStringLiteral("实心"), this);
    btnPencil_ = new SubPillButton(QStringLiteral("画笔"), this);
    btnMarker_ = new SubPillButton(QStringLiteral("荧光笔"), this);
    btnArrow_ = new SubPillButton(QStringLiteral("箭头"), this);
    btnLine_ = new SubPillButton(QStringLiteral("直线"), this);
    btnPolyline_ = new SubPillButton(QStringLiteral("折线"), this);
    btnPixelate_ = new SubPillButton(QStringLiteral("像素格"), this);
    btnBlur_ = new SubPillButton(QStringLiteral("模糊"), this);
    btnAutoMosaic_ = new SubPillButton(QStringLiteral("自动"), this);
    btnSpotlight_ = new SubPillButton(QStringLiteral("聚光灯"), this);
    btnMagnify_ = new SubPillButton(QStringLiteral("局部放大"), this);
    btnTextBold_ = new SubPillButton(QStringLiteral("B"), this);
    btnTextBold_->setToolTip(QStringLiteral("粗体"));
    btnTextItalic_ = new SubPillButton(QStringLiteral("I"), this);
    btnTextItalic_->setToolTip(QStringLiteral("斜体"));
    btnTextOutline_ = new SubPillButton(QStringLiteral("描边"), this);
    btnTextBackground_ = new SubPillButton(QStringLiteral("底框"), this);
    btnTextBackground_->setToolTip(QStringLiteral("半透明圆角文字底框"));
    buildEraserControls();
    btnClear_ = new SubPillButton(QStringLiteral("清空标注"), this, false);

    for (auto* b : {btnRect_, btnEllipse_, btnFill_, btnPencil_, btnMarker_, btnArrow_, btnLine_,
                    btnPolyline_, btnPixelate_, btnBlur_, btnAutoMosaic_, btnSpotlight_, btnMagnify_,
                    btnTextBold_, btnTextItalic_, btnTextOutline_, btnTextBackground_, eraserBrush_, eraserRect_, btnClear_}) {
        layout_->addWidget(b);
    }

    buildAutomaticMosaicControls();
    buildWatermarkControls();
    const QString comboQss = subbarComboStylesheet();
    buildSpotlightControls(comboQss);
    comboTextFont_ = new QComboBox(this);
    comboTextFont_->setObjectName(QStringLiteral("textAnnotationFontCombo"));
    comboTextFont_->setFocusPolicy(Qt::NoFocus);
    comboTextFont_->setStyleSheet(comboQss);
    comboTextFont_->setFixedSize(136, 24);
    QStringList fonts{QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Segoe UI"), QStringLiteral("Consolas"), QStringLiteral("Arial")};
    for (const QString& fam : QFontDatabase::families()) {
        if (!fonts.contains(fam)) fonts.push_back(fam);
    }
    for (const QString& fam : fonts) comboTextFont_->addItem(fam, fam);
    layout_->insertWidget(layout_->indexOf(btnTextBold_), comboTextFont_);

    comboTextSize_ = new QComboBox(this);
    comboTextSize_->setObjectName(QStringLiteral("textAnnotationSizeCombo"));
    comboTextSize_->setFocusPolicy(Qt::NoFocus);
    comboTextSize_->setStyleSheet(comboQss);
    comboTextSize_->setToolTip(QStringLiteral("文字大小（点击展开选择，画布滚轮亦可微调）"));
    comboTextSize_->setFixedSize(68, 24);
    for (int sz : kTextSizePresets) comboTextSize_->addItem(QString::number(sz), sz);
    layout_->insertWidget(layout_->indexOf(btnTextBold_), comboTextSize_);

    constexpr std::array<std::pair<double, const char*>, 3> kDots{{{2.2, "细"}, {3.6, "中"}, {5.2, "粗"}}};
    for (int i = 0; i < 3; ++i) {
        sizeDots_[static_cast<std::size_t>(i)] = new SizeDotButton(i, kDots[static_cast<std::size_t>(i)].first, QString::fromUtf8(kDots[static_cast<std::size_t>(i)].second), this);
        layout_->addWidget(sizeDots_[static_cast<std::size_t>(i)]);
        connect(sizeDots_[static_cast<std::size_t>(i)], &QAbstractButton::clicked, this, [this, i]() {
            auto next = style_;
            next.sizeIndex = i;
            next.coreStyle.strokeWidth = kStrokeWidthPresets[static_cast<std::size_t>(i)];
            next.coreStyle.effectStrength = std::array{8, 14, 22}[static_cast<std::size_t>(i)];
            emitUpdatedStyle(next);
        });
    }

    for (const char* hex : kPresetColors) {
        auto* sw = new ColorSwatchButton(QColor(QString::fromLatin1(hex)), this, false);
        swatches_.push_back(sw);
        layout_->addWidget(sw);
        connect(sw, &QAbstractButton::clicked, this, [this, sw]() { setToolbarColor(sw->swatchColor()); });
    }
    customSwatch_ = new ColorSwatchButton(QColor(QStringLiteral("#3388ff")), this, true);
    layout_->addWidget(customSwatch_);
    connect(customSwatch_, &QAbstractButton::clicked, this, &AnnotationSubBar::openCustomColorPicker);

    connect(btnRect_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.geometryKind = contracts::AnnotationKind::Rectangle; emitUpdatedStyle(n); });
    connect(btnEllipse_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.geometryKind = contracts::AnnotationKind::Ellipse; emitUpdatedStyle(n); });
    connect(btnFill_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.coreStyle.filled = !n.coreStyle.filled; emitUpdatedStyle(n); });
    connect(btnPencil_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.pencilKind = contracts::AnnotationKind::Brush; emitUpdatedStyle(n); });
    connect(btnMarker_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.pencilKind = contracts::AnnotationKind::Highlighter; emitUpdatedStyle(n); });
    connect(btnArrow_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.arrowKind = contracts::AnnotationKind::Arrow; emitUpdatedStyle(n); });
    connect(btnLine_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.arrowKind = contracts::AnnotationKind::Line; emitUpdatedStyle(n); });
    connect(btnPolyline_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.arrowKind = contracts::AnnotationKind::Polyline; emitUpdatedStyle(n); });

    connect(btnSpotlight_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.spotlightKind = contracts::AnnotationKind::Spotlight; emitUpdatedStyle(n); });
    connect(btnMagnify_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.spotlightKind = contracts::AnnotationKind::MagnifierLens; emitUpdatedStyle(n); });
    const auto bindTextToggle = [&](SubPillButton* button, bool contracts::AnnotationStyle::*field) {
        connect(button, &QAbstractButton::clicked, this, [this, field]() {
            auto next = style_;
            next.coreStyle.*field = !(next.coreStyle.*field);
            emitUpdatedStyle(next);
        });
    };
    bindTextToggle(btnTextBold_, &contracts::AnnotationStyle::textBold);
    bindTextToggle(btnTextItalic_, &contracts::AnnotationStyle::textItalic);
    bindTextToggle(btnTextBackground_, &contracts::AnnotationStyle::textBackground);
    connect(btnTextOutline_, &QAbstractButton::clicked, this, [this]() { auto n = style_; n.coreStyle.featheredOutline = !n.coreStyle.featheredOutline; emitUpdatedStyle(n); });
    connect(btnClear_, &QAbstractButton::clicked, this, &AnnotationSubBar::clearAnnotationsRequested);

    connect(comboTextFont_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx >= 0) { auto n = style_; n.coreStyle.fontFamily = comboTextFont_->itemData(idx).toString().toStdString(); emitUpdatedStyle(n); }
    });
    connect(comboTextSize_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx >= 0) { auto n = style_; n.coreStyle.fontSize = comboTextSize_->itemData(idx).toInt(); emitUpdatedStyle(n); }
    });
}

void AnnotationSubBar::setGlassEffect(const QString& effect) { effect_ = effect; update(); }
void AnnotationSubBar::setBackdropImage(const QImage& backdrop) { backdrop_ = backdrop; update(); }

void AnnotationSubBar::setIconScale(double scale) {
    scale_ = std::clamp(scale, 0.7, 1.5);
    setFixedHeight(static_cast<int>(std::lround(36.0 * scale_)));
    for (auto* b : {btnRect_, btnEllipse_, btnFill_, btnPencil_, btnMarker_, btnArrow_, btnLine_,
                    btnPolyline_, btnPixelate_, btnBlur_, btnAutoMosaic_, btnSpotlight_, btnMagnify_,
                    btnTextBold_, btnTextItalic_, btnTextOutline_, btnTextBackground_, eraserBrush_, eraserRect_, btnClear_}) {
        b->setIconScale(scale_);
    }
    for (auto* b : {btnSmartErase_, mosaicRect_, mosaicEllipse_, mosaicBrush_}) b->setIconScale(scale_);
    btnMosaicSync_->setIconScale(scale_);
    scaleSpotlightControls();
    for (auto* b : {btnPlainText_, btnWatermark_, btnWatermarkText_, btnWatermarkStyle_, btnWatermarkOutline_})
        b->setIconScale(scale_);
    for (auto* d : sizeDots_) d->setIconScale(scale_);
    for (auto* sw : swatches_) sw->setIconScale(scale_);
    customSwatch_->setIconScale(scale_);
    comboTextFont_->setFixedSize(static_cast<int>(std::lround(136.0 * scale_)), static_cast<int>(std::lround(24.0 * scale_)));
    comboTextSize_->setFixedSize(static_cast<int>(std::lround(68.0 * scale_)), static_cast<int>(std::lround(24.0 * scale_)));
    adjustSize();
    update();
}

void AnnotationSubBar::syncState(const QString& activeSlot, const ToolbarUiStyle& style) {
    activeSlot_ = activeSlot;
    style_ = style;

    const bool isGeom = (activeSlot == QStringLiteral("geometry"));
    const bool isPencil = (activeSlot == QStringLiteral("pencil"));
    const bool isArrow = (activeSlot == QStringLiteral("arrow"));
    const bool isText = (activeSlot == QStringLiteral("text"));
    const bool isMosaic = (activeSlot == QStringLiteral("mosaic"));
    const bool isEraser = (activeSlot == QStringLiteral("eraser"));
    const bool isSpot = (activeSlot == QStringLiteral("spotlight"));
    const bool showSizeDots = isGeom || isPencil || isArrow || (isMosaic && !style_.automaticMosaic && style_.mosaicKind != contracts::AnnotationKind::SmartErase) || (isEraser && !style_.eraserRectangle);
    const bool showColors = isGeom || isPencil || isArrow || isText || (activeSlot == QStringLiteral("serial"));

    btnRect_->setVisible(isGeom); btnRect_->setSelectedState(style_.geometryKind == contracts::AnnotationKind::Rectangle);
    btnEllipse_->setVisible(isGeom); btnEllipse_->setSelectedState(style_.geometryKind == contracts::AnnotationKind::Ellipse);
    btnFill_->setVisible(isGeom); btnFill_->setSelectedState(style_.coreStyle.filled);
    btnPencil_->setVisible(isPencil); btnPencil_->setSelectedState(style_.pencilKind == contracts::AnnotationKind::Brush);
    btnMarker_->setVisible(isPencil); btnMarker_->setSelectedState(style_.pencilKind == contracts::AnnotationKind::Highlighter);
    btnArrow_->setVisible(isArrow); btnArrow_->setSelectedState(style_.arrowKind == contracts::AnnotationKind::Arrow);
    btnLine_->setVisible(isArrow); btnLine_->setSelectedState(style_.arrowKind == contracts::AnnotationKind::Line);
    btnPolyline_->setVisible(isArrow); btnPolyline_->setSelectedState(style_.arrowKind == contracts::AnnotationKind::Polyline);
    syncAutomaticMosaicControls(isMosaic);
    syncSpotlightControls(isSpot);
    const bool plain = isText && !style_.watermarkMode;
    syncWatermarkControls(isText);
    btnTextBold_->setVisible(plain); btnTextBold_->setSelectedState(style_.coreStyle.textBold);
    btnTextItalic_->setVisible(plain); btnTextItalic_->setSelectedState(style_.coreStyle.textItalic);
    btnTextOutline_->setVisible(plain); btnTextOutline_->setSelectedState(style_.coreStyle.featheredOutline);
    btnTextBackground_->setVisible(plain); btnTextBackground_->setSelectedState(style_.coreStyle.textBackground);
    syncEraserControls(isEraser);
    comboTextFont_->setVisible(plain);
    comboTextSize_->setVisible(plain);

    if (plain) {
        const QSignalBlocker bf(comboTextFont_), bs(comboTextSize_);
        const int fIdx = comboTextFont_->findData(QString::fromStdString(style_.coreStyle.fontFamily));
        if (fIdx >= 0) comboTextFont_->setCurrentIndex(fIdx);
        int sIdx = comboTextSize_->findData(style_.coreStyle.fontSize);
        if (sIdx < 0) {
            comboTextSize_->addItem(QString::number(style_.coreStyle.fontSize), style_.coreStyle.fontSize);
            sIdx = comboTextSize_->count() - 1;
        }
        comboTextSize_->setCurrentIndex(sIdx);
    }

    for (int i = 0; i < 3; ++i) {
        sizeDots_[static_cast<std::size_t>(i)]->setVisible(showSizeDots);
        sizeDots_[static_cast<std::size_t>(i)]->setSelectedState(style_.sizeIndex == i);
    }

    const QColor activeColor = isText && style_.watermarkMode ? style_.watermark.color : style_.qStrokeColor();
    bool matchedPreset = false;
    for (auto* sw : swatches_) {
        sw->setVisible(showColors);
        const bool match = (sw->swatchColor().rgb() == activeColor.rgb());
        sw->setSelectedState(match);
        matchedPreset = matchedPreset || match;
    }
    customSwatch_->setVisible(showColors);
    if (!matchedPreset) customSwatch_->setSwatchColor(activeColor);
    customSwatch_->setSelectedState(!matchedPreset);

    layout_->activate();
    adjustSize();
    update();
}

void AnnotationSubBar::emitUpdatedStyle(const ToolbarUiStyle& next) {
    if (next != style_) {
        syncState(activeSlot_, next);
        emit styleChanged(style_);
    }
}

void AnnotationSubBar::openCustomColorPicker() {
    const auto color = activeSlot_ == QStringLiteral("text") && style_.watermarkMode ? style_.watermark.color : style_.qStrokeColor();
    ModernColorPickerDialog dlg(color, window(), effect_);
    if (dlg.exec() == QDialog::Accepted) setToolbarColor(dlg.selectedColor());
}

void AnnotationSubBar::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const QRect srcRect = parentWidget() ? geometry().translated(parentWidget()->pos()) : rect();
    paintFrostedOverlayPanel(painter, backdrop_, srcRect, QRectF(rect()), effect_, 8.0, false);
}

}  // namespace pixelpin::ui
