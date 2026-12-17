#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"
#include "suffix_line_edit.hpp"

#include <algorithm>
#include <filesystem>

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

#include "common/save_filename_template.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {
namespace {

QString storagePath(const QString& text, const contracts::ISettingsStore& store,
                    const QString& label, QString& error) {
    const std::filesystem::path raw(text.toStdU16String());
    std::error_code pathError;
    const auto absolute = std::filesystem::absolute(raw, pathError);
    if (!pathError && store.isStoragePathAllowed(absolute, true)) {
        const auto normalized = std::filesystem::weakly_canonical(absolute, pathError);
        if (!pathError)
            return QDir::toNativeSeparators(QString::fromStdU16String(normalized.u16string()));
    }
    const auto drive = store.storagePolicy().enforcedDrive;
    error = drive ? QStringLiteral("%1必须位于 %2 盘").arg(label, QString::fromStdString(drive->substr(0, 1)))
                  : QStringLiteral("%1无效").arg(label);
    return {};
}

QString savePreviewPath(const QString& text, const QString& root, const QString& extension,
                        bool manual, const contracts::ISettingsStore& store, QString& error) {
    const auto base = storagePath(root, store, QStringLiteral("保存目录"), error);
    if (base.isEmpty()) return {};
    const auto rendered = expandSaveTemplate(text, extension, {}, QDateTime::currentDateTime(), &error);
    if (!error.isEmpty()) return {};
    const auto invalidName = QStringLiteral("文件名含有 Windows 不支持的字符或保留名称");
    if (rendered.isEmpty() || (manual && !isValidSaveFilename(rendered))) {
        error = invalidName;
        return {};
    }
    const std::filesystem::path file(rendered.toStdU16String());
    const auto combined = std::filesystem::path(base.toStdU16String()) / file;
    const auto target = storagePath(QString::fromStdU16String(combined.u16string()), store,
                                    QStringLiteral("保存路径"), error);
    if (target.isEmpty()) return {};
    for (const auto& part : std::filesystem::path(target.toStdU16String()).relative_path()) {
        if (!isValidSaveFilename(QString::fromStdU16String(part.u16string()))) {
            error = invalidName;
            return {};
        }
    }
    return target;
}

}  // namespace

