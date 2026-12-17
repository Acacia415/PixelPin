#include "watermark.hpp"
#include "dwm_glass_helper.hpp"

#include <array>

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace swooframe::ui {

std::optional<QString> editWatermarkText(QWidget* parent, const QString& effect, const QString& text) {
    GlassDialog dialog(parent, effect);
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
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    header->addWidget(close);
    layout->addLayout(header);
    auto* editor = new QPlainTextEdit(&dialog);
    editor->setObjectName(QStringLiteral("watermarkPlainEditor"));
    editor->setPlaceholderText(QStringLiteral("输入水印文字（支持多行及 $yyyy-MM-dd hh:mm:ss$ 时间变量）"));
    editor->setFixedHeight(84);
    editor->setPlainText(text);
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
    QObject::connect(editor, &QPlainTextEdit::textChanged, &dialog, refresh);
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
        QObject::connect(action, &QAction::triggered, editor, [editor, token]() {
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
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(accept, &QPushButton::clicked, &dialog, &QDialog::accept);
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    return editor->toPlainText();
}

}  // namespace swooframe::ui
