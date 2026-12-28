#pragma once
#include <array>
#include <cmath>

// Drive the production filter path with coherent stereo tones. Compare steady-state
// RMS to a flat reference at the same frequency so common input/output gain cancels.
inline bool verifyEqualizer(DfxDsp& dsp, String& report)
{
    bool passed=true;
    dsp.powerOn(true); dsp.eqOn(true); dsp.setMasterGain(0); dsp.setBalance(0);
    dsp.setVolumeLeveling(0); dsp.setNormalization(0); dsp.setFilterQ(1);
    for(int effect=0;effect<5;++effect) dsp.setEffectValue(static_cast<DfxDsp::Effect>(effect),0);
    for(int rate:{44100,48000,96000}){
        if(dsp.setSignalFormat(32,2,rate,32)!=0)return false;
        for(int count:{5,10,15,20,31}){
            dsp.setNumBands(count);
            if(dsp.getNumEqBands()!=count)return false;
            for(int i=0;i<count;++i)dsp.setEqBandBoostCut(i,0);
            // Low, mid and high bands use the configured center after changing layouts.
            for(int band:{1,count/2,count-2}){
                double hz=dsp.getEqBandFrequency(band);
                auto measure=[&](float gain){
                    dsp.setEqBandBoostCut(band,gain);
                    std::array<float,512> buf{};double sum=0;int n=0;
                    for(int block=0;block<72;++block){
                        for(int i=0;i<256;++i)buf[2*i]=buf[2*i+1]=float(.018*std::sin(6.283185307179586*hz*(block*256+i)/rate));
                        if(dsp.processAudio(reinterpret_cast<short*>(buf.data()),reinterpret_cast<short*>(buf.data()),256,0)!=0)return -1.;
                        if(block>=44)for(auto v:buf){if(!std::isfinite(v))return -1.;sum+=v*v;++n;}
                    }
                    return std::sqrt(sum/n);
                };
                auto flat=measure(0), up=measure(6), down=measure(-6);
                dsp.setEqBandBoostCut(band,0);
                auto db=[flat](double level){return flat>0 && level>0 ? 20*std::log10(level/flat) : -1000.;};
                auto boost=db(up),cut=db(down);
                bool ok=hz>0 && hz<rate*.5 && std::abs(boost-6.)<1.25 && std::abs(cut+6.)<1.25;
                report+=(ok?"PASS":"FAIL")+String(" EQ ")+String(rate)+" Hz / "+String(count)+" bands / "+String(hz,1)+" Hz : +6 = "+String(boost,2)+", -6 = "+String(cut,2)+" dB\n";
                passed=passed && ok;
            }
        }
    }
    return passed;
}
