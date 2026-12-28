// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"
#include "Meter.h"
#include "Character.h"

namespace ez::ui {

inline constexpr MixerRect ezs041FaderRects[] {
    {"fader.track",32,36,8,112}, {"fader.leftLane",0,8,6,141},
    {"fader.rightLane",8,8,6,141}, {"fader.cap",20,0,32,9},
    {"fader.sprite",20,0,32,32}, {"fader.clip",8,88,124,153},
    {"fader.trackListening",32,36,8,141}, {"fader.laneListening.0",0,8,6,170},
    {"fader.laneListening.1",8,8,6,170}
};
// Vertical fader: track, meter inside the track, cap in the theme shape, optional teal outline (Personal).
// Drag, wheel, arrow keys, Home/End, double-click resets to defaultValue. value 0..1 (0 = bottom).
class Fader : public Stateful<juce::Component> {
public:
    std::function<void(float)> onValueChange;
    std::function<void()> onReadoutChange;

    explicit Fader(const juce::String& accessibleName = "Fader") {
        setTitle(accessibleName);
        addAndMakeVisible(meter);
    }
    void setTokens(const Tokens& t) override {
        Stateful<juce::Component>::setTokens(t);
        if (t.reducedMotion) visualValue.finish();
        meter.setTokens(t);
    }
    void setPersonal(bool p) { personal = p; repaint(); }
    // Public strip (EZS-082 C): the fader is the whole meter well, with one wide meter side left and right of its
    // track, in the channel's colour.
    void setStripBank(bool use, Channel c = Channel::system) {
        strip = use; channel = c;
        if (use) modern = true;
        resized(); repaint();
    }
    // Only the middle column moves the level; a press on a meter side does not.
    bool hitTest(int x, int y) override {   // a clipped meter side still takes its clearing press
        return !strip || std::abs(float(x) - getWidth() * .5f) <= 30.f * tokens.scale || meter.hitTest(x, y);
    }
    void setValue(float v, bool notify = false) {
        v = juce::jlimit(0.f, 1.f, v);
        // The first edit by the user counts even when it equals the shown placeholder.
        if (v == value && !(notify && unedited)) return;
        if (notify) unedited = false;
        value = v; visualValue.set(v, tokens, notify); repaint();
        if (onReadoutChange) onReadoutChange();
        if (auto* h = getAccessibilityHandler()) h->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        if (notify && onValueChange) onValueChange(value);
    }
    float getValue() const { return value; }
    void setDefaultValue(float v) { defaultValue = v; }
    Meter& getMeter() { return meter; }
    void setMixerLayout(bool use, bool listening = false) {
        modern = use; longTrack = listening; strip = false;
        if (!use) meter.useLegacyLevels();
        resized(); repaint();
    }
    // Optional 8-bit character that stands on the cap. Off by default. A walking pose holds still when reducedMotion is on.
    void setCharacter(bool on, Character::Pose pose = Character::Pose::idle, int frame = 0) {
        charOn = on; charPose = pose; charFrame = frame; repaint();
    }

    bool hasCharacter() const { return charOn; }   // true = a sprite is drawn on the cap (the mixer page never does this)

    // Value <-> pixel mapping (public so --check can prove the round trip).
    float yForValue(float v) const {
        const auto [top, bottom] = travel();
        return bottom - juce::jlimit(0.f, 1.f, v) * (bottom - top);
    }
    float valueForY(float y) const {
        const auto [top, bottom] = travel();
        if (bottom <= top) return value;
        return juce::jlimit(0.f, 1.f, (bottom - y) / (bottom - top));
    }

    void resized() override {
        if (strip) {
            const float s = tokens.scale, w = getWidth() / s, h = getHeight() / s;
            const bool dial = tokens.meterStyle == MeterStyle::vuNeedle && tokens.id != "cyberpunk";
            const float side = dial ? w * .5f - 30.f : juce::jmin(28.f, (w - 58.f) * .5f);
            const float inset = dial ? 6.f : 10.f;
            const auto lane = [&](float x) {
                return juce::Rectangle<float>(x * s, 26.f * s, side * s, (h - 34.f) * s).toNearestInt();
            };
            meter.setBounds(getLocalBounds());
            meter.setBankLayout(lane(inset), lane(w - inset - side), tokens.channel(channel).line);
            meter.setTokens(tokens);
            return;
        }
        if (modern) {
            const auto left = ezs041FaderRects[longTrack ? 7 : 1].scaled(tokens.scale);
            const auto right = ezs041FaderRects[longTrack ? 8 : 2].scaled(tokens.scale);
            const auto box = left.getUnion(right);
            meter.setBounds(box);
            meter.setLaneLayout(left.translated(-box.getX(),-box.getY()),
                                right.translated(-box.getX(),-box.getY()),
                                personal || longTrack ? tokens.teal : tokens.audience);
            meter.setTokens(tokens);
            return;
        }
        auto b = getLocalBounds().toFloat();
        const int mw = tokens.px(8.f);
        meter.setBounds(juce::Rectangle<int>(mw, getHeight() - tokens.px(10.f)).withCentre({ getWidth() / 2, getHeight() / 2 }));
        meter.tokens = tokens;
        juce::ignoreUnused(b);
    }

