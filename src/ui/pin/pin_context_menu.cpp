#include "ui/pin/pin_window.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QMenu>
#include <QMetaMethod>
#include <QPropertyAnimation>

#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/foundation/builtin_key_router.hpp"
#include "common/ocr_text_format.hpp"
#include "ui/foundation/ocr_window_preferences.hpp"
#include "ui/pin/pin_live_window_mirror.hpp"
#include "ui/pin/pin_multi_selection.hpp"

namespace swooframe::ui {

QString PinWindow::selectedOcrText() const {
    if (!isOcrLayerActive() || !ocrLayer_.hasSelection()) return {};
    return ocr_text::formatOcrClipboardText(ocrLayer_.selectedText(), settings_.ocr_layout,
                                           settings_.ocr_punctuation, settings_.ocr_remove_spaces);
}

bool PinWindow::copySelectedTextToClipboard() {
    const auto txt = selectedOcrText();
    if (txt.isEmpty()) return false;
    if ((settings_.ocr_confirmation & 2) && isSignalConnected(QMetaMethod::fromSignal(&PinWindow::ocrConfirmationRequested))) {
        emit ocrConfirmationRequested(2, txt);
        return true;
    }
    if (auto* cb = QApplication::clipboard()) cb->setText(txt);
    toast_->showToast(QStringLiteral("已复制所选文字"));
    emit textCopied(txt);
    return true;
}

bool PinWindow::copyAllTextToClipboard() {
    if (!ocr_.completed && ocr_.engine) {
        if (ocr_.worker) {
            ocr_.copyWhenReady = true;
            if (runSilentOcr()) return true;
            ocr_.copyWhenReady = false;
        } else {
            runSilentOcr();
        }
    }
    ocrLayer_.setVerticalOrder(loadOcrWindowPreferences(settingsStore_).value("vertical_order").toInt());
    const auto txt = ocr_text::formatOcrClipboardText(ocrLayer_.fullText(false), settings_.ocr_layout,
                                            settings_.ocr_punctuation, settings_.ocr_remove_spaces);
    if (txt.isEmpty()) return false;
    if ((settings_.ocr_confirmation & 4) && isSignalConnected(QMetaMethod::fromSignal(&PinWindow::ocrConfirmationRequested))) {
        emit ocrConfirmationRequested(4, {});
        return true;
    }
    if (auto* cb = QApplication::clipboard()) cb->setText(txt);
    toast_->showToast(QStringLiteral("已复制全部文字"));
    emit textCopied(txt);
    return true;
}

bool PinWindow::copyImageToClipboard() {
    const QImage out = exportImage(false);
    if (out.isNull()) return false;
    if (isSignalConnected(QMetaMethod::fromSignal(&PinWindow::copyImageRequested))) {
        const auto rgba = out.convertToFormat(QImage::Format_RGBA8888);
        emit copyImageRequested(contracts::ImageBuffer::fromRaw(rgba.constBits(), rgba.width(), rgba.height(), rgba.bytesPerLine()));
    } else if (auto* cb = QApplication::clipboard()) {
        cb->setImage(out);
    }
    toast_->showToast(QStringLiteral("已复制贴图图像"));
    emit imageCopied();
    return true;
}

bool PinWindow::openExportSaveDialog() {
    if (saveDialog_) {
        if (saveDialog_->isVisible()) {
            saveDialog_->raise();
            saveDialog_->activateWindow();
        }
        return true;
    }
    const contracts::ImageBuffer buf = exportImageBuffer(false);
    if (buf.empty()) return false;
    auto* dlg = new OverlaySaveDialog(
        buf, settings_, QString::fromStdString(settings_.capture_directory),
        settingsStore_, imageCodec_, nullptr, saveFilenameContext_);
    saveDialog_ = dlg;
    const bool restoreVisibility = isVisible();
    if (restoreVisibility) hide();
    connect(dlg, &OverlaySaveDialog::imageSaved, this, &PinWindow::imageSaved);
    connect(dlg, &QDialog::finished, this, [this, restoreVisibility]() {
        saveDialog_.clear();
        if (restoreVisibility && !closed_) show();
    });
    connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
    emit saveDialogOpened(dlg);
    dlg->openForSettings(this);
    return true;
}

bool PinWindow::playAttentionShake() {
    if (findChild<QPropertyAnimation*>(QStringLiteral("pinAttentionShake"), Qt::FindDirectChildrenOnly)) return true;
    auto* anim = new QPropertyAnimation(this, "pos", this);
    anim->setObjectName(QStringLiteral("pinAttentionShake"));
    const QPoint origin = pos();
    anim->setDuration(200);
    anim->setLoopCount(2);
    anim->setKeyValueAt(0.0, origin);
    const std::pair<double, QPoint> keyframes[]{
        {0.09, {2, -2}}, {0.18, {4, -4}}, {0.27, {2, -6}}, {0.36, {0, -8}}, {0.45, {-2, -10}},
        {0.54, {-4, -8}}, {0.63, {-6, -6}}, {0.72, {-8, -4}}, {0.81, {-6, -2}}, {0.90, {-4, 0}}, {0.99, {-2, 2}},
    };
    for (const auto& [time, offset] : keyframes) anim->setKeyValueAt(time, origin + offset);
    anim->setEndValue(origin);
    connect(anim, &QAbstractAnimation::finished, anim, &QObject::deleteLater);
    anim->start();
    return true;
}

void PinWindow::closeDiscardedPin() {
    recordHistoryOnClose_ = false;
    archiveStore_ = nullptr;
    close();
}

void PinWindow::closeAsReplacedSource(bool destroy) {
    recordHistoryOnClose_ = !destroy;
    close();
}

QMenu* PinWindow::buildContextMenu(QWidget* parent, std::optional<QPoint> global) {
    auto* menu = new QMenu(parent ? parent : this);
    menu->setObjectName(QStringLiteral("pinContextMenu"));
    const auto bind = [this](QAction* action, const char* key) {
        action->setShortcut(QKeySequence::fromString(builtinShortcutText(key, settingsStore_), QKeySequence::PortableText));
        action->setShortcutVisibleInContextMenu(settings_.pin_show_menu_shortcut);
        return action;
    };
    const auto toggle = [](QAction* action, bool checked) {
        action->setCheckable(true);
        action->setChecked(checked);
        return action;
    };
    const bool moveLocked = viewport_.locked && (settings_.pin_lock_type & 1);
    const bool closeLocked = viewport_.locked && (settings_.pin_lock_type & 2);

    if (isLiveWindowPin()) {
        menu->addAction(QStringLiteral("转换为图片贴图"), this, [this]() {
            if (liveMirror_) liveMirror_->freezeToStaticImage();
        });
        menu->addSeparator();
    }
    const bool hasSelection = !selectedOcrText().isEmpty();
    if (hasSelection) {
        bind(menu->addAction(QStringLiteral("复制选定文本"), this, &PinWindow::copySelectedTextToClipboard), "pin.copy");
    }
    auto* copyImage = menu->addAction(QStringLiteral("复制图像"), this, &PinWindow::copyImageToClipboard);
    if (!hasSelection) bind(copyImage, "pin.copy");
    if (ocrLayer_.hasText()) menu->addAction(QStringLiteral("复制所有文本"), this, &PinWindow::copyAllTextToClipboard);
    if (isOcrLayerActive()) {
        menu->addAction(QStringLiteral("全选识别文本"), this, [this]() { ocrLayer_.selectAll(); update(); });
    }
    auto* text = toggle(menu->addAction(QStringLiteral("可选择文字")), ocr_.selectable);
    connect(text, &QAction::triggered, this, &PinWindow::setTextSelectable);
    menu->addAction(QStringLiteral("识别文字"), this, [this]() {
        if (isLiveWindowPin()) return;
        const bool changed = !std::exchange(ocr_.selectable, true);
        runSilentOcr(true);
        if (changed) {
            update();
            emit stateChanged();
        }
    });

    const auto workflow = [this](QMenu* target, const QString& label, const QString& action) {
        target->addAction(label, this, [this, action]() { emit imageWorkflowRequested(action, exportImageBuffer()); });
    };
    const bool hasWorkflows = isSignalConnected(QMetaMethod::fromSignal(&PinWindow::imageWorkflowRequested));
    if (hasWorkflows) {
        auto* ai = menu->addMenu(QStringLiteral("高级识别"));
        workflow(ai, QStringLiteral("文档识别"), QStringLiteral("ocr_doc"));
        workflow(ai, QStringLiteral("表格识别"), QStringLiteral("ocr_table"));
        workflow(ai, QStringLiteral("公式识别"), QStringLiteral("latex_ocr"));
    }
    auto* replace = menu->addAction(QStringLiteral("替换内容"), this, [this]() {
        replaceFromMime(QApplication::clipboard()->mimeData());
    });
    bind(replace, "pin.replace")->setEnabled(!viewport_.locked || !(settings_.pin_lock_type & 8));
    bind(menu->addAction(QStringLiteral("保存图像"), this, &PinWindow::openExportSaveDialog), "pin.save");
    if (hasWorkflows) {
        workflow(menu, QStringLiteral("图像编辑"), QStringLiteral("image_edit"));
        workflow(menu, QStringLiteral("打印图像"), QStringLiteral("print"));
    }

    auto* zoom = menu->addMenu(QStringLiteral("缩放  %1%").arg(qRound(viewport_.zoom * 100)));
    zoom->setEnabled(!moveLocked);
    for (const int value : {25, 50, 100, 200, 400}) {
        toggle(zoom->addAction(QStringLiteral("%1%").arg(value), this,
               [this, value]() { setZoom(value / 100.0); }), std::abs(viewport_.zoom * 100 - value) < 0.5);
    }
    zoom->addAction(QStringLiteral("适合当前屏幕"), this, &PinWindow::fitToCurrentScreen);
    auto* opacity = menu->addMenu(QStringLiteral("透明度  %1%").arg(viewport_.opacityPercent));
    opacity->setEnabled(!moveLocked);
    for (const int value : {100, 80, 60, 40, 20}) {
        toggle(opacity->addAction(QStringLiteral("%1%").arg(value), this,
               [this, value]() { setPinOpacityPercent(value, false); }), value == viewport_.opacityPercent);
    }
    menu->addSeparator();

    auto* through = bind(toggle(menu->addAction(QStringLiteral("鼠标穿透")), viewport_.clickThrough), "pin.penetration");
    connect(through, &QAction::triggered, this, &PinWindow::setClickThrough);
    auto* topmost = toggle(menu->addAction(QStringLiteral("置顶显示")), viewport_.topmost);
    connect(topmost, &QAction::triggered, this, [this](bool enabled) { setAlwaysOnTop(enabled, true); });
    auto* lock = bind(toggle(menu->addAction(QStringLiteral("锁定")), viewport_.locked), "pin.lock");
    connect(lock, &QAction::triggered, this, &PinWindow::setLocked);
    auto* thumbnail = toggle(menu->addAction(settings_.pin_show_menu_shortcut
        ? QStringLiteral("缩略图模式\tShift+双击") : QStringLiteral("缩略图模式")), thumbnail_.collapsed);
    thumbnail->setEnabled(!moveLocked);
    connect(thumbnail, &QAction::triggered, this, [this, global](bool collapsed) {
        setThumbnailCollapsed(collapsed, global ? std::optional<QPointF>(*global) : std::nullopt);
    });
    menu->addAction(QStringLiteral("设置标题"), this, &PinWindow::editPinTitle)->setEnabled(!moveLocked);
    auto* toolbar = toggle(menu->addAction(QStringLiteral("标注工具栏")), markup_->isToolbarVisible());
    toolbar->setEnabled(!viewport_.clickThrough);
    connect(toolbar, &QAction::triggered, this, &PinWindow::setMarkupToolbarVisible);
    if (!markup_->canvas().engine().primitives().empty()) {
        auto* hide = toggle(menu->addAction(QStringLiteral("隐藏标注")), markup_->annotationsHidden());
        connect(hide, &QAction::triggered, markup_, &PinMarkupBridge::setAnnotationsHidden);
    }
    menu->addSeparator();

    auto* close = menu->addAction(QStringLiteral("关闭"), this, [this]() { requestClose(false, PinCloseSource::Mouse); });
    bind(close, "pin.close")->setEnabled(!closeLocked);
    auto* destroy = menu->addAction(QStringLiteral("销毁"), this, [this]() { requestClose(true, PinCloseSource::Mouse); });
    bind(destroy, "pin.destroy")->setEnabled(!closeLocked);
    return menu;
}

void PinWindow::keyPressEvent(QKeyEvent* event) {
    auto& canvas = markup_->canvas();
    if (canvas.hasInlineTextEditor() && markup_->handleKeyPress(event, transformedImage_.size())) {
        update();
        event->accept();
        return;
    }
    const auto window = isLiveWindowPin() ? contracts::ShortcutLive : movie_ ? contracts::ShortcutAnimation :
        !shortcutSource_.text.isEmpty() ? contracts::ShortcutText : contracts::ShortcutImage;
    auto id = matchBuiltinKey(*event, window, settingsStore_, settings_.shortcuts_mix_keypad);
    if (id.empty()) id = matchBuiltinKey(*event, contracts::ShortcutPin, settingsStore_, settings_.shortcuts_mix_keypad);
    const bool moveLocked = viewport_.locked && (settings_.pin_lock_type & 1);
    if (handleSourceShortcut(id)) { event->accept(); return; }
    if (id == "pin.close" || id == "pin.close_alt") {
        if (canvas.editingMosaic() && canvas.cancelPointerInteraction()) {
            update();
        } else if (markup_->isToolbarVisible()) {
            if (markup_->hasActiveTool()) canvas.setActiveToolSlot({});
            else setMarkupToolbarVisible(false);
        } else if (ocrLayer_.hasSelection()) {
            ocrLayer_.clearSelection();
            update();
        } else if (property("translationPreview").toBool() && !isLocked() && !canvas.canUndo() &&
                   event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
            // Dismiss only this preview. A selected group must not be closed along with it.
            closeAsReplacedSource(false);
        } else requestClose(false, PinCloseSource::Key);
    } else if (id == "pin.copy") {
        if (!copySelectedTextToClipboard()) copyImageToClipboard();
    } else if (id == "pin.save") openExportSaveDialog();
    else if (id == "pin.replace") replaceFromMime(QApplication::clipboard()->mimeData());
    else if (id == "pin.penetration") setClickThrough(!viewport_.clickThrough);
    else if (id == "pin.lock") setLocked(!viewport_.locked);
    else if (id == "pin.destroy" || id == "pin.destroy_alt") requestClose(true, PinCloseSource::Key);
    else if (id == "pin.topmost") setAlwaysOnTop(!viewport_.topmost);
    else if (id == "pin.mark_bar") setMarkupToolbarVisible(!markup_->isToolbarVisible());
    else if (id == "image.qr") {
        if (ocr_.engine) {
            QStringList texts;
            for (const auto& hit : ocr_.engine->scanQrCodes(exportImageBuffer()))
                texts.push_back(QString::fromStdString(hit.payload));
            if (!texts.isEmpty()) QApplication::clipboard()->setText(texts.join(u'\n'));
            toast_->showToast(texts.isEmpty() ? QStringLiteral("未发现二维码") : QStringLiteral("已复制二维码内容"));
        }
    } else if (id == "pin.shadow") {
        settings_.pin_show_shadow = !settings_.pin_show_shadow;
        update();
    } else if (id == "pin.hide_selected") {
        auto selected = PinMultiSelection::instance().activeGroup(*this);
        if (selected.isEmpty()) selected.append(this);
        for (const auto& pin : selected) {
            if (!pin) continue;
            pin->setUserHidden(true);
            pin->hide();
            pin->saveOpenArchive();
        }
    } else if (id == "pin.switch_pin" || id == "pin.hide_others" || id == "pin.new_group" || id == "pin.settings") {
        emit shortcutRequested(QString::fromLatin1(id.data(), id.size()));
    } else if (id == "pin.thumbnail") {
        if (!moveLocked) setThumbnailCollapsed(!thumbnail_.collapsed);
    } else if (id == "pin.title") editPinTitle();
    else if (id == "pin.hide_marks") markup_->setAnnotationsHidden(!markup_->annotationsHidden());
    else if (id == "pin.text_selection") setTextSelectable(!isTextSelectable());
    else if (id == "pin.select_all_text") {
        if (isOcrLayerActive()) { ocrLayer_.selectAll(); update(); }
    } else if (id.starts_with("pin.move_")) {
        if (!moveLocked) {
            const int dx = id.ends_with("_left") ? -1 : id.ends_with("_right") ? 1 : 0;
            const int dy = id.ends_with("_up") ? -1 : id.ends_with("_down") ? 1 : 0;
            if (thumbnail_.collapsed) thumbnail_.movedWhileCollapsed = true;
            move(x() + dx, y() + dy);
        }
    } else if (id == "marks.undo") canvas.undo();
    else if (id == "marks.redo") canvas.redo();
    else if (id == "marks.clear") canvas.clearAll();
    else if (id.starts_with("marks.") && markup_->isToolbarVisible() && canvas.activateToolShortcut(id)) {
        markup_->setAnnotationsHidden(false);
        update();
    } else if (id == "live.freeze" && liveMirror_) liveMirror_->freezeToStaticImage();
    else if (id == "image.right" || id == "live.right") rotateBy90(true);
    else if (id == "image.left" || id == "live.left") rotateBy90(false);
    else if (id == "image.flip_h" || id == "live.flip_h") toggleFlipHorizontal();
    else if (id == "image.flip_v" || id == "live.flip_v") toggleFlipVertical();
    else if (id == "image.reset" || id == "live.reset") resetViewportTransform();
    else if (id == "image.opaque" || id == "image.transparent")
        setPinOpacityPercent(viewport_.opacityPercent + (id == "image.opaque" ? 10 : -10), false);
    else if (id == "image.gray" || id == "image.invert" || id == "image.brighter" || id == "image.darker") {
        if (id == "image.gray") grayscale_ = !grayscale_;
        else if (id == "image.invert") inverted_ = !inverted_;
        else brightness_ = std::clamp(brightness_ + (id == "image.brighter" ? 10 : -10), -255, 255);
        rebuildTransformedImage();
        update();
    } else {
        static constexpr std::pair<std::string_view, const char*> actions[] = {
            {"pin.quick_save", "quick_save"}, {"pin.print", "print"}, {"pin.ocr_copy", "ocr_copy"},
            {"pin.translate", "translate"}, {"pin.document", "ocr_doc"}, {"pin.table", "ocr_table"},
            {"pin.formula", "latex_ocr"}
        };
        const auto match = std::ranges::find_if(actions, [id](auto item) { return item.first == id; });
        if (match == std::end(actions)) { QWidget::keyPressEvent(event); return; }
        emit imageWorkflowRequested(QString::fromLatin1(match->second), exportImageBuffer());
    }
    event->accept();
}

}  // namespace swooframe::ui
