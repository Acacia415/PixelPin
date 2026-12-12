#include "ui/workflows/ocr_split_window.hpp"

#include <algorithm>

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLockFile>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QStackedWidget>

#include "pixelpin/contracts/i_settings_store.hpp"
#include "ui/overlay/selection_info_bar.hpp"

namespace pixelpin::ui {
namespace {

QString optionPath(const contracts::ISettingsStore* store, const char* file) {
    if (!store) return {};
    const auto path = store->storagePolicy().dataDirectory / file;
    return store->isStoragePathAllowed(path, true) ? QString::fromStdU16String(path.u16string()) : QString{};
}

QJsonObject readOptions(const QString& path) {
    if (path.isEmpty()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 8192) return {};
    return QJsonDocument::fromJson(file.read(8192)).object();
}

void writeCloseSource(const contracts::ISettingsStore* store, bool checked) {
    const QString path = optionPath(store, "ocr_window.json");
    const QString lockPath = optionPath(store, "ocr_window.json.lock");
    if (path.isEmpty() || lockPath.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return;
    QLockFile lock(lockPath);
    if (!lock.tryLock(500)) return;
    auto values = readOptions(path);
    values.insert(QStringLiteral("close_source_pin"), checked);
    const QByteArray data = QJsonDocument(values).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (data.size() <= 8192 && file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) file.commit();
}

}  // namespace

void OcrSplitWindow::loadWindowPreferences(contracts::ISettingsStore* store) {
    const auto options = readOptions(optionPath(store, "ocr_window.json"));
    const int layout = std::clamp(options.value("layout").toInt(settings_.ocr_layout), 0, 2);
    const int punctuation = std::clamp(options.value("punctuation").toInt(settings_.ocr_punctuation), 0, 2);
    const bool changed = layout != layoutMode_ || punctuation != punctuationMode_;
    layoutMode_ = layout;
    punctuationMode_ = punctuation;
    layoutCombo_->setCurrentIndex(layoutMode_);
    copyOnClose_ = options.value(QStringLiteral("copy_on_close")).toBool(false);
    closeAfterAll_ = options.value(QStringLiteral("close_after_all")).toBool(true);
    closeAfterSelection_ = options.value(QStringLiteral("close_after_selection")).toBool(false);
    setTopmostWindow(options.value(QStringLiteral("topmost")).toBool(true));
    showOriginalCheck_->setChecked(options.value(QStringLiteral("show_original")).toBool(true));
    if (changed && currentResult_.ok) rebuildFormattedDocument();
}

void OcrSplitWindow::configureCopyConfirmation(int flag, const QString& initialText, contracts::ISettingsStore* store) {
    confirmationFlag_ = flag;
    confirmationStore_ = store;
    loadWindowPreferences(store);
    const auto options = readOptions(optionPath(store, "ocr_window.json"));

    const bool selectedOnly = flag == 2;
    closeSourceCheck_->setVisible(flag == 4);
    if (flag == 4) {
        closeSourceCheck_->setChecked(options.value(QStringLiteral("close_source_pin")).toBool(false));
        connect(closeSourceCheck_, &QCheckBox::toggled, this, [store](bool checked) { writeCloseSource(store, checked); });
    }
    const bool showSource = !selectedOnly && options.value(QStringLiteral("show_original")).toBool(true);
    showOriginalCheck_->setChecked(showSource);
    setShowOriginalPane(showSource);
    if (!selectedOnly) return;

    showOriginalCheck_->hide();
    layoutCombo_->hide();
    languageCombo_->hide();
    languageLabel_->hide();
    if (auto* hint = findChild<QLabel*>(QStringLiteral("ocrLinkedSelectionHint"))) hint->hide();
    editor_->setPlainText(initialText);
    copyButton_->setEnabled(!initialText.isEmpty());
    rightStack_->setCurrentWidget(editor_);
    statusLabel_->setText(QStringLiteral("识别完成"));
}

void OcrSplitWindow::closeEvent(QCloseEvent* event) {
    if (request_) {
        request_->request_stop();
        request_.reset();
    }
    if (confirmationFlag_ && !confirmationClosing_) {
        confirmationClosing_ = true;
        if (copyOnClose_ && !copiedBeforeClosing_) copyActiveText();
        if (confirmationStore_ && directCopySwitch_->isChecked()) {
            auto next = confirmationStore_->current();
            next.ocr_confirmation &= ~confirmationFlag_;
            (void)confirmationStore_->save(next);
        }
    }
    GlassDialog::closeEvent(event);
}

}  // namespace pixelpin::ui
