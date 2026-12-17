#include <QApplication>
#include <QComboBox>
#include <QImage>
#include <QListWidget>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyleOptionComboBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QWheelEvent>
#include <QtTest>

#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/settings/settings_widgets.hpp"

namespace {

using namespace swooframe::contracts;
using namespace swooframe::ui;

double averageLuminance(const QImage& image, const QRect& rect) {
    const QRect clamped = rect.intersected(image.rect());
    if (clamped.isEmpty()) return 0.0;
    double sum = 0.0;
    int count = 0;
    for (int y = clamped.top(); y <= clamped.bottom(); y += 4) {
        for (int x = clamped.left(); x <= clamped.right(); x += 4) {
            sum += relativeLuminance(image.pixelColor(x, y));
            ++count;
        }
    }
    return count > 0 ? sum / count : 0.0;
}

int countBrightWhitePixels(const QImage& image, const QRect& rect) {
    const QRect clamped = rect.intersected(image.rect());
    int count = 0;
    for (int y = clamped.top(); y <= clamped.bottom(); y += 2) {
        for (int x = clamped.left(); x <= clamped.right(); x += 2) {
            const QColor c = image.pixelColor(x, y);
            if (c.red() >= 242 && c.green() >= 242 && c.blue() >= 242) ++count;
        }
    }
    return count;
}

class FluentSettingsB3Test final : public QObject {
    Q_OBJECT

private slots:
    void cleanup() {
        SettingsData light{};
        light.theme_mode = 0;
        light.glass_effect = "liquid";
        applyTheme(*qApp, light);
    }

    void allNinePagesRenderWithoutOpaqueWhitePatchesInDarkModeAcrossSizes() {
        SettingsData dark{};
        dark.theme_mode = 1;
        dark.glass_effect = "liquid";
        dark.ocr_confirmation = 3;  // 截图 + 复制选定文本
        applyTheme(*qApp, dark);

        SettingsDialogShell dialog(dark);
        QCOMPARE(dialog.pageCount(), 9);
        for (const QSize size : {QSize(768, 600), QSize(883, 795)}) {
            dialog.resize(size);
            dialog.show();
            QCoreApplication::processEvents();
            for (int page = 0; page < dialog.pageCount(); ++page) {
                dialog.setCurrentPageIndex(page);
                QCoreApplication::processEvents();
                const QImage snap = dialog.grab().toImage();
                const QRect inner = snap.rect().adjusted(8, 8, -8, -8);
                const double lum = averageLuminance(snap, inner);
                const int whiteSamples = countBrightWhitePixels(snap, inner);
                const int totalSamples = (inner.width() / 2) * (inner.height() / 2);
                QVERIFY2(lum < 0.16, qPrintable(QStringLiteral("Dark settings page %1 too bright: %2").arg(page).arg(lum)));
                QVERIFY2(whiteSamples < totalSamples / 20,
                         qPrintable(QStringLiteral("Dark settings page %1 leaked opaque white area").arg(page)));
            }
        }
    }

    void firstVisitFitsLongLabelsAfterThePageIsStyled() {
        SettingsData cfg{};
        applyTheme(*qApp, cfg);
        SettingsDialogShell dialog(cfg);
        dialog.setSystemPreferencesManagedExternally(true);
        dialog.resize(768, 600);
        dialog.show();
        for (int page : {3, 7}) {
            dialog.setCurrentPageIndex(page);
            QCoreApplication::processEvents();
            const QString label = page == 3 ? QStringLiteral("词边界或任意位置自动换行")
                                            : QStringLiteral("侧键后退单击");
            int checked = 0;
            for (auto* combo : dialog.pagesStack()->currentWidget()->findChildren<QComboBox*>()) {
                if (!combo->isVisible() || combo->findText(label) < 0) continue;
                QStyleOptionComboBox option;
                option.initFrom(combo);
                const auto field = combo->style()->subControlRect(
                    QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, combo);
                const int needed = combo->fontMetrics().horizontalAdvance(label);
                QVERIFY2(field.width() >= needed, qPrintable(QStringLiteral("%1: %2 < %3")
                    .arg(label).arg(field.width()).arg(needed)));
                ++checked;
            }
            QVERIFY(checked > 0);
        }
    }

