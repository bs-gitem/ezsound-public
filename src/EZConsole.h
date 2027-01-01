#pragma once
#include "EZEdition.h"
#include "DataFolder.h"
#include "EZStyle.h"
#include "EZAppearance.h"
#include "EZMicEditor.h"
#include "EZPatchBay.h"
#include "BJMixer.h"
#include "EZRack.h"
#include "ui/Backdrop.h"
#include "ui/ChromeLook.h"
#include "EZCharacterSlot.h"
#include "EZMixerModels.h"
#include "EZMixerPage.h"
#include "MuteBusCheck.h"
#include "ChannelLabels.h"
#include "MuteModel.h"
#include "EZDeviceBar.h"
#include "EchoGuard.h"
#include "AppAssignmentsView.h"
#include "DspStudioTab.h"
#include "GUI/EZPresets.h"
#include "DspControl.h"
#include "ProfileFile.h"
#include "EZChannelMix.h"
#include "shell/RailView.h"
#include "shell/AppSettingsPage.h"
#include "EZHotkeySettings.h"
#include "mix/PatchSend.h"
#include "mix/WindowsMeterSource.h"
#include "mix/ProfileCrossfade.h"
#include "GUI/EZNativeWindow.h"
#include <windows.h>
#include <shellapi.h>
#include <array>
#include <deque>
#include <map>
#include "mix/WindowsSessionVolume.h"
#include "ChannelStateFile.h"
#include "ezEndpointIdentity.h"
#include "FirstStartGuide.h"
#include <commctrl.h>
#pragma comment(lib,"comctl32.lib")

namespace ez {
inline bool strictOffline() {
    const auto args = juce::JUCEApplicationBase::getCommandLineParameterArray();
    const auto mode = args[0];
    const bool check = mode == "--mixer" || mode == "--startup-check" || mode == "--self-test"
        || mode == "--isolated-panel-window" || (mode == "--minimized" && args[1] == "--isolated-panel-window");
    return check && juce::SystemStats::getEnvironmentVariable("EZSOUND_STRICT_OFFLINE", {}) == "1";
}

inline constexpr std::array<const char*, 5> ezs041FocusOrder{
    "titleBar", "topBar", "rail", "page", "document"
};
// EZS-047: the DECLARED keyboard order of the mixer window, written by hand from the layout's reading order. The
// capture never derives it from the traverser, so layout.json can prove the traverser matches the declaration.
// Order: top bar (row by row), rail (top to bottom), listening column, seven channel columns (left to right, each
// header to link), profile panel, submix and device bar (left to right), mixer tab, then the assignment rows.
inline bool ezs041FixtureMode() {
    return SystemStats::getEnvironmentVariable("EZS041_FIXTURE",{}) == "1";
}
inline bool ezs041FixtureAllowed() {
    if (!ezs041FixtureMode() || !ezs::dataFolderIsRedirected()) return false;
    const auto rootPath=SystemStats::getEnvironmentVariable("EZS041_FIXTURE_ROOT",{});
    if (!File::isAbsolutePath(rootPath)) return false;
    const File root(rootPath);
    if (!root.isDirectory()) return false;
    const auto originalPath=SystemStats::getEnvironmentVariable("EZS041_ORIGINAL_APPDATA",{});
    if (!File::isAbsolutePath(originalPath)) return false;
    const File original(originalPath);
    if (root==original || root.isAChildOf(original) || original.isAChildOf(root)) return false;
    for (const auto* name : {"APPDATA","LOCALAPPDATA","TEMP","TMP","EZSOUND_DATA_DIR"}) {
        const auto path = SystemStats::getEnvironmentVariable(name,{});
        if (!File::isAbsolutePath(path) || !File(path).isAChildOf(root) || !File(path).isDirectory()) return false;
    }
    return ezs::redirectedDataFolder().isAChildOf(root);
}
struct Entry { String id,endpoint,title,detail; var data; };
inline String shortName(String s){auto i=s.indexOf(" (");return i>0?s.substring(0,i):s;}
class Console final : public Component, private Timer, private ListBoxModel {
    bool discoverAudio;
    Style style;
    NamedComboBox themePicker, workspacePicker;
    ToggleButton characters{"Show characters"}, glass{"Glass effects"};
    ToggleButton startWithWindows{"Start with Windows"};
    TextButton customizeAppearance{"Customize style"};
    std::array<AppearanceProfile,themes.size()> appearanceProfiles;
    CharacterSlot characterSlot;
    mixbind::MixerModels models;   // EZS-027 slice 3: re-seeded from the arrays below by refreshMixerPage() (fills only what the models do not hold), never a second copy of state
    static File profilesFolder() { return appearanceFile().getSiblingFile("profiles"); }
    // B11: the mixer view (strip order, submix, routing view, profile list) lives in view.json. It is loaded once at start,
    // saved at most once per 500 ms after a change, and saved once on close. Only the live app persists (persistAppearance).
    struct ViewSaver final : Timer {
        std::function<void()> save;
        void timerCallback() override { stopTimer(); if (save) save(); }
    } viewSaver;
    // Profile load fades send levels over 250 ms when beaconState.crossfade is on. Message thread only.
    String viewSaved;   // what view.json holds now; a save with no change writes nothing
    bool viewNeedsBackup=false;
    String viewSaveError;
    // B11b re-seed state. view.json holds the user's choices, so refreshMixerPage() fills only what the models do not hold.
    // These record what the live sources said at the last re-seed: a live change since then (made in this session) wins.
    bool viewLoaded=false;                    // the models came from view.json
    var devicesSeen;                          // the patch bay document at the last re-seed (void before the first)
    std::optional<mixbind::Routes> routesSeen;
    std::optional<mixbind::Apps> appsSeen;
    // Keep the legacy profile catalog in the view snapshot so older files round-trip.
    String viewSnapshot() const {
        return String(models.listening.save())+"|"+String(models.submix.save())+"|"+String(models.order.save())+"|"+
               String(models.assignments.save())+"|"+String(models.routing.save())+"|"+String(models.profiles.save());
    }
    void loadViewState() {
        if (!persistAppearance) return;
        viewSaver.save=[this]{saveViewNow();};
        if (models.load(viewFolder())) { viewSaved=viewSnapshot(); viewLoaded=true; return; }
        std::fputs("view state: no usable view.json, starting with the default view\n",stderr);
        viewNeedsBackup=mixbind::MixerModels::viewFile(viewFolder()).exists();
        viewSaved.clear();
    }
    bool saveViewNow() {
        if (!persistAppearance) return true;
        viewSaver.stopTimer();
        const auto now=viewSnapshot();
        if (now==viewSaved) {
            if (viewSaveError.isNotEmpty()) {
                viewSaveError.clear();
                repaint();
            }
            return true;
        }
        const auto retry=[this](const String& message) {
            viewSaveError=message;
            repaint();
            viewSaver.startTimer(5000);
            return false;
        };
        if (viewNeedsBackup) {
            const auto file=mixbind::MixerModels::viewFile(viewFolder());
            if (file.exists()) {
                const auto backup=file.getSiblingFile("view.json.corrupt").getNonexistentSibling();
                if (!file.copyFileTo(backup))
                    return retry("Could not back up view.json. Mixer view changes are unsaved.");
            }
            viewNeedsBackup=false;
        }
        if (!models.save(viewFolder()))
            return retry("Could not save view.json. Mixer view changes are unsaved.");
        viewSaveError.clear();
        repaint();
        viewSaved=now;
        return true;
    }
    void scheduleViewSave() {
        if (persistAppearance && !viewSaver.isTimerRunning()) viewSaver.startTimer(500);
    }
    bool persistAppearance=false;
    int workspaceMode=0, detailLevel=0;
    bool hasSavedMode=false;
    const bool ezs041;
    std::optional<ui::Ezs041Layout> shellLayout;
    ui::PageMotion pageMotion, themeMotion, dialogMotion;

    // B11b: the ONE app data folder is ezs::dataFolder() (DataFolder.h). Settings, the reference file and the mixer view file hang off it.
    static File dataFolder() { return ::ezs::dataFolder(); }
    static File appearanceFile() { return dataFolder().getChildFile("appearance.json"); }
    static File viewFolder() { return profilesFolder(); }   // view.json sits beside the profile files (EZMixerModels.h)
    bool saveAppearance() {
        if (!persistAppearance) return true;
        const auto target=appearanceFile();
        if (!target.getParentDirectory().createDirectory()) return false;
        var document(new DynamicObject());
        auto* settings=document.getDynamicObject();
        settings->setProperty("theme",theme().id);
        settings->setProperty("workspace",workspaceMode);
        settings->setProperty("detail",detailLevel);
        settings->setProperty("characters",controlCharacters);
        settings->setProperty("liquid_glass",liquidGlass);
        var profiles(new DynamicObject);
        for(size_t i=0;i<appearanceProfiles.size();++i)
            profiles.getDynamicObject()->setProperty(themes[i].id,appearanceProfiles[i].json());
        settings->setProperty("style_profiles",profiles);
        TemporaryFile pending(target);
        return pending.getFile().replaceWithText(JSON::toString(document)) &&
               pending.overwriteTargetFileWithTemporary();
    }
    static constexpr int pageLevel[]{0,1,0,0,0,0,2,0,0,0};
    void changeTheme(int index){
        const int previous=themeIndex;
        themeIndex=jlimit(0,int(themes.size())-1,index);
        customAppearance=appearanceProfiles[size_t(themeIndex)];
        themePicker.setSelectedId(themeIndex+1,dontSendNotification);
        style.applyTheme();
        for (auto* strip:strips) strip->applyAppearance();
        applyMixerLook();
        if (deviceBar) deviceBar->applyAppearance();
        if (studio) studio->applyAppearance();
        sendLookAndFeelChange();
        if (chromeChanged) chromeChanged(mixerTokens());
        if (previous!=themeIndex) themeMotion.show(*this,mixerTokens());
        else if (!controlMotion) themeMotion.settle();
        repaint();
    }
    void openAppearanceEditor() {
        const int index=themeIndex;
        DialogWindow::LaunchOptions options;
        options.dialogTitle="Appearance";
        options.dialogBackgroundColour=ink();
        options.componentToCentreAround=this;
        options.escapeKeyTriggersCloseButton=true;
        options.useNativeTitleBar=true;
        options.resizable=false;
        options.content.setOwned(new AppearanceEditor(themes[size_t(index)],index,appearanceProfiles[size_t(index)],
            [safe=Component::SafePointer<Console>(this),index](const AppearanceProfile& styleProfile) {
                if (!safe || styleProfile.issue(themes[size_t(index)]).isNotEmpty()) return false;
                auto& profile=safe->appearanceProfiles[size_t(index)];
                const auto previous=profile;
                profile=styleProfile;
                if (!safe->saveAppearance()) {
                    profile=previous;
                    return false;
                }
                safe->changeTheme(index);
                return true;
            }));
        if (auto* dialog=options.launchAsync()) dialogMotion.show(*dialog,mixerTokens());
    }
    void loadStyleProfiles(const var& saved) {
        for(size_t i=0;i<appearanceProfiles.size();++i) {
            const auto savedProfile=AppearanceProfile::load(saved["style_profiles"][themes[i].id]);
            if(savedProfile.issue(themes[i]).isEmpty()) appearanceProfiles[i]=savedProfile;
        }
    }
    void setupAppearance(bool persist){
        persistAppearance=persist;
        shellState.file=persist?shell::State::defaultFile():File();shellState.load();
        const auto saved=persist?JSON::parse(appearanceFile().loadFileAsString()):var{};
        themeIndex=themeIndexFor(saved["theme"].toString());
        loadStyleProfiles(saved);
        customAppearance=appearanceProfiles[size_t(themeIndex)];
        hasSavedMode=saved.hasProperty("detail");
        detailLevel=jlimit(0,2,int(saved[hasSavedMode?"detail":"workspace"]));
        workspaceMode=hasSavedMode?jlimit(0,1,int(saved["workspace"])):0;
        controlCharacters=!saved["characters"].isBool() || bool(saved["characters"]);   // fresh file: ON
        liquidGlass=saved["liquid_glass"].isBool() && bool(saved["liquid_glass"]);
        const auto overrideTheme=SystemStats::getEnvironmentVariable("EZSOUND_FIXTURE_THEME",{});
        if (!persist && overrideTheme.isNotEmpty()) themeIndex=themeIndexFor(overrideTheme);
        for (const auto& id : ui::Tokens::pickerIds()) {
            const int i=themeIndexFor(id);
            themePicker.addItem(themes[size_t(i)].name,i+1);
        }
        themePicker.setName("Color theme");
        themePicker.setTitle("Color theme");
        themePicker.setTooltip("Change the look of EZ Sound");
        themePicker.onChange=[this]{changeTheme(themePicker.getSelectedId()-1);saveAppearance();};
        workspacePicker.addItemList(StringArray{"Easy","Creator","Full (Advanced)"},1);
        workspacePicker.setName("Detail Level");
        workspacePicker.setTitle("Detail Level");
        workspacePicker.setTooltip("Change the detail level of the mixer view");
        workspacePicker.setSelectedId(detailLevel+1,dontSendNotification);
        workspacePicker.onChange=[this]{
            setDetail(workspacePicker.getSelectedId()-1);
        };
        characters.setTitle("Show characters");
        characters.setToggleState(controlCharacters,dontSendNotification);
        characters.setTooltip("Show optional animated characters");
        characters.onClick=[this]{
            controlCharacters=characters.getToggleState();
            characterSlot.refreshAnimation();
            if (ezs041) applyMixerLook();
            saveAppearance();
            repaint();
        };
        glass.setTitle("Glass effects");
        glass.setTooltip("Switch between reflective and matte surfaces");
        glass.setToggleState(liquidGlass,dontSendNotification);
        glass.onClick=[this]{liquidGlass=glass.getToggleState();changeTheme(themeIndex);saveAppearance();};
        // EZS-010: one function pair (FxController). OFF unless the Run value exists. Only this click writes it.
        startWithWindows.setName("start-with-windows");
        startWithWindows.setTitle("Start EZ Sound with Windows, minimized");
        startWithWindows.setTooltip("Start EZ Sound minimized when you sign in to Windows");
        if (strictOffline()) {
            startWithWindows.setEnabled(false);
        } else {
            startWithWindows.setToggleState(FxController::getInstance().isLaunchOnStartup(),dontSendNotification);
            startWithWindows.onClick=[this]{
                FxController::getInstance().setLaunchOnStartup(startWithWindows.getToggleState());
                startWithWindows.setToggleState(FxController::getInstance().isLaunchOnStartup(),dontSendNotification);
            };
        }
        customizeAppearance.setTitle("Customize fonts and colors");
        customizeAppearance.onClick=[this]{openAppearanceEditor();};
        appSettingsPage.setPublicControls(startWithWindows,themePicker,glass,characters,customizeAppearance);
    }
    void setDetail(int next) {
        detailLevel=jlimit(0,2,next);
        workspacePicker.setSelectedId(detailLevel+1,dontSendNotification);
        if (pageLevel[page]>detailLevel) selectPage(4);
        else resized();
        refreshWorkspaceControls();
        saveAppearance();
    }
    void refreshWorkspaceControls() {
        if (!deviceBar || !ezs041) return;
        deviceBar->setWorkspaceValues(workspaceMode,detailLevel,mixerTokens());
    }

    bool tvListeningVisible() const { return false; }
    bool dspWanted() const { return false; }
    void publishDspReadiness() {}
    void setupListening() {}
    void refreshListeningMeterRoute() {}
    juce::Rectangle<int> switchPanel;
    // Scrolling content of the mixer page: strip row, device bar, tabs. The look comes from the strips themselves.
    struct MixerChassis final : Component
        , DragAndDropContainer
    {
        std::function<void(Graphics&)> draw;
        MixerChassis(){setName("Mixer page content");}
        void paint(Graphics& g) override {if (draw) draw(g);}
    } rackContents;
    class RackViewport final : public Viewport, private juce::FocusChangeListener {
    public:
        RackViewport() { Desktop::getInstance().addFocusChangeListener(this); }
        ~RackViewport() override { Desktop::getInstance().removeFocusChangeListener(this); }
    private:
        void globalFocusChanged(Component* focused) override {
            const auto* content=getViewedComponent();
            if (!focused || !content || !isShowing() || !content->isParentOf(focused)) return;
            const auto area=getViewArea();
            const auto control=content->getLocalArea(focused,focused->getLocalBounds()).expanded(0,6);
            auto position=area.getPosition();
            if (control.getY()<area.getY()) position.y=control.getY();
            else if (control.getBottom()>area.getBottom()) position.y=control.getBottom()-area.getHeight();
            if (control.getX()<area.getX()) position.x=control.getX();
            else if (control.getRight()>area.getRight()) position.x=control.getRight()-area.getWidth();
            setViewPosition(position);
        }
    } rackViewport;
    OwnedArray<RackChannel> strips;
    ui::Look uiLook;
    ezmix::MeterFeed meterFeed;
    using MeterKeys = std::array<ezmix::MeterKey,ezmix::kEzs041MeterSlots>;
    MeterKeys meterKeys{};
    uint64_t routeGeneration{};
    struct MeterTimer final : Timer {
        Console& console;
        explicit MeterTimer(Console& owner) : console(owner) {}
        void timerCallback() override { console.meterServiceTick(ezmix::meterClockNs()); }
    } meterTimer{*this};
    ezmix::MeterFrame meterFrame;
    uint64_t lastMeterService{};
    static constexpr int publicChannelCount=int(ezmix::sessionChannelIds.size());
    static bool stripShown(int i) { return i>=0 && i<publicChannelCount; }
    // Re-read labels and order after a change: names, rack strip layout, controller pages.
    void applyLabels(){
        stems=labels.labelList();
        for(int i=0;i<strips.size();++i)strips[i]->setLabel(stems[i]);
        refreshRack();publishSurface();resized();repaint();
    }
    String resolveExePath(const String& exeOrPath)const{
        const auto it=exePaths.find(exeOrPath.trim().toLowerCase());
        if (it==exePaths.end()) return {};
        const auto& path=it->second;
        return isLocalProgramPath(path.toWideCharPointer()) ? path : juce::String{};
    }
    // Strips are views. Push the console arrays into one strip or all of them.
    void showStrip(int i){
        if(i<0||i>=strips.size())return;
        RackChannel::View v;
        v.personal=levels[i][MuteModel::personal];
        if (muted[i][MuteModel::personal]) v.mutedBuses=1 << MuteModel::personal;
        const auto chId=ChannelLabels::ids()[i];
        for(const auto& r:appRules.list())if(r.channel==chId)v.apps.push_back(r.exe);
        String iconSrc;
        for(const auto& app:v.apps){if(iconSrc.isNotEmpty())break;iconSrc=resolveExePath(app);}
        v.icon=iconCache.iconFor(iconSrc);
        rackIcons[i]=v.icon;
        strips[i]->setSpare(!stripShown(i));strips[i]->show(v);
        const auto controlId="public-"+chId;
        auto& fader=strips[i]->personalUi();
        fader.setTitle(stems[i]+" level");
        fader.setComponentID(controlId+"-level");
        auto& muteButton=strips[i]->personalMuteButton();
        muteButton.setTitle(stems[i]+" mute");
        muteButton.setComponentID(controlId+"-mute");
        muteButton.setTooltip(stems[i]+(muted[i][MuteModel::personal]?" unmute":" mute"));
    }
    void refreshRack(){for(int i=0;i<strips.size();++i)showStrip(i);refreshMixerPage();}
    // Screen order = StripOrder (a VIEW). The controller pages key on channel ID through ChannelLabels, never on this order.
    std::vector<int> viewOrder() const {
        std::vector<int> out;
        for (const auto& id : models.order.ids()) {
            const int channel=ChannelLabels::ids().indexOf(String(id));
            if (channel>=0 && stripShown(channel)) out.push_back(channel);
        }
        return out;
    }
    // A channel that is shown but not in the view order (a hidden slot that came back) goes to the end.
    void syncViewOrder() {
        for (int channel=0;channel<ChannelLabels::count;++channel)
            if (stripShown(channel)) models.order.append(ChannelLabels::ids()[channel].toStdString());
    }
    void moveOnScreen(int channel,int direction) {
        syncViewOrder();
        const auto id=ChannelLabels::ids()[channel].toStdString();
        const auto& ids=models.order.ids();
        auto from=int(std::find(ids.begin(),ids.end(),id)-ids.begin());
        if (from>=int(ids.size())) return;
        auto to=from+direction;
        while (to>=0 && to<int(ids.size())) {
            const int other=ChannelLabels::ids().indexOf(String(ids[size_t(to)]));
            if (other>=0 && stripShown(other)) break;
            to+=direction;
        }
        if (to<0 || to>=int(ids.size())) return;
        models.order.move(size_t(from),size_t(to));
        scheduleViewSave();
        resized();repaint();
    }
    ui::Tokens mixerTokens() const {
        auto tokens=currentTokens();
        if (getWidth()>0) {
            const int rackWidth=ui::ezs041ChromeRects[15].rect.getWidth()-shell::Rail::width-12;
            const bool hasChrome=ezs041 && shellLayout.has_value();
            const int railWidth=hasChrome ? shellLayout->bounds(ui::Ezs041RectId::rail).getWidth() : shell::Rail::width;
            const float scaleLimit=hasChrome ? float(shellLayout->scale) : 1.f;
            tokens.scale=jmin(scaleLimit,jmax(.56f,float(getWidth()-railWidth-12)/float(rackWidth)));
        }
        return tokens;
    }
    // Names of the output devices, read from the device bar's own lists (it already owns discovery).
    static StringArray itemTexts(ComboBox& box,int first=0) {
        StringArray out;
        for (int i=first;i<box.getNumItems();++i) out.add(box.getItemText(i));
        return out;
    }
    String endpointName(const String& id) const {
        if (id.isEmpty()) return {};
        const auto endpoints=data["audio"]["endpoints"];
        for (int i=0;i<endpoints.size();++i)
            if (endpoints[i]["id"].toString()==id) return endpoints[i]["name"].toString();
        if (deviceBar) for (int i=0;i<deviceBar->outputBox().getNumItems();++i)
            if (deviceBar->outputIdAt(i)==id) return deviceBar->outputBox().getItemText(i);
        return {};
    }


