#include "EZLiveMix.h"
#include "mix/MeterFeed.h"
#include "ezRouteTrace.h"
#include <windows.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <array>
#include <vector>
#include <stdexcept>
#include <cmath>
#include <chrono>
#include <thread>
#include <cstring>
#ifdef EZSOUND_LIVEMIX_TEST   // test builds only: fake endpoints for checkPersonalMuteWiring
#include "EZLiveMixFakeDevices.h"
#endif

#pragma comment(lib, "avrt.lib")
namespace bj {
using namespace juce;
using Microsoft::WRL::ComPtr;
namespace {
void require(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
class StreamError final : public std::runtime_error {
public:
    StreamError(HRESULT code, const char* message)
        : std::runtime_error((String(message)+" (0x"+String::toHexString(int(code))+")").toStdString()),
          result(code) {}
    const HRESULT result;
};
void verify(HRESULT hr,const char* msg){if(FAILED(hr))throw StreamError(hr,msg);}
#ifdef EZSOUND_LIVEMIX_TEST
// Test seam: when set, runLiveMix opens its endpoints from this enumerator instead of Windows. Only checkPersonalMuteWiring sets it.
ComPtr<IMMDeviceEnumerator>& liveMixTestEnumerator(){static ComPtr<IMMDeviceEnumerator> enumerator;return enumerator;}
#endif
constexpr size_t ringFrames=16384;
struct Stream {
    struct BufferReady {
        HANDLE handle = nullptr;
        ~BufferReady() { if (handle) CloseHandle(handle); }
    } ready;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> in;
    ComPtr<IAudioRenderClient> out;
    UINT32 capacity=0;
    bool started=false;
    void open(IMMDeviceEnumerator* mm,const String& id,bool source){
        ComPtr<IMMDevice> d;verify(mm->GetDevice(id.toWideCharPointer(),&d),"Endpoint disconnected");
        DWORD state=0;
        verify(d->GetState(&state),"Endpoint state unavailable");
        if (state!=DEVICE_STATE_ACTIVE)
            throw StreamError(AUDCLNT_E_DEVICE_INVALIDATED,"Endpoint is inactive");
        ComPtr<IMMEndpoint> ep;verify(d.As(&ep),"Endpoint unavailable");
        EDataFlow flow;verify(ep->GetDataFlow(&flow),"Endpoint direction unavailable");
        ez::trace::line(L"livemix open id=%ls source=%d flow=%d", id.toWideCharPointer(), source ? 1 : 0, int(flow));
        require(source||flow==eRender,"A bus requires a writable Windows playback endpoint");
        verify(d->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,reinterpret_cast<void**>(client.GetAddressOf())),"Audio client unavailable");
        WAVEFORMATEX fmt{WAVE_FORMAT_IEEE_FLOAT,2,liveMixSampleRate,liveMixSampleRate*8,8,32,0};
        DWORD flags=AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY|AUDCLNT_STREAMFLAGS_NOPERSIST;
        flags |= AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        if(source && flow==eRender)flags|=AUDCLNT_STREAMFLAGS_LOOPBACK;
        verify(client->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,250000,0,&fmt,nullptr),"Could not open 48 kHz stereo stream");
        ready.handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!ready.handle)
            throw StreamError(HRESULT_FROM_WIN32(GetLastError()), "Could not create the audio buffer event");
        verify(client->SetEventHandle(ready.handle), "Could not notify EZ Sound when an audio buffer is ready");
        verify(client->GetBufferSize(&capacity),"Missing stream capacity");
        if(source)verify(client->GetService(IID_PPV_ARGS(&in)),"Capture service unavailable");
        else verify(client->GetService(IID_PPV_ARGS(&out)),"Render service unavailable");
    }
    void start(){verify(client->Start(),"Stream start failed");started=true;}
    ~Stream(){if(started)client->Stop();}
};
struct Input {
    Stream stream;
    std::vector<float> ring=std::vector<float>(ringFrames*2);
    std::vector<float> rawMic;
    uint64_t written=0;
    uint64_t packets=0, silentFrames=0, discontinuities=0, timestampErrors=0;
    void countPacket(UINT32 frames, DWORD flags) {
        // The first packet can carry the start-of-stream discontinuity flag.
        if (packets && (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY)) ++discontinuities;
        if (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) ++timestampErrors;
        if (flags & AUDCLNT_BUFFERFLAGS_SILENT) silentFrames += frames;
        ++packets;
    }
    std::array<float,6> gain{};
    void drain(int source, const SourceBlock& processBlock){
        for(int batch=0;batch<24;++batch){
            UINT32 frames=0;verify(stream.in->GetNextPacketSize(&frames),"Capture disconnected");
            if(!frames)return;
            BYTE* raw=nullptr;DWORD flags=0;
            verify(stream.in->GetBuffer(&raw,&frames,&flags,nullptr,nullptr),"Capture failed");
            countPacket(frames, flags);
            auto* samples=reinterpret_cast<const float*>(raw);
            bool silent=(flags&AUDCLNT_BUFFERFLAGS_SILENT)!=0;
            constexpr UINT32 maxBlock = 256;
            std::array<float, maxBlock * 2> stereo;
            for (UINT32 offset = 0; offset < frames;) {
                const auto count = juce::jmin(maxBlock, frames - offset);
                for (UINT32 i = 0; i < count * 2; ++i) {
                    const float sample = silent ? 0.f : samples[offset * 2 + i];
                    stereo[i] = std::isfinite(sample) ? sample : 0.f;
                }
                if (!rawMic.empty()) {
                    for (UINT32 i=0;i<count;++i) {
                        const auto k=((written+i)%ringFrames)*2;
                        rawMic[k]=stereo[i*2];
                        rawMic[k+1]=stereo[i*2+1];
                    }
                }
                if (processBlock) processBlock(source, stereo.data(), static_cast<int>(count));
                for (UINT32 i = 0; i < count; ++i) {
                    const auto k = (written++ % ringFrames) * 2;
                    ring[k] = stereo[i * 2];
                    ring[k + 1] = stereo[i * 2 + 1];
                }
                offset += count;
            }
            verify(stream.in->ReleaseBuffer(frames),"Capture release failed");
        }
    }
};
float personalTapGain(int bus,bool selected,const Input& source,float routeGain,
                      const PersonalMicTap& tap,bool alternate) {
    if (bus!=0 || !selected || source.rawMic.empty() || routeGain>0.f || !tap.gain) return 0.f;
    const float value=tap.gain(alternate);
    return std::isfinite(value)?jlimit(0.f,2.f,value):0.f;
}

