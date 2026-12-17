#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"
#include "custom_shortcut_actions.hpp"
#include "swooframe/contracts/global_shortcuts.hpp"
#include "ui/foundation/builtin_key_router.hpp"

#include <QAction>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QPainter>
#include <QToolButton>
#include <QStyle>
#include <QTimer>

namespace swooframe::ui {
namespace {

SettingsDialogShell* ownerOf(QWidget* widget) {
    for (auto* parent = widget->parentWidget(); parent; parent = parent->parentWidget())
        if (auto* owner = qobject_cast<SettingsDialogShell*>(parent)) return owner;
    return nullptr;
}

QString canonical(QString text) {
    text.replace(QStringLiteral("Control+"), QStringLiteral("Ctrl+"), Qt::CaseInsensitive);
    text.replace(QStringLiteral("Win+"), QStringLiteral("Meta+"), Qt::CaseInsensitive);
    return QKeySequence::fromString(text.trimmed(), QKeySequence::PortableText).toString(QKeySequence::PortableText);
}

}  // namespace

SettingsHotkeyEdit::SettingsHotkeyEdit(const QString& value, bool global) : QLineEdit(value), global_(global) {
    setReadOnly(true);
    setMinimumWidth(172);
    setFocusPolicy(Qt::ClickFocus);
    setContextMenuPolicy(Qt::NoContextMenu);
    setPlaceholderText(QStringLiteral("未设置"));
    setToolTip(QStringLiteral("点击后按下快捷键"));
    if (global) {
        auto* clear = addAction(style()->standardIcon(QStyle::SP_LineEditClearButton), QLineEdit::TrailingPosition);
        clear->setText(QStringLiteral("清除快捷键"));
        clear->setToolTip(clear->text());
        connect(clear, &QAction::triggered, this, [this] { this->clear(); clearFocus(); });
    }
}

bool SettingsHotkeyEdit::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }
    if (event->type() == QEvent::KeyPress) {
        keyPressEvent(static_cast<QKeyEvent*>(event));
        return true;
    }
    return QLineEdit::event(event);
}

void SettingsHotkeyEdit::focusInEvent(QFocusEvent* event) {
    QLineEdit::focusInEvent(event);
    pendingModifier_ = 0;
    setPlaceholderText(QStringLiteral("请按下快捷键"));
    selectAll();
    if (auto* shell = ownerOf(this)) emit shell->shortcutRecordingChanged(true);
}

void SettingsHotkeyEdit::focusOutEvent(QFocusEvent* event) {
    pendingModifier_ = 0;
    setPlaceholderText(QStringLiteral("未设置"));
    QLineEdit::focusOutEvent(event);
    if (auto* shell = ownerOf(this)) emit shell->shortcutRecordingChanged(false);
}

void SettingsHotkeyEdit::keyPressEvent(QKeyEvent* event) {
    event->accept();
    const int key = event->key();
    if (event->isAutoRepeat() || key == Qt::Key_unknown) return;
    if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta) {
        if (!global_) pendingModifier_ = key;
        return;
    }
    pendingModifier_ = 0;
    const auto* shell = ownerOf(this);
    const bool mix = !global_ && shell && shell->currentSettings().shortcuts_mix_keypad;
    const auto chord = builtinKeyText(*event, mix);
    if (global_ && chord != text() && (chord.size() == 1 || (key == Qt::Key_Space && !event->modifiers()))) {
        if (QMessageBox::question(this, QStringLiteral("确认全局快捷键"),
                QStringLiteral("将 %1 设为全局快捷键后，在其他程序打字时也会触发该动作。确定使用？").arg(chord),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
            clearFocus();
            return;
        }
    }
    if (!global_ || key != Qt::Key_Escape) setText(chord);
    clearFocus();
}

void SettingsHotkeyEdit::keyReleaseEvent(QKeyEvent* event) {
    event->accept();
    if (!global_ && !event->isAutoRepeat() && pendingModifier_ == event->key()) {
        pendingModifier_ = 0;
        setText(builtinKeyText(*event, false));
        clearFocus();
    }
}

void SettingsDialogShell::showShortcutError(const QString& text) {
    auto* timer = status_->findChild<QTimer*>(QStringLiteral("shortcutErrorTimer"));
    if (!timer) {
        timer = new QTimer(status_);
        timer->setObjectName(QStringLiteral("shortcutErrorTimer"));
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, this, [this, timer] {
            if (timer->property("message").toString() == status_->text()) showStatus({});
        });
    }
    timer->stop();
    showStatus(text);
    timer->setProperty("message", text);
    if (!text.isEmpty()) timer->start(3500);
}

void SettingsDialogShell::showShortcutRegistration(const char* field, bool paused, bool failed) {
    auto* edit = fieldControl<QLineEdit>(field);
    if (!edit) return;
    auto* status = edit->parentWidget()->findChild<QToolButton*>(edit->objectName() + ".registration");
    if (!status) return;
    const bool empty = edit->text().isEmpty();
    failed = failed && !paused && !empty;
    edit->setProperty("registrationFailed", failed);
    const auto hint = empty ? QStringLiteral("未绑定") : paused ? QStringLiteral("全局快捷键已暂停") :
        failed ? QStringLiteral("快捷键可能被其他程序占用。解除占用后点击重试。") : QStringLiteral("快捷键注册成功");
    status->setAccessibleName(hint);
    status->setToolTip(hint);
    status->setCursor(failed ? Qt::PointingHandCursor : Qt::ArrowCursor);
    edit->setToolTip(failed ? hint : QStringLiteral("点击后按下快捷键"));
    QPixmap icon(36, 36);
    icon.setDevicePixelRatio(2);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto color = empty || paused ? edit->palette().color(QPalette::PlaceholderText) :
                       failed ? QColor("#e5484d") : QColor("#279763");
    painter.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (empty || paused) {
        painter.drawLine(4, 9, 14, 9);
    } else if (failed) {
        painter.drawEllipse(QRectF(2, 2, 14, 14));
        painter.drawLine(9, 5, 9, 9);
        painter.drawPoint(9, 12);
    } else {
        painter.drawPolyline(QPolygonF{{3, 9}, {7, 13}, {15, 5}});
    }
    painter.end();
    status->setIcon(QIcon(icon));
}

