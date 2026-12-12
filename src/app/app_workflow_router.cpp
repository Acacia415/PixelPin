#include "app_controller.hpp"
#include "release_updates.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QPlainTextEdit>
#include <QTimer>

#include "ui/desktop/fixed_toolbar_widget.hpp"
#include "ui/foundation/capture_window_geometry.hpp"
#include "ui/foundation/ocr_application_language.hpp"
#include "common/ocr_text_format.hpp"
#include "ui/foundation/ocr_window_preferences.hpp"
#include "ui/foundation/ocr_worker.hpp"
#include "ui/foundation/screenshot_sound.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/overlay/save_export_job.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/workflows/history_center_dialog.hpp"
#include "ui/workflows/image_edit_window.hpp"
#include "ui/workflows/image_print.hpp"
#include "ui/workflows/longshot_preview_hud.hpp"
#include "ui/workflows/ocr_split_window.hpp"
#include "ui/workflows/recorder_hud_window.hpp"
#include "ui/workflows/table_markdown_dialog.hpp"

namespace pixelpin::app {

namespace {

int automaticSaveFlags(const QString& action) {
    if (action == QStringLiteral("copy")) return 1;
    if (action == QStringLiteral("pin") || action == QStringLiteral("longshot_edit")) return 2;
    if (action == QStringLiteral("translate")) return 8 | 2;
    if (action == QStringLiteral("ocr") || action == QStringLiteral("ocr_copy") || action == QStringLiteral("ocr_doc") ||
        action == QStringLiteral("ocr_table") || action == QStringLiteral("latex_ocr")) return 4;
    if (action == QStringLiteral("save") || action == QStringLiteral("quick_save")) return 16;
    if (action == QStringLiteral("image_edit")) return 64;
    return 0;
}

}  // namespace

bool AppController::dispatchSelectionAction(
    const contracts::PixelRect& selection, const contracts::ImageBuffer& image, const QString& action,
    int additionalAutoSaveFlags) {
    if (exitPending_) return false;
    const auto cfg = currentSettings();
    const auto reduced = action == QStringLiteral("copy")
        ? scaleCopyForDisplay(image, selection, cfg.capture_zoom_out_on_copy) : contracts::ImageBuffer{};
    const auto& workingImage = reduced.empty() ? image : reduced;
    queueAutomaticSave(workingImage, automaticSaveFlags(action) | additionalAutoSaveFlags);
    if (action == QStringLiteral("copy")) {
        if (!copyClipboardImage(workingImage, true, cfg.capture_paste_after_copy && selection.isValid())) return false;
        if (interactiveUi_) ui::playScreenshotSound(cfg.capture_sound_timing, ui::ScreenshotSoundTiming::Copied);
    } else if (action == QStringLiteral("pin") || action == QStringLiteral("longshot_edit")) {
        if (cfg.capture_pin_copy) (void)copyClipboardImage(image, false);
        auto* pin = spawnPinFromBuffer(image, selection, false);
        if (!pin) return false;
        if (action == QStringLiteral("longshot_edit")) pin->setMarkupToolbarVisible(true);
        else if (interactiveUi_) ui::playScreenshotSound(cfg.capture_sound_timing, ui::ScreenshotSoundTiming::Pinned);
    } else if (action == QStringLiteral("win_pin")) {
        if (spawnPinFromBuffer(image, selection, true) == nullptr) return false;
    } else if (action == QStringLiteral("ocr_copy") ||
               (action == QStringLiteral("ocr") && !(cfg.ocr_confirmation & 1))) {
        if (!ocrWorker_ || image.empty()) return false;
        invalidateClipboardIntent();
        contracts::OcrOptions options;
        options.language = cfg.ocr_language;
        options.applicationLanguage = ui::ocrApplicationLanguage(cfg.app_language);
        options.mergeParagraphs = cfg.ocr_layout == 0;
        options.punctuationMode = -1;
        const auto verticalOrder = ui::loadOcrWindowPreferences(services_.settings.get()).value("vertical_order").toInt();
        clipboardOcr_ = ocrWorker_->submit(*this, image, std::move(options),
            [this, layout = cfg.ocr_layout, punctuation = cfg.ocr_punctuation, removeSpaces = cfg.ocr_remove_spaces,
             verticalOrder](contracts::OcrResult result) {
            clipboardOcr_.reset();
            auto raw = QString::fromStdString(result.fullText);
            if (std::ranges::any_of(result.lines, [](const auto& line) { return line.bounds.height > line.bounds.width * 1.6; })) {
                ui::PinOcrTextLayer layer;
                layer.setVerticalOrder(verticalOrder);
                layer.setOcrResult(result);
                raw = layer.fullText(layout == 1);
            }
            const auto text = ocr_text::formatOcrClipboardText(std::move(raw), layout, punctuation, removeSpaces);
            if (result.ok && !text.trimmed().isEmpty()) {
                QApplication::clipboard()->setText(text);
            } else {
                showTrayMessage(QStringLiteral("未能识别到可复制文字"));
            }
        });
        if (!clipboardOcr_) return false;
    } else if (action == QStringLiteral("ocr")) {
        invalidateClipboardIntent();
        auto* window = openOcrWindow(image);
        if (!window) return false;
        window->configureCopyConfirmation(1, {}, services_.settings.get());
    } else if (action == QStringLiteral("translate")) {
        if (!openTranslation(image, selection)) return false;
    } else if (action == QStringLiteral("ocr_table")) {
        if (openAiRecognitionDialog(image, ui::AiRecognitionMode::Table) == nullptr) return false;
    } else if (action == QStringLiteral("ocr_doc")) {
        if (openAiRecognitionDialog(image, ui::AiRecognitionMode::Document) == nullptr) return false;
    } else if (action == QStringLiteral("latex_ocr")) {
        if (openAiRecognitionDialog(image, ui::AiRecognitionMode::Formula) == nullptr) return false;
    } else if (action == QStringLiteral("long_shot")) {
        if (openLongShotHud(selection, image) == nullptr) return false;
    } else if (action == QStringLiteral("record")) {
        if (openRecorderHud(selection) == nullptr) return false;
    } else if (action == QStringLiteral("image_edit")) {
        if (openImageEditWindow(image) == nullptr) return false;
    } else if (action == QStringLiteral("print")) {
        if (image.empty()) return false;
        const QImage view(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
        if (!ui::openImagePrintDialog(view, nullptr, services_.settings.get())) return false;
    } else if (action == QStringLiteral("save")) {
        if (image.empty()) return false;
        auto* dialog = new ui::OverlaySaveDialog(image, cfg, QString::fromStdString(cfg.capture_directory),
                                                  services_.settings.get(), services_.imageCodec, nullptr, captureSaveContext_);
        connect(dialog, &QDialog::finished, dialog, &QObject::deleteLater);
        trackManagedWindow(dialog);
        dialog->openForSettings();
    } else if (action == QStringLiteral("quick_save")) {
        if (!queueQuickSave(image)) return false;
    } else {
        return false;
    }
    emit workflowDispatched(action);
    return true;
}

ui::OcrSplitWindow* AppController::openOcrWindow(
    const contracts::ImageBuffer& image, std::optional<contracts::OcrResult> cachedResult) {
    if (image.empty()) return nullptr;
    auto* win = new ui::OcrSplitWindow(image, currentSettings(), services_.ocr.get(),
                                       std::move(cachedResult), nullptr, ocrWorker_.get());
    win->setAttribute(Qt::WA_DeleteOnClose, true);
    win->loadWindowPreferences(services_.settings.get());
    lastOcrWindow_ = win;
    trackManagedWindow(win);
    if (interactiveUi_) {
        win->show();
        win->raise();
    }
    return win;
}

void AppController::openPinOcrConfirmation(ui::PinWindow* pin, int flag, const QString& text) {
    if (!pin || !interactiveUi_ || pin->isClosed()) return;
    const auto children = pin->findChildren<ui::OcrSplitWindow*>(QStringLiteral("pinOcrConfirmation"), Qt::FindDirectChildrenOnly);
    for (auto* previous : children) previous->close();
    const bool selectedOnly = flag == 2;
    const auto buffer = selectedOnly ? contracts::ImageBuffer{} : pin->exportImageBuffer();
    const auto cached = selectedOnly ? std::nullopt : std::optional(pin->ocrLayer().rawResult());
    auto* window = new ui::OcrSplitWindow(buffer, currentSettings(), services_.ocr.get(), cached, pin, ocrWorker_.get());
    window->setAttribute(Qt::WA_DeleteOnClose, true);
    window->setObjectName(QStringLiteral("pinOcrConfirmation"));
    window->configureCopyConfirmation(flag, text, services_.settings.get());
    if (!selectedOnly) {
        connect(window, &ui::OcrSplitWindow::recognitionUpdated, pin, &ui::PinWindow::setOcrResult);
        connect(window, &ui::OcrSplitWindow::closeSourcePinRequested, pin,
                [pin]() { QTimer::singleShot(0, pin, [pin]() { pin->requestClose(); }); });
    }
    connect(window, &QDialog::finished, this, [this]() {
        const auto cfg = currentSettings();
        for (const auto& open : openPins_) if (open) open->applySettings(cfg);
    });
    trackManagedWindow(window);
    lastOcrWindow_ = window;
    window->show();
    window->raise();
    window->activateWindow();
}

ui::TableMarkdownDialog* AppController::openAiRecognitionDialog(
    const contracts::ImageBuffer& image, ui::AiRecognitionMode mode) {
    if (image.empty()) return nullptr;
    auto* dlg = new ui::TableMarkdownDialog(
        image, mode, currentSettings(), services_.aiToolbox.get(), services_.settings.get());
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    dlg->runRecognition();
    lastAiDialog_ = dlg;
    trackManagedWindow(dlg);
    if (interactiveUi_) {
        dlg->show();
        dlg->raise();
    }
    return dlg;
}

ui::LongShotPreviewHud* AppController::openLongShotHud(const contracts::PixelRect& region,
                                                         const contracts::ImageBuffer& initialFrame) {
    if (!region.isValid()) return nullptr;
    if (activeLongShot_) activeLongShot_->cancelSession();
    auto* hud = new ui::LongShotPreviewHud(
        region, currentSettings(), services_.longShot.get(), services_.capture.get());
    hud->setAttribute(Qt::WA_DeleteOnClose);
    hud->setSettingsStore(services_.settings.get());
    if (!hud->startSession(initialFrame, interactiveUi_)) {
        delete hud;
        return nullptr;
    }
    activeLongShot_ = hud;
    trackManagedWindow(hud);
    const auto release = [this, hud] {
        if (activeLongShot_ == hud) activeLongShot_.clear();
        if (desktopEntry_) desktopEntry_->setCaptureActive(false);
    };
    if (desktopEntry_ && currentSettings().desktop_hide_screenshot) desktopEntry_->setCaptureActive(true);
    connect(hud, &ui::LongShotPreviewHud::cancelled, this, release);
    connect(hud, &ui::LongShotPreviewHud::autoCropSaved, this, [this](bool saved) {
        if (saved && settingsDialog_) settingsDialog_->applyExternalSettings(currentSettings());
        else if (!saved) showTrayMessage(QStringLiteral("长截图自动裁剪选项本次已应用，但未能保存"));
    });
    connect(hud, &ui::LongShotPreviewHud::finishedWithImage, this,
            [this, region, release](const contracts::ImageBuffer& stitched, const QString& act) {
                release();
                dispatchSelectionAction(region, stitched, act, 32);
            });
    return hud;
}

ui::RecorderHudWindow* AppController::openRecorderHud(const contracts::PixelRect& region) {
    if (!region.isValid()) return nullptr;
    if (activeRecorder_) activeRecorder_->cancelRecording();
    const auto settings = currentSettings();
    auto* hud = new ui::RecorderHudWindow(
        region, settings, services_.recorder.get(), services_.settings.get());
    hud->setAttribute(Qt::WA_DeleteOnClose);
    hud->setSaveFilenameContext(captureSaveContext_);
    activeRecorder_ = hud;
    trackManagedWindow(hud);
    if (desktopEntry_ && settings.desktop_hide_screenshot) desktopEntry_->setCaptureActive(true);
    const auto release = [this, hud] {
        if (activeRecorder_ == hud) activeRecorder_.clear();
        if (desktopEntry_) desktopEntry_->setCaptureActive(false);
    };
    connect(hud, &ui::RecorderHudWindow::cancelled, this, release);
    connect(hud, &ui::RecorderHudWindow::recordingFailed, this,
            [this](const QString& reason) { showTrayMessage(reason, QSystemTrayIcon::Warning); });
    connect(hud, &ui::RecorderHudWindow::recordingWarning, this,
            [this](const QString& message) { showTrayMessage(message, QSystemTrayIcon::Warning); });
    connect(hud, &ui::RecorderHudWindow::recordingSaved, this,
            [this, hud, release](const QString& path, const contracts::RecordStats&, bool quick) {
                if (hud->isSessionClosed()) release();
                const auto settings = currentSettings();
                ui::copySavedExportToClipboard(path, settings.save_after_actions);
                if (!quick || settings.save_quick_notification) {
                    showTrayMessage(QStringLiteral("录屏已保存：%1").arg(QDir::toNativeSeparators(path)));
                    quickSaveNotice_ = QuickSaveNotice{path, settings.save_quick_notification_action, {}};
                    quickSaveNotice_->shown.start();
                }
            });
    if (interactiveUi_) hud->showSession(ui::captureLogicalRect(region, services_.capture.get()));
    return hud;
}

ui::ImageEditWindow* AppController::openImageEditWindow(const contracts::ImageBuffer& image) {
    if (image.empty()) return nullptr;
    auto* editor = new ui::ImageEditWindow(image, currentSettings(), services_.settings.get(), nullptr, services_.imageCodec);
    editor->setSaveFilenameContext(captureSaveContext_);
    editor->setClipboardManagedByController();
    editor->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(editor, &ui::ImageEditWindow::actionCommitted, this,
            [this](const contracts::ImageBuffer& edited, const QString& act) {
                const contracts::PixelRect rect = lastSelection_.value_or(
                    contracts::PixelRect{0, 0, edited.width(), edited.height()});
                if (act == QStringLiteral("copy")) (void)copyClipboardImage(edited, true);
                else dispatchSelectionAction(rect, edited, act);
            });
    lastImageEditor_ = editor;
    trackManagedWindow(editor);
    if (interactiveUi_) {
        editor->show();
        editor->raise();
    }
    return editor;
}

ui::HistoryCenterDialog* AppController::openHistoryCenter() {
    for (const auto& pin : openPins_) if (pin && !pin->isClosed()) pin->saveOpenArchive();
    if (!historyDialog_) {
        historyDialog_ = std::make_unique<ui::HistoryCenterDialog>(
            services_.pinArchive.get(), QString::fromStdString(currentSettings().glass_effect));
        connect(historyDialog_.get(), &ui::HistoryCenterDialog::pinRestoreRequested,
                this, &AppController::restorePinFromHistory);
        connect(historyDialog_.get(), &ui::HistoryCenterDialog::activeGroupChanged,
                this, &AppController::updatePinGroupVisibility);
        connect(historyDialog_.get(), &ui::HistoryCenterDialog::archiveChanged,
                this, &AppController::refreshHistoryEntry);
        connect(historyDialog_.get(), &ui::HistoryCenterDialog::groupMembersChanged,
                this, &AppController::onPinGroupMembersChanged);
        connect(historyDialog_.get(), &ui::HistoryCenterDialog::screenshotPinRequested, this,
                [this](const contracts::ImageBuffer& image) { (void)spawnPinFromBuffer(image); });
    }
    historyDialog_->refresh();
    if (interactiveUi_) {
        historyDialog_->show();
        historyDialog_->raise();
        historyDialog_->activateWindow();
    }
    return historyDialog_.get();
}

void AppController::restorePinFromHistory(const contracts::PinArchiveItem& item) {
    const auto id = QString::fromStdString(item.id);
    const QString groupId = QString::fromStdString(item.groupId.empty() ? "default" : item.groupId);
    auto existing = std::find_if(openPins_.begin(), openPins_.end(), [&](const auto& pin) {
        return pin && !pin->isClosed() && pin->archiveId() == id;
    });
    ui::PinWindow* pin = existing == openPins_.end() ? nullptr : existing->data();
    if (!pin) {
        auto restored = ui::PinWindow::fromArchiveItem(item, currentSettings());
        if (!restored) return;
        pin = restored.release();
        registerPin(pin, false);
    }
    if (!interactiveUi_) return;
    if (historyDialog_) {
        if (historyDialog_->activeGroupId() != groupId) historyDialog_->activatePinGroup(groupId);
    } else if (services_.pinArchive) {
        for (auto group : services_.pinArchive->listGroups()) {
            if (QString::fromStdString(group.id) != groupId || group.active) continue;
            group.active = true;
            if (services_.pinArchive->upsertGroup(group)) updatePinGroupVisibility(groupId);
            break;
        }
    }
    pin->setUserHidden(false);
    pin->saveOpenArchive();
    if (historyDialog_) historyDialog_->refresh();
    refreshHistoryEntry();
    pin->show();
    pin->raise();
    pin->activateWindow();
}

ui::SettingsDialogShell* AppController::openSettingsCenter(int initialPage, bool show) {
    if (!settingsDialog_) {
        settingsDialog_ = std::make_unique<ui::SettingsDialogShell>(
            currentSettings(),
            services_.settings.get(),
            services_.translator.get(),
            services_.systemIntegration.get(),
            services_.updater.get(), nullptr, services_.ocr.get(), translationWorker_.get());
        settingsDialog_->setSystemPreferencesManagedExternally(syncSystemPreferencesEnabled_);
        if (releaseUpdates_) {
            connect(settingsDialog_.get(), &ui::SettingsDialogShell::releaseCheckRequested,
                    releaseUpdates_.get(), &ReleaseUpdates::checkManually);
        }
        connect(settingsDialog_.get(), &ui::SettingsDialogShell::settingsChanged, this,
                [this](const contracts::SettingsData& updated) {
                    applyUpdatedSettings(updated, false);
                });
        connect(settingsDialog_.get(), &ui::SettingsDialogShell::restartAsAdminRequested, this,
                [this]() {
                    if (exitPending_ || !services_.systemIntegration) return;
                    const std::array<std::string, 3> arguments{"--tray", "--wait-for-primary-release", "--settings"};
                    if (services_.systemIntegration->requestRestartAsAdmin(arguments)) requestQuit();
                    else showTrayMessage(QStringLiteral("已取消或未能以管理员身份启动。"), QSystemTrayIcon::Warning);
                });
    } else {
        settingsDialog_->applyExternalSettings(currentSettings());
    }
    if (show || !settingsDialog_->isVisible()) settingsDialog_->setCurrentPageIndex(initialPage);
    if (interactiveUi_ && show) {
        settingsDialog_->show();
        settingsDialog_->raise();
        settingsDialog_->activateWindow();
    }
    return settingsDialog_.get();
}

void AppController::trackManagedWindow(QWidget* window) {
    if (!window) return;
    managedWindows_.erase(
        std::remove_if(managedWindows_.begin(), managedWindows_.end(),
                       [](const QPointer<QWidget>& w) { return w.isNull(); }),
        managedWindows_.end());
    managedWindows_.emplace_back(window);
}

void AppController::requestQuit() {
    if (exitPending_) return;
    exitPending_ = true;
    delayedCaptureTimer_.stop();
    trayClickTimer_.stop();
    if (trayIcon_) trayIcon_->hide();
    invalidateClipboardIntent();
    if (services_.globalInput) {
        services_.globalInput->setGlobalShortcutsEnabled(false);
        services_.globalInput->unregisterAllHotkeys();
    }
    QTimer::singleShot(0, this, [this] {
        if (releaseUpdates_) releaseUpdates_->shutdown();
        closeAllManagedWindows();
        finishQuit();
    });
}

void AppController::finishQuit() {
    if (captureSavePool_.waitForDone(0)) emit quitRequested();
    else QTimer::singleShot(50, this, &AppController::finishQuit);
}

void AppController::closeAllManagedWindows() {
    if (activeCapture_) {
        activeCapture_->cancel();
        activeCapture_.reset();
    }
    settingsDialog_.reset();
    historyDialog_.reset();
    desktopEntry_.reset();
    if (interactiveUi_) {
        for (const auto& pin : openPins_) {
            if (pin) pin->saveOpenArchive();
        }
    }
    for (auto& w : managedWindows_) {
        if (!w.isNull()) {
            w->hide();
            delete w.data();
        }
    }
    managedWindows_.clear();
    openPins_.clear();
}

ui::OcrSplitWindow* AppController::lastOcrWindow() const noexcept { return lastOcrWindow_.data(); }
ui::TableMarkdownDialog* AppController::lastAiDialog() const noexcept { return lastAiDialog_.data(); }
ui::LongShotPreviewHud* AppController::activeLongShotHud() const noexcept { return activeLongShot_.data(); }
ui::RecorderHudWindow* AppController::activeRecorderHud() const noexcept { return activeRecorder_.data(); }
ui::ImageEditWindow* AppController::lastImageEditor() const noexcept { return lastImageEditor_.data(); }

}  // namespace pixelpin::app
