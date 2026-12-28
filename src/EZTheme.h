#pragma once
#include <JuceHeader.h>
#include <array>
#include <cmath>
#include "ui/Tokens.h"
#include "EZEdition.h"

namespace ez {
struct Theme {
    const char* id;
    const char* name;
    uint32_t background, sidebar, surface, input, border, outline;
    uint32_t personal, audience, audienceText;
    float radius;
    uint32_t text, secondary, focus;   // per look: light looks need dark text
};

// The 13 looks (EZS-030, EZS-040). ONE source: ui::Tokens::forTheme (src/ui/Tokens.h). This table only maps the library tokens
// onto the fields the console reads, so there is no second theme system. The first four keep their old picker positions
// (saved settings and the pig character use the index); "arctic-signal" in an old settings file means "arctic-dark".
inline constexpr size_t themeCount=ui::Tokens::catalog.size();
inline constexpr auto themeIds=[] {
    std::array<const char*,themeCount> ids{};
    for (size_t i=0;i<ids.size();++i) ids[i]=ui::Tokens::catalog[i].id;
    return ids;
}();

inline Theme themeFromTokens(size_t index) {
    const auto t=ui::Tokens::forTheme(themeIds[index]);
    const auto rgb=[](juce::Colour c){return uint32_t(0xff000000u|(c.getARGB()&0xffffffu));};
    return {themeIds[index],ui::Tokens::catalog[index].name,rgb(t.window),rgb(t.rail),rgb(t.panel),rgb(t.well),
        rgb(t.panel.interpolatedWith(t.edge,.5f)),rgb(t.edge),rgb(t.teal),rgb(t.audience),rgb(t.audienceText),
        t.radius,rgb(t.textMain),rgb(t.textDim),rgb(t.focus)};
}
inline std::array<Theme,themeCount> buildThemes() {
    std::array<Theme,themeCount> table{};
    for (size_t i=0;i<themeCount;++i) table[i]=themeFromTokens(i);
    return table;
}
inline const std::array<Theme,themeCount> themes=buildThemes();
inline constexpr uint32_t themeWarning=0xfffbbf24, themeDanger=0xfffb7185, themeSuccess=0xff34d399;

// Appearance state is read and changed on the UI thread.
inline constexpr int defaultThemeIndex=12;  // "cyberpunk": the app's first-run look
inline thread_local int themeIndex=defaultThemeIndex;
inline thread_local bool controlCharacters=true;   // default ON for a fresh settings file (owner rule)
inline thread_local bool controlMotion=true;
inline thread_local bool liquidGlass=false;
enum class ColourRole { canvas, sidebar, panels, controls, personal, audience, count };
enum class FontRole { display, interfaceText, readout, count };

struct AppearanceProfile {
    inline static constexpr const char* colourKeys[]{"canvas","sidebar","panels","controls","personal","audience"};
    inline static constexpr const char* colourNames[]{"Window background","Navigation","Panels","Control backgrounds","Main accent","Second accent"};
    inline static constexpr const char* fontKeys[]{"headings","interface","readouts"};
    inline static constexpr const char* fontNames[]{"Headings","Controls and labels","Numbers"};
    inline static constexpr const char* fontChoices[]{"Theme default","Barlow","Segoe UI","Bahnschrift","Verdana","Georgia","Consolas"};
    std::array<uint32_t,size_t(ColourRole::count)> colours{};
    std::array<int,size_t(FontRole::count)> fonts{};

