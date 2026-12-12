#pragma once

#include <exception>

#include <QString>

namespace pixelpin::contracts { class ISettingsStore; }

namespace pixelpin::app {

class LocalCrashDiagnostics final {
public:
    explicit LocalCrashDiagnostics(QString version);
    void configure(const contracts::ISettingsStore* settings, bool enabled);
    [[nodiscard]] QString record(std::exception_ptr error) const noexcept;

private:
    QString version_;
    QString directory_;
};

}  // namespace pixelpin::app
