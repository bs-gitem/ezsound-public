#pragma once
#include "EZEdition.h"
#include <JuceHeader.h>
#include "GUI/FxController.h"
#include "GUI/FxProView.h"
#include "GUI/FxTheme.h"
#include "AudioPassthru.h"
#include "EngineGuard.h"
#include <objbase.h>
#include "EZStyle.h"
#include "PlaybackProfile.h"
#include "ui/Backdrop.h"
#include "ezroute/WindowsRoute.h"
#include "GUI/BJSessionMixer.h"
#include "EqualizerDriverSetup.h"
#include "EqualizerDefaultWindows.h"
#include "EqualizerOutput.h"

namespace ez {
inline std::unique_ptr<ownaudio::Route> makeOwnAudioRoute() {
    auto& controller = FxController::getInstance();
    return std::make_unique<ownaudio::Route>(ownaudio::trialSilencing,
        ownaudio::windowsPlatform(controller.relayGate()), ownaudio::startupWaitingRestores());
}

// EZS-002: the BJSound DSP studio as a tab of the EZ Sound window. One process.
// The view is built on the first open of the tab, with the audio engine OFF (model only).
// The engine starts only when DSP power is turned on (startDspEngine). Power off keeps the
// engine loaded and bypassed, the same as BJSound. The mixer does not depend on the engine.
class DspStudioTab final : public Component, private Timer {
    // The studio widgets cast their look-and-feel to FxTheme. A component that has no parent yet
    // gets the default look-and-feel, so FxTheme is the default only while the view is built
    // and while the engine starts (its error windows also cast the default).
    struct ScopedDefaultLook {
        LookAndFeel* previous;
        explicit ScopedDefaultLook(LookAndFeel& next) : previous(&LookAndFeel::getDefaultLookAndFeel()) { LookAndFeel::setDefaultLookAndFeel(&next); }
        ~ScopedDefaultLook() { LookAndFeel::setDefaultLookAndFeel(previous); }
    };
    static Colour studioTextOn(Colour background)
    {
        const auto text = pale();
        if (ui::contrastRatio(text, background) >= 4.5) return text;
        return ui::textOn(background, ez::themedTokens());
    }
    class StudioTheme final : public FxTheme {
        struct Typography final : Style { using Style::hoverAmount; } typography;   // fonts and eased hover

        static void knob(Graphics& g, Point<float> at, float radius, Colour edge, const ui::Tokens& tokens, Slider& slider)
        {
            const auto box = juce::Rectangle<float>(radius * 2.f, radius * 2.f).withCentre(at);
            ui::paintDisc(g, box.expanded(1.5f), edge, tokens);
            ui::paintDisc(g, box, slider.isEnabled() ? tokens.textMain : tokens.well, tokens);
            if (slider.hasKeyboardFocus(true) || slider.getThumbBeingDragged() >= 0)
                ui::paintFocusRing(g, box.expanded(2.f), radius + 2.f, tokens);
        }
        // Sliders side by side take turns: the first in one channel colour, the next in the other.
        static Colour sliderColour(const ui::Tokens& tokens, Slider& slider)
        {
            if (!slider.isEnabled()) return tokens.textDisabled;
            int before = 0;
            if (slider.isHorizontal())
                if (auto* parent = slider.getParentComponent())
                    for (auto* child : parent->getChildren()) {
                        if (child == &slider) break;
                        if (dynamic_cast<Slider*>(child) != nullptr) ++before;
                    }
            return tokens.channel(before % 2 == 0 ? ui::Channel::system : ui::Channel::browser).line;
        }
    public:
        StudioTheme() { applyTokens(); }
        Font textFont(float size) const { return typography.font(size); }
        Font getTextButtonFont(TextButton&,int) override { return textFont(16.f); }
        Font getComboBoxFont(ComboBox&) override { return textFont(16.f); }
        Font getLabelFont(Label& label) override { return textFont(label.getFont().getHeight()); }
        void applyTokens()
        {
            typography.applyTheme();
            // FxSound's own colours are dark in every look. Take boxes, menus and labels from the current tokens.
            const auto tokens=ez::themedTokens();
            setColourScheme({tokens.window,tokens.panel,tokens.panel,tokens.edge,tokens.textMain,tokens.well,
                             tokens.textMain,tokens.raised,tokens.textMain});   // this resets every colour, so it comes first
            setColour(ComboBox::backgroundColourId,tokens.well);
            setColour(ComboBox::outlineColourId,tokens.edge);
            setColour(ComboBox::focusedOutlineColourId,tokens.focus);
            setColour(ComboBox::textColourId,tokens.textMain);
            setColour(ComboBox::arrowColourId,tokens.textDim);
            setColour(TextButton::buttonColourId, well());
            setColour(TextButton::buttonOnColourId, panel().interpolatedWith(violet(),.30f));
            setColour(TextButton::textColourOffId, studioTextOn(well()));
            setColour(TextButton::textColourOnId, studioTextOn(panel().interpolatedWith(violet(), .30f)));
            setColour(ScrollBar::thumbColourId, controlLine());
        }

        // FxTheme draws the arrow from a fixed picture; draw it in the token colour.
        void drawComboBox(Graphics& g,int width,int height,bool,int,int,int,int,ComboBox& box) override
        {
            const auto area=juce::Rectangle<int>(width,height).toFloat().reduced(.5f);
            const float corner=float(height)*.2f;
            g.setColour(box.findColour(ComboBox::backgroundColourId));
            g.fillRoundedRectangle(area,corner);
            g.setColour(box.findColour(box.hasKeyboardFocus(true) ? ComboBox::focusedOutlineColourId
                                                                  : ComboBox::outlineColourId));
            g.drawRoundedRectangle(area,corner,1.f);
            const Point<float> at(float(width-(width<=150 ? 18 : 26)),float(height)*.5f);
            Path arrow;
            arrow.startNewSubPath(at.x-5.f,at.y-2.5f);
            arrow.lineTo(at.x,at.y+2.5f);
            arrow.lineTo(at.x+5.f,at.y-2.5f);
            g.setColour(box.findColour(ComboBox::arrowColourId).withMultipliedAlpha(box.isEnabled() ? 1.f : .5f));
            g.strokePath(arrow,PathStrokeType(1.6f));
        }

