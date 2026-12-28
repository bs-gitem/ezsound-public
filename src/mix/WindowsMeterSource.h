// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "MeterFeed.h"
#include "ChannelPeaks.h"
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <condition_variable>
#include <thread>
#include <vector>

namespace ezmix {
class WindowsMeterSource {
public:
    explicit WindowsMeterSource(MeterFeed& destination) : feed(destination) {}
    ~WindowsMeterSource() { stop(); }

    void bind(const std::array<MeterKey,kEzs041MeterSlots>& next) {
        std::lock_guard<std::mutex> lock(control);
        pending = next;
        changed = true;
        if (!worker.joinable()) {
            stopping = false;
            worker = std::thread([this] { run(); });
        }
        wake.notify_one();
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(control);
            stopping = true;
        }
        wake.notify_one();
        if (worker.joinable()) worker.join();
    }

    int audienceChannels() const noexcept { return channelCount.load(std::memory_order_acquire); }

    // Worker only. All cached interfaces are acquired and released on this MTA.
    void poll(uint64_t monotonicNs) {
        for (size_t i = 0; i < keys.size(); ++i) {
            const auto& key = keys[i];
            if (key.endpointId.isEmpty()) continue;
            auto& cache = endpoints[i];
            if (monotonicNs >= cache.refreshAt) {
                cache.refreshAt = monotonicNs + 1000000000;
                refresh(cache,key);
            }
            MeterObservation reading;
            reading.slot = uint8_t(i);
            reading.modelLaneCount = 2;
            reading.source = cache.manager ? MeterSource::session : MeterSource::endpoint;
            reading.generation = key.generation;
            reading.observedAtNs = monotonicNs;
            if (cache.manager) {
                for (const auto& session : cache.sessions) {
                    add(reading,readStereoPeak(*session.Get()));
                }
            } else if (cache.meter) {
                add(reading,readStereoPeak(*cache.meter.Get()));
            }
            feed.publishObservation(reading);
        }
    }
private:
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    static void add(MeterObservation& reading, const std::optional<StereoPeak>& value) {
        if (!value) return;
        reading.peak[0] = juce::jmax(reading.peak[0],value->left);
        reading.peak[1] = juce::jmax(reading.peak[1],value->right);
        reading.available = true;
    }
    struct Endpoint {
        Ptr<IAudioMeterInformation> meter;
        Ptr<IAudioSessionManager2> manager;
        std::vector<Ptr<IAudioMeterInformation>> sessions;
        uint64_t refreshAt{};
    };

    void refresh(Endpoint& cache,const MeterKey& key) {
        if (!devices) return;
        if (key.signal==MeterSignal::audience) channelCount.store(0,std::memory_order_release);
        cache.meter.Reset();
        cache.manager.Reset();
        cache.sessions.clear();
        Ptr<IMMDevice> device;
        DWORD state{};
        if (FAILED(devices->GetDevice(key.endpointId.toWideCharPointer(),&device))
            || FAILED(device->GetState(&state)) || state != DEVICE_STATE_ACTIVE) return;
        if (key.signal==MeterSignal::audience) {
            Ptr<IAudioClient> client;
            if (SUCCEEDED(device->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,
                            reinterpret_cast<void**>(client.GetAddressOf())))) {
                WAVEFORMATEX* format=nullptr;
                if (SUCCEEDED(client->GetMixFormat(&format)) && format) {
                    channelCount.store(format->nChannels,std::memory_order_release);
                    CoTaskMemFree(format);
                }
            }
        }
        Ptr<IMMEndpoint> endpoint;
        EDataFlow flow = eAll;
        if (SUCCEEDED(device.As(&endpoint))) endpoint->GetDataFlow(&flow);
        if (flow == eRender && key.signal == MeterSignal::strip) {
            device->Activate(__uuidof(IAudioSessionManager2),CLSCTX_ALL,nullptr,
                             reinterpret_cast<void**>(cache.manager.GetAddressOf()));
            Ptr<IAudioSessionEnumerator> list;
            int count{};
            if (!cache.manager || FAILED(cache.manager->GetSessionEnumerator(&list)) || FAILED(list->GetCount(&count))) return;
            for (int i = 0; i < count; ++i) {
                Ptr<IAudioSessionControl> session;
                Ptr<IAudioMeterInformation> meter;
                if (SUCCEEDED(list->GetSession(i,&session)) && SUCCEEDED(session.As(&meter)))
                    cache.sessions.push_back(std::move(meter));
            }
        } else {
            device->Activate(__uuidof(IAudioMeterInformation),CLSCTX_ALL,nullptr,
                             reinterpret_cast<void**>(cache.meter.GetAddressOf()));
        }
    }

    void run() {
        if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return;
        CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&devices));
        auto deadline = std::chrono::steady_clock::now();
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(control);
                wake.wait_until(lock,deadline,[this] { return stopping; });
                if (stopping) break;
                if (changed) {
                    for (size_t i = 0; i < keys.size(); ++i)
                        if (keys[i].generation != pending[i].generation) {
                            endpoints[i] = {};
                            if (pending[i].signal==MeterSignal::audience) channelCount.store(0,std::memory_order_release);
                        }
                    keys = pending;
                    changed = false;
                }
            }
            poll(meterClockNs());
            deadline += std::chrono::nanoseconds(33333333);
            const auto now = std::chrono::steady_clock::now();
            if (deadline <= now) deadline = now + std::chrono::nanoseconds(33333333);
        }
        for (auto& cache : endpoints) cache = {};
        devices.Reset();
        CoUninitialize();
    }

    std::atomic<int> channelCount{0};
    MeterFeed& feed;
    std::mutex control;
    std::condition_variable wake;
    bool changed{}, stopping{};
    std::array<MeterKey,kEzs041MeterSlots> pending{}, keys{};
    std::array<Endpoint,kEzs041MeterSlots> endpoints{};
    Ptr<IMMDeviceEnumerator> devices;
    std::thread worker;
};
} // namespace ezmix
