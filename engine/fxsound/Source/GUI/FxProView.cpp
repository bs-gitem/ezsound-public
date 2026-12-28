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

#include <JuceHeader.h>
#include "FxProView.h"
#include "FxController.h"
#include "FxTheme.h"
#include "EZPresets.h"
#include "BJWorkspace.inc"
#include "BJSessionMixer.h"
#include <algorithm>

namespace {
void drawStudioFocus(Graphics& g, const Component& component)
{
    if (component.hasKeyboardFocus(false)) {
        g.setColour(Colour(ez::theme().focus));
        g.drawRoundedRectangle(component.getLocalBounds().toFloat().reduced(3.0f), 7.0f, 2.0f);
    }
}

String quickPresetModelName(const String& name)
{
    return EZPresets::fullName(EZPresets::quickProfile(name));
}
}

bool FxProView::StudioAnalyzer::keyPressed(const KeyPress& key)
{
    if (key != KeyPress::returnKey && key != KeyPress::spaceKey)
        return false;
    setMode((getMode() + 1) % modeCount);
    return true;
}

void FxProView::StudioAnalyzer::paintOverChildren(Graphics& g) { drawStudioFocus(g, *this); }
void FxProView::StudioCurve::paintOverChildren(Graphics& g) { drawStudioFocus(g, *this); }

FxProView::~FxProView(){delete mixerWindow.getComponent();dockPanels();}
void FxProView::dockPanels(){
    for (const auto& entry : studioPanels()) entry.second->dock();
}
std::vector<float> FxProView::readCurve(){
    auto& c=FxController::getInstance();std::vector<float> v;
    for(int i=0;i<c.getNumEqBands();++i)v.push_back(c.getEqBandBoostCut(i));
    return v;
}
void FxProView::writeCurve(const std::vector<float>& v){
    auto& c=FxController::getInstance();
    if(int(v.size())!=c.getNumEqBands())return;
    for(int i=0;i<int(v.size());++i)if(c.getEqBandBoostCut(i)!=v[i])c.setEqBandBoostCut(i,v[i]);
    equalizer_.update();curve.repaint();
}
void FxProView::rememberCurve(){previous=readCurve();undoButton.setEnabled(true);undoButton.setButtonText("Undo EQ");}
//==============================================================================
FxProView::FxProView() : tool_tip_(this)
{
	const char* names[] = {"Music","Movies","Dialogue","Night","Bass Boosted","EDM","Neutral","Rock & Metal","Hip-Hop & RnB","Pop","Acoustic & Folk","Jazz & Classical"};
    for (auto name : names) {
        auto* b = quick_presets_.add(new TextButton(name));
        b->setTitle(name);
        b->setMouseCursor(MouseCursor::PointingHandCursor);
        b->setTooltip("Apply " + String(name) + ". You can fine-tune it below and save your own copy.");
        b->onClick = [this, name]() { applyQuickPreset(name); };
        presets.add(*b,0,0,104,37);
    }
    for (const auto& entry : studioPanels()) addAndMakeVisible(*entry.second);
    presets.setExplicitFocusOrder(1);
    routing.setExplicitFocusOrder(2);
    analyzer.setExplicitFocusOrder(3);
    eq.setExplicitFocusOrder(4);
    fx.setExplicitFocusOrder(5);
    routing.add(preset_list_,2,2,250,36);
    endpoint_list_.setVisible(false);
    removeChildComponent(&endpoint_list_);
    routing.add(tv_mode_,560,3,267,34);
    routing.add(mixerButton,838,3,116,34);
    preset_list_.setTitle("Playback preset");
    mixerButton.onClick=[this] {
        if (mixerWindow) { mixerWindow->toFront(true); return; }
        DialogWindow::LaunchOptions options;
        options.dialogTitle="EZ Sound Mixer";
        options.dialogBackgroundColour=ez::ink();
        options.useNativeTitleBar=true;
        options.componentToCentreAround=this;
        options.content.setOwned(new BJSessionMixer());
        mixerWindow=options.launchAsync();
    };
    eq.add(viewButton,5,1,146,25);eq.add(undoButton,158,1,112,25);
    eq.add(compareButton,279,1,110,25);eq.add(flatButton,397,1,112,25);
    eq.add(equalizer_,0,31,776,257);eq.add(curve,0,31,776,257);
    curve.setDescription("Left and right select a band. Up and down adjust gain. Shift steps by 0.1 dB. Delete resets the band.");
    equalizer_.setVisible(false);undoButton.setEnabled(false);
    curve.checkpoint=[this]{rememberCurve();};
    equalizer_.onGainEdit=curve.checkpoint;
    viewButton.onClick=[this]{showingCurve=!showingCurve;curve.setVisible(showingCurve);equalizer_.setVisible(!showingCurve);equalizer_.update();viewButton.setButtonText(showingCurve?"Show faders":"Draw curve");curve.repaint();};
    flatButton.onClick=[this] {
        auto current=readCurve();
        if (std::none_of(current.begin(),current.end(),[](float gain){return gain!=0.f;})) return;
        rememberCurve();
        writeCurve(std::vector<float>(current.size(),0.f));
    };
    undoButton.onClick=[this]{auto now=readCurve();writeCurve(previous);previous=now;undoButton.setButtonText(undoButton.getButtonText()=="Redo EQ"?"Undo EQ":"Redo EQ");};
    compareButton.onClick=[this]{auto now=readCurve();if(reference.size()==now.size()){rememberCurve();writeCurve(reference);}reference=now;compareButton.setButtonText("Swap A / B");};
    analyzer.add(visualizer_,0,0,960,120);
    setupEffects();
    visualizer_.setTitle("Audio analyzer");
    visualizer_.setDescription("Choose a view in the Analyzer view selector, or press Enter or Space to cycle views.");
    visualizer_.setWantsKeyboardFocus(true);
    tv_mode_.setToggleState(true, dontSendNotification);
    tv_mode_.onClick = [this]() { if (tv_mode_.getToggleState()) {
        if (FxController::getInstance().getEffectValue(FxEffects::Surround) != 0) FxController::getInstance().setEffectValue(FxEffects::Surround, 0);
        if (FxController::getInstance().getEffectValue(FxEffects::Ambience) != 0) FxController::getInstance().setEffectValue(FxEffects::Ambience, 0);
        update();
    }};
    addAndMakeVisible(preset_hint_);
    preset_hint_.setFont(Font(13.0f));
    preset_hint_.setColour(Label::textColourId, ez::quiet());
    preset_hint_.setMinimumHorizontalScale(0.85f);
    preset_hint_.setText("", dontSendNotification);


	equalizer_.addMouseListener(this, true);

    auto& theme = dynamic_cast<LookAndFeel_V4&>(getLookAndFeel());

    tool_tip_.setColour(TooltipWindow::ColourIds::textColourId, theme.getCurrentColourScheme().getUIColour(LookAndFeel_V4::ColourScheme::defaultText));
    tool_tip_.setOpaque(false);

	setOpaque(false);
	setSize(WIDTH, HEIGHT + 20);
    layoutPanels();
    updatePowerControls();
}

