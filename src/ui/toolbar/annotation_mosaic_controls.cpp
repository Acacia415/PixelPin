#include "annotation_subbar.hpp"

#include <algorithm>

#include <QComboBox>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardItemModel>

#include "ui/foundation/theme_manager.hpp"
#include "ui/toolbar/toolbar_item_widgets.hpp"

namespace swooframe::ui {

void AnnotationSubBar::buildAutomaticMosaicControls() {
    btnAutoMosaic_->setObjectName(QStringLiteral("automaticMosaicButton"));
    btnPixelate_->setObjectName(QStringLiteral("manualPixelateButton"));
    btnIndependentTiles_ = new SubPillButton(QStringLiteral("独立色块"), this);
    btnIndependentTiles_->setObjectName(QStringLiteral("manualIndependentTilesButton"));
    btnIndependentTiles_->setToolTip(QStringLiteral("用不透明深灰色块覆盖选区，不取样原图"));
    layout_->insertWidget(layout_->indexOf(btnPixelate_) + 1, btnIndependentTiles_);
    btnBlur_->setObjectName(QStringLiteral("manualBlurButton"));
    btnAutoMosaic_->setToolTip(QStringLiteral("自动识别文字与隐私打码  Shift+S"));
    using contracts::AnnotationKind;
    using contracts::MosaicShape;
    mosaicRect_ = new SubPillButton(QStringLiteral("矩形"), this);
    mosaicEllipse_ = new SubPillButton(QStringLiteral("椭圆"), this);
    mosaicBrush_ = new SubPillButton(QStringLiteral("涂抹"), this);
    mosaicRect_->setToolTip(QStringLiteral("矩形框选区域打码"));
    mosaicEllipse_->setToolTip(QStringLiteral("椭圆框选区域打码"));
    mosaicBrush_->setToolTip(QStringLiteral("自由画笔涂抹打码"));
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
    layout_->removeWidget(btnAutoMosaic_);
    auto index = layout_->indexOf(btnPixelate_);
    for (auto* button : {mosaicRect_, mosaicEllipse_, mosaicBrush_, btnAutoMosaic_})
        layout_->insertWidget(index++, button);
    mosaicDivider_ = new ToolbarDividerWidget(this, 24);
    layout_->insertWidget(index, mosaicDivider_);

    btnMosaicSync_ = new SubPillButton(QStringLiteral("同步操作"), this);
    btnMosaicSync_->setToolTip(QStringLiteral("同步操作：点击时一并切换相同文本块的马赛克"));
    btnSmartErase_ = new SubPillButton(QStringLiteral("智能擦除"), this);
    btnSmartErase_->setToolTip(QStringLiteral("本地消除区域内的文字与杂物"));
    index = layout_->indexOf(btnBlur_) + 1;
    layout_->insertWidget(index++, btnSmartErase_);

    manualMosaicStrength_ = new QSlider(Qt::Horizontal, this);
    manualMosaicStrength_->setObjectName(QStringLiteral("manualMosaicStrength"));
    manualMosaicStrength_->setFocusPolicy(Qt::NoFocus);
    manualMosaicStrength_->setMinimumWidth(120);
    manualMosaicStrength_->setFixedHeight(24);
    layout_->insertWidget(index++, manualMosaicStrength_);
    connect(manualMosaicStrength_, &QSlider::valueChanged, this, [this](int value) {
        auto next = style_;
        next.setManualStrength(value);
        emitUpdatedStyle(next);
    });

    autoMosaicMode_ = new QComboBox(this);
    autoMosaicMode_->setObjectName(QStringLiteral("AutoMosaicModeComboBox"));
    autoMosaicMode_->setFocusPolicy(Qt::NoFocus);
    autoMosaicMode_->setToolTip(QStringLiteral("马赛克模式"));
    autoMosaicMode_->setFont(labelFont(9));
    autoMosaicMode_->setFixedHeight(24);
    autoMosaicMode_->addItem(QStringLiteral("像素格"), int(AnnotationKind::Mosaic));
    autoMosaicMode_->addItem(QStringLiteral("模糊"), int(AnnotationKind::GaussianBlur));
    autoMosaicMode_->addItem(QStringLiteral("智能擦除"), int(AnnotationKind::SmartErase));
    layout_->insertWidget(index++, autoMosaicMode_);

    mosaicStrength_ = new QSlider(Qt::Horizontal, this);
    mosaicStrength_->setObjectName(QStringLiteral("automaticMosaicStrength"));
    mosaicStrength_->setToolTip(QStringLiteral("马赛克强度"));
    mosaicStrength_->setFocusPolicy(Qt::NoFocus);
    mosaicStrength_->setMinimumWidth(120);
    mosaicStrength_->setFixedHeight(24);
    layout_->insertWidget(index++, mosaicStrength_);
    mosaicSyncDivider_ = new ToolbarDividerWidget(this, 24);
    layout_->insertWidget(index++, mosaicSyncDivider_);
    layout_->insertWidget(index, btnMosaicSync_);
    connect(btnAutoMosaic_, &QAbstractButton::clicked, this, [this]() {
        auto next = style_;
        next.automaticMosaic = true;
        emitUpdatedStyle(next);
    });
    const auto chooseEffect = [this](AnnotationKind kind) {
        auto next = style_;
        next.selectManualMosaic(kind);
        emitUpdatedStyle(next);
    };
    connect(btnPixelate_, &QAbstractButton::clicked, this, [chooseEffect]() { chooseEffect(AnnotationKind::Mosaic); });
    connect(btnIndependentTiles_, &QAbstractButton::clicked, this, [this]() {
        auto next = style_;
        next.selectManualMosaic(contracts::AnnotationKind::Mosaic, true);
        emitUpdatedStyle(next);
    });
    connect(btnBlur_, &QAbstractButton::clicked, this, [chooseEffect]() { chooseEffect(AnnotationKind::GaussianBlur); });
    connect(btnSmartErase_, &QAbstractButton::clicked, this, [chooseEffect]() { chooseEffect(AnnotationKind::SmartErase); });
    connect(autoMosaicMode_, &QComboBox::currentIndexChanged, this, [this](int current) {
        if (current < 0) return;
        auto next = style_;
        next.autoMosaic.kind = static_cast<AnnotationKind>(autoMosaicMode_->itemData(current).toInt());
        emitUpdatedStyle(next);
    });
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

void AnnotationSubBar::scaleMosaicControls() {
    for (auto* button : {btnSmartErase_, btnIndependentTiles_, mosaicRect_, mosaicEllipse_, mosaicBrush_, btnMosaicSync_})
        button->setIconScale(scale_);
    mosaicDivider_->setIconScale(scale_);
    mosaicSyncDivider_->setIconScale(scale_);
    autoMosaicMode_->setFont(labelFont(std::max(8, qRound(9 * scale_))));
    autoMosaicMode_->setFixedHeight(qRound(24 * scale_));
    mosaicStrength_->setMinimumWidth(qRound(120 * scale_));
    mosaicStrength_->setFixedHeight(qRound(24 * scale_));
    manualMosaicStrength_->setMinimumWidth(qRound(120 * scale_));
    manualMosaicStrength_->setFixedHeight(qRound(24 * scale_));
}

void AnnotationSubBar::syncAutomaticMosaicControls(bool active) {
    const bool automatic = active && style_.automaticMosaic;
    const bool manual = active && !automatic;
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
    mosaicDivider_->setVisible(active);
    btnPixelate_->setVisible(manual);
    btnIndependentTiles_->setVisible(manual);
    btnIndependentTiles_->setSelectedState(style_.manualIndependentTiles);
    btnPixelate_->setSelectedState(style_.mosaicKind == AnnotationKind::Mosaic && !style_.manualIndependentTiles);
    btnBlur_->setVisible(manual);
    btnBlur_->setSelectedState(style_.mosaicKind == AnnotationKind::GaussianBlur);
    btnSmartErase_->setVisible(manual);
    btnSmartErase_->setEnabled(style_.smartEraseAvailable);
    btnSmartErase_->setSelectedState(style_.mosaicKind == AnnotationKind::SmartErase);
    autoMosaicMode_->setVisible(automatic);
    manualMosaicStrength_->setVisible(manual && !erase);
    if (manual && !erase) {
        const QSignalBlocker blocker(manualMosaicStrength_);
        manualMosaicStrength_->setRange(blur ? 3 : 2, blur ? 50 : 28);
        manualMosaicStrength_->setValue(style_.coreStyle.effectStrength);
        const auto tip = style_.manualIndependentTiles ? QStringLiteral("色块边长：%1 像素")
            : blur ? QStringLiteral("模糊强度：%1") : QStringLiteral("马赛克强度：%1");
        manualMosaicStrength_->setToolTip(tip.arg(manualMosaicStrength_->value()));
    }
    mosaicStrength_->setVisible(automatic && !erase);
    mosaicSyncDivider_->setVisible(automatic);
    btnMosaicSync_->setVisible(automatic);
    btnMosaicSync_->setSelectedState(style_.autoMosaic.syncSameText);
    if (automatic) {
        const QSignalBlocker blocker(autoMosaicMode_);
        const int eraseIndex = autoMosaicMode_->findData(int(AnnotationKind::SmartErase));
        if (auto* model = qobject_cast<QStandardItemModel*>(autoMosaicMode_->model()))
            model->item(eraseIndex)->setEnabled(style_.smartEraseAvailable);
        autoMosaicMode_->setCurrentIndex(autoMosaicMode_->findData(int(kind)));
    }
    if (automatic && !erase) {
        const QSignalBlocker blocker(mosaicStrength_);
        mosaicStrength_->setRange(blur ? 3 : 2, blur ? 50 : 28);
        mosaicStrength_->setValue(blur ? style_.autoMosaic.blurStrength : style_.autoMosaic.pixelateStrength);
        mosaicStrength_->setToolTip(QStringLiteral("马赛克强度：%1").arg(mosaicStrength_->value()));
    }
}

}  // namespace swooframe::ui
