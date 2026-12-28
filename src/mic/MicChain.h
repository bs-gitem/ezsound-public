// MicChain.h - the whole mic chain as one module (EZS-025 P5). Header-only, no JUCE, no device calls.
// Reuses MicDsp.h (gate, compressor, limiter), MicEq.h (EQ, de-esser), MicSuppress.h, Biquad.h.
//
//   MicChain c;  c.prepare(48000, 512, 2);   // off the audio thread (allocates)
//   c.setSettings(s) / c.setSettingsJson(txt) // ANY thread. Lock-free hand-over to the audio thread.
//   c.process(buf, n);                        // audio thread only. Interleaved float. No locks, no heap.
//   c.toJson() / MicChain::fromJson(txt, out)
//   c.latency()                               // frames; suppressor 512 when on + limiter lookahead when on
//
// Stage order is a setting (7 movable stages). The limiter is ALWAYS last and is not in the order list.
// Each stage has a bypass flag. A bypassed stage costs nothing and leaves the buffer bit-exact.
// Live changes: continuous values glide (20 ms one-pole per 64-frame step), the gain ramps per sample,
// bypass flips cross-fade over one 64-frame step. setSmoothing(false) turns this off (test control only).
// Known limits: toggling the suppressor or limiter changes latency by its size at the moment of the toggle
// (a short dip while the fresh stage fills). Limiter lookahead changes reset the limiter.
#pragma once
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include "MicChainSpec.h"
#include "MicDsp.h"
#include "MicEq.h"
#include "MicSuppress.h"

namespace ez::micchain {

// Exciter (reference: Amount 0..100, Frequency 600..5000). Ranges live here because MicChainSpec.h has none.
constexpr Range kChainExcAmountPct{0.f, 100.f};
constexpr Range kChainExcFreqHz{600.f, 5000.f};
constexpr Range kChainGainDb{-24.f, 40.f};
constexpr int kChainMovable = 7;     // Gain..Exciter; Limiter is fixed last
constexpr int kChainStages = 8;

struct SuppSettings {
    float amountPct = 50.f;
    SuppressorStyle style = SuppressorStyle::Adaptive;
    float sensitivityDb = kSuppDefaultSensitivityDb;
    float adaptMs = kSuppDefaultAdaptMs;
};
struct ExciterSettings {
    float amountPct = 20.f;
    float freqHz = 2500.f;
};

// Every stage's params + per-stage bypass + stage order. Plain data, trivially copyable.
// The "enabled" fields inside GateParams/CompParams/DeEssParams/LimiterParams are ignored: bypass[] rules.
struct MicChainSettings {
    Stage order[kChainMovable] = {Stage::Gain, Stage::EQ, Stage::Gate, Stage::Suppressor,
                                  Stage::Compressor, Stage::DeEsser, Stage::Exciter};
    // indexed by Stage. Default: only gain (0 dB, identity) and the safety limiter are on.
    bool bypass[kChainStages] = {false, true, true, true, true, true, true, false};
    float gainDb = 0.f;
    EqBand eq[kEqBands];
    GateParams gate;
    SuppSettings supp;
    CompParams comp;
    DeEssParams deess;
    ExciterSettings exc;
    LimiterParams limiter;

