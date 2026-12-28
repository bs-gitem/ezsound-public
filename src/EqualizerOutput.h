// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <JuceHeader.h>
#include <functional>
#include <iostream>
#include <vector>
#include "DevicePicker.h"
#include "EZAccessibleCombo.h"

// The playback output of the Public equalizer. Lists, refuses and saves through devices::Picker; it never picks
// a device for the user and never changes a Windows default device.
namespace ez {

class EqualizerOutput final : public juce::Component {
public:
    // Set while the engine runs: applies and saves the choice at once. Empty text = done.
    std::function<juce::String(const juce::String&)> applyLive;
    // Called after a user choice with the error, or empty text.
    std::function<void(const juce::String&)> onResult;

    explicit EqualizerOutput(devices::Store& s) : store(s), picker(s) {
        box.setName("Equalizer output");
        box.setTitle("Equalizer output");
        box.setTooltip("Choose the speakers or headphones that play the equalizer sound");
        box.setTextWhenNothingSelected("Choose output");
        box.setTextWhenNoChoicesAvailable("No output connected");
        box.onChange = [this] { choose(); };
        addAndMakeVisible(box);
    }
    juce::ComboBox& comboBox() { return box; }
    int noteWriteCount() const { return noteWrites; }   // for the self-test

    // Rebuilds only when the list changed, and never under an open popup.
    void refresh() {
        if (box.isPopupActive()) return;
        auto now = picker.outputs();
        // List only what Windows reports as active. The Store keeps every endpoint for refusal() below.
        now.erase(std::remove_if(now.begin(), now.end(), [](const devices::Device& d) { return !d.active; }), now.end());
        juce::String key;
        for (const auto& d : now)
            key << d.id << '|' << d.name << '|' << devices::outputRefusal(d) << '\n';
        if (key != shownKey) {
            shownKey = key;
            shown = std::move(now);
            box.clear(juce::dontSendNotification);
            for (size_t i = 0; i < shown.size(); ++i) {
                const int item = int(i) + 1;
                const bool refused = devices::outputRefusal(shown[i]).isNotEmpty();
                auto text = shown[i].name;
                if (refused) text << "  (blocked)";
                box.addItem(text, item);
                if (refused) box.setItemEnabled(item, false);
            }
        }
        showStored();
    }
    // Empty text when the stored output can be used, else the reason it cannot.
    juce::String refusal() const {
        const auto id = store.storedOutput();
        if (id.isEmpty()) return endpoint::refusalText(L"", nullptr);
        for (const auto& d : store.outputs())
            if (d.id == id) return devices::outputRefusal(d);
        return endpoint::refusalText(id.toWideCharPointer(), nullptr);
    }
    void resized() override { box.setBounds(getLocalBounds()); }

private:
    void showStored() {
        const auto stored = store.storedOutput();
        int pick = 0;
        for (size_t i = 0; i < shown.size(); ++i)
            if (shown[i].id == stored) pick = int(i) + 1;
        // Say it in the box, so it does not read as a fresh choice. The saved id is not changed.
        const bool anyUsable = std::any_of(shown.begin(), shown.end(),
                                           [](const devices::Device& d) { return devices::outputRefusal(d).isEmpty(); });
        const juce::String note = pick != 0 ? "" : stored.isNotEmpty() ? "Saved output not connected"
                                                 : anyUsable ? "" : "No output connected";
        if (note.isEmpty()) box.setSelectedId(pick, juce::dontSendNotification);
        else if (box.getSelectedId() != 0 || box.getText() != note) {   // not again at each page scan
            ++noteWrites;
            box.setText(note, juce::dontSendNotification);
        }
    }
    void choose() {
        const int i = box.getSelectedId() - 1;
        if (i < 0 || i >= int(shown.size())) return;
        const auto id = shown[size_t(i)].id;
        const auto error = applyLive ? applyLive(id) : picker.selectOutput(id);
        showStored();
        if (onResult) onResult(error);
    }

