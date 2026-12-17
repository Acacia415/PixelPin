#include "ui/desktop/fixed_toolbar_widget.hpp"

#include <QApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPolygonF>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

#include "ui/foundation/dwm_glass_helper.hpp"

namespace swooframe::ui {
namespace {

class ReenableIllustration final : public QWidget {
public:
    explicit ReenableIllustration(QWidget* parent) : QWidget(parent) { setFixedSize(328, 122); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QColor("#dddddd"));
        painter.setBrush(QColor("#f3f3f3"));
        painter.drawRoundedRect(QRectF(1, 1, 326, 120), 6, 6);
        painter.fillRect(QRect(8, 8, 67, 105), Qt::white);
        painter.setPen(QColor("#3388ff"));
        painter.drawText(QRect(16, 18, 55, 24), Qt::AlignLeft, QStringLiteral("系统"));
        painter.setPen(QColor("#666666"));
        painter.drawText(QRect(92, 15, 220, 24), Qt::AlignLeft, QStringLiteral("系统"));
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        painter.drawRoundedRect(QRectF(85, 45, 232, 58), 5, 5);
        auto font = painter.font();
        font.setPixelSize(11);
        painter.setFont(font);
        painter.setPen(QColor("#333333"));
        painter.drawText(QRect(94, 59, 105, 24), Qt::AlignVCenter, QStringLiteral("桌面工具栏显示"));
        painter.setPen(QColor("#3388ff"));
        painter.setBrush(QColor("#f8fbff"));
        painter.drawRoundedRect(QRectF(202, 58, 104, 26), 3, 3);
        painter.drawText(QRect(209, 58, 80, 26), Qt::AlignVCenter, QStringLiteral("悬浮球模式"));
        painter.drawPolyline(QPolygonF{QPointF(292, 69), QPointF(296, 73), QPointF(300, 69)});
    }
};

}  // namespace

void DesktopEntryController::showDesktopMenu(const QPoint& globalPos, bool closeMenu) {
    if (activeMenu_) activeMenu_->close();
    auto* menu = new QMenu(activeWindow());
    menu->setObjectName(QStringLiteral("desktopToolsMenu"));
    activeMenu_ = menu;
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    connect(menu, &QMenu::aboutToHide, this, [this] {
        if (settings_.desktop_toolbar_mode == 0) ball_->scheduleDrawerCollapse();
    });

    const auto addModeSwitch = [this](QMenu& target) {
        const int mode = settings_.desktop_toolbar_mode == 0 ? 1 : 0;
        target.addAction(mode == 1 ? QStringLiteral("工具栏模式") : QStringLiteral("图标模式"), this, [this, mode] {
            auto updated = settings_;
            updated.desktop_toolbar_mode = mode;
            emit settingsUpdated(updated);
        });
    };
    const auto addHideConditions = [this](QMenu& target) {
        const auto addFlag = [this, &target](const QString& title, bool contracts::SettingsData::* field) {
            auto* action = target.addAction(title);
            action->setCheckable(true);
            action->setChecked(settings_.*field);
            connect(action, &QAction::triggered, this, [this, field](bool checked) {
                auto updated = settings_;
                updated.*field = checked;
                emit settingsUpdated(updated);
            });
        };
        addFlag(QStringLiteral("全屏时隐藏"), &contracts::SettingsData::desktop_hide_fullscreen);
        addFlag(QStringLiteral("截图时隐藏"), &contracts::SettingsData::desktop_hide_screenshot);
    };
    const auto addCloseActions = [this](QMenu& target) {
        target.addAction(QStringLiteral("今日不再显示"), this, &DesktopEntryController::hideForToday);
        target.addAction(QStringLiteral("永久关闭"), this, &DesktopEntryController::requestPermanentClose);
    };

    if (closeMenu) {
        addCloseActions(*menu);
        menu->addSeparator();
        addHideConditions(*menu);
        menu->addSeparator();
        addModeSwitch(*menu);
        menu->addAction(QStringLiteral("设置"), this, &DesktopEntryController::configurationRequested);
    } else {
        menu->addAction(QStringLiteral("设置"), this, &DesktopEntryController::configurationRequested);
        menu->addAction(QStringLiteral("自定义按钮"), this, &DesktopEntryController::customizationRequested);
        menu->addSeparator();
        addModeSwitch(*menu);
        menu->addSeparator();
        menu->addAction(QStringLiteral("延时截图"), this, [this] { emit actionRequested(QStringLiteral("delayScreenshot")); });
        auto* opacity = menu->addMenu(QStringLiteral("空闲透明度"));
        for (const int value : {20, 40, 60, 80, 100}) {
            auto* action = opacity->addAction(QStringLiteral("%1%").arg(value));
            action->setCheckable(true);
            action->setChecked(settings_.desktop_idle_opacity == value);
            connect(action, &QAction::triggered, this, [this, value] {
                auto updated = settings_;
                updated.desktop_idle_opacity = value;
                emit settingsUpdated(updated);
            });
        }
        menu->addSeparator();
        addHideConditions(*menu);
        menu->addAction(QStringLiteral("指定程序中隐藏..."), this, [this] {
            bool accepted = false;
            const auto processes = QInputDialog::getText(activeWindow(), QStringLiteral("指定程序中隐藏"),
                QStringLiteral("程序名或完整路径，使用分号分隔："), QLineEdit::Normal,
                QString::fromStdString(settings_.desktop_hide_processes), &accepted);
            if (!accepted) return;
            auto updated = settings_;
            updated.desktop_hide_processes = processes.trimmed().toStdString();
            emit settingsUpdated(updated);
        });
        menu->addSeparator();
        addCloseActions(*menu->addMenu(QStringLiteral("关闭")));
    }
    menu->popup(globalPos);
}

