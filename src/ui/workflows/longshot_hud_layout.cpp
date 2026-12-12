#include "ui/workflows/longshot_preview_hud.hpp"

#include <algorithm>
#include <array>
#include <limits>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "ui/foundation/capture_window_geometry.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/settings_check_box.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

namespace pixelpin::ui {

namespace {

void setLongShotButtonIcon(QPushButton& button, const QString& glyph, const QString& name) {
    QPixmap icon(20, 20);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(1.5, 1);
    paintCaptureActionVectorIcon(painter, glyph, QColor(QStringLiteral("#242424")), true);
    painter.end();
    button.setIcon(QIcon(icon));
    button.setIconSize(icon.size());
    button.setToolTip(name);
    button.setAccessibleName(name);
}

class DirectionCombo final : public QComboBox {
public:
    using QComboBox::QComboBox;

protected:
    void wheelEvent(QWheelEvent* event) override { event->ignore(); }
};

QRect fitToScreen(QPoint position, const QSize& size, const QRect& space) {
    return QRect(QPoint(std::clamp(position.x(), space.left(), std::max(space.left(), space.right() - size.width() + 1)),
                        std::clamp(position.y(), space.top(), std::max(space.top(), space.bottom() - size.height() + 1))),
                 size);
}

QRect placeWindow(const QSize& size, const QRect& region, const QRect& space,
                  const std::array<QPoint, 4>& anchors, const QRect& other = {}) {
    QRect result;
    int smallest = std::numeric_limits<int>::max();
    for (const auto& anchor : anchors) {
        const auto option = fitToScreen(anchor, size, space);
        const auto selectionOverlap = option.intersected(region);
        const auto controlOverlap = option.intersected(other);
        const int cost = selectionOverlap.width() * selectionOverlap.height() +
                         controlOverlap.width() * controlOverlap.height();
        if (cost < smallest) {
            smallest = cost;
            result = option;
        }
    }
    return result;
}

}  // namespace

void LongShotPreviewHud::buildLayout() {
    setStyleSheet(QStringLiteral(
        "QWidget { color:#202020; font-size:12px; }"
        "QPushButton { padding:4px 8px; border:1px solid #d4d8dd; border-radius:4px; background:#f8f9fa; }"
        "QPushButton:checked { background:#e6f0ff; border-color:#3388ff; color:#1d4ed8; }"
        "QPushButton#longShotStartStop { color:rgb(244, 67, 54); font-weight:600; }"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 6);
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    root->addLayout(row);
    statsLabel_ = new QLabel(this);
    statsLabel_->setObjectName(QStringLiteral("longShotSize"));
    row->addWidget(statsLabel_);

    directionCombo_ = new DirectionCombo(this);
    directionCombo_->setObjectName(QStringLiteral("longShotDirection"));
    directionCombo_->addItems({QStringLiteral("纵向"), QStringLiteral("横向")});
    directionCombo_->setCurrentIndex(horizontal() ? 1 : 0);
    row->addWidget(directionCombo_);
    connect(directionCombo_, &QComboBox::currentIndexChanged, this, &LongShotPreviewHud::switchDirection);

    const auto button = [this, row](const char* glyph, const char* name, const QString& tip) {
        auto* control = new QPushButton(this);
        control->setObjectName(QString::fromLatin1(name));
        setLongShotButtonIcon(*control, QString::fromLatin1(glyph), tip);
        row->addWidget(control);
        return control;
    };
    autoButton_ = button("long_shot", "longShotAutoScroll", QStringLiteral("自动滚动"));
    autoButton_->setCheckable(true);
    manualButton_ = button("camera", "longShotManual", QStringLiteral("手动拍帧"));
    manualButton_->setToolTip(QStringLiteral("暂停自动取帧，采集当前选区"));
    undoButton_ = button("undo", "longShotUndo", QStringLiteral("撤回上一帧"));
    cropButton_ = button("crop", "longShotCrop", QStringLiteral("裁剪"));
    startStopButton_ = button("play", "longShotStartStop", QStringLiteral("开始"));
    startStopButton_->setVisible(settings_.long_shot_init_action == 0 || settings_.long_shot_init_action == 3);
    editButton_ = button("image_edit", "longShotEdit", QStringLiteral("编辑"));
    ocrButton_ = button("ocr", "longShotOcr", QStringLiteral("识字复制"));
    pinButton_ = button("pin", "longShotPin", QStringLiteral("贴图"));
    saveButton_ = button("save", "longShotSave", QStringLiteral("保存"));
    quickSaveButton_ = button("quick_save", "longShotQuickSave", QStringLiteral("快速保存"));
    finishCopyButton_ = button("copy", "longShotCopy", QStringLiteral("复制并关闭"));
    auto* closeButton = button("cancel", "longShotClose", QStringLiteral("关闭"));
    connect(autoButton_, &QPushButton::toggled, this, &LongShotPreviewHud::setAutoScrollActive);
    connect(manualButton_, &QPushButton::clicked, this, &LongShotPreviewHud::captureManualStep);
    connect(undoButton_, &QPushButton::clicked, this, &LongShotPreviewHud::undoLastFrame);
    connect(cropButton_, &QPushButton::clicked, this, [this] { showCropPanel(); });
    connect(startStopButton_, &QPushButton::clicked, this, [this] { setCapturing(!isCapturing()); });
    connect(closeButton, &QPushButton::clicked, this, &LongShotPreviewHud::cancelSession);
    for (const auto& [control, action] : std::array<std::pair<QPushButton*, const char*>, 6>{{
        {editButton_, "longshot_edit"}, {ocrButton_, "ocr_copy"}, {pinButton_, "pin"}, {saveButton_, "save"},
        {quickSaveButton_, "quick_save"}, {finishCopyButton_, "copy"}
    }}) {
        connect(control, &QPushButton::clicked, this, [this, action] { finishAndCommit(QString::fromLatin1(action)); });
    }

    mismatchLabel_ = new QLabel(this);
    mismatchLabel_->setObjectName(QStringLiteral("longShotMismatchBanner"));
    mismatchLabel_->setWordWrap(true);
    mismatchLabel_->setStyleSheet(QStringLiteral("color:#983f13; background:#fff0de; padding:4px 8px; border-radius:5px;"));
    mismatchLabel_->hide();
    root->addWidget(mismatchLabel_);

    thumbnailWidget_ = new LongShotThumbnailWidget(this);
    cropPanel_ = new QWidget(this, Qt::Popup | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    cropPanel_->setObjectName(QStringLiteral("longShotCropPanel"));
    cropPanel_->setFixedWidth(260);
    cropPanel_->setStyleSheet(QStringLiteral(
        "QWidget { background:#ffffff; color:#202020; border:1px solid #d4d8dd; border-radius:6px; }"
        "QWidget#longShotCropPanel { border:none; }"
        "QLabel { border:none; font-size:12px; }"
        "QCheckBox { font-size:14px; }"));
    auto* cropLayout = new QVBoxLayout(cropPanel_);
    cropLayout->setContentsMargins(12, 10, 12, 10);
    cropLayout->setSpacing(8);
    const auto cropSlider = [this, cropLayout](const char* name, const QString& label) {
        auto* caption = new QLabel(cropPanel_);
        auto* slider = new QSlider(Qt::Horizontal, cropPanel_);
        slider->setObjectName(QString::fromLatin1(name));
        slider->setAccessibleName(label);
        cropLayout->addWidget(caption);
        cropLayout->addWidget(slider);
        connect(slider, &QSlider::valueChanged, this, [this](int) {
            cropStart_ = cropStartSlider_->value();
            cropEnd_ = cropEndSlider_->value();
            syncCropSliders();
            refreshThumbnail();
        });
        return slider;
    };
    cropStartSlider_ = cropSlider("longShotCropStart", QStringLiteral("起始裁剪"));
    cropEndSlider_ = cropSlider("longShotCropEnd", QStringLiteral("结束裁剪"));
    auto* autoCrop = new SettingsCheckBox(QStringLiteral("滚动方向改变时自动裁剪"), cropPanel_);
    autoCrop->setObjectName(QStringLiteral("longShotAutoCrop"));
    autoCrop->setChecked(settings_.long_shot_auto_crop);
    cropLayout->addWidget(autoCrop);
    connect(autoCrop, &QCheckBox::toggled, this, &LongShotPreviewHud::setAutoCrop);
}

void LongShotPreviewHud::updateStartStopButton() {
    setLongShotButtonIcon(*startStopButton_,
        isCapturing() ? QStringLiteral("stop") : QStringLiteral("play"),
        isCapturing() ? QStringLiteral("停止") : QStringLiteral("开始"));
}

void LongShotPreviewHud::positionWindows() {
    adjustSize();
    const auto* screen = QApplication::screenAt(logicalRegion_.center());
    if (!screen) screen = QApplication::primaryScreen();
    if (!screen) return;
    const QRect space = screen->availableGeometry();
    const int x = logicalRegion_.x(), y = logicalRegion_.y();
    const int right = logicalRegion_.right(), bottom = logicalRegion_.bottom();
    setGeometry(placeWindow(size(), logicalRegion_, space,
        {QPoint(x, bottom + 8), QPoint(x, y - height() - 7),
         QPoint(right + 8, y), QPoint(x - width() - 7, y)}));
    const QSize previewSize = thumbnailWidget_->size();
    thumbnailWidget_->setGeometry(placeWindow(previewSize, logicalRegion_, space,
        {QPoint(right + 12, y), QPoint(x - previewSize.width() - 11, y),
         QPoint(x, bottom + 12), QPoint(x, y - previewSize.height() - 11)}, geometry()));
}

void LongShotPreviewHud::showCropPanel(QSlider* focus) {
    if (cropPanel_->isVisible() && !focus) {
        cropPanel_->hide();
        return;
    }
    syncCropSliders();
    cropPanel_->adjustSize();
    const auto anchor = cropButton_->mapToGlobal(QPoint(0, cropButton_->height() + 4));
    if (const auto* screen = QApplication::screenAt(anchor))
        cropPanel_->move(fitToScreen(anchor, cropPanel_->size(), screen->availableGeometry()).topLeft());
    else
        cropPanel_->move(anchor);
    setCaptureExcluded(cropPanel_);
    cropPanel_->show();
    if (focus) focus->setFocus();
}

void LongShotPreviewHud::syncCropSliders() {
    const int limit = std::max(0, totalLength() / 2 - 1);
    cropStart_ = std::clamp(cropStart_, 0, limit);
    cropEnd_ = std::clamp(cropEnd_, 0, limit);
    const QSignalBlocker startBlocker(cropStartSlider_), endBlocker(cropEndSlider_);
    cropStartSlider_->setRange(0, limit);
    cropEndSlider_->setRange(0, limit);
    cropStartSlider_->setValue(cropStart_);
    cropEndSlider_->setValue(cropEnd_);
    const auto captions = cropPanel_->findChildren<QLabel*>();
    captions[0]->setText(QStringLiteral("起始裁剪：%1 px").arg(cropStart_));
    captions[1]->setText(QStringLiteral("结束裁剪：%1 px").arg(cropEnd_));
}

void LongShotPreviewHud::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    paintGlass(painter, QRectF(rect()), QString::fromStdString(settings_.glass_effect), 8, false, false);
}

void LongShotPreviewHud::showSessionWindows() {
    positionWindows();
    setCaptureExcluded(this);
    setCaptureExcluded(thumbnailWidget_);
    setCaptureExcluded(guideOverlay_.get());
    guideOverlay_->show();
    show();
    thumbnailWidget_->show();
}

}  // namespace pixelpin::ui
