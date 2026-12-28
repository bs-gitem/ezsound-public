// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "StripState.h"
#include "BankMeter.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace ez::ui {

enum class MeterVisualState { active, silent, off, muted, stale, unavailable, noApp };
struct MeterVisualLane { float peak = 0, hold = 0; bool present = false, clip = false; };
struct MeterVisual {
    std::array<MeterVisualLane, 2> lanes{};
    MeterVisualState state = MeterVisualState::unavailable;
    juce::String description;
};
// One meter's picture as a strip state. A clip wins over playing and silent.
inline StripState stripStateOf(const MeterVisual& v) {
    switch (v.state) {
        case MeterVisualState::muted: return StripState::muted;
        case MeterVisualState::off: return StripState::off;
        case MeterVisualState::noApp: return StripState::noApp;
        case MeterVisualState::stale: case MeterVisualState::unavailable: return StripState::unreadable;
        case MeterVisualState::active: case MeterVisualState::silent: break;
    }
    for (const auto& lane : v.lanes)
        if (lane.present && lane.clip) return StripState::clip;
    return v.state == MeterVisualState::active ? StripState::playing : StripState::silent;
}
struct MeterPaintGeometry {
    std::array<juce::Rectangle<int>, 2> lanes{};
    std::array<juce::Point<float>, 2> needleStarts{}, needleEnds{};
    std::array<float, 2> coreExtents{};
};

// Base rectangles are shared by the Mixer widgets and their baseline-only fixture.
struct MixerRect {
    const char* id;
    int x, y, w, h;
    juce::Rectangle<int> scaled(float scale, int originX = 0, int originY = 0) const {
        const auto px = [scale](int v) { return int(std::round(v * scale)); };
        return {px(x) - px(originX), px(y) - px(originY), px(x+w) - px(x), px(y+h) - px(y)};
    }
};

// Level meter (segmented, glow, smooth, needle or block, by theme). It draws only the values it is given (0..1 display scale).
// Ballistics (attack, release, peak hold) stay in src/mix/MeterModel.h.
class Meter : public juce::Component, private juce::Timer {
public:
    enum class Orientation { vertical, horizontal };
    explicit Meter(Orientation o = Orientation::vertical) : orientation(o) {
        setInterceptsMouseClicks(false, false);
        setTitle("Level meter");
    }
    ~Meter() override { stopTimer(); }
    Tokens tokens = Tokens::shell();
    void setTokens(const Tokens& t) {
        tokens = t;
        if (t.reducedMotion) { stopTimer(); displayLeft = l; displayRight = r; }
        emptyMeter = {};
        repaint();
    }
    std::function<void(int lane)> onClearClip;
    std::function<void()> onStateChange;   // the strip repaints its pill, fader and face
    StripState stripState() const { return stripStateOf(visual); }

