#include "ui/desktop/desktop_popups.hpp"

#include <algorithm>
#include <array>

#include <QApplication>
#include <QContextMenuEvent>
#include <QEasingCurve>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>

#include "ui/foundation/dwm_glass_helper.hpp"

namespace swooframe::ui {

namespace {

constexpr Qt::WindowFlags kPopupFlags =
    Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
    | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint;

class MoreAdjustButton final : public QToolButton {
public:
    explicit MoreAdjustButton(QWidget* parent) : QToolButton(parent) {
        setText(QStringLiteral("调整"));
        setAccessibleName(QStringLiteral("调整更多工具按钮"));
        setToolTip(QStringLiteral("调整"));
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::PointingHandCursor);
        setStyleSheet(QStringLiteral("QToolButton {border:0;background:transparent;padding:0;}"));
    }

    [[nodiscard]] QSize sizeHint() const override {
        return QSize(std::max(56, fontMetrics().horizontalAdvance(text()) + 22), 32);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QColor c(underMouse() || isDown() ? QStringLiteral("#3388ff") : QStringLiteral("#888888"));
        p.save();
        p.translate(0.0, 8.0);
        p.setPen(QPen(c, 1.4));
        for (const auto& [y, x] : std::array<std::pair<int, int>, 2>{{{4, 5}, {11, 11}}}) {
            p.drawLine(1, y, 15, y);
            p.setBrush(Qt::white);
            p.drawEllipse(QRectF(x - 2.0, y - 2.0, 4.0, 4.0));
        }
        p.restore();
        p.setPen(c);
        p.drawText(QRect(20, 0, std::max(1, width() - 20), 32), Qt::AlignVCenter, text());
    }
};

}  // namespace

FloatingBallDrawer::FloatingBallDrawer(QWidget* parent)
    : QWidget(parent, kPopupFlags) {
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setFocusPolicy(Qt::NoFocus);
    layout_ = new QHBoxLayout(this);
    layout_->setContentsMargins(6, 6, 6, 6);
    layout_->setSpacing(2);

    anim_ = new QPropertyAnimation(this, "expansionProgress", this);
    anim_->setDuration(200);
    anim_->setEasingCurve(QEasingCurve::OutCubic);
    connect(anim_, &QPropertyAnimation::finished, this, [this]() {
        if (!expanded_) {
            hide();
        }
    });
}

void FloatingBallDrawer::setGlassEffect(const QString& effect) {
    if (effect_ != effect) {
        effect_ = effect;
        update();
    }
}

void FloatingBallDrawer::setActionKeys(const QStringList& alwaysShowKeys, bool includeMoreButton) {
    for (auto* btn : buttons_) {
        layout_->removeWidget(btn);
        btn->hide();
        btn->deleteLater();
    }
    buttons_.clear();
    moreButton_ = nullptr;

    QStringList full = alwaysShowKeys;
    if (includeMoreButton) {
        full.push_back(QStringLiteral("__more__"));
    }
    for (const QString& key : full) {
        auto* btn = new DesktopActionButton(key, this);
        btn->setVisualOpacity(expansion_);
        if (key == QStringLiteral("__more__")) {
            moreButton_ = btn;
            btn->installEventFilter(this);
            connect(btn, &QToolButton::clicked, this, &FloatingBallDrawer::moreClicked);
        } else {
            connect(btn, &QToolButton::clicked, this, [this, key]() { emit actionRequested(key); });
        }
        layout_->addWidget(btn);
        buttons_.push_back(btn);
    }
    adjustSize();
}

void FloatingBallDrawer::setExpansionProgress(qreal progress) {
    expansion_ = std::clamp(progress, 0.0, 1.0);
    for (auto* btn : buttons_) {
        btn->setVisualOpacity(expansion_);
    }
    update();
}

void FloatingBallDrawer::presentAt(const QPoint& globalPos) {
    adjustSize();
    move(globalPos);
    if (expanded_) return;
    anim_->stop();
    expanded_ = true;
    clearPressedButtons();
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        setExpansionProgress(1.0);
        show();
        raise();
        return;
    }
    setExpansionProgress(0.0);
    show();
    raise();
    anim_->setStartValue(0.0);
    anim_->setEndValue(1.0);
    anim_->start();
}

void FloatingBallDrawer::retract() {
    if (!expanded_) {
        return;
    }
    expanded_ = false;
    clearPressedButtons();
    anim_->stop();
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        setExpansionProgress(0.0);
        hide();
        return;
    }
    anim_->setStartValue(1.0);
    anim_->setEndValue(0.0);
    anim_->start();
}

void FloatingBallDrawer::clearPressedButtons() {
    for (auto* button : buttons_) {
        button->setDown(false);
        button->setAttribute(Qt::WA_UnderMouse, false);
        button->update();
    }
}

void FloatingBallDrawer::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setOpacity(expansion_);
    paintGlass(painter, QRectF(rect()), effect_, 10.0);
}

void FloatingBallDrawer::hideEvent(QHideEvent* event) {
    anim_->stop();
    expanded_ = false;
    pointerInside_ = false;
    clearPressedButtons();
    setExpansionProgress(0.0);
    QWidget::hideEvent(event);
    emit drawerHidden();
}

void FloatingBallDrawer::enterEvent(QEnterEvent* event) {
    pointerInside_ = true;
    emit drawerEntered();
    QWidget::enterEvent(event);
}

void FloatingBallDrawer::leaveEvent(QEvent* event) {
    pointerInside_ = false;
    emit drawerLeft();
    QWidget::leaveEvent(event);
}

void FloatingBallDrawer::contextMenuEvent(QContextMenuEvent* event) {
    emit contextMenuRequested(event->globalPos());
    event->accept();
}