// The order inside each panel. A panel calls this again for every new size, docked or popped out.
void FxProView::layoutPanels()
{
    // One row when it fits, else two. A longer name gets a wider button.
    presets.setLayout([this](juce::Rectangle<int> area) {
        const int rows = area.getWidth() >= 940 ? 1 : 2, perRow = quick_presets_.size() / rows, space = 6;
        const int height = jmin(38, (area.getHeight() - space * (rows - 1)) / rows);
        area = area.withSizeKeepingCentre(area.getWidth(), rows * height + (rows - 1) * space);
        for (int row = 0; row < rows; ++row) {
            auto line = area.removeFromTop(height);
            area.removeFromTop(space);
            int units = 0;
            for (int i = 0; i < perRow; ++i) units += quick_presets_[row * perRow + i]->getButtonText().length() + 5;
            const float unit = float(line.getWidth() - space * (perRow - 1)) / float(units);
            for (int i = 0; i < perRow; ++i) {
                auto* button = quick_presets_[row * perRow + i];
                button->setBounds(line.removeFromLeft(roundToInt(unit * float(button->getButtonText().length() + 5))));
                line.removeFromLeft(space);
            }
        }
    }, true);
    routing.setLayout([this](juce::Rectangle<int> area) {
        const float k = jmin(1.f, area.getWidth() / 657.f);
        auto row = area.withSizeKeepingCentre(area.getWidth(), jmin(36, area.getHeight()));
        const auto take = [&row, k](Component& c, int width) {
            c.setBounds(row.removeFromLeft(roundToInt(width * k)));
            row.removeFromLeft(roundToInt(8 * k));
        };
        mixerButton.setBounds(row.removeFromRight(roundToInt(116 * k)));
        take(preset_list_, 250);
        take(tv_mode_, 267);
    }, true);
    eq.setLayout([this](juce::Rectangle<int> area) {
        auto buttons = area.removeFromTop(31).withTrimmedBottom(4);
        const float k = jlimit(0.f, 1.f, (area.getWidth() - 21) / 480.f);
        for (auto pair : std::initializer_list<std::pair<TextButton*, int>>{
                 {&viewButton, 146}, {&undoButton, 112}, {&compareButton, 110}, {&flatButton, 112}}) {
            pair.first->setBounds(buttons.removeFromLeft(roundToInt(pair.second * k)));
            buttons.removeFromLeft(roundToInt(6 * k));
        }
        curve.setBounds(area);
        // The faders keep their designed size and are scaled into the same place.
        const float scale = jmin(area.getWidth() / 776.f, area.getHeight() / 257.f);
        equalizer_.setBounds(0, 0, 776, 257);
        equalizer_.setTransform(AffineTransform::scale(scale).translated(
            area.getX() + (area.getWidth() - 776.f * scale) * .5f, area.getY() + (area.getHeight() - 257.f * scale) * .5f));
    });
}

