// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <JuceHeader.h>
#include <functional>
#include <vector>
#include "FirstStartMark.h"
#include "ui/Draw.h"

// The first-start guide points at live controls. The card takes clicks. The shaded area lets clicks through.
// The owner adds it as a child, sets `reveal`, and calls begin() at start, openIfOwed() or open(), and fit() from
// resized().
namespace ez::tour {

class FirstStartGuide final : public juce::Component, private juce::FocusChangeListener, private juce::Timer {
public:
    static constexpr int stepCount = 5;
    // A control of a step, and the words the window draws at it now. The step text quotes those words.
    struct Target {
        juce::Component::SafePointer<juce::Component> control;
        std::function<juce::String()> drawn;
    };
    using Targets = std::vector<Target>;

    // Brings the controls of one step into view and returns them, in the order the step text names them:
    // Applications heading, channel header, level slider and mute, Sound Enhancer, Settings.
    std::function<Targets(int step)> reveal;
    std::function<void()> onClosed;
    // Puts the keyboard on the owner's first control when no control had it before the guide opened.
    std::function<void()> focusHome;

    FirstStartGuide() {
        setTitle("Getting started guide");
        setInterceptsMouseClicks(false, true);
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        addAndMakeVisible(card);
        for (auto* label : {&heading, &body}) {
            label->setJustificationType(juce::Justification::topLeft);
            label->setMinimumHorizontalScale(1.f);
            card.addAndMakeVisible(*label);
        }
        back.setTitle("Previous guide step");
        next.setTitle("Next guide step");
        done.setTitle("Finish guide");
        skip.setTitle("Skip guide");
        int order = 0;
        next.primary = done.primary = true;
        for (auto* button : {&next, &done, &back, &skip}) {
            button->setExplicitFocusOrder(++order);
            card.addAndMakeVisible(*button);
        }
        back.onClick = [this] { showStep(step - 1); };
        next.onClick = [this] { showStep(step + 1); };
        done.onClick = [this] { close(); };
        skip.onClick = [this] { close(); };
        setVisible(false);
    }
    ~FirstStartGuide() override { juce::Desktop::getInstance().removeFocusChangeListener(this); }

    // Call once at start, before EZ Sound writes anything. An empty folder means an offline run: it stays closed.
    void begin(const juce::File& dataFolder) {
        mark = FirstStartMark(std::filesystem::path(dataFolder.getFullPathName().toWideCharPointer()));
        owed = mark.opensByItself();
    }
    // Opens after the window is on screen.
    void openIfOwed() {
        if (!owed) return;
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<FirstStartGuide>(this)] {
            if (safe != nullptr) safe->open();
        });
    }
    void open() {
        if (!isVisible()) openAt(0);
    }
    // Picture runs open directly at a step so earlier steps cannot change the page.
    void openAt(int index) {
        if (isVisible()) {
            showStep(index);
            return;
        }
        owed = false;
        mark.markSeen(); // It opens by itself one time only, also when the window closes with the guide open.
        returnFocus = juce::Component::getCurrentlyFocusedComponent();
        if (auto* parent = getParentComponent()) setBounds(parent->getLocalBounds());
        setVisible(true);
        toFront(false);
        juce::Desktop::getInstance().addFocusChangeListener(this);
        startTimerHz(4);
        showStep(index);
        focusPrimary();
    }
    void setTokens(const ui::Tokens& chosen) {
        tokens = chosen;
        // The card has a fixed size, so its text must not grow on a large window.
        const float grown = juce::jmax(1.f, tokens.scale);
        heading.setFont(tokens.header(24.f / grown));
        body.setFont(tokens.ui(17.f / grown));
        for (auto* label : {&heading, &body}) label->setColour(juce::Label::textColourId, tokens.textMain);
        card.tokens = tokens;
        for (auto* button : {&next, &done, &back, &skip}) button->setTokens(tokens);
        card.repaint();
        repaint();
    }
    // Follows the owner's size and scroll position.
    void fit() {
        if (auto* parent = getParentComponent()) setBounds(parent->getLocalBounds());
        if (isVisible()) place();
    }

    void paint(juce::Graphics& g) override {
        {
            const juce::Graphics::ScopedSaveState state(g);
            for (const auto& hole : holes) g.excludeClipRegion(hole);
            // A light shade: the real mixer stays readable behind the guide.
            g.fillAll(tokens.window.darker(.8f).withAlpha(.35f));
        }
        const auto line = tokens.channel(ui::Channel::system).line;
        for (const auto& hole : holes) {
            g.setColour(line.withAlpha(.3f));
            g.strokePath(ui::cutPath(hole.toFloat().expanded(1.f), 9.f), juce::PathStrokeType(4.f));
            g.setColour(line);
            g.strokePath(ui::cutPath(hole.toFloat().reduced(1.f), 8.f), juce::PathStrokeType(2.f));
        }
        if (!holes.empty()) paintConnector(g, holes.front().toFloat(), card.getBounds().toFloat(), line);
    }
    bool keyPressed(const juce::KeyPress& key) override {
        if (!key.isKeyCode(juce::KeyPress::escapeKey)) return false;
        close();
        return true;
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override {
        return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::group);
    }

