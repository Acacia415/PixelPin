#include "ui/settings/settings_dialog_shell.hpp"

#include <algorithm>
#include <filesystem>
#include <string_view>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "settings_widgets.hpp"
#include "ui/foundation/theme_manager.hpp"

namespace swooframe::ui {

SettingsDialogShell::SettingsDialogShell(
    const contracts::SettingsData& initialSettings,
    contracts::ISettingsStore* settingsStore,
    contracts::ITranslatorService* translatorService,
    contracts::ISystemIntegration* systemIntegration,
    contracts::IUpdateCoordinator* updateCoordinator,
    QWidget* parent,
    contracts::IOcrEngine* ocrEngine,
    TranslationWorker* translationWorker)
    : GlassDialog(parent, QString::fromStdString(initialSettings.glass_effect),
                  QColor(QString::fromStdString(initialSettings.theme_color)),
                  resolveEffectiveDarkMode(initialSettings.theme_mode), false),
      data_(initialSettings), translationWorker_(translationWorker), ocrEngine_(ocrEngine) {
    setThemedCaption(true);
    setWindowTitle(QStringLiteral("衔帧 Swooframe 配置"));
    setWindowFlag(Qt::WindowMinMaxButtonsHint, true);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    setMinimumSize(768, 600);
    resize(883, 795);

    if (settingsStore) settingsStore_ = settingsStore;
    else { fallbackStore_ = std::make_unique<fakes::FakeSettingsStore>(); settingsStore_ = fallbackStore_.get(); }

    if (translatorService) translator_ = translatorService;
    else { fallbackTranslator_ = std::make_unique<fakes::FakeTranslatorService>(); translator_ = fallbackTranslator_.get(); }

    if (systemIntegration) sysIntegration_ = systemIntegration;
    else { fallbackSystem_ = std::make_unique<fakes::FakeSystemIntegration>(); sysIntegration_ = fallbackSystem_.get(); }

    if (updateCoordinator) updater_ = updateCoordinator;
    else { fallbackUpdater_ = std::make_unique<fakes::FakeUpdateCoordinator>(); updater_ = fallbackUpdater_.get(); }

    auto* root = new QHBoxLayout();
    if (needsSettingsCaption()) {
        clientCaption_ = new SettingsCaption(this);
        enableGlassWindowFrame(clientCaption_, true);
        auto* frame = new QVBoxLayout(this);
        frame->setContentsMargins(0, 0, 0, 0);
        frame->setSpacing(0);
        frame->addWidget(clientCaption_);
        frame->addLayout(root, 1);
    } else {
        setLayout(root);
    }
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    sidebar_ = new QWidget(this);
    sidebar_->setObjectName(QStringLiteral("settingsSidebar"));
    sidebar_->setAttribute(Qt::WA_StyledBackground);
    sidebar_->setFixedWidth(153);
    auto* sideLayout = new QVBoxLayout(sidebar_);
    sideLayout->setContentsMargins(9, 13, 8, 9);
    sideLayout->setSpacing(10);

    navigation_ = new QListWidget(sidebar_);
    navigation_->setObjectName(QStringLiteral("settingsNavigation"));
    navigation_->setIconSize(QSize(20, 20));
    sideLayout->addWidget(navigation_, 1);
    sideLayout->addWidget(createVersionLabel(sidebar_));

    restoreBtn_ = new QPushButton(QStringLiteral("恢复所有默认设置"), sidebar_);
    restoreBtn_->setObjectName(QStringLiteral("restoreSettings"));
    connect(restoreBtn_, &QPushButton::clicked, this, [this]() {
        if (QMessageBox::question(this, QStringLiteral("恢复默认设置"),
                                  QStringLiteral("恢复本软件的所有默认设置？截图和贴图不会被删除。"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
            restoreAllDefaults();
        }
    });
    sideLayout->addWidget(restoreBtn_);
    root->addWidget(sidebar_);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("settingsPagesStack"));
    auto* body = new QVBoxLayout();
    body->setContentsMargins(0, 0, clientCaption_ ? 7 : 0, clientCaption_ ? 6 : 0);
    body->setSpacing(0);
    body->addWidget(pages_, 1);
    status_ = new QLabel(this);
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setContentsMargins(16, 4, 16, 8);
    status_->hide();
    body->addWidget(status_);
    root->addLayout(body, 1);

    loadingUi_ = true;
    buildSystem();
    buildAppearance();
    buildCapture();
    buildAnnotations();
    buildPin();
    buildSaving();
    buildShortcuts();
    buildMouse();
    buildTransfer();
    for (auto* choice : findChildren<QComboBox*>()) choice->installEventFilter(this);
    for (auto* spin : pages_->findChildren<QAbstractSpinBox*>()) {
        spin->installEventFilter(this);
        if (auto* edit = spin->findChild<QLineEdit*>()) edit->installEventFilter(this);
    }
    for (auto* tabBar : pages_->findChildren<QTabBar*>()) {
        tabBar->installEventFilter(this);
        for (auto* btn : tabBar->findChildren<QToolButton*>()) btn->installEventFilter(this);
    }
    snapshotFieldDefaults();
    loadingUi_ = false;

    connect(navigation_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
    connect(pages_, &QStackedWidget::currentChanged, this, &SettingsDialogShell::syncPageAppearance);
    connect(this, &QDialog::finished, this, &SettingsDialogShell::cancelConnectivityProbe);
    navigation_->setCurrentRow(0);
    refreshAppearance();
}

SettingsDialogShell::~SettingsDialogShell() {
    cancelConnectivityProbe();
    // Shutdown can destroy a still-open dialog. Only commit validated edits.
    (void)settingsStore_->commit();
}

void SettingsDialogShell::done(int result) {
    // Escape and the window close button can reach done() before the editor
    // loses focus. Finish the edit before committing the staged profile.
    auto* editor = focusWidget();
    if (editor && editor->hasFocus() && (qobject_cast<QLineEdit*>(editor) || qobject_cast<QAbstractSpinBox*>(editor)))
        editor->clearFocus();
    if (!applyPendingSaveEdits()) return;
    const auto saved = settingsStore_->commit();
    if (!saved.ok) {
        showStatus(QStringLiteral("设置未保存：%1").arg(QString::fromStdString(saved.errorMessage)));
        return;
    }
    GlassDialog::done(result);
}

bool SettingsDialogShell::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Show) {
        if (auto* choice = qobject_cast<QComboBox*>(watched)) fitSettingsChoice(choice);
    } else if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        // A page can receive its stylesheet after the first Show, changing the edit field width.
        if (auto* choice = qobject_cast<QComboBox*>(watched); choice && choice->isVisible()) {
            fitSettingsChoice(choice);
        }
    }
    if (event->type() == QEvent::Wheel || event->type() == QEvent::KeyPress) {
        auto* spin = qobject_cast<QAbstractSpinBox*>(watched);
        if (!spin && qobject_cast<QLineEdit*>(watched)) spin = qobject_cast<QAbstractSpinBox*>(watched->parent());
        if (event->type() == QEvent::KeyPress && spin) {
            const auto key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_PageUp || key == Qt::Key_PageDown) {
                event->accept();
                return true;
            }
        }
        auto* choice = qobject_cast<QComboBox*>(watched);
        auto* tabBar = qobject_cast<QTabBar*>(watched);
        if (!tabBar && qobject_cast<QToolButton*>(watched)) tabBar = qobject_cast<QTabBar*>(watched->parent());
        if (event->type() == QEvent::Wheel && (spin || tabBar || (choice && !choice->view()->isVisible()))) {
            // Forward once even when focus is inside the spin box's editor.
            auto* page = qobject_cast<QScrollArea*>(pages_->currentWidget());
            if (page && page->isAncestorOf(static_cast<QWidget*>(watched))) {
                auto* wheel = static_cast<QWheelEvent*>(event);
                auto* viewport = page->viewport();
                QWheelEvent scroll(viewport->mapFromGlobal(wheel->globalPosition()), wheel->globalPosition(),
                    wheel->pixelDelta(), wheel->angleDelta(), wheel->buttons(), wheel->modifiers(),
                    wheel->phase(), wheel->inverted(), wheel->source(), wheel->pointingDevice());
                QCoreApplication::sendEvent(viewport, &scroll);
                event->accept();
                return true;
            }
            event->ignore();
            return true;
        }
    }
    return GlassDialog::eventFilter(watched, event);
}

