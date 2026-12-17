#include "ui/pin/pin_window.hpp"

#include <QHBoxLayout>
#include <QLabel>

namespace swooframe::ui {

void PinWindow::showLockTip() {
    if (!settings_.pin_show_lock_tips) return;
    showPinTip(viewport_.locked ? QStringLiteral("已锁定，右键点击解锁") : QStringLiteral("已解锁"));
}

void PinWindow::showPinTip(const QString& message) {
    if (!isVisible() || closed_) return;
    if (!pinTip_) {
        pinTip_ = new QWidget(this, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
            Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        pinTip_->setObjectName(QStringLiteral("pinLockTip"));
        pinTip_->setAttribute(Qt::WA_TranslucentBackground);
        pinTip_->setAttribute(Qt::WA_ShowWithoutActivating);
        pinTip_->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* layout = new QHBoxLayout(pinTip_);
        layout->setContentsMargins(0, 0, 0, 0);
        pinTipText_ = new QLabel(pinTip_);
        pinTipText_->setAlignment(Qt::AlignCenter);
        pinTipText_->setStyleSheet(QStringLiteral(
            "QLabel {background: rgba(32, 34, 38, 218); color: #ffffff;"
            "border-radius: 6px; padding: 5px 12px; font-size: 12px;}"));
        layout->addWidget(pinTipText_);
        pinTipTimer_.setSingleShot(true);
        connect(&pinTipTimer_, &QTimer::timeout, pinTip_, &QWidget::hide);
    }
    pinTipText_->setText(message);
    pinTip_->adjustSize();
    syncPinTip();
    pinTip_->show();
    pinTip_->raise();
    pinTipTimer_.start(1500);
}

void PinWindow::syncPinTip() {
    if (!pinTip_) return;
    if (!isVisible() || closed_) {
        pinTipTimer_.stop();
        pinTip_->hide();
        return;
    }
    const auto bounds = globalContentRect();
    const int x = bounds.center().x() - pinTip_->width() / 2;
    const int y = bounds.height() >= pinTip_->height() + 20
        ? bounds.top() + 10 : bounds.center().y() - pinTip_->height() / 2;
    pinTip_->move(x, y);
}

}  // namespace swooframe::ui