    void refreshMixerPage() {
        syncViewOrder();
        refreshPublicSessionAssignments();
        if (ezs041) updateStripMeters(0);
        scheduleViewSave();
    }
    // Every scroll bar in the window (mixer rack, App Settings, Themes, DSP tab) draws with the mixer look, so its colours
    // come from the active palette and never from the stock blue.
    static void forEachScrollBar(Component& root,const std::function<void(ScrollBar&)>& visit) {
        for (auto* child:root.getChildren()) {
            if (auto* bar=dynamic_cast<ScrollBar*>(child)) visit(*bar);
            forEachScrollBar(*child,visit);
        }
    }
    void applyScrollBarLook() {forEachScrollBar(*this,[this](ScrollBar& bar){bar.setLookAndFeel(&uiLook);});}
    void applyMixerLook() {
        const auto tokens=mixerTokens();
        uiLook.setTokens(tokens);
        appSettingsPage.setTokens(tokens,ezs041);
        if (tokens.reducedMotion) pageMotion.settle();
        if (ezs041) railView.setTokens(tokens);
        else railView.setLegacyTokens(tokens);
        setPublicRailNames();
        for (auto* strip:strips) strip->setMixerTokens(tokens);
        appView.setTokens(tokens);
        applyScrollBarLook();
    }


    static ui::MeterVisual meterVisual(const ezmix::MeterFrameEntry& entry) {
        using State=ui::MeterVisualState;
        if (!entry.available) return {{},entry.noApp?State::noApp:entry.stale?State::stale:State::unavailable,{}};
        ui::MeterVisual next;
        next.state=State::silent;
        const auto normalized=[](float db) {return jlimit(0.f,1.f,(db-ezmix::kMeterFloorDb)/-ezmix::kMeterFloorDb);};
        for (size_t i=0;i<next.lanes.size();++i) {
            const auto& lane=entry.lanes[i];
            next.lanes[i]={normalized(lane.peakDb),normalized(lane.holdDb),lane.present,lane.clip};
            if (lane.present && lane.peakDb>ezmix::kMeterFloorDb) next.state=State::active;
        }
        if (entry.key.signal==ezmix::MeterSignal::strip) next.description="Source level before send gain";
        if (entry.source==ezmix::MeterSource::endpoint) next.description=next.description.isEmpty()?"Endpoint level":next.description+"; Endpoint level";
        if (!entry.lanes[1].present) next.description+=(next.description.isEmpty()?"":"; ")+String("Mono level; Stereo unavailable");
        return next;
    }


    void refreshMeterBindings() {
        for (uint8_t slot=0;slot<publicChannelCount;++slot) {
            if (meterKeys[slot].generation) continue;
            meterKeys[slot]={ezmix::MeterSignal::strip,slot,++routeGeneration,{}};
            meterFeed.bind(slot,meterKeys[slot]);
        }
    }

    void meterServiceTick(uint64_t monotonicNs) {
        const auto elapsed=lastMeterService && monotonicNs>=lastMeterService
            ? float(monotonicNs-lastMeterService)*1.e-9f : 0.f;
        lastMeterService=monotonicNs;
        refreshMeterBindings();
        showAdoptedMutes();
        const bool blocked = publicSessions && publicSessions->recoverySaveBlocked();
        if (std::exchange(sessionRecoveryBlocked, blocked) != blocked && page == 4) repaint();
        if (publicSessions && publicSessions->takeWriteFailure()) {
            notice="Windows did not accept a volume change. Try the control again.";
            Logger::writeToLog(notice);
            repaint();
        }
        if (page == 4) showPublicApps();
        const auto levels=publicSessions ? publicSessions->levels() : ezmix::levelsFrom(previewSessionPeaks);
        for (uint8_t slot=0;slot<levels.size();++slot)
            meterFeed.publishObservation(ezmix::sessionObservation(slot,meterKeys[slot].generation,monotonicNs,levels[slot]));
        meterFeed.tick(monotonicNs,{});
        meterFrame=meterFeed.frame();
        updateStripMeters(0);
    }


    void updateStripMeters(double now) {
        (void)now;
        using State=ui::MeterVisualState;
        for (int i=0;i<strips.size();++i) {
            const auto source=meterVisual(meterFrame.entries[size_t(i)]);
            const auto send=[&](int bus) {
                if (muted[i][bus]) return ui::MeterVisual{{},State::muted,{}};
                return source;
            };
            strips[i]->setMeterVisuals(send(MuteModel::personal),{});
        }
    }
    bool dispatchHotkey(const std::string& id){
        if (id.rfind("mute:",0)==0) {
            const int channel=ChannelLabels::ids().indexOf(String(id.substr(5)));
            if (!stripShown(channel)) return false;
            pressMute(channel,false);
            return true;
        }
        return false;   // dsp:* actions run in the fallback GUI only
    }
    // Production only. Call after bindDeviceBar. Registers nothing when another EZ Sound window owns the lease.
public:
    void startShortcuts(){
        if (shortcuts || !persistAppearance) return;
        auto settings=std::make_unique<ezsound::hotkeys::HotkeySettings>(
            shell::persistedFrom(shellState),
            [this](const ezsound::hotkeys::Persisted& next){return shell::storeHotkeys(shellState,next);},
            [safe=Component::SafePointer<Console>(this)](const std::string& id){ if(safe) safe->dispatchHotkey(id); });
        settings->onlyActions([](const std::string& id){
            return id.rfind("mute:",0)==0;
        });
        settings->start();                      // notOwner is fine: nothing registers
        shortcuts=std::move(settings);
        appSettingsPage.setHotkeys(shortcuts.get());
        refreshMixerPage();                     // item 6: the App Settings page takes its layout from the same call
    }
    void stopShortcuts(){ appSettingsPage.setHotkeys(nullptr); shortcuts.reset(); }
private:
    // Strip mute buttons use the same model as the controller. Resend only the buses that changed.
    void pressMute(int i,bool flat){
        (void)flat;
        if (!stripShown(i)) return;
        auto& mute=muted[i][MuteModel::personal];
        mute=!mute;
        syncSend(i,MuteModel::personal,{},mute);
        showStrip(i);
    }
    DeviceBar* deviceBar = nullptr;
    micchain::MicChainSettings micSettings;
    var pendingPlaybackShape;
    shell::State shellState;
    shell::Rail railView;
    shell::AppSettingsPage appSettingsPage{shellState};
    ListBox list{"Audio items",this};
    NamedComboBox filter;
    TextButton mute{"Mute"},apply{"Set gain"},rescan{"Refresh"},dsp{"Open in old window"},probe{"Run signal test"};
    std::unique_ptr<ownaudio::Route> ownAudio;
    double nextOwnAudioRecovery = 0;
    double nextEqualizerRecovery = 0;   // the first tick after start, then every 4 s for a returned output
    bool startupRestorePending = ownaudio::startupWaitingRestores() != 0;
    std::unique_ptr<DspStudioTab> studio; // EZS-002: page 3, built on first open, engine off until DSP power on
    TextButton windowsMixer{"App assignments"};
    Slider gain;
    std::array<std::array<bool,6>,8> routes{};
    std::array<std::array<int,6>,8> levels{};
    std::array<std::array<std::atomic<float>,6>,8> liveGain{};
    EZPatchBay patchBay{[this](int i,int b){return liveGain[i][b].load();}};
    std::array<std::array<bool,6>,8> muted{};
    MuteModel muteModel{muted};
    std::array<bool,8> linked{};
    const bool hardwareBusy=false;
    void publishSurface() {}
    bool isMockSidecar() const { return false; }
    void tickSidecar() {}
    void refreshRelays(const var&) {}

    std::unique_ptr<ezmix::WindowsSessionVolume> publicSessions;
    bool sessionRecoveryBlocked{};
    bool savedAndRestored=false;
    ezmix::SessionAssignments publicAssignmentSnapshot;
    ezmix::SessionChannelPeaks previewSessionPeaks{};
    ezmix::ActiveApps previewApps;
    std::shared_ptr<const ezmix::ActiveApps> shownPublicApps;
    void showPublicApps(bool rulesChanged=false) {
        if (!publicSessions) {
            appView.setActivity(previewApps);
            return;
        }
        auto snapshot=publicSessions->activeApps();
        if (rulesChanged || snapshot!=shownPublicApps) {
            appView.setActivity(*snapshot);
            shownPublicApps=std::move(snapshot);
        }
    }
    ezmix::AdoptedMuteView adoptedMuteView;
    // A button shows Unmute for an app that an earlier run left muted. This is not a change to save.
    void showAdoptedMutes() {
        if (!publicSessions) return;
        adoptedMuteView.update(publicSessions->adoptedMutes(),[this](int channel,bool mute){
            muted[channel][MuteModel::personal]=mute;
            showStrip(channel);
        });
    }
    void refreshPublicSessionAssignments() {
        ezmix::SessionAssignments rules;
        for (const auto& rule : appRules.list())
            if (stripShown(ChannelLabels::ids().indexOf(rule.channel))) rules.emplace(rule.exe.toStdString(),rule.channel.toStdString());
        if (publicAssignmentSnapshot==rules) return;
        publicAssignmentSnapshot=std::move(rules);
        if (publicSessions) publicSessions->setAssignments(publicAssignmentSnapshot);
        showPublicApps(true);
        for (int i=0;i<strips.size();++i) showStrip(i);
    }
    // The levels and mutes that the user set. A channel without a saved value leaves Windows alone.
    ChannelStateFile channelState{ChannelLabels::ids()};
    ViewSaver channelStateSaver;
    void saveChannelState(bool closing) {
        if (!persistAppearance) return;
        channelStateSaver.stopTimer();
        const auto result=channelState.save(mix::ChannelState::Clock::now(),closing);
        if (result==mix::ChannelState::SaveResult::reportFailure) {
            notice="Could not save your channel levels.";
            Logger::writeToLog(notice);
            repaint();
        }
        if (!closing && channelState.levels().dirty()) channelStateSaver.startTimer(500);
    }
    void loadChannelState() {
        if (!persistAppearance) return;
        channelStateSaver.save=[this]{saveChannelState(false);};
        channelState.load();
        for (int i=0;i<strips.size();++i) {
            if (!stripShown(i)) continue;
            const auto saved=channelState.levels().get(ChannelLabels::ids()[i].toStdString());
            if (saved.level) levels[i][MuteModel::personal]=*saved.level;
            if (saved.mute) muted[i][MuteModel::personal]=*saved.mute;
            if (saved.mute) adoptedMuteView.choose(i);
            if (publicSessions && (saved.level || saved.mute))
                publicSessions->setChannel(ezmix::sessionChannelIds[size_t(i)],
                    {saved.level ? std::optional<float>(*saved.level/100.f) : std::nullopt,saved.mute});
            showStrip(i);
        }
    }
    void noteChannelEdit(int channel, std::optional<int> level, std::optional<bool> mute) {
        if (!persistAppearance) return;
        const auto id=ChannelLabels::ids()[channel].toStdString();
        const auto now=mix::ChannelState::Clock::now();
        if (level) channelState.levels().setLevel(id,*level,now);
        if (mute) channelState.levels().setMute(id,*mute,now);
        if (channelState.levels().dirty() && !channelStateSaver.isTimerRunning()) channelStateSaver.startTimer(500);
    }
    void adjustLevel(int i,int b,int target){
        if (i < 0 || i >= static_cast<int>(levels.size()) || b < 0 || b >= 6) return;
        const int next=jlimit(0,100,target);
        if (!stripShown(i) || b!=MuteModel::personal) return;
        levels[i][b]=next;
        syncSend(i,b,next,{});
    }
    void syncSend(int i,int b,std::optional<int> level={},std::optional<bool> mute={}){
        if (!stripShown(i) || b!=MuteModel::personal) return;
        if (level || mute) {
            if (mute) adoptedMuteView.choose(i);
            noteChannelEdit(i,level,mute);
            if (publicSessions) {
                const auto id=ezmix::sessionChannelIds[size_t(i)];
                publicSessions->setChannel(id,{level ? std::optional<float>(*level/100.f) : std::nullopt,mute});
            }
        }
        showStrip(i);
        if (ezs041) updateStripMeters(0);
    }
    var makeProfile() const {
        auto v=patchBay.assignments();
        Array<var> enabled,gains,mutes,links;
        for(auto value:linked)links.add(value);
        for(int i=0;i<8;++i)for(int b=0;b<6;++b){
            enabled.add(routes[i][b]);gains.add(levels[i][b]);mutes.add(muted[i][b]);
        }
        auto* d=v.getDynamicObject();
        d->setProperty("version",profile::version);
        d->setProperty("mutes",mutes);d->setProperty("links",links);
        d->setProperty("enabled",enabled);d->setProperty("gains",gains);
        d->setProperty("channels",labels.snapshot());
        d->setProperty("listeningPresets",deviceBar ? deviceBar->listeningPresets() : devices::Presets{File()}.snapshot());
        d->setProperty("activeListeningPreset",deviceBar ? deviceBar->activeListeningPreset() : String());
        d->setProperty("micChain",JSON::parse(String(micchain::micChainToJson(micSettings))));
        d->setProperty("channelEq",JSON::parse(String(patchBay.channelEq().toJson())));
        const auto shape=studio?studio->playbackShape():pendingPlaybackShape;
        if (!shape.isVoid()) d->setProperty("playbackShape",shape);
        return v;
    }

    bool restoreProfile(const String& text) {
        profile::Settings state;
        if (!profile::parse(text,state))
            return false;
        const auto& v=state.document;
        const int revision=int(v["version"]);
        if (v.hasProperty("playbackShape")) {
            pendingPlaybackShape=v["playbackShape"];
            if (studio) studio->restorePlaybackShape(pendingPlaybackShape);
        }
        if (revision==profile::version) {
            for (const auto& row : *v["channels"].getArray()) {
                const int channel=ChannelLabels::ids().indexOf(row["id"].toString());
                if (!stripShown(channel)) continue;
                labels.setLabel(channel,row["label"].toString(),false);
                labels.setIconPath(channel,row["icon"].toString(),false);
            }
        }
        jassert(MessageManager::getInstance()->isThisTheMessageThread());
        for (int i=0;i<publicChannelCount;++i) {
            constexpr int bus=MuteModel::personal;
            const int k=i*6+bus;
            levels[i][bus]=int(v["gains"][k]);
            const auto mute=revision>=2 ? std::optional<bool>(bool(v["mutes"][k])) : std::nullopt;
            if (mute) muted[i][bus]=*mute;
            syncSend(i,bus,levels[i][bus],mute);
        }
        applyLabels();
        if (deviceBar) deviceBar->refresh();
        return true;
    }

