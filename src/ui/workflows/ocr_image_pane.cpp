#include "ui/workflows/ocr_split_window.hpp"
#include "common/ocr_text_format.hpp"

#include <algorithm>
#include <utility>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>

namespace swooframe::ui {

OcrImagePane::OcrImagePane(const QImage& image, QWidget* parent, QColor background)
    : QWidget(parent),
      image_(image.isNull() ? QImage(120, 90, QImage::Format_RGBA8888) : image.copy()),
      background_(std::move(background)) {
    if (image.isNull()) image_.fill(QColor(245, 247, 250, 255));
    setObjectName(QStringLiteral("ocrImagePane"));
    setAccessibleName(QStringLiteral("原始图像"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(140, 120);
}

void OcrImagePane::setImage(const QImage& image) {
    if (!image.isNull()) image_ = image.copy();
    update();
}

void OcrImagePane::setOcrResult(const contracts::OcrResult& result) {
    layer_.setOcrResult(result);
    update();
}

void OcrImagePane::clearSelection(bool notify) {
    layer_.clearSelection();
    update();
    if (notify) emit selectionChanged();
}

void OcrImagePane::setHighlightIndices(std::vector<int> indices) {
    layer_.setHighlightIndices(std::move(indices));
    update();
}

QRectF OcrImagePane::fittedImageRect() const noexcept {
    if (image_.isNull() || width() <= 0 || height() <= 0) return {};
    const QSize target = image_.size().scaled(size(), Qt::KeepAspectRatio);
    return QRectF((width() - target.width()) * 0.5,
                  (height() - target.height()) * 0.5,
                  target.width(),
                  target.height());
}

QPointF OcrImagePane::mapToSource(const QPointF& widgetLocal) const noexcept {
    const QRectF r = fittedImageRect();
    if (r.isEmpty() || image_.isNull()) return {};
    return QPointF((widgetLocal.x() - r.left()) * image_.width() / r.width(),
                   (widgetLocal.y() - r.top()) * image_.height() / r.height());
}

QPointF OcrImagePane::mapFromSource(const QPointF& sourcePt) const noexcept {
    const QRectF r = fittedImageRect();
    if (r.isEmpty() || image_.isNull()) return {};
    return QPointF(r.left() + sourcePt.x() * r.width() / image_.width(),
                   r.top() + sourcePt.y() * r.height() / image_.height());
}

void OcrImagePane::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), background_);

    const QRectF dst = fittedImageRect();
    if (image_.isNull() || dst.isEmpty()) return;

    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(dst, image_);
    const QRectF fullSrc(0.0, 0.0, image_.width(), image_.height());
    layer_.paintOverlay(p, dst, fullSrc, true);
}

void OcrImagePane::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    const QRectF dst = fittedImageRect();
    const QRectF fullSrc(0.0, 0.0, image_.width(), image_.height());
    if (const auto badge = layer_.hitTestBadge(event->position(), dst, fullSrc); badge.has_value()) {
        emit referenceClicked(badge->payload, badge->isQrCode);
        event->accept();
        return;
    }
    draggedDuringPress_ = false;
    const QPointF srcPt = mapToSource(event->position());
    if (!layer_.beginSelection(srcPt)) {
        clearSelection(true);
        event->ignore();
        return;
    }
    setFocus(Qt::MouseFocusReason);
    update();
    emit selectionChanged();
    event->accept();
}

void OcrImagePane::mouseMoveEvent(QMouseEvent* event) {
    const QRectF dst = fittedImageRect();
    const QRectF fullSrc(0.0, 0.0, image_.width(), image_.height());
    if (!layer_.isSelecting()) {
        if (layer_.hitTestBadge(event->position(), dst, fullSrc).has_value()) {
            setCursor(Qt::PointingHandCursor);
        } else if (layer_.characterAt(mapToSource(event->position()), false) >= 0) {
            setCursor(Qt::IBeamCursor);
        } else {
            setCursor(Qt::ArrowCursor);
        }
        event->ignore();
        return;
    }
    draggedDuringPress_ = true;
    layer_.updateSelection(mapToSource(event->position()));
    update();
    emit selectionChanged();
    event->accept();
}

