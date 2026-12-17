#include "ui/foundation/native_save_dialog.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QWidget>

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <shlobj.h>
#endif

namespace swooframe::ui {

bool hasNativeSaveDialog() {
#ifdef _WIN32
    return QApplication::platformName() == QStringLiteral("windows");
#else
    return false;
#endif
}

#ifdef _WIN32
namespace {

struct ComApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

struct ReleaseCom {
    template <typename T>
    void operator()(T* object) const { if (object) object->Release(); }
};

void setInitialFolder(IFileDialog& dialog, const QString& folder) {
    IShellItem* directory = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(QDir::toNativeSeparators(folder).toStdWString().c_str(),
                  nullptr, IID_IShellItem, reinterpret_cast<void**>(&directory))) && directory) {
        dialog.SetDefaultFolder(directory);
        dialog.SetFolder(directory);
        directory->Release();
    }
}

QString showAndResolvePath(IFileDialog& dialog, QWidget* owner) {
    const auto ownerHandle = owner ? reinterpret_cast<HWND>(owner->winId()) : nullptr;
    if (FAILED(dialog.Show(ownerHandle))) return {};
    IShellItem* chosen = nullptr;
    if (FAILED(dialog.GetResult(&chosen)) || !chosen) return {};
    const std::unique_ptr<IShellItem, ReleaseCom> item(chosen);
    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path) return {};
    const QString selected = QString::fromWCharArray(path);
    CoTaskMemFree(path);
    return selected;
}

}  // namespace
#endif

QString pickNativeSavePath(QWidget* owner, const QString& suggestedPath, const QStringList& formats,
                           const QString& initialFormat) {
#ifdef _WIN32
    if (!hasNativeSaveDialog() || formats.isEmpty()) return {};
    const ComApartment apartment;
    if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) return {};
    IFileSaveDialog* raw = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileSaveDialog,
                               reinterpret_cast<void**>(&raw))) || !raw) return {};
    const std::unique_ptr<IFileSaveDialog, ReleaseCom> dialog(raw);
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_STRICTFILETYPES |
                       FOS_OVERWRITEPROMPT | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT | FOS_NOTESTFILECREATE);
    static constexpr GUID pickerState{0x300B46D2, 0x3FD2, 0x4F88, {0x8F, 0x3A, 0xD6, 0x6E, 0x25, 0x3F, 0xF0, 0xCF}};
    dialog->SetClientGuid(pickerState);
    dialog->SetTitle(L"保存图像");

    std::vector<std::wstring> descriptions, patterns;
    descriptions.reserve(formats.size());
    patterns.reserve(formats.size());
    for (const auto& format : formats) {
        QString suffix = QStringLiteral("*.%1").arg(format);
        if (format == QStringLiteral("jpg")) suffix += QStringLiteral(";*.jpeg");
        if (format == QStringLiteral("tiff")) suffix += QStringLiteral(";*.tif");
        descriptions.push_back(QStringLiteral("%1 (%2)").arg(format.toUpper(), suffix).toStdWString());
        patterns.push_back(suffix.toStdWString());
    }
    std::vector<COMDLG_FILTERSPEC> types;
    types.reserve(formats.size());
    for (std::size_t index = 0; index < descriptions.size(); ++index)
        types.push_back({descriptions[index].c_str(), patterns[index].c_str()});
    dialog->SetFileTypes(static_cast<UINT>(types.size()), types.data());
    const auto index = formats.indexOf(initialFormat);
    if (index >= 0) dialog->SetFileTypeIndex(static_cast<UINT>(index) + 1);
    dialog->SetDefaultExtension(initialFormat.toStdWString().c_str());

    const QFileInfo destination(suggestedPath);
    const QString folder = destination.dir().exists() ? destination.absolutePath() : QDir::tempPath();
    setInitialFolder(*dialog, folder);
    dialog->SetFileName(destination.fileName().toStdWString().c_str());
    return showAndResolvePath(*dialog, owner);
#else
    Q_UNUSED(owner);
    Q_UNUSED(suggestedPath);
    Q_UNUSED(formats);
    Q_UNUSED(initialFormat);
    return {};
#endif
}

QString pickNativeRecordingPath(QWidget* owner, const QString& suggestedPath, const QString& initialFormat) {
#ifdef _WIN32
    if (!hasNativeSaveDialog()) return {};
    const QFileInfo destination(suggestedPath);
    const auto directory = QDir::toNativeSeparators(destination.absolutePath()).toStdWString();
    const auto name = destination.fileName().toStdWString();
    const auto format = initialFormat.toStdWString();
    std::vector<wchar_t> file(32768, L'\0');
    if (name.size() >= file.size()) return {};
    std::copy(name.begin(), name.end(), file.begin());
    constexpr auto filter = L"MP4 (*.mp4)\0*.mp4\0GIF (*.gif)\0*.gif\0WebP (*.webp)\0*.webp\0";
    OPENFILENAMEW picker{};
    picker.lStructSize = sizeof(picker);
    picker.hwndOwner = owner ? reinterpret_cast<HWND>(owner->winId()) : nullptr;
    picker.lpstrFilter = filter;
    picker.nFilterIndex = initialFormat == QStringLiteral("gif") ? 2 : initialFormat == QStringLiteral("webp") ? 3 : 1;
    picker.lpstrFile = file.data();
    picker.nMaxFile = static_cast<DWORD>(file.size());
    picker.lpstrInitialDir = directory.c_str();
    picker.lpstrTitle = L"保存录制";
    picker.lpstrDefExt = format.c_str();
    picker.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR |
                   OFN_DONTADDTORECENT | OFN_NOTESTFILECREATE;
    return GetSaveFileNameW(&picker) ? QString::fromWCharArray(file.data()) : QString{};
#else
    Q_UNUSED(owner);
    Q_UNUSED(suggestedPath);
    Q_UNUSED(initialFormat);
    return {};
#endif
}

QString pickNativeSaveFolder(QWidget* owner, const QString& directory) {
#ifdef _WIN32
    if (!hasNativeSaveDialog()) return {};
    const ComApartment apartment;
    if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) return {};
    IFileOpenDialog* raw = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog,
                               reinterpret_cast<void**>(&raw))) || !raw) return {};
    const std::unique_ptr<IFileOpenDialog, ReleaseCom> dialog(raw);
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST |
                       FOS_NOCHANGEDIR | FOS_DONTADDTORECENT | FOS_NOTESTFILECREATE);
    static constexpr GUID folderState{0xCE43459E, 0x844C, 0x4F40, {0x9A, 0xA6, 0x07, 0x4E, 0x36, 0xB0, 0x21, 0xC5}};
    dialog->SetClientGuid(folderState);
    dialog->SetTitle(L"选择保存目录");
    setInitialFolder(*dialog, directory);
    return showAndResolvePath(*dialog, owner);
#else
    Q_UNUSED(owner);
    Q_UNUSED(directory);
    return {};
#endif
}

bool revealNativeSavedFile(const QString& path) {
#ifdef _WIN32
    if (!QFileInfo(path).isFile()) return false;
    const ComApartment apartment;
    if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) return false;
    PIDLIST_ABSOLUTE item = nullptr;
    if (FAILED(SHParseDisplayName(QDir::toNativeSeparators(path).toStdWString().c_str(), nullptr, &item, 0, nullptr)) || !item)
        return false;
    const bool opened = SUCCEEDED(SHOpenFolderAndSelectItems(item, 0, nullptr, 0));
    CoTaskMemFree(item);
    return opened;
#else
    Q_UNUSED(path);
    return false;
#endif
}

}  // namespace swooframe::ui
