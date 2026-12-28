// SPDX-License-Identifier: AGPL-3.0-or-later
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <registry_relay_template.inc>

using PT_HANDLE = int;
using realtype = float;
constexpr int OKAY = 0, NOT_OKAY = 1, IS_TRUE = 1, IS_FALSE = 0;
constexpr int DFXP_STORAGE_TYPE_MEMORY = 0, DFXP_STORAGE_TYPE_REGISTRY = 1, DFXP_STORAGE_TYPE_ALL = 2;
constexpr int DFXP_REGISTRY_BUFFER_LENGTH = 32, PT_MAX_PATH_STRLEN = 256;
constexpr int DFX_UI_BUTTON_BASS_BOOST = 4, REG_CURRENT_USER = 0;

namespace ez::registry {
constexpr auto kPrivateRoot = L"fixture";
}

struct RegistryCalls {
    int reads = 0;
    int writes = 0;
} registryCalls;

// These are the only boundaries at which the test substitutes registry I/O.
int regReadKey_Wide(int, const wchar_t*, int* exists, wchar_t*, unsigned long) {
    ++registryCalls.reads;
    *exists = 0;
    return OKAY;
}

int regCreateKey_Wide(int, const wchar_t*, const wchar_t*) {
    ++registryCalls.writes;
    return OKAY;
}

int mthIsLong_Wide(const wchar_t*, int* isLong) {
    *isLong = IS_TRUE;
    return OKAY;
}

// The Microsoft overload takes an array and infers its capacity.
template<std::size_t N, class... Args>
int fixtureSwprintf(wchar_t (&text)[N], const wchar_t* format, Args... args) {
    return std::swprintf(text, N, format, args...);
}

struct dfxpHdlType {
    struct {
        PT_HANDLE* graphicEq_hdl = nullptr;
        int i_processing_on = IS_TRUE;
    } eq;
    bool fully_initialized = true;
    bool processing_only = false;
    int vendor_code = 23, major_version = 13;
    const wchar_t* wcp_product_name = L"relay";
    ez::dsp::SessionSettings* audioSession = nullptr;
};

int dfxp_SessionReadIntegerValue(PT_HANDLE*, wchar_t*, int, int*);
int dfxp_SessionWriteIntegerValue(PT_HANDLE*, wchar_t*, int);
int dfxpEqSetProcessingOn(PT_HANDLE*, int, int);
int dfxpEqGetProcessingOn(PT_HANDLE*, int, int*);
bool readDspSession(PT_HANDLE*, ez::dsp::SessionSettings&);

class DfxDspPrivate {
public:
    DfxDspPrivate() {
        handle_.eq.graphicEq_hdl = &graphicEq_;
    }

    bool useRelaySettings();
    bool publishSettingsTo(DfxDspPrivate&, bool);
    void eqOn(bool);
    int getNumEqBands() const { return 3; }
    float getEqBandFrequency(int band) const { return 100.f * (band + 1); }
    float getEqBandBoostCut(int) const { return 0; }
    float getBalance() const { return 0; }
    float getNormalization() const { return 0; }
    float getVolumeLeveling() const { return 0; }
    float getMasterGain() const { return 0; }
    float getFilterQ() const { return 1; }

    PT_HANDLE* handle() { return dfxp_handle_; }

private:
    int graphicEq_ = 0;
    dfxpHdlType handle_;
    PT_HANDLE* dfxp_handle_ = reinterpret_cast<PT_HANDLE*>(&handle_);
    ez::dsp::SnapshotExchange<ez::dsp::Settings> settingsExchange_;
    ez::dsp::SessionSettings sessionSettings_;
    bool sessionRead_ = false;
    bool relaySettingsOnly_ = false;
};

int dfxpSetButtonValue(PT_HANDLE* handle, int, int value);

#include <registry_relay_settings.inc>

int dfxpSetButtonValue(PT_HANDLE* handle, int, int value) {
    return dfxp_SessionWriteIntegerValue(handle, const_cast<wchar_t*>(sessionKeys[5]), value);
}

int blocksProcessed = 0;

// The Windows-specific DSP construction and sample processing are replaced.
// The relay, session access, EQ power and snapshot publication run product code.
class DfxDsp {
public:
    enum class Effect {};
    explicit DfxDsp(const wchar_t*) { control_.publishSettingsTo(worker_, true); }
    bool useRelaySettings() { return control_.useRelaySettings(); }
    int setSignalFormat(int, int, int, int) { return publish(); }
    void eqOn(bool enabled) { control_.eqOn(enabled); }
    void setEffectValue(Effect, float value) {
        dfxpSetButtonValue(control_.handle(), DFX_UI_BUTTON_BASS_BOOST, value != 0.f);
    }

    void setNumBands(int) {}
    void setEqBandFrequency(int, float) {}
    void setEqBandBoostCut(int, float) {}
    void setBalance(float) {}
    void setNormalization(float) {}
    void setVolumeLeveling(float) {}
    void setMasterGain(float) {}
    void setFilterQ(float) {}
    void selectSoundPad(int) {}
    void powerOn(bool) {}

    int processAudio(short*, short*, int, int) {
        int value = 0;
        if (publish() != OKAY || dfxp_SessionReadIntegerValue(control_.handle(),
            const_cast<wchar_t*>(sessionKeys[5]), 0, &value) != OKAY) return NOT_OKAY;
        ++blocksProcessed;
        return OKAY;
    }

private:
    int publish() { return control_.publishSettingsTo(worker_, true) ? OKAY : NOT_OKAY; }
    DfxDspPrivate control_, worker_;
};

namespace ez {
#include <registry_relay_backend.inc>
}

int main()
{
    DfxDspPrivate registryBacked;
    ez::dsp::SessionSettings initial;
    if (!readDspSession(registryBacked.handle(), initial) ||
        dfxpSetButtonValue(registryBacked.handle(), DFX_UI_BUTTON_BASS_BOOST, 1) != OKAY ||
        registryCalls.reads != int(initial.values.size()) || registryCalls.writes != 1) {
        std::puts("FAIL relay-registry: registry positive control failed");
        return 1;
    }
    std::printf("registry positive control: reads=%d writes=%d\n", registryCalls.reads, registryCalls.writes);
    registryCalls = {};

    ez::RelayDspGate gate;
    ez::RelayDsp<ez::RelayDfxDsp> relay;
    relay.start(gate, 0, false);
    const auto preparation = registryCalls;
    registryCalls = {};

    ez::RelayDspSettings settings;
    settings.bandCount = 3;
    settings.power = true;
    for (int block = 0; block < 4; ++block) {
        settings.eqOn = block % 2 == 0;
        settings.effects.back() = float(block + 1);
        relay.publish(settings);
        float stereo[2]{};
        relay.process(0, stereo, 1);
    }
    const bool active = relay.state() == ez::RelayDspState::active;
    relay.stop();

    std::printf("relay preparation: reads=%d writes=%d\n", preparation.reads, preparation.writes);
    std::printf("relay render: blocks=%d reads=%d writes=%d\n",
                blocksProcessed, registryCalls.reads, registryCalls.writes);
    const bool passed = active && blocksProcessed == 4 && preparation.reads == int(initial.values.size()) &&
        preparation.writes == 0 && registryCalls.reads == 0 && registryCalls.writes == 0;
    std::puts(passed ? "PASS relay-registry" : "FAIL relay-registry");
    return passed ? 0 : 1;
}