namespace {
constexpr FxEffects::EffectType effectTypes[]{
    FxEffects::Fidelity, FxEffects::Ambience, FxEffects::Surround, FxEffects::DynamicBoost, FxEffects::Bass
};
constexpr int bandCounts[]{5, 10, 15, 20, 31};
struct SettingControl {
    const char* text;
    double minimum, maximum, step;
    const char* unit;
    float (FxController::*read)();
    void (FxController::*write)(float);
    float initial;
};
constexpr SettingControl settings[]{
    {"Master Gain", -20, 20, 1, " dB", &FxController::getMasterGain, &FxController::setMasterGain, FxController::DEFAULT_MASTER_GAIN},
    {"Volume Leveling", 0, 4, .5, " dB", &FxController::getVolumeLeveling, &FxController::setVolumeLeveling, FxController::DEFAULT_VOLUME_LEVELING},
    {"Filter Q", 1, 3, .5, "x", &FxController::getFilterQ, &FxController::setFilterQ, FxController::DEFAULT_FILTER_Q},
    {"Balance", -20, 20, 1, " dB", &FxController::getBalance, &FxController::setBalance, FxController::DEFAULT_BALANCE},
};
}

void FxProView::setupEffects() {
    fx.add(effectsSide,0,0,0,0);
    fx.add(settingsSide,0,0,0,0);
    fx.setMinimumFloatSize(fxWidth + 24,fxHeight + 30);
    const auto configure=[](Component& column, Label& label, Slider& slider, const char* name,
                            double minimum, double maximum, double step, const char* suffix) {
        label.setText(name,dontSendNotification);
        label.setBorderSize(BorderSize<int>{});
        label.setAccessible(false);
        slider.setTitle(name);
        slider.setSliderStyle(Slider::LinearHorizontal);
        slider.setRange(minimum,maximum,step);
        slider.setTextValueSuffix(suffix);
        slider.setTextBoxStyle(Slider::TextBoxRight,false,62,22);
        column.addAndMakeVisible(label);
        column.addAndMakeVisible(slider);
    };
    constexpr const char* names[]{"Clarity","Ambience","Surround Sound","Dynamic Boost","Bass"};
    for (size_t i=0;i<effectSliders.size();++i) {
        auto& slider=effectSliders[i];
        configure(effectsSide,effectLabels[i],slider,names[i],0.,10.,.1,"");
        slider.onValueChange=[this,i] {
            FxController::getInstance().setEffectValue(effectTypes[i],float(effectSliders[i].getValue()));
        };
    }
    for (size_t i=0;i<settingSliders.size();++i) {
        auto& slider=settingSliders[i];
        const auto& spec=settings[i];
        configure(settingsSide,settingLabels[i],slider,spec.text,spec.minimum,spec.maximum,spec.step,spec.unit);
        slider.onValueChange=[this,i] {
            (FxController::getInstance().*settings[i].write)(float(settingSliders[i].getValue()));
        };
    }
    effectAmount.setText("Effect amount",dontSendNotification);
    effectAmount.setAccessible(false);
    effectsSide.addAndMakeVisible(effectAmount);
    settingSliders.back().setDescription("Negative values favor the left. Positive values favor the right.");
    bands.setTitle("Equalizer bands");
    for (const auto count:bandCounts) bands.addItem(String(count)+" Bands",count);
    bands.onChange=[this] {
        if (const auto count=bands.getSelectedId()) {
            FxController::getInstance().setNumEqBands(count);
            update();
        }
    };
    settingsSide.addAndMakeVisible(bands);
    restoreFxSettings.onClick=[this] {
        auto& controller=FxController::getInstance();
        controller.setNumEqBands(FxController::DEFAULT_NUM_EQ_BANDS);
        for (const auto& spec:settings) (controller.*spec.write)(spec.initial);
        update();
    };
    settingsSide.addAndMakeVisible(restoreFxSettings);
    fx.setLayout([this](juce::Rectangle<int> area) { layoutEffects(area); });
}

