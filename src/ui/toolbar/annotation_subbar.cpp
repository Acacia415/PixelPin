#include "ui/toolbar/annotation_subbar.hpp"

#include <algorithm>
#include <cmath>

#include <QAbstractItemView>
#include <QComboBox>
#include <QEvent>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLayout>
#include <QPainter>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"
#include "ui/toolbar/toolbar_fluent_style.hpp"
#include "ui/toolbar/toolbar_item_widgets.hpp"

namespace pixelpin::ui {

namespace {

constexpr std::array<int, 3> kStrokeWidthPresets{2, 4, 7};
constexpr std::array<int, 17> kTextSizePresets{12, 14, 16, 18, 20, 22, 24, 28, 32, 36, 42, 48, 56, 64, 72, 96, 120};
constexpr std::array<const char*, 6> kPresetColors{
    "#ef4444", "#f59e0b", "#22c55e", "#0ea5e9", "#3b82f6", "#ffffff"};

bool visibleFontName(const QString& family) {
    return std::any_of(family.cbegin(), family.cend(), [](QChar c) { return c.isPrint() && !c.isSpace(); });
}

class FontFamilyCombo final : public QComboBox {
public:
    explicit FontFamilyCombo(QWidget* parent) : QComboBox(parent) {
        setFixedHeight(24);
        connect(this, &QComboBox::currentTextChanged, this, &FontFamilyCombo::updateField);
    }

    void updateField() {
        const int textWidth = fontMetrics().horizontalAdvance(currentText());
        const int base = std::max(136, qRound(height() * 6.7));
        setFixedWidth(std::clamp(textWidth + 36, base, std::max(base, 280)));
        setToolTip(currentText().isEmpty() ? tr("文字字体") : tr("文字字体：%1").arg(currentText()));
    }

    void showPopup() override {
        auto* list = view();
        list->ensurePolished();
        const auto metrics = list->fontMetrics();
        int longest = 0;
        for (int i = 0; i < count(); ++i)
            longest = std::max(longest, metrics.horizontalAdvance(itemText(i)));
        const int scroll = list->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, list);
        const int room = screen() ? screen()->availableGeometry().width() - 16 : 640;
        list->setMinimumWidth(std::clamp(longest + scroll + 36, width(), std::max(width(), room)));
        QComboBox::showPopup();
    }
};

}  // namespace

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
    btnTextOutline_->setToolTip(QStringLiteral("原版默认白色羽化描边"));
    btnTextBackground_ = new SubPillButton(QStringLiteral("底框"), this);
    btnTextBackground_->setToolTip(QStringLiteral("半透明圆角文字底框"));
    buildEraserControls();
    btnClear_ = new SubPillButton(QStringLiteral("清空标注"), this, false);

    for (auto* b : {btnRect_, btnEllipse_, btnFill_, btnPencil_, btnMarker_, btnArrow_, btnLine_,
                    btnPolyline_, btnPixelate_, btnBlur_, btnAutoMosaic_, btnSpotlight_, btnMagnify_,
                    btnTextBold_, btnTextItalic_, btnTextOutline_, btnTextBackground_, eraserBrush_, eraserRect_, btnClear_}) {
        layout_->addWidget(b);
    }
    layout_->insertWidget(layout_->indexOf(btnClear_), eraserDivider_);

    const QString comboQss = subbarComboStylesheet(resolveWidgetSurfaceTokens(this, std::nullopt, effect_));
    buildAutomaticMosaicControls(comboQss);
    buildWatermarkControls(comboQss);
    buildSpotlightControls(comboQss);
    comboTextFont_ = new FontFamilyCombo(this);
    comboTextFont_->setObjectName(QStringLiteral("textAnnotationFontCombo"));
    comboTextFont_->setFocusPolicy(Qt::NoFocus);
    comboTextFont_->setStyleSheet(comboQss);
    QStringList fonts{QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Microsoft YaHei"),
                      QStringLiteral("SimHei"), QStringLiteral("SimSun"), QStringLiteral("KaiTi"),
                      QStringLiteral("Segoe UI"), QStringLiteral("Consolas"), QStringLiteral("Arial")};
    auto installedFonts = QFontDatabase::families();
    installedFonts.sort();
    for (const auto& entry : installedFonts) {
        const auto family = entry.trimmed();
        if (!visibleFontName(family) || fonts.contains(family)) continue;
        fonts.push_back(family);
    }
    for (const QString& fam : fonts) {
        comboTextFont_->addItem(fam, fam);
        comboTextFont_->setItemData(comboTextFont_->count() - 1, fam, Qt::ToolTipRole);
    }
    layout_->insertWidget(layout_->indexOf(btnTextBold_), comboTextFont_);

    comboTextSize_ = new QComboBox(this);
    comboTextSize_->setObjectName(QStringLiteral("textAnnotationSizeCombo"));
    comboTextSize_->setFocusPolicy(Qt::NoFocus);
    comboTextSize_->setStyleSheet(comboQss);
    comboTextSize_->setToolTip(QStringLiteral("文字大小（点击展开选择，画布滚轮亦可微调）"));
    comboTextSize_->setFixedSize(72, 24);
    for (int sz : kTextSizePresets) comboTextSize_->addItem(QString::number(sz), sz);
    layout_->insertWidget(layout_->indexOf(btnTextBold_), comboTextSize_);

    sizeDivider_ = new ToolbarDividerWidget(this, 24);
    layout_->addWidget(sizeDivider_);
    constexpr std::array<std::pair<double, const char*>, 3> kDots{{{2.5, "小号尺寸"}, {4.0, "中号尺寸"}, {5.6, "大号尺寸"}}};
    for (int i = 0; i < 3; ++i) {
        sizeDots_[static_cast<std::size_t>(i)] = new SizeDotButton(i, kDots[static_cast<std::size_t>(i)].first, QString::fromUtf8(kDots[static_cast<std::size_t>(i)].second), this);
        layout_->addWidget(sizeDots_[static_cast<std::size_t>(i)]);
        connect(sizeDots_[static_cast<std::size_t>(i)], &QAbstractButton::clicked, this, [this, i]() {
            auto next = style_;
            next.sizeIndex = i;
            next.coreStyle.strokeWidth = kStrokeWidthPresets[static_cast<std::size_t>(i)];
            emitUpdatedStyle(next);
        });
    }

    colorDivider_ = new ToolbarDividerWidget(this, 24);
    layout_->addWidget(colorDivider_);
    for (const char* hex : kPresetColors) {
        auto* sw = new ColorSwatchButton(QColor(QString::fromLatin1(hex)), this);
        swatches_.push_back(sw);
        layout_->addWidget(sw);
        connect(sw, &QAbstractButton::clicked, this, [this, sw]() { setToolbarColor(sw->swatchColor()); });
    }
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
    refreshThemeStyles();
}

