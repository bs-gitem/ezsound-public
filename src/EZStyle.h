#pragma once
#include <JuceHeader.h>
#include <cmath>
#include <optional>
#include "EZControlArt.h"
#include "ui/Look.h"

namespace ez {
using namespace juce;
inline Colour ink(){return Colour(theme().background);}
inline Colour rail(){return Colour(theme().sidebar);}
inline Colour panel(){return Colour(theme().surface);}
inline Colour well(){return Colour(theme().input);}
inline Colour line(){return Colour(theme().border);}
inline Colour controlLine(){return Colour(theme().outline);}
inline Colour quiet(){return Colour(theme().secondary);}
inline Colour pale(){return Colour(theme().text);}
inline Colour amber(){return Colour(theme().audienceText);}
inline Colour mint(){return Colour(theme().personal);}
inline Colour violet(){return Colour(theme().audience);}
inline float controlRadius(){return theme().radius;}

inline void focusRing(Graphics& g, const Component& component, juce::Rectangle<float> bounds,
                      float radius = controlRadius())
{
    if (!component.isEnabled() || !component.hasKeyboardFocus(true))
        return;

    g.setColour(Colour(theme().focus));
    g.drawRoundedRectangle(bounds.reduced(1.0f), radius + 3.0f, 2.0f);
}

inline Colour controlFill(Colour base, bool enabled, bool over, bool down)
{
    if (!enabled)
        return base.interpolatedWith(ink(), 0.48f);
    if (down)
        return base.interpolatedWith(violet(), 0.20f);
    if (over)
        return base.interpolatedWith(pale(), 0.10f);
    return base;
}
// EZS-040 / B11: the violet glow and the selected-pill ring belong to the Cyberpunk look only.
// Liquid Glass alone never adds them to the other 12 looks (theme-check proves it for every look).
inline bool neonGlow(){return String(theme().id)=="cyberpunk";}
// Violet outer glow plus a 1 px edge border around a main panel (wide surfaces only; small controls stay clean).
inline void panelGlow(Graphics& g, juce::Rectangle<float> bounds, float radius) {
    Path outline; outline.addRoundedRectangle(bounds,radius);
    DropShadow(Colour(theme().outline).withAlpha(.55f),10,{0,0}).drawForPath(g,outline);
}
inline void glassSurface(Graphics& g, juce::Rectangle<float> bounds, Colour base, Colour edge,
                         float radius=controlRadius(), bool enabled=true) {
    if (neonGlow() && enabled && bounds.getWidth()>=300.f) panelGlow(g,bounds,radius);
    if (liquidGlass && enabled) {
        const auto light=base.interpolatedWith(mint(),.075f).interpolatedWith(pale(),.095f);
        ColourGradient resin(light,bounds.getX(),bounds.getY(),
                             base.interpolatedWith(ink(),.36f),bounds.getX(),bounds.getBottom(),false);
        resin.addColour(.44,base.interpolatedWith(pale(),.024f));
        g.setGradientFill(resin);
        g.fillRoundedRectangle(bounds,radius);
        g.setColour(pale().withAlpha(.13f));
        g.drawRoundedRectangle(bounds.reduced(1.4f),jmax(0.f,radius-1.4f),.85f);
    } else {
        g.setColour(base);
        g.fillRoundedRectangle(bounds,radius);
    }
    g.setColour(edge);
    g.drawRoundedRectangle(bounds.reduced(.5f),radius,1.f);
}
// The mixer and analyzer share the same inset instrument material.
inline void instrumentWell(Graphics& g, juce::Rectangle<float> bounds, float radius) {
    auto base=well().interpolatedWith(ink(),.62f);
    g.setGradientFill(ColourGradient(base.darker(.36f),bounds.getTopLeft(),
                                     base,bounds.getBottomLeft(),false));
    g.fillRoundedRectangle(bounds,radius);
    g.setColour(line().withAlpha(.72f));
    g.drawRoundedRectangle(bounds.reduced(.5f),radius,1.f);
}
inline void workspaceMaterial(Graphics& g,juce::Rectangle<float> bounds) {
    const auto centre=Point<float>(bounds.getRight()-bounds.getWidth()*.18f,bounds.getY());
    const auto tint=ink().interpolatedWith(violet(),liquidGlass?.16f:.055f);
    ColourGradient sweep(tint,centre,ink(),
                         {centre.x,bounds.getY()+bounds.getHeight()*.64f},true);
    g.setGradientFill(sweep);
    g.fillRect(bounds);
}
inline File asset(String name) { return bundledArt(name); }

inline Typeface::Ptr appearanceTypeface(FontRole role,int choice,int palette) {
    const auto bundled=[](const char* name) -> Typeface::Ptr {
        MemoryBlock bytes;
        if (!asset(name).loadFileAsData(bytes)) return {};
        return Typeface::createSystemTypefaceFor(bytes.getData(),bytes.getSize());
    };
    static const auto barlow=bundled("Barlow-Regular.ttf");
    if (choice==1 && barlow) return barlow;
    if (choice>1 && choice<int(std::size(AppearanceProfile::fontChoices)))
        return Typeface::createSystemTypefaceFor(Font(AppearanceProfile::fontChoices[size_t(choice)],16.f,
            role==FontRole::display ? Font::bold : Font::plain));
    if (role==FontRole::display && String(themes[size_t(palette)].id)=="retro-arcade")
        return Typeface::createSystemTypefaceFor(Font("Consolas",22.f,Font::bold));
    if (role==FontRole::readout)
        return Typeface::createSystemTypefaceFor(Font("Consolas",16.f,Font::plain));
    if (role==FontRole::display)
        return Typeface::createSystemTypefaceFor(Font(palette==1 ? "Segoe UI" : "Bahnschrift",22.f,Font::bold));
    if (palette==3 && barlow) return barlow;
    return Typeface::createSystemTypefaceFor(Font("Segoe UI",16.f,Font::plain));
}

inline Font themedFont(float size,FontRole role) {
    struct CachedFace { Typeface::Ptr typeface; int choice=-1, palette=-1; };
    static thread_local std::array<CachedFace,size_t(FontRole::count)> faces;
    const auto index=size_t(role);
    auto& face=faces[index];
    const int choice=customAppearance.fonts[index];
    if (face.choice!=choice || face.palette!=themeIndex) {
        face.typeface=appearanceTypeface(role,choice,themeIndex);
        face.choice=choice;
        face.palette=themeIndex;
    }
    Font font=face.typeface?Font(face.typeface):Font("Segoe UI",size,Font::plain);
    font.setHeight(size);
    return font;
}

struct Style : ui::Look {
    std::array<Typeface::Ptr,size_t(FontRole::count)> faces;
    Style(){applyTheme();}
    using ui::Look::lookTokens;
    inline static constexpr auto sessionGainAction = "sessionGainAction";
    void setEzs041Tokens(const ui::Tokens& tokens) {
        shell = tokens;
        applyTheme();
    }
    void applyTheme(){
        auto tokens=shell ? *shell : themedTokens();
        tokens.reducedMotion=!controlMotion;
        ui::Look::setTokens(tokens);
        if (shell) {
            const auto& t = *shell;
            setColour(ComboBox::backgroundColourId,t.well);
            setColour(ComboBox::outlineColourId,t.edge);
            setColour(ComboBox::textColourId,t.textMain);
            setColour(ComboBox::arrowColourId,t.textDim);
            setColour(PopupMenu::backgroundColourId,t.panel);
            setColour(PopupMenu::textColourId,t.textMain);
            const auto selected = t.raised.interpolatedWith(ui::ezs041Accent(t), .24f);
            setColour(PopupMenu::highlightedBackgroundColourId,selected);
            setColour(PopupMenu::highlightedTextColourId,ui::textOn(selected,t));
            setColour(Slider::trackColourId,t.teal);
            setColour(Slider::thumbColourId,t.textMain);
            setColour(Slider::backgroundColourId,t.well);
            setColour(ToggleButton::textColourId,t.textMain);
            setColour(ToggleButton::tickColourId,t.teal);
            setColour(ToggleButton::tickDisabledColourId,t.textDisabled);
            return;
        }
        for (size_t i=0;i<faces.size();++i)
            faces[i]=appearanceTypeface(FontRole(i),customAppearance.fonts[i],themeIndex);
        setColour(ComboBox::backgroundColourId,well());setColour(ComboBox::outlineColourId,controlLine());
        setColour(ComboBox::textColourId,pale());setColour(ComboBox::arrowColourId,quiet());
        setColour(PopupMenu::backgroundColourId,panel());setColour(PopupMenu::textColourId,pale());
        setColour(PopupMenu::highlightedBackgroundColourId,panel().interpolatedWith(violet(),.26f));
        setColour(PopupMenu::highlightedTextColourId,pale());
        setColour(Slider::trackColourId,mint());setColour(Slider::thumbColourId,pale());
        setColour(Slider::backgroundColourId,controlLine());setColour(Slider::textBoxOutlineColourId,controlLine());
        setColour(TextButton::buttonColourId,panel().interpolatedWith(controlLine(),.18f));setColour(TextButton::buttonOnColourId,panel().interpolatedWith(violet(),.26f));
        setColour(TextButton::textColourOffId,pale());setColour(TextButton::textColourOnId,pale());
        setColour(ToggleButton::textColourId,pale());setColour(ToggleButton::tickColourId,mint());
        setColour(ToggleButton::tickDisabledColourId,quiet());
        setColour(ListBox::backgroundColourId,Colours::transparentBlack);
    }
    Font font(float size,FontRole role) const {
        auto face=faces[size_t(role)];
        Font result=face?Font(face):Font("Segoe UI",size,Font::plain);
        result.setHeight(size);
        return result;
    }
    Font font(float size,bool headline=false) const {
        return font(size,headline ? FontRole::display : FontRole::interfaceText);
    }
    Font getTextButtonFont(TextButton&,int) override{return shell ? shell->ui(16) : font(16);}
    Font getComboBoxFont(ComboBox&) override{return shell ? shell->ui(16) : font(16);}
    Font getPopupMenuFont() override { return shell ? shell->ui(14) : LookAndFeel_V4::getPopupMenuFont(); }
    void getIdealPopupMenuItemSize(const String& text, bool separator, int height,
                                   int& width, int& itemHeight) override {
        LookAndFeel_V4::getIdealPopupMenuItemSize(text, separator, height, width, itemHeight);
        if (shell && !separator) itemHeight = shell->px(28);
    }
    void positionComboBoxText(ComboBox& box, Label& label) override {
        if (!shell) { LookAndFeel_V4::positionComboBoxText(box, label); return; }
        const int left = shell->px(box.getProperties().contains("ezs041Glyph") ? 42 : 12);
        label.setBounds(box.getLocalBounds().withTrimmedLeft(left).withTrimmedRight(shell->px(22)));
        label.setBorderSize({});
        label.setFont(getComboBoxFont(box));
        label.setMinimumHorizontalScale(1.f);
    }
    // EZS-015 D2: JUCE draws the "nothing selected" text at the label's local bounds, which sit under the
    // picker icon. Draw it at the label's real bounds so it starts after the icon, like the chosen text.
    void drawComboBoxTextWhenNothingSelected(Graphics& g, ComboBox& box, Label& label) override {
        if (!shell) { LookAndFeel_V4::drawComboBoxTextWhenNothingSelected(g, box, label); return; }
        g.setColour(ui::comboBoxHintColour(*shell, box.isEnabled()));
        g.setFont(getComboBoxFont(box));
        g.drawFittedText(box.getTextWhenNothingSelected(), label.getBounds(), label.getJustificationType(),
                         1, label.getMinimumHorizontalScale());
    }
    void text(Graphics& g,String s,juce::Rectangle<int> r,float size,Colour c,bool strong=false,Justification align=Justification::centredLeft) const {
        g.setFont(font(size,strong));g.setColour(c);g.drawFittedText(s,r,align,1,0.88f);
    }
    Label* createSliderTextBox(Slider& slider) override {
        auto* label = LookAndFeel_V4::createSliderTextBox(slider);
        if (lookTokens().id == "retro-arcade" && slider.isRotary())
            label->setFont(font(label->getFont().getHeight(),FontRole::readout));
        return label;
    }
    void drawRotarySlider(Graphics& g,int x,int y,int w,int h,float pos,float start,float end,Slider& control) override {
        auto box=juce::Rectangle<float>(float(x),float(y),float(w),float(h)).reduced(6);
        auto c=box.getCentre();float r=jmin(box.getWidth(),box.getHeight())*.48f;
        if(r<4)return;
        const float angle=start+pos*(end-start);
        auto arc=[&](float to,Colour colour){
            Path p;p.addCentredArc(c.x,c.y,r,r,0,start,to,true);g.setColour(colour);
            g.strokePath(p,PathStrokeType(3.5f,PathStrokeType::curved,PathStrokeType::rounded));
        };
        arc(end,line());arc(angle,control.isEnabled()?mint():quiet());
        const auto& tokens=lookTokens();
        const auto disc=juce::Rectangle<float>(2*r-11,2*r-11).withCentre(c);
        if (!disc.isEmpty()) {
            ui::paintDisc(g,disc,tokens.raised,tokens,true);
            ui::paintHover(g,disc,disc.getWidth()*.5f,hoverAmount(control,control.isMouseOverOrDragging()),tokens,true);
        }
        auto tip=c.getPointOnCircumference(r-7,angle);auto tail=c.getPointOnCircumference(r*.37f,angle);
        g.setColour(control.isEnabled()?amber():quiet());g.drawLine(Line<float>(tail,tip),2.5f);
        drawDialRunner(g,c,r,angle,pos,mint(),control);
        focusRing(g,control,control.getLocalBounds().toFloat());
    }
    void drawButtonBackground(Graphics& g,Button& b,const Colour& base,bool over,bool down) override{
        if (b.getProperties().contains(sessionGainAction)) {
            const auto& t = lookTokens();
            auto fill = t.gainButtonFill;
            if (b.isEnabled())
                fill = down ? fill.interpolatedWith(t.selectedRowFill,.65f)
                            : fill.interpolatedWith(t.gainButtonText,.06f * hoverAmount(b,over));
            const auto bounds = b.getLocalBounds().toFloat();
            const auto face = bounds.reduced(4.f);
            ui::fillRound(g,face,t.radius,fill);
            ui::strokeRound(g,face,t.radius,t.edge.withMultipliedAlpha(b.isEnabled() ? 1.f : .5f),1.f);
            focusRing(g,b,bounds);
            return;
        }
        if (shell) {
            paintShellControl(g, b, over, down, b.getToggleState(), shell->raised);
            return;
        }
        auto bounds=b.getLocalBounds().toFloat();
        auto r=bounds.reduced(4.0f);
        glassSurface(g,r,controlFill(base,b.isEnabled(),over,down),
                     b.isEnabled()?(b.getToggleState()?violet():controlLine()):line(),
                     controlRadius(),b.isEnabled());
        if (neonGlow() && b.isEnabled() && b.getToggleState()) {   // EZS-040: selected pill gets a 2 px focus ring
            g.setColour(Colour(theme().focus));
            g.drawRoundedRectangle(r.reduced(.5f),controlRadius(),2.f);
        }
        focusRing(g,b,bounds);
    }
    void drawButtonText(Graphics& g, TextButton& b, bool over, bool down) override {
        if (b.getProperties().contains(sessionGainAction)) {
            text(g,b.getButtonText(),b.getLocalBounds().reduced(8,2),16,
                 lookTokens().gainButtonText,false,Justification::centred);
            return;
        }
        if (!shell) { LookAndFeel_V4::drawButtonText(g,b,over,down); return; }
        const auto r = b.getLocalBounds().toFloat();
        const auto glyph = b.getProperties()["ezs041Glyph"].toString();
        const auto fill = shellFill(b,over,down,b.getToggleState(),shell->raised);
        const auto ink = b.isEnabled() ? ui::textOn(fill,*shell) : shell->textDisabled;
        if (glyph.isNotEmpty()) {
            const bool iconOnly = b.getButtonText().isEmpty();
            auto bounds = shellGlyph(r);
            if (iconOnly) bounds = bounds.withCentre(r.getCentre());
            drawShellGlyph(g,glyph,bounds,ink);
            if (!iconOnly) ui::drawText(g,b.getButtonText(),r.withTrimmedLeft(shell->px(42)),shell->ui(16),ink);
        } else if (b.getProperties().contains("ezs041ProfileState")) {
            const int state = int(b.getProperties()["ezs041ProfileState"]);
            if (state != 0) {
                const auto status = state == 1 ? shell->green : shell->textDim;
                g.setColour(ui::contrastRatio(status,fill) >= 3.0 ? status : ink);
                const float diameter = float(shell->px(12));
                g.fillEllipse(r.getX()+shell->px(14),r.getCentreY()-diameter*.5f,diameter,diameter);
            }
            ui::drawText(g,b.getButtonText(),r.withTrimmedLeft(shell->px(40)).withTrimmedRight(shell->px(20)),
                         shell->ui(14),ink);
        } else {
            ui::drawText(g,b.getButtonText(),r,shell->ui(16),ink,Justification::centred);
        }
        if (b.isEnabled() && b.getToggleState()) {
            const auto marker = shell->px(14);
            const auto c = Point<float>{r.getRight()-shell->px(12),r.getCentreY()};
            Path check;
            check.startNewSubPath(c.x-marker*.4f,c.y);
            check.lineTo(c.x-marker*.1f,c.y+marker*.3f);
            check.lineTo(c.x+marker*.4f,c.y-marker*.3f);
            g.setColour(ink);
            g.strokePath(check,PathStrokeType(2.f*shell->scale));
        }
    }
    void drawToggleButton(Graphics& g,ToggleButton& b,bool over,bool down) override{
        if (shell) {
            paintShellControl(g,b,over,down,b.getToggleState(),shell->raised);
            const auto r = b.getLocalBounds().toFloat();
            const auto fill = shellFill(b,over,down,b.getToggleState(),shell->raised);
            const auto ink = b.isEnabled() ? ui::textOn(fill,*shell) : shell->textDisabled;
            const auto tick = shellGlyph(r);
            g.setColour(ink);
            g.drawRect(tick,shell->scale);
            if (b.getToggleState()) {
                g.drawLine(tick.getX(),tick.getCentreY(),tick.getCentreX(),tick.getBottom(),2.f*shell->scale);
                g.drawLine(tick.getCentreX(),tick.getBottom(),tick.getRight(),tick.getY(),2.f*shell->scale);
            }
            ui::drawText(g,b.getButtonText(),r.withTrimmedLeft(shell->px(42)),shell->ui(14),ink);
            return;
        }
        const float size=jmin(15.f,float(b.getHeight())*.75f);
        const float tick=size*1.1f;
        drawTickBox(g,b,4.f,(float(b.getHeight())-tick)*.5f,tick,tick,
                    b.getToggleState(),b.isEnabled(),over,down);
        const auto bounds=b.getLocalBounds();
        const auto label=b.findColour(ToggleButton::textColourId);
        text(g,b.getButtonText(),bounds.withTrimmedLeft(roundToInt(tick)+10).withTrimmedRight(2),
             size,b.isEnabled()?label:label.withMultipliedAlpha(.5f));
        focusRing(g,b,bounds.toFloat());
    }
    void drawComboBox(Graphics& g,int width,int height,bool down,int,int,int,int,ComboBox& box) override{
        if (shell) {
            paintShellControl(g,box,box.isMouseOver(true),down || box.isPopupActive(),false,shell->well);
            const auto r = box.getLocalBounds().toFloat();
            const auto ink = box.isEnabled() ? shell->textMain : shell->textDisabled;
            const auto glyph = box.getProperties()["ezs041Glyph"].toString();
            if (glyph.isNotEmpty()) drawShellGlyph(g,glyph,shellGlyph(r),ink);
            const float size = float(shell->px(14));
            ui::Icon::draw(g,"chevron-down",juce::Rectangle<float>(size,size)
                .withCentre({r.getRight()-shell->px(22)+size*.5f,r.getCentreY()}),ink);
            return;
        }
        auto bounds=juce::Rectangle<float>(float(width),float(height));
        auto face=bounds.reduced(4.0f);
        glassSurface(g,face,controlFill(box.findColour(ComboBox::backgroundColourId),
                                       box.isEnabled(),box.isMouseOver(true),down || box.isPopupActive()),
                     box.isEnabled()?box.findColour(ComboBox::outlineColourId):line(),
                     controlRadius(),box.isEnabled());
        Path chevron;
        const float x=face.getRight()-13.0f, y=face.getCentreY();
        chevron.startNewSubPath(x-4.0f,y-2.0f);
        chevron.lineTo(x,y+2.0f);
        chevron.lineTo(x+4.0f,y-2.0f);
        g.setColour(box.findColour(ComboBox::arrowColourId).withMultipliedAlpha(box.isEnabled()?1.0f:0.5f));
        g.strokePath(chevron,PathStrokeType(1.6f,PathStrokeType::curved,PathStrokeType::rounded));
        focusRing(g,box,bounds);
    }
    void drawLinearSlider(Graphics& g,int x,int y,int w,int h,float pos,float minPos,float maxPos,
                          Slider::SliderStyle sliderStyle,Slider& control) override{
        if (shell) {
            if (!control.isEnabled()) {
                const auto r = juce::Rectangle<int>(x,y,w,h).toFloat();
                ui::fillRound(g,r,shell->radius*shell->scale,shell->well);
                ui::strokeRound(g,r,shell->radius*shell->scale,shell->edge,shell->scale);
                ui::drawText(g,"Unavailable",r.reduced(shell->px(8),0),shell->ui(14),shell->textDisabled);
                return;
            }
            LookAndFeel_V4::drawLinearSlider(g,x,y,w,h,pos,minPos,maxPos,sliderStyle,control);
            ui::paintEzs041Selection(g,control.getLocalBounds().toFloat(),*shell,ui::ezs041Accent(*shell),
                                     false,control.isEnabled() && control.hasKeyboardFocus(true));
            return;
        }
        LookAndFeel_V4::drawLinearSlider(g,x,y,w,h,pos,minPos,maxPos,sliderStyle,control);
        focusRing(g,control,control.getLocalBounds().toFloat());
    }
    void drawTextEditorOutline(Graphics& g,int width,int height,TextEditor& editor) override{
        const auto bounds=juce::Rectangle<float>(float(width),float(height));
        if (shell) {
            ui::strokeRound(g,bounds,shell->radius*shell->scale,shell->edge,shell->scale);
            ui::paintEzs041Selection(g,bounds,*shell,ui::ezs041Accent(*shell),false,
                                     editor.isEnabled() && editor.hasKeyboardFocus(true));
            return;
        }
        g.setColour(editor.isEnabled()?controlLine():line());
        g.drawRoundedRectangle(bounds.reduced(4.0f),controlRadius(),1.0f);
        focusRing(g,editor,bounds);
    }
private:
    std::optional<ui::Tokens> shell;
    Colour shellAccent(const Component& c) const {
        const auto mix = c.getProperties()["ezs041Mix"].toString();
        return mix == "personal" ? shell->teal : mix == "audience" ? shell->audience : ui::ezs041Accent(*shell);
    }
    Colour shellFill(Component& c, bool over, bool down, bool selected, Colour base) {
        const auto accent = shellAccent(c);
        if (selected) base = shell->raised.interpolatedWith(accent,.24f);
        return ui::ezs041ControlFill(*shell,base,accent,c.isEnabled(),hoverAmount(c,over),down);
    }
    juce::Rectangle<float> shellGlyph(juce::Rectangle<float> r) const {
        const float size = float(shell->px(20));
        return juce::Rectangle<float>(size,size)
            .withCentre({r.getX()+shell->px(12)+size*.5f,r.getCentreY()});
    }
    void drawShellGlyph(Graphics& g,const String& name,juce::Rectangle<float> r,Colour ink) const {
        const auto x = [&](float u) { return r.getX()+r.getWidth()*u; };
        const auto y = [&](float v) { return r.getY()+r.getHeight()*v; };
        const float stroke = 2.f*shell->scale;
        g.setColour(ink);
        if (name == "mic") {
            g.drawRoundedRectangle(x(.35f),y(.06f),r.getWidth()*.3f,r.getHeight()*.57f,r.getWidth()*.15f,stroke);
            Path arc;
            arc.startNewSubPath(x(.18f),y(.44f));
            arc.cubicTo(x(.18f),y(.88f),x(.82f),y(.88f),x(.82f),y(.44f));
            g.strokePath(arc,PathStrokeType(stroke));
            g.drawLine(x(.5f),y(.78f),x(.5f),y(.94f),stroke);
        } else if (name == "sliders-horizontal") {
            for (int i=0; i<3; ++i) {
                const float position = .25f+.25f*float(i);
                const float knob = i == 1 ? .7f : .35f;
                g.drawLine(x(.05f),y(position),x(.95f),y(position),stroke);
                g.drawLine(x(knob),y(position-.08f),x(knob),y(position+.08f),stroke);
            }
        } else if (name == "pencil") {
            Path outline;
            outline.startNewSubPath(x(.15f),y(.87f));
            outline.lineTo(x(.23f),y(.63f));
            outline.lineTo(x(.7f),y(.14f));
            outline.lineTo(x(.86f),y(.3f));
            outline.lineTo(x(.37f),y(.79f));
            outline.closeSubPath();
            g.strokePath(outline,PathStrokeType(stroke));
        } else {
            ui::Icon::draw(g,name,r,ink);
        }
    }
    void paintShellControl(Graphics& g, Component& c, bool over, bool down, bool selected, Colour base) {
        const auto r = c.getLocalBounds().toFloat();
        const auto radius = jmin(shell->radius*shell->scale,jmin(r.getWidth(),r.getHeight())*.5f);
        ui::fillRound(g,r,radius,shellFill(c,over,down,selected,base));
        ui::strokeRound(g,r,radius,shell->edge,shell->scale);
        ui::paintEzs041Selection(g,r,*shell,shellAccent(c),c.isEnabled() && selected,
                                 c.isEnabled() && c.hasKeyboardFocus(true));
    }
};
inline void card(Graphics& g,juce::Rectangle<int> r,Colour colour=panel()){
    glassSurface(g,r.toFloat(),colour,line(),14.f);
}
inline void mark(Graphics& g,juce::Rectangle<float> r,Colour fill,Colour foreground){
    g.setColour(fill);g.fillRoundedRectangle(r,r.getWidth()*.24f);
    const float heights[]{.12f,.39f,.57f,.32f,.14f};
    g.setColour(foreground);
    for(int i=0;i<5;++i){
        const float width=r.getWidth()*.086f, height=r.getHeight()*heights[i]+width;
        const float x=r.getX()+r.getWidth()*(.23f+.134f*i);
        g.fillRoundedRectangle(x-width/2,r.getCentreY()-height/2,width,height,width/2);
    }
}
inline void mark(Graphics& g,juce::Rectangle<float> r){mark(g,r,mint(),ink());}
inline void navIcon(Graphics& g,int index,float x,float y,Colour c){
    g.setColour(c);
    if(index==0){for(int i=0;i<3;i++){float a=x+3+i*6;g.drawLine(a,y+2,a,y+17,1.5f);g.fillRoundedRectangle(a-2,y+4+(i%2)*5,4,5,1);}}
    if(index==1){g.drawLine(x+3,y+5,x+12,y+5,1.6f);g.drawLine(x+9,y+5,x+9,y+15,1.6f);g.drawLine(x+9,y+15,x+16,y+15,1.6f);for(auto v:{Point<float>(3,5),Point<float>(15,5),Point<float>(16,15)})g.fillEllipse(x+v.x-2,y+v.y-2,4,4);}
    if(index==2){g.drawRoundedRectangle(x+2,y+3,15,12,2,1.6f);for(int i=0;i<3;i++)g.fillEllipse(x+4+i*4,y+8,2.5f,2.5f);}
    if(index==4){for(int k=0;k<4;++k){g.drawRoundedRectangle(x+(k%2)*8,y+2+(k/2)*8,6,6,1,1.4f);}}
    if(index==3){for(int i=0;i<5;i++){float h=float(4+(i*7)%14);g.drawLine(x+2+i*3.5f,y+10-h/2,x+2+i*3.5f,y+10+h/2,1.7f);}}
    if(index==5){
        g.drawRoundedRectangle(x+2,y+3,15,13,2,1.5f);
        g.drawHorizontalLine(int(y+7),x+3,x+16);
        g.drawLine(x+5,y+12,x+13,y+12,1.5f);
    }
    if(index==6){
        g.drawRoundedRectangle(x+2,y+3,15,13,2,1.5f);
        g.drawHorizontalLine(int(y+8),x+3,x+16);
        g.drawHorizontalLine(int(y+12),x+3,x+16);
        g.drawVerticalLine(int(x+8),y+4,y+15);
    }
}
class Navigation : public Button, private Timer {
    const Style& style;
    int n;
    float iconLift=0.f;