    StringArray buses{"Personal","Audience","Voice chat","VOD 1","VOD 2","VOD 3"},busKeys{"personal","audience","voice_chat","vod1","vod2","vod3"};
    ChannelLabels labels{!discoverAudio || isMockSidecar()?File():ChannelLabels::defaultFile()};
    ExeIconCache iconCache;
    std::array<Image,ChannelLabels::count> rackIcons{};
    std::map<String,String> exePaths;
    apps::RuleSet appRules{!discoverAudio || isMockSidecar()?File():apps::RuleSet::defaultFile()}; apps::AssignmentsView appView{appRules,labels};
    StringArray stems=labels.labelList();
    StringArray tabs{"","","","Sound Enhancer"};
    int page=0; bool gainDirty=false;bool running=false,ready=false,motion=true,editing=false;
    String err,notice,filterId,selectedId,lastTest;
    var data; std::vector<Entry> entries;
    std::vector<String> filterIds;
    juce::Rectangle<int> rail,body,hero,table,inspector,grid,routingCard;
    int routingRowHeight=34, routingToolsY=390;
    std::array<float,64> history{}; int historySamples=0;
    float peak=0; double last=0,lastVendorCheck=0; int selected=-1;
    ThreadPool jobs{1};
#if EZ_EQUALIZER
    EqualizerDriverSetup installFxSound{eqdefault::keepOutputsAroundInstall};
    bool fxsoundAvailable=false;
    bool showFxSoundInstall() const { return page==3 && persistAppearance && discoverAudio && !fxsoundAvailable; }
#endif
    // EZS-002: the DSP tab is built the first time page 3 opens. Building it starts no audio engine.
    void openStudio() {
        if (studio) { studio->ensureView(); return; }
        const auto favorites=persistAppearance ? appearanceFile().getSiblingFile("favorite-presets.json") : File{};
        studio=std::make_unique<DspStudioTab>(favorites,persistAppearance ? &ownAudio : nullptr);
        if (auto* power=byName(*studio,"DSP power")) power->setComponentID("public-equalizer-power");
        addChildComponent(*studio);
        applyScrollBarLook();
        studio->ensureView();
        if (!pendingPlaybackShape.isVoid()) studio->restorePlaybackShape(pendingPlaybackShape);
    }
    void selectPage(int i){
        if (i!=3 && i!=4 && i!=9) return;
#if !EZ_EQUALIZER
        if (i==3) return;
#endif
        page=i;
        if (page==3) openStudio();
        if (page==4) refreshRack();
        selectedId.clear();selected=-1;notice.clear();
        railView.setPage(page);
        if(page>=7)refreshShellPages();
        refreshEntries();resized();repaint();
        if (page == 4) pageMotion.show(rackViewport,mixerTokens());
        else if (page == 9) pageMotion.show(appSettingsPage,mixerTokens());
#if EZ_EQUALIZER
        else if (page==3 && studio && !showFxSoundInstall()) pageMotion.show(*studio,mixerTokens());
#endif
        if (guide.isVisible()) guide.toFront(false);
    }
    void setPublicRailNames() {
        auto& mixer=railView.button(4);
        mixer.setComponentID("public-mixer");
        mixer.setTitle("Mixer");
        auto& equalizer=railView.button(3);
        equalizer.setComponentID("public-equalizer");
        equalizer.setTitle("Equalizer");
    }
    // The first-start guide (FirstStartGuide.h). The console only says which controls each step points at.
    tour::FirstStartGuide guide;
    int guideReturnPage=4;
    juce::Point<int> guideReturnView;
    void setupGuide() {
        addChildComponent(guide);
        guide.setExplicitFocusOrder(3);
        guide.reveal=[this](int step){return showGuideTargets(step);};
        guide.focusHome=[this]{
            railView.button(page).grabKeyboardFocus();
        };
        guide.onClosed=[this]{
            if (page!=guideReturnPage) selectPage(guideReturnPage);
            rackViewport.setViewPosition(guideReturnView);
        };
        appSettingsPage.onShowGuide=[this]{
            guideReturnPage=page;
            guideReturnView=rackViewport.getViewPosition();
            guide.open();
        };
        guide.openIfOwed();
    }
    tour::FirstStartGuide::Targets showGuideTargets(int step) {
        if (step<3 && page!=4) selectPage(4);
        guide.setTokens(mixerTokens());
        if (step==3) {
            auto& enhancer=railView.button(shell::Rail::enhancer);
            return {{&enhancer,[&enhancer]{return enhancer.getName();}}};
        }
        if (step==4) {
            auto& settings=railView.button(shell::Rail::appSettings);
            return {{&settings,[&settings]{return settings.getTitle().isEmpty()?settings.getButtonText():settings.getTitle();}}};
        }
        tour::FirstStartGuide::Targets targets;
        if (step==0) {
            auto& heading=appView.appHeading();
            scrollRackTo({{&appView, {}}});
            return {{&heading,[&heading]{return heading.getText();}}};
        } else if (step==1) {
            auto* strip=strips[ChannelLabels::ids().indexOf("music")];
            targets={{&strip->headerComponent(), [strip] { return strip->drawnTitle(); }}};
        } else {
            auto* strip=strips[ChannelLabels::ids().indexOf("music")];
            auto* mute=dynamic_cast<ui::MixerSend*>(&strip->personalMuteButton());
            targets={{&strip->personalUi(),[strip]{return strip->drawnTitle();}},
                     {mute,[mute]{return mute!=nullptr?mute->caption():String();}}};
        }
        scrollRackTo(targets);
        return targets;
    }
    // Moves the mixer page as little as needed to show the controls.
    void scrollRackTo(const tour::FirstStartGuide::Targets& targets) {
        juce::Rectangle<int> wanted;
        for (const auto& entry:targets) {
            auto* target=entry.control.getComponent();
            if (target==nullptr) continue;
            const auto area=rackContents.getLocalArea(target,target->getLocalBounds());
            wanted=wanted.isEmpty()?area:wanted.getUnion(area);
        }
        if (wanted.isEmpty()) return;
        wanted=wanted.expanded(8);
        const auto view=rackViewport.getViewArea();
        auto at=view.getPosition();
        if (wanted.getRight()>view.getRight()) at.x=wanted.getRight()-view.getWidth();
        if (wanted.getX()<at.x) at.x=wanted.getX();
        if (wanted.getBottom()>view.getBottom()) at.y=wanted.getBottom()-view.getHeight();
        if (wanted.getY()<at.y) at.y=wanted.getY();
        rackViewport.setViewPosition(at);
    }
    void refreshShellPages(){
        appSettingsPage.setVersion(ProjectInfo::versionString);
        StringArray names;for(int i=0;i<publicChannelCount;++i)names.add(stems[i]);
        if(page==9){
            StringArray channelIds;for(int i=0;i<publicChannelCount;++i)channelIds.add(ChannelLabels::ids()[i]);
            appSettingsPage.setLayout(channelIds,names);
        }
    }
    void enableControls(){
        bool valid=selected>=0 && selected<int(entries.size()) && page==0;
        var row=valid?entries[selected].data:var();
        apply.setEnabled(valid && !editing && row.hasProperty("gain"));
        mute.setEnabled(valid && !editing && row.hasProperty("muted"));
        gain.setEnabled(valid && !editing && row.hasProperty("gain"));
        mute.setButtonText(bool(row["muted"])?"Unmute":"Mute");
    }
    void read(){
        if(!discoverAudio || running || editing)return;
        running=true;Component::SafePointer<Console> safe(this);
        jobs.addJob([safe]{
            auto result=bj::discoverMixer();
            // Check the endpoint's driver identity, which survives an endpoint rename.
#if EZ_EQUALIZER
            bool hasFxSound=false;
            const auto endpoints=result["audio"]["endpoints"];
            for (int i=0;i<endpoints.size() && !hasFxSound;++i) {
                const auto endpoint=endpoints[i];
                if (endpoint["flow"].toString()!="playback") continue;
                const auto id=endpoint["id"].toString();
                hasFxSound=ez::endpoint::driverForWindowsEndpoint(id.toWideCharPointer())==ez::endpoint::Driver::fxSound;
            }
            MessageManager::callAsync([safe,result,hasFxSound]{
#else
            MessageManager::callAsync([safe,result]{
#endif
                if(!safe)return;auto& s=*safe.getComponent();s.running=false;
                if(bool(result["ok"])){s.data=result;s.ready=true;s.err.clear();s.refreshEntries();}
                else s.err=result["error"].toString();
#if EZ_EQUALIZER
                if (s.fxsoundAvailable!=hasFxSound) {
                    s.fxsoundAvailable=hasFxSound;
                    s.resized();
                }
#endif
                s.enableControls();s.repaint();
            });
        });
    }
    void editSelected(bool isMute){
        if(selected<0 || selected>=int(entries.size()) || editing)return;
        auto row=entries[selected];var value=isMute?var(!bool(row.data["muted"])):var(gain.getValue()/100.);
        editing=true;enableControls();
        Component::SafePointer<Console> safe(this);
        jobs.addJob([safe,row,value,isMute]{
            auto result=bj::setSession(row.endpoint,row.id,isMute,value);
            MessageManager::callAsync([safe,result]{
                if(!safe)return;auto& s=*safe.getComponent();s.editing=false;
                if(bool(result["ok"])){s.err.clear();s.gainDirty=false;s.notice="Session updated";s.data.getDynamicObject()->setProperty("audio",result["audio"]);s.refreshEntries();}
                else s.err=result["error"].toString();
                s.enableControls();s.repaint();
            });
        });
    }
    void refreshEntries(){
        auto old=selectedId;entries.clear();
        auto endpoints=data["audio"]["endpoints"];std::vector<String> ids{""};StringArray names{"All playback devices"};
        refreshPublicSessionAssignments();
        previewSessionPeaks={};
        previewApps.clear();
        float highest=0;bool pathLearned=false;
        for(int i=0;i<endpoints.size();i++){
            auto ep=endpoints[i];auto id=ep["id"].toString(),name=ep["name"].toString();
            if(ep["flow"].toString()!="playback")continue;
            ids.push_back(id);names.add(name);auto sessions=ep["sessions"];
            for(int j=0;j<sessions.size();j++){auto s=sessions[j];float p=float(s["peak"]);highest=jmax(highest,p);
                if (!publicSessions) {
                    const auto exe=apps::normalizeExe(s["app"].toString());
                    if (!bool(s["systemSounds"]))
                        ezmix::addActiveApp(previewApps,exe,s["path"].toString(),p);
                    const auto id=bool(s["systemSounds"]) ? String("system") : appRules.channelOf(exe);
                    const auto channel=ezmix::sessionChannelIndex(id.toStdString());
                    if (channel) {
                        auto& peak=previewSessionPeaks[*channel];
                        peak=jmax(peak.value_or(0.f),p);
                    }
                }
                auto appName=s["app"].toString(),appPath=s["path"].toString();
                if(appName.isNotEmpty()&&appPath.isNotEmpty()){
                    auto key=appName.toLowerCase();
                    if(exePaths[key]!=appPath){exePaths[key]=appPath;pathLearned=true;}
                }
                if(page!=0 || (filterId.isNotEmpty() && filterId!=id))continue;
                auto title=appName;if(title.isEmpty())title="Process "+s["pid"].toString();
                entries.push_back({s["id"].toString(),id,title,name,s});
            }
        }
        if (page==4 && pathLearned) for (int i=0;i<strips.size();++i) showStrip(i);
        if (!publicSessions) meterServiceTick(ezmix::meterClockNs());
        if(ids!=filterIds && !filter.isPopupActive()){filterIds=ids;filter.clear(dontSendNotification);int match=1;
            for(int i=0;i<names.size();i++){filter.addItem(names[i],i+1);if(ids[i]==filterId)match=i+1;}
            if(match==1 && filterId.isNotEmpty()){filterId.clear();refreshEntries();return;}
            filter.setSelectedId(match,dontSendNotification);}
        if(page==0)std::stable_sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){
            if(bool(a.data["active"])!=bool(b.data["active"]))return bool(a.data["active"]);
            if(a.title!=b.title)return a.title.compareIgnoreCase(b.title)<0;
            return a.id<b.id;
        });
        peak=jlimit(0.f,1.f,highest);std::rotate(history.begin(),history.begin()+1,history.end());history.back()=peak;
        historySamples=jmin(historySamples+1,int(history.size()));
        int idx=-1;for(int i=0;i<int(entries.size());i++)if(entries[i].id==old){idx=i;break;}
        if(idx<0 && !entries.empty())idx=0;
        list.updateContent(); bool changed=idx>=0 && entries[idx].id!=old;
        selected=idx;selectedId=idx>=0?entries[idx].id:String();
        list.selectRow(idx,true,false);if(idx<0)list.deselectAllRows();
        if(idx>=0 && (changed || (!gain.isMouseButtonDown() && !gain.hasKeyboardFocus(true) && !gainDirty)))gain.setValue(roundToInt(double(entries[idx].data["gain"])*100),dontSendNotification);
        enableControls();list.repaint();
    }
    int getNumRows() override{return int(entries.size());}
    void selectedRowsChanged(int i) override{
        if(i<0 || i>=int(entries.size()))return;
        bool changed=selectedId!=entries[i].id;selected=i;selectedId=entries[i].id;
        if(changed)gainDirty=false;
        if(changed)gain.setValue(roundToInt(double(entries[i].data["gain"])*100),dontSendNotification);
        enableControls();repaint();
    }
    void paintListBoxItem(int i,Graphics& g,int w,int h,bool chosen) override{
        if(i<0||i>=int(entries.size()))return;auto& e=entries[i];auto r=juce::Rectangle<int>(0,0,w,h).reduced(1,2);
        const auto& t = style.lookTokens();
        const auto rowFill = chosen ? t.selectedRowFill : panel();
        const auto rowText = chosen ? t.selectedRowText : pale();
        g.setColour(rowFill);g.fillRoundedRectangle(r.toFloat(),5);
        if(chosen){g.setColour(mint());g.fillRoundedRectangle(1,8,3,float(h-16),1);}
        auto col=page==2?amber():mint();
        auto name=e.title.upToFirstOccurrenceOf(".",false,true);if(name.isEmpty())name=e.title;
        const auto badgeFill = rowFill.interpolatedWith(col,.14f);
        g.setColour(badgeFill);g.fillRoundedRectangle(12,9,32,32,6);
        style.text(g,name.substring(0,2).toUpperCase(),{12,9,32,32},16,
                   chosen ? t.selectedRowText : col,true,Justification::centred);
        style.text(g,e.title,{54,4,w-155,22},17,rowText);
        style.text(g,e.detail,{54,25,w-143,19},14,chosen ? rowText : quiet());
        if(page==0){
            int v=roundToInt(double(e.data["gain"])*100);
            style.text(g,bool(e.data["muted"])?"Muted":String(v)+"%",{w-91,7,72,17},15,rowText,true,Justification::centredRight);
            float level=jlimit(0.f,1.f,float(e.data["peak"]));for(int k=0;k<14;k++){
                g.setColour(k<roundToInt(level*14)?mint():line());g.fillRect(w-87+k*5,32,3,8);}
        } else style.text(g,e.detail.toUpperCase(),{w-97,0,85,h},12,chosen ? rowText : col,true,Justification::centredRight);
    }
    void testGraph(){
        auto obj=[](){return var(new DynamicObject());};auto spec=obj();Array<var> sources;
        for(int i=0;i<8;i++){auto s=obj(),map=obj();Array<var> signal;
            for(int j=0;j<8;j++)signal.add(i==j?.5:0.);
            s.getDynamicObject()->setProperty("id",stems[i]);s.getDynamicObject()->setProperty("samples",signal);
            for(int b=0;b<6;b++){auto send=obj();auto*d=send.getDynamicObject();d->setProperty("routed",routes[i][b]);d->setProperty("gain_percent",levels[i][b]);d->setProperty("muted",muted[i][b]);map.getDynamicObject()->setProperty(busKeys[b],send);}
            s.getDynamicObject()->setProperty("routes",map);sources.add(s);}
        spec.getDynamicObject()->setProperty("channels",1);spec.getDynamicObject()->setProperty("sources",sources);
        auto result=bj::renderFixture(JSON::toString(spec));int count=0;bool ok=bool(result["ok"]);
        for(int i=0;i<8;i++)for(int b=0;b<6;b++){if(routes[i][b]&&!muted[i][b])++count;ok=ok && std::abs(double(result["outputs"][Identifier(busKeys[b])][i])-(routes[i][b]&&!muted[i][b]?levels[i][b]*.005:0.))<1e-6;}
        lastTest=ok?String(count)+" enabled sends verified across six buses":"Signal test failed";repaint();
    }
    double nextMotionPoll=0;
    void applyMotionPreference(bool enabled) {
        if (motion==enabled && controlMotion==enabled) return;
        motion=enabled;
        controlMotion=enabled;
        characterSlot.refreshAnimation();
        style.applyTheme();
        applyMixerLook();
        if (!enabled) { themeMotion.settle(); dialogMotion.settle(); }
        if (isTimerRunning())
            startTimerHz(motion?20:10);
        repaint();
    }
    void readMotionPreference() {
        BOOL enabled=FALSE;
        if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0))
            applyMotionPreference(enabled!=FALSE);
    }
    void retryOwnAudioRecovery() {
        if (startupRestorePending) {
            if (!ownAudio) ownAudio = makeOwnAudioRoute();
            startupRestorePending = false;
        }
        if (ownAudio && ownAudio->state().waitingRestores) ownAudio->retryWaitingRestores();
    }

    void timerCallback() override{
        refreshPublicSessionAssignments();
        if(shortcuts){shortcuts->refresh();appSettingsPage.refreshHotkeyStatus();}
        const auto motionNow=Time::getMillisecondCounterHiRes();
        if (persistAppearance && discoverAudio && motionNow >= nextOwnAudioRecovery) {
            nextOwnAudioRecovery = motionNow + 250;
            if (ownAudio || startupRestorePending) retryOwnAudioRecovery();
        }
        if (persistAppearance && discoverAudio && motionNow >= nextEqualizerRecovery) {
            nextEqualizerRecovery = motionNow + 4000;
            eqdefault::windowsDefault().recoverAtStartup();
        }
        if (motionNow>=nextMotionPoll) {
            nextMotionPoll=motionNow+1000;
            readMotionPreference();
        }
        auto now=Time::getMillisecondCounterHiRes();
        if (now-last>1500 && !running && !editing) {last=now;read();}
    }