        void drawComboBoxTextWhenNothingSelected(Graphics& g, ComboBox& box, Label& label) override
        {
            g.setColour(ui::comboBoxHintColour(ez::themedTokens(), box.isEnabled()));
            const auto font = label.getLookAndFeel().getLabelFont(label);
            g.setFont(font);
            const auto textArea = getLabelBorderSize(label).subtractedFrom(label.getLocalBounds().withX(10));
            g.drawFittedText(box.getTextWhenNothingSelected(), textArea, label.getJustificationType(),
                             jmax(1, int(float(textArea.getHeight()) / font.getHeight())),
                             label.getMinimumHorizontalScale());
        }

        void drawRotarySlider(Graphics& g,int x,int y,int w,int h,float value,float start,
                              float end,Slider& slider) override
        {
            const auto tokens=ez::themedTokens();
            const Point<float> centre(float(x)+float(w)*.5f,float(y)+float(h)*.5f);
            const float radius=float(jmin(w,h))*.5f-4.5f, angle=start+value*(end-start);
            const auto arc=[&](float to,Colour colour) {
                Path path;
                path.addCentredArc(centre.x,centre.y,radius,radius,0.f,start,to,true);
                g.setColour(colour);
                g.strokePath(path,PathStrokeType(5.f,PathStrokeType::curved,PathStrokeType::rounded));
            };
            const auto colour=sliderColour(tokens,slider);
            arc(end,tokens.edge);
            arc(angle,colour);
            knob(g,centre.getPointOnCircumference(radius,angle),float(getSliderThumbRadius(slider)),colour,tokens,slider);
            drawDialRunner(g,centre,radius,angle,value,mint(),slider);
        }

        void drawLinearSlider(Graphics& g,int x,int y,int w,int h,float pos,float minPos,float maxPos,
                              const Slider::SliderStyle style,Slider& slider) override
        {
            if (style != Slider::LinearHorizontal && style != Slider::LinearVertical) {
                FxTheme::drawLinearSlider(g,x,y,w,h,pos,minPos,maxPos,style,slider);
                return;
            }
            const auto tokens=ez::themedTokens();
            const bool vertical=style==Slider::LinearVertical;
            const auto area=juce::Rectangle<int>(x,y,w,h).toFloat();
            const auto track=vertical ? area.withSizeKeepingCentre(4.f,area.getHeight())
                                      : area.withSizeKeepingCentre(area.getWidth(),4.f);
            const auto colour=sliderColour(tokens,slider);
            ui::fillRound(g,track,2.f,tokens.well);
            ui::strokeRound(g,track,2.f,tokens.edge,1.f);
            // A vertical fader is a gain: it fills from the middle (0) to the knob.
            const auto middle=track.getCentreY();
            ui::fillRound(g,vertical ? track.withTop(jmin(pos,middle)).withBottom(jmax(pos,middle))
                                     : track.withRight(pos),2.f,colour);
            knob(g,vertical ? Point<float>(track.getCentreX(),pos) : Point<float>(pos,track.getCentreY()),
                 float(getSliderThumbRadius(slider)),colour,tokens,slider);
        }

        void drawButtonText(Graphics& g,TextButton& button,bool highlighted,bool down) override
        {
            const Graphics::ScopedSaveState save(g);
            if (down) g.addTransform(AffineTransform::translation(0.f,1.f));
            FxTheme::drawButtonText(g,button,highlighted,down);
        }

        void drawButtonBackground(Graphics& g, Button& button, const Colour& background,
                                  bool highlighted, bool down) override
        {
            const auto area = button.getLocalBounds().toFloat().reduced(2.0f).translated(0.f, down ? 1.f : 0.f);
            const float hover = controlMotion ? typography.hoverAmount(button, highlighted) : (highlighted ? 1.f : 0.f);
            const bool focused = button.hasKeyboardFocus(false);
            auto fill = background;
            if (down) fill = fill.brighter(0.32f);
            else fill = fill.brighter(0.16f * hover);
            if (!button.isEnabled()) fill = fill.interpolatedWith(ink(), 0.6f);
            const bool selected = button.getToggleState();
            // Selected differs by edge width too, not by colour alone.
            const auto edge = selected ? mint() : controlLine();
            if (liquidGlass) glassSurface(g,area,fill,edge,controlRadius(),button.isEnabled());
            else ui::paintCutPanel(g,area,8.f,fill,edge,selected ? 2.f : 1.f);
            if (focused) focusRing(g,button,button.getLocalBounds().toFloat());
        }
    };
    StudioTheme theme;
    Label title;
    TextButton power{"DSP power: OFF"}, fullscreen{"Full screen"};
    class FavoriteButton final : public TextButton {
    public:
        FavoriteButton() : TextButton("Favorite") {}
    private:
        void paintButton(Graphics& graphics,bool hovered,bool down) override {
            auto& look=getLookAndFeel();
            const auto colour=findColour(getToggleState()?buttonOnColourId:buttonColourId);
            look.drawButtonBackground(graphics,*this,colour,hovered,down);
            if (down) graphics.addTransform(AffineTransform::translation(0.f,1.f));
            auto label=getLocalBounds().reduced(9,1);
            const auto icon=label.removeFromLeft(18).toFloat().withSizeKeepingCentre(14.f,14.f);
            Path heart;
            heart.startNewSubPath(7.f,13.f);
            heart.cubicTo(5.f,11.f,0.f,7.f,0.f,4.f);
            heart.cubicTo(0.f,.5f,4.f,-.4f,7.f,2.8f);
            heart.cubicTo(10.f,-.4f,14.f,.5f,14.f,4.f);
            heart.cubicTo(14.f,7.f,9.f,11.f,7.f,13.f);
            heart.closeSubPath();
            heart.applyTransform(AffineTransform::translation(icon.getX(),icon.getY()));
            graphics.setColour(isEnabled() ? amber() : quiet());
            if (getToggleState()) graphics.fillPath(heart);
            else graphics.strokePath(heart,PathStrokeType(1.35f));
            graphics.setColour(isEnabled() ? findColour(getToggleState() ? textColourOnId : textColourOffId) : quiet());
            graphics.setFont(look.getTextButtonFont(*this,getHeight()));
            graphics.drawFittedText(getButtonText(),label.withTrimmedLeft(3),Justification::centred,1);
        }
    } favorite;
    TextButton menu{"Studio menu"}, compact{"Compact view"};
    const File favoritesFile;
    const bool allowLivePlayback;
    StringArray favoritePresets;
    bool compactMode=false;
    Label status;
    // The own audio route (test) is not finished. Only the Personal edition offers or starts it.
    static constexpr bool ownRouteOffered = EZ_PERSONAL != 0;
    TextButton ownAudioSwitch{"Own audio route (test)"};
    Label ownAudioStatus;
    std::unique_ptr<ownaudio::Route>* const appOwnAudio;
    ownaudio::Route* ownAudio() const { return appOwnAudio ? appOwnAudio->get() : nullptr; }
    bool ownPower = true;
    bool ownControls = false;

