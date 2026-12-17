#include <algorithm>
#include <memory>

#include <QFile>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtTest>

#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/overlay/capture_presets.hpp"
#include "ui/overlay/capture_session.hpp"

using swooframe::contracts::PixelRect;
using swooframe::ui::CapturePresetStore;
using swooframe::ui::CaptureSession;
using swooframe::ui::SelectionCoordinateDialog;

namespace {

QAction* choosePresetAction(SelectionCoordinateDialog& editor, const QString& prefix) {
    auto* trigger = editor.findChild<QPushButton*>(QStringLiteral("presetButton"));
    if (!trigger) return nullptr;
    trigger->click();
    auto* menu = editor.findChild<QMenu*>(QStringLiteral("selectionPresetMenu"));
    if (!menu || !menu->isVisible()) return nullptr;
    const auto actions = menu->actions();
    const auto action = std::ranges::find_if(actions, [&prefix](QAction* item) {
        return !item->isSeparator() && item->text().startsWith(prefix);
    });
    menu->hide();
    return action == actions.end() ? nullptr : *action;
}

QDialog* activeChild(SelectionCoordinateDialog& editor, const QString& name) {
    const auto dialogs = editor.findChildren<QDialog*>(name);
    const auto visible = std::ranges::find_if(dialogs, &QDialog::isVisible);
    return visible == dialogs.end() ? nullptr : *visible;
}

}  // namespace

class CapturePresetsTest final : public QObject {
    Q_OBJECT

private slots:
    void init() {
        previousDataDir_ = qgetenv("SWOOFRAME_DATA_DIR");
        data_ = std::make_unique<QTemporaryDir>();
        QVERIFY(data_->isValid());
        QVERIFY(qputenv("SWOOFRAME_DATA_DIR", data_->path().toUtf8()));
    }

    void cleanup() {
        if (previousDataDir_.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
        else qputenv("SWOOFRAME_DATA_DIR", previousDataDir_);
        data_.reset();
    }

    void inheritsLegacyArrayAndKeepsAnEmptyListDistinctFromDefaults() {
        swooframe::fakes::FakeSettingsStore settings;
        CapturePresetStore store(&settings);
        const auto defaults = store.load();
        QVERIFY(defaults);
        QCOMPARE(defaults->size(), 5);
        QCOMPARE(defaults->first().label(), QStringLiteral("小红书笔记   1080 × 1440 (3:4)"));
        QCOMPARE(defaults->last().title, QStringLiteral("电商主图"));
        const auto path = data_->filePath(QStringLiteral("presets.json"));
        QVERIFY(!QFile::exists(path));
        QVERIFY(writePresets(R"([
            {"title":"  ","description":" 锁定测试 ","size_enabled":true,"width":"320","height":180,
             "position_enabled":true,"x":-100,"y":64,"lock_ratio":true},
            {"title":" 仅位置 ","position_enabled":true,"x":-110,"y":72,"lock_ratio":true},
            {"title":"无效","size_enabled":true,"height":0},
            {"title":"空", "size_enabled":false,"position_enabled":false}
        ])"));
        const auto inherited = store.load();
        QVERIFY(inherited);
        QCOMPARE(inherited->size(), 2);
        QCOMPARE(inherited->first().label(), QStringLiteral("-100,64 320x180   (-100, 64) 320 × 180 (锁定测试) 锁定比例"));
        QCOMPARE(inherited->last().label(), QStringLiteral("仅位置   (-110, 72)"));
        QVERIFY(!inherited->last().lockRatio);

        QVERIFY(!store.removeAt(0, inherited->last()));
        QVERIFY(store.removeAt(0, inherited->first()));
        QVERIFY(store.removeAt(0, inherited->last()));
        const auto empty = store.load();
        QVERIFY(empty && empty->isEmpty());
        QVERIFY(writePresets("{"));
        QVERIFY(!store.load());
        QVERIFY(!store.append(inherited->first()));
        QFile invalid(path);
        QVERIFY(invalid.open(QIODevice::ReadOnly));
        QCOMPARE(invalid.readAll(), QByteArray("{"));
        invalid.close();
        QVERIFY(store.restoreDefaults());
        QCOMPARE(store.load(), defaults);
    }

    void presetSelectionKeepsTheSessionOpenAndHonorsTheOriginalToggles() {
        swooframe::fakes::FakeCaptureBackend capture;
        capture.setDisplays({{"test", "Preset test", {-400, 0, 2560, 1600}, {0, 0, 1280, 800}, 2.0, true, false, 80.0f}});
        swooframe::fakes::FakeSettingsStore settings;
        const PixelRect previous{180, 220, 500, 300};
        CaptureSession session(capture, {}, nullptr, previous);
        session.bindServices(nullptr, &settings);
        session.showOverlays();
        session.setSelection(PixelRect{-200, 120, 400, 250});
        auto* editor = session.openCoordinateEditor();
        QVERIFY(editor);

        auto* builtIn = choosePresetAction(*editor, QStringLiteral("小红书笔记"));
        QVERIFY(builtIn);
        builtIn->trigger();
        QVERIFY(session.isModalOpen());
        QVERIFY(editor->sizeEnabledSwitch()->isChecked());
        QVERIFY(!editor->positionEnabledSwitch()->isChecked());
        QCOMPARE(editor->requestedRect(), (PixelRect{-200, 120, 1080, 1440}));
        auto* label = editor->findChild<QPushButton*>(QStringLiteral("presetButton"));
        QVERIFY(label);
        QCOMPARE(label->text(), QStringLiteral("小红书笔记"));
        editor->widthInput()->setValue(1000);
        QCOMPARE(label->text(), QStringLiteral("预设..."));

        auto* last = choosePresetAction(*editor, QStringLiteral("上次截图区域"));
        QVERIFY(last);
        last->trigger();
        QCOMPARE(label->text(), QStringLiteral("上次截图区域"));
        QCOMPARE(editor->requestedRect(), previous);

        QVERIFY(writePresets(R"([{ "title":"自定义", "size_enabled":true, "width":400, "height":200,
                                     "position_enabled":true, "x":-120, "y":46, "lock_ratio":true }])"));
        auto* saved = choosePresetAction(*editor, QStringLiteral("自定义"));
        QVERIFY(saved);
        saved->trigger();
        QSignalSpy completed(&session, &CaptureSession::completed);
        editor->applyButton()->click();
        QVERIFY(session.isActive());
        QVERIFY(!session.isModalOpen());
        QCOMPARE(completed.count(), 0);
        QCOMPARE(session.selection(), std::optional(PixelRect{-120, 46, 400, 200}));
        QCOMPARE(session.lockedAspectRatio(), std::optional(2.0));

        const swooframe::contracts::PixelPoint corner{279, 245};
        session.beginDrag(corner);
        session.endDrag({corner.x + 120, corner.y + 10});
        QCOMPARE(session.selection(), std::optional(PixelRect{-120, 46, 520, 260}));
        session.cancel();
    }