void AnnotationSubBar::setGlassEffect(const QString& effect) {
    effect_ = effect;
    refreshThemeStyles();
    update();
}

void AnnotationSubBar::setBackdropImage(const QImage& backdrop) { backdrop_ = backdrop; update(); }

void AnnotationSubBar::refreshThemeStyles() {
    const auto tokens = resolveWidgetSurfaceTokens(this, std::nullopt, effect_);
    const QString key = QStringLiteral("%1|%2|%3|%4")
        .arg(tokens.dark ? 1 : 0)
        .arg(tokens.frosted ? 1 : 0)
        .arg(tokens.highContrast ? 1 : 0)
        .arg(tokens.accent.rgba(), 8, 16, QLatin1Char('0'));
    if (key == themeStyleKey_) return;
    themeStyleKey_ = key;
    const QString comboQss = subbarComboStylesheet(tokens);
    const QString sliderQss = subbarSliderStylesheet(tokens);
    for (auto* combo : {comboTextFont_, comboTextSize_, autoMosaicMode_, watermarkPosition_, spotlightMagnification_}) {
        if (combo) combo->setStyleSheet(comboQss);
    }
    for (auto* slider : {manualMosaicStrength_, mosaicStrength_}) {
        if (slider) slider->setStyleSheet(sliderQss);
    }
    update();
}