    bool ownAudioRequested() const { return ownAudioSwitch.getToggleState(); }
    bool ownRouteShown() const { return ownRouteOffered && allowLivePlayback; }

    void startOwnAudio() {
        const auto requested = ownAudioRequested();
        if (!requested) return;
        auto& controller = FxController::getInstance();
        controller.relayGate().setOwnRouteRequested(true);
        if (!*appOwnAudio) *appOwnAudio = makeOwnAudioRoute();
        auto* ownAudio = this->ownAudio();
        if (controller.hasEngine() || engine::otherProcessorRunning()) {
            ownAudio->start({}, requested, true);
            return;
        }
        if constexpr (ownaudio::trialSilencing == ownaudio::Silence::none) {
            ownAudio->start({});
            return;
        }
        ensureView();
        auto settings = controller.relaySettings();
        settings.power = ownPower;
        ownAudio->start(settings);
    }

    void stopOwnAudio() {
        if (auto* route = ownAudio()) {
            route->stop();
            const auto state = route->state();
            if (state.phase != ownaudio::Phase::failed && !state.waitingRestores)
                appOwnAudio->reset();
        }
        FxController::getInstance().relayGate().setOwnRouteRequested(false);
    }

    void refreshOwnAudio() {
        auto* ownAudio = this->ownAudio();
        auto current = ownAudio ? ownAudio->state() : ownaudio::State{};
        const auto recovery = ownaudio::recoveryProblem();
        if (!recovery.empty() && current.phase != ownaudio::Phase::active) {
            current.phase = ownaudio::Phase::failed;
            current.reason = recovery;
        }
        const bool controls = current.phase == ownaudio::Phase::active;
        if (controls != ownControls) {
            FxController::getInstance().setOwnRouteControls(controls, ownPower);
            ownControls = controls;
        }
        if (ownControls) ownPower = FxModel::getModel().getPowerState();
        if (ownAudio && (current.phase == ownaudio::Phase::starting ||
                         current.phase == ownaudio::Phase::active)) {
            auto settings = FxController::getInstance().relaySettings();
            settings.power = ownPower;
            ownAudio->publish(settings);
        }
        String detail = String("test, unproven · ") + ownaudio::phaseName(current.phase);
        if (!current.reason.empty()) detail += " · " + String(current.reason);
        if (current.phase == ownaudio::Phase::starting || current.phase == ownaudio::Phase::active || current.skipped)
            detail += " · " + String(current.captured) + " captured, " + String(current.skipped) +
                      " above the eight-app limit";
        if (current.waitingRestores)
            detail += " · session restores waiting: " + String(static_cast<int>(current.waitingRestores));
        if (current.skipped) detail += " " + String(current.admissionRule);
        ownAudioStatus.setText(detail, dontSendNotification);
        ownAudioStatus.setTooltip(detail);
    }

    bool ownAudioOwnsPower() const {
        return ownAudioRequested() && ownAudio() && ownaudio::routeOwnsPower(ownAudio()->state().phase);
    }

    bool ownAudioRunning() const {
        return ownAudio() && ownAudio()->state().phase == ownaudio::Phase::active;
    }
    bool showEqualizerOutput() const {
        return (!installFxSound.isVisible() || installFxSound.updateOffered()) && (!ownAudioOwnsPower() || engine != nullptr);
    }

    static constexpr const char* closeFxSoundMessage = "Close FxSound first, then press Power again.";
    EqualizerDriverSetup installFxSound{eqdefault::keepOutputsAroundInstall};
    devices::WindowsStore outputStore;
    EqualizerOutput equalizerOutput{outputStore};
    String outputProblem;           // why the saved output cannot be used; read at each output scan
    uint32 lastOutputScan = 0;
    Viewport scroller;
    std::unique_ptr<FxProView> view;
    std::unique_ptr<AudioPassthru> engine;
    bool comStarted = false, processing = false;
    String note;
    bool restartWithShape=false;

    void applyStudioLabelColours() {
        if (view == nullptr) return;
        // Direct labels, including the preset hint, sit on the studio window fill.
        for (auto* child : view->getChildren())
            if (auto* label = dynamic_cast<Label*>(child))
                label->setColour(Label::textColourId, studioTextOn(ink()));
    }
    // An FxComboBox keeps the text colour of the look it was built with. Drop it so the new look applies.
    static void useThemeBoxText(Component& parent) {
        if (dynamic_cast<FxComboBox*>(&parent) != nullptr) parent.removeColour(ComboBox::textColourId);
        for (auto* child : parent.getChildren()) useThemeBoxText(*child);
    }
    void applyPlaybackShape(const var& data) {
        auto& controller=FxController::getInstance();
        const auto eq=data["equalizer"];
        controller.setNumEqBands(int(eq["num_bands"]));
        controller.setMasterGain(float(eq["master_gain"]));
        controller.setBalance(float(eq["balance"]));
        controller.setFilterQ(float(eq["filter_q"]));
        controller.setVolumeLeveling(float(eq["volume_leveling"]));
        for (int index=0;index<controller.getNumEqBands();++index) {
            const auto band=eq["bands"][index];
            float minimum=0.f,maximum=0.f;
            controller.getEqBandFrequencyRange(index,&minimum,&maximum);
            controller.setEqBandFrequency(index,jlimit(minimum,maximum,float(band["frequency"])));
            controller.setEqBandBoostCut(index,float(band["gain"]));
        }
        for (const auto* effectName:playbackProfile::effects) {
            String error;
            controller.applyStudioDataAction("effect",effectName,data["effects"][effectName],error);
        }
        if (view) { view->update(); resized(); }
    }

