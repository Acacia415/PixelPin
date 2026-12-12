#include "ui/toolbar/capture_main_toolbar.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

CaptureMainToolbar::CaptureMainToolbar(QWidget* parent, int iconSizeLevel) : QWidget(parent) {
    setObjectName(QStringLiteral("captureToolbar"));
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(4);
    root->setSizeConstraint(QLayout::SetFixedSize);

    mainRow_ = new QHBoxLayout();
    mainRow_->setContentsMargins(6, 4, 6, 4);
    mainRow_->setSpacing(0);
    root->addLayout(mainRow_);

    grip_ = new ToolbarGripWidget(this);
    mainRow_->addWidget(grip_);

    struct ToolMeta { const char* slot; const char* label; const char* hint; bool caret; };
    constexpr std::array<ToolMeta, 8> kTools{{
        {"geometry", "矩形 / 椭圆", "Shift+1", true},
        {"pencil", "画笔 / 荧光笔", "Shift+5", true},
        {"arrow", "箭头 / 直线 / 折线", "Shift+3", true},
        {"text", "文字 / 水印", "Shift+8", true},
        {"serial", "递增序号", "Shift+4", false},
        {"mosaic", "马赛克 / 模糊", "Shift+7", true},
        {"eraser", "橡皮擦", "Shift+9", false},
        {"spotlight", "聚光灯 / 局部放大", "Shift+0", true},
    }};
    for (const auto& t : kTools) {
        const QString slot = QString::fromLatin1(t.slot);
        auto* btn = new AnnotationToolButton(slot, QString::fromUtf8(t.label), QString::fromLatin1(t.hint), t.caret, this);
        connect(btn, &QAbstractButton::clicked, this, [this, slot]() {
            const QString nextSlot = (activeSlot_ == slot) ? QString{} : slot;
            syncAnnotationState(nextSlot, style_, undoButton_->isEnabled());
            emit toolSelected(nextSlot);
        });
        connect(btn, &AnnotationToolButton::submodeCycleRequested, this, &CaptureMainToolbar::cycleToolSubmode);
        toolButtons_[slot] = btn;
        mainRow_->addWidget(btn);
    }

    divLeft_ = new ToolbarDividerWidget(this);
    mainRow_->addWidget(divLeft_);

    undoButton_ = new CaptureActionButton(QStringLiteral("undo"), QStringLiteral("撤销标注"), QStringLiteral("Ctrl+Z"), this, true);
    undoButton_->setEnabled(false);
    connect(undoButton_, &QAbstractButton::clicked, this, &CaptureMainToolbar::undoRequested);
    mainRow_->addWidget(undoButton_);

    divRight_ = new ToolbarDividerWidget(this);
    mainRow_->addWidget(divRight_);

    qrCodeButton_ = new CaptureActionButton(QStringLiteral("qrcode"), QStringLiteral("识别二维码"), {}, this, true);
    qrCodeButton_->hide();
    connect(qrCodeButton_, &QAbstractButton::clicked, this, [this]() { emit actionRequested(QStringLiteral("qrcode")); });
    mainRow_->addWidget(qrCodeButton_);

    for (const auto& spec : captureFunctionSpecs()) {
        auto* btn = new CaptureActionButton(spec.action, spec.label, spec.shortcutHint, this, true);
        btn->setToolTip(btn->toolTip() + QStringLiteral("\n右键自定义截图工具栏"));
        connect(btn, &QAbstractButton::clicked, this, [this, act = spec.action]() {
            closeSecondaryBar();
            emit actionRequested(act);
        });
        actionButtons_[spec.action] = btn;
    }

    moreButton_ = new CaptureActionButton(QStringLiteral("more"), QStringLiteral("更多功能"), QString{}, this, true);
    moreButton_->setToolTip(QStringLiteral("更多功能\n右键自定义截图工具栏"));
    connect(moreButton_, &QAbstractButton::clicked, this, &CaptureMainToolbar::toggleSecondaryBar);

    auto* subRow = new QHBoxLayout();
    subRow->setContentsMargins(0, 0, 0, 0);
    subRow->setSpacing(6);
    root->addLayout(subRow);

    subBar_ = new AnnotationSubBar(this);
    subBar_->hide();
    connect(subBar_, &AnnotationSubBar::styleChanged, this, [this](const ToolbarUiStyle& s) {
        style_ = s;
        for (auto& [_, btn] : toolButtons_) btn->setUiStyle(style_);
        emit styleChanged(style_);
    });
    connect(subBar_, &AnnotationSubBar::clearAnnotationsRequested, this, &CaptureMainToolbar::clearAnnotationsRequested);
    subRow->addWidget(subBar_, 0, Qt::AlignLeft);
    subRow->addStretch(1);

    secondaryBar_ = new CaptureSecondaryBar(this);
    secondaryBar_->hide();
    subRow->addWidget(secondaryBar_, 0, Qt::AlignRight);

    setFunctionButtonsConfig(QLatin1StringView(kDefaultCaptureFunctionButtons), true);
    setIconSizeLevel(iconSizeLevel);
}

