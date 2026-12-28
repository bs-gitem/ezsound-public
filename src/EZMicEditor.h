#pragma once
#include "EZStyle.h"
#include "ProfileFile.h"

namespace ez {
class MicEditor final : public Component {
    using Stage=micchain::Stage;
    inline static constexpr const char* stageNames[]{
        "Gain","Equalizer","Noise gate","Noise suppression","Compressor","De-esser","Exciter","Limiter"
    };

    class Parameter final : public Slider {
    public:
        Parameter(const String& title,micchain::Range limits,float interval,float& draft) {
            setName(title);
            setTitle(title);
            setSliderStyle(LinearHorizontal);
            setRange(limits.lo,limits.hi,interval);
            setTextBoxStyle(TextBoxRight,false,86,30);
            setValue(draft,dontSendNotification);
            setWantsKeyboardFocus(true);
            onValueChange=[this,&draft] { draft=float(getValue()); };
        }
        bool keyPressed(const KeyPress& key) override {
            const int code=key.getKeyCode();
            if (key.getModifiers().isCommandDown() || key.getModifiers().isAltDown()) return false;
            if (code==KeyPress::leftKey || code==KeyPress::downKey)
                setValue(getValue()-getInterval(),sendNotificationSync);
            else if (code==KeyPress::rightKey || code==KeyPress::upKey)
                setValue(getValue()+getInterval(),sendNotificationSync);
            else return Slider::keyPressed(key);
            return true;
        }
    };

    Style style;
    micchain::MicChainSettings draft;
    std::function<void(const micchain::MicChainSettings&)> accepted;
    OwnedArray<TextButton> stages;
    ComboBox eqBand,option;
    ToggleButton enabled{"Enable this stage"};
    TextButton earlier{"Move earlier"},later{"Move later"},cancel{"Cancel"},apply{"Apply settings"};
    OwnedArray<Parameter> parameters;
    Stage selected=Stage::Gain;
    int bandIndex=0;