    static constexpr int maxFavorites=128;
    static String selectedPresetName() {
        const auto& model=FxModel::getModel();
        const auto index=model.getSelectedPreset();
        return index>=0 && index<model.getPresetCount() ? String(model.getPreset(index).name) : String();
    }
    static bool presetExists(const String& name) {
        const auto& model=FxModel::getModel();
        for (int i=0;i<model.getPresetCount();++i)
            if (String(model.getPreset(i).name)==name) return true;
        return false;
    }
    void loadFavorites() {
        if (favoritesFile==File{} || !favoritesFile.existsAsFile() || favoritesFile.getSize()>32768) return;
        const auto data=JSON::parse(favoritesFile);
        if (int(data["version"])!=1 || !data["presets"].isArray()) return;
        const auto saved=data["presets"];
        for (const auto& item : *saved.getArray()) {
            const auto name=item.toString();
            if (item.isString() && name.isNotEmpty() && name.length()<=128)
                favoritePresets.addIfNotAlreadyThere(name);
            if (favoritePresets.size()>=maxFavorites) return;
        }
    }
    bool saveFavorites(const StringArray& names) const {
        if (favoritesFile==File{}) return true;
        if (!favoritesFile.getParentDirectory().createDirectory()) return false;
        var data(new DynamicObject());
        data.getDynamicObject()->setProperty("version",1);
        data.getDynamicObject()->setProperty("presets",var(names));
        TemporaryFile pending(favoritesFile);
        return pending.getFile().replaceWithText(JSON::toString(data)) &&
            pending.overwriteTargetFileWithTemporary();
    }
    // Favorites saved by an earlier release follow the renamed shipped presets. Needs a loaded model.
    void adoptRenamedFavorites() {
        StringArray current;
        for (const auto& name : favoritePresets)
            current.addIfNotAlreadyThere(FxController::getInstance().resolvePresetName(name));
        favoritePresets=std::move(current);
    }
    String toggleFavorite() {
        const auto name=selectedPresetName();
        if (name.isEmpty() || name.length()>128) return "Choose a sound preset first.";
        auto next=favoritePresets;
        if (next.contains(name)) next.removeString(name);
        else {
            if (next.size()>=maxFavorites) return "Remove a favorite before adding another.";
            next.add(name);
        }
        if (!saveFavorites(next)) return "Couldn't save favorites. Try again.";
        favoritePresets=std::move(next);
        refresh();
        return {};
    }
    String applyFavorite(const String& requested) {
        const auto name=FxController::getInstance().resolvePresetName(requested);
        if (!favoritePresets.contains(name) || !presetExists(name)) return "Choose another sound preset.";
        if (!FxController::getInstance().setPreset(name)) return "Couldn't use this preset. Try again or choose another.";
        ensureView()->update();
        refresh();
        return {};
    }
    void setCompact(bool enabled) {
        compactMode=enabled;
        if (view) view->setCompactMode(enabled);
        if (enabled) scroller.setViewPosition(0,0);
        resized();
        refresh();
    }
    void openMenu() {
        ensureView();
        PopupMenu actions;
        actions.addItem(1,compactMode?"Show all controls":"Show fewer controls");
        actions.addItem(2,fullscreen.getButtonText());
        actions.addSeparator();
        auto entries=favoritePresets;
        if (entries.isEmpty()) actions.addItem(3,"Choose a preset, then select Favorite.",false);
        for (int i=0;i<entries.size();++i)
            actions.addItem(i+10,entries[i],presetExists(entries[i]));
        actions.showMenuAsync(PopupMenu::Options().withTargetComponent(&menu),
            [safe=Component::SafePointer<DspStudioTab>(this),entries=std::move(entries)](int id) {
                if (!safe) return;
                if (id==1) safe->setCompact(!safe->compactMode);
                else if (id==2) { safe->toggleFullScreen(); safe->refresh(); }
                else if (id>=10 && id-10<entries.size()) {
                    const auto error=safe->applyFavorite(entries[id-10]);
                    if (error.isNotEmpty()) { safe->note=error; safe->refresh(); }
                }
            });
    }

