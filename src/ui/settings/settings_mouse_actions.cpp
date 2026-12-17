#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPalette>
#include <QSignalBlocker>

#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {
namespace {

constexpr int modifierMask = 0x1e000000;
constexpr int triggerMask = 0xffff;
constexpr int leftClick = 1;

const SettingsFlagsCombo::Choices mouseModifiers{
    {QStringLiteral("Shift"), 0x02000000}, {QStringLiteral("Ctrl"), 0x04000000},
    {QStringLiteral("Alt"), 0x08000000}, {QStringLiteral("Win"), 0x10000000}
};

int conflictCode(int raw) {
    int result = raw & (modifierMask | triggerMask);
    for (const int pair : {0x03, 0x0c, 0x30}) {
        if (result & pair) result |= pair;
    }
    return result;
}

class MouseActionSelector final : public QWidget {
    Q_OBJECT
public:
    MouseActionSelector(SettingsRows& rows, QString title, const SettingsFlagsCombo::Choices& triggers,
                        bool requireModifier)
        : rows_(rows), title_(std::move(title)), requireModifier_(requireModifier),
          modifiers_(new SettingsFlagsCombo(mouseModifiers, 0, this)), trigger_(new QComboBox(this)),
          badge_(new QLabel(this)) {
        setMaximumWidth(360);
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);
        modifiers_->setMinimumContentsLength(8);
        modifiers_->setFixedWidth(116);
        layout->addWidget(modifiers_);
        auto* plus = new QLabel(QStringLiteral("+"), this);
        plus->setAlignment(Qt::AlignCenter);
        layout->addWidget(plus);
        for (const auto& [caption, code] : triggers) trigger_->addItem(caption, code);
        trigger_->setFixedWidth(134);
        layout->addWidget(trigger_);
        badge_->setObjectName(QStringLiteral("mouseActionStatus"));
        badge_->setAlignment(Qt::AlignCenter);
        badge_->setFixedWidth(22);
        auto font = badge_->font();
        font.setPixelSize(13);
        font.setBold(true);
        badge_->setFont(font);
        layout->addWidget(badge_);
        layout->addStretch();
        modifiers_->valueChanged = [this](int) { handleEdit(); };
        connect(trigger_, &QComboBox::currentIndexChanged, this, &MouseActionSelector::handleEdit);
    }

    void setValue(int raw) {
        const QSignalBlocker blocker(trigger_);
        const int trigger = raw & triggerMask;
        trigger_->setCurrentIndex(qMax(0, trigger_->findData(trigger)));
        modifiers_->setValue(trigger ? raw & modifierMask : 0);
        setProperty("settingsValue", raw);
        refreshPeers();
    }

    std::function<void(int)> valueChanged;

protected:
    void changeEvent(QEvent* event) override {
        QWidget::changeEvent(event);
        if (event && (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::PaletteChange
                      || event->type() == QEvent::StyleChange)) {
            badge_->setProperty("statusKind", QString{});
            refreshPeers();
        }
    }

private:
    [[nodiscard]] int rawValue() const {
        const int trigger = trigger_->currentData().toInt();
        return trigger ? trigger | modifiers_->value() : 0;
    }

    [[nodiscard]] QString invalidReason(int raw) const {
        if (raw && requireModifier_ && !(raw & modifierMask))
            return QStringLiteral("必须同时设置辅助修饰键");
        if (raw == leftClick) return QStringLiteral("不能单独设置鼠标左键单击");
        return {};
    }

    void handleEdit() {
        const int raw = rawValue();
        refreshPeers();
        if (invalidReason(raw).isEmpty() && valueChanged) valueChanged(raw);
    }

    void refreshPeers() {
        const auto peers = rows_.findChildren<MouseActionSelector*>();
        for (auto* peer : peers) peer->refreshBadge(peers);
    }

    void refreshBadge(const QList<MouseActionSelector*>& peers) {
        const auto tokens = resolveWidgetSurfaceTokens(this);
        const bool dark = tokens.dark;
        const int raw = rawValue();
        if (!raw) {
            showBadge(QStringLiteral("none"), QStringLiteral("○"), tokens.textSecondary, QStringLiteral("未设置"));
            return;
        }
        const auto error = invalidReason(raw);
        if (!error.isEmpty()) {
            showBadge(QStringLiteral("error"), QStringLiteral("!"),
                      QColor(dark ? QStringLiteral("#f87171") : QStringLiteral("#d93025")), error);
            return;
        }
        QStringList conflicts;
        for (const auto* peer : peers) {
            if (peer == this) continue;
            const int other = peer->rawValue();
            if (other && other != leftClick && conflictCode(other) == conflictCode(raw))
                conflicts.push_back(peer->title_);
        }
        if (!conflicts.isEmpty()) {
            showBadge(QStringLiteral("conflict"), QStringLiteral("⚠"),
                      QColor(dark ? QStringLiteral("#fbbf24") : QStringLiteral("#e37400")),
                      QStringLiteral("与「%1」冲突").arg(conflicts.join(QStringLiteral("、"))));
            return;
        }
        QStringList parts;
        for (const auto& [caption, bit] : mouseModifiers) {
            if (raw & bit) parts.push_back(caption);
        }
        parts.push_back(trigger_->currentText());
        showBadge(QStringLiteral("ok"), QStringLiteral("✓"),
                  QColor(dark ? QStringLiteral("#4ade80") : QStringLiteral("#1e8e3e")),
                  parts.join(QStringLiteral(" + ")));
    }

    void showBadge(const QString& state, const QString& glyph, const QColor& color, const QString& tip) {
        if (badge_->property("statusKind").toString() == state && badge_->toolTip() == tip) return;
        badge_->setProperty("statusKind", state);
        badge_->setText(glyph);
        auto palette = badge_->palette();
        palette.setColor(QPalette::WindowText, color);
        badge_->setPalette(palette);
        badge_->setToolTip(tip);
        setToolTip(tip);
    }

    SettingsRows& rows_;
    QString title_;
    bool requireModifier_;
    SettingsFlagsCombo* modifiers_;
    QComboBox* trigger_;
    QLabel* badge_;
};

}  // namespace

void SettingsDialogShell::bindMouse(SettingsRows* rows, const char* key, const QString& label, int64_t& field,
                                    const IntChoiceList& choices, bool requireModifier) {
    auto* selector = new MouseActionSelector(*rows, label, choices, requireModifier);
    rows->addRow(label, selector);
    const auto sync = [selector, &field]() { selector->setValue(int(field)); };
    sync();
    registerBoundWidget(key, selector, sync);
    selector->valueChanged = [this, selector, &field, sync](int raw) {
        if (field == raw) return;
        field = raw;
        selector->setProperty("settingsValue", raw);
        notifyFieldMutated();
        if (field != raw) sync();
    };
}

}  // namespace swooframe::ui

#include "settings_mouse_actions.moc"
