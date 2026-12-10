#include "ui/pin/pin_window.hpp"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QPropertyAnimation>

#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/pin/pin_live_window_mirror.hpp"

namespace pixelpin::ui {

namespace {

QString slotForPinShiftedKey(int key) {
    switch (key) {
        case Qt::Key_1: case Qt::Key_Exclam: return QStringLiteral("geometry");
        case Qt::Key_3: case Qt::Key_NumberSign: return QStringLiteral("arrow");
        case Qt::Key_4: case Qt::Key_Dollar: return QStringLiteral("serial");
        case Qt::Key_5: case Qt::Key_Percent: return QStringLiteral("pencil");
        case Qt::Key_7: case Qt::Key_Ampersand: return QStringLiteral("mosaic");
        case Qt::Key_8: case Qt::Key_Asterisk: return QStringLiteral("text");
        case Qt::Key_9: case Qt::Key_ParenLeft: return QStringLiteral("eraser");
        case Qt::Key_0: case Qt::Key_ParenRight: return QStringLiteral("spotlight");
        default: return {};
    }
}

}  // namespace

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
    auto* anim = new QPropertyAnimation(this, "pos", this);
    const QPoint origin = pos();
    anim->setDuration(200);
    anim->setLoopCount(2);
    anim->setKeyValueAt(0.0, origin);
    anim->setKeyValueAt(0.25, QPoint(origin.x() - 6, origin.y()));
    anim->setKeyValueAt(0.75, QPoint(origin.x() + 6, origin.y()));
    anim->setEndValue(origin);
    connect(anim, &QAbstractAnimation::finished, anim, &QObject::deleteLater);
    ++shakeCount_;
    anim->start();
    return true;
}

void PinWindow::requestClose(bool destroyWithoutHistory) {
    if (viewport_.locked && (settings_.pin_lock_type & 4)) {
        toast_->showToast(QStringLiteral("贴图已锁定，请先按 Ctrl+L 解锁"));
        return;
    }
    recordHistoryOnClose_ = !destroyWithoutHistory;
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

    connect(menu->addAction(QStringLiteral("设置贴图标题...")), &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString t = QInputDialog::getText(this, QStringLiteral("贴图标题"), QStringLiteral("标题："),
                                                QLineEdit::Normal, pinTitle_, &ok);
        if (ok) setPinTitle(t);
    });

    menu->addSeparator();
    connect(menu->addAction(label(QStringLiteral("关闭贴图"), QStringLiteral("Esc"))),
            &QAction::triggered, this, [this]() { requestClose(false); });
    connect(menu->addAction(QStringLiteral("彻底销毁 (不记入历史)")),
            &QAction::triggered, this, [this]() { requestClose(true); });
    return menu;
}

void PinWindow::contextMenuEvent(QContextMenuEvent* event) {
    QMenu* menu = buildContextMenu(this);
    menu->exec(event->globalPos());
    menu->deleteLater();
    event->accept();
}

void PinWindow::keyPressEvent(QKeyEvent* event) {
    if (markup_->handleKeyPress(event, transformedImage_.size())) { update(); event->accept(); return; }
    if (markup_->isToolbarVisible() && event->modifiers() == Qt::ShiftModifier) {
        if (const QString slot = slotForPinShiftedKey(event->key()); !slot.isEmpty()) {
            markup_->canvas().setActiveToolSlot(markup_->canvas().activeToolSlot() == slot ? QString{} : slot);
            event->accept(); return;
        }
    }
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        switch (event->key()) {
            case Qt::Key_C: if (!copySelectedTextToClipboard()) copyImageToClipboard(); event->accept(); return;
            case Qt::Key_A: if (isOcrLayerActive()) { ocrLayer_.selectAll(); update(); event->accept(); return; } break;
            case Qt::Key_S: openExportSaveDialog(); event->accept(); return;
            case Qt::Key_T: setClickThrough(!viewport_.clickThrough); event->accept(); return;
            case Qt::Key_L: setLocked(!viewport_.locked); event->accept(); return;
            case Qt::Key_Z: markup_->canvas().undo(); event->accept(); return;
            case Qt::Key_Y: markup_->canvas().redo(); event->accept(); return;
            default: break;
        }
    }
    switch (event->key()) {
        case Qt::Key_Escape:
            if (markup_->isToolbarVisible()) {
                if (markup_->hasActiveTool()) markup_->canvas().setActiveToolSlot(QString{});
                else setMarkupToolbarVisible(false);
            } else if (ocrLayer_.hasSelection()) {
                ocrLayer_.clearSelection(); update();
            } else {
                requestClose(false);
            }
            event->accept(); return;
        case Qt::Key_Tab: setThumbnailCollapsed(!thumbnail_.collapsed); event->accept(); return;
        case Qt::Key_M: setMarkupToolbarVisible(!markup_->isToolbarVisible()); event->accept(); return;
        case Qt::Key_O:
            if (!ocrCompleted_ && ocrEngine_) runSilentOcr();
            emit ocrSplitWindowRequested(exportImageBuffer(false), ocrLayer_.rawResult());
            event->accept(); return;
        case Qt::Key_R: rotateBy90(true); event->accept(); return;
        case Qt::Key_H: toggleFlipHorizontal(); event->accept(); return;
        case Qt::Key_V: toggleFlipVertical(); event->accept(); return;
        case Qt::Key_1: case Qt::Key_0: resetViewportTransform(); event->accept(); return;
        case Qt::Key_Left: if (!viewport_.locked) move(x() - 1, y()); event->accept(); return;
        case Qt::Key_Right: if (!viewport_.locked) move(x() + 1, y()); event->accept(); return;
        case Qt::Key_Up: if (!viewport_.locked) move(x(), y() - 1); event->accept(); return;
        case Qt::Key_Down: if (!viewport_.locked) move(x(), y() + 1); event->accept(); return;
        default: break;
    }
    QWidget::keyPressEvent(event);
}

}  // namespace pixelpin::ui