    void addDeleteRestoreAndEscapeUseTheNestedDialogs() {
        swooframe::fakes::FakeCaptureBackend capture;
        swooframe::fakes::FakeSettingsStore settings;
        CapturePresetStore store(&settings);
        CaptureSession session(capture);
        session.bindServices(nullptr, &settings);
        session.showOverlays();
        session.setSelection(PixelRect{100, 50, 320, 180});
        auto* editor = session.openCoordinateEditor();
        QVERIFY(editor);

        auto* selector = editor->findChild<QPushButton*>(QStringLiteral("presetButton"));
        QVERIFY(selector);
        selector->click();
        auto* menu = editor->findChild<QMenu*>(QStringLiteral("selectionPresetMenu"));
        QVERIFY(menu && menu->isVisible());
        QTest::keyClick(menu, Qt::Key_Escape);
        QVERIFY(!menu->isVisible() && session.isActive() && session.isModalOpen());

        editor->sizeEnabledSwitch()->setChecked(false);
        editor->positionEnabledSwitch()->setChecked(false);
        auto* add = choosePresetAction(*editor, QStringLiteral("添加到预设列表"));
        QVERIFY(add);
        add->trigger();
        auto* notice = activeChild(*editor, QStringLiteral("presetMessageDialog"));
        QVERIFY(notice);
        notice->accept();
        QVERIFY(session.isActive() && session.isModalOpen());
        QVERIFY(!QFile::exists(data_->filePath(QStringLiteral("presets.json"))));

        editor->sizeEnabledSwitch()->setChecked(true);
        editor->lockRatioSwitch()->setChecked(true);
        add = choosePresetAction(*editor, QStringLiteral("添加到预设列表"));
        QVERIFY(add);
        add->trigger();
        auto* prompt = activeChild(*editor, QStringLiteral("addPresetDialog"));
        QVERIFY(prompt);
        QTest::keyClick(prompt, Qt::Key_Escape);
        QVERIFY(session.isActive() && session.isModalOpen());
        const auto afterCancel = store.load();
        QVERIFY(afterCancel);
        QCOMPARE(afterCancel->size(), 5);

        add = choosePresetAction(*editor, QStringLiteral("添加到预设列表"));
        QVERIFY(add);
        add->trigger();
        prompt = activeChild(*editor, QStringLiteral("addPresetDialog"));
        QVERIFY(prompt);
        const auto fields = prompt->findChildren<QLineEdit*>();
        QCOMPARE(fields.size(), 2);
        fields.at(1)->setText(QStringLiteral(" 16:9 "));
        prompt->accept();
        const auto added = store.load();
        QVERIFY(added);
        QCOMPARE(added->size(), 6);
        QCOMPARE(added->last().label(), QStringLiteral("320x180   320 × 180 (16:9) 锁定比例"));
        auto* label = editor->findChild<QPushButton*>(QStringLiteral("presetButton"));
        QVERIFY(label);
        QCOMPARE(label->text(), QStringLiteral("320x180"));

        auto* manage = choosePresetAction(*editor, QStringLiteral("管理预设列表"));
        QVERIFY(manage);
        manage->trigger();
        auto* settingsDialog = activeChild(*editor, QStringLiteral("managePresetsDialog"));
        QVERIFY(settingsDialog);
        auto* list = settingsDialog->findChild<QListWidget*>();
        QVERIFY(list);
        QCOMPARE(list->count(), 6);
        const auto buttons = settingsDialog->findChildren<QPushButton*>();
        auto remove = std::ranges::find_if(buttons, [](const auto* button) { return button->text() == QStringLiteral("删除"); });
        QVERIFY(remove != buttons.end());
        list->setCurrentRow(5);
        (*remove)->click();
        QCOMPARE(list->count(), 5);
        list->setCurrentRow(0);
        (*remove)->click();
        QCOMPARE(list->count(), 4);
        auto restore = std::ranges::find_if(buttons, [](const auto* button) { return button->text() == QStringLiteral("恢复默认预设"); });
        QVERIFY(restore != buttons.end());
        (*restore)->click();
        notice = activeChild(*editor, QStringLiteral("presetMessageDialog"));
        QVERIFY(notice);
        QTest::keyClick(notice, Qt::Key_Escape);
        QCOMPARE(list->count(), 4);
        (*restore)->click();
        notice = activeChild(*editor, QStringLiteral("presetMessageDialog"));
        QVERIFY(notice);
        notice->accept();
        QCOMPARE(list->count(), 5);
        QCOMPARE(list->item(0)->text(), QStringLiteral("小红书笔记   1080 × 1440 (3:4)"));
        QTest::keyClick(settingsDialog, Qt::Key_Escape);
        QVERIFY(session.isActive() && session.isModalOpen());
        QCOMPARE(label->text(), QStringLiteral("预设..."));
        QTest::keyClick(editor, Qt::Key_Escape);
        QVERIFY(!session.isActive());
    }