    // Clamp every value to its range; repair a bad order. Idempotent.
    void sanitize() {
        gainDb = kChainGainDb.clamp(gainDb);
        for (auto& b : eq) {
            if (int(b.type) < 0 || int(b.type) > int(EqBandType::HighShelf)) b.type = EqBandType::NotSet;
            b.freqHz = kEqFreqHz.clamp(b.freqHz); b.gainDb = kEqGainDb.clamp(b.gainDb); b.q = kEqQ.clamp(b.q);
        }
        gate.thresholdDb = kGateThresholdDb.clamp(gate.thresholdDb); gate.ratio = kGateRatio.clamp(gate.ratio);
        gate.attackMs = kGateAttackMs.clamp(gate.attackMs); gate.releaseMs = kGateReleaseMs.clamp(gate.releaseMs);
        gate.hysteresisDb = kGateHysteresisDb.clamp(gate.hysteresisDb); gate.holdMs = kGateHoldMs.clamp(gate.holdMs);
        gate.floorDb = kGateFloorDb.clamp(gate.floorDb);
        supp.amountPct = kSuppAmountPct.clamp(supp.amountPct);
        supp.sensitivityDb = kSuppSensitivityDb.clamp(supp.sensitivityDb);
        supp.adaptMs = kSuppAdaptMs.clamp(supp.adaptMs);
        if (int(supp.style) < 0 || int(supp.style) > 2) supp.style = SuppressorStyle::Adaptive;
        comp.thresholdDb = kCompThresholdDb.clamp(comp.thresholdDb); comp.ratio = kCompRatio.clamp(comp.ratio);
        comp.attackMs = kCompAttackMs.clamp(comp.attackMs); comp.releaseMs = kCompReleaseMs.clamp(comp.releaseMs);
        comp.makeupDb = kCompMakeupDb.clamp(comp.makeupDb); comp.kneeDb = kCompKneeDb.clamp(comp.kneeDb);
        deess.amountPct = kDeEssAmountPct.clamp(deess.amountPct); deess.freqHz = kDeEssFreqHz.clamp(deess.freqHz);
        deess.thresholdDb = kDeEssThresholdDb.clamp(deess.thresholdDb);
        exc.amountPct = kChainExcAmountPct.clamp(exc.amountPct); exc.freqHz = kChainExcFreqHz.clamp(exc.freqHz);
        limiter.ceilingDb = kLimiterCeilingDb.clamp(limiter.ceilingDb);
        limiter.lookaheadMs = kLimiterLookaheadMs.clamp(limiter.lookaheadMs);
        limiter.releaseMs = kLimiterReleaseMs.clamp(limiter.releaseMs);
        // order must be a permutation of the 7 movable stages
        bool seen[kChainStages] = {};
        bool ok = true;
        for (auto s : order) {
            const int i = int(s);
            if (i < 0 || i >= kChainMovable || seen[i]) { ok = false; break; }
            seen[i] = true;
        }
        if (!ok) {
            const MicChainSettings d;
            for (int i = 0; i < kChainMovable; ++i) order[i] = d.order[i];
        }
    }
};

namespace detail {

// ---- tiny JSON (writer + reader). Locale-free via <charconv>. ----
struct JVal {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<JVal> a;
    std::vector<std::pair<std::string, JVal>> o;
    const JVal* get(const char* k) const {
        if (t != Obj) return nullptr;
        for (auto& kv : o) if (kv.first == k) return &kv.second;
        return nullptr;
    }
};

class JParser {
public:
    explicit JParser(const std::string& s) : p_(s.data()), e_(s.data() + s.size()) {}
    bool parse(JVal& out) {
        ws();
        if (!value(out, 0)) return false;
        ws();
        return p_ == e_;
    }
private:
    static constexpr int kMaxDepth = 24;
    const char* p_; const char* e_;
    void ws() { while (p_ < e_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) ++p_; }
    bool lit(const char* w) {
        const size_t n = std::strlen(w);
        if (size_t(e_ - p_) < n || std::strncmp(p_, w, n) != 0) return false;
        p_ += n; return true;
    }
    bool str(std::string& out) {
        if (p_ >= e_ || *p_ != '"') return false;
        ++p_;
        while (p_ < e_ && *p_ != '"') {
            if (*p_ == '\\') {
                ++p_;
                if (p_ >= e_) return false;
                switch (*p_) {
                case 'n': out += '\n'; break; case 't': out += '\t'; break; case 'r': out += '\r'; break;
                case 'b': out += '\b'; break; case 'f': out += '\f'; break;
                case '"': case '\\': case '/': out += *p_; break;
                case 'u': if (e_ - p_ < 5) return false; p_ += 4; out += '?'; break;
                default: return false;
                }
                ++p_;
            } else out += *p_++;
        }
        if (p_ >= e_) return false;
        ++p_;
        return true;
    }
    bool value(JVal& v, int depth) {
        if (depth > kMaxDepth || p_ >= e_) return false;
        const char c = *p_;
        if (c == '{') {
            ++p_; v.t = JVal::Obj; ws();
            if (p_ < e_ && *p_ == '}') { ++p_; return true; }
            for (;;) {
                ws(); std::string k;
                if (!str(k)) return false;
                ws(); if (p_ >= e_ || *p_ != ':') return false; ++p_; ws();
                JVal child;
                if (!value(child, depth + 1)) return false;
                v.o.emplace_back(std::move(k), std::move(child));
                ws(); if (p_ >= e_) return false;
                if (*p_ == ',') { ++p_; continue; }
                if (*p_ == '}') { ++p_; return true; }
                return false;
            }
        }
        if (c == '[') {
            ++p_; v.t = JVal::Arr; ws();
            if (p_ < e_ && *p_ == ']') { ++p_; return true; }
            for (;;) {
                ws(); JVal child;
                if (!value(child, depth + 1)) return false;
                v.a.push_back(std::move(child));
                ws(); if (p_ >= e_) return false;
                if (*p_ == ',') { ++p_; continue; }
                if (*p_ == ']') { ++p_; return true; }
                return false;
            }
        }
        if (c == '"') { v.t = JVal::Str; return str(v.s); }
        if (c == 't') { v.t = JVal::Bool; v.b = true; return lit("true"); }
        if (c == 'f') { v.t = JVal::Bool; v.b = false; return lit("false"); }
        if (c == 'n') { v.t = JVal::Null; return lit("null"); }
        // number
        double d = 0;
        auto r = std::from_chars(p_, e_, d);
        if (r.ec == std::errc::result_out_of_range) {   // 1e999: keep as +-inf, clamped later
            const bool neg = (*p_ == '-');
            d = neg ? -HUGE_VAL : HUGE_VAL;
            const char* q = p_ + (neg ? 1 : 0);
            while (q < e_ && ((*q >= '0' && *q <= '9') || *q == '.' || *q == 'e' || *q == 'E' || *q == '+' || *q == '-')) ++q;
            p_ = q; v.t = JVal::Num; v.n = d; return true;
        }
        if (r.ec != std::errc() || r.ptr == p_) return false;
        p_ = r.ptr; v.t = JVal::Num; v.n = d;
        return true;
    }
};

inline void putNum(std::string& s, float v) {
    char buf[40];
    if (!std::isfinite(v)) v = 0.f;
    auto r = std::to_chars(buf, buf + sizeof buf, v);
    s.append(buf, r.ptr);
}
inline void putKey(std::string& s, const char* k) { s += '"'; s += k; s += "\":"; }
inline void putF(std::string& s, const char* k, float v, bool comma = true) {
    putKey(s, k); putNum(s, v); if (comma) s += ',';
}
inline void putB(std::string& s, const char* k, bool v, bool comma = true) {
    putKey(s, k); s += v ? "true" : "false"; if (comma) s += ',';
}
inline void getF(const JVal* o, const char* k, float& dst) {
    const JVal* v = o ? o->get(k) : nullptr;
    if (v && v->t == JVal::Num) dst = static_cast<float>(v->n);
}
inline void getB(const JVal* o, const char* k, bool& dst) {
    const JVal* v = o ? o->get(k) : nullptr;
    if (v && v->t == JVal::Bool) dst = v->b;
}
constexpr const char* kStageNames[kChainStages] = {"gain", "eq", "gate", "suppressor", "compressor", "deesser", "exciter", "limiter"};
constexpr const char* kEqTypeNames[7] = {"notset", "lowpass", "highpass", "notch", "bell", "lowshelf", "highshelf"};
constexpr const char* kStyleNames[3] = {"instant", "adaptive", "snapshot"};

}  // namespace detail

inline std::string micChainToJson(MicChainSettings s) {
    using namespace detail;
    s.sanitize();
    std::string j;
    j.reserve(2048);
    j += "{\"version\":1,\"order\":[";
    for (int i = 0; i < kChainMovable; ++i) { j += '"'; j += kStageNames[int(s.order[i])]; j += '"'; if (i + 1 < kChainMovable) j += ','; }
    j += "],\"stages\":{";
    auto open = [&](Stage st) { putKey(j, kStageNames[int(st)]); j += '{'; putB(j, "bypass", s.bypass[int(st)]); };
    open(Stage::Gain); putF(j, "gainDb", s.gainDb, false); j += "},";
    open(Stage::EQ); j += "\"bands\":[";
    for (int i = 0; i < kEqBands; ++i) {
        const EqBand& b = s.eq[i];
        j += '{'; putKey(j, "type"); j += '"'; j += kEqTypeNames[int(b.type)]; j += "\",";
        putB(j, "enabled", b.enabled); putF(j, "freqHz", b.freqHz); putF(j, "gainDb", b.gainDb); putF(j, "q", b.q, false);
        j += '}'; if (i + 1 < kEqBands) j += ',';
    }
    j += "]},";
    open(Stage::Gate);
    putF(j, "thresholdDb", s.gate.thresholdDb); putF(j, "ratio", s.gate.ratio); putF(j, "attackMs", s.gate.attackMs);
    putF(j, "releaseMs", s.gate.releaseMs); putF(j, "hysteresisDb", s.gate.hysteresisDb); putF(j, "holdMs", s.gate.holdMs);
    putF(j, "floorDb", s.gate.floorDb, false); j += "},";
    open(Stage::Suppressor);
    putF(j, "amountPct", s.supp.amountPct); putKey(j, "style"); j += '"'; j += kStyleNames[int(s.supp.style)]; j += "\",";
    putF(j, "sensitivityDb", s.supp.sensitivityDb); putF(j, "adaptMs", s.supp.adaptMs, false); j += "},";
    open(Stage::Compressor);
    putF(j, "thresholdDb", s.comp.thresholdDb); putF(j, "ratio", s.comp.ratio); putF(j, "attackMs", s.comp.attackMs);
    putF(j, "releaseMs", s.comp.releaseMs); putF(j, "makeupDb", s.comp.makeupDb); putF(j, "kneeDb", s.comp.kneeDb, false); j += "},";
    open(Stage::DeEsser);
    putF(j, "amountPct", s.deess.amountPct); putF(j, "freqHz", s.deess.freqHz); putF(j, "thresholdDb", s.deess.thresholdDb, false); j += "},";
    open(Stage::Exciter); putF(j, "amountPct", s.exc.amountPct); putF(j, "freqHz", s.exc.freqHz, false); j += "},";
    open(Stage::Limiter);
    putF(j, "ceilingDb", s.limiter.ceilingDb); putF(j, "lookaheadMs", s.limiter.lookaheadMs); putF(j, "releaseMs", s.limiter.releaseMs, false);
    j += "}}}";
    return j;
}

// Returns false on a syntax error (out = defaults). Unknown keys ignored, missing keys = defaults, values clamped.
inline bool micChainFromJson(const std::string& text, MicChainSettings& out) {
    using namespace detail;
    out = MicChainSettings();
    if (text.size() > (1u << 18)) return false;
    JVal root;
    if (!JParser(text).parse(root) || root.t != JVal::Obj) return false;
    MicChainSettings s;
    if (const JVal* ord = root.get("order"); ord && ord->t == JVal::Arr && int(ord->a.size()) == kChainMovable) {
        Stage tmp[kChainMovable]; bool ok = true;
        for (int i = 0; i < kChainMovable && ok; ++i) {
            ok = false;
            if (ord->a[size_t(i)].t == JVal::Str)
                for (int k = 0; k < kChainMovable; ++k) if (ord->a[size_t(i)].s == kStageNames[k]) { tmp[i] = Stage(k); ok = true; }
        }
        if (ok) for (int i = 0; i < kChainMovable; ++i) s.order[i] = tmp[i];   // sanitize() rejects duplicates
    }
    const JVal* st = root.get("stages");
    auto sec = [&](Stage x) { const JVal* o = st ? st->get(kStageNames[int(x)]) : nullptr; if (o && o->t != JVal::Obj) o = nullptr; if (o) getB(o, "bypass", s.bypass[int(x)]); return o; };
    getF(sec(Stage::Gain), "gainDb", s.gainDb);
    if (const JVal* o = sec(Stage::EQ)) {
        const JVal* bands = o->get("bands");
        if (bands && bands->t == JVal::Arr)
            for (size_t i = 0; i < bands->a.size() && i < size_t(kEqBands); ++i) {
                const JVal& b = bands->a[i];
                if (b.t != JVal::Obj) continue;
                if (const JVal* ty = b.get("type"); ty && ty->t == JVal::Str)
                    for (int k = 0; k < 7; ++k) if (ty->s == kEqTypeNames[k]) s.eq[i].type = EqBandType(k);
                getB(&b, "enabled", s.eq[i].enabled); getF(&b, "freqHz", s.eq[i].freqHz);
                getF(&b, "gainDb", s.eq[i].gainDb); getF(&b, "q", s.eq[i].q);
            }
    }
    if (const JVal* o = sec(Stage::Gate)) {
        getF(o, "thresholdDb", s.gate.thresholdDb); getF(o, "ratio", s.gate.ratio); getF(o, "attackMs", s.gate.attackMs);
        getF(o, "releaseMs", s.gate.releaseMs); getF(o, "hysteresisDb", s.gate.hysteresisDb); getF(o, "holdMs", s.gate.holdMs);
        getF(o, "floorDb", s.gate.floorDb);
    }
    if (const JVal* o = sec(Stage::Suppressor)) {
        getF(o, "amountPct", s.supp.amountPct); getF(o, "sensitivityDb", s.supp.sensitivityDb); getF(o, "adaptMs", s.supp.adaptMs);
        if (const JVal* ty = o->get("style"); ty && ty->t == JVal::Str)
            for (int k = 0; k < 3; ++k) if (ty->s == kStyleNames[k]) s.supp.style = SuppressorStyle(k);
    }
    if (const JVal* o = sec(Stage::Compressor)) {
        getF(o, "thresholdDb", s.comp.thresholdDb); getF(o, "ratio", s.comp.ratio); getF(o, "attackMs", s.comp.attackMs);
        getF(o, "releaseMs", s.comp.releaseMs); getF(o, "makeupDb", s.comp.makeupDb); getF(o, "kneeDb", s.comp.kneeDb);
    }
    if (const JVal* o = sec(Stage::DeEsser)) {
        getF(o, "amountPct", s.deess.amountPct); getF(o, "freqHz", s.deess.freqHz); getF(o, "thresholdDb", s.deess.thresholdDb);
    }
    if (const JVal* o = sec(Stage::Exciter)) { getF(o, "amountPct", s.exc.amountPct); getF(o, "freqHz", s.exc.freqHz); }
    if (const JVal* o = sec(Stage::Limiter)) {
        getF(o, "ceilingDb", s.limiter.ceilingDb); getF(o, "lookaheadMs", s.limiter.lookaheadMs); getF(o, "releaseMs", s.limiter.releaseMs);
    }
    s.sanitize();
    out = s;
    return true;
}

class MicChain {
public:
    static constexpr int kSub = 64;   // control step and cross-fade length, in frames

