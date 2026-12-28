#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>
#include "../EZMixerModels.h"
#include "../EZRack.h"
#include "../ui/All.h"

namespace ez {

class MixerListViewport : public juce::Viewport, private juce::FocusChangeListener {
public:
    MixerListViewport() {
        setScrollBarsShown(true,false);
        setWantsKeyboardFocus(false);
        getVerticalScrollBar().setWantsKeyboardFocus(false);
        getVerticalScrollBar().setAutoHide(false);
        juce::Desktop::getInstance().addFocusChangeListener(this);
    }
    ~MixerListViewport() override { juce::Desktop::getInstance().removeFocusChangeListener(this); }
    void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& wheel) override {
        const auto before=getViewPosition();
        juce::Viewport::mouseWheelMove(e,wheel);
        if (before==getViewPosition())
            if (auto* parent=findParentComponentOfClass<juce::Viewport>())
                parent->mouseWheelMove(e.getEventRelativeTo(parent),wheel);
    }
private:
    void globalFocusChanged(juce::Component* focused) override {
        auto* content=getViewedComponent();
        if (focused==nullptr || content==nullptr || !content->isParentOf(focused)) return;
        const auto bounds=content->getLocalArea(focused,focused->getLocalBounds());
        const int y=getViewPositionY();
        if (bounds.getY()<y) setViewPosition(0,bounds.getY());
        else if (bounds.getBottom()>y+getViewHeight()) setViewPosition(0,bounds.getBottom()-getViewHeight());
    }
};

}