bool FloatingBallDrawer::eventFilter(QObject* watched, QEvent* event) {
    if (watched == moreButton_ && moreButton_) {
        if (event->type() == QEvent::Enter) {
            const QPoint anchor(moreButton_->mapToGlobal(moreButton_->rect().center()).x(), geometry().bottom() + 5);
            emit moreHovered(anchor);
        } else if (event->type() == QEvent::Leave) {
            emit moreLeft();
        }
    }
    return QWidget::eventFilter(watched, event);
}

DesktopMorePanel::DesktopMorePanel(QWidget* ownerWindow, QString effect)
    : QWidget(nullptr, kPopupFlags), owner_(ownerWindow), effect_(std::move(effect)) {
    setObjectName(QStringLiteral("desktopMorePanel"));
    setAccessibleName(QStringLiteral("更多工具"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setFocusPolicy(Qt::NoFocus);

    adjustButton_ = new MoreAdjustButton(this);
    connect(adjustButton_, &QToolButton::clicked, this, [this]() {
        hide();
        emit adjustRequested();
    });

    leaveTimer_ = new QTimer(this);
    leaveTimer_->setSingleShot(true);
    leaveTimer_->setInterval(100);
    connect(leaveTimer_, &QTimer::timeout, this, [this]() {
        if (!pointerInside_) {
            hide();
        }
    });

    rebuildLayout();
    if (auto* app = QApplication::instance()) {
        app->installEventFilter(this);
    }
}

DesktopMorePanel::~DesktopMorePanel() {
    if (auto* app = QApplication::instance()) {
        app->removeEventFilter(this);
    }
}

void DesktopMorePanel::setGlassEffect(const QString& effect) {
    if (effect_ != effect) {
        effect_ = effect;
        update();
    }
}

void DesktopMorePanel::setHistoryEntryEnabled(bool enabled) {
    historyEnabled_ = enabled;
    setActionKeys(rawKeys_);
}

void DesktopMorePanel::setActionKeys(const QStringList& moreKeys) {
    rawKeys_ = moreKeys;
    QStringList desired = rawKeys_;
    if (historyEnabled_ && !desired.contains(QStringLiteral("history_center"))) {
        desired.push_back(QStringLiteral("history_center"));
    }
    if (desired != effectiveKeys_) {
        for (auto* btn : buttons_) {
            btn->hide();
            btn->deleteLater();
        }
        buttons_.clear();
        effectiveKeys_ = desired;
        for (const QString& key : effectiveKeys_) {
            auto* btn = new DesktopActionButton(key, this);
            btn->setProperty("morePanelIcon", true);
            connect(btn, &QToolButton::clicked, this, [this, key]() {
                hide();
                emit actionRequested(key);
            });
            btn->show();
            buttons_.push_back(btn);
        }
    }
    rebuildLayout();
}

void DesktopMorePanel::rebuildLayout() {
    layout_ = computeMorePanelLayout(static_cast<int>(buttons_.size()), adjustButton_->sizeHint().width());
    setFixedSize(layout_.size);
    for (std::size_t i = 0; i < buttons_.size() && i < layout_.items.size(); ++i) {
        buttons_[i]->setGeometry(layout_.items[i]);
    }
    adjustButton_->setGeometry(layout_.adjust);
    adjustButton_->show();
    update();
}

void DesktopMorePanel::showAt(const QPoint& anchorGlobalPos, const QRect& workArea, const QRect& avoidGlobalRect) {
    rebuildLayout();
    move(computeMorePanelPosition(anchorGlobalPos, size(), workArea, avoidGlobalRect));
    show();
    raise();
}

void DesktopMorePanel::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF body(layout_.body);
    for (const auto& [spread, alpha] : std::array<std::pair<int, int>, 3>{{{5, 3}, {3, 5}, {1, 8}}}) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, alpha));
        painter.drawRoundedRect(body.adjusted(-spread, -spread, spread, spread), 8.0 + spread, 8.0 + spread);
    }
    paintGlass(painter, body, effect_, 8.0);
    if (layout_.dividerY.has_value()) {
        painter.setPen(QPen(QColor(QStringLiteral("#e5e5e5")), 1.0));
        painter.drawLine(12, *layout_.dividerY, width() - 12, *layout_.dividerY);
    }
}

void DesktopMorePanel::showEvent(QShowEvent* event) { opened_ = true; QWidget::showEvent(event); }

void DesktopMorePanel::hideEvent(QHideEvent* event) {
    leaveTimer_->stop();
    pointerInside_ = false;
    const bool wasOpen = opened_;
    opened_ = false;
    QWidget::hideEvent(event);
    if (wasOpen) {
        emit panelClosed();
    }
}

void DesktopMorePanel::enterEvent(QEnterEvent* event) {
    pointerInside_ = true;
    leaveTimer_->stop();
    emit panelEntered();
    QWidget::enterEvent(event);
}

void DesktopMorePanel::leaveEvent(QEvent* event) {
    pointerInside_ = false;
    leaveTimer_->start();
    emit panelLeft();
    QWidget::leaveEvent(event);
}

void DesktopMorePanel::contextMenuEvent(QContextMenuEvent* event) {
    emit contextMenuRequested(event->globalPos());
    event->accept();
}

bool DesktopMorePanel::eventFilter(QObject* watched, QEvent* event) {
    if (isVisible()) {
        if (watched == owner_ && event->type() == QEvent::Hide) {
            hide();
        } else if (event->type() == QEvent::MouseButtonPress) {
            const QPoint pt = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
            if (!geometry().contains(pt) && (!owner_ || !owner_->geometry().contains(pt))) {
                hide();
            }
        }
    }
    return false;
}

}  // namespace swooframe::ui