    MicChain() { for (auto& sl : slots_) sl = MicChainSettings(); }

    // Off the audio thread. maxBlock is accepted for interface symmetry; process() takes any n.
    void prepare(double sampleRate, int maxBlock, int channels) {
        (void)maxBlock;
        sr_ = sampleRate > 1000.0 ? sampleRate : 48000.0;
        ch_ = std::min(std::max(channels, 1), kMaxChannels);
        gate_.prepare(sr_); comp_.prepare(sr_); lim_.prepare(sr_); deess_.prepare(sr_);
        eq_.prepare(sr_); supp_.prepare(sr_, ch_);
        poll();
        cur_ = tgt_;
        for (int i = 0; i < kChainStages; ++i) mix_[i] = cur_.bypass[i] ? 0.f : 1.f;
        applyParams(cur_);
        eq_.reset(); gate_.reset(); comp_.reset(); deess_.reset(); lim_.reset(); supp_.reset(); exc_.reset();
        gPrev_ = detail::fromDb(cur_.gainDb);
        latency_.store(latencyFor(cur_, sr_), std::memory_order_relaxed);
        prepared_ = true;
    }

    // ---- any thread ----
    void setSettings(const MicChainSettings& in) {
        MicChainSettings s = in;
        s.sanitize();
        std::lock_guard<std::mutex> g(writeMx_);   // serialises writers only; process() never takes it
        last_ = s;
        slots_[w_] = s;
        w_ = mid_.exchange(w_ | 4, std::memory_order_acq_rel) & 3;
        latency_.store(latencyFor(s, sr_), std::memory_order_relaxed);
    }
    MicChainSettings settings() const { std::lock_guard<std::mutex> g(writeMx_); return last_; }
    bool setSettingsJson(const std::string& text) {
        MicChainSettings s;
        const bool ok = micChainFromJson(text, s);
        setSettings(s);   // bad JSON = defaults
        return ok;
    }
    std::string toJson() const { return micChainToJson(settings()); }
    static bool fromJson(const std::string& text, MicChainSettings& out) { return micChainFromJson(text, out); }

