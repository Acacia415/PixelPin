#include <QToolButton>
#include <QtTest>

#include "ui/settings/settings_widgets.hpp"

using pixelpin::ui::SettingsCaption;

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
};

QTEST_MAIN(SettingsCaptionTest)
#include "test_ui_settings_caption.moc"
