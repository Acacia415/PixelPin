#include "ui/desktop/fixed_toolbar_widget.hpp"

#include <limits>
#include <optional>

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QScreen>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::ui {
namespace {

constexpr qint64 maxStateBytes = 8192;

QString statePath(const contracts::ISettingsStore& store, const char* file) {
    const auto path = store.storagePolicy().dataDirectory / file;
    return store.isStoragePathAllowed(path, true) ? QString::fromStdU16String(path.u16string()) : QString{};
}

QJsonObject readStateFile(const QString& path) {
    if (path.isEmpty()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxStateBytes) return {};
    return QJsonDocument::fromJson(file.read(maxStateBytes + 1)).object();
}

std::optional<QPoint> savedPosition(const QJsonValue& value) {
    const auto coordinates = value.toArray();
    if (coordinates.size() != 2) return {};
    constexpr auto invalid = std::numeric_limits<qint64>::max();
    const auto x = coordinates[0].toInteger(invalid);
    const auto y = coordinates[1].toInteger(invalid);
    constexpr qint64 limit = 1'000'000;
    if (x <= -limit || x >= limit || y <= -limit || y >= limit) return {};
    return QPoint(static_cast<int>(x), static_cast<int>(y));
}

}  // namespace

QJsonObject DesktopEntryController::readDesktopState() const {
    return stateStore_ ? readStateFile(statePath(*stateStore_, "desktop_state.json")) : QJsonObject{};
}

bool DesktopEntryController::writeDesktopState(const QString& key, const QJsonValue& value) {
    if (!stateStore_) return true;
    const auto path = statePath(*stateStore_, "desktop_state.json");
    const auto lockPath = statePath(*stateStore_, "desktop_state.json.lock");
    if (path.isEmpty() || lockPath.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QLockFile lock(lockPath);
    if (!lock.tryLock(500) || QFileInfo(path).size() > maxStateBytes) return false;
    auto current = readStateFile(path);
    if (value.isUndefined()) current.remove(key);
    else current.insert(key, value);
    const auto payload = QJsonDocument(current).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    return payload.size() <= maxStateBytes && file.open(QIODevice::WriteOnly) &&
           file.write(payload) == payload.size() && file.commit();
}

QWidget* DesktopEntryController::activeWindow() const {
    return settings_.desktop_toolbar_mode == 1 ? static_cast<QWidget*>(fixedBar_.get())
                                               : static_cast<QWidget*>(ball_.get());
}

void DesktopEntryController::savePosition(int mode, const QPoint& point) {
    if (!writeDesktopState(QString::number(mode), QJsonArray{point.x(), point.y()}))
        emit stateSaveFailed(QStringLiteral("无法保存桌面工具栏位置。"));
}

void DesktopEntryController::restorePosition(int mode, const QRect& previousGeometry) {
    if (mode == 2) return;
    auto* window = activeWindow();
    const auto stored = savedPosition(readDesktopState().value(QString::number(mode)));
    const auto center = stored ? *stored + QPoint(window->width() / 2, window->height() / 2)
                               : previousGeometry.isValid() ? previousGeometry.center() : window->geometry().center();
    auto* screen = QApplication::screenAt(center);
    if (!screen) screen = QApplication::primaryScreen();
    if (!screen) return;
    const auto area = screen->availableGeometry();

    QPoint position(area.right() - 76, area.center().y() - 52);
    if (stored) {
        position = *stored;
    } else if (previousGeometry.isValid()) {
        const int x = center.x() < area.center().x() ? previousGeometry.left()
                                                     : previousGeometry.right() + 1 - window->width();
        position = QPoint(x, center.y() - window->height() / 2);
    } else if (mode == 1) {
        position.setX(area.right() + 1 - window->width() - 16);
    }
    window->move(mode == 0 ? constrainBallToWorkArea(position, area)
                           : constrainToWorkArea(position, window->size(), area));
}

void DesktopEntryController::hideForToday() {
    auto tomorrow = QDateTime::currentDateTime().addDays(1);
    tomorrow.setTime(QTime(0, 0));
    const auto until = tomorrow.toMSecsSinceEpoch();
    if (!writeDesktopState(QStringLiteral("hidden_until_ms"), until)) {
        emit stateSaveFailed(QStringLiteral("无法保存今日隐藏状态。"));
        return;
    }
    hiddenUntil_ = until;
    setHiddenReason(QStringLiteral("today"), true);
}

void DesktopEntryController::repositionOnDisplayChange() {
    const int mode = settings_.desktop_toolbar_mode;
    if (mode == 2) return;
    ball_->resetDocking(true);
    auto* window = activeWindow();
    auto* screen = QApplication::screenAt(window->geometry().center());
    if (!screen) screen = QApplication::primaryScreen();
    if (!screen) return;
    const auto area = screen->availableGeometry();
    const auto bounded = mode == 0 ? constrainBallToWorkArea(window->pos(), area)
                                   : constrainToWorkArea(window->pos(), window->size(), area);
    if (bounded != window->pos()) {
        window->move(bounded);
        savePosition(mode, bounded);
    }
    probeNativeEnvironment();
}

void DesktopEntryController::updateSnooze() {
    if (!hiddenUntil_ || hiddenUntil_ > QDateTime::currentMSecsSinceEpoch()) return;
    if (!writeDesktopState(QStringLiteral("hidden_until_ms"), QJsonValue::Undefined))
        emit stateSaveFailed(QStringLiteral("今日隐藏已到期，但未能清除保存状态。"));
    hiddenUntil_ = 0;
    setHiddenReason(QStringLiteral("today"), false);
}

bool DesktopEntryController::restoreTools() {
    if ((hiddenUntil_ || readDesktopState().value("hidden_until_ms").toInteger()) &&
        !writeDesktopState(QStringLiteral("hidden_until_ms"), QJsonValue::Undefined)) {
        emit stateSaveFailed(QStringLiteral("无法保存桌面工具栏恢复状态。"));
        return false;
    }
    hiddenUntil_ = 0;
    setHiddenReason(QStringLiteral("today"), false);
    setHiddenReason(QStringLiteral("temporary"), false);
    return true;
}

}  // namespace swooframe::ui
