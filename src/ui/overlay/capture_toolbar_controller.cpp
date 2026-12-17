#include "ui/overlay/capture_session.hpp"

#include <algorithm>
#include <utility>

#include <QPainter>
#include <QScreen>

#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"

namespace swooframe::ui {

void CaptureSession::bindServices(
    contracts::IAnnotationEngine* annotationEngine,
    contracts::ISettingsStore* settingsStore,
    std::shared_ptr<const contracts::IImageCodec> imageCodec,
    contracts::ITranslatorService* translatorService,
    contracts::IOcrEngine* ocrEngine) {
    canvasBridge_.setExternalEngine(annotationEngine);
    canvasBridge_.bindMarkingServices(ocrEngine, settingsStore);
    translateLayer_.setServices(translatorService, ocrEngine);
    qrLayer_.bindEngine(ocrEngine);
    settingsStore_ = settingsStore;
    imageCodec_ = std::move(imageCodec);
}

bool CaptureSession::startInPlaceTranslation() {
    if (!active_) return false;
    const auto sel = selection_.has_value() ? selection_ : displaySelection();
    if (!sel.has_value() || !sel->isValid()) return false;
    if (!selection_.has_value()) setSelection(*sel);
    if (translateLayer_.hasTranslatedBlocks() && translateLayer_.isVisibleOverlay()) {
        translateLayer_.setVisibleOverlay(false);
        return true;
    }
    if (translateLayer_.hasTranslatedBlocks() && !translateLayer_.isVisibleOverlay()) {
        translateLayer_.setVisibleOverlay(true);
        return true;
    }
    const contracts::ImageBuffer raw = captureBackend_.composeSelection(snapshot_, *sel);
    if (raw.empty() || !translateLayer_.startInPlaceTranslation(raw, settings_)) return false;
    emit automaticSaveRequested(raw, 8 | 2);
    return true;
}

const QImage& CaptureSession::cleanSelectionImage() const {
    const auto sel = selection_.has_value() ? selection_ : displaySelection();
    if (!sel.has_value() || !sel->isValid()) {
        cachedCleanSelection_ = QImage();
        cachedCleanRect_.reset();
        return cachedCleanSelection_;
    }
    if (cachedCleanRect_ == sel && !cachedCleanSelection_.isNull()) {
        return cachedCleanSelection_;
    }
    const contracts::ImageBuffer raw = captureBackend_.composeSelection(snapshot_, *sel);
    translatedBase_ = {};
    if (raw.empty()) {
        cachedCleanSelection_ = QImage();
    } else {
        const QImage view(raw.data(), raw.width(), raw.height(), raw.stride(), QImage::Format_RGBA8888);
        cachedCleanSelection_ = view.copy();
    }
    cachedCleanRect_ = sel;
    return cachedCleanSelection_;
}

const QImage& CaptureSession::annotationBaseImage() const {
    const auto& clean = cleanSelectionImage();
    if (clean.isNull() || !selection_ || !translateLayer_.hasTranslatedBlocks() || !translateLayer_.isVisibleOverlay())
        return clean;
    if (translatedBase_.isNull()) {
        const auto base = contracts::ImageBuffer::fromRaw(clean.constBits(), clean.width(), clean.height(), clean.bytesPerLine());
        const auto translated = translateLayer_.composeTranslatedSelection(base, *selection_);
        translatedBase_ = QImage(translated.data(), translated.width(), translated.height(), translated.stride(),
                                 QImage::Format_RGBA8888).copy();
    }
    return translatedBase_;
}

contracts::ImageBuffer CaptureSession::currentAnnotatedSelectionImage() const {
    const auto sel = selection_.has_value() ? selection_ : displaySelection();
    if (!sel.has_value() || !sel->isValid()) return {};
    const contracts::ImageBuffer raw = captureBackend_.composeSelection(snapshot_, *sel);
    if (raw.empty()) return {};
    const auto translated = translateLayer_.composeTranslatedSelection(raw, *sel);
    return applyPolygonMask(canvasBridge_.composeAnnotatedSelection(translated, *sel));
}

void CaptureSession::ensureAutomaticWatermark() {
    if (std::exchange(pendingAutomaticWatermark_, false)) canvasBridge_.ensureWatermark();
}

OverlayScreenWidget* CaptureSession::toolbarOwner(const contracts::PixelRect& rect) const {
    if (manualToolbarOwner_) return manualToolbarOwner_;
    OverlayScreenWidget* firstOverlap = nullptr;
    for (const auto& win : windows_) {
        if (rect.intersection(win->displayGeometry().physical).has_value()) {
            if (!firstOverlap) firstOverlap = win.get();
            if (win->displayGeometry().physical.contains(toolbarAnchorPoint_)) return win.get();
        }
    }
    return firstOverlap;
}

std::optional<QPoint> CaptureSession::manualToolbarPosition(const OverlayScreenWidget* win) const noexcept {
    if (manualToolbarOwner_ && manualToolbarOwner_ == win && manualToolbarPos_.has_value()) {
        return manualToolbarPos_;
    }
    return std::nullopt;
}

void CaptureSession::setManualToolbarPosition(OverlayScreenWidget* owner, const QPoint& localPos) {
    if (!owner || !active_ || !selection_ || dragging_ || canvasBridge_.isAnnotationDragging()
        || toolbarHidden_ || isModalOpen()) return;
    manualToolbarOwner_ = owner;
    manualToolbarPos_ = localPos;
    refreshAllOverlays(true);
}

void CaptureSession::resetToolbarPosition() {
    if (!active_ || isModalOpen()) return;
    manualToolbarOwner_ = nullptr;
    manualToolbarPos_.reset();
    refreshAllOverlays(true);
}

void CaptureSession::syncAllToolbars() {
    const QString slot = canvasBridge_.activeToolSlot();
    const ToolbarUiStyle& style = canvasBridge_.uiStyle();
    const bool canUndo = canvasBridge_.canUndo();
    for (auto& win : windows_) {
        if (auto* tb = win->toolbar()) {
            tb->syncAnnotationState(slot, style, canUndo);
        }
    }
}

void CaptureSession::dispatchToolbarAction(const QString& action, OverlayScreenWidget* owner) {
    if (!active_) return;
    if (action == QStringLiteral("qrcode")) {
        if (qrLayer_.toggle(*this)) refreshAllOverlays(true);
        return;
    }
    if (action == QStringLiteral("cancel")) {
        cancel();
        return;
    }
    if (action == QStringLiteral("save")) {
        openSaveDialog(owner);
        return;
    }
    commit(action);
}

SelectionCoordinateDialog* CaptureSession::openCoordinateEditor(OverlayScreenWidget* owner) {
    if (!active_ || !selection_.has_value() || dragging_ || canvasBridge_.isAnnotationDragging() || isModalOpen())
        return nullptr;
    OverlayScreenWidget* host = owner ? owner : informationOwner(*selection_);
    if (!host && !windows_.empty()) host = windows_.front().get();
    canvasBridge_.commitInlineTextEditor(*selection_);
    shiftDown_ = altDown_ = spaceDown_ = shiftTapArmed_ = false;
    for (auto& win : windows_) win->infoOptionsPanel()->hide();

    auto* editor = new SelectionCoordinateDialog(
        *selection_, snapshot_.virtualBounds, host, lockedAspectRatio_, lastSelection_, settingsStore_);
    coordinateEditor_ = editor;
    refreshAllOverlays(true);

    QPointer<QWidget> keyboardOwner;
    if (auto* grabber = QWidget::keyboardGrabber();
        std::ranges::any_of(windows_, [grabber](const auto& window) { return window.get() == grabber; })) {
        keyboardOwner = grabber;
        grabber->releaseKeyboard();
    }
    connect(editor, &SelectionCoordinateDialog::cancelCaptureRequested, this, &CaptureSession::cancel);
    connect(editor, &QDialog::finished, editor, &QObject::deleteLater);
    connect(editor, &QDialog::finished, this, [this, editor, owner = QPointer(host), keyboardOwner](int result) {
        if (coordinateEditor_ != editor) return;
        coordinateEditor_.clear();
        if (!active_) return;
        if (result == QDialog::Accepted) {
            hoverTransition_.stop(true);
            const auto requested = editor->requestedRect();
            if (selection_ && (requested.width != selection_->width || requested.height != selection_->height))
                polygonClip_ = {};
            lockedAspectRatio_ = editor->lockedAspectRatio();
            if (selection_ != requested) setSelection(requested);
            else refreshAllOverlays(true);
        } else {
            refreshAllOverlays(true);
        }
        if (active_) {
            if (owner) {
                owner->activateWindow();
                owner->setFocus();
            }
            if (keyboardOwner) keyboardOwner->grabKeyboard();
        }
    });

    editor->adjustSize();
    if (host) {
        const QPoint c = host->geometry().center();
        editor->move(c.x() - editor->width() / 2, c.y() - editor->height() / 2);
    }
    editor->open();
    return editor;
}

ToolbarCustomizerDialog* CaptureSession::openToolbarCustomizer(OverlayScreenWidget* owner, const QString& focusedAction) {
    if (!active_ || isModalOpen()) return nullptr;
    OverlayScreenWidget* host = owner;
    if (!host && selection_.has_value()) host = toolbarOwner(*selection_);
    if (!host && !windows_.empty()) host = windows_.front().get();
    if (selection_) canvasBridge_.commitInlineTextEditor(*selection_);
    shiftDown_ = altDown_ = spaceDown_ = shiftTapArmed_ = false;

    for (auto& win : windows_) {
        if (auto* tb = win->toolbar()) tb->closeSecondaryBar();
    }

    const QColor accent(QString::fromStdString(settings_.theme_color));
    auto* dlg = new ToolbarCustomizerDialog(
        QString::fromStdString(settings_.capture_function_buttons),
        host,
        QString::fromStdString(settings_.glass_effect),
        accent.isValid() ? accent : QColor(QStringLiteral("#ff3388ff")),
        true,
        resolveEffectiveDarkMode(settings_.theme_mode));
    const auto initial = dlg->serializedValue();
    customizerDialog_ = dlg;
    refreshAllOverlays(true);

    QPointer<QWidget> keyboardOwner;
    if (auto* grabber = QWidget::keyboardGrabber();
        std::ranges::any_of(windows_, [grabber](const auto& window) { return window.get() == grabber; })) {
        keyboardOwner = grabber;
        grabber->releaseKeyboard();
    }
    connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
    connect(dlg, &QDialog::finished, this, [this, dlg, initial, host, keyboardOwner](int result) {
        if (customizerDialog_ != dlg || !active_) return;
        customizerDialog_.clear();
        const auto serialized = dlg->serializedValue();
        if (result == QDialog::Accepted && serialized != initial) {
            settings_.capture_function_buttons = serialized.toStdString();
            for (auto& win : windows_) {
                if (auto* tb = win->toolbar())
                    tb->setFunctionButtonsConfig(serialized, settings_.capture_display_secondary_buttons);
            }
            if (settingsStore_) {
                auto latest = settingsStore_->current();
                latest.capture_function_buttons = settings_.capture_function_buttons;
                settingsStore_->save(latest);
            }
            emit functionButtonsChanged(serialized);
        }
        refreshAllOverlays(true);
        if (host) {
            host->activateWindow();
            host->setFocus();
        }
        if (keyboardOwner) keyboardOwner->grabKeyboard();
    });

    if (host && host->screen()) {
        const QPoint c = host->screen()->availableGeometry().center();
        dlg->move(c.x() - dlg->width() / 2, c.y() - dlg->height() / 2);
    }
    dlg->open();
    if (!focusedAction.isEmpty()) dlg->focusActionRow(focusedAction);
    return dlg;
}

OverlaySaveDialog* CaptureSession::openSaveDialog(OverlayScreenWidget* owner) {
    if (!active_ || dragging_ || isModalOpen()) return nullptr;
    if (!selection_ && !confirmHoverSelection()) return nullptr;
    ensureAutomaticWatermark();
    canvasBridge_.commitInlineTextEditor(*selection_);
    const contracts::ImageBuffer img = currentAnnotatedSelectionImage();
    if (img.empty()) {
        emit failed(QStringLiteral("无法生成可保存的选区图像"));
        return nullptr;
    }

    OverlayScreenWidget* host = owner ? owner : toolbarOwner(*selection_);
    if (!host && !windows_.empty()) host = windows_.front().get();

    auto* dlg = new OverlaySaveDialog(
        img,
        settings_,
        QString::fromStdString(settings_.capture_directory),
        settingsStore_,
        imageCodec_, nullptr, saveFilenameContext_);
    saveDialog_ = dlg;
    refreshAllOverlays(true);

    const contracts::PixelRect savedRect = *selection_;
    connect(dlg, &OverlaySaveDialog::imageSaved, this, [this, dlg, savedRect, img](const QString& path) {
        const QString pathCopy = path;
        const contracts::PixelRect rectCopy = savedRect;
        const contracts::ImageBuffer imgCopy = img;
        if (saveDialog_ == dlg) saveDialog_.clear();
        emit imageSaved(pathCopy);
        if (active_) {
            lastSelection_ = rectCopy;
            disposeSession();
            emit completed(rectCopy, imgCopy, QStringLiteral("save"));
        }
    });
    connect(dlg, &QDialog::finished, this, [this, dlg](int) {
        if (saveDialog_ == dlg) {
            saveDialog_.clear();
            if (active_) refreshAllOverlays(true);
        }
    });
    connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
    emit saveDialogOpened(dlg);
    emit automaticSaveRequested(img, 16);
    dlg->openForSettings(host);
    return dlg;
}

}  // namespace swooframe::ui
