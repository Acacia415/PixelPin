#pragma once

#include <exception>

#include <QString>

namespace swooframe::contracts { class ISettingsStore; }

namespace swooframe::app {

class LocalCrashDiagnostics final {
public:
    explicit LocalCrashDiagnostics(QString version);
    void configure(const contracts::ISettingsStore* settings, bool enabled);
    [[nodiscard]] QString record(std::exception_ptr error) const noexcept;

private:
    QString version_;
    QString directory_;
};

}  // namespace swooframe::app