    void timerCallback() override {
        watchEqualizer();
        const auto& output = eqdefault::windowsDefault();
        if (note == eqdefault::stuckMessage && !output.pending()) {
            if (output.movedToOther()) note = eqdefault::movedMessage;
            else note.clear();
        }
        scanOutputs();
        refresh();
    }
    void readOutputs() {
        installFxSound.readDriver();
        equalizerOutput.refresh();
        outputProblem = outputStore.storedOutput().isEmpty() ? String{} : equalizerOutput.refusal();
    }
    // When the page comes on screen, then every 4 s while it shows.
    void scanOutputs() {
        if (!allowLivePlayback || !isShowing()) { lastOutputScan = 0; return; }
        const auto now = Time::getMillisecondCounter();
        if (lastOutputScan != 0 && now - lastOutputScan < 4000) return;
        lastOutputScan = now;
        readOutputs();
    }
    void refresh()
    {
        refreshOwnAudio();
        const bool ownRunning = ownAudioRunning();
        const bool on = ownRunning ? ownPower : engine != nullptr && FxModel::getModel().getPowerState();
        power.setButtonText(on ? "Equalizer on" : "Equalizer off");
        power.setToggleState(on, dontSendNotification);
        if (view != nullptr) {
            view->setEnabled(engine != nullptr || ownRunning);
            const bool now = engine != nullptr && FxController::getInstance().isAudioProcessing();
            if (now != processing) { processing = now; if (now) view->startVisualizer(); else view->pauseVisualizer(); }
        }
        String text = note.isNotEmpty() ? note
                     : !on && outputProblem.isNotEmpty() ? outputProblem
                     : !on && equalizerOutput.comboBox().getSelectedId() == 0 ? String("Choose an output device to get started.")
                     : !on ? "The equalizer is off. Select the " + power.getButtonText().quoted() + " button to turn it on."
                     : processing ? "Changing your sound on " + FxController::getInstance().getOutputName()
                     : String("Play sound in an app to check the equalizer.");
        const bool missingFxSound = !ownAudioOwnsPower() && note != closeFxSoundMessage && view != nullptr && allowLivePlayback &&
            FxController::getInstance().getEngineStartError() == FxController::EngineStartError::missingFxSound &&
            !installFxSound.installedNow();
        const bool offerDriver = missingFxSound || (view != nullptr && allowLivePlayback && installFxSound.updateOffered());
        const bool linkChanged = installFxSound.isVisible() != offerDriver;
        if (linkChanged) installFxSound.setVisible(offerDriver);
        if (linkChanged || equalizerOutput.isVisible() != showEqualizerOutput()) resized();
        if (missingFxSound) text = installFxSound.statusText("FxSound is not installed.");
        status.setText(text, dontSendNotification);
        status.setTooltip(text);
        status.setColour(Label::textColourId, studioTextOn(ink()));
        const auto full = findParentComponentOfClass<ResizableWindow>();
        fullscreen.setButtonText(full != nullptr && full->isFullScreen() ? "Exit full screen" : "Full screen");
        const auto preset=selectedPresetName();
        const bool marked=favoritePresets.contains(preset);
        favorite.setEnabled(preset.isNotEmpty());
        favorite.setToggleState(marked,dontSendNotification);
        favorite.setButtonText(marked?"Favorited":"Favorite");
        compact.setButtonText(compactMode?"Show all controls":"Show fewer controls");
    }
    void toggleFullScreen()
    {
        if (auto* window = findParentComponentOfClass<ResizableWindow>()) window->setFullScreen(!window->isFullScreen());
    }

public:
    static constexpr const char* viewName = "DSP studio view";
    static bool checkFavoriteStorage() {
        TemporaryFile storage(".json");
        const auto file=storage.getFile();
        {
            DspStudioTab studio(file);
            if (!studio.favoritePresets.isEmpty() || !studio.saveFavorites({"EZ - Neutral","EZ - Music"}))
                return false;
        }
        {
            DspStudioTab studio(file);
            if (studio.favoritePresets!=StringArray{"EZ - Neutral","EZ - Music"} ||
                !studio.saveFavorites({"EZ - Music"}))
                return false;
        }
        DspStudioTab restored(file);
        if (restored.favoritePresets!=StringArray{"EZ - Music"} || !file.replaceWithText("invalid JSON"))
            return false;
        DspStudioTab invalid(file);
        if (!invalid.favoritePresets.isEmpty()) return false;
        std::puts("PASS favorite storage: atomic reload, removal, and invalid-file fallback");
        return true;
    }
    static bool checkOutputControl() {
        DspStudioTab studio;
        auto& control = studio.equalizerOutput;
        const bool shown = control.getParentComponent() == &studio && control.isVisible()
            && control.comboBox().isVisible() && control.comboBox().getTitle() == "Equalizer output";
        if (!shown) std::fputs("output-check FAIL: Sound Enhancer has no Equalizer output list\n", stderr);
        if (!shown) return false;

        const auto checkHint = [](ComboBox& box, Component& enablement, const ui::Tokens& tokens, const char* look) {
            auto* label = dynamic_cast<Label*>(box.getChildComponent(0));
            if (label == nullptr) {
                std::fprintf(stderr, "output-check FAIL: no output hint label on %s, %s box\n",
                             tokens.id.toRawUTF8(), look);
                return false;
            }

            const auto contrast = [&] {
                constexpr int scale = 8;
                Image image(Image::ARGB, box.getWidth() * scale, box.getHeight() * scale, true);
                {
                    Graphics g(image);
                    g.fillAll(tokens.well);
                    g.addTransform(AffineTransform::scale(float(scale)));
                    box.getLookAndFeel().drawComboBoxTextWhenNothingSelected(g, box, *label);
                }
                const Image::BitmapData pixels(image, Image::BitmapData::readOnly);
                double highest = 1.0;
                for (int y = 0; y < image.getHeight(); ++y)
                    for (int x = 0; x < image.getWidth(); ++x) {
                        const auto pixel = pixels.getPixelColour(x, y);
                        if (pixel != tokens.well)
                            highest = jmax(highest, ui::contrastRatio(pixel, tokens.well));
                    }
                return highest;
            };

            const bool wasEnabled = enablement.isEnabled();
            enablement.setEnabled(true);
            const double enabled = contrast();
            enablement.setEnabled(false);
            const double disabled = contrast();
            enablement.setEnabled(wasEnabled);

            if (enabled < 4.5) {
                std::fprintf(stderr, "output-check FAIL: the output hint is hard to read on %s, %s box: %.3f\n",
                             tokens.id.toRawUTF8(), look, enabled);
                return false;
            }
            if (disabled >= enabled) {
                std::fprintf(stderr, "output-check FAIL: a disabled output hint does not look disabled on %s, %s box\n",
                             tokens.id.toRawUTF8(), look);
                return false;
            }
            return true;
        };

        const auto originalBounds = control.getBounds();
        control.setSize(240, 32);
        auto& studioBox = control.comboBox();
        bool passed = true;
        for (size_t look = 0; look < ez::themeCount; ++look) {
            const ScopedValueSetter<int> themeIndexForCheck(ez::themeIndex, int(look));
            const ScopedValueSetter<ez::AppearanceProfile> appearance(ez::customAppearance, {});
            studio.theme.applyTokens();
            const auto tokens = ez::themedTokens();
            if (&studioBox.getLookAndFeel() != &studio.theme) {
                std::fprintf(stderr, "output-check FAIL: the output box does not use the studio theme on %s\n",
                             tokens.id.toRawUTF8());
                passed = false;
                break;
            }
            if (!checkHint(studioBox, control, tokens, "studio")) passed = false;

            Style shell;
            shell.setEzs041Tokens(tokens);
            ComboBox shellBox;
            shellBox.setLookAndFeel(&shell);
            shellBox.setSize(240, 32);
            shellBox.setTextWhenNothingSelected("Choose output");
            if (!checkHint(shellBox, shellBox, tokens, "shell")) passed = false;
            shellBox.setLookAndFeel(nullptr);

            BJSessionMixer mixer(false);
            auto& appBox = mixer.applicationBox();
            if (!appBox.isEnabled() || &appBox.getLookAndFeel() == &LookAndFeel::getDefaultLookAndFeel()) {
                std::fprintf(stderr, "output-check FAIL: the session box is disabled or uses the default look on %s\n",
                             tokens.id.toRawUTF8());
                passed = false;
                continue;
            }
            if (!checkHint(appBox, appBox, tokens, "session")) passed = false;
        }
        studio.theme.applyTokens();
        control.setBounds(originalBounds);
        if (passed) std::puts("PASS output hint: readable in thirteen looks, paler when disabled");
        return passed;
    }
    // Public offers and starts no own route, also with a saved request. The view gets a route slot and no engine.
    static bool checkOwnRouteHidden() {
        auto& settings = FxController::getInstance().getSettings();
        const bool saved = settings.getBool("own_audio_route_test", ownaudio::ownAudioDefaultEnabled);
        settings.setBool("own_audio_route_test", true);
        std::unique_ptr<ownaudio::Route> slot;
        bool hidden = false;
        {
            DspStudioTab studio({}, &slot);
            hidden = studio.ownAudioSwitch.getParentComponent() == nullptr
                && studio.ownAudioStatus.getParentComponent() == nullptr && slot == nullptr && !studio.engineRunning();
        }
        settings.setBool("own_audio_route_test", saved);
        return hidden;
    }
    explicit DspStudioTab(File favoriteStorage={}, std::unique_ptr<ownaudio::Route>* route=nullptr)
        : favoritesFile(std::move(favoriteStorage)),
          allowLivePlayback(route && SystemStats::getEnvironmentVariable("EZSOUND_TEST_DSP_MODEL",{})!="1"),
          appOwnAudio(ownRouteOffered && allowLivePlayback ? route : nullptr)
    {
        loadFavorites();
        setName("DSP studio tab");
        setLookAndFeel(&theme);
        title.setText("Sound Enhancer", dontSendNotification);
        title.setColour(Label::textColourId, studioTextOn(ink()));
        title.setFont(theme.textFont(20.0f));
        title.setMinimumHorizontalScale(0.75f);
        power.setName("DSP power");
        power.setTitle("Power");
        power.setExplicitFocusOrder(1);
        power.setEnabled(allowLivePlayback);
        power.setTooltip(allowLivePlayback ? "Turn the equalizer on or off. The FxSound playback device must be installed."
                                           : "The equalizer is disabled in this preview.");
        power.onClick = [this] {
            setPower(ownAudioRunning() ? !ownPower : !(engine != nullptr && FxModel::getModel().getPowerState()));
        };
        fullscreen.setName("Full screen");
        fullscreen.setExplicitFocusOrder(2);
        fullscreen.onClick = [this] { toggleFullScreen(); refresh(); };
        menu.setTitle("Sound Enhancer menu");
        menu.onClick=[this]{openMenu();};
        favorite.setTitle("Favorite this sound preset");
        favorite.setTooltip("Add this preset to favorites or remove it.");
        favorite.onClick=[this] {
            note=toggleFavorite();
            refresh();
        };
        compact.setTitle("Change how many controls are shown");
        compact.onClick=[this] {setCompact(!compactMode);};
        status.setName("DSP status");
        status.setTitle("Equalizer status");
        status.setFont(theme.textFont(14.0f));
        status.setJustificationType(Justification::centredLeft);
        scroller.setScrollBarsShown(true, false);
        scroller.setScrollBarThickness(10);
        scroller.setExplicitFocusOrder(3);
        for (auto* c : std::initializer_list<Component*>{&title, &power, &fullscreen, &menu, &favorite, &compact, &status, &scroller})
            addAndMakeVisible(c);
        title.setVisible(false);   // the main window draws this page's title
        addChildComponent(installFxSound);
        installFxSound.setTextColour(studioTextOn(ink()));
        installFxSound.onResult = [this](const String& sentence, bool) {
            note = sentence;
            refresh();
        };
        addAndMakeVisible(equalizerOutput);
        equalizerOutput.setEnabled(allowLivePlayback);
        equalizerOutput.onResult = [this](const String& error) {
            note = error;
            readOutputs();
            refresh();
        };
        equalizerOutput.setExplicitFocusOrder(2);   // directly after the power button
        fullscreen.setExplicitFocusOrder(3);
        scroller.setExplicitFocusOrder(4);
        if (ownRouteShown()) {
            addAndMakeVisible(ownAudioSwitch);
            addAndMakeVisible(ownAudioStatus);
            ownAudioStatus.setFont(theme.textFont(14.f));
            ownAudioStatus.setColour(Label::textColourId, studioTextOn(ink()));
            auto& settings = FxController::getInstance().getSettings();
            ownAudioSwitch.setClickingTogglesState(true);
            ownAudioSwitch.setToggleState(
                settings.getBool("own_audio_route_test", ownaudio::ownAudioDefaultEnabled), dontSendNotification);
            ownAudioSwitch.onClick = [this] {
                const auto requested = ownAudioRequested();
                FxController::getInstance().getSettings().setBool("own_audio_route_test", requested);
                if (requested) startOwnAudio();
                else stopOwnAudio();
                refresh();
                resized();
            };
            if (ownAudioRequested()) startOwnAudio();
        }
        refresh();
        startTimerHz(4);
    }
    ~DspStudioTab() override
    {
        stopTimer();
        if (ownAudioRequested()) stopOwnAudio();
        if (ownControls) FxController::getInstance().setOwnRouteControls(false, false);
        stopDspEngine();   // Windows is given back before any part of the studio goes
        scroller.setViewedComponent(nullptr, false);
        view.reset();
        stopDspEngine();
        if (comStarted) CoUninitialize();
        setLookAndFeel(nullptr);
    }
    // Job 12: one studio request with no clicks (see DspControl.h). Returns an error text, empty = done.
    // Power goes through setPower so the engine starts and stops the same way as the power button.
    String control(const String& action, const String& target, const var& value)
    {
        String error;
        if (action == "status") return error;
        if (!allowLivePlayback &&
            (action=="output" || (action=="power" && value.isBool() && bool(value))))
            return "The isolated DSP fixture cannot change the live audio device or start the engine";
        if (action == "power" && value.isBool()) {
            setPower(bool(value));
            if (ownAudioOwnsPower() && engine == nullptr) return
                !bool(value) || ownAudioRunning() ? String{} : ownAudioStatus.getText();
            if (bool(value) && !(engine != nullptr && FxModel::getModel().getPowerState()))
                error = note.isNotEmpty() ? note : String("Playback processing is unavailable.");
            return error;
        }
        ensureView();
        if (action=="compact" && value.isBool()) { setCompact(bool(value)); return {}; }
        if (action=="favorite") {
            if (target=="toggle") return toggleFavorite();
            if (target=="apply" && value.isString()) return applyFavorite(value.toString());
            return "Unknown favorite action";
        }
        if (action == "fullscreen" || action == "window") {
            auto* window=findParentComponentOfClass<ResizableWindow>();
            if (!window) return "The native EZ Sound window is unavailable";
            if (action=="fullscreen" && value.isBool()) window->setFullScreen(bool(value));
            else if (action=="window" && target=="minimize") window->setMinimised(true);
            else if (action=="window" && (target=="maximize" || target=="restore")) {
                window->setFullScreen(false);
                window->setMinimised(false);
                if (auto* peer=window->getPeer())
                    ShowWindow(static_cast<HWND>(peer->getNativeHandle()),target=="maximize"?SW_MAXIMIZE:SW_RESTORE);
            } else return "Unknown window command";
            refresh();
            return {};
        }
        if (!FxController::getInstance().applyStudioDataAction(action,target,value,error))
            return view->studioAction(action,target,value);
        view->update();
        return error;
    }

