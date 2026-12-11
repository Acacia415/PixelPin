#include "app_controller.hpp"

#include <algorithm>
#include <filesystem>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeData>
#include <QTimer>
#include <QUrl>

#include "ui/desktop/fixed_toolbar_widget.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/pin/pin_image_identity.hpp"
#include "ui/pin/pin_live_window_mirror.hpp"
#include "ui/pin/pin_mime_data.hpp"
#include "ui/pin/pin_window.hpp"

namespace pixelpin::app {

namespace {

QImage toQImageCopy(const contracts::ImageBuffer& buffer) {
    if (buffer.empty()) return {};
    const QImage view(buffer.data(), buffer.width(), buffer.height(), buffer.stride(), QImage::Format_RGBA8888);
    return view.copy();
}

}  // namespace

ui::CaptureSession* AppController::triggerCapture(const QString& presetAction, bool polygon) {
    if (activeCapture_ && activeCapture_->isActive()) return nullptr;
    ++captureTriggerCount_;
    emit captureRequested();
    if (!interactiveUi_) return nullptr;
    return startCaptureSession(presetAction, true, polygon);
}

ui::CaptureSession* AppController::startCaptureSession(const QString& presetAction, bool showOverlays, bool polygon) {
    if (!services_.capture || (activeCapture_ && activeCapture_->isActive())) return nullptr;
    activeCapture_.reset();
    pendingCaptureAction_ = presetAction;
    const auto cfg = currentSettings();
    activeCapture_ = std::make_unique<ui::CaptureSession>(
        *services_.capture, cfg, services_.elementDetector.get(), lastSelection_, this);
    activeCapture_->bindServices(services_.annotations.get(), services_.settings.get(),
                                 services_.imageCodec, services_.translator.get(), services_.ocr.get());
    activeCapture_->bindArchiveStore(services_.pinArchive.get());
    connect(activeCapture_.get(), &ui::CaptureSession::saveDialogOpened, this, &AppController::trackManagedWindow);

    if (desktopEntry_ && cfg.desktop_hide_screenshot) {
        desktopEntry_->setCaptureActive(true);
    }

    connect(activeCapture_.get(), &ui::CaptureSession::completed, this,
            [this](const contracts::PixelRect& sel, const contracts::ImageBuffer& img, const QString& act) {
                lastSelection_ = sel;
                lastCaptureImage_ = toQImageCopy(img);
                activeCapture_->recordCaptureHistory(sel);
                if (desktopEntry_) {
                    desktopEntry_->setCaptureActive(false);
                    refreshHistoryEntry();
                }
                if (act != QStringLiteral("save")) dispatchSelectionAction(sel, img, act);
            });
    connect(activeCapture_.get(), &ui::CaptureSession::cancelled, this, [this]() {
        if (desktopEntry_) desktopEntry_->setCaptureActive(false);
    });
    connect(activeCapture_.get(), &ui::CaptureSession::qrCodeCopied, this, [this](const QString&) {
        if (trayIcon_ && trayIcon_->isVisible())
            trayIcon_->showMessage(QStringLiteral("PixelPin"), QStringLiteral("已复制二维码内容"), QSystemTrayIcon::Information, 3500);
    });
    connect(activeCapture_.get(), &ui::CaptureSession::failed, this, [this](const QString&) {
        if (desktopEntry_) desktopEntry_->setCaptureActive(false);
    });
    connect(activeCapture_.get(), &ui::CaptureSession::functionButtonsChanged, this,
            [this](const QString& serialized) {
                if (!services_.settings) return;
                auto next = services_.settings->current();
                next.capture_function_buttons = serialized.toStdString();
                (void)services_.settings->save(next);
            });
    connect(activeCapture_.get(), &ui::CaptureSession::selectionChanged, this,
            [this](const std::optional<contracts::PixelRect>& sel) {
                if (pendingCaptureAction_.isEmpty() || !activeCapture_ || activeCapture_->isDragging()) return;
                if (!sel.has_value() || sel->width < 4 || sel->height < 4) return;
                const QString preset = std::exchange(pendingCaptureAction_, QString{});
                if (preset == QStringLiteral("translate")) {
                    activeCapture_->startInPlaceTranslation();
                } else if (preset == QStringLiteral("save")) {
                    activeCapture_->openSaveDialog();
                } else {
                    const QPointer<ui::CaptureSession> cap(activeCapture_.get());
                    QTimer::singleShot(0, this, [cap, preset]() {
                        if (cap && cap->isActive()) cap->commit(preset);
                    });
                }
            });

    if (!activeCapture_->start()) {
        if (desktopEntry_) desktopEntry_->setCaptureActive(false);
        activeCapture_.reset();
        return nullptr;
    }
    if (polygon) activeCapture_->setPolygonMode(true);
    if (showOverlays && interactiveUi_) activeCapture_->showOverlays();
    return activeCapture_.get();
}

ui::PinWindow* AppController::triggerPinAction() {
    ++pinTriggerCount_;
    emit pinRequested();
    if (!interactiveUi_) return nullptr;
    if (activeCapture_ && activeCapture_->isActive()) {
        activeCapture_->commit(QStringLiteral("pin"));
        return nullptr;
    }

    const auto cfg = currentSettings();
    const QMimeData* mime = QApplication::clipboard()->mimeData();
    const QImage image = ui::resolvePinMime(mime, cfg.pin_supported_types, lastCaptureImage_);
    if (image.isNull() && trayIcon_ && trayIcon_->isVisible()) {
        trayIcon_->showMessage(QStringLiteral("PixelPin"), QStringLiteral("剪贴板没有可贴图的内容。"),
                               QSystemTrayIcon::Information, 3500);
    }
    return pinResolvedPayload(image);
}

ui::PinWindow* AppController::pinResolvedPayload(const QImage& image) {
    if (image.isNull()) return nullptr;
    const auto cfg = currentSettings();
    if (cfg.pin_repeat_action == 3) return spawnPinFromImage(image);
    const QByteArray digest = ui::pinImageDigest(image);
    for (const auto& candidate : openPins_) {
        if (!candidate || candidate->isClosed()) continue;
        const QImage base = candidate->exportImage(true);
        if (base.size() != image.size() || ui::pinImageDigest(base) != digest) continue;
        switch (cfg.pin_repeat_action) {
        case 0: return nullptr;
        case 2: restoreLastClosedPin(); return nullptr;
        default:
            if (candidate->isUserHidden() && !cfg.pin_keep_hidden_on_new) setPinsUserHidden(false);
            candidate->playAttentionShake();
            candidate->raise();
            candidate->activateWindow();
            return candidate;
        }
    }
    return spawnPinFromImage(image);
}

ui::PinWindow* AppController::spawnPinFromImage(
    const QImage& image, std::optional<contracts::PixelRect> originRect, bool liveWindowMirror) {
    if (image.isNull()) return nullptr;
    const auto cfg = currentSettings();
    const auto displays = originRect && cfg.pin_position == 0 && services_.capture
        ? services_.capture->enumerateDisplays() : std::vector<contracts::DisplayGeometry>{};
    std::unique_ptr<ui::PinWindow> provisional;
    if (liveWindowMirror && originRect && interactiveUi_) {
        if (auto source = ui::PinNativeWindowSource::detect(*originRect)) {
            const auto roi = source->screenSelection();
            const QImage fallback = image.copy(roi.x - originRect->x, roi.y - originRect->y, roi.width, roi.height);
            provisional = std::make_unique<ui::PinWindow>(fallback, cfg, roi, nullptr, displays);
            auto* mirror = new ui::PinLiveWindowMirror(provisional.get(), std::move(source), provisional.get());
            if (!mirror->start()) provisional.reset();
        }
        if (!provisional && trayIcon_ && trayIcon_->isVisible()) {
            trayIcon_->showMessage(QStringLiteral("PixelPin"),
                QStringLiteral("未能映射源窗口，已创建静态图片贴图。"), QSystemTrayIcon::Information, 3500);
        }
    }
    auto* pin = provisional ? provisional.release() : new ui::PinWindow(image, cfg, originRect, nullptr, displays);
    if (services_.pinArchive) {
        std::string activeGroup = "default";
        for (const auto& g : services_.pinArchive->listGroups()) {
            if (g.active) { activeGroup = g.id; break; }
        }
        pin->setGroupId(QString::fromStdString(activeGroup));
    }
    if (!cfg.pin_keep_hidden_on_new) setPinsUserHidden(false);
    registerPin(pin, true);
    if (interactiveUi_) {
        pin->show();
        pin->raise();
        pin->saveOpenArchive();
    }
    return pin;
}

ui::PinWindow* AppController::spawnPinFromBuffer(
    const contracts::ImageBuffer& buffer, std::optional<contracts::PixelRect> originRect, bool liveWindowMirror) {
    return spawnPinFromImage(toQImageCopy(buffer), originRect, liveWindowMirror);
}

ui::PinWindow* AppController::spawnPinFromFile(const QString& filePath) {
    const int mask = currentSettings().pin_supported_types;
    const QFileInfo info(filePath);
    if (!info.exists()) return nullptr;
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(info.absoluteFilePath())});
    if (!ui::canAcceptPinMime(mime, mask)) return nullptr;
    if (QFile file(filePath); services_.imageCodec && info.isFile() && file.open(QIODevice::ReadOnly)) {
        const QByteArray raw = file.readAll();
        const auto decoded = services_.imageCodec->decode(
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(raw.constData()),
                                     static_cast<std::size_t>(raw.size())));
        if (decoded && !decoded->empty()) return pinResolvedPayload(toQImageCopy(*decoded));
    }
    return pinResolvedPayload(ui::resolvePinMime(&mime, mask));
}

