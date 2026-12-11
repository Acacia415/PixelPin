#include "ui/workflows/image_edit_window.hpp"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSizeGrip>
#include <QVBoxLayout>
#include <QWindow>

#include "ui/toolbar/vector_icon_atlas.hpp"
#include "ui/workflows/image_edit_controls.hpp"

namespace pixelpin::ui {
namespace {

class EditTitleBar final : public QWidget {
public:
    explicit EditTitleBar(QWidget* parent) : QWidget(parent) {}

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && window()->windowHandle())
            window()->windowHandle()->startSystemMove();
        QWidget::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return;
        if (window()->isMaximized()) window()->showNormal();
        else window()->showMaximized();
        event->accept();
    }
};

QIcon toolIcon(const QString& kind) {
    if (kind == QStringLiteral("undo") || kind == QStringLiteral("redo") || kind == QStringLiteral("pin"))
        return QIcon(renderCaptureActionPixmap(kind, 18));
    QPixmap pixmap(18, 18);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(QStringLiteral("#343941")), 1.45, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    if (kind == QStringLiteral("crop_horizontal") || kind == QStringLiteral("crop_vertical")) {
        if (kind == QStringLiteral("crop_vertical")) {
            p.translate(18, 0);
            p.rotate(90);
        }
        p.drawRoundedRect(QRectF(2.5, 3.0, 13.0, 12.0), 1.5, 1.5);
        p.drawLine(QPointF(3, 7), QPointF(15, 7));
        p.drawLine(QPointF(3, 11), QPointF(15, 11));
    } else if (kind == QStringLiteral("rotate_cw") || kind == QStringLiteral("rotate_ccw") || kind == QStringLiteral("reset")) {
        if (kind != QStringLiteral("rotate_cw")) {
            p.translate(18, 0);
            p.scale(-1, 1);
        }
        p.drawArc(QRectF(3.2, 3.5, 11.6, 11.6), 30 * 16, 290 * 16);
        p.drawPolyline(QPolygonF{QPointF(14.5, 3.1), QPointF(14.8, 7.0), QPointF(10.8, 7.0)});
    } else if (kind == QStringLiteral("flip_horizontal") || kind == QStringLiteral("flip_vertical")) {
        if (kind == QStringLiteral("flip_vertical")) {
            p.translate(18, 0);
            p.rotate(90);
        }
        p.drawLine(QPointF(9, 2.5), QPointF(9, 15.5));
        p.drawPolygon(QPolygonF{QPointF(2.8, 13.5), QPointF(6.5, 5), QPointF(6.5, 13.5)});
        p.drawPolygon(QPolygonF{QPointF(15.2, 13.5), QPointF(11.5, 5), QPointF(11.5, 13.5)});
    } else if (kind == QStringLiteral("resize")) {
        p.drawRect(QRectF(3, 3, 12, 12));
        p.drawLine(QPointF(5, 13), QPointF(13, 5));
        p.drawPolyline(QPolygonF{QPointF(9.5, 5), QPointF(13, 5), QPointF(13, 8.5)});
    } else if (kind == QStringLiteral("padding")) {
        p.drawRect(QRectF(2.8, 2.8, 12.4, 12.4));
        p.drawRect(QRectF(5.5, 5.5, 7, 7));
    }
    return QIcon(pixmap);
}

QPushButton* iconTool(const QString& kind, const QString& caption, QWidget* parent) {
    auto* button = new QPushButton(toolIcon(kind), QString{}, parent);
    button->setToolTip(caption);
    button->setAccessibleName(caption);
    button->setAutoDefault(false);
    button->setFixedSize(30, 28);
    button->setIconSize(QSize(17, 17));
    return button;
}

}  // namespace