    void paint(juce::Graphics& g) override {
        if (strip) { paintStrip(g); return; }
        if (modern) {
            const auto track = ezs041FaderRects[longTrack ? 6 : 0].scaled(tokens.scale).toFloat();
            const auto colour = personal || longTrack ? tokens.teal : tokens.audience;
            paintSurface(g,track,2.f*tokens.scale,Level::well,tokens);
            g.setColour(isEnabled() ? colour : tokens.textDisabled);
            g.fillRect(track.withTop(juce::jlimit(track.getY(),track.getBottom(),yForValue(visualValue.get()))));
            strokeRound(g,track,2.f*tokens.scale,tokens.edge,tokens.scale);
            if (focused()) strokeRound(g,getLocalBounds().toFloat(),tokens.radius,tokens.focus,2.f*tokens.scale);
            return;
        }
        auto b = getLocalBounds().toFloat().reduced(2.f);
        paintSurface(g, b, tokens.radiusLarge, Level::raised, tokens);
        if (personal) strokeRound(g, b, tokens.radiusLarge, tokens.teal, 2.f * tokens.scale);
        else paintEdge(g, b, tokens.radiusLarge, tokens.raised, 1.f, tokens);
        auto groove = b.withSizeKeepingCentre(float(tokens.px(10.f)), b.getHeight() - float(tokens.px(10.f)));
        paintSurface(g, groove, 2.f, Level::well, tokens);
        if (focused()) paintFocusRing(g, b, tokens.radiusLarge, tokens);
    }
    // Cap and character are drawn OVER the meter child, so the meter never cuts through the cap.
    void paintOverChildren(juce::Graphics& g) override {
        Stateful<juce::Component>::paintOverChildren(g);
        if (strip) { paintStripCap(g); return; }
        if (modern) {
            const auto s = tokens.scale;
            const auto& shape = ezs041FaderRects[3];
            const auto cap = juce::Rectangle<float>(shape.w*s,shape.h*s).withCentre({36.f*s,yForValue(visualValue.get())});
            if (charOn) {
                const auto pose = tokens.reducedMotion && charPose == Character::Pose::walk ? Character::Pose::idle : charPose;
                Character::draw(g,tokens.id,pose,charFrame,
                    {cap.getCentreX(),cap.getY()-ezs041FaderRects[4].h*s*.5f},2.f*s);
            }
            paintCap(g,cap,tokens,hot(),isEnabled());
            return;
        }
        auto b = getLocalBounds().toFloat().reduced(2.f);
        const float cy = yForValue(visualValue.get());
        const float cw = float(tokens.px(float(tokens.capWidth))), ch = float(tokens.px(float(tokens.capHeight)));
        auto cap = juce::Rectangle<float>(cw, ch).withCentre({ b.getCentreX(), cy });
        if (charOn) {
            auto pose = (tokens.reducedMotion && charPose == Character::Pose::walk) ? Character::Pose::idle : charPose;
            Character::draw(g, tokens.id, pose, charFrame, { cap.getX() + 12.f * tokens.scale, cap.getY() - 9.f * tokens.scale }, tokens.scale);
        }
        paintCap(g, cap, tokens, hot(), isEnabled());
    }

    void mouseDown(const juce::MouseEvent& e) override { Stateful<juce::Component>::mouseDown(e); grabKeyboardFocus(); dragTo(e); }
    void mouseDrag(const juce::MouseEvent& e) override { dragTo(e); }
    void mouseDoubleClick(const juce::MouseEvent&) override { if (isEnabled()) setValue(defaultValue, true); }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override {
        if (isEnabled()) setValue(value + w.deltaY * 0.1f, true);
    }
    bool keyPressed(const juce::KeyPress& k) override {
        if (!isEnabled()) return false;
        const float step = k.getModifiers().isShiftDown() ? 0.1f : 0.01f;   // one percent per arrow press (rack-check)
        const auto key = k.getKeyCode();
        if (key == juce::KeyPress::upKey || key == juce::KeyPress::rightKey) setValue(value + step, true);
        else if (key == juce::KeyPress::downKey || key == juce::KeyPress::leftKey) setValue(value - step, true);
        else if (key == juce::KeyPress::homeKey) setValue(0.f, true);
        else if (key == juce::KeyPress::endKey) setValue(1.f, true);
        else return false;
        return true;
    }