    void equivalentMaterialsKeepWindowAndCardsInSync() {
        SettingsData cfg{};
        cfg.theme_mode = 0;
        cfg.glass_effect = "liquid";
        applyTheme(*qApp, cfg);
        SettingsDialogShell dialog(cfg);
        dialog.setSystemPreferencesManagedExternally(true);
        dialog.show();
        const auto cards = dialog.findChildren<GlassCard*>();
        QVERIFY(!cards.empty());
        for (const char* name : {"acrylic", "liquid"}) {
            cfg.glass_effect = name;
            applyTheme(*qApp, cfg);
            dialog.applyExternalSettings(cfg);
            QCoreApplication::processEvents();
            const auto expected = QString::fromLatin1(name);
            QCOMPARE(dialog.property("glassEffect").toString(), expected);
            QCOMPARE(dialog.glassEffect(), expected);
            for (const auto* card : cards) QCOMPARE(card->glassEffect(), expected);
        }
    }

    void liveThemeSwitchAppliesImmediatelyAndOnlyCommitsOnClose() {
        SettingsData initial{};
        initial.theme_mode = 0;
        initial.glass_effect = "liquid";
        swooframe::fakes::FakeSettingsStore store;
        QVERIFY(store.save(initial).ok);

        SettingsDialogShell dialog(initial, &store);
        dialog.show();
        dialog.setCurrentPageIndex(1);  // 外观
        QCoreApplication::processEvents();

        auto* modeCombo = dialog.fieldControl<QComboBox>("theme_mode");
        auto* materialCombo = dialog.fieldControl<QComboBox>("glass_effect");
        QVERIFY(modeCombo && materialCombo);
        QCOMPARE(store.saveCount(), 1);  // Only the initial setup save

        const int darkIdx = modeCombo->findData(1);
        QVERIFY(darkIdx >= 0);
        modeCombo->setCurrentIndex(darkIdx);
        QCoreApplication::processEvents();

        QCOMPARE(dialog.property("effectiveDarkMode").toBool(), true);
        const QString activePageStyle = dialog.pagesStack()->currentWidget()->styleSheet();
        QVERIFY(activePageStyle.contains(QStringLiteral("chevron-down-light.svg")));
        QVERIFY(activePageStyle.contains(QStringLiteral("spin-down-light.svg")));
        QVERIFY(activePageStyle.contains(QStringLiteral("qlineargradient")));
        QVERIFY(dialog.pagesStack()->styleSheet().isEmpty());
        const QImage darkSnap = dialog.grab().toImage();
        QVERIFY(averageLuminance(darkSnap, darkSnap.rect().adjusted(10, 10, -10, -10)) < 0.16);
        // Live preview staged without persisting to disk yet
        QCOMPARE(store.saveCount(), 1);

        const int solidIdx = materialCombo->findData(QStringLiteral("solid"));
        QVERIFY(solidIdx >= 0);
        materialCombo->setCurrentIndex(solidIdx);
        QCoreApplication::processEvents();
        QVERIFY(!dialog.pagesStack()->currentWidget()->styleSheet().contains(QStringLiteral("qlineargradient")));
        QVERIFY(dialog.pagesStack()->styleSheet().isEmpty());
        QCOMPARE(store.saveCount(), 1);

        QVERIFY(dialog.close());
        QCOMPARE(store.saveCount(), 2);
        QCOMPARE(store.current().theme_mode, 1);
        QCOMPARE(store.current().glass_effect, std::string("solid"));
    }

