#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QPoint>
#include <QPointer>

namespace swooframe::ui {

class PinWindow;

class PinMultiSelection {
public:
    static PinMultiSelection& instance();
    bool contains(const PinWindow& pin) const;
    void recordActive(PinWindow& pin, bool holdingModifier);
    void toggle(PinWindow& pin);
    void remove(PinWindow& pin);
    void clear();
    void release(PinWindow& pin, bool left, bool moved, bool holdingModifier, bool isSelectionClick);
    void restoreAfterDoubleClick(PinWindow& pin);
    void beginDrag(PinWindow& leader);
    void movePeers(PinWindow& leader, const QPoint& delta);
    void endDrag();
    void scalePeers(PinWindow& leader, double delta);
    void fadePeers(PinWindow& leader, int delta);
    QList<QPointer<PinWindow>> activeGroup(const PinWindow& leader) const;

private:
    struct DragStart { QPointer<PinWindow> pin; QPoint position; };
    QList<QPointer<PinWindow>> selected_, recentMembers_;
    QList<DragStart> dragStarts_;
    QPointer<PinWindow> lastActive_, recentOwner_;
    QElapsedTimer recentClear_;
};

}  // namespace swooframe::ui
