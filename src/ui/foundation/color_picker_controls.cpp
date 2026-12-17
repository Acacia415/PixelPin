#include "ui/foundation/color_picker_controls.hpp"

#include <algorithm>
#include <cmath>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QWheelEvent>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::ui {

namespace {
constexpr double kSliderWheelStep = 0.01;
constexpr qint64 kMaxFormatFileBytes = 4096;

QString colorPickerStoragePath(const contracts::ISettingsStore* store, const char* name) {
    if (!store) return {};
    const auto path = store->storagePolicy().dataDirectory / name;
    return store->isStoragePathAllowed(path, true) ? QString::fromStdU16String(path.u16string()) : QString{};
}
}  // namespace

ColorFormatMode loadColorPickerFormat(const contracts::ISettingsStore* store) {
    const auto path = colorPickerStoragePath(store, "color_picker.json");
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() > kMaxFormatFileBytes)
        return ColorFormatMode::Hex;
    const auto bytes = file.read(kMaxFormatFileBytes + 1);
    if (bytes.size() > kMaxFormatFileBytes) return ColorFormatMode::Hex;
    const int mode = QJsonDocument::fromJson(bytes).object().value(QStringLiteral("format")).toInt();
    return mode >= 0 && mode <= 2 ? static_cast<ColorFormatMode>(mode) : ColorFormatMode::Hex;
}

void saveColorPickerFormat(const contracts::ISettingsStore* store, ColorFormatMode mode) {
    const auto path = colorPickerStoragePath(store, "color_picker.json");
    if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return;
    const auto data = QJsonDocument(QJsonObject{{QStringLiteral("format"), static_cast<int>(mode)}})
                          .toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) file.commit();
}

void configureClassicColorPickerStorage(const contracts::ISettingsStore* store) {
    const auto user = colorPickerStoragePath(store, "qt-settings/user");
    const auto system = colorPickerStoragePath(store, "qt-settings/system");
    if (user.isEmpty() || system.isEmpty()) return;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, user);
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, system);
    QSettings::setDefaultFormat(QSettings::IniFormat);
}

void paintCheckerboard(QPainter& painter, const QRectF& rect, int cell) {
    const int step = std::max(2, cell);
    painter.save();
    painter.setClipRect(rect);
    painter.fillRect(rect, Qt::white);
    const int left = static_cast<int>(std::floor(rect.left()));
    const int top = static_cast<int>(std::floor(rect.top()));
    const int right = static_cast<int>(std::ceil(rect.right()));
    const int bottom = static_cast<int>(std::ceil(rect.bottom()));
    const QColor gray(QStringLiteral("#bcbcbc"));
    for (int y = top; y <= bottom; y += step) {
        for (int x = left; x <= right; x += step) {
            if ((((x - left) / step) + ((y - top) / step)) % 2 != 0) {
                painter.fillRect(QRectF(x, y, step, step), gray);
            }
        }
    }
    painter.restore();
}

QIcon makeColorSwatchIcon(const QColor& color, QSize size) {
    QPixmap pixmap(size);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    const QRectF area(0.0, 0.0, std::max(1, size.width() - 2), std::max(1, size.height() - 2));
    paintCheckerboard(p, area);
    p.fillRect(area, color);
    return QIcon(pixmap);
}

ColorPickerState::ColorPickerState(const QColor& initial) {
    const QColor valid = initial.isValid() ? initial : QColor(QStringLiteral("#ff3388ff"));
    opacity_ = std::clamp(static_cast<int>(std::floor(valid.alphaF() * 100.0 + 0.5)), 0, 100);
    setColor(valid);
}

QColor ColorPickerState::color() const noexcept {
    return QColor::fromHsvF(
        static_cast<float>(hue_),
        static_cast<float>(saturation_),
        static_cast<float>(value_),
        static_cast<float>(opacity_ / 100.0));
}

bool ColorPickerState::setColor(const QColor& c) noexcept {
    if (!c.isValid()) {
        return false;
    }
    if (c.hsvHueF() >= 0.0f) {
        hue_ = std::clamp(static_cast<double>(c.hsvHueF()), 0.0, 1.0);
    }
    saturation_ = std::clamp(static_cast<double>(c.hsvSaturationF()), 0.0, 1.0);
    value_ = std::clamp(static_cast<double>(c.valueF()), 0.0, 1.0);
    return true;
}

void ColorPickerState::setSv(double saturation, double value) noexcept {
    saturation_ = std::clamp(saturation, 0.0, 1.0);
    value_ = std::clamp(value, 0.0, 1.0);
}

void ColorPickerState::setHue(double hue) noexcept { hue_ = std::clamp(hue, 0.0, 1.0); }
void ColorPickerState::setOpacity(int opacityPercent) noexcept { opacity_ = std::clamp(opacityPercent, 0, 100); }

bool ColorPickerState::setHex(const QString& hexText) noexcept {
    static const QRegularExpression kHexRegex(QStringLiteral("^#[0-9a-fA-F]{6}$"));
    return kHexRegex.match(hexText).hasMatch() && setColor(QColor(hexText));
}

bool ColorPickerState::setChannels(ColorFormatMode mode, const std::array<int, 3>& values) noexcept {
    if (mode == ColorFormatMode::Rgb) {
        return setColor(QColor(values[0], values[1], values[2]));
    }
    if (mode == ColorFormatMode::Hsv) {
        return setColor(QColor::fromHsv(values[0], values[1], values[2]));
    }
    return false;
}

std::array<int, 3> ColorPickerState::channels(ColorFormatMode mode) const noexcept {
    const QColor c = color();
    if (mode == ColorFormatMode::Rgb) {
        return {c.red(), c.green(), c.blue()};
    }
    return {static_cast<int>(hue_ * 360.0), c.hsvSaturation(), c.value()};
}

