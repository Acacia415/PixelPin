#include "annotation_subbar.hpp"

#include <array>
#include <cmath>
#include <limits>

#include <QComboBox>
#include <QHBoxLayout>
#include <QSignalBlocker>

namespace pixelpin::ui {

void AnnotationSubBar::buildSpotlightControls(const QString& comboStyle) {
    spotlightEllipse_ = new SubPillButton(QStringLiteral("圆形"), this);
    spotlightRect_ = new SubPillButton(QStringLiteral("矩形"), this);
    spotlightShadow_ = new SubPillButton(QStringLiteral("阴影"), this);
    spotlightShadow_->setToolTip(QStringLiteral("局部放大镜 / 聚光灯外阴影"));
    spotlightEraseMarks_ = new SubPillButton(QStringLiteral("忽略标注"), this);
    spotlightEraseMarks_->setToolTip(QStringLiteral("仅放大原始画面，不放大底层标注"));
    spotlightMagnification_ = new QComboBox(this);
    spotlightMagnification_->setObjectName(QStringLiteral("spotlightMagnificationCombo"));
    spotlightMagnification_->setFocusPolicy(Qt::NoFocus);
    spotlightMagnification_->setToolTip(QStringLiteral("局部放大倍率"));
    spotlightMagnification_->setStyleSheet(comboStyle);
    constexpr std::array levels{1.0, 1.5, 2.0, 3.0, 4.0};
    for (const auto value : levels) spotlightMagnification_->addItem(QString::number(value, 'f', 1) + u'x', value);
    auto index = layout_->indexOf(btnSpotlight_);
    layout_->insertWidget(index, btnMagnify_);
    index = layout_->indexOf(btnSpotlight_) + 1;
    layout_->insertWidget(index++, spotlightEllipse_);
    layout_->insertWidget(index++, spotlightRect_);
    layout_->insertWidget(index++, spotlightMagnification_);
    layout_->insertWidget(index++, spotlightShadow_);
    layout_->insertWidget(index, spotlightEraseMarks_);
    const auto chooseShape = [this](bool rect) {
        auto next = style_;
        next.coreStyle.lens.rectangular = rect;
        emitUpdatedStyle(next);
    };
    connect(spotlightEllipse_, &QAbstractButton::clicked, this, [chooseShape] { chooseShape(false); });
    connect(spotlightRect_, &QAbstractButton::clicked, this, [chooseShape] { chooseShape(true); });
    connect(spotlightShadow_, &QAbstractButton::clicked, this, [this] {
        auto next = style_;
        next.coreStyle.lens.shadow = !next.coreStyle.lens.shadow;
        emitUpdatedStyle(next);
    });
    connect(spotlightEraseMarks_, &QAbstractButton::clicked, this, [this] {
        auto next = style_;
        next.coreStyle.lens.eraseMarks = !next.coreStyle.lens.eraseMarks;
        emitUpdatedStyle(next);
    });
    connect(spotlightMagnification_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        auto next = style_;
        next.coreStyle.lens.magnification = spotlightMagnification_->itemData(index).toDouble();
        emitUpdatedStyle(next);
    });
    scaleSpotlightControls();
}

void AnnotationSubBar::syncSpotlightControls(bool active) {
    for (auto* button : {btnSpotlight_, btnMagnify_, spotlightEllipse_, spotlightRect_, spotlightShadow_, spotlightEraseMarks_})
        button->setVisible(active);
    spotlightMagnification_->setVisible(active);
    if (!active) return;
    const auto& lens = style_.coreStyle.lens;
    btnSpotlight_->setSelectedState(style_.spotlightKind == contracts::AnnotationKind::Spotlight);
    btnMagnify_->setSelectedState(style_.spotlightKind == contracts::AnnotationKind::MagnifierLens);
    spotlightEllipse_->setSelectedState(!lens.rectangular);
    spotlightRect_->setSelectedState(lens.rectangular);
    spotlightShadow_->setSelectedState(lens.shadow);
    spotlightEraseMarks_->setSelectedState(lens.eraseMarks);
    int nearest = 0;
    double best = std::numeric_limits<double>::infinity();
    for (int i = 0; i < spotlightMagnification_->count(); ++i) {
        const auto distance = std::abs(spotlightMagnification_->itemData(i).toDouble() - lens.magnification);
        if (distance < best) { nearest = i; best = distance; }
    }
    const QSignalBlocker blocked(spotlightMagnification_);
    spotlightMagnification_->setCurrentIndex(nearest);
}

void AnnotationSubBar::scaleSpotlightControls() {
    if (!spotlightMagnification_) return;
    for (auto* button : {spotlightEllipse_, spotlightRect_, spotlightShadow_, spotlightEraseMarks_})
        button->setIconScale(scale_);
    spotlightMagnification_->setFixedSize(qRound(64 * scale_), qRound(24 * scale_));
}

}  // namespace pixelpin::ui