public:
    explicit Console(StringArray mockCommand={},bool readAudio=true,bool rememberAppearance=false,bool modern=false)
         :
          discoverAudio(readAudio && !strictOffline()),
        // The constructor argument stays available to the offline callers.
          ezs041(modern || rememberAppearance) {
        (void)mockCommand;
        // Decide before anything is written whether this is a first start. Offline checks persist nothing.
        guide.begin(rememberAppearance && !String(GetCommandLineW()).contains("--mixer") ? dataFolder() : File());
        setLookAndFeel(&style);setName("EZ Sound workspace");setOpaque(true);
#if EZ_EQUALIZER
        addChildComponent(installFxSound);
#endif
        controlMotion=motion;
        if (discoverAudio && !isMockSidecar() && !ezs041FixtureMode()) readMotionPreference();
        setupAppearance(rememberAppearance);
        loadViewState();
        railView.onPage=[this](int target){selectPage(target);};
        addAndMakeVisible(railView);
        addChildComponent(appSettingsPage);
        if (ezs041) railView.setVersion(ProjectInfo::versionString);
        for (auto& row : levels) row.fill(100);
        for (int i=0;i<publicChannelCount;++i) routes[i][MuteModel::personal]=true;
        rackViewport.setViewedComponent(&rackContents, false);
        if (ezs041) {
            rackViewport.setWantsKeyboardFocus(false);
            rackViewport.getHorizontalScrollBar().setWantsKeyboardFocus(false);
            rackViewport.getVerticalScrollBar().setWantsKeyboardFocus(false);
            railView.setComponentID(ezs041FocusOrder[2]);
            railView.setExplicitFocusOrder(1);
            rackViewport.setComponentID(ezs041FocusOrder[3]);
            rackViewport.setExplicitFocusOrder(2);
            rackContents.setComponentID(ezs041FocusOrder[4]);
            appSettingsPage.setExplicitFocusOrder(2);
        }
        rackViewport.setScrollBarsShown(true, false);
        rackViewport.setScrollBarThickness(12);
        rackViewport.getHorizontalScrollBar().setAutoHide(!EZ_PERSONAL);
        rackViewport.getVerticalScrollBar().setAutoHide(!EZ_PERSONAL);
        addChildComponent(rackViewport);
        for(int i=0;i<publicChannelCount;++i){
            // Artwork follows channel identity even when the user renames or reorders a source.
            static const StringArray artOrder{"mic","game","chat","music","system","browser","aux1","aux2"};
            const int artwork=artOrder.indexOf(ChannelLabels::ids()[i]);
            auto* strip=strips.add(new RackChannel(stems[i],ChannelLabels::ids()[i],artwork));
            strip->moveView=[this,i](int d){moveOnScreen(i,d);};                  // screen order only
            strip->setGain=[this,i](int bus,int level){adjustLevel(i,bus,level);};
            strip->muteBus=[this,i](int bus){if (bus==MuteModel::personal) pressMute(i,false);};
            strip->setEzs041Layout();
            strip->audienceUi().setVisible(false);
            strip->audienceMuteButton().setVisible(false);
            strip->linkButton().setVisible(false);
            strip->setStripToolsVisible(false);
            strip->personalUi().getMeter().onClearClip=[this,i](int lane){meterFeed.clearClip(uint8_t(i),lane);};
            strip->acceptsApp=apps::AssignmentsView::acceptsDrop;
            strip->onAppDrop=[this,i](const var& item){appView.dropApp(item,i);};
            appView.attachStrip(i,*strip);
            rackContents.addAndMakeVisible(strip);
        }
        rackContents.addAndMakeVisible(appView);
        appView.onLayout=[this]{if(getWidth()>0)resized();};
        appView.onRulesChanged=[this]{refreshPublicSessionAssignments();};
        if (!viewLoaded)
            for (const auto id : ezmix::sessionChannelIds) {
                auto order=models.order.ids();
                const auto found=std::find(order.begin(),order.end(),std::string(id));
                if (found==order.end()) models.order.append(std::string(id));
                else models.order.move(size_t(found-order.begin()),order.size()-1);
            }
        syncViewOrder();

        CharacterSlot::useBundledArt();
        ui::Icon::setAssetRoot(bundledArt(""),bundledArt("lucide"));   // icons/lucide/<name>.svg first, then the flat lucide folder
        rackContents.setLookAndFeel(&uiLook);
        appSettingsPage.setLookAndFeel(&uiLook);
        addChildComponent(characterSlot);
        changeTheme(themeIndex);
        if (discoverAudio && !ezs041FixtureMode()) publicSessions=std::make_unique<ezmix::WindowsSessionVolume>(
            dataFolder().getChildFile("session-journal.txt").getFullPathName().toWideCharPointer());
        refreshPublicSessionAssignments();
        loadChannelState();
        if (publicSessions) {
            publicSessions->setAssignments(publicAssignmentSnapshot);
            publicSessions->start();
        }
        setSize(1160,778);
        selectPage(4);
        if (discoverAudio) {
            meterTimer.startTimerHz(60);
            read();
            startTimerHz(motion?20:10);
        }
        setupGuide();
    }
    bool checkSourceAudio() {
        auto& eqBank = patchBay.channelEq();
        mix::ChannelEqParams params;
        params.bands[0]={micchain::EqBandType::Bell,true,1000.0f,6.0f,1.0f};
        eqBank.setParams(3,params);
        eqBank.setParams(ChannelLabels::micIndex,params);
        patchBay.prepareProcessors(false);
        constexpr int frames=480;
        std::array<float,frames*2> source{};
        for (int i=0;i<frames;++i) {
            source[i*2]=0.25f*std::sin(float(i)*MathConstants<float>::twoPi/48.f);
            source[i*2+1]=source[i*2]*0.5f;
        }
        auto game=source, music=source, mic=source;
        patchBay.processSource(3,game.data(),frames);
        patchBay.processSource(2,music.data(),frames);
        patchBay.processSource(ChannelLabels::micIndex,mic.data(),frames);
        patchBay.tickMeter(.01f);
        const auto gameMeter=patchBay.meterReading(3);
        const auto musicMeter=patchBay.meterReading(2);
        const auto stereo=patchBay.stereoMeterReading(2);
        if (std::abs(stereo[0].peakDb-stereo[1].peakDb-6.0206f) > .02f ||
            game==source || music!=source || mic!=source ||
            gameMeter.peakDb-musicMeter.peakDb < 5.5f || gameMeter.rmsDb-musicMeter.rmsDb < 5.f) {
            std::puts("FAIL source-audio-check: software source isolation or post-EQ stereo meter");
            return false;
        }
        micchain::MicChainSettings configured;
        for (auto& bypass : configured.bypass) bypass=true;
        configured.bypass[int(micchain::Stage::Gain)]=false;
        configured.gainDb=6.f;
        patchBay.setMicSettings(configured);
        patchBay.prepareProcessors(true);
        auto processedMic=source, unaffected=source;
        patchBay.processSource(ChannelLabels::micIndex,processedMic.data(),frames);
        patchBay.processSource(2,unaffected.data(),frames);
        const float expected=std::pow(10.f,6.f/20.f);
        if (unaffected!=source || std::abs(processedMic[24]-source[24]*expected)>.0001f ||
            std::abs(processedMic[25]-source[25]*expected)>.0001f) {
            std::puts("FAIL source-audio-check: enabled mic chain must apply gain only to the mic");
            return false;
        }
        patchBay.prepareProcessors(false);
        auto dryMic=source;
        patchBay.processSource(ChannelLabels::micIndex,dryMic.data(),frames);
        if (dryMic!=source) {
            std::puts("FAIL source-audio-check: disabled mic chain must preserve samples");
            return false;
        }
        if (!MicEditor::check()) {
            std::puts("FAIL source-audio-check: native microphone stage editor");
            return false;
        }
        return true;
    }

    ~Console() override{
        saveAndRestore();
        forEachScrollBar(*this,[](ScrollBar& bar){bar.setLookAndFeel(nullptr);});
        rackContents.setLookAndFeel(nullptr);
        appSettingsPage.setLookAndFeel(nullptr);
        jobs.removeAllJobs(true,3000);
        list.setModel(nullptr);
        setLookAndFeel(nullptr);
    }
    // The save and restore of a close. It runs once: at the end of a Windows session or in the destructor.
    void saveAndRestore(std::chrono::milliseconds restoreLimit=ezmix::WindowsSessionVolume::closeLimit) {
        stopTimer();
        meterTimer.stopTimer();
        if (std::exchange(savedAndRestored,true)) return;
        // Windows gets its old output back first; the session restores use what is left of the time limit.
        if (persistAppearance && discoverAudio) {
            const auto began=std::chrono::steady_clock::now();
            if (!eqdefault::windowsDefault().giveBack(true)) Logger::writeToLog("Could not restore the Windows output.");
            const auto spent=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-began);
            restoreLimit=spent<restoreLimit ? restoreLimit-spent : std::chrono::milliseconds(0);
        }
        saveChannelState(true);
        saveViewNow();
        if (publicSessions && !publicSessions->stop(restoreLimit)) Logger::writeToLog("Could not restore every Windows session.");
        stopShortcuts();
    }
    void stopEqualizerEngine() { if (studio) studio->stopDspEngine(); }
    bool requestWindowClose(){
        // Save the levels while the window can still report a failure.
        saveChannelState(true);
        const bool levelsUnsaved=persistAppearance && channelState.levels().dirty();
        const bool viewOk=saveViewNow();
        if (viewOk && !levelsUnsaved) return true;
        String message=viewOk ? String() : viewSaveError;
        if (levelsUnsaved) message="Could not save your channel levels.\n"+message;
        message<<"\n\nQuit anyway?";
        const auto* peer=getPeer();
        const bool quit=MessageBoxW(peer ? static_cast<HWND>(peer->getNativeHandle()) : nullptr,
                                    message.toWideCharPointer(),L"Unsaved mixer changes",
                                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING)==IDYES;
        if (!quit && levelsUnsaved) channelStateSaver.startTimer(500);
        return quit;
    }
    // The first control of the mixer takes the keyboard. A control that has it keeps it, and so does the open guide.
    void focusMixer() {
        if (!guide.isVisible() && rackContents.isShowing()) rackContents.grabKeyboardFocus();
    }

    bool checkControl(const String& which);
    bool checkDspControl() { return false; }
    bool checkDockedEffects(FxProView& view) {
        const auto original = getLocalBounds();
        bool ok=true;
        const auto originalLayout = shellLayout;
        for (const auto& size : {juce::Point<int>{835,640}, juce::Point<int>{1160,778}, juce::Point<int>{1672,940}}) {
            resizePublicCheckFrame(size);
            const auto* fx=byName(view,"Effects");
            const auto* eq=byName(view,"Equalizer");
            const auto* pads=byName(view,"Sound pads");
            const auto content = view.getLocalBounds().reduced(12, 8);
            const bool stacked = size.x == 835;
            const bool panelsFit = !pads && fx && eq && fx->isVisible() && eq->isVisible() &&
                content.contains(fx->getBounds()) && content.contains(eq->getBounds()) &&
                !fx->getBounds().isEmpty() && !eq->getBounds().isEmpty() &&
                !fx->getBounds().intersects(eq->getBounds()) && eq->getX() == content.getX() &&
                fx->getRight() == content.getRight() &&
                (stacked ? eq->getRight() == content.getRight() && fx->getX() == content.getX() &&
                           eq->getBottom() < fx->getY()
                         : eq->getY() == fx->getY() && eq->getHeight() == fx->getHeight() &&
                           eq->getRight() < fx->getX() && fx->getWidth() >= 400);
            ok=ok && panelsFit && view.checkEffectsLayout() && !byName(view,"flipButton");
        }
        setSize(original.getWidth(),original.getHeight());
        restorePublicCheckLayout(originalLayout);
        return ok;
    }
    void resizePublicCheckFrame(Point<int> size) {
        const auto layout = ui::Ezs041Layout::fromFrame({0,0,size.x,size.y}, 0);
        setSize(size.x, size.y - (ezs041 ? layout.bounds(ui::Ezs041RectId::titleBar).getHeight() : 0));
        if (ezs041) applyEzs041Layout(layout);
    }

    void restorePublicCheckLayout(const std::optional<ui::Ezs041Layout>& layout) {
        if (layout) applyEzs041Layout(*layout);
        else if (shellLayout) {
            shellLayout.reset();
            applyMixerLook();
            resized();
        }
    }

    bool checkLegacyPadState(FxProView& view) {
        const auto saved = studio->playbackShape();
        if (!playbackProfile::valid(saved)) return false;
        studio->restorePlaybackShape(saved);
        const auto baseline = JSON::toString(studio->playbackShape(),true);
        const auto legacy = JSON::parse(JSON::toString(saved,true));
        if (legacy.getDynamicObject() == nullptr) return false;
        auto& controller = FxController::getInstance();
        const StringArray names{"Sub lift","Presence","Air","Radio","Underwater","Warmth"};
        for (int i = 0; i < names.size(); ++i) {
            legacy.getDynamicObject()->setProperty("sound_pad",names[i]);
            studio->restorePlaybackShape(legacy);
            controller.selectSoundPad(i);
            if (controller.getSoundPad() != -1 || JSON::toString(studio->playbackShape(),true) != baseline ||
                view.studioAction("pad",names[i],{}).isEmpty()) return false;
        }
        return !view.studioState().hasProperty("sound_pad") &&
               !view.studioState()["panels"].hasProperty("pads") &&
               view.studioAction("panel","pads",var(true)).isNotEmpty();
    }
    bool checkDspTab(){
        auto fail=[](const char* what){std::fprintf(stderr,"dsp-tab-check FAIL: %s\n",what);return false;};
        selectPage(3);
        if(!studio||studio->getParentComponent()!=this||!studio->isVisible()||studio->getWidth()<=0)return fail("page 3 has no visible DSP tab");
        auto* view=dynamic_cast<FxProView*>(byName(*studio,DspStudioTab::viewName));
        if(view==nullptr||view!=studio->studioView()||!view->isVisible()||view->getHeight()<=0)return fail("page 3 does not hold FxProView");
        if(studio->engineRunning()||FxController::getInstance().hasEngine())return fail("audio engine started with power off");
        if(FxModel::getModel().getPowerState())return fail("power state is on");
        if(view->isEnabled())return fail("studio controls are live with the engine off");
        auto* power=byName(*studio,"DSP power");
        if(!power || power->isEnabled() || dsp.isVisible())return fail("preview exposes a live DSP launch");
        if(studio->control("power",{},var(true)).isEmpty() || studio->engineRunning())
            return fail("the preview accepted a DSP power request");
        for(auto* n:{"DSP power","Full screen","DSP status"})if(!byName(*studio,n))return fail("tab header control missing");
        if(FxModel::getModel().getPresetCount()<12)return fail("presets not loaded in model-only mode");
        selectPage(4);if(studio->isVisible())return fail("tab shows on the channel rack page");
        selectPage(3);if(!studio->isVisible())return fail("tab hidden after return");
        // Pop out and dock back. A snapshot paints the floating panel with its own look-and-feel.
        if (!checkDockedEffects(*view)) return fail("Effects overlap or clip in a docked window");
        if (!checkLegacyPadState(*view)) return fail("Legacy pad state affects Public playback or is exposed");
        auto* effects=dynamic_cast<BJPanel*>(byName(*view,"Effects"));
        if (!effects) return fail("Effects panel missing");
        effects->open();
        const bool detachedLayout=effects->isDetached() && view->checkEffectsLayout();
        effects->dock();
        if (!detachedLayout) return fail("Effects overlap or clip in the pop-out");
        auto* eq=dynamic_cast<BJPanel*>(byName(*view,"Equalizer"));
        if(eq==nullptr)return fail("Equalizer panel missing");
        eq->open();if(!eq->isDetached())return fail("pop out did not open");
        auto* top=eq->floatingWindow();if(top==nullptr)return fail("no floating window");
        const auto handle = static_cast<HWND>(top->getWindowHandle());
        if (!handle || !SendMessageW(handle, WM_GETICON, ICON_BIG, 0)
                    || !SendMessageW(handle, WM_GETICON, ICON_SMALL, 0))
            return fail("floating panel has no window icon");
        auto shot=top->createComponentSnapshot(top->getLocalBounds());if(shot.getWidth()<=0)return fail("floating panel did not paint");
        top->closeButtonPressed();if(eq->isDetached())return fail("closing the pop out did not dock it");
        // The Analyzer's stage fills its whole panel: after dock, its button must still be on top.
        auto* analyzer=dynamic_cast<BJPanel*>(byName(*view,"Analyzer"));
        if(analyzer==nullptr)return fail("Analyzer panel missing");
        analyzer->open();analyzer->dock();
        Component* popOut=nullptr;
        for(auto* child:analyzer->getChildren())if(dynamic_cast<TextButton*>(child))popOut=child;
        if(popOut==nullptr||analyzer->getComponentAt(popOut->getBounds().getCentre())!=popOut)
            return fail("Pop out is covered after dock");
        return DspStudioTab::checkFavoriteStorage() || fail("favorite storage round trip failed");
    }
    // Read the listening presets, panels, and named controls from the live view.
    bool checkDspNames(){
        openStudio();auto* view=studio->studioView();
        auto texts=[](Component* root){StringArray out;std::function<void(Component&)> walk=[&](Component& c){
            for(auto* k:c.getChildren()){if(auto* b=dynamic_cast<TextButton*>(k)){auto t=b->getButtonText();if(t!="Pop out"&&t!="Dock")out.add(t);}walk(*k);}};
            if(root)walk(*root);return out;};
        StringArray panels;std::function<void(Component&)> find=[&](Component& c){for(auto* k:c.getChildren()){if(dynamic_cast<BJPanel*>(k))panels.add(k->getName());find(*k);}};find(*view);
        const StringArray presets{"Music","Movies","Dialogue","Night","Bass Boosted","EDM","Neutral","Rock & Metal","Hip-Hop & RnB","Pop","Acoustic & Folk","Jazz & Classical"};
        const StringArray pads{"Sub lift","Presence","Air","Radio","Underwater","Warmth"};
        const StringArray panelNames{"Listening presets","Playback","Analyzer","Effects","Equalizer"};
        bool ok=true;auto expect=[&](bool c,const String& what){if(!c){ok=false;std::fputs(("dsp-names-check FAIL: "+what+"\n").toRawUTF8(),stderr);}};
        expect(texts(byName(*view,"Listening presets"))==presets,"12 listening presets: "+texts(byName(*view,"Listening presets")).joinIntoString("|"));
        expect(byName(*view,"Sound pads")==nullptr,"Sound pads panel is absent");
        const auto buttons = texts(view);
        for (const auto& name : pads) expect(!buttons.contains(name),"Unexpected sound pad: "+name);
        expect(panels==panelNames,"Panels: "+panels.joinIntoString("|"));
        auto eqButtons=texts(byName(*view,"Equalizer"));
        for(auto* b:{"Show faders","Undo EQ","Store A","Flat EQ"})expect(eqButtons.contains(b),String("equalizer button ")+b);
        auto playback=byName(*view,"Playback");bool tv=false;
        std::function<void(Component&)> tvFind=[&](Component& c){for(auto* k:c.getChildren()){if(auto* t=dynamic_cast<ToggleButton*>(k))tv=tv||t->getButtonText()=="TV / real speakers: avoid virtual widening";tvFind(*k);}};
        if(playback)tvFind(*playback);expect(tv,"TV checkbox wording");
        for(auto* n:{"DSP power","Full screen","DSP status"})expect(byName(*studio,n)!=nullptr,String("header ")+n);
        // Each listening preset must set its headroom and 31 bands. A wrong prefix length loses both.
        auto& controller=FxController::getInstance();
        for(const auto& name:presets){
            const auto profile=EZPresets::quickProfile(name);
            float headroom=1.0f;String description;
            expect(EZPresets::get(profile,headroom,description),"profile "+profile);
            controller.setNumEqBands(10);controller.setMasterGain(1.0f);
            expect(controller.setPreset(EZPresets::fullName(profile),false),"preset "+profile);
            expect(controller.getNumEqBands()==31,"31 bands for "+profile);
            expect(std::abs(controller.getMasterGain()-headroom)<0.01f,"headroom for "+profile);
        }
        return ok;
    }
    void preview(String p){
        if (p=="studio" || p=="enhancer") selectPage(3);
        else if (p=="settings") selectPage(9);
        else if (p=="mixer" || p=="rack" || p=="assignments") selectPage(4);
        else if (p=="apps") { selectPage(4); rackViewport.setViewPosition(0,appView.getY()); }
    }
    void showPictureFixture(const String& requestedPage) {
        appRules.assign("web browser.exe","browser",false);
        appRules.assign("music player.exe","music",false);
        appRules.assign("racing game.exe","game",false);
        appRules.assign("voice chat.exe","chat",false);
        data=JSON::parse(R"json({"audio":{"endpoints":[
            {"id":"picture-speakers","name":"Sample speakers","flow":"playback","sessions":[
                {"app":"web browser.exe","peak":0.36},{"app":"music player.exe","peak":0.71},
                {"app":"racing game.exe","peak":0.53},{"app":"voice chat.exe","peak":0.25}
            ]}
        ]}})json");
        refreshEntries();
        preview(requestedPage);
        if (studio) studio->showPictureOutput();
        const int step = SystemStats::getEnvironmentVariable("EZSOUND_FIXTURE_GUIDE",{}).getIntValue();
        if (step > 0) guide.openAt(step-1);
    }
    static bool holdAnalyzer(Component& root,const String& key) {
        for (auto* child:root.getChildren()) {
            if (auto* analyzer=dynamic_cast<FxVisualizer*>(child)) return analyzer->holdFixtureView(key);
            if (holdAnalyzer(*child,key)) return true;
        }
        return false;
    }
    // Test fixture only (the picture run): size, page, meter state, own colours, analyzer view, guide step.
    void applyShotFixture() {
        if (persistAppearance || !ezs041FixtureAllowed()) return;
        const auto wanted=[](const char* name){return SystemStats::getEnvironmentVariable(name,{});};
        if (wanted("EZSOUND_FIXTURE_COLOURS")=="1") {
            loadStyleProfiles(JSON::parse(appearanceFile().loadFileAsString()));
            changeTheme(themeIndex);
        }
        if (const auto size=StringArray::fromTokens(wanted("EZSOUND_FIXTURE_SIZE"),"x",{}); size.size()==2)
            if (auto* window=findParentComponentOfClass<DocumentWindow>())
                window->setSize(size[0].getIntValue(),size[1].getIntValue());
        if (const auto open=wanted("EZSOUND_OPEN_PAGE"); open.isNotEmpty()) preview(open);
        if (const auto state=wanted("EZSOUND_FIXTURE_STATE"); state.isNotEmpty()) {
            for (int i=0;i<strips.size() && i<int(meterFrame.entries.size());++i) {
                const float peak=state=="silent" ? ezmix::kMeterFloorDb : -4.f-4.f*float(i%5);
                auto& entry=meterFrame.entries[size_t(i)];
                entry.available=true; entry.noApp=false; entry.stale=false;
                entry.lanes={{{peak,peak,true,false},{peak-3.f,peak-3.f,true,false}}};
                if (state=="muted") {
                    muted[i][MuteModel::personal]=true;
                    showStrip(i);
                }
            }
            updateStripMeters(0);
        }
        if (const auto view=wanted("EZSOUND_FIXTURE_VISUALIZER"); view.isNotEmpty() && studio) holdAnalyzer(*studio,view);
        if (const int step=wanted("EZSOUND_FIXTURE_GUIDE").getIntValue(); step>0) guide.openAt(step-1);
    }
    static bool checkLabels(){
        auto bad=ChannelLabels::selfCheck();
        if(bad.isNotEmpty()){std::fputs(("label-check FAIL: "+bad+"\n").toRawUTF8(),stderr);return false;}
        // Verify app UI strip displays cached exe icon and moves order via earlier/later buttons on a temp file.
        auto tmp=File::getSpecialLocation(File::tempDirectory).getChildFile("ezsound-rack-label-check.json");
        tmp.deleteFile();
        {
            ChannelLabels cl(tmp);ExeIconCache cache;
            const auto selfExe=File::getSpecialLocation(File::currentExecutableFile).getFullPathName();
            RackChannel strip(cl.label(2),ChannelLabels::ids()[2]);strip.setSize(180,260);
            RackChannel::View v;v.icon=cache.iconFor(selfExe);v.apps={"ezSound.exe"};
            strip.show(v);
            if(!strip.hasIcon()){tmp.deleteFile();std::fputs("label-check FAIL: strip icon not loaded\n",stderr);return false;}
            auto shot=strip.createComponentSnapshot(strip.getLocalBounds());
            if(shot.getWidth()<=0){tmp.deleteFile();std::fputs("label-check FAIL: strip snapshot failed\n",stderr);return false;}
            const int music=ChannelLabels::ids().indexOf("music");
            strip.move=[&](int d){cl.move(music,d);};
            strip.earlierButton().onClick();
            if(cl.positionOf(music)!=2){tmp.deleteFile();std::fputs("label-check FAIL: earlier button did not reorder\n",stderr);return false;}
            strip.laterButton().onClick();
            if(cl.positionOf(music)!=3){tmp.deleteFile();std::fputs("label-check FAIL: later button did not reorder\n",stderr);return false;}
        }
        tmp.deleteFile();
        return true;
    }
    // Offline proof for label-check: the console's own strips show the icon of their own channel.
    // The expected table is literal on purpose, so a wrong lookup table cannot agree with itself.
    bool checkStripIcons(){
        static const std::pair<const char*,const char*> expected[]{
            {"system","monitor"},{"browser","globe"},{"music","music-2"},{"game","gamepad-2"},{"chat","message-circle"}};
        if (strips.size()!=int(std::size(expected))) {
            std::fputs("label-check FAIL: the console does not have five strips\n",stderr);
            return false;
        }
        for (int i=0;i<strips.size();++i) {
            const auto& row=expected[i];
            auto* strip=strips[i];
            if (ChannelLabels::ids()[i]!=row.first || !strip->isVisible()) {
                std::fputs("label-check FAIL: an expected channel strip is missing\n",stderr);
                return false;
            }
            strip->setEzs041Layout();
            const auto shown=strip->header().getChannelIcon();
            if(shown!=row.second){
                std::fprintf(stderr,"label-check FAIL: %s shows %s, expected %s\n",row.first,shown.toRawUTF8(),row.second);
                return false;
            }
        }
        return true;
    }
    mixbind::ProfileServices profileServices(const File& folder) {
        mixbind::ProfileServices services;
        services.folder=folder;
        services.capture=[this]{return makeProfile();};
        services.restore=[this](const String& text){return restoreProfile(text);};
        services.deviceProfileText=[]{return String();};
        return services;
    }
    // Offline proof of the model bindings: fresh labels and routes, a temp folder, a fake Trash. No device, no user files.
    bool checkMixerModels() {
        shellState.crossfade=false;
        const auto reject=[](const char* what){std::fprintf(stderr,"FAIL mixer-models: %s\n",what);return false;};
        using namespace mixbind;
        using Profiles=mixmodel::LiveProfilesModel;
        ChannelLabels fresh{File()};
        Routes routeGrid{};
        // A different value in almost every cell, so swapped columns or rows cannot pass by luck.
        for (size_t ch=0;ch<routeGrid.size();++ch) for (size_t mix=0;mix<6;++mix) routeGrid[ch][mix]=(ch*2+mix*mix)%3==0;
        // 1 routing columns are the EZ Sound mix IDs and every cell mirrors the console array
        auto routing=seedRouting(fresh,routeGrid);
        if (routing.mixes().size()!=6 || routing.mixes()[0]!="personal" || routing.mixes()[2]!="voice_chat" || routing.sources().size()!=7)
            return reject("routing axes");
        for (const auto& source : routing.sources()) {
            const int ch=ChannelLabels::ids().indexOf(String(source));
            for (size_t mix=0;mix<6;++mix)
                if (routing.get(source,mixIds[mix])!=std::optional<bool>(routeGrid[size_t(ch)][mix])) return reject("routing seed");
        }
        // 2 one model edit changes exactly one console cell
        routing.set("mic","vod1",true);
        const auto changed=applyRouting(routing,routeGrid);
        const int mic=ChannelLabels::ids().indexOf("mic");
        if (changed.size()!=1 || changed[0]!=std::pair<int,int>(mic,3) || !routeGrid[size_t(mic)][3] || routeGrid[size_t(mic)][4]) return reject("routing edit");
        // 3 strip order follows the labels, and a model move reorders the labels
        auto order=seedOrder(fresh);
        const std::vector<std::string> expectedOrder{"listening","mic","game","chat","music","system","browser","aux1"};
        if (order.ids()!=expectedOrder) return reject("strip order seed");
        order.move(1,2);   // game before mic
        applyOrder(fresh,order);
        if (fresh.channelAt(0)!=ChannelLabels::ids().indexOf("game") || fresh.channelAt(1)!=mic || seedOrder(fresh).ids()!=order.ids())
            return reject("strip order apply");
        // 4 listening device A/B, mute and audience device come from the patch bay document
        var assignment(new DynamicObject);
        assignment.getDynamicObject()->setProperty("outputs",var(Array<var>{"devA","devAud","","","",""}));
        assignment.getDynamicObject()->setProperty("personal_b","devB");
        assignment.getDynamicObject()->setProperty("listen_b",true);
        mixmodel::ListeningDeviceModel listening;mixmodel::SubmixModel submix;
        seedDevices(assignment,true,listening,submix);
        using Slot=mixmodel::ListeningDeviceModel::Slot;
        if (listening.device(Slot::A).id!="devA" || listening.device(Slot::B).id!="devB" || !listening.isActive(Slot::B) ||
            !listening.muted || submix.audienceDevice.id!="devAud") return reject("listening device bind");
        // 5 live profiles: real files in a temp folder, the Trash replaced by a temp folder
        const auto folder=File::createTempFile("ezprofiles");
        const auto trash=File::createTempFile("eztrash");
        folder.createDirectory();trash.createDirectory();
        const auto cleanup=[&]{folder.deleteRecursively();trash.deleteRecursively();};
        auto services=profileServices(folder);
        services.trash=[trash](const File& f){return f.moveFileTo(trash.getChildFile(f.getFileName()));};
        const String deviceText=JSON::toString(makeProfile(),true);
        services.deviceProfileText=[deviceText]{return deviceText;};
        MixerModels bound;
        bound.profiles.setDeviceProfile({"device","Device profile"});
        bound.profiles.add({"a","a"});
        const auto run=Profiles::Execute(&runProfileAction);
        const bool ok=bound.profiles.snapshot("a",run,&services)==Profiles::Result::Ok && services.fileFor("a").existsAsFile() &&
            bound.profiles.duplicate("a",{"b","b"},run,&services)==Profiles::Result::Ok && services.fileFor("b").existsAsFile() &&
            bound.profiles.restore("b",run,&services)==Profiles::Result::Ok && bound.profiles.selectedId()=="b" &&
            bound.profiles.snapshot("device",run,&services)==Profiles::Result::ReadOnly &&
            bound.profiles.remove("device",run,&services)==Profiles::Result::ReadOnly &&
            bound.profiles.restore("device",run,&services)==Profiles::Result::Ok &&
            bound.profiles.duplicate("device",{"c","c"},run,&services)==Profiles::Result::Ok &&
            bound.profiles.remove("b",run,&services)==Profiles::Result::Ok &&
            !services.fileFor("b").exists() && trash.getChildFile("b.json").existsAsFile() &&
            bound.profiles.profiles().size()==2;
        if (!ok) {cleanup();return reject("live profiles");}
        // 6 view metadata round trip, one bad part rejects the whole file, rescan finds the files
        bound.routing=routing;bound.order=order;bound.listening=listening;bound.submix=submix;
        MixerModels again;
        if (!bound.save(folder) || !again.load(folder) || again.profiles.save()!=bound.profiles.save() ||
            again.routing.save()!=bound.routing.save() || again.order.save()!=bound.order.save() ||
            again.listening.save()!=bound.listening.save() || again.submix.save()!=bound.submix.save()) {cleanup();return reject("view round trip");}
        MixerModels untouched=again;
        MixerModels::viewFile(folder).replaceWithText("{\"version\":1,\"listening\":\"[\"}");
        if (again.load(folder) || again.profiles.save()!=untouched.profiles.save() || again.routing.save()!=untouched.routing.save()) {cleanup();return reject("bad view file changed state");}
        bound.rescanProfiles(folder);
        const bool scanned=bound.profiles.profiles().size()==2;
        cleanup();
        if (!scanned) return reject("profile rescan");
        std::puts("PASS mixer-models: routing columns, strip order, listening device, device profile read-only, Trash removal, view file");
        return true;
    }
    // B11: close and reopen as separate processes. tests/test_view_persist.py runs `--mixer profile-check` once per
    // phase with EZSOUND_VIEW_PERSIST=write|read|corrupt and EZSOUND_DATA_DIR=<temp folder>. Never the real settings.
    // The self-check commands run on the 1 MB main stack. A Console is too large to sit there several times.
    static std::unique_ptr<Console> makeCheckConsole() { return std::unique_ptr<Console>(new Console({},false,true)); }
    static bool checkViewPersist(const String& phase) {
        const auto fail=[&](const char* what){std::fprintf(stderr,"FAIL view-persist %s: %s\n",phase.toRawUTF8(),what);return false;};
        // The CLI checks EZSOUND_DATA_DIR before creating a Console.
        const auto joined=[](const std::vector<std::string>& ids){String text;for (const auto& id:ids) text<<String(id)<<",";return text;};
        const auto expected=dataFolder().getChildFile("expected-order.txt");
        const auto viewFile=mixbind::MixerModels::viewFile(viewFolder());
        if (phase=="write") {
            {
                const auto appOwner=makeCheckConsole(); Console& app=*appOwner;
                if (app.viewOrder().size()<2) return fail("fewer than two shown strips");
                const auto before=joined(app.models.order.ids());
                app.moveOnScreen(app.viewOrder()[0],1);
                const auto after=joined(app.models.order.ids());
                if (after==before) return fail("the move did not change the order");
                if (!expected.replaceWithText(after)) return fail("could not write the expected order");
            }   // closing the console must save view.json
            if (!viewFile.existsAsFile()) return fail("close wrote no view.json");
            std::puts("PASS view-persist write");
            return true;
        }
        if (phase=="read") {
            const auto appOwner=makeCheckConsole(); Console& app=*appOwner;
            if (joined(app.models.order.ids())!=expected.loadFileAsString()) return fail("order after reopen differs from the order saved at close");
            std::puts("PASS view-persist read");
            return true;
        }
        if (phase=="corrupt") {
            if (!viewFolder().createDirectory() || !viewFile.replaceWithText("{\"version\":1,\"order\":\"[\"}")) return fail("could not plant the corrupt file");
            {
                const auto appOwner=makeCheckConsole(); Console& app=*appOwner;
                const auto& ids=app.models.order.ids();
                if (ids.size()<2 || ids[0]!="listening") return fail("defaults missing after a corrupt view.json");
            }
            bool recovered=false;
            for (const auto& backup : viewFolder().findChildFiles(File::findFiles,false,"view*.corrupt"))
                recovered |= backup.loadFileAsString()=="{\"version\":1,\"order\":\"[\"}";
            if (!recovered) return fail("damaged view was not preserved");
            mixbind::MixerModels reread;
            if (!reread.load(viewFolder())) return fail("close did not replace the corrupt file with a valid one");
            std::puts("PASS view-persist corrupt");
            return true;
        }
        // B11b: the choices the user made (listening, submix, routing, assignments, profiles) survive a re-seed and a restart.
        const auto lines=[](Console& app){
            const auto& m=app.models;
            return StringArray{"listening\t"+String(m.listening.save()),"submix\t"+String(m.submix.save()),"routing\t"+String(m.routing.save()),
                               "assignments\t"+String(m.assignments.save()),"profiles\t"+String(m.profiles.save()),"order\t"+String(m.order.save())};
        };
        const auto firstDifference=[](const StringArray& a,const StringArray& b)->String{
            for (int i=0;i<(std::max)(a.size(),b.size());++i) if (a[i]!=b[i]) return (a[i].isNotEmpty()?a[i]:b[i]).upToFirstOccurrenceOf("\t",false,false);
            return {};
        };
        const auto choicesFile=dataFolder().getChildFile("expected-choices.txt");
        if (phase=="choices-write") {
            {
                const auto appOwner=makeCheckConsole(); Console& app=*appOwner;
                using Slot=mixmodel::ListeningDeviceModel::Slot;
                auto& m=app.models;
                m.listening.assign(Slot::A,{"held-a","Held A"});m.listening.assign(Slot::B,{"held-b","Held B"});
                m.listening.select(Slot::B);m.listening.muted=true;
                m.submix.selected=mixmodel::SubmixModel::Mix::Audience;m.submix.audienceDevice={"held-aud","Held Audience"};
                const auto source=m.routing.sources().front();
                const auto mix=m.routing.mixes().front();
                m.routing.set(source,mix,!m.routing.get(source,mix).value_or(false));
                m.assignments.assign("held-app.exe","game");
                // Plant the catalog fields written by Public before the panel was removed.
                m.profiles.setDeviceProfile({"device","Default Profile"});
                const int music=ChannelLabels::ids().indexOf("music");
                app.adjustLevel(music,MuteModel::personal,37);
                app.pressMute(music,false);
                m.profiles.add({"held-profile","Held profile"});m.profiles.select("held-profile");
                const auto before=lines(app);
                app.refreshMixerPage();app.refreshMixerPage();
                if (const auto changed=firstDifference(before,lines(app)); changed.isNotEmpty()) return fail(("a re-seed changed the held "+changed).toRawUTF8());
                if (!choicesFile.replaceWithText(before.joinIntoString("\n"))) return fail("could not write the expected choices");
            }
            std::puts("PASS view-persist choices-write");
            return true;
        }
        if (phase=="choices-read") {
            const auto appOwner=makeCheckConsole(); Console& app=*appOwner;
            StringArray expected;expected.addLines(choicesFile.loadFileAsString());
            if (const auto changed=firstDifference(expected,lines(app)); changed.isNotEmpty()) return fail(("the held "+changed+" differs after reopen").toRawUTF8());
            const int music=ChannelLabels::ids().indexOf("music");
            if (!app.viewLoaded || app.models.profiles.selectedId()!="held-profile" ||
                app.levels[music][MuteModel::personal]!=37 || !app.muted[music][MuteModel::personal] ||
                app.strips[music]->personalFader().getValue()!=37)
                return fail("legacy view, channel volume or mute was not restored at startup");
            std::puts("PASS view-persist choices-read");
            return true;
        }
        if (phase=="guard") { std::puts("PASS view-persist guard"); return true; }   // reached only when the guard above let this run
        if (phase=="timer-write") {   // no clean close: tests/test_view_persist.py kills this process after the timer had time to fire
            const auto expected=dataFolder().getChildFile("expected-order.txt");
            const auto appOwner=makeCheckConsole(); Console& app=*appOwner;
            MessageManager::getInstance()->runDispatchLoopUntil(900);   // the start-up save timer fires and finishes first
            if (app.viewOrder().size()<2) return fail("fewer than two shown strips");
            app.moveOnScreen(app.viewOrder()[0],1);
            if (!expected.replaceWithText(joined(app.models.order.ids())) || !dataFolder().getChildFile("ready.txt").replaceWithText("ready")) return fail("could not write the marker files");
            MessageManager::getInstance()->runDispatchLoopUntil(30000);   // the 500 ms timer must save in here
            return fail("not killed");
        }
        return fail("unknown phase");
    }
    bool checkProfile() {
        if (const auto phase=SystemStats::getEnvironmentVariable("EZSOUND_VIEW_PERSIST",{}); phase.isNotEmpty())
            return checkViewPersist(phase);
        const auto reject = [](const char* description) {
            std::fprintf(stderr,"FAIL profile-check: %s\n",description);
            return false;
        };
        labels.setLabel(3,"Fixture game",false);
        const auto good = makeProfile();
        const auto text = JSON::toString(good,true);
        Console copy({},false);
        copy.shellState.crossfade=false;
        if (!copy.restoreProfile(text) || JSON::toString(copy.makeProfile(),true)!=text)
            return reject("v3 round trip");
        auto v2=JSON::parse(text);
        for (auto key : {"channels","listeningPresets","activeListeningPreset","micChain","channelEq","display"})
            v2.getDynamicObject()->removeProperty(key);
        v2.getDynamicObject()->setProperty("version",2);
        if (!copy.restoreProfile(JSON::toString(v2,true)) || copy.labels.label(3)!="Fixture game")
            return reject("v2 compatibility");
        auto invalid=JSON::parse(text);
        invalid.getDynamicObject()->setProperty("channels",var(Array<var>{}));
        const auto before=JSON::toString(copy.makeProfile(),true);
        if (copy.restoreProfile(JSON::toString(invalid,true)) || copy.restoreProfile("{invalid") ||
            JSON::toString(copy.makeProfile(),true)!=before)
            return reject("malformed file mutated workspace");
        TemporaryFile target(".json");
        if (!profile::write(target.getFile(),good)) return reject("atomic profile save");
        const auto backup = target.getFile().loadFileAsString();
        if (profile::write(target.getFile(),invalid) || target.getFile().loadFileAsString()!=backup)
            return reject("invalid profile overwrote a file");
        if (!checkMixerModels()) return false;
        std::puts("PASS profile-check: v2 migration, v3 round trip, atomic save and rejection before mutation");
        return true;
    }
    // Lane B5: the screen order is Listening Device, Mic, Chat, Music, Browser, Game, System. It is a VIEW order from
    // StripOrder. The controller pages key on channel ID (ChannelLabels) and never follow the screen.
    bool checkScreenOrder() {
        const auto fail=[](const char* what){std::fprintf(stderr,"FAIL screen-order-check: %s\n",what);return false;};
        selectPage(4);
        const auto shown=viewOrder();
        if (shown.size()!=size_t(publicChannelCount)) return fail("expected all five channels");
        for (size_t k=1;k<shown.size();++k)
            if (strips[shown[k-1]]->getX()>=strips[shown[k]]->getX()) return fail("strips are not laid out left to right in order");
        const auto first=shown.front();
        moveOnScreen(first,1);
        if (viewOrder()[1]!=first) return fail("screen move did not move the first strip");
        moveOnScreen(first,-1);
        return viewOrder()==shown || fail("screen move back failed");
        return true;
    }
    // Lane B5: Listening Device strip, lock, saved levels, device bar, tabs, profile panel, thin add tab.
    bool checkMixerPage() {
        const auto fail=[](const char* what){std::fprintf(stderr,"FAIL mixer-page-check: %s\n",what);return false;};
        selectPage(4);
        const int channel=ChannelLabels::ids().indexOf("system");
        adjustLevel(channel,MuteModel::personal,37);
        if (strips[channel]->personalFader().getValue()!=37) return fail("fader does not show the channel level");
        adjustLevel(channel,MuteModel::personal,100);
        // 3 lock icon: a locked strip refuses its faders
        strips[channel]->lockStrip(true);
        if (!strips[channel]->isLocked() || strips[channel]->personalUi().isEnabled()) return fail("lock did not stop the fader");
        strips[channel]->lockStrip(false);
        if (strips[channel]->isLocked() || !strips[channel]->personalUi().isEnabled()) return fail("unlock did not free the fader");
        if (!checkPublicMixerRack()) return fail("Public rack layout or profile controls");
        // 9 look follows the theme: strip tokens change with the theme
        const int saved=themeIndex;
        for (int look=0;look<int(themes.size());++look) {
            themeIndex=look;changeTheme(look);
            if (strips[channel]->personalUi().tokens.id!=String(themeIds[size_t(look)])) {themeIndex=saved;changeTheme(saved);return fail("strip does not follow the theme");}
        }
        changeTheme(saved);
        // 10 characters are ON by default for a fresh settings file
        if (!controlCharacters) return fail("characters are not ON by default");
        if (!appView.isVisible() || appView.getWidth()<=0) return fail("assignments are hidden");
        for (const auto* name : {"addApp","addChannel","Assign"}) {
            const auto* control=byName(appView,name);
            if (!control || control->isVisible()) return fail("the optional file name form is open");
        }
        if (!apps::AssignmentsView::uiCheck()) return fail("app discovery and assignment");
        if (railView.findChildWithID("public-assignments")) return fail("the rail still has an Apps button");
        selectPage(9);
        if (rackViewport.isVisible()) return fail("mixer shows on Settings");
        selectPage(4);
        if (!rackViewport.isVisible()) return fail("returning to Mixer did not show the rack");
        return true;
    }
    bool checkPageOrder() {
        if (!checkScreenOrder()) return false;
        const auto previousSize = getLocalBounds();
        const auto previousLayout = shellLayout;
        for (const auto size : {Point<int>{835,640}, Point<int>{1160,778}, Point<int>{1920,1030}}) {
            resizePublicCheckFrame(size);
            const auto visible = rackViewport.getViewArea();
            auto right = visible.getX();
            for (const auto channel : viewOrder()) {
                auto& strip = *strips[channel];
                if (!visible.contains(strip.getBounds()) || strip.getX() < right ||
                    !strip.getLocalBounds().contains(appView.appsInStrip(channel).getBounds())) {
                    std::fprintf(stderr,"FAIL page-order-check: channel clipped or out of order at %dx%d\n",size.x,size.y);
                    return false;
                }
                const auto& mute = static_cast<const ui::MixerSend&>(strip.personalMuteButton());
                if (mute.captionFont().getHeight() < 13.f ||
                    !mute.getParentComponent()->getLocalBounds().contains(mute.getBounds()) ||
                    ui::stripStateFont(strip.personalUi().tokens).getHeight() < 13.f) return false;
                right = strip.getRight();
            }
            if (!visible.contains(appView.getBounds()) || appView.getY() <= strips[viewOrder().front()]->getBottom())
                return false;
        }
        setSize(previousSize.getWidth(),previousSize.getHeight());
        restorePublicCheckLayout(previousLayout);
        std::puts("PASS page-order-check: five strips, saved screen order and whole Mixer layout at three sizes");
        return true;
    }

    bool checkMuteMatrix() {
        if (mutecheck::run()!=0 || !checkMuteActions()) return false;
        const int channel=0;
        pressMute(channel,false);
        if (!muted[channel][MuteModel::personal] || muted[channel][MuteModel::audience]) return false;
        pressMute(channel,false);
        if (muted[channel][MuteModel::personal]) return false;
        return true;
    }

    static bool checkMuteActions() {
        using M = MuteModel;
        const std::array<M::State,8> expected{M::none, M::mixed, M::onlyAudience, M::mixed,
            M::mixed, M::mixed, M::mixed, M::muteAll};
        M::Matrix matrix{};
        M model(matrix);
        for (int mask=0; mask<8; ++mask) {
            for (const auto action : {M::everywhere, M::audienceOnly, M::personalOnly}) {
                auto& row=matrix[0];
                row={bool(mask&1),bool(mask&2),bool(mask&4),true,false,true};
                if (model.state(0)!=expected[mask]) return false;
                const auto target=action==M::everywhere ? (mask==7?0:7)
                    : mask^(1<<(action==M::audienceOnly?M::audience:M::personal));
                model.setButtonAction(0, action);
                if (model.flatPress(0)!=(mask^target) || model.state(0)!=expected[target]) return false;
                for (int bus=0;bus<3;++bus)
                    if (row[bus]!=bool(target&(1<<bus))) return false;
                if (!row[3] || row[4] || !row[5]) return false;
            }
        }
        return true;
    }

    bool checkPublicTitleTraces() {
        for (const auto size : {Point<int>{835,640}, Point<int>{1160,778}, Point<int>{1920,1030}}) {
            resizePublicCheckFrame(size);
            for (const auto pageIndex : {3,4}) {
                selectPage(pageIndex);
                auto tokens = ui::Tokens::forTheme("cyberpunk");
                tokens.scale = mixerTokens().scale;
                Image art(Image::RGB,getWidth(),getHeight(),true);
                Graphics paint(art);
                backdrop.paint(paint,getLocalBounds(),tokens,publicCircuitTop());
                const auto title = publicTitleBounds().expanded(1).getIntersection(getLocalBounds());
                for (int y=title.getY(); y<title.getBottom(); ++y)
                    for (int x=title.getX(); x<title.getRight(); ++x)
                        if (art.getPixelAt(x,y) != tokens.window) {
                            std::fprintf(stderr,"FAIL ui-render-check: circuit touches title on page %d at %dx%d\n",
                                         pageIndex,size.x,size.y);
                            return false;
                        }
                // Prove that the rendered backdrop contains an upper trace.
                bool traceVisible = false;
                for (int y=title.getBottom(); y<jmin(title.getBottom()+80,getHeight()); ++y)
                    traceVisible |= art.getPixelAt(2,y) != tokens.window;
                if (!traceVisible) return false;
            }
        }
        std::puts("PASS ui-render-check: Mixer and Sound Enhancer titles clear circuit traces at three sizes");
        return true;
    }

    bool checkRenderCadence() {
        if (!RackChannel::checkMeterPaint()) return false;
        selectPage(4);
        setSize(1540,738);
        const ScopedValueSetter<bool> glassDemo(liquidGlass,true);
        const ScopedValueSetter<bool> characterDemo(controlCharacters,true);
        const ScopedValueSetter<bool> restoreMotion(controlMotion,true);
        constexpr int samples=48;
        for (const bool reduced : {false,true}) {
            controlMotion=!reduced;
            std::array<double,samples> cost{};
            for (int i=-4;i<samples;++i) {
                const auto t=Time::getMillisecondCounterHiRes();
                for (int ch=0;ch<strips.size();++ch) {
                    const auto left=float((17*(i+4)+11*ch)%100)/100.f;
                    const auto right=float((13*(i+4)+7*ch)%100)/100.f;
                    strips[ch]->setMeter(left,right,true);
                    const auto position=(9*(i+4)+4*ch)%100;
                    strips[ch]->personalFader().setValue(position,dontSendNotification);
                }
                const auto frame=createComponentSnapshot(getLocalBounds());
                if (!frame.isValid()) return false;
                if (i>=0) cost[size_t(i)]=Time::getMillisecondCounterHiRes()-t;
            }
            std::sort(cost.begin(),cost.end());
            std::printf("native mixer software-raster fixture motion=%s frames=%d size=%dx%d p50=%.2fms p95=%.2fms max=%.2fms\n",
                reduced?"reduced":"enabled",samples,getWidth(),getHeight(),cost[samples/2],cost[samples*95/100],cost.back());
        }
        std::puts("PASS meter redraw thresholds, stereo changes, and exact readings");
        return true;
    }

    ToggleButton& startWithWindowsBox() { return startWithWindows; }   // EZS-010 check reads and clicks it
    // Own accents reach the open mixer without a theme change, on every look, and stay readable.
    bool checkOwnColours() {
        for (size_t look=0;look<themeCount;++look) {
            const auto fail=[look](const char* why){
                std::fprintf(stderr,"FAIL theme-check: own colours on %s: %s\n",themeIds[look],why);return false;};
            appearanceProfiles[look]={};
            changeTheme(int(look));
            const auto base=ui::Tokens::forTheme(themeIds[look]);
            if (themedTokens().allColours()!=base.allColours()) return fail("tokens differ with no own colour");
            const auto accents=checkAccents(look);
            const Colour main(accents.colours[size_t(ColourRole::personal)]),second(accents.colours[size_t(ColourRole::audience)]);
            if (main.isTransparent() || second.isTransparent()) return fail("no test colour passes issue()");
            appearanceProfiles[look]=accents;
            changeTheme(int(look));
            const auto t=mixerTokens();
            const auto system=ui::Channel::system,browser=ui::Channel::browser;
            const auto& strip=strips[0]->personalUi().tokens;
            if (t.teal!=main || t.audienceText!=second || strip.teal!=main || strip.audience!=second
                || t.channel(system).line==base.channel(system).line || t.channel(browser).line==base.channel(browser).line
                || t.analyzer[1]!=t.channel(system).line || t.analyzer[2]!=t.channel(browser).line)
                return fail("an accent did not reach the mixer");
            const auto reads=[](Colour front,std::initializer_list<Colour> backs,double ratio){
                for (const auto back:backs) if (ui::contrastRatio(front,back)<ratio) return false;
                return true;};
            for (const auto& c:t.channels)
                if (!reads(c.text,{t.panel,c.face,c.header,c.well},4.5) || !reads(t.textDim,{c.face,c.well},4.5)
                    || !reads(c.line,{t.panel,t.well,c.face,c.well},3.0)) return fail("a channel colour has low contrast");
            for (const auto meter:{t.meterLow,t.meterHigh,t.meterClip})
                if (!reads(meter,{t.well},3.0)) return fail("a meter colour has low contrast");
            appearanceProfiles[look]={};
        }
        return true;
    }
    bool checkAppearance(const File& captures) {
        const auto failAt=[](int line){std::fprintf(stderr,"FAIL theme-check at EZConsole.h line %d\n",line);return false;};
        if (captures!=File{} && !captures.isDirectory()) return failAt(__LINE__);
        const auto capture=[&](const String& name){
            if (captures==File{}) return true;
            const auto file=captures.getChildFile(name+".png");
            if (file.exists()) return failAt(__LINE__);
            const auto image=createComponentSnapshot(getLocalBounds());
            FileOutputStream output(file);
            return output.openedOk() && PNGImageFormat().writeImageToStream(image,output);
        };
        const auto contrast=[](Colour front,Colour back){
            const auto luminance=[](Colour colour) {
                const auto linear=[](float s){return s<=.04045f?s/12.92f:std::pow((s+.055f)/1.055f,2.4f);};
                return .2126f*linear(colour.getFloatRed())+.7152f*linear(colour.getFloatGreen())
                     + .0722f*linear(colour.getFloatBlue());
            };
            const float a=luminance(front),b=luminance(back);
            return (jmax(a,b)+.05f)/(jmin(a,b)+.05f);
        };
        const auto before=levels;
        const auto mutesBefore=muted;
        const auto routesBefore=routes;
        if (!controlCharacters) {
            std::fputs("FAIL theme-check: characters are not on by default for a fresh settings file\n",stderr);
            return false;
        }
        if (themePicker.getNumItems()!=int(themeCount) || workspacePicker.getNumItems()!=3 ||
            themePicker.getTitle()!="Color theme" || workspacePicker.getTitle()!="Detail Level" ||
            appSettingsPage.isVisible() ||
            liquidGlass || !controlCharacters) return failAt(__LINE__);   // characters default ON
        selectPage(4);
        if (!characterSlot.isVisible() || !characterSlot.drawsNow()) return failAt(__LINE__);   // slot on the first-run mixer
        for (const auto* look : themeIds)
            if (!CharacterSlot::artLoadedFor(look)) return failAt(__LINE__);   // art for all 12 looks
        if (themeTokens()["default"].toString()!=String(theme().id)) return failAt(__LINE__);
        if (!capture("first-run-mixer")) return failAt(__LINE__);
        selectPage(9);
        if (!themePicker.isVisible() || !glass.isVisible() || !characters.isVisible() ||
            !customizeAppearance.isVisible()) return failAt(__LINE__);
        for (int i=0;i<int(themes.size());++i) {
            themePicker.setSelectedId(i+1,sendNotificationSync);
            if (!appSettingsPage.checkPublicLayout()) return failAt(__LINE__);
            if (themeIndex!=i || contrast(pale(),panel())<4.5f || contrast(quiet(),panel())<4.5f ||
                contrast(mint(),panel())<4.5f || contrast(amber(),panel())<4.5f ||
                levels!=before || muted!=mutesBefore || routes!=routesBefore || !capture(theme().id)) return failAt(__LINE__);
            // B11: the neon glow belongs to Cyberpunk alone. Liquid Glass on or off must not change that for any look.
            for (const bool glassOn : {false,true}) {
                const ScopedValueSetter<bool> glassState(liquidGlass,glassOn);
                if (neonGlow()!=(String(theme().id)=="cyberpunk")) return failAt(__LINE__);
            }
        }
        themePicker.setSelectedId(1,sendNotificationSync);
        characters.setToggleState(false,dontSendNotification);
        characters.onClick();
        if (controlCharacters || levels!=before || muted!=mutesBefore || routes!=routesBefore) return failAt(__LINE__);
        // B11: a matte shot and a glass shot of one look. Root cause of the old identical pairs: they were taken on the
        // mixer page (4), and the mixer draws from ui::Tokens, which never read liquidGlass. The pair is taken on
        // the Audio devices page (2), which draws through glassSurface() and workspaceMaterial(). The pair must differ.
        const auto glassPair=[&](const String& look){
            const int back=page;
            glass.setToggleState(false,dontSendNotification);
            glass.onClick();
            if (liquidGlass || !capture(look+"-matte")) return false;
            glass.setToggleState(true,dontSendNotification);
            glass.onClick();
            if (!liquidGlass) return false;
            if (!capture(look+"-glass")) return false;
            // B11b: with a captures folder given, a missing folder or missing shot fails the gate. It never skips the hash check.
            // EZSOUND_CHECK_CAPTURES_VANISH=1 (test hook) moves the folder away here, so tests/test_view_persist.py can prove that.
            if (captures!=File{} && SystemStats::getEnvironmentVariable("EZSOUND_CHECK_CAPTURES_VANISH",{})=="1" && captures.isDirectory())
                captures.moveFileTo(captures.getSiblingFile(captures.getFileName()+"-vanished"));
            if (captures!=File{}) {
                const auto matteShot=captures.getChildFile(look+"-matte.png"),glassShot=captures.getChildFile(look+"-glass.png");
                if (!captures.isDirectory() || !matteShot.existsAsFile() || !glassShot.existsAsFile()) {
                    std::fprintf(stderr,"FAIL theme-check: the captures folder is missing or has no %s shots, the glass and matte shots cannot be compared\n",look.toRawUTF8());
                    return false;
                }
                if (SHA256(matteShot)==SHA256(glassShot)) {
                    std::fprintf(stderr,"FAIL theme-check: %s glass and matte shots are byte-identical\n",look.toRawUTF8());
                    return false;
                }
            }
            glass.setToggleState(false,dontSendNotification);
            glass.onClick();
            selectPage(back);
            return true;
        };
        if (!glassPair("neon-circuit") || levels!=before || muted!=mutesBefore || routes!=routesBefore) return failAt(__LINE__);
        themePicker.setSelectedId(int(themeCount),sendNotificationSync);   // EZS-040: Cyberpunk is the last look
        if (themeIndex!=int(themeCount)-1 || String(theme().id)!="cyberpunk" || liquidGlass || !glassPair("cyberpunk")) return failAt(__LINE__);
        themePicker.setSelectedId(1,sendNotificationSync);
        setSize(835,640);
        if (!capture("neon-circuit-narrow")) return failAt(__LINE__);
        setSize(1540,724);
        for (int i=1;i<strips.size();++i)
            if (stripShown(i) && strips[i]->getY()!=strips[0]->getY()) return failAt(__LINE__);
        if (!capture("neon-circuit-wide")) return failAt(__LINE__);
        for (const auto& glyph : channelGlyphs()) {
            if (!glyph.isValid() || glyph.getPixelAt(0,0).getAlpha()!=0) return failAt(__LINE__);
            bool hasInk=false;
            for (int y=0;y<glyph.getHeight() && !hasInk;++y)
                for (int x=0;x<glyph.getWidth() && !hasInk;++x)
                    hasInk=glyph.getPixelAt(x,y).getAlpha()>0;
            if (!hasInk) return failAt(__LINE__);
        }
        using Pose = ui::Character::Pose;
        constexpr std::array<Pose,4> poses{Pose::idle,Pose::walk,Pose::muted,Pose::clip};
        Image poseSheet(Image::ARGB,336,int(themes.size())*48,true);
        Graphics poseGraphics(poseSheet);
        const bool previousMotion=motion;
        for (size_t i=0;i<themes.size();++i) {
            const auto& look=themes[i];
            for (size_t p=0;p<poses.size();++p) {
                poseGraphics.setColour(Colour(look.background));
                poseGraphics.fillRect(int(p)*84,int(i)*48,84,48);
                if (!ui::Character::draw(poseGraphics,look.id,poses[p],1,
                                         {42.f+float(p*84),24.f+float(i*48)},3.f)) return failAt(__LINE__);
            }
        }
        themeIndex=0;
        if (captures.isDirectory()) {
            const auto image=captures.getChildFile("control-character-poses.png").createOutputStream();
            if (!image || !PNGImageFormat().writeImageToStream(poseSheet,*image)) return failAt(__LINE__);
        }
        setSize(1160,778);
        applyMotionPreference(true);
        characters.setToggleState(true,dontSendNotification);
        characters.onClick();
        if (!capture("character-enabled-mixer")) return failAt(__LINE__);
        applyMotionPreference(false);
        if (motion || controlMotion || !capture("character-reduced-motion")) return failAt(__LINE__);
        applyMotionPreference(true);
        if (!motion || !controlMotion) return failAt(__LINE__);
        std::puts("PASS motion preference: mixer effects can be disabled and re-enabled in the same console");
        characters.setToggleState(false,dontSendNotification);
        characters.onClick();
        applyMotionPreference(previousMotion);
        AppearanceProfile custom;
        custom.colours[size_t(ColourRole::canvas)]=0xff061827;
        custom.colours[size_t(ColourRole::personal)]=0xffa8eff8;
        custom.fonts={3,4,6};
        auto analog=AppearanceProfile{};
        analog.colours[size_t(ColourRole::sidebar)]=0xff251d14;
        analog.fonts[size_t(FontRole::display)]=5;
        var savedStyles(new DynamicObject);
        savedStyles.getDynamicObject()->setProperty(themes[0].id,custom.json());
        savedStyles.getDynamicObject()->setProperty(themes[1].id,analog.json());
        const auto restoredStyles=JSON::parse(JSON::toString(savedStyles));
        const auto restored=AppearanceProfile::load(restoredStyles[themes[0].id]);
        const auto restoredAnalog=AppearanceProfile::load(restoredStyles[themes[1].id]);
        const auto oldSettings=JSON::parse("{\"theme\":\"neon-circuit\",\"workspace\":1}");
        const auto legacy=AppearanceProfile::load(oldSettings["style_profiles"][themes[0].id]);
        if (restored.colours!=custom.colours || restored.fonts!=custom.fonts ||
            restoredAnalog.colours!=analog.colours || restoredAnalog.fonts!=analog.fonts ||
            legacy.colours!=AppearanceProfile{}.colours || legacy.fonts!=AppearanceProfile{}.fonts ||
            restored.issue(themes[0]).isNotEmpty()) return failAt(__LINE__);
        auto invalid=restored;
        invalid.colours[size_t(ColourRole::panels)]=0xfff5f5f5;
        if (invalid.issue(themes[0]).isEmpty()) return failAt(__LINE__);
        selectPage(4);
        appearanceProfiles[0]=restored;
        changeTheme(0);
        if (ink()!=Colour(0xff061827) || mint()!=Colour(0xffa8eff8) || !capture("custom-neon-palette")) return failAt(__LINE__);
        changeTheme(1);
        if (ink()==Colour(0xff061827) || mint()==Colour(0xffa8eff8)) return failAt(__LINE__);
        changeTheme(0);
        if (ink()!=Colour(0xff061827) || levels!=before || muted!=mutesBefore || routes!=routesBefore) return failAt(__LINE__);
        AppearanceEditor editor(themes[0],0,restored,{});
        if (!editor.checkEditor()) return failAt(__LINE__);
        if (captures.isDirectory()) {
            auto image=captures.getChildFile("appearance-style-editor.png").createOutputStream();
            if (!image || !PNGImageFormat().writeImageToStream(editor.createComponentSnapshot(editor.getLocalBounds()),*image))
                return failAt(__LINE__);
        }
        if (!checkOwnColours()) return false;
        appearanceProfiles[0]={};
        changeTheme(0);
        std::puts("PASS theme-check: thirteen looks, character slot on by default, custom roles and contrast, style editor, three modes, preserved mix state");
        return true;
    }
    bool checkPublicMixerRack() {
        const auto order=viewOrder();
        if (order.size()!=size_t(publicChannelCount) || rackViewport.getHorizontalScrollBar().isVisible() ||
            rackViewport.getViewPositionX()!=0 || rackContents.getWidth()!=rackViewport.getViewWidth())
            return false;
        const auto hasProfileControl=[](auto&& self,const Component& root) -> bool {
            const auto id=root.getComponentID();
            if (id=="chrome.profileCard" || id.startsWith("profiles.") || id.startsWith("profile.") ||
                root.getTitle().containsIgnoreCase("mixer profiles")) return true;
            for (const auto* child:root.getChildren()) if (self(self,*child)) return true;
            return false;
        };
        if (hasProfileControl(hasProfileControl,rackContents)) return false;
        const auto tokens=mixerTokens();
        const auto first=strips[order.front()]->getBounds();
        const int inset=tokens.px(7.f), gap=tokens.px(16.f);
        int right=inset-gap, narrowest=first.getWidth(), widest=narrowest;
        for (const int channel:order) {
            const auto* strip=strips[channel];
            const auto bounds=strip->getBounds();
            if (!strip->isVisible() || bounds.isEmpty() || bounds.getX()!=right+gap ||
                bounds.getY()!=first.getY() || bounds.getHeight()!=first.getHeight() ||
                !rackViewport.getViewArea().contains(bounds)) return false;
            narrowest=jmin(narrowest,bounds.getWidth());
            widest=jmax(widest,bounds.getWidth());
            right=bounds.getRight();
        }
        return widest-narrowest<=1 && right+inset==rackViewport.getViewWidth();
    }
    bool checkRackControls(){
        if(!checkLabels())return false;
        selectPage(4);
        if (!checkStripIcons() || !checkScreenOrder()) return false;
        const auto original = getLocalBounds();
        for (const auto size : {Point<int>{835,640},Point<int>{1160,778},Point<int>{1672,940}}) {
            setSize(size.x,size.y);
            if (!checkPublicMixerRack()) {
                std::fprintf(stderr,"FAIL rack-check: Public mixer layout at %dx%d\n",size.x,size.y);
                return false;
            }
        }
        setSize(original.getWidth(),original.getHeight());
        std::puts("PASS rack-check: five equal-width strips fill the Public rack without sideways scrolling");
#if EZ_EQUALIZER
        selectPage(3);
        auto* view=studio ? studio->studioView() : nullptr;
        if (!view || !checkDockedEffects(*view)) {
            std::puts("FAIL rack-check: Effects overlap or clip at 835 or 1160");
            return false;
        }
        selectPage(4);
#endif
        return checkStrips() && checkMixerPage() && checkLookDetails();
    }
    // Front-end details that must not come back: plain Output type words, rail names, one vector fader cap, palette scroll bars.
    bool checkLookDetails(){
        const auto fail=[](const String& what){std::fprintf(stderr,"rack-check FAIL: %s\n",what.toRawUTF8());return false;};
        // The app reads a texture picture from its own assets folder, or reads none.
        for (const auto& texture : ui::Texture::allNames()) {
            const auto file=ui::Texture::fileFor(texture);
            if (file!=File() && !file.isAChildOf(bundledArt(""))) return fail("texture outside the app folder: "+file.getFullPathName());
        }
        // Rail: every button shows its name under the icon, whole, on the main page and with the sub icons open.
        const int shownPage=page;
#if EZ_EQUALIZER
        const auto publicPages={3,4,9};
#else
        const auto publicPages={4,9};
#endif
        for (const int railPage:publicPages) {
            railView.setPage(railPage);
            const auto why=railView.labelProblem();
            if (why.isNotEmpty()) {railView.setPage(shownPage);return fail(why);}
            for (const int candidate : publicPages) {
                const auto& button=railView.button(candidate);
                if (button.getParentComponent()!=&railView || !button.isVisible() ||
                    button.getToggleState()!=(candidate==railPage)) {
                    railView.setPage(shownPage);
                    return fail("Public navigation did not select exactly one page");
                }
            }
        }
        railView.setPage(shownPage);
        // Fader caps: all the same vector cap, never a sprite.
        // Public always uses the new strip, where Show characters picks the cap.
        for (auto* strip:strips)
            if (strip->personalUi().hasCharacter()!=controlCharacters) return fail("a fader cap does not follow Show characters");
        // Scroll bars: colours come from the active look's palette, in every look.
        const int savedLook=themeIndex;
        for (int look=0;look<int(themes.size());++look) {
            changeTheme(look);
            const auto tokens=mixerTokens();
            int bars=0;
            String problem;
            forEachScrollBar(*this,[&](ScrollBar& bar){
                ++bars;
                if (problem.isEmpty() && (&bar.getLookAndFeel()!=&uiLook || bar.findColour(ScrollBar::thumbColourId)!=tokens.raised ||
                                          bar.findColour(ScrollBar::backgroundColourId)!=tokens.well))
                    problem="a scroll bar does not use the palette of "+String(themeIds[size_t(look)]);
            });
            if (bars<2) problem="the window has no scroll bars to check";
            if (problem.isNotEmpty()) {changeTheme(savedLook);return fail(problem);}
        }
        changeTheme(savedLook);
        std::puts("PASS rack-check: rail names, fader caps and palette scroll bars");
        return true;
    }
    // The Public equalizer page: the rail opens it, it has Power and the output list, and it offers no own audio route.
    // Builds no audio engine.
    bool checkEqualizerPage(){
        const auto fail=[](const String& what){std::fprintf(stderr,"equalizer-page-check FAIL: %s\n",what.toRawUTF8());return false;};
        selectPage(4);
        const std::pair<const char*,Component*> entries[]={
            {"Mixer",railView.findChildWithID("public-mixer")},
            {"Equalizer",railView.findChildWithID("public-equalizer")},
            {"Settings",&railView.button(shell::Rail::appSettings)}};
        for (const auto& entry : entries)
            if (!entry.second || entry.second->getParentComponent()!=&railView || !entry.second->isVisible() ||
                entry.second->getTitle()!=entry.first)
                return fail("the rail has no visible "+String(entry.first)+" button");
        selectPage(3);
        if (page!=3 || !studio || studio->getParentComponent()!=this || !studio->isVisible() || studio->getWidth()<=0)
            return fail("selectPage(3) did not open the equalizer page");
        auto* power=byName(*studio,"DSP power");
        if (!power || !power->isVisible() || power->getTitle()!="Power" || power->getComponentID()!="public-equalizer-power")
            return fail("the page has no named Power button");
        std::function<ComboBox*(Component&)> outputs=[&outputs](Component& parent)->ComboBox*{
            for (auto* child : parent.getChildren()) {
                if (!child->isVisible()) continue;
                if (auto* box=dynamic_cast<ComboBox*>(child))
                    if (box->getTitle()=="Equalizer output") return box;
                if (auto* below=outputs(*child)) return below;
            }
            return nullptr;
        };
        if (!outputs(*studio)) return fail("the page has no Equalizer output list");
        std::function<String(Component&)> offer=[&offer](Component& parent)->String{
            for (auto* child : parent.getChildren()) {
                if (!child->isVisible()) continue;
                StringArray words{child->getName(),child->getTitle(),child->getComponentID()};
                if (auto* tip=dynamic_cast<TooltipClient*>(child)) words.add(tip->getTooltip());
                if (auto* button=dynamic_cast<Button*>(child)) words.add(button->getButtonText());
                if (auto* label=dynamic_cast<Label*>(child)) words.add(label->getText());
                for (const auto& word : words)
                    if (word.removeCharacters(" -_").containsIgnoreCase("ownaudio"))
                        return "\""+word+"\" on component name=\""+child->getName()+"\" id=\""+child->getComponentID()+"\"";
                const auto below=offer(*child);
                if (below.isNotEmpty()) return below;
            }
            return {};
        };
        const auto found=offer(*this);
        if (found.isNotEmpty()) return fail(found);
        if (!DspStudioTab::checkOwnRouteHidden()) return fail("a saved own audio request shows or starts the own route");
        if (studio->engineRunning() || FxController::getInstance().hasEngine()) return fail("an audio engine was built");
        std::puts("PASS equalizer-page-check: the rail has Mixer, Equalizer and Settings, the page has Power and the output list, no own route");
        return true;
    }
    static Component* byName(Component& root,const String& name){
        for(auto* c:root.getChildren()){if(c->getName()==name)return c;if(auto* f=byName(*c,name))return f;}
        return nullptr;
    }
    bool checkStripControls(int channel){
        auto& strip=*strips[channel];
        const auto label=labels.label(channel);
        const std::pair<const char*,bool> parts[]{
            {" fader",strip.personalFader().isVisible()},
            {" mute",strip.personalMuteButton().isVisible()},
            {" single fader",!strip.audienceFader().isVisible() && !strip.audienceMuteButton().isVisible()},
            {" no link or bus picker",!strip.linkButton().isVisible() && !strip.knobDropDown().isVisible() && !strip.buttonDropDown().isVisible()},
            {" header",strip.header().isVisible()}};
        for(const auto& part:parts)
            if(!part.second || !strip.isVisible()){
                std::fputs(("rack-check FAIL: "+label+part.first+" missing or hidden\n").toRawUTF8(),stderr);
                return false;
            }
        return true;
    }
    bool checkRackLinkGains(){
        const int channel=0;
        auto& strip=*strips[channel];
        strip.personalFader().setValue(45,sendNotificationSync);
        return levels[channel][MuteModel::personal]==45 && !strip.audienceFader().isVisible();
        return true;
    }
    bool checkStrips(){
        const int system=ChannelLabels::ids().indexOf("system");
        const int game=ChannelLabels::ids().indexOf("game");
        const int music=ChannelLabels::ids().indexOf("music");
        auto require=[](bool ok,const char* message){
            if(!ok)std::fprintf(stderr,"rack-check FAIL: %s\n",message);
            return ok;
        };
        for(int i=0;i<strips.size();++i)
            if(stripShown(i) && !checkStripControls(i))return false;
        if (!require(appRules.assign("rack-fixture.exe","game",false).isEmpty()
                    && appRules.assign("rack-music.exe","music",false).isEmpty(),"app fixture"))return false;
        // Feed the same snapshot format used by discovery. Unrelated and silent endpoints stay separate.
        motion=false;
        data=JSON::parse(R"json({"audio":{"endpoints":[)json"
        R"json(
            {"id":"game","flow":"playback","sessions":[{"app":"rack-fixture.exe","peak":0.25},{"app":"rack-fixture.exe","peak":0.5}]},
            {"id":"music","flow":"playback","sessions":[{"app":"rack-music.exe","peak":0.75}]},)json"
        R"json(
            {"id":"other","name":"Other speakers","flow":"playback","sessions":[{"peak":1.0}]}
        ]}})json");
        refreshEntries();
        const auto gamePeak=previewSessionPeaks[size_t(game)],musicPeak=previewSessionPeaks[size_t(music)];
        const auto visual=meterVisual(meterFrame.entries[size_t(game)]);
        if (!require(visual.state==ui::MeterVisualState::active &&
                     strips[game]->personalUi().getMeter().litCount(0)>0,
                     "a fake session peak must light the channel meter")) return false;
        if (!require(gamePeak==.5f && musicPeak==.75f && !previewSessionPeaks[size_t(system)],
                     "meters must follow independent session peaks")) return false;
        data=var();refreshEntries();
        if (!require(!previewSessionPeaks[size_t(game)] && !previewSessionPeaks[size_t(music)],
                     "meters must clear when sessions disappear")) return false;
        refreshRack();
        if(!require(strips[game]->appsText().trim()=="rack-fixture.exe"
                    && strips[music]->appsText().trim()=="rack-music.exe"
                    && strips[system]->appsText().isEmpty(),"app rules must stay on their assigned strip"))return false;

        pressMute(system,false);
        if (!require(muted[system][0] && !muted[system][1] && !muted[system][2],"one mute per channel")) return false;
        pressMute(system,false);
        if (!require(!muted[system][0],"second press unmutes")) return false;
        std::puts("PASS rack-check: five strips, one fader and mute per channel, app assignments and peaks");
        return true;
    }
    bool checkRoutingControls(){
        selectPage(9);
        ui::Fader untouched;
        int commits=0;
        untouched.onValueChange=[&commits](float){++commits;};
        untouched.setValue(1.f,false);
        untouched.setValue(1.f,true);
        untouched.setValue(1.f,true);
        if (commits!=1) {
            std::fputs("ui-check FAIL: the first edit at the shown default must commit once\n",stderr);
            return false;
        }
        if (!appSettingsPage.offersOnlyMuteShortcuts() ||
            dispatchHotkey("profile:snapshot:held-profile") || dispatchHotkey("profile:live:device")) {
            std::fputs("ui-check FAIL: Public Settings or shortcut dispatch still offers mixer profiles\n",stderr);
            return false;
        }
        if (appSettingsPage.offersDspShortcuts()) {
            std::fputs("ui-check FAIL: Settings offers shortcuts that cannot register\n",stderr);
            return false;
        }
        const auto previousSize = getLocalBounds();
        const auto previousLayout = shellLayout;
        for (const auto size : {Point<int>{835,640}, Point<int>{1160,778},
                                Point<int>{1920,1030}, Point<int>{2560,1030}}) {
            resizePublicCheckFrame(size);
            if (!appSettingsPage.isVisible() || !body.contains(appSettingsPage.getBounds()) ||
                appSettingsPage.usesColumns() != (size.x >= 1160) || !appSettingsPage.checkPublicLayout()) {
                std::fprintf(stderr,"ui-check FAIL: Public Settings layout at %dx%d\n",size.x,size.y);
                return false;
            }
        }
        setSize(previousSize.getWidth(),previousSize.getHeight());
        restorePublicCheckLayout(previousLayout);
        std::puts("PASS ui-check: Public Settings fits at all four sizes");
        if (glass.getButtonText() != "Glass effects" || characters.getButtonText() != "Show characters")
            return false;
#if EZ_EQUALIZER
        selectPage(3);
        resizePublicCheckFrame({1160,778});
        if (!studio || !studio->checkPublicToolbar()) {
            std::fputs("ui-check FAIL: Public Sound Enhancer toolbar or first effects at 1160x778\n",stderr);
            return false;
        }
        setSize(previousSize.getWidth(),previousSize.getHeight());
        restorePublicCheckLayout(previousLayout);
#endif
        selectPage(4);
        return appView.isVisible() && appView.getWidth()>0 && apps::AssignmentsView::uiCheck();
    }
    static bool checkEzs041(const File& shots);
    bool loaded() const{return ready;}

    void applyEzs041Layout(const ui::Ezs041Layout& layout) {
        const bool rescale=!shellLayout || shellLayout->scale!=layout.scale;
        shellLayout=layout;
        if (rescale) applyMixerLook();
        resized();
        repaint();
    }
    ui::Tokens chromeTokens() const { return mixerTokens(); }
    std::function<void(const ui::Tokens&)> chromeChanged;

    void paintMixerTitle(Graphics& g,const char* icon="sliders-horizontal",const char* title="Mixer",bool fullWidth=false) {
        if (!shellLayout) return;
        const auto& layout=*shellLayout;
        const auto tokens=mixerTokens();
        const auto rect=[&](size_t i) {
            return mixerTitleRect(i)
                .translated(layout.centeredDocumentX(),0);
        };
        const auto rule=rect(24);
        ui::paintPageTitle(g,tokens,icon,title,rect(22).toFloat(),rect(23).toFloat(),
                           fullWidth ? rule.withWidth(body.getWidth()-2*layout.px(13)) : rule);
    }

    juce::Rectangle<int> mixerTitleRect(size_t index) const {
        return ui::ezs041ScaleRect(ui::ezs041ChromeRects[index].rect, shellLayout->scale,
                                   ui::ezs041ChromeRects[8].rect.getPosition());
    }


    void resized() override{
        const bool shellPage=page==4||page>=7;
        rail={0,0,shell::Rail::width,getHeight()};
        body=getLocalBounds().withTrimmedLeft(rail.getWidth()).reduced(shellPage?0:28,0);
        if (ezs041 && shellLayout) {
            rail=shellLayout->bounds(ui::Ezs041RectId::rail).translated(0,-shellLayout->pageBounds().getY());
            body=shellLayout->pageBounds().translated(0,-shellLayout->pageBounds().getY());
        }
        rail.setHeight(getHeight()); // No top bar: the console starts under the title bar and the rail fills it.
        railView.setBounds(rail);
        const auto pageArea=ezs041 && shellLayout
            ?shellLayout->documentViewportBounds().translated(0,-shellLayout->pageBounds().getY())
            :body.withTrimmedBottom(29);
        appSettingsPage.setVisible(page==9);
        appSettingsPage.setBounds(pageArea.withTrimmedTop(ezs041 && shellLayout
            ? shellLayout->px(settingsTitleHeight) : settingsTitleHeight));
        const bool rack=page==4;
        rackViewport.setVisible(rack);
        characterSlot.setVisible(rack);
        characterSlot.setBounds(body.getRight()-44,getHeight()-38,36,36);
        const auto mixTokens=mixerTokens();
        if (!strips.isEmpty() && strips[0]->personalUi().tokens.scale!=mixTokens.scale) applyMixerLook();
        rackViewport.setBounds(body.getX()+6,68,jmax(0,body.getWidth()-12),jmax(0,getHeight()-102));
        {
            syncViewOrder();
            for (auto* strip:strips) strip->setVisible(rack);
            const int stripTop=mixTokens.px(44.f);
            const int stripHeight=mixTokens.px(503.f);
            const int gap=mixTokens.px(16.f);
            const int appTop=stripTop+stripHeight+mixTokens.px(18.f);
            const int appHeight=appView.preferredHeight();
            const int contentHeight=appTop+appHeight+mixTokens.px(8.f);
            const int scrollWidth=contentHeight>rackViewport.getHeight()?rackViewport.getScrollBarThickness():0;
            const int contentWidth=jmax(0,rackViewport.getWidth()-scrollWidth);
            const int inset=mixTokens.px(7.f);
            const int stripBudget=jmax(0,contentWidth-2*inset-(publicChannelCount-1)*gap);
            int pos=1;
            for(const int i:viewOrder()){
                auto* strip=strips[i];
                const int slot=pos-1;
                const int left=slot*stripBudget/publicChannelCount;
                const int right=(slot+1)*stripBudget/publicChannelCount;
                strip->setBounds(inset+slot*gap+left,stripTop,right-left,stripHeight);
                const auto area=strip->getLocalBounds();
                appView.appsInStrip(i).setBounds(area.withTrimmedTop(area.getHeight()-mixTokens.px(150.f))
                    .withTrimmedBottom(mixTokens.px(66.f)).reduced(mixTokens.px(10.f),0));
                strips[i]->resized();
                strip->setComponentID("chrome.channelSlot."+String(pos-1));
                strips[i]->setExplicitFocusOrder(++pos);
            }
            appView.setBounds(2,appTop,jmax(0,contentWidth-4),appHeight);
            rackContents.setSize(contentWidth,contentHeight);
            if (ezs041) characterSlot.setComponentID("mascot");
        }
#if EZ_EQUALIZER
        installFxSound.setVisible(showFxSoundInstall());
        installFxSound.setTextColour(quiet());
        installFxSound.setBounds(body.getX()+12,96,jmax(0,body.getWidth()-24),70);
        if (studio) {
            studio->setVisible(page==3 && !showFxSoundInstall());
            studio->setEnabled(!persistAppearance || !discoverAudio || fxsoundAvailable);
            studio->setBounds(body.getX(),90,body.getWidth(),jmax(0,getHeight()-112));
        }
#endif
        guide.fit();
    }
    void paint(Graphics& g) override{
        if (page==9 && !(ezs041 && shellLayout)) workspaceMaterial(g,getLocalBounds().toFloat());
        else backdrop.paint(g,getLocalBounds(),mixerTokens(),publicCircuitTop());
        if (page==9) {
            if (ezs041 && shellLayout) paintPublicTitle(g,"settings","Settings",true);
            else style.text(g,"Settings",{body.getX()+8,8,body.getWidth()-16,56},42,pale(),true);
        }
        if (page==3) {
            if (ezs041 && shellLayout) paintPublicTitle(g,"audio-lines","Sound Enhancer");
            else style.text(g,tabs[page],publicTitleBounds(),50,pale(),true);
        }
        if (page==4) {
            if (ezs041 && shellLayout) paintPublicTitle(g,"sliders-horizontal","Mixer");
            else style.text(g,"Mixer",publicTitleBounds(),42,pale(),true);
        }
        style.text(g,err.isNotEmpty()?err:notice,body.withTop(getHeight()-29).withHeight(23),14,err.isEmpty()?quiet():amber());
    }
    void paintOverChildren(Graphics& g) override {
        const juce::String message = page == 4 && sessionRecoveryBlocked
            ? juce::String("Could not save recovery data. Try the control again.") : viewSaveError;
        if (message.isEmpty()) return;
        const auto banner=body.withTop(getHeight()-29).withHeight(29);
        g.setColour(mixerTokens().window);
        g.fillRect(banner);
        style.text(g,message,banner.reduced(8,0),14,amber());
    }
    ui::Backdrop backdrop;
    juce::Rectangle<int> publicTitleBounds() const {
        if (ezs041 && shellLayout)
            return mixerTitleRect(22).getUnion(mixerTitleRect(23)).getUnion(mixerTitleRect(24)).translated(body.getX(),0);
        if (page==3) return {body.getX(),16,body.getWidth(),62};
        return {body.getX()+8,8,body.getWidth()-16,56};
    }
    int publicCircuitTop() const {
        return page==3 || page==4 ? publicTitleBounds().getBottom()+4 : 0;
    }
    // The page title at the console's left edge. The Personal rack paints it inside its own scrolling document.
    void paintPublicTitle(Graphics& g,const char* icon,const char* title,bool fullWidth=false) {
        const Graphics::ScopedSaveState state(g);
        g.addTransform(AffineTransform::translation(float(body.getX()-shellLayout->centeredDocumentX()),0.f));
        paintMixerTitle(g,icon,title,fullWidth);
    }
    static constexpr int settingsTitleHeight=66;
    // Declared LAST so it is destroyed FIRST (before patchBay, the UI and the models).
    std::unique_ptr<ezsound::hotkeys::HotkeySettings> shortcuts;
};
#include "EZControlChecks.h"

