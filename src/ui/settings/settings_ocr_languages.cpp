#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <algorithm>

#include <QCursor>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace swooframe::ui {

void SettingsDialogShell::bindOcrLanguage(SettingsRows* rows) {
    using namespace contracts;
    auto* button = new QPushButton();
    auto* menu = new QMenu(button);
    auto* languageRow = new QWidget();
    languageRow->setMaximumWidth(360);
    button->setMinimumWidth(130);
    button->setMaximumWidth(200);
    button->setAccessibleName(QStringLiteral("文字识别语言"));
    auto* columns = new QHBoxLayout(languageRow);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(8);
    columns->addWidget(button, 1);
    auto* manage = new QPushButton(QStringLiteral("语言包管理"), languageRow);
    columns->addWidget(manage);
    rows->addRow(QStringLiteral("语言"), languageRow);
    connect(button, &QPushButton::clicked, menu, [menu]() { menu->popup(QCursor::pos()); });

    const auto catalog = [this]() -> std::vector<OcrLanguageComponent> {
        if (ocrEngine_) return ocrEngine_->languageCatalog();
        return {{"zh-Hans-CN", "简体中文", OcrLanguageSource::Bundled}, {"en-US", "English", OcrLanguageSource::Bundled}};
    };
    const auto sync = [this, button, catalog]() {
        if (data_.ocr_language == "follow_software") {
            button->setText(QStringLiteral("跟随软件"));
            return;
        }
        const auto tag = QString::fromStdString(data_.ocr_language);
        const auto languages = catalog();
        const auto item = std::ranges::find_if(languages, [&](const auto& entry) {
            const auto other = QString::fromStdString(entry.tag);
            return tag.compare(other, Qt::CaseInsensitive) == 0 ||
                   (tag.size() == 2 && other.startsWith(tag + u'-', Qt::CaseInsensitive));
        });
        button->setText(item == languages.end() ? tag : QString::fromStdString(item->displayName));
    };
    const auto choose = [this, sync](const std::string& tag) {
        data_.ocr_language = tag;
        sync();
        notifyFieldMutated();
    };
    const auto refreshMenu = [this, menu, catalog, choose]() {
        menu->clear();
        auto* fallback = menu->addAction(QStringLiteral("跟随软件"));
        connect(fallback, &QAction::triggered, this, [choose]() { choose("follow_software"); });
        for (const auto& language : catalog()) {
            if (language.source == OcrLanguageSource::Unavailable) continue;
            auto* action = menu->addAction(QString::fromStdString(language.displayName));
            action->setToolTip(QString::fromStdString(language.tag));
            connect(action, &QAction::triggered, this, [choose, tag = language.tag]() { choose(tag); });
        }
    };
    connect(menu, &QMenu::aboutToShow, this, refreshMenu);
    registerBoundWidget("ocr_language", button, sync);
    sync();

    connect(manage, &QPushButton::clicked, this, [this, catalog, choose]() {
        GlassDialog dialog(this, glassEffect());
        dialog.setWindowTitle(QStringLiteral("文字识别语言包管理"));
        dialog.resize(620, 420);
        auto* layout = new QVBoxLayout(&dialog);
        layout->setContentsMargins(16, 14, 16, 14);
        layout->setSpacing(10);
        auto* summary = new QLabel(&dialog);
        layout->addWidget(summary);
        const auto modelsDir = settingsStore_->storagePolicy().dataDirectory / "ocr_models";
        auto* hint = new QLabel(QStringLiteral("本地离线扩展模型目录：%1\n将兼容的 PP-OCR ONNX 识别模型放入此目录，或在 Windows 安装语言组件，然后点击刷新状态。")
            .arg(QString::fromStdWString(modelsDir.wstring())), &dialog);
        hint->setWordWrap(true);
        layout->addWidget(hint);
        auto* table = new QTableWidget(0, 4, &dialog);
        table->setHorizontalHeaderLabels({QStringLiteral("语言名称"), QStringLiteral("语言代码"), QStringLiteral("状态"), QStringLiteral("本地组件来源")});
        table->verticalHeader()->hide();
        table->horizontalHeader()->setStretchLastSection(true);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        layout->addWidget(table, 1);
        auto* footer = new QHBoxLayout();
        auto* refresh = new QPushButton(QStringLiteral("刷新状态"), &dialog);
        auto* system = new QPushButton(QStringLiteral("跟随软件"), &dialog);
        auto* apply = new QPushButton(QStringLiteral("设为默认识别语言"), &dialog);
        auto* close = new QPushButton(QStringLiteral("关闭"), &dialog);
        apply->setEnabled(false);
        footer->addWidget(refresh);
        footer->addWidget(system);
        footer->addStretch();
        footer->addWidget(apply);
        footer->addWidget(close);
        layout->addLayout(footer);
        const auto populate = [this, catalog, table, summary, apply]() {
            const auto entries = catalog();
            int installed = 0, selected = -1;
            table->clearSelection();
            table->setRowCount(int(entries.size()));
            for (int i = 0; i < int(entries.size()); ++i) {
                const auto& entry = entries[i];
                const bool ready = entry.source != OcrLanguageSource::Unavailable;
                if (ready) ++installed;
                if (entry.tag == data_.ocr_language) selected = i;
                const auto source = entry.source == OcrLanguageSource::Bundled ? QStringLiteral("内置 PP-OCRv6") :
                    entry.source == OcrLanguageSource::LocalModel ? QStringLiteral("本地 ONNX 模型") :
                    entry.source == OcrLanguageSource::WindowsComponent ? QStringLiteral("Windows 本地系统 OCR") : QStringLiteral("—");
                table->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(entry.displayName)));
                table->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(entry.tag)));
                auto* status = new QTableWidgetItem(ready ? QStringLiteral("已就绪") : QStringLiteral("未安装"));
                status->setData(Qt::UserRole, ready);
                table->setItem(i, 2, status);
                table->setItem(i, 3, new QTableWidgetItem(source));
            }
            summary->setText(QStringLiteral("共登记 %1 种标准识别语言，本地已就绪 %2 种").arg(entries.size()).arg(installed));
            if (selected >= 0) table->selectRow(selected);
            apply->setEnabled(selected >= 0 && table->item(selected, 2)->data(Qt::UserRole).toBool());
        };
        connect(refresh, &QPushButton::clicked, &dialog, populate);
        connect(system, &QPushButton::clicked, &dialog, [choose, &dialog]() { choose("follow_software"); dialog.accept(); });
        connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
        const auto selectedReady = [table]() {
            const int row = table->currentRow();
            const auto* status = row < 0 ? nullptr : table->item(row, 2);
            return status && status->data(Qt::UserRole).toBool() && !table->selectedItems().isEmpty();
        };
        connect(table, &QTableWidget::itemSelectionChanged, apply, [apply, selectedReady]() { apply->setEnabled(selectedReady()); });
        connect(apply, &QPushButton::clicked, &dialog, [table, choose, selectedReady, &dialog]() {
            if (!selectedReady()) return;
            choose(table->item(table->currentRow(), 1)->text().toStdString());
            dialog.accept();
        });
        populate();
        dialog.exec();
    });
}

}  // namespace swooframe::ui
