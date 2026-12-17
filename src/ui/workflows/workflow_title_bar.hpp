#pragma once

#include <QMouseEvent>
#include <QWidget>
#include <QWindow>

namespace swooframe::ui {

class WorkflowTitleBar final : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void mousePressEvent(QMouseEvent* event) override {
        auto* handle = window()->windowHandle();
        if (event->button() == Qt::LeftButton && handle && handle->startSystemMove()) event->accept();
        else QWidget::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) {
            QWidget::mouseDoubleClickEvent(event);
            return;
        }
        if (window()->isMaximized()) window()->showNormal();
        else window()->showMaximized();
        event->accept();
    }
};

}  // namespace swooframe::ui
