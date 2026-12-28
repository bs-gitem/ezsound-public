// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <windows.h>
#include <shlobj.h>

#include <string>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

// Where the installer puts EZ Sound. A normal user cannot write there, so only a program from there may run elevated.
// The app and ezSound-eq-driver.exe share this one rule.
namespace ez::place {

inline constexpr wchar_t folderName[] = L"EZ Sound";   // the fixed folder of installer/ezsound.iss

// Program Files as Windows knows it. An environment variable can be changed by a normal program; this cannot.
inline std::wstring programFiles() {
    PWSTR path = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &path))) result = path;
    CoTaskMemFree(path);
    return result;
}

// The path of an existing file or folder after every link and junction. Empty = Windows could not tell.
inline std::wstring finalPath(const std::wstring& path) {
    const HANDLE handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    std::wstring result(32768, L'\0');
    const DWORD length = GetFinalPathNameByHandleW(handle, result.data(), static_cast<DWORD>(result.size()), 0);
    CloseHandle(handle);
    if (length == 0 || length >= result.size()) return {};
    result.resize(length);
    if (result.rfind(LR"(\\?\UNC\)", 0) == 0) return LR"(\\)" + result.substr(8);
    if (result.rfind(LR"(\\?\)", 0) == 0) result.erase(0, 4);
    return result;
}

// The final path of `file` when it is exactly <programFilesFolder>\EZ Sound\<relative>, else empty. Start the
// returned path, not `file`: a junction on the way to `file` could be turned elsewhere after this check.
inline std::wstring installedFile(const std::wstring& file, const std::wstring& programFilesFolder,
                                  const wchar_t* relative) {
    const std::wstring actual = finalPath(file), root = finalPath(programFilesFolder);
    if (actual.empty() || root.empty()) return {};
    const std::wstring expected = root + L"\\" + folderName + L"\\" + relative;
    return CompareStringOrdinal(actual.c_str(), -1, expected.c_str(), -1, TRUE) == CSTR_EQUAL ? actual : std::wstring{};
}

}