void SettingsDialogShell::buildSaving() {
    auto* page = addNavigationPage(QStringLiteral("保存"));
    auto* rows = addSectionCard(page, QStringLiteral("图像保存"));
    auto* directory = bindString(rows, "capture_directory", QStringLiteral("图像保存目录"), data_.capture_directory);
    directory->setPlaceholderText(QStringLiteral("默认使用本地数据目录"));
    bindWideSpin(rows, "max_capture_pixels", QStringLiteral("最大截图像素"), data_.max_capture_pixels, 1, 200'000'000);
    bindInt(rows, "save_quality", QStringLiteral("保存图像质量 (0–100)"), data_.save_quality, 0, 100);
    bindFlags(rows, "save_after_actions", QStringLiteral("保存后的动作"), data_.save_after_actions,
        {{QStringLiteral("复制文件"), 1}, {QStringLiteral("复制路径"), 2}});
    bindBool(rows, "save_write_exif", QStringLiteral("复制或保存图像时写入 EXIF 信息"), data_.save_write_exif);

    const auto captureDirectory = [this, directory]() {
        const auto folder = directory->text().trimmed();
        return folder.isEmpty() ? QString::fromStdWString((settingsStore_->storagePolicy().dataDirectory / "captures").wstring())
                                : folder;
    };
    const auto enableGroup = [this, page](SettingsRows* card, const char* key, const QString& title, bool& field) {
        page->itemAt(page->count() - 2)->widget()->hide();
        auto* toggle = new SettingsCheckBox(title);
        toggle->setStyleSheet(QStringLiteral("font-size:18px; font-weight:600;"));
        page->insertWidget(page->count() - 2, toggle);
        auto* frame = card->parentWidget();
        const auto sync = [toggle, frame, &field]() { toggle->setChecked(field); frame->setEnabled(field); };
        sync();
        connect(toggle, &QCheckBox::toggled, this, [this, &field, frame](bool enabled) {
            field = enabled;
            frame->setEnabled(enabled);
            notifyFieldMutated();
        });
        registerBoundWidget(key, toggle, sync);
    };

    enum class SaveKind { Manual, Quick, Recording, Automatic };
    const IntChoiceList conflicts{{QStringLiteral("覆盖"), 0}, {QStringLiteral("添加数字后缀"), 1}};
    const auto section = [&, this](SettingsRows* card, SaveKind kind, const char* key, std::string& value,
                                    const char* conflictKey, int* conflictValue) {
        const bool manual = kind == SaveKind::Manual;
        const bool video = kind == SaveKind::Recording;
        const auto extension = video ? QStringLiteral("mp4") : QStringLiteral("png");
        const auto suffixes = video ? QStringList{QStringLiteral("mp4"), QStringLiteral("gif"), QStringLiteral("webp")}
            : QStringList{QStringLiteral("png"), QStringLiteral("tiff"), QStringLiteral("bmp"),
                          QStringLiteral("jpg"), QStringLiteral("webp"), QStringLiteral("avif")};
        const auto rootDirectory = [captureDirectory, kind]() {
            const auto root = captureDirectory();
            return kind == SaveKind::Automatic ? QDir(root).filePath(QStringLiteral("SwooframeAutoSave")) : root;
        };

        auto* section = new QWidget();
        auto* grid = new QGridLayout(section);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(12);
        grid->setVerticalSpacing(12);
        grid->setColumnStretch(1, 1);
        auto* staging = new SettingsRows(section);
        staging->hide();
        int row = 0;
        if (kind == SaveKind::Quick) {
            auto* notify = bindBool(staging, "save_quick_notification", QStringLiteral("显示通知"), data_.save_quick_notification);
            auto* action = bindIntCombo(staging, "save_quick_notification_action", {}, data_.save_quick_notification_action,
                {{QStringLiteral("定位文件"), 0}, {QStringLiteral("复制文件"), 1}, {QStringLiteral("复制路径"), 2}});
            auto* bar = new QWidget(section);
            auto* buttons = new QHBoxLayout(bar);
            buttons->setContentsMargins(0, 0, 0, 0);
            buttons->addWidget(notify);
            buttons->addWidget(action);
            buttons->addStretch();
            grid->addWidget(bar, row++, 0, 1, 2);
            action->setEnabled(data_.save_quick_notification);
            connect(notify, &QCheckBox::toggled, action, &QWidget::setEnabled);
            syncUiCallbacks_.push_back([this, action]() { action->setEnabled(data_.save_quick_notification); });
        }

        auto* field = new SuffixLineEdit(suffixes);
        field->setText(QString::fromStdString(value));
        registerBoundWidget(key, field, [field, &value]() { field->setText(QString::fromStdString(value)); });
        field->setMaxLength(8192);
        field->setPlaceholderText(manual ? QStringLiteral("Swooframe_$yyyy-MM-dd_HH-mm-ss$.png")
                                         : QStringLiteral("默认使用截图保存目录"));
        connect(field, &SuffixLineEdit::suffixSelected, this, [field, rootDirectory, manual](const QString& ext) {
            auto text = field->text();
            if (text.isEmpty()) text = manual ? QStringLiteral("Swooframe_$yyyy-MM-dd_HH-mm-ss$")
                : QDir::toNativeSeparators(QDir(rootDirectory()).filePath(QStringLiteral("Swooframe_$yyyy-MM-dd_HH-mm-ss$")));
            const auto slash = std::max(text.lastIndexOf(u'/'), text.lastIndexOf(u'\\'));
            const auto dot = text.lastIndexOf(u'.');
            if (dot > slash + 1) text.truncate(dot);
            field->setText(text + u'.' + ext);
            emit field->editingFinished();
        });
        auto* pathLabel = new QLabel(manual ? QStringLiteral("文件名：") : QStringLiteral("路径："));
        field->setProperty("settingsLabel", QVariant::fromValue<QWidget*>(pathLabel));
        grid->addWidget(pathLabel, row, 0);
        grid->addWidget(field, row++, 1);
        auto* preview = new QLineEdit(section);
        preview->setReadOnly(true);
        preview->setObjectName(QString::fromLatin1(key) + QStringLiteral("_preview"));
        grid->addWidget(new QLabel(QStringLiteral("预览：")), row, 0);
        grid->addWidget(preview, row++, 1);
        const auto resolved = [this, rootDirectory, extension, manual](const QString& text, QString& error) {
            return savePreviewPath(text, rootDirectory(), extension, manual, *settingsStore_, error);
        };
        auto* open = manual ? nullptr : new QPushButton(QStringLiteral("打开文件夹"), section);
        if (open) open->setObjectName(QString::fromLatin1(key) + QStringLiteral("_open_folder"));
        const auto refresh = [field, preview, open, resolved, manual]() {
            QString error;
            const QFileInfo target(resolved(field->text(), error));
            const bool valid = error.isEmpty();
            preview->setText(valid ? (manual ? target.fileName() : QDir::toNativeSeparators(target.filePath())) : error);
            preview->setToolTip(valid ? QDir::toNativeSeparators(target.filePath()) : error);
            const QString errColor = resolveWidgetSurfaceTokens(preview).dark
                ? QStringLiteral("#f87171") : QStringLiteral("#c5221f");
            preview->setStyleSheet(valid ? QString{} : QStringLiteral("color:%1;").arg(errColor));
            if (open) open->setEnabled(valid && QFileInfo(target.absolutePath()).isDir());
        };
        refresh();
        connect(field, &QLineEdit::textChanged, preview, refresh);
        connect(directory, &QLineEdit::textChanged, preview, refresh);
        syncUiCallbacks_.push_back(refresh);
        connect(field, &QLineEdit::editingFinished, this, [this, &value, field, resolved]() {
            const auto edited = field->text().trimmed();
            if (edited.toStdString() == value) return;
            QString error;
            if (resolved(edited, error).isEmpty()) {
                showStatus(QStringLiteral("设置未应用：%1").arg(error));
                return;
            }
            value = edited.toStdString();
            notifyFieldMutated();
        });

        if (manual) {
            auto* remember = bindBool(staging, "save_remember_extension", QStringLiteral("记住上次使用的扩展名"), data_.save_remember_extension);
            grid->addWidget(remember, row++, 0, 1, 2);
        } else {
            auto* toolbar = new QWidget(section);
            auto* buttons = new QHBoxLayout(toolbar);
            buttons->setContentsMargins(0, 0, 0, 0);
            buttons->addWidget(new QLabel(QStringLiteral("如果文件存在："), toolbar));
            buttons->addWidget(bindIntCombo(staging, conflictKey, {}, *conflictValue, conflicts));
            buttons->addStretch();
            auto* change = new QPushButton(QStringLiteral("更改文件夹"), toolbar);
            buttons->addWidget(open);
            buttons->addWidget(change);
            grid->addWidget(toolbar, row++, 0, 1, 2);
            connect(open, &QPushButton::clicked, this, [field, resolved]() {
                QString error;
                const auto target = resolved(field->text(), error);
                if (target.isEmpty()) return;
                const auto folder = QFileInfo(target).absolutePath();
                if (QFileInfo(folder).isDir()) QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
            });
            connect(change, &QPushButton::clicked, this, [this, field, preview, resolved, extension, captureDirectory]() {
                QString error;
                const auto target = resolved(field->text(), error);
                const auto initial = target.isEmpty() ? captureDirectory() : QFileInfo(target).absolutePath();
                const auto selected = QFileDialog::getExistingDirectory(this, QStringLiteral("更改文件夹"), initial,
                    QFileDialog::DontUseNativeDialog | QFileDialog::ShowDirsOnly);
                if (selected.isEmpty()) return;
                const auto folder = storagePath(selected, *settingsStore_, QStringLiteral("保存目录"), error);
                if (folder.isEmpty()) {
                    preview->setText(error);
                    return;
                }
                auto filename = QDir::fromNativeSeparators(field->text()).section(u'/', -1);
                if (filename.isEmpty()) filename = QStringLiteral("Swooframe_$yyyy-MM-dd_HH-mm-ss$.") + extension;
                field->setText(QDir::toNativeSeparators(QDir(folder).filePath(filename)));
                emit field->editingFinished();
            });
        }

        if (kind == SaveKind::Automatic) {
            auto* bar = new QWidget(section);
            auto* controls = new QHBoxLayout(bar);
            controls->setContentsMargins(0, 0, 0, 0);
            auto* cleanup = bindBool(staging, "save_auto_cleanup", QStringLiteral("自动清理早于"), data_.save_auto_cleanup);
            auto* days = new QSpinBox(bar);
            days->setMinimumWidth(98);
            days->setRange(1, 365);
            days->setValue(data_.save_auto_days);
            connect(days, &QSpinBox::valueChanged, this, [this](int selected) {
                data_.save_auto_days = selected;
                notifyFieldMutated();
            });
            registerBoundWidget("save_auto_days", days, [this, days]() { days->setValue(data_.save_auto_days); });
            controls->addWidget(cleanup);
            controls->addWidget(days);
            controls->addWidget(new QLabel(QStringLiteral("天"), bar));
            controls->addStretch();
            controls->addWidget(new QLabel(QStringLiteral("保存类型："), bar));
            bindFlags(staging, "save_auto_types", {}, data_.save_auto_types,
                {{QStringLiteral("复制"), 1}, {QStringLiteral("贴图"), 2}, {QStringLiteral("文字识别"), 4},
                 {QStringLiteral("翻译"), 8}, {QStringLiteral("保存"), 16}, {QStringLiteral("长截图"), 32}, {QStringLiteral("截图"), 64}});
            controls->addWidget(findFieldWidget("save_auto_types"));
            days->setEnabled(data_.save_auto_cleanup);
            connect(cleanup, &QCheckBox::toggled, days, &QWidget::setEnabled);
            syncUiCallbacks_.push_back([this, days]() { days->setEnabled(data_.save_auto_cleanup); });
            grid->addWidget(bar, row, 0, 1, 2);
        }
        card->addRow(section);
    };

    rows = addSectionCard(page, QStringLiteral("手动保存"));
    section(rows, SaveKind::Manual, "save_manual_template", data_.save_manual_template, nullptr, nullptr);
    rows = addSectionCard(page, QStringLiteral("快速保存"));
    section(rows, SaveKind::Quick, "save_quick_template", data_.save_quick_template, "save_quick_conflict", &data_.save_quick_conflict);
    rows = addSectionCard(page, QStringLiteral("快速录制"));
    enableGroup(rows, "save_quick_recording_enabled", QStringLiteral("快速录制"), data_.save_quick_recording_enabled);
    section(rows, SaveKind::Recording, "save_quick_recording_template", data_.save_quick_recording_template,
            "save_quick_recording_conflict", &data_.save_quick_recording_conflict);
    rows = addSectionCard(page, QStringLiteral("自动保存"));
    enableGroup(rows, "save_auto_enabled", QStringLiteral("自动保存"), data_.save_auto_enabled);
    section(rows, SaveKind::Automatic, "save_auto_template", data_.save_auto_template, "save_auto_conflict", &data_.save_auto_conflict);
}