    // Total latency in frames for the settings last handed in. Suppressor 512 + limiter lookahead.
    int latency() const { return latency_.load(std::memory_order_relaxed); }
    static int latencyFor(const MicChainSettings& s, double sr) {
        int L = 0;
        if (!s.bypass[int(Stage::Suppressor)]) L += NoiseSuppressor::kFrame;
        if (!s.bypass[int(Stage::Limiter)])
            L += std::min(Limiter::kMaxLook, static_cast<int>(s.limiter.lookaheadMs * 0.001 * sr + 0.5));
        return L;
    }

    // Test hook: false = no gliding, no cross-fade, no gain ramp (shows that the smoothing matters).
    void setSmoothing(bool on) { smooth_ = on; }
    NoiseSuppressor& suppressorForTest() { return supp_; }

    // ---- audio thread ----
    void process(float* buf, int n) {
        if (!prepared_ || !buf || n <= 0) return;
        int done = 0;
        while (done < n) {
            const int m = std::min(kSub, n - done);
            float* x = buf + static_cast<size_t>(done) * ch_;
            const bool adopted = poll();
            step(adopted);
            for (int k = 0; k < kChainMovable; ++k) runStage(cur_.order[k], x, m);
            runStage(Stage::Limiter, x, m);
            done += m;
        }
    }

private:
    // ---- snapshot hand-over (triple buffer). Reader side. ----
    bool poll() {
        if (!(mid_.load(std::memory_order_relaxed) & 4)) return false;
        r_ = mid_.exchange(r_, std::memory_order_acq_rel) & 3;
        tgt_ = slots_[r_];
        return true;
    }

