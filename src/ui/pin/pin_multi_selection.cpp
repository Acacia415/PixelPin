#include "ui/pin/pin_multi_selection.hpp"
#include "ui/pin/pin_window.hpp"

#include <algorithm>
#include <utility>

#include <QApplication>

namespace swooframe::ui {
namespace {

bool available(const QPointer<PinWindow>& pin) {
    return pin && !pin->isClosed() && pin->isVisible() && !pin->isMinimized();
}

bool canMove(const PinWindow& pin) { return !pin.isLocked() || !(pin.settings().pin_lock_type & 1); }

}  // namespace

PinMultiSelection& PinMultiSelection::instance() {
    static PinMultiSelection selection;
    return selection;
}

bool PinMultiSelection::contains(const PinWindow& pin) const {
    return std::ranges::any_of(selected_, [&](const auto& selected) { return selected == &pin; });
}

void PinMultiSelection::recordActive(PinWindow& pin, bool holdingModifier) {
    if (holdingModifier && selected_.isEmpty() && available(lastActive_)) return;
    if (!pin.isClosed()) lastActive_ = &pin;
}

void PinMultiSelection::toggle(PinWindow& pin) {
    selected_.removeIf([](const auto& item) { return !available(item); });
    if (selected_.isEmpty() && available(lastActive_) && lastActive_ != &pin) {
        selected_.append(lastActive_);
        lastActive_->update();
    }
    if (!selected_.removeIf([&](const auto& item) { return item == &pin; })) selected_.append(&pin);
    lastActive_ = &pin;
    pin.update();
}

void PinMultiSelection::remove(PinWindow& pin) {
    if (selected_.removeIf([&](const auto& item) { return !item || item == &pin; })) pin.update();
    dragStarts_.removeIf([&](const auto& start) { return !start.pin || start.pin == &pin; });
}

void PinMultiSelection::clear() {
    const auto selection = std::exchange(selected_, {});
    recentMembers_.clear();
    recentOwner_.clear();
    endDrag();
    for (const auto& pin : selection) if (pin) pin->update();
}

void PinMultiSelection::release(
    PinWindow& pin, bool left, bool moved, bool holdingModifier, bool isSelectionClick) {
    endDrag();
    if (holdingModifier || isSelectionClick) return;
    if (!contains(pin)) {
        clear();
    } else if (left && !moved) {
        const auto selection = activeGroup(pin);
        clear();
        if (selection.size() >= 2) {
            recentMembers_ = selection;
            recentOwner_ = &pin;
            recentClear_.start();
        }
    }
    if (selected_.isEmpty()) recordActive(pin, false);
}

void PinMultiSelection::restoreAfterDoubleClick(PinWindow& pin) {
    if (recentOwner_ == &pin && selected_.isEmpty() && recentClear_.isValid() &&
        recentClear_.elapsed() <= std::max(250, QApplication::doubleClickInterval())) {
        recentMembers_.removeIf([](const auto& item) { return !available(item); });
        if (recentMembers_.size() >= 2) {
            selected_ = recentMembers_;
            for (const auto& member : selected_) member->update();
        }
    }
    recentMembers_.clear();
    recentOwner_.clear();
}

QList<QPointer<PinWindow>> PinMultiSelection::activeGroup(const PinWindow& leader) const {
    if (!contains(leader)) return {};
    auto group = selected_;
    group.removeIf([](const auto& item) { return !available(item); });
    return group.size() >= 2 ? group : QList<QPointer<PinWindow>>{};
}

void PinMultiSelection::beginDrag(PinWindow& leader) {
    endDrag();
    for (const auto& peer : activeGroup(leader)) {
        if (peer != &leader) dragStarts_.append({peer, peer->pos()});
    }
}

void PinMultiSelection::movePeers(PinWindow& leader, const QPoint& delta) {
    if (!contains(leader)) return;
    for (const auto& [pin, position] : dragStarts_) {
        if (!available(pin) || !canMove(*pin) || pin->pos() == position + delta) continue;
        if (pin->thumbnail_.collapsed) pin->thumbnail_.movedWhileCollapsed = true;
        pin->move(position + delta);
    }
}

void PinMultiSelection::endDrag() { dragStarts_.clear(); }

void PinMultiSelection::scalePeers(PinWindow& leader, double delta) {
    for (const auto& peer : activeGroup(leader)) {
        if (peer == &leader || !canMove(*peer)) continue;
        if (peer->isThumbnailCollapsed() && !peer->settings().pin_wheel_zoom_in_thumbnail) continue;
        peer->setZoom(peer->zoom() + delta);
    }
}

void PinMultiSelection::fadePeers(PinWindow& leader, int delta) {
    for (const auto& peer : activeGroup(leader)) {
        if (peer != &leader && canMove(*peer)) peer->setPinOpacityPercent(peer->pinOpacityPercent() + delta, false);
    }
}

}  // namespace swooframe::ui