void ImageEditWindow::buildEditorLayout(const QImage& initial) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);
    root->setSpacing(0);
    const auto divider = [this, root]() {
        auto* line = new QFrame(this);
        line->setFixedHeight(1);
        line->setStyleSheet(QStringLiteral("background:#e5e6eb;"));
        root->addWidget(line);
    };

    auto* titleBar = new EditTitleBar(this);
    auto* titleRow = new QHBoxLayout(titleBar);
    titleRow->setContentsMargins(14, 8, 8, 8);
    titleRow->setSpacing(8);
    auto* title = new QLabel(windowTitle(), titleBar);
    title->setStyleSheet(QStringLiteral("font-size:14px;font-weight:600;color:#1f2329;"));
    titleRow->addWidget(title);
    titleRow->addSpacing(12);
    hStripBtn_ = iconTool(QStringLiteral("crop_horizontal"), QStringLiteral("横向条带裁切"), titleBar);
    vStripBtn_ = iconTool(QStringLiteral("crop_vertical"), QStringLiteral("纵向条带裁切"), titleBar);
    hStripBtn_->setCheckable(true);
    vStripBtn_->setCheckable(true);
    hStripBtn_->setChecked(true);
    auto* modes = new QButtonGroup(this);
    modes->addButton(hStripBtn_, static_cast<int>(StripDeleteMode::Horizontal));
    modes->addButton(vStripBtn_, static_cast<int>(StripDeleteMode::Vertical));
    connect(modes, &QButtonGroup::idClicked, this, [this](int mode) { setStripMode(static_cast<StripDeleteMode>(mode)); });
    titleRow->addWidget(hStripBtn_);
    titleRow->addWidget(vStripBtn_);
    undoButton_ = iconTool(QStringLiteral("undo"), QStringLiteral("撤销"), titleBar);
    redoButton_ = iconTool(QStringLiteral("redo"), QStringLiteral("重做"), titleBar);
    resetButton_ = iconTool(QStringLiteral("reset"), QStringLiteral("还原原图"), titleBar);
    connect(undoButton_, &QPushButton::clicked, this, &ImageEditWindow::undo);
    connect(redoButton_, &QPushButton::clicked, this, &ImageEditWindow::redo);
    connect(resetButton_, &QPushButton::clicked, this, &ImageEditWindow::resetToOriginal);
    for (auto* button : {undoButton_, redoButton_, resetButton_}) titleRow->addWidget(button);
    titleRow->addStretch();
    auto* topmost = iconTool(QStringLiteral("pin"), QStringLiteral("置顶"), titleBar);
    topmost->setObjectName(QStringLiteral("editorTopmost"));
    topmost->setCheckable(true);
    topmost->setChecked(true);
    connect(topmost, &QPushButton::toggled, this, [this](bool enabled) {
        const bool shown = isVisible();
        setWindowFlag(Qt::WindowStaysOnTopHint, enabled);
        if (shown) show();
    });
    titleRow->addWidget(topmost);
    const auto chromeButton = [titleBar, titleRow](const QString& text, const QString& tooltip) {
        auto* button = new QPushButton(text, titleBar);
        button->setToolTip(tooltip);
        button->setAutoDefault(false);
        button->setFixedWidth(30);
        titleRow->addWidget(button);
        return button;
    };
    connect(chromeButton(QStringLiteral("−"), QStringLiteral("最小化")), &QPushButton::clicked, this, &QWidget::showMinimized);
    connect(chromeButton(QStringLiteral("□"), QStringLiteral("最大化/还原")), &QPushButton::clicked, this, [this]() {
        if (isMaximized()) showNormal();
        else showMaximized();
    });
    connect(chromeButton(QStringLiteral("×"), QStringLiteral("关闭 (Ctrl+W)")), &QPushButton::clicked, this, &QWidget::close);
    root->addWidget(titleBar);
    divider();

    auto* transforms = new QHBoxLayout;
    transforms->setContentsMargins(14, 5, 14, 5);
    const auto transformButton = [this, transforms](const QString& key, const QString& caption, auto callback) {
        auto* button = iconTool(key, caption, this);
        button->setObjectName(QStringLiteral("editor_") + key);
        connect(button, &QPushButton::clicked, this, std::move(callback));
        transforms->addWidget(button);
    };
    transformButton(QStringLiteral("resize"), QStringLiteral("调整尺寸"), [this]() { openResizeDialog(); });
    transformButton(QStringLiteral("rotate_cw"), QStringLiteral("右转 90°"), [this]() { rotate90(true); });
    transformButton(QStringLiteral("rotate_ccw"), QStringLiteral("左转 90°"), [this]() { rotate90(false); });
    transformButton(QStringLiteral("flip_horizontal"), QStringLiteral("水平翻转"), [this]() { flipImage(true); });
    transformButton(QStringLiteral("flip_vertical"), QStringLiteral("垂直翻转"), [this]() { flipImage(false); });
    transformButton(QStringLiteral("padding"), QStringLiteral("扩边"), [this]() { openPaddingDialog(); });
    transforms->addStretch();
    root->addLayout(transforms);

    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setAlignment(Qt::AlignCenter);
    canvas_ = new StripEditCanvas(initial, scroll);
    scroll->setWidget(canvas_);
    root->addWidget(scroll, 1);
    connect(canvas_, &StripEditCanvas::stripCropRequested, this, [this](const QRectF& band, StripDeleteMode mode) {
        const QImage cropped = applyImageStripDelete(canvas_->image(), band, mode);
        if (!cropped.isNull() && cropped.size() != canvas_->image().size()) commitEditedImage(cropped);
    });
    connect(canvas_, &StripEditCanvas::zoomStepRequested, this, &ImageEditWindow::stepZoom);

    divider();
    auto* status = new QWidget(this);
    status->setObjectName(QStringLiteral("imageEditStatusBar"));
    auto* footer = new QHBoxLayout(status);
    footer->setSpacing(6);
    footer->setContentsMargins(14, 8, 8, 8);
    statusLabel_ = new QLabel(status);
    statusLabel_->setStyleSheet(QStringLiteral("font-size:12px;color:#4e5969;font-weight:600;"));
    footer->addWidget(statusLabel_);
    auto* zoomOut = new QPushButton(QStringLiteral("−"), status);
    zoomOut->setFixedWidth(26);
    zoomOut->setAutoDefault(false);
    connect(zoomOut, &QPushButton::clicked, this, [this]() { stepZoom(-1); });
    footer->addWidget(zoomOut);
    zoomLabel_ = new QLabel(status);
    zoomLabel_->setAlignment(Qt::AlignCenter);
    zoomLabel_->setStyleSheet(QStringLiteral("font-size:12px;color:#646a73;min-width:42px;"));
    footer->addWidget(zoomLabel_);
    auto* zoomIn = new QPushButton(QStringLiteral("+"), status);
    zoomIn->setFixedWidth(26);
    zoomIn->setAutoDefault(false);
    connect(zoomIn, &QPushButton::clicked, this, [this]() { stepZoom(1); });
    footer->addWidget(zoomIn);
    footer->addStretch();
    for (const auto& [key, titleText] : {
        std::pair{QStringLiteral("pin"), QStringLiteral("贴图")},
        std::pair{QStringLiteral("ocr"), QStringLiteral("文字识别")},
        std::pair{QStringLiteral("ocr_doc"), QStringLiteral("文档识别")},
        std::pair{QStringLiteral("ocr_table"), QStringLiteral("表格识别")},
        std::pair{QStringLiteral("translate"), QStringLiteral("翻译")},
        std::pair{QStringLiteral("print"), QStringLiteral("打印")},
        std::pair{QStringLiteral("quick_save"), QStringLiteral("快速保存")},
        std::pair{QStringLiteral("save"), QStringLiteral("保存")},
        std::pair{QStringLiteral("copy"), QStringLiteral("复制并关闭")}
    }) {
        auto* button = new QPushButton(titleText, status);
        button->setAutoDefault(false);
        button->setObjectName(key == QStringLiteral("copy") ? QStringLiteral("primary") : QStringLiteral("editor_") + key);
        connect(button, &QPushButton::clicked, this, [this, key]() { triggerEditorAction(key); });
        footer->addWidget(button);
    }
    footer->addWidget(new QSizeGrip(status));
    root->addWidget(status);
}