    // Move cur_ toward tgt_ and push the new values into the stages when anything changed.
    void step(bool adopted) {
        const float a = smooth_ ? static_cast<float>(1.0 - std::exp(-double(kSub) / (sr_ * 0.020))) : 1.f;
        MicChainSettings nx = tgt_;   // non-continuous fields (bypass, order, type, enums, adaptMs, lookahead) jump
        bool moved = false;
        auto S = [&](float& dst, float c, float t) {
            if (c == t) return;
            const float d = t - c;
            dst = (std::fabs(d) <= 1e-5f * (1.f + std::fabs(t))) ? t : c + d * a;
            moved = true;
        };
        S(nx.gainDb, cur_.gainDb, tgt_.gainDb);
        for (int i = 0; i < kEqBands; ++i) {
            S(nx.eq[i].freqHz, cur_.eq[i].freqHz, tgt_.eq[i].freqHz);
            S(nx.eq[i].gainDb, cur_.eq[i].gainDb, tgt_.eq[i].gainDb);
            S(nx.eq[i].q, cur_.eq[i].q, tgt_.eq[i].q);
        }
        S(nx.gate.thresholdDb, cur_.gate.thresholdDb, tgt_.gate.thresholdDb); S(nx.gate.ratio, cur_.gate.ratio, tgt_.gate.ratio);
        S(nx.gate.attackMs, cur_.gate.attackMs, tgt_.gate.attackMs); S(nx.gate.releaseMs, cur_.gate.releaseMs, tgt_.gate.releaseMs);
        S(nx.gate.hysteresisDb, cur_.gate.hysteresisDb, tgt_.gate.hysteresisDb); S(nx.gate.holdMs, cur_.gate.holdMs, tgt_.gate.holdMs);
        S(nx.gate.floorDb, cur_.gate.floorDb, tgt_.gate.floorDb);
        S(nx.supp.amountPct, cur_.supp.amountPct, tgt_.supp.amountPct);
        S(nx.supp.sensitivityDb, cur_.supp.sensitivityDb, tgt_.supp.sensitivityDb);
        S(nx.comp.thresholdDb, cur_.comp.thresholdDb, tgt_.comp.thresholdDb); S(nx.comp.ratio, cur_.comp.ratio, tgt_.comp.ratio);
        S(nx.comp.attackMs, cur_.comp.attackMs, tgt_.comp.attackMs); S(nx.comp.releaseMs, cur_.comp.releaseMs, tgt_.comp.releaseMs);
        S(nx.comp.makeupDb, cur_.comp.makeupDb, tgt_.comp.makeupDb); S(nx.comp.kneeDb, cur_.comp.kneeDb, tgt_.comp.kneeDb);
        S(nx.deess.amountPct, cur_.deess.amountPct, tgt_.deess.amountPct); S(nx.deess.freqHz, cur_.deess.freqHz, tgt_.deess.freqHz);
        S(nx.deess.thresholdDb, cur_.deess.thresholdDb, tgt_.deess.thresholdDb);
        S(nx.exc.amountPct, cur_.exc.amountPct, tgt_.exc.amountPct); S(nx.exc.freqHz, cur_.exc.freqHz, tgt_.exc.freqHz);
        S(nx.limiter.ceilingDb, cur_.limiter.ceilingDb, tgt_.limiter.ceilingDb);
        S(nx.limiter.releaseMs, cur_.limiter.releaseMs, tgt_.limiter.releaseMs);
        cur_ = nx;
        if (moved || adopted) applyParams(cur_);
    }

