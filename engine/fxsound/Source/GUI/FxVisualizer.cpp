/*
FxSound
Copyright (C) 2025  FxSound LLC

Contributors:
    www.theremino.com (2025)

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "FxVisualizer.h"
#include "FxController.h"
#include "FxTheme.h"
#include "BJAnalyzer.h"
#include "BJPanel.h"
#include "../EZStyle.h"
#include <algorithm>
#include <windows.h>

FxVisualizer::FxVisualizer(){
    setOpaque(false);
    modePicker.setName("Analyzer view");
    modePicker.setTitle("Analyzer view");
    modePicker.addItemList(StringArray{"Neon spectrum","3D frequency waterfall","Aurora","Cyber orb",
                                       "Stereo oscilloscope","Spectrogram","Stereo vectorscope","LED peak meter",
                                       "Harmonic Compass","Prism Tiles","Peak Horizon","Band Loom"},1);
    applyTheme();
    modePicker.onChange=[this]{setMode(modePicker.getSelectedItemIndex());};
    addAndMakeVisible(modePicker);
    setMode(mode);
    setSize(WIDTH,HEIGHT);
    readMotionPreference();
    setMouseCursor(MouseCursor::PointingHandCursor);
    start();
    reset();
}
int FxVisualizer::frameRate() const { return animated && !reducedMotion ? 30 : 10; }
void FxVisualizer::start(){animated=true;startTimerHz(frameRate());}
void FxVisualizer::pause(){animated=false;startTimerHz(frameRate());}
void FxVisualizer::applyMotionPreference(bool enabled) {
    if (reducedMotion == !enabled) return;
    reducedMotion = !enabled;
    startTimerHz(frameRate());
    repaint();
}
void FxVisualizer::readMotionPreference() {
    BOOL enabled=FALSE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0))
        applyMotionPreference(enabled!=FALSE);
}
void FxVisualizer::reset(){
    values.fill(0);peaks.fill(0);for(auto& row:trail)row.fill(0);frame={};head=0;
    unchangedRows=int(trail.size());
    repaint();
}
void FxVisualizer::enablementChanged(){if(isEnabled())start();else{reset();pause();}}
void FxVisualizer::loadTokens(){
    if(tokens.id==ez::theme().id && shownColours==ez::customAppearance.colours) return;
    tokens=ez::themedTokens();
    shownColours=ez::customAppearance.colours;
}
void FxVisualizer::applyTheme(){
    loadTokens();
    modePicker.setColour(ComboBox::backgroundColourId,tokens.panel);
    modePicker.setColour(ComboBox::textColourId,tokens.textMain);
    modePicker.setColour(ComboBox::outlineColourId,tokens.edge);
    modePicker.setColour(ComboBox::focusedOutlineColourId,tokens.focus);
    modePicker.setColour(ComboBox::arrowColourId,tokens.textDim);
}
void FxVisualizer::lookAndFeelChanged(){applyTheme();repaint();}
void FxVisualizer::calcGradient(){applyTheme();repaint();}
void FxVisualizer::mouseDown(const MouseEvent&){setMode((mode+1)%modeCount);}

void FxVisualizer::timerCallback(){
    if(held || !isShowing())return;
    const auto now=Time::getMillisecondCounterHiRes();
    if (now>=nextMotionPoll) {
        nextMotionPoll=now+1000;
        readMotionPreference();
    }
    std::array<float,31> input{};
    BJAnalyzerFrame next{};
    if (isEnabled()) {
        Array<float> bands;
        auto& controller=FxController::getInstance();
        controller.getSpectrumBandValues(bands);
        for(int i=0;i<31;++i) input[i]=bands[i];
        next=frame;
        controller.getListeningAnalyzerFrame(next);
    }
    if(advance(input,next)) repaint();
}

bool FxVisualizer::advance(const std::array<float,31>& bands,const BJAnalyzerFrame& next)
{
    const auto snap=[](float value,float floor){return std::abs(value)<floor?0.f:value;};
    auto nextValues=values, nextPeaks=peaks;
    for(int i=0;i<31;++i){
        const float value=snap(jlimit(0.f,1.f,bands[i]),.002f);
        nextValues[i]=reducedMotion ? value : snap(jmax(value,values[i]*0.86f),.002f);
        nextPeaks[i]=reducedMotion ? value : jmax(nextValues[i],peaks[i]-0.012f);
    }
    auto clean=next;
    for(auto& pair:clean.points) for(auto& sample:pair) sample=snap(sample,.001f);
    for(auto& peak:clean.peak) peak=snap(peak,.001f);
    bool changed=nextValues!=values || nextPeaks!=peaks || clean.points!=frame.points || clean.peak!=frame.peak;
    values=nextValues;peaks=nextPeaks;frame=clean;
    if(reducedMotion){
        // No moving history: every row is the present reading.
        for(auto& row:trail) if(row!=values){row=values;changed=true;}
        unchangedRows=int(trail.size());
        return changed;
    }
    const int rows=int(trail.size());
    unchangedRows=values==trail[(head+rows-1)%rows] ? jmin(unchangedRows,rows)+1 : 0;
    trail[head]=values;
    head=(head+1)%rows;
    return changed || (usesHistory() && unchangedRows<=rows);
}

bool FxVisualizer::usesHistory() const { return mode==1 || mode==2 || mode==5 || mode==10 || mode==11; }

bool FxVisualizer::idle() const
{
    const auto zero=[](float value){return value==0.f;};
    const auto silent=[&](const auto& row){return std::all_of(row.begin(),row.end(),zero);};
    return silent(values) && silent(peaks) && silent(frame.peak)
        && std::all_of(frame.points.begin(),frame.points.end(),silent)
        && (!usesHistory() || std::all_of(trail.begin(),trail.end(),silent));
}

const char* FxVisualizer::modeKey(int index)
{
    static constexpr const char* keys[]{"spectrum","waterfall","aurora","orb","oscilloscope","spectrogram","vectorscope","peak_meter",
                                        "compass","prism","horizon","loom"};
    return keys[jlimit(0,modeCount-1,index)];
}

void FxVisualizer::setMode(int next)
{
    mode=jlimit(0,modeCount-1,next);
    modePicker.setSelectedId(mode+1,dontSendNotification);
    repaint();
}

void FxVisualizer::resized()
{
    auto header=getLocalBounds().removeFromTop(34).reduced(8,3);
    if(docked()) header.removeFromRight(jmin(popOutRoom,header.getWidth()));
    modePicker.setBounds(header.withTrimmedLeft(jmax(0,header.getWidth()-186)));
}

bool FxVisualizer::docked() const { return findParentComponentOfClass<BJPanel>()!=nullptr; }
void FxVisualizer::parentHierarchyChanged(){resized();repaint();}

juce::Rectangle<float> FxVisualizer::plotArea() const
{
    const auto area=getLocalBounds().toFloat();
    return area.withTrimmedTop(37.f).withTrimmedBottom(area.getHeight()>=170.f?22.f:6.f).reduced(10.f,0.f);
}

namespace {
// The card colour of each view, as in the approved pictures.
ez::ui::Channel modeChannel(int mode)
{
    using C=ez::ui::Channel;
    static constexpr C channels[]{C::system,C::browser,C::chat,C::game,C::system,C::music,C::browser,C::system,
                                  C::system,C::browser,C::chat,C::game};
    return channels[jlimit(0,FxVisualizer::modeCount-1,mode)];
}
juce::Point<float> prismCentre(juce::Rectangle<float> plot,int band)
{
    const int row=band/11;
    const float cell=plot.getWidth()/11.5f;
    return {plot.getX()+cell*(.5f+float(band%11)+(row==1?.25f:0.f)),plot.getY()+plot.getHeight()*(float(row)+.5f)/3.f};
}
Path diamond(juce::Point<float> c,float rx,float ry)
{
    Path p;p.startNewSubPath(c.x,c.y-ry);p.lineTo(c.x+rx,c.y);p.lineTo(c.x,c.y+ry);p.lineTo(c.x-rx,c.y);p.closeSubPath();
    return p;
}
juce::Point<float> ray(juce::Point<float> centre,float rx,float ry,int index,int count)
{
    const float angle=MathConstants<float>::twoPi*float(index)/float(count)-MathConstants<float>::halfPi;
    return {centre.x+rx*std::cos(angle),centre.y+ry*std::sin(angle)};
}
}

void FxVisualizer::paintStill(Graphics& g) const
{
    const auto area=getLocalBounds().toFloat();
    const auto channel=modeChannel(mode);
    const auto& colours=tokens.channel(channel);
    ez::ui::paintTintedPanel(g,area,tokens,channel);
    auto header=area.withHeight(34.f).reduced(14.f,0.f);
    header.removeFromRight(jmin(190.f+(docked()?float(popOutRoom):0.f),header.getWidth()));
    g.setColour(tokens.textMain);
    // A person's own font wins over the theme face.
    const auto& fonts=ez::customAppearance.fonts;
    g.setFont(fonts[size_t(ez::FontRole::display)] ? ez::themedFont(17.f,ez::FontRole::display) : tokens.header(17.f));
    const String cardName("Analyzer");
    auto title=header;
    g.drawFittedText(cardName,title.removeFromLeft(jmin(title.getWidth(),g.getCurrentFont().getStringWidthFloat(cardName)+12.f))
                                  .toNearestInt(),Justification::centredLeft,1);
    g.setColour(colours.text);
    g.drawFittedText(modePicker.getItemText(mode),title.toNearestInt(),Justification::centredLeft,1);
    if(header.getWidth()>=300.f)
        ez::ui::paintCircuitTrace(g,{header.getRight()-96.f,14.f},84.f,7.f,colours.line.withAlpha(.6f),1.f);

    const auto plot=plotArea();
    if (plot.getWidth()<20 || plot.getHeight()<12) return;
    g.setColour(tokens.well);g.fillRect(plot);
    g.setColour(colours.line.withAlpha(.75f));g.drawRect(plot,1.f);

    const auto guide=tokens.edge.withAlpha(.24f);
    const auto centre=plot.getCentre();
    g.setColour(guide);
    if(mode==3 || mode==6 || mode==8){
        const float rx=(mode==8?plot.getWidth():plot.getHeight())*.47f, ry=plot.getHeight()*.47f;
        for(int ring=1;ring<=4;++ring)
            g.drawEllipse(juce::Rectangle<float>(rx*ring*.5f,ry*ring*.5f).withCentre(centre),1.f);
        const int spokes=mode==8?31:mode==3?12:8;
        for(int i=0;i<spokes;++i) g.drawLine({centre,ray(centre,rx,ry,i,spokes)},1.f);
    } else if(mode==9){
        const float rx=plot.getWidth()/11.5f*.42f, ry=jmin(plot.getHeight()/3.f*.42f,rx);
        for(int band=0;band<31;++band) g.strokePath(diamond(prismCentre(plot,band),rx,ry),PathStrokeType(1.f));
    } else if(mode!=5){
        for(int line=1;line<12;++line)
            g.drawVerticalLine(roundToInt(plot.getX()+plot.getWidth()*line/12.f),plot.getY(),plot.getBottom());
        for(int line=1;line<6;++line)
            g.drawHorizontalLine(roundToInt(plot.getY()+plot.getHeight()*line/6.f),plot.getX(),plot.getRight());
    }

    if(area.getHeight()<170.f) return;
    static constexpr const char* left[]{"20 Hz","20 Hz","20 Hz","31 bands","Time","Older","L - R","-60 dBFS",
                                        "31 frequency rays","20 Hz","Older","Older"};
    static constexpr const char* right[]{"20 kHz","20 kHz","20 kHz","Low to high","L / R","Now","L + R","0 dBFS",
                                         "20 Hz - 20 kHz","20 kHz","Now","Now"};
    const auto footer=juce::Rectangle<float>(plot.getX(),plot.getBottom()+2.f,plot.getWidth(),18.f).toNearestInt();
    g.setColour(tokens.textDim);
    g.setFont(fonts[size_t(ez::FontRole::readout)] ? ez::themedFont(12.f,ez::FontRole::readout) : tokens.ui(12.f));
    if(mode<=2 && plot.getWidth()>=360.f){
        static constexpr const char* ticks[]{"20 Hz","60 Hz","200 Hz","630 Hz","2 kHz","6.3 kHz","20 kHz"};
        const auto span=plot.reduced(3.f);   // the signal's own width: one tick every five bands
        for(int i=0;i<7;++i){
            const float x=span.getX()+span.getWidth()*float(i)/6.f;
            g.drawVerticalLine(roundToInt(x),plot.getBottom()+1.f,plot.getBottom()+5.f);
            const auto label=juce::Rectangle<float>(52.f,15.f).withPosition(
                jlimit(plot.getX(),plot.getRight()-52.f,x-26.f),plot.getBottom()+5.f);
            g.drawText(ticks[i],label.toNearestInt(),i==0?Justification::centredLeft:i==6?Justification::centredRight
                                                                                          :Justification::centred);
        }
        return;
    }
    g.drawText(left[mode],footer,Justification::centredLeft);
    g.drawText(right[mode],footer,Justification::centredRight);
}

void FxVisualizer::paint(Graphics& g)
{
    loadTokens();
    const float pixels=g.getInternalContext().getPhysicalPixelScaleFactor();
    const auto& fonts=ez::customAppearance.fonts;
    const auto wanted=tokens.id+"|"+getLocalBounds().toString()+"|"+String(pixels)+"|"+String(mode)+"|"+tokens.colourKey()+(docked()?"|docked":"|own")
        +"|"+String(fonts[size_t(ez::FontRole::display)])+"|"+String(fonts[size_t(ez::FontRole::readout)]);
    if(getWidth()<=0 || getHeight()<=0) return;
    if(wanted!=stillKey){
        stillKey=wanted;
        still=Image(Image::ARGB,jmax(1,roundToInt(getWidth()*pixels)),jmax(1,roundToInt(getHeight()*pixels)),true);
        Graphics art(still);
        art.addTransform(AffineTransform::scale(pixels));
        paintStill(art);
    }
    g.drawImage(still,getLocalBounds().toFloat());
    const auto plot=plotArea().reduced(3.f);
    if (plot.getWidth()<20 || plot.getHeight()<12 || (idle() && mode!=7)) return;
    const Graphics::ScopedSaveState save(g);
    g.reduceClipRegion(plot.getSmallestIntegerContainer());
    paintSignal(g,plot);
}

void FxVisualizer::paintSignal(Graphics& g,juce::Rectangle<float> plot) const
{
    const auto gradient=tokens.analyzerGradient(plot.getTopLeft(),plot.getTopRight());
    const auto colourAt=[&](float position){return gradient.getColourAtPosition(jlimit(0.f,1.f,position));};
    const auto palette=[&](int band){return colourAt(float(band)/30.f);};
    const auto first=tokens.analyzer[1], second=tokens.analyzer[2];
    const int rows=int(trail.size());
    // age 0 is the newest row
    const auto row=[&](int age)->const std::array<float,31>& {return trail[(head+rows-1-age)%rows];};
    const auto bandX=[&](int band){return plot.getX()+plot.getWidth()*band/30.f;};
    const auto centre=plot.getCentre();

    if (mode==0) {
        constexpr int cells=17;
        const float step=plot.getWidth()/31.f, cell=plot.getHeight()/cells;
        for (int band=0;band<31;++band) {
            const float x=plot.getX()+step*band, width=jmax(1.f,step-3.f);
            const int lit=roundToInt(values[band]*cells);
            for (int k=0;k<cells;++k) {
                g.setColour(k<lit?palette(band):palette(band).withAlpha(.14f));
                g.fillRect(x,plot.getBottom()-cell*(k+1),width,jmax(1.f,cell-2.f));
            }
            if (peaks[band]>0.f) {
                g.setColour(tokens.textMain);
                g.fillRect(x,plot.getBottom()-jmax(2.f,peaks[band]*plot.getHeight()),width,2.f);
            }
        }
    } else if (mode==1) {
        constexpr int layers=12;
        for (int layer=layers-1;layer>=0;--layer) {
            const float age=float(layer)/(layers-1);
            const auto& bands=row(layer*3);
            const float base=plot.getBottom()-plot.getHeight()*.44f*age;
            Path ridge;
            for (int band=0;band<31;++band) {
                const float x=plot.getX()+plot.getWidth()*(.11f*age+(1.f-.22f*age)*band/30.f);
                const float y=base-plot.getHeight()*.52f*bands[band];
                if (band==0) ridge.startNewSubPath(x,y); else ridge.lineTo(x,y);
            }
            const auto colour=first.interpolatedWith(second,age);
            auto fill=ridge;
            fill.lineTo(plot.getRight()-plot.getWidth()*.11f*age,base);
            fill.lineTo(plot.getX()+plot.getWidth()*.11f*age,base);
            fill.closeSubPath();
            g.setColour(tokens.well.interpolatedWith(colour,.28f).withAlpha(.9f));
            g.fillPath(fill);
            g.setColour(colour.withAlpha(1.f-.6f*age));
            g.strokePath(ridge,PathStrokeType(layer==0?2.f:1.f));
        }
    } else if (mode==2) {
        // Ridge above and its mirror below the middle line, then older ridges as fine threads.
        const auto ridgeOf=[&](const std::array<float,31>& bands,float height) {
            Path path;
            Point<float> previous;
            for (int band=0;band<31;++band) {
                const Point<float> next(bandX(band),centre.y-height*std::sqrt(bands[band]));
                if (band==0) path.startNewSubPath(next);
                else {
                    const float mid=(next.x+previous.x)*.5f;
                    path.cubicTo(mid,previous.y,mid,next.y,next.x,next.y);
                }
                previous=next;
            }
            return path;
        };
        const float reach=plot.getHeight()*.47f;
        for (const float side:{1.f,-1.f}) {
            const auto ridge=ridgeOf(row(0),reach*side);
            auto fill=ridge;
            fill.lineTo(plot.getRight(),centre.y);fill.lineTo(plot.getX(),centre.y);fill.closeSubPath();
            auto soft=gradient;soft.multiplyOpacity(.22f);
            g.setGradientFill(soft);g.fillPath(fill);
            g.setGradientFill(gradient);g.strokePath(ridge,PathStrokeType(2.f,PathStrokeType::curved));
        }
        for (int band=0;band<31;++band) {
            const float height=reach*std::sqrt(row(0)[band]);
            if (height<=0.f) continue;
            g.setColour(palette(band).withAlpha(.6f));
            for (const float side:{1.f,-1.f})
                g.drawLine(bandX(band),centre.y-side*(height-6.f),bandX(band),centre.y-side*(height+6.f),1.5f);
        }
        for (int age=1;age<=4;++age) {
            g.setColour(tokens.textMain.withAlpha(.45f-.08f*age));
            g.strokePath(ridgeOf(row(age*5),reach*.4f*(age%2==0?1.f:-1.f)),PathStrokeType(1.f,PathStrokeType::curved));
        }
    } else if (mode==3) {
        for (int shell=0;shell<3;++shell) {
            const float scale=1.f-.3f*shell;
            const float radius=plot.getHeight()*.3f*scale;
            Path contour;
            for (int point=0;point<62;++point) {
                const int band=point<31?point:61-point;
                const float reach=radius*(.7f+.85f*values[band]);
                const auto position=ray(centre,reach,reach,point,62);
                if (point==0) contour.startNewSubPath(position); else contour.lineTo(position);
            }
            contour.closeSubPath();
            const auto colour=shell==1?second:first;
            g.setColour(colour.withAlpha(.16f));g.fillPath(contour);
            g.setColour(colour);g.strokePath(contour,PathStrokeType(shell==0?2.f:1.4f));
        }
        g.setColour(tokens.textMain);g.fillEllipse(juce::Rectangle<float>(6.f,6.f).withCentre(centre));
    } else if (mode==4) {
        for (int lane=0;lane<2;++lane) {
            Path wave;
            for (int point=0;point<BJAnalyzerFrame::pointCount;++point) {
                const float x=plot.getX()+22.f+(plot.getWidth()-26.f)*point/(BJAnalyzerFrame::pointCount-1);
                const float y=plot.getY()+plot.getHeight()*(.25f+.5f*lane
                                            -.23f*jlimit(-1.f,1.f,frame.points[point][lane]));
                if (point==0) wave.startNewSubPath(x,y); else wave.lineTo(x,y);
            }
            const auto colour=lane==0?first:second;
            g.setColour(colour.withAlpha(.25f));g.strokePath(wave,PathStrokeType(6.f));
            g.setColour(colour);g.strokePath(wave,PathStrokeType(1.8f));
            g.setColour(tokens.textMain);g.setFont(tokens.ui(12.f));
            g.drawText(lane==0?"L":"R",juce::Rectangle<float>(plot.getX()+4.f,plot.getY()+plot.getHeight()*(.25f+.5f*lane)-7.f,16.f,14.f),
                       Justification::centredLeft);
        }
    } else if (mode==5) {
        const float column=plot.getWidth()/float(rows);
        const float height=plot.getHeight()/31.f;
        for (int t=0;t<rows;++t) {
            const auto& bands=row(rows-1-t);
            for (int band=0;band<31;++band) {
                if (bands[band]<=0.f) continue;
                g.setColour(tokens.well.interpolatedWith(palette(band),bands[band]));
                g.fillRect(plot.getX()+column*t,plot.getBottom()-height*(band+1),jmax(1.f,column-1.f),jmax(1.f,height-1.f));
            }
        }
    } else if (mode==6) {
        const float scale=plot.getHeight()*.47f;
        Path trace;
        for (int i=0;i<BJAnalyzerFrame::pointCount;++i) {
            const auto& pair=frame.points[i];
            const float x=centre.x+scale*jlimit(-1.f,1.f,(pair[0]-pair[1])*.5f);
            const float y=centre.y-scale*jlimit(-1.f,1.f,(pair[0]+pair[1])*.5f);
            if (i==0) trace.startNewSubPath(x,y); else trace.lineTo(x,y);
        }
        g.setColour(second);g.strokePath(trace,PathStrokeType(4.f));
        g.setColour(first);g.strokePath(trace,PathStrokeType(1.5f));
        g.setColour(tokens.textMain);g.fillEllipse(juce::Rectangle<float>(5.f,5.f).withCentre(centre));
    } else if (mode==7) {
        const float laneHeight=plot.getHeight()*.5f;
        for (int lane=0;lane<2;++lane) {
            const float amplitude=frame.peak[lane];
            const float db=amplitude>0.f?20.f*std::log10(amplitude):-60.f;
            const float level=jlimit(0.f,1.f,(db+60.f)/60.f);
            const float step=jmax(1.f,(plot.getWidth()-106.f)/24.f);
            const float y=plot.getY()+lane*laneHeight+2.f;
            g.setColour(tokens.textMain);g.setFont(tokens.ui(13.f));
            g.drawText(lane==0?"L":"R",juce::Rectangle<float>(plot.getX()+2.f,y,16.f,laneHeight-4.f),Justification::centredLeft);
            for (int led=0;led<24;++led) {
                const auto active=led==23?tokens.meterClip:led>=19?tokens.meterHigh:tokens.meterLow;
                g.setColour(level>float(led)/24.f?active:active.withAlpha(.16f));
                g.fillRoundedRectangle(plot.getX()+22.f+led*step,y,jmax(1.f,step-2.f),jmax(1.f,laneHeight-5.f),1.5f);
            }
            g.setColour(tokens.textMain);g.setFont(tokens.mono(12.f));
            const auto label=amplitude>=1.f?String("CLIP"):amplitude>0.f?String(db,1)+" dBFS":String("-inf dBFS");
            g.drawFittedText(label,juce::Rectangle<float>(plot.getRight()-80.f,y,78.f,laneHeight-4.f).toNearestInt(),
                             Justification::centredRight,1);
        }
    } else if (mode==8) {
        // Harmonic Compass: one ray for each band; the ellipse fills the plot.
        const float rx=plot.getWidth()*.47f, ry=plot.getHeight()*.47f;
        for (int band=0;band<31;++band) {
            const float reach=.2f+.75f*values[band];
            const auto from=ray(centre,rx*.16f,ry*.16f,band,31);
            const auto to=ray(centre,rx*reach,ry*reach,band,31);
            g.setColour(palette(band));
            g.drawLine({from,to},3.f);
            g.fillRect(juce::Rectangle<float>(7.f,7.f).withCentre(to));
        }
        g.setColour(tokens.textMain);
        g.drawLine(centre.x-5.f,centre.y,centre.x+5.f,centre.y,1.5f);
        g.drawLine(centre.x,centre.y-5.f,centre.x,centre.y+5.f,1.5f);
    } else if (mode==9) {
        const float rx=plot.getWidth()/11.5f*.42f, ry=jmin(plot.getHeight()/3.f*.42f,rx);
        for (int band=0;band<31;++band) {
            const float size=values[band];
            if (size<=0.f) continue;
            const auto c=prismCentre(plot,band);
            const float x=rx*(.25f+.75f*size), y=ry*(.25f+.75f*size);
            g.setColour(palette(band));g.fillPath(diamond(c,x,y));
            Path facet;facet.addTriangle(c.x-x,c.y,c.x+x,c.y,c.x,c.y+y);
            g.setColour(tokens.well.withAlpha(.4f));g.fillPath(facet);
            g.setColour(tokens.textMain);g.fillEllipse(juce::Rectangle<float>(3.f,3.f).withCentre(c));
        }
    } else if (mode==10) {
        // Peak Horizon: the loudest band of each of four ranges, older to now.
        const float lane=plot.getHeight()*.25f;
        for (int range=0;range<4;++range) {
            const float base=plot.getY()+lane*(range+1)-3.f;
            const int from=range*31/4, to=(range+1)*31/4;
            Path ridge;
            Point<float> now;
            for (int age=rows-1;age>=0;--age) {
                const auto& bands=row(age);
                const float level=*std::max_element(bands.begin()+from,bands.begin()+to);
                now={plot.getX()+4.f+(plot.getWidth()-12.f)*(rows-1-age)/(rows-1),base-(lane-8.f)*level};
                if (age==rows-1) ridge.startNewSubPath(now); else ridge.lineTo(now);
            }
            const auto colour=colourAt(float(range)/3.f);
            auto fill=ridge;
            fill.lineTo(now.x,base);fill.lineTo(plot.getX()+4.f,base);fill.closeSubPath();
            g.setColour(colour.withAlpha(.2f));g.fillPath(fill);
            g.setColour(colour);g.strokePath(ridge,PathStrokeType(2.f));
            g.fillEllipse(juce::Rectangle<float>(7.f,7.f).withCentre(now));
        }
    } else {
        // Band Loom: one thread for each band; a louder moment is a taller, heavier stitch.
        constexpr int stitches=16;
        const float lane=plot.getHeight()/31.f, width=(plot.getWidth()-10.f)/stitches;
        for (int band=0;band<31;++band) {
            const float y=plot.getBottom()-lane*(band+.5f);
            const auto colour=palette(band);
            for (int stitch=0;stitch<stitches;++stitch) {
                const float level=row((stitches-1-stitch)*2)[band];
                const float x=plot.getX()+width*stitch;
                const float rise=lane*(.15f+.5f*level)*((band+stitch)%2==0?1.f:-1.f);
                Path thread;thread.startNewSubPath(x+1.f,y);thread.lineTo(x+width*.5f,y-rise);thread.lineTo(x+width-1.f,y);
                g.setColour(colour.withAlpha(.3f+.7f*level));
                g.strokePath(thread,PathStrokeType(.75f+1.75f*level));
            }
            g.setColour(colour);
            g.fillEllipse(juce::Rectangle<float>(3.f,3.f).withCentre({plot.getRight()-4.f,y}));
        }
    }
}


int FxVisualizer::checkModes(const File& captures)
{
    {
        // A viewer built under the Classic theme has that theme's colours.
        const ScopedValueSetter<int> classic(ez::themeIndex,ez::themeIndexFor("classic"));
        const FxVisualizer built;
        const auto expected=ez::ui::Tokens::forTheme(ez::theme().id);
        const auto shown=[](Colour have,Colour want){return have==want && have.isOpaque();};
        const auto system=ez::ui::Channel::system;
        bool coloured=shown(built.tokens.channel(system).line,expected.channel(system).line)
                      && shown(built.tokens.textMain,expected.textMain);
        for(size_t stop=0;stop<expected.analyzer.size();++stop)
            coloured=coloured && shown(built.tokens.analyzer[stop],expected.analyzer[stop]);
        if(!coloured){
            std::fputs("FAIL analyzer-check: a viewer built under the Classic theme has no colours\n",stderr);
            return 2;
        }
    }
    std::puts("PASS analyzer colours: a viewer built under the Classic theme has its colours");
    for (size_t look=0;look<ez::themeCount;++look) {
        // Own accents reach a viewer that is already open, with no theme change and no look-and-feel message.
        const ScopedValueSetter<int> theme(ez::themeIndex,int(look));
        const ScopedValueSetter<ez::AppearanceProfile> appearance(ez::customAppearance,{});
        FxVisualizer open;
        open.setSize(960,220);
        const auto system=ez::ui::Channel::system;
        // Silent Spectrum shows the main-colour card. Loud Aurora draws the gradient with both accents.
        for (const int mode:{0,2}) {
            ez::customAppearance={};
            open.setMode(mode);
            if (mode==0) open.reset();
            else {
                open.values.fill(.5f);
                open.peaks.fill(.5f);
                for (auto& row:open.trail) row.fill(.5f);
            }
            const auto plain=open.createComponentSnapshot(open.getLocalBounds());
            const auto themeLine=open.tokens.channel(system).line;
            ez::customAppearance=ez::checkAccents(look);
            const auto own=open.createComponentSnapshot(open.getLocalBounds());
            const auto ownLine=open.tokens.channel(system).line;
            int changed=0;
            for (int y=0;y<own.getHeight();++y)
                for (int x=0;x<own.getWidth();++x) changed+=own.getPixelAt(x,y)!=plain.getPixelAt(x,y);

            String failure;
            if (ownLine==themeLine) failure="line colour";
            else if (open.tokens.analyzer[1]!=ownLine) failure="analyzer stop";
            else if (open.tokens.allColours()!=ez::themedTokens().allColours()) failure="token list";
            else if (changed<50) failure=String(changed)+" changed pixels";
            if (failure.isNotEmpty()) {
                std::fprintf(stderr,"FAIL analyzer-check: own colours do not reach the viewer on %s, view %s: %s\n",
                             ez::themeIds[look],modeKey(mode),failure.toRawUTF8());
                return 2;
            }
        }
    }
    std::puts("PASS analyzer own colours: thirteen looks take own accents without a theme change");
    FxVisualizer viewer;
    viewer.setSize(960,220);
    viewer.setEnabled(false);
    viewer.start();
    viewer.applyMotionPreference(true);
    if (viewer.frameRate()!=30) return 2;
    viewer.applyMotionPreference(false);
    if (viewer.frameRate()!=10) return 2;
    viewer.applyMotionPreference(true);
    if (viewer.frameRate()!=30) return 2;
    viewer.pause();
    if (viewer.frameRate()!=10) return 2;
    std::puts("PASS analyzer motion preference: 30 to 10 to 30 FPS, paused remains 10 FPS");
    if (viewer.modePicker.getTitle()!="Analyzer view" || viewer.modePicker.getNumItems()!=modeCount)
        return 2;
    if (captures!=File{} && (!captures.isDirectory()))
        return 2;

    // Repaint only for changed data: silence twice asks for no paint, and reduced motion keeps no history.
    FxVisualizer probe;
    std::array<float,31> loud{};
    loud.fill(.5f);
    const std::array<float,31> quiet{};
    const BJAnalyzerFrame none{};
    for (int mode=0;mode<modeCount;++mode) {
        probe.setMode(mode);
        probe.applyMotionPreference(true);
        probe.reset();
        if (probe.advance(quiet,none) || probe.advance(quiet,none) || !probe.advance(loud,none)) {
            std::fprintf(stderr,"FAIL analyzer-check: %s paint request at the start of a signal\n",modeKey(mode));
            return 2;
        }
        for (int step=0;step<200;++step) probe.advance(quiet,none);
        if (probe.advance(quiet,none) || probe.advance(quiet,none) || !probe.idle()) {
            std::fprintf(stderr,"FAIL analyzer-check: %s still paints silence after the decay\n",modeKey(mode));
            return 2;
        }
        probe.applyMotionPreference(false);
        probe.reset();
        bool held=probe.advance(loud,none);
        for (const auto& row:probe.trail) held=held && row==loud;
        held=held && !probe.advance(loud,none) && probe.advance(quiet,none) && probe.idle() && !probe.advance(quiet,none);
        if (!held) {
            std::fprintf(stderr,"FAIL analyzer-check: %s reduced motion keeps decay or history\n",modeKey(mode));
            return 2;
        }
    }
    std::puts("PASS analyzer repaint: silence draws nothing after the decay; reduced motion has no decay or history");

    BJAnalyzer signal;
    constexpr int blockSize=480;
    std::array<float,blockSize*2> samples{};
    for (int block=0;block<80;++block) {
        for (int n=0;n<blockSize;++n) {
            const float time=float(block*blockSize+n)/48000.f;
            samples[n*2]=.8f*std::sin(MathConstants<float>::twoPi*125.f*time);
            samples[n*2+1]=.4f*std::cos(MathConstants<float>::twoPi*315.f*time);
        }
        signal.process(samples.data(),blockSize,2,48000);
        signal.read(viewer.trail[viewer.head].data(),31);
        viewer.head=(viewer.head+1)%int(viewer.trail.size());
    }
    if (!signal.readFrame(viewer.frame) || std::abs(viewer.frame.peak[0]-.8f)>.001f ||
        std::abs(viewer.frame.peak[1]-.4f)>.001f)
        return 2;
    for (const auto& pair:viewer.frame.points)
        if (!std::isfinite(pair[0]) || !std::isfinite(pair[1])) return 2;
    signal.read(viewer.values.data(),31);
    viewer.peaks=viewer.values;

    const auto toneFrame=viewer.frame;
    const auto toneValues=viewer.values;
    const auto toneTrail=viewer.trail;
    const int toneHead=viewer.head;
    for (int mode=0;mode<modeCount;++mode) {
        viewer.setMode(mode);
        if (viewer.modePicker.getSelectedId()!=mode+1 || viewer.modePicker.getText().isEmpty()) return 2;
        viewer.frame=toneFrame;
        viewer.values=toneValues;
        viewer.peaks=toneValues;
        viewer.trail=toneTrail;
        viewer.head=toneHead;
        const auto tone=viewer.createComponentSnapshot(viewer.getLocalBounds());
        viewer.reset();
        const auto silent=viewer.createComponentSnapshot(viewer.getLocalBounds());
        int changed=0;
        for (int y=40;y<tone.getHeight();++y)
            for (int x=0;x<tone.getWidth();++x)
                changed+=tone.getPixelAt(x,y)!=silent.getPixelAt(x,y);
        if (changed<50) {
            std::fprintf(stderr,"FAIL analyzer-check: %s reacted in only %d pixels\n",modeKey(mode),changed);
            return 2;
        }
        if (captures!=File{}) {
            const auto path=captures.getChildFile(String(modeKey(mode))+".png");
            if (path.exists()) return 2;
            FileOutputStream output(path);
            if (!output.openedOk() || !PNGImageFormat().writeImageToStream(tone,output)) return 2;
        }
        std::printf("PASS %s: %d signal-reactive pixels\n",modeKey(mode),changed);
    }
    return 0;
}

Image FxVisualizer::demoFrame()
{
    auto oldTrail=trail;
    const auto oldValues=values, oldPeaks=peaks;
    const auto oldFrame=frame;
    const int oldHead=head;
    loadDemo();
    Image image(Image::RGB,1440,380,true);
    Graphics graphics(image);
    auto original=getBounds();
    setSize(image.getWidth(),image.getHeight());
    paint(graphics);
    setBounds(original);
    values=oldValues;peaks=oldPeaks;frame=oldFrame;head=oldHead;trail=oldTrail;
    return image;
}

bool FxVisualizer::holdFixtureView(const String& key)
{
    for(int index=0;index<modeCount;++index) {
        if(key!=modeKey(index)) continue;
        held=true;
        loadDemo();
        setMode(index);
        return true;
    }
    return false;
}

void FxVisualizer::loadDemo()
{
    std::vector<float> pcm(12000*2);
    BJAnalyzer demo;
    const double tones[]={63,125,250,400,800,1600,2500,5000,10000};
    for(int block=0;block<int(trail.size());++block){
        for(int n=0;n<12000;++n){
            const double t=(block*12000+n)/48000.;
            float sample=0.f;
            for(int i=0;i<9;++i){
                auto envelope=std::pow(.5+.5*std::sin(1.7*t+i),3);
                sample+=float(.11*envelope*std::sin(MathConstants<double>::twoPi*tones[i]*t));
            }
            pcm[n*2]=sample;pcm[n*2+1]=.78f*sample+.09f*float(std::sin(6.28318530718*440*t));
        }
        demo.process(pcm.data(),12000,2,48000);
        demo.read(trail[block].data(),31);
    }
    head=0;
    demo.read(values.data(),int(values.size()));
    peaks=values;
    demo.readFrame(frame);
}
