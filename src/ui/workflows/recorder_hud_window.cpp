#include "ui/workflows/recorder_hud_window.hpp"

#include <algorithm>
#include <filesystem>

#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointer>
#include <QPushButton>
#include <QThread>

#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

namespace {

QString formatDurationMs(int64_t ms) {
    const int64_t totalSec = std::max<int64_t>(0, ms / 1000);
    const int64_t mins = totalSec / 60;
    const int64_t secs = totalSec % 60;
    return QStringLiteral("%1:%2")
        .arg(mins, 2, 10, QLatin1Char('0'))
        .arg(secs, 2, 10, QLatin1Char('0'));
}

contracts::RecordingFormat toRecordingFormat(const QString& ext) noexcept {
    if (ext == QStringLiteral("gif")) return contracts::RecordingFormat::Gif;
    if (ext == QStringLiteral("webp")) return contracts::RecordingFormat::Webp;
    return contracts::RecordingFormat::Mp4H264;
}

}  // namespace

RecorderRegionOverlay::RecorderRegionOverlay(const QRect& targetLogicalRect, QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint | Qt::WindowTransparentForInput) {
    setObjectName(QStringLiteral("recorderRegionOverlay"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setTargetLogicalRect(targetLogicalRect);
}

void RecorderRegionOverlay::setTargetLogicalRect(const QRect& targetLogicalRect) {
    targetRect_ = targetLogicalRect;
    constexpr int kPad = 4;
    setGeometry(targetRect_.adjusted(-kPad, -kPad, kPad, kPad));
    update();
}

void RecorderRegionOverlay::setRecorderState(contracts::RecorderState state) {
    if (state_ != state) {
        state_ = state;
        update();
    }
}

void RecorderRegionOverlay::setCameraPipVisible(bool visible, bool mirrored) {
    showCameraPip_ = visible;
    mirrorCamera_ = mirrored;
    update();
}

void RecorderRegionOverlay::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    QColor borderCol(QStringLiteral("#1677ff"));
    if (state_ == contracts::RecorderState::Recording) borderCol = QColor(QStringLiteral("#ef4444"));
    else if (state_ == contracts::RecorderState::Paused || state_ == contracts::RecorderState::Countdown) {
        borderCol = QColor(QStringLiteral("#f59e0b"));
    }

    p.setPen(QPen(borderCol, 2.0, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    const QRectF inner(2.0, 2.0, std::max(4, width() - 4), std::max(4, height() - 4));
    p.drawRect(inner);

    if (showCameraPip_ && inner.width() >= 96.0 && inner.height() >= 96.0) {
        const qreal d = std::clamp(std::min(inner.width(), inner.height()) * 0.24, 48.0, 110.0);
        const QRectF pipRect(inner.right() - d - 10.0, inner.bottom() - d - 10.0, d, d);
        QPainterPath circle;
        circle.addEllipse(pipRect);
        p.save();
        p.setClipPath(circle);
        p.fillRect(pipRect, QColor(15, 23, 42, 210));
        p.setFont(labelFont(8.5, true));
        p.setPen(Qt::white);
        p.drawText(pipRect, Qt::AlignCenter, mirrorCamera_ ? QStringLiteral("CAM\n镜像") : QStringLiteral("CAM"));
        p.restore();
        p.setPen(QPen(Qt::white, 2.0));
        p.drawEllipse(pipRect);
    }
}

RecorderHudWindow::RecorderHudWindow(
    const contracts::PixelRect& captureRegion,
    const contracts::SettingsData& settings,
    contracts::IScreenRecorder* recorder,
    contracts::ISettingsStore* settingsStore,
    QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint),
      region_(captureRegion.isValid() ? captureRegion : contracts::PixelRect{0, 0, 480, 320}),
      settings_(settings),
      settingsStore_(settingsStore) {
    setObjectName(QStringLiteral("recorderHudWindow"));
    setWindowTitle(QStringLiteral("PixelPin 区域录屏"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFocusPolicy(Qt::StrongFocus);
    setRecorder(recorder);

    regionOverlay_ = std::make_unique<RecorderRegionOverlay>(
        QRect(region_.x, region_.y, region_.width, region_.height));

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(12, 8, 12, 8);
    row->setSpacing(6);

    formatCombo_ = new QComboBox(this);
    formatCombo_->addItem(QStringLiteral("MP4"), QStringLiteral("mp4"));
    formatCombo_->addItem(QStringLiteral("GIF"), QStringLiteral("gif"));
    formatCombo_->addItem(QStringLiteral("WebP"), QStringLiteral("webp"));
    const int initFmtIdx = formatCombo_->findData(QString::fromStdString(settings_.record_format).toLower());
    if (initFmtIdx >= 0) formatCombo_->setCurrentIndex(initFmtIdx);
    row->addWidget(formatCombo_);

    fpsCombo_ = new QComboBox(this);
    for (int fps : {15, 24, 30, 60}) fpsCombo_->addItem(QStringLiteral("%1 fps").arg(fps), fps);
    const int initFpsIdx = fpsCombo_->findData(settings_.record_fps);
    fpsCombo_->setCurrentIndex(initFpsIdx >= 0 ? initFpsIdx : 1);
    row->addWidget(fpsCombo_);

    auto makeToggle = [this, row](const QString& text, bool checked) {
        auto* btn = new QPushButton(text, this);
        btn->setCheckable(true);
        btn->setChecked(checked);
        row->addWidget(btn);
        return btn;
    };
    sysAudioBtn_ = makeToggle(QStringLiteral("内录"), true);
    micBtn_ = makeToggle(QStringLiteral("麦克风"), false);
    camPipBtn_ = makeToggle(QStringLiteral("摄像头"), false);
    keyMouseBtn_ = makeToggle(QStringLiteral("键鼠提示"), settings_.record_show_key_mouse);

    timerLabel_ = new QLabel(QStringLiteral("00:00 · 待命"), this);
    timerLabel_->setFont(labelFont(9.5, true));
    timerLabel_->setMinimumWidth(98);
    timerLabel_->setAlignment(Qt::AlignCenter);
    row->addWidget(timerLabel_);

    startPauseBtn_ = new QPushButton(QStringLiteral("开始"), this);
    startPauseBtn_->setObjectName(QStringLiteral("primary"));
    stopSaveBtn_ = new QPushButton(QStringLiteral("完成"), this);
    stopSaveBtn_->setEnabled(false);
    cancelBtn_ = new QPushButton(QStringLiteral("取消"), this);
    row->addWidget(startPauseBtn_);
    row->addWidget(stopSaveBtn_);
    row->addWidget(cancelBtn_);

    countdownTimer_.setInterval(1000);
    connect(&countdownTimer_, &QTimer::timeout, this, &RecorderHudWindow::stepCountdownTick);

    connect(camPipBtn_, &QPushButton::toggled, this, [this](bool checked) {
        if (regionOverlay_) regionOverlay_->setCameraPipVisible(checked, true);
    });
    connect(startPauseBtn_, &QPushButton::clicked, this, [this]() {
        if (state_ == contracts::RecorderState::Idle) beginCountdown(3);
        else if (state_ == contracts::RecorderState::Recording || state_ == contracts::RecorderState::Paused) {
            togglePauseResume();
        }
    });
    connect(stopSaveBtn_, &QPushButton::clicked, this, &RecorderHudWindow::stopAndFinalize);
    connect(cancelBtn_, &QPushButton::clicked, this, &RecorderHudWindow::cancelRecording);
}

RecorderHudWindow::~RecorderHudWindow() {
    countdownTimer_.stop();
    if (regionOverlay_) regionOverlay_->hide();
}

void RecorderHudWindow::setRecorder(contracts::IScreenRecorder* recorder) {
    if (recorder) {
        recorder_ = recorder;
        fallbackRecorder_.reset();
    } else {
        if (!fallbackRecorder_) fallbackRecorder_ = std::make_unique<fakes::FakeScreenRecorder>();
        recorder_ = fallbackRecorder_.get();
    }
}

QString RecorderHudWindow::resolvedOutputFilePath() const {
    if (!explicitOutputPath_.trimmed().isEmpty()) return explicitOutputPath_.trimmed();
    QString baseDir = QString::fromStdString(settings_.capture_directory).trimmed();
    if (baseDir.isEmpty()) baseDir = QDir::tempPath();
    const QString ext = formatCombo_->currentData().toString();
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    return QDir(baseDir).filePath(QStringLiteral("PixelPin_Record_%1.%2").arg(stamp, ext));
}

contracts::RecordConfig RecorderHudWindow::buildRecordConfig(const QString& outPath) const {
    contracts::RecordConfig cfg;
    cfg.region = region_;
    cfg.outputPath = std::filesystem::path(outPath.toStdWString());
    cfg.format = toRecordingFormat(formatCombo_->currentData().toString());
    cfg.fps = fpsCombo_->currentData().toInt();
    cfg.captureSystemAudio = sysAudioBtn_->isChecked();
    cfg.captureMicrophone = micBtn_->isChecked();
    cfg.enableCameraPip = camPipBtn_->isChecked();
    cfg.mirrorCamera = true;
    const int32_t pipSide = std::clamp(std::min(region_.width, region_.height) / 4, 48, 120);
    cfg.cameraPipBounds = {
        region_.right() - pipSide - 10,
        region_.bottom() - pipSide - 10,
        pipSide,
        pipSide};
    cfg.showKeyBubbles = keyMouseBtn_->isChecked();
    cfg.showMouseRipples = keyMouseBtn_->isChecked();
    cfg.smoothMouseTrack = settings_.record_smooth_mouse_track;
    cfg.maxKeyHistory = settings_.record_keyboard_max_history;
    cfg.keyKeepSeconds = settings_.record_keyboard_keep_time;
    return cfg;
}

void RecorderHudWindow::applyStateVisuals(contracts::RecorderState nextState) {
    state_ = nextState;
    if (regionOverlay_) regionOverlay_->setRecorderState(state_);

    const bool editableConfig = (state_ == contracts::RecorderState::Idle);
    formatCombo_->setEnabled(editableConfig);
    fpsCombo_->setEnabled(editableConfig);
    stopSaveBtn_->setEnabled(state_ == contracts::RecorderState::Recording || state_ == contracts::RecorderState::Paused);

    if (state_ == contracts::RecorderState::Idle) {
        startPauseBtn_->setText(QStringLiteral("开始"));
        startPauseBtn_->setEnabled(true);
    } else if (state_ == contracts::RecorderState::Countdown) {
        startPauseBtn_->setText(QStringLiteral("倒计时 %1").arg(countdownRemaining_));
        startPauseBtn_->setEnabled(false);
    } else if (state_ == contracts::RecorderState::Recording) {
        startPauseBtn_->setText(QStringLiteral("暂停"));
        startPauseBtn_->setEnabled(true);
    } else if (state_ == contracts::RecorderState::Paused) {
        startPauseBtn_->setText(QStringLiteral("继续"));
        startPauseBtn_->setEnabled(true);
    }
    update();
    emit stateChanged(state_);
}

bool RecorderHudWindow::beginCountdown(int seconds) {
    if (state_ != contracts::RecorderState::Idle) return false;
    if (regionOverlay_) regionOverlay_->show();
    show();
    if (seconds <= 0) return startRecordingNow();
    countdownRemaining_ = seconds;
    timerLabel_->setText(QStringLiteral("倒计时 %1s").arg(countdownRemaining_));
    applyStateVisuals(contracts::RecorderState::Countdown);
    countdownTimer_.start();
    return true;
}

bool RecorderHudWindow::stepCountdownTick() {
    if (state_ != contracts::RecorderState::Countdown) return false;
    --countdownRemaining_;
    if (countdownRemaining_ > 0) {
        timerLabel_->setText(QStringLiteral("倒计时 %1s").arg(countdownRemaining_));
        startPauseBtn_->setText(QStringLiteral("倒计时 %1").arg(countdownRemaining_));
        return true;
    }
    countdownTimer_.stop();
    return startRecordingNow();
}

bool RecorderHudWindow::startRecordingNow() {
    countdownTimer_.stop();
    activeOutputPath_ = resolvedOutputFilePath();
    const contracts::RecordConfig cfg = buildRecordConfig(activeOutputPath_);
    if (settingsStore_ && !settingsStore_->isStoragePathAllowed(cfg.outputPath, true)) {
        applyStateVisuals(contracts::RecorderState::Error);
        const QString err = QStringLiteral("录屏输出路径不在允许的磁盘沙盒范围内");
        timerLabel_->setText(QStringLiteral("路径受限"));
        emit recordingFailed(err);
        return false;
    }
    if (regionOverlay_) regionOverlay_->show();
    show();

    const bool ok = recorder_->start(cfg, [self = QPointer<RecorderHudWindow>(this)](const contracts::RecordStats& st) {
        if (!self) return;
        auto apply = [self, st]() {
            if (!self) return;
            self->lastStats_ = st;
            self->timerLabel_->setText(QStringLiteral("%1 · %2 帧")
                                           .arg(formatDurationMs(st.elapsedMs))
                                           .arg(st.encodedFrames));
            emit self->statsUpdated(st);
        };
        if (QThread::currentThread() == self->thread()) apply();
        else QMetaObject::invokeMethod(self.data(), std::move(apply), Qt::QueuedConnection);
    });
    if (!ok) {
        lastStats_ = recorder_->stats();
        applyStateVisuals(contracts::RecorderState::Error);
        const QString err = lastStats_.errorMessage.empty()
            ? QStringLiteral("启动录屏引擎失败")
            : QString::fromStdString(lastStats_.errorMessage);
        emit recordingFailed(err);
        return false;
    }
    applyStateVisuals(contracts::RecorderState::Recording);
    return true;
}

bool RecorderHudWindow::togglePauseResume() {
    if (!recorder_) return false;
    if (state_ == contracts::RecorderState::Recording) {
        if (!recorder_->pause()) return false;
        applyStateVisuals(contracts::RecorderState::Paused);
        return true;
    }
    if (state_ == contracts::RecorderState::Paused) {
        if (!recorder_->resume()) return false;
        applyStateVisuals(contracts::RecorderState::Recording);
        return true;
    }
    return false;
}

bool RecorderHudWindow::stopAndFinalize() {
    if (!recorder_ || (state_ != contracts::RecorderState::Recording && state_ != contracts::RecorderState::Paused)) {
        return false;
    }
    lastStats_ = recorder_->stop();
    applyStateVisuals(contracts::RecorderState::Idle);
    if (regionOverlay_) regionOverlay_->hide();
    if (settings_.record_exit_after_encode) hide();
    emit recordingSaved(activeOutputPath_, lastStats_);
    return true;
}

void RecorderHudWindow::cancelRecording() {
    countdownTimer_.stop();
    if (recorder_ && (state_ == contracts::RecorderState::Recording || state_ == contracts::RecorderState::Paused)) {
        recorder_->stop();
    }
    applyStateVisuals(contracts::RecorderState::Idle);
    if (regionOverlay_) regionOverlay_->hide();
    hide();
    emit cancelled();
}

void RecorderHudWindow::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(203, 213, 225, 225), 1.0));
    p.setBrush(QColor(248, 250, 252, 246));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10.0, 10.0);
}

void RecorderHudWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        cancelRecording();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

}  // namespace pixelpin::ui
