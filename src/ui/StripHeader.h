// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"
#include "../EZEdition.h"
#include "Meter.h"
#include "MixerControls.h"
#include <optional>

namespace ez::ui {

inline constexpr MixerRect ezs041StripHeaderRects[] {
    {"header.rule",7,47,126,1}, {"header.drag",5,11,12,24},
    {"header.icon",20,12,20,20}, {"header.name",45,8,65,31},
    {"header.lock",112,8,24,32}, {"header.lockGlyph",116,16,16,16}
};

// Top of a channel strip: drag grip, name (ellipsis when long), chevron menu, colour bar, lock icon.
// Enter or Space on the focused header opens the menu; L toggles the lock.
class StripHeader : public Stateful<juce::Component>, public juce::SettableTooltipClient {
public:
    std::function<void()> onMenu;
    std::function<void(bool)> onLockChange;
    std::function<void(int)> onReorder;

    StripHeader(const juce::String& name, int barColourIndex) : title(name), bar(barColourIndex) { updateTitle(); }
    void setName(const juce::String& n) { title = n; updateTitle(); repaint(); }
    void setChannel(Channel c) { channel = c; repaint(); }
    void setBarIndex(int i) { bar = juce::jlimit(0, 3, i); repaint(); }
    void setLocked(bool l) { locked = l; setDescription(l ? "Locked" : "Unlocked"); repaint(); }
    bool isLocked() const { return locked; }
    void setChannelIcon(const juce::String& stableIconId) { icon = stableIconId; repaint(); }
    const juce::String& getChannelIcon() const { return icon; }
    void setMixerHeader(bool use, bool listen = false, std::array<MixerRect,4> listeningParts = {}) {
        modern = use; listening = listen; parts = listeningParts; repaint();
    }

