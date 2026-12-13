#include <array>

#include <QApplication>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QtTest>

#include "pixelpin/contracts/settings_data.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/settings_check_box.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

using namespace pixelpin::ui;

class FluentThemeB1Test final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        ensureFoundationIconsInitialized();
    }

    void defaultAndCustomAccentsMeetContrastAcrossLightAndDark() {
        const std::array<QColor, 5> accents{
            QColor(QStringLiteral("#ff3388ff")),
            QColor(QStringLiteral("#ffffe600")),  // very bright yellow
            QColor(QStringLiteral("#ff0a1430")),  // very dark navy
            QColor(QStringLiteral("#ffe11d74")),  // vivid magenta
            QColor()                              // invalid -> default fallback
        };
        const QColor cadBg(0x21, 0x29, 0x32);
        const QColor paperBg(0xFC, 0xFC, 0xFC);

        for (const bool dark : {false, true}) {
            for (const bool frosted : {true, false}) {
                for (const QColor& raw : accents) {
                    const UiSurfaceTokens t = deriveSurfaceTokens(raw, dark, frosted, false);
                    QVERIFY(t.accent.isValid());
                    if (!raw.isValid()) {
                        QCOMPARE(t.accent, QColor(QLatin1StringView(kDefaultAccentHex)));
                    } else {
                        QCOMPARE(t.accent.rgb(), raw.rgb());
                    }

                    // Check composited toolbar readability on both CAD and white paper
                    for (const QColor& scene : {cadBg, paperBg}) {
                        const QColor panelMid = compositeColorOver(t.panelTop, scene);
                        const QColor panelLow = compositeColorOver(t.panelBottom, scene);
                        QVERIFY2(contrastRatio(t.textPrimary, panelMid) >= 4.5,
                                 qPrintable(QStringLiteral("textPrimary contrast low dark=%1").arg(dark)));
                        QVERIFY2(contrastRatio(t.textPrimary, panelLow) >= 4.5,
                                 qPrintable(QStringLiteral("textPrimary low-end contrast low dark=%1").arg(dark)));
                        QVERIFY2(contrastRatio(t.iconPrimary, panelMid) >= 3.0,
                                 qPrintable(QStringLiteral("iconPrimary contrast low dark=%1").arg(dark)));
                        QVERIFY2(contrastRatio(t.focusRing, panelMid) >= 3.0,
                                 qPrintable(QStringLiteral("focusRing contrast low dark=%1").arg(dark)));
                        QVERIFY2(contrastRatio(t.sliderFill, panelMid) >= 3.0,
                                 qPrintable(QStringLiteral("sliderFill contrast low dark=%1").arg(dark)));
                    }

                    // Selected pill readability
                    QVERIFY2(contrastRatio(t.selectedFg, t.selectedBg) >= 4.5,
                             qPrintable(QStringLiteral("selectedFg/Bg contrast low dark=%1 accent=%2")
                                            .arg(dark)
                                            .arg(t.accent.name())));
                    QVERIFY2(contrastRatio(t.navSelectedFg, t.navSelectedBg) >= 4.5,
                             qPrintable(QStringLiteral("navSelected contrast low dark=%1 accent=%2")
                                            .arg(dark)
                                            .arg(t.accent.name())));

                    // Settings card text readability over composited window + card
                    const QColor cardOverWin = compositeColorOver(t.cardTop, t.windowSolid);
                    QVERIFY(contrastRatio(t.textPrimary, cardOverWin) >= 4.5);
                    QVERIFY(contrastRatio(t.textSecondary, cardOverWin) >= 4.0);
                }
            }
        }
    }

    void solidMaterialBlocksBackdropBleedAndDarkDiffersFromLight() {
        QImage loudGreen(160, 60, QImage::Format_RGBA8888);
        loudGreen.fill(QColor(0, 255, 0, 255));

        auto renderPanel = [&](const QString& effect, bool dark) {
            QImage out(160, 60, QImage::Format_ARGB32_Premultiplied);
            out.fill(QColor(0, 255, 0, 255));
            QPainter p(&out);
            paintFrostedOverlayPanel(p, loudGreen, QRect(0, 0, 160, 60), QRectF(0, 0, 160, 60), effect, 9.0, dark);
            return out.pixelColor(80, 30);
        };

        const QColor solidDark = renderPanel(QStringLiteral("solid"), true);
        const QColor solidLight = renderPanel(QStringLiteral("solid"), false);
        const QColor liquidDark = renderPanel(QStringLiteral("liquid"), true);
        const QColor liquidLight = renderPanel(QStringLiteral("liquid"), false);

        // Solid mode must be completely opaque (no loud green bleed-through)
        QCOMPARE(solidDark.alpha(), 255);
        QCOMPARE(solidLight.alpha(), 255);
        QVERIFY(solidDark.green() < 70);
        QVERIFY(solidLight.red() > 230 && solidLight.blue() > 235);

        // Dark and light liquid panels must have clearly separated luminance
        QVERIFY(relativeLuminance(liquidDark) < 0.12);
        QVERIFY(relativeLuminance(liquidLight) > 0.65);
    }

    void highContrastAndReducedMotionFallbacksWork() {
        QPalette hcPal;
        hcPal.setColor(QPalette::Window, Qt::black);
        hcPal.setColor(QPalette::Base, Qt::black);
        hcPal.setColor(QPalette::Button, Qt::black);
        hcPal.setColor(QPalette::WindowText, Qt::white);
        hcPal.setColor(QPalette::ButtonText, Qt::white);
        hcPal.setColor(QPalette::Highlight, QColor(0x00, 0xFF, 0xFF));
        hcPal.setColor(QPalette::HighlightedText, Qt::black);

        const UiSurfaceTokens hc = deriveSurfaceTokens(QColor(0x33, 0x88, 0xFF), true, true, true, &hcPal);
        QVERIFY(hc.highContrast);
        QVERIFY(!hc.frosted);
        QCOMPARE(hc.panelTop, QColor(Qt::black));
        QCOMPARE(hc.textPrimary, QColor(Qt::white));
        QCOMPARE(hc.selectedBg, QColor(0x00, 0xFF, 0xFF));
        QCOMPARE(hc.selectedFg, QColor(Qt::black));

        QCOMPARE(resolveTransitionDurationMs(100, true, false), 0);
        QCOMPARE(resolveTransitionDurationMs(100, false, true), 0);
        QCOMPARE(resolveTransitionDurationMs(100, false, false), 100);
        QCOMPARE(resolveTransitionDurationMs(0, false, false), 0);
    }

    void hotSwitchThemePropertiesAndSettingsCheckBoxRendering() {
        auto* app = qobject_cast<QApplication*>(QApplication::instance());
        QVERIFY(app != nullptr);

        pixelpin::contracts::SettingsData cfg{};
        cfg.theme_mode = 1;
        cfg.theme_color = "#ff22c55e";
        cfg.glass_effect = "liquid";
        applyTheme(*app, cfg);

        QCOMPARE(app->property("effectiveDarkMode").toBool(), true);
        QCOMPARE(app->property("themeAccentColor").value<QColor>(), QColor(QStringLiteral("#22c55e")));
        QCOMPARE(app->property("glassEffect").toString(), QStringLiteral("liquid"));

        SettingsCheckBox box(QStringLiteral("测试复选框"));
        box.setChecked(true);
        box.resize(box.sizeHint());
        QImage darkImg(box.size(), QImage::Format_ARGB32_Premultiplied);
        darkImg.fill(Qt::transparent);
        box.render(&darkImg);
        QVERIFY(darkImg.pixelColor(8, box.height() / 2).alpha() > 200);

        cfg.theme_mode = 0;
        cfg.theme_color = "#ff3388ff";
        cfg.glass_effect = "solid";
        applyTheme(*app, cfg);
        QCOMPARE(app->property("effectiveDarkMode").toBool(), false);
        QCOMPARE(app->property("glassEffect").toString(), QStringLiteral("solid"));
    }
};

QTEST_MAIN(FluentThemeB1Test)
#include "test_ui_fluent_theme_b1.moc"
