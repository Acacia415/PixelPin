#include <algorithm>
#include <map>

#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QImage>
#include <QPainter>
#include <QScrollArea>
#include <QSlider>
#include <QtTest>

#include "swooframe/contracts/settings_data.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"
#include "ui/toolbar/annotation_subbar.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"
#include "ui/toolbar/mark_toolbar_options.hpp"
#include "ui/toolbar/toolbar_customizer_dialog.hpp"

namespace {

using namespace swooframe::ui;

double averageLuminance(const QImage& image, const QRect& rect) {
    const QRect clamped = rect.intersected(image.rect());
    if (clamped.isEmpty()) return 0.0;
    double sum = 0.0;
    int count = 0;
    for (int y = clamped.top(); y <= clamped.bottom(); y += 2) {
        for (int x = clamped.left(); x <= clamped.right(); x += 2) {
            sum += relativeLuminance(image.pixelColor(x, y));
            ++count;
        }
    }
    return count > 0 ? sum / count : 0.0;
}

int countBrightWhitePixels(const QImage& image, const QRect& rect) {
    const QRect clamped = rect.intersected(image.rect());
    int count = 0;
    for (int y = clamped.top(); y <= clamped.bottom(); ++y) {
        for (int x = clamped.left(); x <= clamped.right(); ++x) {
            const QColor c = image.pixelColor(x, y);
            if (c.alpha() > 220 && c.red() >= 240 && c.green() >= 240 && c.blue() >= 240) ++count;
        }
    }
    return count;
}

QImage renderWidget(QWidget& widget, const QColor& fill) {
    QImage canvas(widget.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(fill);
    widget.render(&canvas, {}, {}, QWidget::DrawWindowBackground | QWidget::DrawChildren);
    return canvas;
}

QImage makeCadBackdrop(int w, int h) {
    QImage img(w, h, QImage::Format_RGBA8888);
    img.fill(QColor(QStringLiteral("#121720")));
    QPainter p(&img);
    p.setPen(QColor(QStringLiteral("#1f2937")));
    for (int x = 0; x < w; x += 24) p.drawLine(x, 0, x, h);
    for (int y = 0; y < h; y += 24) p.drawLine(0, y, w, y);
    return img;
}

void applyTestTheme(int mode, const char* color, const char* effect) {
    swooframe::contracts::SettingsData s{};
    s.theme_mode = mode;
    s.theme_color = color;
    s.glass_effect = effect;
    applyTheme(*qApp, s);
}

class FluentToolbarB2Test final : public QObject {
    Q_OBJECT

private slots:
    void cleanup() {
        applyTestTheme(0, "#ff3388ff", "liquid");
    }

    void darkModeEliminatesLightPanelsAndWhitePillsAcrossCaptureMoreAndPinMarkup() {
        applyTestTheme(1, "#ff3388ff", "liquid");
        QImage cad = makeCadBackdrop(960, 220);

        QWidget host;
        host.resize(960, 220);
        CaptureMainToolbar toolbar(&host, 1, CaptureMainToolbar::Mode::Capture);
        toolbar.setGlassEffect(QStringLiteral("liquid"));
        toolbar.setBackdropImage(cad);
        toolbar.move(16, 16);
        ToolbarUiStyle style;
        style.selectManualMosaic(swooframe::contracts::AnnotationKind::Mosaic, true);
        toolbar.syncAnnotationState(QStringLiteral("mosaic"), style, false);
        toolbar.toggleSecondaryBar();
        host.show();
        toolbar.show();
        QCoreApplication::processEvents();

        const QImage rendered = renderWidget(toolbar, QColor(QStringLiteral("#121720")));
        const QRect mainRect = toolbar.mainBarRect().toRect().adjusted(4, 4, -4, -4);
        const QRect subRect = toolbar.subBar()->geometry().adjusted(4, 4, -4, -4);
        const QRect moreRect = toolbar.secondaryBar()->geometry().adjusted(4, 4, -4, -4);

        // Dark mode overlay panels must stay dark (no hardcoded dark=false light sheet!)
        QVERIFY2(averageLuminance(rendered, mainRect) < 0.15, "Dark capture main bar fell back to light surface");
        QVERIFY2(averageLuminance(rendered, subRect) < 0.15, "Dark annotation subbar fell back to light surface");
        QVERIFY2(averageLuminance(rendered, moreRect) < 0.15, "Dark secondary more bar fell back to light surface");

        // Unselected subbar pills must NOT render bright white fill boxes in dark mode
        auto* pixelate = toolbar.subBar()->findChild<SubPillButton*>(QStringLiteral("manualPixelateButton"));
        auto* tiles = toolbar.subBar()->findChild<SubPillButton*>(QStringLiteral("manualIndependentTilesButton"));
        auto* slider = toolbar.subBar()->findChild<QSlider*>(QStringLiteral("manualMosaicStrength"));
        QVERIFY(pixelate && tiles && slider);
        QVERIFY(tiles->isSelectedState());
        QVERIFY(!pixelate->isSelectedState());
        QCOMPARE(slider->value(), 12);

        const QRect pixelateInToolbar(pixelate->mapTo(&toolbar, QPoint(0, 0)), pixelate->size());
        const int whiteInsideUnselected = countBrightWhitePixels(rendered, pixelateInToolbar);
        const int totalPixels = pixelateInToolbar.width() * pixelateInToolbar.height();
        QVERIFY2(whiteInsideUnselected < totalPixels / 8, "Unselected pill painted opaque white box in dark mode");

        // PinMarkup reuse path must also follow dark mode (no hardcoded false in paintGlass)
        CaptureMainToolbar pinBar(nullptr, 1, CaptureMainToolbar::Mode::PinMarkup);
        pinBar.setGlassEffect(QStringLiteral("liquid"));
        pinBar.syncAnnotationState(QStringLiteral("mosaic"), style, true);
        pinBar.show();
        QCoreApplication::processEvents();
        const QImage pinImg = renderWidget(pinBar, QColor(QStringLiteral("#121720")));
        QVERIFY2(averageLuminance(pinImg, pinBar.mainBarRect().toRect().adjusted(4, 4, -4, -4)) < 0.15,
                 "PinMarkup toolbar fell back to light surface in dark mode");
    }

    void solidModeNeverLeaksVividBackdropAndHotThemeSwitchRefreshesSubbarCombos() {
        QImage vividMagenta(920, 180, QImage::Format_RGBA8888);
        vividMagenta.fill(QColor(255, 0, 220, 255));
        QImage vividGreen(920, 180, QImage::Format_RGBA8888);
        vividGreen.fill(QColor(0, 230, 60, 255));

        applyTestTheme(1, "#ff3388ff", "solid");
        QWidget host;
        host.resize(920, 180);
        CaptureMainToolbar toolbar(&host, 1);
        toolbar.setGlassEffect(QStringLiteral("solid"));
        toolbar.syncAnnotationState(QStringLiteral("text"), ToolbarUiStyle{}, false);
        host.show();
        toolbar.show();
        QCoreApplication::processEvents();

        toolbar.setBackdropImage(vividMagenta);
        const QImage onMagenta = renderWidget(toolbar, Qt::black);
        toolbar.setBackdropImage(vividGreen);
        const QImage onGreen = renderWidget(toolbar, Qt::black);
        QCOMPARE(onMagenta.pixelColor(24, 18), onGreen.pixelColor(24, 18));

        auto* fontCombo = toolbar.subBar()->fontFamilyCombo();
        QVERIFY(fontCombo != nullptr);
        const QString darkComboQss = fontCombo->styleSheet();
        QVERIFY(darkComboQss.contains(QStringLiteral("spin-down-light.svg")));

        // Hot theme switch to light must immediately refresh subbar combo stylesheet and surface polarity
        applyTestTheme(0, "#ff3388ff", "liquid");
        QCoreApplication::processEvents();
        const QString lightComboQss = fontCombo->styleSheet();
        QVERIFY(lightComboQss != darkComboQss);
        QVERIFY(lightComboQss.contains(QStringLiteral("spin-down.svg")));
        const QImage lightImg = renderWidget(toolbar, Qt::white);
        QVERIFY(averageLuminance(lightImg, toolbar.mainBarRect().toRect().adjusted(4, 4, -4, -4)) > 0.65);
    }

    void subbarPillsNeverClipAcrossIconScaleLevelsAndPreserveMosaicDefaults() {
        applyTestTheme(0, "#ff3388ff", "liquid");
        CaptureMainToolbar toolbar(nullptr, 1);
        ToolbarUiStyle style;
        toolbar.syncAnnotationState(QStringLiteral("mosaic"), style, false);
        auto* slider = toolbar.subBar()->findChild<QSlider*>(QStringLiteral("manualMosaicStrength"));
        auto* tiles = toolbar.subBar()->findChild<SubPillButton*>(QStringLiteral("manualIndependentTilesButton"));
        QVERIFY(slider && tiles);
        QCOMPARE(slider->value(), 5);
        tiles->click();
        QCOMPARE(slider->value(), 12);

        for (int level : {0, 1, 2}) {
            toolbar.setIconSizeLevel(level);
            toolbar.show();
            QCoreApplication::processEvents();
            QFont boldFont = tiles->font();
            boldFont.setWeight(QFont::DemiBold);
            QVERIFY2(QFontMetrics(boldFont).horizontalAdvance(tiles->text()) <= tiles->width(),
                     "Selected DemiBold pill text clipped at icon scale level");
            QVERIFY(toolbar.subBar()->rect().contains(tiles->geometry()));
            QVERIFY(toolbar.subBar()->rect().contains(slider->geometry()));
        }
    }

    void customizerAndMarkOptionsDialogsAdaptToDarkThemeWithoutWhiteBlocks() {
        applyTestTheme(1, "#ff3388ff", "liquid");
        ToolbarCustomizerDialog customizer(QLatin1StringView(kDefaultCaptureFunctionButtons), nullptr,
                                           QStringLiteral("liquid"), QColor(QStringLiteral("#ff3388ff")));
        customizer.show();
        MarkToolbarOptionsDialog markDlg(QLatin1StringView(kDefaultMarkToolbarButtons), nullptr,
                                         QStringLiteral("liquid"), QColor(QStringLiteral("#ff3388ff")), true);
        markDlg.show();
        QCoreApplication::processEvents();

        const QImage custImg = customizer.grab().toImage();
        const QImage markImg = markDlg.grab().toImage();
        QVERIFY(averageLuminance(custImg, custImg.rect().adjusted(8, 8, -8, -8)) < 0.25);
        QVERIFY(averageLuminance(markImg, markImg.rect().adjusted(8, 8, -8, -8)) < 0.25);

        // B6: both customizer dialogs keep swooframeGlassDialog property despite custom objectName
        // and non-opaque scroll viewports / row hosts, and support live theme + material switches.
        QVERIFY(customizer.property("swooframeGlassDialog").toBool());
        QVERIFY(markDlg.property("swooframeGlassDialog").toBool());
        auto* scroll = customizer.findChild<QScrollArea*>();
        QVERIFY(scroll && !scroll->autoFillBackground() && !scroll->viewport()->autoFillBackground());
        for (auto* row : customizer.rowWidgets()) {
            QVERIFY(!row->autoFillBackground());
        }
        auto* cols = markDlg.findChild<QWidget*>(QStringLiteral("ColumnsContainer"));
        auto* recycle = markDlg.findChild<QWidget*>(QStringLiteral("RecycleIconsWidget"));
        QVERIFY(cols && !cols->autoFillBackground());
        QVERIFY(recycle && !recycle->autoFillBackground());

        // Live theme switch dark -> light updates both dialogs cleanly without stale dark cards
        applyTestTheme(0, "#ff3388ff", "liquid");
        customizer.setGlassAppearance(QStringLiteral("liquid"), QColor(QStringLiteral("#ff3388ff")), false);
        markDlg.setGlassAppearance(QStringLiteral("liquid"), QColor(QStringLiteral("#ff3388ff")), false);
        QCoreApplication::processEvents();
        const QImage custLight = customizer.grab().toImage();
        const QImage markLight = markDlg.grab().toImage();
        QVERIFY(averageLuminance(custLight, custLight.rect().adjusted(8, 8, -8, -8)) > 0.70);
        QVERIFY(averageLuminance(markLight, markLight.rect().adjusted(8, 8, -8, -8)) > 0.70);

        // Preserve drag reorder, visibility, and restore defaults behavior
        const QString before = customizer.serializedValue();
        QVERIFY(customizer.moveActionByDelta(QStringLiteral("pin"), -1));
        QVERIFY(customizer.setActionVisibility(QStringLiteral("pin"), 2));
        QVERIFY(customizer.serializedValue() != before);
        customizer.restoreDefaults();
        QCOMPARE(customizer.serializedValue(), QLatin1StringView(kDefaultCaptureFunctionButtons));
    }

    void toolbarInitAvoidsDuplicateStyleEventsAndPreservesLazyHotSwitch() {
        struct SubbarStyleCounter final : public QObject {
            int total = 0;
            int duplicateSame = 0;
            std::map<QObject*, QString> lastQss;
            bool eventFilter(QObject* obj, QEvent* ev) override {
                if (ev->type() == QEvent::StyleChange) {
                    if (auto* w = qobject_cast<QWidget*>(obj)) {
                        if (qobject_cast<QComboBox*>(w) || qobject_cast<QSlider*>(w)) {
                            const QString qss = w->styleSheet();
                            auto it = lastQss.find(obj);
                            if (it != lastQss.end() && it->second == qss) ++duplicateSame;
                            lastQss[obj] = qss;
                            ++total;
                        }
                    }
                }
                return false;
            }
        };

        for (int mode : {0, 1}) {
            for (const char* effect : {"liquid", "solid"}) {
                applyTestTheme(mode, "#ff3388ff", effect);
                SubbarStyleCounter counter;
                qApp->installEventFilter(&counter);
                QWidget host;
                const QString eff = QString::fromLatin1(effect);
                CaptureMainToolbar toolbar(&host, 1, CaptureMainToolbar::Mode::Capture, eff);
                toolbar.setGlassEffect(eff);
                toolbar.setVisibleToolSlots(QLatin1StringView(kDefaultMarkToolbarButtons));
                toolbar.setFunctionButtonsConfig(QLatin1StringView(kDefaultCaptureFunctionButtons), true);
                AnnotationSubBar standalone(&host, eff);
                standalone.setGlassEffect(eff);
                CaptureMainToolbar pinBar(&host, 1, CaptureMainToolbar::Mode::PinMarkup, eff);
                pinBar.setGlassEffect(eff);
                qApp->removeEventFilter(&counter);
                QCOMPARE(counter.total, 0);
                QCOMPARE(counter.duplicateSame, 0);
            }
        }

        // Lazy activation styles only the needed tool controls once and still hot-switches cleanly
        applyTestTheme(1, "#ff3388ff", "solid");
        QWidget host;
        CaptureMainToolbar toolbar(&host, 1, CaptureMainToolbar::Mode::Capture, QStringLiteral("solid"));
        auto* sub = toolbar.subBar();
        QCOMPARE(sub->fontFamilyCombo()->count(), 0);
        QVERIFY(sub->fontFamilyCombo()->styleSheet().isEmpty());

        SubbarStyleCounter activateCounter;
        qApp->installEventFilter(&activateCounter);
        ToolbarUiStyle style;
        toolbar.syncAnnotationState(QStringLiteral("text"), style, false);
        const QString darkSolidQss = sub->fontFamilyCombo()->styleSheet();
        QVERIFY(!darkSolidQss.isEmpty());
        QVERIFY(darkSolidQss.contains(QStringLiteral("spin-down-light.svg")));
        QVERIFY(sub->fontFamilyCombo()->count() >= 8);
        // Repeated identical sync & setGlassEffect must trigger zero additional StyleChange events
        const int eventsAfterFirstSync = activateCounter.total;
        QVERIFY(eventsAfterFirstSync > 0);
        toolbar.syncAnnotationState(QStringLiteral("text"), style, false);
        toolbar.setGlassEffect(QStringLiteral("solid"));
        QCOMPARE(activateCounter.total, eventsAfterFirstSync);

        applyTestTheme(0, "#ff3388ff", "liquid");
        toolbar.setGlassEffect(QStringLiteral("liquid"));
        QCoreApplication::processEvents();
        const QString lightLiquidQss = sub->fontFamilyCombo()->styleSheet();
        QVERIFY(lightLiquidQss != darkSolidQss);
        QVERIFY(lightLiquidQss.contains(QStringLiteral("spin-down.svg")));
        const int eventsAfterHotSwitch = activateCounter.total;
        QVERIFY(eventsAfterHotSwitch > eventsAfterFirstSync);
        toolbar.setGlassEffect(QStringLiteral("liquid"));
        toolbar.syncAnnotationState(QStringLiteral("text"), style, false);
        QCOMPARE(activateCounter.total, eventsAfterHotSwitch);
        qApp->removeEventFilter(&activateCounter);
    }
};

}  // namespace

QTEST_MAIN(FluentToolbarB2Test)
#include "test_ui_fluent_toolbar_b2.moc"
