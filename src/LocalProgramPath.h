// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string_view>

namespace ez {
// Check the drive root without opening the program file.
template <class DriveType>
constexpr bool isLocalProgramPath(std::wstring_view path, DriveType driveType) {
    constexpr std::wstring_view extendedPrefix = L"\\\\?\\";
    if (path.substr(0, extendedPrefix.size()) == extendedPrefix)
        path.remove_prefix(extendedPrefix.size());

    if (path.size() < 3 || path[1] != L':' || (path[2] != L'\\' && path[2] != L'/'))
        return false; // Includes UNC, extended UNC and device paths.
    const wchar_t root[]{path[0], L':', L'\\', L'\0'};
    const auto type = driveType(root);
    return type != DRIVE_REMOTE && type != DRIVE_NO_ROOT_DIR && type != DRIVE_UNKNOWN;
}

inline bool isLocalProgramPath(std::wstring_view path) {
    return isLocalProgramPath(path, GetDriveTypeW);
}
} // namespace ez
