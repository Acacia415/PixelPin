#include <array>

#include <QApplication>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QStyleOptionButton>
#include <QtTest>

#include "swooframe/contracts/settings_data.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/settings_check_box.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

using namespace swooframe::ui;

class FluentThemeB1Test final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        ensureFoundationIconsInitialized();
    }

    void defaultAndCustomAccentsMeetContrastAcrossLightAndDark() {
        const std::array<QColor, 11> accents{
            QColor(QStringLiteral("#ff3388ff")),
            QColor(QStringLiteral("#ffffe600")),  // very bright yellow
            QColor(QStringLiteral("#ff0a1430")),  // very dark navy
            QColor(QStringLiteral("#ffe11d74")),  // vivid magenta
            QColor(QStringLiteral("#ff9966ff")),  // REVIEW-B1 dark #primary hover counterexample
            QColor(QStringLiteral("#ff808080")),  // REVIEW-B1 light neutral gray counterexample
            QColor(QStringLiteral("#ffff3300")),  // REVIEW-B1 dark QPalette::Highlight counterexample
            QColor(QStringLiteral("#ff99ff33")),  // REVIEW-B1 dark selectedHoverBg counterexample
            QColor(QStringLiteral("#ffccff33")),  // REVIEW-B1 light bright lime over CAD counterexample
            QColor(QStringLiteral("#ff000000")),  // extreme black
            QColor()                              // invalid -> default fallback
        };
        const QColor cadBg(0x21, 0x29, 0x32);
        const QColor paperBg(0xFF, 0xFF, 0xFF);
        const QColor blackBg(0x00, 0x00, 0x00);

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

                    // Check composited toolbar readability on BOTH panel ends over CAD, white, and black
                    for (const QColor& scene : {cadBg, paperBg, blackBg}) {
                        const QColor panelHigh = compositeColorOver(t.panelTop, scene);
                        const QColor panelLow = compositeColorOver(t.panelBottom, scene);
                        for (const QColor& panel : {panelHigh, panelLow}) {
                            QVERIFY2(contrastRatio(t.textPrimary, panel) >= 4.5,
                                     qPrintable(QStringLiteral("textPrimary contrast low dark=%1").arg(dark)));
                            QVERIFY2(contrastRatio(t.textSecondary, panel) >= 4.5,
                                     qPrintable(QStringLiteral("textSecondary contrast low dark=%1").arg(dark)));
                            QVERIFY2(contrastRatio(t.iconPrimary, panel) >= 3.0,
                                     qPrintable(QStringLiteral("iconPrimary contrast low dark=%1").arg(dark)));
                            QVERIFY2(contrastRatio(t.focusRing, panel) >= 3.0,
                                     qPrintable(QStringLiteral("focusRing contrast low dark=%1 accent=%2")
                                                    .arg(dark).arg(t.accent.name())));
                            QVERIFY2(contrastRatio(t.sliderFill, panel) >= 3.0,
                                     qPrintable(QStringLiteral("sliderFill contrast low dark=%1 accent=%2")
                                                    .arg(dark).arg(t.accent.name())));
                        }
                    }

                    // Selected pill normal & hover readability
                    QVERIFY2(contrastRatio(t.selectedFg, t.selectedBg) >= 4.5,
                             qPrintable(QStringLiteral("selectedFg/Bg low dark=%1 accent=%2").arg(dark).arg(t.accent.name())));
                    QVERIFY2(contrastRatio(t.selectedFg, t.selectedHoverBg) >= 4.5,
                             qPrintable(QStringLiteral("selectedFg/HoverBg low dark=%1 accent=%2").arg(dark).arg(t.accent.name())));

                    // Primary / navigation normal, hover, pressed readability
                    QVERIFY2(contrastRatio(t.navSelectedFg, t.navSelectedBg) >= 4.5,
                             qPrintable(QStringLiteral("navSelected low dark=%1 accent=%2").arg(dark).arg(t.accent.name())));
                    QVERIFY2(contrastRatio(t.navSelectedFg, t.navSelectedHoverBg) >= 4.5,
                             qPrintable(QStringLiteral("navSelectedHover low dark=%1 accent=%2").arg(dark).arg(t.accent.name())));
                    QVERIFY2(contrastRatio(t.navSelectedFg, t.navSelectedPressedBg) >= 4.5,
                             qPrintable(QStringLiteral("navSelectedPressed low dark=%1 accent=%2").arg(dark).arg(t.accent.name())));

                    // Danger (restoreSettings) normal, hover, pressed readability
                    QVERIFY2(contrastRatio(t.dangerFg, t.dangerBg) >= 4.5, "danger normal contrast < 4.5");
                    QVERIFY2(contrastRatio(t.dangerFg, t.dangerHoverBg) >= 4.5, "danger hover contrast < 4.5");
                    QVERIFY2(contrastRatio(t.dangerFg, t.dangerPressedBg) >= 4.5, "danger pressed contrast < 4.5");

                    // Settings card text readability over composited window + card
                    const QColor cardOverWin = compositeColorOver(t.cardTop, t.windowSolid);
                    QVERIFY(contrastRatio(t.textPrimary, cardOverWin) >= 4.5);
                    QVERIFY(contrastRatio(t.textSecondary, cardOverWin) >= 4.5);
                }
            }
        }

        // Verify QPalette::Highlight / HighlightedText pair under REVIEW-B1 counterexamples
        auto* app = qobject_cast<QApplication*>(QApplication::instance());
        QVERIFY(app != nullptr);
        for (const char* hex : {"#ff3388ff", "#ff9966ff", "#ffff3300", "#ff808080", "#ff99ff33"}) {
            for (const int mode : {0, 1}) {
                swooframe::contracts::SettingsData cfg{};
                cfg.theme_mode = mode;
                cfg.theme_color = hex;
                cfg.glass_effect = "liquid";
                applyTheme(*app, cfg);
                const QPalette pal = app->palette();
                QVERIFY2(contrastRatio(pal.color(QPalette::HighlightedText), pal.color(QPalette::Highlight)) >= 4.5,
                         qPrintable(QStringLiteral("QPalette Highlight pair low mode=%1 hex=%2").arg(mode).arg(hex)));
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

        swooframe::contracts::SettingsData cfg{};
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

    void renderedRestoreAndPrimaryButtonsMeetContrastAcrossNormalHoverPressed() {
        auto* app = qobject_cast<QApplication*>(QApplication::instance());
        QVERIFY(app != nullptr);
        for (const bool primary : {false, true}) {
            const bool dark = primary;
            const QColor accent(primary ? QStringLiteral("#ff9966ff") : QStringLiteral("#ff3388ff"));
            swooframe::contracts::SettingsData cfg{};
            cfg.theme_mode = dark ? 1 : 0;
            cfg.theme_color = accent.name(QColor::HexArgb).toStdString();
            cfg.glass_effect = "liquid";
            applyTheme(*app, cfg);

            QPushButton button(primary ? QStringLiteral("复制") : QStringLiteral("恢复所有默认设置"));
            button.setObjectName(primary ? QStringLiteral("primary") : QStringLiteral("restoreSettings"));
            if (!primary) button.setStyleSheet(buildGlassStylesheet(accent, dark, QStringLiteral("liquid")));
            button.resize(190, 38);
            button.ensurePolished();

            for (int stateIdx = 0; stateIdx < 3; ++stateIdx) {
                QStyleOptionButton opt;
                opt.initFrom(&button);
                opt.text = button.text();
                opt.state = QStyle::State_Enabled | QStyle::State_Active | QStyle::State_Raised;
                if (stateIdx >= 1) opt.state |= QStyle::State_MouseOver;
                if (stateIdx == 2) opt.state |= QStyle::State_Sunken;
                QImage frame(button.size(), QImage::Format_ARGB32_Premultiplied);
                frame.fill(dark ? QColor(QStringLiteral("#1e2836")) : QColor(QStringLiteral("#f8fafc")));
                QPainter painter(&frame);
                button.style()->drawControl(QStyle::CE_PushButton, &opt, &painter, &button);
                painter.end();

                const QColor bg = frame.pixelColor(9, 15);
                double maxRatio = 1.0;
                for (int y = 5; y < 33; ++y) {
                    for (int x = 24; x < 166; ++x) {
                        maxRatio = std::max(maxRatio, contrastRatio(frame.pixelColor(x, y), bg));
                    }
                }
                QVERIFY2(maxRatio >= 4.5,
                         qPrintable(QStringLiteral("Rendered %1 state=%2 ratio=%3 < 4.5")
                                        .arg(button.objectName()).arg(stateIdx).arg(maxRatio, 0, 'f', 2)));
            }
        }
    }
};

QTEST_MAIN(FluentThemeB1Test)
#include "test_ui_fluent_theme_b1.moc"
