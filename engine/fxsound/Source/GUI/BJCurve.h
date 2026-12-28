#pragma once
#include "FxController.h"
#include "../EZStyle.h"
#include <cmath>
#include <vector>

class BJCurve : public Component {
    FxController& controller=FxController::getInstance();
    int focus=0,from=-1;
    float fromGain=0;
    static constexpr int margin=29;
    int count()const{return controller.getNumEqBands();}
    float xFor(int band)const{
        float hz=jlimit(20.f,24000.f,controller.getEqBandFrequency(band));
        return margin+std::log(hz/20.f)/std::log(1200.f)*jmax(1,getWidth()-2*margin);
    }
    int col(int x)const{
        int best=0;
        for(int b=1;b<count();++b)if(std::abs(x-xFor(b))<std::abs(x-xFor(best)))best=b;
        return best;
    }
    float yFor(float gain)const{return 30+(12-gain)*(getHeight()-59)/24.f;}
    float gainFor(float y)const{return jlimit(-12.f,12.f,std::round(10.f*(12-(y-30)*24.f/jmax(1,getHeight()-59)))/10.f);}
    void set(int b,float v){
        if(b>=0 && b<count() && controller.getEqBandBoostCut(b)!=v)controller.setEqBandBoostCut(b,v);
    }
    void stroke(const MouseEvent& e){
        if(count()<1)return;
        const int to=col(e.x);const float gain=gainFor(float(e.y));
        if(from<0 || from==to)set(to,gain);
        else{
            const int step=to>from?1:-1;
            for(int b=from+step;;b+=step){
                set(b,std::round(10.f*(fromGain+(gain-fromGain)*(xFor(b)-xFor(from))/jmax(.001f,std::abs(xFor(to)-xFor(from)))*step))/10.f);
                if(b==to)break;
            }
        }
        from=focus=to;fromGain=gain;repaint();
    }
public:
    std::function<void()> checkpoint;
    BJCurve(){setWantsKeyboardFocus(true);setName("Graphic equalizer curve");setTitle(getName());setMouseCursor(MouseCursor::CrosshairCursor);}
    void mouseDown(const MouseEvent& e) override{if(checkpoint)checkpoint();from=-1;grabKeyboardFocus();stroke(e);}
    void mouseDoubleClick(const MouseEvent& e) override{set(col(e.x),0.f);repaint();}
    void mouseDrag(const MouseEvent& e) override{stroke(e);}
    void mouseMove(const MouseEvent& e) override{focus=col(e.x);repaint();}
    bool keyPressed(const KeyPress& key) override{
        const int k=key.getKeyCode();
        if(count()<1)return false;
        focus=jlimit(0,count()-1,focus);
        if(k==KeyPress::leftKey || k==KeyPress::rightKey)focus=jlimit(0,count()-1,focus+(k==KeyPress::leftKey?-1:1));
        else if(k==KeyPress::upKey || k==KeyPress::downKey || k==KeyPress::deleteKey){
            const auto oldGain=controller.getEqBandBoostCut(focus);
            const auto nextGain=k==KeyPress::deleteKey?0.f:jlimit(-12.f,12.f,
                oldGain+(k==KeyPress::upKey?1.f:-1.f)*(key.getModifiers().isShiftDown()?.1f:1.f));
            if (nextGain!=oldGain) {
                if (checkpoint) checkpoint();
                set(focus,nextGain);
            }
        }else return false;
        repaint();return true;
    }
    void paint(Graphics& g) override{
        const auto tokens=ez::themedTokens();
        const auto trace=tokens.channel(ez::ui::Channel::system).line;
        g.fillAll(ez::well());
        const int n=count();if(n<1)return;
        focus=jlimit(0,n-1,focus);
        g.setFont(12.f);
        for(int db:{-12,-6,0,6,12}){
            float y=yFor(float(db));
            g.setColour(db==0?ez::quiet():ez::controlLine().withAlpha(.35f));
            g.drawHorizontalLine(roundToInt(y),margin,float(getWidth()-margin));
            g.setColour(ez::quiet());g.drawText((db>0?"+":"")+String(db),1,roundToInt(y)-8,23,16,Justification::centredRight);
        }
        String readout=String(controller.getEqBandFrequency(focus),0)+" Hz    "+String(controller.getEqBandBoostCut(focus),1)+" dB";
        g.setColour(ez::pale());g.drawText(readout,margin,0,220,24,Justification::centredLeft);
        g.setColour(ez::quiet());g.drawFittedText("Draw curve   /   Shift + arrow: 0.1 dB",250,0,jmax(0,getWidth()-268),24,Justification::centredRight,1);
        Path line;
        for(int i=0;i<n;++i){
            const float x=xFor(i),y=yFor(controller.getEqBandBoostCut(i));
            if(i==0)line.startNewSubPath(x,y);else line.lineTo(x,y);
            if(i%jmax(1,n/9)==0 || i==n-1){
                float f=controller.getEqBandFrequency(i);
                String hz=f>=1000?String(f/1000.f,f<2000?1:0)+"k":String(f,0);
                g.drawText(hz,roundToInt(x)-21,getHeight()-23,42,18,Justification::centred);
            }
        }
        auto fill=line;fill.lineTo(xFor(n-1),yFor(-12));fill.lineTo(xFor(0),yFor(-12));fill.closeSubPath();
        g.setGradientFill(ColourGradient(trace.withAlpha(.45f),0,yFor(12),trace.withAlpha(.03f),0,yFor(-12),false));g.fillPath(fill);
        g.setColour(trace);g.strokePath(line,PathStrokeType(2.5f));
        for(int i=0;i<n;++i){
            g.setColour(i==focus?tokens.channel(ez::ui::Channel::music).line:trace);
            float r=i==focus?5.f:2.5f;
            g.fillEllipse(xFor(i)-r,yFor(controller.getEqBandBoostCut(i))-r,2*r,2*r);
        }
    }
};
