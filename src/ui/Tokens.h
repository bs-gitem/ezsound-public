// SPDX-License-Identifier: AGPL-3.0-or-later
// EZ Sound UI library (EZS-029 lane C). Every colour, size, radius, font role and motion time lives here.
#pragma once
#include <array>
#include <cmath>
#include <vector>
#include <juce_gui_basics/juce_gui_basics.h>

namespace ez::ui {

/*  HOW THE APP FILLS Tokens FROM ez::Theme (src/EZTheme.h) LATER (do not include that file here):
      tokens.window  = Colour(theme().background);   tokens.rail   = Colour(theme().sidebar);
      tokens.panel   = Colour(theme().surface);      tokens.well   = Colour(theme().input);
      tokens.edge    = Colour(theme().outline);      tokens.teal   = Colour(theme().personal);
      tokens.radius  = theme().radius;               tokens.reducedMotion = <OS reduce-motion flag>;
    Anything that ez::Theme does not carry keeps the Tokens::reference() value. Components never read ez::Theme. */
// Style fields (EZS-030). A theme changes more than colours: these fields pick how things are DRAWN.
// Only Draw.h reads them. A component never branches on them (add a helper to Draw.h instead).
enum class PanelTrim { none, circuit, brushed, tally };
enum class Surface { flat, glass, neumorphic, metal, pixel, drafting, wood, alloy, paper, powder };
enum class MeterStyle { segmented, solidGlow, smooth, vuNeedle, blocks, trace, leafPips, tallyLamps, wedges, runway };
enum class CapStyle { bar, glowBar, puck, knurled, block, crosshair, pebble, paddle, foldTab, guarded };
enum class ReadoutStyle { plain, mono, sevenSegment, pixel, stencil, sapBadge, splitCounter, ticket, industrial };
enum class HeaderFont { barlow, condensed, condensedCaps, pixel, mono, humanist, switcher, editorial, industrial };
// The theme's material (EZS-082): one per theme. Draw.h draws the page art and the strip surface from it.
enum class BackdropPattern { circuits, pixelTiles, verticalBrush, iceFacets, draftingGraph, tallyGrid, growthRings,
                             hazardChevrons, perforations, orthogonalBuses, isobars, horizontalBrush, foldSeams };
// The five session channels, in strip position order.
enum class Channel { system, browser, music, game, chat };
struct ChannelColours {
    juce::Colour line;    // meters, tracks, edges: 3:1 on panel, well, face and channel well
    juce::Colour text;    // coloured text: 4.5:1 on panel, face, header and channel well
    juce::Colour face;    // tinted strip or card surface: textMain and textDim stay 4.5:1
    juce::Colour header;  // tinted strip header: textMain stays 4.5:1
    juce::Colour well;    // tinted meter well
};

// ---- Contrast (WCAG 2.x relative luminance) -------------------------------------------------
inline double relLuminance(juce::Colour c) {
    auto ch = [](float v) { return v <= 0.03928f ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * ch(c.getFloatRed()) + 0.7152 * ch(c.getFloatGreen()) + 0.0722 * ch(c.getFloatBlue());
}
inline double contrastRatio(juce::Colour a, juce::Colour b) {
    auto l1 = relLuminance(a), l2 = relLuminance(b);
    if (l1 < l2) std::swap(l1, l2);
    return (l1 + 0.05) / (l2 + 0.05);
}

struct Tokens {
    // Theme identity. `family` groups colour variants of one design (light/dark); the pair rule compares families.
    juce::String id = "classic", family = "classic", label = "Classic";
    Surface surface = Surface::flat;
    PanelTrim panelTrim = PanelTrim::none;
    MeterStyle meterStyle = MeterStyle::segmented;
    CapStyle capStyle = CapStyle::bar;
    ReadoutStyle readoutStyle = ReadoutStyle::plain;
    HeaderFont headerFont = HeaderFont::barlow;
    BackdropPattern pattern = BackdropPattern::perforations;
    std::array<ChannelColours, 5> channels;                 // indexed by Channel
    std::array<juce::Colour, 5> analyzer;                   // analyzer gradient stops, evenly spaced, low to high
    const ChannelColours& channel(Channel c) const { return channels[(size_t) c]; }
    juce::ColourGradient analyzerGradient(juce::Point<float> from, juce::Point<float> to) const {
        juce::ColourGradient g(analyzer.front(), from, analyzer.back(), to, false);
        for (size_t i = 1; i + 1 < analyzer.size(); ++i) g.addColour(double(i) / double(analyzer.size() - 1), analyzer[i]);
        return g;
    }
    juce::Colour audience, audienceText, capLine, glow;  // stream-hears colour, blue/violet device text, cap marker, glow
    // Font families by NAME (installed system faces). An empty name means the bundled Barlow/JetBrains faces. Only cyberpunk sets them.
    juce::String headingFace, controlFace, numericFace;
    juce::Colour accent, readoutFill, readoutText;       // trim / lit lamp colour; counter box fill and digits (EZS-030 looks)
    bool capOutlined = false;                            // cap is drawn with an edge line, so the edge (not the fill) must reach 3:1
    // Surfaces. Values were sampled from the reference layout
    // by gallery/sample_colours.py (see RETURN-EZS-029-C.md).
    juce::Colour window, rail, panel, raised, well;
    // Text and edges
    juce::Colour textMain, textDim, textDisabled, edge;
    juce::Colour selectedRowFill, selectedRowText, gainButtonFill, gainButtonText, railPlate;
    static constexpr juce::uint32 listeningError = 0xffb3263e, listeningStart = 0xff1b8c83,
                                 listeningStop = 0xff5b3fa0, contrastDark = 0xff0e0e11;
    // Accents
    juce::Colour teal, tealDeep, red, green, capFill, focus;
    // Channel bar colours: green, yellow, cyan, magenta
    juce::Colour bar[4];
    // Meter colours
    juce::Colour meterOff, meterLow, meterHigh, meterClip;
    // Sizes (pixels at scale 1)
    float radiusSmall = 3.f, radius = 6.f, radiusLarge = 10.f, focusWidth = 2.f, strokeThin = 1.f;
    int railButton = 70, stripWidth = 157, stripHeight = 500, stripPitch = 172, faderWidth = 52,
        faderHeight = 252, capWidth = 32, capHeight = 9, rowHeight = 22, sendButton = 40,
        barThickness = 3, tabHeight = 36, iconSize = 20;
    // Font sizes (height in pixels)
    float fontBody = 15.f, fontSmall = 13.f, fontHeader = 20.f, fontTitle = 17.f, fontMono = 13.f, fontStrip = 21.f;  // sizes as in reference picture 01
    // Motion
    int motionMs = 120;       // hover, selection. Mute feedback ignores this and is instant.
    bool reducedMotion = false;
    float scale = 1.f;

    // Stable settings identities. Picker positions are presentation only.
    struct ThemeChoice { const char* id; const char* name; };
    inline static constexpr std::array<ThemeChoice,13> catalog{{
        {"neon-circuit","Neon Circuit"}, {"analog-night","Analog Night"}, {"arctic-dark","Arctic Dark"},
        {"retro-arcade","Retro Arcade"}, {"classic","Classic"}, {"arctic-light","Arctic Light"},
        {"analog-day","Analog Day"}, {"blueprint","Blueprint"}, {"forest-floor","Forest Floor"},
        {"broadcast","Broadcast"}, {"paper-fold","Paper Fold"}, {"signal-yellow","Signal Yellow"},
        {"cyberpunk","Cyberpunk"}
    }};
    static const juce::StringArray& themeIds() {
        static const auto ids=[] {
            juce::StringArray result;
            for (const auto& choice : catalog) result.add(choice.id);
            return result;
        }();
        return ids;
    }
    inline static constexpr std::array<size_t, catalog.size()> pickerOrder{{12,3,1,5,7,9,8,11,4,0,2,6,10}};
    static const juce::StringArray& pickerIds() {
        static const auto ids=[] {
            juce::StringArray result;
            for (const auto index : pickerOrder) result.add(catalog[index].id);
            return result;
        }();
        return ids;
    }
    static Tokens forTheme(const juce::String& themeId);  // defined below
    static Tokens shell() { return forTheme("classic"); }

    // These tokens with the person's own colours; an empty colour keeps the theme's. Every colour derived from
    // them is built again. With no own colour the result is equal to these tokens.
    Tokens withOwnColours(juce::Colour ownWindow, juce::Colour ownRail, juce::Colour ownPanel, juce::Colour ownWell,
                          juce::Colour main, juce::Colour second) const {
        Tokens t = *this;
        const auto own = [](juce::Colour c) { return !c.isTransparent(); };
        // `field` takes `to` when the theme gave it the same colour as `was`.
        const auto follow = [&](juce::Colour& field, juce::Colour was, juce::Colour to) { if (own(to) && field == was) field = to; };
        if (own(ownWindow)) t.window = ownWindow;
        if (own(ownRail)) t.rail = ownRail;
        if (own(ownPanel)) { t.panel = ownPanel; t.raised = ownPanel.interpolatedWith(textMain, .08f); }
        if (own(ownWell)) { t.well = ownWell; follow(t.readoutFill, well, ownWell); }
        if (own(ownWindow) || own(ownWell)) t.meterOff = t.well.interpolatedWith(t.window, .5f);
        for (auto* field : { &t.accent, &t.capFill, &t.focus, &t.meterLow, &t.green, &t.bar[0], &t.bar[1], &t.bar[2], &t.bar[3] })
            follow(*field, teal, main);
        for (auto* field : { &t.meterHigh, &t.bar[0], &t.bar[1], &t.bar[2], &t.bar[3] }) follow(*field, audience, second);
        if (own(main)) t.teal = t.glow = main;
        if (own(second)) t.audience = t.audienceText = second;
        if (own(main) || own(ownPanel)) t.tealDeep = t.teal.interpolatedWith(t.panel, .6f);
        t.channelSource[0] = t.teal;
        t.channelSource[1] = t.audience;
        if (!accentHues) t.channelSource[4] = t.green;
        else if (own(main)) { t.channelSource[2] = t.hueOfTeal(.12f); t.channelSource[4] = t.hueOfTeal(.40f); }
        t.finish();
        return t;
    }
    // Every colour of these tokens. colourKey() and the checks read this one list.
    std::vector<juce::uint32> allColours() const {
        std::vector<juce::uint32> out;
        for (const auto c : { window, rail, panel, raised, well, textMain, textDim, textDisabled, edge, selectedRowFill,
                              selectedRowText, gainButtonFill, gainButtonText, railPlate, teal, tealDeep, red, green, capFill,
                              focus, capLine, glow, audience, audienceText, accent, readoutFill, readoutText, meterOff,
                              meterLow, meterHigh, meterClip, bar[0], bar[1], bar[2], bar[3] })
            out.push_back(c.getARGB());
        for (const auto& c : channels)
            for (const auto colour : { c.line, c.text, c.face, c.header, c.well }) out.push_back(colour.getARGB());
        for (const auto c : analyzer) out.push_back(c.getARGB());
        return out;
    }
    // Part of the key of every cached picture: it changes when a colour changes inside the same theme.
    juce::String colourKey() const {
        juce::uint64 hash = 14695981039346656037ull;
        for (const auto value : allColours()) hash = (hash ^ value) * 1099511628211ull;
        return juce::String::toHexString((juce::int64) hash);
    }

    // The six style fields the "very different" rule compares (surface, shape, meter, cap, fonts, readout).
    std::array<juce::String, 6> styleFields() const {
        return { juce::String((int) surface), juce::String(radius), juce::String((int) meterStyle),
                 juce::String((int) capStyle), juce::String((int) headerFont), juce::String((int) readoutStyle) };
    }
    static int styleDifferences(const Tokens& a, const Tokens& b) {
        const auto x = a.styleFields(), y = b.styleFields();
        int n = 0;
        for (size_t i = 0; i < x.size(); ++i) n += x[i] != y[i] ? 1 : 0;
        return n;
    }
    // Caps for themes whose headers are engraved capitals.
    juce::String caps(const juce::String& s) const {
        const bool up = headerFont == HeaderFont::condensedCaps || headerFont == HeaderFont::switcher || headerFont == HeaderFont::industrial
                     || headerFont == HeaderFont::mono;
        return up ? s.toUpperCase() : s;
    }

    int px(float v) const { return juce::roundToInt(v * scale); }

    // ---- Fonts: Barlow (interface), Barlow Condensed SemiBold (headers), JetBrains Mono (numbers).
    // Loaded once from <assetRoot>/fonts. A missing file falls back to the default sans face.
    struct Faces { juce::Typeface::Ptr ui, uiBold, header, mono, pixel, medium, condBold, condMedium; bool uiLoaded = false, headerLoaded = false, monoLoaded = false, pixelLoaded = false; };
    static Faces& faces() { static Faces f; return f; }
    static juce::Typeface::Ptr loadFace(const juce::File& f) {
        juce::MemoryBlock mb;
        if (!f.existsAsFile() || !f.loadFileAsData(mb)) return nullptr;
        return juce::Typeface::createSystemTypefaceFor(mb.getData(), mb.getSize());
    }
    static void loadFonts(const juce::File& fontDir, const juce::File& fallbackDir = {}) {
        auto& f = faces();
        auto first = [&](std::initializer_list<const char*> names) {
            for (auto* n : names) for (auto d : { fontDir, fallbackDir })
                if (d != juce::File()) if (auto p = loadFace(d.getChildFile(n))) return p;
            return juce::Typeface::Ptr();
        };
        f.ui = first({ "Barlow-Regular.ttf" });
        f.header = first({ "BarlowCondensed-SemiBold.ttf" });
        f.uiBold = first({ "Barlow-SemiBold.ttf" });
        f.pixel = first({ "PressStart2P-Regular.ttf" });
        f.pixelLoaded = f.pixel != nullptr;
        f.medium = first({ "Barlow-Medium.ttf" });
        f.condBold = first({ "BarlowCondensed-Bold.ttf" });
        f.condMedium = first({ "BarlowCondensed-Medium.ttf" });
        f.mono = first({ "JetBrainsMono-Regular.ttf", "JetBrainsMono[wght].ttf" });
        f.uiLoaded = f.ui != nullptr; f.headerLoaded = f.header != nullptr; f.monoLoaded = f.mono != nullptr;
        if (!f.mono) f.mono = f.ui;  // ticket rule: Barlow if JetBrains Mono is not there yet
        if (!f.pixel) f.pixel = f.mono;  // ticket rule: JetBrains Mono if the pixel font is missing
        if (!f.uiBold) f.uiBold = f.ui;
        if (!f.medium) f.medium = f.ui;
        if (!f.header) f.header = f.uiBold;
        if (!f.condBold) f.condBold = f.header;
        if (!f.condMedium) f.condMedium = f.header;
    }
    juce::Font ui(float h) const { return controlFace.isNotEmpty() ? named(controlFace, h) : make(faces().ui, h); }
    juce::Font bold(float h) const { return make(faces().uiBold, h); }  // real semi-bold face (not synthetic)
    // Header face follows the theme: Barlow, Barlow Condensed (caps for engraved themes) or the pixel face.
    juce::Font header(float h) const {
        if (headingFace.isNotEmpty()) return named(headingFace, h);
        switch (headerFont) {
            case HeaderFont::barlow: return make(faces().uiBold, h);
            case HeaderFont::pixel: return faces().monoLoaded ? make(faces().mono, h) : named("Consolas", h);
            case HeaderFont::mono: return make(faces().mono, h);
            case HeaderFont::humanist: return make(faces().medium, h);
            case HeaderFont::editorial: return make(faces().ui, h);
            case HeaderFont::switcher: return make(faces().condBold, h);
            case HeaderFont::industrial: return make(faces().condMedium, h);
            default: return make(faces().header, h);
        }
    }
    juce::Font mono(float h) const { return numericFace.isNotEmpty() ? named(numericFace, h) : make(faces().mono, h); }
    juce::Font pixel(float h) const { return faces().monoLoaded ? make(faces().mono, h) : named("Consolas", h); }
private:
    std::array<juce::Colour, 5> channelSource;  // the colour each channel is built from, indexed by Channel
    bool accentHues = false;                    // music and chat take their hue from the teal
    juce::Colour hueOfTeal(float hue) const {
        return juce::Colour::fromHSV(hue, juce::jmax(.55f, teal.getSaturation()), juce::jmax(.45f, teal.getBrightness()), 1.f);
    }
    // The last step for a theme and for own colours: everything that follows from the surfaces and accents.
    void finish() {
        buildChannels();
        for (auto* meter : { &meterLow, &meterHigh, &meterClip })  // two light looks sat just under 3:1
            *meter = legible(*meter, 3.0, [&](juce::Colour) { return std::array<juce::Colour, 1>{ well }; });
        selectedRowFill = panel.interpolatedWith(teal, .16f);
        gainButtonFill = tint(panel, teal, .28f, textMain);  // a theme keeps .28; a light own accent gets less
        selectedRowText = gainButtonText = textMain;
        railPlate = id == "cyberpunk" ? raised : panel;
    }
    // Mixes `colour` toward textMain until it reaches `ratio` on every surface that surfaces(colour) returns.
    template <class Surfaces>
    juce::Colour legible(juce::Colour colour, double ratio, Surfaces surfaces) const {
        for (int step = 0; step <= 20; ++step) {
            const auto candidate = colour.interpolatedWith(textMain, float(step) / 20.f);
            bool ok = true;
            for (const auto back : surfaces(candidate)) ok = ok && contrastRatio(candidate, back) >= ratio;
            if (ok) return candidate;
        }
        return textMain;
    }
    // A surface with a share of the accent. The share shrinks until the text on it stays readable.
    juce::Colour tint(juce::Colour base, juce::Colour accent, float amount, juce::Colour ink) const {
        for (; amount > .01f; amount -= .02f) {
            const auto result = base.interpolatedWith(accent, amount);
            if (contrastRatio(textMain, result) >= 4.5 && contrastRatio(ink, result) >= 4.5) return result;
        }
        return base;
    }
    void buildChannels() {
        for (size_t i = 0; i < channelSource.size(); ++i) {
            auto& c = channels[i];
            c.line = legible(channelSource[i], 3.0, [&](juce::Colour x) {
                return std::array<juce::Colour, 4>{ panel, well, tint(panel, x, .16f, textDim), tint(well, x, .08f, textDim) }; });
            c.face = tint(panel, c.line, .16f, textDim);
            c.header = tint(raised, c.line, .30f, textMain);
            c.well = tint(well, c.line, .08f, textDim);
            c.text = legible(c.line, 4.5, [&](juce::Colour) {
                return std::array<juce::Colour, 4>{ panel, c.face, c.header, c.well }; });
        }
        using C = Channel;
        analyzer = { channel(C::chat).line, channel(C::system).line, channel(C::browser).line,
                     channel(C::game).line, channel(C::music).line };
    }
    juce::Font named(const juce::String& family, float h) const { return juce::Font(family, h * scale, juce::Font::plain); }
    juce::Font make(const juce::Typeface::Ptr& p, float h) const {
        return p != nullptr ? juce::Font(p).withHeight(h * scale) : juce::Font(h * scale);
    }
};

// ---- The 5 EZS-030 looks. ONE table drives them: the ten colours are copied from ezs030-art-stage/desktop/themes.json
// (colors block). Every other token is derived from those ten, so no colour is invented. Style fields come from "style".
struct ArtLook {
    const char* id; const char* family; const char* label; float radius;
    Surface surface; MeterStyle meter; CapStyle cap; ReadoutStyle readout; HeaderFont font;
    juce::uint32 window, panel, well, text, secondary, border, personal, audience, mute, cap_;
    juce::uint32 accent, readoutFill, readoutText;  // 0 = derive
};
inline const std::vector<ArtLook>& artLooks() {
    static const std::vector<ArtLook> v{
        { "blueprint", "blueprint", "Blueprint", 0.f, Surface::drafting, MeterStyle::trace, CapStyle::crosshair, ReadoutStyle::stencil, HeaderFont::mono,
          0x0B2780, 0x102D90, 0x071E6A, 0xF5FCFF, 0xBFD7FF, 0x8DBBFF, 0xD9F4FF, 0xA4E5F6, 0xFFD3D1, 0x163DA5, 0, 0, 0 },
        { "forest-floor", "forest-floor", "Forest Floor", 23.f, Surface::wood, MeterStyle::leafPips, CapStyle::pebble, ReadoutStyle::sapBadge, HeaderFont::humanist,
          0x101D16, 0x20352A, 0x14271E, 0xF5EFDB, 0xC8CEB0, 0x9EAD89, 0xE8B970, 0xBDD590, 0xFFB5A6, 0xB2C288, 0, 0, 0 },
        { "broadcast", "broadcast", "Broadcast", 2.f, Surface::alloy, MeterStyle::tallyLamps, CapStyle::paddle, ReadoutStyle::splitCounter, HeaderFont::switcher,
          0x18191E, 0x26272C, 0x121318, 0xFEFCF8, 0xC6C8CD, 0x898D98, 0xFFD4C5, 0xC9D8F1, 0xFFB3A1, 0xDEDFE4, 0xFC553F, 0x15151A, 0xFFF5D6 },
        { "paper-fold", "paper-fold", "Paper Fold", 0.f, Surface::paper, MeterStyle::wedges, CapStyle::foldTab, ReadoutStyle::ticket, HeaderFont::editorial,
          0xEFE6D8, 0xFFF8EA, 0xEBE0CF, 0x322442, 0x594A66, 0x756281, 0x5B3288, 0x96395F, 0xA4363A, 0xB995D5, 0, 0, 0 },
        { "signal-yellow", "signal-yellow", "Signal Yellow", 0.f, Surface::powder, MeterStyle::runway, CapStyle::guarded, ReadoutStyle::industrial, HeaderFont::industrial,
          0xFFD837, 0xFFE46A, 0xE1B725, 0x231F16, 0x4C3A16, 0x5E4612, 0x503300, 0x632846, 0x852133, 0x29271F, 0, 0x2C260C, 0xFFF5D6 },
    };
    return v;
}

// ---- The 7 original themes. Colours for neon-circuit, analog-night, arctic-dark, retro-arcade start from
// assets/device-screen/existing/Theme tokens.json. Light themes use dark text and light wells so that
// text and edges keep the same 4.5:1 / 3:1 contrast as the dark ones (checked by Gallery.exe --check).
inline Tokens Tokens::forTheme(const juce::String& themeId) {
    Tokens t;
    auto C = [](juce::uint32 v) { return juce::Colour(0xff000000u | v); };
    auto common = [&](const char* id, const char* family, const char* label, float radius) {
        t.id = id; t.family = family; t.label = label;
        t.radius = radius; t.radiusSmall = juce::jmax(0.f, radius * 0.5f); t.radiusLarge = radius > 0.f ? radius + 4.f : 0.f;
        t.bar[0] = C(0x6cc16d); t.bar[1] = C(0xfdff00); t.bar[2] = C(0x00f9ff); t.bar[3] = C(0xb500ff);
    };
    // Channel colours come from the theme's own tokens: teal, audience, gold, red, green.
    auto finish = [&](juce::Colour music, juce::Colour chat) {
        t.channelSource = { t.teal, t.audience, music, t.red, chat };
        t.finish();
        return t;
    };
    for (auto& a : artLooks()) {
        if (themeId != a.id) continue;
        common(a.id, a.family, a.label, a.radius);
        t.surface = a.surface; t.meterStyle = a.meter; t.capStyle = a.cap; t.readoutStyle = a.readout; t.headerFont = a.font;
        const auto text = C(a.text), win = C(a.window), pan = C(a.panel), wel = C(a.well), pers = C(a.personal);
        t.window = win; t.panel = pan; t.well = wel;
        t.rail = win.interpolatedWith(wel, 0.5f); t.raised = pan.interpolatedWith(text, 0.08f);
        t.textMain = text; t.textDim = C(a.secondary); t.textDisabled = C(a.secondary).interpolatedWith(pan, 0.45f); t.edge = C(a.border);
        t.teal = pers; t.tealDeep = pers.interpolatedWith(pan, 0.6f); t.red = C(a.mute); t.green = pers; t.focus = pers;
        t.audience = C(a.audience); t.audienceText = t.audience;
        t.capFill = C(a.cap_); t.capLine = t.capFill.contrasting(1.f); t.capOutlined = true; t.glow = pers;
        t.accent = a.accent ? C(a.accent) : pers; t.readoutFill = a.readoutFill ? C(a.readoutFill) : wel; t.readoutText = a.readoutText ? C(a.readoutText) : text;
        t.meterOff = wel.interpolatedWith(win, 0.5f); t.meterLow = pers; t.meterHigh = t.audience; t.meterClip = t.red;
        t.bar[0] = pers; t.bar[1] = t.audience; t.bar[2] = t.red; t.bar[3] = t.textDim;
        if (t.id == "broadcast") t.panelTrim = PanelTrim::tally;
        t.pattern = t.id == "blueprint" ? BackdropPattern::draftingGraph : t.id == "forest-floor" ? BackdropPattern::growthRings
                  : t.id == "broadcast" ? BackdropPattern::tallyGrid : t.id == "paper-fold" ? BackdropPattern::foldSeams
                                                                                             : BackdropPattern::hazardChevrons;
        // These looks have no gold or green token: the teal keeps its strength and takes that hue.
        t.accentHues = true;
        return finish(t.hueOfTeal(.12f), t.hueOfTeal(.40f));
    }
    if (themeId == "neon-circuit") {
        common("neon-circuit", "neon", "Neon Circuit", 8.f);
        t.pattern = BackdropPattern::orthogonalBuses;
        t.panelTrim = PanelTrim::circuit;
        t.surface = Surface::glass; t.meterStyle = MeterStyle::solidGlow; t.capStyle = CapStyle::glowBar;
        t.headerFont = HeaderFont::condensed; t.readoutStyle = ReadoutStyle::mono;
        t.window = C(0x080d1a); t.rail = C(0x101528); t.panel = C(0x131d30); t.raised = C(0x22304a); t.well = C(0x0d1728);
        t.textMain = C(0xf1f5f9); t.textDim = C(0xb8c4d5); t.textDisabled = C(0x7889a3); t.edge = C(0x687c9e);
        t.teal = C(0x22d3ee); t.tealDeep = C(0x0e7490); t.red = C(0xfb7185); t.green = C(0x34d399);
        t.capFill = C(0x22d3ee); t.focus = C(0xf8fafc); t.audience = C(0xa855f7); t.audienceText = C(0xd5afff);
        t.capLine = C(0xe5fcff); t.glow = C(0x22d3ee);
        t.meterOff = C(0x0a1222); t.meterLow = C(0x22d3ee); t.meterHigh = C(0xa855f7); t.meterClip = C(0xfb7185);
        t.bar[0] = C(0x34d399); t.bar[1] = C(0xfbbf24); t.bar[2] = C(0x22d3ee); t.bar[3] = C(0xa855f7);
    } else if (themeId == "cyberpunk") {
        // EZS-040. Colours sampled from mockups-round2-2026-12-06/S01-v2-cyberpunk.png (see logs-lane/ezs040-stage/sample-output.txt).
        common("cyberpunk", "cyberpunk", "Cyberpunk", 4.f);
        t.pattern = BackdropPattern::circuits;
        t.surface = Surface::alloy; t.meterStyle = MeterStyle::segmented; t.capStyle = CapStyle::guarded;
        t.headerFont = HeaderFont::industrial; t.readoutStyle = ReadoutStyle::mono;
        t.headingFace = "Bahnschrift"; t.controlFace = "Segoe UI"; t.numericFace = "Bahnschrift";
        t.window = C(0x000018); t.rail = C(0x081020); t.panel = C(0x081018); t.raised = C(0x1a2438); t.well = C(0x0e1624);
        t.textMain = C(0xffffff); t.textDim = C(0xe1e7e5); t.textDisabled = C(0x8a93a8); t.edge = C(0xa877ee);
        t.teal = C(0x00d3e0); t.tealDeep = C(0x00606a); t.red = C(0xff4d8d); t.green = C(0x34d399);
        t.capFill = C(0x00d3e0); t.focus = C(0x00d0e0); t.audience = C(0xb347ed); t.audienceText = C(0xffffff);
        t.capLine = C(0xe5fcff); t.glow = C(0x8800e0);
        t.meterOff = C(0x0a1222); t.meterLow = C(0x00d3e0); t.meterHigh = C(0xb347ed); t.meterClip = C(0xff4d8d);
        t.bar[0] = C(0x34d399); t.bar[1] = C(0xfbbf24); t.bar[2] = C(0x00d3e0); t.bar[3] = C(0xb347ed);
    } else if (themeId == "arctic-light") {
        common("arctic-light", "arctic", "Arctic Light", 14.f);
        t.pattern = BackdropPattern::iceFacets;
        t.surface = Surface::neumorphic; t.meterStyle = MeterStyle::smooth; t.capStyle = CapStyle::puck;
        t.headerFont = HeaderFont::barlow; t.readoutStyle = ReadoutStyle::plain;
        t.window = C(0xe3e8ef); t.rail = C(0xd6dde7); t.panel = C(0xe3e8ef); t.raised = C(0xeef2f7); t.well = C(0xd3dae4);
        t.textMain = C(0x1f2a37); t.textDim = C(0x44505f); t.textDisabled = C(0x8895a5); t.edge = C(0x66758a);
        t.teal = C(0x0b6f7a); t.tealDeep = C(0x9fd8de); t.red = C(0xc0262f); t.green = C(0x155e2c);
        t.capFill = C(0x5f6e83); t.focus = C(0x1d4ed8); t.audience = C(0x5b4fd6); t.audienceText = C(0x4338b5);
        t.capLine = C(0xf4f6f9); t.glow = C(0xffffff);
        t.meterOff = C(0xc9d1dc); t.meterLow = C(0x0b8a96); t.meterHigh = C(0x8a6a00); t.meterClip = C(0xc0262f);
        t.bar[0] = C(0x2f9e44); t.bar[1] = C(0xc99700); t.bar[2] = C(0x0b8a96); t.bar[3] = C(0x8a3fd1);
    } else if (themeId == "arctic-dark") {
        common("arctic-dark", "arctic", "Arctic Dark", 17.f);
        t.pattern = BackdropPattern::isobars;
        t.surface = Surface::neumorphic; t.meterStyle = MeterStyle::smooth; t.capStyle = CapStyle::puck;
        t.headerFont = HeaderFont::humanist; t.readoutStyle = ReadoutStyle::mono;
        t.meterStyle = MeterStyle::solidGlow;
        t.window = C(0x1a2230); t.rail = C(0x141b27); t.panel = C(0x1f2a3a); t.raised = C(0x2a3649); t.well = C(0x151c28);
        t.textMain = C(0xe8eef6); t.textDim = C(0xa9b6c8); t.textDisabled = C(0x75849a); t.edge = C(0x7c8ca3);
        t.teal = C(0x67e8f9); t.tealDeep = C(0x0e7490); t.red = C(0xfb7185); t.green = C(0x34d399);
        t.capFill = C(0xd7e0ec); t.focus = C(0xf8fafc); t.audience = C(0x9fa8ff); t.audienceText = C(0xc4caff);
        t.capLine = C(0x5d6c82); t.glow = C(0x3a4a63);
        t.meterOff = C(0x111824); t.meterLow = C(0x67e8f9); t.meterHigh = C(0x9fa8ff); t.meterClip = C(0xfb7185);
        t.bar[0] = C(0x34d399); t.bar[1] = C(0xfbbf24); t.bar[2] = C(0x67e8f9); t.bar[3] = C(0x9fa8ff);
    } else if (themeId == "analog-day") {
        common("analog-day", "analog", "Analog Day", 3.f);
        t.pattern = BackdropPattern::horizontalBrush;
        t.surface = Surface::metal; t.meterStyle = MeterStyle::vuNeedle; t.capStyle = CapStyle::knurled;
        // The material never changes control geometry.
        t.headerFont = HeaderFont::condensedCaps; t.readoutStyle = ReadoutStyle::sevenSegment;
        t.window = C(0xd8d2c5); t.rail = C(0xbdb6a8); t.panel = C(0xe2ddd1); t.raised = C(0xeeeae0); t.well = C(0xc9c2b4);
        t.textMain = C(0x25221d); t.textDim = C(0x4a453d); t.textDisabled = C(0x8a8478); t.edge = C(0x6b645a);
        t.teal = C(0x08534f); t.tealDeep = C(0x9ccfc9); t.red = C(0xb3262e); t.green = C(0x1c5320);
        t.capFill = C(0x5a554d); t.focus = C(0x1d4ed8); t.audience = C(0x6a3fb0); t.audienceText = C(0x5a2f9e);
        t.capLine = C(0xf1ebe0); t.glow = C(0xffb347);
        t.meterOff = C(0xb4ad9f); t.meterLow = C(0x2c6a2e); t.meterHigh = C(0x9a6400); t.meterClip = C(0xb3262e);
        t.bar[0] = C(0x2f7d32); t.bar[1] = C(0xc99700); t.bar[2] = C(0x0b7a80); t.bar[3] = C(0x8a3fd1);
    } else if (themeId == "analog-night") {
        common("analog-night", "analog", "Analog Night", 5.f);
        t.pattern = BackdropPattern::verticalBrush;
        t.panelTrim = PanelTrim::brushed;
        t.surface = Surface::metal; t.meterStyle = MeterStyle::vuNeedle; t.capStyle = CapStyle::knurled;
        // The material never changes control geometry.
        t.headerFont = HeaderFont::condensed; t.readoutStyle = ReadoutStyle::splitCounter;
        t.meterStyle = MeterStyle::tallyLamps;
        t.window = C(0x161515); t.rail = C(0x1d1b19); t.panel = C(0x252322); t.raised = C(0x3a3632); t.well = C(0x191817);
        t.textMain = C(0xf1ebe0); t.textDim = C(0xbab2a5); t.textDisabled = C(0x8a8174); t.edge = C(0x887d70);
        t.teal = C(0x75d0c6); t.tealDeep = C(0x2f6f69); t.red = C(0xf4707b); t.green = C(0x8fd18a);
        t.capFill = C(0x6e6a63); t.focus = C(0xfff3d6); t.audience = C(0xc5a7ff); t.audienceText = C(0xdcc6ff);
        t.capLine = C(0xf1ebe0); t.glow = C(0xff8a3d);
        t.meterOff = C(0x1d1b19); t.meterLow = C(0xffb347); t.meterHigh = C(0xff7a3d); t.meterClip = C(0xf4707b);
        t.bar[0] = C(0x8fd18a); t.bar[1] = C(0xf0c040); t.bar[2] = C(0x75d0c6); t.bar[3] = C(0xc5a7ff);
    } else if (themeId == "retro-arcade") {
        common("retro-arcade", "retro", "Retro Arcade", 0.f);
        t.pattern = BackdropPattern::pixelTiles;
        t.surface = Surface::pixel; t.meterStyle = MeterStyle::blocks; t.capStyle = CapStyle::block;
        t.headerFont = HeaderFont::pixel; t.readoutStyle = ReadoutStyle::pixel;
        t.window = C(0x111322); t.rail = C(0x191a2d); t.panel = C(0x23243a); t.raised = C(0x34365a); t.well = C(0x141626);
        t.textMain = C(0xf1f5f9); t.textDim = C(0xb8c4d5); t.textDisabled = C(0x7a7fa0); t.edge = C(0x807eaa);
        t.teal = C(0x55d6be); t.tealDeep = C(0x2a7a6c); t.red = C(0xfb7185); t.green = C(0x34d399);
        t.capFill = C(0xf1f5f9); t.focus = C(0xfbbf24); t.audience = C(0xb689ff); t.audienceText = C(0xdfc0ff);
        t.capLine = C(0x111322); t.glow = C(0x55d6be);
        t.meterOff = C(0x1b1d33); t.meterLow = C(0x34d399); t.meterHigh = C(0xfbbf24); t.meterClip = C(0xfb7185);
        t.bar[0] = C(0x34d399); t.bar[1] = C(0xfbbf24); t.bar[2] = C(0x55d6be); t.bar[3] = C(0xb689ff);
        t.fontBody = 15.f; t.fontSmall = 13.f;
    } else {  // classic (default; values sampled from the reference picture 01 by gallery/sample_colours.py)
        common("classic", "classic", "Classic", 6.f);
        t.pattern = BackdropPattern::perforations;
        t.radiusSmall = 3.f; t.radiusLarge = 10.f;
        t.window = C(0x1e1d1f);   t.rail = C(0x0e0e11);
        t.panel = C(0x272629);    t.raised = C(0x3a383d);
        t.well = C(0x0e0e11);
        t.textMain = C(0xe4e0eb); t.textDim = C(0xa5a2a9);
        t.textDisabled = C(0x7b797f);  // disabled text is exempt from the 4.5:1 rule
        t.edge = C(0x7b797f);     // control edge, 3:1 on panel
        t.teal = C(0x23bcba);     t.tealDeep = C(0x0c8279);
        t.red = C(0xdb363d);      t.green = C(0x6cc16d);
        t.capFill = C(0xdcdcdc);  t.focus = C(0x31b3aa);
        t.audience = C(0xb500ff); t.audienceText = C(0x3d8bff);  // reference picture 01: Audience Mix text is blue
        t.capLine = C(0x7b797f);  t.glow = C(0x23bcba);
        t.meterOff = C(0x161619); t.meterLow = C(0x6cc16d);
        t.meterHigh = C(0xfdff00); t.meterClip = C(0xdb363d);
    }
    if (t.accent == juce::Colour()) t.accent = t.teal;  // the 7 original themes do not set these
    if (t.readoutFill == juce::Colour()) { t.readoutFill = t.well; t.readoutText = t.textMain; }
    // Cyberpunk, Retro Arcade and Neon Circuit use the gold of the approved pictures; their other four are their tokens.
    const bool pictured = t.id == "cyberpunk" || t.id == "retro-arcade" || t.id == "neon-circuit";
    return finish(pictured ? C(0xfbbf24) : t.bar[1], t.green);
}

static_assert([] {
    std::array<bool, Tokens::catalog.size()> seen{};
    for (const auto index : Tokens::pickerOrder) {
        if (index >= seen.size() || seen[index]) return false;
        seen[index] = true;
    }
    return true;
}(), "The theme picker must show every settings theme once");

}  // namespace ez::ui
