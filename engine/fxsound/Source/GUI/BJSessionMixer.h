#pragma once
#include "../EZEdition.h"
#include "../BJMixer.h"
#include "../EZStyle.h"

// The snapshot and all Core Audio calls run away from the UI and audio threads.
class BJSessionMixer final : public Component {
public:
    explicit BJSessionMixer(bool read=true) {
        style.setEzs041Tokens(ez::themedTokens());
        outputs.setLookAndFeel(&style);
        apps.setLookAndFeel(&style);
        for (Component* c: std::initializer_list<Component*>{&hardware,&defaults,&outputs,&apps,&gain,&mute,&apply,&refresh,&message})
            addAndMakeVisible(c);
        outputs.setName("Playback endpoint"); apps.setName("Application session");
        outputs.setTextWhenNothingSelected("Select a playback endpoint");
        apps.setTextWhenNothingSelected("Select an application");
        gain.setName("Session volume"); gain.setRange(0,100,1); gain.setTextValueSuffix(" %");
        gain.setSliderStyle(Slider::LinearHorizontal); gain.setTextBoxStyle(Slider::TextBoxRight,false,70,24);
        const auto text=ez::themedTokens().textMain;   // readable on the token ground of a light or dark theme
        for (auto* label: {&hardware,&defaults,&message}) label->setColour(Label::textColourId,text);
        gain.setColour(Slider::textBoxTextColourId,text);
        outputs.onChange=[this]{ selectEndpoint(); };
        apps.onChange=[this]{ selectSession(); };
        refresh.onClick=[this]{ load(); };
        apply.onClick=[this]{ submit(false); };
        mute.onClick=[this]{ submit(true); };
        setSize(650,310);
        if (read) load();
    }
    ~BJSessionMixer() override {
        outputs.setLookAndFeel(nullptr);
        apps.setLookAndFeel(nullptr);
    }
    ComboBox& applicationBox() { return apps; }
    void paint(Graphics& g) override { g.fillAll(ez::themedTokens().window); }
    bool hasSnapshot() const { return !busy && !playback.empty(); }
    void resized() override {
        auto b=getLocalBounds().reduced(18);
        auto header=b.removeFromTop(36); refresh.setBounds(header.removeFromRight(88)); hardware.setBounds(header);
        defaults.setBounds(b.removeFromTop(30)); b.removeFromTop(8);
        outputs.setBounds(b.removeFromTop(34)); b.removeFromTop(8); apps.setBounds(b.removeFromTop(34)); b.removeFromTop(12);
        auto controls=b.removeFromTop(36);
        mute.setBounds(controls.removeFromRight(85).reduced(2)); apply.setBounds(controls.removeFromRight(95).reduced(2)); gain.setBounds(controls);
        message.setBounds(b.reduced(0,6));
    }
private:
    Label hardware,defaults,message;
    ez::Style style;
    ComboBox outputs,apps;
    Slider gain;
    TextButton apply{"Set volume"},mute{"Mute"},refresh{"Refresh"};
    var endpoints,sessionRows;
    std::vector<var> playback;
    bool busy=false;

    void setBusy(bool value) {
        busy=value;
        outputs.setEnabled(!busy); apps.setEnabled(!busy); refresh.setEnabled(!busy);
        selectSession();
    }
    void load(bool edit=false, bool editMute=false) {
        String endpoint,session;
        if (outputs.getSelectedItemIndex()>=0) endpoint=playback.at(outputs.getSelectedItemIndex())["id"].toString();
        if (apps.getSelectedItemIndex()>=0) session=sessionRows[apps.getSelectedItemIndex()]["id"].toString();
        auto amount=editMute ? var(!bool(sessionRows[apps.getSelectedItemIndex()]["muted"])) : var(gain.getValue()*.01);
        setBusy(true); message.setText(edit?"Applying session change…":"Reading Windows audio…",dontSendNotification);
        Component::SafePointer<BJSessionMixer> safe(this);
        pool.addJob([safe,edit,editMute,amount,endpoint,session]{
            auto state=edit ? bj::setSession(endpoint,session,editMute,amount) : bj::discoverMixer();
            MessageManager::callAsync([safe,state,endpoint,session]{
                if (safe) safe->display(state,endpoint,session);
            });
        });
    }
    void submit(bool editMute) { if (!busy && apps.getSelectedItemIndex()>=0) load(true,editMute); }
    void display(const var& state,const String& endpoint,const String& session) {
        if (!bool(state["ok"])) {
            setBusy(false); message.setText(state["error"].toString(),dontSendNotification); return;
        }
        for (const auto& row:*state["audio"]["defaults"].getArray())
            if (row["flow"].toString()=="playback" && row["role"].toString()=="multimedia")
                defaults.setText("Default for EZ Sound   "+row["name"].toString(),dontSendNotification);
        endpoints=state["audio"]["endpoints"]; playback.clear(); outputs.clear(dontSendNotification);
        int selected=0,defaultIndex=0;
        for (const auto& row:*endpoints.getArray()) {
            if (row["flow"].toString()!="playback") continue;
            playback.push_back(row); int index=int(playback.size());
            outputs.addItem(row["name"].toString(),index);
            if (row["id"].toString()==endpoint) selected=index;
            for (const auto& r:*state["audio"]["defaults"].getArray())
                if (r["flow"].toString()=="playback" && r["role"].toString()=="multimedia" && r["id"]==row["id"]) defaultIndex=index;
        }
        outputs.setSelectedId(selected?selected:defaultIndex,dontSendNotification); selectEndpoint();
        for (int i=0;i<sessionRows.size();++i)
            if (sessionRows[i]["id"].toString()==session) apps.setSelectedId(i+1,dontSendNotification);
        setBusy(false);
        message.setText(String(sessionRows.size())+" Windows audio sessions on this endpoint",dontSendNotification);
    }
    void selectEndpoint() {
        apps.clear(dontSendNotification); sessionRows=var();
        auto i=outputs.getSelectedItemIndex();
        if (i>=0) sessionRows=playback.at(i)["sessions"];
        for (int j=0;j<sessionRows.size();++j) {
            auto row=sessionRows[j]; String name=row["app"].toString();
            if (name.isEmpty()) name="Process "+row["pid"].toString();
            apps.addItem(name+"   ·   "+String(roundToInt(double(row["gain"])*100))+" %",j+1);
        }
        if (sessionRows.size()) apps.setSelectedId(1,dontSendNotification);
        selectSession();
        message.setText(String(sessionRows.size())+" Windows audio sessions on this endpoint",dontSendNotification);
    }
    void selectSession() {
        auto i=apps.getSelectedItemIndex();
        auto row=i>=0 ? sessionRows[i] : var();
        gain.setEnabled(!busy && row.hasProperty("gain")); apply.setEnabled(gain.isEnabled());
        mute.setEnabled(!busy && row.hasProperty("muted")); mute.setButtonText(bool(row["muted"])?"Unmute":"Mute");
        gain.setValue(double(row["gain"])*100,dontSendNotification);
    }
    ThreadPool pool{1};
};