void mixMicFrame(float* output,const Input& input,size_t index,float routeGain,float tapGain) {
    output[0]+=input.ring[index]*routeGain;
    output[1]+=input.ring[index+1]*routeGain;
    if (tapGain>0.f) {
        output[0]+=input.rawMic[index]*tapGain;
        output[1]+=input.rawMic[index+1]*tapGain;
    }
}

// Each capture/render pair needs its own read position across hardware clocks.
struct RelayClock {
    static constexpr uint64_t reserve = liveMixSampleRate / 50;
    static constexpr unsigned fadeFrames = liveMixSampleRate / 200;
    using Samples = std::array<float, 4>; // Processed stereo and raw sidetone stereo.
    uint64_t read = 0;
    double fraction = 0.0;
    double queueEstimate = 0.0;
    bool primed = false;
    bool hasPlayed = false;
    uint64_t skippedFrames = 0;
    uint64_t underrunEvents = 0;
    Samples last{}, fadeStart{};
    unsigned fadeRemaining = 0;

    void beginFade() {
        fadeStart = last;
        fadeRemaining = fadeFrames;
    }

    double speed(uint64_t written, uint64_t requested) {
        const auto target = reserve + requested;
        if (written - read > juce::jmax(reserve * 5, target * 2) || written - read >= ringFrames) {
            const auto next = written - juce::jmin(target, uint64_t(ringFrames - 1));
            skippedFrames += next - read;
            read = next;
            fraction = 0.0;
            primed = false;
        }
        const auto queued = written - read;
        if (!primed && queued >= target) {
            primed = true;
            queueEstimate = double(target);
            beginFade();
        }
        // Smooth out packet-sized bursts before estimating drift. The weight is
        // based on rendered time so smaller output buffers do not change the response.
        const auto weight = juce::jmin(1.0, double(requested) / (0.25 * liveMixSampleRate));
        queueEstimate += (double(queued) - queueEstimate) * weight;
        return 1.0 + std::clamp((queueEstimate - double(target)) / double(target) * 0.004,
                                -0.003, 0.003);
    }

    bool next(uint64_t written, double rate, uint64_t& frame, float& mix) {
        if (!primed || written - read < 2) {
            if (primed && hasPlayed) {
                ++underrunEvents;
                beginFade();
            }
            primed = false;
            return false;
        }
        hasPlayed = true;
        frame = read;
        mix = float(fraction);
        fraction += rate;
        const auto advance = uint64_t(fraction);
        read += advance;
        fraction -= double(advance);
        return true;
    }

