#include "ui/overlay/overlay_save_dialog.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "ui/foundation/native_save_dialog.hpp"
#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

void OverlaySaveDialog::copySavedItem(int actions) const {
    auto* clipboard = QApplication::clipboard();
    if (!clipboard || actions == 0 || savedPath_.isEmpty()) return;
    auto* mime = new QMimeData;
    if (actions & 1) mime->setUrls({QUrl::fromLocalFile(savedPath_)});
    if (actions & 2) mime->setText(QDir::toNativeSeparators(savedPath_));
    clipboard->setMimeData(mime);
}

void OverlaySaveDialog::rememberSavedExtension() {
    if (!settingsStore_ || !settings_.save_remember_extension) return;
    const QString suffix = QFileInfo(savedPath_).suffix().toLower();
    const auto format = contracts::imageFormatForExtension(suffix.toStdString());
    if (!format) return;
    auto current = settingsStore_->current();
    if (!current.save_remember_extension || current.save_format != settings_.save_format ||
        current.save_manual_template != settings_.save_manual_template) return;
    QString normalized = suffix;
    if (normalized == QStringLiteral("jpeg")) normalized = QStringLiteral("jpg");
    if (normalized == QStringLiteral("tif")) normalized = QStringLiteral("tiff");
    current.save_format = normalized.toStdString();
    QString name = QString::fromStdString(current.save_manual_template);
    if (!name.isEmpty()) {
        const auto dot = name.lastIndexOf(QLatin1Char('.'));
        const auto separator = std::max(name.lastIndexOf(QLatin1Char('/')), name.lastIndexOf(QLatin1Char('\\')));
        if (dot > separator + 1) name.truncate(dot);
        current.save_manual_template = (name + QLatin1Char('.') + suffix).toStdString();
    }
    if (current.save_format != settings_.save_format || current.save_manual_template != settings_.save_manual_template)
        (void)settingsStore_->save(current);
}

bool OverlaySaveDialog::showSavedPage() {
    if (classicWrite_ || (preferences_ && !preferences_->value(QStringLiteral("show_saved"), true).toBool())) return false;
    auto* card = new GlassCard(views_, glassEffect(), resolveEffectiveDarkMode(settings_.theme_mode));
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(28, 24, 28, 24);
    layout->addStretch();
    auto* title = new QLabel(QStringLiteral("文件已保存"), card);
    title->setStyleSheet(QStringLiteral("font-size:21px;font-weight:600;"));
    layout->addWidget(title);
    auto* location = new QLabel(QDir::toNativeSeparators(savedPath_), card);
    location->setObjectName(QStringLiteral("savedFileLocation"));
    location->setTextFormat(Qt::PlainText);
    location->setWordWrap(true);
    location->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(location);

    auto* status = new QLabel(card);
    auto* actions = new QHBoxLayout;
    if (hasNativeSaveDialog()) {
        auto* reveal = new QPushButton(QStringLiteral("查看文件"), card);
        reveal->setAutoDefault(false);
        connect(reveal, &QPushButton::clicked, this, [this, status]() {
            if (!revealNativeSavedFile(savedPath_)) status->setText(QStringLiteral("无法定位已保存的文件"));
        });
        actions->addWidget(reveal);
    }
    for (const auto& [label, mode] : {std::pair{QStringLiteral("复制文件"), 1},
                                      std::pair{QStringLiteral("复制路径"), 2}}) {
        auto* copy = new QPushButton(label, card);
        copy->setAutoDefault(false);
        connect(copy, &QPushButton::clicked, this, [this, status, mode]() {
            copySavedItem(mode);
            status->setText(QStringLiteral("已复制"));
        });
        actions->addWidget(copy);
    }
    actions->addStretch();
    layout->addLayout(actions);
    if (preferences_) {
        auto* keep = new QCheckBox(QStringLiteral("保存后显示此页"), card);
        keep->setChecked(true);
        connect(keep, &QCheckBox::toggled, this, [this](bool checked) {
            preferences_->setValue(QStringLiteral("show_saved"), checked);
        });
        layout->addWidget(keep);
    }
    layout->addWidget(status);
    auto* doneButton = new QPushButton(QStringLiteral("完成"), card);
    doneButton->setObjectName(QStringLiteral("savedFileDone"));
    connect(doneButton, &QPushButton::clicked, this, &QDialog::accept);
    layout->addWidget(doneButton, 0, Qt::AlignRight);
    layout->addStretch();
    views_->addWidget(card);
    views_->setCurrentWidget(card);
    doneButton->setDefault(true);
    doneButton->setFocus();
    return true;
}

}  // namespace pixelpin::ui
