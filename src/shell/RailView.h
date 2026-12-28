#pragma once
#include "ShellPalette.h"
#include "../EZStyle.h"
#include "../EZEdition.h"

// EZS-027: the left icon rail. It replaces the old text menu. It only reports which page was picked.
// Pages use the Console page numbers: 4 Mixer, 7 Themes and lighting, 8 Device settings, 3 Sound Enhancer, 9 App settings.
namespace ez::shell {
// Rail-local coordinates. Settings and the footer are anchored to the bottom.
inline constexpr std::array<ui::Ezs041NamedRect, 20> ezs041RailRects{{
    {"rail.brand",{72,28,128,38}}, {"rail.brandGlyph",{24,29,36,36}},
    {"rail.divider",{12,94,189,1}}, {"rail.mixer",{11,121,192,54}},
    {"rail.shell",{11,192,192,54}}, {"rail.themeLighting",{27,246,176,30}},
    {"rail.deviceSettings",{27,278,176,30}}, {"rail.enhancer",{11,263,192,54}},
    {"rail.settings",{11,744,192,56}}, {"rail.footer",{24,803,177,18}},
    {"rail.icon",{15,14,26,26}}, {"rail.label",{71,0,110,54}},
    {"rail.glowPath.0",{0,0,0,0}}, {"rail.glowPath.1",{185,0,0,0}},
    {"rail.glowPath.2",{212,27,0,0}}, {"rail.glowPath.3",{212,492,0,0}},
    {"rail.glowPath.4",{178,534,0,0}}, {"rail.glowPath.5",{178,672,0,0}},
    {"rail.glowPath.6",{212,710,0,0}}, {"rail.expanded",{0,64,0,0}}
}};

class Rail final : public juce::Component {
public:
    static constexpr int width = 90;
    enum Page { enhancer = 3, mixer = 4, themes = 7, deviceSettings = 8, appSettings = 9 };
    std::function<void(int page)> onPage;

    Rail() {
        setName("Main pages");
        setTitle("Main pages");
        add(mixerButton, Icon::mixer, "Mixer", mixer);
        // The equalizer page button. EZ_EQUALIZER in EZEdition.h is the one switch for it.
        // A build without the page does not add the button to the rail.
#if EZ_EQUALIZER
        add(enhancerButton, Icon::wave, "Sound Enhancer", enhancer);
#endif
        add(settingsButton, Icon::gear, "Settings", appSettings);
        mixerButton.setComponentID("public-mixer");
        enhancerButton.setComponentID("public-equalizer");
        mixerButton.onClick = [this] { showMixerTop(); };
        setPage(mixer);
    }
    void setTokens(const ui::Tokens& tokens) {
        ezs041Tokens = tokens;
        size_t i = 3;
        for (auto* b : {&mixerButton,&deviceButton,&themesButton,&deviceSettingsButton,&enhancerButton,&settingsButton}) {
            b->setTokens(tokens);
            if (b->getComponentID().isEmpty()) b->setComponentID(ezs041RailRects[i].id);
            b->setExplicitFocusOrder(int(i++) - 2);
            b->repaint();
        }
        themesButton.rename("Themes");
#if EZ_EQUALIZER
        enhancerButton.setExplicitFocusOrder(2);
        settingsButton.setExplicitFocusOrder(3);
#else
        settingsButton.setExplicitFocusOrder(2);
#endif
        resized();
        repaint();
    }
    void setLegacyTokens(const ui::Tokens& t) {
        for (auto* b : {&mixerButton,&deviceButton,&themesButton,&deviceSettingsButton,&enhancerButton,&settingsButton})
            b->setLegacyTokens(t);
    }
    void setVersion(const juce::String& v) { version = v; cachedChrome = {}; repaint(); }

