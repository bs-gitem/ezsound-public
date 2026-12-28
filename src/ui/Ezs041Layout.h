// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <JuceHeader.h>
#include <array>
#include <cmath>
#include "../EZEdition.h"

// Public shows five strips: channel positions 0..4 (system, browser, music, game, chat). Views and the console ask here.
namespace ez::edition {
inline constexpr int stripCount = 5;
inline constexpr bool hasStrip(int channel) { return channel >= 0 && channel < stripCount; }
}
namespace ez::ui {

enum class Ezs041RectId { titleBar, titleBrand, minimize, maximize, close, topBar,
    echoBanner, rail, page, pageTitle, rack, lowerBar, tabs, tabPanel, mascot };

// JUCE 6 rectangles are not constexpr-constructible with four edges.
struct Ezs041BaseRect {
    int x, y, w, h;
    constexpr int getX() const noexcept { return x; }
    constexpr int getY() const noexcept { return y; }
    constexpr int getWidth() const noexcept { return w; }
    constexpr int getHeight() const noexcept { return h; }
    constexpr int getRight() const noexcept { return x + w; }
    constexpr int getBottom() const noexcept { return y + h; }
    juce::Point<int> getPosition() const noexcept { return {x,y}; }
    juce::Point<int> getBottomRight() const noexcept { return {getRight(),getBottom()}; }
    operator juce::Rectangle<int>() const noexcept { return {x,y,w,h}; }
    juce::Rectangle<int> withZeroOrigin() const noexcept { return {0,0,w,h}; }
    juce::Rectangle<int> translated(int dx, int dy) const noexcept { return {x+dx,y+dy,w,h}; }
    juce::Rectangle<int> withWidth(int width) const noexcept { return {x,y,width,h}; }
    juce::Rectangle<int> withY(int top) const noexcept { return {x,top,w,h}; }
};

struct Ezs041NamedRect {
    const char* id;
    Ezs041BaseRect rect;
};

inline constexpr std::array<Ezs041NamedRect, 28> ezs041ChromeRects{{
    {"titleBar", {0,0,1672,32}}, {"titleBrand", {42,0,200,32}},
    {"minimize", {1534,0,46,32}}, {"maximize", {1580,0,46,32}}, {"close", {1626,0,46,32}},
    {"topBar", {0,32,1672,78}}, {"echoBanner", {0,110,1672,0}},
    {"rail", {0,110,213,831}}, {"page", {213,110,1459,831}},
    {"pageTitle", {226,110,1432,62}}, {"rack", {226,185,1432,370}},
    {"lowerBar", {226,568,1432,116}}, {"tabs", {226,568,452,42}},
    {"tabPanel", {226,610,1432,175}}, {"mascot", {1622,919,36,20}},
    {"frame", {0,0,1672,941}}, {"titleGlyph", {10,5,22,22}},
    {"contentInsets", {13,0,14,22}}, {"scrollThickness", {0,0,10,10}},
    {"compactBreakpoint", {0,0,1020,118}}, {"scaleLimits", {80,125,0,0}},
    {"documentExtent", {0,0,1459,809}}, {"pageTitle.icon", {242,124,34,34}},
    {"pageTitle.heading", {290,117,480,48}}, {"pageTitle.rule", {226,169,1432,2}},
    {"titleButton.glyph", {0,0,14,14}},
    {"tabs.0", {226,568,230,42}}, {"tabs.1", {456,568,222,42}}
}};

inline int ezs041Px(double units, double scale) noexcept {
    return static_cast<int>(std::round(units * scale));
}

inline juce::Rectangle<int> ezs041ScaleRect(juce::Rectangle<int> r, double scale,
                                            juce::Point<int> origin = {}) noexcept {
    const auto x = ezs041Px(r.getX(), scale);
    const auto y = ezs041Px(r.getY(), scale);
    return {x - ezs041Px(origin.x, scale), y - ezs041Px(origin.y, scale),
            ezs041Px(r.getRight(), scale) - x, ezs041Px(r.getBottom(), scale) - y};
}

struct Ezs041Layout {
    double scale;
    juce::Rectangle<int> frame;
    int echoHeightAtScaleOne;

