#include "ui/workflows/image_edit_window.hpp"

#include <algorithm>
#include <cstring>

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QLabel>
#include <QPrinter>
#include <QPushButton>
#include <QTransform>

#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/foundation/builtin_key_router.hpp"
#include "ui/workflows/image_edit_operations.hpp"
#include "ui/workflows/image_print.hpp"

namespace pixelpin::ui {

namespace {

QImage imageFromEditBuffer(const contracts::ImageBuffer& buf) {
    if (buf.empty()) {
        QImage blank(4, 4, QImage::Format_RGBA8888);
        blank.fill(Qt::white);
        return blank;
    }
    const QImage view(buf.data(), buf.width(), buf.height(), buf.stride(), QImage::Format_RGBA8888);
    return view.copy();
}

}  // namespace

ImageEditWindow::ImageEditWindow(
    const contracts::ImageBuffer& initialBuffer,
    const contracts::SettingsData& settings,
    contracts::ISettingsStore* settingsStore,
    QWidget* parent, std::shared_ptr<const contracts::IImageCodec> imageCodec)
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect), {}, false),
      settings_(settings),
      settingsStore_(settingsStore), imageCodec_(std::move(imageCodec)) {
    setObjectName(QStringLiteral("imageEditWindow"));
    setWindowTitle(QStringLiteral("PixPin 图像编辑"));
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setMinimumSize(680, 440);
    resize(920, 620);
    setStyleSheet(buildAppStylesheet(QString::fromStdString(settings_.theme_font), QColor(QString::fromStdString(settings_.theme_color)), false));

    originalImage_ = imageFromEditBuffer(initialBuffer);
    history_.push_back(originalImage_);
    buildEditorLayout(originalImage_);
    syncUiFromHistory();
}

contracts::ImageBuffer ImageEditWindow::currentImageBuffer() const {
    const QImage rgba = canvas_->image().convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull()) return {};
    contracts::ImageBuffer out(rgba.width(), rgba.height());
    for (int y = 0; y < rgba.height(); ++y) {
        std::memcpy(out.rowPtr(y), rgba.constScanLine(y), static_cast<std::size_t>(rgba.width()) * 4);
    }
    return out;
}

void ImageEditWindow::setStripMode(StripDeleteMode mode) {
    auto* selected = mode == StripDeleteMode::Horizontal ? hStripBtn_ : vStripBtn_;
    selected->setChecked(true);
    canvas_->setStripMode(mode);
}

bool ImageEditWindow::applyStripBandDelete(int startCoord, int endCoord) {
    canvas_->setSelectionBand(startCoord, endCoord);
    return canvas_->triggerStripCrop();
}

bool ImageEditWindow::resizeCanvasImage(int targetWidth, int targetHeight, bool smooth) {
    const QImage next = applyImageResize(canvas_->image(), targetWidth, targetHeight, smooth, settings_.max_capture_pixels);
    if (next.isNull() || next.size() == canvas_->image().size()) return false;
    commitEditedImage(next);
    return true;
}

bool ImageEditWindow::expandCanvasPadding(const QMargins& margins, const QColor& fillColor) {
    const QImage next = applyImagePadding(canvas_->image(), margins, fillColor, settings_.max_capture_pixels);
    if (next.isNull() || next.size() == canvas_->image().size()) return false;
    commitEditedImage(next);
    return true;
}

bool ImageEditWindow::rotate90(bool clockwise) {
    QTransform tf;
    tf.rotate(clockwise ? 90.0 : -90.0);
    commitEditedImage(preserveEditedImageProperties(currentImage(), currentImage().transformed(tf), true));
    return true;
}

bool ImageEditWindow::flipImage(bool horizontal) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    const auto flipped = currentImage().flipped(horizontal ? Qt::Horizontal : Qt::Vertical);
#else
    const auto flipped = currentImage().mirrored(horizontal, !horizontal);