void ImageEditWindow::openResizeDialog() {
    auto* dialog = new ImageEditResizeDialog(currentImage().size(), settings_, this);
    connect(dialog, &QDialog::accepted, this, [this, dialog]() { resizeCanvasImage(dialog->outputSize().width(), dialog->outputSize().height()); });
    connect(dialog, &QDialog::finished, dialog, &QObject::deleteLater);
    dialog->open();
}

void ImageEditWindow::openPaddingDialog() {
    auto* dialog = new ImageEditPaddingDialog(currentImage().size(), settings_, this);
    connect(dialog, &QDialog::accepted, this, [this, dialog]() { expandCanvasPadding(dialog->margins(), dialog->color()); });
    connect(dialog, &QDialog::finished, dialog, &QObject::deleteLater);
    dialog->open();
}

void ImageEditWindow::stepZoom(int direction) {
    if (direction == 0) return;
    canvas_->setZoom(canvas_->zoom() * (direction > 0 ? 1.2 : 1.0 / 1.2));
    syncUiFromHistory();
}

void ImageEditWindow::triggerEditorAction(const QString& key) {
    if (key == QStringLiteral("copy")) { copyAndClose(); return; }
    if (key == QStringLiteral("print")) { openInteractivePrintDialog(); return; }
    if (key == QStringLiteral("save")) { openSaveDialog(); return; }
    emit actionCommitted(currentImageBuffer(), key);
    if (key == QStringLiteral("pin")) close();
}

}  // namespace pixelpin::ui
