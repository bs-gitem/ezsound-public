// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"
#include "DropDown.h"
#include "Meter.h"
#include "MixerControls.h"
#include "StripHeader.h"

namespace ez::ui {

inline constexpr MixerRect ezs041DeviceRowRects[] {
    {"device.badge",0,0,31,31}, {"device.selector",41,0,230,31}, {"device.meter",284,0,126,30},
    {"device.meterInset",0,0,6,6}, {"device.laneGutter",0,0,0,2},
    {"device.selector.2",0,0,220,33}, {"device.meter.2",230,0,128,33}
};
// Device bar row: A/B badge + DropDown + stereo Meter. Active = green badge and green device name.
class DeviceRow : public juce::Component {
public:
    DeviceRow(const juce::String& badgeText, const juce::String& rowName)
        : badge(badgeText, rowName + " badge"), drop(rowName), meter(Meter::Orientation::horizontal) {
        setTitle(rowName);
        addAndMakeVisible(badge); addAndMakeVisible(drop); addAndMakeVisible(meter);
        drop.setTextWhenNothingSelected("Select Listening Device");
        badge.setFontSize(12.f);
    }
    void setTokens(const Tokens& t) {
        tokens = t; badge.setTokens(t); drop.setTokens(t); meter.setTokens(t); badge.accent=t.teal; resized(); repaint();
    }
    void setMixerLayout(int index) {
        modernIndex=index;
        if (index<0) meter.useLegacyLevels();
        drop.setMixerStyle(index>=0);
        badge.setVisible(index!=2);
        badge.setMixerStyle(index>=0,16,{},16,true);
        resized();
    }
    // Pass an empty device name for "no device chosen".
    void setDevice(const juce::String& name, bool active) {
        drop.clear(juce::dontSendNotification);
        if (name.isNotEmpty()) { drop.addItem(name, 1); drop.setSelectedId(1, juce::dontSendNotification); }
        drop.setTextColour(active ? tokens.green : tokens.textMain);
        badge.setMode(active ? PillButton::Mode::active : PillButton::Mode::idle);
    }
    Meter& getMeter() { return meter; }
    DropDown& getDropDown() { return drop; }
    PillButton& getBadge() { return badge; }

    void resized() override {
        if (modernIndex >= 0) {
            const bool listening=modernIndex<2;
            const auto picker=ezs041DeviceRowRects[listening?1:5].scaled(tokens.scale);
            const auto level=ezs041DeviceRowRects[listening?2:6].scaled(tokens.scale);
            badge.setBounds(ezs041DeviceRowRects[0].scaled(tokens.scale));
            if (getWidth()>=level.getRight()) {
                drop.setBounds(picker);
                meter.setBounds(level);
            } else {
                auto row=getLocalBounds().withTrimmedLeft(picker.getX());
                meter.setBounds(row.removeFromRight(juce::jmax(tokens.px(36),row.getWidth()/5)));
                drop.setBounds(row.withTrimmedRight(tokens.px(8)));
            }
            const auto suffix="."+juce::String(modernIndex);
            badge.setComponentID("device.badge"+suffix);
            drop.setComponentID("device.selector"+suffix);
            meter.setComponentID("device.meter"+suffix);
            badge.setExplicitFocusOrder(1); drop.setExplicitFocusOrder(2); meter.setExplicitFocusOrder(3);
            meter.setWellLayout(tokens.px(float(ezs041DeviceRowRects[3].w)),
                                tokens.px(float(ezs041DeviceRowRects[4].h)),
                                listening?tokens.teal:tokens.audience);
            return;
        }
        auto b = getLocalBounds();
        badge.setBounds(b.removeFromLeft(tokens.px(30.f)).withSizeKeepingCentre(tokens.px(26.f), tokens.px(26.f)));
        b.removeFromLeft(tokens.px(6.f));
        meter.setBounds(b.removeFromRight(juce::jmax(tokens.px(120.f), b.getWidth() * 42 / 100)).reduced(0, tokens.px(8.f)));
        b.removeFromRight(tokens.px(8.f));
        drop.setBounds(b.withSizeKeepingCentre(b.getWidth(), tokens.px(26.f)));
        meter.tokens = tokens;
    }
    Tokens tokens = Tokens::shell();
private:
    MixerPill badge; MixerDropDown drop; Meter meter;
    int modernIndex=-1;
};

}  // namespace ez::ui
