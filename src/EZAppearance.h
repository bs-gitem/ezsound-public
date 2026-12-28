#pragma once
#include "EZStyle.h"
#include "EZAccessibleCombo.h"
#include <cmath>

namespace ez {
class AppearanceEditor final : public Component {
    class ColourWheel final : public Component {
        Image spectrum;
        float hue=0.f,saturation=0.f;
        void update(Point<float> point) {
            const auto face=getLocalBounds().toFloat().reduced(6.f);
            const auto delta=point-face.getCentre();
            const float radius=face.getWidth()/2.f;
            if (radius<=0) return;
            const float pointerHue=(std::atan2(delta.y,delta.x)+MathConstants<float>::pi)/MathConstants<float>::twoPi;
            if (changed) changed(pointerHue,jlimit(0.f,1.f,delta.getDistanceFromOrigin()/radius));
        }
    public:
        std::function<void(float,float)> changed;
        ColourWheel():spectrum(Image::ARGB,144,144,true) {
            Image::BitmapData pixels(spectrum,Image::BitmapData::writeOnly);
            for (int y=0;y<pixels.height;++y)
                for (int x=0;x<pixels.width;++x) {
                    const Point<float> d(float(x)-71.5f,float(y)-71.5f);
                    const float sat=d.getDistanceFromOrigin()/71.5f;
                    if (sat<=1.f)
                        pixels.setPixelColour(x,y,Colour::fromHSV(
                            (std::atan2(d.y,d.x)+MathConstants<float>::pi)/MathConstants<float>::twoPi,sat,1.f,1.f));
                }
            setTitle("Hue and saturation wheel");
            setDescription("Left and right adjust hue. Up and down adjust saturation.");
            setWantsKeyboardFocus(true);
            setMouseCursor(MouseCursor::CrosshairCursor);
        }
        void show(float newHue,float newSaturation) { hue=newHue; saturation=newSaturation; repaint(); }
        void mouseDown(const MouseEvent& event) override { grabKeyboardFocus(); update(event.position); }
        void focusGained(FocusChangeType) override { repaint(); }
        void focusLost(FocusChangeType) override { repaint(); }
        bool keyPressed(const KeyPress& key) override {
            if (key.getModifiers().isCommandDown() || key.getModifiers().isAltDown()) return false;
            float nextHue=hue, nextSaturation=saturation;
            const auto code=key.getKeyCode();
            if (code==KeyPress::leftKey) nextHue-=1.f/90.f;
            else if (code==KeyPress::rightKey) nextHue+=1.f/90.f;
            else if (code==KeyPress::downKey) nextSaturation-=.04f;
            else if (code==KeyPress::upKey) nextSaturation+=.04f;
            else return false;
            if (changed) changed(nextHue-std::floor(nextHue),jlimit(0.f,1.f,nextSaturation));
            return true;
        }
        void mouseDrag(const MouseEvent& event) override { update(event.position); }
        void paint(Graphics& g) override {
            auto face=getLocalBounds().toFloat().reduced(6.f);
            g.drawImage(spectrum,face);
            const float a=hue*MathConstants<float>::twoPi-MathConstants<float>::pi;
            const auto point=face.getCentre()+Point<float>(std::cos(a),std::sin(a))*face.getWidth()*.5f*saturation;
            auto handle=juce::Rectangle<float>(14.f,14.f).withCentre(point);
            g.setColour(Colours::black);
            g.drawEllipse(handle,3.f);
            g.setColour(Colours::white);
            g.drawEllipse(handle.reduced(1.f),1.5f);
            if (hasKeyboardFocus(false)) {
                g.setColour(mint());
                g.drawEllipse(face.expanded(3.f),2.f);
            }
        }
    };