void DesktopEntryController::requestPermanentClose() {
    if (closeConfirmation_) return;
    auto* dialog = new GlassDialog(activeWindow(), QString::fromStdString(settings_.glass_effect));
    closeConfirmation_ = dialog;
    dialog->setObjectName(QStringLiteral("desktopCloseConfirmation"));
    dialog->setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("关闭悬浮球"));
    dialog->setWindowModality(Qt::ApplicationModal);
    dialog->setFixedWidth(360);

    auto* root = new QVBoxLayout(dialog);
    root->setContentsMargins(16, 16, 16, 16);
    root->setSpacing(12);
    auto* header = new QHBoxLayout();
    auto* icon = new QLabel(QStringLiteral("ⓘ"), dialog);
    icon->setStyleSheet(QStringLiteral("color:#3388ff;font-size:22px"));
    header->addWidget(icon, 0, Qt::AlignTop);
    auto* message = new QLabel(QStringLiteral("使用悬浮球可快速截图。确定要关闭此功能吗？"), dialog);
    message->setWordWrap(true);
    message->setMinimumHeight(36);
    header->addWidget(message, 1);
    auto* close = new QPushButton(QStringLiteral("×"), dialog);
    close->setFixedSize(28, 28);
    close->setStyleSheet(QStringLiteral("border:0;background:transparent;padding:0;font-size:20px;color:#888888"));
    connect(close, &QPushButton::clicked, dialog, &QDialog::reject);
    header->addWidget(close, 0, Qt::AlignTop);
    root->addLayout(header);
    root->addWidget(new ReenableIllustration(dialog));
    auto* hint = new QLabel(QStringLiteral("如需重新启用悬浮球，请前往托盘“配置” → 系统 → 桌面工具栏显示。"), dialog);
    hint->setWordWrap(true);
    hint->setMinimumHeight(32);
    hint->setStyleSheet(QStringLiteral("font-size:12px;color:#777777"));
    root->addWidget(hint);

    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(12);
    auto* disable = new QPushButton(QStringLiteral("永久关闭"), dialog);
    auto* keep = new QPushButton(QStringLiteral("保留"), dialog);
    for (auto* button : {disable, keep}) {
        button->setFixedSize(158, 36);
        buttons->addWidget(button);
    }
    keep->setDefault(true);
    keep->setStyleSheet(QStringLiteral("background:#3388ff;color:white;border:0;border-radius:4px"));
    root->addLayout(buttons);
    connect(keep, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(disable, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(dialog, &QDialog::finished, this, [this] {
        if (settings_.desktop_toolbar_mode == 0) ball_->scheduleDrawerCollapse();
    });
    connect(dialog, &QDialog::accepted, this, [this] {
        if (!restoreTools()) return;
        auto updated = settings_;
        updated.desktop_toolbar_mode = 2;
        emit settingsUpdated(updated);
    });

    dialog->adjustSize();
    const auto center = activeWindow()->geometry().center();
    auto* screen = QApplication::screenAt(center);
    if (!screen) screen = QApplication::primaryScreen();
    const QPoint position = center - QPoint(dialog->width() / 2, dialog->height() / 2);
    dialog->move(screen ? constrainToWorkArea(position, dialog->size(), screen->availableGeometry()) : position);
    dialog->show();
}

}  // namespace swooframe::ui
