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

namespace swooframe::ui {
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
    QPixmap pixmap(20, 20);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(1.5, 1);
    const QColor foreground(QStringLiteral("#242424"));
    p.setPen(QPen(foreground, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const bool strip = kind == QStringLiteral("crop_horizontal") || kind == QStringLiteral("crop_vertical");
    const bool flip = kind == QStringLiteral("flip_horizontal") || kind == QStringLiteral("flip_vertical");
    if (kind == QStringLiteral("crop_horizontal") || kind == QStringLiteral("flip_vertical")) {
        p.translate(9, 9);
        p.rotate(90);
        p.translate(-9, -9);
    }
    if (strip) {
        p.drawRect(QRectF(2.5, 3.5, 13, 11));
        for (const qreal x : {6.5, 11.5}) p.drawLine(QPointF(x, 4), QPointF(x, 14));
    } else if (flip) {
        p.drawLine(QPointF(9, 2), QPointF(9, 16));
        p.drawPolygon(QPolygonF{{3, 5}, {3, 13}, {6, 9}});
        p.drawPolygon(QPolygonF{{15, 5}, {15, 13}, {12, 9}});
    } else if (kind == QStringLiteral("rotate_cw") || kind == QStringLiteral("rotate_ccw") || kind == QStringLiteral("reset")) {
        if (kind == QStringLiteral("rotate_ccw")) {
            p.translate(18, 0);
            p.scale(-1, 1);
        }
        p.drawArc(QRectF(3.5, 3.5, 11, 11), 5 * 16, 300 * 16);
        p.drawPolyline(QPolygonF{{14.5, 10}, {14.5, 5}, {10, 5}});
    } else if (kind == QStringLiteral("resize")) {
        p.drawPolyline(QPolygonF{{3, 8}, {3, 3}, {8, 3}});
        p.drawPolyline(QPolygonF{{10, 15}, {15, 15}, {15, 10}});
        p.drawLine(QPointF(3, 3), QPointF(15, 15));
    } else if (kind == QStringLiteral("padding")) {
        p.drawRect(QRectF(2.5, 2.5, 13, 13));
        p.drawRect(QRectF(6.5, 6.5, 5, 5));
    } else {
        paintCaptureActionVectorIcon(p, kind, foreground, true);
    }
    p.end();
    return QIcon(pixmap);
}

QPushButton* iconTool(const QString& kind, const QString& caption, QWidget* parent) {
    auto* button = new QPushButton(toolIcon(kind), QString{}, parent);
    button->setToolTip(caption);
    button->setAccessibleName(caption);
    button->setAutoDefault(false);
    button->setIconSize(QSize(20, 20));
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
    hStripBtn_->setToolTip(QStringLiteral("拖拽框选一段水平区域，抽掉中间横条并上下无缝拼合"));
    vStripBtn_->setToolTip(QStringLiteral("拖拽框选一段垂直区域，抽掉中间纵条并左右无缝拼合"));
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
    undoButton_->setToolTip(QStringLiteral("撤销上一次图像编辑 (Ctrl+Z)"));
    redoButton_->setToolTip(QStringLiteral("重做图像编辑 (Ctrl+Y)"));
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
    auto* dialog = new ImageEditPaddingDialog(currentImage().size(), settings_, this, settingsStore_);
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

}  // namespace swooframe::ui