    static float contrast(juce::Colour a,juce::Colour b) {
        const auto linear=[](float value) {
            return value<=.04045f ? value/12.92f : std::pow((value+.055f)/1.055f,2.4f);
        };
        const auto luminance=[&](juce::Colour c) {
            return .2126f*linear(c.getFloatRed())+.7152f*linear(c.getFloatGreen())+.0722f*linear(c.getFloatBlue());
        };
        const auto left=luminance(a),right=luminance(b);
        return (juce::jmax(left,right)+.05f)/(juce::jmin(left,right)+.05f);
    }
    static uint32_t colour(const Theme& base,size_t role) {
        const uint32_t values[]{base.background,base.sidebar,base.surface,base.input,base.personal,base.audienceText};
        return values[role];
    }
    Theme effective(Theme base) const {
        uint32_t* fields[]{&base.background,&base.sidebar,&base.surface,&base.input,&base.personal,&base.audienceText};
        for (size_t i=0;i<colours.size();++i)
            if (colours[i]) *fields[i]=colours[i];
        if (colours[size_t(ColourRole::audience)]) base.audience=base.audienceText;
        return base;
    }
    juce::String issue(const Theme& base) const {
        const auto palette=effective(base);
        const juce::Colour textColour(palette.secondary);
        for (size_t i=0;i<size_t(ColourRole::personal);++i)
            if (contrast(textColour,juce::Colour(colour(palette,i)))<4.5f)
                return "Choose a color with more contrast for "+juce::String(colourNames[i])+" so its labels are readable.";
        for (size_t i=size_t(ColourRole::personal);i<colours.size();++i) {
            const auto accent=juce::Colour(colour(palette,i));
            if (contrast(accent,juce::Colour(palette.surface))<4.5f ||
                contrast(accent,juce::Colour(palette.input))<4.5f)
                return "Choose a color with more contrast for "+juce::String(colourNames[i])+" so its controls are readable.";
        }
        const auto surface=juce::Colour(palette.surface),accent=juce::Colour(palette.audience);
        const auto selected=surface.interpolatedWith(accent,.26f);
        if (contrast(juce::Colour(palette.text),selected.interpolatedWith(juce::Colour(palette.text),.10f))<4.5f)
            return "Choose more distinct colors for panels and selected controls.";
        return {};
    }
    static AppearanceProfile load(const juce::var& value) {
        AppearanceProfile result;
        for (size_t i=0;i<result.colours.size();++i) {
            const auto hex=value[colourKeys[i]].toString().trimCharactersAtStart("#");
            if (hex.length()==6 && hex.containsOnly("0123456789ABCDEFabcdef"))
                result.colours[i]=0xff000000u | uint32_t(hex.getHexValue32());
        }
        for (size_t i=0;i<result.fonts.size();++i) {
            const auto name=value[fontKeys[i]].toString();
            for (int n=1;n<int(std::size(fontChoices));++n)
                if (name==fontChoices[n]) result.fonts[i]=n;
        }
        return result;
    }
    juce::var json() const {
        juce::var document(new juce::DynamicObject);
        for (size_t i=0;i<colours.size();++i)
            if (colours[i]) document.getDynamicObject()->setProperty(colourKeys[i],
                "#"+juce::String::toHexString(int(colours[i]&0xffffff)).paddedLeft('0',6).toUpperCase());
        for (size_t i=0;i<fonts.size();++i)
            if (fonts[i]) document.getDynamicObject()->setProperty(fontKeys[i],fontChoices[size_t(fonts[i])]);
        return document;
    }
};

inline thread_local AppearanceProfile customAppearance;
inline Theme theme() { return customAppearance.effective(themes[static_cast<size_t>(themeIndex)]); }
// The current theme with the person's own colours, as library tokens. The ONE source for the look of the app.
inline ui::Tokens themedTokens() {
    const auto own=[](ColourRole role) { return juce::Colour(customAppearance.colours[size_t(role)]); };
    return ui::Tokens::forTheme(themeIds[size_t(themeIndex)]).withOwnColours(own(ColourRole::canvas),own(ColourRole::sidebar),
        own(ColourRole::panels),own(ColourRole::controls),own(ColourRole::personal),own(ColourRole::audience));
}
// For the checks: a main and a second accent that issue() accepts on this theme (one colour cannot fit light and dark).
inline AppearanceProfile checkAccents(size_t theme) {
    AppearanceProfile result;
    const std::pair<ColourRole,float> wanted[]{{ColourRole::personal,.02f},{ColourRole::audience,.55f}};
    for (const auto& [role,start] : wanted) {
        auto& slot=result.colours[size_t(role)];
        for (int hue=0;hue<12 && !slot;++hue)
            for (const float saturation : {.6f,.9f,.3f})
                for (const float value : {1.f,.85f,.55f,.4f,.25f}) {
                    if (slot) continue;
                    slot=juce::Colour::fromHSV(std::fmod(start+float(hue)/12.f,1.f),saturation,value,1.f).getARGB();
                    if (result.issue(themes[theme]).isNotEmpty()) slot=0;
                }
    }
    return result;
}
inline int themeIndexFor(const juce::String& id,int fallback=defaultThemeIndex) {
    const juce::String wanted=id=="arctic-signal" ? juce::String("arctic-dark") : id;   // old saved id
    for (int i=0;i<int(themes.size());++i)
        if (wanted==themes[static_cast<size_t>(i)].id) return i;
    return fallback;
}

inline juce::var themeTokens() {
    auto document=juce::var(new juce::DynamicObject());
    auto* root=document.getDynamicObject();
    root->setProperty("schema",1);
    root->setProperty("default",themes[size_t(defaultThemeIndex)].id);
    root->setProperty("liquidGlassByDefault",false);
    root->setProperty("charactersByDefault",true);
    juce::Array<juce::var> choices;
    const auto hex=[](uint32_t rgba) { return "#"+juce::String::toHexString(int(rgba&0xffffff)).paddedLeft('0',6).toUpperCase(); };
    for (const auto& choice:themes) {
        auto value=juce::var(new juce::DynamicObject());
        auto* item=value.getDynamicObject();
        item->setProperty("id",choice.id);item->setProperty("label",choice.name);
        item->setProperty("radius",choice.radius);
        item->setProperty("ink",hex(choice.background));item->setProperty("surface",hex(choice.surface));
        item->setProperty("sidebar",hex(choice.sidebar));item->setProperty("input",hex(choice.input));
        item->setProperty("border",hex(choice.border));item->setProperty("outline",hex(choice.outline));
        item->setProperty("personal",hex(choice.personal));item->setProperty("audience",hex(choice.audience));
        item->setProperty("audienceText",hex(choice.audienceText));
        item->setProperty("text",hex(choice.text));item->setProperty("secondary",hex(choice.secondary));item->setProperty("focus",hex(choice.focus));
        choices.add(value);
    }
    root->setProperty("themes",choices);
    auto common=juce::var(new juce::DynamicObject());
    auto* tokens=common.getDynamicObject();
    tokens->setProperty("warning",hex(themeWarning));
    tokens->setProperty("danger",hex(themeDanger));tokens->setProperty("success",hex(themeSuccess));
    root->setProperty("semantic",common);
    return document;
}


}
