#include "ui/desktop/fixed_toolbar_widget.hpp"

#include <algorithm>
#include <cmath>

#include <QGraphicsDropShadowEffect>
#include <QGraphicsPathItem>
#include <QGraphicsScene>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include "ui/foundation/dwm_glass_helper.hpp"

namespace swooframe::ui {

namespace {

constexpr Qt::WindowFlags kFixedBarFlags =
    Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
    | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint;

class FixedToolbarCloseButton final : public QToolButton {
public:
    explicit FixedToolbarCloseButton(FixedToolbarWidget* owner)
        : QToolButton(owner), owner_(owner) {
        setAccessibleName(QStringLiteral("关闭菜单"));
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::ArrowCursor);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setMouseTracking(true);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        if (!owner_ || !owner_->isHeaderHovered()) return;
        const QRect glyph = owner_->toolbarLayout().closeGlyph.translated(-pos()).adjusted(3, 3, -3, -3);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(underMouse() ? QStringLiteral("#ee5555") : QStringLiteral("#888888")),
                      2.0, Qt::SolidLine, Qt::SquareCap, Qt::BevelJoin));
        p.drawLine(glyph.topLeft(), glyph.bottomRight());
        p.drawLine(glyph.topRight(), glyph.bottomLeft());
    }
    void enterEvent(QEnterEvent* event) override { if (owner_) owner_->update(); update(); QToolButton::enterEvent(event); }
    void leaveEvent(QEvent* event) override { if (owner_) owner_->update(); update(); QToolButton::leaveEvent(event); }

private:
    FixedToolbarWidget* owner_ = nullptr;
};

QPixmap renderFixedToolbarShadow(const FixedToolbarLayout& layout, qreal ratio) {
    const qreal safeRatio = std::max(1.0, ratio);
    QImage image(
        static_cast<int>(std::ceil(layout.size.width() * safeRatio)),
        static_cast<int>(std::ceil(layout.size.height() * safeRatio)),
        QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(safeRatio);
    image.fill(Qt::transparent);

    QPainterPath path;
    path.addRoundedRect(QRectF(layout.body), 12.0, 12.0);
    QGraphicsScene scene;
    auto* item = scene.addPath(path, QPen(Qt::NoPen), QBrush(Qt::white));
    auto* effect = new QGraphicsDropShadowEffect();
    effect->setOffset(0.0, 0.0);
    effect->setBlurRadius(16.0 * safeRatio);
    effect->setColor(QColor(0, 0, 0, 60));
    item->setGraphicsEffect(effect);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF bounds(0.0, 0.0, layout.size.width(), layout.size.height());
    scene.render(&painter, bounds, bounds, Qt::IgnoreAspectRatio);
    painter.setCompositionMode(QPainter::CompositionMode_Clear);
    painter.fillPath(path, Qt::transparent);
    painter.end();
    scene.clear();
    return QPixmap::fromImage(image);
}

}  // namespace

FixedToolbarWidget::FixedToolbarWidget(QWidget* parent)
    : QWidget(parent, kFixedBarFlags) {
    setObjectName(QStringLiteral("fixedDesktopToolbar"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setFocusPolicy(Qt::NoFocus);

    grip_ = new FloatingBallWidget(this, true);
    connect(grip_, &FloatingBallWidget::positionChanged, this, &FixedToolbarWidget::positionChanged);
    connect(grip_, &FloatingBallWidget::contextMenuRequested, this, &FixedToolbarWidget::contextMenuRequested);

    closeButton_ = new FixedToolbarCloseButton(this);
    connect(closeButton_, &QToolButton::clicked, this, [this]() {
        emit closeRequested(mapToGlobal(layout_.closeGlyph.bottomRight()));
    });

    setActionKeys({QStringLiteral("screenshot"), QStringLiteral("pin"), QStringLiteral("delayScreenshot")}, true);
}

void FixedToolbarWidget::setGlassEffect(const QString& effect) {
    if (effect_ != effect) {
        effect_ = effect;
        grip_->setGlassEffect(effect);
        update();
    }
}

void FixedToolbarWidget::setActionKeys(const QStringList& alwaysShowKeys, bool includeMoreButton) {
    for (auto* btn : buttons_) {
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
        btn->setProperty("fixedToolbarIcon", true);
        if (key == QStringLiteral("__more__")) {
            moreButton_ = btn;
            btn->installEventFilter(this);
            connect(btn, &QToolButton::clicked, this, &FixedToolbarWidget::moreClicked);
        } else {
            connect(btn, &QToolButton::clicked, this, [this, key]() { emit actionRequested(key); });
        }
        buttons_.push_back(btn);
    }

    layout_ = computeFixedToolbarLayout(static_cast<int>(buttons_.size()));
    setFixedSize(layout_.size);
    grip_->setGeometry(layout_.grip);
    grip_->show();
    for (std::size_t i = 0; i < buttons_.size() && i < layout_.buttons.size(); ++i) {
        buttons_[i]->setGeometry(layout_.buttons[i]);
        buttons_[i]->show();
    }
    closeButton_->setGeometry(layout_.closeHit);
    closeButton_->show();
    closeButton_->raise();
    cachedShadow_ = QPixmap();
    update();
}

QPixmap FixedToolbarWidget::ensureShadowPixmap() {
    const qreal dpr = std::max(1.0, devicePixelRatioF());
    if (cachedShadow_.isNull() || cachedShadowSize_ != size() || std::abs(cachedShadowDpr_ - dpr) > 1e-3) {
        cachedShadow_ = renderFixedToolbarShadow(layout_, dpr);
        cachedShadowSize_ = size();
        cachedShadowDpr_ = dpr;
    }
    return cachedShadow_;
}

void FixedToolbarWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.save();
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(layout_.closeSensor, QColor(0, 0, 0, 1));
    painter.restore();

    painter.drawPixmap(0, 0, ensureShadowPixmap());
    const QRectF body(layout_.body);
    QPainterPath clip;
    clip.addRoundedRect(body, 12.0, 12.0);
    painter.save();
    painter.setClipPath(clip);
    const QRectF material = body.adjusted(-1.0, -1.0, 1.0, 1.0);
    paintGlass(painter, material, effect_, 12.0, false);
    painter.setClipRect(layout_.grip, Qt::IntersectClip);
    paintGlass(painter, material, effect_, 12.0, true);
    painter.restore();
}

void FixedToolbarWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    applyNativeBackdrop(this, QStringLiteral("solid"));
}

void FixedToolbarWidget::enterEvent(QEnterEvent* event) {
    headerHovered_ = true;
    update();
    closeButton_->update();
    QWidget::enterEvent(event);
}

void FixedToolbarWidget::leaveEvent(QEvent* event) {
    headerHovered_ = false;
    update();
    closeButton_->update();
    QWidget::leaveEvent(event);
}

void FixedToolbarWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        emit contextMenuRequested(event->globalPosition().toPoint());
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

bool FixedToolbarWidget::eventFilter(QObject* watched, QEvent* event) {
    if (watched == moreButton_ && moreButton_) {
        if (event->type() == QEvent::Enter) {
            emit moreRequested(mapToGlobal(layout_.moreAnchor()), layout_.body.translated(pos()));
        } else if (event->type() == QEvent::Leave) {
            emit moreLeft();
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace swooframe::ui