void FxProView::layoutEffects(juce::Rectangle<int> area) {
    area=area.reduced(4,2);
    constexpr int gap=12, pitch=41;
    effectsSide.setBounds(area.removeFromLeft((area.getWidth()-gap)/2));
    area.removeFromLeft(gap);
    settingsSide.setBounds(area);

    auto effects=effectsSide.getLocalBounds();
    auto options=settingsSide.getLocalBounds();
    effectAmount.setBounds(effects.removeFromTop(26));
    effects.removeFromTop(4);
    bands.setBounds(options.removeFromTop(26));
    options.removeFromTop(4);
    const auto layOutRows=[pitch](juce::Rectangle<int>& space, auto& labels, auto& sliders) {
        for (size_t i=0;i<sliders.size();++i) {
            auto row=space.removeFromTop(pitch);
            labels[i].setBounds(row.removeFromTop(17));
            sliders[i].setBounds(row.removeFromTop(23));
        }
    };
    layOutRows(effects,effectLabels,effectSliders);
    layOutRows(options,settingLabels,settingSliders);
    restoreFxSettings.setBounds(options.removeFromTop(27).withTrimmedTop(2));
}

void FxProView::updateEffects() {
    auto& controller=FxController::getInstance();
    for (size_t i=0;i<effectSliders.size();++i)
        effectSliders[i].setValue(controller.getEffectValue(effectTypes[i]),dontSendNotification);
    for (size_t i=0;i<settingSliders.size();++i)
        settingSliders[i].setValue((controller.*settings[i].read)(),dontSendNotification);
    bands.setSelectedId(controller.getNumEqBands(),dontSendNotification);
}

bool FxProView::checkEffectsLayout() const {
    const auto valid=[](const Component& parent) {
        const auto children=parent.getChildren();
        for (int i=0;i<children.size();++i) {
            auto* control=children[i];
            if (!control->isVisible() || control->getBounds().isEmpty() ||
                !parent.getLocalBounds().contains(control->getBounds())) return false;
            if (const auto* label=dynamic_cast<const Label*>(control))
                if (label->getFont().getStringWidth(label->getText())>label->getWidth()) return false;
            for (int j=i+1;j<children.size();++j)
                if (control->getBounds().intersects(children[j]->getBounds())) return false;
        }
        return true;
    };
    return effectsSide.isVisible() && settingsSide.isVisible() &&
        effectsSide.getY()==settingsSide.getY() &&
        effectsSide.getRight()<settingsSide.getX() &&
        effectsSide.getHeight()==settingsSide.getHeight() &&
        !effectsSide.getBounds().intersects(settingsSide.getBounds()) &&
        effectsSide.getParentComponent()!=nullptr && valid(*effectsSide.getParentComponent()) &&
        valid(effectsSide) && valid(settingsSide);
}

void FxProView::applyQuickPreset(const String& name)
{
    auto& controller = FxController::getInstance();
    controller.setPowerState(true);
    if (!controller.setPreset(quickPresetModelName(name))) {
        preset_hint_.setText("Preset unavailable. Check that the Factsoft folder is beside ezSound.exe.", dontSendNotification);
        return;
    }
    if (tv_mode_.getToggleState()) {
        if (controller.getEffectValue(FxEffects::Surround) != 0) controller.setEffectValue(FxEffects::Surround, 0);
        if (controller.getEffectValue(FxEffects::Ambience) != 0) controller.setEffectValue(FxEffects::Ambience, 0);
    }
    float gain = 0; String description;
    EZPresets::get(name, gain, description);
    if (FxModel::getModel().isPresetModified())
        description = "Using your saved adjustments.";
    preset_hint_.setText(name + " applied. " + description, dontSendNotification);
    update();
}

void FxProView::startVisualizer()
{
	visualizer_.start();
}

void FxProView::pauseVisualizer()
{
	visualizer_.pause();
}

void FxProView::update()
{
    updatePowerControls();
    const auto count=static_cast<size_t>(FxController::getInstance().getNumEqBands());
    if (previous.size()!=count) {
        previous.clear();
        undoButton.setEnabled(false);
        undoButton.setButtonText("Undo EQ");
    }
    if (reference.size()!=count) {
        reference.clear();
        compareButton.setButtonText("Store A");
    }
    auto& model = FxModel::getModel();
    const auto index = model.getSelectedPreset();
    const auto selected = index >= 0 && index < model.getPresetCount() ? model.getPreset(index).name : String();
    for (auto* button : quick_presets_)
        button->setToggleState(selected == quickPresetModelName(button->getButtonText()), dontSendNotification);

	updateEffects();
	equalizer_.update();

	visualizer_.calcGradient();

    curve.repaint();
	// -------------------------- Values always visible since version 2.0 (otherwise they do not appear on touch screens)
	equalizer_.showValues(true);
}