void OcrImagePane::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && layer_.isSelecting()) {
        const auto [lo, hi] = layer_.normalizedSelectionRange();
        layer_.endSelection();
        if (!draggedDuringPress_ && lo >= 0 && lo == hi) {
            layer_.clearSelection();
            update();
            emit selectionChanged();
            emit positionClicked(lo);
        }
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void OcrImagePane::contextMenuEvent(QContextMenuEvent* event) {
    if (selectedText().isEmpty()) {
        event->ignore();
        return;
    }
    QMenu menu(this);
    QAction* copyAct = menu.addAction(QStringLiteral("复制"));
    connect(copyAct, &QAction::triggered, this, &OcrImagePane::copyRequested);
    menu.exec(event->globalPos());
    event->accept();
}

void OcrSplitWindow::onImageSelectionChanged() {
    if (syncingLink_) return;
    syncingLink_ = true;
    const auto [lo, hi] = imagePane_->textLayer().normalizedSelectionRange();
    const auto selectedCell = [lo, hi](int cell) { return lo >= 0 && lo <= cell && cell <= hi; };
    const auto first = std::ranges::find_if(editorOffsetToCell_, selectedCell);
    if (first != editorOffsetToCell_.end()) {
        const auto last = std::find_if(editorOffsetToCell_.rbegin(), editorOffsetToCell_.rend(), selectedCell);
        linkedEditorSpan_ = {static_cast<int>(first - editorOffsetToCell_.begin()),
                             static_cast<int>(last.base() - editorOffsetToCell_.begin())};
        copyButton_->setText(QStringLiteral("复制所选"));
    } else {
        linkedEditorSpan_ = {-1, -1};
        copyButton_->setText(editor_->textCursor().hasSelection() ? QStringLiteral("复制所选") : QStringLiteral("复制文本"));
    }
    applyEditorExtraSelections();
    syncingLink_ = false;
}

void OcrSplitWindow::onEditorCursorOrSelectionChanged() {
    if (syncingLink_) return;
    syncingLink_ = true;
    imagePane_->clearSelection(false);
    linkedEditorSpan_ = {-1, -1};

    const QTextCursor cur = editor_->textCursor();
    std::vector<int> hl;
    if (cur.hasSelection()) {
        const int s = std::max(0, cur.selectionStart());
        const int e = std::min(static_cast<int>(editorOffsetToCell_.size()), cur.selectionEnd());
        for (int pos = s; pos < e; ++pos) {
            const int cell = editorOffsetToCell_[static_cast<std::size_t>(pos)];
            if (cell >= 0) hl.push_back(cell);
        }
        copyButton_->setText(QStringLiteral("复制所选"));
    } else {
        const int pos = cur.position();
        if (pos >= 0 && static_cast<std::size_t>(pos) < editorOffsetToCell_.size()) {
            const int cell = editorOffsetToCell_[static_cast<std::size_t>(pos)];
            if (cell >= 0) hl.push_back(cell);
        }
        copyButton_->setText(QStringLiteral("复制文本"));
    }
    imagePane_->setHighlightIndices(highlightSelection_ ? std::move(hl) : std::vector<int>{});
    applyEditorExtraSelections();
    syncingLink_ = false;
}

void OcrSplitWindow::openFindBar() {
    findBar_->show();
    findInput_->setFocus();
    findInput_->selectAll();
    if (!findInput_->text().isEmpty()) findMatches(findInput_->text(), false);
}

void OcrSplitWindow::closeFindBar() {
    findBar_->hide();
    findSpans_.clear();
    activeFindIdx_ = -1;
    applyEditorExtraSelections();
}

int OcrSplitWindow::findMatches(const QString& query, bool stepBackward) {
    findSpans_.clear();
    const QString text = editor_->toPlainText();
    if (!query.isEmpty() && !text.isEmpty()) {
        int from = 0;
        while ((from = text.indexOf(query, from, Qt::CaseInsensitive)) >= 0) {
            findSpans_.emplace_back(from, from + query.size());
            from += query.size();
        }
    }
    if (findSpans_.empty()) {
        activeFindIdx_ = -1;
        findCountLabel_->setText(QStringLiteral("0/0"));
        applyEditorExtraSelections();
        return 0;
    }
    if (activeFindIdx_ < 0 || activeFindIdx_ >= static_cast<int>(findSpans_.size())) {
        activeFindIdx_ = 0;
    } else if (stepBackward) {
        activeFindIdx_ = (activeFindIdx_ - 1 + static_cast<int>(findSpans_.size())) % static_cast<int>(findSpans_.size());
    } else {
        activeFindIdx_ = (activeFindIdx_ + 1) % static_cast<int>(findSpans_.size());
    }

    findCountLabel_->setText(QStringLiteral("%1/%2").arg(activeFindIdx_ + 1).arg(findSpans_.size()));
    const auto [s, e] = findSpans_[static_cast<std::size_t>(activeFindIdx_)];
    const bool prevSync = syncingLink_;
    syncingLink_ = true;
    QTextCursor c = editor_->textCursor();
    c.setPosition(s);
    c.setPosition(e, QTextCursor::KeepAnchor);
    editor_->setTextCursor(c);
    syncingLink_ = prevSync;
    applyEditorExtraSelections();
    return static_cast<int>(findSpans_.size());
}

void OcrSplitWindow::applyEditorExtraSelections() {
    QList<QTextEdit::ExtraSelection> extras;
    const int maxDocPos = std::max(0, editor_->document()->characterCount() - 1);
    if (highlightSelection_ && linkedEditorSpan_.first >= 0 && linkedEditorSpan_.second > linkedEditorSpan_.first) {
        QTextEdit::ExtraSelection es;
        es.cursor = editor_->textCursor();
        es.cursor.setPosition(std::min(linkedEditorSpan_.first, maxDocPos));
        es.cursor.setPosition(std::min(linkedEditorSpan_.second, maxDocPos), QTextCursor::KeepAnchor);
        es.format.setBackground(QColor(22, 119, 255, 64));
        extras.push_back(es);
    }
    for (std::size_t i = 0; i < findSpans_.size(); ++i) {
        QTextEdit::ExtraSelection es;
        es.cursor = editor_->textCursor();
        es.cursor.setPosition(std::min(findSpans_[i].first, maxDocPos));
        es.cursor.setPosition(std::min(findSpans_[i].second, maxDocPos), QTextCursor::KeepAnchor);
        es.format.setBackground(static_cast<int>(i) == activeFindIdx_
                                    ? QColor(250, 204, 21, 180)
                                    : QColor(254, 240, 138, 130));
        extras.push_back(es);
    }
    editor_->setExtraSelections(extras);
}

void OcrSplitWindow::showReferenceBanner(const QString& payload, bool isQrCode) {
    activeReferencePayload_ = payload;
    referenceLabel_->setText((isQrCode ? QStringLiteral("二维码：") : QStringLiteral("链接：")) + payload);
    referenceCard_->show();
}

QString OcrSplitWindow::copyActiveText() {
    QString out;
    if (!sourcePane_->isHidden() && imagePane_->textLayer().hasSelection()) {
        out = ocr_text::formatOcrClipboardText(imagePane_->selectedText(), layoutMode_, punctuationMode_, removeSpaces_);
    }
    if (out.isEmpty() && editor_->textCursor().hasSelection()) {
        out = editor_->textCursor().selectedText().replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    }
    const bool selected = !out.isEmpty();
    if (!selected) out = editor_->toPlainText();
    if (!out.isEmpty()) {
        auto* clipboard = QApplication::clipboard();
        if (!clipboard) return {};
        clipboard->setText(out);
        if (clipboard->text() != out) {
            statusLabel_->setText(QStringLiteral("复制失败"));
            return {};
        }
        emit textCopied(out);
        if (confirmationFlag_ == 4 && closeSourceCheck_->isChecked()) emit closeSourcePinRequested();
        if (!confirmationClosing_ && (selected ? closeAfterSelection_ : closeAfterAll_)) {
            copiedBeforeClosing_ = true;
            close();
        }
    }
    return out;
}

void OcrSplitWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && !findBar_->isHidden()) {
        closeFindBar();
        event->accept();
        return;
    }
    if (event->modifiers().testFlag(Qt::ControlModifier) && event->key() == Qt::Key_F) {
        openFindBar();
        event->accept();
        return;
    }
    GlassDialog::keyPressEvent(event);
}

}  // namespace swooframe::ui
