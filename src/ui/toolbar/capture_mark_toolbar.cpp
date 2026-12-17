#include "ui/toolbar/capture_main_toolbar.hpp"

#include <algorithm>

#include <QHBoxLayout>

namespace swooframe::ui {

void CaptureMainToolbar::setVisibleToolSlots(const QString& raw) {
    const auto columns = parseMarkToolbarColumns(raw);
    if (columns == toolColumns_) return;

    QStringList heads;
    for (std::size_t index = 0; index < columns.size(); ++index) {
        const auto& column = columns[index];
        const auto previous = columnHeads_.value(static_cast<qsizetype>(index));
        if (column.contains(activeSlot_)) heads.push_back(activeSlot_);
        else heads.push_back(column.contains(previous) ? previous : column.front());
    }
    toolColumns_ = columns;
    columnHeads_ = std::move(heads);
    relayoutToolColumns();
    if (!activeSlot_.isEmpty() && !columnHeads_.contains(activeSlot_)) {
        syncAnnotationState({}, style_, undoButton_->isEnabled());
    }
}

void CaptureMainToolbar::relayoutToolColumns() {
    for (const auto& [slot, button] : toolButtons_) {
        mainRow_->removeWidget(button);
        button->hide();
        button->setGrouped(false);
    }
    for (qsizetype index = 0; index < columnHeads_.size(); ++index) {
        auto* button = toolButton(columnHeads_[index]);
        button->setGrouped(toolColumns_[static_cast<std::size_t>(index)].size() > 1);
        mainRow_->insertWidget(static_cast<int>(index) + (grip_ ? 1 : 0), button);
        button->show();
    }
    divLeft_->setVisible(!toolColumns_.empty());
    adjustSize();
    update();
}

void CaptureMainToolbar::cycleToolSubmode(const QString& slot) {
    using contracts::AnnotationKind;
    using contracts::MosaicShape;

    auto next = style_;
    bool wrapped = true;
    if (slot == QStringLiteral("geometry")) {
        wrapped = next.geometryKind == AnnotationKind::Ellipse;
        next.geometryKind = wrapped ? AnnotationKind::Rectangle : AnnotationKind::Ellipse;
    } else if (slot == QStringLiteral("pencil")) {
        wrapped = next.pencilKind == AnnotationKind::Highlighter;
        next.pencilKind = wrapped ? AnnotationKind::Brush : AnnotationKind::Highlighter;
    } else if (slot == QStringLiteral("arrow")) {
        wrapped = next.arrowKind == AnnotationKind::Polyline;
        if (wrapped) next.arrowKind = AnnotationKind::Arrow;
        else next.arrowKind = next.arrowKind == AnnotationKind::Line ? AnnotationKind::Polyline : AnnotationKind::Line;
    } else if (slot == QStringLiteral("text")) {
        wrapped = next.watermarkMode;
        next.watermarkMode = !wrapped;
    } else if (slot == QStringLiteral("mosaic")) {
        wrapped = next.automaticMosaic;
        if (wrapped) {
            next.automaticMosaic = false;
            next.coreStyle.mosaicShape = MosaicShape::Rectangle;
        } else if (next.coreStyle.mosaicShape == MosaicShape::Ellipse) {
            next.coreStyle.mosaicShape = MosaicShape::Brush;
        } else if (next.coreStyle.mosaicShape == MosaicShape::Brush) {
            next.automaticMosaic = true;
        } else {
            next.coreStyle.mosaicShape = MosaicShape::Ellipse;
        }
    } else if (slot == QStringLiteral("eraser")) {
        wrapped = next.eraserRectangle;
        next.eraserRectangle = !wrapped;
    } else if (slot == QStringLiteral("spotlight")) {
        wrapped = next.spotlightKind == AnnotationKind::Spotlight;
        next.spotlightKind = wrapped ? AnnotationKind::MagnifierLens : AnnotationKind::Spotlight;
    }

    QString target = slot;
    if (wrapped) {
        const auto column = std::ranges::find_if(toolColumns_, [&slot](const auto& items) { return items.contains(slot); });
        if (column != toolColumns_.end() && column->size() > 1) {
            target = column->at((column->indexOf(slot) + 1) % column->size());
        }
    }
    const bool changedTool = activeSlot_ != target;
    syncAnnotationState(target, next, undoButton_->isEnabled());
    emit styleChanged(next);
    if (changedTool) emit toolSelected(target);
}

}  // namespace swooframe::ui
