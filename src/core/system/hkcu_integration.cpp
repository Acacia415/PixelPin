#include "hkcu_integration_internal.hpp"
#include "swooframe/contracts/core_factories.hpp"

#include <QCoreApplication>
#include <QStringList>
#include <QVariant>

#include <array>
#include <mutex>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#endif

namespace swooframe::core {
namespace {

using Path = std::filesystem::path;

#ifdef _WIN32
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runValue[] = L"Swooframe";
constexpr wchar_t allFilesKey[] = L"Software\\Classes\\*\\shell\\Swooframe";
constexpr std::array extensions{L".jpg", L".jpeg", L".png", L".gif", L".bmp",
                                L".webp", L".ico", L".tiff", L".tif", L".apng"};

std::wstring extensionKey(const wchar_t* extension) {
    return std::wstring(L"Software\\Classes\\SystemFileAssociations\\") + extension + L"\\shell\\Swooframe";
}

std::wstring queryString(const std::wstring& key, const wchar_t* name) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS)
        return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS)
        return {};
    value.resize(std::char_traits<wchar_t>::length(value.c_str()));
    return value;
}

bool writeString(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                           static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool absentOrSuccess(LSTATUS status) {
    return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}

bool setRunEntry(const std::wstring& command) {
    if (!command.empty()) return writeString(runKey, runValue, command);
    return absentOrSuccess(RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, runValue));
}

std::wstring shellLabel() {
    const auto* app = QCoreApplication::instance();
    const auto language = app ? app->property("appLanguage").toString() : QString{};
    if (language.isEmpty() || language == QStringLiteral("zh-Hans-CN")) return L"使用衔帧 Swooframe 贴图";
    if (language == QStringLiteral("zh-Hant-TW")) return L"使用銜幀 Swooframe 貼圖";
    return L"Pin with Swooframe";
}

bool setShellEntry(const std::wstring& key, const std::wstring& command, const std::wstring& icon,
                   const std::wstring& label) {
    if (command.empty()) return absentOrSuccess(RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str()));
    return writeString(key, nullptr, label) &&
           writeString(key, L"Icon", icon) &&
           writeString(key + L"\\command", nullptr, command);
}

