// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <windows.h>
#include <bcrypt.h>
#include <string>

#include "EqualizerDriverCodes.h"

#pragma comment(lib, "bcrypt.lib")

// A file held for reading, its SHA-256, and the start of a program only when its bytes are the expected ones.
namespace ez::eqdriver {

// Others may read it while it is open; nobody can write, rename or delete it.
struct File {
    explicit File(const std::wstring& path)
        : handle(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)) {}
    ~File() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    explicit operator bool() const { return handle != INVALID_HANDLE_VALUE; }
    HANDLE handle;
};

// Lower-case hex of the bytes from the current position to the end. Empty = Windows could not read or hash.
inline std::string sha256(HANDLE file) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::string result;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0
        && BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
        BYTE buffer[65536];
        DWORD count = 0;
        bool good = true;
        while (good && (good = ReadFile(file, buffer, sizeof(buffer), &count, nullptr) != 0) && count)
            good = BCryptHashData(hash, buffer, count, 0) == 0;
        BYTE digest[32];
        if (good && BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0)
            for (const BYTE byte : digest) {
                result += "0123456789abcdef"[byte >> 4];
                result += "0123456789abcdef"[byte & 15];
            }
    }
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    return result;
}

// start(program) runs only for the expected bytes and must return after the program has ended: the file is held
// until then. Returns the code of start, or the reason why nothing was started.
// This does not stop hostile code that already runs as the user: it can also change the app that holds the hash.
template <class Start>
int startVerified(const std::wstring& program, const std::string& expected, Start&& start) {
    File file(program);
    if (!file) {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? refusedMissingFile : refusedChangedFile;
    }
    if (sha256(file.handle) != expected) return refusedChangedFile;
    return start(program);
}

}