    var agentWorkspace() {
        auto state=ensureView()->studioState();
        state.getDynamicObject()->setProperty("compact",compactMode);
        state.getDynamicObject()->setProperty("favorite_presets",var(favoritePresets));
        if (auto* window=findParentComponentOfClass<ResizableWindow>()) {
            auto* fields=state.getDynamicObject();
            fields->setProperty("fullscreen",window->isFullScreen());
            fields->setProperty("minimized",window->isMinimised());
            fields->setProperty("width",window->getWidth());
            fields->setProperty("height",window->getHeight());
        }
        return state;
    }

    bool agentPreview(const File& file,bool demo) {
        return ensureView()->studioPreview(file,demo);
    }
    // True while the engine is on and its Playback device starts with `outputName` (example "Living Room TV").
    // The listener sends to the DSP only in that case. Any other Playback device could loop or go silent.
    bool dspFeedsOutput(const String& outputName) const
    {
        return engine != nullptr && outputName.isNotEmpty() && FxModel::getModel().getPowerState() &&
               FxController::getInstance().getOutputName().startsWithIgnoreCase(outputName);
    }
    FxProView* studioView() const { return view.get(); }
    bool engineRunning() const { return engine != nullptr; }
    var playbackShape() const {
        return view ? playbackProfile::fromStudio(FxController::getInstance().studioStatus()) : var();
    }
    void restorePlaybackShape(const var& data) {
        if (!playbackProfile::valid(data)) return;
        ensureView();
        applyPlaybackShape(data);
        restartWithShape=true;
    }

