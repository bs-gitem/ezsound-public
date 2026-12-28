#pragma once
#include <JuceHeader.h>

namespace ez {
// Keep the control name separate from its selected value in the platform accessibility tree.
class NamedComboBox final : public juce::ComboBox {
    class Value final : public juce::AccessibilityTextValueInterface {
        NamedComboBox& box;
    public:
        explicit Value(NamedComboBox& owner) : box(owner) {}
        bool isReadOnly() const override { return true; }
        juce::String getCurrentValueAsString() const override { return box.getText(); }
        void setValueAsString(const juce::String&) override {}
    };

    class Handler final : public juce::AccessibilityHandler {
        NamedComboBox& box;

        static juce::AccessibilityActions actions(NamedComboBox& owner) {
            return juce::AccessibilityActions()
                .addAction(juce::AccessibilityActionType::press,[&owner]{owner.showPopup();})
                .addAction(juce::AccessibilityActionType::showMenu,[&owner]{owner.showPopup();});
        }
    public:
        explicit Handler(NamedComboBox& owner)
            : AccessibilityHandler(owner,juce::AccessibilityRole::comboBox,actions(owner),
                                   {std::make_unique<Value>(owner)}),
              box(owner) {}

        juce::String getTitle() const override {
            if (box.getTitle().isNotEmpty()) return box.getTitle();
            if (box.getName().isNotEmpty()) return box.getName();
            return box.getText();
        }

        juce::String getHelp() const override { return box.getTooltip(); }

        juce::AccessibleState getCurrentState() const override {
            const auto state=AccessibilityHandler::getCurrentState().withExpandable();
            return box.isPopupActive()?state.withExpanded():state.withCollapsed();
        }
    };
public:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override {
        return std::make_unique<Handler>(*this);
    }
};
}