    const Theme base;
    const int baseIndex;
    AppearanceProfile draft;
    std::function<bool(const AppearanceProfile&)> accepted;
    Style look;
    ColourWheel wheel;
    NamedComboBox section;
    std::array<NamedComboBox,size_t(FontRole::count)> facePickers;
    TextEditor colourCode;
    class BrightnessSlider final : public Slider {
    public:
        BrightnessSlider(){ setWantsKeyboardFocus(true); }
        bool keyPressed(const KeyPress& key) override {
            if (key.getModifiers().isCommandDown() || key.getModifiers().isAltDown()) return false;
            const int code=key.getKeyCode();
            if (code==KeyPress::homeKey) setValue(getMinimum(),sendNotificationSync);
            else if (code==KeyPress::endKey) setValue(getMaximum(),sendNotificationSync);
            else if (code==KeyPress::leftKey || code==KeyPress::downKey)
                setValue(getValue()-getInterval(),sendNotificationSync);
            else if (code==KeyPress::rightKey || code==KeyPress::upKey)
                setValue(getValue()+getInterval(),sendNotificationSync);
            else return Slider::keyPressed(key);
            return true;
        }
    } brightness;
    TextButton reset{"Reset this theme"}, dismiss{"Cancel"}, apply{"Apply style"};
    Label feedback;
    std::array<Typeface::Ptr,size_t(FontRole::count)> previewFaces;
    int selected=0;
    bool badHex=false;
    float selectedHue=0.f,selectedSaturation=0.f;

