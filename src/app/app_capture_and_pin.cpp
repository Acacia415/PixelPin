#include "app_controller.hpp"
#include "autocad_capture_focus.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/screenshot_sound.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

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
#include <QUuid>
#include <QUrl>

#include "ui/desktop/fixed_toolbar_widget.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/pin/pin_image_identity.hpp"
#include "ui/pin/pin_live_window_mirror.hpp"
#include "ui/pin/pin_mime_data.hpp"
#include "ui/pin/pin_window.hpp"

namespace swooframe::app {

namespace {

QImage toQImageCopy(const contracts::ImageBuffer& buffer) {
    if (buffer.empty()) return {};
    const QImage view(buffer.data(), buffer.width(), buffer.height(), buffer.stride(), QImage::Format_RGBA8888);
    return view.copy();
}

}  // namespace

bool AppController::canStartCapture() const {
    return !exitPending_ && activeLongShot_.isNull() && activeRecorder_.isNull() &&
           (!activeCapture_ || !activeCapture_->isActive());
}

ui::CaptureSession* AppController::triggerCapture(const QString& presetAction, bool polygon) {
    if (!canStartCapture()) return nullptr;
    ++captureTriggerCount_;
    emit captureRequested();
    if (!interactiveUi_) return nullptr;
    return startCaptureSession(presetAction, true, polygon);
}

ui::CaptureSession* AppController::startCaptureSession(const QString& presetAction, bool showOverlays, bool polygon) {
    return createCaptureSession(presetAction, showOverlays, polygon, nullptr);
}

ui::CaptureSession* AppController::createCaptureSession(const QString& presetAction, bool showOverlays, bool polygon,
                                                       const contracts::MouseGestureEvent* gesture) {
    if (!canStartCapture() || !services_.capture) return nullptr;
    delayedCaptureTimer_.stop();
    pasteAfterCopyTimer_.stop();
    activeCapture_.reset();
    updateCaptureSaveContext();
    auto cfg = currentSettings();
    const bool requireDxgi = cfg.capture_screenshot_mode == 2 && cfg.capture_backend == "dxcam";
    // Only the session copy is downgraded. An explicit legacy dxcam preference takes precedence.
    if (cfg.capture_screenshot_mode == 1 && ui::queryWindowsBuildNumber() < 19041)
        cfg.capture_screenshot_mode = 0;
    activeCapture_ = std::make_unique<ui::CaptureSession>(
        *services_.capture, cfg, services_.elementDetector.get(), lastSelection_, this);
    const bool globalMouse = gesture != nullptr;
    if (gesture) {
        const bool edit = gesture->action == contracts::GlobalActionId::EditCapture;
        activeCapture_->setInitialCaptureMask(edit || cfg.global_mouse_display_mask);
    }
    activeCapture_->bindServices(services_.annotations.get(), services_.settings.get(),
                                 services_.imageCodec, services_.translator.get(), services_.ocr.get());
    activeCapture_->bindArchiveStore(services_.pinArchive.get());
    activeCapture_->setSaveFilenameContext(captureSaveContext_);
    connect(activeCapture_.get(), &ui::CaptureSession::saveDialogOpened, this, &AppController::trackManagedWindow);
    connect(activeCapture_.get(), &ui::CaptureSession::automaticSaveRequested, this, &AppController::queueAutomaticSave);

    if (desktopEntry_ && cfg.desktop_hide_screenshot) {
        desktopEntry_->setCaptureActive(true);
    }

    connect(activeCapture_.get(), &ui::CaptureSession::completed, this,
            [this, externalSave = globalMouse && presetAction == QStringLiteral("save")](
                const contracts::PixelRect& sel, const contracts::ImageBuffer& img, const QString& act) {
                lastSelection_ = sel;
                lastCaptureImage_ = toQImageCopy(img);
                activeCapture_->recordCaptureHistory(sel);
                if (desktopEntry_) {
                    desktopEntry_->setCaptureActive(false);
                    refreshHistoryEntry();
                }
                if (externalSave || act != QStringLiteral("save")) dispatchSelectionAction(sel, img, act);
            });
    connect(activeCapture_.get(), &ui::CaptureSession::confirmCloseChanged, this, [this](bool saved) {
        if (!saved) showTrayMessage(QStringLiteral("关闭确认选项本次已应用，但未能保存"), QSystemTrayIcon::Warning);
        else if (settingsDialog_) settingsDialog_->applyExternalSettings(currentSettings());
    });
    connect(activeCapture_.get(), &ui::CaptureSession::cancelled, this, [this]() {
        if (desktopEntry_) desktopEntry_->setCaptureActive(false);
    });
    connect(activeCapture_.get(), &ui::CaptureSession::qrCodeCopied, this, [this](const QString&) {
        showTrayMessage(QStringLiteral("已复制二维码内容"));
    });
    connect(activeCapture_.get(), &ui::CaptureSession::failed, this, [this](const QString&) {
        if (desktopEntry_) desktopEntry_->setCaptureActive(false);
    });
    connect(activeCapture_.get(), &ui::CaptureSession::functionButtonsChanged, this, [this](const QString& serialized) {
        const auto persisted = currentSettings();
        if (persisted.capture_function_buttons != serialized.toStdString()) {
            showTrayMessage(QStringLiteral("截图工具栏本次已调整，但未能保存"), QSystemTrayIcon::Warning);
        } else if (settingsDialog_) {
            settingsDialog_->applyExternalSettings(persisted);
        }
    });
    connect(activeCapture_.get(), &ui::CaptureSession::selectionChanged, this,
            [this, globalMouse, action = presetAction](const std::optional<contracts::PixelRect>& sel) mutable {
                if (action.isEmpty() || !activeCapture_ || activeCapture_->isDragging()) return;
                const int minimumSize = globalMouse ? 2 : 4;
                if (!sel || sel->width < minimumSize || sel->height < minimumSize) return;
                const QString preset = std::exchange(action, QString{});
                if (!globalMouse && preset == QStringLiteral("save")) {
                    activeCapture_->openSaveDialog();
                } else {
                    const QPointer<ui::CaptureSession> cap(activeCapture_.get());
                    QTimer::singleShot(0, this, [cap, preset, globalMouse]() {
                        if (!cap || !cap->isActive()) return;
                        if (globalMouse) cap->completeSelection(preset);
                        else cap->commit(preset);
                    });
                }
            });

    const AutoCadCaptureFocus cadFocus(showOverlays && interactiveUi_ ? gesture : nullptr);
    const bool started = activeCapture_->start();
    const auto& frames = activeCapture_->snapshot().frames;
    if (!started || (requireDxgi && std::any_of(frames.begin(), frames.end(), [](const auto& frame) {
            return frame.usedBackend != contracts::CaptureBackendKind::DxgiDuplication;
        }))) {
        if (desktopEntry_) desktopEntry_->setCaptureActive(false);
        activeCapture_.reset();
        if (interactiveUi_ && !exitPending_) {
            openSettingsCenter();
            showTrayMessage(requireDxgi ? QStringLiteral("截图未完成：DXGI 未能捕获所有显示器")
                                        : QStringLiteral("截图未完成：无法捕获显示器画面"),
                            QSystemTrayIcon::Warning);
        }
        return nullptr;
    }
    if (polygon) activeCapture_->setPolygonMode(true);
    if (gesture) {
        activeCapture_->beginDrag(gesture->startPoint, true, true);
        activeCapture_->moveCursor(gesture->currentPoint);
    }
    if (showOverlays && interactiveUi_) {
        activeCapture_->showOverlays();
        ui::playScreenshotSound(cfg.capture_sound_timing, ui::ScreenshotSoundTiming::Started);
    }
    return activeCapture_.get();
}

ui::PinWindow* AppController::triggerPinAction() {
    if (exitPending_) return nullptr;
    ++pinTriggerCount_;
    emit pinRequested();
    if (!interactiveUi_) return nullptr;
    if (activeCapture_ && activeCapture_->isActive()) {
        activeCapture_->commit(QStringLiteral("pin"));
        return nullptr;
    }

    const auto cfg = currentSettings();
    const QMimeData* mime = QApplication::clipboard()->mimeData();
    ui::PinShortcutSource source;
    const QImage image = ui::resolvePinMime(mime, cfg.pin_supported_types, lastCaptureImage_, &source);
    if (image.isNull()) showTrayMessage(QStringLiteral("剪贴板没有可贴图的内容。"));
    auto* pin = pinResolvedPayload(image);
    if (pin) pin->setShortcutSource(std::move(source));
    return pin;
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
    const QImage& image, std::optional<contracts::PixelRect> originRect, bool liveWindowMirror, bool runInitialOcr) {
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
        if (!provisional) showTrayMessage(QStringLiteral("未能映射源窗口，已创建静态图片贴图。"));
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
    registerPin(pin, runInitialOcr);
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
    QImage image;
    if (QFile file(filePath); services_.imageCodec && info.isFile() && file.open(QIODevice::ReadOnly)) {
        const QByteArray raw = file.readAll();
        const auto decoded = services_.imageCodec->decode(
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(raw.constData()),
                                     static_cast<std::size_t>(raw.size())));
        if (decoded && !decoded->empty()) image = toQImageCopy(*decoded);
    }
    auto* pin = pinResolvedPayload(image.isNull() ? ui::resolvePinMime(&mime, mask) : image);
    if (pin && info.isFile()) {
        ui::PinShortcutSource source;
        source.animationPath = info.absoluteFilePath();
        pin->setShortcutSource(std::move(source));
    }
    return pin;
}