void CaptureMainToolbar::setGlassEffect(const QString& effect) {
    effect_ = effect;
    subBar_->setGlassEffect(effect);
    secondaryBar_->setGlassEffect(effect);
    update();
}

void CaptureMainToolbar::setBackdropImage(const QImage& backdrop) {
    backdrop_ = backdrop;
    subBar_->setBackdropImage(backdrop);
    secondaryBar_->setBackdropImage(backdrop);
    update();
}

void CaptureMainToolbar::setIconSizeLevel(int level) {
    iconSizeLevel_ = (level >= 0 && level <= 2) ? level : 1;
    iconScale_ = toolbarIconScale(iconSizeLevel_);
    const int mx = static_cast<int>(std::lround(6.0 * iconScale_));
    const int my = static_cast<int>(std::lround(4.0 * iconScale_));
    mainRow_->setContentsMargins(mx, my, mx, my);
    grip_->setIconScale(iconScale_);
    divLeft_->setIconScale(iconScale_);
    divRight_->setIconScale(iconScale_);
    for (auto& [_, btn] : toolButtons_) btn->setIconScale(iconScale_);
    undoButton_->setIconScale(iconScale_);
    qrCodeButton_->setIconScale(iconScale_);
    moreButton_->setIconScale(iconScale_);
    for (auto& [_, btn] : actionButtons_) btn->setIconScale(iconScale_);
    subBar_->setIconScale(iconScale_);
    secondaryBar_->setIconScale(iconScale_);
    adjustSize();
    update();
}

void CaptureMainToolbar::setVisibleToolSlots(const QString& markToolbarButtonsCsv) {
    const QStringList visible = parseMarkToolbarSlots(markToolbarButtonsCsv);
    for (auto& [slot, btn] : toolButtons_) {
        btn->setVisible(visible.contains(slot));
    }
    divLeft_->setVisible(!visible.isEmpty());
    adjustSize();
    update();
}

void CaptureMainToolbar::setFunctionButtonsConfig(const QString& functionButtonsCsv, bool displaySecondary) {
    functionConfigRaw_ = formatCaptureFunctionButtons(parseCaptureFunctionButtons(functionButtonsCsv));
    displaySecondary_ = displaySecondary;
    const auto part = partitionCaptureFunctionButtons(functionConfigRaw_);
    alwaysShowActions_ = part.alwaysShow;
    secondaryActions_ = part.inMoreMenu;

    mainRow_->removeWidget(moreButton_);
    for (auto& [_, btn] : actionButtons_) {
        mainRow_->removeWidget(btn);
        btn->hide();
    }
    for (const QString& act : alwaysShowActions_) {
        if (auto* btn = actionButton(act)) {
            btn->setParent(this);
            btn->setInMainBar(true);
            mainRow_->addWidget(btn);
            btn->show();
        }
    }
    if (displaySecondary_ && !secondaryActions_.isEmpty()) {
        mainRow_->addWidget(moreButton_);
        moreButton_->show();
        std::vector<CaptureActionButton*> moreBtns;
        for (const QString& act : secondaryActions_) {
            if (auto* btn = actionButton(act)) moreBtns.push_back(btn);
        }
        secondaryBar_->setButtons(moreBtns);
    } else {
        moreButton_->hide();
        closeSecondaryBar();
    }
    divRight_->setVisible(!alwaysShowActions_.isEmpty() || !moreButton_->isHidden() || !qrCodeButton_->isHidden());
    adjustSize();
    update();
}

void CaptureMainToolbar::syncQrCodeState(bool visible, bool active) {
    qrCodeButton_->setActiveState(active);
    if (visible == !qrCodeButton_->isHidden()) return;
    qrCodeButton_->setVisible(visible);
    divRight_->setVisible(visible || !alwaysShowActions_.isEmpty() || !moreButton_->isHidden());
    adjustSize();
}

void CaptureMainToolbar::syncAnnotationState(const QString& activeSlot, const ToolbarUiStyle& style, bool canUndo) {
    activeSlot_ = activeSlot;
    style_ = style;
    undoButton_->setEnabled(canUndo);
    for (auto& [slot, btn] : toolButtons_) {
        btn->setUiStyle(style_);
        btn->setActiveState(slot == activeSlot_);
    }
    if (activeSlot_.isEmpty()) {
        subBar_->hide();
    } else {
        subBar_->syncState(activeSlot_, style_);
        subBar_->show();
    }
    adjustSize();
    update();
}

void CaptureMainToolbar::toggleSecondaryBar() {
    if (moreButton_->isHidden() || secondaryActions_.isEmpty()) {
        closeSecondaryBar();
        return;
    }
    const bool showNext = secondaryBar_->isHidden();
    secondaryBar_->setVisible(showNext);
    moreButton_->setActiveState(showNext);
    adjustSize();
    update();
}