private:
    struct Card final : juce::Component {
        ui::Tokens tokens;
        int step = 0;
        Card() { setTitle("Guide card"); }
        void paint(juce::Graphics& g) override {
            const auto& colours = tokens.channel(ui::Channel::system);
            ui::paintCutPanel(g, getLocalBounds().toFloat(), 16.f, colours.face, colours.line, 1.5f);
            // One bar for each step: thick up to this step, thin after it. The heading says the same in words.
            auto row = getLocalBounds().toFloat().reduced(20.f, 0.f).withY(10.f).withHeight(5.f);
            const float width = (row.getWidth() - 8.f * float(stepCount - 1)) / float(stepCount);
            g.setColour(colours.line);
            for (int i = 0; i < stepCount; ++i) {
                const auto bar = row.removeFromLeft(width);
                row.removeFromLeft(8.f);
                g.fillRect(i <= step ? bar : bar.withSizeKeepingCentre(width, 1.f));
            }
        }
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override {
            return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::group);
        }
    };

    // A button of the card: cut corners, the focus frame, and a 1 px shift while pressed.
    struct GuideButton final : ui::Stateful<juce::TextButton> {
        using ui::Stateful<juce::TextButton>::Stateful;
        bool primary = false;
        void paintButton(juce::Graphics& g, bool, bool down) override {
            const auto& colours = tokens.channel(ui::Channel::system);
            auto face = getLocalBounds().toFloat().reduced(1.f);
            if (down) face.translate(0.f, 1.f);
            ui::paintCutPanel(g, face, 8.f, primary ? colours.header : colours.well,
                              colours.line, 1.5f + fade());
            ui::drawText(g, getButtonText(), face, tokens.ui(16.f / juce::jmax(1.f, tokens.scale)), tokens.textMain,
                         juce::Justification::centred);
            if (focused()) ui::paintFocusFrame(g, face, 8.f, tokens);
        }
    };

    // A trace from the first target to the card, with a dot at its first bend. Beside the card it runs under the
    // controls in between (over them when there is no room under).
    void paintConnector(juce::Graphics& g, juce::Rectangle<float> from, juce::Rectangle<float> to, juce::Colour colour) const {
        const bool right = to.getX() >= from.getRight(), left = to.getRight() <= from.getX();
        const bool below = to.getY() >= from.getBottom(), above = to.getBottom() <= from.getY();
        juce::Point<float> start, bend, turn, end;
        if (right || left) {
            const float way = right ? 1.f : -1.f, edge = right ? to.getX() : to.getRight();
            const float side = right ? from.getRight() : from.getX();
            const bool under = from.getBottom() + 14.f < float(getHeight()) - 4.f;
            const float y = under ? from.getBottom() + 14.f : from.getY() - 14.f;
            start = {side - way * 28.f, under ? from.getBottom() : from.getY()};
            bend = {start.x + way * 14.f, y};
            end = {edge, juce::jlimit(to.getY() + 20.f, to.getBottom() - 20.f, y)};
            const float rise = std::abs(end.y - y);
            turn = {edge - way * (rise + 8.f), y};
            if ((turn.x - bend.x) * way < 0.f) return;  // too close for a trace; the outline still marks the target
        } else if (below || above) {
            const float way = below ? 1.f : -1.f;
            start = {from.getCentreX(), below ? from.getBottom() : from.getY()};
            end = {juce::jlimit(to.getX() + 20.f, to.getRight() - 20.f, start.x), below ? to.getY() : to.getBottom()};
            bend = {start.x, start.y + way * 5.f};
            turn = {end.x, bend.y};
        } else return;
        juce::Path trace;
        trace.startNewSubPath(start);
        trace.lineTo(bend);
        trace.lineTo(turn);
        trace.lineTo(end);
        g.setColour(colour);
        g.strokePath(trace, juce::PathStrokeType(2.f));
        g.fillEllipse(juce::Rectangle<float>(7.f, 7.f).withCentre(bend));
    }

    juce::String quotedAt(size_t index) const {
        if (index >= shown.size() || shown[index].control == nullptr || !shown[index].drawn) return {};
        return shown[index].drawn().quoted();
    }
    // A mute or a list choice can change from outside while the guide is open.
    void timerCallback() override { write(); }
    void write() {
        const auto first = quotedAt(0), second = quotedAt(1);
        juce::String title, text;
        if (step == 0) {
            title = "Find an app";
            text = "Play sound in an app. Look for it under " + first + ". Keep the sound playing.";
        } else if (step == 1) {
            title = "Move an app";
            text = "Drag the app to the " + first + " channel. Scroll down to find the app if needed.";
        } else if (step == 2) {
            title = "Set the level";
            text = "Move the slider under " + first + " to change the volume. " + second
                 + " turns that channel's sound off or back on.";
        } else if (step == 3) {
            title = "Hear the equalizer";
            text = "Open " + first + ". If shown, select Install the FxSound driver and follow the prompts. "
                   "Use Choose output to pick your speakers or headphones. Select Equalizer off to turn it on, "
                   "then pick a preset under Playback.";
        } else {
            title = "Close";
            text = "Select Done to finish. Use X to close EZ Sound when you are ready. To see this guide again, "
                   "open " + first + " and select " + juce::String(showGuideText).quoted() + ".";
        }
        heading.setText("Step " + juce::String(step + 1) + " of " + juce::String(stepCount) + ": " + title,
                        juce::dontSendNotification);
        body.setText(text, juce::dontSendNotification);
    }
    void showStep(int wanted) {
        step = juce::jlimit(0, stepCount - 1, wanted);
        const bool last = step == stepCount - 1;
        // Read before the buttons change: hiding the focused one makes JUCE move the focus to another.
        auto* focused = juce::Component::getCurrentlyFocusedComponent();
        back.setVisible(step > 0);
        next.setVisible(!last);
        done.setVisible(last);
        card.step = step;
        card.repaint();
        place();
        // A keyboard user keeps the button they pressed. A hidden one hands over to Next or Done.
        if (focused == nullptr || !focused->isShowing() || !isParentOf(focused)) focusPrimary();
    }
    void place() {
        if (placing || !reveal) return;
        const juce::ScopedValueSetter<bool> guard(placing, true);
        shown = reveal(step);
        holes.clear();
        juce::Rectangle<int> keep;
        for (const auto& entry : shown) {
            auto* target = entry.control.getComponent();
            if (target == nullptr) continue;
            const auto hole = getLocalArea(target, target->getLocalBounds()).expanded(6).getIntersection(getLocalBounds());
            holes.push_back(hole);
            keep = keep.isEmpty() ? hole : keep.getUnion(hole);
        }
        write();
        placeCard(keep);
        repaint();
    }
    // Beside, below or above the controls, never on them.
    void placeCard(juce::Rectangle<int> keep) {
        const auto room = getLocalBounds().reduced(12);
        // A narrow card is taller, so the same words still fit.
        struct Size { int width, height; };
        constexpr Size sizes[]{{479, 196}, {360, 232}, {300, 244}};
        juce::Rectangle<int> chosen(room.getRight() - sizes[1].width, room.getY(), sizes[1].width, sizes[1].height);
        bool found = false;
        if (step == 3) {
            // Leave the driver button, output list, power and Playback row clear at the top of the page.
            chosen = juce::Rectangle<int>(room.getRight() - 479, room.getBottom() - 222, 479, 222)
                .constrainedWithin(room);
            found = true;
        }
        for (const auto& [width, height] : sizes) {
            const juce::Rectangle<int> tries[]{
                {keep.getRight() + 12, keep.getY(), width, height},
                {keep.getX() - 12 - width, keep.getY(), width, height},
                {keep.getX(), keep.getBottom() + 12, width, height},
                {keep.getX(), keep.getY() - 12 - height, width, height}};
            for (const auto& spot : tries) {
                const auto inside = spot.constrainedWithin(room);
                if (!found && !inside.intersects(keep)) {
                    chosen = inside;
                    found = true;
                }
            }
        }
        card.setBounds(chosen);
        auto area = card.getLocalBounds().reduced(16);
        area.removeFromTop(10);  // the step bars
        auto buttons = area.removeFromBottom(36);
        skip.setBounds(buttons.removeFromLeft(80));
        next.setBounds(buttons.removeFromRight(80));
        done.setBounds(next.getBounds());
        buttons.removeFromRight(8);
        back.setBounds(buttons.removeFromRight(80));
        area.removeFromBottom(8);
        heading.setBounds(area.removeFromTop(chosen.getWidth() >= 400 ? 34 : 52));
        body.setBounds(area);
    }
    void close() {
        if (!isVisible()) return;
        juce::Desktop::getInstance().removeFocusChangeListener(this);
        stopTimer();
        setVisible(false);
        const juce::Component::SafePointer<juce::Component> to(returnFocus);
        if (onClosed) onClosed();
        // The window itself is no control: Tab cannot leave it.
        if (to != nullptr && to != getTopLevelComponent() && to->isShowing()) {
            to->grabKeyboardFocus();
            return;
        }
        if (auto* parent = getParentComponent()) parent->grabKeyboardFocus();
        if (focusHome) focusHome();
    }
    void focusPrimary() {
        auto& primary = step == stepCount - 1 ? done : next;
        if (primary.isShowing()) primary.grabKeyboardFocus();
    }
    // Keeps the keyboard in the guide, also when the window gets focus again.
    void globalFocusChanged(juce::Component* focused) override {
        if (focused == nullptr || focused == this || isParentOf(focused)
            || focused->getTopLevelComponent() != getTopLevelComponent()) return;
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<FirstStartGuide>(this)] {
            if (safe == nullptr || !safe->isVisible()) return;
            auto* now = juce::Component::getCurrentlyFocusedComponent();
            if (now != nullptr && !safe->isParentOf(now)) safe->focusPrimary();
        });
    }

    FirstStartMark mark{std::filesystem::path{}};
    bool owed = false, placing = false;
    int step = 0;
    ui::Tokens tokens;
    Card card;
    juce::Label heading, body;
    GuideButton back{"Back"}, next{"Next"}, done{"Done"}, skip{"Skip"};
    std::vector<juce::Rectangle<int>> holes;
    Targets shown;
    juce::Component::SafePointer<juce::Component> returnFocus;
};

} // namespace ez::tour