    void setLaneLayout(juce::Rectangle<int> left, juce::Rectangle<int> right,
                       juce::Colour colour) {
        const std::array<juce::Rectangle<int>, 2> lanes{left, right};
        if (verticalLanes != lanes) emptyMeter = {};
        verticalLanes = lanes;
        if (bank) emptyMeter = {};
        bank = false;
        wellInset = 0;
        accent = colour;
        enableVisual();
    }
    // A wide side on each side of a strip fader, drawn with the meter of the theme.
    void setBankLayout(juce::Rectangle<int> left, juce::Rectangle<int> right, juce::Colour colour) {
        if (!bank || accent != colour) emptyMeter = {};
        setLaneLayout(left, right, colour);
        bank = true;
        repaint();
    }
    void setWellLayout(int inset, int gutter, juce::Colour colour) {
        if (wellInset != inset || laneGutter != gutter) emptyMeter = {};
        wellInset = inset;
        laneGutter = gutter;
        accent = colour;
        enableVisual();
    }
    void useLegacyLevels() {
        if (!useVisual) return;
        useVisual = false;
        visual = {};
        requested = {};
        lastRequest = {};
        emptyMeter = {};
        setDescription({});
        updateClipTarget();
        repaint();
    }
    void setVisual(const MeterVisual& next) {
        const bool changed = !useVisual || visual.state != next.state ||
            visual.description != next.description ||
            visual.lanes[0].present != next.lanes[0].present ||
            visual.lanes[1].present != next.lanes[1].present;
        const bool invalidated = visual.state != next.state &&
            next.state != MeterVisualState::active && next.state != MeterVisualState::silent;
        if (!useVisual) stopTimer();
        const auto before = stripState();
        useVisual = true;
        visual = next;
        for (auto& lane : visual.lanes) {
            lane.peak = clamp01(lane.peak);
            lane.hold = clamp01(lane.hold);
        }
        if (changed) updateDescription();
        updateClipTarget();
        if (stripState() != before && onStateChange) onStateChange();
        const auto now = Clock::now();
        const auto signature = paintSignature();
        if (!visibleForPaint() || signature == requested) return;
        if (invalidated || now - lastRequest >= std::chrono::duration<double>(
                tokens.reducedMotion ? 1.0 / 15.0 : 1.0 / 30.0)) {
            lastRequest = now;
            requested = signature;
            dirty(getLocalBounds());
        }
    }
    static void resetTestCounters() {
        rackInvalidations.store(0, std::memory_order_relaxed);
        cpuNs.store(0, std::memory_order_relaxed);
        frames.store(0, std::memory_order_relaxed);
        fallbacks.store(0, std::memory_order_relaxed);
    }
    static uint64_t meterTriggeredRackInvalidations() { return rackInvalidations.load(std::memory_order_relaxed); }
    static uint64_t paintCpuNsSum() { return cpuNs.load(std::memory_order_relaxed); }
    static uint32_t paintFrameCount() { return frames.load(std::memory_order_relaxed); }
    static uint32_t styleFallbackCount() { return fallbacks.load(std::memory_order_relaxed); }

    int segmentCount(int lane) const {
        if (lane < 0 || lane >= 2) return 0;
        const auto r = laneBounds()[size_t(lane)];
        if (vertical() && (bank || tokens.id == "cyberpunk")) return bankCells(tokens, r.toFloat());
        if (tokens.id == "cyberpunk") return 16;
        float pitch = 0;
        switch (tokens.meterStyle) {
            case MeterStyle::segmented: pitch = 4.f; break;
            case MeterStyle::vuNeedle: if (!vertical()) return 0; pitch = 6.f; break;
            case MeterStyle::blocks: return 8;
            case MeterStyle::leafPips: pitch = 8.f; break;
            case MeterStyle::tallyLamps: pitch = 3.f + float(vertical() ? r.getWidth() : r.getHeight()) / tokens.scale; break;
            case MeterStyle::wedges: pitch = 7.f; break;
            case MeterStyle::runway: pitch = 10.f; break;
            case MeterStyle::trace: case MeterStyle::solidGlow: case MeterStyle::smooth: return 0;
        }
        return juce::jmax(1, int(length(r) / (pitch * tokens.scale)));
    }
    int litCount(int lane) const {
        if (lane < 0 || lane >= 2 || !live(lane)) return 0;
        const float peak = visual.lanes[size_t(lane)].peak;
        return vertical() && tokens.id == "cyberpunk" ? cyberLit(peak)
            : juce::roundToInt(peak * float(segmentCount(lane)));
    }
    MeterPaintGeometry paintGeometry() const {
        MeterPaintGeometry out;
        out.lanes = laneBounds();
        for (size_t i = 0; i < out.lanes.size(); ++i) {
            const auto r = out.lanes[i].toFloat();
            const float level = live(int(i)) ? visual.lanes[i].peak : 0.f;
            out.coreExtents[i] = level * length(out.lanes[i]);
            if (live(int(i)) && !vertical() && tokens.meterStyle == MeterStyle::vuNeedle && tokens.id != "cyberpunk") {
                const float a = juce::jmap(level, -.85f, .85f);
                out.needleStarts[i] = {r.getCentreX(), r.getBottom() + r.getHeight() * .1f};
                out.needleEnds[i] = out.needleStarts[i] + juce::Point<float>(std::sin(a), -std::cos(a)) * (r.getHeight() * .96f);
            }
        }
        return out;
    }