    void applyParams(const MicChainSettings& s) {
        eq_.enabled = true;
        for (int i = 0; i < kEqBands; ++i) eq_.bands[i] = s.eq[i];
        eq_.update();
        GateParams g = s.gate; g.enabled = true; gate_.setParams(g);
        CompParams c = s.comp; c.enabled = true; comp_.setParams(c);
        DeEssParams d = s.deess; d.enabled = true; deess_.setParams(d);
        LimiterParams l = s.limiter; l.enabled = true; lim_.setParams(l);
        supp_.enabled = true;
        supp_.amountPct = s.supp.amountPct; supp_.sensitivityDb = s.supp.sensitivityDb; supp_.style = s.supp.style;
        const bool adaptChanged = supp_.adaptMs != s.supp.adaptMs;
        supp_.adaptMs = s.supp.adaptMs;
        (void)adaptChanged;
        supp_.update();
        exc_.set(BiquadType::HighPass, sr_, s.exc.freqHz, 0.707);
    }

    void resetStage(Stage s) {
        switch (s) {
        case Stage::Gain: gPrev_ = detail::fromDb(cur_.gainDb); break;
        case Stage::EQ: eq_.reset(); break;
        case Stage::Gate: gate_.reset(); break;
        case Stage::Suppressor: supp_.reset(); break;
        case Stage::Compressor: comp_.reset(); break;
        case Stage::DeEsser: deess_.reset(); break;
        case Stage::Exciter: exc_.reset(); break;
        case Stage::Limiter: lim_.reset(); break;
        }
    }