bool updateShellEntries(int mode, const std::wstring& command, const std::wstring& icon) {
    struct PreviousEntry {
        std::wstring key, command, icon, label;
    };
    std::vector<PreviousEntry> changed;
    const auto label = shellLabel();
    const auto update = [&](const std::wstring& key, bool enable) {
        changed.push_back({key, queryString(key + L"\\command", nullptr), queryString(key, L"Icon"),
                           queryString(key, nullptr)});
        return setShellEntry(key, enable ? command : L"", icon, label);
    };
    bool ok = true;
    if (mode == 2) ok = update(allFilesKey, true);
    for (const auto* extension : extensions) {
        if (!ok) break;
        ok = update(extensionKey(extension), mode == 1);
    }
    if (ok && mode != 2) ok = update(allFilesKey, false);
    if (!ok) {
        for (auto it = changed.rbegin(); it != changed.rend(); ++it)
            setShellEntry(it->key, it->command, it->icon, it->label);
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}
#endif

bool hostIntegrationEnabled() {
#ifdef _WIN32
    return qEnvironmentVariable("SWOOFRAME_ENFORCE_DRIVE").trimmed().isEmpty() &&
           !qEnvironmentVariableIsSet("SWOOFRAME_DISABLE_HOST_SYSTEM_INTEGRATION") &&
           qEnvironmentVariable("QT_QPA_PLATFORM").compare("offscreen", Qt::CaseInsensitive) != 0;
#else
    return false;
#endif
}

class SystemIntegration final : public contracts::ISystemIntegration {
public:
    bool isAutorunEnabled() const override {
        const std::scoped_lock lock(mutex_);
#ifdef _WIN32
        if (useRegistry_) return !queryString(runKey, runValue).empty();
#endif
        return localAutorun_;
    }

    bool setAutorunEnabled(bool enabled, const Path& path) override {
        const std::scoped_lock lock(mutex_);
#ifdef _WIN32
        if (useRegistry_) {
            if (!enabled) return setRunEntry({});
            const auto command = system::autorunCommand(path);
            return !command.empty() && setRunEntry(command);
        }
#endif
        localAutorun_ = enabled;
        return true;
    }

    bool syncInstallerAutorun(const Path& path) override {
        const auto args = QCoreApplication::arguments();
        const auto flag = args.indexOf(QStringLiteral("--internal-sync-installer-autorun"));
        bool enabled = isAutorunEnabled();
        if (flag >= 0 && flag + 1 < args.size() && !args[flag + 1].startsWith("--")) {
            const auto value = args[flag + 1].trimmed().toLower();
            enabled = value == "1" || value == "true" || value == "yes" || value == "on";
        }
        auto store = createSettingsStore();
        if (!store->load().ok) return false;
        const auto original = store->current();
        std::error_code fileError;
        const auto configPath = store->storagePolicy().dataDirectory / "settings.json";
        if (original.run_after_boot == enabled && std::filesystem::is_regular_file(configPath, fileError)) {
            return args.contains(QStringLiteral("--no-registry")) || setAutorunEnabled(enabled, path);
        }
        auto config = original;
        config.run_after_boot = enabled;
        if (!store->save(config).ok) return false;
        if (args.contains(QStringLiteral("--no-registry")) || setAutorunEnabled(enabled, path)) return true;
        // Restore settings if Explorer denied the corresponding registry update.
        (void)store->save(original);
        return false;
    }

    int explorerContextMenuMode() const override {
        const std::scoped_lock lock(mutex_);
#ifdef _WIN32
        if (useRegistry_) {
            if (!queryString(std::wstring(allFilesKey) + L"\\command", nullptr).empty()) return 2;
            const bool anyImage = std::any_of(extensions.begin(), extensions.end(), [](const auto* extension) {
                return !queryString(extensionKey(extension) + L"\\command", nullptr).empty();
            });
            return anyImage ? 1 : 0;
        }
#endif
        return localMode_;
    }

    bool setExplorerContextMenuMode(int mode, const Path& path) override {
        if (mode < 0 || mode > 2) return false;
        const std::scoped_lock lock(mutex_);
#ifdef _WIN32
        if (useRegistry_) {
            if (mode == 0) return updateShellEntries(0, {}, {});
            const auto command = system::explorerMenuCommand(path);
            const auto icon = system::explorerMenuIcon(path);
            if (command.empty() || icon.empty()) return false;
            return updateShellEntries(mode, command, icon);
        }
#endif
        localMode_ = mode;
        return true;
    }

    bool isRunningAsAdmin() const override {
#ifdef _WIN32
        SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
        PSID group = nullptr;
        BOOL elevated = FALSE;
        if (AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                     0, 0, 0, 0, 0, 0, &group)) {
            CheckTokenMembership(nullptr, group, &elevated);
            FreeSid(group);
        }
        return elevated != FALSE;
#else
        return false;
#endif
    }

    bool requestRestartAsAdmin(std::span<const std::string> args) override {
#ifdef _WIN32
        if (!useRegistry_) return false;
        const auto exe = system::resolveExecutable({});
        if (exe.empty()) return false;
        std::wstring parameters;
        for (const auto& arg : args) {
            if (!parameters.empty()) parameters += L' ';
            parameters += system::quoteArgument(QString::fromStdString(arg).toStdWString());
        }
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"runas", exe.c_str(),
            parameters.c_str(), nullptr, SW_SHOWNORMAL)) > 32;
#else
        return false;
#endif
    }

private:
    mutable std::mutex mutex_;
    const bool useRegistry_ = hostIntegrationEnabled();
    bool localAutorun_ = false;
    int localMode_ = 0;
};

}  // namespace

#ifdef _WIN32
namespace system {

std::wstring quoteArgument(const std::wstring& text) {
    std::wstring out = L"\"";
    std::size_t backslashes = 0;
    for (wchar_t ch : text) {
        if (ch == L'\\') {
            ++backslashes;
            continue;
        }
        out.append(backslashes * (ch == L'"' ? 2 : 1), L'\\');
        if (ch == L'"') out += L'\\';
        out += ch;
        backslashes = 0;
    }
    out.append(backslashes * 2, L'\\');
    out += L'"';
    return out;
}

std::wstring resolveExecutable(const Path& supplied) {
    const Path candidate = supplied.empty()
        ? (QCoreApplication::instance() ? Path(QCoreApplication::applicationFilePath().toStdWString()) : Path{})
        : supplied;
    if (candidate.empty()) return {};
    std::error_code error;
    auto path = std::filesystem::absolute(candidate, error);
    if (error) return {};
    path.make_preferred();
    auto result = path.native();
    if (result.find(L'"') != std::wstring::npos || result.find(L'\0') != std::wstring::npos) return {};
    return result;
}

std::wstring autorunCommand(const Path& supplied) {
    const auto exe = resolveExecutable(supplied);
    return exe.empty() ? std::wstring{} : quoteArgument(exe) + L" --tray";
}

std::wstring explorerMenuCommand(const Path& supplied) {
    const auto exe = resolveExecutable(supplied);
    return exe.empty() ? std::wstring{} : quoteArgument(exe) + L" --pin-file \"%1\"";
}

std::wstring explorerMenuIcon(const Path& supplied) {
    const auto exe = resolveExecutable(supplied);
    return exe.empty() ? std::wstring{} : quoteArgument(exe) + L",0";
}

}  // namespace system
#endif

std::unique_ptr<contracts::ISystemIntegration> createSystemIntegration() {
    return std::make_unique<SystemIntegration>();
}

}  // namespace swooframe::core
