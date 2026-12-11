#include "ui/pin/pin_window.hpp"

#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QPropertyAnimation>

#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/foundation/builtin_key_router.hpp"
#include "ui/pin/pin_live_window_mirror.hpp"

namespace pixelpin::ui {

bool PinWindow::copySelectedTextToClipboard() {
    if (!ocrLayer_.hasSelection()) return false;
    const QString txt = ocrLayer_.selectedText(false);
    if (txt.isEmpty()) return false;
    if (auto* cb = QApplication::clipboard()) cb->setText(txt);
    toast_->showToast(QStringLiteral("已复制所选文字"));
    emit textCopied(txt);
    return true;
}

bool PinWindow::copyAllTextToClipboard() {
    if (!ocrCompleted_ && ocrEngine_) runSilentOcr();
    const QString txt = ocrLayer_.fullText(settings_.ocr_layout == 1);
    if (txt.isEmpty()) return false;
    if (auto* cb = QApplication::clipboard()) cb->setText(txt);
    toast_->showToast(QStringLiteral("已复制全部文字"));
    emit textCopied(txt);
    return true;
}

bool PinWindow::copyImageToClipboard() {
    const QImage out = exportImage(false);
    if (out.isNull()) return false;
    if (auto* cb = QApplication::clipboard()) cb->setImage(out);
    toast_->showToast(QStringLiteral("已复制贴图图像"));
    emit imageCopied();
    return true;
}

bool PinWindow::openExportSaveDialog() {
    const contracts::ImageBuffer buf = exportImageBuffer(false);
    if (buf.empty()) return false;
    auto* dlg = new OverlaySaveDialog(
        buf, settings_, QString::fromStdString(settings_.capture_directory),
        settingsStore_, nullptr, this);
    connect(dlg, &OverlaySaveDialog::imageSaved, this, &PinWindow::imageSaved);
    connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
    dlg->open();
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

QMenu* PinWindow::buildContextMenu(QWidget* parent) {
    const bool hints = settings_.pin_show_menu_shortcut;
    auto label = [hints](const QString& text, const QString& sc) {
        return (hints && !sc.isEmpty()) ? QStringLiteral("%1\t%2").arg(text, sc) : text;
    };

    auto* menu = new QMenu(parent ? parent : this);
    menu->setObjectName(QStringLiteral("pinContextMenu"));

    if (ocrLayer_.hasSelection()) {
        connect(menu->addAction(label(QStringLiteral("复制所选文字"), QStringLiteral("Ctrl+C"))),
                &QAction::triggered, this, &PinWindow::copySelectedTextToClipboard);
    }
    connect(menu->addAction(label(QStringLiteral("复制图像"), QStringLiteral("Ctrl+C"))),
            &QAction::triggered, this, &PinWindow::copyImageToClipboard);
    connect(menu->addAction(label(QStringLiteral("保存图像..."), QStringLiteral("Ctrl+S"))),
            &QAction::triggered, this, &PinWindow::openExportSaveDialog);
    connect(menu->addAction(label(QStringLiteral("独立窗口文字识别 (OCR)"), QStringLiteral("O"))),
            &QAction::triggered, this, [this]() {
                if (!ocrCompleted_ && ocrEngine_) runSilentOcr();
                emit ocrSplitWindowRequested(exportImageBuffer(false), ocrLayer_.rawResult());
            });

    menu->addSeparator();
    connect(menu->addAction(label(
                markup_->isToolbarVisible() ? QStringLiteral("关闭贴图标注栏") : QStringLiteral("开启贴图标注栏"),
                QStringLiteral("M"))),
            &QAction::triggered, this, [this]() { setMarkupToolbarVisible(!markup_->isToolbarVisible()); });

    if (!markup_->canvas().engine().primitives().empty()) {
        auto* hideMarks = menu->addAction(QStringLiteral("隐藏标注"));
        hideMarks->setCheckable(true);
        hideMarks->setChecked(markup_->annotationsHidden());
        connect(hideMarks, &QAction::toggled, markup_, &PinMarkupBridge::setAnnotationsHidden);
    }

    auto* actTextSel = menu->addAction(QStringLiteral("贴图上直接划词选字"));
    actTextSel->setCheckable(true);
    actTextSel->setChecked(textSelectable_);
    connect(actTextSel, &QAction::triggered, this, &PinWindow::setTextSelectable);

    connect(menu->addAction(label(
                thumbnail_.collapsed ? QStringLiteral("展开缩略小签") : QStringLiteral("折合为缩略小签"),
                QStringLiteral("Tab"))),
            &QAction::triggered, this, [this]() { setThumbnailCollapsed(!thumbnail_.collapsed); });

    if (isLiveWindowPin()) {
        connect(menu->addAction(QStringLiteral("转为静态图片贴图")), &QAction::triggered, this, [this]() {
            if (liveMirror_) liveMirror_->freezeToStaticImage();
        });
    }

    menu->addSeparator();
    auto* tfMenu = menu->addMenu(QStringLiteral("旋转、翻转与缩放"));
    connect(tfMenu->addAction(label(QStringLiteral("顺时针旋转 90°"), QStringLiteral("R"))),
            &QAction::triggered, this, [this]() { rotateBy90(true); });
    connect(tfMenu->addAction(QStringLiteral("逆时针旋转 90°")),
            &QAction::triggered, this, [this]() { rotateBy90(false); });
    connect(tfMenu->addAction(label(QStringLiteral("水平翻转"), QStringLiteral("H"))),
            &QAction::triggered, this, &PinWindow::toggleFlipHorizontal);
    connect(tfMenu->addAction(label(QStringLiteral("垂直翻转"), QStringLiteral("V"))),
            &QAction::triggered, this, &PinWindow::toggleFlipVertical);
    connect(tfMenu->addAction(label(QStringLiteral("重置 100% 与变换"), QStringLiteral("1"))),
            &QAction::triggered, this, &PinWindow::resetViewportTransform);

    auto* actTop = menu->addAction(QStringLiteral("保持置顶"));
    actTop->setCheckable(true); actTop->setChecked(viewport_.topmost);
    connect(actTop, &QAction::triggered, this, &PinWindow::setAlwaysOnTop);

    auto* actLock = menu->addAction(label(QStringLiteral("锁定贴图"), QStringLiteral("Ctrl+L")));
    actLock->setCheckable(true); actLock->setChecked(viewport_.locked);
    connect(actLock, &QAction::triggered, this, &PinWindow::setLocked);

    auto* actThrough = menu->addAction(label(QStringLiteral("鼠标穿透"), QStringLiteral("Ctrl+T")));
    actThrough->setCheckable(true); actThrough->setChecked(viewport_.clickThrough);
    connect(actThrough, &QAction::triggered, this, &PinWindow::setClickThrough);

    connect(menu->addAction(QStringLiteral("设置贴图标题...")), &QAction::triggered, this, &PinWindow::editPinTitle);

    menu->addSeparator();
    connect(menu->addAction(label(QStringLiteral("关闭贴图"), QStringLiteral("Esc"))),
            &QAction::triggered, this, [this]() { requestClose(false, PinCloseSource::Mouse); });
    connect(menu->addAction(QStringLiteral("彻底销毁 (不记入历史)")),
            &QAction::triggered, this, [this]() { requestClose(true, PinCloseSource::Mouse); });
    return menu;
}

void PinWindow::editPinTitle() {
    bool ok = false;
    const auto title = QInputDialog::getText(this, QStringLiteral("贴图标题"), QStringLiteral("标题："),
                                             QLineEdit::Normal, pinTitle_, &ok);
    if (ok) setPinTitle(title);
}

void PinWindow::keyPressEvent(QKeyEvent* event) {
    auto& canvas = markup_->canvas();
    if (canvas.hasInlineTextEditor() && markup_->handleKeyPress(event, transformedImage_.size())) {
        update();
        event->accept();
        return;
    }
    const auto id = matchBuiltinKey(*event, contracts::ShortcutPin, settingsStore_, settings_.shortcuts_mix_keypad);
    if (id == "pin.close") {
        if (markup_->isToolbarVisible()) {
            if (markup_->hasActiveTool()) canvas.setActiveToolSlot({});
            else setMarkupToolbarVisible(false);
        } else if (ocrLayer_.hasSelection()) {
            ocrLayer_.clearSelection();
            update();
        } else requestClose(false, PinCloseSource::Key);
    } else if (id == "pin.copy") {
        if (!copySelectedTextToClipboard()) copyImageToClipboard();
    } else if (id == "pin.save") openExportSaveDialog();
    else if (id == "pin.replace") replaceFromMime(QApplication::clipboard()->mimeData());
    else if (id == "pin.penetration") setClickThrough(!viewport_.clickThrough);
    else if (id == "pin.lock") setLocked(!viewport_.locked);
    else if (id == "pin.destroy") requestClose(true, PinCloseSource::Key);
    else if (id == "pin.topmost") setAlwaysOnTop(!viewport_.topmost);
    else if (id == "pin.mark_bar") setMarkupToolbarVisible(!markup_->isToolbarVisible());
    else if (id == "pin.plain_text") copyAllTextToClipboard();
    else if (id == "pin.thumbnail") setThumbnailCollapsed(!thumbnail_.collapsed);
    else if (id == "pin.title") editPinTitle();
    else if (id == "pin.hide_marks") markup_->setAnnotationsHidden(!markup_->annotationsHidden());
    else if (id == "pin.text_selection") setTextSelectable(!isTextSelectable());
    else if (id == "pin.select_all_text") {
        if (isOcrLayerActive()) { ocrLayer_.selectAll(); update(); }
    } else if (id.starts_with("pin.move_")) {
        if (!viewport_.locked) {
            const int dx = id.ends_with("_left") ? -1 : id.ends_with("_right") ? 1 : 0;
            const int dy = id.ends_with("_up") ? -1 : id.ends_with("_down") ? 1 : 0;
            move(x() + dx, y() + dy);
        }
    } else if (id == "marks.undo") canvas.undo();
    else if (id == "marks.redo") canvas.redo();
    else if (id == "marks.clear") canvas.clearAll();
    else if (id.starts_with("marks.") && markup_->isToolbarVisible() && canvas.activateToolShortcut(id)) {
        markup_->setAnnotationsHidden(false);
    } else if (event->modifiers().testFlag(Qt::ControlModifier) && event->key() == Qt::Key_A) {
        if (isOcrLayerActive()) { ocrLayer_.selectAll(); update(); }
    } else if (event->modifiers() == Qt::NoModifier) {
        switch (event->key()) {
        case Qt::Key_O:
            if (!ocrCompleted_ && ocrEngine_) runSilentOcr();
            emit ocrSplitWindowRequested(exportImageBuffer(false), ocrLayer_.rawResult());
            break;
        case Qt::Key_R: rotateBy90(true); break;
        case Qt::Key_H: toggleFlipHorizontal(); break;
        case Qt::Key_V: toggleFlipVertical(); break;
        case Qt::Key_1: case Qt::Key_0: resetViewportTransform(); break;
        default: QWidget::keyPressEvent(event); return;
        }
    } else {
        QWidget::keyPressEvent(event);
        return;
    }
    event->accept();
}

}  // namespace pixelpin::ui
