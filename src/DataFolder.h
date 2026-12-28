// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <JuceHeader.h>
#include <cstdio>

// The ONE place that says where EZ Sound keeps its data. Every settings file, rule file, label file and the mixer view
// file hangs off dataFolder(). No other code reads userApplicationDataDirectory for EZ Sound data.
// EZSOUND_DATA_DIR redirects it, but only when the value is an absolute path. A relative path is ignored on purpose:
// it would depend on the working directory, so a test could write somewhere the author never chose.
namespace ezs {
inline juce::File redirectedDataFolder() {
    const auto redirect = juce::SystemStats::getEnvironmentVariable("EZSOUND_DATA_DIR", {});
    return redirect.isNotEmpty() && juce::File::isAbsolutePath(redirect) ? juce::File(redirect) : juce::File();
}
// True when EZSOUND_DATA_DIR names an absolute folder. Self-tests that write data refuse to run unless this is true.
inline bool dataFolderIsRedirected() { return redirectedDataFolder() != juce::File(); }
// The ONE refusal for a data-writing self-test with no absolute EZSOUND_DATA_DIR. main() calls it BEFORE any Console or
// FxController exists: FxController opens the real fxsound.log and settings file in its constructor, so a refusal made later
// has already touched the real folder. Prints the message and returns true when the run must stop (exit 2).
inline bool refusesWithoutRedirect(const juce::String& label) {
    if (dataFolderIsRedirected()) return false;
    std::fprintf(stderr, "FAIL %s: EZSOUND_DATA_DIR must be an absolute path to a test folder\n", label.toRawUTF8());
    return true;
}
// Every --mixer check that builds an ez::Console (directly or through openWindow). Console opens the real fxsound.log and
// settings file, so these modes refuse to run without an absolute EZSOUND_DATA_DIR. THE one list: a new Console-building
// mode is added here and nowhere else. tests/test_console_guard.py fails when Main.cpp builds a Console for a mode missing here.
inline const juce::StringArray& consoleCheckModes() {
    static const juce::StringArray modes{
        "theme-check", "hardware-ipc-console-check", "hardware-ipc-pagespeed-check", "hardware-ipc-close-stall-check", "hardware-ipc-close-retry-check",
        "rack-check", "rack-link-check", "startup-toggle-check", "switch-panel-check", "dsp-tab-check", "page-order-check",
        "mute-matrix-check", "source-audio-check", "profile-check", "dsp-control-check", "dsp-names-check", "control-check",
        "ui-render-check", "ui-check", "controller-ui-check", "controller-bench", "controller-observe", "controller-mutes",
        "panel", "panel-png", "equalizer-page-check"
    };
    return modes;
}
// The ONE gate for those modes: true when `mode` builds a Console and EZSOUND_DATA_DIR is missing or relative (main exits 2).
inline bool refusesConsoleCheck(const juce::String& mode) {
    return consoleCheckModes().contains(mode) && refusesWithoutRedirect(mode);
}
inline juce::File dataFolder() {
    return dataFolderIsRedirected()
        ? redirectedDataFolder()
        : juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("EZSound");
}
// The engine (status.json, Presets, AutoSave, fxsound.log, the settings file) keeps its data in a folder named "EZ Sound" (with a space),
// next to "EZSound". With a redirect it sits inside the redirect folder, so one temp folder holds everything.
inline juce::File engineDataFolder() {
    return dataFolderIsRedirected() ? redirectedDataFolder().getChildFile("EZ Sound")
                                    : juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("EZ Sound");
}
inline juce::File userPresetsFolder() { return engineDataFolder().getChildFile("Presets"); }
inline juce::File autoSaveFolder() { return engineDataFolder().getChildFile("AutoSave"); }
}