    void timerCallback() override {
        const float target=isOver() && isEnabled() ? 1.f : 0.f;
        iconLift+=.46f*(target-iconLift);
        if (std::abs(iconLift-target)<.05f) {
            iconLift=target;
            stopTimer();
        }
        repaint();
    }
    void buttonStateChanged() override {
        if (controlMotion && !isTimerRunning()) startTimerHz(36);
    }
public:
    void motionPreferenceChanged() {
        if (!controlMotion) {
            stopTimer();
            iconLift=0.f;
        }
        repaint();
    }
    Navigation(const Style& s,int i,String title):
        Button(title),style(s),n(i){
        setWantsKeyboardFocus(true);
        setToggleable(true);
    }
    void paintButton(Graphics& g,bool over,bool down) override{
        const auto bounds=getLocalBounds().toFloat();
        const auto face=bounds.reduced(4.0f);
        const bool active=getToggleState();
        const bool enabled=isEnabled();
        if (active || (enabled && (over || down))) {
            auto fill=active?panel().interpolatedWith(violet(),.22f):rail();
            g.setColour(controlFill(fill,enabled,over,down));
            g.fillRoundedRectangle(face,controlRadius());
        }
        if (active && face.getHeight()>12.0f) {
            g.setColour(enabled?violet():controlLine());
            g.fillRoundedRectangle(face.getX(),face.getY()+6.0f,3.0f,face.getHeight()-12.0f,1.5f);
        }
        const float lift=controlMotion?iconLift:0.f;
        const auto symbol=enabled?(active?amber():quiet()).interpolatedWith(mint(),lift*.8f):controlLine();
        navIcon(g,n,15.f+lift,face.getCentreY()-10.f-lift*1.4f,symbol);
        style.text(g,getName(),getLocalBounds().withTrimmedLeft(43).withTrimmedRight(8),17,
                   enabled?(active?pale():quiet()):quiet().interpolatedWith(ink(),0.3f));
        focusRing(g,*this,bounds);
    }
};
}