    // RangedHandler hooks
    double accValue() const { return juce::roundToInt(value * 100.f); }
    void setAccValue(double v) { if (isEnabled()) setValue(float(v / 100.0), true); }
    double accMin() const { return 0.0; }
    double accMax() const { return 100.0; }
    juce::String accText() const { return juce::String(juce::roundToInt(value * 100.f)) + " percent"; }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override {
        return std::make_unique<RangedHandler<Fader>>(*this);
    }

private:
    MotionValue visualValue{*this, 1.f};
    Meter meter{ Meter::Orientation::vertical };
    float value = 1.f, defaultValue = 1.f;   // the owner pushes the saved level; the unset state is unity, not mid-travel
    bool personal = false, charOn = false;
    bool unedited = true;
    bool modern = false, longTrack = false, strip = false;
    Channel channel = Channel::system;
    Character::Pose charPose = Character::Pose::idle; int charFrame = 0;

    // Muted and no app draw a dark fader; the control still works.
    bool dark() const {
        const auto state = meter.stripState();
        return state == StripState::muted || state == StripState::noApp;
    }
    juce::Colour trackColour() const {
        const auto& c = tokens.channel(channel);
        if (!isEnabled()) return tokens.textDisabled;
        return dark() ? stripDimmed(c.line, tokens, c) : c.line;
    }
    void paintStrip(juce::Graphics& g) {
        const float s = tokens.scale, w = float(getWidth());
        const auto& c = tokens.channel(channel);
        paintCutPanel(g, getLocalBounds().toFloat(), 8.f * s, c.well, c.line.withAlpha(.5f), s);
        drawText(g, "L", {0.f, 5.f * s, 48.f * s, 18.f * s}, tokens.bold(12.f), tokens.textDim, juce::Justification::centred);
        drawText(g, "R", {w - 48.f * s, 5.f * s, 48.f * s, 18.f * s}, tokens.bold(12.f), tokens.textDim,
                 juce::Justification::centred);
        const auto [top, bottom] = travel();
        const auto track = juce::Rectangle<float>(8.f * s, bottom - top).withPosition(w * .5f - 4.f * s, top);
        paintWellMarks(g, getLocalBounds().toFloat(), top, bottom, c.line, tokens);
        fillRound(g, track, 3.f * s, stripGroove(tokens, c));
        fillRound(g, track.withTop(juce::jlimit(top, bottom, yForValue(visualValue.get()))), 3.f * s, trackColour());
        if (focused()) paintFocusFrame(g, {w * .5f - 30.f * s, 2.f * s, 60.f * s, getHeight() - 4.f * s}, 8.f * s, tokens);
    }
    void paintStripCap(juce::Graphics& g) {
        const float s = tokens.scale, w = float(getWidth());
        const auto size = stripCapSize(tokens);
        const auto cap = juce::Rectangle<float>(juce::jmin(size.x * s, w - 78.f * s), size.y * s)
                             .withCentre({w * .5f, yForValue(visualValue.get())});
        if (charOn) {
            const auto pose = tokens.reducedMotion && charPose == Character::Pose::walk ? Character::Pose::idle : charPose;
            Character::draw(g, tokens.id, pose, charFrame, {cap.getCentreX(), cap.getCentreY() - 22.f * s}, 2.f * s);
        }
        auto t = tokens;
        if (t.id == "cyberpunk" || t.capStyle == CapStyle::glowBar) t.capFill = t.glow = t.channel(channel).line;
        if (dark()) t.capFill = stripDimmedCap(t.capFill, t, t.channel(channel));
        paintCap(g, cap, t, hot() && !dark(), isEnabled());
        if (meter.stripState() == StripState::muted) {
            const juce::Point<float> middle(w * .5f, getHeight() * .55f);
            g.setColour(tokens.meterClip);
            g.drawLine({middle.translated(-8.f * s, 8.f * s), middle.translated(8.f * s, -8.f * s)}, 2.f * s);
        }
    }

    std::pair<float, float> travel() const {
        if (strip) return {30.f * tokens.scale, getHeight() - 12.f * tokens.scale};
        if (modern) {
            const auto& track = ezs041FaderRects[longTrack ? 6 : 0];
            return {track.y*tokens.scale,(track.y+track.h)*tokens.scale};
        }
        const float pad = float(tokens.px(float(tokens.capHeight))) * 0.5f + 5.f * tokens.scale;
        return { pad, float(getHeight()) - pad };
    }
    void dragTo(const juce::MouseEvent& e) { if (isEnabled()) setValue(valueForY(e.position.y), true); }
};

}  // namespace ez::ui