inline constexpr wchar_t consoleWindowProperty[]=L"EZSound.Public.Console";
inline BOOL CALLBACK findConsoleWindow(HWND window,LPARAM result) {
    if (!GetPropW(window,consoleWindowProperty)) return TRUE;
    *reinterpret_cast<HWND*>(result)=window;
    return FALSE;
}

inline bool activateConsoleWindow() {
    HWND window=nullptr;
    for (int attempt=0;attempt<100 && !window;++attempt) {
        EnumWindows(findConsoleWindow,reinterpret_cast<LPARAM>(&window));
        if (!window) Sleep(20);
    }
    if (!window) return false;
    if (IsIconic(window)) ShowWindowAsync(window,SW_RESTORE);
    SetForegroundWindow(window);
    return true;
}
class ConsoleWindow final : public DocumentWindow {
    ConsoleChromeLook chrome;
    bool enabledChrome=false;
    bool layingOut=false;
    bool fixturePeerValid=true;
    Console* console=nullptr;
    Component* makeWorkspace(bool production,const File& fixtureTagFile){
        (void)fixtureTagFile;
        auto* c=new Console({},!ezs041FixtureAllowed() || production,production,ezs041FixtureAllowed());
        console=c;
        // Test hook (EZS-002, tests/panel_window.py): open on one page, for example "studio".
        // It runs after the window shows, so the startup order (icon before visible) stays the same as a normal start.
        if(auto open=SystemStats::getEnvironmentVariable("EZSOUND_OPEN_PAGE",{});open.isNotEmpty())
            MessageManager::callAsync([safe=Component::SafePointer<Console>(c),open]{if(safe)safe->preview(open);});
        if (production) c->startShortcuts();
        return c;
    }
public:
    explicit ConsoleWindow(bool production,bool show=true,const File& fixtureTagFile={}):DocumentWindow({},ink(),allButtons,false){
        enabledChrome=production || ezs041FixtureAllowed();
        if (enabledChrome) setLookAndFeel(&chrome);
        setUsingNativeTitleBar(!enabledChrome);
        setContentOwned(makeWorkspace(production,fixtureTagFile),true);
        getContentComponent()->setExplicitFocusOrder(4);
        if (enabledChrome) {
            setChromeTokens(console->chromeTokens());
            console->chromeChanged=[this](const ui::Tokens& tokens){setChromeTokens(tokens);};
        }
        setResizable(true,false);
        setResizeLimits(835,640,2200,1400);
        const auto size=Desktop::getInstance().getDisplays().getPrimaryDisplay()->userArea;
        const auto reference=ui::ezs041ChromeRects[15].rect;
        centreWithSize(jmin(reference.w,size.getWidth()-28),jmin(reference.h,size.getHeight()-60));
        if (show) {
            createNativeWindow(*this, "EZ Sound");
        }
        if (fixturePeerValid) setVisible(true);
        // Runs after the EZSOUND_OPEN_PAGE call that makeWorkspace queued. Does nothing outside the test fixture.
        if (!production && ezs041FixtureAllowed())
            MessageManager::callAsync([safe=Component::SafePointer<Console>(console)]{if(safe)safe->applyShotFixture();});
        if (show && production)
            fixturePeerValid=SetPropW(static_cast<HWND>(getWindowHandle()),consoleWindowProperty,
                                      reinterpret_cast<HANDLE>(this))!=FALSE;
    }
    ~ConsoleWindow() override {
        if (const auto window=static_cast<HWND>(getWindowHandle())) {
            RemovePropW(window,consoleWindowProperty);
            RemoveWindowSubclass(window,sessionEndProc,sessionEndHook);
        }
        if (console) console->chromeChanged={};
        console=nullptr;
        clearContentComponent();
        setLookAndFeel(nullptr);
    }
    bool fixturePeerReady() const noexcept { return fixturePeerValid; }
    // The window has the keyboard only when no control has it. Tab cannot leave a window with no parent.
    void focusGained(FocusChangeType) override {
        MessageManager::callAsync([safe=Component::SafePointer<ConsoleWindow>(this)]{
            if (safe!=nullptr && safe->console && Component::getCurrentlyFocusedComponent()==safe.getComponent())
                safe->console->focusMixer();
        });
    }
    // Runs for each new native window, so a window that JUCE creates again is hooked too.
    void parentHierarchyChanged() override {
        DocumentWindow::parentHierarchyChanged();
        if (const auto window=static_cast<HWND>(getWindowHandle()))
            SetWindowSubclass(window,sessionEndProc,sessionEndHook,reinterpret_cast<DWORD_PTR>(this));
    }
private:
    static constexpr UINT_PTR sessionEndHook=1;
    // JUCE 6.1.6 answers WM_QUERYENDSESSION and ignores WM_ENDSESSION. Windows can end the process when this
    // returns, so the save and restore run here, without a box. A cancelled shutdown (FALSE) changes nothing.
    static LRESULT CALLBACK sessionEndProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam,
                                           UINT_PTR hook,DWORD_PTR owner) {
        if (message==WM_ENDSESSION && wParam!=FALSE) {
            if (auto* console=reinterpret_cast<ConsoleWindow*>(owner)->console) {
                console->saveAndRestore(std::chrono::milliseconds(1500));
                console->stopEqualizerEngine();
            }
        }
        if (message==WM_NCDESTROY) RemoveWindowSubclass(window,sessionEndProc,hook);
        return DefSubclassProc(window,message,wParam,lParam);
    }