    static float interpolate(const std::vector<float>& ring, uint64_t written,
                             uint64_t frame, unsigned channel, float t) {
        const auto sample = [&](uint64_t i) { return ring[(i % ringFrames) * 2 + channel]; };
        const auto b = sample(frame), c = sample(frame + 1);
        if (frame == 0 || written - frame >= ringFrames || written - frame < 3)
            return b + t * (c - b);
        const auto a = sample(frame - 1), d = sample(frame + 2);
        return b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d
                                         + t * (3 * (b - c) + d - a)));
    }

    bool render(const Input& input, double rate, Samples& stereo) {
        uint64_t frame;
        float fractionAtFrame;
        const bool available = next(input.written, rate, frame, fractionAtFrame);
        stereo = {};
        if (available) {
            for (unsigned channel = 0; channel < 2; ++channel) {
                stereo[channel] = interpolate(input.ring, input.written, frame, channel, fractionAtFrame);
                if (!input.rawMic.empty())
                    stereo[channel + 2] = interpolate(input.rawMic, input.written, frame, channel, fractionAtFrame);
            }
        }
        if (fadeRemaining) {
            const auto weight = float(fadeRemaining--) / fadeFrames;
            for (size_t channel = 0; channel < stereo.size(); ++channel)
                stereo[channel] += weight * (fadeStart[channel] - stereo[channel]);
        }
        last = stereo;
        return available;
    }
};

struct StereoLimiter {
    static constexpr float ceiling = .98f;
    // Per-sample coefficient for an 85 ms return toward unity at 48 kHz.
    static constexpr float release = .0002451f;
    float gain = 1.f, minimumGain = 1.f, inputPeak = 0.f;
    uint64_t limitedFrames = 0, overFullScaleSamples = 0, nonfiniteSamples = 0;

    float process(float* stereo) {
        for (unsigned channel = 0; channel < 2; ++channel) {
            auto& value = stereo[channel];
            if (!std::isfinite(value)) {
                ++nonfiniteSamples;
                value = 0.f;
            }
            if (std::abs(value) > 1.f) ++overFullScaleSamples;
        }
        const auto peak = juce::jmax(std::abs(stereo[0]), std::abs(stereo[1]));
        inputPeak = juce::jmax(inputPeak, peak);
        const auto required = peak > ceiling ? ceiling / peak : 1.f;
        gain = juce::jmin(required, gain + release * (1.f - gain));
        minimumGain = juce::jmin(minimumGain,gain);
        if (gain < .9999f) ++limitedFrames;
        stereo[0] *= gain;
        stereo[1] *= gain;
        return peak * gain;
    }
};

// The last step of every output block, shared by Output::fill and the offline mute check. The Listening mute silences
// the finished Personal mix (channels, sidetone and raw mic) here, before the limiter and the peak meter see it.
// `lane` is the Personal output: 0 = A, 1 = B. Each keeps its own fade level.
struct BlockMeterStats {
    std::array<float, 2> peak{};
    std::array<double, 2> sumSquares{};
};

void finishBlock(int bus, float* dest, UINT32 n, const ezsound::listening::PersonalOutputMute* personalMute, int lane,
                 StereoLimiter& limiter, float& peak, BlockMeterStats* stats = nullptr) {
    if (personalMute) personalMute->silenceIfMuted(bus, dest, n, lane);
    for (UINT32 i = 0; i < n; ++i) {
        const auto samples = dest + i * 2;
        peak = juce::jmax(peak, limiter.process(samples));
        if (stats) for (unsigned channel = 0; channel < 2; ++channel) {
            const double sample = samples[channel];
            stats->peak[channel] = juce::jmax(stats->peak[channel], std::abs(samples[channel]));
            stats->sumSquares[channel] += sample * sample;
        }
    }
}

struct Output {
    Stream stream;
    struct Send {
        RelayClock clock;
        float previousGain = 0.f, previousTapGain = 0.f;
    };
    std::array<Send, 8> sends;
    int bus = 0;
    bool alternate = false;
    uint64_t rendered = 0;
    float peak = 0.f;
    uint64_t startupFrames = 0, missingSourceFrames = 0;
    StereoLimiter limiter;

