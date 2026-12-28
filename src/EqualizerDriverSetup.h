// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <thread>

#include "EZEdition.h"
// build.ps1 builds the helper first and writes its hash here. The app starts no other helper.
#if __has_include("../Project/EZBuildIdentity.h")
 #include "../Project/EZBuildIdentity.h"
#endif
#ifndef EZ_EQDRIVER_HELPER_SHA256
#error "EZ_EQDRIVER_HELPER_SHA256 is missing. Build the Public app with scripts/build.ps1: it builds the driver setup program first."
#endif

#include "EqualizerDriverFile.h"
#include "EqualizerDriverProbe.h"
#include "InstallPlace.h"

#include <shellapi.h>   // after the headers above: it needs windows.h

#pragma comment(lib, "shell32.lib")

// The install button of the Public equalizer. It runs driver\ezSound-eq-driver.exe with the Windows prompt, away
// from the window thread, and shows the result as one sentence. The program does every check and change.
namespace ez {

class EqualizerDriverSetup final : public juce::Component {
public:
    // Called on the window thread when the program ends or cannot start.
    std::function<void(const juce::String& sentence, bool installed)> onResult;

    // Runs the helper inside the caller's rule for the Windows default outputs.
    using Around = std::function<int(const std::function<int()>&)>;

    explicit EqualizerDriverSetup(Around around) : keepOutputs(std::move(around)) {
        install.setComponentID("equalizer-driver-install");
        install.onClick = [this] { start(); };
        help.setTooltip("https://www.fxsound.com");
        message.setJustificationType(juce::Justification::centredLeft);
        message.setMinimumHorizontalScale(0.6f);
        addAndMakeVisible(install);
        addAndMakeVisible(help);
        addChildComponent(message);
        showOffer();
    }

    void setTextColour(juce::Colour colour) {
        help.setColour(juce::HyperlinkButton::textColourId, colour);
        message.setColour(juce::Label::textColourId, colour);
    }

    // Reads the installed driver version. Needs no administrator rights and changes nothing.
    void readDriver() {
        std::vector<eqdriver::Device> found;
        if (!eqdriver::listDevices(found)) return;
        older = false;
        for (const auto& device : found)
            older = older || device.version < eqdriver::packagedVersion;
        showOffer();
    }
    bool updateOffered() const { return older; }
    // True when this window installed the driver, so an engine error from before is out of date.
    bool installedNow() const { return installed; }
    // The result of the last try, or the given text when there was none.
    juce::String statusText(const juce::String& fallback) const {
        return message.getText().isNotEmpty() ? message.getText() : fallback;
    }

    // Button and help link in one row. The result goes below when there is room for it.
    void resized() override {
        auto area = getLocalBounds();
        const bool roomBelow = area.getHeight() >= 52;
        auto row = roomBelow ? area.removeFromTop(30) : area;
        help.setBounds(row.removeFromRight(juce::jmin(104, row.getWidth() / 2)));
        row.removeFromRight(6);
        install.setBounds(row.removeFromLeft(juce::jmin(240, row.getWidth())));
        message.setBounds(area);
        message.setVisible(roomBelow);
    }

private:
    static std::atomic<bool>& running() {
        static std::atomic<bool> value{false};   // one Windows prompt for all windows
        return value;
    }

    void showOffer() {
        install.setButtonText(older ? "Update the FxSound driver" : "Install the FxSound driver");
        install.setTitle(install.getButtonText());
        install.setEnabled(!running());
    }

    void start() {
        const auto app = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
        const auto folder = place::programFiles();
        // Only the installed app starts only the installed helper with administrator rights.
        const std::wstring path = place::installedFile(
            app.getSiblingFile("driver").getChildFile("ezSound-eq-driver.exe").getFullPathName().toWideCharPointer(),
            folder, LR"(driver\ezSound-eq-driver.exe)");
        if (path.empty()
            || place::installedFile(app.getFullPathName().toWideCharPointer(), folder, L"ezSound.exe").empty()) {
            finish(juce::String(eqdriver::sentence(eqdriver::refusedNotInstalled)), false);
            return;
        }
        if (running().exchange(true)) return;
        install.setEnabled(false);
        message.setText("Answer the Windows prompt to continue.", juce::dontSendNotification);

        auto* peer = getPeer();
        const HWND window = peer != nullptr ? static_cast<HWND>(peer->getNativeHandle()) : nullptr;
        const juce::Component::SafePointer<EqualizerDriverSetup> safe(this);
        std::thread([safe, window, path, around = keepOutputs] {
            const int code = around([&] {
                return eqdriver::startVerified(path, EZ_EQDRIVER_HELPER_SHA256,
                    [window](const std::wstring& checked) { return runElevated(window, checked); });
            });
            running() = false;
            juce::MessageManager::callAsync([safe, code] {
                if (auto* self = safe.getComponent())
                    self->finish(juce::String(eqdriver::sentence(code)), eqdriver::succeeded(code));
            });
        }).detach();
    }

    // Waits for the program and returns its exit code. A "No" at the Windows prompt is "cancelled".
    static int runElevated(HWND window, const std::wstring& program) {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        SHELLEXECUTEINFOW run{};
        run.cbSize = sizeof(run);
        run.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        run.hwnd = window;
        run.lpVerb = L"runas";
        run.lpFile = program.c_str();
        run.lpParameters = L"install";
        run.nShow = SW_HIDE;
        int code = -1;
        if (!ShellExecuteExW(&run)) {
            if (GetLastError() == ERROR_CANCELLED) code = eqdriver::cancelled;
        } else if (run.hProcess != nullptr) {
            DWORD exit = 0;
            if (WaitForSingleObject(run.hProcess, INFINITE) == WAIT_OBJECT_0 && GetExitCodeProcess(run.hProcess, &exit))
                code = static_cast<int>(exit);
            CloseHandle(run.hProcess);
        }
        if (SUCCEEDED(com)) CoUninitialize();
        return code;
    }

    void finish(const juce::String& sentence, bool success) {
        installed = installed || success;
        message.setText(sentence, juce::dontSendNotification);
        message.setTooltip(sentence);
        readDriver();
        if (onResult) onResult(sentence, success);
    }

    const Around keepOutputs;
    juce::TextButton install;
    juce::HyperlinkButton help{"What is this?", juce::URL("https://www.fxsound.com")};
    juce::Label message;
    bool older = false, installed = false;
};

}
