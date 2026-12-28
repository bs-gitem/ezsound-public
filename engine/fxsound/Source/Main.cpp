/*
FxSound
Copyright (C) 2025  FxSound LLC

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include <JuceHeader.h>
#include "ezroute/WindowsRoute.h"
#include <comdef.h>
#include "GUI/FxSystemTrayView.h"
#include "GUI/FxController.h"
#include "GUI/EZPresets.h"

#include "EZEdition.h"
#include "BJAnalyzer.h"
#include "GUI/FxTheme.h"
#include "GUI/FxMainWindow.h"
#include "AudioPassthru.h"
#include <dbghelp.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include "BJMixer.h"
#include <shobjidl.h>
#include "EZConsole.h"
#include "EZLiveMix.h"
#include "WireChecks.h"
#include "mix/PatchSendChecks.h"
#include "EZEqTest.h"
#include "EZRouteCheck.h"
#include "AppAssignmentsView.h"
#include "EngineGuard.h"
#include "EZBuildInfo.h"
#include <cmath>
#include <chrono>
#include <algorithm>

namespace {

bool testDspRegistryWritable()
{
    if (ez::registry::currentUserRoot() != ez::registry::kTestRoot) return true;
    HKEY key = nullptr;
    const auto status = RegCreateKeyExW(HKEY_CURRENT_USER, ez::registry::kTestRoot,
        0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status == ERROR_SUCCESS) {
        RegCloseKey(key);
        return true;
    }
    std::fprintf(stderr, "FAIL: EZ Sound test DSP registry is not writable (Windows error %ld)\n",
                 static_cast<long>(status));
    return false;
}

// EZS-044: one measured pass of one scenario. The audio-quality result (quality) never depends on
// wall-clock time. The timing result (p99, applyMs) does, so the caller re-measures it under load.
// Test-only injection for the positive control: EZ_SOUND_DSP_CHECK_INJECT=slow:<ms> or step:<amount>.
struct DspPass { bool failed = false, quality = true; double p99 = 0, applyMs = 0; };

static DspPass dspTransitionPass(int scenario, bool print)
{
    constexpr int sampleRate = 48000;
    constexpr int frames = 240;
    constexpr int blocks = 800;
    using Clock = std::chrono::steady_clock;
    const char* names[]{"steady", "clarity", "ambience", "surround", "dynamic", "bass", "equalizer", "power"};
    const auto inject = SystemStats::getEnvironmentVariable("EZ_SOUND_DSP_CHECK_INJECT", {}).toStdString();
    const double injectSlowMs = inject.rfind("slow:", 0) == 0 ? std::atof(inject.c_str() + 5) : 0.0;
    const float injectStep = inject.rfind("step:", 0) == 0 ? float(std::atof(inject.c_str() + 5)) : 0.f;
    DspPass pass;
    {
        const bool fixed = scenario >= 7 && scenario < 13;
        const int mode = scenario == 13 ? 7 : fixed ? scenario - 6 : scenario;
        DfxDsp dsp(L"ezSoundSelfTestDSP");
        dsp.setNumBands(31);
        dsp.setMasterGain(-6);
        dsp.powerOn(true);
        if (dsp.setSignalFormat(32, 2, sampleRate, 32) != 0) { pass.failed = true; return pass; }
        for (int effect = 0; effect < 5; ++effect)
            dsp.setEffectValue(static_cast<DfxDsp::Effect>(effect), 0);
        const int eqBand = 18;
        dsp.setEqBandBoostCut(eqBand, fixed && mode == 6 ? 6.f : 0.f);
        if (fixed && mode <= 5) dsp.setEffectValue(static_cast<DfxDsp::Effect>(mode - 1), 6.f);
        if (mode == 7) dsp.setEffectValue(DfxDsp::DynamicBoost, 6.f);
        int lastUpdateFrame = -1, maxStepSinceUpdate = -1;
        std::array<float, frames * 2> pcm{};
        unsigned zeroRun = 0, longestZeroRun = 0, invalid = 0;
        double maxProcessMs = 0, maxApplyMs = 0;
        std::array<double, blocks - 200> blockTimes{};
        float peak = 0, changeBoundary = 0, ordinaryBoundary = 0, interior = 0;
        std::array<float,2> previous{};
        for (int block = 0; block < blocks; ++block) {
            const bool scheduledChange = block >= 200 && block % 8 == 0;
            if (scheduledChange && mode != 0 && !fixed) {
                lastUpdateFrame = block * frames;
                const auto start = Clock::now();
                const bool alternate = (block / 8 % 2) != 0;
                if (mode == 7) dsp.powerOn(alternate);
                else if (mode == 6) dsp.setEqBandBoostCut(eqBand, alternate ? 6.f : -6.f);
                else dsp.setEffectValue(static_cast<DfxDsp::Effect>(mode - 1), alternate ? 6.f : 0.f);
                maxApplyMs = jmax(maxApplyMs, std::chrono::duration<double, std::milli>(Clock::now() - start).count());
            }
            for (int i = 0; i < frames; ++i) {
                const auto t = double(block * frames + i) / sampleRate;
                pcm[2 * i] = float(0.1 * std::sin(6.283185307179586 * 997 * t));
                pcm[2 * i + 1] = float(0.1 * std::sin(6.283185307179586 * 1289 * t));
            }
            const auto start = Clock::now();
            auto* samples = reinterpret_cast<short*>(pcm.data());
            if (dsp.processAudio(samples, samples, frames, 0) != 0) { pass.failed = true; return pass; }
            if (injectSlowMs > 0)
                while (std::chrono::duration<double, std::milli>(Clock::now() - start).count() < injectSlowMs) {}
            if (block < 200) continue;
            auto& elapsed = blockTimes[size_t(block - 200)];
            elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            maxProcessMs = jmax(maxProcessMs,elapsed);
            if (injectStep != 0.f && block % 8 == 0) pcm[2 * (frames / 2)] += injectStep;
            for (int i = 0; i < frames; ++i) {
                if (pcm[2 * i] == 0.f && pcm[2 * i + 1] == 0.f) longestZeroRun = jmax(longestZeroRun, ++zeroRun);
                else zeroRun = 0;
                for (int channel = 0; channel < 2; ++channel) {
                    const auto sample = pcm[2 * i + channel];
                    if (!std::isfinite(sample)) { ++invalid; continue; }
                    peak = jmax(peak, std::abs(sample));
                    if (i != 0 || block != 200) {
                        auto& maximum = i > 0 ? interior : scheduledChange ? changeBoundary : ordinaryBoundary;
                        const auto step = std::abs(sample - previous[channel]);
                        if (i > 0 && step > maximum && lastUpdateFrame >= 0)
                            maxStepSinceUpdate = block * frames + i - lastUpdateFrame;
                        maximum = jmax(maximum, step);
                    }
                    previous[channel] = sample;
                }
            }
        }
        if (print)
            std::printf("%s %s max_apply_ms=%.3f max_block_ms=%.3f longest_zero_frames=%u invalid=%u peak=%.4f change_boundary=%.4f ordinary_boundary=%.4f interior=%.4f interior_peak_frames_since_update=%d\n",
                        names[mode], fixed ? "fixed_6" : "changing_cross_zero", maxApplyMs, maxProcessMs, longestZeroRun, invalid, peak, changeBoundary, ordinaryBoundary, interior, maxStepSinceUpdate);
        const float transitionLimit[] = {.014f, .020f, .019f, .023f, .040f, .018f, .028f, .040f};
        std::sort(blockTimes.begin(),blockTimes.end());
        pass.p99 = blockTimes[blockTimes.size() * 99 / 100];
        pass.applyMs = maxApplyMs;
        // Audio quality: deterministic, no wall-clock input.
        pass.quality = invalid == 0 && peak > 0.0f && longestZeroRun < 8
                       && jmax(interior, changeBoundary) < transitionLimit[mode];
        if (print)
            std::printf("%s step_limit=%.4f quality=%d\n", names[mode], transitionLimit[mode], int(pass.quality));
    }
    return pass;
}

// Quality (step limit, zero runs, NaN) is checked on every pass and never retried.
// Timing (p99 block time, apply time) depends on host load. A budget miss is re-measured up to
// two more times. The check fails only when the BEST pass still misses the budget, so a load spike
// passes and a steady slow-down fails. The budgets themselves are unchanged.
int dspTransitionCheck()
{
    constexpr int sampleRate = 48000, frames = 240, timingPasses = 3;
    const char* names[]{"steady", "clarity", "ambience", "surround", "dynamic", "bass", "equalizer", "power"};
    const double blockBudgetMs = 1000.0 * frames / sampleRate;
    const double applyBudgetMs = 40.0;
    bool valid = true;
    for (int scenario = 0; scenario < 14; ++scenario) {
        const bool fixed = scenario >= 7 && scenario < 13;
        const int mode = scenario == 13 ? 7 : fixed ? scenario - 6 : scenario;
        double bestP99 = 1e30, bestApply = 1e30;
        bool quality = true;
        int passes = 0;
        for (; passes < timingPasses; ++passes) {
            const auto pass = dspTransitionPass(scenario, passes == 0);
            if (pass.failed) return 2;
            quality &= pass.quality;
            bestP99 = jmin(bestP99, pass.p99);
            bestApply = jmin(bestApply, pass.applyMs);
            if (!quality || (bestP99 < blockBudgetMs && bestApply < applyBudgetMs)) { ++passes; break; }
            std::printf("%s timing_retry pass=%d p99_block_ms=%.3f max_apply_ms=%.3f (budget %.3f / %.1f)\n",
                        names[mode], passes + 1, pass.p99, pass.applyMs, blockBudgetMs, applyBudgetMs);
        }
        const bool withinBudget = bestP99 < blockBudgetMs && bestApply < applyBudgetMs;
        std::printf("%s quality=%d p99_block_ms=%.3f within_budget=%d timing_passes=%d\n",
                    names[mode], int(quality), bestP99, int(withinBudget), passes);
        valid &= quality && withinBudget;
    }
    return valid ? 0 : 2;
}

// Checks the Run value text and the write, read and remove code against a throwaway key.
// It never touches the real Run key: the key owner (ezStartupRunKeyPath) maps the test name to HKCU\Software\EZSoundTest\StartupCheck.
int startupCheck(bool keep)
{
    if (!SetEnvironmentVariableW(L"EZ_SOUND_STARTUP_KEY_TEST", L"StartupCheck")) return 2;
    const auto fake_path = ezStartupRunKeyPath();
    const wchar_t* fake = fake_path.c_str();
    const std::wstring exe = L"C:\\Program Files\\EZ Sound\\ezSound.exe";
    const std::wstring expected = L"\"C:\\Program Files\\EZ Sound\\ezSound.exe\" --minimized";
    bool ok = true;
    auto expect = [&](bool c, const char* what) { if (!c) { ok = false; std::fprintf(stderr, "startup-check FAIL: %s\n", what); } };
    if (keep) {
        // Leaves the value for an outside test to read. It holds this exe's real path, as the settings toggle writes it.
        wchar_t self[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        expect(ezStartupWriteValue(true, self), "write on (keep)");
        return ok ? 0 : 2;
    }
    expect(ezStartupRunValue(exe) == expected, "run value text");
    expect(!ezStartupValueExists(), "fake key starts empty");
    expect(ezStartupWriteValue(true, exe), "write on");
    wchar_t buf[512] = {};
    DWORD size = sizeof(buf), type = 0;
    auto rc = RegGetValueW(HKEY_CURRENT_USER, fake, L"EZ Sound", RRF_RT_REG_SZ, &type, buf, &size);
    expect(rc == ERROR_SUCCESS && expected == buf, "stored text matches");
    expect(size == (expected.size() + 1) * sizeof(wchar_t), "stored size is the exact string length");
    expect(ezStartupValueExists(), "exists after on");
    expect(ezStartupWriteValue(false, exe), "write off");
    expect(!ezStartupValueExists(), "gone after off");
    expect(ezStartupWriteValue(false, exe), "off twice is fine");
    RegDeleteKeyW(HKEY_CURRENT_USER, fake);
    RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\EZSoundTest");   // fails on purpose when another test key lives there
    return ok ? 0 : 2;
}

// EZS-010: the "Start with Windows" checkbox starts OFF and its click writes and removes the Run value.
// Runs only against HKCU\Software\EZSoundTest\<name>. It refuses to run when EZ_SOUND_STARTUP_KEY_TEST is unset.
int startupToggleCheck()
{
    if (SystemStats::getEnvironmentVariable("EZ_SOUND_STARTUP_KEY_TEST", {}).isEmpty())
    {
        std::fputs("startup-toggle-check FAIL: EZ_SOUND_STARTUP_KEY_TEST is not set, the real Run key stays untouched\n", stderr);
        return 2;
    }
    ScopedJuceInitialiser_GUI gui;
    bool ok = true;
    auto expect = [&](bool c, const char* what) { if (!c) { ok = false; std::fprintf(stderr, "startup-toggle-check FAIL: %s\n", what); } };
    const auto key = ezStartupRunKeyPath();
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const std::wstring expected = L"\"" + std::wstring(self) + L"\" --minimized";
    {
        ez::Console console({}, false);
        auto& box = console.startWithWindowsBox();
        expect(box.getName() == "start-with-windows" && box.getButtonText() == "Start with Windows", "checkbox name or text");
        expect(!ezStartupValueExists(), "test key starts without a value");
        expect(!FxController::getInstance().isLaunchOnStartup(), "isLaunchOnStartup is false on a fresh key");
        expect(!box.getToggleState(), "checkbox is OFF on a fresh key");
        // EZS-043: a real JUCE click (triggerClick toggles the box, then fires onClick). Not a direct onClick() call.
        // EZ_SOUND_STARTUP_MUTANT=1 disconnects the handler: the check must then FAIL (positive control).
        if (SystemStats::getEnvironmentVariable("EZ_SOUND_STARTUP_MUTANT", {}) == "1") box.onClick = nullptr;
        box.triggerClick();
        MessageManager::getInstance()->runDispatchLoopUntil(50);
        wchar_t buf[1024] = {};
        DWORD size = sizeof(buf), type = 0;
        const auto rc = RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"EZ Sound", RRF_RT_REG_SZ, &type, buf, &size);
        expect(rc == ERROR_SUCCESS && expected == buf, "click ON stores the quoted exe path and --minimized");
        std::printf("startup-toggle-check value=%s\n", String(buf).toRawUTF8());
        expect(box.getToggleState(), "checkbox stays ON after a good write");
        box.triggerClick();
        MessageManager::getInstance()->runDispatchLoopUntil(50);
        expect(!ezStartupValueExists(), "click OFF removes the value");
        expect(!box.getToggleState(), "checkbox is OFF after click OFF");
    }
    std::puts(ok ? "PASS startup-toggle-check: OFF by default, click ON writes the test key, click OFF removes it" : "FAIL startup-toggle-check");
    return ok ? 0 : 2;
}

// Minimizes this process's top-level windows once the message loop runs.
BOOL CALLBACK minimizeOwn(HWND h, LPARAM)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) ShowWindow(h, SW_SHOWMINNOACTIVE);
    return TRUE;
}


// Opens the window, then minimizes it once the message loop runs. `production` false = isolated test window.
int openWindowMinimized(bool production)
{
    return ez::openWindow(production, production, [] {
        MessageManager::callAsync([] { EnumWindows(minimizeOwn, 0); });
    });
}
}

#pragma comment(lib, "dbghelp.lib")

// Do not use high-performance GPU on laptops with dual graphics adapters
extern "C" {
    __declspec(dllexport) DWORD NvOptimusEnablement = 0x00000000;

    __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 0;
}

//==============================================================================
class FxSoundApplication : public JUCEApplication
{
public:
    //==============================================================================
    FxSoundApplication() { }

    const String getApplicationName() override       { return ProjectInfo::projectName; }
    const String getApplicationVersion() override    { return ProjectInfo::versionString; }
    bool moreThanOneInstanceAllowed() override       { return getCommandLineParameterArray().contains("--self-test"); }

    //==============================================================================
    void initialise (const String& commandline) override
    {
        if (commandline.contains("--self-test")) {
            auto base = File::getSpecialLocation(File::currentExecutableFile).getParentDirectory();
            String report;
            StringArray names;
            int passed = 0, failed = 0;
            DfxDsp dsp(L"ezSoundSelfTestDSP");
            dsp.setNumBands(31);
            auto files = base.getChildFile("Factsoft").findChildFiles(File::findFiles, false, String(EZPresets::filePrefix) + "*.fac");
            files.removeIf([](const File& file) { return EZPresets::isStaleShipped(file); }); // left by an unzip over an old folder
            if (files.size() != EZPresets::shippedCount) {
                report += "FAIL preset files: found " + String(files.size()) + ", expected " + String(EZPresets::shippedCount) + "\n";
                // The tests below load preset files, and the DSP library opens a message box for a missing one.
                base.getChildFile("self-test.txt").replaceWithText(report);
                setApplicationReturnValue(1);
                quit(); return;
            }
            for (auto file : files) {
                int expectedBands = (file.getFileName().startsWith("ez-focus-") || file.getFileName().startsWith("ez-music-")) || file.getFileName() == "ez-12.fac" ? 31 : 10;
                dsp.setNumBands(expectedBands);
                auto preset = dsp.getPresetInfo(file.getFullPathName().toWideCharPointer());
                int loaded = dsp.loadPreset(file.getFullPathName().toWideCharPointer());
                bool ok = loaded == 0 && String(preset.name.c_str()).startsWith(EZPresets::prefix) && dsp.getNumEqBands() == expectedBands;
                auto displayName = String(preset.name.c_str());
                ok = ok && !names.contains(displayName);
                names.add(displayName);
                for (int b=0; b<expectedBands; ++b) ok = ok && std::isfinite(dsp.getEqBandBoostCut(b));
                ok = ok && dsp.getEffectValue(DfxDsp::Surround) == 0 && dsp.getEffectValue(DfxDsp::Ambience) == 0;
                if (ok) ++passed; else ++failed;
                report += (ok ? "PASS " : "FAIL ") + file.getFileName() + " " + String(preset.name.c_str()) + "\n";
                report += "bands=" + String(dsp.getNumEqBands()) + " surround=" + String(dsp.getEffectValue(DfxDsp::Surround)) + " ambience=" + String(dsp.getEffectValue(DfxDsp::Ambience)) + " clarity=" + String(dsp.getEffectValue(DfxDsp::Fidelity)) + "\n";
            }
            int analyzerPassed=0;
            for(int band=0;band<31;++band){
                BJAnalyzer analyzer;
                std::vector<float> tone(2*24000);
                for(int f=0;f<24000;++f){
                    tone[2*f]=0.08f*float(std::sin(6.28318530718*BJAnalyzer::centers[band]*f/48000.0));
                    tone[2*f+1]=-tone[2*f];
                }
                analyzer.process(tone.data(),24000,2,48000);
                float levels[31];analyzer.read(levels,31);
                if(std::max_element(levels,levels+31)-levels==band)++analyzerPassed;
            }
            report+="Analyzer center tones: "+String(analyzerPassed)+"/31\n";
            int pcmPassed = 0;
            for (int profile=1; profile<=12; ++profile) {
                dsp.setNumBands(31);
                dsp.loadPreset(base.getChildFile(profile == 12 ? String("Factsoft/ez-12.fac") : profile <= 6 ? "Factsoft/ez-focus-" + String(profile) + ".fac" : "Factsoft/ez-music-" + String(profile-6) + ".fac").getFullPathName().toWideCharPointer());
                for (int effect=0; effect<5; ++effect) dsp.setEffectValue(static_cast<DfxDsp::Effect>(effect), dsp.getEffectValue(static_cast<DfxDsp::Effect>(effect))*10.0f);
                const float headroom[] = {-3,-5,-5,-3,-7,-7,-5,-7,-5,-3,-2,0};
                dsp.setMasterGain(headroom[profile-1]);
                dsp.setVolumeLeveling(0);
                dsp.setBalance(0);
                dsp.setFilterQ(1);
                dsp.powerOn(true);
                dsp.setSignalFormat(32,2,48000,32);
                report += "RESPONSE profile=" + String(profile);
                for (double frequency : {80.0, 1000.0, 6000.0}) {
                    double sum=0; int total=0;
                    for (int block=0; block<50; ++block) {
                        std::vector<float> signal(960);
                        for (int frame=0; frame<480; ++frame) signal[frame*2]=signal[frame*2+1]=(float)(0.01*std::sin(6.28318530718*frequency*(block*480+frame)/48000.0));
                        int result=dsp.processAudio((short*)signal.data(),(short*)signal.data(),480,0);
                        if(result!=0) ++failed;
                        if(block>25) for(auto sample:signal) { if(!std::isfinite(sample)) ++failed; else {sum+=sample*sample;++total;} }
                    }
                    if (total == 0 || sum <= 0) ++failed;
                    report += " " + String(frequency,0) + "Hz=" + String(total>0 ? 20*std::log10(std::sqrt(sum/total)/0.0070710678) : -999,2) + "dB";
                }
                report += "\n";
            }
            for (int channels : {2, 6, 8}) {
                dsp.powerOn(true);
                int format = dsp.setSignalFormat(16, channels, 48000, 16);
                std::vector<short> input(2048 * channels), output(2048 * channels);
                for (int frame=0; frame<2048; ++frame)
                    for (int c=0; c<channels; ++c)
                        input[frame*channels+c] = (short)(1200.0 * std::sin(6.28318530718 * (220.0 + c*110.0) * frame / 48000.0));
                int processed = dsp.processAudio(input.data(), output.data(), 2048, 0);
                bool nonzero = std::any_of(output.begin(), output.end(), [](short v) { return v != 0; });
                bool pcmOk = format == 0 && processed == 0 && nonzero;
                if (pcmOk) ++pcmPassed;
                report += String(pcmOk ? "PASS " : "FAIL ") + String(channels) + "-channel synthetic PCM processing\n";
            }
            const bool eqPassed=verifyEqualizer(dsp,report);
            report += "Presets passed: " + String(passed) + "; failed: " + String(failed) + "\n";
            report += "Offline tests only. System audio playback and TV surround listening are unverified.\n";
            base.getChildFile("self-test.txt").replaceWithText(report);
            setApplicationReturnValue(eqPassed && analyzerPassed == 31 && passed == EZPresets::shippedCount && failed == 0 && pcmPassed == 3 ? 0 : 1);
            quit(); return;
        }
        quit();
    }


    void shutdown() override
    {

        LocalisedStrings::setCurrentMappings(nullptr);
        LookAndFeel::setDefaultLookAndFeel(nullptr);

    }

    //==============================================================================
    void systemRequestedQuit() override
    {
        // This is called when the app is being asked to quit: you can ignore this
        // request and let the app carry on running, or call quit() to allow the app to close.
        
        quit();
    }

    void anotherInstanceStarted (const String& commandline) override
    {
    }

private:
    FxTheme theme_;
    static constexpr int MAX_FRAMES = 64;

    static LONG WINAPI unhandledExceptionFilter(EXCEPTION_POINTERS* exception_info)
    {
        auto& controller = FxController::getInstance();
     
        auto logPath = ::ezs::engineDataFolder();
        if (!logPath.exists()) {
            logPath.createDirectory();
        }

        juce::File dumpFile = logPath.getChildFile("fxsound.dmp");
        HANDLE hFile = CreateFileW(dumpFile.getFullPathName().toWideCharPointer(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL, nullptr);

        if (hFile != INVALID_HANDLE_VALUE)
        {
            MINIDUMP_EXCEPTION_INFORMATION dumpInfo;
            dumpInfo.ThreadId = GetCurrentThreadId();
            dumpInfo.ExceptionPointers = exception_info;
            dumpInfo.ClientPointers = FALSE;

            MiniDumpWriteDump(GetCurrentProcess(),
                GetCurrentProcessId(),
                hFile,
                MiniDumpNormal,
                &dumpInfo,
                nullptr,
                nullptr);

            CloseHandle(hFile);
        }

        String message = String::formatted(
            "Unhandled exception\nException code: 0x%X\nException flags: 0x%X\nException address: 0x%p\n",
            exception_info->ExceptionRecord->ExceptionCode,
            exception_info->ExceptionRecord->ExceptionFlags,
            exception_info->ExceptionRecord->ExceptionAddress
        );

        controller.logMessage("\n" + message);

        // Capture stack based on crash context
        CaptureAndLogCallStack(exception_info->ContextRecord);

        return EXCEPTION_EXECUTE_HANDLER;
    }

    static void CaptureAndLogCallStack(CONTEXT* context = nullptr)
    {
        auto& controller = FxController::getInstance();
        String stacktrace_info;

        HANDLE process = GetCurrentProcess();
        HANDLE thread = GetCurrentThread();

        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
        SymInitialize(process, NULL, TRUE);

        if (context == nullptr)
        {
            // No crash context - capture live callstack
            void* frames[MAX_FRAMES];
            USHORT capturedFrames = CaptureStackBackTrace(0, MAX_FRAMES, frames, NULL);

            char buffer[sizeof(SYMBOL_INFO) + 256] = { 0 };
            SYMBOL_INFO* symbol = (SYMBOL_INFO*)buffer;
            symbol->MaxNameLen = 255;
            symbol->SizeOfStruct = sizeof(SYMBOL_INFO);

            for (USHORT i = 0; i < capturedFrames; i++)
            {
                if (SymFromAddr(process, (DWORD64)frames[i], 0, symbol))
                {
                    stacktrace_info += String::formatted("%S at 0x%llX\n", symbol->Name, symbol->Address);

                    DWORD displacement;
                    IMAGEHLP_LINE64 line = { sizeof(IMAGEHLP_LINE64) };
                    if (SymGetLineFromAddr64(process, (DWORD64)frames[i], &displacement, &line))
                    {
                        char* file_name = std::strrchr(line.FileName, '\\');
                        file_name = file_name ? (file_name + 1) : line.FileName;
                        stacktrace_info += String::formatted("    File: %S, Line: %d\n", file_name, line.LineNumber);
                    }
                }
                else
                {
                    stacktrace_info += String::formatted("Unknown function at 0x%p\n", frames[i]);
                }
            }
        }
        else
        {
            // Crash context - walk using StackWalk64
            STACKFRAME64 stackFrame = { 0 };
#if defined(_M_IX86)
            DWORD machineType = IMAGE_FILE_MACHINE_I386;
            stackFrame.AddrPC.Offset = context->Eip;
            stackFrame.AddrPC.Mode = AddrModeFlat;
            stackFrame.AddrFrame.Offset = context->Ebp;
            stackFrame.AddrFrame.Mode = AddrModeFlat;
            stackFrame.AddrStack.Offset = context->Esp;
            stackFrame.AddrStack.Mode = AddrModeFlat;
#elif defined(_M_X64)
            DWORD machineType = IMAGE_FILE_MACHINE_AMD64;
            stackFrame.AddrPC.Offset = context->Rip;
            stackFrame.AddrPC.Mode = AddrModeFlat;
            stackFrame.AddrFrame.Offset = context->Rsp;
            stackFrame.AddrFrame.Mode = AddrModeFlat;
            stackFrame.AddrStack.Offset = context->Rsp;
            stackFrame.AddrStack.Mode = AddrModeFlat;
#elif defined(_M_ARM64)
            DWORD machineType = IMAGE_FILE_MACHINE_ARM64;
            stackFrame.AddrPC.Offset = context->Pc;
            stackFrame.AddrPC.Mode = AddrModeFlat;
            stackFrame.AddrFrame.Offset = context->Fp;
            stackFrame.AddrFrame.Mode = AddrModeFlat;
            stackFrame.AddrStack.Offset = context->Sp;
            stackFrame.AddrStack.Mode = AddrModeFlat;
#else
#error Unsupported platform
#endif

            char buffer[sizeof(SYMBOL_INFO) + 256] = { 0 };
            SYMBOL_INFO* symbol = (SYMBOL_INFO*)buffer;
            symbol->MaxNameLen = 255;
            symbol->SizeOfStruct = sizeof(SYMBOL_INFO);

            for (int frame = 0; frame < MAX_FRAMES; ++frame)
            {
                if (!StackWalk64(machineType, process, thread, &stackFrame, context, NULL,
                    SymFunctionTableAccess64, SymGetModuleBase64, NULL))
                {
                    break;
                }

                if (stackFrame.AddrPC.Offset == 0)
                    break;

                DWORD64 address = stackFrame.AddrPC.Offset;

                if (SymFromAddr(process, address, 0, symbol))
                {
                    stacktrace_info += String::formatted("%S at 0x%llX\n", symbol->Name, symbol->Address);

                    DWORD displacement;
                    IMAGEHLP_LINE64 line = { sizeof(IMAGEHLP_LINE64) };
                    if (SymGetLineFromAddr64(process, address, &displacement, &line))
                    {
                        char* file_name = std::strrchr(line.FileName, '\\');
                        file_name = file_name ? (file_name + 1) : line.FileName;
                        stacktrace_info += String::formatted("    File: %S, Line: %d\n", file_name, line.LineNumber);
                    }
                }
                else
                {
                    stacktrace_info += String::formatted("Unknown function at 0x%llX\n", address);
                }
            }
        }

        SymCleanup(process);

        controller.logMessage(stacktrace_info);
    }

    void setWorkingDirectory()
    {
        wchar_t module_file[MAX_PATH];
        DWORD length = GetModuleFileName(NULL, module_file, MAX_PATH);
        if (length > 0)
        {
            std::wstring path(module_file);
            size_t pos = path.find_last_of(L"\\/");
            if (pos != std::string::npos)
            {
                SetCurrentDirectory(path.substr(0, pos).c_str());
            }
        }
    };

};

//==============================================================================
// This macro generates the main() routine that launches the app.
JUCE_CREATE_APPLICATION_DEFINE(FxSoundApplication)
extern "C" JUCE_MAIN_FUNCTION
{
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (!argv) return 3;
    StringArray args;
    for (int i=1;i<argc;++i) args.add(String(argv[i]));
    LocalFree(argv);
    if (args.size() == 4 && args[0] == "--own-audio-watchdog")
        return ez::ownaudio::watchdogMain(args[1].toWideCharPointer(),
            args[2].toWideCharPointer(), args[3].toWideCharPointer());
    if (args.size() == 4 && args[0] == ez::eqdefault::watchdogMode)
        return ez::eqdefault::watchdogMain(args[1].toWideCharPointer(),
            args[2].toWideCharPointer(), args[3].toWideCharPointer());
    // Fail before entering the GUI message loop when the offline registry is unavailable.
    const bool selfTest = args.size() == 1 && args[0] == "--self-test";
    if (selfTest && (::ezs::refusesWithoutRedirect("self-test") || !testDspRegistryWritable())) return 2;
    SetCurrentProcessExplicitAppUserModelID(L"EZSound.Desktop");
    // --minimized (EZS-010) may stand alone or sit beside --isolated-panel-window (the safe test window).
    const bool minimized = !args.isEmpty() && args[0] != "--mixer" && args.size() <= 2 && args.contains("--minimized");
    if (minimized) args.removeString("--minimized");
    if (args.isEmpty()) return minimized ? openWindowMinimized(true) : ez::openWindow(true, true);
    if (args.size() == 1 && args[0] == "--isolated-panel-window") {
        if (::ezs::refusesWithoutRedirect("isolated-panel-window")) return 2;
        if (ez::ezs041FixtureMode()) {
            if (!ez::ezs041FixtureAllowed() || minimized) return 2;
            const auto user=GetModuleHandleW(L"user32.dll");
            using SetDpi=BOOL (WINAPI*)(HANDLE);
            const auto setDpi=reinterpret_cast<SetDpi>(GetProcAddress(user,"SetProcessDpiAwarenessContext"));
            using GetDpiContext=HANDLE (WINAPI*)();
            using ContextEquals=BOOL (WINAPI*)(HANDLE,HANDLE);
            const auto getContext=reinterpret_cast<GetDpiContext>(GetProcAddress(user,"GetThreadDpiAwarenessContext"));
            const auto contextEquals=reinterpret_cast<ContextEquals>(GetProcAddress(user,"AreDpiAwarenessContextsEqual"));
            const auto perMonitorV2=reinterpret_cast<HANDLE>(-4);
            if (setDpi) setDpi(perMonitorV2);
            if (!getContext || !contextEquals || !contextEquals(getContext(),perMonitorV2)) return 2;
            return ez::openWindow(false);
        }
        return minimized ? openWindowMinimized(false) : ez::openWindow(false);
    }
    if (args.size()==1 && args[0]=="--build-id") { std::puts(EZ_SOUND_BUILD_ID); return 0; }
    if (args.size()==1 && args[0]=="--startup-check") return startupCheck(false);
    if (args.size()==2 && args[0]=="--startup-check" && args[1]=="keep") return startupCheck(true);
    if (args[0]=="--mixer") {
        args.remove(0);
        if (args.isEmpty()) return 2;
        static const auto consoleModes = [] {
            auto modes = ::ezs::consoleCheckModes();
            for (const auto* removed : {"hardware-ipc-console-check", "hardware-ipc-pagespeed-check",
                    "hardware-ipc-close-stall-check", "hardware-ipc-close-retry-check", "switch-panel-check",
                    "controller-ui-check", "controller-bench", "controller-observe", "controller-mutes"})
                modes.removeString(removed);
            return modes;
        }();
        // Console-building checks refuse to run without an absolute EZSOUND_DATA_DIR (list and gate: DataFolder.h).
        if (args.size() == 1 && args[0] == "console-check-modes") {   // lists the gated modes; touches no data
            for (const auto& mode : consoleModes) std::puts(mode.toRawUTF8());
            return 0;
        }
        if (consoleModes.contains(args[0]) && ::ezs::refusesWithoutRedirect(args[0])) return 2;
        if ((args[0] == "dsp-transition-check" || args[0] == "dsp-control-check"
                || args[0] == "dsp-names-check" || args[0] == "dsp-tab-check" || args[0] == "control-check")
                && (::ezs::refusesWithoutRedirect(args[0]) || !testDspRegistryWritable())) return 2;
        if (args.size() == 1 && args[0] == "startup-toggle-check") return startupToggleCheck();
        if (args[0]=="ezs041-check" && args.size()==2) {
            if (!ez::ezs041FixtureAllowed() || !File::isAbsolutePath(args[1])) return 2;
            const File shots(args[1]);
            if (!shots.isAChildOf(ezs::redirectedDataFolder())) return 2;
            ScopedJuceInitialiser_GUI gui;
            return ez::Console::checkEzs041(shots)?0:2;
        }
        if (args[0]=="theme-check" && args.size()<=2) {
            ScopedJuceInitialiser_GUI gui;
            ez::Console console({},false);
            if (args.size()==1) return console.checkAppearance(File{})?0:2;
            return File::isAbsolutePath(args[1]) && console.checkAppearance(File(args[1]))?0:2;
        }
        if (args.size()==1 && args[0]=="data-paths-check") {   // B11b-r: every data path must sit under EZSOUND_DATA_DIR; creates the folders, writes nothing else
            if (!::ezs::dataFolderIsRedirected()) { std::fprintf(stderr,"FAIL data-paths-check: EZSOUND_DATA_DIR is not an absolute path\n"); return 2; }
            const auto root=::ezs::dataFolder();
            const auto status=FxController::getStatusFile();
            PropertiesFile::Options opts; opts.applicationName=FxSound::APPLICATION_NAME; opts.filenameSuffix=FxSound::SETTINGS_EXTN;
            opts.folderName=::ezs::dataFolderIsRedirected()?::ezs::engineDataFolder().getFullPathName():String(FxSound::SETTINGS_FOLDER);
            const File paths[]={ ::ezs::engineDataFolder(), status, opts.getDefaultFile(), ::ezs::userPresetsFolder(), ::ezs::autoSaveFolder(), root.getChildFile("appearance.json") };
            bool ok=true;
            for (const auto& p:paths) { const bool under=p.isAChildOf(root) || p==root; std::printf("%s %s\n",under?"OK  ":"FAIL",p.getFullPathName().toRawUTF8()); ok=ok&&under; }
            status.getParentDirectory().createDirectory();
            std::printf("%s data-paths-check\n",ok?"PASS":"FAIL");
            return ok?0:2;
        }
        if (args.size()==1 && args[0]=="theme-tokens") {
            std::puts(JSON::toString(ez::themeTokens(),false).toRawUTF8());
            return 0;
        }
        if (args.size()==1 && args[0]=="ui-environment") {
            ScopedJuceInitialiser_GUI gui;
            Component probe;
            probe.setSize(320,200);
            probe.addToDesktop(0);
            auto* peer=probe.getPeer();
            if (!peer) return 2;
            const auto engines=peer->getAvailableRenderingEngines();
            const int current=peer->getCurrentRenderingEngine();
            if (!isPositiveAndBelow(current,engines.size())) return 2;
            var result(new DynamicObject());
            auto* details=result.getDynamicObject();
            details->setProperty("juce",SystemStats::getJUCEVersion());
            details->setProperty("renderer",engines[current]);
            details->setProperty("available_renderers",var(engines));
            std::puts(JSON::toString(result,true).toRawUTF8());
            return 0;
        }
        if (args[0] == "analyzer-check" && args.size() <= 2) {
            ScopedJuceInitialiser_GUI gui;
            if (args.size()==1) return FxVisualizer::checkModes();
            if (!File::isAbsolutePath(args[1])) return 2;
            return FxVisualizer::checkModes(File(args[1]));
        }
        if (args.size() == 1 && args[0] == "patch-check") return ez::patchchecks::run();
        if (args.size() == 1 && args[0] == "dsp-transition-check") return dspTransitionCheck();
        if (args.size()==1 && args[0]=="selected-row-contrast-check") {
            // FE-1 fix1: the selected session row and the "Set gain" button must stay readable on every look (WCAG 4.5:1).
            bool ok=true;
            const auto& ids=ez::ui::Tokens::themeIds();
            if (ids.size()!=13) { std::fprintf(stderr,"selected-row-contrast-check FAIL: expected 13 looks, found %d\n",int(ids.size())); ok=false; }
            for (const auto& id:ids) {
                const auto t=ez::ui::Tokens::forTheme(id);
                const double row=ez::ui::contrastRatio(t.selectedRowText,t.selectedRowFill);
                const double gain=ez::ui::contrastRatio(t.gainButtonText,t.gainButtonFill);
                const bool pass=row>=4.5 && gain>=4.5;
                std::printf("%s %s selected-row %.2f set-gain %.2f\n",pass?"OK  ":"FAIL",id.toRawUTF8(),row,gain);
                ok=ok&&pass;
            }
            std::puts(ok?"PASS selected-row-contrast-check: 13 looks, selected row and Set gain at least 4.5:1":"FAIL selected-row-contrast-check");
            return ok?0:2;
        }
        if(args.size()==1 && args[0]=="echo-check")return ez::echo::check(); // EZS-008, offline
        if (args.size() == 1 && args[0] == "app-route-ui-check") {
            ScopedJuceInitialiser_GUI gui;
            if (!ez::apps::AssignmentsView::uiCheck()) return 2;
            std::puts("PASS app-route-ui-check: fixture assignments");
            return 0;
        }
        if (args.size() == 1 && (args[0] == "app-route-check" || args[0] == "app-route-rollback-check"
                || args[0] == "app-route-expired-scope-check" || args[0] == "app-route-probe"
                || args[0] == "app-route-list")) return ez::apps::command(args);
        if(args.size()==1 && args[0]=="policy-check")return ez::route::policyCheck();
        if(args.size()==1 && args[0]=="picker-check"){ScopedJuceInitialiser_GUI gui;return ez::devices::pickerUiCheck();}
        if(args.size()==1 && args[0]=="equalizer-page-check"){
            ScopedJuceInitialiser_GUI gui;
            ez::Console c({},false);
            return c.checkEqualizerPage()?0:2;
        }
        if(args.size()==1 && args[0]=="output-check"){ScopedJuceInitialiser_GUI gui;return ez::DspStudioTab::checkOutputControl()?ez::equalizerOutputCheck():2;}
        if(args.size()==1 && args[0]=="route-check"){ScopedJuceInitialiser_GUI gui;return ez::route::emit(ez::route::report());}
        if(args.size()==1 && (args[0]=="rack-check" || args[0]=="rack-link-check")){
            ScopedJuceInitialiser_GUI gui;
            ez::Console c({},false);
            return (args[0]=="rack-check"?c.checkRackControls():c.checkRackLinkGains())?0:2;
        }
        if (args.size()==1 && args[0]=="label-check") {
            if (::ezs::refusesWithoutRedirect("label-check")) return 2;   // it builds a Console for the strip icon check
            ScopedJuceInitialiser_GUI gui;
            if (!ez::Console::checkLabels()) return 2;
            ez::Console c({},false);
            if (!c.checkStripIcons()) return 2;
            std::puts("PASS label-check: stable channel identity, generic defaults, saved labels, order and icons");
            return 0;
        }
        if(args.size()==2 && args[0]=="label-check"){
            auto bad=ez::ChannelLabels::checkFile(File(args[1]));
            if(bad.isNotEmpty()){std::fprintf(stderr,"label-check FAIL: %s\n",bad.toRawUTF8());return 2;}
            return 0;
        }
        if(args.size()==1 && args[0]=="dsp-tab-check"){ScopedJuceInitialiser_GUI gui;bool ok=false;{ez::Console c;ok=c.checkDspTab();}std::cout<<(ok?"PASS":"FAIL")<<" dsp-tab-check"<<std::endl;return ok?0:2;} // EZS-002, no engine
        if (args.size() >= 2 && args[0] == "dsp-set" && (args[1] == "status" || args[1] == "preview")) {
            args.remove(0);
            return ez::dspcontrol::command(args);
        }
        if (args.size() == 1 && args[0] == "channeleq-check") return ez::eqchecks::run();
        if (args.size() == 1 && (args[0] == "page-order-check" || args[0] == "mute-matrix-check")) {
            ScopedJuceInitialiser_GUI gui;
            ez::Console c({},false);
            return (args[0] == "page-order-check" ? c.checkPageOrder() : c.checkMuteMatrix()) ? 0 : 2;
        }
        if (args.size() == 1 && args[0] == "mute-check") return ez::mutecheck::run();   // B1, offline, no window, no device
        if (args.size() == 1 && args[0] == "source-audio-check") {
            ScopedJuceInitialiser_GUI gui;
            ez::Console c({},false);
            return c.checkSourceAudio() ? 0 : 2;
        }
        if (args.size() == 1 && args[0] == "profile-check") {
            ScopedJuceInitialiser_GUI gui;
            ez::Console c({},false);
            return c.checkProfile() ? 0 : 2;
        }
        if (args.size() == 1 && args[0] == "meter-check") return ez::meterchecks::run();
        if (args.size() == 1 && args[0] == "personal-mute-check") {   // B12, offline, no window, no device
            const bool ok = bj::checkPersonalOutputMute();
            std::cout << (ok ? "PASS" : "FAIL") << " personal-mute-check" << std::endl;
            return ok ? 0 : 2;
        }
        if (args.size() == 1 && args[0] == "sidetone-check") return ez::sidetonechecks::run();
        if(args.size()==1 && args[0]=="micchain-check")return ez::wirechecks::micChainCheck(); // W1, offline, no device
        if(args.size()==1 && args[0]=="dsp-control-check"){ScopedJuceInitialiser_GUI gui;bool ok=false;{ez::Console c;ok=c.checkDspControl();}std::cout<<(ok?"PASS":"FAIL")<<" dsp-control-check"<<std::endl;return ok?0:2;} // Job 12, no engine
        if(args.size()==2 && args[0]=="control-check"){
            ScopedJuceInitialiser_GUI gui;bool ok=false;
            {
                ez::Console c({},false);ok=c.checkControl(args[1]);
            }
            std::cout<<(ok?"PASS":"FAIL")<<" control-check "<<args[1]<<std::endl;return ok?0:2;
        }
        if(args.size()==1 && args[0]=="dsp-names-check"){ScopedJuceInitialiser_GUI gui;bool ok=false;{ez::Console c;ok=c.checkDspNames();}return ok?0:2;} // EZS-002, R12 names
        if (args.size()==1 && args[0]=="ui-render-check") {
            ScopedJuceInitialiser_GUI gui;
            {
                ez::Console framed({},false,false,true);
                if (!framed.checkPublicTitleTraces()) return 2;
            }
            ez::Console c({},false);
            if (!c.checkPublicTitleTraces()) return 2;
            return c.checkRenderCadence()?0:2;
        }
        if (args.size()==1 && args[0]=="ui-check"){ScopedJuceInitialiser_GUI gui;ez::Console c({},false);return c.checkRoutingControls()?0:2;}
        if (args.size()==1 && args[0]=="panel") return ez::openWindow();
        if (args.size()==2 && args[0]=="panel-png") return ez::snapshot(args[1]);
        return bj::mixerCommand(args);
    }
    if (!selfTest) return 2;
    JUCEApplicationBase::createInstance=&juce_CreateApplication;
    return JUCEApplicationBase::main(JUCE_MAIN_FUNCTION_ARGS);
}