    void fill(std::vector<std::unique_ptr<Input>>& inputs, bool audible, const PersonalMicTap& tap,
              const ezsound::listening::PersonalOutputMute* personalMute, const juce::String& endpointId,
              int outputIndex, LiveMeterObserver observer) {
        UINT32 padding = 0;
        verify(stream.client->GetCurrentPadding(&padding), "Output disconnected");
        if (padding >= stream.capacity) return;
        const auto n = stream.capacity - padding;
        BYTE* raw = nullptr;
        verify(stream.out->GetBuffer(n, &raw), "Output buffer failed");
        submit(reinterpret_cast<float*>(raw),n,inputs,audible,tap,personalMute,endpointId,
               outputIndex,observer,[&]{return stream.out->ReleaseBuffer(n,0);});
    }

    template<class Release>
    void submit(float* dest, UINT32 n, std::vector<std::unique_ptr<Input>>& inputs, bool audible,
                const PersonalMicTap& tap, const ezsound::listening::PersonalOutputMute* personalMute,
                const String& endpointId,int outputIndex,LiveMeterObserver observer,Release&& release) {
        std::fill(dest, dest + n * 2, 0.f);
        const auto ramp = std::min<UINT32>(n, 240);
        for (size_t s = 0; s < inputs.size(); ++s) {
            const auto& input = *inputs[s];
            auto& send = sends[s];
            const auto speed = send.clock.speed(input.written, n);
            const auto target = audible ? input.gain[bus] : 0.f;
            // Hold back the raw path until the regular microphone fade has finished.
            const auto tapTarget = personalTapGain(bus, audible, input, jmax(target, send.previousGain), tap, alternate);
            const auto tapStart = tapTarget > 0.f ? send.previousTapGain : 0.f;
            const auto routed = target > 0.f || send.previousGain > 0.f || tapTarget > 0.f;
            for (UINT32 i = 0; i < n; ++i) {
                RelayClock::Samples stereo;
                const auto available = send.clock.render(input, speed, stereo);
                if (!available && routed) {
                    if (send.clock.hasPlayed) ++missingSourceFrames;
                    else ++startupFrames;
                }
                const auto blend = float(juce::jmin(i + 1, ramp)) / float(ramp);
                const auto volume = send.previousGain + blend * (target - send.previousGain);
                const auto monitor = tapStart + blend * (tapTarget - tapStart);
                for (unsigned channel = 0; channel < 2; ++channel)
                    dest[i * 2 + channel] += stereo[channel] * volume + stereo[channel + 2] * monitor;
            }
            send.previousGain = target;
            send.previousTapGain = tapTarget;
        }
        BlockMeterStats stats;
        finishBlock(bus, dest, n, personalMute, alternate ? 1 : 0, limiter, peak,
                    observer.submitted && audible ? &stats : nullptr);
        verify(release(),"Output release failed");
        rendered += n;
        if (observer.submitted && audible)
            observer.submitted(observer.context, endpointId, outputIndex, n, stats.peak, stats.sumSquares);
    }
};
}
var runLiveMix(const var& profile,const std::atomic<bool>& stop,unsigned durationMs,std::function<void()> started,std::function<float(int,int)> gain,std::function<bool()> listenB,bool validateOnly,SourceBlock sourceBlock,PersonalMicTap micTap,const ezsound::listening::PersonalOutputMute* personalMute,LiveMeterObserver observer){
    auto result=var(new DynamicObject());auto* r=result.getDynamicObject();r->setProperty("operation","routing.live");r->setProperty("version",1);
    try{
        const auto sources=profile["sources"],buses=profile["outputs"];
        require(sources.isArray() && sources.size()>=1 && sources.size()<=8 && buses.isArray() && buses.size()==6,"Expected one to eight sources and six output slots");
        StringArray inputIds,outputIds;
        std::vector<std::unique_ptr<Input>> inputs;std::vector<std::unique_ptr<Output>> outputs;
        for(const auto& s:*sources.getArray()){
            auto id=s["endpoint"].toString(); auto gains=s["gains"];
            require(s["endpoint"].isString() && id.isNotEmpty() && !inputIds.contains(id,true),"Missing or duplicate source");
            require(gains.isArray() && gains.size()==6,"Expected six normalized send gains");
            auto input=std::make_unique<Input>();
            for(int b=0;b<6;++b){auto v=gains[b];require((v.isInt()||v.isDouble()) && double(v)>=0 && double(v)<=1,"Send gain must be between 0 and 1");input->gain[b]=float(v);}
            inputs.push_back(std::move(input));inputIds.add(id);
        }
        for(int b=0;b<6;++b){
            require(buses[b].isVoid() || buses[b].isString(),"Invalid bus endpoint");auto id=buses[b].toString();if(id.isEmpty())continue;
            require(!inputIds.contains(id,true) && !outputIds.contains(id,true),"Source/output feedback or duplicate destination");
            auto out=std::make_unique<Output>();out->bus=b;outputs.push_back(std::move(out));outputIds.add(id);
        }
        const auto alternate=profile["personal_b"];
        const auto useB=profile["listen_b"];
        require(alternate.isVoid()||alternate.isString(),"Invalid personal B endpoint");
        require(useB.isVoid()||useB.isBool(),"Invalid listening selection");
        if(alternate.toString().isNotEmpty()){
            auto id=alternate.toString();
            require(buses[0].toString().isNotEmpty(),"Assign personal A before personal B");
            require(!inputIds.contains(id,true)&&!outputIds.contains(id,true),"Personal B duplicates another endpoint");
            auto other=std::make_unique<Output>();other->bus=0;other->alternate=true;
            outputs.push_back(std::move(other));outputIds.add(id);
        }else require(!bool(useB),"Assign personal B before selecting it");
        require(!outputs.empty(),"Assign at least one playback destination");
        if (micTap.gain) {
            require(micTap.source>=0 && micTap.source<int(inputs.size()),"Missing sidetone microphone source");
            require(buses[0].toString().isNotEmpty(),"Assign Personal A before configuring sidetone");
            if (!validateOnly) inputs[size_t(micTap.source)]->rawMic.resize(ringFrames*2);
        }
        if (validateOnly) {
            r->setProperty("operation","routing.validate");
            r->setProperty("ok",true);
            return result;
        }
        const HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        struct Cleanup{HRESULT hr;~Cleanup(){if(SUCCEEDED(hr))CoUninitialize();}} com{init};
        require(SUCCEEDED(init)||init==RPC_E_CHANGED_MODE,"COM initialization failed");
        // Release endpoint clients before uninitializing the COM apartment.
        struct CloseStreams { decltype(inputs)& sources; decltype(outputs)& destinations;
            ~CloseStreams(){ destinations.clear(); sources.clear(); }
        } closeStreams{inputs,outputs};
        ComPtr<IMMDeviceEnumerator> mm;
#ifdef EZSOUND_LIVEMIX_TEST
    mm=liveMixTestEnumerator();
#endif
    if(!mm)verify(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&mm)),"Core Audio unavailable");
        for(int i=0;i<inputIds.size();++i)inputs[i]->stream.open(mm.Get(),inputIds[i],true);
        for(int i=0;i<outputIds.size();++i)outputs[i]->stream.open(mm.Get(),outputIds[i],false);
        std::array<HANDLE, 15> readyEvents{};
        DWORD readyCount = 0;
        for (const auto& input : inputs) readyEvents[readyCount++] = input->stream.ready.handle;
        for (const auto& output : outputs) readyEvents[readyCount++] = output->stream.ready.handle;
        for(auto& i:inputs)i->stream.start();for(auto& o:outputs)o->stream.start();
        if(started)started();
        const auto begin = GetTickCount64();
        DWORD task = 0;
        struct Realtime {
            HANDLE task;
            ~Realtime() { if (task) AvRevertMmThreadCharacteristics(task); }
        } realtime{AvSetMmThreadCharacteristicsW(L"Pro Audio", &task)};
        uint64_t wakeups = 0, watchdogWakeups = 0;
        while (!stop.load()) {
            const auto elapsed = GetTickCount64() - begin;
            if (durationMs && elapsed >= durationMs) break;
            if(gain)for(int i=0;i<int(inputs.size());++i)for(auto& o:outputs)inputs[i]->gain[o->bus]=gain(i,o->bus);
            for (int i = 0; i < static_cast<int>(inputs.size()); ++i)
                inputs[i]->drain(i, sourceBlock);
            const bool selectedB=listenB?listenB():bool(useB);
            for (int i = 0; i < outputIds.size(); ++i) {
                auto& output = *outputs[size_t(i)];
                output.fill(inputs, output.bus != 0 || output.alternate == selectedB,
                            micTap, personalMute, outputIds.getReference(i),
                            output.alternate ? 6 : output.bus, observer);
            }
            if (stop.load()) break;
            // Wake periodically to observe cancellation or a disconnected device
            // even if its stream stops sending notifications.
            constexpr DWORD watchdogMs = 25;
            const auto waitMs = durationMs ? juce::jmin(watchdogMs, DWORD(durationMs - elapsed)) : watchdogMs;
            const auto wait = WaitForMultipleObjects(readyCount, readyEvents.data(), FALSE, waitMs);
            if (wait == WAIT_FAILED)
                throw StreamError(HRESULT_FROM_WIN32(GetLastError()), "Audio buffer wait failed");
            if (wait == WAIT_TIMEOUT) ++watchdogWakeups;
            else ++wakeups;
        }
        r->setProperty("event_wakeups", juce::int64(wakeups));
        r->setProperty("watchdog_wakeups", juce::int64(watchdogWakeups));
        r->setProperty("pro_audio_scheduling", realtime.task != nullptr);
        Array<var> stats;
        for(auto& o:outputs){auto x=var(new DynamicObject());x.getDynamicObject()->setProperty("bus",o->bus);
            if(o->bus==0)x.getDynamicObject()->setProperty("monitor",o->alternate?"B":"A");
            auto* detail=x.getDynamicObject();
            detail->setProperty("frames",juce::int64(o->rendered));
            detail->setProperty("peak",o->peak);
            detail->setProperty("startup_silence_frames",juce::int64(o->startupFrames));
            detail->setProperty("missing_source_frames",juce::int64(o->missingSourceFrames));
            uint64_t skipped = 0, underruns = 0;
            for (const auto& send : o->sends) {
                skipped += send.clock.skippedFrames;
                underruns += send.clock.underrunEvents;
            }
            detail->setProperty("skipped_source_frames",juce::int64(skipped));
            detail->setProperty("clock_underruns",juce::int64(underruns));
            // Retain the original overload counter key for existing readers.
            detail->setProperty("clipped_samples",juce::int64(o->limiter.overFullScaleSamples));
            detail->setProperty("over_full_scale_samples",juce::int64(o->limiter.overFullScaleSamples));
            detail->setProperty("limiter_frames",juce::int64(o->limiter.limitedFrames));
            detail->setProperty("limiter_min_gain",o->limiter.minimumGain);
            detail->setProperty("peak_before_limiter",o->limiter.inputPeak);
            detail->setProperty("nonfinite_samples",juce::int64(o->limiter.nonfiniteSamples));
            stats.add(x);}
        Array<var> captures;
        for (const auto& input:inputs) {
            var row(new DynamicObject());
            auto* detail=row.getDynamicObject();
            detail->setProperty("frames",juce::int64(input->written));
            detail->setProperty("packets",juce::int64(input->packets));
            detail->setProperty("silent_flag_frames",juce::int64(input->silentFrames));
            detail->setProperty("discontinuity_flags_after_start",juce::int64(input->discontinuities));
            detail->setProperty("timestamp_errors",juce::int64(input->timestampErrors));
            captures.add(row);
        }
        r->setProperty("captures",captures);
        r->setProperty("outputs",stats);r->setProperty("ok",true);
    } catch(const StreamError& e) {
        r->setProperty("ok",false);
        r->setProperty("error",e.what());
        r->setProperty("error_hresult",int(e.result));
    } catch(const std::exception& e) {
        r->setProperty("ok",false);
        r->setProperty("error",e.what());
    }
    return result;
}