    void runDsp(Stage s, float* x, int m) {
        switch (s) {
        case Stage::Gain: {
            const float gT = detail::fromDb(cur_.gainDb);
            const float g0 = smooth_ ? gPrev_ : gT;
            for (int i = 0; i < m; ++i) {
                const float g = (g0 == gT) ? gT : g0 + (gT - g0) * float(i + 1) / float(m);
                for (int c = 0; c < ch_; ++c) x[i * ch_ + c] *= g;
            }
            gPrev_ = gT;
            break; }
        case Stage::EQ: eq_.process(x, m, ch_); break;
        case Stage::Gate: gate_.process(x, m, ch_); break;
        case Stage::Suppressor: supp_.process(x, m, ch_); break;
        case Stage::Compressor: comp_.process(x, m, ch_); break;
        case Stage::DeEsser: deess_.process(x, m, ch_); break;
        case Stage::Exciter: {
            const float k = cur_.exc.amountPct * 0.01f * 0.25f;
            for (int i = 0; i < m; ++i)
                for (int c = 0; c < ch_; ++c) {
                    float& v = x[i * ch_ + c];
                    const float h = exc_.tick(c, v);
                    v += k * std::tanh(4.f * h);
                }
            break; }
        case Stage::Limiter: lim_.process(x, m, ch_); break;
        }
    }

