// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"
#include "Tile.h"
#include "ChannelStrip.h"
#include "Ezs041Layout.h"
#include "../EZEdition.h"

namespace ez::ui {

// A row of Tiles, one per theme id. Each tile shows a live mini channel strip drawn in THAT theme
// (a real ChannelStrip with the theme's Tokens, snapshotted small). The selected tile has the bright border.
// Keyboard: Left/Right move the selection, Enter (on a tile) selects it.
class ThemePicker : public Stateful<juce::Component> {
public:
    std::function<void(const juce::String&)> onThemeSelected;

    ThemePicker() {
        setTitle("App theme"); setWantsKeyboardFocus(false);
        view.setViewedComponent(&content, false);
        view.setScrollBarsShown(false, true);
        view.getHorizontalScrollBar().setAutoHide(false);
        view.enableEzs041Scrolling();
        addAndMakeVisible(view);
        for (auto& id : Tokens::pickerIds()) {
            const auto th = Tokens::forTheme(id);
            auto* tile = tiles.add(new Tile(th.label));
            tile->setPicture(miniStrip(th));
            tile->onClick = [this, id] { select(id, true); };
            content.addAndMakeVisible(tile);
        }
        select("classic", false);
    }
    ~ThemePicker() override { view.setViewedComponent(nullptr, false); }
    void setTokens(const Tokens& t) override { Stateful<juce::Component>::setTokens(t); for (auto* c : tiles) c->setTokens(t); resized(); }
    juce::String selectedId() const { return selected; }
    Tile& tileAt(int i) { return *tiles[i]; }
    int count() const { return tiles.size(); }
    void select(const juce::String& id, bool notify) {
        if (!Tokens::pickerIds().contains(id)) return;
        selected = id;
        for (int i = 0; i < tiles.size(); ++i) tiles[i]->setSelected(Tokens::pickerIds()[i] == id);
        revealSelected();
        if (notify && onThemeSelected) onThemeSelected(id);
    }
    void resized() override {
        const int n = tiles.size(); if (n == 0) return;
        view.setBounds(getLocalBounds().withTrimmedBottom(tokens.px(24)));
        view.setScrollBarThickness(tokens.px(12));
        const int gap = tokens.px(12.f), w = tokens.px(164.f);
        const int height = juce::jmax(1, view.getHeight()-tokens.px(14));
        content.setSize(n * (w+gap)-gap, height);
        for (int i = 0; i < n; ++i) tiles[i]->setBounds(i * (w + gap), 0, w, height);
        revealSelected();
    }
    void paint(juce::Graphics& g) override {
        drawText(g, juce::String(tiles.size()) + " themes / Left and Right to browse", getLocalBounds().removeFromBottom(tokens.px(24)).toFloat(),
                 tokens.ui(tokens.fontSmall), tokens.textDim);
    }
    bool keyPressed(const juce::KeyPress& k) override {
        const int cur = Tokens::pickerIds().indexOf(selected), n = tiles.size();
        int next = cur;
        if (k == juce::KeyPress::rightKey) next = juce::jmin(n - 1, cur + 1);
        else if (k == juce::KeyPress::leftKey) next = juce::jmax(0, cur - 1);
        else return false;
        select(Tokens::pickerIds()[next], true); tiles[next]->grabKeyboardFocus();
        return true;
    }

    // Live mini strip: a real ChannelStrip in the given theme, snapshotted at a small scale.
    static juce::Image miniStrip(const Tokens& th, float scale = 0.42f) {
        ChannelStrip strip("Music", 1);
        strip.setTokens(th);
        strip.setSize(157, 500);
        strip.getPersonalFader().setValue(0.65f); strip.getAudienceFader().setValue(0.4f);
        strip.getPersonalFader().getMeter().setLevels(0.7f, 0.8f, 0.55f, 0.6f);
        strip.getAudienceFader().getMeter().setLevels(0.4f, 0.5f, 0.35f, 0.4f);
        strip.getPersonalFader().setCharacter(Character::has(th.id), Character::Pose::walk, 1);
        strip.setSources({ "msedge", "obs64" });
        juce::Image bg(juce::Image::ARGB, juce::roundToInt(157 * scale), juce::roundToInt(500 * scale), true);
        { juce::Graphics g(bg); g.fillAll(th.window); }
        auto snap = strip.createComponentSnapshot(strip.getLocalBounds(), true, scale);
        juce::Graphics g(bg); g.drawImageAt(snap, 0, 0);
        return bg;
    }
private:
    void revealSelected() {
        const int index = Tokens::pickerIds().indexOf(selected);
        if (index < 0 || view.getWidth() <= 0) return;
        const auto r = tiles[index]->getBounds(), area = view.getViewArea();
        if (r.getX() < area.getX()) view.setViewPosition(r.getX(), 0);
        else if (r.getRight() > area.getRight()) view.setViewPosition(r.getRight()-area.getWidth(), 0);
    }
    juce::Component content;
    Ezs041Viewport view;
    juce::OwnedArray<Tile> tiles;
    juce::String selected;
};

}  // namespace ez::ui
