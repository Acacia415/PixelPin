#include "ui/pin/pin_viewport_transform.hpp"

#include <algorithm>
#include <optional>

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>

#include "ui/pin/pin_window.hpp"

namespace swooframe::ui {
namespace {

class PenetrationDragHandle final : public QWidget {
public:
    PenetrationDragHandle(PinWindow* pin, QWidget* parent) : QWidget(parent), pin_(pin) {
        setObjectName(QStringLiteral("penetrationDragHandle"));
        setFixedSize(56, 24);
        setCursor(Qt::SizeAllCursor);
        setToolTip(QStringLiteral("按住并拖动可移动穿透中的贴图"));
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(QColor(247, 247, 247));
        painter.setPen(QPen(QColor(221, 221, 221), 1));
        painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 4, 4);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(119, 119, 119));
        for (const int x : {8, 13}) {
            for (const int y : {7, 12, 17}) painter.drawEllipse(QPointF(x, y), 1.4, 1.4);
        }
        auto bold = font();
        bold.setPixelSize(12);
        bold.setBold(true);
        painter.setFont(bold);
        painter.setPen(QColor(51, 51, 51));
        painter.drawText(QRect(20, 0, width() - 24, height()), Qt::AlignVCenter | Qt::AlignLeft,
                         QStringLiteral("移动"));
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return QWidget::mousePressEvent(event);
        dragLastGlobal_ = event->globalPosition().toPoint();
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (!dragLastGlobal_) return QWidget::mouseMoveEvent(event);
        const auto now = event->globalPosition().toPoint();
        const auto delta = now - *dragLastGlobal_;
        dragLastGlobal_ = now;
        if (pin_ && !delta.isNull()) pin_->move(pin_->pos() + delta);
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return QWidget::mouseReleaseEvent(event);
        dragLastGlobal_.reset();
        event->accept();
    }

private:
    QPointer<PinWindow> pin_;
    std::optional<QPoint> dragLastGlobal_;
};

}  // namespace

QPoint placePenetrationBar(const QRect& content, const QSize& bar, const QRect& screen, int gap) noexcept {
    const int above = content.top() - bar.height() - gap;
    if (!screen.isValid()) return {content.left(), above};
    const int below = content.bottom() + 1 + gap;
    const int screenBottom = screen.bottom() + 1;
    int y = above;
    if (y < screen.top()) y = below + bar.height() <= screenBottom ? below : screen.top();
    const int maxX = screen.left() + std::max(0, screen.width() - bar.width());
    const int maxY = screen.top() + std::max(0, screen.height() - bar.height());
    return {std::clamp(content.left(), screen.left(), maxX), std::clamp(y, screen.top(), maxY)};
}

PinPenetrationBar::PinPenetrationBar(PinWindow* ownerPin)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint), pin_(ownerPin) {
    setObjectName(QStringLiteral("pinPenetrationBar"));
    setWindowTitle(QStringLiteral("Swooframe 穿透控制条"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    auto* outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("penetrationBar"));
    panel->setStyleSheet(QStringLiteral("QFrame#penetrationBar { background-color: rgba(255,255,255,245);"
                                        "border: 1px solid #dddddd; border-radius: 6px; }"));
    auto* row = new QHBoxLayout(panel);
    row->setContentsMargins(8, 4, 8, 4);
    row->setSpacing(8);
    row->addWidget(new PenetrationDragHandle(ownerPin, panel));

    auto* separator = new QFrame(panel);
    separator->setFrameShape(QFrame::VLine);
    separator->setStyleSheet(QStringLiteral("color:#dddddd;"));
    row->addWidget(separator);

    auto* title = new QLabel(QStringLiteral("透明度"), panel);
    title->setStyleSheet(QStringLiteral("color:#555555; font-size:12px;"));
    row->addWidget(title);

    slider_ = new QSlider(Qt::Horizontal, panel);
    slider_->setRange(10, 100);
    slider_->setSingleStep(1);
    slider_->setPageStep(5);
    slider_->setFixedHeight(22);
    slider_->setMinimumWidth(112);
    slider_->setToolTip(QStringLiteral("鼠标穿透透明度"));
    row->addWidget(slider_);

    percentLabel_ = new QLabel(QStringLiteral("50%"), panel);
    percentLabel_->setMinimumWidth(34);
    percentLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    percentLabel_->setStyleSheet(QStringLiteral("color:#3388ff; font-size:12px;"));
    row->addWidget(percentLabel_);

    exitButton_ = new QPushButton(QStringLiteral("退出鼠标穿透"), panel);
    exitButton_->setCursor(Qt::PointingHandCursor);
    exitButton_->setToolTip(QStringLiteral("退出鼠标穿透并恢复原透明度"));
    exitButton_->setStyleSheet(QStringLiteral(
        "QPushButton { background:white; color:#333333; border:1px solid #dddddd;"
        "border-radius:4px; padding:3px 9px; font-size:12px; }"
        "QPushButton:hover { background:#eef5ff; border-color:#3388ff; }"));
    row->addWidget(exitButton_);
    outer->addWidget(panel);
    connect(slider_, &QSlider::valueChanged, this, [this](int percent) {
        if (pin_) pin_->setPinOpacityPercent(percent, false);
    });
    connect(exitButton_, &QPushButton::clicked, this, [this]() {
        if (pin_) pin_->setClickThrough(false);
    });
    adjustSize();
    syncFromPin();
}

void PinPenetrationBar::syncFromPin() {
    if (!pin_) return;
    const QSignalBlocker blocked(slider_);
    const int percent = pin_->pinOpacityPercent();
    slider_->setValue(percent);
    percentLabel_->setText(QStringLiteral("%1%").arg(percent));
}

}  // namespace swooframe::ui
