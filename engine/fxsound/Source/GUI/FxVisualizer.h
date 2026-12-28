/*
FxSound
Copyright (C) 2025  FxSound LLC

Contributors:
    www.theremino.com (2025)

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

#pragma once

#include <JuceHeader.h>

//==============================================================================
/*
*/
#include <array>
#include "BJAnalyzerFrame.h"
#include "../ui/Tokens.h"
class FxVisualizer : public Component, private Timer {
public:
    FxVisualizer();
    void start(),pause(),reset(),calcGradient();
    static constexpr int modeCount=12;
    static const char* modeKey(int index);
    void setMode(int next);
    Image demoFrame();
    // Test fixture only: draws the demo signal in one view and stops reading audio. False for an unknown key.
    bool holdFixtureView(const String& key);
    static int checkModes(const File& captures={});
    int getMode()const{return mode;}
private:
    static constexpr int WIDTH=960,HEIGHT=120,popOutRoom=77;
    std::array<float,31> values{},peaks{};
    std::array<std::array<float,31>,40> trail{};
    ComboBox modePicker;
    BJAnalyzerFrame frame{};
    bool reducedMotion = false;
    bool animated = false;
    bool held = false;
    void loadDemo();
    double nextMotionPoll = 0;
    // The still art: card, well, guides and labels, drawn again only for a new size, screen scale, theme or view.
    // Starts with real colours: loadTokens reloads only for another id or own colour, and a default Tokens already says Classic.
    ez::ui::Tokens tokens=ez::ui::Tokens::shell();
    std::array<uint32,6> shownColours{};  // the own colours that `tokens` was built with
    void loadTokens();
    Image still;
    String stillKey;
    int unchangedRows=40;
    int frameRate() const;
    // Takes one reading. True when the picture changes, so silence after the decay draws nothing.
    bool advance(const std::array<float,31>& bands,const BJAnalyzerFrame& next);
    bool usesHistory() const;
    bool idle() const;
    void applyTheme();
    void timerCallback() override;
    juce::Rectangle<float> plotArea() const;
    void paintStill(Graphics&) const;
    void paintSignal(Graphics&,juce::Rectangle<float> plot) const;
    void applyMotionPreference(bool enabled);
    void readMotionPreference();
    int head=0;
    int mode=2;
    void paint(Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;
    bool docked() const;   // inside its panel, whose Pop out button sits on the header row
    void enablementChanged() override;
    void lookAndFeelChanged() override;
    void mouseDown(const MouseEvent&) override;
};