    void wheelNeverMutatesCombosOrSpinBoxesAndOcrSummaryStaysIntact() {
        SettingsData cfg{};
        cfg.theme_mode = 1;
        cfg.ocr_confirmation = 3;
        applyTheme(*qApp, cfg);

        SettingsDialogShell dialog(cfg);
        dialog.show();
        dialog.setCurrentPageIndex(0);
        QCoreApplication::processEvents();

        auto* langCombo = dialog.fieldControl<QComboBox>("app_language");
        auto* ocrConfirm = dynamic_cast<SettingsFlagsCombo*>(dialog.findFieldWidget("ocr_confirmation"));
        QVERIFY(langCombo && ocrConfirm);
        QCOMPARE(ocrConfirm->accessibleDescription(), QStringLiteral("截图;复制选定文本"));

        const int beforeLang = langCombo->currentIndex();
        langCombo->setFocus();
        QWheelEvent wheel(QPointF(10, 10), langCombo->mapToGlobal(QPoint(10, 10)), QPoint(), QPoint(0, -120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(langCombo, &wheel);
        QCOMPARE(langCombo->currentIndex(), beforeLang);

        dialog.setCurrentPageIndex(2);
        QCoreApplication::processEvents();
        auto* spin = dialog.fieldControl<QSpinBox>("magnifier_power");
        QVERIFY(spin);
        const int beforeSpin = spin->value();
        spin->setFocus();
        QWheelEvent spinWheel(QPointF(10, 10), spin->mapToGlobal(QPoint(10, 10)), QPoint(), QPoint(0, -120),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(spin, &spinWheel);
        QCOMPARE(spin->value(), beforeSpin);
    }

    void navigationIconsUseContrastMatchedInkForLightAndDarkSelections() {
        const QIcon lightIcon = settingsNavigationIcon(QStringLiteral("系统"), QColor(QStringLiteral("#3388ff")), false);
        const QIcon darkIcon = settingsNavigationIcon(QStringLiteral("系统"), QColor(QStringLiteral("#3388ff")), true);
        const QImage lightSel = lightIcon.pixmap(QSize(24, 24), QIcon::Selected).toImage();
        const QImage darkSel = darkIcon.pixmap(QSize(24, 24), QIcon::Selected).toImage();

        auto avgOpaqueLum = [](const QImage& img) {
            double sum = 0.0;
            int n = 0;
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    const QColor c = img.pixelColor(x, y);
                    if (c.alpha() > 200) { sum += relativeLuminance(c); ++n; }
                }
            }
            return n > 0 ? sum / n : -1.0;
        };
        // Light selected icon sits on soft #DCEBFF pill -> ink must be dark blue, not white!
        const double lightLum = avgOpaqueLum(lightSel);
        const double darkLum = avgOpaqueLum(darkSel);
        QVERIFY2(lightLum >= 0.0 && lightLum < 0.30, "Light selected nav icon should use deep ink on soft blue pill");
        QVERIFY2(darkLum > 0.45, "Dark selected nav icon should use crisp light ink on deep blue pill");
    }

    void themeSwitchAvoidsHiddenPageAndGlobalEventStormsWhileUpdatingVisitedPages() {
        struct EventProbe final : QObject {
            int styleChanges = 0;
            int fontChanges = 0;
            bool eventFilter(QObject*, QEvent* e) override {
                if (e->type() == QEvent::StyleChange) ++styleChanges;
                else if (e->type() == QEvent::FontChange) ++fontChanges;
                return false;
            }
        };

        SettingsData cfg{};
        cfg.theme_mode = 0;
        cfg.glass_effect = "liquid";
        applyTheme(*qApp, cfg);

        swooframe::fakes::FakeSettingsStore store;
        QVERIFY(store.save(cfg).ok);
        SettingsDialogShell dialog(cfg, &store);
        dialog.setCurrentPageIndex(1);
        dialog.show();
        QCoreApplication::processEvents();
        connect(&dialog, &SettingsDialogShell::settingsChanged, this, [](const SettingsData& next) {
            applyTheme(*qApp, next);
        });

        EventProbe probe;
        qApp->installEventFilter(&probe);
        auto* modeCombo = dialog.fieldControl<QComboBox>("theme_mode");
        auto* effectCombo = dialog.fieldControl<QComboBox>("glass_effect");
        QVERIFY(modeCombo && effectCombo);

        modeCombo->setCurrentIndex(modeCombo->findData(1));
        QCoreApplication::processEvents();
        QVERIFY2(probe.styleChanges < 2500, qPrintable(QStringLiteral("Too many StyleChange events: %1").arg(probe.styleChanges)));
        QVERIFY2(probe.fontChanges < 250, qPrintable(QStringLiteral("Too many FontChange events: %1").arg(probe.fontChanges)));

        // Unvisited hidden pages are styled on demand when selected, with zero mixed old/new theme visuals.
        for (int p : {0, 2, 7}) {
            dialog.setCurrentPageIndex(p);
            QCoreApplication::processEvents();
            QVERIFY(dialog.pagesStack()->currentWidget()->styleSheet().contains(QStringLiteral("chevron-down-light.svg")));
            const QImage snap = dialog.grab().toImage();
            QVERIFY(averageLuminance(snap, snap.rect().adjusted(8, 8, -8, -8)) < 0.16);
        }

        // Switching liquid -> acrylic (both frosted) must skip redundant style cascades.
        probe.styleChanges = 0;
        probe.fontChanges = 0;
        SettingsData acrylicCfg = dialog.currentSettings();
        acrylicCfg.glass_effect = "acrylic";
        dialog.applyExternalSettings(acrylicCfg);
        applyTheme(*qApp, acrylicCfg);
        QCoreApplication::processEvents();
        QVERIFY2(probe.styleChanges < 20, qPrintable(QStringLiteral("Redundant StyleChange on liquid->acrylic: %1").arg(probe.styleChanges)));

        // Repeated identical applyTheme calls must be no-ops.
        probe.styleChanges = 0;
        applyTheme(*qApp, acrylicCfg);
        QCOMPARE(probe.styleChanges, 0);
        qApp->removeEventFilter(&probe);
    }

    void builtinShortcutTabsIgnoreWheelUseChevronArrowsAndKeepScrollbarSelectable() {
        SettingsData cfg{};
        cfg.theme_mode = 0;
        cfg.glass_effect = "liquid";
        applyTheme(*qApp, cfg);

        SettingsDialogShell dialog(cfg);
        dialog.show();
        dialog.setCurrentPageIndex(6);
        QCoreApplication::processEvents();

        auto* builtin = dialog.findChild<QWidget*>(QStringLiteral("builtinShortcutsEditor"));
        QVERIFY(builtin);
        auto* tabs = builtin->findChild<QTabWidget*>();
        QVERIFY(tabs);
        auto* tabBar = tabs->tabBar();
        QVERIFY(tabBar);
        auto* scrollArea = qobject_cast<QScrollArea*>(dialog.pagesStack()->currentWidget());
        QVERIFY(scrollArea && scrollArea->verticalScrollBar());

        // Scrolling wheel over QTabBar or its scroll buttons must scroll the page, never switch tabs.
        scrollArea->verticalScrollBar()->setValue(40);
        QCoreApplication::processEvents();
        const int beforeTab = tabs->currentIndex();
        const int beforeScroll = scrollArea->verticalScrollBar()->value();
        QWheelEvent tabWheel(QPointF(20, 10), tabBar->mapToGlobal(QPointF(20, 10)), QPoint(), QPoint(0, -120),
                             Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(tabBar, &tabWheel);
        QCOMPARE(tabs->currentIndex(), beforeTab);
        QVERIFY(scrollArea->verticalScrollBar()->value() > beforeScroll);

        // Both scroll buttons must carry crisp Fluent chevron icons (not blank padded blocks).
        const auto scrollButtons = tabBar->findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly);
        QCOMPARE(scrollButtons.size(), 2);
        for (auto* btn : scrollButtons) {
            QCOMPARE(btn->arrowType(), Qt::NoArrow);
            QCOMPARE(btn->iconSize(), QSize(14, 14));
            QVERIFY(!btn->icon().isNull());
            QWheelEvent btnWheel(QPointF(5, 5), btn->mapToGlobal(QPointF(5, 5)), QPoint(), QPoint(0, -120),
                                 Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(btn, &btnWheel);
            QCOMPARE(tabs->currentIndex(), beforeTab);
        }

        // Clicking a tab still switches normally, and stylesheets expose clean arrow/scrollbar styling.
        QTest::mouseClick(tabBar, Qt::LeftButton, Qt::NoModifier, tabBar->tabRect(1).center());
        QCOMPARE(tabs->currentIndex(), 1);
        const QString glassQss = buildGlassStylesheet(QColor(QStringLiteral("#3388ff")), false, QStringLiteral("liquid"));
        QVERIFY(glassQss.contains(QStringLiteral("QTabBar QToolButton {background:transparent;")));
        QVERIFY(glassQss.contains(QStringLiteral("QScrollBar:vertical {background:transparent; width:10px;")));
        QVERIFY(glassQss.contains(QStringLiteral("QScrollBar::handle:vertical:hover")));
        QVERIFY(scrollArea->verticalScrollBar()->width() >= 10);
        if (dialog.hasGlassWindowFrame()) {
            const int sbRight = scrollArea->verticalScrollBar()->mapTo(&dialog, QPoint(scrollArea->verticalScrollBar()->width(), 0)).x();
            QVERIFY(sbRight <= dialog.width() - 7);
        }
    }
};

}  // namespace

QTEST_MAIN(FluentSettingsB3Test)
#include "test_ui_fluent_settings_b3.moc"
