#include "annotation_subbar.hpp"

#include "ui/toolbar/toolbar_item_widgets.hpp"

namespace swooframe::ui {

void AnnotationSubBar::buildEraserControls() {
    eraserBrush_ = new SubPillButton(QStringLiteral("涂抹"), this);
    eraserRect_ = new SubPillButton(QStringLiteral("矩形"), this);
    eraserDivider_ = new ToolbarDividerWidget(this, 24);
    const auto choose = [this](bool rect) {
        auto next = style_;
        next.eraserRectangle = rect;
        emitUpdatedStyle(next);
    };
    connect(eraserBrush_, &QAbstractButton::clicked, this, [choose] { choose(false); });
    connect(eraserRect_, &QAbstractButton::clicked, this, [choose] { choose(true); });
}

void AnnotationSubBar::syncEraserControls(bool active) {
    eraserBrush_->setVisible(active);
    eraserBrush_->setSelectedState(!style_.eraserRectangle);
    eraserRect_->setVisible(active);
    eraserRect_->setSelectedState(style_.eraserRectangle);
    eraserDivider_->setVisible(active);
    btnClear_->setVisible(active);
}

}  // namespace swooframe::ui
