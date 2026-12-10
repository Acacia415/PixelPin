#include "ui/settings/settings_dialog_shell.hpp"

#include <algorithm>
#include <filesystem>

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "ui/foundation/modern_color_picker.hpp"
#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

namespace {

void styleColorButton(QPushButton* btn, const std::string& hexStr) {
    QColor c(QString::fromStdString(hexStr));
    if (!c.isValid()) c = QColor(QStringLiteral("#3388ff"));
    btn->setText(QString::fromStdString(hexStr));
    btn->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid #cbd5e1; border-radius: 5px; padding: 3px 10px; font-weight: 600; }")
                           .arg(c.name(QColor::HexArgb), c.lightness() > 145 ? QStringLiteral("#0f172a") : QStringLiteral("#ffffff")));
}

}  // namespace

SettingsDialogShell::SettingsDialogShell(
    const contracts::SettingsData& initialSettings,
    contracts::ISettingsStore* settingsStore,
    contracts::ITranslatorService* translatorService,
    contracts::ISystemIntegration* systemIntegration,
    contracts::IUpdateCoordinator* updateCoordinator,
    QWidget* parent)
    : GlassDialog(parent, QString::fromStdString(initialSettings.glass_effect),
                  QColor(QString::fromStdString(initialSettings.theme_color)), false),
      data_(initialSettings) {
    setObjectName(QStringLiteral("settingsDialogShell"));
    setWindowTitle(QStringLiteral("PixelPin 配置"));
    setWindowFlag(Qt::WindowMinMaxButtonsHint, true);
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

    setStyleSheet(QStringLiteral(
        "QWidget#settingsSidebar { background: #f1f5f9; border-right: 1px solid #e2e8f0; }"
        "QListWidget#settingsNavigation { background: transparent; border: none; outline: none; font-size: 13px; }"
        "QListWidget#settingsNavigation::item { padding: 8px 12px; border-radius: 6px; color: #334155; margin-bottom: 2px; }"
        "QListWidget#settingsNavigation::item:selected { background: #1677ff; color: #ffffff; font-weight: 600; }"
        "QListWidget#settingsNavigation::item:hover:!selected { background: #e2e8f0; }"
        "QFrame.settingsCard { background: #ffffff; border: 1px solid #e2e8f0; border-radius: 8px; }"));

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* sidebar = new QWidget(this);
    sidebar->setObjectName(QStringLiteral("settingsSidebar"));
    sidebar->setFixedWidth(168);
    auto* sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(10, 14, 10, 12);
    sideLayout->setSpacing(8);

    navigation_ = new QListWidget(sidebar);
    navigation_->setObjectName(QStringLiteral("settingsNavigation"));
    sideLayout->addWidget(navigation_, 1);

    restoreBtn_ = new QPushButton(QStringLiteral("恢复所有默认设置"), sidebar);
    restoreBtn_->setObjectName(QStringLiteral("restoreSettings"));
    connect(restoreBtn_, &QPushButton::clicked, this, &SettingsDialogShell::restoreAllDefaults);
    sideLayout->addWidget(restoreBtn_);
    root->addWidget(sidebar);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("settingsPagesStack"));
    root->addWidget(pages_, 1);

    loadingUi_ = true;
    buildPageGeneralAndCapture();
    buildPagePinAndMark();
    buildPageToolbarAndShortcuts();
    buildPageOcrAndTranslate();
    buildPageLongshotAndRecord();
    buildPageSystemProxyUpdate();
    loadingUi_ = false;

    connect(navigation_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
    navigation_->setCurrentRow(0);
}

QVBoxLayout* SettingsDialogShell::addNavigationPage(const QString& navTitle) {
    navigation_->addItem(navTitle);

    auto* scroll = new QScrollArea(pages_);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet(QStringLiteral("QScrollArea { background: #f8fafc; border: none; }"));

    auto* content = new QWidget(scroll);
    content->setStyleSheet(QStringLiteral("background: #f8fafc;"));
    auto* vbox = new QVBoxLayout(content);
    vbox->setContentsMargins(18, 16, 18, 20);
    vbox->setSpacing(12);

    auto* heading = new QLabel(navTitle, content);
    heading->setFont(labelFont(13.0, true));
    heading->setStyleSheet(QStringLiteral("color: #0f172a;"));
    vbox->addWidget(heading);

    scroll->setWidget(content);
    pages_->addWidget(scroll);
    return vbox;
}

QFormLayout* SettingsDialogShell::addSectionCard(QVBoxLayout* pageLayout, const QString& cardTitle) {
    auto* card = new QFrame();
    card->setProperty("class", QStringLiteral("settingsCard"));
    card->setStyleSheet(QStringLiteral(
        "QFrame { background: #ffffff; border: 1px solid #e2e8f0; border-radius: 8px; }"
        "QLabel { border: none; background: transparent; color: #1e293b; }"));

    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(14, 12, 14, 12);
    cardLayout->setSpacing(8);

    auto* titleLbl = new QLabel(cardTitle, card);
    titleLbl->setFont(labelFont(10.5, true));
    titleLbl->setStyleSheet(QStringLiteral("color: #0f172a; border: none;"));
    cardLayout->addWidget(titleLbl);

    auto* form = new QFormLayout();
    form->setContentsMargins(0, 2, 0, 0);
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(7);
    cardLayout->addLayout(form);

    pageLayout->addWidget(card);
    return form;
}

