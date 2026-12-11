#include "ui/pin/pin_multi_selection.hpp"
#include "ui/pin/pin_window.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLockFile>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>

namespace pixelpin::ui {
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

void saveSkipGroupClose(const contracts::ISettingsStore* settings) {
    const QString path = uiStatePath(settings, "pin_ui_state.json");
    const QString lockPath = uiStatePath(settings, "pin_ui_state.json.lock");
    if (path.isEmpty() || lockPath.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return;
    QLockFile lock(lockPath);
    if (!lock.tryLock(500)) return;
    auto state = readUiState(path);
    state.insert(skipGroupCloseKey, true);
    const QByteArray data = QJsonDocument(state).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (data.size() <= 16384 && file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) file.commit();
}

QDialog* buildCloseDialog(PinWindow& owner, const QString& text, QCheckBox*& dontAsk) {
    auto* dialog = new QDialog(&owner, Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    dialog->setObjectName(QStringLiteral("pinConfirmDialog"));
    dialog->setWindowTitle(QStringLiteral("关闭确认"));
    dialog->setFixedWidth(320);
    dialog->setStyleSheet(QStringLiteral(R"(
        #pinConfirmDialog {background:white; border:1px solid #d5d5d5; border-radius:8px;}
        #pinConfirmDialog QWidget {color:#272727; background:transparent; font-size:13px;}
        #pinConfirmDialog QPushButton {background:white; color:#333; border:1px solid #e2e2e2;
            border-radius:5px; padding:4px 14px; min-height:20px;}
        #pinConfirmDialog QPushButton:hover {background:#f0f5ff; border-color:#3288ff;}
        #pinConfirmDialog QPushButton#applySelection {background:#3288ff; color:white; border-color:#3288ff; padding:4px 20px;}
        #pinConfirmDialog QPushButton#applySelection:hover {background:#2678eb; border-color:#2678eb;}
        #pinConfirmDialog QPushButton#closeEditor {border:0; padding:0; min-height:24px;}
    )"));
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(16, 12, 16, 14);
    layout->setSpacing(12);
    auto* header = new QHBoxLayout;
    header->addSpacing(24);
    header->addWidget(new QLabel(QStringLiteral("关闭确认"), dialog), 1, Qt::AlignCenter);
    auto* cross = new QPushButton(QStringLiteral("×"), dialog);
    cross->setObjectName(QStringLiteral("closeEditor"));
    cross->setFixedWidth(24);
    cross->setAutoDefault(false);
    QObject::connect(cross, &QPushButton::clicked, dialog, &QDialog::reject);
    header->addWidget(cross);
    layout->addLayout(header);
    auto* message = new QLabel(text, dialog);
    message->setWordWrap(true);
    layout->addWidget(message);
    auto* footer = new QHBoxLayout;
    dontAsk = new QCheckBox(QStringLiteral("不再提示"), dialog);
    footer->addWidget(dontAsk);
    footer->addStretch();
    auto* no = new QPushButton(QStringLiteral("否"), dialog);
    auto* yes = new QPushButton(QStringLiteral("是"), dialog);
    no->setAutoDefault(false);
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
        if (cfg.pin_show_lock_tips) toast_->showToast(QStringLiteral("贴图已锁定，请先按 Ctrl+L 解锁"));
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
    auto* dialog = buildCloseDialog(*this, prompt, dontAsk);
    connect(dialog, &QDialog::finished, this, [this, dialog, dontAsk, execute, confirmation, group](int result) {
        mouse_.confirmCooldown.start();
        dialog->deleteLater();
        if (closed_) return;
        if (!group.isEmpty() && dontAsk->isChecked()) saveSkipGroupClose(settingsStore_);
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

}  // namespace pixelpin::ui
