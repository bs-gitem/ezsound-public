#pragma once
#include <array>
#include <atomic>
#include <cmath>

// The audio thread owns both filter states. The UI publishes only a pad index.
class BJSoundPads {
    struct Filter {
        float b0=1, b1=0, b2=0, a1=0, a2=0;
        std::array<float,8> z1{},z2{};
        void configure(float frequency,float q,float db,int rate)
        {
            if (frequency>=rate*.45f) frequency=rate*.45f;
            const float omega=6.28318530718f*frequency/rate;
            const float a=std::pow(10.f,db/40.f);
            const float alpha=std::sin(omega)/(2.f*q);
            const float norm=1.f/(1.f+alpha/a);
            b0=(1.f+alpha*a)*norm;
            b1=a1=-2.f*std::cos(omega)*norm;
            b2=(1.f-alpha*a)*norm;
            a2=(1.f-alpha/a)*norm;
        }
        float run(float sample,int channel)
        {
            const float y=b0*sample+z1[channel];
            z1[channel]=b1*sample-a1*y+z2[channel];
            z2[channel]=b2*sample-a2*y;
            return y;
        }
    };
    struct Voice {
        std::array<Filter,3> filters{};
        int count=0;
        void add(float hz,float q,float db,int rate)
        {
            filters[count++].configure(hz,q,db,rate);
        }
        float run(float x,int channel)
        {
            for(int i=0;i<count;++i) x=filters[i].run(x,channel);
            return x;
        }
    };
    std::array<Voice,7> presets{};
    Voice current,next;
    std::atomic<int> selected{-1};
    std::atomic<bool> enabled{true};
    int rate=0,channels=0,active=-1,pending=-1,position=0,length=1;
public:
    static constexpr int count=6;
    void select(int index) { if(index>=-1 && index<count) selected.store(index); }
    int selection()const { return selected.load(); }
    void setEnabled(bool on) { enabled.store(on); }
    void prepare(int sampleRate,int channelCount)
    {
        if(sampleRate==rate && channelCount==channels) return;
        rate=sampleRate;channels=channelCount;
        if(rate<=0) return;
        length=rate/125; // 8 ms gain crossfade, with no sample buffering.
        if(length<1)length=1;
        presets={};
        presets[1].add(68,.65f,3,rate);
        presets[2].add(2200,.8f,3,rate);
        presets[3].add(9800,.65f,3,rate);
        presets[4].add(260,.6f,-8,rate);
        presets[4].add(1650,.75f,2,rate);
        presets[4].add(6400,.55f,-8,rate);
        presets[5].add(3700,.32f,-8,rate);
        presets[5].add(11000,.52f,-7,rate);
        presets[6].add(155,.72f,2.5f,rate);
        presets[6].add(4600,.72f,-2.5f,rate);
        active=pending=-1;current={};next={};position=0;
    }
    void process(float* samples,int frames)
    {
        if(rate<=0 || channels<1 || channels>8) return;
        const int requested=enabled.load()?selection():-1;
        if(active==requested && active==pending && active==-1) return;
        for(int frame=0;frame<frames;++frame){
            if(active==pending && requested!=active){
                pending=requested;next=presets[pending+1];position=0;
            }
            auto* row=samples+frame*channels;
            if(active!=pending){
                const float blend=float(position+1)/length;
                for(int channel=0;channel<channels;++channel){
                    const float dry=row[channel];
                    const float from=current.run(dry,channel);
                    row[channel]=from+blend*(next.run(dry,channel)-from);
                }
                if(++position==length){current=next;active=pending;}
            }else if(active!=-1){
                for(int channel=0;channel<channels;++channel)
                    row[channel]=current.run(row[channel],channel);
            }
        }
    }
};