void CaptureMainToolbar::closeSecondaryBar() {
    if (!secondaryBar_->isHidden() || moreButton_->isActiveState()) {
        secondaryBar_->hide();
        moreButton_->setActiveState(false);
        adjustSize();
        update();
    }
}

void CaptureMainToolbar::cycleToolSubmode(const QString& slot) {
    auto next = style_;
    if (slot == QStringLiteral("geometry")) {
        next.geometryKind = (next.geometryKind == contracts::AnnotationKind::Rectangle)
            ? contracts::AnnotationKind::Ellipse : contracts::AnnotationKind::Rectangle;
    } else if (slot == QStringLiteral("pencil")) {
        next.pencilKind = (next.pencilKind == contracts::AnnotationKind::Brush)
            ? contracts::AnnotationKind::Highlighter : contracts::AnnotationKind::Brush;
    } else if (slot == QStringLiteral("arrow")) {
        next.arrowKind = (next.arrowKind == contracts::AnnotationKind::Arrow) ? contracts::AnnotationKind::Line
            : ((next.arrowKind == contracts::AnnotationKind::Line) ? contracts::AnnotationKind::Polyline : contracts::AnnotationKind::Arrow);
    } else if (slot == QStringLiteral("text")) {
        next.watermarkMode = !next.watermarkMode;
    } else if (slot == QStringLiteral("mosaic")) {
        if (next.mosaicKind == contracts::AnnotationKind::Mosaic) next.mosaicKind = contracts::AnnotationKind::GaussianBlur;
        else if (next.mosaicKind == contracts::AnnotationKind::GaussianBlur && next.smartEraseAvailable)
            next.mosaicKind = contracts::AnnotationKind::SmartErase;
        else next.mosaicKind = contracts::AnnotationKind::Mosaic;
    } else if (slot == QStringLiteral("spotlight")) {
        next.spotlightKind = (next.spotlightKind == contracts::AnnotationKind::Spotlight)
            ? contracts::AnnotationKind::MagnifierLens : contracts::AnnotationKind::Spotlight;
    }
    if (activeSlot_ != slot) {
        emit toolSelected(slot);
        next.setQStrokeColor(style_.qStrokeColor());
    }
    syncAnnotationState(slot, next, undoButton_->isEnabled());
    emit styleChanged(next);
}

QRectF CaptureMainToolbar::mainBarRect() const noexcept {
    const qreal barH = 2.0 * std::round(4.0 * iconScale_) + std::round(34.0 * iconScale_) - 1.0;
    return QRectF(0.5, 0.5, std::max(1.0, width() - 1.0), barH);
}

bool CaptureMainToolbar::containsLocalPoint(const QPointF& toolbarLocal) const {
    if (mainBarRect().contains(toolbarLocal)) return true;
    if (subBar_->isVisible() && QRectF(subBar_->geometry()).contains(toolbarLocal)) return true;
    if (secondaryBar_->isVisible() && QRectF(secondaryBar_->geometry()).contains(toolbarLocal)) return true;
    return false;
}

AnnotationToolButton* CaptureMainToolbar::toolButton(const QString& slot) const {
    const auto it = toolButtons_.find(slot);
    return (it != toolButtons_.end()) ? it->second : nullptr;
}

CaptureActionButton* CaptureMainToolbar::actionButton(const QString& action) const {
    if (action == QStringLiteral("qrcode")) return qrCodeButton_;
    const auto it = actionButtons_.find(action);
    return (it != actionButtons_.end()) ? it->second : nullptr;
}

void CaptureMainToolbar::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const QRectF bar = mainBarRect();
    const QRect srcRect(pos().x(), pos().y(), static_cast<int>(std::lround(bar.width())), static_cast<int>(std::lround(bar.height())));
    paintFrostedOverlayPanel(painter, backdrop_, srcRect, bar, effect_, 9.0, false);
}

void CaptureMainToolbar::mousePressEvent(QMouseEvent* event) { containsLocalPoint(event->position()) ? event->accept() : event->ignore(); }
void CaptureMainToolbar::mouseMoveEvent(QMouseEvent* event) { containsLocalPoint(event->position()) ? event->accept() : event->ignore(); }
void CaptureMainToolbar::mouseReleaseEvent(QMouseEvent* event) { containsLocalPoint(event->position()) ? event->accept() : event->ignore(); }
void CaptureMainToolbar::mouseDoubleClickEvent(QMouseEvent* event) { containsLocalPoint(event->position()) ? event->accept() : event->ignore(); }

void CaptureMainToolbar::contextMenuEvent(QContextMenuEvent* event) {
    if (!containsLocalPoint(QPointF(event->pos()))) {
        event->ignore();
        return;
    }
    QWidget* child = childAt(event->pos());
    if (auto* actBtn = qobject_cast<CaptureActionButton*>(child)) {
        const QString key = actionButtons_.contains(actBtn->actionKey()) ? actBtn->actionKey() : QString{};
        emit customizeRequested(key);
        event->accept();
        return;
    }
    emit customizeRequested(QString{});
    event->accept();
}

}  // namespace pixelpin::ui