    // level and peak per channel, 0..1. Pass right < 0 for a mono meter.
    void setLevels(float left, float leftPeak, float right = -1.f, float rightPeak = -1.f) {
        l = clamp01(left); lp = clamp01(leftPeak);
        stereo = right >= 0.f; r = clamp01(right); rp = clamp01(rightPeak < 0.f ? right : rightPeak);
        if (useVisual) {
            setVisual({{{{l, lp, true, false}, {r, rp, stereo, false}}},
                       l > 0.f || r > 0.f ? MeterVisualState::active : MeterVisualState::silent, {}});
            return;
        }
        if (tokens.reducedMotion || !isShowing()) {
            stopTimer(); displayLeft=l; displayRight=r;
        } else {
            displayLeft=juce::jmax(displayLeft,l);
            displayRight=juce::jmax(displayRight,r);
            if (!isTimerRunning() && (displayLeft!=l || displayRight!=r)) {
                lastDecay=Clock::now();
                startTimerHz(30);
            }
        }
        repaint();
    }
    float level() const { return stereo ? (l + r) * 0.5f : l; }
    static float fromDb(float db, float floorDb = -60.f) { return clamp01((db - floorDb) / (0.f - floorDb)); }
    static float clipThreshold() { return 0.999f; }

    void resized() override { emptyMeter = {}; }
    void paint(juce::Graphics& g) override {
        const auto start = Clock::now();
        if (useVisual) paintVisual(g);
        else paintMeter(g, getLocalBounds().toFloat(), vertical(), stereo, displayLeft, lp, displayRight, rp, tokens);
        cpuNs.fetch_add(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count()),
                        std::memory_order_relaxed);
        frames.fetch_add(1, std::memory_order_relaxed);
    }
    bool hitTest(int x, int y) override { return clippedLane({x, y}) >= 0; }
    void mouseUp(const juce::MouseEvent& e) override {
        if (!e.mouseWasDraggedSinceMouseDown()) clearClip(clippedLane(e.getPosition()));
    }
    bool keyPressed(const juce::KeyPress& key) override {
        if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey) {
            clearClip(clipVisible(0) ? 0 : 1);
            return true;
        }
        return false;
    }