    devices::Store& store;
    devices::Picker picker;
    NamedComboBox box;
    std::vector<devices::Device> shown;
    juce::String shownKey;
    int noteWrites = 0;
};

// Offline proof with a fake store. Returns 0 when every check passes, else 2.
inline int equalizerOutputCheck() {
    int bad = 0;
    auto expect = [&](bool ok, const char* what) {
        if (!ok) { std::cerr << "output-check FAIL: " << what << std::endl; bad = 1; }
    };
    devices::FakeStore s;
    s.outs = {{"tv", "Living Room TV", true, false, true},
              {"fx", "FxSound Speakers (FxSound Audio Enhancer)", true, true, true},
              {"desk", "Desk Speakers", true, false, true}};
    EqualizerOutput control(s);
    auto& box = control.comboBox();
    control.refresh();
    expect(control.refusal() == "Choose a playback output in EZ Sound." && s.saves.isEmpty(),
           "no saved output does not ask for one");
    box.setSelectedId(1, juce::sendNotificationSync);
    expect(s.output == "tv" && s.saves.size() == 1 && control.refusal().isEmpty(), "the chosen output was not saved");

    s.output = "tv";
    s.saves.clear();
    control.refresh();
    expect(!box.isItemEnabled(2), "the loop output is not disabled");
    box.setItemEnabled(2, true);
    box.setSelectedId(2, juce::sendNotificationSync);
    expect(s.saves.isEmpty() && box.getSelectedId() == 1, "a loop choice was saved or stayed selected");

    s.output = "fx";
    expect(control.refusal() == "The selected output returns audio to the EZ Sound input.",
           "a saved loop output has no refusal text");
    s.output = "gone";
    expect(control.refusal() == "The selected playback output is missing.", "a saved missing output has no refusal text");

    juce::String live;
    control.applyLive = [&](const juce::String& id) { live = id; return juce::String(); };
    box.setSelectedId(3, juce::sendNotificationSync);
    expect(live == "desk" && s.saves.isEmpty(), "the running engine did not get the choice");

    // Only active outputs are listed. A saved output that is not active is named in words and never replaced.
    control.applyLive = nullptr;
    const auto listed = [&box] {
        juce::StringArray names;
        for (int i = 0; i < box.getNumItems(); ++i) names.add(box.getItemText(i));
        return names.joinIntoString("|");
    };
    const juce::String loop = "FxSound Speakers (FxSound Audio Enhancer)  (blocked)";
    s.outs = {{"tv", "Living Room TV", true, false, true},
              {"fx", "FxSound Speakers (FxSound Audio Enhancer)", true, true, true},
              {"old", "Old Headset", false, false, true},
              {"desk", "Desk Speakers", true, false, true}};
    s.output = "tv";
    control.refresh();
    expect(listed() == "Living Room TV|" + loop + "|Desk Speakers", "an output that is not active is listed");
    s.outs[0].active = false;
    control.refresh();
    expect(listed() == loop + "|Desk Speakers", "the list kept a disconnected output");
    expect(!box.isItemEnabled(1), "the active loop output is not listed as blocked");
    expect(box.getSelectedId() == 0 && box.getText() == "Saved output not connected",
           "the box does not say that the saved output is not connected");
    expect(s.output == "tv" && s.saves.isEmpty() && control.refusal() == "The selected playback output is inactive.",
           "a disconnected saved output was replaced or has no reason");
    const int written = control.noteWriteCount();
    control.refresh();
    expect(control.noteWriteCount() == written && box.getText() == "Saved output not connected",
           "a refresh wrote the same message into the box again");
    s.output.clear();
    control.refresh();
    expect(box.getSelectedId() == 0 && box.getText().isEmpty(), "the old message stayed with no saved output");
    s.output = "tv";
    control.refresh();
    expect(box.getText() == "Saved output not connected", "the message did not come back");
    s.outs[0].active = true;
    control.refresh();
    expect(listed() == "Living Room TV|" + loop + "|Desk Speakers" && box.getSelectedId() == 1 &&
           box.getText() == "Living Room TV" && s.saves.isEmpty(), "the returned saved output is not used again");
    for (auto& d : s.outs) d.active = false;
    control.refresh();
    expect(box.getNumItems() == 0 && box.getText() == "Saved output not connected" && s.output == "tv",
           "no active output hides the saved choice");
    s.output.clear();
    control.refresh();
    expect(box.getSelectedId() == 0 && box.getText() == "No output connected" && s.saves.isEmpty(),
           "no active output has no plain empty state");
    s.outs[1].active = true;
    control.refresh();
    expect(listed() == loop && box.getText() == "No output connected",
           "a loop output alone reads as a usable output");

    if (!bad) std::cout << "PASS output-check: saved choice, loop refusal, saved-id refusals, live apply and active-only list" << std::endl;
    return bad ? 2 : 0;
}

} // namespace ez
