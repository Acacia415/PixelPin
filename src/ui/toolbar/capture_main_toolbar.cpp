#include "ui/foundation/builtin_key_router.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include <QContextMenuEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/theme_manager.hpp"

namespace swooframe::ui {

CaptureMainToolbar::CaptureMainToolbar(QWidget* parent, int iconSizeLevel, Mode mode, const QString& glassEffect)
    : QWidget(parent),
      effect_(glassEffect.trimmed().isEmpty() ? QStringLiteral("liquid") : glassEffect.trimmed()),
      mode_(mode) {
    const bool capture = mode_ == Mode::Capture;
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

    if (capture) {
        grip_ = new ToolbarGripWidget(this);
        mainRow_->addWidget(grip_);
    }

    struct ToolMeta { const char* slot; const char* label; const char* hint; bool caret; };
    constexpr std::array<ToolMeta, 8> kTools{{
        {"geometry", "矩形 / 椭圆", "Shift+1", true},
        {"pencil", "画笔 / 荧光笔", "Shift+5 / Shift+6", true},
        {"arrow", "箭头 / 直线", "Shift+3 / Shift+2", true},
        {"text", "文字 / 水印", "Shift+8 / Shift+-", true},
        {"serial", "递增序号", "Shift+4", false},
        {"mosaic", "马赛克 / 自动马赛克", "Shift+7 / Shift+[", true},
        {"eraser", "橡皮擦", "Shift+9", true},
        {"spotlight", "聚光灯 / 局部放大", "Shift+0", true},
    }};
    for (const auto& t : kTools) {
        const QString slot = QString::fromLatin1(t.slot);
        auto* btn = new AnnotationToolButton(slot, QString::fromUtf8(t.label), QString::fromLatin1(t.hint),
                                             t.caret, this, capture);
        connect(btn, &QAbstractButton::clicked, this, [this, slot]() {
            const QString nextSlot = (activeSlot_ == slot) ? QString{} : slot;
            syncAnnotationState(nextSlot, style_, undoButton_->isEnabled());
            emit toolSelected(nextSlot);
        });
        connect(btn, &AnnotationToolButton::submodeCycleRequested, this, &CaptureMainToolbar::cycleToolSubmode);
        toolButtons_[slot] = btn;
    }

    divLeft_ = new ToolbarDividerWidget(this);
    mainRow_->addWidget(divLeft_);

    undoButton_ = new CaptureActionButton(QStringLiteral("undo"), QStringLiteral("撤销标注"), QStringLiteral("Ctrl+Z"), this, capture);
    undoButton_->setEnabled(false);
    connect(undoButton_, &QAbstractButton::clicked, this, &CaptureMainToolbar::undoRequested);
    mainRow_->addWidget(undoButton_);

    divRight_ = new ToolbarDividerWidget(this);
    mainRow_->addWidget(divRight_);

    if (capture) {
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
    } else {
        const std::array actions{
            CaptureFunctionSpec{QStringLiteral("save"), QStringLiteral("保存图像"), QStringLiteral("Ctrl+S")},
            CaptureFunctionSpec{QStringLiteral("done"), QStringLiteral("完成"), QStringLiteral("Esc")}};
        for (const auto& spec : actions) {
            auto* btn = new CaptureActionButton(spec.action, spec.label, spec.shortcutHint, this, false);
            connect(btn, &QAbstractButton::clicked, this, [this, act = spec.action] { emit actionRequested(act); });
            actionButtons_[spec.action] = btn;
            mainRow_->addWidget(btn);
        }
    }

    auto* subRow = new QHBoxLayout();
    subRow->setContentsMargins(0, 0, 0, 0);
    subRow->setSpacing(6);
    root->addLayout(subRow);

    subBar_ = new AnnotationSubBar(this, effect_);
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
    secondaryBar_->setGlassEffect(effect_);
    secondaryBar_->hide();
    subRow->addWidget(secondaryBar_, 0, Qt::AlignRight);

    setVisibleToolSlots(QLatin1StringView(kDefaultMarkToolbarButtons));
    if (capture) setFunctionButtonsConfig(QLatin1StringView(kDefaultCaptureFunctionButtons), true);
    setIconSizeLevel(iconSizeLevel);
}

void CaptureMainToolbar::setGlassEffect(const QString& effect) {
    const QString normalized = effect.trimmed().isEmpty() ? QStringLiteral("liquid") : effect.trimmed();
    if (effect_ == normalized) return;
    effect_ = normalized;
    subBar_->setGlassEffect(effect_);
    secondaryBar_->setGlassEffect(effect_);
    update();
}

void CaptureMainToolbar::setBackdropImage(const QImage& backdrop) {
    backdrop_ = backdrop;
    subBar_->setBackdropImage(backdrop);
    secondaryBar_->setBackdropImage(backdrop);
    update();
}

void CaptureMainToolbar::setIconSizeLevel(int level) {
    const int normalized = (level >= 0 && level <= 2) ? level : 1;
    if (normalized == iconSizeLevel_) return;
    iconSizeLevel_ = normalized;
    iconScale_ = toolbarIconScale(iconSizeLevel_);
    const int mx = static_cast<int>(std::lround(6.0 * iconScale_));
    const int my = static_cast<int>(std::lround(4.0 * iconScale_));
    mainRow_->setContentsMargins(mx, my, mx, my);
    if (grip_) grip_->setIconScale(iconScale_);
    divLeft_->setIconScale(iconScale_);
    divRight_->setIconScale(iconScale_);
    for (auto& [_, btn] : toolButtons_) btn->setIconScale(iconScale_);
    undoButton_->setIconScale(iconScale_);
    if (qrCodeButton_) qrCodeButton_->setIconScale(iconScale_);
    if (moreButton_) moreButton_->setIconScale(iconScale_);
    for (auto& [_, btn] : actionButtons_) btn->setIconScale(iconScale_);
    subBar_->setIconScale(iconScale_);
    secondaryBar_->setIconScale(iconScale_);
    adjustSize();
    update();
}

void CaptureMainToolbar::syncShortcutHints(const contracts::ISettingsStore* store) {
    const auto hint = [store](QAbstractButton* button, std::initializer_list<const char*> ids) {
        if (!button) return;
        QStringList keys;
        for (const auto id : ids) {
            const auto key = builtinShortcutText(id, store);
            if (!key.isEmpty()) keys << key;
        }
        const auto suffix = button->toolTip().section(u'\n', 1);
        QString text = button->accessibleName();
        if (!keys.isEmpty()) text += QStringLiteral("  ") + keys.join(QStringLiteral(" / "));
        if (!suffix.isEmpty()) text += u'\n' + suffix;
        button->setToolTip(text);
    };
    hint(toolButton("geometry"), {"marks.geometry"});
    hint(toolButton("pencil"), {"marks.pencil", "marks.marker"});
    hint(toolButton("arrow"), {"marks.arrow", "marks.line"});
    hint(toolButton("serial"), {"marks.serial"});
    hint(toolButton("text"), {"marks.text", "marks.watermark"});
    hint(toolButton("mosaic"), {"marks.mosaic", "marks.mosaic_auto"});
    hint(toolButton("eraser"), {"marks.eraser"});
    hint(toolButton("spotlight"), {"marks.spotlight", "marks.magnifier"});
    hint(undoButton_, {"marks.undo"});
    hint(qrCodeButton_, {"capture.qrcode"});
    if (mode_ == Mode::PinMarkup) {
        hint(actionButton("save"), {"pin.save"});
        return;
    }
    hint(actionButton("cancel"), {"capture.close"});
    hint(actionButton("copy"), {"capture.confirm", "capture.copy"});
    hint(actionButton("long_shot"), {"capture.long"});
    hint(actionButton("ocr_doc"), {"capture.document"});
    hint(actionButton("ocr_table"), {"capture.table"});
    hint(actionButton("latex_ocr"), {"capture.formula"});
    hint(actionButton("win_pin"), {"capture.window_pin"});
    for (const auto action : {"record", "pin", "translate", "save", "quick_save", "print", "ocr_copy"}) {
        const auto id = std::string("capture.") + action;
        hint(actionButton(QString::fromLatin1(action)), {id.c_str()});
    }
}

void CaptureMainToolbar::setFunctionButtonsConfig(const QString& functionButtonsCsv, bool displaySecondary) {
    if (mode_ != Mode::Capture) return;
    const QString normalized = formatCaptureFunctionButtons(parseCaptureFunctionButtons(functionButtonsCsv));
    if (functionConfigApplied_ && normalized == functionConfigRaw_ && displaySecondary_ == displaySecondary) return;
    functionConfigApplied_ = true;
    functionConfigRaw_ = normalized;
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
    if (!qrCodeButton_) return;
    qrCodeButton_->setActiveState(active);
    if (visible == !qrCodeButton_->isHidden()) return;
    qrCodeButton_->setVisible(visible);
    divRight_->setVisible(visible || !alwaysShowActions_.isEmpty() || !moreButton_->isHidden());
    adjustSize();
}

void CaptureMainToolbar::syncAnnotationState(const QString& activeSlot, const ToolbarUiStyle& style, bool canUndo) {
    activeSlot_ = activeSlot;
    for (std::size_t index = 0; index < toolColumns_.size(); ++index) {
        auto& head = columnHeads_[static_cast<qsizetype>(index)];
        if (head != activeSlot_ && toolColumns_[index].contains(activeSlot_)) {
            head = activeSlot_;
            relayoutToolColumns();
            break;
        }
    }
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
    if (!moreButton_) return;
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
    if (!moreButton_) return;
    if (!secondaryBar_->isHidden() || moreButton_->isActiveState()) {
        secondaryBar_->hide();
        moreButton_->setActiveState(false);
        adjustSize();
        update();
    }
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

void CaptureMainToolbar::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (!event) return;
    const auto type = event->type();
    if (type == QEvent::ApplicationPaletteChange || type == QEvent::PaletteChange || type == QEvent::StyleChange) {
        if (subBar_) subBar_->refreshThemeStyles();
        if (secondaryBar_) secondaryBar_->update();
        update();
    }
}

void CaptureMainToolbar::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const QRectF bar = mainBarRect();
    if (mode_ == Mode::PinMarkup) {
        paintGlassSurface(painter, bar, GlassSurfaceRole::OverlayPanel, effect_, 9.0);
        return;
    }
    const QRect srcRect(pos().x(), pos().y(), static_cast<int>(std::lround(bar.width())), static_cast<int>(std::lround(bar.height())));
    paintFrostedOverlayPanel(painter, backdrop_, srcRect, bar, effect_, 9.0);
}

void CaptureMainToolbar::mousePressEvent(QMouseEvent* event) { containsLocalPoint(event->position()) ? event->accept() : event->ignore(); }
void CaptureMainToolbar::mouseMoveEvent(QMouseEvent* event) { containsLocalPoint(event->position()) ? event->accept() : event->ignore(); }
void CaptureMainToolbar::mouseReleaseEvent(QMouseEvent* event) { containsLocalPoint(event->position()) ? event->accept() : event->ignore(); }
void CaptureMainToolbar::mouseDoubleClickEvent(QMouseEvent* event) { containsLocalPoint(event->position()) ? event->accept() : event->ignore(); }

void CaptureMainToolbar::contextMenuEvent(QContextMenuEvent* event) {
    if (mode_ != Mode::Capture || !containsLocalPoint(QPointF(event->pos()))) {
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

}  // namespace swooframe::ui
