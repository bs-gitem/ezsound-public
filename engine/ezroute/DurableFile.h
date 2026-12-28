// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "Wasapi.h"
#include <string>

namespace ez::ownaudio::wasapi {

// Replaces the file in one step, and returns only when the new bytes are on disk.
inline bool writeFileDurably(const std::wstring& path, const std::string& bytes)
{
    const auto staging = path + L".new";
    const auto raw = CreateFileW(staging.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (raw == INVALID_HANDLE_VALUE) return false;
    Handle file(raw);
    DWORD written = 0;
    const bool ready = WriteFile(raw, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                       written == bytes.size() && FlushFileBuffers(raw);
    file.reset();
    if (ready && MoveFileExW(staging.c_str(), path.c_str(),
                             MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(staging.c_str());
    return false;
}

} // namespace ez::ownaudio::wasapi