void SettingsDialogShell::registerBoundWidget(const char* fieldKey, QWidget* widget, std::function<void()> syncToUi) {
    widget->setProperty("settingsField", QString::fromLatin1(fieldKey));
    fieldWidgets_[fieldKey] = widget;
    syncUiCallbacks_.push_back([widget, sync = std::move(syncToUi)]() {
        const QSignalBlocker block(widget);
        sync();
    });
}

void SettingsDialogShell::notifyFieldMutated() {
    if (loadingUi_) return;
    if (settingsStore_) {
        std::vector<std::string> invalid;
        const auto validated = settingsStore_->validate(data_, &invalid);
        if (!invalid.empty()) {
            data_ = settingsStore_->current();
            showStatus(QStringLiteral("设置值无效：%1").arg(QString::fromStdString(invalid.front())));
            return;
        }
        const auto result = settingsStore_->stage(validated);
        if (!result.ok) {
            data_ = settingsStore_->current();
            showStatus(QStringLiteral("设置未应用：%1").arg(QString::fromStdString(result.errorMessage)));
            return;
        }
        data_ = validated;
    }
    showStatus({});
    emit settingsChanged(data_);
    refreshAppearance();
}

void SettingsDialogShell::showStatus(const QString& text) {
    status_->setText(text);
    status_->setVisible(!text.isEmpty());
}