void SettingsDialogShell::registerBoundWidget(const char* fieldKey, QWidget* widget, std::function<void()> syncToUi) {
    widget->setProperty("settingsField", QString::fromLatin1(fieldKey));
    fieldWidgets_[fieldKey] = widget;
    syncUiCallbacks_.push_back(std::move(syncToUi));
}

void SettingsDialogShell::notifyFieldMutated() {
    if (loadingUi_) return;
    if (settingsStore_) {
        data_ = settingsStore_->validate(data_);
        settingsStore_->save(data_);
    }
    emit settingsChanged(data_);
}

QCheckBox* SettingsDialogShell::bindBool(QFormLayout* form, const char* key, const QString& label, bool& field) {
    auto* cb = new QCheckBox(label);
    cb->setChecked(field);
    connect(cb, &QCheckBox::toggled, this, [this, &field](bool checked) {
        field = checked;
        notifyFieldMutated();
    });
    registerBoundWidget(key, cb, [cb, &field]() { cb->setChecked(field); });
    form->addRow(cb);
    return cb;
}

QSpinBox* SettingsDialogShell::bindInt(
    QFormLayout* form, const char* key, const QString& label, int& field, int minVal, int maxVal) {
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

QLineEdit* SettingsDialogShell::bindInt64(QFormLayout* form, const char* key, const QString& label, int64_t& field) {
    auto* ed = new QLineEdit(QString::number(field));
    connect(ed, &QLineEdit::textChanged, this, [this, &field](const QString& txt) {
        bool ok = false;
        const qlonglong v = txt.trimmed().toLongLong(&ok);
        if (ok) {
            field = static_cast<int64_t>(v);
            notifyFieldMutated();
        }
    });
    registerBoundWidget(key, ed, [ed, &field]() { ed->setText(QString::number(field)); });
    form->addRow(label, ed);
    return ed;
}

QLineEdit* SettingsDialogShell::bindString(
    QFormLayout* form, const char* key, const QString& label, std::string& field, bool secret) {
    auto* ed = new QLineEdit(QString::fromStdString(field));
    if (secret) ed->setEchoMode(QLineEdit::Password);
    connect(ed, &QLineEdit::textChanged, this, [this, &field](const QString& txt) {
        field = txt.toStdString();
        notifyFieldMutated();
    });
    registerBoundWidget(key, ed, [ed, &field]() { ed->setText(QString::fromStdString(field)); });
    form->addRow(label, ed);
    return ed;
}

QComboBox* SettingsDialogShell::bindIntCombo(
    QFormLayout* form, const char* key, const QString& label, int& field, const IntChoiceList& choices) {
    auto* combo = new QComboBox();
    for (const auto& [caption, val] : choices) combo->addItem(caption, val);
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
    QFormLayout* form, const char* key, const QString& label, std::string& field, const StrChoiceList& choices) {
    auto* combo = new QComboBox();
    for (const auto& [caption, val] : choices) combo->addItem(caption, QString::fromStdString(val));
    int idx = combo->findData(QString::fromStdString(field));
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
    registerBoundWidget(key, combo, [combo, &field]() {
        int i = combo->findData(QString::fromStdString(field));
        if (i < 0 && !field.empty()) {
            combo->addItem(QString::fromStdString(field), QString::fromStdString(field));
            i = combo->count() - 1;
        }
        if (i >= 0) combo->setCurrentIndex(i);
    });
    form->addRow(label, combo);
    return combo;
}

QPushButton* SettingsDialogShell::bindColor(
    QFormLayout* form, const char* key, const QString& label, std::string& field) {
    auto* btn = new QPushButton();
    styleColorButton(btn, field);
    connect(btn, &QPushButton::clicked, this, [this, btn, &field]() {
        QColor init(QString::fromStdString(field));
        if (!init.isValid()) init = QColor(QStringLiteral("#ff3388ff"));
        ModernColorPickerDialog dlg(init, this, QString::fromStdString(data_.glass_effect));
        if (dlg.exec() == QDialog::Accepted) {
            field = dlg.selectedColor().name(QColor::HexArgb).toStdString();
            styleColorButton(btn, field);
            notifyFieldMutated();
        }
    });
    registerBoundWidget(key, btn, [btn, &field]() { styleColorButton(btn, field); });
    form->addRow(label, btn);
    return btn;
}

void SettingsDialogShell::applyExternalSettings(const contracts::SettingsData& settings) {
    loadingUi_ = true;
    data_ = settingsStore_ ? settingsStore_->validate(settings) : settings;
    for (const auto& sync : syncUiCallbacks_) sync();
    loadingUi_ = false;
}

void SettingsDialogShell::restoreAllDefaults() {
    applyExternalSettings(defaults_);
    if (settingsStore_) settingsStore_->save(data_);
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
    if (!settingsStore_->importPixconf(std::filesystem::path(filePath.toStdWString()), opts).ok) return false;
    applyExternalSettings(settingsStore_->current());
    emit settingsChanged(data_);
    return true;
}

}  // namespace pixelpin::ui