void SettingsDialogShell::bindHotkey(SettingsRows* rows, const char* key, const QString& label,
                                     std::string& field, const std::string& defaults) {
    auto* group = new QWidget();
    auto* layout = new QHBoxLayout(group);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* edit = new SettingsHotkeyEdit(QString::fromStdString(field));
    edit->setObjectName(QString::fromLatin1(key));
    edit->setAccessibleName(label);
    auto* restore = new QPushButton(QStringLiteral("还原"), group);
    restore->setObjectName(edit->objectName() + ".restore");
    restore->setAutoDefault(false);
    auto* status = new QToolButton(group);
    status->setObjectName(edit->objectName() + ".registration");
    status->setFocusPolicy(Qt::NoFocus);
    status->setAutoRaise(true);
    status->setFixedSize(22, 22);
    status->setIconSize(QSize(18, 18));
    status->setStyleSheet(QStringLiteral("QToolButton { padding:0; margin:0; background:transparent; border:none; }"));
    connect(status, &QToolButton::clicked, this, [this, edit] {
        if (!edit->property("registrationFailed").toBool()) return;
        showShortcutError({});
        emit shortcutRetryRequested();
    });
    layout->addWidget(status);
    layout->addWidget(edit, 1);
    layout->addWidget(restore);
    connect(restore, &QPushButton::clicked, edit, [this, edit, defaults] {
        showShortcutError({});
        edit->setText(QString::fromStdString(defaults));
    });
    connect(edit, &QLineEdit::textChanged, this, [this, key, edit, &field](const QString& text) {
        if (loadingUi_) return;
        auto candidate = data_;
        for (const auto& spec : contracts::globalShortcuts)
            if (spec.field == std::string_view(key)) candidate.*spec.key = text.toStdString();
        applyGlobalShortcuts(candidate, readCustomActions(settingsStore_->shortcutPreferences().globalActions),
                             QString::fromLatin1(key));
        const QSignalBlocker block(edit);
        edit->setText(QString::fromStdString(field));
    });
    registerBoundWidget(key, edit, [edit, &field] { edit->setText(QString::fromStdString(field)); });
    rows->addRow(label, group);
}

void SettingsDialogShell::applyGlobalShortcuts(contracts::SettingsData candidate, QJsonArray actions,
                                                const QString& source) {
    showShortcutError({});
    QString chord;
    for (const auto& spec : contracts::globalShortcuts)
        if (source == QLatin1StringView(spec.field)) chord = QString::fromStdString(candidate.*spec.key);
    for (const auto& item : actions) {
        const auto action = item.toObject();
        if (source == "custom:" + action.value("id").toString() && action.value("enabled").toBool(true))
            chord = action.value("shortcut").toString();
    }
    if (!chord.isEmpty()) {
        const auto normalized = canonical(chord);
        QStringList conflicts;
        for (const auto& spec : contracts::globalShortcuts) {
            auto& current = candidate.*spec.key;
            if (source != QLatin1StringView(spec.field) && !normalized.isEmpty() &&
                canonical(QString::fromStdString(current)) == normalized) {
                conflicts.append(QString::fromUtf8(spec.label));
                current.clear();
            }
        }
        for (int i = 0; i < actions.size(); ++i) {
            auto action = actions.at(i).toObject();
            if (source != "custom:" + action.value("id").toString() && action.value("enabled").toBool(true) &&
                !normalized.isEmpty() && canonical(action.value("shortcut").toString()) == normalized) {
                conflicts.append(action.value("name").toString());
                action.insert("shortcut", QString{});
                actions.replace(i, action);
            }
        }
        if (!conflicts.isEmpty() && QMessageBox::question(this, QStringLiteral("快捷键冲突"),
                QStringLiteral("%1 已分配给%2。解除原绑定并改给当前动作？").arg(chord, conflicts.join(QStringLiteral("、"))),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    }
    std::vector<std::string> invalid;
    const auto checked = settingsStore_->validate(candidate, &invalid);
    for (const auto& spec : contracts::globalShortcuts) {
        if (checked.*spec.key != candidate.*spec.key) {
            showShortcutError(QStringLiteral("该快捷键不可用。请用组合键或功能键，避免使用系统保留键。"));
            return;
        }
    }
    auto prefs = settingsStore_->shortcutPreferences();
    prefs.globalActions = actions.isEmpty() ? std::string{} : QJsonDocument(actions).toJson(QJsonDocument::Compact).toStdString();
    if (!settingsStore_->stage(checked, prefs).ok) {
        showShortcutError(QStringLiteral("快捷键未应用，请检查按键或动作是否有效。"));
        return;
    }
    applyExternalSettings(checked);
    emit settingsChanged(data_);
}

}  // namespace swooframe::ui
