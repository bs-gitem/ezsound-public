// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "MixerControls.h"
#include "StripHeader.h"
#include "Draw.h"
#include "../EZEdition.h"

namespace ez::ui {

inline constexpr MixerRect ezs041ProfileRowRects[] {
    {"profile.row",0,0,201,52}, {"profile.state",14,20,12,12},
    {"profile.title",40,10,124,32}, {"profile.menu",169,10,28,32}
};

// Tree row: expand arrow, name, action icons (load, add, copy, delete) shown on hover or selection.
// A read-only row (for example the hardware profile) shows no actions and is dimmed.
class ProfileRow : public Stateful<juce::Component>, public juce::SettableTooltipClient {
public:
    enum class Action { load, add, copy, remove, editName };
    std::function<void(Action)> onAction;
    std::function<void()> onSelect;

    ProfileRow(const juce::String& name, bool readOnlyRow = false) : text(name), readOnly(readOnlyRow) {
        setTitle("Profile " + name);
        setTooltip(name);
        setDescription(readOnly?"Built-in profile":"Saved profile");
        addChildComponent(menuButton);
        menuButton.setTitle("Actions for " + name);
        menuButton.setTooltip("Actions for " + name);
        menuButton.setMixerStyle(true,14);
        menuButton.onClick=[this] { openMenu(); };
    }
    void setMixerLayout(int index) {
        modern=true;
        const auto suffix="."+juce::String(index);
        setComponentID("profile.row"+suffix);
        menuButton.setComponentID("profile.menu"+suffix);
        setExplicitFocusOrder(index+1);
        menuButton.setVisible(true);
        resized();
    }
    void setTokens(const Tokens& t) {
        Stateful<juce::Component>::setTokens(t); menuButton.setTokens(t); resized();
    }
    void setSelected(bool s) {
        if (selected!=s) { selected=s; repaint(); }
    }
    bool isSelected() const { return selected; }
    bool isActive() const { return active; }
    void setStatus(bool isActive, bool isMissing) {
        if (active==isActive && missing==isMissing) return;
        active=isActive; missing=isMissing;
        setDescription(missing?"Missing":active?"Active":readOnly?"Built-in profile":"Saved profile");
        repaint();
    }
    void setActions(bool canLoad, bool canCopy, bool canEdit, bool canDelete) {
        actions={canLoad && !missing,canCopy && !missing,canEdit && !readOnly && !missing,canDelete && !readOnly};
        menuButton.setEnabled(std::any_of(actions.begin(),actions.end(),[](bool enabled){return enabled;}));
    }
    void resized() override {
        if (modern) {
            const auto area=rect(3);
            menuButton.setBounds(area.withX(getWidth()-tokens.px(4)-area.getWidth()));
        }
    }
    void triggerAction(Action action) {
        if (!modern) { if (onAction) onAction(action); return; }
        const auto index=action==Action::load?0:action==Action::copy?1:action==Action::editName?2:action==Action::remove?3:-1;
        if (index>=0 && actions[size_t(index)] && onAction) onAction(action);
    }