bool checkPersonalRelayBuffer() {
    StereoLimiter limiter;
    float quiet[]{.3f,-.5f};
    if (limiter.process(quiet)!=.5f || quiet[0]!=.3f || quiet[1]!=-.5f) return false;
    float overloaded[]{3.f,-1.5f};
    const auto limited = limiter.process(overloaded);
    if (std::abs(limited-StereoLimiter::ceiling)>.00001f ||
        std::abs(overloaded[1]+.5f*overloaded[0])>.00001f ||
        limiter.overFullScaleSamples!=2 || limiter.limitedFrames!=1 || limiter.inputPeak!=3.f) return false;
    auto previous = limiter.gain;
    for (int i = 0; i < liveMixSampleRate / 2; ++i) {
        float low[]{.2f,-.4f};
        limiter.process(low);
        if (limiter.gain<previous || limiter.gain>1.f || std::abs(low[1]+2.f*low[0])>.00001f) return false;
        previous = limiter.gain;
    }
    if (previous<.995f) return false;
    Input capture;
    capture.countPacket(480,AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY);
    capture.countPacket(960,AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY | AUDCLNT_BUFFERFLAGS_SILENT);
    capture.countPacket(480,AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR);
    if (capture.packets!=3 || capture.discontinuities!=1 ||
        capture.silentFrames!=960 || capture.timestampErrors!=1) return false;
    RelayClock overflow;
    overflow.speed(6 * RelayClock::reserve,480);
    if (overflow.skippedFrames != 5 * RelayClock::reserve - 480) return false;
    constexpr uint64_t packet = liveMixSampleRate / 100;
    for (const int drift : {-1, 1}) {
        RelayClock clock;
        uint64_t captured = 0, played = 0;
        uint64_t oldCursor = 0, oldMissing = 0;
        for (int tick = 0; tick < 6000; ++tick) {
            if (tick % 2 == 1) captured += 2 * packet + drift;
            const auto oldFrames = juce::jmin(packet, captured - oldCursor);
            oldCursor += oldFrames;
            oldMissing += packet - oldFrames;
            const auto rate = clock.speed(captured, packet);
            for (uint64_t i = 0; i < packet; ++i) {
                uint64_t frame;
                float fraction;
                if (!clock.next(captured, rate, frame, fraction)) {
                    if (played != 0) return false;
                    break;
                }
                if (frame >= captured - 1 || fraction < 0.0f || fraction > 1.0f) return false;
                ++played;
            }
        }
        if (oldMissing == 0 || played < 5990 * packet) return false;
        uint64_t frame;
        float fraction;
        while (clock.next(captured, 1.0, frame, fraction)) {}
        if (clock.primed || clock.underrunEvents!=1) return false;
        captured += RelayClock::reserve + packet;
        if (!clock.next(captured, clock.speed(captured, packet), frame, fraction)) return false;
    }
    // Two sources drifting in opposite directions feed two destinations with
    // independent reads. A dry source must not reset the healthy source's clock.
    auto first = std::make_unique<Output>();
    auto second = std::make_unique<Output>();
    Input a, b;
    std::fill(a.ring.begin(), a.ring.end(), .25f);
    std::fill(b.ring.begin(), b.ring.end(), .5f);
    b.rawMic.assign(ringFrames * 2, .125f);
    constexpr auto request = packet / 2;
    for (uint64_t tick = 0; tick < 6000; ++tick) {
        a.written += packet + (tick % 4 == 0);
        if (tick < 100 || tick >= 112) b.written += packet - (tick % 4 == 0);
        for (size_t s = 0; s < 2; ++s) {
            const auto& input = s == 0 ? a : b;
            for (auto* output : {first.get(), second.get()}) {
                auto& clock = output->sends[s].clock;
                const bool split = output == second.get();
                const auto frames = split ? request : packet;
                for (unsigned batch = 0; batch < (split ? 2u : 1u); ++batch) {
                    const auto rate = clock.speed(input.written, frames);
                    for (uint64_t i = 0; i < frames; ++i) {
                        RelayClock::Samples stereo;
                        const auto wasPlaying = clock.hasPlayed;
                        const auto last = clock.last[0];
                        const auto active = clock.render(input, rate, stereo);
                        if (s == 0 && wasPlaying && !active) return false;
                        if (std::abs(stereo[0] - last) > .003f) return false;
                        if (stereo[0] < 0.f || stereo[0] > (s == 0 ? .25f : .5f)) return false;
                        if (s == 1 && std::abs(stereo[2] - stereo[0] * .25f) > .00001f) return false;
                    }
                }
            }
        }
    }
    for (auto* output : {first.get(), second.get()}) {
        const auto& aClock = output->sends[0].clock;
        const auto& bClock = output->sends[1].clock;
        if (!aClock.hasPlayed || aClock.underrunEvents || aClock.skippedFrames) return false;
        if (!bClock.primed || bClock.underrunEvents != 1 || bClock.skippedFrames) return false;
    }
    return true;
}

