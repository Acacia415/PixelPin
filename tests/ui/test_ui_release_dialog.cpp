#include <QApplication>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QToolButton>
#include <QScrollArea>
#include <QtTest>

#include "ui/foundation/theme_manager.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

using namespace swooframe;

class ReleaseDialogTest final : public QObject {
    Q_OBJECT

    void snapshot(QWidget* widget, const QString& name) {
        QCoreApplication::processEvents();
        if (!qEnvironmentVariableIsSet("SWOOFRAME_RELEASE_PREVIEWS")) return;
        const auto path = QDir(qEnvironmentVariable("SWOOFRAME_RELEASE_PREVIEWS")).filePath(name + ".png");
        QVERIFY(widget->grab().save(path));
    }

private slots:
    void versionOnEveryPage() {
        QCoreApplication::setApplicationVersion(QStringLiteral("v3.0.0"));
        contracts::SettingsData settings;
        settings.theme_mode = 0;
        ui::applyTheme(*qApp, settings);
        QVERIFY(QFile::exists(QStringLiteral(":/swooframe/icons/swooframe.ico")));
        QVERIFY(!qApp->windowIcon().pixmap(16, 16).isNull());
        ui::SettingsDialogShell shell(settings);
        QCOMPARE(shell.windowTitle(), QStringLiteral("衔帧 Swooframe 配置"));
        shell.resize(768, 600);
        shell.show();
        auto* nav = shell.findChild<QListWidget*>("settingsNavigation");
        auto* label = shell.findChild<QLabel*>("settingsVersion");
        auto* current = shell.findChild<QLabel*>("updateCurrentVersion");
        QVERIFY(nav && label && current);
        QCOMPARE(current->text(), label->text());
        QCOMPARE(label->text(), QStringLiteral("Swooframe  v3.0.0"));
        for (int row = 0; row < nav->count(); ++row) {
            nav->setCurrentRow(row);
            QCoreApplication::processEvents();
            QVERIFY(label->isVisible());
            QVERIFY(label->fontMetrics().horizontalAdvance(label->text()) <= label->contentsRect().width());
            QVERIFY(!label->geometry().intersects(nav->geometry()));
        }
        nav->setCurrentRow(0);
        for (auto* area : shell.findChildren<QScrollArea*>()) {
            if (area->isAncestorOf(current)) area->ensureWidgetVisible(current, 0, 160);
        }
        snapshot(&shell, "settings");
    }

    void releaseSurfaces_data() {
        QTest::addColumn<int>("mode");
        QTest::newRow("light") << 0;
        QTest::newRow("dark") << 1;
    }

    void releaseSurfaces() {
        QFETCH(int, mode);
        contracts::SettingsData settings;
        settings.theme_mode = mode;
        ui::applyTheme(*qApp, settings);
        contracts::ReleaseInfo info{true, "3.0.0", "v3.0.1", "改进安装和更新界面。\n升级成功后将显示版本提醒。",
                                    {}, {}, 46898933};
        ui::ReleaseUpdateProgressDialog dialog(info, nullptr);
        dialog.presentOffer(true, false);
        dialog.show();
        const auto suffix = QString::number(mode);
        snapshot(&dialog, "offer" + suffix);
        auto* accept = dialog.findChild<QPushButton*>("releaseAccept");
        auto* later = dialog.findChild<QPushButton*>("releaseLater");
        QVERIFY(accept && later && later->isDefault());
        QCOMPARE(accept->text(), QStringLiteral("下载并安装"));
        dialog.presentOffer(true, true);
        QCOMPARE(accept->text(), QStringLiteral("安装并重启"));
        dialog.setProgress({0, 0, false, {}});
        QCOMPARE(dialog.progressBar()->maximum(), 0);
        dialog.setProgress({18759574, 46898933, false, {}});
        QVERIFY(!accept->isVisible());
        QCOMPARE(dialog.progressBar()->value(), 40);
        snapshot(&dialog, "progress" + suffix);
        dialog.setProgress({46898933, 46898933, true, {}});
        QVERIFY(dialog.isSha256Verified());
        settings.glass_effect = "solid";
        settings.theme_mode = 1 - mode;
        ui::applyTheme(*qApp, settings);
        dialog.syncAppearance();
        QCOMPARE(dialog.glassEffect(), QStringLiteral("solid"));
        QCOMPARE(dialog.explicitDark().value(), !mode);
        dialog.close();

        ui::showReleaseNotice(QStringLiteral("当前版本 v3.0.1，已自动重启。"));
        QCoreApplication::processEvents();
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (widget->objectName() != "releaseNotice" || !widget->isVisible()) continue;
            QVERIFY(widget->testAttribute(Qt::WA_ShowWithoutActivating));
            QVERIFY(widget->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
            snapshot(widget, "notice" + suffix);
            widget->findChild<QToolButton*>()->click();
            QVERIFY(!widget->isVisible());
            return;
        }
        QFAIL("Expected a non-activating completion notice");
    }
};

QTEST_MAIN(ReleaseDialogTest)
#include "test_ui_release_dialog.moc"
