// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "Wasapi.h"
#include <type_traits>
#include <vector>

namespace ez::ownaudio::wasapi {

inline Handle inheritableParent()
{
    return requireHandle(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                                     TRUE, GetCurrentProcessId()), "Open the parent process for recovery");
}

struct JobBreakawayDenied : Error {
    explicit JobBreakawayDenied(HRESULT code) : Error("The recovery child cannot leave the Windows job", code) {}
};

struct ChildProcess {
    Handle process;
    DWORD pid;
};

// A helper leaves jobs that allow breakaway at launch. Windows can then put it in a session job.
// A null job handle shows only the innermost job.
inline constexpr bool helperJobIsHarmless(DWORD limitFlags)
{
    return (limitFlags & (JOB_OBJECT_LIMIT_BREAKAWAY_OK | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK)) != 0 &&
           (limitFlags & JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE) == 0;
}

template<std::size_t Count>
ChildProcess launchIndependentChild(const std::wstring& arguments, HANDLE (&inherited)[Count],
                                    DWORD presentation)
{
    std::wstring image(32768, L'\0');
    const auto chars = GetModuleFileNameW(nullptr, image.data(), static_cast<DWORD>(image.size()));
    win(chars && chars < image.size(), "Get the recovery executable path");
    image.resize(chars);

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<unsigned char> attributes(size);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    win(InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size),
        "Initialize the recovery handle list");
    const std::unique_ptr<std::remove_pointer_t<LPPROC_THREAD_ATTRIBUTE_LIST>,
                          decltype(&DeleteProcThreadAttributeList)> cleanup(
        startup.lpAttributeList, DeleteProcThreadAttributeList);
    win(UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                  inherited, sizeof(inherited), nullptr, nullptr),
        "Restrict recovery handle inheritance");

    BOOL inJob = FALSE;
    win(IsProcessInJob(GetCurrentProcess(), nullptr, &inJob), "Check the parent process job");
    if (inJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        if (QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &limits, sizeof(limits), nullptr) &&
            !(limits.BasicLimitInformation.LimitFlags &
              (JOB_OBJECT_LIMIT_BREAKAWAY_OK | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK)))
            throw JobBreakawayDenied(HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED));
    }
    const DWORD flags = EXTENDED_STARTUPINFO_PRESENT | presentation |
                        (inJob ? CREATE_BREAKAWAY_FROM_JOB : 0);
    auto command = L"\"" + image + L"\" " + arguments;
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(image.c_str(), command.data(), nullptr, nullptr, TRUE, flags,
                        nullptr, nullptr, &startup.StartupInfo, &child)) {
        const auto error = GetLastError();
        if (inJob && error == ERROR_ACCESS_DENIED)
            throw JobBreakawayDenied(HRESULT_FROM_WIN32(error));
        throw Error("Start the independent recovery process", HRESULT_FROM_WIN32(error));
    }
    const Handle thread(child.hThread);
    return {Handle(child.hProcess), child.dwProcessId};
}
} // namespace ez::ownaudio::wasapi