void AppController::registerPin(ui::PinWindow* pin, bool runInitialOcr) {
    pin->setAttribute(Qt::WA_DeleteOnClose, true);
    pin->setSaveFilenameContext(captureSaveContext_);
    auto document = services_.annotations ? services_.annotations->createEmptyDocument() : nullptr;
    pin->bindServices(services_.ocr.get(), nullptr, services_.pinArchive.get(), services_.settings.get(), runInitialOcr,
                      std::move(document), ocrWorker_.get(), services_.imageCodec);
    connect(pin, &ui::PinWindow::ocrSplitWindowRequested, this,
            [this](const contracts::ImageBuffer& buf, const contracts::OcrResult& cached) {
                openOcrWindow(buf, cached.ok ? std::optional(cached) : std::nullopt);
            });
    connect(pin, &ui::PinWindow::closedToArchive, this, &AppController::refreshHistoryEntry);
    connect(pin, &ui::PinWindow::saveDialogOpened, this, &AppController::trackManagedWindow);
    connect(pin, &ui::PinWindow::copyImageRequested, this,
            [this](const contracts::ImageBuffer& image) { (void)copyClipboardImage(image, false); });
    connect(pin, &ui::PinWindow::dragShakeRequested, this, [this, pin]() { onPinDragShake(pin); });
    connect(pin, &ui::PinWindow::taskbarPreferenceChanged, this,
            [this]() { applyUpdatedSettings(currentSettings(), false); });
    connect(pin, &ui::PinWindow::ocrConfirmationRequested, this,
            [this, pin](int flag, const QString& text) { openPinOcrConfirmation(pin, flag, text); });
    connect(pin, &ui::PinWindow::shortcutRequested, this, [this, pin](const QString& action) {
        if (action == QStringLiteral("pin.settings")) {
            openSettingsCenter(4);
        } else if (action == QStringLiteral("pin.hide_others")) {
            const bool hidden = std::ranges::any_of(openPins_, [pin](const auto& other) {
                return other && other != pin && !other->isClosed() && other->isUserHidden();
            });
            setPinsUserHidden(!hidden, pin);
        } else if (action == QStringLiteral("pin.switch_pin")) {
            const auto start = std::ranges::find_if(openPins_, [pin](const auto& p) { return p == pin; }) - openPins_.begin();
            for (size_t i = 1; i < openPins_.size(); ++i) {
                const auto& next = openPins_[(start + i) % openPins_.size()];
                if (!next || !next->isVisible() || next->isClosed()) continue;
                next->raise();
                next->activateWindow();
                break;
            }
        } else if (action == QStringLiteral("pin.new_group") && services_.pinArchive && !pin->isLiveWindowPin()) {
            const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            const auto label = QStringLiteral("分组 %1").arg(services_.pinArchive->listGroups().size() + 1);
            if (!services_.pinArchive->upsertGroup({id.toStdString(), label.toStdString(), true})) return;
            pin->setGroupId(id);
            pin->saveOpenArchive();
            updatePinGroupVisibility(id);
        }
    });
    connect(pin, &ui::PinWindow::imageWorkflowRequested, this,
            [this](const QString& action, const contracts::ImageBuffer& image) { dispatchSelectionAction({}, image, action); });
    connect(pin, &ui::PinWindow::replacementRequested, this, [this, pin](const QImage& image, const ui::PinShortcutSource& source) {
        const auto cfg = currentSettings();
        const QPoint center = pin->globalContentRect().center();
        auto* replacement = spawnPinFromImage(image);
        if (replacement) replacement->setShortcutSource(source);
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

std::size_t AppController::openPinCount() const noexcept {
    std::size_t count = 0;
    for (const auto& p : openPins_) {
        if (p && !p->isClosed()) ++count;
    }
    return count;
}

}  // namespace swooframe::app
