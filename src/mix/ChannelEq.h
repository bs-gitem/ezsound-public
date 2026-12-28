// ChannelEq.h - per-channel EQ for the 8 mixer channels (EZS-025 P6). Header-only, no JUCE.
// Reuses ez::micchain::ParametricEq / EqBand (MicEq.h) and the kEq* ranges (MicChainSpec.h).
//
// Ranges: 9 bands, gain -12..12 dB, freq 20..20000 Hz, Q 0.1..10. Source: reference's headphone EQ
// (vendor/the referenced library/src/audio/messages/eq_headphones.rs:2,19 uses EQGain/EQFrequency/EQQ) which
// are defined in eq_common.rs:9-11 (-12..=12, 20..=20000, 0.1..=10). Band types: eq_common.rs:77-86.
// reference has no per-MIXER-channel EQ in the referenced library; only mic (eq_microphone.rs) and headphones
// (L/R, eq_headphones.rs:13-22). So the 8-channel bank is an EZ choice built on the same ranges.
//
// Threads: setters/JSON may be called from any thread (a mutex serialises them). process() takes
// no lock and does no allocation; it picks up the newest snapshot via a triple buffer (one atomic).
// A changed channel crossfades old->new EQ over kXfadeFrames so a knob move does not click.
// All bands flat (or bypass) = exact identity (bit-exact). Not edited: Biquad.h, MicEq.h.
#pragma once
#include <array>
#include <atomic>
#include <charconv>
#include <cstdlib>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include "../mic/MicEq.h"

namespace ez::mix {

using micchain::EqBand;
using micchain::EqBandType;
using micchain::ParametricEq;

constexpr int kChannelEqChannels = 8;
constexpr int kChannelEqBands = micchain::kEqBands;   // 9
constexpr int kChannelEqXfadeFrames = 256;            // ~5.3 ms at 48 kHz

struct ChannelEqParams {
    bool bypass = false;                 // true = channel passes untouched
    EqBand bands[kChannelEqBands];       // default: all NotSet = flat

