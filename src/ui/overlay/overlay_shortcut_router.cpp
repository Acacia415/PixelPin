#include "ui/overlay/capture_session.hpp"
#include "ui/foundation/builtin_key_router.hpp"

#include "ui/overlay/overlay_screen_widget.hpp"

#include <QApplication>
#include <QClipboard>
#include <algorithm>

#include <QKeyEvent>

namespace swooframe::ui {

bool CaptureSession::nudgeSelection(int32_t dx, int32_t dy, SelectionNudgeMode mode) {
    if (!active_ || !selection_.has_value() || dragging_ ||
        (!polygonClip_.isEmpty() && mode != SelectionNudgeMode::Move)) return false;
    const contracts::PixelRect updated = computeNudgeRect(*selection_, dx, dy, mode, snapshot_.virtualBounds);
    if (updated == *selection_) return false;
    setSelection(updated);
    return true;
}

bool CaptureSession::handleWheel(contracts::PixelPoint point, int delta) {
    if (!active_ || polygonMode_ || dragging_ || canvasBridge_.isAnnotationDragging() || isModalOpen() || delta == 0) return false;
    if (!selection_.has_value()) {
        if (settings_.element_detection < 2 || !(settings_.capture_wheel_functions & 1) || hoverStack_.empty()) {
            return false;
        }
        hoverProbeTimer_.stop();
        cursor_ = point;
        if (delta > 0 && hoverStack_.activeIndex + 1 < hoverStack_.hierarchy.size()) {
            ++hoverStack_.activeIndex;
        } else if (delta < 0 && hoverStack_.activeIndex > 0) {
            --hoverStack_.activeIndex;
        } else {
            return false;
        }
        updateHoverFrame();
        refreshAllOverlays(true);
        return true;
    }
    if (canvasBridge_.adjustAutoMosaicStrength(delta) || canvasBridge_.adjustStyleByWheel(delta)) {
        return true;
    }
    if (!(settings_.capture_wheel_functions & 2)) return false;
    const contracts::PixelRect updated = computeWheelResizeRect(*selection_, delta, snapshot_.virtualBounds);
    if (updated == *selection_) return false;
    setSelection(updated);
    return true;
}

void CaptureSession::handleRightClick(contracts::PixelPoint point) {
    if (!active_ || isModalOpen()) return;
    if (selection_.has_value()) {
        if (canvasBridge_.hasInlineTextEditor()) {
            canvasBridge_.cancelInlineTextEditor();
            refreshAllOverlays(true);
            return;
        }
        if (canvasBridge_.handleRightClick(*selection_) || canvasBridge_.resetArrowCurveAt(point, *selection_)) return;
        if (detector_ && settings_.quick_set_mark_rect == 1 && snapshot_.virtualBounds.contains(point)
            && canvasBridge_.supportsElementMark()) {
            const auto bounds = settings_.mark_limit_to_selection ? *selection_ : snapshot_.virtualBounds;
            if (bounds.contains(point)) {
                const auto level = settings_.element_detection >= 2 ? contracts::ElementDetectionLevel::UiAutomationSubControls
                                                                   : contracts::ElementDetectionLevel::TopLevelWindowsOnly;
                const auto hits = detector_->probeAt(point, level);
                if (const auto* hit = hits.active()) {
                    const auto pad = std::clamp(settings_.quick_mark_padding, 0, 999);
                    const auto target = contracts::PixelRect{hit->bounds.x - pad, hit->bounds.y - pad,
                        hit->bounds.width + 2 * pad, hit->bounds.height + 2 * pad}.intersection(bounds);
                    if (target && canvasBridge_.addElementMark(*target, *selection_)) return;
                }
            }
        }
    }
}

void CaptureSession::triggerConfiguredClickAction(contracts::PixelPoint point, int actionCode) {
    if (!active_ || isModalOpen() || actionCode == 16) return;
    if (actionCode == 9) { cancel(); return; }
    cursor_ = point;
    const bool fromHover = !selection_ && !dragging_ && confirmHoverSelection();
    if (!selection_ || (!fromHover && !selection_->contains(point))) return;
    if (dragging_) endDrag(point);
    if (!selection_) return;
    if (canvasBridge_.isAnnotationDragging()) canvasBridge_.endPointerInteraction(point, *selection_, shiftDown_, altDown_);
    if (actionCode == 1) commit(QStringLiteral("copy"));
    else if (actionCode == 2) commit(QStringLiteral("pin"));
    else if (actionCode == 5) commit(QStringLiteral("ocr"));
    else if (actionCode == 6) openSaveDialog();
    else if (actionCode == 7) commit(QStringLiteral("quick_save"));
}

const contracts::ScreenFrame* CaptureSession::cursorScreenFrame() const noexcept {
    for (const auto& frame : snapshot_.frames) {
        if (frame.display.physical.contains(cursor_)) return &frame;
    }
    return snapshot_.frames.empty() ? nullptr : &snapshot_.frames.front();
}

MagnifierCoordinateInfo CaptureSession::magnifierCoordinates() const noexcept {
    const auto* frame = cursorScreenFrame();
    const std::optional<contracts::PixelRect> phys = frame ? std::optional(frame->display.physical) : std::nullopt;
    return computeMagnifierCoordinates(cursor_, selection_, phys, magnifierOptions_.relativeCoordinates);
}

QColor CaptureSession::samplePhysicalColor(contracts::PixelPoint point) const {
    for (const auto& frame : snapshot_.frames) {
        if (frame.display.physical.contains(point) && !frame.image.empty()) {
            const int32_t lx = point.x - frame.display.physical.x;
            const int32_t ly = point.y - frame.display.physical.y;
            const uint8_t* px = frame.image.rowPtr(ly) + static_cast<std::size_t>(lx) * 4;
            return QColor(px[0], px[1], px[2], px[3]);
        }
    }
    return QColor(0, 0, 0);
}

QString CaptureSession::magnifierColorText(std::optional<QColor> colorOverride) const {
    if (magnifierOptions_.colorFormat.isEmpty()) return {};
    const QColor c = colorOverride.value_or(samplePhysicalColor(cursor_));
    return formatMagnifierColorValue(c, magnifierOptions_.colorFormat, cursor_, selection_, magnifierOptions_.formats);
}

bool CaptureSession::switchMagnifierColorFormat() {
    if (!active_ || isModalOpen() || magnifierOptions_.colorFormat.isEmpty()) return false;
    const auto next = nextEnabledColorFormat(magnifierOptions_.colorFormat, magnifierOptions_.formats);
    if (next.name == magnifierOptions_.colorFormat) return false;
    magnifierOptions_.colorFormat = next.name;
    refreshAllOverlays(true);
    emit magnifierOptionsChanged(magnifierOptions_);
    return true;
}

bool CaptureSession::switchMagnifierCoordinateMode() {
    if (!active_ || isModalOpen() || !magnifierCoordinates().relativeAvailable) return false;
    magnifierOptions_.relativeCoordinates = !magnifierOptions_.relativeCoordinates;
    refreshAllOverlays(true);
    emit magnifierOptionsChanged(magnifierOptions_);
    return true;
}

bool CaptureSession::copyMagnifierColorToClipboard() {
    if (!active_ || isModalOpen() || magnifierOptions_.colorFormat.isEmpty()) return false;
    const QString text = magnifierColorText();
    if (auto* cb = QApplication::clipboard()) {
        cb->setText(text);
    }
    emit colorCopied(text);
    cancel();
    return true;
}

bool CaptureSession::handleKeyPress(QKeyEvent* event) {
    if (!active_ || !event || isModalOpen()) return false;
    syncKeyboardModifiers(event->modifiers());
    if (!event->isAutoRepeat()) {
        shiftTapArmed_ = false;
        altTapArmed_ = false;
    }
    if (canvasBridge_.hasInlineTextEditor() && canvasBridge_.handleKeyPress(event, selection_)) return true;
    const auto id = matchBuiltinKey(*event, contracts::ShortcutCapture, settingsStore_, settings_.shortcuts_mix_keypad);

    if (id == "capture.close" || id == "capture.close_alt") {
        if (!canvasBridge_.cancelPointerInteraction() && !handlePolygonKey(Qt::Key_Escape)) requestCloseByKey();
        return true;
    }
    if (id == "capture.polygon" || id == "capture.mode_next" || id == "capture.mode_prev")
        return handlePolygonKey(Qt::Key_G);
    if (id == "capture.tips") {
        if (!event->isAutoRepeat()) settings_.capture_shortcut_tips = !settings_.capture_shortcut_tips;
        refreshAllOverlays();
        return true;
    }
    if (id == "capture.refresh") {
        if (!event->isAutoRepeat()) refreshFrames(event->nativeVirtualKey());
        return true;
    }
    if (id == "capture.cursor") {
        if (!event->isAutoRepeat()) toggleCapturedCursor();
        return true;
    }
    if (id == "capture.detect_mode") {
        settings_.element_detection = settings_.element_detection == 2 ? 1 : 2;
        if (detector_) detector_->warmUpSnapshot(settings_.element_detection == 2
            ? contracts::ElementDetectionLevel::UiAutomationSubControls : contracts::ElementDetectionLevel::TopLevelWindowsOnly);
        if (!selection_) probeHoverElement(cursor_);
        refreshAllOverlays();
        return true;
    }
    if (id == "capture.scroll_up" || id == "capture.scroll_down")
        return handleWheel(cursor_, id == "capture.scroll_up" ? 120 : -120);
    if (id.starts_with("capture.cursor_")) {
        auto point = cursor_;
        point.x += id.ends_with("_left") ? -1 : id.ends_with("_right") ? 1 : 0;
        point.y += id.ends_with("_up") ? -1 : id.ends_with("_down") ? 1 : 0;
        for (const auto& window : windows_) {
            const auto& display = window->displayGeometry();
            if (!display.physical.contains(point)) continue;
            if (window->isVisible() && QApplication::platformName() == QStringLiteral("windows")) {
                const auto local = display.physicalToLocal(point);
                QCursor::setPos(window->mapToGlobal(QPoint(qRound(local.x), qRound(local.y))));
            }
            moveCursor(point);
            break;
        }
        return true;
    }
    if (id == "capture.polygon_undo" && handlePolygonKey(Qt::Key_Backspace)) return true;
    if (id == "capture.confirm" && isDrawingPolygon()) return handlePolygonKey(Qt::Key_Return);
    if (id == "capture.copy" || id == "capture.confirm") return commit(QStringLiteral("copy"));
    if (id == "capture.save") return openSaveDialog() != nullptr;
    if (id == "capture.translate") return commit(QStringLiteral("translate"));
    if (id == "capture.qrcode") { dispatchToolbarAction(QStringLiteral("qrcode")); return true; }
    if (id == "capture.history_area_prev") { stepHistoryArea(-1); return true; }
    if (id == "capture.history_area_next") { stepHistoryArea(1); return true; }
    if (id == "capture.history_image_prev" || id == "capture.history_image_next") {
        if (!cursorUnderlay_.isNull()) toggleCapturedCursor();
        stepHistoryImage(id == "capture.history_image_prev" ? -1 : 1);
        return true;
    }
    if (id == "capture.full") {
        const auto* screen = cursorScreenFrame();
        if (screen && !dragging_ && !isModalOpen() && !canvasBridge_.isAnnotationDragging()) {
            const auto physical = screen->display.physical;
            applyHistorySelection(selection_ == physical ? snapshot_.virtualBounds : physical);
        }
        return true;
    }
    if (id == "capture.color") return copyMagnifierColorToClipboard();
    if (id == "capture.coords") return switchMagnifierCoordinateMode();
    if (id == "capture.coords_copy") {
        const auto point = magnifierCoordinates().displayPoint;
        QApplication::clipboard()->setText(QStringLiteral("%1, %2").arg(point.x).arg(point.y));
        return true;
    }
    if (id == "capture.color_format") {
        if (event->isAutoRepeat() || dragging_ || canvasBridge_.isAnnotationDragging()) return true;
        if (event->key() == Qt::Key_Shift) shiftTapArmed_ = true;
        else switchMagnifierColorFormat();
        return true;
    }
    if (id == "capture.auxiliary") {
        if (!event->isAutoRepeat() && !dragging_ && !canvasBridge_.isAnnotationDragging()) {
            if (event->key() == Qt::Key_Alt) altTapArmed_ = true;
            else toggleAuxiliary();
        }
        return true;
    }
    if (id == "capture.toggle_toolbar") {
        if (event->isAutoRepeat()) return true;
        if (dragging_) setSpaceDown(true);
        else if (selection_) {
            toolbarHidden_ = !toolbarHidden_;
            refreshAllOverlays();
        }
        return true;
    }
    if (id.starts_with("capture.move_") || id.starts_with("capture.shrink_") || id.starts_with("capture.expand_")) {
        const int dx = id.ends_with("_left") ? -1 : id.ends_with("_right") ? 1 : 0;
        const int dy = id.ends_with("_up") ? -1 : id.ends_with("_down") ? 1 : 0;
        const auto mode = id.starts_with("capture.shrink_") ? SelectionNudgeMode::Shrink :
                          id.starts_with("capture.expand_") ? SelectionNudgeMode::Expand : SelectionNudgeMode::Move;
        return nudgeSelection(dx, dy, mode);
    }
    if (id == "marks.undo") return canvasBridge_.undo();
    if (id == "marks.redo") return canvasBridge_.redo();
    if (id == "marks.clear") { canvasBridge_.clearAll(); return true; }
    if (id.starts_with("marks.") && selection_ && !dragging_ && !isModalOpen()) {
        shiftTapArmed_ = false;
        return canvasBridge_.activateToolShortcut(id);
    }
    static constexpr std::pair<std::string_view, const char*> actions[] = {
        {"capture.pin", "pin"}, {"capture.long", "long_shot"}, {"capture.record", "record"},
        {"capture.window_pin", "win_pin"}, {"capture.quick_save", "quick_save"}, {"capture.ocr_copy", "ocr_copy"},
        {"capture.document", "ocr_doc"}, {"capture.table", "ocr_table"}, {"capture.formula", "latex_ocr"},
        {"capture.print", "print"},
    };
    for (const auto& [key, action] : actions) if (key == id) return commit(QString::fromLatin1(action));
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)
        return canvasBridge_.handleKeyPress(event, selection_);
    return false;
}

bool CaptureSession::handleKeyRelease(QKeyEvent* event) {
    if (!active_ || !event || isModalOpen()) return false;
    syncKeyboardModifiers(event->modifiers());
    if (spaceDown_ && !event->isAutoRepeat() && matchBuiltinKey(*event, contracts::ShortcutCapture, settingsStore_,
            settings_.shortcuts_mix_keypad) == "capture.toggle_toolbar") {
        setSpaceDown(false);
        return true;
    }
    if (event->key() == Qt::Key_Alt && !event->isAutoRepeat() && altTapArmed_) {
        altTapArmed_ = false;
        if (!dragging_ && !canvasBridge_.isAnnotationDragging()) toggleAuxiliary();
        return true;
    }
    if (event->key() == Qt::Key_Shift && !event->isAutoRepeat()) {
        const bool shouldSwitch = shiftTapArmed_ && !dragging_ && !canvasBridge_.isAnnotationDragging();
        shiftTapArmed_ = false;
        if (shouldSwitch) return switchMagnifierColorFormat();
    }
    return false;
}

}  // namespace swooframe::ui
