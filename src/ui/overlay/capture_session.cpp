#include "ui/overlay/capture_session.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <QGuiApplication>
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/overlay/capture_history.hpp"

namespace pixelpin::ui {
CaptureSession::CaptureSession(
    contracts::ICaptureBackend& captureBackend,
    const contracts::SettingsData& settings,
    contracts::IElementDetector* elementDetector,
    std::optional<contracts::PixelRect> lastSelection,
    QObject* parent)
    : QObject(parent),
      captureBackend_(captureBackend),
      settings_(settings),
      detector_(settings.element_detection > 0 ? elementDetector : nullptr),
      canvasBridge_(nullptr, settings, this),
      translateLayer_(nullptr, nullptr, this),
      measurementOptions_(MeasurementOptions::fromSettings(settings)),
      magnifierOptions_(MagnifierOptions::fromSettings(settings)),
      hoverTransition_(this),
      lastSelection_(lastSelection),
      showAuxiliary_(settings.capture_auxiliary_timing == 2) {
    qRegisterMetaType<contracts::PixelRect>();
    qRegisterMetaType<contracts::ImageBuffer>();
    connect(&hoverTransition_, &HoverTransitionController::changed, this, [this]() {
        refreshAllOverlays(false);
    });
    connect(&canvasBridge_, &OverlayCanvasBridge::canvasChanged, this, [this]() {
        syncAllToolbars();
        refreshAllOverlays(true);
    });
    connect(&canvasBridge_, &OverlayCanvasBridge::styleSyncedFromFocus, this, [this](const ToolbarUiStyle&) {
        syncAllToolbars();
    });
    connect(&translateLayer_, &OverlayTranslateLayer::translationUpdated, this, [this]() {
        refreshAllOverlays(true);
    });
}

CaptureSession::~CaptureSession() {
    disposeSession();
}
bool CaptureSession::start() {
    disposeSession();
    polygonMode_ = false;
    toolbarHidden_ = false;
    qrLayer_.reset(settings_.capture_qrcode_detect);
    pendingAutomaticWatermark_ = settings_.watermark_auto_add_screenshot;
    polygonVertices_.clear();
    polygonClip_ = {};
    auto preferred = contracts::CaptureBackendKind::Auto;
    if (settings_.capture_screenshot_mode == 0) preferred = contracts::CaptureBackendKind::GdiFallback;
    else if (settings_.capture_screenshot_mode == 1) preferred = contracts::CaptureBackendKind::DxgiDuplication;
    else if (settings_.capture_backend == "qt" || settings_.capture_backend == "gdi") preferred = contracts::CaptureBackendKind::GdiFallback;
    else if (settings_.capture_backend == "dxcam" || settings_.capture_backend == "dxgi") preferred = contracts::CaptureBackendKind::DxgiDuplication;
    const auto hdrFilter = (settings_.capture_hdr_filter == 0) ? contracts::HdrToneMapFilter::Raw
                         : (settings_.capture_hdr_filter == 1) ? contracts::HdrToneMapFilter::StandardReinhard
                         : (settings_.capture_hdr_filter == 3) ? contracts::HdrToneMapFilter::AcesFilmic
                                                               : contracts::HdrToneMapFilter::SdrWhiteClamp;
    snapshot_ = captureBackend_.captureAllDisplays(preferred, hdrFilter);
    if (snapshot_.empty()) {
        emit failed(QStringLiteral("无法捕获显示器画面"));
        return false;
    }
    loadCaptureHistory();
    canvasBridge_.restoreMarkToolbar(false);
    canvasBridge_.setDesktopBounds(snapshot_.virtualBounds);
    canvasBridge_.resetForSelection(std::nullopt);
    translateLayer_.clear();
    cachedCleanRect_.reset();
    manualToolbarOwner_ = nullptr;
    manualToolbarPos_.reset();

    displayList_.clear();
    windows_.clear();
    for (const auto& frame : snapshot_.frames) {
        displayList_.push_back(frame.display);
        windows_.push_back(std::make_unique<OverlayScreenWidget>(this, frame));
    }
    cursor_ = {
        snapshot_.frames.front().display.physical.x + snapshot_.frames.front().display.physical.width / 2,
        snapshot_.frames.front().display.physical.y + snapshot_.frames.front().display.physical.height / 2};
    toolbarAnchorPoint_ = cursor_;
    active_ = true;
    syncAllToolbars();

    if (detector_) {
        const auto level = (settings_.element_detection >= 2)
            ? contracts::ElementDetectionLevel::UiAutomationSubControls
            : contracts::ElementDetectionLevel::TopLevelWindowsOnly;
        detector_->warmUpSnapshot(level);
        probeHoverElement(cursor_);
    }
    return true;
}
void CaptureSession::showOverlays() {
    if (!active_ && !start()) return;
    for (auto& win : windows_) {
        win->show();
        win->raise();
        win->syncToolbarPlacement();
        win->syncMagnifierPlacement();
    }
    OverlayScreenWidget* activeWin = windows_.empty() ? nullptr : windows_.front().get();
    for (auto& win : windows_) {
        if (win->displayGeometry().physical.contains(cursor_)) {
            activeWin = win.get();
            break;
        }
    }
    if (activeWin) {
        activeWin->activateWindow();
        activeWin->setFocus();
    }
}

void CaptureSession::disposeSession() {
    if (!active_ && windows_.empty()) return;
    active_ = false;
    dragging_ = externalDragRelease_ = false;
    closeConfirmCooldown_.invalidate();
    if (const auto dialog = std::exchange(closeConfirmDialog_, {})) dialog->reject();
    hoverTransition_.stop(true);
    canvasBridge_.cancelInlineTextEditor();
    if (coordinateEditor_) { coordinateEditor_->reject(); coordinateEditor_->deleteLater(); coordinateEditor_.clear(); }
    if (customizerDialog_) { customizerDialog_->close(); customizerDialog_->deleteLater(); customizerDialog_.clear(); }
    if (auto dialog = saveDialog_) {
        saveDialog_.clear();
        dialog->reject();
        if (dialog) dialog->deleteLater();
    }
    manualToolbarOwner_ = nullptr;
    manualToolbarPos_.reset();
    if (detector_) detector_->clearSnapshot();
    auto retiring = std::move(windows_);
    windows_.clear();
    for (auto& win : retiring) {
        win->hide();
        win->close();
        win.release()->deleteLater();
    }
}
void CaptureSession::cancel() {
    if (!active_) return;
    disposeSession();
    emit cancelled();
}

bool CaptureSession::commit(const QString& action) {
    if (action == QStringLiteral("save")) return openSaveDialog() != nullptr;
    return completeSelection(action);
}

bool CaptureSession::completeSelection(const QString& action) {
    if (!active_) return false;
    const auto targetSel = selection_.has_value() ? selection_ : displaySelection();
    if (!targetSel.has_value() || !targetSel->isValid()) return false;
    ensureAutomaticWatermark();
    canvasBridge_.commitInlineTextEditor(*targetSel);
    const auto composed = currentAnnotatedSelectionImage();
    if (composed.empty()) {
        emit failed(QStringLiteral("选区图像合成失败"));
        return false;
    }
    const contracts::PixelRect finalRect = *targetSel;
    lastSelection_ = finalRect;
    disposeSession();
    emit completed(finalRect, composed, action);
    return true;
}

std::optional<contracts::PixelRect> CaptureSession::displaySelection() const {
    return selection_.has_value() ? selection_ : hoverTransition_.pixelRect();
}

std::optional<contracts::PixelRect> CaptureSession::displayInformationSelection() const {
    if (selection_.has_value()) return selection_;
    return hoverRawRect_.has_value() ? hoverRawRect_ : hoverTransition_.pixelRect();
}

void CaptureSession::setSelection(const std::optional<contracts::PixelRect>& rect) {
    const auto fitted = rect.has_value()
        ? std::optional<contracts::PixelRect>(fitRectToBounds(*rect, snapshot_.virtualBounds))
        : std::nullopt;
    if (selection_ == fitted) return;
    const bool cleared = !fitted.has_value();
    if (cleared) polygonClip_ = {};
    selection_ = fitted;
    translateLayer_.clear();
    cachedCleanRect_.reset();
    if (cleared) {
        canvasBridge_.resetForSelection(std::nullopt);
    } else {
        hoverRawRect_.reset();
        hoverTransition_.stop(true);
    }
    refreshAllOverlays(true);
    emit selectionChanged(selection_);
}
void CaptureSession::setMeasurementOptions(const MeasurementOptions& options) {
    if (options == measurementOptions_) return;
    measurementOptions_ = options;
    for (auto& win : windows_) win->infoOptionsPanel()->setOptions(options);
    refreshAllOverlays(true);
    emit measurementOptionsChanged(measurementOptions_);
}
void CaptureSession::setShowAuxiliary(bool visible) {
    if (showAuxiliary_ != visible) {
        showAuxiliary_ = visible;
        refreshAllOverlays(true);
    }
}

bool CaptureSession::toggleAuxiliary() {
    if (settings_.capture_auxiliary_timing == 0) return false;
    setShowAuxiliary(!showAuxiliary_);
    return true;
}

std::optional<double> CaptureSession::effectiveAspectRatio() const noexcept {
    return shiftDown_ ? std::optional<double>(1.0) : lockedAspectRatio_;
}

void CaptureSession::syncKeyboardModifiers(Qt::KeyboardModifiers modifiers) {
    shiftDown_ = modifiers.testFlag(Qt::ShiftModifier);
    altDown_ = modifiers.testFlag(Qt::AltModifier);
}

void CaptureSession::setSpaceDown(bool pressed) {
    if (spaceDown_ == pressed) return;
    spaceDown_ = pressed;
    if (pressed && dragging_) {
        spacePanned_ = true;
        clickCandidate_.reset();
    }
}

void CaptureSession::probeHoverElement(contracts::PixelPoint point) {
    if (!detector_ || selection_.has_value() || dragging_) return;
    const auto level = (settings_.element_detection >= 2)
        ? contracts::ElementDetectionLevel::UiAutomationSubControls
        : contracts::ElementDetectionLevel::TopLevelWindowsOnly;
    hoverStack_ = detector_->probeAt(point, level);
    if (const auto* hit = hoverStack_.active()) {
        const int32_t pad = settings_.capture_detection_padding;
        const contracts::PixelRect padded{
            hit->bounds.x - pad, hit->bounds.y - pad,
            hit->bounds.width + 2 * pad, hit->bounds.height + 2 * pad};
        if (const auto clipped = padded.intersection(snapshot_.virtualBounds); clipped.has_value()) {
            hoverRawRect_ = *clipped;
            const bool anim = settings_.capture_switch_animation && QGuiApplication::platformName() != QStringLiteral("offscreen");
            hoverTransition_.setTarget(*clipped, anim);
            return;
        }
    }
    hoverRawRect_.reset();
    hoverTransition_.stop(true);
}

void CaptureSession::moveCursor(contracts::PixelPoint point) {
    if (!active_) return;
    cursor_ = point;
    if (selection_) {
        canvasBridge_.hoverAutoMosaic(point, *selection_);
        canvasBridge_.hoverAnnotationControls(point, *selection_);
    }
    if (dragging_) updateDrag(point);
    else if (!selection_.has_value() && !polygonMode_) probeHoverElement(point);
    // Moving the pointer between screens leaves a placed toolbar accessible on its screen.
    refreshAllOverlays(true, false);
}

SelectionHandle CaptureSession::selectionHandleAt(contracts::PixelPoint point) const noexcept {
    if (!selection_.has_value() || windows_.empty() || !polygonClip_.isEmpty()) return SelectionHandle::None;
    double dpr = 1.0;
    for (const auto& d : displayList_) {
        if (d.physical.contains(point)) { dpr = d.dpr; break; }
    }
    const int32_t radius = std::max<int32_t>(3, static_cast<int32_t>(std::lround(5.0 * dpr)));
    return hitTestSelectionHandle(*selection_, point, radius);
}

void CaptureSession::beginDrag(contracts::PixelPoint point, bool manual, bool externalRelease) {
    if (!active_ || isModalOpen() || externalDragRelease_) return;
    externalDragRelease_ = externalRelease;
    shiftTapArmed_ = spaceDown_ = spacePanned_ = false;
    cursor_ = dragStart_ = lastDragPoint_ = point;

    const SelectionHandle hitHandle = manual ? SelectionHandle::None : selectionHandleAt(point);
    if (selection_.has_value() && !manual && hitHandle == SelectionHandle::None && !selection_->contains(point)) {
        if (!settings_.capture_auto_expand) return;
        const auto expanded = computeOutsideExpandTarget(*selection_, point, snapshot_.virtualBounds);
        if (!expanded.has_value()) return;
        selection_ = originalSelection_ = expanded->first;
        dragHandle_ = expanded->second;
        clickCandidate_.reset();
        hoverClickPending_ = false;
        hoverTransition_.stop(true);
        hoverRawRect_.reset();
        dragging_ = true;
        refreshAllOverlays(true);
        emit selectionChanged(selection_);
        return;
    }

    if (selection_.has_value() && !manual && (hitHandle != SelectionHandle::None || selection_->contains(point))) {
        dragHandle_ = (hitHandle != SelectionHandle::None) ? hitHandle : SelectionHandle::BodyMove;
        originalSelection_ = selection_;
        clickCandidate_.reset();
        hoverClickPending_ = false;
    } else {
        dragHandle_ = SelectionHandle::None;
        originalSelection_ = selection_;
        clickCandidate_ = (!manual && hoverRawRect_.has_value() && hoverRawRect_->contains(point)) ? hoverRawRect_ : std::nullopt;
        hoverClickPending_ = clickCandidate_.has_value();
        if (!hoverClickPending_) hoverTransition_.stop(true);
        hoverRawRect_.reset();
        lockedAspectRatio_.reset();
        if (!hoverClickPending_) {
            selection_ = computeDragRect(point, point, snapshot_.virtualBounds, effectiveAspectRatio(), altDown_);
        }
    }
    dragging_ = true;
    refreshAllOverlays(true);
}

void CaptureSession::updateDrag(contracts::PixelPoint point) {
    if (!dragging_) return;
    shiftTapArmed_ = false;
    cursor_ = point;
    if (hoverClickPending_) {
        if (clickCandidate_.has_value() && !spacePanned_ && staysInHoverPreselection(dragStart_, point)) {
            lastDragPoint_ = point;
            return;
        }
        hoverClickPending_ = false;
        clickCandidate_.reset();
        hoverTransition_.stop(true);
    }

    if (spaceDown_ && dragHandle_ != SelectionHandle::BodyMove && selection_.has_value()) {
        const contracts::PixelRect moved = computeMoveRect(
            *selection_, point.x - lastDragPoint_.x, point.y - lastDragPoint_.y, snapshot_.virtualBounds);
        const int32_t adx = moved.x - selection_->x;
        const int32_t ady = moved.y - selection_->y;
        dragStart_ = {dragStart_.x + adx, dragStart_.y + ady};
        if (originalSelection_.has_value()) {
            originalSelection_ = contracts::PixelRect{
                originalSelection_->x + adx, originalSelection_->y + ady,
                originalSelection_->width, originalSelection_->height};
        }
        selection_ = moved;
        lastDragPoint_ = point;
        return;
    }

    lastDragPoint_ = point;
    const int32_t dx = point.x - dragStart_.x;
    const int32_t dy = point.y - dragStart_.y;
    if (dragHandle_ == SelectionHandle::BodyMove && originalSelection_.has_value()) {
        selection_ = computeMoveRect(*originalSelection_, dx, dy, snapshot_.virtualBounds, shiftDown_);
    } else if (dragHandle_ != SelectionHandle::None && originalSelection_.has_value()) {
        selection_ = computeResizeRect(*originalSelection_, dragHandle_, dx, dy, snapshot_.virtualBounds, effectiveAspectRatio(), altDown_);
    } else {
        selection_ = computeDragRect(dragStart_, point, snapshot_.virtualBounds, effectiveAspectRatio(), altDown_);
    }
}
void CaptureSession::endDrag(contracts::PixelPoint point) {
    if (!dragging_) return;
    cursor_ = point;
    const bool smallMotion = !spacePanned_ && staysInHoverPreselection(dragStart_, point);
    updateDrag(point);
    if (dragHandle_ == SelectionHandle::None && smallMotion && clickCandidate_.has_value()) {
        selection_ = hoverTransition_.freeze().value_or(*clickCandidate_);
        hoverTransition_.stop(true);
    }
    cachedCleanRect_.reset();
    hoverClickPending_ = spaceDown_ = spacePanned_ = dragging_ = externalDragRelease_ = false;
    clickCandidate_.reset();
    refreshAllOverlays(true);
    emit selectionChanged(selection_);
}

OverlayScreenWidget* CaptureSession::informationOwner(const contracts::PixelRect& rect) const {
    OverlayScreenWidget* firstOverlap = nullptr;
    for (const auto& win : windows_) {
        if (rect.intersection(win->displayGeometry().physical).has_value()) {
            if (!firstOverlap) firstOverlap = win.get();
            if (win->displayGeometry().physical.contains({rect.x, rect.y})) return win.get();
        }
    }
    return firstOverlap;
}

QString CaptureSession::informationText(const contracts::PixelRect& rect) const {
    return formatMeasurementText(rect, measurementOptions_, displayList_);
}
void CaptureSession::refreshAllOverlays(bool syncMagnifiers, bool repositionToolbar) {
    if (repositionToolbar) toolbarAnchorPoint_ = cursor_;
    if (active_ && selection_ && !dragging_) {
        canvasBridge_.anchorDocumentToSelection(*selection_);
        ensureAutomaticWatermark();
        if (canvasBridge_.isAutoMosaicActive()) canvasBridge_.refreshAutoMosaic(cleanSelectionImage(), *selection_);
    }
    qrLayer_.refresh(*this);
    for (auto& win : windows_) {
        win->syncToolbarPlacement();
        if (syncMagnifiers) win->syncMagnifierPlacement();
        else win->syncShortcutTipsPlacement();
        win->update();
    }
}

}  // namespace pixelpin::ui