    // Build the studio view with no audio engine. Safe: reads EZ Sound's own presets and settings only.
    FxProView* ensureView()
    {
        if (view != nullptr) return view.get();
        ScopedDefaultLook look(theme);
        auto& controller = FxController::getInstance();
        controller.initModelOnly();
        adoptRenamedFavorites();
        view = std::make_unique<FxProView>();
        view->setName(viewName);
        applyStudioLabelColours();
        view->setCompactMode(compactMode);
        scroller.setViewedComponent(view.get(), false);
        view->update();
        refresh();
        resized();
        return view.get();
    }

    static const char* processorConflict()
    {
        const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return nullptr;
        PROCESSENTRY32W process{};
        process.dwSize = sizeof(process);
        const char* message = nullptr;
        if (Process32FirstW(snapshot, &process)) do {
            if (_wcsicmp(process.szExeFile, L"FxSound.exe") == 0) {
                message = closeFxSoundMessage;
                break;
            }
            if (engine::isProcessorExe(process.szExeFile, false))
                message = "Another audio processor is running. DSP stays off.";
        } while (Process32NextW(snapshot, &process));
        CloseHandle(snapshot);
        return message;
    }
    // Starts the audio engine in this process. HARDWARE: it routes system sound through the DSP.
    // The owner's "go" is needed to test it (EZS-002 ticket).
    bool startDspEngine()
    {
        if (!allowLivePlayback) return false;
        if (engine != nullptr) return true;
        if (const auto* message = processorConflict()) {
            note = message;
            refresh();
            return false;
        }
        ensureView();
        const auto shaped=restartWithShape?playbackShape():var();
        // The message thread may already be in a COM apartment; then this call fails and changes nothing.
        comStarted = comStarted || SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        ScopedDefaultLook look(theme);
        auto& controller = FxController::getInstance();
        controller.stopTimer(); // init() runs only when the controller timer is stopped
        eqdefault::windowsDefault().rememberFirstOutput();   // before init() reads the stored output
        auto next = std::make_unique<AudioPassthru>();
        const bool started = controller.init(nullptr, nullptr, next.get());
        theme.applyTokens();   // init() can put FxSound's own colours back on this look
        if (!started) {
            note = controller.getEngineStartError() == FxController::EngineStartError::missingFxSound
                ? "FxSound is not installed."
                : "Check that the FxSound playback device is enabled, then try the equalizer again.";
            next.reset();
            controller.normalEngineStopped();
            refresh();
            return false;
        }
        engine = std::move(next);
        equalizerOutput.applyLive = [](const String& id) { return FxController::getInstance().setOutput(id, false); };
        if (!shaped.isVoid()) applyPlaybackShape(shaped);
        note.clear();
        return true;
    }
    void stopDspEngine()
    {
        if (engine == nullptr) return;
        if (!eqdefault::windowsDefault().release([this] { destroyEngine(); })) note = eqdefault::stuckMessage;
    }
    // Only stopDspEngine and the regular check call this: in Public, Windows is given back first.
    void destroyEngine()
    {
        FxController::getInstance().detachEngine();
        engine.reset();
        FxController::getInstance().normalEngineStopped();
        equalizerOutput.applyLive = nullptr;
        restartWithShape = true;   // the next Power on keeps the present sound settings
        processing = false;
    }
    // The engine runs first; only then Windows sends its sound there. A failure stops the engine again.
    void takeOutput()
    {
        FxController::getInstance().setPowerState(true);
        // The power stays off when the engine refuses its output. Then Windows stays as it is.
        const String error = !FxModel::getModel().getPowerState()
            ? (equalizerOutput.refusal().isNotEmpty() ? equalizerOutput.refusal() : String(eqdefault::engineOffMessage))
            : String(eqdefault::windowsDefault().take(eqdefault::fxSoundOutput()));
        if (error.isEmpty()) return;
        stopDspEngine();
        note = error;
    }
    // At each timer tick: a newer Windows choice, or an engine that turned its power off, ends the equalizer.
    void watchEqualizer()
    {
        if (engine == nullptr) return;
        const auto why = eqdefault::windowsDefault().watch(FxModel::getModel().getPowerState(),
                                                           [this] { destroyEngine(); });
        if (why != eqdefault::Stop::no) note = eqdefault::stopMessage(why);
    }
    void setPower(bool on)
    {
        if (ownAudioOwnsPower() && engine == nullptr) {
            ownPower = on;
            if (ownControls) FxController::getInstance().setPowerState(on);
            refresh();
            return;
        }
        // Public Power off ends the engine: no capture and no added delay.
        if (!on) stopDspEngine();
        else if ((engine != nullptr || startDspEngine()) && !eqdefault::windowsDefault().held()) takeOutput();
        refresh();
    }

