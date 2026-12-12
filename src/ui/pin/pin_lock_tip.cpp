#include "ui/pin/pin_window.hpp"

#include <QHBoxLayout>
#include <QLabel>

namespace pixelpin::ui {

void PinWindow::showLockTip() {
    if (!settings_.pin_show_lock_tips || !isVisible() || closed_) return;
    if (!lockTip_) {
        lockTip_ = new QWidget(this, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
            Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        lockTip_->setObjectName(QStringLiteral("pinLockTip"));
        lockTip_->setAttribute(Qt::WA_TranslucentBackground);
        lockTip_->setAttribute(Qt::WA_ShowWithoutActivating);
        lockTip_->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* layout = new QHBoxLayout(lockTip_);
        layout->setContentsMargins(0, 0, 0, 0);
        lockTipText_ = new QLabel(lockTip_);
        lockTipText_->setAlignment(Qt::AlignCenter);
        lockTipText_->setStyleSheet(QStringLiteral(
            "QLabel {background: rgba(32, 34, 38, 218); color: #ffffff;"
            "border-radius: 6px; padding: 5px 12px; font-size: 12px;}"));
        layout->addWidget(lockTipText_);
        lockTipTimer_.setSingleShot(true);
        connect(&lockTipTimer_, &QTimer::timeout, lockTip_, &QWidget::hide);
    }
    lockTipText_->setText(viewport_.locked ? QStringLiteral("已锁定，右键点击解锁") : QStringLiteral("已解锁"));
    lockTip_->adjustSize();
    syncLockTip();
    lockTip_->show();
    lockTip_->raise();
    lockTipTimer_.start(1500);
}

void PinWindow::syncLockTip() {
    if (!lockTip_) return;
    if (!isVisible() || closed_ || !settings_.pin_show_lock_tips) {
        lockTipTimer_.stop();
        lockTip_->hide();
        return;
    }
    const auto bounds = globalContentRect();
    const int x = bounds.center().x() - lockTip_->width() / 2;
    const int y = bounds.height() >= lockTip_->height() + 20
        ? bounds.top() + 10 : bounds.center().y() - lockTip_->height() / 2;
    lockTip_->move(x, y);
}

}  // namespace pixelpin::ui