    void dismiss() {
        if (auto* dialog=findParentComponentOfClass<DialogWindow>()) dialog->exitModalState(0);
    }
    int position() const {
        for (int i=0;i<micchain::kChainMovable;++i) if (draft.order[i]==selected) return i;
        return micchain::kChainMovable;
    }
    void listStages() {
        int row=0;
        const auto positionStage=[&](Stage stage) {
            auto* button=stages[int(stage)];
            button->setExplicitFocusOrder(++row);
            button->setToggleState(stage==selected,dontSendNotification);
            button->setTitle(String(stageNames[int(stage)])+(draft.bypass[int(stage)]?", bypassed":", enabled"));
        };
        for (const auto stage:draft.order) positionStage(stage);
        positionStage(Stage::Limiter);
    }
    void move(int offset) {
        const int from=position(),to=from+offset;
        if (from<micchain::kChainMovable && to>=0 && to<micchain::kChainMovable) {
            std::swap(draft.order[from],draft.order[to]);
            showStage();
        }
    }
    void addParameter(const char* label,micchain::Range limits,float interval,float& value) {
        auto* item=parameters.add(new Parameter(label,limits,interval,value));
        item->setExplicitFocusOrder(parameters.size()+13);
        addAndMakeVisible(item);
    }
    void showStage() {
        using namespace micchain;
        listStages();
        parameters.clear();
        option.onChange=nullptr;
        option.clear(dontSendNotification);
        option.setVisible(false);
        eqBand.setVisible(selected==Stage::EQ);
        enabled.setToggleState(!draft.bypass[int(selected)],dontSendNotification);
        const int pos=position();
        earlier.setEnabled(pos>0 && pos<kChainMovable);
        later.setEnabled(pos<kChainMovable-1);
        switch (selected) {
            case Stage::Gain:
                addParameter("Level (dB)",kChainGainDb,.1f,draft.gainDb);
                break;
            case Stage::EQ: {
                auto& band=draft.eq[bandIndex];
                option.setName("Filter type");
                option.setTitle("Filter type");
                option.addItemList({"Off","Low-pass","High-pass","Notch","Bell","Low shelf","High shelf"},1);
                option.setSelectedId(band.enabled?int(band.type)+1:1,dontSendNotification);
                option.onChange=[this] {
                    auto& next=draft.eq[bandIndex];
                    const int index=jmax(0,option.getSelectedId()-1);
                    next.type=EqBandType(index);
                    next.enabled=index!=0;
                };
                option.setVisible(true);
                addParameter("Frequency (Hz)",kEqFreqHz,1.f,band.freqHz);
                addParameter("Gain (dB)",kEqGainDb,.1f,band.gainDb);
                addParameter("Q",kEqQ,.01f,band.q);
                break;
            }
            case Stage::Gate:
                addParameter("Threshold (dB)",kGateThresholdDb,.1f,draft.gate.thresholdDb);
                addParameter("Ratio",kGateRatio,.1f,draft.gate.ratio);
                addParameter("Attack (ms)",kGateAttackMs,1.f,draft.gate.attackMs);
                addParameter("Release (ms)",kGateReleaseMs,1.f,draft.gate.releaseMs);
                addParameter("Hold (ms)",kGateHoldMs,1.f,draft.gate.holdMs);
                addParameter("Hysteresis (dB)",kGateHysteresisDb,.1f,draft.gate.hysteresisDb);
                addParameter("Floor (dB)",kGateFloorDb,.1f,draft.gate.floorDb);
                break;
            case Stage::Suppressor:
                option.setName("Suppression mode");
                option.setTitle("Suppression mode");
                option.addItemList({"Instant","Adaptive","Snapshot"},1);
                option.setSelectedId(int(draft.supp.style)+1,dontSendNotification);
                option.onChange=[this] { draft.supp.style=SuppressorStyle(jmax(0,option.getSelectedId()-1)); };
                option.setVisible(true);
                addParameter("Amount (%)",kSuppAmountPct,1.f,draft.supp.amountPct);
                addParameter("Sensitivity (dB)",kSuppSensitivityDb,.1f,draft.supp.sensitivityDb);
                addParameter("Adapt time (ms)",kSuppAdaptMs,1.f,draft.supp.adaptMs);
                break;
            case Stage::Compressor:
                addParameter("Threshold (dB)",kCompThresholdDb,.1f,draft.comp.thresholdDb);
                addParameter("Ratio",kCompRatio,.1f,draft.comp.ratio);
                addParameter("Attack (ms)",kCompAttackMs,1.f,draft.comp.attackMs);
                addParameter("Release (ms)",kCompReleaseMs,1.f,draft.comp.releaseMs);
                addParameter("Makeup (dB)",kCompMakeupDb,.1f,draft.comp.makeupDb);
                addParameter("Knee (dB)",kCompKneeDb,.1f,draft.comp.kneeDb);
                break;
            case Stage::DeEsser:
                addParameter("Amount (%)",kDeEssAmountPct,1.f,draft.deess.amountPct);
                addParameter("Frequency (Hz)",kDeEssFreqHz,1.f,draft.deess.freqHz);
                addParameter("Threshold (dB)",kDeEssThresholdDb,.1f,draft.deess.thresholdDb);
                break;
            case Stage::Exciter:
                addParameter("Amount (%)",kChainExcAmountPct,1.f,draft.exc.amountPct);
                addParameter("Frequency (Hz)",kChainExcFreqHz,1.f,draft.exc.freqHz);
                break;
            case Stage::Limiter:
                addParameter("Ceiling (dB)",kLimiterCeilingDb,.1f,draft.limiter.ceilingDb);
                addParameter("Lookahead (ms)",kLimiterLookaheadMs,.1f,draft.limiter.lookaheadMs);
                addParameter("Release (ms)",kLimiterReleaseMs,1.f,draft.limiter.releaseMs);
                break;
        }
        resized();
        repaint();
    }

public:
    MicEditor(micchain::MicChainSettings initial,
              std::function<void(const micchain::MicChainSettings&)> applyDraft)
        : draft(initial),accepted(std::move(applyDraft)) {
        setLookAndFeel(&style);
        setTitle("Microphone processing");
        setName("Microphone processing");
        draft.sanitize();
        for (int index=0;index<micchain::kChainStages;++index) {
            auto* button=stages.add(new TextButton(stageNames[index]));
            button->setToggleable(true);
            button->onClick=[this,index]{ selected=Stage(index); showStage(); };
            addAndMakeVisible(button);
        }
        enabled.setExplicitFocusOrder(9);
        enabled.onClick=[this]{
            draft.bypass[int(selected)]=!enabled.getToggleState();
            listStages();
        };
        earlier.setExplicitFocusOrder(10);
        later.setExplicitFocusOrder(11);
        earlier.onClick=[this]{ move(-1); };
        later.onClick=[this]{ move(1); };
        eqBand.setName("Equalizer band");
        eqBand.setTitle("Equalizer band");
        eqBand.setExplicitFocusOrder(12);
        for (int i=0;i<micchain::kEqBands;++i) eqBand.addItem("Band "+String(i+1),i+1);
        eqBand.setSelectedId(1,dontSendNotification);
        eqBand.onChange=[this] {
            bandIndex=jlimit(0,micchain::kEqBands-1,eqBand.getSelectedId()-1);
            showStage();
        };
        option.setExplicitFocusOrder(13);
        cancel.setExplicitFocusOrder(23);
        apply.setExplicitFocusOrder(24);
        cancel.onClick=[this]{ dismiss(); };
        apply.onClick=[this]{
            draft.sanitize();
            if (accepted) accepted(draft);
            dismiss();
        };
        for(auto* component:std::initializer_list<Component*>{&enabled,&earlier,&later,&eqBand,&option,&cancel,&apply})
            addAndMakeVisible(component);
        setSize(690,492);
        showStage();
    }