bool SettingsDialogShell::applyPendingSaveEdits() {
    auto candidate = data_;
    const auto directory = fieldControl<QLineEdit>("capture_directory")->text().trimmed();
    candidate.capture_directory = directory.toStdString();
    const auto root = directory.isEmpty()
        ? QString::fromStdU16String((settingsStore_->storagePolicy().dataDirectory / "captures").u16string())
        : directory;
    struct TemplateField {
        const char* key;
        std::string& value;
        QString root;
        QString extension;
        bool manual = false;
    };
    const auto imageExtension = QStringLiteral("png");
    const TemplateField templates[]{
        {"save_manual_template", candidate.save_manual_template, root, imageExtension, true},
        {"save_quick_template", candidate.save_quick_template, root, imageExtension},
        {"save_quick_recording_template", candidate.save_quick_recording_template, root, QStringLiteral("mp4")},
        {"save_auto_template", candidate.save_auto_template, QDir(root).filePath(QStringLiteral("SwooframeAutoSave")), imageExtension},
    };
    for (const auto& item : templates) {
        const auto text = fieldControl<QLineEdit>(item.key)->text().trimmed();
        QString error;
        if (savePreviewPath(text, item.root, item.extension, item.manual, *settingsStore_, error).isEmpty()) {
            showStatus(QStringLiteral("设置未应用：%1").arg(error));
            return false;
        }
        item.value = text.toStdString();
    }
    if (candidate == data_) return true;
    data_ = candidate;
    notifyFieldMutated();
    return data_ == candidate;
}

