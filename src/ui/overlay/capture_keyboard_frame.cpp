#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

#include <QApplication>
#include <QPainter>
#include <QTimer>
#ifdef _WIN32
#include <windows.h>
#endif

namespace swooframe::ui {

contracts::CaptureSnapshot CaptureSession::grabFrames() {
    auto preferred = contracts::CaptureBackendKind::Auto;
    if (settings_.capture_screenshot_mode == 0) preferred = contracts::CaptureBackendKind::GdiFallback;
    else if (settings_.capture_screenshot_mode == 1) preferred = contracts::CaptureBackendKind::DxgiDuplication;
    else if (settings_.capture_backend == "qt" || settings_.capture_backend == "gdi") preferred = contracts::CaptureBackendKind::GdiFallback;
    else if (settings_.capture_backend == "dxcam" || settings_.capture_backend == "dxgi") preferred = contracts::CaptureBackendKind::DxgiDuplication;
    const auto hdrFilter = (settings_.capture_hdr_filter == 0) ? contracts::HdrToneMapFilter::Raw
                         : (settings_.capture_hdr_filter == 1) ? contracts::HdrToneMapFilter::StandardReinhard
                         : (settings_.capture_hdr_filter == 3) ? contracts::HdrToneMapFilter::AcesFilmic
                                                               : contracts::HdrToneMapFilter::SdrWhiteClamp;
    return captureBackend_.captureAllDisplays(preferred, hdrFilter);
}

void CaptureSession::refreshFrames(quint32 nativeKey) {
    if (dragging_ || canvasBridge_.isAnnotationDragging() || windows_.empty()) return;
    auto* owner = windows_.front().get();
    const bool visible = owner->isVisible();
    for (auto& window : windows_) window->hide();
    // A hidden overlay no longer receives key releases. Poll only the initiating key.
    auto* timer = new QTimer(owner);
    connect(timer, &QTimer::timeout, owner, [this, owner, visible, nativeKey, timer] {
#ifdef _WIN32
        if (visible && nativeKey && QApplication::platformName() == QStringLiteral("windows") &&
            (GetAsyncKeyState(int(nativeKey)) & 0x8000)) return;
#else
        Q_UNUSED(nativeKey);
#endif
        timer->stop();
        timer->deleteLater();
        if (!active_ || windows_.empty() || windows_.front().get() != owner) return;
        auto next = grabFrames();
        bool compatible = next.frames.size() == windows_.size();
        for (size_t i = 0; compatible && i < next.frames.size(); ++i) {
            compatible = !next.frames[i].image.empty() &&
                         next.frames[i].display.physical == snapshot_.frames[i].display.physical;
        }
        if (compatible) {
            snapshot_ = std::move(next);
            rememberCursor();
            loadCaptureHistory();
            cachedCleanRect_.reset();
            translateLayer_.clear();
            for (size_t i = 0; i < windows_.size(); ++i) windows_[i]->updateFrame(snapshot_.frames[i]);
        }
        if (visible) showOverlays();
        refreshAllOverlays();
    });
    timer->start(40);
}

void CaptureSession::rememberCursor() {
    cursorIcon_ = cursorUnderlay_ = {};
#ifdef _WIN32
    if (QApplication::platformName() != QStringLiteral("windows")) return;
    CURSORINFO info{};
    info.cbSize = sizeof(info);
    ICONINFO icon{};
    if (!GetCursorInfo(&info) || !(info.flags & CURSOR_SHOWING) || !GetIconInfo(info.hCursor, &icon)) return;
    cursorIcon_ = QImage::fromHICON(info.hCursor);
    cursorOrigin_ = QPoint(info.ptScreenPos.x - int(icon.xHotspot), info.ptScreenPos.y - int(icon.yHotspot));
    if (icon.hbmColor) DeleteObject(icon.hbmColor);
    if (icon.hbmMask) DeleteObject(icon.hbmMask);
#endif
}

void CaptureSession::toggleCapturedCursor() {
    if (cursorIcon_.isNull()) return;
    for (size_t i = 0; i < snapshot_.frames.size(); ++i) {
        auto& frame = snapshot_.frames[i];
        auto& pixels = frame.image;
        const auto bounds = frame.display.physical;
        const auto pos = cursorOrigin_ - QPoint(bounds.x, bounds.y);
        const QRect region(pos, cursorIcon_.size());
        QImage image(pixels.data(), pixels.width(), pixels.height(), pixels.stride(), QImage::Format_RGBA8888);
        if (!image.rect().intersects(region)) continue;
        const bool insert = cursorUnderlay_.isNull();
        if (insert) cursorUnderlay_ = image.copy(region);
        QPainter painter(&image);
        if (!insert) painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.drawImage(pos, insert ? cursorIcon_ : cursorUnderlay_);
        painter.end();
        if (!insert) cursorUnderlay_ = {};
        windows_[i]->updateFrame(frame);
        cachedCleanRect_.reset();
        translateLayer_.clear();
        refreshAllOverlays();
        break;
    }
}

}  // namespace swooframe::ui