    void sanitize() {
        for (auto& b : bands) {
            b.freqHz = micchain::kEqFreqHz.clamp(b.freqHz);
            b.gainDb = micchain::kEqGainDb.clamp(b.gainDb);
            b.q = micchain::kEqQ.clamp(b.q);
            if (static_cast<int>(b.type) < 0 || static_cast<int>(b.type) > 6) b.type = EqBandType::NotSet;
        }
    }
    bool operator==(const ChannelEqParams& o) const {
        if (bypass != o.bypass) return false;
        for (int i = 0; i < kChannelEqBands; ++i) {
            const EqBand &a = bands[i], &b = o.bands[i];
            if (a.type != b.type || a.enabled != b.enabled || a.freqHz != b.freqHz || a.gainDb != b.gainDb || a.q != b.q) return false;
        }
        return true;
    }
    bool operator!=(const ChannelEqParams& o) const { return !(*this == o); }
};

struct ChannelEqBankParams {
    ChannelEqParams ch[kChannelEqChannels];
    void sanitize() { for (auto& c : ch) c.sanitize(); }
};

namespace detail {

// ---- tiny JSON (objects, arrays, numbers, bools, strings). Depth cap 16, size cap 256 KB. ----
struct JVal {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<JVal> a;
    std::vector<std::pair<std::string, JVal>> o;
    const JVal* get(const char* k) const {
        for (auto& kv : o) if (kv.first == k) return &kv.second;
        return nullptr;
    }
};

class JParser {
public:
    static constexpr size_t kMaxBytes = 256 * 1024;
    static constexpr int kMaxDepth = 16;
    static bool parse(const std::string& text, JVal& out) {
        if (text.size() > kMaxBytes) return false;
        JParser p(text);
        p.ws();
        if (!p.value(out, 0)) return false;
        p.ws();
        return p.i_ == text.size();
    }
private:
    explicit JParser(const std::string& s) : s_(s) {}
    const std::string& s_;
    size_t i_ = 0;
    void ws() { while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_; }
    bool lit(const char* w) {
        size_t k = 0;
        while (w[k]) { if (i_ + k >= s_.size() || s_[i_ + k] != w[k]) return false; ++k; }
        i_ += k; return true;
    }
    bool str(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '"') return false;
        ++i_; out.clear();
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (i_ >= s_.size()) return false;
                char e = s_[i_++];
                switch (e) {
                case '"': out += '"'; break; case '\\': out += '\\'; break; case '/': out += '/'; break;
                case 'n': out += '\n'; break; case 't': out += '\t'; break; case 'r': out += '\r'; break;
                case 'b': out += '\b'; break; case 'f': out += '\f'; break;
                case 'u': if (i_ + 4 > s_.size()) return false; i_ += 4; out += '?'; break;
                default: return false;
                }
            } else if (static_cast<unsigned char>(c) < 0x20) return false;
            else out += c;
        }
        return false;
    }
    bool value(JVal& v, int depth) {
        if (depth > kMaxDepth || i_ >= s_.size()) return false;
        const char c = s_[i_];
        if (c == '{') {
            ++i_; v.t = JVal::Obj; ws();
            if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
            for (;;) {
                ws(); std::string k; if (!str(k)) return false;
                ws(); if (i_ >= s_.size() || s_[i_++] != ':') return false;
                ws(); JVal child; if (!value(child, depth + 1)) return false;
                v.o.emplace_back(std::move(k), std::move(child));
                ws(); if (i_ >= s_.size()) return false;
                if (s_[i_] == ',') { ++i_; continue; }
                if (s_[i_] == '}') { ++i_; return true; }
                return false;
            }
        }
        if (c == '[') {
            ++i_; v.t = JVal::Arr; ws();
            if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
            for (;;) {
                ws(); JVal child; if (!value(child, depth + 1)) return false;
                v.a.push_back(std::move(child));
                ws(); if (i_ >= s_.size()) return false;
                if (s_[i_] == ',') { ++i_; continue; }
                if (s_[i_] == ']') { ++i_; return true; }
                return false;
            }
        }
        if (c == '"') { v.t = JVal::Str; return str(v.s); }
        if (c == 't') { v.t = JVal::Bool; v.b = true; return lit("true"); }
        if (c == 'f') { v.t = JVal::Bool; v.b = false; return lit("false"); }
        if (c == 'n') { v.t = JVal::Null; return lit("null"); }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t j = i_;
            while (j < s_.size() && (s_[j] == '-' || s_[j] == '+' || s_[j] == '.' || s_[j] == 'e' || s_[j] == 'E' || (s_[j] >= '0' && s_[j] <= '9'))) ++j;
            double d = 0;
            auto r = std::from_chars(s_.data() + i_, s_.data() + j, d);   // locale-free
            if (r.ec != std::errc() || r.ptr != s_.data() + j) return false;
            v.t = JVal::Num; v.n = d; i_ = j; return true;
        }
        return false;
    }
};

inline const char* typeName(EqBandType t) {
    switch (t) {
    case EqBandType::LowPass: return "lowpass";   case EqBandType::HighPass: return "highpass";
    case EqBandType::Notch: return "notch";       case EqBandType::Bell: return "bell";
    case EqBandType::LowShelf: return "lowshelf"; case EqBandType::HighShelf: return "highshelf";
    default: return "off";
    }
}
inline EqBandType typeFromName(const std::string& s) {
    if (s == "lowpass") return EqBandType::LowPass;   if (s == "highpass") return EqBandType::HighPass;
    if (s == "notch") return EqBandType::Notch;       if (s == "bell") return EqBandType::Bell;
    if (s == "lowshelf") return EqBandType::LowShelf; if (s == "highshelf") return EqBandType::HighShelf;
    return EqBandType::NotSet;
}
inline void putFloat(std::string& o, float v) {
    char buf[40];
    auto r = std::to_chars(buf, buf + sizeof(buf), v);
    o.append(buf, r.ptr);
}

}  // namespace detail

