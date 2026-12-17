#include "ui/toolbar/mark_toolbar_options.hpp"

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

#include <QApplication>
#include <QDrag>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

#include "ui/foundation/glass_caption_bar.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

namespace swooframe::ui {
namespace {

const auto kSlotMime = QStringLiteral("application/x-swooframe-mark-slot");
const auto kColumnMime = QStringLiteral("application/x-swooframe-mark-column");

const QStringList& knownTools() {
    static const auto tools = parseMarkToolbarSlots(QString::fromLatin1(kDefaultMarkToolbarButtons));
    return tools;
}

QString toolLabel(const QString& slot) {
    static const QStringList labels{
        QStringLiteral("矩形 / 椭圆"), QStringLiteral("画笔 / 荧光笔"), QStringLiteral("箭头 / 直线"),
        QStringLiteral("文字标注"), QStringLiteral("递增序号"), QStringLiteral("马赛克"),
        QStringLiteral("橡皮擦"), QStringLiteral("聚光灯 / 局部放大")};
    return labels.value(knownTools().indexOf(slot));
}

class MarkDragFrame final : public QFrame {
public:
    MarkDragFrame(QWidget* parent, const QString& format, QByteArray value, QWidget* preview = nullptr)
        : QFrame(parent), format_(format), value_(std::move(value)), preview_(preview) {}