    void applyAppearance() {
        theme.applyTokens();
        if (view != nullptr) useThemeBoxText(*view);
        title.setColour(Label::textColourId, studioTextOn(ink()));
        installFxSound.setTextColour(studioTextOn(ink()));
        applyStudioLabelColours();
        refresh();
        title.setFont(theme.textFont(20.0f));
        status.setFont(theme.textFont(14.0f));
        sendLookAndFeelChange();
        repaint();
    }
    bool checkPublicToolbar() const {
        const auto row = menu.getBounds();
        auto previous = row;
        for (const auto* button : std::array<const Button*,4>{&favorite,&compact,&fullscreen,&power}) {
            const auto next = button->getBounds();
            if (next.isEmpty() || !getLocalBounds().contains(next) ||
                next.getY() != row.getY() || previous.getRight() >= next.getX()) return false;
            previous = next;
        }
        return view && equalizerOutput.isVisible() && equalizerOutput.getX() == row.getX() &&
            equalizerOutput.getBottom() < row.getY() && power.getBottom() <= scroller.getY() &&
            !status.getBounds().intersects(equalizerOutput.getBounds()) &&
            status.getText() == "Choose an output device to get started." &&
            view->firstEffectsFit(scroller.getViewArea());
    }

    void showPictureOutput() {
        auto& box = equalizerOutput.comboBox();
        box.addItem("Sample speakers", 1);
        box.setSelectedId(1, dontSendNotification);
        refresh();
    }

    void resized() override
    {
        auto area = getLocalBounds();
        constexpr int buttonWidth = 98 + 104 + 104 + 118 + 144 + 4 * 6;
        constexpr int rowHeight = 32, gap = 6;
        const bool oneRow = area.getWidth() >= 1200;
        auto header = area.removeFromTop(oneRow ? 48 : 80).reduced(12, 6);
        auto details = header.removeFromTop(rowHeight);
        auto actions = oneRow ? details.removeFromRight(buttonWidth) : header.withTrimmedTop(gap).withHeight(rowHeight);
        if (oneRow) details.removeFromRight(gap);
        const auto place = [&](Button& button, int width) {
            button.setBounds(actions.removeFromLeft(width));
            actions.removeFromLeft(gap);
        };
        place(menu, 98);
        place(favorite, 104);
        place(compact, 104);
        place(fullscreen, 118);
        place(power, 144);
        auto choices = details;
        if (installFxSound.isVisible()) {
            installFxSound.setBounds(choices.removeFromRight(jmin(260, choices.getWidth() / 2)));
            choices.removeFromRight(gap);
        }
        equalizerOutput.setVisible(showEqualizerOutput());
        if (equalizerOutput.isVisible()) {
            equalizerOutput.setBounds(choices.removeFromLeft(jmin(250, choices.getWidth() / 2)));
            choices.removeFromLeft(gap);
        }
        status.setBounds(choices);
        if (ownRouteShown()) {
            auto routeRow = area.removeFromTop(32).reduced(12, 2);
            ownAudioSwitch.setBounds(routeRow.removeFromLeft(jmin(routeRow.getWidth(), 192)));
            routeRow.removeFromLeft(8);
            ownAudioStatus.setBounds(routeRow);
        }
        scroller.setBounds(area);
        if (view != nullptr) {
            const int minimumStudioHeight = compactMode ? 350 : (area.getWidth() < 894 ? 780 : 560);
            const int gutter = area.getHeight() < minimumStudioHeight ? scroller.getScrollBarThickness() : 0;
            view->setStudioViewportHeight(area.getHeight());
            view->setSize(jmax(0, area.getWidth() - gutter), jmax(minimumStudioHeight, area.getHeight()));
        }
    }
    void paint(Graphics& g) override
    {
        g.fillAll(ink());
    }
};
}