private:
    using Clock = std::chrono::steady_clock;
    inline static std::atomic<uint64_t> rackInvalidations{0}, cpuNs{0};
    inline static std::atomic<uint32_t> frames{0}, fallbacks{0};
    void timerCallback() override {
        const auto now=Clock::now();
        const float decay=float(std::chrono::duration<double>(now-lastDecay).count() / .17);
        lastDecay=now;
        displayLeft=isShowing() ? juce::jmax(l,displayLeft-decay) : l;
        displayRight=isShowing() ? juce::jmax(r,displayRight-decay) : r;
        if (displayLeft==l && displayRight==r) stopTimer();
        repaint();
    }

    Orientation orientation;
    float displayLeft=0, displayRight=0;
    Clock::time_point lastDecay{};
    float l = 0, lp = 0, r = 0, rp = 0;
    bool stereo = false;
    bool useVisual = false;
    MeterVisual visual;
    std::array<juce::Rectangle<int>, 2> verticalLanes{};
    int wellInset = 0, laneGutter = 2;
    juce::Colour accent;
    bool bank = false;
    juce::Image emptyMeter;
    Clock::time_point lastRequest{};
    std::array<int, 9> requested{};

    static float clamp01(float v) { return std::isfinite(v) ? juce::jlimit(0.f, 1.f, v) : 0.f; }
    bool vertical() const { return orientation == Orientation::vertical; }
    void enableVisual() {
        if (useVisual) return;
        useVisual = true;
        updateDescription();
        repaint();
    }
    float length(juce::Rectangle<int> b) const { return float(vertical() ? b.getHeight() : b.getWidth()); }
    bool live(int i) const { return visual.state == MeterVisualState::active && visual.lanes[size_t(i)].present; }
    bool clipVisible(int i) const {
        return (live(i) || (visual.state == MeterVisualState::silent && visual.lanes[size_t(i)].present))
            && visual.lanes[size_t(i)].clip;
    }
    std::array<juce::Rectangle<int>, 2> laneBounds() const {
        if (vertical() && !verticalLanes[0].isEmpty()) return verticalLanes;
        auto b = getLocalBounds().reduced(wellInset);
        if (vertical()) {
            auto left = b.removeFromLeft(b.getWidth() / 2);
            return {left, b};
        }
        auto left = b.removeFromTop(juce::jmax(0, (b.getHeight() - laneGutter + 1) / 2));
        b.removeFromTop(laneGutter);
        return {left, b};
    }
    std::array<int, 9> paintSignature() const {
        std::array<int, 9> key{};
        key[0] = int(visual.state) + 1;
        const auto lanes = laneBounds();
        for (int i = 0; i < 2; ++i) {
            const auto& lane = visual.lanes[size_t(i)];
            const auto index = size_t(i) * 4 + 1;
            const float len = length(lanes[size_t(i)]);
            key[index] = lane.present;
            key[index + 1] = !live(i) ? 0 : segmentCount(i) > 0 ? litCount(i) : juce::roundToInt(len * lane.peak);
            key[index + 2] = live(i) && lane.hold > 0.f ? 1 + juce::roundToInt(len * lane.hold) : 0;
            key[index + 3] = clipVisible(i);
        }
        return key;
    }
    bool visibleForPaint() const {
        if (!isShowing()) return false;
        auto visible = getLocalBounds();
        auto* child = static_cast<const juce::Component*>(this);
        while (auto* parent = child->getParentComponent()) {
            visible = parent->getLocalArea(child, visible).getIntersection(parent->getLocalBounds());
            if (visible.isEmpty()) return false;
            child = parent;
        }
        return true;
    }
    void dirty(juce::Rectangle<int> region) {
        if (!getLocalBounds().contains(region)) rackInvalidations.fetch_add(1, std::memory_order_relaxed);
        repaint(region);
    }
    void updateDescription() {
        const char* labels[] = {"Active", "Silent", "Off", "Muted", "Stale", "Unavailable", "No app"};
        auto info = juce::String(labels[int(visual.state)]);
        if (visual.description.isNotEmpty()) info += ". " + visual.description;
        if (visual.lanes[0].present && !visual.lanes[1].present) info += ". Mono level. Stereo unavailable";
        setDescription(info);
    }
    int clippedLane(juce::Point<int> p) const {
        const auto lanes = laneBounds();
        for (int i = 0; i < 2; ++i)
            if (clipVisible(i) && lanes[size_t(i)].contains(p)) return i;
        return -1;
    }
    void updateClipTarget() {
        const bool enabled = clipVisible(0) || clipVisible(1);
        if (getWantsKeyboardFocus() == enabled) return;
        setWantsKeyboardFocus(enabled);
        setInterceptsMouseClicks(enabled, false);
    }
    void clearClip(int lane) {
        if (lane < 0 || !clipVisible(lane)) return;
        auto cleared = visual;
        cleared.lanes[size_t(lane)].clip = false;
        setVisual(cleared);
        // A deliberate clear must be visible on the next paint even if the feed pauses.
        if (visibleForPaint() && requested != paintSignature()) {
            requested = paintSignature();
            lastRequest = Clock::now();
            dirty(laneBounds()[size_t(lane)]);
        }
        if (onClearClip) onClearClip(lane);
    }
    void paintWell(juce::Graphics& g) const {
        const auto bounds = getLocalBounds().toFloat();
        if (!vertical()) {
            fillRound(g, bounds, tokens.radiusSmall * tokens.scale, tokens.well);
            strokeRound(g, bounds, tokens.radiusSmall * tokens.scale, tokens.edge, tokens.scale);
        }
    }
    void paintEmptyMeter(juce::Graphics& g) {
        paintWell(g);
        const auto lanes = laneBounds();
        for (int i = 0; i < 2; ++i) {
            const auto lane = lanes[size_t(i)];
            if (lane.isEmpty()) continue;
            juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion(lane);
            if (usesBanks()) {
                paintBank(g, lane.toFloat(), tokens, BankMode::unlit, 0.f, false, colours(), i == 0);
            } else if (tokens.id == "cyberpunk") {
                g.setColour(tokens.meterOff);
                const auto b = lane.toFloat();
                const int n = segmentCount(i);
                const float pitch = length(lane) / float(n);
                for (int j = 0; j < n; ++j) g.fillRect(segmentBounds(b, pitch, j));
            } else if (!vertical() && tokens.meterStyle == MeterStyle::vuNeedle) {
                g.setColour(tokens.meterOff);
                g.fillRect(lane);
            } else {
                paintMeterLane(g, lane.toFloat(), vertical(), 0.f, 0.f, tokens);
            }
        }
    }
    juce::Rectangle<float> segmentBounds(juce::Rectangle<float> lane, float pitch, int index) const {
        const float off = pitch * float(index), gap = juce::jmin(tokens.scale, pitch * .4f);
        return vertical() ? lane.withY(lane.getBottom()-off-pitch).withHeight(pitch-gap)
                          : lane.withX(lane.getX()+off).withWidth(pitch-gap);
    }
    bool usesBanks() const {
        return vertical() && (bank || tokens.id == "cyberpunk" || visual.state == MeterVisualState::muted);
    }
    BankColours colours() const { return bankColours(tokens, accent.isTransparent() ? tokens.teal : accent); }
    void drawEmpty(juce::Graphics& g) {
        if (!emptyMeter.isValid()) {
            emptyMeter = juce::Image(juce::Image::ARGB, getWidth(), getHeight(), true);
            juce::Graphics cached(emptyMeter);
            paintEmptyMeter(cached);
        }
        g.drawImageAt(emptyMeter, 0, 0);
    }
    // Muted: dashed rows. No app and cannot read: open wells with a dash or a question mark.
    void paintBanks(juce::Graphics& g) {
        const bool noApp = visual.state == MeterVisualState::noApp;
        const bool unread = visual.state == MeterVisualState::stale || visual.state == MeterVisualState::unavailable;
        const bool muted = visual.state == MeterVisualState::muted;
        const bool open = bank && (noApp || unread);
        const bool needle = tokens.meterStyle == MeterStyle::vuNeedle && tokens.id != "cyberpunk";
        if (!open && !muted) drawEmpty(g);
        const auto lanes = laneBounds();
        for (int i = 0; i < 2; ++i) {
            const auto lane = lanes[size_t(i)].toFloat();
            if (lane.isEmpty()) continue;
            if (open) {
                const auto box = lane.reduced(tokens.scale);
                strokeRound(g, box, juce::jmin(tokens.radius, 6.f) * tokens.scale, tokens.textDim.withAlpha(.5f), tokens.scale);
                drawText(g, noApp ? juce::String(juce::CharPointer_UTF8("\xe2\x80\x94")) : juce::String("?"),
                         box, tokens.ui(14), tokens.textDim, juce::Justification::centred);
                continue;
            }
            const auto& values = visual.lanes[size_t(i)];
            if (muted) {
                paintBank(g, lane, tokens, BankMode::muted, 0.f, false, colours(), i == 0);
                g.setColour(colours().low);
                g.fillRect(lane.withTop(lane.getBottom() - 2.f * tokens.scale));
                continue;
            }
            if (live(i) || clipVisible(i) || (needle && visual.state == MeterVisualState::silent))
                paintBank(g, lane, tokens, BankMode::lit, live(i) ? values.peak : 0.f, clipVisible(i), colours(), i == 0);
            if (live(i) && values.hold > 0.f && !needle) {
                const float at = tokens.id == "cyberpunk" ? float(cyberLit(values.hold)) / 23.f : values.hold;
                const float mark = 2.f * tokens.scale;
                g.setColour(tokens.textMain);
                g.fillRect(lane.withY(juce::jlimit(lane.getY(), lane.getBottom() - mark,
                                                   lane.getBottom() - lane.getHeight() * at)).withHeight(mark));
            }
        }
        if (!bank && (noApp || unread))
            drawText(g, juce::CharPointer_UTF8("\xe2\x80\x94"), getLocalBounds().toFloat(), tokens.ui(12), tokens.textDim,
                     juce::Justification::centred);
    }
    void paintVisual(juce::Graphics& g) {
        const auto bounds = getLocalBounds().toFloat();
        if (bounds.isEmpty()) return;
        if (usesBanks()) {
            paintBanks(g);
            if (hasKeyboardFocus(false)) strokeRound(g, bounds, tokens.radiusSmall, tokens.focus, 2.f*tokens.scale);
            return;
        }
        const bool cyberpunk = tokens.id == "cyberpunk";
        const bool cachedBackground = cyberpunk || (!live(0) && !live(1));
        if (cachedBackground) {
            drawEmpty(g);
        } else {
            paintWell(g);
        }
        const auto lanes = laneBounds();
        for (int i = 0; i < 2; ++i) {
            const auto lane = lanes[size_t(i)].toFloat();
            if (lane.isEmpty()) continue;
            juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion(lanes[size_t(i)]);
            const auto& values = visual.lanes[size_t(i)];
            const float peak = live(i) ? values.peak : 0.f;
            if (cyberpunk && peak > 0.f) {
                const int n = segmentCount(i), lit = litCount(i);
                const float pitch = length(lanes[size_t(i)]) / float(n);
                const auto low = accent.isTransparent() ? tokens.teal : accent;
                for (int j = 0; j < lit; ++j) {
                    const float pos = (float(j) + .5f) / float(n);
                    g.setColour(low.interpolatedWith(tokens.meterHigh, clamp01((pos-.75f)*4.f)));
                    g.fillRect(segmentBounds(lane, pitch, j));
                }
            } else if (!vertical() && tokens.meterStyle == MeterStyle::vuNeedle) {
                if (live(i)) paintVuWindow(g, lane, peak, tokens);
                else if (!cachedBackground) { g.setColour(tokens.meterOff); g.fillRect(lane); }
            } else if (!cyberpunk) {
                switch (tokens.meterStyle) {
                    case MeterStyle::segmented: case MeterStyle::solidGlow: case MeterStyle::smooth:
                    case MeterStyle::vuNeedle: case MeterStyle::blocks: case MeterStyle::trace:
                    case MeterStyle::leafPips: case MeterStyle::tallyLamps: case MeterStyle::wedges:
                    case MeterStyle::runway:
                        if (!cachedBackground) paintMeterLane(g, lane, vertical(), peak, 0.f, tokens);
                        break;
                    default:
                        fallbacks.fetch_add(1, std::memory_order_relaxed);
                        g.setColour(tokens.meterOff); g.fillRect(lane);
                        break;
                }
            }
            const float mark = 2.f * tokens.scale;
            if (live(i) && values.hold > 0.f) {
                g.setColour(tokens.textMain);
                g.fillRect(vertical()
                    ? lane.withY(juce::jlimit(lane.getY(), lane.getBottom()-mark, lane.getBottom()-lane.getHeight()*values.hold-mark*.5f)).withHeight(mark)
                    : lane.withX(juce::jlimit(lane.getX(), lane.getRight()-mark, lane.getX()+lane.getWidth()*values.hold-mark*.5f)).withWidth(mark));
            }
            if (clipVisible(i)) {
                g.setColour(tokens.meterClip);
                g.fillRect(vertical() ? lane.withHeight(mark) : lane.withLeft(lane.getRight()-mark));
            }
        }
        if (visual.state == MeterVisualState::stale || visual.state == MeterVisualState::unavailable
            || visual.state == MeterVisualState::noApp) {
            drawText(g, juce::CharPointer_UTF8("\xe2\x80\x94"), bounds, tokens.ui(12), tokens.textDim, juce::Justification::centred);
        }
        if (hasKeyboardFocus(false)) strokeRound(g, bounds, tokens.radiusSmall, tokens.focus, 2.f*tokens.scale);
    }
};

}  // namespace ez::ui