void FxProView::setLookAndFeel()
{
    for (auto* group : {&effectsSide, &settingsSide}) group->sendLookAndFeelChange();
}

void FxProView::setCompactMode(bool enabled)
{
    if (compactMode == enabled) return;
    compactMode=enabled;
    for (auto* panel : {&eq,&fx}) panel->setVisible(!enabled);
    resized();
}

void FxProView::setStudioViewportHeight(int height)
{
    if (studioViewportHeight == height) return;
    studioViewportHeight = height;
    resized();
}

bool FxProView::firstEffectsFit(juce::Rectangle<int> visible) const
{
    return eq.isVisible() && visible.contains(eq.getBounds()) &&
           visible.contains(getLocalArea(&effectSliders[0], effectSliders[0].getLocalBounds())) &&
           visible.contains(getLocalArea(&settingSliders[0], settingSliders[0].getLocalBounds()));
}

void FxProView::resized()
{
    auto bounds = getLocalBounds().reduced(12, 8);
    constexpr int gap = 10;
    routing.setBounds(bounds.removeFromTop(54));
    bounds.removeFromTop(gap);
    preset_hint_.setBounds(bounds.removeFromBottom(22));
    const int visibleHeight = studioViewportHeight > 0 ? studioViewportHeight : getHeight();
    const int presetsHeight = bounds.getWidth() - 193 >= 940 ? 56 : visibleHeight < 630 ? 80 : 98;
    if (compactMode) {
        presets.setBounds(bounds.removeFromBottom(presetsHeight));
        bounds.removeFromBottom(gap);
        analyzer.setBounds(bounds);
        return;
    }

    const bool narrow = bounds.getWidth() < 850;
    constexpr int narrowEqHeight = 206;
    const int minimumBelow = fxHeight + (narrow ? narrowEqHeight + gap : 0);
    const int analyzerHeight = jlimit(96, 360, roundToInt((visibleHeight - 470) * .62f) + 120);
    analyzer.setBounds(bounds.removeFromTop(jlimit(0,analyzerHeight,bounds.getHeight()-presetsHeight-2*gap-minimumBelow)));
    bounds.removeFromTop(gap);
    presets.setBounds(bounds.removeFromTop(presetsHeight));
    bounds.removeFromTop(gap);

    if (narrow) {
        eq.setBounds(bounds.removeFromTop(narrowEqHeight));
        bounds.removeFromTop(gap);
    }

    if (narrow) {
        fx.setBounds(bounds);
    } else {
        fx.setBounds(bounds.removeFromRight(jmax(fxWidth, (bounds.getWidth() - gap) / 2)));
        bounds.removeFromRight(gap);
        eq.setBounds(bounds);
    }
}
void FxProView::paint(Graphics& g){
    g.fillAll(ez::ink());
}
void FxProView::comboBoxChanged(ComboBox* combobox)
{
	FxView::comboBoxChanged(combobox);
}

void FxProView::updatePowerControls()
{
    const bool powered = FxModel::getModel().getPowerState();
    preset_list_.setEnabled(powered);
    effectsSide.setEnabled(powered);
    settingsSide.setEnabled(powered);
    eq.setEnabled(powered);
    visualizer_.setEnabled(powered);
}

void FxProView::modelChanged(FxModel::Event model_event)
{
	FxView::modelChanged(model_event);
    updatePowerControls();

	if (model_event == FxModel::Event::PresetSelected)
	{
        previous.clear();reference.clear();undoButton.setEnabled(false);undoButton.setButtonText("Undo EQ");compareButton.setButtonText("Store A");
		update();
	}
    if (model_event == FxModel::Event::OutputSelected) {
        auto device = FxModel::getModel().getSelectedOutput();
        preset_hint_.setText(String(device.deviceFriendlyName.c_str()) + " - " + String(device.deviceNumChannel) + " output channels reported by Windows.", dontSendNotification);
    }
}

void FxProView::mouseEnter(const MouseEvent& mouse_event)
{
	FxView::mouseEnter(mouse_event);
}

void FxProView::mouseExit(const MouseEvent& mouse_event)
{
	FxView::mouseEnter(mouse_event);
}