    ~MicEditor() override { setLookAndFeel(nullptr); }

    static bool check() {
        bool applied=false;
        micchain::MicChainSettings saved;
        MicEditor editor(saved,[&](const auto& state){saved=state; applied=true;});
        if (editor.stages.size()!=micchain::kChainStages) return false;
        editor.later.onClick();
        if (editor.draft.order[1]!=Stage::Gain || applied) return false;
        const int expectedCounts[]{1,3,7,3,6,3,2,3};
        for (int i=0;i<micchain::kChainStages;++i) {
            editor.selected=Stage(i);
            editor.showStage();
            if (editor.parameters.size()!=expectedCounts[i]) return false;
        }
        if (editor.earlier.isEnabled() || editor.later.isEnabled()) return false;
        editor.selected=Stage::Gain;
        editor.showStage();
        editor.parameters[0]->setValue(5.9,sendNotificationSync);
        if (!editor.parameters[0]->keyPressed(KeyPress(KeyPress::rightKey))) return false;
        editor.apply.onClick();
        if (!applied || std::abs(saved.gainDb-6.f)>.0001f || saved.order[1]!=Stage::Gain) {
            std::printf("Mic editor fixture: applied=%d gain=%g order=%d\n",
                        applied?1:0,double(saved.gainDb),int(saved.order[1]));
            return false;
        }
        return true;
    }

    void resized() override {
        auto area=getLocalBounds().reduced(22,18);
        area.removeFromTop(67);
        auto footer=area.removeFromBottom(42);
        apply.setBounds(footer.removeFromRight(130));
        cancel.setBounds(footer.removeFromRight(96));
        auto stageRail=area.removeFromLeft(156);
        for (const auto stage:draft.order)
            stages[int(stage)]->setBounds(stageRail.removeFromTop(38));
        stages[int(Stage::Limiter)]->setBounds(stageRail.removeFromTop(38));
        area.removeFromLeft(19);
        auto row=area.removeFromTop(37);
        enabled.setBounds(row.removeFromLeft(154).reduced(3,0));
        later.setBounds(row.removeFromRight(102));
        earlier.setBounds(row.removeFromRight(102));
        const bool eq=selected==Stage::EQ;
        if (eq || selected==Stage::Suppressor) {
            auto options=area.removeFromTop(36);
            if (eq) eqBand.setBounds(options.removeFromLeft(140));
            option.setBounds(options.removeFromLeft(170));
        }
        area.removeFromTop(9);
        for (auto* parameter:parameters)
            parameter->setBounds(area.removeFromTop(40).withTrimmedLeft(145));
    }
    void paint(Graphics& g) override {
        workspaceMaterial(g,getLocalBounds().toFloat());
        auto header=getLocalBounds().reduced(22,18);
        style.text(g,"Microphone processing",header.removeFromTop(36),30.f,pale(),true);
        style.text(g,"Applies when profile mic processing is enabled in Patch Bay.",
                   header.removeFromTop(23),15.f,quiet());
        for (auto* parameter:parameters)
            style.text(g,parameter->getName(),{198,parameter->getY(),140,parameter->getHeight()},16.f,pale());
    }
};
}
