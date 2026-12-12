#include "annotation_subbar.hpp"

#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QSlider>

namespace pixelpin::ui {

void AnnotationSubBar::buildAutomaticMosaicControls() {
    btnAutoMosaic_->setObjectName(QStringLiteral("automaticMosaicButton"));
    using contracts::MosaicShape;
    mosaicRect_ = new SubPillButton(QStringLiteral("矩形"), this);
    mosaicEllipse_ = new SubPillButton(QStringLiteral("椭圆"), this);
    mosaicBrush_ = new SubPillButton(QStringLiteral("画笔"), this);
    mosaicRect_->setToolTip(QStringLiteral("矩形框选区域打码"));
    mosaicEllipse_->setToolTip(QStringLiteral("椭圆框选区域打码"));
    mosaicBrush_->setToolTip(QStringLiteral("鼠标拖动画笔打码"));
    const auto selectShape = [&](SubPillButton* button, MosaicShape shape) {
        connect(button, &QAbstractButton::clicked, this, [this, shape] {
            auto next = style_;
            next.automaticMosaic = false;
            next.coreStyle.mosaicShape = shape;
            emitUpdatedStyle(next);
        });
    };
    selectShape(mosaicRect_, MosaicShape::Rectangle);
    selectShape(mosaicEllipse_, MosaicShape::Ellipse);
    selectShape(mosaicBrush_, MosaicShape::Brush);
    auto index = layout_->indexOf(btnPixelate_);
    for (auto* button : {mosaicRect_, mosaicEllipse_, mosaicBrush_, btnAutoMosaic_})
        layout_->insertWidget(index++, button);
    btnMosaicSync_ = new SubPillButton(QStringLiteral("同步操作"), this);
    btnSmartErase_ = new SubPillButton(QStringLiteral("智能擦除"), this);
    btnSmartErase_->setToolTip(QStringLiteral("本地消除区域内的文字与杂物"));
    layout_->addWidget(btnSmartErase_);
    mosaicStrength_ = new QSlider(Qt::Horizontal, this);
    mosaicStrength_->setObjectName(QStringLiteral("automaticMosaicStrength"));
    mosaicStrength_->setToolTip(QStringLiteral("马赛克强度"));
    mosaicStrength_->setFocusPolicy(Qt::NoFocus);
    mosaicStrength_->setFixedWidth(100);
    layout_->addWidget(mosaicStrength_);
    layout_->addWidget(btnMosaicSync_);
    connect(btnAutoMosaic_, &QAbstractButton::clicked, this, [this]() {
        auto next = style_;
        next.automaticMosaic = true;
        emitUpdatedStyle(next);
    });
    using contracts::AnnotationKind;
    const auto chooseEffect = [this](AnnotationKind kind) {
        auto next = style_;
        if (next.automaticMosaic) next.autoMosaic.kind = kind;
        else next.mosaicKind = kind;
        emitUpdatedStyle(next);
    };
    connect(btnPixelate_, &QAbstractButton::clicked, this, [chooseEffect]() { chooseEffect(AnnotationKind::Mosaic); });
    connect(btnBlur_, &QAbstractButton::clicked, this, [chooseEffect]() { chooseEffect(AnnotationKind::GaussianBlur); });
    connect(btnSmartErase_, &QAbstractButton::clicked, this, [chooseEffect]() { chooseEffect(AnnotationKind::SmartErase); });
    connect(btnMosaicSync_, &QAbstractButton::clicked, this, [this]() {
        auto next = style_;
        next.autoMosaic.syncSameText = !next.autoMosaic.syncSameText;
        emitUpdatedStyle(next);
    });
    connect(mosaicStrength_, &QSlider::valueChanged, this, [this](int value) {
        auto next = style_;
        if (next.autoMosaic.kind == contracts::AnnotationKind::GaussianBlur) next.autoMosaic.blurStrength = value;
        else next.autoMosaic.pixelateStrength = value;
        emitUpdatedStyle(next);
    });
}

void AnnotationSubBar::syncAutomaticMosaicControls(bool active) {
    const bool automatic = active && style_.automaticMosaic;
    using contracts::AnnotationKind;
    const auto kind = automatic ? style_.autoMosaic.kind : style_.mosaicKind;
    const bool blur = kind == AnnotationKind::GaussianBlur;
    const bool erase = kind == AnnotationKind::SmartErase;
    btnAutoMosaic_->setVisible(active);
    btnAutoMosaic_->setSelectedState(automatic);
    const auto shape = style_.coreStyle.mosaicShape;
    for (auto* button : {mosaicRect_, mosaicEllipse_, mosaicBrush_}) button->setVisible(active);
    mosaicRect_->setSelectedState(!automatic && (shape == contracts::MosaicShape::Rectangle || shape == contracts::MosaicShape::Inferred));
    mosaicEllipse_->setSelectedState(!automatic && shape == contracts::MosaicShape::Ellipse);
    mosaicBrush_->setSelectedState(!automatic && shape == contracts::MosaicShape::Brush);
    btnPixelate_->setVisible(active);
    btnPixelate_->setSelectedState(kind == AnnotationKind::Mosaic);
    btnBlur_->setVisible(active);
    btnBlur_->setSelectedState(blur);
    btnSmartErase_->setVisible(active);
    btnSmartErase_->setEnabled(style_.smartEraseAvailable);
    btnSmartErase_->setSelectedState(erase);
    mosaicStrength_->setVisible(automatic && !erase);
    btnMosaicSync_->setVisible(automatic);
    btnMosaicSync_->setSelectedState(style_.autoMosaic.syncSameText);
    if (automatic && !erase) {
        const QSignalBlocker blocker(mosaicStrength_);
        mosaicStrength_->setRange(blur ? 3 : 2, blur ? 50 : 28);
        mosaicStrength_->setValue(blur ? style_.autoMosaic.blurStrength : style_.autoMosaic.pixelateStrength);
    }
}

}  // namespace pixelpin::ui
