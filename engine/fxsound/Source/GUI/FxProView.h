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

#pragma once

#include <JuceHeader.h>
#include "FxView.h"
#include "FxEqualizer.h"
#include "FxVisualizer.h"
#include "BJPanel.h"
#include "BJCurve.h"
#include "../EZEdition.h"

//==============================================================================
/*
*/
class FxProView  : public FxView
{
public:
    FxProView();
    ~FxProView() override;
    void dockPanels();
    bool checkEffectsLayout() const;
    void setStudioViewportHeight(int height);
    bool firstEffectsFit(juce::Rectangle<int> visible) const;
    void setCompactMode(bool enabled);
    var studioState();
    String studioAction(const String&,const String&,const var&);
    bool studioPreview(const File&,bool demo);

	void startVisualizer();
	void pauseVisualizer();

	void update();

    void setLookAndFeel();

private:
    class StudioAnalyzer final : public FxVisualizer {
    public:
        bool keyPressed(const KeyPress& key) override;
        void paintOverChildren(Graphics&) override;
    };

    class StudioCurve final : public BJCurve {
    public:
        void paintOverChildren(Graphics&) override;
        void focusGained(FocusChangeType) override { repaint(); }
        void focusLost(FocusChangeType) override { repaint(); }
    };

	static constexpr int WIDTH = 1040;
	static constexpr int HEIGHT = 691;
	static constexpr int PRESET_LIST_X = 40;
	static constexpr int OUTPUT_LIST_X = 530;
	static constexpr int LIST_Y = 232;
	static constexpr int AUDIO_X = 40;
	static constexpr int AUDIO_Y = 288;
	static constexpr int LIST_WIDTH = 470;
	static constexpr int LIST_HEIGHT = 40;

	void resized() override;
	void paint(Graphics& g) override;
	void comboBoxChanged(ComboBox* combobox) override;
	void modelChanged(FxModel::Event model_event) override;

	void mouseEnter(const MouseEvent& mouse_event) override;
	void mouseExit(const MouseEvent& mouse_event) override;

	OwnedArray<TextButton> quick_presets_;
    ToggleButton tv_mode_{"TV / real speakers: avoid virtual widening"};
    Label preset_hint_;
    BJPanel presets{"Listening presets",650,92};
    BJPanel routing{"Playback",960,42}, analyzer{"Analyzer",960,120};
    int studioViewportHeight = 0;
    BJPanel fx{"Effects",400,282,ez::ui::Channel::browser}, eq{"Equalizer",776,290,ez::ui::Channel::system};
    StudioCurve curve;
    TextButton viewButton{"Show faders"},undoButton{"Undo EQ"},compareButton{"Store A"},flatButton{"Flat EQ"};
    TextButton mixerButton{"Mixer"};
    Component::SafePointer<DialogWindow> mixerWindow;
    std::vector<float> previous,reference;
    bool showingCurve=true, compactMode=false;
    std::vector<float> readCurve();
    void writeCurve(const std::vector<float>&);
    void rememberCurve();
    void updatePowerControls();
    void applyQuickPreset(const String& name);
    auto studioPanels() {
        return std::array{
            std::pair<const char*, BJPanel*>{"presets", &presets},
            std::pair<const char*, BJPanel*>{"playback", &routing},
            std::pair<const char*, BJPanel*>{"analyzer", &analyzer},
            std::pair<const char*, BJPanel*>{"effects", &fx},
            std::pair<const char*, BJPanel*>{"equalizer", &eq}
        };
    }
    void layoutPanels();
    static constexpr int fxWidth = 400, fxHeight = 282;
    Component effectsSide{"Effect sliders"}, settingsSide{"Effect settings"};
    std::array<Slider,5> effectSliders;
    std::array<Label,5> effectLabels;
    std::array<Slider,4> settingSliders;
    std::array<Label,4> settingLabels;
    Label effectAmount;
    ComboBox bands;
    TextButton restoreFxSettings{"Restore defaults"};
    void setupEffects();
    void layoutEffects(juce::Rectangle<int>);
    void updateEffects();
	FxEqualizer equalizer_;
    TooltipWindow tool_tip_;
    StudioAnalyzer visualizer_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FxProView)
};
