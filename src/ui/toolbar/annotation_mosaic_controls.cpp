#include "annotation_subbar.hpp"

#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QSlider>

namespace pixelpin::ui {

void AnnotationSubBar::buildAutomaticMosaicControls() {
    btnAutoMosaic_->setObjectName(QStringLiteral("automaticMosaicButton"));
    btnMosaicSync_ = new SubPillButton(QStringLiteral("同步操作"), this);
    mosaicStrength_ = new QSlider(Qt::Horizontal, this);
    mosaicStrength_->setObjectName(QStringLiteral("automaticMosaicStrength"));
    mosaicStrength_->setToolTip(QStringLiteral("马赛克强度"));
    mosaicStrength_->setFocusPolicy(Qt::NoFocus);
    mosaicStrength_->setFixedWidth(100);
    layout_->addWidget(mosaicStrength_);
    layout_->addWidget(btnMosaicSync_);
    connect(btnAutoMosaic_, &QAbstractButton::clicked, this, [this]() {
        auto next = style_;
        next.automaticMosaic = !next.automaticMosaic;
        emitUpdatedStyle(next);
    });
    const auto chooseEffect = [this](bool blur) {
        auto next = style_;
        if (next.automaticMosaic) next.autoMosaic.blur = blur;
        else next.mosaicKind = blur ? contracts::AnnotationKind::GaussianBlur : contracts::AnnotationKind::Mosaic;
        emitUpdatedStyle(next);
    };
    connect(btnPixelate_, &QAbstractButton::clicked, this, [chooseEffect]() { chooseEffect(false); });
    connect(btnBlur_, &QAbstractButton::clicked, this, [chooseEffect]() { chooseEffect(true); });
    connect(btnMosaicSync_, &QAbstractButton::clicked, this, [this]() {
        auto next = style_;
        next.autoMosaic.syncSameText = !next.autoMosaic.syncSameText;
        emitUpdatedStyle(next);
    });
    connect(mosaicStrength_, &QSlider::valueChanged, this, [this](int value) {
        auto next = style_;
        if (next.autoMosaic.blur) next.autoMosaic.blurStrength = value;
        else next.autoMosaic.pixelateStrength = value;
        emitUpdatedStyle(next);
    });
}

void AnnotationSubBar::syncAutomaticMosaicControls(bool active) {
    const bool automatic = active && style_.automaticMosaic;
    const bool blur = automatic ? style_.autoMosaic.blur : style_.mosaicKind == contracts::AnnotationKind::GaussianBlur;
    btnAutoMosaic_->setVisible(active);
    btnAutoMosaic_->setSelectedState(automatic);
    btnPixelate_->setVisible(active);
    btnPixelate_->setSelectedState(!blur);
    btnBlur_->setVisible(active);
    btnBlur_->setSelectedState(blur);
    mosaicStrength_->setVisible(automatic);
    btnMosaicSync_->setVisible(automatic);
    btnMosaicSync_->setSelectedState(style_.autoMosaic.syncSameText);
    if (automatic) {
        const QSignalBlocker blocker(mosaicStrength_);
        mosaicStrength_->setRange(blur ? 3 : 2, blur ? 50 : 28);
        mosaicStrength_->setValue(blur ? style_.autoMosaic.blurStrength : style_.autoMosaic.pixelateStrength);
    }
}

}  // namespace pixelpin::ui
