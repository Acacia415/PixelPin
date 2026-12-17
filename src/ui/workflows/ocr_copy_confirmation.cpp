#include "ui/workflows/ocr_split_window.hpp"

#include <algorithm>

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>

#include "swooframe/contracts/i_settings_store.hpp"
#include "ui/foundation/ocr_window_preferences.hpp"
#include "ui/overlay/selection_info_bar.hpp"

namespace swooframe::ui {
void OcrSplitWindow::loadWindowPreferences(contracts::ISettingsStore* store) {
    windowPreferencesStore_ = store;
    const auto options = loadOcrWindowPreferences(store);
    const int layout = std::clamp(options.value("layout").toInt(settings_.ocr_layout), 0, 2);
    const int punctuation = std::clamp(options.value("punctuation").toInt(settings_.ocr_punctuation), 0, 2);
    const int vertical = std::clamp(options.value("vertical_order").toInt(), 0, 1);
    const bool changed = layout != layoutMode_ || punctuation != punctuationMode_ || vertical != verticalOrder_;
    verticalOrder_ = vertical;
    imagePane_->textLayer().setVerticalOrder(verticalOrder_);
    layoutMode_ = layout;
    punctuationMode_ = punctuation;
    fontSizeLevel_ = std::clamp(options.value("font_size").toInt(), -1, 1);
    highlightSelection_ = options.value("highlight_selection").toBool(true);
    copyOnClose_ = options.value("copy_on_close").toBool(false);
    closeAfterAll_ = options.value("close_after_all").toBool(true);
    closeAfterSelection_ = options.value("close_after_selection").toBool(false);
    const bool showOriginal = options.value("show_original").toBool(true);
    const bool topmost = options.value("topmost").toBool(true);
    const auto choose = [](QComboBox* control, int value) {
        const QSignalBlocker block(control);
        control->setCurrentIndex(control->findData(value));
    };
    const auto check = [](QAbstractButton* control, bool value) {
        const QSignalBlocker block(control);
        control->setChecked(value);
    };
    choose(layoutCombo_, layoutMode_);
    choose(punctuationCombo_, punctuationMode_);
    choose(verticalCombo_, verticalOrder_);
    choose(fontSizeCombo_, fontSizeLevel_);
    check(highlightCheck_, highlightSelection_);
    check(closeAfterAllCheck_, closeAfterAll_);
    check(closeAfterSelectionCheck_, closeAfterSelection_);
    check(copyOnCloseCheck_, copyOnClose_);
    check(closeSourceCheck_, options.value("close_source_pin").toBool(false));
    check(showOriginalCheck_, showOriginal);
    check(topmostButton_, topmost);
    setShowOriginalPane(showOriginal);
    if (windowFlags().testFlag(Qt::WindowStaysOnTopHint) != topmost) setTopmostWindow(topmost);
    applyTextFont();
    if (!highlightSelection_) imagePane_->setHighlightIndices({});
    if (changed && currentResult_.ok) rebuildFormattedDocument();
    else applyEditorExtraSelections();
}

void OcrSplitWindow::configureCopyConfirmation(int flag, const QString& initialText, contracts::ISettingsStore* store) {
    confirmationFlag_ = flag;
    confirmationStore_ = store;
    loadWindowPreferences(store);
    closeSourceCheck_->setVisible(flag == 4);
    if (flag != 2) return;

    setShowOriginalPane(false);
    showOriginalCheck_->hide();
    layoutCombo_->hide();
    languageCombo_->hide();
    languageLabel_->hide();
    if (auto* hint = findChild<QLabel*>(QStringLiteral("ocrLinkedSelectionHint"))) hint->hide();
    editor_->setPlainText(initialText);
    copyButton_->setEnabled(!initialText.isEmpty());
    rightStack_->setCurrentIndex(0);
    statusLabel_->setText(QStringLiteral("识别完成"));
}

void OcrSplitWindow::closeEvent(QCloseEvent* event) {
    if (request_) {
        request_->request_stop();
        request_.reset();
    }
    if (!confirmationClosing_) {
        confirmationClosing_ = true;
        if (copyOnClose_ && !copiedBeforeClosing_) copyActiveText();
        if (confirmationFlag_ && confirmationStore_ && directCopySwitch_->isChecked()) {
            auto next = confirmationStore_->current();
            next.ocr_confirmation &= ~confirmationFlag_;
            (void)confirmationStore_->save(next);
        }
    }
    GlassDialog::closeEvent(event);
}

}  // namespace swooframe::ui