    void setPage(int page) {
        current = page;
        const bool device = page == themes || page == deviceSettings;
        mixerButton.setToggleState(page == mixer || page == 5 || page == 6, juce::dontSendNotification);
        deviceButton.setToggleState(device, juce::dontSendNotification);
        themesButton.setToggleState(page == themes, juce::dontSendNotification);
        deviceSettingsButton.setToggleState(page == deviceSettings, juce::dontSendNotification);
        enhancerButton.setToggleState(page == enhancer, juce::dontSendNotification);
        settingsButton.setToggleState(page == appSettings, juce::dontSendNotification);
        themesButton.setVisible(device);
        deviceSettingsButton.setVisible(device);
        resized();
        repaint();
    }
    bool subIconsVisible() const { return themesButton.isVisible(); }
    // The device button shows the user's device name (State::deviceName). An empty name keeps the default.
    // The full name stays in the tooltip; the label under the icon is cut with "..." when two lines are not enough.
    void setDeviceName(const juce::String& name) {
        deviceButton.rename(name.trim().isEmpty() ? defaultDeviceName() : name.trim());
        deviceButton.fitLabel();
        repaint();
    }
    juce::String deviceLabel() const { return deviceButton.text; }
    static juce::String defaultDeviceName() { return {}; }
    // Empty string = every button shows a full name under its icon (2 lines at most, nothing cut, inside the rail).
    // Otherwise the first problem, in plain words. Used by `--mixer rack-check`.
    juce::String labelProblem() const {
        for (const auto* b : {&mixerButton, &deviceButton, &themesButton, &deviceSettingsButton, &enhancerButton, &settingsButton}) {
            if (!b->getParentComponent()) continue;   // a button that is not added (Public device and equalizer buttons)
            if (b->text.isEmpty()) return "a rail button has no visible text: " + b->getName();
            if (!b->labelFits()) return "rail text does not fit in two lines: " + b->text;
            if (!b->isVisible()) continue;
            const auto box = b->getBoundsInParent();
            if (box.getX() < 0 || box.getRight() > getWidth() || box.getBottom() > getHeight())
                return "rail button leaves the rail: " + b->text;
            for (const auto* o : {&mixerButton, &deviceButton, &themesButton, &deviceSettingsButton, &enhancerButton, &settingsButton})
                if (o != b && o->isVisible() && o->getBoundsInParent().intersects(box)) return "rail buttons overlap: " + b->text;
        }
        return {};
    }
    juce::Button& button(int page) {
        switch (page) {
            case mixer: return mixerButton;
            case themes: return themesButton;
            case deviceSettings: return deviceSettingsButton;
            case enhancer: return enhancerButton;
            default: return settingsButton;
        }
    }

    void paint(juce::Graphics& g) override {
        if (ezs041Tokens) {
            if (getLocalBounds().isEmpty()) return;
            if (!cachedChrome.isValid()) {
                cachedChrome = juce::Image(juce::Image::RGB,getWidth(),getHeight(),true);
                juce::Graphics imageGraphics(cachedChrome);
                paintChrome(imageGraphics,*ezs041Tokens);
            }
            g.drawImageAt(cachedChrome,0,0);
            return;
        }
        g.fillAll(pal::railFill());
        g.setColour(pal::edge());
        g.drawVerticalLine(getWidth() - 1, 0.f, float(getHeight()));
        mark(g, juce::Rectangle<float>(float(getWidth() - 40) * .5f, 16.f, 40.f, 40.f));
    }
    void resized() override {
        if (ezs041Tokens) {
            cachedChrome = {};
            size_t i = 3;
            for (auto* b : {&mixerButton,&deviceButton,&themesButton,&deviceSettingsButton,&enhancerButton,&settingsButton}) {
                juce::Rectangle<int> r = ezs041RailRects[i].rect;
                if (i == 7 && subIconsVisible()) r.translate(0,ezs041RailRects.back().rect.getY());
                if (i == 8) {
                    b->setBounds(railRect(r).translated(0,getHeight()-railBaseHeight()));
                } else {
                    b->setBounds(railRect(r));
                }
                b->fitLabel();
                ++i;
            }
            // No device button in Public: the equalizer takes the place below Mixer.
            enhancerButton.setBounds(railRect(ezs041RailRects[4].rect));
            enhancerButton.fitLabel();
            return;
        }
        constexpr int gap = 6, margin = 2;
        const int w = getWidth() - 2 * margin;
        int y = 72;
        for (auto* b : {&mixerButton, &deviceButton}) {
            if (!b->getParentComponent()) continue;   // Public has no device button
            b->setBounds(margin, y, w, b->height());
            y += b->height() + gap;
        }
        for (auto* b : {&themesButton, &deviceSettingsButton}) {
            if (!b->isVisible()) continue;
            b->setBounds(margin, y, w, b->height());
            y += b->height() + gap;
        }
        enhancerButton.setBounds(margin, y, w, enhancerButton.height());
        deviceButton.fitLabel();   // the width is known now: re-cut a long device name
        settingsButton.setBounds(margin, getHeight() - settingsButton.height() - 8, w, settingsButton.height());
    }

private:
    static juce::Component* findControl(juce::Component& parent, const juce::String& id) {
        for (auto* child : parent.getChildren()) {
            if (child->getComponentID() == id) return child;
            if (auto* match = findControl(*child, id)) return match;
        }
        return nullptr;
    }

