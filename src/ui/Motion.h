// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Tokens.h"

namespace ez::ui {

inline constexpr int pressMs = 60, pageMs = 120;

// Presentation only. Call from the message thread. Model values and callbacks stay immediate.
// The timer runs only during a transition; hidden and reduced-motion controls settle immediately.
class MotionValue final : private juce::Timer {
public:
    explicit MotionValue(juce::Component& component, float initial = 0.f)
        : owner(component), value(initial), from(initial), target(initial) {}
    ~MotionValue() override { stopTimer(); }
    float get() const noexcept { return value; }
    void set(float next, const Tokens& t, bool immediate = false, int ms = 0) {
        if (immediate || t.reducedMotion || !owner.isShowing() || t.motionMs <= 0) {
            stopTimer(); value = from = target = next; owner.repaint(); return;
        }
        if (target == next) return;
        from = value; target = next; duration = ms > 0 ? ms : t.motionMs;
        started = juce::Time::getMillisecondCounterHiRes();
        startTimerHz(60);
    }
    void finish() { stopTimer(); value = target; owner.repaint(); }
private:
    void timerCallback() override {
        const float p = owner.isShowing() ? juce::jlimit(0.f, 1.f,
            float((juce::Time::getMillisecondCounterHiRes() - started) / duration)) : 1.f;
        const float eased = 1.f - (1.f-p)*(1.f-p)*(1.f-p);
        value = from + (target-from)*eased;
        if (p >= 1.f) { value = target; stopTimer(); }
        owner.repaint();
    }
    juce::Component& owner;
    float value, from, target;
    double started = 0, duration = 120;
};

// No snapshots or proxy windows: input and keyboard focus remain on the real page.
class PageMotion final : private juce::Timer {
public:
    ~PageMotion() override { settle(); }
    void settle() {
        stopTimer();
        if (page != nullptr) page->setAlpha(1.f);
        page = nullptr;
    }
    void show(juce::Component& next, const Tokens& t) {
        settle();
        if (t.reducedMotion || !next.isShowing()) return;
        page = &next;
        next.setAlpha(.90f);
        started = juce::Time::getMillisecondCounterHiRes();
        startTimerHz(60);
    }
private:
    void timerCallback() override {
        const auto elapsed = juce::Time::getMillisecondCounterHiRes()-started;
        if (page == nullptr || !page->isShowing() || elapsed >= pageMs) { settle(); return; }
        const float remaining = 1.f-float(elapsed/pageMs);
        page->setAlpha(1.f-.10f*remaining*remaining);
    }
    juce::Component::SafePointer<juce::Component> page;
    double started = 0.0;
};

} // namespace ez::ui
