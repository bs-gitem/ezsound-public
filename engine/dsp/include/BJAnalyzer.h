#pragma once
#include <array>
#include <atomic>
#include <cmath>
#include <algorithm>
#include "BJAnalyzerFrame.h"

class BJAnalyzer {
    struct Filter {
        double b=0, a1=0, a2=0, z1[2]{}, z2[2]{}, energy=0;
    };
    std::array<Filter,31> filters{};
    std::array<std::atomic<float>,31> levels{};
    mutable std::atomic_flag frameBusy = ATOMIC_FLAG_INIT;
    BJAnalyzerFrame latestFrame{};
    int rate=0;
    double decay=0;
public:
    static constexpr double centers[31]={20,25,31.5,40,50,63,80,100,125,160,200,250,315,400,500,630,800,1000,1250,1600,2000,2500,3150,4000,5000,6300,8000,10000,12500,16000,20000};
    BJAnalyzer(){for(auto& v:levels)v.store(0);}
    void process(const float* data,int frames,int channels,int hz) {
        if (!data || frames <= 0 || hz <= 0 || channels < 1) return;
        BJAnalyzerFrame now;
        const int right = channels > 1 ? 1 : 0;
        const int scopeFrames = (std::min)(frames, (std::max)(1, hz/100));
        const auto sample = [&](int n, int lane) {
            const float value = data[n*channels+lane];
            return std::isfinite(value) ? value : 0.f;
        };
        for (int n=0; n<frames; ++n) {
            now.peak[0]=(std::max)(now.peak[0], std::abs(sample(n,0)));
            now.peak[1]=(std::max)(now.peak[1], std::abs(sample(n,right)));
        }
        for (int point=0; point<BJAnalyzerFrame::pointCount; ++point) {
            const int n=frames-scopeFrames+point*(scopeFrames-1)/(BJAnalyzerFrame::pointCount-1);
            now.points[point]={sample(n,0),sample(n,right)};
        }
        // A paint can drop one update. The audio thread never waits for the UI.
        if (!frameBusy.test_and_set(std::memory_order_acquire)) {
            latestFrame=now;
            frameBusy.clear(std::memory_order_release);
        }
        if(rate!=hz){
            rate=hz; decay=std::exp(-1.0/(0.045*hz));
            for(int i=0;i<31;++i){
                auto& f=filters[i];f=Filter{};
                if(centers[i]>=hz*0.495)continue;
                const double w=6.283185307179586*centers[i]/hz;
                const double alpha=std::sin(w)/(2*4.318);
                f.b=alpha/(1+alpha); f.a1=-2*std::cos(w)/(1+alpha); f.a2=(1-alpha)/(1+alpha);
            }
        }
        for(int i=0;i<31;++i){
            auto& f=filters[i]; const int count=(std::min)(channels,2);
            for(int n=0;n<frames;++n){
                double e=0;
                for(int c=0;c<count;++c){
                    const double x=data[n*channels+c], y=f.b*x+f.z1[c];
                    f.z1[c]=f.z2[c]-f.a1*y; f.z2[c]=-f.b*x-f.a2*y;
                    e+=y*y;
                }
                f.energy=decay*f.energy+(1-decay)*e/count;
            }
            const double db=10*std::log10((std::max)(1e-12,f.energy));
            levels[i].store(float((std::max)(0.0,(std::min)(1.0,(db+66)/66))),std::memory_order_relaxed);
        }
    }
    bool readFrame(BJAnalyzerFrame& out) const {
        if (frameBusy.test_and_set(std::memory_order_acquire)) return false;
        out=latestFrame;
        frameBusy.clear(std::memory_order_release);
        return true;
    }
    void read(float* out,int n) const {
        for(int i=0;i<n;++i)out[i]=i<31?levels[i].load(std::memory_order_relaxed):0;
    }
};
