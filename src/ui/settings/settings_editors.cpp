#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/magnifier_hud.hpp"
#include "ui/toolbar/mark_toolbar_options.hpp"
#include "ui/toolbar/toolbar_customizer_dialog.hpp"

namespace swooframe::ui {
namespace {

QWidget* editButtonRow(QPushButton* button) {
    auto* row = new QWidget();
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    layout->addWidget(button);
    layout->addStretch(1);
    return row;
}

}  // namespace

void SettingsDialogShell::addCaptureButtonsRow(SettingsRows* rows) {
    auto* button = new QPushButton(QStringLiteral("编辑按钮"));
    button->setObjectName(QStringLiteral("editFunctionButtons"));
    registerBoundWidget("capture_function_buttons", button, [this] {
        if (activeCaptureToolbarDlg_)
            activeCaptureToolbarDlg_->setSerializedValue(QString::fromStdString(data_.capture_function_buttons));
    });
    rows->addRow(QStringLiteral("调整功能按钮"), editButtonRow(button));
    connect(button, &QPushButton::clicked, this, [this]() {
        if (!activeCaptureToolbarDlg_) {
            auto* dialog = new ToolbarCustomizerDialog(QString::fromStdString(data_.capture_function_buttons), this,
                QString::fromStdString(data_.glass_effect), QColor(QString::fromStdString(data_.theme_color)),
                false, resolveEffectiveDarkMode(data_.theme_mode));
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            activeCaptureToolbarDlg_ = dialog;
            connect(dialog, &ToolbarCustomizerDialog::buttonsConfigChanged, this, [this, dialog](const QString& value) {
                data_.capture_function_buttons = value.toStdString();
                notifyFieldMutated();
                dialog->setSerializedValue(QString::fromStdString(data_.capture_function_buttons));
            });
        }
        if (activeCaptureToolbarDlg_->isMinimized()) activeCaptureToolbarDlg_->showNormal();
        else activeCaptureToolbarDlg_->show();
        activeCaptureToolbarDlg_->raise();
        activeCaptureToolbarDlg_->activateWindow();
    });
}

void SettingsDialogShell::addMarkButtonsRow(SettingsRows* rows) {
    auto* button = new QPushButton(QStringLiteral("编辑按钮"));
    button->setObjectName(QStringLiteral("editMarkButtons"));
    registerBoundWidget("mark_toolbar_buttons", button, [this] {
        if (activeMarkToolbarDlg_)
            activeMarkToolbarDlg_->setValue(QString::fromStdString(data_.mark_toolbar_buttons));
    });
    rows->addRow(QStringLiteral("调整标注按钮"), editButtonRow(button));
    connect(button, &QPushButton::clicked, this, [this]() {
        if (!activeMarkToolbarDlg_) {
            auto* dialog = new MarkToolbarOptionsDialog(QString::fromStdString(data_.mark_toolbar_buttons), this,
                QString::fromStdString(data_.glass_effect), QColor(QString::fromStdString(data_.theme_color)),
                resolveEffectiveDarkMode(data_.theme_mode));
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            activeMarkToolbarDlg_ = dialog;
            connect(dialog, &MarkToolbarOptionsDialog::buttonsChanged, this, [this, dialog](const QString& raw) {
                data_.mark_toolbar_buttons = raw.toStdString();
                notifyFieldMutated();
                dialog->setValue(QString::fromStdString(data_.mark_toolbar_buttons));
            });
        }
        if (activeMarkToolbarDlg_->isMinimized()) activeMarkToolbarDlg_->showNormal();
        else activeMarkToolbarDlg_->show();
        activeMarkToolbarDlg_->raise();
        activeMarkToolbarDlg_->activateWindow();
    });
}

void SettingsDialogShell::addMagnifierFormatsRow(SettingsRows* rows) {
    auto* button = new QPushButton(QStringLiteral("管理取色格式…"));
    registerBoundWidget("magnifier_color_formats", button, []() {});
    rows->addRow(QStringLiteral("取色格式"), button);
    const auto refreshFormats = [this]() {
        auto* combo = fieldControl<QComboBox>("magnifier_color_format");
        if (!combo) return;
        const QSignalBlocker blocker(combo);
        combo->clear();
        const auto specs = parseMagnifierColorFormats(QString::fromStdString(data_.magnifier_color_formats));
        for (const auto& spec : specs) {
            if (spec.enabled || data_.magnifier_color_formats.empty()) combo->addItem(spec.name, spec.name);
        }
        if (!combo->count()) combo->addItem(QStringLiteral("无启用格式"), QString());
        combo->setCurrentIndex(qMax(0, combo->findData(QString::fromStdString(data_.magnifier_color_format))));
    };
    syncUiCallbacks_.push_back(refreshFormats);
    connect(button, &QPushButton::clicked, this, [this, refreshFormats]() {
        GlassDialog dialog(this, QString::fromStdString(data_.glass_effect),
                           QColor(QString::fromStdString(data_.theme_color)),
                           resolveEffectiveDarkMode(data_.theme_mode));
        dialog.setThemedCaption(true);
        dialog.setWindowTitle(QStringLiteral("管理取色格式"));
        dialog.resize(550, 350);
        auto* layout = new QVBoxLayout(&dialog);
        auto* table = new QTableWidget(0, 3, &dialog);
        table->setHorizontalHeaderLabels({QStringLiteral("启用"), QStringLiteral("名称"), QStringLiteral("格式")});
        table->horizontalHeader()->setStretchLastSection(true);
        layout->addWidget(table);
        const auto append = [table](const ColorFormatSpec& format) {
            const int row = table->rowCount();
            table->insertRow(row);
            auto* checked = new QTableWidgetItem();
            checked->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            checked->setCheckState(format.enabled ? Qt::Checked : Qt::Unchecked);
            table->setItem(row, 0, checked);
            table->setItem(row, 1, new QTableWidgetItem(format.name));
            table->setItem(row, 2, new QTableWidgetItem(format.formatTemplate));
        };
        for (const auto& format : parseMagnifierColorFormats(QString::fromStdString(data_.magnifier_color_formats))) append(format);
        auto* actions = new QHBoxLayout();
        auto* add = new QPushButton(QStringLiteral("新增"), &dialog);
        auto* remove = new QPushButton(QStringLiteral("删除"), &dialog);
        actions->addWidget(add);
        actions->addWidget(remove);
        actions->addStretch();
        layout->addLayout(actions);
        connect(add, &QPushButton::clicked, &dialog, [table, append]() {
            if (table->rowCount() < 32) append({QString(), QString(), true});
        });
        connect(remove, &QPushButton::clicked, &dialog, [table]() {
            if (table->currentRow() >= 0) table->removeRow(table->currentRow());
        });
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        QJsonArray formats;
        for (int i = 0; i < table->rowCount(); ++i) {
            const auto name = table->item(i, 1)->text().trimmed();
            const auto format = table->item(i, 2)->text();
            if (!name.isEmpty() && !format.isEmpty()) formats.append(QJsonObject{
                {"name", name}, {"template", format}, {"enabled", table->item(i, 0)->checkState() == Qt::Checked}});
        }
        data_.magnifier_color_formats = QJsonDocument(formats).toJson(QJsonDocument::Compact).toStdString();
        notifyFieldMutated();
        refreshFormats();
    });
}

}  // namespace swooframe::ui