QString AppController::quickSaveBuffer(const contracts::ImageBuffer& image) {
    if (image.empty() || !services_.imageCodec) return {};
    const auto cfg = currentSettings();
    QString targetDir = QString::fromStdString(cfg.capture_directory).trimmed();
    if (targetDir.isEmpty() && services_.settings) {
        const auto fallbackDir = services_.settings->storagePolicy().dataDirectory / "captures";
        targetDir = QString::fromStdWString(fallbackDir.wstring());
    }
    if (targetDir.isEmpty()) targetDir = QDir::tempPath();

    QString ext = QString::fromStdString(cfg.save_format).trimmed().toLower();
    if (ext == QStringLiteral("jpeg")) ext = QStringLiteral("jpg");
    if (ext == QStringLiteral("tif")) ext = QStringLiteral("tiff");
    const auto configuredFormat = contracts::imageFormatForExtension(ext.toStdString());
    if (!configuredFormat) ext = QStringLiteral("png");
    const auto fmt = configuredFormat.value_or(contracts::EncodedImageFormat::Png);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss_zzz"));
    const QString outPath = QDir(targetDir).filePath(QStringLiteral("PixelPin_%1.%2").arg(stamp, ext));
    const std::filesystem::path fsOut(outPath.toStdWString());
    if (services_.settings && !services_.settings->isStoragePathAllowed(fsOut, true)) return {};
    QDir().mkpath(QFileInfo(outPath).absolutePath());
    const auto encoded = services_.imageCodec->encode(image, fmt, cfg.save_quality, cfg.save_write_exif);
    if (encoded.empty()) return {};
    QFile f(outPath);
    if (!f.open(QIODevice::WriteOnly)) return {};
    if (f.write(reinterpret_cast<const char*>(encoded.data()), static_cast<qint64>(encoded.size())) <= 0) return {};
    f.close();
    lastQuickSavedPath_ = outPath;
    emit quickSaveCompleted(outPath);
    return outPath;
}

