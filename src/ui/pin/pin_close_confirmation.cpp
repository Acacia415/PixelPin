#include "ui/pin/pin_multi_selection.hpp"
#include "ui/pin/pin_window.hpp"

#include <string>

#include <QCheckBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLockFile>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>

namespace swooframe::ui {
namespace {

QString uiStatePath(const contracts::ISettingsStore* settings, const char* name) {
    if (!settings) return {};
    const auto path = settings->storagePolicy().dataDirectory / name;
    return settings->isStoragePathAllowed(path, true) ? QString::fromStdU16String(path.u16string()) : QString{};
}

QJsonObject readUiState(const QString& path) {
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() > 16384) return {};
    return QJsonDocument::fromJson(file.read(16384)).object();
}

const auto skipGroupCloseKey = QStringLiteral("multi_select_close_dont_ask");
const auto skipTaskbarKey = QStringLiteral("Pin.TaskbarIcon.DontAskAgain");
constexpr auto promptFlags = Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint;

class PinTaskbarPrompt final : public QDialog {
public:
    PinTaskbarPrompt() : QDialog(nullptr, promptFlags) {}

protected:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            accept();
            event->accept();
            return;
        }
        QDialog::keyPressEvent(event);
    }
};

void savePromptPreference(const contracts::ISettingsStore* settings, const char* fileName, const QString& key) {
    const QString path = uiStatePath(settings, fileName);
    const std::string lockName = std::string(fileName) + ".lock";
    const QString lockPath = uiStatePath(settings, lockName.c_str());
    if (path.isEmpty() || lockPath.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return;
    QLockFile lock(lockPath);
    if (!lock.tryLock(500)) return;
    if (QFileInfo(path).size() > 16384) return;
    auto state = readUiState(path);
    state.insert(key, true);
    const QByteArray data = QJsonDocument(state).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (data.size() <= 16384 && file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) file.commit();
}

QDialog* buildPinPrompt(PinWindow& owner, const QString& text, QCheckBox** dontAsk) {
    const bool closeConfirmation = dontAsk != nullptr;
    QDialog* dialog = closeConfirmation ? new QDialog(&owner, promptFlags) : new PinTaskbarPrompt;
    dialog->setObjectName(closeConfirmation ? QStringLiteral("pinConfirmDialog") : QStringLiteral("pinTaskbarPromptDialog"));
    const auto title = closeConfirmation ? QStringLiteral("关闭确认") : QStringLiteral("任务栏图标显示");
    dialog->setWindowTitle(title);
    dialog->setFixedWidth(closeConfirmation ? 320 : 340);
    dialog->setStyleSheet(QStringLiteral(R"(
        #%1 {background:white; border:1px solid #d5d5d5; border-radius:8px;}
        #%1 QWidget {color:#272727; background:transparent; font-size:13px;}
        #%1 QPushButton {background:white; color:#333; border:1px solid #e2e2e2;
            border-radius:5px; padding:4px 14px; min-height:20px;}
        #%1 QPushButton:hover {background:#f0f5ff; border-color:#3288ff;}
        #%1 QPushButton#applySelection {background:#3288ff; color:white; border-color:#3288ff; padding:4px 20px;}
        #%1 QPushButton#applySelection:hover {background:#2678eb; border-color:#2678eb;}
        #%1 QPushButton#closeEditor {border:0; padding:0; min-height:24px;}
    )").arg(dialog->objectName()));
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(16, 12, 16, 14);
    layout->setSpacing(12);
    auto* header = new QHBoxLayout;
    if (closeConfirmation) header->addSpacing(24);
    header->addWidget(new QLabel(title, dialog), 1, Qt::AlignCenter);
    auto* cross = new QPushButton(QStringLiteral("×"), dialog);
    cross->setObjectName(QStringLiteral("closeEditor"));
    cross->setFixedWidth(24);
    if (closeConfirmation) cross->setAutoDefault(false);
    QObject::connect(cross, &QPushButton::clicked, dialog, &QDialog::reject);
    header->addWidget(cross);
    layout->addLayout(header);
    auto* message = new QLabel(text, dialog);
    message->setWordWrap(true);
    layout->addWidget(message);
    auto* footer = new QHBoxLayout;
    if (dontAsk) {
        *dontAsk = new QCheckBox(QStringLiteral("不再提示"), dialog);
        footer->addWidget(*dontAsk);
    }
    footer->addStretch();
    auto* no = new QPushButton(closeConfirmation ? QStringLiteral("否") : QStringLiteral("不显示"), dialog);
    auto* yes = new QPushButton(closeConfirmation ? QStringLiteral("是") : QStringLiteral("显示图标"), dialog);
    if (closeConfirmation) no->setAutoDefault(false);
    yes->setObjectName(QStringLiteral("applySelection"));
    yes->setDefault(true);
    QObject::connect(no, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(yes, &QPushButton::clicked, dialog, &QDialog::accept);
    footer->addWidget(no);
    footer->addWidget(yes);
    layout->addLayout(footer);
    dialog->adjustSize();
    dialog->move(owner.globalContentRect().center() - QPoint(dialog->width() / 2, dialog->height() / 2));
    return dialog;
}

int lockMask(PinCloseSource source) {
    switch (source) {
    case PinCloseSource::Mouse: return 2;
    case PinCloseSource::Key: return 4;
    case PinCloseSource::Direct: return 15;
    }
    return 15;
}

}  // namespace

void PinWindow::requestClose(bool destroy, PinCloseSource source) {
    if (closed_) return;
    const auto cfg = settingsStore_ ? settingsStore_->current() : settings_;
    if (viewport_.locked && (source == PinCloseSource::Direct || (cfg.pin_lock_type & lockMask(source)))) {
        if (source != PinCloseSource::Direct && cfg.pin_show_lock_tips) showLockTip();
        return;
    }

    auto& selection = PinMultiSelection::instance();
    const auto group = destroy ? QList<QPointer<PinWindow>>{} : selection.activeGroup(*this);
    const int confirmation = source == PinCloseSource::Direct ? 0 :
                             (source == PinCloseSource::Key ? 1 : 4) << int(destroy);
    const bool ask = group.isEmpty() ? (cfg.pin_confirmation_flags & confirmation) :
        cfg.pin_confirmation_flags && !readUiState(uiStatePath(settingsStore_, "pin_ui_state.json"))
                                           .value(skipGroupCloseKey).toBool();
    const auto execute = [this, group, destroy, source]() {
        if (closed_) return;
        if (group.isEmpty()) {
            closeAsReplacedSource(destroy);
            return;
        }
        PinMultiSelection::instance().clear();
        for (const auto& pin : group) {
            if (!pin || pin->isClosed()) continue;
            const int flags = pin->settingsStore_ ? pin->settingsStore_->current().pin_lock_type : pin->settings_.pin_lock_type;
            if (pin->isLocked() && (source == PinCloseSource::Direct || (flags & lockMask(source)))) continue;
            pin->closeAsReplacedSource(false);
        }
    };
    if (!ask) {
        execute();
        return;
    }
    if (findChild<QDialog*>(QStringLiteral("pinConfirmDialog"), Qt::FindDirectChildrenOnly) ||
        (mouse_.confirmCooldown.isValid() && mouse_.confirmCooldown.elapsed() < 200)) return;
    QCheckBox* dontAsk = nullptr;
    const QString prompt = !group.isEmpty() ? QStringLiteral("确定要关闭全部 %1 个选中的贴图吗？").arg(group.size()) :
                           destroy ? QStringLiteral("确定要销毁贴图吗？") : QStringLiteral("确定要关闭贴图吗？");
    auto* dialog = buildPinPrompt(*this, prompt, &dontAsk);
    connect(dialog, &QDialog::finished, this, [this, dialog, dontAsk, execute, confirmation, group](int result) {
        mouse_.confirmCooldown.start();
        dialog->deleteLater();
        if (closed_) return;
        if (!group.isEmpty() && dontAsk->isChecked()) savePromptPreference(settingsStore_, "pin_ui_state.json", skipGroupCloseKey);
        if (result != QDialog::Accepted) return;
        if (group.isEmpty() && dontAsk->isChecked()) {
            auto cfg = settingsStore_ ? settingsStore_->current() : settings_;
            cfg.pin_confirmation_flags &= ~confirmation;
            settings_.pin_confirmation_flags = cfg.pin_confirmation_flags;
            if (settingsStore_) (void)settingsStore_->save(cfg);
        }
        QTimer::singleShot(0, this, execute);
    });
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void PinWindow::promptTaskbarIcon() {
    if (closed_ || taskbarPrompt_ ||
        readUiState(uiStatePath(settingsStore_, "local_state.json")).value(skipTaskbarKey).toBool()) return;
    auto* dialog = buildPinPrompt(*this,
        QStringLiteral("贴图取消置顶时，是否在任务栏显示图标以便找回？（可在【设置】-【贴图】中修改）"), nullptr);
    taskbarPrompt_ = dialog;
    connect(dialog, &QDialog::finished, this, [this, dialog](int result) {
        dialog->deleteLater();
        if (taskbarPrompt_ != dialog) return;
        taskbarPrompt_.clear();
        auto cfg = settingsStore_ ? settingsStore_->current() : settings_;
        cfg.pin_show_taskbar_when_unpinned = result == QDialog::Accepted;
        if (settingsStore_ && settingsStore_->save(cfg).ok) {
            savePromptPreference(settingsStore_, "local_state.json", skipTaskbarKey);
            emit taskbarPreferenceChanged();
        }
        settings_.pin_show_taskbar_when_unpinned = cfg.pin_show_taskbar_when_unpinned;
        syncWindowChrome();
        emit stateChanged();
    });
    dialog->open();
}

void PinWindow::dismissTaskbarPrompt() {
    if (!taskbarPrompt_) return;
    auto* dialog = taskbarPrompt_.data();
    taskbarPrompt_.clear();
    dialog->reject();
}

}  // namespace swooframe::ui
