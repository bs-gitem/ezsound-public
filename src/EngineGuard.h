#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include "EngineProcessNames.h"

// EZS-002: one audio engine at a time. The --dsp start (Main.cpp) and the DSP tab
// (DspStudioTab::startDspEngine) both call this before the engine starts. Read only.
namespace ez::engine {
inline bool otherProcessorRunning()
{
    bool running = false;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) do {
        // The resident EZ Sound relay shares the executable with the studio.
        running = isProcessorExe(entry.szExeFile,false);
    } while (!running && Process32NextW(snapshot, &entry));
    CloseHandle(snapshot);
    return running;
}

inline void showOneEngineMessage()
{
    MessageBoxW(nullptr, L"An audio processor is already running. Close it before starting the EZ Sound DSP studio.",
                L"EZ Sound - one audio engine at a time", MB_OK | MB_ICONINFORMATION);
}
}