void AppController::registerPin(ui::PinWindow* pin, bool runInitialOcr) {
    pin->setAttribute(Qt::WA_DeleteOnClose, true);
    auto document = services_.annotations ? services_.annotations->createEmptyDocument() : nullptr;
    pin->bindServices(services_.ocr.get(), nullptr, services_.pinArchive.get(), services_.settings.get(), runInitialOcr,
                      std::move(document), ocrWorker_.get(), services_.imageCodec);
    connect(pin, &ui::PinWindow::ocrSplitWindowRequested, this,
            [this](const contracts::ImageBuffer& buf, const contracts::OcrResult& cached) {
                openOcrWindow(buf, cached.ok ? std::optional(cached) : std::nullopt);
            });
    connect(pin, &ui::PinWindow::closedToArchive, this, &AppController::refreshHistoryEntry);
    connect(pin, &ui::PinWindow::saveDialogOpened, this, &AppController::trackManagedWindow);
    connect(pin, &ui::PinWindow::dragShakeRequested, this, [this, pin]() { onPinDragShake(pin); });
    connect(pin, &ui::PinWindow::taskbarPreferenceChanged, this,
            [this]() { applyUpdatedSettings(currentSettings(), false); });
    connect(pin, &ui::PinWindow::ocrConfirmationRequested, this,
            [this, pin](int flag, const QString& text) { openPinOcrConfirmation(pin, flag, text); });
    connect(pin, &ui::PinWindow::imageWorkflowRequested, this,
            [this](const QString& action, const contracts::ImageBuffer& image) { dispatchSelectionAction({}, image, action); });
    connect(pin, &ui::PinWindow::replacementRequested, this, [this, pin](const QImage& image) {
        const auto cfg = currentSettings();
        const QPoint center = pin->globalContentRect().center();
        auto* replacement = spawnPinFromImage(image);
        if (!replacement) return;
        replacement->move(center - QPoint(replacement->width() / 2, replacement->height() / 2));
        if (cfg.pin_ensure_displayed) replacement->ensureDisplayed();
        if (interactiveUi_) {
            replacement->activateWindow();
            replacement->saveOpenArchive();
        }
        if (cfg.pin_replace_action != 0) pin->closeAsReplacedSource(cfg.pin_replace_action == 2);
    });
    std::erase_if(openPins_, [](const auto& existing) { return existing.isNull(); });
    openPins_.emplace_back(pin);
    trackManagedWindow(pin);
}

