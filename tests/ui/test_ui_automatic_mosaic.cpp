#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_ocr_engine.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/overlay/auto_mosaic_candidates.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

class AutomaticMosaicTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { Q_INIT_RESOURCE(assets); }

    void classifiesSensitiveSubstringsAndQrWithinTheSelection() {
        using namespace swooframe::contracts;
        OcrResult ocr;
        ocr.lines = {{"Contact qa@example.test for help", {1, 1, 280, 24}, {}, 1.0f, {}},
                     {"普通文本", {5, 31, 100, 22}, {}, 1.0f, {}}};
        QrCodeHit code;
        code.payload = "private link";
        code.bounds = {290, 80, 20, 30};
        ocr.qrCodes.push_back(code);
        const auto regions = swooframe::ui::makeAutoMosaicCandidates(ocr, {0, 0, 300, 100});
        QCOMPARE(regions.size(), std::size_t(4));
        QVERIFY(!regions[0].privacy);
        QVERIFY(regions[1].privacy);
        QCOMPARE(regions[1].group, QStringLiteral("qa@example.test"));
        QVERIFY(regions[1].bounds.width < regions[0].bounds.width);
        QVERIFY(!regions[2].privacy);
        QVERIFY(regions[3].privacy);
        QCOMPARE(regions[3].bounds, (PixelRect{290, 80, 10, 20}));
    }

    void activatesLegacyOptionsAndTogglesIdenticalTextAsOneAction() {
        using namespace swooframe::contracts;
        QTemporaryDir data(QDir::temp().filePath(QStringLiteral("swooframe-auto-mosaic-XXXXXX")));
        QVERIFY(data.isValid());
        const auto prior = qgetenv("SWOOFRAME_DATA_DIR");
        QVERIFY(qputenv("SWOOFRAME_DATA_DIR", data.path().toUtf8()));
        const auto restore = qScopeGuard([&] {
            if (prior.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", prior);
        });
        QFile state(data.filePath(QStringLiteral("auto_mosaic_state.json")));
        QVERIFY(state.open(QIODevice::WriteOnly));
        QVERIFY(state.write(R"({"mode":"blur","pixelate_strength":11,"blur_strength":23,"sync_enabled":true})") > 0);
        state.close();
        swooframe::fakes::FakeSettingsStore store;
        swooframe::fakes::FakeCaptureBackend capture;
        swooframe::fakes::FakeOcrEngine ocr;
        ocr.setCannedText("qa@example.test", "qa@example.test");
        ocr.setCannedQrPayload({});
        SettingsData settings;
        settings.element_detection = 0;
        settings.capture_qrcode_detect = 0;
        settings.auto_process_privacy_mosaic = false;
        swooframe::ui::CaptureSession session(capture, settings);
        session.bindServices(nullptr, &store, nullptr, nullptr, &ocr);
        session.showOverlays();
        const PixelRect selection{100, 100, 180, 125};
        session.setSelection(selection);
        QKeyEvent enable(QEvent::KeyPress, Qt::Key_BracketLeft, Qt::ShiftModifier);
        QVERIFY(session.handleKeyPress(&enable));
        auto& canvas = session.canvasBridge();
        QVERIFY(canvas.isAutoMosaicActive());
        QVERIFY(canvas.engine().primitives().empty());
        auto* screen = session.screenWindows().front().get();
        QTest::mouseClick(screen, Qt::LeftButton, Qt::NoModifier, QPoint(129, 118));
        QCOMPARE(canvas.engine().primitives().size(), std::size_t(1));
        const auto& item = canvas.engine().primitives().front();
        QCOMPARE(item.kind, AnnotationKind::GaussianBlur);
        QCOMPARE(item.style.effectStrength, 23);
        QCOMPARE(item.mosaicRegions.size(), std::size_t(2));
        QVERIFY(canvas.undo());
        QVERIFY(canvas.engine().primitives().empty());
        QVERIFY(canvas.redo());
        QCOMPARE(canvas.engine().primitives().front().mosaicRegions.size(), std::size_t(2));
        QTest::mouseClick(screen, Qt::LeftButton, Qt::NoModifier, QPoint(129, 118));
        QVERIFY(canvas.engine().primitives().empty());
        session.cancel();

        settings.auto_process_privacy_mosaic = true;
        swooframe::ui::CaptureSession automatic(capture, settings);
        automatic.bindServices(nullptr, &store, nullptr, nullptr, &ocr);
        QVERIFY(automatic.start());
        automatic.setSelection(selection);
        QVERIFY(automatic.handleKeyPress(&enable));
        const auto masks = automatic.canvasBridge().engine().primitives();
        QCOMPARE(masks.size(), std::size_t(1));
        QCOMPARE(masks.front().mosaicRegions.size(), std::size_t(2));
        automatic.cancel();
    }
};

QTEST_MAIN(AutomaticMosaicTest)
#include "test_ui_automatic_mosaic.moc"