    std::function<void()> clicked;

protected:
    void paintEvent(QPaintEvent* event) override {
        QFrame::paintEvent(event);
        if (format_ != kColumnMime) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(resolveWidgetSurfaceTokens(this).iconMuted);
        for (const qreal x : {7.0, 12.0, 17.0})
            for (const qreal y : {7.0, 13.0})
                painter.drawEllipse(QPointF(x, y), 1.35, 1.35);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            press_ = event->position().toPoint();
            event->accept();
        } else {
            QFrame::mousePressEvent(event);
        }
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (!press_ || !(event->buttons() & Qt::LeftButton)) {
            QFrame::mouseMoveEvent(event);
            return;
        }
        event->accept();
        if ((event->position().toPoint() - *press_).manhattanLength() <
            std::max(4, QApplication::startDragDistance() / 2)) return;
        press_.reset();
        auto* drag = new QDrag(this);
        auto* data = new QMimeData;
        data->setData(format_, value_);
        drag->setMimeData(data);
        drag->setPixmap((preview_ ? preview_ : this)->grab());
        drag->exec(Qt::MoveAction);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        const auto press = std::exchange(press_, {});
        if (event->button() == Qt::LeftButton && press && clicked) {
            event->accept();
            clicked();
        } else {
            QFrame::mouseReleaseEvent(event);
        }
    }

private:
    QString format_;
    QByteArray value_;
    QWidget* preview_;
    std::optional<QPoint> press_;
};

MarkDragFrame* toolChip(const QString& slot, QWidget* parent, bool recycled, bool primary, const UiSurfaceTokens& tokens) {
    auto* chip = new MarkDragFrame(parent, kSlotMime, slot.toUtf8());
    chip->setObjectName((recycled ? QStringLiteral("recycleSlot_") : QStringLiteral("activeSlot_")) + slot);
    chip->setFixedSize(recycled ? 52 : 50, recycled ? 44 : 46);
    chip->setCursor(recycled ? Qt::PointingHandCursor : Qt::OpenHandCursor);
    chip->setAccessibleName(toolLabel(slot));
    chip->setToolTip(toolLabel(slot) + (recycled
        ? QStringLiteral("\n点击恢复至工具栏，或直接拖动到上方任意列")
        : QStringLiteral("\n可拖动到其他列合并、拖到右侧 + 号新建独立列，或拖入下方回收区隐藏")));
    const QString border = colorToCssRgba(primary ? tokens.selectedBorder : tokens.controlBorder);
    const QString bg = colorToCssRgba(primary ? tokens.selectedBg : tokens.controlTop);
    chip->setStyleSheet(QStringLiteral("QFrame#%1{background:%2;border:1px solid %3;border-radius:6px;}"
                                       "QFrame#%1:hover{border-color:%4;background:%5;}")
                            .arg(chip->objectName(), bg, border,
                                 colorToCssRgba(tokens.accentHover), colorToCssRgba(tokens.buttonHoverBg)));
    auto* layout = new QVBoxLayout(chip);
    layout->setContentsMargins(2, 3, 2, 2);
    layout->setSpacing(1);
    auto* icon = new QLabel(chip);
    icon->setAlignment(Qt::AlignCenter);
    icon->setPixmap(renderAnnotationToolPixmap(slot, ToolbarUiStyle{}, false, 18, true,
                                               primary ? tokens.selectedFg : tokens.iconPrimary));
    icon->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(icon);
    auto* label = new QLabel(toolLabel(slot).section(u'/', 0, 0).trimmed().left(4), chip);
    label->setAlignment(Qt::AlignCenter);
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    label->setStyleSheet(QStringLiteral("font-size:10px;color:%1;background:transparent;")
                             .arg(colorToCssRgba(primary ? tokens.selectedFg : tokens.textPrimary)));
    layout->addWidget(label);
    return chip;
}

void clearWidgets(QLayout* layout) {
    while (auto* item = layout->takeAt(0)) {
        if (auto* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
}

}  // namespace

MarkToolbarOptionsDialog::MarkToolbarOptionsDialog(const QString& raw, QWidget* parent, const QString& effect,
                                                   const QColor& accent, bool dark)
    : GlassDialog(parent, effect, accent, dark), columns_(parseMarkToolbarColumns(raw)) {
    setThemedCaption(true);
    setObjectName(QStringLiteral("BtnEditItemGroupConfigWidget"));
    setWindowTitle(QStringLiteral("编辑标注工具栏配置"));
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    setWindowFlag(Qt::WindowStaysOnTopHint);
    setMinimumWidth(560);
    auto* root = new QVBoxLayout();
    root->setSpacing(12);
    if (needsGlassCaption()) {
        captionBar_ = new GlassCaptionBar(this, false);
        enableGlassWindowFrame(captionBar_, false);
        auto* frame = new QVBoxLayout(this);
        frame->setContentsMargins(0, 0, 0, 0); frame->setSpacing(0);
        frame->addWidget(captionBar_);
        root->setContentsMargins(16, 10, 16, 14);
        frame->addLayout(root, 1);
    } else {
        setLayout(root);
        root->setContentsMargins(16, 16, 16, 14);
    }

    const auto makeSection = [&](const QString& titleText, const QString& hostName, int hostMargin,
                                 GlassCard*& cardOut, QLabel*& titleOut, QWidget*& hostOut, QHBoxLayout*& layoutOut) {
        cardOut = new GlassCard(this, effect, dark);
        auto* cardLayout = new QVBoxLayout(cardOut);
        cardLayout->setContentsMargins(12, 10, 12, 12);
        cardLayout->setSpacing(8);
        titleOut = new QLabel(titleText, cardOut);
        titleOut->setAutoFillBackground(false);
        cardLayout->addWidget(titleOut);
        hostOut = new QWidget(cardOut);
        hostOut->setObjectName(hostName);
        hostOut->setAutoFillBackground(false);
        layoutOut = new QHBoxLayout(hostOut);
        layoutOut->setContentsMargins(hostMargin, hostMargin, hostMargin, hostMargin);
        layoutOut->setSpacing(8);
        cardLayout->addWidget(hostOut);
        root->addWidget(cardOut);
    };
    makeSection(QStringLiteral("工具栏显示列（拖住列顶手柄调整列序；拖动图标可合并同列折叠组或拖至右侧 + 新建列）"),
                QStringLiteral("ColumnsContainer"), 4, activeCard_, activeTitle_, visibleHost_, visibleLayout_);
    visibleLayout_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    makeSection(QStringLiteral("隐藏按钮（回收区：将上方图标拖入此处隐藏，点击或拖回上方恢复）"),
                QStringLiteral("RecycleIconsWidget"), 0, recycleCard_, recycleTitle_, recycleHost_, recycleLayout_);
    recycleCard_->setObjectName(QStringLiteral("RecycleColumn"));
    recycleCard_->setAcceptDrops(true);
    recycleCard_->installEventFilter(this);

    auto* footer = new QHBoxLayout;
    footer->setContentsMargins(0, 4, 0, 0);
    footer->setSpacing(8);
    footer->addStretch();
    resetButton_ = new QPushButton(QStringLiteral("恢复默认"), this);
    resetButton_->setObjectName(QStringLiteral("BtnRestore"));
    connect(resetButton_, &QPushButton::clicked, this, [this] {
        commitColumns(parseMarkToolbarColumns(QString::fromLatin1(kDefaultMarkToolbarButtons)));
    });
    auto* done = new QPushButton(QStringLiteral("完成"), this);
    done->setObjectName(QStringLiteral("BtnClose"));
    connect(done, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(resetButton_);
    footer->addWidget(done);
    root->addLayout(footer);
    rebuild();
}

QString MarkToolbarOptionsDialog::value() const {
    QStringList encoded;
    for (const auto& column : columns_) encoded.push_back(column.join(u'+'));
    return encoded.join(u',');
}

void MarkToolbarOptionsDialog::setValue(const QString& raw) {
    auto columns = parseMarkToolbarColumns(raw);
    if (columns == columns_) return;
    columns_ = std::move(columns);
    rebuild();
}

void MarkToolbarOptionsDialog::moveColumn(int source, int target) {
    if (source < 0 || source >= static_cast<int>(columns_.size()) || source == target) return;
    auto columns = columns_;
    auto dragged = std::move(columns[source]);
    columns.erase(columns.begin() + source);
    columns.insert(columns.begin() + target, std::move(dragged));
    commitColumns(std::move(columns));
}

void MarkToolbarOptionsDialog::moveTool(const QString& slot, int column, qsizetype row) {
    auto columns = columns_;
    auto& target = columns[column];
    const auto oldRow = target.indexOf(slot);
    for (auto& list : columns) list.removeAll(slot);
    if (oldRow >= 0 && row > oldRow) --row;
    target.insert(std::min(row, target.size()), slot);
    commitColumns(std::move(columns));
}

void MarkToolbarOptionsDialog::appendTool(const QString& slot) {
    auto columns = columns_;
    for (auto& list : columns) list.removeAll(slot);
    columns.push_back({slot});
    commitColumns(std::move(columns));
}

void MarkToolbarOptionsDialog::hideTool(const QString& slot) {
    auto columns = columns_;
    for (auto& list : columns) list.removeAll(slot);
    commitColumns(std::move(columns));
}

void MarkToolbarOptionsDialog::commitColumns(std::vector<QStringList> columns) {
    std::erase_if(columns, [](const auto& list) { return list.isEmpty(); });
    if (columns == columns_) return;
    columns_ = std::move(columns);
    rebuild();
    emit buttonsChanged(value());
}

void MarkToolbarOptionsDialog::onGlassAppearanceChanged() {
    if (activeCard_) activeCard_->setGlassAppearance(glassEffect(), explicitDark());
    if (recycleCard_) recycleCard_->setGlassAppearance(glassEffect(), explicitDark());
    if (captionBar_) captionBar_->syncTheme();
    if (visibleLayout_ && recycleLayout_) rebuild();
}

void MarkToolbarOptionsDialog::changeEvent(QEvent* event) {
    GlassDialog::changeEvent(event);
    if (visibleLayout_ && recycleLayout_ && event && event->type() == QEvent::ApplicationPaletteChange) {
        onGlassAppearanceChanged();
    }
}

bool MarkToolbarOptionsDialog::eventFilter(QObject* watched, QEvent* event) {
    const auto type = event->type();
    if (type != QEvent::DragEnter && type != QEvent::DragMove && type != QEvent::Drop)
        return GlassDialog::eventFilter(watched, event);
    auto* frame = qobject_cast<QWidget*>(watched);
    auto* drop = static_cast<QDropEvent*>(event);
    const auto index = frame->property("columnIndex");
    const auto* data = drop->mimeData();
    const auto slot = QString::fromUtf8(data->data(kSlotMime));
    const bool slotDrop = knownTools().contains(slot);
    bool parsed = false;
    const int source = data->data(kColumnMime).toInt(&parsed);
    const bool columnDrop = index.isValid() && parsed && source >= 0 && source < static_cast<int>(columns_.size());
    if (!slotDrop && !columnDrop) return false;
    drop->acceptProposedAction();
    if (type != QEvent::Drop) return true;

    if (columnDrop) {
        moveColumn(source, index.toInt());
    } else if (index.isValid()) {
        static const QRegularExpression chipName(QStringLiteral("^activeSlot_"));
        qsizetype row = 0;
        for (const auto* chip : frame->findChildren<QWidget*>(chipName)) {
            if (drop->position().y() < chip->mapTo(frame, chip->rect().center()).y()) break;
            ++row;
        }
        moveTool(slot, index.toInt(), row);
    } else if (frame->objectName() == QStringLiteral("NewEditItemColumn")) {
        appendTool(slot);
    } else {
        hideTool(slot);
    }
    return true;
}

void MarkToolbarOptionsDialog::rebuild() {
    const auto tokens = resolveWidgetSurfaceTokens(this, explicitDark(), glassEffect(), glassAccentColor());
    const QString hintQss = QStringLiteral("color:%1;font-size:12px;background:transparent;").arg(colorToCssRgba(tokens.textSecondary));
    if (activeTitle_) activeTitle_->setStyleSheet(hintQss);
    if (recycleTitle_) recycleTitle_->setStyleSheet(hintQss);
    clearWidgets(visibleLayout_);
    clearWidgets(recycleLayout_);
    QStringList visible;
    for (std::size_t index = 0; index < columns_.size(); ++index) {
        auto* column = new QFrame(visibleHost_);
        column->setObjectName(QStringLiteral("EditItemColumn"));
        column->setProperty("columnIndex", static_cast<int>(index));
        column->setFixedWidth(60);
        column->setStyleSheet(QStringLiteral("#EditItemColumn{background:%1;border:1px solid %2;border-radius:8px;}")
                                  .arg(colorToCssRgba(tokens.cardTop), colorToCssRgba(tokens.cardBorder)));
        column->setAcceptDrops(true);
        column->installEventFilter(this);
        auto* layout = new QVBoxLayout(column);
        layout->setContentsMargins(4, 4, 4, 10);
        layout->setSpacing(6);
        layout->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
        auto* handle = new MarkDragFrame(column, kColumnMime, QByteArray::number(static_cast<qulonglong>(index)), column);
        handle->setObjectName(QStringLiteral("ColumnHandle"));
        handle->setFrameShape(QFrame::NoFrame); handle->setAutoFillBackground(false);
        handle->setStyleSheet(QStringLiteral("background: transparent;"));
        handle->setFixedSize(24, 22); handle->setCursor(Qt::SizeAllCursor);
        handle->setToolTip(QStringLiteral("左右拖动调整整列顺序"));
        layout->addWidget(handle, 0, Qt::AlignHCenter);
        const auto& tools = columns_[index];
        for (const auto& slot : tools) {
            auto* chip = toolChip(slot, column, false, tools.front() == slot, tokens);
            auto* hide = new QPushButton(QStringLiteral("×"), chip);
            hide->setObjectName(QStringLiteral("btnHide_") + slot);
            hide->setFixedSize(14, 14); hide->move(chip->width() - 15, 1);
            hide->setCursor(Qt::PointingHandCursor); hide->setToolTip(QStringLiteral("移入回收区：") + toolLabel(slot));
            hide->setStyleSheet(QStringLiteral("QPushButton{background:transparent;border:0;color:%1;font-size:11px;font-weight:bold;padding:0;}"
                                               "QPushButton:hover{color:%2;background:%3;border-radius:7px;}")
                                    .arg(colorToCssRgba(tokens.iconMuted), colorToCssRgba(tokens.dangerFg), colorToCssRgba(tokens.dangerBg)));
            connect(hide, &QPushButton::clicked, this, [this, slot] { hideTool(slot); });
            layout->addWidget(chip, 0, Qt::AlignHCenter);
        }
        visible.append(tools);
        visibleLayout_->addWidget(column);
    }
    auto* newColumn = new QFrame(visibleHost_);
    newColumn->setObjectName(QStringLiteral("NewEditItemColumn"));
    newColumn->setFixedWidth(56); newColumn->setMinimumHeight(82);
    newColumn->setStyleSheet(QStringLiteral("#NewEditItemColumn{background:%1;border:1px dashed %2;border-radius:8px;}")
                                 .arg(colorToCssRgba(tokens.cardBottom), colorToCssRgba(tokens.controlBorder)));
    newColumn->setToolTip(QStringLiteral("将标注工具图标拖放到此处，拆分为独立新列"));
    newColumn->setAcceptDrops(true); newColumn->installEventFilter(this);
    auto* newColumnLayout = new QVBoxLayout(newColumn);
    newColumnLayout->setContentsMargins(2, 5, 2, 5); newColumnLayout->setSpacing(0); newColumnLayout->addSpacing(24);
    auto* plus = new QLabel(QStringLiteral("+"), newColumn);
    plus->setObjectName(QStringLiteral("PlusIconLabel"));
    plus->setAlignment(Qt::AlignCenter); plus->setFixedSize(24, 24);
    plus->setStyleSheet(QStringLiteral("font-size:20px;font-weight:600;color:%1;background:transparent;").arg(colorToCssRgba(tokens.iconMuted)));
    newColumnLayout->addWidget(plus, 1, Qt::AlignCenter);
    visibleLayout_->addWidget(newColumn);
    visibleLayout_->addStretch();
    for (const auto& slot : knownTools()) {
        if (visible.contains(slot)) continue;
        auto* chip = toolChip(slot, recycleHost_, true, false, tokens);
        chip->clicked = [this, slot] { appendTool(slot); };
        recycleLayout_->addWidget(chip);
    }
    if (recycleLayout_->count() == 0) {
        auto* empty = new QLabel(QStringLiteral("暂无隐藏按钮"), recycleHost_);
        empty->setStyleSheet(QStringLiteral("color:%1;background:transparent;").arg(colorToCssRgba(tokens.textSecondary)));
        recycleLayout_->addWidget(empty);
    }
    recycleLayout_->addStretch();
    resetButton_->setEnabled(value() != QLatin1StringView(kDefaultMarkToolbarButtons));
    adjustSize();
}

}  // namespace swooframe::ui
