#include "ui/overlay/overlay_save_dialog.hpp"

#include <filesystem>

#include <QCursor>
#include <QDir>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QSettings>

#include "ui/foundation/native_save_dialog.hpp"

namespace swooframe::ui {

QString OverlaySaveDialog::enteredDirectory() const {
    QString directory = directoryEdit_->text().trimmed();
    if (directory.size() >= 2 && directory.startsWith(QLatin1Char('"')) && directory.endsWith(QLatin1Char('"')))
        directory = directory.mid(1, directory.size() - 2);
    return directory.isEmpty() ? QString{} : QDir::cleanPath(QDir::fromNativeSeparators(directory));
}

bool OverlaySaveDialog::isSaveDirectory(const QString& directory) const {
    return !directory.isEmpty() && QDir::isAbsolutePath(directory) && QFileInfo(directory).isDir() &&
           (!settingsStore_ || settingsStore_->isStoragePathAllowed(std::filesystem::path(directory.toStdU16String()), true));
}

void OverlaySaveDialog::refreshPathStatus() {
    directoryEdit_->setToolTip(directoryEdit_->text());
    const QString path = targetFilePath();
    QString message;
    if (!isSaveDirectory(enteredDirectory())) message = QStringLiteral("请选择可用的保存目录");
    else if (path.isEmpty() || QFileInfo(path).isDir()) message = QStringLiteral("请输入有效的文件名");
    else if (QFileInfo::exists(path)) message = QStringLiteral("已有同名文件");
    pathStatus_->setText(message);
    pathStatus_->setVisible(!message.isEmpty());
}

void OverlaySaveDialog::browseSaveDirectory() {
    const QString directory = enteredDirectory();
    QString initial = isSaveDirectory(directory) ? directory : QDir::tempPath();
    if (!isSaveDirectory(directory) && settingsStore_)
        initial = QString::fromStdU16String(settingsStore_->storagePolicy().dataDirectory.u16string());
    const QPointer<OverlaySaveDialog> lifetime(this);
    const QString picked = pickNativeSaveFolder(this, initial);
    if (!lifetime || picked.isEmpty()) return;
    if (isSaveDirectory(picked)) directoryEdit_->setText(QDir::toNativeSeparators(picked));
    else {
        pathStatus_->setText(QStringLiteral("所选目录不在允许的保存范围内"));
        pathStatus_->show();
    }
}

void OverlaySaveDialog::showDirectoryTags() {
    if (!preferences_) return;
    const QString preference = QStringLiteral("directory_tags");
    const QVariantMap tags = preferences_->value(preference).toMap();
    QString directory = QDir::toNativeSeparators(enteredDirectory());
    auto* menu = new QMenu(this);
    for (auto tag = tags.cbegin(); tag != tags.cend(); ++tag) {
        auto* item = menu->addAction(tag.value().toString());
        item->setToolTip(tag.key());
        connect(item, &QAction::triggered, this, [this, path = tag.key()] { directoryEdit_->setText(path); });
        if (QDir::cleanPath(QDir::fromNativeSeparators(tag.key())).compare(
                QDir::cleanPath(QDir::fromNativeSeparators(directory)), Qt::CaseInsensitive) == 0) directory = tag.key();
    }
    if (!tags.isEmpty()) menu->addSeparator();
    auto* rename = menu->addAction(QStringLiteral("为当前目录添加或改名…"));
    rename->setEnabled(isSaveDirectory(enteredDirectory()));
    connect(rename, &QAction::triggered, this, [this, tags = tags, preference, directory]() mutable {
        const QPointer<OverlaySaveDialog> lifetime(this);
        bool accepted = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("目录标签"), QStringLiteral("名称"),
            QLineEdit::Normal, tags.value(directory).toString(), &accepted).trimmed();
        if (!lifetime || !accepted || name.isEmpty()) return;
        tags.insert(directory, name);
        preferences_->setValue(preference, tags);
    });
    auto* remove = menu->addAction(QStringLiteral("移除当前目录的标签"));
    remove->setEnabled(tags.contains(directory));
    connect(remove, &QAction::triggered, this, [this, tags = tags, preference, directory]() mutable {
        tags.remove(directory);
        preferences_->setValue(preference, tags);
    });
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    menu->popup(QCursor::pos());
}

}  // namespace swooframe::ui