QCheckBox* SettingsDialogShell::bindBool(SettingsRows* form, const char* key, const QString& label, bool& field,
                                         const QString& rowLabel) {
    auto* cb = new SettingsCheckBox(label);
    cb->setChecked(field);
    connect(cb, &QCheckBox::toggled, this, [this, &field](bool checked) {
        field = checked;
        notifyFieldMutated();
    });
    registerBoundWidget(key, cb, [cb, &field]() { cb->setChecked(field); });
    form->addRow(rowLabel, cb);
    return cb;
}

QSpinBox* SettingsDialogShell::bindInt(
    SettingsRows* form, const char* key, const QString& label, int& field, int minVal, int maxVal) {
    auto* sp = new QSpinBox();
    sp->setRange(minVal, maxVal);
    sp->setValue(std::clamp(field, minVal, maxVal));
    connect(sp, &QSpinBox::valueChanged, this, [this, &field](int val) {
        field = val;
        notifyFieldMutated();
    });
    registerBoundWidget(key, sp, [sp, &field]() { sp->setValue(field); });
    form->addRow(label, sp);
    return sp;
}

QLineEdit* SettingsDialogShell::bindString(
    SettingsRows* form, const char* key, const QString& label, std::string& field, bool secret, QLineEdit* editor) {
    auto* ed = editor ? editor : new QLineEdit();
    ed->setText(QString::fromStdString(field));
    if (secret) ed->setEchoMode(QLineEdit::Password);
    connect(ed, &QLineEdit::editingFinished, this, [this, ed, &field]() {
        const auto value = ed->text().trimmed().toStdString();
        if (field == value) return;
        field = value;
        notifyFieldMutated();
    });
    registerBoundWidget(key, ed, [ed, &field]() { ed->setText(QString::fromStdString(field)); });
    form->addRow(label, ed);
    return ed;
}

QComboBox* SettingsDialogShell::bindIntCombo(
    SettingsRows* form, const char* key, const QString& label, int& field, const IntChoiceList& choices) {
    auto* combo = new QComboBox();
    for (const auto& [caption, val] : choices) {
        combo->addItem(caption, val);
        combo->setItemData(combo->count() - 1, caption, Qt::ToolTipRole);
    }
    connect(combo, &QComboBox::currentTextChanged, combo, &QWidget::setToolTip);
    const int idx = combo->findData(field);
    combo->setCurrentIndex(idx >= 0 ? idx : 0);
    connect(combo, &QComboBox::currentIndexChanged, this, [this, combo, &field](int i) {
        if (i >= 0) {
            field = combo->itemData(i).toInt();
            notifyFieldMutated();
        }
    });
    registerBoundWidget(key, combo, [combo, &field]() {
        const int i = combo->findData(field);
        if (i >= 0) combo->setCurrentIndex(i);
    });
    form->addRow(label, combo);
    return combo;
}