public:
    void setChromeTokens(const ui::Tokens& tokens) {
        chrome.tokens=tokens;
        repaint();
    }
    void resized() override {
        if (layingOut) {DocumentWindow::resized();return;}
        const ScopedValueSetter<bool> layoutGuard(layingOut,true);
        if (!enabledChrome || !console) {DocumentWindow::resized();return;}
        const auto layout=ui::Ezs041Layout::fromFrame(getLocalBounds(),0);
        setTitleBarHeight(layout.bounds(ui::Ezs041RectId::titleBar).getHeight());
        DocumentWindow::resized();
        console->applyEzs041Layout(layout);
        setChromeTokens(console->chromeTokens());
    }
    BorderSize<int> getContentComponentBorder() override {
        if (!enabledChrome) return DocumentWindow::getContentComponentBorder();
        const auto layout=ui::Ezs041Layout::fromFrame(getLocalBounds(),0);
        return {layout.bounds(ui::Ezs041RectId::titleBar).getHeight(),0,0,0};
    }
    void closeButtonPressed() override{
        if(!console || console->requestWindowClose())MessageManager::getInstance()->stopDispatchLoop();
    }
};
inline bool Console::checkEzs041(const File& shots) {
    if (!ezs041FixtureAllowed() || !shots.isAChildOf(ezs::redirectedDataFolder()) || !shots.createDirectory()) return false;
    ConsoleWindow window(false,false,shots.getChildFile("fixture-device-tags.json"));
    auto* console=dynamic_cast<Console*>(window.getContentComponent());
    if (!console) return false;
    auto& view=*console;
    view.applyMotionPreference(false);
    constexpr const char* apps[]{"Browser.exe","Chat.exe","Game.exe","Music.exe","System.exe"};
    constexpr const char* targets[]{"browser","chat","game","music","system"};
    for (size_t i=0;i<std::size(apps);++i) view.appRules.assign(apps[i],targets[i],false);
    view.data=JSON::parse(R"({"audio":{"endpoints":[{"id":"fixture-playback","flow":"playback","sessions":[
        {"app":"Browser.exe","peak":0.25},{"app":"Chat.exe","peak":0.1},{"app":"Game.exe","peak":0.5},
        {"app":"Music.exe","peak":0.65},{"app":"System.exe","peak":0.3}
    ]}]}})");
    view.refreshRack();
    const auto reference=ui::ezs041ChromeRects[15].rect;
    window.setSize(reference.w,reference.h);
    view.selectPage(4);
    if (!view.checkStripIcons() || !view.checkPublicMixerRack()) return false;
    const auto rectangle=[](juce::Rectangle<int> r) {
        return var(Array<var>{r.getX(),r.getY(),r.getWidth(),r.getHeight()});
    };
    auto document=var(new DynamicObject());
    auto put=[](var& object,const Identifier& id,var value){object.getDynamicObject()->setProperty(id,std::move(value));};

    const auto capture=[&](const String& name) {
        ui::Meter::resetTestCounters();
        const auto image=window.createComponentSnapshot(window.getLocalBounds(),true);
        FileOutputStream output(shots.getChildFile(name+".png"));
        if (!image.isValid() || !output.openedOk() || !output.setPosition(0)
            || output.truncate().failed() || !PNGImageFormat().writeImageToStream(image,output)) return false;
        var record(new DynamicObject());
        put(record,"width",image.getWidth());
        put(record,"height",image.getHeight());
        put(record,"theme",String(theme().id));
        put(record,"scale",view.shellLayout->scale);
        // Offscreen snapshots are logical pixels. Native peer DPI is recorded separately.
        put(record,"dpi",96);
        const auto viewArea=window.getLocalArea(&view.rackContents,view.rackViewport.getViewArea());
        put(record,"rackVisibleBounds",rectangle(viewArea));
        put(record,"rackScale",view.mixerTokens().scale);
        put(record,"rackHorizontalScroll",view.rackViewport.getHorizontalScrollBar().isVisible());
        const auto origin=view.shellLayout->pageBounds().getPosition();
        put(record,"transformOrigin",rectangle({origin.x,origin.y,0,0}));
        Array<var> elements;
        std::map<const Component*,String> semanticIds;
        const auto walk=[&](auto&& self,Component& component,juce::Rectangle<int> clip,const String& parent) -> void {
            if (!component.isVisible()) return;
            const auto bounds=window.getLocalArea(&component,component.getLocalBounds());
            const auto visible=clip.getIntersection(bounds);
            auto id=component.getComponentID();
            if (id.isNotEmpty() && parent.startsWith("chrome.channelSlot.")) id=parent+"."+id;
            if (id.isNotEmpty()) {
                semanticIds[&component]=id;
                var item(new DynamicObject());
                put(item,"semanticId",id);
                put(item,"parentId",parent);
                put(item,"bounds",rectangle(bounds));
                put(item,"clip",rectangle(clip));
                put(item,"visibleRect",rectangle(visible));
                put(item,"text",component.getTitle());
                put(item,"description",component.getDescription());
                put(item,"enabled",component.isEnabled());
                put(item,"focusable",component.getWantsKeyboardFocus());
                if (const auto* button=dynamic_cast<const Button*>(&component)) put(item,"selected",button->getToggleState());
                elements.add(item);
            }
            for (auto* child:component.getChildren()) self(self,*child,visible,id.isEmpty()?parent:id);
        };
        walk(walk,window,window.getLocalBounds(),{});
        put(record,"elements",elements);
        // Forward walks the traverser's next call from its default component. Reverse starts at the last component
        // and uses the previous call, so the test's reverse == forward[::-1] compares two real walks.
        Array<var> forward,reverse;
        if (auto traverser=window.createKeyboardFocusTraverser()) {
            const auto label=[&](Component* item) { return item && item->isEnabled() && semanticIds.count(item); };
            std::vector<Component*> chain;
            auto* first=traverser->getDefaultComponent(&window);
            for (auto* item=first;item && chain.size()<4096 && (chain.empty() || item!=first);item=traverser->getNextComponent(item))
                chain.push_back(item);
            for (auto* item:chain) if (label(item)) forward.add(semanticIds.at(item));
            auto* item=chain.empty()?nullptr:chain.back();
            for (size_t step=0;item && step<chain.size();++step,item=traverser->getPreviousComponent(item))
                if (label(item)) reverse.add(semanticIds.at(item));
        }
        put(record,"focusForward",forward);
        put(record,"focusReverse",reverse);
        const auto tokens=view.mixerTokens();
        const auto rgb=[](Colour colour) {return var(Array<var>{colour.getRed(),colour.getGreen(),colour.getBlue()});};
        put(record,"panel",rgb(tokens.panel));
        put(record,"stripHeader",rgb(tokens.channel(ui::Channel::system).header));
        put(record,"stripFace",rgb(tokens.channel(ui::Channel::system).face));
        put(record,"textMain",rgb(tokens.textMain));
        put(record,"edge",rgb(tokens.edge));
        put(record,"glow",rgb(tokens.glow));
        put(record,"surface",int(tokens.surface));
        const auto base=ui::Tokens::forTheme(tokens.id);
        put(record,"windowToken",rgb(base.window));
        put(record,"panelToken",rgb(base.panel));
        put(record,"textContrast",ui::contrastRatio(tokens.textMain,tokens.panel));
        const int mic=ChannelLabels::ids().indexOf("system");
        put(record,"mic",rectangle(window.getLocalArea(view.strips[mic],view.strips[mic]->getLocalBounds())));
        auto& meter=view.strips[mic]->personalUi().getMeter();
        put(record,"meterStyle",int(tokens.meterStyle));
        put(record,"lit",Array<var>{meter.litCount(0),meter.litCount(1)});
        put(record,"segments",Array<var>{meter.segmentCount(0),meter.segmentCount(1)});
        const auto visual=meterVisual(view.meterFrame.entries[size_t(mic)]);
        put(record,"normalized",Array<var>{visual.lanes[0].peak,visual.lanes[1].peak});
        put(record,"styleFallbacks",var(int64(ui::Meter::styleFallbackCount())));
        const auto geometry=meter.paintGeometry();
        bool continuous=true;
        for (size_t i=0;i<geometry.lanes.size();++i)
            continuous &= std::abs(geometry.coreExtents[i]-geometry.lanes[i].getHeight()*visual.lanes[i].peak)<=2.f;
        put(record,"continuousGeometryVerified",continuous);
        put(document,Identifier(name),record);
        return true;
    };

    const auto sampleMic=[&](float left,float right) {
        auto& entry=view.meterFrame.entries[0];
        entry.available=true;
        entry.source=ezmix::MeterSource::stripTap;
        entry.lanes={{{left,ezmix::kMeterFloorDb,true,false},{right,ezmix::kMeterFloorDb,true,false}}};
        view.updateStripMeters(0);
    };
    view.changeTheme(themeIndexFor("cyberpunk"));
    sampleMic(-6.f,-12.f);
    bool ok=capture("EZS041-S01-assignments-1672");
    const int mic=ChannelLabels::ids().indexOf("system");
    auto& micStrip=*view.strips[mic];
    view.selectPage(4);
    window.setSize(835,640);
    if (!view.checkStripIcons() || !view.checkPublicMixerRack()) return false;
    ok=capture("EZS041-compact-835") && ok;
    window.setSize(1160,778);
    if (!view.checkStripIcons() || !view.checkPublicMixerRack() ||
        view.rackViewport.getVerticalScrollBar().isVisible()) return false;
    ok=capture("EZS041-legacy-1160") && ok;
    window.setSize(1672,940);
    if (!view.checkPublicMixerRack()) return false;
    ok=capture("EZS041-wide-1672") && ok;
    window.setSize(reference.w,reference.h);

    for (const auto& id:ui::Tokens::themeIds()) {
        view.changeTheme(themeIndexFor(id));
        sampleMic(-6.f,-12.f);
        ok=capture("EZS041-theme-"+id+"-1672") && ok;
    }
    view.changeTheme(themeIndexFor("cyberpunk"));
    ok=capture("EZS041-meter-active-1672") && ok;
    sampleMic(ezmix::kMeterFloorDb,ezmix::kMeterFloorDb);
    ok=capture("EZS041-meter-silence-1672") && ok;

    view.glass.setToggleState(false,dontSendNotification);
    view.glass.onClick();
    ok=capture("EZS041-glass-off-1672") && ok;
    view.glass.setToggleState(true,dontSendNotification);
    view.glass.onClick();
    ok=capture("EZS041-glass-on-1672") && ok;
    view.glass.setToggleState(false,dontSendNotification);
    view.glass.onClick();


    ezmix::MeterFeed clockCheck;
    clockCheck.bind(0,{ezmix::MeterSignal::strip,0,7,"fixture-mic"});
    constexpr uint64_t start=1000000000;
    ezmix::MeterObservation observation{0,1,7,start,ezmix::MeterSource::endpoint,{.5f,0.f},{0.,0.},1,true};
    clockCheck.publishObservation(observation);
    clockCheck.tick(start,{});
    clockCheck.tick(start+249000000,{});
    const bool fresh249=clockCheck.frame().entries[0].available && !clockCheck.frame().entries[0].lanes[1].present;
    clockCheck.tick(start+250000000,{});
    const bool stale250=clockCheck.frame().entries[0].stale;
    observation.generation=6;
    observation.observedAtNs=start+251000000;
    clockCheck.publishObservation(observation);
    clockCheck.tick(observation.observedAtNs,{});
    const bool oldRejected=!clockCheck.frame().entries[0].available;
    ezmix::MeterModel ballistics;
    ballistics.feedStats(0,1.f,1.,1);
    ballistics.tick(0.f);
    const bool clipLatched=ballistics.read(0).clip;
    ballistics.clearClip(0);
    const bool clipCleared=!ballistics.read(0).clip;
    for (int tick=0;tick<60;++tick) ballistics.tick(1.f/60.f);
    const auto holdAtOneSecond=ballistics.read(0).holdDb;
    for (int tick=0;tick<60;++tick) ballistics.tick(1.f/60.f);
    const auto releaseInOneSecond=holdAtOneSecond-ballistics.read(0).holdDb;
    var checks(new DynamicObject());
    put(checks,"freshAt249Ms",fresh249);
    put(checks,"staleAt250Ms",stale250);
    put(checks,"oldGenerationRejected",oldRejected);
    put(checks,"clipClears",clipLatched && clipCleared);
    put(checks,"holdsOneSecond",std::abs(holdAtOneSecond)<=ezmix::kMeterFallDbPerSec/60.f);
    put(checks,"releaseAt11_76DbPerSecond",std::abs(releaseInOneSecond-11.76f)<=.10f);
    const auto currentMic=view.meterFrame.entries[mic];
    const bool micRoute=view.routes[mic][0], micMute=view.muted[mic][0];
    const auto meterStatus=[&] (bool routed,bool muted,ezmix::MeterFrameEntry entry) {
        view.routes[mic][0]=routed;
        view.muted[mic][0]=muted;
        view.meterFrame.entries[mic]=entry;
        view.updateStripMeters(0);
        return micStrip.personalUi().getMeter().getDescription().upToFirstOccurrenceOf(".",false,false);
    };
    ezmix::MeterFrameEntry silent;
    silent.available=true;
    silent.lanes[0].present=silent.lanes[1].present=true;
    ezmix::MeterFrameEntry stale;
    stale.stale=true;
    put(document,"meterLabels",Array<var>{
        meterStatus(true,false,silent),meterStatus(false,false,silent),meterStatus(true,true,silent),
        meterStatus(true,false,stale),meterStatus(true,false,{})});
    view.routes[mic][0]=micRoute;
    view.muted[mic][0]=micMute;
    view.meterFrame.entries[mic]=currentMic;
    put(document,"meterChecks",checks);

    const bool savedLayout=shots.getChildFile("layout.json").replaceWithText(JSON::toString(document));
    if (!savedLayout || !ok || !fresh249 || !stale250 || !oldRejected) return false;
    return true;
}

