#pragma once
// test_sidetone.cpp - EZS-025 P13. Offline. cl /std:c++17 /O2 /W4
#include "Sidetone.h"
#include <cstdio>
#include <vector>
#include <limits>

namespace ez::sidetonechecks {
using namespace ez::sidetone;
static int bad=0;
static void ok(bool c,const char* w){std::printf("%s: %s\n",c?"PASS":"FAIL",w);if(!c)bad=1;}
static const double SR=48000.0, PI=3.14159265358979323846;
static double rms(const std::vector<float>& v,size_t a){double s=0;for(size_t i=a;i<v.size();++i)s+=v[i]*v[i];return std::sqrt(s/(v.size()-a));}
static std::vector<float> sine(size_t n){std::vector<float> v(n);for(size_t i=0;i<n;++i)v[i]=(float)(0.5*std::sin(2*PI*1000*i/SR));return v;}
inline int run(){
    bad=0;
    const size_t N=48000;auto in=sine(N);
    for(float db:{-20.0f,-6.0f,0.0f}){
        Sidetone s;s.prepare(SR);s.setAllowed(true);s.setGainDb(db);
        std::vector<float> out(N,0.0f);
        // settle: run once, then measure second pass
        s.process(in.data(),out.data(),N);std::fill(out.begin(),out.end(),0.0f);
        s.process(in.data(),out.data(),N);
        double g=20*std::log10(rms(out,0)/rms(in,0));
        std::printf("gain set %.1f dB measured %.4f dB\n",db,g);
        ok(std::fabs(g-db)<=0.1,"gain within 0.1 dB");
    }
    { Sidetone s;s.prepare(SR);s.setAllowed(true);s.setGainDb(0);s.setMute(true);
      std::vector<float> out(N,0.0f);s.process(in.data(),out.data(),N);s.process(in.data(),out.data(),N);
      std::fill(out.begin(),out.end(),0.0f);s.process(in.data(),out.data(),N);
      double pk=0;for(float x:out)pk=std::fmax(pk,std::fabs(x));
      std::printf("mute peak %.3g\n",pk);ok(pk==0.0,"mute = exact silence"); }
    { // no click: DC input 0.5, gain jumps -60 -> 0 dB; max sample step must stay small
      Sidetone s;s.prepare(SR,10.0f);s.setAllowed(true);s.setGainDb(-60);
      std::vector<float> dc(N,0.5f),out(N,0.0f);s.process(dc.data(),out.data(),4800);
      s.setGainDb(0);std::fill(out.begin(),out.end(),0.0f);s.process(dc.data(),out.data(),4800);
      double step=0;for(size_t i=1;i<4800;++i)step=std::fmax(step,std::fabs(out[i]-out[i-1]));
      std::printf("max step on jump %.5f (hard jump would be ~0.5)\n",step);
      ok(step<0.01,"no click on gain change"); }
    { // no click on mute toggle at full gain
      Sidetone s;s.prepare(SR,10.0f);s.setAllowed(true);s.setGainDb(0);
      std::vector<float> dc(N,0.5f),out(N,0.0f);s.process(dc.data(),out.data(),4800);
      s.setMute(true);std::fill(out.begin(),out.end(),0.0f);s.process(dc.data(),out.data(),4800);
      double step=0;for(size_t i=1;i<4800;++i)step=std::fmax(step,std::fabs(out[i]-out[i-1]));
      std::printf("max step on mute %.5f\n",step);ok(step<0.01,"no click on mute"); }
    { RouteState a;ok(sidetoneAllowed(a),"single path allowed");
      RouteState b;b.micOnAudienceToThisOutput=true;ok(!sidetoneAllowed(b),"double path refused");
      RouteState c;c.micAlreadyMonitoredByHardware=true;ok(!sidetoneAllowed(c),"hardware monitor double path refused");
      RouteState d;d.outputTag=OutTag::speaker;ok(!sidetoneAllowed(d),"speaker refused");
      RouteState e;e.outputTag=OutTag::ears;ok(sidetoneAllowed(e),"ears allowed"); }
    { Sidetone s;s.prepare(SR);s.setGainDb(std::numeric_limits<float>::quiet_NaN());
      ok(s.gainDbValue()==kMinDb,"NaN -> floor");
      s.setGainDb(99);ok(s.gainDbValue()==kMaxDb,"high clamps to +6");
      s.setGainDb(-500);ok(s.gainDbValue()==kMinDb,"low clamps to -100");
      s.setGainDb(std::numeric_limits<float>::infinity());ok(s.gainDbValue()==kMaxDb,"inf clamps");
      Sidetone n;n.prepare(SR);n.setAllowed(false);n.setGainDb(0);std::vector<float> o(100,0.f),i2(100,.5f);
      n.process(i2.data(),o.data(),100);double pk=0;for(float x:o)pk=std::fmax(pk,std::fabs(x));
      ok(pk==0.0,"not allowed = silent"); }
    std::printf(bad?"RESULT FAIL\n":"RESULT PASS\n");return bad?2:0;
}
}