QComboBox* SettingsDialogShell::bindStrCombo(
    SettingsRows* form, const char* key, const QString& label, std::string& field, const StrChoiceList& choices) {
    auto* combo = new QComboBox();
    for (const auto& [caption, val] : choices) {
        combo->addItem(caption, QString::fromStdString(val));
        combo->setItemData(combo->count() - 1, caption, Qt::ToolTipRole);
    }
    connect(combo, &QComboBox::currentTextChanged, combo, &QWidget::setToolTip);
    const auto displayedValue = [key, &field]() {
        return QString::fromStdString(std::string_view(key) == "glass_effect" && field == "acrylic" ? "liquid" : field);
    };
    int idx = combo->findData(displayedValue());
    if (idx < 0 && !field.empty()) {
        combo->addItem(QString::fromStdString(field), QString::fromStdString(field));
        idx = combo->count() - 1;
    }
    combo->setCurrentIndex(std::max(0, idx));
    connect(combo, &QComboBox::currentIndexChanged, this, [this, combo, &field](int i) {
        if (i >= 0) {
            field = combo->itemData(i).toString().toStdString();
            notifyFieldMutated();
        }
    });
    registerBoundWidget(key, combo, [combo, &field, displayedValue]() {
        int i = combo->findData(displayedValue());
        if (i < 0 && !field.empty()) {
            combo->addItem(QString::fromStdString(field), QString::fromStdString(field));
            i = combo->count() - 1;
        }
        if (i >= 0) combo->setCurrentIndex(i);
    });
    form->addRow(label, combo);
    return combo;
}

void SettingsDialogShell::applyExternalSettings(const contracts::SettingsData& settings) {
    loadingUi_ = true;
    data_ = settingsStore_ ? settingsStore_->validate(settings) : settings;
    for (const auto& sync : syncUiCallbacks_) sync();
    loadingUi_ = false;
    refreshAppearance();
}

void SettingsDialogShell::restoreAllDefaults() {
    const auto result = settingsStore_->stage(defaults_, contracts::ShortcutPreferences{});
    if (!result.ok) {
        showStatus(QStringLiteral("恢复默认设置失败。"));
        return;
    }
    applyExternalSettings(settingsStore_->current());
    showStatus({});
    emit settingsChanged(data_);
}

void SettingsDialogShell::setCurrentPageIndex(int index) {
    if (index >= 0 && index < navigation_->count()) navigation_->setCurrentRow(index);
}

int SettingsDialogShell::currentPageIndex() const noexcept { return pages_->currentIndex(); }
int SettingsDialogShell::pageCount() const noexcept { return pages_->count(); }

QWidget* SettingsDialogShell::findFieldWidget(const std::string& fieldName) const {
    const auto it = fieldWidgets_.find(fieldName);
    return (it != fieldWidgets_.end()) ? it->second : nullptr;
}

bool SettingsDialogShell::exportPixconfFile(const QString& filePath, bool includeSecrets) const {
    if (!settingsStore_ || filePath.trimmed().isEmpty()) return false;
    contracts::PixconfExportOptions opts;
    opts.includeSecrets = includeSecrets;
    return settingsStore_->exportPixconf(std::filesystem::path(filePath.toStdWString()), opts).ok;
}

bool SettingsDialogShell::importPixconfFile(const QString& filePath) {
    if (!settingsStore_ || filePath.trimmed().isEmpty()) return false;
    contracts::PixconfImportOptions opts;
    if (!settingsStore_->stageImport(std::filesystem::path(filePath.toStdWString()), opts).ok) return false;
    applyExternalSettings(settingsStore_->current());
    emit settingsChanged(data_);
    return true;
}

}  // namespace swooframe::ui