// JSON: {"version":1,"channels":{"0":{"bypass":false,"bands":[{"type":"bell","enabled":true,"freq":1000,"gain":3,"q":0.7},...]},...}}
// Bad syntax: false and `out` = defaults. Unknown keys ignored. Missing = defaults. Values clamped.
inline std::string channelEqToJson(const ChannelEqBankParams& p0) {
    ChannelEqBankParams p = p0; p.sanitize();
    std::string o = "{\"version\":1,\"channels\":{";
    for (int c = 0; c < kChannelEqChannels; ++c) {
        if (c) o += ',';
        o += '"'; o += std::to_string(c); o += "\":{\"bypass\":"; o += p.ch[c].bypass ? "true" : "false"; o += ",\"bands\":[";
        for (int b = 0; b < kChannelEqBands; ++b) {
            const EqBand& e = p.ch[c].bands[b];
            if (b) o += ',';
            o += "{\"type\":\""; o += detail::typeName(e.type); o += "\",\"enabled\":"; o += e.enabled ? "true" : "false";
            o += ",\"freq\":"; detail::putFloat(o, e.freqHz);
            o += ",\"gain\":"; detail::putFloat(o, e.gainDb);
            o += ",\"q\":"; detail::putFloat(o, e.q); o += '}';
        }
        o += "]}";
    }
    o += "}}";
    return o;
}

inline bool channelEqFromJson(const std::string& text, ChannelEqBankParams& out) {
    out = ChannelEqBankParams{};
    detail::JVal root;
    if (!detail::JParser::parse(text, root) || root.t != detail::JVal::Obj) return false;
    const detail::JVal* chs = root.get("channels");
    if (chs && chs->t == detail::JVal::Obj) {
        for (auto& kv : chs->o) {
            if (kv.first.size() != 1 || kv.first[0] < '0' || kv.first[0] > '7') continue;   // unknown id ignored
            const int c = kv.first[0] - '0';
            const detail::JVal& cv = kv.second;
            if (cv.t != detail::JVal::Obj) continue;
            if (auto* by = cv.get("bypass")) if (by->t == detail::JVal::Bool) out.ch[c].bypass = by->b;
            auto* bs = cv.get("bands");
            if (bs && bs->t == detail::JVal::Arr) {
                for (size_t i = 0; i < bs->a.size() && i < static_cast<size_t>(kChannelEqBands); ++i) {
                    const detail::JVal& bv = bs->a[i];
                    if (bv.t != detail::JVal::Obj) continue;
                    EqBand& e = out.ch[c].bands[i];
                    if (auto* v = bv.get("type")) if (v->t == detail::JVal::Str) e.type = detail::typeFromName(v->s);
                    if (auto* v = bv.get("enabled")) if (v->t == detail::JVal::Bool) e.enabled = v->b;
                    if (auto* v = bv.get("freq")) if (v->t == detail::JVal::Num) e.freqHz = static_cast<float>(v->n);
                    if (auto* v = bv.get("gain")) if (v->t == detail::JVal::Num) e.gainDb = static_cast<float>(v->n);
                    if (auto* v = bv.get("q")) if (v->t == detail::JVal::Num) e.q = static_cast<float>(v->n);
                }
            }
        }
    }
    out.sanitize();
    return true;
}

class ChannelEqBank {
public:
    ChannelEqBank() { for (auto& s : slot_) s = ChannelEqBankParams{}; }

    // Off the audio thread. Resets all filter state.
    void prepare(double sampleRate) {
        std::lock_guard<std::mutex> lk(mx_);
        sr_ = sampleRate;
        latest_ = master_;
        for (int c = 0; c < kChannelEqChannels; ++c) {
            apply(st_[c].eq, latest_.ch[c]);
            st_[c].eq.prepare(sr_);
            st_[c].prev = st_[c].eq;
            st_[c].applied = latest_.ch[c];
            st_[c].xf = 0;
        }
    }
    void reset() { for (auto& s : st_) { s.eq.reset(); s.prev.reset(); s.xf = 0; } }   // not while process runs

