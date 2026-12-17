#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"
#include "custom_shortcut_actions.hpp"
#include "shortcut_exclusion_model.hpp"

#include <algorithm>
#include <vector>

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/glass_caption_bar.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {
namespace {

using namespace shortcut_exclusions;

class ShortcutExclusionDialog final : public GlassDialog {
public:
    ShortcutExclusionDialog(
        QWidget* parent, std::vector<ExclusionEntry> initial, std::vector<ActionChoice> choices,
        const QString& effect, const QColor& accent, bool dark)
        : GlassDialog(parent, effect, accent, dark), rules_(std::move(initial)), choices_(std::move(choices)) {
        setThemedCaption(true);
        setObjectName(QStringLiteral("shortcutExclusionDialog"));
        setWindowTitle(QStringLiteral("按程序禁用全局快捷键"));
        setMinimumSize(710, 490);

        auto* root = new QVBoxLayout();
        if (needsGlassCaption()) {
            auto* caption = new GlassCaptionBar(this, false);
            enableGlassWindowFrame(caption, true);
            auto* frame = new QVBoxLayout(this);
            frame->setContentsMargins(0, 0, 0, 0);
            frame->setSpacing(0);
            frame->addWidget(caption);
            root->setContentsMargins(16, 10, 16, 14);
            frame->addLayout(root, 1);
        } else {
            setLayout(root);
            root->setContentsMargins(16, 14, 16, 14);
        }
        root->setSpacing(12);

        auto* hint = new QLabel(QStringLiteral(
            "指定程序处于前台时自动释放全局快捷键，切回其他窗口自动恢复；"
            "可为每个程序单独勾选仍需保留的快捷键（例如在 acad.exe 中仅保留截图）。"));
        hint->setProperty("settingsMuted", true);
        hint->setWordWrap(true);
        root->addWidget(hint);

        auto* columns = new QHBoxLayout();
        columns->setSpacing(12);
        root->addLayout(columns, 1);

        leftCard_ = new GlassCard(this, effect, dark);
        leftCard_->setMinimumWidth(280);
        auto* leftLayout = new QVBoxLayout(leftCard_);
        leftLayout->setContentsMargins(12, 12, 12, 12);
        leftLayout->setSpacing(8);

        auto* leftTitle = new QLabel(QStringLiteral("排除程序列表"), leftCard_);
        QFont titleFont = leftTitle->font();
        titleFont.setBold(true);
        leftTitle->setFont(titleFont);
        leftLayout->addWidget(leftTitle);

        processCombo_ = new QComboBox(leftCard_);
        processCombo_->setObjectName(QStringLiteral("shortcutExclusionProcessCombo"));
        processCombo_->setEditable(true);
        processCombo_->setInsertPolicy(QComboBox::NoInsert);
        if (auto* le = processCombo_->lineEdit()) {
            le->setPlaceholderText(QStringLiteral("输入或选择，如 acad.exe"));
        }
        leftLayout->addWidget(processCombo_);

        auto* addRow = new QHBoxLayout();
        addRow->setSpacing(8);
        auto* addBtn = new QPushButton(QStringLiteral("添加程序"), leftCard_);
        addBtn->setObjectName(QStringLiteral("addExcludedProcessButton"));
        auto* refreshBtn = new QPushButton(QStringLiteral("刷新进程"), leftCard_);
        refreshBtn->setObjectName(QStringLiteral("refreshExcludedProcessButton"));
        addRow->addWidget(addBtn, 1);
        addRow->addWidget(refreshBtn);
        leftLayout->addLayout(addRow);

        processList_ = new QListWidget(leftCard_);
        processList_->setObjectName(QStringLiteral("shortcutExclusionProcessList"));
        processList_->setSpacing(2);
        leftLayout->addWidget(processList_, 1);
        applyListTheme();

        auto* removeRow = new QHBoxLayout();
        removeBtn_ = new QPushButton(QStringLiteral("移除所选"), leftCard_);
        removeBtn_->setObjectName(QStringLiteral("removeExcludedProcessButton"));
        removeBtn_->setProperty("DangerButton", true);
        removeRow->addWidget(removeBtn_);
        removeRow->addStretch(1);
        leftLayout->addLayout(removeRow);
        columns->addWidget(leftCard_, 4);

        rightCard_ = new GlassCard(this, effect, dark);
        auto* rightLayout = new QVBoxLayout(rightCard_);
        rightLayout->setContentsMargins(14, 12, 14, 12);
        rightLayout->setSpacing(8);

        ruleHeader_ = new QLabel(rightCard_);
        ruleHeader_->setObjectName(QStringLiteral("shortcutExclusionRuleHeader"));
        ruleHeader_->setFont(titleFont);
        rightLayout->addWidget(ruleHeader_);

        auto* keepHint = new QLabel(QStringLiteral("默认禁用全部全局快捷键；勾选下方在此程序中仍保持生效的快捷键："), rightCard_);
        keepHint->setProperty("settingsMuted", true);
        keepHint->setWordWrap(true);
        rightLayout->addWidget(keepHint);

        auto* rightTools = new QHBoxLayout();
        clearKeptBtn_ = new QPushButton(QStringLiteral("全部禁用（清空保留项）"), rightCard_);
        clearKeptBtn_->setObjectName(QStringLiteral("clearKeptShortcutsButton"));
        rightTools->addWidget(clearKeptBtn_);
        rightTools->addStretch(1);
        rightLayout->addLayout(rightTools);

        auto* scroll = new QScrollArea(rightCard_);
        scroll->setObjectName(QStringLiteral("shortcutExclusionKeepScroll"));
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setAutoFillBackground(false);
        scroll->viewport()->setAutoFillBackground(false);
        auto* host = new QWidget(scroll);
        host->setAutoFillBackground(false);
        auto* hostLayout = new QVBoxLayout(host);
        hostLayout->setContentsMargins(2, 4, 6, 4);
        hostLayout->setSpacing(8);
        for (const auto& choice : choices_) {
            const QString suffix = choice.chord.isEmpty() ? QStringLiteral("未绑定") : choice.chord;
            auto* cb = new SettingsCheckBox(QStringLiteral("%1  (%2)").arg(choice.label, suffix), host);
            cb->setProperty("shortcutField", choice.key);
            connect(cb, &QCheckBox::toggled, this, [this, key = choice.key](bool checked) { onKeepToggled(key, checked); });
            hostLayout->addWidget(cb);
            keepChecks_.push_back(cb);
        }
        hostLayout->addStretch(1);
        scroll->setWidget(host);
        rightLayout->addWidget(scroll, 1);
        columns->addWidget(rightCard_, 6);

        auto* footer = new QHBoxLayout();
        footer->setSpacing(8);
        auto* clearAll = new QPushButton(QStringLiteral("清空全部"), this);
        clearAll->setObjectName(QStringLiteral("clearAllExclusionsButton"));
        clearAll->setProperty("DangerButton", true);
        auto* cancel = new QPushButton(QStringLiteral("取消"), this);
        auto* accept = new QPushButton(QStringLiteral("确定"), this);
        accept->setDefault(true);
        footer->addWidget(clearAll);
        footer->addStretch(1);
        footer->addWidget(cancel);
        footer->addWidget(accept);
        root->addLayout(footer);

        refreshRunningProcesses();
        rebuildProcessList(rules_.empty() ? -1 : 0);

        connect(addBtn, &QPushButton::clicked, this, [this]() { addProcessFromInput(); });
        if (auto* le = processCombo_->lineEdit()) {
            connect(le, &QLineEdit::returnPressed, this, [this]() { addProcessFromInput(); });
        }
        connect(refreshBtn, &QPushButton::clicked, this, [this]() { refreshRunningProcesses(); });
        connect(processList_, &QListWidget::currentRowChanged, this, [this](int row) { syncRightPane(row); });
        connect(removeBtn_, &QPushButton::clicked, this, [this]() {
            const int row = processList_->currentRow();
            if (row < 0 || row >= int(rules_.size())) return;
            rules_.erase(rules_.begin() + row);
            rebuildProcessList(rules_.empty() ? -1 : std::min(row, int(rules_.size()) - 1));
        });
        connect(clearKeptBtn_, &QPushButton::clicked, this, [this]() {
            const int row = processList_->currentRow();
            if (row < 0 || row >= int(rules_.size())) return;
            rules_[static_cast<std::size_t>(row)].keep.clear();
            syncRightPane(row);
            if (auto* item = processList_->item(row)) item->setText(formatRuleBadge(rules_[static_cast<std::size_t>(row)]));
        });
        connect(clearAll, &QPushButton::clicked, this, [this]() {
            rules_.clear();
            rebuildProcessList(-1);
        });
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(accept, &QPushButton::clicked, this, &QDialog::accept);
    }

    [[nodiscard]] const std::vector<ExclusionEntry>& rules() const noexcept { return rules_; }

protected:
    void onGlassAppearanceChanged() override {
        if (leftCard_) leftCard_->setGlassAppearance(glassEffect(), explicitDark());
        if (rightCard_) rightCard_->setGlassAppearance(glassEffect(), explicitDark());
        applyListTheme();
    }

private:
    void applyListTheme() {
        if (!processList_) return;
        const auto t = deriveSurfaceTokens(
            glassAccentColor(), isEffectiveAppDark(explicitDark()), isFrostedGlassEffect(glassEffect()));
        processList_->setStyleSheet(QStringLiteral(
            "QListWidget {background:%1; border:1px solid %2; border-radius:8px; padding:4px; outline:0;}"
            "QListWidget::item {padding:7px 9px; border-radius:6px; color:%3;}"
            "QListWidget::item:hover {background:%4; color:%3;}"
            "QListWidget::item:selected, QListWidget::item:selected:!active {background:%5; color:%6; font-weight:600;}")
            .arg(colorToCssRgba(t.controlTop), colorToCssRgba(t.controlBorder), colorToCssRgba(t.textPrimary),
                 colorToCssRgba(t.buttonHoverBg), colorToCssRgba(t.navSelectedBg), colorToCssRgba(t.navSelectedFg)));
    }
    void refreshRunningProcesses() {
        const QString typed = processCombo_->currentText();
        const QSignalBlocker blocker(processCombo_);
        processCombo_->clear();
        for (const auto& name : runningProcessNames()) processCombo_->addItem(name);
        processCombo_->setEditText(typed);
    }

    void addProcessFromInput() {
        const auto parts = processCombo_->currentText().split(QRegularExpression(QStringLiteral("[,;]+")), Qt::SkipEmptyParts);
        int focusRow = -1;
        for (const auto& part : parts) {
            const QString proc = normalizeProcessInput(part);
            const QString key = processMatchKey(proc);
            if (key.isEmpty()) continue;
            int found = -1;
            for (int i = 0; i < int(rules_.size()); ++i) {
                if (processMatchKey(rules_[static_cast<std::size_t>(i)].process) == key) { found = i; break; }
            }
            if (found >= 0) {
                focusRow = found;
            } else {
                rules_.push_back({proc, {}});
                focusRow = int(rules_.size()) - 1;
            }
        }
        if (focusRow >= 0) {
            processCombo_->setEditText({});
            rebuildProcessList(focusRow);
        }
    }

    void rebuildProcessList(int selectRow) {
        const QSignalBlocker blocker(processList_);
        processList_->clear();
        for (const auto& rule : rules_) processList_->addItem(formatRuleBadge(rule));
        if (selectRow >= 0 && selectRow < processList_->count()) processList_->setCurrentRow(selectRow);
        syncRightPane(processList_->currentRow());
    }

    void syncRightPane(int row) {
        const bool valid = row >= 0 && row < int(rules_.size());
        removeBtn_->setEnabled(valid);
        clearKeptBtn_->setEnabled(valid && !rules_[static_cast<std::size_t>(row)].keep.isEmpty());
        ruleHeader_->setText(valid ? QStringLiteral("%1 处于前台时").arg(rules_[static_cast<std::size_t>(row)].process)
                                   : QStringLiteral("请先在左侧添加或选择一个程序"));
        const QStringList kept = valid ? rules_[static_cast<std::size_t>(row)].keep : QStringList{};
        for (auto* cb : keepChecks_) {
            const QSignalBlocker blocker(cb);
            cb->setEnabled(valid);
            cb->setChecked(valid && kept.contains(cb->property("shortcutField").toString()));
        }
    }

    void onKeepToggled(const QString& key, bool checked) {
        const int row = processList_->currentRow();
        if (row < 0 || row >= int(rules_.size())) return;
        auto& rule = rules_[static_cast<std::size_t>(row)];
        if (checked) {
            if (!rule.keep.contains(key)) rule.keep.push_back(key);
        } else {
            rule.keep.removeAll(key);
        }
        clearKeptBtn_->setEnabled(!rule.keep.isEmpty());
        if (auto* item = processList_->item(row)) item->setText(formatRuleBadge(rule));
    }

    std::vector<ExclusionEntry> rules_;
    std::vector<ActionChoice> choices_;
    GlassCard* leftCard_ = nullptr;
    GlassCard* rightCard_ = nullptr;
    QComboBox* processCombo_ = nullptr;
    QListWidget* processList_ = nullptr;
    QPushButton* removeBtn_ = nullptr;
    QPushButton* clearKeptBtn_ = nullptr;
    QLabel* ruleHeader_ = nullptr;
    std::vector<SettingsCheckBox*> keepChecks_;
};

}  // namespace

void SettingsDialogShell::bindShortcutExclusions(SettingsRows* rows) {
    auto* editor = new QWidget();
    editor->setObjectName(QStringLiteral("shortcutExclusionsEditor"));
    auto* layout = new QHBoxLayout(editor);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    auto* button = new QPushButton(editor);
    button->setObjectName(QStringLiteral("editShortcutExclusionsButton"));
    auto* summary = new QLabel(editor);
    summary->setObjectName(QStringLiteral("shortcutExclusionsSummary"));
    summary->setProperty("settingsMuted", true);
    layout->addWidget(button);
    layout->addWidget(summary, 1);

    const auto customActions = [this]() {
        return settingsStore_ ? readCustomActions(settingsStore_->shortcutPreferences().globalActions) : QJsonArray{};
    };
    const auto sync = [this, button, summary, editor, customActions]() {
        const auto rules = parseRulesJson(QString::fromStdString(data_.shortcuts_ignore_processes));
        const auto choices = buildActionChoices(data_, customActions());
        button->setText(rules.empty() ? QStringLiteral("配置排除程序")
                                      : QStringLiteral("配置排除程序 (%1)").arg(rules.size()));
        QString tip;
        summary->setText(formatInlineSummary(rules, choices, &tip));
        button->setToolTip(tip);
        summary->setToolTip(tip);
        editor->setProperty("settingsValue", serializeRulesJson(rules));
    };
    sync();
    registerBoundWidget("shortcuts_ignore_processes", editor, sync);
    rows->addRow(QStringLiteral("按程序禁用全局快捷键"), editor);

    connect(button, &QPushButton::clicked, this, [this, editor, sync, customActions]() {
        const auto current = parseRulesJson(QString::fromStdString(data_.shortcuts_ignore_processes));
        const auto choices = buildActionChoices(data_, customActions());
        ShortcutExclusionDialog dialog(
            this, current, choices, glassEffect(), QColor(QString::fromStdString(data_.theme_color)),
            resolveEffectiveDarkMode(data_.theme_mode));
        if (dialog.exec() != QDialog::Accepted) return;
        const QString next = serializeRulesJson(dialog.rules());
        if (next.toStdString() == data_.shortcuts_ignore_processes) return;
        data_.shortcuts_ignore_processes = next.toStdString();
        editor->setProperty("settingsValue", next);
        notifyFieldMutated();
        sync();
    });
}

}  // namespace swooframe::ui
