// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"
#include "Ezs041Layout.h"

namespace ez::ui {

// Tabs such as ASSIGNMENTS / ROUTING TABLE. Left/Right arrows move the selection when focused.
class TabBar : public Stateful<juce::Component> {
public:
    std::function<void(int)> onChange;
    explicit TabBar(const juce::StringArray& names) : tabs(names) { setTitle("Tabs"); }
    void setEzs041Tabs(std::array<juce::Rectangle<int>, 2> bounds,
                       const juce::StringArray& glyphs, float textSize, const juce::String& id = "tabs") {
        if (tabs.size() != 2) return;
        ezs041Bounds = bounds;
        ezs041Glyphs = glyphs;
        ezs041TextSize = textSize;
        setBufferedToImage(true);
        setWantsKeyboardFocus(false);
        for (size_t i=0; i<hitTargets.size(); ++i) {
            if (!hitTargets[i]) {
                hitTargets[i] = std::make_unique<TabButton>(*this,int(i),tabs[int(i)]);
                addAndMakeVisible(*hitTargets[i]);
            }
            hitTargets[i]->setComponentID(id + "." + juce::String(int(i)));
        }
        updateTabStops();
        resized();
        repaint();
    }
    void setTokens(const Tokens& t) {
        Stateful<juce::Component>::setTokens(t);
        if (t.reducedMotion) indicator.finish();
        resized();
    }
    void setSelectedSilently(int i) { updateSelection(i, false); }
    void setSelected(int i) {
        updateSelection(i, true);
    }
    void updateSelection(int i, bool notify) {
        if (tabs.isEmpty()) return;
        i = juce::jlimit(0, tabs.size() - 1, i);
        if (i == selected) return;
        selected = i;
        indicator.set(float(i),tokens);
        setDescription(tabs[i]);
        if (hasEzs041Bounds()) updateTabStops();
        repaint();
        if (notify && onChange) onChange(selected);
    }
    int getSelected() const { return selected; }
    int tabWidth(int i) const { return tokens.header(tokens.fontTitle).getStringWidth(tokens.caps(tabs[i])) + tokens.px(36.f); }

