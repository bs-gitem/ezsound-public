#pragma once
// EZS-025 P13 sidetone model. Header-only, no JUCE, no device access, not wired yet.
// Sidetone = your own mic mixed into your headphones.
// TAP POINT: feed process() the RAW mic block, BEFORE MicSuppress (its 512-frame delay).
//   Then sidetone adds 0 extra frames of latency (process is sample in, sample out).
//   Wiring note 6 in logs-lane/CLAUDE-P5-RETURN.md:61.
// GAIN RANGE: reference MicMonitor / StudioMicMonitor level is -100.0..=6.0 dB
//   (vendor/the referenced library/src/audio/messages/headphones.rs:180, keys at headphones.rs:16-17).
//   EZ Sound uses the same range. NaN clamps to the floor (silent = safe).
// The console warning and the sidetone interlock share the same route decision.
#include "../mix/EchoRule.h"
#include <cmath>
#include <cstddef>

namespace ez { namespace sidetone {

constexpr float kMinDb = -100.0f; // headphones.rs:180
constexpr float kMaxDb = 6.0f;    // headphones.rs:180

inline float clampDb(float db){
    if(!(db==db))return kMinDb;           // NaN
    if(db<kMinDb)return kMinDb;
    if(db>kMaxDb)return kMaxDb;
    return db;
}
inline float dbToLin(float db){return db<=kMinDb?0.0f:std::pow(10.0f,db/20.0f);}

using OutTag = echo::Tag;

struct RouteState {
    bool micOnAudienceToThisOutput = false; // mic already reaches this output via Audience Mix / another path
    bool micAlreadyMonitoredByHardware = false; // reference or driver monitor already feeds this output
    OutTag outputTag = OutTag::unknown;
};

// The one rule. Refuse when the mic already reaches the output another way (double path = echo/comb),
// or when the output is a speaker (acoustic loop, mirrors echo::shouldWarn).
inline bool sidetoneAllowed(const RouteState& r){
    return echo::evaluate(r.micOnAudienceToThisOutput, r.outputTag,
                          r.micAlreadyMonitoredByHardware).allowSidetone;
}

class Sidetone {
public:
    void prepare(double sampleRate,float smoothMs=10.0f){
        const double t=smoothMs>0.5f?smoothMs:0.5f;
        coef=1.0f-(float)std::exp(-1.0/(0.001*t*sampleRate));
        cur=target(); }
    void setGainDb(float db){gainDb=clampDb(db);}
    void setMute(bool m){muted=m;}
    void setAllowed(bool a){allowed=a;} // result of sidetoneAllowed()
    float gainDbValue()const{return gainDb;}
    // Adds sidetone into outMix. micRaw must be the pre-suppressor mic. No added latency.
    void process(const float* micRaw,float* outMix,std::size_t n){
        const float t=target();
        for(std::size_t i=0;i<n;++i){
            cur+=(t-cur)*coef;
            if(std::fabs(t-cur)<1e-7f)cur=t;
            outMix[i]+=micRaw[i]*cur;
        }
    }
    static constexpr int addedLatencyFrames=0;
private:
    float target()const{return (muted||!allowed)?0.0f:dbToLin(gainDb);}
    float gainDb=-100.0f; bool muted=false; bool allowed=false; float cur=0.0f; float coef=0.01f;
};

}} // namespace ez::sidetone
