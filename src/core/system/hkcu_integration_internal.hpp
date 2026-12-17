#pragma once

#include <filesystem>
#include <string>

namespace swooframe::core::system {

using Path = std::filesystem::path;

#ifdef _WIN32
std::wstring quoteArgument(const std::wstring& text);
std::wstring resolveExecutable(const Path& supplied = {});
std::wstring autorunCommand(const Path& supplied = {});
std::wstring explorerMenuCommand(const Path& supplied = {});
std::wstring explorerMenuIcon(const Path& supplied = {});
#endif

}  // namespace swooframe::core::system
