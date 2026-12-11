#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"
#include "ui/foundation/watermark.hpp"

#include <array>

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace pixelpin::ui {

void SettingsDialogShell::addWatermarkTemplate(SettingsRows* rows) {
    auto* button = new QPushButton();
    const auto sync = [this, button]() {
        auto text = watermarkTemplate(*settingsStore_).trimmed().replace(u'\n', QStringLiteral(" ↵ "));
        if (text.size() > 18) text = text.left(18) + QStringLiteral("…");
        button->setText(text.isEmpty() ? QStringLiteral("设置水印文字…") : QStringLiteral("编辑：%1").arg(text));
    };
    sync();
    rows->addRow(QStringLiteral("默认水印内容"), button);
    connect(button, &QPushButton::clicked, this, [this, sync]() {
        GlassDialog dialog(this, glassEffect());
        dialog.setWindowFlag(Qt::FramelessWindowHint);
        dialog.setWindowFlag(Qt::WindowStaysOnTopHint);
        dialog.setWindowTitle(QStringLiteral("水印内容"));
        dialog.setFixedWidth(360);
        auto* layout = new QVBoxLayout(&dialog);
        layout->setContentsMargins(16, 12, 16, 14);
        layout->setSpacing(10);
        auto* header = new QHBoxLayout();
        header->addSpacing(24);
        header->addWidget(new QLabel(QStringLiteral("水印内容"), &dialog), 1, Qt::AlignCenter);
        auto* close = new QPushButton(QStringLiteral("×"), &dialog);
        close->setFixedWidth(24);
        connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
        header->addWidget(close);
        layout->addLayout(header);
        auto* editor = new QPlainTextEdit(&dialog);
        editor->setObjectName(QStringLiteral("watermarkPlainEditor"));
        editor->setPlaceholderText(QStringLiteral("输入水印文字（支持多行及 $yyyy-MM-dd hh:mm:ss$ 时间变量）"));
        editor->setFixedHeight(84);
        editor->setPlainText(watermarkTemplate(*settingsStore_));
        editor->moveCursor(QTextCursor::End);
        layout->addWidget(editor);

        auto* preview = new QLabel(&dialog);
        preview->setWordWrap(true);
        preview->setStyleSheet(QStringLiteral("font-size:11px;"));
        layout->addWidget(preview);
        const auto refresh = [editor, preview]() {
            const auto raw = editor->toPlainText().left(2048);
            auto text = expandWatermarkTemplate(raw).replace(u'\n', QStringLiteral(" ↵ "));
            if (text.size() > 46) text = text.left(46) + QStringLiteral("…");
            preview->setText(QStringLiteral("预览：") + (text.trimmed().isEmpty() ? QStringLiteral("（留空将移除当前画布水印）") : text));
        };
        connect(editor, &QPlainTextEdit::textChanged, &dialog, refresh);
        refresh();

        auto* footer = new QHBoxLayout();
        auto* variables = new QToolButton(&dialog);
        variables->setText(QStringLiteral("插入时间变量 ▾"));
        variables->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(variables);
        const std::array presets{
            std::pair{"日期 ($yyyy-MM-dd$)", "$yyyy-MM-dd$"},
            std::pair{"时间 ($hh:mm:ss$)", "$hh:mm:ss$"},
            std::pair{"日期与时间 ($yyyy-MM-dd hh:mm:ss$)", "$yyyy-MM-dd hh:mm:ss$"},
            std::pair{"紧凑时间戳 ($yyyyMMdd_hhmmss$)", "$yyyyMMdd_hhmmss$"},
            std::pair{"美元符号转义 ($$)", "$$"}};
        for (const auto& [label, token] : presets) {
            auto* action = menu->addAction(QString::fromUtf8(label));
            connect(action, &QAction::triggered, editor, [editor, token]() {
                editor->insertPlainText(QString::fromLatin1(token));
                editor->setFocus();
            });
        }
        variables->setMenu(menu);
        footer->addWidget(variables);
        footer->addStretch();
        auto* cancel = new QPushButton(QStringLiteral("取消"), &dialog);
        auto* accept = new QPushButton(QStringLiteral("确定"), &dialog);
        accept->setDefault(true);
        footer->addWidget(cancel);
        footer->addWidget(accept);
        layout->addLayout(footer);
        connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
        connect(accept, &QPushButton::clicked, &dialog, &QDialog::accept);
        if (dialog.exec() != QDialog::Accepted) return;
        if (!saveWatermarkTemplate(*settingsStore_, editor->toPlainText())) {
            showStatus(QStringLiteral("默认水印内容保存失败。"));
            return;
        }
        sync();
        showStatus(QStringLiteral("默认水印内容已保存。"));
    });
}

}  // namespace pixelpin::ui