ColorPlaneWidget::ColorPlaneWidget(const ColorPickerState* state, QWidget* parent)
    : QWidget(parent), state_(state) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumSize(40, 40);
}

QRectF ColorPlaneWidget::planeRect() const noexcept {
    return QRectF(rect()).adjusted(8.0, 8.0, -8.0, -8.0);
}

void ColorPlaneWidget::paintEvent(QPaintEvent* /*event*/) {
    if (!state_) {
        return;
    }
    QPainter p(this);
    const QRectF r = planeRect();
    QLinearGradient horizontal(r.topLeft(), r.topRight());
    horizontal.setColorAt(0.0, Qt::white);
    horizontal.setColorAt(1.0, QColor::fromHsvF(static_cast<float>(state_->hue()), 1.0f, 1.0f));
    p.fillRect(r, horizontal);

    QLinearGradient vertical(r.topLeft(), r.bottomLeft());
    vertical.setColorAt(0.0, QColor(0, 0, 0, 0));
    vertical.setColorAt(1.0, Qt::black);
    p.fillRect(r, vertical);

    p.setRenderHint(QPainter::Antialiasing, true);
    const QPointF center(r.left() + state_->saturation() * r.width(), r.top() + (1.0 - state_->value()) * r.height());
    p.setBrush(QColor::fromHsvF(
        static_cast<float>(state_->hue()), static_cast<float>(state_->saturation()), static_cast<float>(state_->value())));
    p.setPen(QPen(Qt::gray, 3.0));
    p.drawEllipse(center, 5.0, 5.0);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(Qt::white, 2.0));
    p.drawEllipse(center, 5.0, 5.0);
}

void ColorPlaneWidget::chooseAt(const QPointF& pos) {
    const QRectF r = planeRect();
    if (r.width() > 0.0 && r.height() > 0.0) {
        emit svChanged(
            std::clamp((pos.x() - r.left()) / r.width(), 0.0, 1.0),
            std::clamp(1.0 - (pos.y() - r.top()) / r.height(), 0.0, 1.0));
    }
}

void ColorPlaneWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        chooseAt(event->position());
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void ColorPlaneWidget::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons().testFlag(Qt::LeftButton)) {
        chooseAt(event->position());
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

ColorSliderBar::ColorSliderBar(const ColorPickerState* state, bool isOpacity, QWidget* parent)
    : QWidget(parent), state_(state), isOpacity_(isOpacity) {
    setMinimumHeight(10);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

QRectF ColorSliderBar::trackRect() const noexcept { return QRectF(rect()).adjusted(8.0, 3.0, -8.0, -3.0); }

double ColorSliderBar::normalizedValue() const noexcept {
    return !state_ ? 0.0 : (isOpacity_ ? (state_->opacity() / 100.0) : state_->hue());
}

QColor ColorSliderBar::handleFillColor() const noexcept {
    if (!state_) {
        return Qt::white;
    }
    if (!isOpacity_) {
        return QColor::fromHsvF(static_cast<float>(state_->hue()), 1.0f, 1.0f);
    }
    const QColor base = state_->color();
    const double alpha = std::clamp(state_->opacity() / 100.0, 0.0, 1.0);
    return QColor::fromRgb(
        static_cast<int>(base.red() * alpha + (1.0 - alpha) * 255.0),
        static_cast<int>(base.green() * alpha + (1.0 - alpha) * 255.0),
        static_cast<int>(base.blue() * alpha + (1.0 - alpha) * 255.0));
}

void ColorSliderBar::paintEvent(QPaintEvent* /*event*/) {
    if (!state_) {
        return;
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = trackRect();
    if (r.width() <= 0.0 || r.height() <= 0.0) {
        return;
    }
    const qreal radius = std::min(3.5, r.height() / 2.0);
    QPainterPath trackPath;
    trackPath.addRoundedRect(r, radius, radius);
    p.save();
    p.setClipPath(trackPath);
    QLinearGradient gradient(r.topLeft(), r.topRight());
    if (isOpacity_) {
        paintCheckerboard(p, r);
        QColor c = state_->color();
        c.setAlpha(0);
        gradient.setColorAt(0.0, c);
        c.setAlpha(255);
        gradient.setColorAt(1.0, c);
    } else {
        for (int i = 0; i <= 6; ++i) {
            const double stop = i / 6.0;
            gradient.setColorAt(stop, QColor::fromHsvF(static_cast<float>(stop), 1.0f, 1.0f));
        }
    }
    p.fillRect(r, gradient);
    p.restore();

    const QPointF center(r.left() + r.width() * normalizedValue(), r.center().y());
    p.setBrush(handleFillColor());
    p.setPen(QPen(Qt::gray, 2.6));
    p.drawEllipse(center, 4.5, 4.5);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(Qt::white, 1.8));
    p.drawEllipse(center, 4.5, 4.5);
}

void ColorSliderBar::chooseAt(const QPointF& pos) {
    emit valueChanged(std::clamp((pos.x() - 8.0) / std::max(1, width() - 16), 0.0, 1.0));
}

void ColorSliderBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        chooseAt(event->position());
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void ColorSliderBar::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons().testFlag(Qt::LeftButton)) {
        chooseAt(event->position());
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void ColorSliderBar::wheelEvent(QWheelEvent* event) {
    const int deltaY = event->angleDelta().y();
    if (deltaY == 0) {
        event->ignore();
        return;
    }
    const double current = normalizedValue();
    const double target = std::clamp(current + (deltaY > 0 ? kSliderWheelStep : -kSliderWheelStep), 0.0, 1.0);
    if (std::abs(target - current) > 1e-12) {
        emit valueChanged(target);
    }
    event->accept();
}

}  // namespace swooframe::ui