void SettingsDialogShell::buildTransfer() {
    auto* page = addNavigationPage(QStringLiteral("导出/导入"));
    auto* rows = addSectionCard(page, QStringLiteral("导出/导入"));
    const auto dataPath = QString::fromStdWString(settingsStore_->storagePolicy().dataDirectory.wstring());
    const auto backup = QDir(dataPath).filePath(QStringLiteral("settings-before-import.json"));
    auto* actions = new QWidget();
    auto* layout = new QGridLayout(actions);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setVerticalSpacing(8);
    auto* exportButton = new QPushButton(QStringLiteral("导出配置"), actions);
    auto* importButton = new QPushButton(QStringLiteral("导入配置"), actions);
    layout->addWidget(exportButton, 1, 0);
    layout->addWidget(importButton, 1, 1);
    layout->setColumnStretch(1, 1);
    rows->addRow(actions);
    auto* restore = new QPushButton(QStringLiteral("恢复导入前备份"));
    restore->setEnabled(QFileInfo(backup).isFile());
    rows->addRow(restore);
    bindBool(rows, "settings_nondefault_plain", QStringLiteral("非默认设置项不加粗显示"), data_.settings_nondefault_plain);
    addHint(rows, QStringLiteral("配置文件保存在本地数据目录。导出会剥离密钥，导入会保留当前桌面显示模式。"));
    auto feedback = [this](bool ok, const QString& success, const QString& failure) {
        showStatus(ok ? success : failure);
    };
    connect(exportButton, &QPushButton::clicked, this, [this, dataPath, feedback]() {
        QString filter;
        auto file = QFileDialog::getSaveFileName(this, QStringLiteral("导出配置"),
            QDir(dataPath).filePath(QStringLiteral("Swooframe-settings.json")),
            QStringLiteral("Swooframe JSON (*.json);;Swooframe 配置 (*.pixconf)"), &filter, QFileDialog::DontUseNativeDialog);
        if (file.isEmpty()) return;
        if (!file.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive) && !file.endsWith(QStringLiteral(".pixconf"), Qt::CaseInsensitive)) {
            file += filter.contains(QStringLiteral("*.pixconf")) ? QStringLiteral(".pixconf") : QStringLiteral(".json");
        }
        feedback(exportPixconfFile(file), QStringLiteral("配置已导出（不含 API 密钥）。"), QStringLiteral("导出配置失败。"));
    });
    connect(importButton, &QPushButton::clicked, this, [this, dataPath, backup, restore, feedback]() {
        const auto file = QFileDialog::getOpenFileName(this, QStringLiteral("导入配置"), dataPath,
            QStringLiteral("本地配置 (*.json *.pixconf);;Swooframe JSON (*.json);;Swooframe 配置 (*.pixconf)"),
            nullptr, QFileDialog::DontUseNativeDialog);
        if (file.isEmpty()) return;
        feedback(importPixconfFile(file), QStringLiteral("配置已导入并保留原桌面显示模式。关闭配置窗口时保存。"), QStringLiteral("导入配置失败。"));
        restore->setEnabled(QFileInfo(backup).isFile());
    });
    connect(restore, &QPushButton::clicked, this, [this, backup, feedback]() {
        feedback(importPixconfFile(backup), QStringLiteral("已恢复导入前的设置。关闭配置窗口时保存。"), QStringLiteral("恢复配置失败。"));
    });
}

}  // namespace swooframe::ui
