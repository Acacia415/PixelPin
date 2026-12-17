#pragma once

#include <QDialog>

#include "ui/overlay/capture_presets.hpp"

class QLineEdit;
class QListWidget;
class QPushButton;

namespace swooframe::ui {

[[nodiscard]] QString selectionCardStyle(const QString& objectName);
QPushButton* createPresetButton(QWidget* parent);
QDialog* createPresetMessage(QWidget* parent, const QString& title, const QString& message, bool confirm = false);

class AddCapturePresetDialog final : public QDialog {
public:
    AddCapturePresetDialog(CapturePreset preset, QWidget* parent);
    [[nodiscard]] CapturePreset preset() const;

private:
    CapturePreset preset_;
    QLineEdit* titleInput_;
    QLineEdit* descriptionInput_;
};

class ManageCapturePresetsDialog final : public QDialog {
public:
    ManageCapturePresetsDialog(CapturePresetStore store, QWidget* parent);

private:
    void refreshList();
    void deleteSelection();
    void confirmRestore();
    void showStorageError();

    CapturePresetStore store_;
    QList<CapturePreset> presets_;
    QListWidget* list_;
    QPushButton* deleteButton_;
};

}  // namespace swooframe::ui