    void paint(juce::Graphics& g) override {
        if (hasEzs041Bounds()) {
            const auto accent = ezs041Accent(tokens);
            for (int i = 0; i < tabs.size(); ++i) {
                const auto r = ezs041ScaleRect(ezs041Bounds[size_t(i)], tokens.scale).toFloat();
                auto& button = *hitTargets[size_t(i)];
                const bool sel = i == selected;
                const auto base = sel ? tokens.raised.interpolatedWith(accent,.24f) : tokens.panel;
                const auto fill = ezs041ControlFill(tokens,base,accent,button.isEnabled(),button.isOver(),button.isDown());
                g.setColour(fill);
                g.fillRect(r);
                g.setColour(tokens.edge);
                g.drawRect(r, tokens.scale);
                if (sel) {
                    if (tokens.id == "cyberpunk") paintEzs041Selection(g, r, tokens, accent, true, false);
                }
                const bool hasIcon = ezs041Glyphs[i].isNotEmpty();
                if (hasIcon)
                    Icon::draw(g, ezs041Glyphs[i],
                               juce::Rectangle<float>(24.f * tokens.scale, 24.f * tokens.scale)
                                   .withCentre({r.getX() + 42.f * tokens.scale, r.getCentreY()}),
                               textOn(fill, tokens));
                drawText(g, tabs[i], hasIcon ? r.withTrimmedLeft(70.f * tokens.scale) : r,
                         tokens.header(ezs041TextSize), textOn(fill, tokens),
                         hasIcon ? juce::Justification::centredLeft : juce::Justification::centred);
                if (button.hasKeyboardFocus(false) || (sel && focused()))
                    paintEzs041Selection(g, r, tokens, accent, false, true);
            }
            const auto a = ezs041ScaleRect(ezs041Bounds[0],tokens.scale).toFloat();
            const auto b = ezs041ScaleRect(ezs041Bounds[1],tokens.scale).toFloat();
            const auto p = indicator.get();
            g.setColour(accent);
            g.fillRect(a.withX(a.getX()+(b.getX()-a.getX())*p)
                        .withWidth(a.getWidth()+(b.getWidth()-a.getWidth())*p)
                        .withHeight(2.f*tokens.scale));
            return;
        }
        int x = 0;
        for (int i = 0; i < tabs.size(); ++i) {
            auto r = juce::Rectangle<float>(float(x), 0.f, float(tabWidth(i)), float(getHeight()));
            const bool sel = i == selected;
            paintSurface(g, r, 0.f, sel ? Level::raised : Level::window, tokens);
            if (sel) { g.setColour(tokens.teal); g.fillRect(r.withHeight(2.f * tokens.scale)); }
            drawHeader(g, tabs[i], r, tokens, tokens.fontTitle, sel ? tokens.teal : tokens.textDim, juce::Justification::centred);
            x += tabWidth(i);
        }
        if (focused()) paintFocusRing(g, juce::Rectangle<float>(0.f, 0.f, float(x), float(getHeight())).reduced(1.f), 2.f, tokens);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (hasEzs041Bounds()) return;
        int x = 0;
        for (int i = 0; i < tabs.size(); ++i) { x += tabWidth(i); if (e.x < x) { grabKeyboardFocus(); setSelected(i); return; } }
    }
    void resized() override {
        if (hasEzs041Bounds())
            for (size_t i=0; i<hitTargets.size(); ++i)
                hitTargets[i]->setBounds(ezs041ScaleRect(ezs041Bounds[i],tokens.scale));
    }
    bool keyPressed(const juce::KeyPress& k) override {
        if (k == juce::KeyPress::rightKey) { setSelected(selected + 1); return true; }
        if (k == juce::KeyPress::leftKey) { setSelected(selected - 1); return true; }
        return false;
    }
private:
    struct TabButton final : juce::Button {
        TabButton(TabBar& parent,int index,const juce::String& name) : juce::Button(name), bar(parent) {
            setTitle(name);
            setTooltip(name);
            setToggleable(true);
            onClick = [this,index] {
                juce::Component::SafePointer<TabButton> safe(this);
                bar.setSelected(index);
                if (safe != nullptr) safe->grabKeyboardFocus();
            };
        }
        void paintButton(juce::Graphics&,bool,bool) override {}
        void buttonStateChanged() override { bar.repaint(); }
        void focusGained(juce::Component::FocusChangeType type) override {
            juce::Button::focusGained(type); bar.repaint();
        }
        void focusLost(juce::Component::FocusChangeType type) override {
            juce::Button::focusLost(type); bar.repaint();
        }
        bool keyPressed(const juce::KeyPress& key) override {
            juce::Component::SafePointer<TabBar> safe(&bar);
            if (!bar.keyPressed(key)) return juce::Button::keyPressed(key);
            if (safe != nullptr) safe->hitTargets[size_t(safe->getSelected())]->grabKeyboardFocus();
            return true;
        }
        TabBar& bar;
    };
    void updateTabStops() {
        for (size_t i=0; i<hitTargets.size(); ++i) {
            const bool active = int(i) == selected;
            hitTargets[i]->setWantsKeyboardFocus(active);
            hitTargets[i]->setToggleState(active,juce::dontSendNotification);
        }
    }
    bool hasEzs041Bounds() const { return tabs.size() == 2 && !ezs041Bounds[0].isEmpty(); }
    std::array<juce::Rectangle<int>, 2> ezs041Bounds{};
    juce::StringArray ezs041Glyphs;
    float ezs041TextSize = 18.f;
    std::array<std::unique_ptr<TabButton>,2> hitTargets;
    MotionValue indicator{*this};
    juce::StringArray tabs; int selected = 0;
};

}  // namespace ez::ui
