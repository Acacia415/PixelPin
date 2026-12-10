#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QMenu>
#include <QToolButton>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

#include "ui/overlay/overlay_save_dialog.hpp"

namespace pixelpin::ui {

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
        toggle->setStyleSheet(QStringLiteral("font-size:20px;"));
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
        const auto suffixes = video ? QStringList{QStringLiteral("mp4"), QStringLiteral("gif"), QStringLiteral("webp")}
            : QStringList{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("webp"), QStringLiteral("bmp"), QStringLiteral("avif")};
        const auto rootDirectory = [captureDirectory, kind]() {
            const auto root = captureDirectory();
            return kind == SaveKind::Automatic ? QDir(root).filePath(QStringLiteral("PixelPinAutoSave")) : root;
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

        auto* field = bindString(staging, key, {}, value);
        field->setMaxLength(8192);
        field->setPlaceholderText(manual ? QStringLiteral("PixelPin_$yyyy-MM-dd_HH-mm-ss$.png")
                                         : QStringLiteral("默认使用截图保存目录"));
        auto* editor = new QWidget(section);
        auto* box = new QHBoxLayout(editor);
        box->setContentsMargins(0, 0, 0, 0);
        box->setSpacing(0);
        box->addWidget(field, 1);
        auto* suffix = new QToolButton(editor);
        suffix->setFixedWidth(78);
        suffix->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(suffix);
        for (const auto& ext : suffixes) {
            auto* option = menu->addAction(u'.' + ext);
            connect(option, &QAction::triggered, editor, [field, ext, suffixes, rootDirectory, manual]() {
                auto text = field->text().trimmed();
                if (text.isEmpty()) text = manual ? QStringLiteral("PixelPin_$yyyy-MM-dd_HH-mm-ss$")
                    : QDir(rootDirectory()).filePath(QStringLiteral("PixelPin_$yyyy-MM-dd_HH-mm-ss$"));
                if (text.endsWith(u'/') || text.endsWith(u'\\')) text += QStringLiteral("PixelPin_$yyyy-MM-dd_HH-mm-ss$");
                const auto previous = QFileInfo(text).suffix();
                if (suffixes.contains(previous.toLower())) text.chop(previous.size() + 1);
                field->setText(text + u'.' + ext);
                emit field->editingFinished();
            });
        }
        suffix->setMenu(menu);
        box->addWidget(suffix);
        grid->addWidget(new QLabel(manual ? QStringLiteral("文件名：") : QStringLiteral("路径：")), row, 0);
        grid->addWidget(editor, row++, 1);
        auto* preview = new QLineEdit(section);
        preview->setReadOnly(true);
        preview->setObjectName(QString::fromLatin1(key) + QStringLiteral("_preview"));
        grid->addWidget(new QLabel(QStringLiteral("预览：")), row, 0);
        grid->addWidget(preview, row++, 1);
        const auto refresh = [field, suffix, preview, suffixes, rootDirectory, manual]() {
            const auto raw = field->text().trimmed();
            const QFileInfo file(raw);
            const auto extension = file.suffix().toLower();
            const bool hasSuffix = suffixes.contains(extension);
            const auto ext = hasSuffix ? extension : suffixes.front();
            const bool folderOnly = raw.endsWith(u'\\') || raw.endsWith(u'/');
            const auto filename = expandSaveFilenameTemplate(folderOnly ? QString() : file.fileName(), ext) + u'.' + ext;
            const auto folder = folderOnly ? raw : file.path();
            const auto output = manual ? filename : QDir(QDir::isAbsolutePath(folder) ? folder : QDir(rootDirectory()).filePath(folder)).filePath(filename);
            preview->setText(QDir::toNativeSeparators(QDir::cleanPath(output)));
            preview->setToolTip(preview->text());
            suffix->setText(hasSuffix ? u'.' + extension : QString());
        };
        refresh();
        connect(field, &QLineEdit::textChanged, preview, refresh);
        connect(directory, &QLineEdit::textChanged, preview, refresh);
        syncUiCallbacks_.push_back(refresh);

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
            auto* open = new QPushButton(QStringLiteral("打开文件夹"), toolbar);
            auto* change = new QPushButton(QStringLiteral("更改文件夹"), toolbar);
            buttons->addWidget(open);
            buttons->addWidget(change);
            grid->addWidget(toolbar, row++, 0, 1, 2);
            connect(open, &QPushButton::clicked, this, [preview]() {
                QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(preview->text()).absolutePath()));
            });
            connect(change, &QPushButton::clicked, this, [this, field, preview]() {
                const auto folder = QFileDialog::getExistingDirectory(this, QStringLiteral("更改文件夹"), QFileInfo(preview->text()).absolutePath());
                if (folder.isEmpty()) return;
                const auto raw = field->text();
                const auto filename = raw.endsWith(u'/') || raw.endsWith(u'\\') ? QString() : QFileInfo(raw).fileName();
                field->setText(QDir::toNativeSeparators(QDir(folder).filePath(filename)));
                emit field->editingFinished();
            });
        }

        if (kind == SaveKind::Automatic) {
            auto* bar = new QWidget(section);
            auto* controls = new QHBoxLayout(bar);
            controls->setContentsMargins(0, 0, 0, 0);
            auto* cleanup = bindBool(staging, "save_auto_cleanup", QStringLiteral("自动清理早于"), data_.save_auto_cleanup);
            auto* days = bindInt(staging, "save_auto_days", {}, data_.save_auto_days, 1, 365);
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

void SettingsDialogShell::buildTransfer() {
    auto* page = addNavigationPage(QStringLiteral("导出/导入"));
    auto* rows = addSectionCard(page, QStringLiteral("导出/导入"));
    const auto dataPath = QString::fromStdWString(settingsStore_->storagePolicy().dataDirectory.wstring());
    const auto backup = QDir(dataPath).filePath(QStringLiteral("settings-before-import.json"));
    auto* actions = new QWidget();
    auto* layout = new QHBoxLayout(actions);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* exportButton = new QPushButton(QStringLiteral("导出配置"), actions);
    auto* importButton = new QPushButton(QStringLiteral("导入配置"), actions);
    layout->addWidget(exportButton, 1);
    layout->addWidget(importButton);
    rows->addRow(actions);
    auto* restore = new QPushButton(QStringLiteral("恢复导入前备份"));
    restore->setEnabled(QFileInfo::exists(backup));
    rows->addRow(restore);
    bindBool(rows, "settings_nondefault_plain", QStringLiteral("非默认设置项不加粗显示"), data_.settings_nondefault_plain);
    addHint(rows, QStringLiteral("配置文件保存在本地数据目录。导出会剥离密钥，导入会保留当前桌面显示模式。"));
    auto feedback = [this](bool ok, const QString& success, const QString& failure) {
        showStatus(ok ? success : failure);
    };
    connect(exportButton, &QPushButton::clicked, this, [this, dataPath, feedback]() {
        QString filter;
        auto file = QFileDialog::getSaveFileName(this, QStringLiteral("导出配置"),
            QDir(dataPath).filePath(QStringLiteral("PixelPin-settings.json")),
            QStringLiteral("PixelPin JSON (*.json);;PixPin 配置 (*.pixconf)"), &filter, QFileDialog::DontUseNativeDialog);
        if (file.isEmpty()) return;
        if (!file.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive) && !file.endsWith(QStringLiteral(".pixconf"), Qt::CaseInsensitive)) {
            file += filter.contains(QStringLiteral("*.pixconf")) ? QStringLiteral(".pixconf") : QStringLiteral(".json");
        }
        feedback(exportPixconfFile(file), QStringLiteral("配置已导出（不含 API 密钥）。"), QStringLiteral("导出配置失败。"));
    });
    connect(importButton, &QPushButton::clicked, this, [this, dataPath, backup, restore, feedback]() {
        const auto file = QFileDialog::getOpenFileName(this, QStringLiteral("导入配置"), dataPath,
            QStringLiteral("本地配置 (*.json *.pixconf);;PixelPin JSON (*.json);;PixPin 配置 (*.pixconf)"),
            nullptr, QFileDialog::DontUseNativeDialog);
        if (file.isEmpty()) return;
        feedback(importPixconfFile(file), QStringLiteral("配置已导入并保留原桌面显示模式。"), QStringLiteral("导入配置失败。"));
        restore->setEnabled(QFileInfo::exists(backup));
    });
    connect(restore, &QPushButton::clicked, this, [this, backup, feedback]() {
        feedback(importPixconfFile(backup), QStringLiteral("已恢复导入前配置。"), QStringLiteral("恢复配置失败。"));
    });
}

}  // namespace pixelpin::ui
