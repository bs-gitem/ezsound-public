// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"

namespace ez::ui {

// Combo box with a full accessible name AND value (name "Knob action", value "Mute to All").
// Same idea as src/EZAccessibleCombo.h; this file does not include it.
class DropDown : public Stateful<juce::ComboBox> {
    class Value final : public juce::AccessibilityTextValueInterface {
        DropDown& d;
    public:
        explicit Value(DropDown& o) : d(o) {}
        bool isReadOnly() const override { return true; }
        juce::String getCurrentValueAsString() const override { return d.getText(); }
        void setValueAsString(const juce::String&) override {}
    };
    class Handler final : public juce::AccessibilityHandler {
        DropDown& d;
        static juce::AccessibilityActions actions(DropDown& o) {
            return juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [&o] { o.showPopup(); })
                                               .addAction(juce::AccessibilityActionType::showMenu, [&o] { o.showPopup(); });
        }
    public:
        explicit Handler(DropDown& o) : AccessibilityHandler(o, juce::AccessibilityRole::comboBox, actions(o),
                                                             { std::make_unique<Value>(o) }), d(o) {}
        juce::String getTitle() const override { return d.getTitle().isNotEmpty() ? d.getTitle() : d.getText(); }
        juce::AccessibleState getCurrentState() const override {
            auto s = AccessibilityHandler::getCurrentState().withExpandable();
            return d.isPopupActive() ? s.withExpanded() : s.withCollapsed();
        }
    };
public:
    explicit DropDown(const juce::String& accessibleName) {
        setTitle(accessibleName); setTooltip(accessibleName);
        setJustificationType(juce::Justification::centredLeft);
        lookAndFeelChanged();
    }
    // JUCE 6 draws the selected text in a child Label. This class paints its own text, so hide that Label.
    void lookAndFeelChanged() override {
        juce::ComboBox::lookAndFeelChanged();
        for (auto* c : getChildren()) c->setVisible(false);
    }
    // Shows text without a popup list (used when the gallery draws a fixed state).
    void setDisplayText(const juce::String& t) { clear(juce::dontSendNotification); addItem(t, 1); setSelectedId(1, juce::dontSendNotification); }
    void setTextColour(juce::Colour c) { textColour = c; repaint(); }

    void paint(juce::Graphics& g) override {
        auto b = getLocalBounds().toFloat().reduced(1.f);
        const bool off = !isEnabled();
        paintSurface(g, b, tokens.radiusSmall, off ? Level::panel : Level::well, tokens);
        if (!off) paintHover(g, b, tokens.radiusSmall, fade(), tokens);
        paintEdge(g, b, tokens.radiusSmall, off ? tokens.raised : tokens.edge, 1.f, tokens);
        const float arrowW = float(tokens.px(22.f));
        auto txt = b.withTrimmedRight(arrowW).withTrimmedLeft(8.f * tokens.scale);
        auto c = off ? tokens.textDisabled : (textColour == juce::Colour() ? tokens.textMain : textColour);
        drawText(g, getText().isEmpty() ? getTextWhenNothingSelected() : getText(), txt, tokens.ui(tokens.fontBody), c);
        Icon::draw(g, "chevron-down", juce::Rectangle<float>(14.f, 14.f).withCentre({ b.getRight() - arrowW * 0.5f, b.getCentreY() }),
                   off ? tokens.textDisabled : tokens.textDim);
        if (focused()) paintFocusRing(g, b, tokens.radiusSmall, tokens);
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override {
        return std::make_unique<Handler>(*this);
    }
private:
    juce::Colour textColour;
};

}  // namespace ez::ui