inline int openWindow(bool production = true, bool recoverOwnAudio = false, void (*beforeWindow)() = nullptr)
{
    HANDLE owner=nullptr;
    if (production) {
        owner=CreateMutexW(nullptr,FALSE,L"Local\\EZSoundWindowOwner");
        if (!owner) {
            std::fputs("Could not create the mixer window lock.\n",stderr);
            return 2;
        }
        if (GetLastError()==ERROR_ALREADY_EXISTS) {
            CloseHandle(owner);
            return activateConsoleWindow() ? 0 : 2;
        }
    }
    const std::unique_ptr<void,decltype(&CloseHandle)> lease(owner,CloseHandle);
    if (production && recoverOwnAudio && !::ezs::dataFolderIsRedirected()) ownaudio::recoverAtStartup();
    ScopedJuceInitialiser_GUI gui;
    if (beforeWindow) beforeWindow();
    ConsoleWindow window(production);
    if (!window.fixturePeerReady()) return 2;
    MessageManager::getInstance()->runDispatchLoop();
    return 0;
}
inline int snapshot(String page){
    ScopedJuceInitialiser_GUI gui;
    Console c({},false);
    // Test hook: EZSOUND_FIXTURE_SIZE=WxH renders at that size (the mock pictures are 1754x1011).
    {const auto size=StringArray::fromTokens(SystemStats::getEnvironmentVariable("EZSOUND_FIXTURE_SIZE",{}),"x",{});
     if(size.size()==2&&size[0].getIntValue()>200&&size[1].getIntValue()>200)c.setSize(size[0].getIntValue(),size[1].getIntValue());}
    c.showPictureFixture(page);
    const auto image=c.createComponentSnapshot(c.getLocalBounds());MemoryOutputStream out;
    if(!PNGImageFormat().writeImageToStream(image,out))return 3;DWORD n=0;return WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),out.getData(),DWORD(out.getDataSize()),&n,nullptr)&&n==out.getDataSize()?0:3;}
}
