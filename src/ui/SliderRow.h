// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"

namespace ez::ui {

// Label + horizontal slider + value text. Drag, arrows (Shift = x10), Home/End, wheel.
class SliderRow : public Stateful<juce::Component> {
public:
    std::function<void(double)> onValueChange;
    std::function<juce::String(double)> format = [](double v) { return juce::String(juce::roundToInt(v)); };

    SliderRow(const juce::String& label, double minV, double maxV, double step = 1.0)
        : text(label), lo(minV), hi(maxV), stepSize(step), val(minV) { setTitle(label); }

    // "3m 0s" style for the dim timer. 180 -> "3m 0s", 45 -> "45s".
    static juce::String formatSeconds(int total) {
        return total >= 60 ? juce::String(total / 60) + "m " + juce::String(total % 60) + "s" : juce::String(total) + "s";
    }

    void setTokens(const Tokens& t) override {
        Stateful<juce::Component>::setTokens(t);
        if (t.reducedMotion) visualValue.finish();
    }
    void setValue(double v, bool notify = false) {
        v = juce::jlimit(lo, hi, std::round(v / stepSize) * stepSize);
        if (v == val) return;
        val = v; visualValue.set(float((v-lo)/(hi-lo)), tokens, notify); repaint();
        if (auto* h = getAccessibilityHandler()) h->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        if (notify && onValueChange) onValueChange(val);
    }
    double getValue() const { return val; }
    juce::String valueText() const { return format(val); }

    juce::Rectangle<float> trackArea() const {
        auto b = getLocalBounds().toFloat();
        return b.withTrimmedLeft(float(labelWidth())).withTrimmedRight(float(valueWidth())).withSizeKeepingCentre(
            juce::jmax(1.f, b.getWidth() - float(labelWidth() + valueWidth())), 6.f * tokens.scale);
    }
    void paint(juce::Graphics& g) override {
        auto b = getLocalBounds().toFloat();
        const bool off = !isEnabled();
        g.setColour(off ? tokens.textDisabled : tokens.textMain);
        g.setFont(tokens.ui(tokens.fontBody));
        g.drawFittedText(text,b.withWidth(float(labelWidth())).toNearestInt(),juce::Justification::centredLeft,2,1.f);
        auto t = trackArea();
        paintSurface(g, t.expanded(0.f, 2.f), 3.f, Level::well, tokens);
        const float x = t.getX() + visualValue.get() * t.getWidth();
        fillRound(g, t.withRight(x), 3.f, off ? tokens.textDisabled : tokens.teal);
        const float r = 8.f * tokens.scale;
        paintCap(g, juce::Rectangle<float>(float(tokens.capWidth) * tokens.scale * 0.5f, float(tokens.capWidth) * tokens.scale * 0.5f).withCentre({ x, t.getCentreY() }), tokens, hot(), !off);
        drawReadout(g, valueText(), b.removeFromRight(float(valueWidth())), tokens, off ? tokens.textDisabled : tokens.textMain, juce::Justification::centredRight, off);
        if (focused()) paintFocusRing(g, juce::Rectangle<float>(r * 2, r * 2).withCentre({ x, t.getCentreY() }), r, tokens);
    }
    void mouseDown(const juce::MouseEvent& e) override { Stateful<juce::Component>::mouseDown(e); grabKeyboardFocus(); drag(e); }
    void mouseDrag(const juce::MouseEvent& e) override { drag(e); }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override {
        if (isEnabled()) setValue(val + (w.deltaY > 0 ? stepSize : -stepSize), true);
    }
    bool keyPressed(const juce::KeyPress& k) override {
        if (!isEnabled()) return false;
        const double s = k.getModifiers().isShiftDown() ? stepSize * 10 : stepSize;
        if (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey) setValue(val + s, true);
        else if (k == juce::KeyPress::leftKey || k == juce::KeyPress::downKey) setValue(val - s, true);
        else if (k == juce::KeyPress::homeKey) setValue(lo, true);
        else if (k == juce::KeyPress::endKey) setValue(hi, true);
        else return false;
        return true;
    }
    double accValue() const { return val; }
    void setAccValue(double v) { if (isEnabled()) setValue(v, true); }
    double accMin() const { return lo; }
    double accMax() const { return hi; }
    juce::String accText() const { return valueText(); }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override {
        return std::make_unique<RangedHandler<SliderRow>>(*this);
    }
private:
    MotionValue visualValue{*this};
    juce::String text; double lo, hi, stepSize, val;
    int labelWidth() const { return juce::jmin(tokens.px(190.f), getWidth() * 2 / 5); }
    int valueWidth() const { return tokens.px(70.f); }
    void drag(const juce::MouseEvent& e) {
        if (!isEnabled()) return;
        auto t = trackArea();
        setValue(lo + double((e.position.x - t.getX()) / t.getWidth()) * (hi - lo), true);
    }
};

}  // namespace ez::ui