#endif
    commitEditedImage(preserveEditedImageProperties(currentImage(), flipped));
    return true;
}

void ImageEditWindow::commitEditedImage(const QImage& nextImage) {
    if (nextImage.isNull() || nextImage.cacheKey() == currentImage().cacheKey()) return;
    if (historyIndex_ + 1 < history_.size()) {
        history_.erase(history_.begin() + static_cast<std::ptrdiff_t>(historyIndex_ + 1), history_.end());
    }
    history_.push_back(nextImage.convertToFormat(QImage::Format_RGBA8888));
    constexpr std::size_t limit = 26;
    if (history_.size() > limit) history_.erase(history_.begin());
    historyIndex_ = history_.size() - 1;
    canvas_->setImage(history_[historyIndex_]);
    syncUiFromHistory();
    emit imageModified(canvas_->image().size());
}

bool ImageEditWindow::undo() {
    if (!canUndo()) return false;
    --historyIndex_;
    canvas_->setImage(history_[historyIndex_]);
    syncUiFromHistory();
    emit imageModified(canvas_->image().size());
    return true;
}

bool ImageEditWindow::redo() {
    if (!canRedo()) return false;
    ++historyIndex_;
    canvas_->setImage(history_[historyIndex_]);
    syncUiFromHistory();
    emit imageModified(canvas_->image().size());
    return true;
}

bool ImageEditWindow::resetToOriginal() {
    if (currentImage().cacheKey() == originalImage_.cacheKey()) return false;
    commitEditedImage(originalImage_);
    return true;
}

void ImageEditWindow::syncUiFromHistory() {
    const QImage& cur = canvas_->image();
    undoButton_->setEnabled(canUndo());
    redoButton_->setEnabled(canRedo());
    resetButton_->setEnabled(cur.cacheKey() != originalImage_.cacheKey());
    statusLabel_->setText(QStringLiteral("%1 × %2 px").arg(cur.width()).arg(cur.height()));
    zoomLabel_->setText(QStringLiteral("%1%").arg(qRound(canvas_->zoom() * 100)));
}

bool ImageEditWindow::renderToPrinter(QPrinter* printer) const {
    return printer && renderImageToPrinter(canvas_->image(), *printer, settingsStore_);
}

bool ImageEditWindow::openInteractivePrintDialog() {
    const bool ok = openImagePrintDialog(canvas_->image(), this, settingsStore_);
    if (ok) emit imagePrinted();
    return ok;
}

bool ImageEditWindow::copyAndClose() {
    if (!controllerPublishesClipboard_) QApplication::clipboard()->setImage(canvas_->image());
    emit actionCommitted(currentImageBuffer(), QStringLiteral("copy"));
    accept();
    return true;
}

void ImageEditWindow::openSaveDialog() {
    auto* dialog = new OverlaySaveDialog(
        currentImageBuffer(), settings_, QString::fromStdString(settings_.capture_directory),
        settingsStore_, imageCodec_, this, saveFilenameContext_);
    connect(dialog, &QDialog::finished, dialog, &QObject::deleteLater);
    dialog->openForSettings();
}

void ImageEditWindow::keyPressEvent(QKeyEvent* event) {
    const auto id = matchBuiltinKey(*event, contracts::ShortcutEditor, settingsStore_, settings_.shortcuts_mix_keypad);
    if (event->key() == Qt::Key_Escape) {
        if (canvas_->selectionImageRect()) canvas_->clearSelection();
        else close();
    } else if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
               canvas_->selectionImageRect()) canvas_->triggerStripCrop();
    else if (id == "editor.close") close();
    else if (id == "editor.copy") copyAndClose();
    else if (id == "editor.save") openSaveDialog();
    else if (id == "marks.undo") undo();
    else if (id == "marks.redo") redo();
    else if (id == "marks.clear") resetToOriginal();
    else { GlassDialog::keyPressEvent(event); return; }
    event->accept();
}

}  // namespace pixelpin::ui
