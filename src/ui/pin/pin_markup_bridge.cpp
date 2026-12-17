#include "ui/pin/pin_markup_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <QApplication>
#include <QPainter>
#include <QScreen>
#include <utility>
#include <QVBoxLayout>

#include "ui/pin/pin_viewport_transform.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/pin/pin_window_chrome.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

namespace swooframe::ui {

namespace {

contracts::PixelPoint toSourcePixel(const QPointF& sourcePt, const QSize& sourceSize) noexcept {
    const int maxX = std::max(0, sourceSize.width() - 1);
    const int maxY = std::max(0, sourceSize.height() - 1);
    return {
        std::clamp(static_cast<int32_t>(std::lround(sourcePt.x())), 0, maxX),
        std::clamp(static_cast<int32_t>(std::lround(sourcePt.y())), 0, maxY)};
}

contracts::PixelRect fullSourceRect(const QSize& sourceSize) noexcept {
    return {0, 0, std::max(1, sourceSize.width()), std::max(1, sourceSize.height())};
}

}  // namespace

PinMarkupFloatingBar::PinMarkupFloatingBar(const contracts::SettingsData& settings, QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint) {
    setObjectName(QStringLiteral("pinMarkupFloatingBar"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSizeConstraint(QLayout::SetFixedSize);

    toolbar_ = new CaptureMainToolbar(
        this, settings.toolbar_icon_size, CaptureMainToolbar::Mode::PinMarkup,
        QString::fromStdString(settings.glass_effect));
    toolbar_->setVisibleToolSlots(QString::fromStdString(settings.mark_toolbar_buttons));
    layout->addWidget(toolbar_);
}

PinMarkupBridge::PinMarkupBridge(
    PinWindow* ownerPin,
    const contracts::SettingsData& settings,
    contracts::IAnnotationEngine* externalEngine)
    : QObject(ownerPin),
      pin_(ownerPin),
      settings_(settings),
      canvas_(externalEngine, settings, this) {
    connect(&canvas_, &OverlayCanvasBridge::canvasChanged, this, [this]() {
        if (pin_ && canvas_.isAutoMosaicActive()) {
            const auto image = pin_->transformedImage();
            canvas_.refreshAutoMosaic(image, {0, 0, image.width(), image.height()});
        }
        if (!floatingBar_.isNull()) {
            floatingBar_->toolbar()->syncAnnotationState(
                canvas_.activeToolSlot(), canvas_.uiStyle(), canvas_.canUndo());
            syncToolbarPlacement();
        }
        emit markupChanged();
    });
    connect(&canvas_, &OverlayCanvasBridge::styleSyncedFromFocus, this, [this](const ToolbarUiStyle&) {
        if (!floatingBar_.isNull()) {
            floatingBar_->toolbar()->syncAnnotationState(
                canvas_.activeToolSlot(), canvas_.uiStyle(), canvas_.canUndo());
        }
    });
}

PinMarkupBridge::~PinMarkupBridge() {
    destroyToolbar();
}

void PinMarkupBridge::destroyToolbar() {
    if (auto bar = std::exchange(floatingBar_, {})) {
        bar->hide();
        bar->close();
        if (bar) bar->deleteLater();
    }
}

void PinMarkupBridge::setAnnotationEngine(contracts::IAnnotationEngine* externalEngine) {
    canvas_.setExternalEngine(externalEngine);
}

void PinMarkupBridge::applySettings(const contracts::SettingsData& settings) {
    settings_ = settings;
    canvas_.setSettings(settings_);
    const auto buttons = QString::fromStdString(settings_.mark_toolbar_buttons);
    if (!canvas_.activeToolSlot().isEmpty() && !parseMarkToolbarSlots(buttons).contains(canvas_.activeToolSlot()))
        canvas_.setActiveToolSlot({});
    if (!floatingBar_) return;
    auto* toolbar = floatingBar_->toolbar();
    toolbar->setIconSizeLevel(settings_.toolbar_icon_size);
    toolbar->setGlassEffect(QString::fromStdString(settings_.glass_effect));
    toolbar->setVisibleToolSlots(buttons);
    syncToolbarPlacement();
}

void PinMarkupBridge::ensureToolbarCreated() {
    if (!floatingBar_.isNull()) return;
    auto* bar = new PinMarkupFloatingBar(settings_, nullptr);
    floatingBar_ = bar;
    auto* tb = bar->toolbar();
    tb->syncShortcutHints(pin_->shortcutStore());
    connect(tb, &CaptureMainToolbar::toolSelected, &canvas_, &OverlayCanvasBridge::setActiveToolSlot);
    connect(tb, &CaptureMainToolbar::styleChanged, &canvas_, &OverlayCanvasBridge::setUiStyle);
    connect(tb, &CaptureMainToolbar::undoRequested, &canvas_, &OverlayCanvasBridge::undo);
    connect(tb, &CaptureMainToolbar::clearAnnotationsRequested, &canvas_, &OverlayCanvasBridge::clearAll);
    connect(tb, &CaptureMainToolbar::actionRequested, this, [this](const QString& action) {
        if (!pin_) return;
        if (action == QStringLiteral("save")) pin_->openExportSaveDialog();
        else if (action == QStringLiteral("done")) pin_->setMarkupToolbarVisible(false);
    });
    tb->syncAnnotationState(canvas_.activeToolSlot(), canvas_.uiStyle(), canvas_.canUndo());
}

void PinMarkupBridge::setToolbarVisible(bool visible) {
    if (toolbarOpen_ == visible) return;
    toolbarOpen_ = visible;
    if (!toolbarOpen_) {
        destroyToolbar();
        if (pin_) canvas_.commitInlineTextEditor(fullSourceRect(pin_->transformedImage().size()));
        canvas_.cancelPointerInteraction();
        canvas_.dismissMarkTool();
    } else {
        hideAnnotations_ = false;
        ensureToolbarCreated();
        canvas_.restoreMarkToolbar(true);
        syncToolbarPlacement();
    }
    emit markupChanged();
}

void PinMarkupBridge::syncToolbarPlacement() {
    if (!floatingBar_) return;
    if (!toolbarOpen_ || !pin_ || !pin_->isVisible() || pin_->isThumbnailCollapsed() || pin_->isClickThrough()) {
        floatingBar_->hide();
        return;
    }
    floatingBar_->adjustSize();
    const QRect pinContentGlobal = pin_->globalContentRect();
    QScreen* scr = QApplication::screenAt(pinContentGlobal.center());
    if (!scr) scr = QApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(-10000, -10000, 20000, 20000);
    constexpr int margin = 4;
    constexpr int gap = 6;
    const int width = floatingBar_->width();
    const int height = floatingBar_->height();
    const int x = std::max(avail.left() + margin, std::min(pinContentGlobal.right() + 1 - width, avail.right() - width - margin));
    const int below = pinContentGlobal.bottom() + 1 + gap;
    const int above = pinContentGlobal.top() - gap - height;
    int y = below;
    if (below + height > avail.bottom() - margin) {
        y = above >= avail.top() + margin ? above
            : std::max(avail.top() + margin, std::min(below, avail.bottom() - height - margin));
    }
    floatingBar_->move(x, y);
    applyPinTopmost(*floatingBar_, pin_->isAlwaysOnTop());
    if (!floatingBar_->isVisible()) floatingBar_->show();
    floatingBar_->raise();
}

void PinMarkupBridge::setAnnotationsHidden(bool hidden) {
    if (hideAnnotations_ == hidden) return;
    hideAnnotations_ = hidden;
    emit markupChanged();
}

bool PinMarkupBridge::beginPointerAtSource(
    const QPointF& sourcePt, const QSize& sourceSize, bool altDown, bool shiftDown) {
    if (hideAnnotations_ || sourceSize.isEmpty()) return false;
    if (!toolbarOpen_ && !altDown) return false;
    updateTextEditorMapping();
    return canvas_.beginPointerInteraction(
        toSourcePixel(sourcePt, sourceSize), fullSourceRect(sourceSize), altDown, shiftDown, pin_);
}

void PinMarkupBridge::updatePointerAtSource(
    const QPointF& sourcePt, const QSize& sourceSize, bool shiftDown) {
    if (!canvas_.isAnnotationDragging() || sourceSize.isEmpty()) return;
    canvas_.updatePointerInteraction(toSourcePixel(sourcePt, sourceSize), fullSourceRect(sourceSize), shiftDown);
}

bool PinMarkupBridge::endPointerAtSource(
    const QPointF& sourcePt, const QSize& sourceSize, bool shiftDown) {
    if (!canvas_.isAnnotationDragging() || sourceSize.isEmpty()) return false;
    return canvas_.endPointerInteraction(toSourcePixel(sourcePt, sourceSize), fullSourceRect(sourceSize), shiftDown);
}

bool PinMarkupBridge::handleRightClick(const QSize& sourceSize) {
    if (canvas_.hasInlineTextEditor()) {
        canvas_.cancelInlineTextEditor();
        emit markupChanged();
        return true;
    }
    return canvas_.handleRightClick(fullSourceRect(sourceSize));
}

void PinMarkupBridge::updateTextEditorMapping() {
    const auto origin = pin_->mapSourceToLocal({});
    const auto unit = pin_->mapSourceToLocal(QPointF(1, 1)) - origin;
    canvas_.setPinTextEditorMapping(QTransform(unit.x(), 0, 0, unit.y(), origin.x(), origin.y()), pin_->contentRect());
}

bool PinMarkupBridge::editTextAtSource(const QPointF& sourcePt, const QSize& sourceSize) {
    if (hideAnnotations_ || !toolbarOpen_ || sourceSize.isEmpty()) return false;
    if (canvas_.hasInlineTextEditor()) return true;
    updateTextEditorMapping();
    if (!canvas_.editAnnotationTextAt(toSourcePixel(sourcePt, sourceSize), fullSourceRect(sourceSize), pin_)) return false;
    canvas_.cancelPointerInteraction();
    return true;
}

bool PinMarkupBridge::handleWheel(int delta) {
    if (canvas_.adjustAutoMosaicStrength(delta)) return true;
    return toolbarOpen_ && canvas_.adjustStyleByWheel(delta);
}

bool PinMarkupBridge::handleKeyPress(QKeyEvent* event, const QSize& sourceSize) {
    return canvas_.handleKeyPress(event, fullSourceRect(sourceSize));
}

void PinMarkupBridge::paintMarkup(
    QPainter& painter,
    const QRectF& contentRect,
    const QRectF& visibleSourceRect,
    const QImage& transformedCleanImage) const {
    if (hideAnnotations_ || contentRect.isEmpty() || visibleSourceRect.isEmpty() || transformedCleanImage.isNull()) {
        return;
    }
    painter.save();
    painter.setClipRect(contentRect);
    painter.translate(contentRect.topLeft());
    painter.scale(contentRect.width() / visibleSourceRect.width(),
                  contentRect.height() / visibleSourceRect.height());
    painter.translate(-visibleSourceRect.topLeft());
    const auto scale = std::max(0.6, pin_->devicePixelRatioF() * visibleSourceRect.width() / contentRect.width());
    const auto area = fullSourceRect(transformedCleanImage.size());
    canvas_.paintAnnotations(painter, area, transformedCleanImage);
    canvas_.paintAnnotationGuides(painter, area, scale);
    painter.restore();
}

QImage PinMarkupBridge::composeAnnotatedImage(const QImage& transformedCleanImage) const {
    if (hideAnnotations_ || transformedCleanImage.isNull() || canvas_.engine().primitives().empty()) {
        return transformedCleanImage;
    }
    QImage rgba = transformedCleanImage.convertToFormat(QImage::Format_RGBA8888);
    contracts::ImageBuffer buf(rgba.width(), rgba.height());
    for (int y = 0; y < rgba.height(); ++y) {
        std::memcpy(buf.rowPtr(y), rgba.constScanLine(y), static_cast<std::size_t>(rgba.width()) * 4);
    }
    const contracts::ImageBuffer out = canvas_.composeAnnotatedSelection(buf, fullSourceRect(rgba.size()));
    const QImage view(out.data(), out.width(), out.height(), out.stride(), QImage::Format_RGBA8888);
    return view.copy();
}

}  // namespace swooframe::ui