void AnnotationSubBar::setIconScale(double scale) {
    scale_ = std::clamp(scale, 0.7, 1.5);
    setFixedHeight(static_cast<int>(std::lround(36.0 * scale_)));
    const int marginX = qRound(8.0 * scale_), marginY = qRound(6.0 * scale_);
    layout_->setContentsMargins(marginX, marginY, marginX, marginY);
    layout_->setSpacing(std::max(2, qRound(4.0 * scale_)));
    for (auto* b : {btnRect_, btnEllipse_, btnFill_, btnPencil_, btnMarker_, btnArrow_, btnLine_,
                    btnPolyline_, btnPixelate_, btnBlur_, btnAutoMosaic_, btnSpotlight_, btnMagnify_,
                    btnTextBold_, btnTextItalic_, btnTextOutline_, btnTextBackground_, eraserBrush_, eraserRect_, btnClear_}) {
        b->setIconScale(scale_);
    }
    scaleMosaicControls();
    scaleSpotlightControls();
    scaleWatermarkControls();
    eraserDivider_->setIconScale(scale_);
    for (auto* d : sizeDots_) d->setIconScale(scale_);
    for (auto* sw : swatches_) sw->setIconScale(scale_);
    sizeDivider_->setIconScale(scale_);
    colorDivider_->setIconScale(scale_);
    const auto font = labelFont(std::max(8, qRound(9 * scale_)));
    comboTextFont_->setFont(font);
    comboTextSize_->setFont(font);
    comboTextFont_->setFixedHeight(qRound(24.0 * scale_));
    static_cast<FontFamilyCombo*>(comboTextFont_)->updateField();
    comboTextSize_->setFixedSize(static_cast<int>(std::lround(72.0 * scale_)), static_cast<int>(std::lround(24.0 * scale_)));
    adjustSize();
    update();
}

void AnnotationSubBar::syncState(const QString& activeSlot, const ToolbarUiStyle& style) {
    refreshThemeStyles();
    activeSlot_ = activeSlot;
    style_ = style;

    const bool isGeom = (activeSlot == QStringLiteral("geometry"));
    const bool isPencil = (activeSlot == QStringLiteral("pencil"));
    const bool isArrow = (activeSlot == QStringLiteral("arrow"));
    const bool isText = (activeSlot == QStringLiteral("text"));
    const bool isMosaic = (activeSlot == QStringLiteral("mosaic"));
    const bool isEraser = (activeSlot == QStringLiteral("eraser"));
    const bool isSpot = (activeSlot == QStringLiteral("spotlight"));
    const bool brushWidth = isMosaic && !style_.automaticMosaic && style_.coreStyle.mosaicShape == contracts::MosaicShape::Brush;
    const bool showSizeDots = !activeSlot.isEmpty() && !isText && (!isMosaic || brushWidth);
    const bool showColors = isGeom || isPencil || isArrow || isText || isSpot || activeSlot == QStringLiteral("serial");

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
        const auto family = QString::fromStdString(style_.coreStyle.fontFamily).trimmed();
        int fIdx = comboTextFont_->findData(family);
        if (fIdx < 0 && visibleFontName(family)) {
            comboTextFont_->insertItem(0, family, family);
            comboTextFont_->setItemData(0, family, Qt::ToolTipRole);
            fIdx = 0;
        }
        comboTextFont_->setCurrentIndex(std::max(0, fIdx));
        static_cast<FontFamilyCombo*>(comboTextFont_)->updateField();
        int sIdx = comboTextSize_->findData(style_.coreStyle.fontSize);
        if (sIdx < 0) {
            sIdx = 0;
            while (sIdx < comboTextSize_->count() && comboTextSize_->itemData(sIdx).toInt() < style_.coreStyle.fontSize) ++sIdx;
            comboTextSize_->insertItem(sIdx, QString::number(style_.coreStyle.fontSize), style_.coreStyle.fontSize);
        }
        comboTextSize_->setCurrentIndex(sIdx);
    }

    sizeDivider_->setVisible(showSizeDots && (isGeom || isPencil || isArrow || isMosaic || isEraser || isSpot));
    for (int i = 0; i < 3; ++i) {
        sizeDots_[static_cast<std::size_t>(i)]->setVisible(showSizeDots);
        sizeDots_[static_cast<std::size_t>(i)]->setSelectedState(style_.sizeIndex == i);
    }

    const QColor activeColor = isText && style_.watermarkMode ? style_.watermark.color : style_.qStrokeColor();
    colorDivider_->setVisible(showColors);
    for (auto* sw : swatches_) {
        sw->setVisible(showColors);
        sw->setSelectedState(sw->swatchColor().rgb() == activeColor.rgb());
    }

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

void AnnotationSubBar::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (!event) return;
    const auto type = event->type();
    if (type == QEvent::ApplicationPaletteChange || type == QEvent::PaletteChange || type == QEvent::StyleChange) {
        themeStyleKey_.clear();
        refreshThemeStyles();
    }
}

void AnnotationSubBar::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const QRect srcRect = parentWidget() ? geometry().translated(parentWidget()->pos()) : rect();
    paintFrostedOverlayPanel(painter, backdrop_, srcRect, QRectF(rect()), effect_, 8.0);
}

}  // namespace pixelpin::ui