    void paint(juce::Graphics& g) override {
        if (modern) { paintMixerHeader(g); return; }
        auto b = getLocalBounds().toFloat();
        const float headH = float(tokens.px(36.f));
        auto head = b.removeFromTop(headH);
        const float s = float(tokens.px(16.f));
        Icon::draw(g, "grip-vertical", juce::Rectangle<float>(s, s).withCentre({ head.getX() + 12.f, head.getCentreY() }), tokens.textDisabled);
        Icon::draw(g, "chevron-down", juce::Rectangle<float>(s, s).withCentre({ head.getRight() - 14.f, head.getCentreY() }),
                   hot() ? tokens.textMain : tokens.textDim);
        const auto nameArea = head.reduced(26.f, 0.f);
        float nameSize = tokens.fontStrip;   // a long name shrinks to fit (down to 13 px), then ellipsizes
        while (nameSize > 13.f && tokens.header(nameSize).getStringWidthFloat(tokens.caps(title)) > nameArea.getWidth() - 4.f) nameSize -= 1.f;
        drawHeader(g, title, nameArea, tokens, nameSize, tokens.textMain, juce::Justification::centred);
        g.setColour(tokens.bar[bar]);
        g.fillRect(juce::Rectangle<float>(head.getX() + 2.f, head.getBottom() - 1.f, head.getWidth() - 4.f, float(tokens.barThickness) * tokens.scale));
        Icon::draw(g, locked ? "lock" : "lock-open",
                   juce::Rectangle<float>(s * 0.8f, s * 0.8f).withCentre({ b.getCentreX(), head.getBottom() + 16.f * tokens.scale }),
                   locked ? tokens.textMain : tokens.textDisabled);
        if (focused()) paintFocusRing(g, getLocalBounds().toFloat().withHeight(headH).reduced(1.f), tokens.radiusSmall, tokens);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        Stateful<juce::Component>::mouseDown(e);
        if (!modern) return;
        grabKeyboardFocus();
        dragGrip = !listening && rect(1).contains(e.getPosition());
    }
    void mouseUp(const juce::MouseEvent& e) override {
        Stateful<juce::Component>::mouseUp(e);
        if (modern) {
            if (dragGrip && e.mouseWasDraggedSinceMouseDown() && onReorder) {
                const auto distance = e.getDistanceFromDragStartX();
                const int steps = juce::roundToInt(float(distance) / (float(getWidth()) + 8.f*tokens.scale));
                if (std::abs(distance) >= tokens.px(20.f)) onReorder(steps == 0 ? (distance < 0 ? -1 : 1) : steps);
            } else if (!dragGrip && !e.mouseWasDraggedSinceMouseDown()) {
                if (!listening && rect(4).contains(e.getPosition())) toggleLock();
                else if (getLocalBounds().contains(e.getPosition()) && onMenu) onMenu();
            }
            dragGrip = false;
            return;
        }
        if (e.position.y > float(tokens.px(36.f))) { setLocked(!locked); if (onLockChange) onLockChange(locked); }
        else if (e.position.x > float(getWidth() - tokens.px(30.f)) && onMenu) onMenu();
    }
    bool keyPressed(const juce::KeyPress& k) override {
        if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey) { if (onMenu) onMenu(); return true; }
        if (k.getTextCharacter() == 'l' || k.getTextCharacter() == 'L') { toggleLock(); return true; }
        return false;
    }
private:
    juce::String title, icon = "plug";
    int bar;
    bool locked = false, modern = false, listening = false, dragGrip = false;
    std::array<MixerRect,4> parts{};
    void updateTitle() { setTitle(title + " menu"); setTooltip(title + " menu"); }
    void toggleLock() { setLocked(!locked); if (onLockChange) onLockChange(locked); }
    std::optional<Channel> channel;
    // The rects are for a 140 wide header. A wider strip moves the lock right and gives the name and rule the room.
    juce::Rectangle<int> rect(int i) const {
        auto r = ezs041StripHeaderRects[i];
        const int extra = juce::roundToInt(getWidth() / tokens.scale) - 140;
        if (i == 0 || i == 3) r.w += extra;
        if (i == 4 || i == 5) r.x += extra;
        return r.scaled(tokens.scale);
    }
    // Cyberpunk gives the header its own tinted plate with a slanted foot.
    void paintPlate(juce::Graphics& g) const {
        const float s = tokens.scale, w = float(getWidth()) - 2.f * s, foot = float(getHeight()) - 3.f * s;
        const auto& c = tokens.channel(*channel);
        juce::Path plate;
        plate.startNewSubPath(2.f * s, 14.f * s);
        plate.lineTo(14.f * s, 2.f * s);
        plate.lineTo(w - 12.f * s, 2.f * s);
        plate.lineTo(w, 14.f * s);
        plate.lineTo(w, foot - 8.f * s);
        plate.lineTo(w - 24.f * s, foot - 8.f * s);
        plate.lineTo(w - 32.f * s, foot);
        plate.lineTo(2.f * s, foot);
        plate.closeSubPath();
        g.setColour(c.header); g.fillPath(plate);
        g.setColour(c.line); g.strokePath(plate, juce::PathStrokeType(s));
    }
    void paintMixerHeader(juce::Graphics& g) {
        if (listening) {
            Icon::draw(g,"headphones",parts[0].scaled(tokens.scale).toFloat(),tokens.teal);
            const auto name = parts[1].scaled(tokens.scale).toFloat();
            drawText(g,"Listening",name.withHeight(16.f*tokens.scale).withY(name.getY()+4.f*tokens.scale),tokens.header(16),tokens.textMain);
            drawText(g,"Device",name.withHeight(16.f*tokens.scale).withY(name.getY()+20.f*tokens.scale),tokens.header(16),tokens.textMain);
            auto menu = parts[2].scaled(tokens.scale).toFloat();
            Icon::draw(g,"chevron-down",menu.withSizeKeepingCentre(16.f*tokens.scale,16.f*tokens.scale),tokens.textMain);
            g.setColour(tokens.edge); g.fillRect(parts[3].scaled(tokens.scale));
        } else {
            const bool plate = channel && tokens.id == "cyberpunk";
            if (plate) paintPlate(g);
            const auto accent = channel ? tokens.channel(*channel).text : tokens.teal;
            Icon::draw(g,"grip-vertical",rect(1).toFloat(),tokens.textDim);
            drawMixerGlyph(g,icon,rect(2).toFloat(),contrastRatio(accent,tokens.panel)>=3.0 ? accent : tokens.textMain);
            g.setColour(tokens.textMain);
            g.setFont(tokens.header(16));
            g.drawFittedText(title,rect(3),juce::Justification::centredLeft,2,1.f);
            Icon::draw(g,locked?"lock":"lock-open",rect(5).toFloat(),locked?tokens.textMain:tokens.textDim);
            if (!plate) { g.setColour(tokens.edge); g.fillRect(rect(0)); }
        }
        if (focused()) paintFocusFrame(g,getLocalBounds().toFloat().reduced(2.f*tokens.scale),10.f*tokens.scale,tokens);
    }
};

}  // namespace ez::ui
