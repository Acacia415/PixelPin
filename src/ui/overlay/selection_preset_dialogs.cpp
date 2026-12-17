#include "ui/overlay/selection_preset_dialogs.hpp"

#include <algorithm>
#include <utility>

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace swooframe::ui {
namespace {

constexpr auto dialogFlags = Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint;

class PresetSelectButton final : public QPushButton {
public:
    explicit PresetSelectButton(QWidget* parent)
        : QPushButton(QStringLiteral("预设..."), parent) {
        setObjectName(QStringLiteral("presetButton"));
        setAccessibleName(QStringLiteral("预设菜单"));
        setCursor(Qt::PointingHandCursor);
        setFixedSize(124, 28);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool hover = underMouse() && isEnabled();
        const QColor blue(QStringLiteral("#3288ff"));
        painter.setPen(QPen(hover ? blue : QColor(QStringLiteral("#dedede")), 1));
        painter.setBrush(hover ? QColor(QStringLiteral("#f5f8ff")) : QColor(Qt::white));
        painter.drawRoundedRect(QRectF(0.5, 0.5, width() - 1, height() - 1), 5, 5);
        const QRectF textRect(10, 0, width() - 34, height());
        painter.setPen(QColor(QStringLiteral("#333333")));
        painter.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                         fontMetrics().elidedText(text(), Qt::ElideRight, int(textRect.width())));
        const QPointF center(width() - 15, height() / 2.0);
        const QPointF chevron[]{center + QPointF(-4, -2), center + QPointF(0, 2.5), center + QPointF(4, -2)};
        painter.setPen(QPen(hover ? blue : QColor(QStringLiteral("#777777")), 1.5,
                            Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(chevron, 3);
    }
};

QVBoxLayout* setupCard(QDialog& dialog, const QString& name, const QString& title, int width, int spacing) {
    dialog.setObjectName(name);
    dialog.setWindowTitle(title);
    dialog.setFixedWidth(width);
    dialog.setStyleSheet(selectionCardStyle(name));
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(16, 12, 16, 14);
    layout->setSpacing(spacing);
    auto* header = new QHBoxLayout;
    header->addSpacing(24);
    header->addWidget(new QLabel(title), 1, Qt::AlignCenter);
    auto* close = new QPushButton(QStringLiteral("×"));
    close->setObjectName(QStringLiteral("closeEditor"));
    close->setFixedWidth(24);
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    header->addWidget(close);
    layout->addLayout(header);
    return layout;
}

void addAcceptButton(QDialog& dialog, QHBoxLayout& footer, const QString& text) {
    auto* button = new QPushButton(text);
    button->setObjectName(QStringLiteral("applySelection"));
    button->setDefault(true);
    QObject::connect(button, &QPushButton::clicked, &dialog, &QDialog::accept);
    footer.addWidget(button);
}

void addCancelButton(QDialog& dialog, QHBoxLayout& footer) {
    auto* button = new QPushButton(QStringLiteral("取消"));
    QObject::connect(button, &QPushButton::clicked, &dialog, &QDialog::reject);
    footer.addWidget(button);
}

}  // namespace

QString selectionCardStyle(const QString& name) {
    return QStringLiteral(R"(
        #%1 {background:white; border:1px solid #d5d5d5; border-radius:8px;}
        #%1 QWidget {color:#272727; background:transparent; font-size:13px;}
        #%1 QPushButton {background:white; color:#333; border:1px solid #e2e2e2;
            border-radius:5px; padding:4px 14px; min-height:20px;}
        #%1 QPushButton:hover {background:#f0f5ff; border-color:#3288ff;}
        #%1 QPushButton:disabled {color:#aaa; background:#f7f7f7; border-color:#ececec;}
        #%1 QPushButton#applySelection {background:#3288ff; color:white; border-color:#3288ff; padding:4px 20px;}
        #%1 QPushButton#applySelection:hover {background:#2678eb; border-color:#2678eb;}
        #%1 QPushButton#swapDimensions, #%1 QPushButton#closeEditor {border:0; padding:0; min-height:24px;}
        #%1 QLineEdit {background:white; border:1px solid #dedede; border-radius:4px;
            padding:4px 8px; min-height:20px; color:#333;}
        #%1 QLineEdit:focus {border-color:#3288ff;}
        #%1 QListWidget {background:white; border:1px solid #e2e2e2; border-radius:5px;
            padding:4px; outline:none;}
        #%1 QListWidget::item {padding:6px 8px; border-radius:4px; color:#272727;}
        #%1 QListWidget::item:selected {background:#eef5ff; color:#1f6feb;}
    )").arg(name);
}

QPushButton* createPresetButton(QWidget* parent) {
    return new PresetSelectButton(parent);
}

