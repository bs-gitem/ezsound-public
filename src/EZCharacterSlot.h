// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <JuceHeader.h>
#include <functional>
#include "EZTheme.h"
#include "EZControlArt.h"
#include "ui/All.h"   // the whole EZS-029 component library compiles inside the app; the slot uses Character

namespace ez {
// ONE animated 8-bit character on the mixer (EZS-030). It plays the art for the current look through ui::Character.
// It shows when the App Settings "Characters" switch is on (default ON). Reduced motion keeps frame 0.
// Pose: "muted" while the source says so, otherwise "idle". No audio, no device, no mouse input.
class CharacterSlot final : public juce::Component, private juce::Timer {
public:
    static constexpr int pixelScale=2;
    CharacterSlot() {
        setInterceptsMouseClicks(false,false);
        setName("Mixer character");
        setTitle("Mixer character");
        setAccessible(false);   // decoration only
    }
    static void useBundledArt() { ui::Character::setArtRoot(bundledArt("characters")); }
    std::function<bool()> mutedSource;

    // True when this look has art that loaded (used by the character check).
    static bool artLoadedFor(const juce::String& lookId) {
        return ui::Character::frameCount(lookId,ui::Character::Pose::idle)>0 &&
               ui::Character::frameCount(lookId,ui::Character::Pose::muted)>0;
    }
    ui::Character::Pose pose() const {
        return mutedSource && mutedSource() ? ui::Character::Pose::muted : ui::Character::Pose::idle;
    }
    void setFooterScale(float scale) { footerScale = scale; }
    bool drawsNow() const { return controlCharacters && isVisible() && ui::Character::has(theme().id); }

    void paint(juce::Graphics& g) override {
        if (!drawsNow()) return;
        const float scale = footerScale > 0.f ? 20.f * footerScale / 16.f : float(pixelScale);
        ui::Character::draw(g,theme().id,pose(),controlMotion?tick:0,getLocalBounds().toFloat().getCentre(),scale);
    }
    void refreshAnimation() {
        if (isVisible() && controlCharacters && controlMotion) startTimerHz(6);
        else stopTimer();
        repaint();
    }
    void visibilityChanged() override { refreshAnimation(); }
private:
    void timerCallback() override { ++tick; if (controlCharacters) repaint(); }
    float footerScale=0.f;
    int tick=0;
};
}