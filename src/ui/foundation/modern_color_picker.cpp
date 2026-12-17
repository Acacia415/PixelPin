#include "ui/foundation/modern_color_picker.hpp"

#include <algorithm>
#include <cmath>

#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPushButton>
#include <QScreen>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

namespace swooframe::ui {

namespace {

constexpr QPoint kPickWindowOffset(-2, -2);

QColor defaultSampleScreenColor(const QPoint& point) {
    QScreen* screen = QApplication::screenAt(point);
    if (!screen) {
        return {};
    }
    const QPoint local = point - screen->geometry().topLeft();
    const QImage image = screen->grabWindow(0, local.x(), local.y(), 1, 1).toImage();
    return image.isNull() ? QColor{} : image.pixelColor(0, 0);
}

QIcon makeEyedropperIcon() {
    QPixmap pixmap(18, 18);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(QStringLiteral("#444444")), 1.5));
    p.drawLine(4, 14, 13, 5);
    p.drawLine(10, 3, 15, 8);
    p.drawLine(3, 15, 6, 14);
    p.drawEllipse(QPointF(14.0, 4.0), 2.0, 2.0);
    return QIcon(pixmap);
}

}  // namespace

ModernColorPickerDialog::ModernColorPickerDialog(
    const QColor& initialColor, QWidget* parent, const QString& effect, ScreenSampler sampler,
    const contracts::ISettingsStore* settingsStore)
    : GlassDialog(parent, effect),
      state_(initialColor),
      lastEmitted_(state_.color()),
      sampler_(sampler ? std::move(sampler) : ScreenSampler(defaultSampleScreenColor)),
      formatMode_(loadColorPickerFormat(settingsStore)), settingsStore_(settingsStore) {
    setObjectName(QStringLiteral("colorPicker"));
    setWindowTitle(QStringLiteral("选择颜色"));
    setWindowFlag(Qt::WindowStaysOnTopHint, true);
    setWindowModality(parent ? Qt::WindowModal : Qt::ApplicationModal);
    setFocusPolicy(Qt::StrongFocus);
    resize(273, 259);

    pickWindow_ = std::make_unique<QWindow>();
    pickWindow_->setObjectName(QStringLiteral("colorPickerCursorHelper"));
    pickWindow_->setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    pickWindow_->resize(5, 5);
    pickWindow_->setOpacity(0.0);

    setStyleSheet(styleSheet() + QStringLiteral(R"(
        QDialog#colorPicker {background:transparent;}
        QDialog#colorPicker QComboBox, QDialog#colorPicker QLineEdit, QDialog#colorPicker QSpinBox {padding:3px 2px; font-size:12px;}
        QDialog#colorPicker QComboBox {padding-right:15px;}
        QDialog#colorPicker QSpinBox::up-button {subcontrol-position:top center; width:0; height:0;}
        QDialog#colorPicker QSpinBox::down-button {subcontrol-position:bottom center; width:0; height:0;}
        QDialog#colorPicker QPushButton {padding:4px 9px; font-size:12px;}
    )"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    plane_ = new ColorPlaneWidget(&state_, this);
    root->addWidget(plane_, 1);

    auto* bottom = new QVBoxLayout();
    bottom->setContentsMargins(9, 9, 9, 9);
    root->addLayout(bottom);

    auto* bars = new QHBoxLayout();
    bottom->addLayout(bars);
    pickButton_ = new QPushButton(this);
    pickButton_->setCheckable(true);
    pickButton_->setAutoDefault(false);
    pickButton_->setDefault(false);
    pickButton_->setToolTip(QStringLiteral("屏幕取色（空格）"));
    pickButton_->setAccessibleName(QStringLiteral("屏幕取色"));
    pickButton_->setIcon(makeEyedropperIcon());
    bars->addWidget(pickButton_);

    auto* sliders = new QVBoxLayout();
    sliders->setSpacing(0);
    bars->addLayout(sliders, 1);
    hueBar_ = new ColorSliderBar(&state_, false, this);
    alphaBar_ = new ColorSliderBar(&state_, true, this);
    sliders->addWidget(hueBar_);
    sliders->addWidget(alphaBar_);

    auto* fields = new QHBoxLayout();
    fields->setSpacing(0);
    bottom->addLayout(fields);
    formatCombo_ = new QComboBox(this);
    formatCombo_->addItems({QStringLiteral("Hex"), QStringLiteral("RGB"), QStringLiteral("HSV")});
    formatCombo_->setCurrentIndex(static_cast<int>(formatMode_));
    fields->addWidget(formatCombo_);
    fields->addStretch();

    hexEdit_ = new QLineEdit(this);
    hexEdit_->setMaxLength(7);
    hexEdit_->setFixedWidth(68);
    fields->addWidget(hexEdit_);

    for (int i = 0; i < 3; ++i) {
        auto* spin = new QSpinBox(this);
        spin->setAccessibleName(QStringLiteral("通道 %1").arg(i + 1));
        spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
        spin->setFixedWidth(34);
        channelSpins_[static_cast<std::size_t>(i)] = spin;
        fields->addWidget(spin);
        connect(spin, &QSpinBox::valueChanged, this, [this](int) {
            if (state_.setChannels(formatMode_, {channelSpins_[0]->value(), channelSpins_[1]->value(), channelSpins_[2]->value()})) {
                refreshControls();
            }
        });
    }

    opacitySpin_ = new QSpinBox(this);
    opacitySpin_->setRange(0, 100);
    opacitySpin_->setSuffix(QStringLiteral("%"));
    opacitySpin_->setButtonSymbols(QAbstractSpinBox::NoButtons);
    opacitySpin_->setFixedWidth(46);
    opacitySpin_->setAccessibleName(QStringLiteral("透明度"));
    fields->addWidget(opacitySpin_);

    auto* sep = new QFrame(this);
    sep->setFrameShape(QFrame::HLine);
    bottom->addWidget(sep);

    auto* footer = new QHBoxLayout();
    footer->addStretch();
    bottom->addLayout(footer);
    confirmButton_ = new QPushButton(QStringLiteral("确认"), this);
    confirmButton_->setAutoDefault(true);
    confirmButton_->setDefault(true);
    cancelButton_ = new QPushButton(QStringLiteral("取消"), this);
    cancelButton_->setAutoDefault(false);
    cancelButton_->setDefault(false);
    footer->addWidget(confirmButton_);
    footer->addWidget(cancelButton_);

    connect(confirmButton_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelButton_, &QPushButton::clicked, this, &QDialog::reject);
    connect(plane_, &ColorPlaneWidget::svChanged, this, [this](double s, double v) { state_.setSv(s, v); refreshControls(); });
    connect(hueBar_, &ColorSliderBar::valueChanged, this, [this](double h) { state_.setHue(h); refreshControls(); });
    connect(alphaBar_, &ColorSliderBar::valueChanged, this, [this](double a) { state_.setOpacity(static_cast<int>(std::lround(a * 100.0))); refreshControls(); });
    connect(opacitySpin_, &QSpinBox::valueChanged, this, [this](int v) { state_.setOpacity(v); refreshControls(); });
    connect(hexEdit_, &QLineEdit::textChanged, this, [this](const QString& text) { if (state_.setHex(text)) { refreshControls(); } });
    connect(formatCombo_, &QComboBox::currentIndexChanged, this, [this](int index) { setColorFormatMode(static_cast<ColorFormatMode>(std::clamp(index, 0, 2))); });
    connect(pickButton_, &QPushButton::clicked, this, [this]() { picking_ ? finishScreenPick(false) : startScreenPick(); });

    pickTimer_ = new QTimer(this);
    pickTimer_->setInterval(30);
    connect(pickTimer_, &QTimer::timeout, this, [this]() {
        if (!picking_) {
            return;
        }
        const QPoint point = QCursor::pos();
        if (point != lastCursorPos_) {
            lastCursorPos_ = point;
            if (!rect().contains(mapFromGlobal(point))) {
                if (!sampleAtGlobalPoint(point)) {
                    finishScreenPick(true);
                    return;
                }
                syncPickHelperWindow(point);
            }
        }
    });

    auto* spaceSc = new QShortcut(QKeySequence(Qt::Key_Space), this);
    spaceSc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(spaceSc, &QShortcut::activated, this, [this]() { picking_ ? finishScreenPick(false) : startScreenPick(); });
    for (Qt::Key key : {Qt::Key_Return, Qt::Key_Enter}) {
        auto* sc = new QShortcut(QKeySequence(key), this);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(sc, &QShortcut::activated, this, &QDialog::accept);
    }
    refreshControls();
}

ModernColorPickerDialog::~ModernColorPickerDialog() {
    finishScreenPick(true);
    hidePickHelperWindow(true);
}

void ModernColorPickerDialog::setColor(const QColor& color) {
    if (state_.setColor(color)) {
        state_.setOpacity(std::clamp(static_cast<int>(std::floor(color.alphaF() * 100.0 + 0.5)), 0, 100));
        refreshControls();
    }
}

void ModernColorPickerDialog::setColorFormatMode(ColorFormatMode mode) {
    const int index = static_cast<int>(mode);
    if (mode == formatMode_ || index < 0 || index >= formatCombo_->count()) return;
    formatMode_ = mode;
    const QSignalBlocker blocker(formatCombo_);
    formatCombo_->setCurrentIndex(index);
    saveColorPickerFormat(settingsStore_, mode);
    refreshControls();
}

void ModernColorPickerDialog::refreshControls() {
    const QSignalBlocker bHex(hexEdit_), bOp(opacitySpin_);
    const QSignalBlocker bC0(channelSpins_[0]), bC1(channelSpins_[1]), bC2(channelSpins_[2]);

    hexEdit_->setVisible(formatMode_ == ColorFormatMode::Hex);
    for (int i = 0; i < 3; ++i) {
        auto* spin = channelSpins_[static_cast<std::size_t>(i)];
        spin->setVisible(formatMode_ != ColorFormatMode::Hex);
        spin->setRange(0, (formatMode_ == ColorFormatMode::Hsv) ? (i == 0 ? 360 : 100) : 255);
    }

    const QColor c = currentColor();
    hexEdit_->setText(c.name());
    opacitySpin_->setValue(state_.opacity());
    if (formatMode_ != ColorFormatMode::Hex) {
        const auto ch = state_.channels(formatMode_);
        for (std::size_t i = 0; i < 3; ++i) {
            channelSpins_[i]->setValue(ch[i]);
        }
    }
    plane_->update();
    hueBar_->update();
    alphaBar_->update();
    if (c != lastEmitted_) {
        lastEmitted_ = c;
        emit currentColorChanged(c);
    }
}

bool ModernColorPickerDialog::sampleAtGlobalPoint(const QPoint& point) {
    const QColor sampled = sampler_ ? sampler_(point) : QColor{};
    if (sampled.isValid()) {
        if (state_.setColor(sampled)) {
            refreshControls();
        }
        return true;
    }
    pickButton_->setToolTip(QStringLiteral("屏幕取色暂不可用，请重试"));
    return false;
}

void ModernColorPickerDialog::syncPickHelperWindow(const QPoint& cursorPoint) {
    if (pickWindow_) {
        pickWindow_->setPosition(cursorPoint + kPickWindowOffset);
    }
}

void ModernColorPickerDialog::hidePickHelperWindow(bool destroyHandle) {
    if (pickWindow_) {
        pickWindow_->setVisible(false);
        if (destroyHandle) {
            pickWindow_->destroy();
        }
    }
}

void ModernColorPickerDialog::startScreenPick() {
    if (picking_) {
        return;
    }
    prePickColor_ = currentColor();
    lastCursorPos_ = QPoint(-999999, -999999);
    picking_ = true;
    pickButton_->setChecked(true);
    installEventFilter(this);
    if (QGuiApplication::platformName() != QStringLiteral("offscreen")) {
        grabMouse(QCursor(Qt::CrossCursor));
        grabKeyboard();
    }
    setMouseTracking(true);
    pickTimer_->start();
    const QPoint cursor = QCursor::pos();
    if (!sampleAtGlobalPoint(cursor)) {
        finishScreenPick(true);
        return;
    }
    syncPickHelperWindow(cursor);
    if (pickWindow_) {
        pickWindow_->show();
    }
}

void ModernColorPickerDialog::finishScreenPick(bool cancel) {
    if (!picking_) {
        return;
    }
    if (cancel) {
        setColor(prePickColor_);
    } else {
        sampleAtGlobalPoint(QCursor::pos());
    }
    picking_ = false;
    pickTimer_->stop();
    hidePickHelperWindow(false);
    removeEventFilter(this);
    if (QGuiApplication::platformName() != QStringLiteral("offscreen")) {
        releaseMouse();
        releaseKeyboard();
    }
    setMouseTracking(false);
    pickButton_->setChecked(false);
}

bool ModernColorPickerDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == this && picking_) {
        if (event->type() == QEvent::MouseMove) {
            const QPoint point = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
            if (!sampleAtGlobalPoint(point)) {
                finishScreenPick(true);
            } else {
                syncPickHelperWindow(point);
            }
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease) {
            finishScreenPick(false);
            return true;
        }
        if (event->type() == QEvent::KeyPress) {
            auto* ke = static_cast<QKeyEvent*>(event);
            if (ke->matches(QKeySequence::Cancel)) {
                finishScreenPick(true);
            } else if (ke->key() == Qt::Key_Space) {
                finishScreenPick(false);
            } else if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
                accept();
            }
            ke->accept();
            return true;
        }
    }
    return GlassDialog::eventFilter(watched, event);
}

void ModernColorPickerDialog::closeEvent(QCloseEvent* event) {
    finishScreenPick(true);
    hidePickHelperWindow(true);
    GlassDialog::closeEvent(event);
}

void ModernColorPickerDialog::done(int result) {
    finishScreenPick(result != QDialog::Accepted);
    hidePickHelperWindow(true);
    GlassDialog::done(result);
}

}  // namespace swooframe::ui
