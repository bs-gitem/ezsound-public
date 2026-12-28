#pragma once
#include <algorithm>
#include "EZNativeWindow.h"
#include "../EZStyle.h"

// The canvas is owned by its panel throughout docking, floating, and resizing.
class BJPanel : public Component {
    class Stage final : public Component {
    public:
        Component canvas;
        const int designWidth, designHeight;
        const bool fluid;
        // Set by the owner: the panel then fills its area and this places the children.
        std::function<void(juce::Rectangle<int>)> layout;
        Stage(int w, int h, bool useWholeArea)
            : designWidth(w), designHeight(h), fluid(useWholeArea) {
            addAndMakeVisible(canvas);
            canvas.setSize(w,h);
            setSize(w,h);
        }
        void resized() override {
            if (getWidth() <= 0 || getHeight() <= 0) return;
            if (layout) {
                canvas.setBounds(getLocalBounds());
                layout(canvas.getLocalBounds());
                return;
            }
            if (fluid) {
                canvas.setBounds(getLocalBounds());
                for (auto* child : canvas.getChildren())
                    child->setBounds(canvas.getLocalBounds());
                return;
            }
            const float scale = jmin(float(getWidth()) / designWidth, float(getHeight()) / designHeight);
            const float x = (getWidth() - designWidth * scale) * 0.5f;
            const float y = (getHeight() - designHeight * scale) * 0.5f;
            canvas.setTransform(AffineTransform::scale(scale).translated(x,y));
        }
    };
    class Window final : public DocumentWindow {
        BJPanel& panel;
    public:
        Window(BJPanel& owner) : DocumentWindow({},ez::ink(),allButtons,false),panel(owner){
            setUsingNativeTitleBar(true);setResizable(true,false);setResizeLimits(260,120,5000,3600);
            setLookAndFeel(&owner.getLookAndFeel()); // EZS-002: a top-level window gets the default look-and-feel; keep the studio theme
        }
        ~Window() override{setLookAndFeel(nullptr);}
        void closeButtonPressed() override{panel.dock();}
    };
    Stage stage;
    TextButton detach{"Pop out"};
    std::unique_ptr<Window> floating;
    const std::optional<ez::ui::Channel> tint;
    int minimumFloatWidth = 260, minimumFloatHeight = 120;
    bool inlineTitle = false;   // one-row panels put their name left of the controls
    static constexpr int titleWidth = 120, detachWidth = 73;
    // A fluid stage (the analyzer) draws its own card and title row, so it takes the whole panel.
    juce::Rectangle<int> stageBounds() const {
        if (stage.fluid) return getLocalBounds();
        return inlineTitle ? getLocalBounds().withTrimmedLeft(titleWidth).withTrimmedRight(detachWidth).reduced(0,6)
                           : getLocalBounds().withTrimmedTop(26).reduced(8,0).withTrimmedBottom(6);
    }
public:
    BJPanel(String name,int w,int h,std::optional<ez::ui::Channel> channel={})
        :Component(name),stage(w,h,name == "Analyzer"),tint(channel){
        addAndMakeVisible(stage);addAndMakeVisible(detach);
        detach.setTitle("Pop out "+name);
        detach.onClick=[this]{if(stage.getParentComponent()==this)open();else dock();};
    }
    ~BJPanel(){if(floating)floating->clearContentComponent();}
    void add(Component& c,int x,int y,int w,int h){stage.canvas.addAndMakeVisible(c);c.setBounds(x,y,w,h);}
    void setLayout(std::function<void(juce::Rectangle<int>)> fill,bool titleLeft=false){
        inlineTitle=titleLeft;stage.layout=std::move(fill);
        stage.canvas.setTransform({});resized();stage.resized();   // the stage may already have this size
    }
    void setMinimumFloatSize(int w, int h) { minimumFloatWidth=w; minimumFloatHeight=h; }
    bool isDetached() const { return floating && floating->isVisible(); }
    DocumentWindow* floatingWindow() const { return floating.get(); } // EZS-002 check
    void open(){
        if(!floating)floating=std::make_unique<Window>(*this);
        if(!floating->isVisible()){
            floating->setContentNonOwned(&stage,false);
            floating->setResizeLimits(minimumFloatWidth,minimumFloatHeight,5000,3600);
            floating->centreAroundComponent(this,(std::max)({360,minimumFloatWidth,stage.canvas.getWidth()}),
                                             (std::max)({180,minimumFloatHeight,stage.canvas.getHeight()+35}));
            if (!floating->isOnDesktop())
                ez::createNativeWindow(*floating, "EZ Sound - " + getName());
            floating->setVisible(true);
        }
        floating->toFront(true);detach.setButtonText("Dock");repaint();
    }
    void dock(){
        if(!floating)return;
        floating->setVisible(false);floating->clearContentComponent();
        addAndMakeVisible(stage);detach.toFront(false);detach.setButtonText("Pop out");resized();repaint();
    }
    void resized() override{
        if(stage.fluid) detach.setBounds(getWidth()-79,6,65,22);
        else detach.setBounds(getWidth()-77,inlineTitle?(getHeight()-22)/2:4,65,inlineTitle?22:20);
        if(stage.getParentComponent()==this)stage.setBounds(stageBounds());
    }
    void paint(Graphics& g) override{
        if(stage.fluid && stage.getParentComponent()==this) return;   // one card only
        const auto b=getLocalBounds().toFloat();
        const auto tokens=ez::themedTokens();
        if(tint)ez::ui::paintTintedPanel(g,b,tokens,*tint);
        else ez::ui::paintCutPanel(g,b,14.f,ez::panel(),ez::controlLine(),1.f);
        g.setFont(ez::themedFont(16.f,ez::FontRole::display));g.setColour(ez::pale());
        if(inlineTitle)g.drawFittedText(getName(),14,0,titleWidth-18,getHeight(),Justification::centredLeft,2);
        else g.drawText(getName(),16,3,getWidth()-99,22,Justification::centredLeft);
        if(stage.getParentComponent()!=this){
            g.setFont(ez::themedFont(14.f,ez::FontRole::interfaceText));g.setColour(ez::quiet());
            g.drawText("Open in its own window",stageBounds(),Justification::centred);
        }
    }
};
