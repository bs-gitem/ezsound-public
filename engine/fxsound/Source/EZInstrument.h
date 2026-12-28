#pragma once
#include <JuceHeader.h>
#include <cmath>

namespace ezface {
using namespace juce;
inline Colour cyan(){ return Colour(0xff54f5e5); }
inline Colour violet(){ return Colour(0xffbba2ff); }
inline Colour pink(){ return Colour(0xffff739c); }
inline Colour channel(int index){
    const uint32 tones[]{0xff60f5d9,0xffa99aff,0xff78d3ff,0xfff3a8ff,0xffa6b6ff,0xff66f0e6,0xffffcd82,0xff91cafc};
    return Colour(tones[index % 8]);
}
inline void label(Graphics& g,const String& text,juce::Rectangle<float> box,float size,Colour c,
                  Justification align=Justification::centredLeft,bool bold=false){
    g.setColour(c);
    g.setFont(Font("Bahnschrift",size,bold?Font::bold:Font::plain));
    g.drawFittedText(text,box.toNearestInt(),align,1,.84f);
}
// Seven-segment glass readout. The unlit segments remain faintly visible.
inline void digit(Graphics& g,int n,float x,float y,float h,Colour colour){
    const int digits[]{0x3f,0x06,0x5b,0x4f,0x66,0x6d,0x7d,0x07,0x7f,0x6f};
    const int mask=n>=0 ? digits[n] : 0;
    const float w=h*.54f, thick=h*.086f;
    const float lines[][4]{{0,0,w,0},{w,0,w,h*.5f},{w,h*.5f,w,h},{0,h,w,h},
                           {0,h*.5f,0,h},{0,0,0,h*.5f},{0,h*.5f,w,h*.5f}};
    for(int i=0;i<7;++i){
        Point<float> a{x+lines[i][0],y+lines[i][1]},b{x+lines[i][2],y+lines[i][3]};
        auto dir=(b-a)/(b-a).getDistanceFromOrigin();
        auto edge=Point<float>(-dir.y,dir.x)*thick*.5f;
        a+=dir*thick*.38f;b-=dir*thick*.38f;
        auto aa=a+dir*thick*.6f,bb=b-dir*thick*.6f;
        Path p;p.startNewSubPath(a);p.lineTo(aa+edge);p.lineTo(bb+edge);p.lineTo(b);p.lineTo(bb-edge);p.lineTo(aa-edge);p.closeSubPath();
        g.setColour((mask&(1<<i))?colour:colour.withAlpha(.075f));g.fillPath(p);
    }
}
inline void knob(Graphics& g,Point<float> centre,float r,float value,Colour accent,float phase){
    const auto pi=MathConstants<float>::pi;
    const float start=-pi*.77f,end=pi*.77f,angle=start+(end-start)*value;
    auto at=[&](float radius,float rad){return centre.getPointOnCircumference(radius,rad);};
    for(int k=0;k<=32;++k){
        float a=start+(end-start)*k/32.f;
        g.setColour(k<=value*32.f?accent:Colour(0xff46506c));
        g.drawLine(Line<float>(at(r*(k%4==0?1.02f:1.07f),a),at(r*1.16f,a)),k%4==0?1.8f:1.1f);
    }
    auto arc=[&](float to,Colour c,float weight){
        Path p;p.addCentredArc(centre.x,centre.y,r*.94f,r*.94f,0,start,to,true);
        g.setColour(c);g.strokePath(p,PathStrokeType(weight,PathStrokeType::curved,PathStrokeType::rounded));
    };
    arc(end,Colour(0xff283044),r*.075f);
    arc(angle,accent.withAlpha(.13f),r*.17f);arc(angle,accent,r*.054f);
    auto disc=juce::Rectangle<float>(r*1.60f,r*1.60f).withCentre(centre);
    g.setColour(Colours::black.withAlpha(.62f));g.fillEllipse(disc.translated(0,r*.07f).expanded(2));
    ColourGradient rim(accent.interpolatedWith(Colour(0xfff2f8ff),.70f),disc.getX(),disc.getY(),
                       Colour(0xff141d30),disc.getRight(),disc.getBottom(),false);
    rim.addColour(.34,accent.interpolatedWith(Colour(0xff17233b),.61f));
    rim.addColour(.55,Colour(0xff263550));
    g.setGradientFill(rim);g.fillEllipse(disc);
    auto cap=disc.reduced(r*.105f);
    ColourGradient crystal(Colour(0xff637f9f),cap.getX(),cap.getY(),
                           Colour(0xff080e1c),cap.getRight(),cap.getBottom(),false);
    crystal.addColour(.45,Colour(0xff283e5d));
    g.setGradientFill(crystal);g.fillEllipse(cap);
    const auto glint=cap.reduced(r*.085f);
    g.setColour(Colour(0xff91b9e0).withAlpha(.22f));g.drawEllipse(glint,1.2f);
    auto tip=at(r*.71f,angle),tail=at(r*.34f,angle);
    g.setColour(accent.withAlpha(.18f));g.drawLine(Line<float>(tail,tip),r*.17f);
    g.setColour(Colour(0xffedfffc));g.drawLine(Line<float>(tail,tip),r*.064f);
    // A slow reflection sweeps the metal lip without changing the gain indication.
    float light=-1.25f+.24f*std::sin(phase);
    Path shine;shine.addCentredArc(centre.x,centre.y,r*.8f,r*.8f,0,light,light+.67f,true);
    g.setColour(Colours::white.withAlpha(.35f));g.strokePath(shine,PathStrokeType(1.1f));
}
inline void instrument(Graphics& g,juce::Rectangle<float> r,int index,const String& title,int gain,bool muted,bool routed,float phase){
    auto c=channel(index);
    const auto x=r.getX(),y=r.getY(),w=r.getWidth(),h=r.getHeight();
    const float scale=jlimit(.75f,1.4f,w/180.f);
    ColourGradient plate(Colour(0xff263656).interpolatedWith(c,.13f),x,y,
                         Colour(0xff101827),x+w,y+h,false);
    plate.addColour(.33,Colour(0xff1c2942));
    g.setGradientFill(plate);
    g.fillRoundedRectangle(r,13.f);
    g.setColour(c.withAlpha(.45f));g.drawRoundedRectangle(r.reduced(.6f),13.f,1.f);
    g.setColour(Colour(0xffe1f5ff).withAlpha(.17f));
    g.drawRoundedRectangle(r.reduced(2.5f),10.f,1.f);
    g.setColour(c);g.fillRoundedRectangle(x+14,y+1,32.f*scale,2.f,1.f);
    label(g,String(index+1).paddedLeft('0',2),{x+12,y+7,w*.25f,25},14*scale,c);
    label(g,title,{x+w*.22f,y+6,w*.78f-12,27},20*scale,Colour(0xfff1efff),Justification::centredRight,true);
    auto glass=juce::Rectangle<float>(x+10,y+h*.165f,w-20,h*.245f);
    ColourGradient display(Colour(0xff15243e),glass.getX(),glass.getY(),
                           Colour(0xff080e1b),glass.getX(),glass.getBottom(),false);
    g.setGradientFill(display);g.fillRoundedRectangle(glass,9.f);
    g.setColour(c.withAlpha(.31f));g.drawRoundedRectangle(glass,9.f,1.f);
    float dh=jmin(glass.getHeight()*.62f,glass.getWidth()*.246f),step=dh*.72f;
    float dx=glass.getCentreX()-1.48f*step,dy=glass.getCentreY()-dh*.5f;
    for(int i=0;i<3;++i){
        int d=i==0?(gain==100?1:-1):i==1?(gain>=10?(gain/10)%10:-1):gain%10;
        digit(g,d,dx+i*step,dy,dh,muted?pink():c);
    }
    label(g,"%",{glass.getRight()-24*scale,dy+dh*.5f,21*scale,dh*.55f},14*scale,c);
    auto centre=Point<float>(r.getCentreX(),y+h*.667f);
    float radius=jmin(w*.31f,h*.202f);
    knob(g,centre,radius,gain/100.f,c,phase);
    String state=!routed?"Unrouted":muted?"Muted":"Gain";
    label(g,state,{x,y+h*.843f,w,h*.118f},13.5f*scale,muted?pink():Colour(0xffaeb9d2),Justification::centred,true);
}
}