    void runStage(Stage s, float* x, int m) {
        const int si = int(s);
        const float target = cur_.bypass[si] ? 0.f : 1.f;
        float& mx = mix_[si];
        if (mx == 0.f && target == 0.f) return;                       // bypassed: bit-exact, no cost
        if (mx == 1.f && target == 1.f) { runDsp(s, x, m); return; }  // steady on
        if (!smooth_) {
            if (target == 1.f && mx == 0.f) resetStage(s);
            mx = target;
            if (target == 1.f) runDsp(s, x, m);
            return;
        }
        if (mx == 0.f && target == 1.f) resetStage(s);                // fresh stage fades in
        const size_t cnt = size_t(m) * size_t(ch_);
        std::memcpy(dry_, x, cnt * sizeof(float));
        runDsp(s, x, m);
        for (int i = 0; i < m; ++i) {
            const float w = mx + (target - mx) * float(i + 1) / float(m);
            for (int c = 0; c < ch_; ++c) {
                const size_t k = size_t(i) * size_t(ch_) + size_t(c);
                x[k] = dry_[k] + (x[k] - dry_[k]) * w;
            }
        }
        mx = target;
    }

    // stages
    ParametricEq eq_; NoiseGate gate_; NoiseSuppressor supp_; Compressor comp_; DeEsser deess_; Biquad exc_; Limiter lim_;
    // settings: tgt_ = newest snapshot (audio thread copy), cur_ = what the stages run now
    MicChainSettings tgt_, cur_;
    float mix_[kChainStages] = {};
    float gPrev_ = 1.f;
    float dry_[kSub * kMaxChannels] = {};
    double sr_ = 48000.0;
    int ch_ = 1;
    bool prepared_ = false, smooth_ = true;
    // triple buffer
    MicChainSettings slots_[3];
    std::atomic<int> mid_{1};
    int w_ = 0, r_ = 2;
    mutable std::mutex writeMx_;
    MicChainSettings last_;
    std::atomic<int> latency_{0};
};

}  // namespace ez::micchain
