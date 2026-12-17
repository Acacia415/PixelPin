#include <QApplication>
#include <QImage>
#include <QToolButton>
#include <QtTest>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/glass_caption_bar.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/settings/settings_widgets.hpp"

using swooframe::contracts::SettingsData;
using swooframe::ui::GlassCaptionBar;
using swooframe::ui::GlassDialog;
using swooframe::ui::SettingsCaption;
using swooframe::ui::applyTheme;
using swooframe::ui::buildGlassStylesheet;
using swooframe::ui::needsGlassCaptionForPlatform;

class SettingsCaptionTest final : public QObject {
    Q_OBJECT

private slots:
    void clientCaptionUsesOneHoverAndFocusStyleForAllButtons() {
        QWidget window;
        SettingsCaption caption(&window);
        QCOMPARE(caption.height(), 34);
        const auto buttons = caption.findChildren<QToolButton*>();
        QCOMPARE(buttons.size(), 3);
        const QStringList labels{QStringLiteral("最小化"), QStringLiteral("最大化"), QStringLiteral("关闭")};
        for (int i = 0; i < buttons.size(); ++i) {
            const auto* button = buttons[i];
            QCOMPARE(button->size(), QSize(46, 34));
            QCOMPARE(button->iconSize(), QSize(12, 12));
            QCOMPARE(button->focusPolicy(), Qt::NoFocus);
            QCOMPARE(button->toolTip(), labels[i]);
            QCOMPARE(button->accessibleName(), labels[i]);
            QCOMPARE(button->styleSheet(), buttons.front()->styleSheet());
            QVERIFY(button->styleSheet().contains(QStringLiteral("rgba(120,128,140,45)")));
        }
    }

    void physicalResizeWidthMatchesPythonAtFractionalScale() {
        QCOMPARE(SettingsCaption::resizeBorder(1.0), 6);
        QCOMPARE(SettingsCaption::resizeBorder(1.25), 8);
        QCOMPARE(SettingsCaption::resizeBorder(1.5), 9);
        QCOMPARE(SettingsCaption::resizeBorder(1.75), 10);
        QCOMPARE(SettingsCaption::resizeBorder(2.0), 12);
        QCOMPARE(SettingsCaption::resizeBorder(2.75), 16);
    }

    void captionPlatformDecisionCoversWindows10Windows11AndOffscreen() {
        QVERIFY(needsGlassCaptionForPlatform(QStringLiteral("windows"), 19045));
        QVERIFY(needsGlassCaptionForPlatform(QStringLiteral("windows"), 22000));
        QVERIFY(needsGlassCaptionForPlatform(QStringLiteral("windows"), 26300));
        QVERIFY(!needsGlassCaptionForPlatform(QStringLiteral("windows"), 0));
        QVERIFY(!needsGlassCaptionForPlatform(QStringLiteral("offscreen"), 26300));
        QVERIFY(!needsGlassCaptionForPlatform(QStringLiteral("offscreen"), 19045));
    }

    void captionIconsAdaptToLightAndDarkThemesAndGlassDialogKeepsPropertySelector() {
        auto* app = qobject_cast<QApplication*>(QCoreApplication::instance());
        QVERIFY(app != nullptr);

        SettingsData lightCfg;
        lightCfg.theme_mode = 0;
        applyTheme(*app, lightCfg);

        GlassDialog dlg(nullptr, QStringLiteral("liquid"), QColor(QStringLiteral("#3388ff")), false);
        dlg.setObjectName(QStringLiteral("CustomNamedGlassDialog"));
        QVERIFY(dlg.property("swooframeGlassDialog").toBool());
        QVERIFY(buildGlassStylesheet(QColor(QStringLiteral("#3388ff")), false, QStringLiteral("liquid"))
                    .contains(QStringLiteral("QDialog[swooframeGlassDialog=\"true\"] {background:transparent;")));

        SettingsCaption caption(&dlg);
        const QImage lightClose = caption.findChildren<QToolButton*>().last()->icon().pixmap(12, 12).toImage();

        SettingsData darkCfg;
        darkCfg.theme_mode = 1;
        applyTheme(*app, darkCfg);
        dlg.setGlassAppearance(QStringLiteral("liquid"), QColor(QStringLiteral("#3388ff")), true);
        caption.syncTheme();
        const QImage darkClose = caption.findChildren<QToolButton*>().last()->icon().pixmap(12, 12).toImage();
        QVERIFY(!lightClose.isNull() && !darkClose.isNull());
        QVERIFY(lightClose != darkClose);

        GlassCaptionBar closeOnlyBar(&dlg, false);
        QCOMPARE(closeOnlyBar.height(), 34);
        QCOMPARE(closeOnlyBar.findChildren<QToolButton*>().size(), 1);
        QCOMPARE(closeOnlyBar.findChildren<QToolButton*>().first()->toolTip(), QStringLiteral("关闭"));
        dlg.enableGlassWindowFrame(&closeOnlyBar, false);
        QVERIFY(dlg.hasGlassWindowFrame());
        QVERIFY(dlg.windowFlags().testFlag(Qt::FramelessWindowHint));
    }
};

QTEST_MAIN(SettingsCaptionTest)
#include "test_ui_settings_caption.moc"