    static String hex(Colour c) {
        return "#"+String::toHexString(int(c.getARGB()&0xffffff)).paddedLeft('0',6).toUpperCase();
    }
    Colour colourAt(int index) const { return Colour(AppearanceProfile::colour(draft.effective(base),size_t(index))); }
    void refreshPreviewFonts() {
        for (size_t i=0;i<previewFaces.size();++i)
            previewFaces[i]=appearanceTypeface(FontRole(i),draft.fonts[i],baseIndex);
    }
    void validate() {
        const auto issue=badHex ? "Enter six hex digits, such as #28D9F2." : draft.issue(base);
        feedback.setText(issue.isEmpty()?"Style preview is ready to apply.":issue,dontSendNotification);
        feedback.setColour(Label::textColourId,issue.isEmpty()?quiet():Colour(themeWarning));
        apply.setEnabled(issue.isEmpty());
        repaint();
    }
    void showColour() {
        const auto c=colourAt(selected);
        selectedHue=c.getHue();
        selectedSaturation=c.getSaturation();
        wheel.show(selectedHue,selectedSaturation);
        brightness.setValue(c.getBrightness(),dontSendNotification);
        colourCode.setText(hex(c),false);
        badHex=false;
        validate();
    }
    void setColourValue(Colour colour,bool preserveInput=false) {
        const auto role=size_t(selected);
        const auto value=colour.getARGB();
        draft.colours[role]=value==AppearanceProfile::colour(base,role)?0u:value;
        wheel.show(selectedHue,selectedSaturation);
        brightness.setValue(colour.getBrightness(),dontSendNotification);
        if (!preserveInput) colourCode.setText(hex(colour),false);
        badHex=false;
        validate();
    }
    void validateHex() {
        const auto input=colourCode.getText().trimCharactersAtStart("#");
        if(input.length()==6 && input.containsOnly("0123456789abcdefABCDEF")) {
            const auto value=Colour(0xff000000u|uint32_t(input.getHexValue32()));
            if (value.getBrightness()>0) {
                selectedHue=value.getHue();
                selectedSaturation=value.getSaturation();
            }
            setColourValue(value,true);
        } else {
            badHex=true;
            validate();
        }
    }
    void exitDialog() {
        if(auto* dialog=findParentComponentOfClass<DialogWindow>()) dialog->exitModalState(0);
    }
    void previewText(Graphics& g,const String& text,FontRole role,float size,Colour c,juce::Rectangle<int> r) const {
        const auto& typeface=previewFaces[size_t(role)];
        auto font=typeface?Font(typeface):Font("Segoe UI",size,Font::plain);
        font.setHeight(size);
        g.setColour(c);
        g.setFont(font);
        g.drawFittedText(text,r,Justification::centredLeft,1,.9f);
    }

public:
    AppearanceEditor(Theme style,int index,AppearanceProfile profile,
                     std::function<bool(const AppearanceProfile&)> onApply):
        base(style), baseIndex(index), draft(profile), accepted(std::move(onApply)) {
        setLookAndFeel(&look);
        setName("Style editor");
        setTitle("Customize appearance");
        section.setName("Color section");
        section.setTitle("Color section");
        for(size_t i=0;i<draft.colours.size();++i)
            section.addItem(AppearanceProfile::colourNames[i],int(i)+1);
        section.setSelectedId(1,dontSendNotification);
        section.onChange=[this] { selected=jlimit(0,int(draft.colours.size())-1,section.getSelectedId()-1); showColour(); };
        colourCode.setTitle("Hex color");
        colourCode.setName("Hex color");
        colourCode.setInputRestrictions(7,"#0123456789ABCDEFabcdef");
        colourCode.setFont(look.font(16.f,FontRole::readout));
        colourCode.onTextChange=[this]{ validateHex(); };
        colourCode.onEscapeKey=[this]{ exitDialog(); };
        brightness.setName("Color brightness");
        brightness.setTitle("Color brightness");
        brightness.setRange(0.0,1.0,.01);
        brightness.setSliderStyle(Slider::LinearHorizontal);
        brightness.setTextBoxStyle(Slider::NoTextBox,false,0,0);
        const auto fromWheel=[this] {
            setColourValue(Colour::fromHSV(selectedHue,selectedSaturation,float(brightness.getValue()),1.f));
        };
        brightness.onValueChange=fromWheel;
        wheel.changed=[this,fromWheel](float hue,float saturation) {
            selectedHue=hue;
            selectedSaturation=saturation;
            fromWheel();
        };
        for (size_t i=0;i<facePickers.size();++i) {
            auto& picker=facePickers[i];
            picker.setTitle(AppearanceProfile::fontNames[i]);
            picker.setName(AppearanceProfile::fontNames[i]);
            for (int j=0;j<int(std::size(AppearanceProfile::fontChoices));++j)
                picker.addItem(AppearanceProfile::fontChoices[j],j+1);
            picker.setSelectedId(draft.fonts[i]+1,dontSendNotification);
            picker.onChange=[this,i] {
                draft.fonts[i]=jmax(0,facePickers[i].getSelectedId()-1);
                refreshPreviewFonts();
                repaint();
            };
            picker.setExplicitFocusOrder(int(i)+5);
            addAndMakeVisible(picker);
        }
        feedback.setFont(look.font(15.f));
        feedback.setTitle("Style validation");
        feedback.setBorderSize(BorderSize<int>());
        section.setExplicitFocusOrder(1);
        wheel.setExplicitFocusOrder(2);
        colourCode.setExplicitFocusOrder(3);
        brightness.setExplicitFocusOrder(4);
        reset.setExplicitFocusOrder(8);
        dismiss.setExplicitFocusOrder(9);
        apply.setExplicitFocusOrder(10);
        reset.onClick=[this]{
            draft={};
            for (auto& picker:facePickers) picker.setSelectedId(1,dontSendNotification);
            refreshPreviewFonts();
            showColour();
        };
        dismiss.onClick=[this]{ exitDialog(); };
        apply.onClick=[this] {
            validateHex();
            if (!apply.isEnabled()) return;
            if (accepted && !accepted(draft)) {
                feedback.setText("Could not save the style. Try applying again.",dontSendNotification);
                feedback.setColour(Label::textColourId,Colour(themeWarning));
                return;
            }
            exitDialog();
        };
        for (Component* control:std::initializer_list<Component*>{
                &section,&colourCode,&wheel,&brightness,&feedback,&reset,&dismiss,&apply})
            addAndMakeVisible(control);
        refreshPreviewFonts();
        showColour();
        setSize(690,512);
    }
    bool checkEditor() {
        if (section.getNumItems()!=int(draft.colours.size()) || !wheel.isVisible() || !apply.isEnabled()) return false;
        colourCode.setText("#FFFFFF",false);
        validateHex();
        if (apply.isEnabled()) return false;
        colourCode.setText("#061827",false);
        validateHex();
        if (!apply.isEnabled() || draft.colours[0]!=0xff061827 || !brightness.getWantsKeyboardFocus()) return false;
        const auto oldValue=brightness.getValue();
        if (!brightness.keyPressed(KeyPress(KeyPress::rightKey)) || brightness.getValue()<=oldValue) return false;
        brightness.keyPressed(KeyPress(KeyPress::homeKey));
        wheel.changed(.65f,.74f);
        if (colourAt(selected)!=Colours::black) return false;
        brightness.keyPressed(KeyPress(KeyPress::rightKey));
        if (selectedHue!=.65f || selectedSaturation!=.74f) return false;
        brightness.setValue(.45,sendNotificationSync);
        const auto wasHue=selectedHue,wasSaturation=selectedSaturation;
        if (!wheel.keyPressed(KeyPress(KeyPress::rightKey)) || selectedHue<=wasHue ||
            !wheel.keyPressed(KeyPress(KeyPress::upKey)) || selectedSaturation<=wasSaturation)
            return false;
        reset.onClick();
        if (!apply.isEnabled() || draft.colours[0]!=0 || facePickers[0].getSelectedId()!=1) return false;
        validateHex();
        return draft.colours[0]==0;
    }
    ~AppearanceEditor() override { setLookAndFeel(nullptr); }

