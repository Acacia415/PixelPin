#pragma once

#include <functional>
#include <optional>

#include <QList>
#include <QString>

namespace swooframe::contracts { class ISettingsStore; }

namespace swooframe::ui {

struct CapturePreset {
    QString title{};
    QString description{};
    bool sizeEnabled = true;
    int width = 800;
    int height = 600;
    bool positionEnabled = false;
    int x = 0;
    int y = 0;
    bool lockRatio = false;
    bool builtin = false;

    [[nodiscard]] QString defaultTitle() const;
    [[nodiscard]] QString summary() const;
    [[nodiscard]] QString label() const;
    bool operator==(const CapturePreset&) const = default;
};

class CapturePresetStore {
public:
    explicit CapturePresetStore(const contracts::ISettingsStore* store) : store_(store) {}

    [[nodiscard]] std::optional<QList<CapturePreset>> load() const;
    bool append(CapturePreset preset) const;
    bool removeAt(int row, const CapturePreset& expected) const;
    bool restoreDefaults() const;

private:
    using Edit = std::function<bool(QList<CapturePreset>&)>;
    bool update(const Edit& edit, bool reset = false) const;

    const contracts::ISettingsStore* store_;
};

}  // namespace swooframe::ui