QDialog* createPresetMessage(QWidget* parent, const QString& title, const QString& message, bool confirm) {
    auto* dialog = new QDialog(parent, dialogFlags);
    auto* layout = setupCard(*dialog, QStringLiteral("presetMessageDialog"), title, 320, 12);
    auto* body = new QLabel(message);
    body->setWordWrap(true);
    layout->addWidget(body);
    auto* footer = new QHBoxLayout;
    footer->addStretch();
    if (confirm) addCancelButton(*dialog, *footer);
    addAcceptButton(*dialog, *footer, QStringLiteral("确定"));
    layout->addLayout(footer);
    return dialog;
}

AddCapturePresetDialog::AddCapturePresetDialog(CapturePreset preset, QWidget* parent)
    : QDialog(parent, dialogFlags), preset_(std::move(preset)) {
    auto* layout = setupCard(*this, QStringLiteral("addPresetDialog"), QStringLiteral("添加到预设列表"), 340, 10);
    auto* summary = new QLabel(QStringLiteral("当前参数：%1").arg(preset_.summary()));
    summary->setStyleSheet(QStringLiteral("color:#666666; font-size:12px;"));
    layout->addWidget(summary);
    layout->addWidget(new QLabel(QStringLiteral("预设名称")));
    titleInput_ = new QLineEdit;
    titleInput_->setAccessibleName(QStringLiteral("预设名称"));
    titleInput_->setPlaceholderText(QStringLiteral("留空默认：%1").arg(preset_.defaultTitle()));
    layout->addWidget(titleInput_);

    layout->addWidget(new QLabel(QStringLiteral("备注说明（可选）")));
    descriptionInput_ = new QLineEdit;
    descriptionInput_->setAccessibleName(QStringLiteral("预设备注"));
    descriptionInput_->setPlaceholderText(QStringLiteral("例如：16:9 或封面比例"));
    layout->addWidget(descriptionInput_);

    auto* footer = new QHBoxLayout;
    footer->addStretch();
    addCancelButton(*this, *footer);
    addAcceptButton(*this, *footer, QStringLiteral("保存"));
    layout->addLayout(footer);
}

CapturePreset AddCapturePresetDialog::preset() const {
    auto result = preset_;
    result.title = titleInput_->text().trimmed();
    if (result.title.isEmpty()) result.title = result.defaultTitle();
    result.description = descriptionInput_->text().trimmed();
    return result;
}

ManageCapturePresetsDialog::ManageCapturePresetsDialog(CapturePresetStore store, QWidget* parent)
    : QDialog(parent, dialogFlags), store_(store) {
    auto* layout = setupCard(*this, QStringLiteral("managePresetsDialog"), QStringLiteral("管理预设列表"), 380, 10);
    list_ = new QListWidget;
    list_->setAccessibleName(QStringLiteral("预设列表"));
    list_->setMinimumHeight(180);
    layout->addWidget(list_);
    auto* footer = new QHBoxLayout;
    auto* restore = new QPushButton(QStringLiteral("恢复默认预设"));
    footer->addWidget(restore);
    footer->addStretch();
    deleteButton_ = new QPushButton(QStringLiteral("删除"));
    footer->addWidget(deleteButton_);
    addAcceptButton(*this, *footer, QStringLiteral("完成"));
    layout->addLayout(footer);

    connect(restore, &QPushButton::clicked, this, &ManageCapturePresetsDialog::confirmRestore);
    connect(deleteButton_, &QPushButton::clicked, this, &ManageCapturePresetsDialog::deleteSelection);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) { deleteButton_->setEnabled(row >= 0); });
    refreshList();
}

void ManageCapturePresetsDialog::refreshList() {
    presets_ = store_.load().value_or(QList<CapturePreset>{});
    const int current = list_->currentRow();
    list_->clear();
    for (const auto& preset : presets_) list_->addItem(preset.label());
    if (!presets_.isEmpty())
        list_->setCurrentRow(std::clamp(current, 0, static_cast<int>(presets_.size() - 1)));
    deleteButton_->setEnabled(list_->currentRow() >= 0);
}

void ManageCapturePresetsDialog::deleteSelection() {
    const int row = list_->currentRow();
    if (row < 0 || row >= presets_.size()) return;
    if (!store_.removeAt(row, presets_.at(row))) showStorageError();
    refreshList();
}

void ManageCapturePresetsDialog::confirmRestore() {
    auto* prompt = createPresetMessage(this, QStringLiteral("恢复默认预设"),
        QStringLiteral("将清除所有自定义预设并恢复默认预设，此操作不可撤销。"), true);
    prompt->setAttribute(Qt::WA_DeleteOnClose);
    connect(prompt, &QDialog::accepted, this, [this] {
        if (!store_.restoreDefaults()) showStorageError();
        refreshList();
    });
    prompt->open();
}

void ManageCapturePresetsDialog::showStorageError() {
    auto* prompt = createPresetMessage(this, QStringLiteral("提示"), QStringLiteral("无法保存预设列表。"));
    prompt->setAttribute(Qt::WA_DeleteOnClose);
    prompt->open();
}

}  // namespace swooframe::ui