#ifdef EZSOUND_LIVEMIX_TEST
namespace {
// One runLiveMix render through fake endpoints (EZLiveMixFakeDevices.h). Personal A is output 0, Audience is output 1.
struct WiringRun {
    bool ok = false;
    fake::Heard personal, audience;
};

WiringRun renderThroughFakes(const ezsound::listening::PersonalOutputMute* personalMute) {
    fake::Rig rig({L"fake-source"}, {L"fake-personal", L"fake-audience"});
    liveMixTestEnumerator() = rig.enumerator;
    const auto profile = JSON::parse(
        R"({"sources":[{"endpoint":"fake-source","gains":[1,1,0,0,0,0]}],"outputs":["fake-personal","fake-audience","","","",""]})");
    const std::atomic<bool> stop{false};
    const auto result = runLiveMix(profile, stop, 400, {}, {}, {}, false, {}, {}, personalMute);
    liveMixTestEnumerator() = nullptr;
    WiringRun run;
    run.ok = bool(result["ok"]);
    run.personal = std::move(rig.heard[L"fake-personal"]);
    run.audience = std::move(rig.heard[L"fake-audience"]);
    return run;
}

// The loudest sample from `firstBlock` on. Block 0 holds the start-up ramp and, when muted, the fade.
float loudest(const fake::Heard& heard, size_t firstBlock) {
    float peak = 0.f;
    for (size_t block = firstBlock; block < heard.blocks.size(); ++block)
        for (const float sample : heard.blocks[block]) peak = juce::jmax(peak, std::abs(sample));
    return peak;
}
}

