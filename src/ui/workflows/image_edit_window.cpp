#include "ui/workflows/image_edit_window.hpp"

#include <algorithm>
#include <cstring>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTransform>
#include <QVBoxLayout>

#include "ui/foundation/modern_color_picker.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/foundation/builtin_key_router.hpp"

namespace pixelpin::ui {

namespace {

QImage imageFromEditBuffer(const contracts::ImageBuffer& buf) {
    if (buf.empty()) {
        QImage blank(200, 140, QImage::Format_RGBA8888);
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
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect)),
      settings_(settings),
      settingsStore_(settingsStore), imageCodec_(std::move(imageCodec)) {
    setObjectName(QStringLiteral("imageEditWindow"));
    setWindowTitle(QStringLiteral("PixelPin 图像编辑与条带裁切"));
    resize(920, 620);

    const QImage seed = imageFromEditBuffer(initialBuffer);
    history_.push_back(seed);
    historyIndex_ = 0;

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    // Top Tool Row: Strip Delete Modes + Resize + Padding + Rotate/Flip + Undo/Redo/Reset
    auto* toolRow = new QHBoxLayout();
    toolRow->setSpacing(6);

    hStripBtn_ = new QPushButton(QStringLiteral("横向去条带"), this);
    vStripBtn_ = new QPushButton(QStringLiteral("纵向去条带"), this);
    hStripBtn_->setCheckable(true);
    vStripBtn_->setCheckable(true);
    hStripBtn_->setChecked(true);
    toolRow->addWidget(hStripBtn_);
    toolRow->addWidget(vStripBtn_);

    widthSpin_ = new QSpinBox(this);
    heightSpin_ = new QSpinBox(this);
    widthSpin_->setRange(1, 16384);
    heightSpin_->setRange(1, 16384);
    lockAspectCheck_ = new QCheckBox(QStringLiteral("锁比例"), this);
    lockAspectCheck_->setChecked(true);
    auto* applyResizeBtn = new QPushButton(QStringLiteral("应用缩放"), this);
    toolRow->addWidget(new QLabel(QStringLiteral("宽:"), this));
    toolRow->addWidget(widthSpin_);
    toolRow->addWidget(new QLabel(QStringLiteral("高:"), this));
    toolRow->addWidget(heightSpin_);
    toolRow->addWidget(lockAspectCheck_);
    toolRow->addWidget(applyResizeBtn);

    padSpin_ = new QSpinBox(this);
    padSpin_->setRange(1, 512);
    padSpin_->setValue(24);
    padColorBtn_ = new QPushButton(QStringLiteral("扩边色"), this);
    auto* applyPadBtn = new QPushButton(QStringLiteral("扩边"), this);
    toolRow->addWidget(padSpin_);
    toolRow->addWidget(padColorBtn_);
    toolRow->addWidget(applyPadBtn);

    auto* rotBtn = new QPushButton(QStringLiteral("旋转90°"), this);
    undoButton_ = new QPushButton(QStringLiteral("撤销"), this);
    redoButton_ = new QPushButton(QStringLiteral("重做"), this);
    resetButton_ = new QPushButton(QStringLiteral("重置"), this);
    toolRow->addStretch(1);
    toolRow->addWidget(rotBtn);
    toolRow->addWidget(undoButton_);
    toolRow->addWidget(redoButton_);
    toolRow->addWidget(resetButton_);
    root->addLayout(toolRow);

    scrollArea_ = new QScrollArea(this);
    scrollArea_->setWidgetResizable(false);
    scrollArea_->setAlignment(Qt::AlignCenter);
    canvas_ = new StripEditCanvas(seed, scrollArea_);
    scrollArea_->setWidget(canvas_);
    root->addWidget(scrollArea_, 1);

    // Bottom Status & Output Actions Bar
    auto* footer = new QHBoxLayout();
    footer->setSpacing(8);
    statusLabel_ = new QLabel(this);
    statusLabel_->setFont(labelFont(9.0));
    footer->addWidget(statusLabel_);
    footer->addStretch(1);

    auto* pinBtn = new QPushButton(QStringLiteral("贴图"), this);
    auto* ocrBtn = new QPushButton(QStringLiteral("文字识别"), this);
    auto* printBtn = new QPushButton(QStringLiteral("打印..."), this);
    auto* saveBtn = new QPushButton(QStringLiteral("保存..."), this);
    auto* copyCloseBtn = new QPushButton(QStringLiteral("复制并关闭"), this);
    copyCloseBtn->setObjectName(QStringLiteral("primary"));
    footer->addWidget(pinBtn);
    footer->addWidget(ocrBtn);
    footer->addWidget(printBtn);
    footer->addWidget(saveBtn);
    footer->addWidget(copyCloseBtn);
    root->addLayout(footer);

    connect(hStripBtn_, &QPushButton::clicked, this, [this]() { setStripMode(StripDeleteMode::Horizontal); });
    connect(vStripBtn_, &QPushButton::clicked, this, [this]() { setStripMode(StripDeleteMode::Vertical); });
    connect(canvas_, &StripEditCanvas::stripCropRequested, this, [this](const QRectF& band, StripDeleteMode mode) {
        const QImage cropped = applyImageStripDelete(canvas_->image(), band, mode);
        if (cropped.size() != canvas_->image().size()) commitEditedImage(cropped);
    });
    connect(canvas_, &StripEditCanvas::zoomStepRequested, this, [this](int delta) {
        canvas_->setZoom(canvas_->zoom() * (delta > 0 ? 1.12 : (1.0 / 1.12)));
        syncUiFromHistory();
    });

    connect(widthSpin_, &QSpinBox::valueChanged, this, [this](int newW) {
        if (syncingSpin_ || !lockAspectCheck_->isChecked() || canvas_->image().width() <= 0) return;
        syncingSpin_ = true;
        const double ratio = static_cast<double>(canvas_->image().height()) / canvas_->image().width();
        heightSpin_->setValue(std::max(1, static_cast<int>(std::lround(newW * ratio))));
        syncingSpin_ = false;
    });
    connect(heightSpin_, &QSpinBox::valueChanged, this, [this](int newH) {
        if (syncingSpin_ || !lockAspectCheck_->isChecked() || canvas_->image().height() <= 0) return;
        syncingSpin_ = true;
        const double ratio = static_cast<double>(canvas_->image().width()) / canvas_->image().height();
        widthSpin_->setValue(std::max(1, static_cast<int>(std::lround(newH * ratio))));
        syncingSpin_ = false;
    });
    connect(applyResizeBtn, &QPushButton::clicked, this, [this]() {
        resizeCanvasImage(widthSpin_->value(), heightSpin_->value(), true);
    });

    connect(padColorBtn_, &QPushButton::clicked, this, [this]() {
        ModernColorPickerDialog dlg(padColor_, this, QString::fromStdString(settings_.glass_effect));
        if (dlg.exec() == QDialog::Accepted) padColor_ = dlg.selectedColor();
    });
    connect(applyPadBtn, &QPushButton::clicked, this, [this]() {
        const int m = padSpin_->value();
        expandCanvasPadding(QMargins(m, m, m, m), padColor_);
    });

    connect(rotBtn, &QPushButton::clicked, this, [this]() { rotate90(true); });
    connect(undoButton_, &QPushButton::clicked, this, &ImageEditWindow::undo);
    connect(redoButton_, &QPushButton::clicked, this, &ImageEditWindow::redo);
    connect(resetButton_, &QPushButton::clicked, this, &ImageEditWindow::resetToOriginal);

    connect(pinBtn, &QPushButton::clicked, this, [this]() { emit actionCommitted(currentImageBuffer(), QStringLiteral("pin")); });
    connect(ocrBtn, &QPushButton::clicked, this, [this]() { emit actionCommitted(currentImageBuffer(), QStringLiteral("ocr")); });
    connect(printBtn, &QPushButton::clicked, this, &ImageEditWindow::openInteractivePrintDialog);
    connect(saveBtn, &QPushButton::clicked, this, &ImageEditWindow::openSaveDialog);
    connect(copyCloseBtn, &QPushButton::clicked, this, &ImageEditWindow::copyAndClose);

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
    hStripBtn_->setChecked(mode == StripDeleteMode::Horizontal);
    vStripBtn_->setChecked(mode == StripDeleteMode::Vertical);
    canvas_->setStripMode(mode);
}

bool ImageEditWindow::applyStripBandDelete(int startCoord, int endCoord) {
    canvas_->setSelectionBand(startCoord, endCoord);
    return canvas_->triggerStripCrop();
}

bool ImageEditWindow::resizeCanvasImage(int targetWidth, int targetHeight, bool smooth) {
    const QImage next = applyImageResize(canvas_->image(), targetWidth, targetHeight, smooth);
    if (next.isNull() || next.size() == canvas_->image().size()) return false;
    commitEditedImage(next);
    return true;
}

bool ImageEditWindow::expandCanvasPadding(const QMargins& margins, const QColor& fillColor) {
    const QImage next = applyImagePadding(canvas_->image(), margins, fillColor);
    if (next.isNull() || next.size() == canvas_->image().size()) return false;
    commitEditedImage(next);
    return true;
}

bool ImageEditWindow::rotate90(bool clockwise) {
    QTransform tf;
    tf.rotate(clockwise ? 90.0 : -90.0);
    commitEditedImage(canvas_->image().transformed(tf, Qt::SmoothTransformation));
    return true;
}

bool ImageEditWindow::flipImage(bool horizontal) {
    commitEditedImage(canvas_->image().mirrored(horizontal, !horizontal));
    return true;
}

void ImageEditWindow::commitEditedImage(const QImage& nextImage) {
    if (nextImage.isNull()) return;
    if (historyIndex_ + 1 < history_.size()) {
        history_.erase(history_.begin() + static_cast<std::ptrdiff_t>(historyIndex_ + 1), history_.end());
    }
    history_.push_back(nextImage.convertToFormat(QImage::Format_RGBA8888));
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
    if (history_.empty() || historyIndex_ == 0) return false;
    commitEditedImage(history_.front());
    return true;
}

void ImageEditWindow::syncUiFromHistory() {
    const QImage& cur = canvas_->image();
    syncingSpin_ = true;
    widthSpin_->setValue(cur.width());
    heightSpin_->setValue(cur.height());
    syncingSpin_ = false;
    undoButton_->setEnabled(canUndo());
    redoButton_->setEnabled(canRedo());
    resetButton_->setEnabled(historyIndex_ > 0);
    statusLabel_->setText(QStringLiteral("%1 × %2 px · 缩放 %3% · 历史 %4/%5")
                              .arg(cur.width())
                              .arg(cur.height())
                              .arg(static_cast<int>(std::lround(canvas_->zoom() * 100.0)))
                              .arg(historyIndex_ + 1)
                              .arg(history_.size()));
}

bool ImageEditWindow::renderToPrinter(QPrinter* printer) const {
    if (!printer || canvas_->image().isNull()) return false;
    QPainter painter(printer);
    if (!painter.isActive()) return false;
    const QRect pageRect = painter.viewport();
    const QSize fitted = canvas_->image().size().scaled(pageRect.size(), Qt::KeepAspectRatio);
    const QRect dst(pageRect.center().x() - fitted.width() / 2,
                    pageRect.center().y() - fitted.height() / 2,
                    fitted.width(),
                    fitted.height());
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(dst, canvas_->image());
    return true;
}

bool ImageEditWindow::openInteractivePrintDialog() {
    QPrinter printer(QPrinter::HighResolution);
    QPrintDialog dlg(&printer, this);
    if (dlg.exec() != QDialog::Accepted) return false;
    const bool ok = renderToPrinter(&printer);
    if (ok) emit imagePrinted();
    return ok;
}

bool ImageEditWindow::copyAndClose() {
    if (auto* cb = QApplication::clipboard()) cb->setImage(canvas_->image());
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
    if (id == "editor.close") close();
    else if (id == "editor.copy") copyAndClose();
    else if (id == "editor.save") openSaveDialog();
    else if (id == "marks.undo") undo();
    else if (id == "marks.redo") redo();
    else if (id == "marks.clear") resetToOriginal();
    else { GlassDialog::keyPressEvent(event); return; }
    event->accept();
}

}  // namespace pixelpin::ui
