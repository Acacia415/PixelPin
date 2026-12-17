#pragma once

#include <QColor>
#include <QWidget>

#include "swooframe/contracts/i_screen_recorder.hpp"

namespace swooframe::ui {

class RecorderRegionOverlay final : public QWidget {
public:
    explicit RecorderRegionOverlay(const QRect& targetLogicalRect, QWidget* parent = nullptr);
    void setTargetLogicalRect(const QRect& targetLogicalRect);
    void setRecorderState(contracts::RecorderState state);
    void setCountdown(int remaining);
    void setIdleColor(const QColor& accent);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QColor accent_ = QColor(QStringLiteral("#3388ff"));
    contracts::RecorderState state_ = contracts::RecorderState::Idle;
    int countdown_ = 0;
};

class RecorderCameraOverlay final : public QWidget {
    Q_OBJECT

public:
    explicit RecorderCameraOverlay(QWidget* parent);
    void setPreview(std::shared_ptr<const contracts::ImageBuffer> frame);
    void setAppearance(bool mirrored, contracts::CameraBorder border);
    [[nodiscard]] bool hasFrame() const noexcept { return bool(frame_); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::shared_ptr<const contracts::ImageBuffer> frame_;
    contracts::CameraBorder border_ = contracts::CameraBorder::Accent;
    bool mirror_ = false;
};

}  // namespace swooframe::ui
