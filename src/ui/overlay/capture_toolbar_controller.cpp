#include "ui/overlay/capture_session.hpp"

#include <algorithm>

#include <QPainter>

#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"

namespace pixelpin::ui {

void CaptureSession::bindServices(
    contracts::IAnnotationEngine* annotationEngine,
    contracts::ISettingsStore* settingsStore,
    contracts::IImageCodec* imageCodec,
    contracts::ITranslatorService* translatorService,
    contracts::IOcrEngine* ocrEngine) {
    canvasBridge_.setExternalEngine(annotationEngine);
    canvasBridge_.bindAutoMosaicServices(ocrEngine, settingsStore);
    translateLayer_.setServices(translatorService, ocrEngine);
    qrLayer_.bindEngine(ocrEngine);
    settingsStore_ = settingsStore;
    watermark_ = settingsStore_ && settings_.watermark_auto_add_screenshot ? WatermarkStamp::load(*settingsStore_) : WatermarkStamp{};
    imageCodec_ = imageCodec;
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
    if (raw.empty()) return false;
    return translateLayer_.startInPlaceTranslation(raw, settings_);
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
    if (raw.empty()) {
        cachedCleanSelection_ = QImage();
    } else {
        const QImage view(raw.data(), raw.width(), raw.height(), raw.stride(), QImage::Format_RGBA8888);
        cachedCleanSelection_ = view.copy();
    }
    cachedCleanRect_ = sel;
    return cachedCleanSelection_;
}

contracts::ImageBuffer CaptureSession::currentAnnotatedSelectionImage() const {
    const auto sel = selection_.has_value() ? selection_ : displaySelection();
    if (!sel.has_value() || !sel->isValid()) return {};
    const contracts::ImageBuffer raw = captureBackend_.composeSelection(snapshot_, *sel);
    if (raw.empty()) return {};
    auto translated = translateLayer_.composeTranslatedSelection(raw, *sel);
    if (!watermark_.isEmpty() && !translated.empty()) {
        QImage output(translated.data(), translated.width(), translated.height(), translated.stride(), QImage::Format_RGBA8888);
        QPainter painter(&output);
        watermark_.paint(painter, QRectF(output.rect()));
    }
    return applyPolygonMask(canvasBridge_.composeAnnotatedSelection(translated, *sel));
}

void CaptureSession::paintAutomaticWatermark(QPainter& painter, const contracts::PixelRect& area) const {
    watermark_.paint(painter, QRectF(area.x, area.y, area.width, area.height));
}

OverlayScreenWidget* CaptureSession::toolbarOwner(const contracts::PixelRect& rect) const {
    if (manualToolbarOwner_) return manualToolbarOwner_;
    const contracts::PixelPoint br{std::max(rect.x, rect.right() - 1), std::max(rect.y, rect.bottom() - 1)};
    OverlayScreenWidget* firstOverlap = nullptr;
    for (const auto& win : windows_) {
        if (rect.intersection(win->displayGeometry().physical).has_value()) {
            if (!firstOverlap) firstOverlap = win.get();
            if (win->displayGeometry().physical.contains(br)) return win.get();
        }
    }
    return firstOverlap ? firstOverlap : informationOwner(rect);
}

std::optional<QPoint> CaptureSession::manualToolbarPosition(const OverlayScreenWidget* win) const noexcept {
    if (manualToolbarOwner_ && manualToolbarOwner_ == win && manualToolbarPos_.has_value()) {
        return manualToolbarPos_;
    }
    return std::nullopt;
}

void CaptureSession::setManualToolbarPosition(OverlayScreenWidget* owner, const QPoint& localPos) {
    if (!owner) return;
    manualToolbarOwner_ = owner;
    const QSize tbSize = owner->toolbar() ? owner->toolbar()->size() : QSize(120, 40);
    const int cx = std::clamp(localPos.x(), 0, std::max(0, owner->width() - tbSize.width()));
    const int cy = std::clamp(localPos.y(), 0, std::max(0, owner->height() - tbSize.height()));
    manualToolbarPos_ = QPoint(cx, cy);
    refreshAllOverlays(true);
}

void CaptureSession::resetToolbarPosition() {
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
    if (action == QStringLiteral("translate")) {
        startInPlaceTranslation();
        return;
    }
    commit(action);
}

SelectionCoordinateDialog* CaptureSession::openCoordinateEditor(OverlayScreenWidget* owner) {
    if (!active_ || !selection_.has_value() || dragging_ || isModalOpen()) return nullptr;
    OverlayScreenWidget* host = owner ? owner : informationOwner(*selection_);
    if (!host && !windows_.empty()) host = windows_.front().get();
    for (auto& win : windows_) win->infoOptionsPanel()->hide();

    auto* editor = new SelectionCoordinateDialog(
        *selection_, snapshot_.virtualBounds, host, lockedAspectRatio_, lastSelection_);
    coordinateEditor_ = editor;
    refreshAllOverlays(true);

    connect(editor, &SelectionCoordinateDialog::cancelCaptureRequested, this, &CaptureSession::cancel);
    connect(editor, &QDialog::finished, this, [this, editor](int result) {
        if (coordinateEditor_ != editor) return;
        coordinateEditor_.clear();
        if (active_ && result == QDialog::Accepted) {
            lockedAspectRatio_ = editor->lockedAspectRatio();
            setSelection(editor->requestedRect());
        } else if (active_) {
            refreshAllOverlays(true);
        }
        editor->deleteLater();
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

    for (auto& win : windows_) {
        if (auto* tb = win->toolbar()) tb->closeSecondaryBar();
    }

    const QColor accent(QString::fromStdString(settings_.theme_color));
    auto* dlg = new ToolbarCustomizerDialog(
        QString::fromStdString(settings_.capture_function_buttons),
        host,
        QString::fromStdString(settings_.glass_effect),
        accent.isValid() ? accent : QColor(QStringLiteral("#ff3388ff")));
    if (!focusedAction.isEmpty()) dlg->focusActionRow(focusedAction);
    customizerDialog_ = dlg;
    refreshAllOverlays(true);

    connect(dlg, &ToolbarCustomizerDialog::buttonsConfigChanged, this, [this](const QString& serialized) {
        settings_.capture_function_buttons = serialized.toStdString();
        for (auto& win : windows_) {
            if (auto* tb = win->toolbar()) {
                tb->setFunctionButtonsConfig(serialized, settings_.capture_display_secondary_buttons);
            }
        }
        if (settingsStore_) settingsStore_->save(settings_);
        refreshAllOverlays(true);
        emit functionButtonsChanged(serialized);
    });
    connect(dlg, &QDialog::finished, this, [this, dlg](int) {
        if (customizerDialog_ == dlg) {
            customizerDialog_.clear();
            if (active_) refreshAllOverlays(true);
        }
        dlg->deleteLater();
    });

    if (host) {
        const QPoint c = host->geometry().center();
        dlg->move(c.x() - dlg->width() / 2, c.y() - dlg->height() / 2);
    }
    dlg->open();
    return dlg;
}

OverlaySaveDialog* CaptureSession::openSaveDialog(OverlayScreenWidget* owner) {
    if (!active_ || !selection_.has_value() || isModalOpen()) return nullptr;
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
        imageCodec_,
        host);
    saveDialog_ = dlg;
    refreshAllOverlays(true);

    const contracts::PixelRect savedRect = *selection_;
    connect(dlg, &OverlaySaveDialog::imageSaved, this, [this, savedRect, img](const QString& path) {
        const QString pathCopy = path;
        const contracts::PixelRect rectCopy = savedRect;
        const contracts::ImageBuffer imgCopy = img;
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
        dlg->deleteLater();
    });

    dlg->adjustSize();
    if (host) {
        const QPoint c = host->geometry().center();
        dlg->move(c.x() - dlg->width() / 2, c.y() - dlg->height() / 2);
    }
    dlg->open();
    return dlg;
}

}  // namespace pixelpin::ui
