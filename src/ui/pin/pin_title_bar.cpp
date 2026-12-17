#include "ui/pin/pin_title_bar.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/pin/pin_window_chrome.hpp"

#include <algorithm>

#include <QFocusEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QStyle>

namespace swooframe::ui {

PinTitleBar::PinTitleBar(PinWindow& pin) : QLineEdit(&pin), pin_(pin) {
    setObjectName(QStringLiteral("pinTitleBar"));
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint |
                   (pin.isAlwaysOnTop() ? Qt::WindowStaysOnTopHint : Qt::WindowFlags{}));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAlignment(Qt::AlignCenter);
    setPlaceholderText(QStringLiteral("输入标题"));
    setReadOnly(true);
    setProperty("editing", false);
    setStyleSheet(QStringLiteral(
        "QLineEdit { background: rgba(34, 38, 44, 216); color: #ffffff; "
        "border: 1px solid rgba(255, 255, 255, 45); border-radius: 5px; padding: 2px 8px; font-size: 12px; }"
        "QLineEdit[editing='true'] { background: rgba(255, 255, 255, 248); color: #1f2329; border: 1px solid #3388ff; }"));
}

void PinTitleBar::setEditing(bool editing) {
    setReadOnly(!editing);
    setProperty("editing", editing);
    style()->unpolish(this);
    style()->polish(this);
    setAttribute(Qt::WA_ShowWithoutActivating, !editing);
}

void PinTitleBar::displayTitle(const QString& title) {
    setEditing(false);
    setText(title);
    deselect();
    sync();
}

void PinTitleBar::beginEdit() {
    previousTitle_ = text();
    setEditing(true);
    sync();
    activateWindow();
    setFocus();
    selectAll();
}

void PinTitleBar::sync() {
    const bool visible = pin_.isVisible() && !pin_.isClosed() && !pin_.isMinimized();
    applyPinTopmost(*this, pin_.isAlwaysOnTop());
    constexpr int editCharacters = 17;
    const QFontMetrics metrics(font());
    const int xWidth = std::max(1, metrics.horizontalAdvance(u'x'));
    const int textWidth = metrics.horizontalAdvance(text());
    const int chrome = std::max(16, sizeHint().width() - editCharacters * xWidth);
    const int body = isReadOnly() ? std::max(1, textWidth) :
                     std::max(textWidth, std::max(editCharacters, int(text().size())) * xWidth);
    const int width = std::max(isReadOnly() ? 32 : 48, chrome + body);
    const int height = std::max(22, sizeHint().height());
    const QRect pin = pin_.geometry();
    const int inset = PinWindow::kShadowMargin / 2;
    const int y = pin_.settings().pin_title_position == 1 ? pin.top() + inset - (height - 1)
                                                          : pin.bottom() - inset;
    setGeometry(pin.left() + pin.width() / 2 - width / 2, y, width, height);
    if (visible) {
        if (!isVisible()) show();
        raise();
    } else {
        hide();
    }
}

void PinTitleBar::commit() {
    if (isReadOnly()) return;
    setEditing(false);
    pin_.setPinTitle(text());
}

void PinTitleBar::keyPressEvent(QKeyEvent* event) {
    if (!isReadOnly()) {
        const int key = event->key();
        if (key == Qt::Key_Escape) setText(previousTitle_);
        if (key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter) {
            commit();
            event->accept();
            return;
        }
    }
    QLineEdit::keyPressEvent(event);
}

void PinTitleBar::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && isReadOnly() &&
        (!pin_.isLocked() || !(pin_.settings().pin_lock_type & 1))) {
        beginEdit();
        event->accept();
        return;
    }
    QLineEdit::mouseDoubleClickEvent(event);
}

void PinTitleBar::focusOutEvent(QFocusEvent* event) {
    QLineEdit::focusOutEvent(event);
    commit();
}

void PinWindow::setPinTitle(const QString& title) {
    const bool changed = pinTitle_ != title;
    pinTitle_ = title;
    setWindowTitle(title.isEmpty() ? QStringLiteral("Swooframe 贴图") : title);
    auto* bar = findChild<PinTitleBar*>(QStringLiteral("pinTitleBar"), Qt::FindDirectChildrenOnly);
    if (title.isEmpty()) {
        if (bar) {
            bar->displayTitle({});
            bar->setObjectName(QStringLiteral("retiredPinTitleBar"));
            bar->hide();
            bar->deleteLater();
        }
    } else {
        if (!bar) bar = new PinTitleBar(*this);
        bar->displayTitle(title);
    }
    if (changed) emit stateChanged();
}

void PinWindow::editPinTitle() {
    if (viewport_.locked && (settings_.pin_lock_type & 1)) return;
    auto* bar = findChild<PinTitleBar*>(QStringLiteral("pinTitleBar"), Qt::FindDirectChildrenOnly);
    if (!bar) bar = new PinTitleBar(*this);
    if (bar->isReadOnly()) bar->beginEdit();
}

}  // namespace swooframe::ui