    void paint(juce::Graphics& g) override {
        if (modern) { paintMixerRow(g); return; }
        auto b = getLocalBounds().toFloat().reduced(1.f);
        if (selected) paintSurface(g, b, tokens.radiusSmall, Level::raised, tokens);
        else if (hot() && !readOnly) paintHover(g, b, tokens.radiusSmall, fade(), tokens);
        auto row = b.reduced(8.f * tokens.scale, 0.f);
        const float s = float(tokens.px(18.f));
        auto icoCol = readOnly ? tokens.textDisabled : tokens.textDim;
        Icon::draw(g, readOnly ? "camera" : "chevron-right", juce::Rectangle<float>(s, s).withCentre({ row.getX() + s * 0.5f, row.getCentreY() }), icoCol);
        if (!readOnly && (hot() || selected)) {
            for (int i = 3; i >= 0; --i)
                Icon::draw(g, iconFor(Action(i)), actionRect(i), tokens.textMain);
        }
        drawText(g, text, row.withTrimmedLeft(s + 8.f * tokens.scale).withTrimmedRight(readOnly ? 0.f : float(tokens.px(96.f))),
                 tokens.ui(tokens.fontBody + 2.f), readOnly ? tokens.textDim : tokens.textMain);
        if (focused()) paintFocusRing(g, b, tokens.radiusSmall, tokens);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        grabKeyboardFocus();
        if (modern) return;
        if (!readOnly) for (int i = 0; i < 4; ++i)
            if ((hot() || selected) && actionRect(i).expanded(3.f).contains(e.position)) { if (onAction) onAction(Action(i)); return; }
        if (!readOnly) { setSelected(true); if (onSelect) onSelect(); }
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (modern && !e.mouseWasDraggedSinceMouseDown() && getLocalBounds().contains(e.getPosition())) select();
    }
    bool keyPressed(const juce::KeyPress& k) override {
        if (modern) {
            if (k==juce::KeyPress::returnKey || k==juce::KeyPress::spaceKey) { select(); return true; }
            return false;
        }
        if (readOnly) return false;
        if (k == juce::KeyPress::returnKey) { setSelected(true); if (onSelect) onSelect(); return true; }
        if (k == juce::KeyPress::deleteKey) { if (onAction) onAction(Action::remove); return true; }
        return false;
    }
private:
    juce::String text; bool readOnly, selected = false;
    bool modern=false, active=false, missing=false;
    std::array<bool,4> actions{};
    MixerPill menuButton{juce::String::fromUTF8("\xe2\x80\xa6"),"Profile actions"};
    juce::Rectangle<int> rect(int i) const { return ezs041ProfileRowRects[i].scaled(tokens.scale); }
    void select() { setSelected(true); if (onSelect) onSelect(); }
    void openMenu() {
        auto safe=juce::Component::SafePointer<ProfileRow>(this);
        select();
        if (!safe) return;
        juce::PopupMenu menu;
        menu.addItem(1,"Load",actions[0]); menu.addItem(2,"Copy",actions[1]);
        menu.addItem(3,"Edit name",actions[2]); menu.addItem(4,"Delete",actions[3]);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&menuButton),[safe](int item){
            constexpr Action values[]{Action::load,Action::copy,Action::editName,Action::remove};
            if (safe && item>=1 && item<=4) safe->triggerAction(values[item-1]);
        });
    }
    void paintMixerRow(juce::Graphics& g) {
        const auto b=getLocalBounds().toFloat();
        const auto accent=mixerAccent(tokens);
        const auto fill=mixerControlFill(tokens,accent,true,hot(),false,selected);
        const float cut=8.f*tokens.scale;
        paintCutPanel(g,b,cut,fill,selected?accent:tokens.edge,(selected?2.f:1.f)*tokens.scale);
        if (focused()) paintFocusFrame(g,b,cut,tokens);
        if (active && !missing) { g.setColour(tokens.green); g.fillEllipse(rect(1).toFloat()); }
        else if (missing) {
            g.setColour(tokens.textDim);
            auto marker=rect(1).toFloat();
            g.fillRect(marker.withHeight(2.f*tokens.scale).withCentre(marker.getCentre()));
        } else drawMixerGlyph(g,readOnly?"lock":"check",rect(1).toFloat(),tokens.textDim);
        const auto name=rect(2).getIntersection(getLocalBounds().withTrimmedRight(getWidth()-menuButton.getX()+tokens.px(5))).toFloat();
        const auto font=tokens.ui(14);
        const auto ink=missing?tokens.textDim:textOn(fill,tokens);
        const auto line=16.f*tokens.scale;
        const int space=text.lastIndexOfChar(' ');
        if (font.getStringWidthFloat(text)>name.getWidth() && space>0) {
            drawText(g,text.substring(0,space),name.withHeight(line),font,ink);
            drawText(g,text.substring(space+1),name.withY(name.getY()+line).withHeight(line),font,ink);
        } else drawText(g,text,name,font,ink);
    }
    static const char* iconFor(Action a) {
        switch (a) { case Action::load: return "rewind"; case Action::add: return "camera"; case Action::copy: return "copy"; default: return "trash-2"; }
    }
    juce::Rectangle<float> actionRect(int i) const {
        const float s = float(tokens.px(18.f)), gap = float(tokens.px(6.f));
        const float right = float(getWidth()) - 10.f * tokens.scale;
        return { right - float(4 - i) * (s + gap) + gap, float(getHeight()) * 0.5f - s * 0.5f, s, s };
    }
};

}  // namespace ez::ui
