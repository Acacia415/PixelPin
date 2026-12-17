#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <algorithm>
#include <functional>
#include <utility>

#include <QFontMetricsF>
#include <QGraphicsDropShadowEffect>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QTextDocument>
#include <QtMath>

#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

namespace swooframe::ui {
namespace {

using namespace contracts;

QColor color(RgbaColor rgba) { return {rgba.r, rgba.g, rgba.b, rgba.a}; }

QFont textFont(const AnnotationStyle& style, double scale) {
    QFont font(QString::fromStdString(style.fontFamily));
    font.setPixelSize(std::max(8, qRound(style.fontSize * scale)));
    font.setWeight(style.textBold ? QFont::DemiBold : QFont::Normal);
    font.setItalic(style.textItalic);
    return font;
}

QString rgbaCss(const QColor& color) {
    return QStringLiteral("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alpha());
}

class AnnotationTextEdit final : public QPlainTextEdit {
public:
    AnnotationTextEdit(QWidget* parent, QRect content, std::function<void(bool)> finish)
        : QPlainTextEdit(parent), content_(content), finish_(std::move(finish)) {
        setObjectName(QStringLiteral("inlineAnnotationTextEditor"));
        setFrameShape(QFrame::NoFrame);
        setAttribute(Qt::WA_TranslucentBackground);
        setAutoFillBackground(false);
        viewport()->setAutoFillBackground(false);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        document()->setDocumentMargin(2);
        connect(this, &QPlainTextEdit::textChanged, this, &AnnotationTextEdit::fitText);
    }

    void applyStyle(const AnnotationStyle& style, double scale) {
        const auto font = textFont(style, scale);
        auto family = font.family();
        for (const auto ch : {u'"', u';', u'\\', u'\n', u'\r'}) family.remove(ch);
        const auto foreground = color(style.strokeColor);
        const auto background = style.textBackground ? rgbaCss(color(style.textBackgroundColor))
                                                     : QStringLiteral("transparent");
        setStyleSheet(QStringLiteral(
            "QPlainTextEdit#inlineAnnotationTextEditor { background: %1; color: %2; border: 1px dashed #3388ff;"
            " border-radius: 4px; padding: 2px 5px; selection-background-color: rgba(51, 136, 255, 96);"
            " font-family: \"%3\"; font-size: %4px; font-weight: %5; font-style: %6; }")
            .arg(background, rgbaCss(foreground), family).arg(font.pixelSize()).arg(style.textBold ? 600 : 400)
            .arg(style.textItalic ? QStringLiteral("italic") : QStringLiteral("normal")));
        setFont(font);
        document()->setDefaultFont(font);
        auto* halo = qobject_cast<QGraphicsDropShadowEffect*>(viewport()->graphicsEffect());
        if (style.featheredOutline && QGuiApplication::platformName() != QStringLiteral("offscreen")) {
            if (!halo) {
                halo = new QGraphicsDropShadowEffect(viewport());
                viewport()->setGraphicsEffect(halo);
            }
            auto outline = color(style.outlineColor);
            if (foreground.lightnessF() > 0.86 && outline.lightnessF() > 0.85) outline = QColor(24, 24, 27);
            outline.setAlpha(215);
            halo->setBlurRadius(std::clamp(font.pixelSize() * 0.20, 3.5, 6.5));
            halo->setOffset(0, 0);
            halo->setColor(outline);
            halo->setEnabled(true);
        } else if (halo) {
            halo->setEnabled(false);
        }
        fitText();
    }

    void place(QPoint target) {
        move(std::clamp(target.x(), content_.left(), std::max(content_.left(), content_.right() - width())),
             std::clamp(target.y(), content_.top(), std::max(content_.top(), content_.bottom() - height())));
        fitText();
    }

protected:
    void keyPressEvent(QKeyEvent* event) override {
        const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
        if (event->key() == Qt::Key_Escape || (enter && !event->modifiers().testFlag(Qt::ShiftModifier))) {
            event->accept();
            finish_(enter);
            return;
        }
        QPlainTextEdit::keyPressEvent(event);
    }

private:
    void fitText() {
        const auto text = toPlainText();
        const auto lines = (text.isEmpty() ? QStringLiteral("输入文字") : text).split(u'\n');
        const QFontMetricsF metrics(font());
        qreal width = 0;
        for (const auto& line : lines) width = std::max(width, metrics.horizontalAdvance(line));
        const auto maxWidth = std::max(80, content_.right() - std::max(x(), content_.left()));
        const auto maxHeight = std::max(36, content_.bottom() - std::max(y(), content_.top()));
        setFixedSize(std::clamp(qRound(width + 26), std::min(96, maxWidth), maxWidth),
                     std::clamp(qRound(lines.size() * metrics.height() + 12), 28, maxHeight));
    }

    QRect content_;
    std::function<void(bool)> finish_;
};

void configureTextPrimitive(AnnotationPrimitive& text, const AnnotationStyle& style,
                            const PixelPoint& anchor, int wrapMode, int availableWidth) {
    text.style = style;
    text.style.filled = false;
    text.textWrapMode = wrapMode;
    text.textWrapWidth = (wrapMode == 3 || wrapMode == 4) ? availableWidth : 0;
    const QFontMetricsF metrics(textFont(style, 1));
    const auto lines = QString::fromStdString(text.text).split(u'\n');
    qreal width = 0;
    int32_t lineCount = 0;
    for (const auto& line : lines) {
        const auto extent = metrics.horizontalAdvance(line);
        width = std::max(width, extent);
        lineCount += text.textWrapWidth > 0 ? std::max(1, qCeil(extent / text.textWrapWidth)) : 1;
    }
    if (text.textWrapWidth > 0) width = std::min(width, double(text.textWrapWidth));
    text.bounds = {anchor.x, anchor.y, std::max(1, qCeil(width)), std::max(1, qCeil(lineCount * metrics.height()))};
}

}  // namespace

void OverlayCanvasBridge::setPinTextEditorMapping(const QTransform& transform, const QRect& content) {
    pinTextEditorTransform_ = transform;
    pinTextEditorContent_ = content;
}

void OverlayCanvasBridge::openInlineTextEditor(
    PixelPoint canvasPoint, const PixelRect& selection, QWidget* host, std::optional<uint64_t> editing) {
    cancelInlineTextEditor();
    textCanvasAnchor_ = canvasPoint;
    editingTextId_ = editing;
    const auto origin = documentOrigin(selection);
    const PixelPoint world{origin.x + canvasPoint.x, origin.y + canvasPoint.y};
    const auto* screen = qobject_cast<const OverlayScreenWidget*>(host);
    auto content = host ? host->rect().adjusted(4, 4, -4, -4) : QRect(0, 0, 420, 320);
    QPoint local(world.x, world.y);
    auto right = selection.right();
    textEditorScale_ = 1;
    if (screen) {
        const auto& display = screen->displayGeometry();
        const auto position = display.physicalToLocal(world);
        local = {qRound(position.x), qRound(position.y)};
        textEditorScale_ = 1 / std::max(0.1, display.dpr);
        if (!settings_.mark_limit_to_selection && screen->session()) right = screen->session()->virtualBounds().right();
    } else if (pinTextEditorContent_.isValid()) {
        local = pinTextEditorTransform_.map(QPoint(canvasPoint.x, canvasPoint.y));
        textEditorScale_ = std::max(0.1, pinTextEditorTransform_.m22());
        content = pinTextEditorContent_.adjusted(1, 1, -1, -1);
    }
    textAvailableWidth_ = std::max(16, right - world.x - 4);

    const QPointer<OverlayCanvasBridge> canvas(this);
    auto* editor = new AnnotationTextEdit(host, content, [canvas, selection](bool save) {
        if (!canvas) return;
        if (save) canvas->commitInlineTextEditor(selection);
        else { canvas->cancelInlineTextEditor(); emit canvas->canvasChanged(); }
    });
    textEditor_ = editor;
    updateInlineTextAppearance();
    if (editing) {
        if (const auto* item = engine_->findById(*editing)) {
            editor->setPlainText(QString::fromStdString(item->text));
            editor->selectAll();
        }
    }
    editor->place(local);
    if (host) {
        editor->show();
        editor->raise();
        editor->setFocus();
    }
    emit canvasChanged();
}

void OverlayCanvasBridge::updateInlineTextAppearance() {
    if (textEditor_) static_cast<AnnotationTextEdit*>(textEditor_.data())->applyStyle(uiStyle_.coreStyle, textEditorScale_);
}

bool OverlayCanvasBridge::commitInlineTextEditor(const PixelRect&) {
    if (!textEditor_) return false;
    const auto text = textEditor_->toPlainText();
    const auto trimmed = text.trimmed();
    const auto editedId = editingTextId_;
    cancelInlineTextEditor();
    bool changed = false;
    if (editedId) {
        if (const auto* original = engine_->findById(*editedId)) {
            auto item = *original;
            if (item.kind == AnnotationKind::Arrow) {
                item.text = trimmed.toStdString();
                changed = engine_->updatePrimitive(*editedId, item);
            } else if (trimmed.isEmpty()) {
                changed = engine_->removePrimitive(*editedId);
                focusedId_.reset();
            } else {
                item.text = text.toStdString();
                configureTextPrimitive(item, uiStyle_.coreStyle, textCanvasAnchor_, settings_.text_auto_line_wrap,
                                       textAvailableWidth_);
                changed = engine_->updatePrimitive(*editedId, item);
            }
        }
    } else if (!trimmed.isEmpty()) {
        AnnotationPrimitive item;
        item.kind = AnnotationKind::FeatheredText;
        item.text = text.toStdString();
        configureTextPrimitive(item, uiStyle_.coreStyle, textCanvasAnchor_, settings_.text_auto_line_wrap,
                               textAvailableWidth_);
        const auto id = engine_->addPrimitive(item);
        changed = id != 0;
        focusedId_ = changed && settings_.mark_secondary_editing != 2 ? std::optional(id) : std::nullopt;
    }
    emit canvasChanged();
    return changed;
}

void OverlayCanvasBridge::cancelInlineTextEditor() {
    editingTextId_.reset();
    if (!textEditor_) return;
    auto* editor = textEditor_.data();
    textEditor_.clear();
    editor->hide();
    editor->deleteLater();
}

}  // namespace swooframe::ui