void AppController::restoreStartupPinsIfConfigured() {
    startupPinsRestored_ = true;
    const auto cfg = currentSettings();
    if (!cfg.pin_restore_on_startup || !services_.pinArchive) return;
    QString activeGroup = QStringLiteral("default");
    for (const auto& group : services_.pinArchive->listGroups()) {
        if (group.active) activeGroup = QString::fromStdString(group.id);
        for (const auto& item : services_.pinArchive->loadGroupPins(group.id, false)) {
            auto restored = ui::PinWindow::fromArchiveItem(item, cfg);
            if (restored) registerPin(restored.release(), false);
        }
    }
    updatePinGroupVisibility(activeGroup);
}

void AppController::updatePinGroupVisibility(const QString& groupId) {
    for (const auto& pin : openPins_) {
        if (!pin || pin->isClosed()) continue;
        const bool visible = interactiveUi_ && pin->groupId() == groupId && !pin->isUserHidden();
        if (pin->isVisible() == visible) continue;
        pin->setAttribute(Qt::WA_ShowWithoutActivating, visible);
        pin->setVisible(visible);
        pin->setAttribute(Qt::WA_ShowWithoutActivating, false);
    }
}

void AppController::setPinsUserHidden(bool hidden, const ui::PinWindow* except) {
    if (!interactiveUi_) return;
    if (!hidden) pinShakeOwner_.clear();
    const bool adjust = !hidden && currentSettings().pin_ensure_displayed;
    bool changed = false;
    for (const auto& pin : openPins_) {
        if (!pin || pin == except || pin->isClosed() || pin->isUserHidden() == hidden) continue;
        pin->setUserHidden(hidden);
        if (adjust) pin->ensureDisplayed();
        pin->saveOpenArchive();
        changed = true;
    }
    if (!changed) return;
    QString activeGroup = QStringLiteral("default");
    if (services_.pinArchive) {
        for (const auto& group : services_.pinArchive->listGroups()) {
            if (group.active) activeGroup = QString::fromStdString(group.id);
        }
    }
    updatePinGroupVisibility(activeGroup);
}

void AppController::handleGlobalMouseGesture(const contracts::MouseGestureEvent& event) {
    if (event.phase != contracts::MouseGesturePhase::Completed) return;
    const int32_t x = std::min(event.startPoint.x, event.currentPoint.x);
    const int32_t y = std::min(event.startPoint.y, event.currentPoint.y);
    const int32_t w = std::abs(event.currentPoint.x - event.startPoint.x);
    const int32_t h = std::abs(event.currentPoint.y - event.startPoint.y);
    if (w < 4 || h < 4 || !services_.capture) return;

    const auto snap = services_.capture->captureAllDisplays();
    const contracts::PixelRect region{x, y, w, h};
    const auto buf = services_.capture->composeSelection(snap, region);
    if (buf.empty()) return;

    QString act = QStringLiteral("copy");
    if (event.action == contracts::GlobalActionId::PinClipboard) act = QStringLiteral("pin");
    else if (event.action == contracts::GlobalActionId::OcrCapture) act = QStringLiteral("ocr");
    else if (event.action == contracts::GlobalActionId::QuickSaveCapture) act = QStringLiteral("quick_save");
    else if (event.action == contracts::GlobalActionId::EditCapture) act = QStringLiteral("image_edit");
    else if (event.action == contracts::GlobalActionId::SaveCapture) act = QStringLiteral("save");
    else if (event.action == contracts::GlobalActionId::TranslateCapture) {
        if (auto* cap = startCaptureSession(QString{}, interactiveUi_)) {
            cap->setSelection(region);
            cap->startInPlaceTranslation();
        }
        return;
    }
    dispatchSelectionAction(region, buf, act);
}

std::size_t AppController::openPinCount() const noexcept {
    std::size_t count = 0;
    for (const auto& p : openPins_) {
        if (p && !p->isClosed()) ++count;
    }
    return count;
}

}  // namespace pixelpin::app
