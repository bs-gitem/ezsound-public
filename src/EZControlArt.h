#pragma once
#include <JuceHeader.h>
#include "EZTheme.h"
#include "ui/Character.h"

namespace ez {
using namespace juce;

inline File bundledArt(const String& relative) {
    return File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("assets").getChildFile(relative);
}

inline const std::array<juce::Image,7>& channelGlyphs() {
    static const auto images=[] {
        constexpr const char* names[]{"mic","gamepad-2","headphones","music-2","monitor","globe","cable"};
        std::array<juce::Image,7> out;
        for (size_t i=0;i<out.size();++i) {
            auto icon=XmlDocument::parse(bundledArt("lucide/"+String(names[i])+".svg"));
            if (!icon) continue;
            icon->setAttribute("stroke","#ffffff");
            if (auto drawable=Drawable::createFromSVG(*icon)) {
                out[i]=Image(Image::ARGB,64,64,true);
                Graphics buffer(out[i]);
                drawable->drawWithin(buffer,{0,0,64,64},RectanglePlacement::stretchToFit,1.f);
            }
        }
        return out;
    }();
    return images;
}

inline void drawSourceGlyph(Graphics& g,int index,juce::Rectangle<int> box,Colour tint) {
    const auto& glyph=channelGlyphs()[size_t(jlimit(0,6,index))];
    g.setColour(tint);
    if (glyph.isValid())
        g.drawImageWithin(glyph,box.getX(),box.getY(),box.getWidth(),box.getHeight(),
                          RectanglePlacement::centred,true);
    else
        g.drawEllipse(box.toFloat().reduced(4.f),1.5f);
}

inline void drawDialRunner(Graphics& g,Point<float> pivot,float radius,float angle,float value,
                            Colour,const Slider& slider) {
    if (!controlCharacters || !controlMotion || !slider.isEnabled() || radius<15.f ||
        (!slider.isMouseButtonDown() && !slider.hasKeyboardFocus(true))) return;
    const auto position=pivot.getPointOnCircumference(radius+5.f,angle);
    const auto clip=slider.getLocalBounds().toFloat().reduced(8.f);
    const Point<float> sprite(jlimit(clip.getX(),clip.getRight(),position.x),
                              jlimit(clip.getY(),clip.getBottom(),position.y));
    const Graphics::ScopedSaveState save(g);
    if (value<.5f)
        g.addTransform(AffineTransform::scale(-1.f,1.f).translated(2.f*sprite.x,0.f));
    ui::Character::draw(g,themeIds[size_t(themeIndex)],ui::Character::Pose::walk,int(value*24.f),sprite,1.f);
}
}