    // ---- any thread ----
    void setParams(int ch, ChannelEqParams p) {
        if (!valid(ch)) return;
        p.sanitize();
        std::lock_guard<std::mutex> lk(mx_);
        master_.ch[ch] = p; publish();
    }
    void setBypass(int ch, bool bypass) {
        if (!valid(ch)) return;
        std::lock_guard<std::mutex> lk(mx_);
        master_.ch[ch].bypass = bypass; publish();
    }
    void setBand(int ch, int band, EqBand b) {
        if (!valid(ch) || band < 0 || band >= kChannelEqBands) return;
        std::lock_guard<std::mutex> lk(mx_);
        master_.ch[ch].bands[band] = b; master_.ch[ch].sanitize(); publish();
    }
    ChannelEqParams params(int ch) const {
        std::lock_guard<std::mutex> lk(mx_);
        return valid(ch) ? master_.ch[ch] : ChannelEqParams{};
    }
    std::string toJson() const { std::lock_guard<std::mutex> lk(mx_); return channelEqToJson(master_); }
    // Bad JSON: returns false and leaves the bank UNCHANGED.
    bool setJson(const std::string& text) {
        ChannelEqBankParams p;
        if (!channelEqFromJson(text, p)) return false;
        std::lock_guard<std::mutex> lk(mx_);
        master_ = p; publish(); return true;
    }

    // ---- audio thread: one thread calls process (all channels). No lock, no allocation. ----
    // buf = interleaved float, `channels` 1..8 (the audio channels of this mixer channel, e.g. 2).
    void process(int channelIndex, float* buf, int frames, int channels) {
        if (!valid(channelIndex) || channels < 1 || channels > micchain::kMaxChannels || frames <= 0 || !buf) return;
        fetch();
        St& s = st_[channelIndex];
        int done = 0;
        while (done < frames) {
            if (s.xf == 0 && s.applied != latest_.ch[channelIndex]) begin(s, latest_.ch[channelIndex]);
            const int n = frames - done;
            float* p = buf + static_cast<size_t>(done) * channels;
            if (s.xf == 0) { s.eq.process(p, n, channels); return; }
            const int len = n < s.xf ? n : s.xf;
            float old[kChunk * micchain::kMaxChannels];
            const int m = len < kChunk ? len : kChunk;
            for (int i = 0; i < m * channels; ++i) old[i] = p[i];
            s.prev.process(old, m, channels);
            s.eq.process(p, m, channels);
            for (int i = 0; i < m; ++i) {
                const float t = static_cast<float>(kChannelEqXfadeFrames - s.xf + i + 1) / static_cast<float>(kChannelEqXfadeFrames);
                for (int c = 0; c < channels; ++c) { const int k = i * channels + c; p[k] = old[k] * (1.f - t) + p[k] * t; }
            }
            s.xf -= m; done += m;
        }
    }

private:
    static constexpr int kChunk = 256;
    static bool valid(int ch) { return ch >= 0 && ch < kChannelEqChannels; }
    struct St { ParametricEq eq, prev; ChannelEqParams applied; int xf = 0; };

    static void apply(ParametricEq& pe, const ChannelEqParams& p) {
        for (int i = 0; i < kChannelEqBands; ++i) pe.bands[i] = p.bands[i];
        pe.enabled = !p.bypass;
        pe.update();
    }
    // Change: keep old filter (with state) as `prev`, new filter continues from copied state, blend over xfade.
    void begin(St& s, const ChannelEqParams& np) {
        const bool wasOn = !s.applied.bypass;
        s.prev = s.eq;
        apply(s.eq, np);
        if (np.bypass == false && !wasOn) s.eq.reset();   // stale state from before bypass
        s.applied = np;
        s.xf = kChannelEqXfadeFrames;
    }
    // writer (holds mx_)
    void publish() {
        slot_[w_] = master_;
        w_ = mid_.exchange(w_ | kDirty, std::memory_order_acq_rel) & 3;
    }
    // reader
    void fetch() {
        if (mid_.load(std::memory_order_acquire) & kDirty) {
            r_ = mid_.exchange(r_, std::memory_order_acq_rel) & 3;
            latest_ = slot_[r_];
        }
    }
    static constexpr int kDirty = 4;
    mutable std::mutex mx_;
    ChannelEqBankParams master_;
    ChannelEqBankParams slot_[3];
    ChannelEqBankParams latest_;
    int w_ = 0, r_ = 1;
    std::atomic<int> mid_{2};
    double sr_ = 48000.0;
    St st_[kChannelEqChannels];
};

}  // namespace ez::mix
