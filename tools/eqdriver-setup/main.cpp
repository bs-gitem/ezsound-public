// SPDX-License-Identifier: AGPL-3.0-or-later
// ezSound-eq-driver.exe: status | install [--dry-run] | remove [--dry-run]. It takes no paths: the driver files
// are the ones beside the program, and their hashes are fixed in setup.h.
#include <cstdio>
#include <cwchar>

#include "../../src/InstallPlace.h"
#include "windows_backend.h"

using namespace ez::eqdriver;

namespace {

Code run(int argc, wchar_t** argv) {
    const bool dryRun = argc == 3 && std::wcscmp(argv[2], L"--dry-run") == 0;
    if (argc < 2 || argc > 3 || (argc == 3 && !dryRun)) return refusedArguments;
    const std::wstring command = argv[1];
    const bool change = command == L"install" || command == L"remove";
    if (!change && (command != L"status" || dryRun)) return refusedArguments;

    std::wstring folder(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, folder.data(), static_cast<DWORD>(folder.size()));
    if (length == 0 || length >= folder.size()) return refusedMissingFile;
    folder.resize(length);
    // Changes run only from the installed folder, which a normal user cannot write. status may run anywhere.
    if (change) {
        folder = ez::place::installedFile(folder, ez::place::programFiles(), LR"(driver\ezSound-eq-driver.exe)");
        if (folder.empty()) return refusedNotInstalled;
    }
    folder.resize(folder.find_last_of(L'\\'));
    const auto backend = makeWindowsBackend(folder);
    if (!change) return status(*backend);

    // Two setups at the same time could create two devices.
    const HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Global\\EZSoundEqualizerDriverSetup");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) return refusedBusy;
    return command == L"install" ? install(*backend, dryRun) : remove(*backend, dryRun);
}

}

int wmain(int argc, wchar_t** argv) {
    // The program runs elevated: load DLLs from System32 only.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    const Code code = run(argc, argv);
    // status answers "ok" when there is no device; "Done." would not say that.
    const bool noDevice = code == ok && argc == 2 && std::wcscmp(argv[1], L"status") == 0;
    std::puts(noDevice ? "No FxSound driver is installed." : sentence(code));
    if (argc > 1 && std::wcscmp(argv[1], L"remove") == 0 && (code == ok || code == restartNeeded))
        std::puts("The driver package stays in the Windows driver store.");
    return code;
}