    void resized() override {
        auto content=getLocalBounds().reduced(25,20).withTrimmedTop(57);
        auto footer=content.removeFromBottom(40);
        apply.setBounds(footer.removeFromRight(120));
        dismiss.setBounds(footer.removeFromRight(96));
        reset.setBounds(footer.removeFromLeft(148));
        feedback.setBounds(content.removeFromBottom(29));
        auto left=content.removeFromLeft(268);
        section.setBounds(left.removeFromTop(34).reduced(-4,0));
        wheel.setBounds(left.removeFromTop(195).withSizeKeepingCentre(185,185));
        auto input=left.withTrimmedTop(14).removeFromTop(35);
        colourCode.setBounds(input.removeFromLeft(98).reduced(0,3));
        brightness.setBounds(input.withTrimmedLeft(11));
        content.removeFromLeft(25);
        content.removeFromTop(160);
        for (auto& picker:facePickers) {
            content.removeFromTop(17);
            picker.setBounds(content.removeFromTop(32).reduced(-4,0));
        }
    }
    void paint(Graphics& g) override {
        g.fillAll(ink());
        auto outer=getLocalBounds().reduced(25,20);
        look.text(g,"Customize appearance",outer.removeFromTop(35),32.f,pale(),true);
        look.text(g,base.name,outer.removeFromTop(24),17.f,quiet());
        auto frame=getLocalBounds().reduced(25,20).withTrimmedTop(61).withTrimmedLeft(293).withHeight(148);
        const auto colors=draft.effective(base);
        const auto surface=Colour(colors.surface);
        const auto light=AppearanceProfile::contrast(Colours::white,surface)>=4.5f?Colours::white:Colours::black;
        glassSurface(g,frame.toFloat(),Colour(colors.background),line(),11.f);
        auto chassis=frame.reduced(7);
        auto nav=chassis.removeFromLeft(52);
        g.setColour(Colour(colors.sidebar));
        g.fillRoundedRectangle(nav.toFloat(),5.f);
        auto icon=nav.withHeight(40).withSizeKeepingCentre(19,19);
        const auto navTint=AppearanceProfile::contrast(Colours::white,Colour(colors.sidebar))>=4.5f
            ? Colours::white : Colours::black;
        drawSourceGlyph(g,3,icon,navTint);
        chassis.removeFromLeft(7);
        glassSurface(g,chassis.toFloat(),surface,line(),6.f);
        auto sample=chassis.reduced(11,9);
        auto head=sample.removeFromTop(44);
        auto symbol=head.removeFromLeft(31);
        drawSourceGlyph(g,3,symbol.withSizeKeepingCentre(20,20),light);
        previewText(g,"Listening desk",FontRole::display,27.f,light,head);
        auto hint=sample.removeFromTop(25);
        previewText(g,"Music channel",FontRole::interfaceText,16.f,light,hint);
        auto readouts=sample.withHeight(40);
        for (size_t i=size_t(ColourRole::personal);i<size_t(ColourRole::count);++i) {
            auto item=readouts.removeFromLeft(readouts.getWidth()/int(size_t(ColourRole::count)-i)).reduced(2,4);
            const auto color=Colour(AppearanceProfile::colour(colors,i));
            g.setColour(Colour(colors.input));
            g.fillRoundedRectangle(item.toFloat(),5.f);
            auto tile=item.reduced(7,2);
            g.setColour(color);
            g.fillRoundedRectangle(tile.removeFromLeft(5).toFloat().reduced(0,3),2.f);
            tile.removeFromLeft(5);
            const auto value=tile.removeFromRight(39);
            previewText(g,AppearanceProfile::colourNames[i],FontRole::interfaceText,13.f,color,tile);
            previewText(g,i==size_t(ColourRole::personal)?"76%":"54%",FontRole::readout,15.f,color,value);
        }
        look.text(g,"Hex color",colourCode.getBounds().translated(0,-17).withHeight(16),13.f,quiet());
        look.text(g,"Brightness",brightness.getBounds().translated(2,-14).withHeight(16),13.f,quiet());
        for(size_t i=0;i<facePickers.size();++i)
            look.text(g,AppearanceProfile::fontNames[i],facePickers[i].getBounds().translated(4,-18).withHeight(18),14.f,quiet());
    }
};
}