    void showMixerTop() {
        if (onPage) onPage(mixer);
        auto* owner = getParentComponent();
        auto* level = owner == nullptr ? nullptr : findControl(*owner, "public-system-level");
        if (level == nullptr) return;
        if (auto* viewport = level->findParentComponentOfClass<juce::Viewport>()) viewport->setViewPosition(0, 0);
    }
    juce::Rectangle<int> railRect(juce::Rectangle<int> r) const {
        const auto origin = ui::ezs041ChromeRects[7].rect.getPosition();
        return ui::ezs041ScaleRect(r.translated(origin.x,origin.y),ezs041Tokens->scale,origin);
    }
    int railBaseHeight() const { return railRect(ui::ezs041ChromeRects[7].rect.withZeroOrigin()).getHeight(); }
    void paintChrome(juce::Graphics& g, const ui::Tokens& t) const {
        g.fillAll(t.panel);
        const auto width = ui::ezs041Px(1,t.scale);
        g.setColour(t.edge);
        g.fillRect(getLocalBounds().removeFromRight(width));
        const auto brand=railRect(ezs041RailRects[1].rect).toFloat();
        const auto plate=t.channel(ui::Channel::system).line;
        g.setColour(plate);
        g.fillPath(ui::cutPath(brand,8.f*t.scale));
        drawWave(g,brand.reduced(brand.getWidth()*.22f),ui::textOn(plate,t),2.5f*t.scale);
        g.setColour(plate);
        g.fillRect(railRect(ezs041RailRects[2].rect));
        ui::drawText(g,"EZ Sound",railRect(ezs041RailRects[0].rect).toFloat(),t.header(28),t.textMain);
        if (subIconsVisible() && version.isNotEmpty())
            ui::drawText(g,"EZ Sound v" + version + " | Talos",
                         railRect(ezs041RailRects[9].rect).translated(0,getHeight()-railBaseHeight()).toFloat(),
                         t.ui(12),t.textDim);
    }
    static void drawWave(juce::Graphics& g, juce::Rectangle<float> a, juce::Colour ink, float stroke) {
        g.setColour(ink);
        for (int i = 0; i < 5; ++i) {
            const float bar = a.getHeight() * (i == 2 ? 1.f : i % 2 ? .6f : .35f);
            const float cx = a.getX() + a.getWidth() * (.1f + .2f * float(i));
            g.drawLine(cx, a.getCentreY() - bar / 2, cx, a.getCentreY() + bar / 2, stroke);
        }
    }
    std::optional<ui::Tokens> ezs041Tokens;
    juce::String version;
    juce::Image cachedChrome;
    enum class Icon { mixer, device, pencil, gear, wave };
    struct RailButton final : ui::Stateful<juce::Button> {
        RailButton() : Stateful(juce::String()) {
            setClickingTogglesState(false);
            setToggleable(true);
            setWantsKeyboardFocus(true);
        }
        void setTokens(const ui::Tokens& t) override {
            themeTokens=t;
            Stateful::setTokens(t);
        }
        void setLegacyTokens(const ui::Tokens& t) { Stateful::setTokens(t); }
        Icon icon = Icon::mixer;
        std::optional<ui::Tokens> themeTokens;
        juce::String text;       // the name shown under the icon (the tooltip has the whole name)
        juce::String full;       // the whole name; `text` is `full`, cut with "..." only when it does not fit
        void rename(const juce::String& name) {
            full = text = name;
            setTooltip(name);
            setTitle(name);
            setName(name);
        }
        void fitLabel() {
            text = full;
            if (getWidth() <= 0) return;
            for (int keep = full.length() - 1; keep > 0 && !labelFits(); --keep)
                text = full.substring(0, keep).trimEnd() + juce::String(juce::CharPointer_UTF8("\xe2\x80\xa6"));
        }
        int circle = 62;         // icon circle diameter; the name sits below it
        static constexpr int labelHeight = 26;   // two lines of 11 px text
        int height() const { return circle + 2 + labelHeight; }
        juce::TextLayout layout() const {
            juce::AttributedString a;
            a.setJustification(juce::Justification::centredTop);
            a.setWordWrap(juce::AttributedString::byWord);
            a.append(text, juce::Font(11.f, juce::Font::bold), pal::text());
            juce::TextLayout l;
            l.createLayout(a, float(getWidth()));
            return l;
        }
        bool labelFits() const {
            if (themeTokens)
                return themeTokens->ui(17).getStringWidth(text) <= shellLabel().getWidth();
            const auto l = layout();
            if (l.getNumLines() > 2 || l.getHeight() > float(labelHeight)) return false;
            for (int i = 0; i < l.getNumLines(); ++i)
                if (l.getLine(i).getLineBounds().getWidth() > float(getWidth())) return false;
            return true;
        }
        void paintButton(juce::Graphics& g, bool over, bool down) override {
            if (themeTokens) {
                const auto& t = *themeTokens;
                const auto r = getLocalBounds().toFloat();
                const bool active = getToggleState();
                // The selected entry: a cut-corner plate, an outline and a bar at its left edge.
                const auto& outline = t.channel(ui::Channel::browser);
                const auto fill = ui::ezs041ControlFill(t,active ? outline.face : t.panel,
                                                       outline.line,isEnabled(),fade(),down);
                const float cut = 6.f*t.scale;
                const auto accent = t.channel(ui::Channel::system).line;
                if (active) {
                    ui::paintCutPanel(g,r,cut,fill,outline.line,1.5f*t.scale);
                    g.setColour(accent);
                    g.fillRect(r.reduced(3.f*t.scale,7.f*t.scale).withWidth(4.f*t.scale));
                } else {
                    g.setColour(fill);
                    g.fillPath(ui::cutPath(r,cut));
                }
                if (hasKeyboardFocus(true)) ui::paintFocusFrame(g,r,cut,t);
                const auto ink = isEnabled() ? ui::textOn(fill,t) : t.textDisabled;
                auto glyph = ui::ezs041ScaleRect(ezs041RailRects[10].rect,t.scale).toFloat();
                if (nested()) glyph = glyph.withSizeKeepingCentre(t.px(20),t.px(20));
                if (nested()) glyph = glyph.withCentre({glyph.getCentreX(),r.getCentreY()});
                drawGlyph(g,glyph,active && isEnabled() && ui::contrastRatio(accent,fill) >= 3.0 ? accent : ink);
                g.setColour(ink); g.setFont(t.ui(17));
                g.drawFittedText(text,shellLabel(),juce::Justification::centredLeft,nested()?1:2,1.f);
                return;
            }
            layout().draw(g, juce::Rectangle<float>(0.f, float(circle + 2), float(getWidth()), float(labelHeight)));
            const auto r = juce::Rectangle<float>(float(circle), float(circle)).withCentre({ float(getWidth()) * .5f, float(circle) * .5f }).reduced(2.f);
            const bool active = getToggleState();
            g.setColour(active ? pal::teal() : down ? pal::edge() : over ? tokens.railPlate.brighter(.15f) : tokens.railPlate);
            g.fillEllipse(r);
            if (hasKeyboardFocus(true)) { g.setColour(juce::Colours::white); g.drawEllipse(r.reduced(1.f), 2.f); }
            const auto ink = active ? pal::railFill() : pal::teal();
            drawGlyph(g, r.reduced(r.getWidth() * .26f), ink);
        }
        bool nested() const { return circle == 54; }
        juce::Rectangle<int> shellLabel() const {
            if (nested()) return getLocalBounds().withTrimmedLeft(themeTokens->px(48)).withTrimmedRight(themeTokens->px(11));
            auto r = ui::ezs041ScaleRect(ezs041RailRects[11].rect,themeTokens->scale);
            // EZS-015 D3: the label stopped at a fixed 110 px, so "the mixer" was cut. It may use the
            // rest of the button, and only when the whole name still does not fit it moves left toward the icon.
            r = r.withHeight(getHeight()).withRight(getWidth() - themeTokens->px(4));
            const int need = themeTokens->ui(17).getStringWidth(full) + 2;
            const int minLeft = ui::ezs041ScaleRect(ezs041RailRects[10].rect,themeTokens->scale).getRight() + themeTokens->px(10);
            if (r.getWidth() < need) r.setLeft(juce::jmax(minLeft, r.getRight() - need));
            return r;
        }
        void drawGlyph(juce::Graphics& g, juce::Rectangle<float> a, juce::Colour ink) const {
            g.setColour(ink);
            const float x = a.getX(), y = a.getY(), w = a.getWidth(), h = a.getHeight();
            const float stroke = themeTokens ? 2.f*themeTokens->scale : 2.f;
            switch (icon) {
                case Icon::mixer:
                    for (int i = 0; i < 3; ++i) {
                        const float cx = x + w * (.18f + .32f * float(i));
                        g.drawLine(cx, y, cx, y + h, stroke);
                        g.fillRoundedRectangle(cx - 4.f, y + h * (i == 1 ? .22f : i == 0 ? .5f : .38f), 8.f, 5.f, 1.5f);
                    }
                    break;
                case Icon::device:
                    g.drawRoundedRectangle(x, y + h * .2f, w, h * .6f, 3.f, stroke);
                    for (int i = 0; i < 4; ++i) g.fillEllipse(x + w * (.16f + .22f * float(i)), y + h * .58f, 3.5f, 3.5f);
                    break;
                case Icon::pencil: {
                    juce::Path p;
                    p.startNewSubPath(x + w * .15f, y + h * .85f);
                    p.lineTo(x + w * .2f, y + h * .6f);
                    p.lineTo(x + w * .72f, y + h * .08f);
                    p.lineTo(x + w * .92f, y + h * .28f);
                    p.lineTo(x + w * .4f, y + h * .8f);
                    p.closeSubPath();
                    g.strokePath(p, juce::PathStrokeType(stroke));
                    g.drawLine(x + w * .6f, y + h * .2f, x + w * .8f, y + h * .4f, stroke);
                    break;
                }
                case Icon::gear: {
                    juce::Path p;
                    p.addStar(a.getCentre(), 8, w * .36f, w * .5f, 0.f);
                    if (themeTokens) {
                        g.strokePath(p,juce::PathStrokeType(stroke));
                        g.drawEllipse(a.reduced(w*.32f),stroke);
                        break;
                    }
                    g.fillPath(p);
                    g.setColour(getToggleState() ? pal::teal() : pal::card());
                    g.fillEllipse(a.getCentre().x - w * .16f, a.getCentre().y - w * .16f, w * .32f, w * .32f);
                    break;
                }
                case Icon::wave:
                    drawWave(g, a, ink, themeTokens ? stroke : 3.f);
                    break;
            }
        }
    };
    void add(RailButton& b, Icon icon, const juce::String& tip, int page) {
        b.icon = icon;
        b.rename(tip);
        b.onClick = [this, page] { if (onPage) onPage(page); };
        addAndMakeVisible(b);
    }
    // Smaller icon circle for the two sub icons under "the mixer".
    void shrink(RailButton& b) { b.circle = 54; }
    RailButton mixerButton, deviceButton, themesButton, deviceSettingsButton, enhancerButton, settingsButton;
    juce::TooltipWindow tooltips{nullptr, 450};
    int current = mixer;
};
}