// Offline, no sound device: the Personal mute reaches the audio path through runLiveMix. With the mute set, Personal
// (bus 0) is silent and Audience (bus 1) is audible. A run without the mute is the control: both are audible.
bool checkPersonalMuteWiring() {
    ezsound::listening::PersonalOutputMute gate;
    const auto open = renderThroughFakes(&gate);
    if (!open.ok || open.personal.blocks.size() < 4 || open.audience.blocks.size() < 4) return false;
    if (loudest(open.personal, 1) < .4f || loudest(open.audience, 1) < .4f) return false;

    gate.setListeningMuted(true);
    const auto muted = renderThroughFakes(&gate);
    if (!muted.ok || muted.personal.blocks.size() < 4 || muted.audience.blocks.size() < 4) return false;
    const auto& first = muted.personal.blocks.front();                   // the first muted block fades to zero
    if (first[first.size() - 2] != 0.f || first[first.size() - 1] != 0.f) return false;
    return loudest(muted.personal, 1) == 0.f && loudest(muted.audience, 1) >= .4f;
}
#endif

bool checkPersonalOutputMute() {
    ezsound::listening::PersonalOutputMute gate;
    constexpr UINT32 n = 64;
    const auto fill = [&](float* block) {
        for (UINT32 i = 0; i < n; ++i) { block[i * 2] = .5f; block[i * 2 + 1] = -.25f; }
    };
    for (int bus = 0; bus < 6; ++bus) {                       // Personal A and B both render on bus 0
        for (const bool muted : {false, true}) {
            gate.setListeningMuted(muted);
            for (int lane = 0; lane < 2; ++lane) {
                for (int pass = 0; pass < 2; ++pass) {        // pass 0 = first block after the change, pass 1 = settled
                    float block[n * 2];
                    fill(block);
                    StereoLimiter limiter;
                    float peak = 0.f;
                    finishBlock(bus, block, n, &gate, lane, limiter, peak);
                    const bool silenced = muted && bus == 0;
                    if (silenced && pass == 0) {              // fade over one block: starts audible, ends at zero
                        if (block[(n - 1) * 2] != 0.f || block[0] <= .4f) return false;
                        continue;
                    }
                    for (UINT32 i = 0; i < n * 2; ++i) {
                        const float expected = silenced ? 0.f : (i % 2 ? -.25f : .5f);
                        if (block[i] != expected) return false;
                    }
                    if (silenced != (peak == 0.f)) return false;   // the meter sees the silence too
                }
            }
        }
    }
    float block[n * 2];
    fill(block);
    StereoLimiter limiter;
    float peak = 0.f;
    gate.setListeningMuted(true);
    finishBlock(0, block, n, nullptr, 0, limiter, peak);       // callers without a gate never mute
    const bool bufferRuleOk = block[0] == .5f && peak > 0.f;
#ifdef EZSOUND_LIVEMIX_TEST
    return bufferRuleOk && checkPersonalMuteWiring();
#else
    return bufferRuleOk;
#endif
}

bool checkPersonalMicTap() {
    Input microphone, music;
    microphone.rawMic={.4f,-.2f};
    microphone.ring[0]=.1f;
    microphone.ring[1]=-.05f;
    PersonalMicTap tap{0,[](bool alternate){return alternate?.125f:.25f;}};
    for (const bool alternate : {false,true}) {
        float stereo[2]{};
        mixMicFrame(stereo,microphone,0,0.f,personalTapGain(0,true,microphone,0.f,tap,alternate));
        const float expected=alternate?.05f:.1f;
        if (std::abs(stereo[0]-expected)>.00001f || std::abs(stereo[1]+expected*.5f)>.00001f) return false;
        if (personalTapGain(0,false,microphone,0.f,tap,alternate)!=0.f ||
            personalTapGain(0,true,microphone,.1f,tap,alternate)!=0.f ||
            personalTapGain(0,true,music,0.f,tap,alternate)!=0.f) return false;
        for (int bus=1;bus<6;++bus) {
            float render[2]{};
            mixMicFrame(render,microphone,0,1.f,personalTapGain(bus,true,microphone,1.f,tap,alternate));
            if (render[0]!=microphone.ring[0] || render[1]!=microphone.ring[1]) return false;
        }
    }
    return true;
}

}