    static Ezs041Layout fromFrame(juce::Rectangle<int> logicalFrame, int echoHeightAtScaleOne) noexcept {
        const auto reference = ezs041ChromeRects[15].rect;
        const auto limits = ezs041ChromeRects[20].rect;
        return {juce::jlimit(limits.getX() / 100.0, limits.getY() / 100.0,
                            juce::jmin(double(juce::jmax(1, logicalFrame.getWidth() - (logicalFrame.getWidth() < reference.getWidth() ? 16 : 0))) / reference.getWidth(),
                                       double(logicalFrame.getHeight()) / reference.getHeight())),
                logicalFrame, juce::jmax(0, echoHeightAtScaleOne)};
    }
    int px(double baseUnits) const noexcept { return ezs041Px(baseUnits, scale); }
    juce::Rectangle<int> bounds(Ezs041RectId id) const noexcept {
        juce::Rectangle<int> r = ezs041ChromeRects[static_cast<size_t>(id)].rect;
        const auto size = frame.withZeroOrigin();
        const auto reference = ezs041ChromeRects[15].rect;
        const auto compact = ezs041ChromeRects[19].rect;
        const int titleBottom = ezs041ChromeRects[0].rect.getBottom();
        const int topBottom = titleBottom + (size.getWidth() / scale < compact.getWidth()
                                             ? compact.getHeight() : ezs041ChromeRects[5].rect.getHeight());
        const int contentTop = px(topBottom) + px(echoHeightAtScaleOne);
        switch (id) {
            case Ezs041RectId::titleBar:
                return ezs041ScaleRect(r, scale).withWidth(size.getWidth());
            case Ezs041RectId::titleBrand:
                return ezs041ScaleRect(r, scale);
            case Ezs041RectId::minimize:
            case Ezs041RectId::maximize:
            case Ezs041RectId::close:
                return ezs041ScaleRect(r, scale, {reference.getRight(), 0}).translated(size.getWidth(), 0);
            case Ezs041RectId::topBar:
                return ezs041ScaleRect(r.withBottom(topBottom), scale).withWidth(size.getWidth());
            case Ezs041RectId::echoBanner:
                return {0, px(topBottom), size.getWidth(), px(echoHeightAtScaleOne)};
            case Ezs041RectId::rail:
            case Ezs041RectId::page: {
                const auto base = ezs041ScaleRect(r, scale);
                return {base.getX(), contentTop,
                        id == Ezs041RectId::rail ? base.getWidth() : juce::jmax(0, size.getWidth() - base.getX()),
                        juce::jmax(0, size.getHeight() - contentTop)};
            }
            case Ezs041RectId::mascot:
                return ezs041ScaleRect(r, scale, reference.getBottomRight())
                    .translated(size.getWidth(), size.getHeight());
            default:
                return ezs041ScaleRect(r, scale, ezs041ChromeRects[8].rect.getPosition());
        }
    }
    juce::Rectangle<int> pageBounds() const noexcept { return bounds(Ezs041RectId::page); }
    juce::Rectangle<int> topBarBounds() const noexcept { return bounds(Ezs041RectId::topBar); }
    juce::Rectangle<int> rackBounds() const noexcept { return bounds(Ezs041RectId::rack); }
    juce::Rectangle<int> lowerBarBounds() const noexcept { return bounds(Ezs041RectId::lowerBar); }
    juce::Rectangle<int> tabsBounds() const noexcept { return bounds(Ezs041RectId::tabs); }
    juce::Rectangle<int> documentViewportBounds() const noexcept {
        return pageBounds().withTrimmedBottom(px(ezs041ChromeRects[17].rect.getHeight()));
    }
    juce::Rectangle<int> documentBounds() const noexcept {
        return ezs041ScaleRect(ezs041ChromeRects[21].rect,scale);
    }
    int centeredDocumentX() const noexcept {
        return juce::jmax(0,(pageBounds().getWidth()-documentBounds().getWidth())/2);
    }
};

// Scroll the document just enough to reveal a newly focused descendant.
class Ezs041Viewport : public juce::Viewport, private juce::FocusChangeListener {
public:
    ~Ezs041Viewport() override {
        if (followFocus) juce::Desktop::getInstance().removeFocusChangeListener(this);
    }
    void enableEzs041Scrolling() {
        if (followFocus) return;
        followFocus = true;
        setWantsKeyboardFocus(false);
        getVerticalScrollBar().setWantsKeyboardFocus(false);
        getHorizontalScrollBar().setWantsKeyboardFocus(false);
        juce::Desktop::getInstance().addFocusChangeListener(this);
    }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        if (!followFocus) { juce::Viewport::mouseWheelMove(e,wheel); return; }
        const auto before = getViewPosition();
        useMouseWheelMoveIfNeeded(e,wheel);
        if (getViewPosition() == before) juce::Component::mouseWheelMove(e,wheel);
    }
private:
    void globalFocusChanged(juce::Component* focused) override {
        auto* document = getViewedComponent();
        if (focused == nullptr || document == nullptr || !document->isParentOf(focused)) return;
        const auto bounds = document->getLocalArea(focused,focused->getLocalBounds());
        const auto view = getViewArea();
        const auto reveal = [](int begin,int end,int offset,int visibleExtent) {
            if (end-begin >= visibleExtent || begin < offset) return begin;
            return juce::jmax(offset,end-visibleExtent);
        };
        setViewPosition(reveal(bounds.getX(),bounds.getRight(),view.getX(),view.getWidth()),
                        reveal(bounds.getY(),bounds.getBottom(),view.getY(),view.getHeight()));
    }
    bool followFocus = false;
};

} // namespace ez::ui