    void resizedPolygonBecomesARectangleAndMovingItKeepsTheClip() {
        swooframe::fakes::FakeCaptureBackend capture;
        CaptureSession session(capture);
        session.showOverlays();
        QVERIFY(session.setPolygonMode(true));
        session.addPolygonVertex({40, 40});
        session.addPolygonVertex({180, 40});
        session.addPolygonVertex({100, 160});
        QVERIFY(session.finishPolygon());
        QVERIFY(!session.polygonPath().isEmpty());

        session.syncKeyboardModifiers(Qt::ShiftModifier | Qt::AltModifier);
        auto* editor = session.openCoordinateEditor();
        QVERIFY(editor);
        QVERIFY(!session.isAltDown() && !session.isShiftDown());
        editor->xInput()->setValue(60);
        editor->applyButton()->click();
        QVERIFY(!session.polygonPath().isEmpty());
        QCOMPARE(session.selection()->x, 60);

        editor = session.openCoordinateEditor();
        QVERIFY(editor);
        editor->widthInput()->setValue(320);
        editor->applyButton()->click();
        QCOMPARE(session.selection()->width, 320);
        QVERIFY(session.polygonPath().isEmpty());
        session.cancel();
    }

private:
    bool writePresets(const QByteArray& bytes) const {
        QFile file(data_->filePath(QStringLiteral("presets.json")));
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size();
    }

    QByteArray previousDataDir_;
    std::unique_ptr<QTemporaryDir> data_;
};

QTEST_MAIN(CapturePresetsTest)
#include "test_ui_capture_presets.moc"
