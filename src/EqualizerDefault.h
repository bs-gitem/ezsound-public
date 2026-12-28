// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "EZEdition.h"
#include "ezroute/JournalText.h"
#include <memory>

// Public equalizer only: Windows plays into the FxSound endpoint while the equalizer is on. This header is
// portable; EqualizerDefaultWindows.h holds the Windows part.
//
// The one rule: a role is changed back only while it still points to FxSound, so a newer choice stays.
// The equalizer never writes eCommunications and reads it only to find a last-resort output. The driver install
// rule (keepOutputs) can restore any role: Windows may move any role to a new device.
namespace ez::eqdefault {

enum class Role { console, multimedia, communications };
inline constexpr Role roles[] = {Role::console, Role::multimedia};          // the equalizer's own
inline constexpr Role installRoles[] = {Role::console, Role::multimedia, Role::communications};

struct Owner {
    std::uint32_t pid = 0;
    std::uint64_t created = 0;
    bool operator==(const Owner& other) const { return pid == other.pid && created == other.created; }
};

enum class Found { none, yes, unreadable };

class Backend {
public:
    virtual ~Backend() = default;
    virtual std::shared_ptr<void> lock() = 0;                       // empty = another process is restoring
    virtual bool readDefault(Role, std::wstring& id) = 0;           // false = no answer; empty id = no default
    virtual bool setDefault(Role, const std::wstring& id) = 0;
    virtual bool isFxSound(const std::wstring& id) = 0;
    virtual bool fxSoundActive() = 0;                               // an FxSound playback endpoint is active
    virtual bool activeOutput(const std::wstring& id) = 0;
    virtual bool usableOutput(const std::wstring& id) = 0;          // active and allowed by the output picker
    virtual std::wstring pageOutput() = 0;                          // the output of the Equalizer page
    virtual std::wstring otherOutput() = 0;                        // empty = no usable output
    virtual void savePageOutput(const std::wstring& id) = 0;
    virtual Found readJournal(std::string& bytes) = 0;
    virtual bool writeJournal(const std::string& bytes) = 0;        // on disk when it returns true
    virtual bool removeJournal() = 0;
    virtual Owner self() = 0;
    virtual bool alive(const Owner&) = 0;
    virtual bool startWatchdog() = 0;                               // true = a watchdog of this process is ready
    virtual void dismissWatchdog() = 0;
};

struct Journal {
    Owner owner;
    std::wstring fx, old[2];                                        // old[role]; empty = it was FxSound already
};

inline std::string encode(const Journal& journal) {
    using namespace ownaudio::journaltext;
    const auto id = [](const std::wstring& value) { return value.empty() ? std::string("-") : encodeId(value); };
    const auto payload = std::to_string(journal.owner.pid) + " " + std::to_string(journal.owner.created) + " " +
                         id(journal.fx) + " " + id(journal.old[0]) + " " + id(journal.old[1]) + "\n";
    return "EZEQ1 " + std::to_string(checksum(payload)) + "\n" + payload;
}

inline bool decode(const std::string& bytes, Journal& journal) {
    using namespace ownaudio::journaltext;
    const auto newline = bytes.find('\n');
    if (bytes.size() > 4096 || newline == std::string::npos) return false;
    const auto payload = bytes.substr(newline + 1);
    if (bytes.substr(0, newline) != "EZEQ1 " + std::to_string(checksum(payload))) return false;
    std::istringstream in(payload);
    in.imbue(std::locale::classic());
    Journal parsed;
    std::string fx, old[2];
    if (!(in >> parsed.owner.pid >> parsed.owner.created >> fx >> old[0] >> old[1]) ||
        !parsed.owner.pid || !decodeId(fx, parsed.fx)) return false;
    for (int i = 0; i < 2; ++i)
        if (old[i] != "-" && (!decodeId(old[i], parsed.old[i]) || parsed.old[i] == parsed.fx)) return false;
    journal = parsed;
    return true;
}

inline constexpr const char* busyMessage = "Another EZ Sound is changing the Windows output. Press Power again.";
inline constexpr const char* otherMessage = "EZ Sound is already using the equalizer in another window.";
inline constexpr const char* noDeviceMessage = "The FxSound playback device is not ready.";
inline constexpr const char* readMessage = "Windows did not report its output. Press Power again.";
inline constexpr const char* journalMessage = "EZ Sound could not save your old output, so nothing was changed.";
inline constexpr const char* watchdogMessage = "EZ Sound could not start its safety helper, so nothing was changed.";
inline constexpr const char* switchMessage = "Windows did not switch to the equalizer. Press Power again.";
inline constexpr const char* stuckMessage =
    "Your old output is not ready. Choose an output in Windows sound settings. EZ Sound also tries again.";
inline constexpr const char* movedMessage =
    "Your output is gone, so Windows now plays to another one. Choose an output, then turn on.";
inline constexpr const char* changedMessage =
    "Windows changed your output. Choose it in Equalizer output, then turn on.";
inline constexpr const char* engineOffMessage = "The output is busy or not there. Turn the equalizer on again.";

// Why the regular check ended the equalizer. stuck = it ended, but the old output could not be restored yet.
enum class Stop { no, userChanged, engineOff, stuck };

inline const char* stopMessage(Stop why) {
    return why == Stop::userChanged ? changedMessage : why == Stop::engineOff ? engineOffMessage
         : why == Stop::stuck ? stuckMessage : "";
}

class EqualizerDefault {
public:
    explicit EqualizerDefault(Backend& b) : backend(b) {}

    bool held() const { return held_; }
    bool pending() const { return pending_; }
    bool movedToOther() const { return movedToOther_; }

    // First use with no stored equalizer output: the present Windows default is the user's own choice.
    void rememberFirstOutput() {
        std::wstring now;
        if (backend.pageOutput().empty() && backend.readDefault(Role::multimedia, now) && backend.usableOutput(now))
            backend.savePageOutput(now);
    }

    // Sends Windows sound to the FxSound endpoint. Empty text = done. On a failure nothing stays changed.
    std::string take(const std::wstring& fx) {
        const auto guard = backend.lock();
        if (!guard) return busyMessage;
        Journal before;
        bool damaged = false;
        const auto found = load(before, damaged);
        if (found == Found::unreadable) return journalMessage;
        const bool hasPending = found == Found::yes && !damaged;
        if (hasPending && anotherOwns(before)) return otherMessage;
        if (fx.empty()) return noDeviceMessage;

        Journal next;
        next.owner = backend.self();
        next.fx = fx;
        std::wstring current[2];
        for (const auto role : roles) {
            const auto i = static_cast<int>(role);
            if (!backend.readDefault(role, current[i])) return readMessage;
            const bool isFx = current[i] == fx || (!current[i].empty() && backend.isFxSound(current[i]));
            // Never store FxSound as the old output. A pending journal still knows the real one.
            if (!isFx) next.old[i] = current[i];
            else if (hasPending) next.old[i] = before.old[i];
        }
        bool tried[2]{};
        const auto abandon = [&](const char* reason) -> std::string {
            bool putBack = true;
            for (const auto role : roles) {
                const auto i = static_cast<int>(role);
                if (!tried[i]) continue;
                std::wstring now;
                if (current[i] == fx || current[i].empty()) continue;
                if (backend.readDefault(role, now) && now != fx) continue;
                if (!backend.setDefault(role, current[i]) || !backend.readDefault(role, now) || now != current[i])
                    putBack = false;
            }
            if (!putBack) return stuckMessage;          // the journal and the watchdog stay
            if (hasPending) backend.writeJournal(encode(before));
            else backend.removeJournal();
            backend.dismissWatchdog();
            return reason;
        };
        if (!backend.writeJournal(encode(next))) return journalMessage;
        if (!backend.startWatchdog()) return abandon(watchdogMessage);
        for (const auto role : roles) {
            const auto i = static_cast<int>(role);
            if (current[i] == fx) continue;
            tried[i] = true;
            if (!backend.setDefault(role, fx)) return abandon(switchMessage);
        }
        for (const auto role : roles) {
            std::wstring now;
            if (!backend.readDefault(role, now) || now != fx) return abandon(switchMessage);
        }
        held_ = true;
        fx_ = fx;
        failedRestores_ = 0;
        pending_ = movedToOther_ = false;
        return {};
    }

    // The driver install. Windows may move a default to the new FxSound endpoint while the equalizer is off, and
    // then the user hears nothing. Each role that names FxSound afterwards gets its output from before `install`
    // back, also after a failed or cancelled install. Nothing is changed while the equalizer is on. Not on the
    // window thread: `pause` waits about 250 ms, and the wait ends by itself.
    template <class Install, class Pause> int keepOutputs(Install&& install, Pause&& pause) {
        std::wstring before[3];                                     // empty = leave that role alone
        {
            const auto guard = backend.lock();
            if (guard && !on())
                for (const auto role : installRoles) {
                    auto& id = before[static_cast<int>(role)];
                    if (!backend.readDefault(role, id) || (!id.empty() && backend.isFxSound(id))) id.clear();
                }
        }
        const auto result = install();
        // Up to 20 passes for the new endpoint, then 8 more: Windows may switch a moment after it appears.
        for (int pass = 0, seen = 0; seen < 8 && pass - seen < 20; ++pass) {
            if (pass) pause();
            const auto guard = backend.lock();
            if (!guard) continue;
            if (on()) break;
            if (backend.fxSoundActive()) ++seen;
            for (const auto role : installRoles) {
                const auto& old = before[static_cast<int>(role)];
                std::wstring now;
                if (old.empty() || !backend.readDefault(role, now) || now.empty()) continue;
                if (!backend.isFxSound(now)) continue;              // a newer choice of the user stays
                backend.setDefault(role, old);
            }
        }
        return result;
    }

    // Restores each role that still points to FxSound. True = nothing is left to restore.
    bool giveBack(bool lastTry = false) {
        const auto guard = backend.lock();
        if (!guard) return false;
        Journal journal;
        bool damaged = false;
        const auto found = load(journal, damaged);
        if (found == Found::unreadable) return false;
        if (found == Found::none) {
            held_ = false;
            failedRestores_ = 0;
            pending_ = false;
            // The page timer may still need the result of the last restore.
            backend.dismissWatchdog();
            return true;
        }
        if (!damaged && anotherOwns(journal)) return false;
        held_ = false;
        bool left = false, moved = false;
        const bool allowOther = lastTry || failedRestores_ >= 2;
        bool lookedUpOther = false;
        std::wstring otherOutput;
        for (const auto role : roles) {
            std::wstring now, check;
            if (!backend.readDefault(role, now)) { left = true; continue; }
            // The driver identity also finds FxSound after a reinstall or if the journal is damaged.
            const bool ours = !now.empty() && (now == journal.fx || backend.isFxSound(now));
            if (!ours) continue;                                    // a newer choice of the user stays
            auto target = damaged ? std::wstring() : journal.old[static_cast<int>(role)];
            if (target.empty() || !backend.activeOutput(target)) {
                target = backend.pageOutput();
                if (target.empty() || !backend.usableOutput(target)) {
                    if (!allowOther) { left = true; continue; }
                    const auto peer = role == Role::console ? Role::multimedia : Role::console;
                    if (!backend.readDefault(peer, target) || !backend.usableOutput(target)) {
                        if (!lookedUpOther) {
                            otherOutput = backend.otherOutput();
                            lookedUpOther = true;
                        }
                        target = otherOutput;
                    }
                    if (target.empty()) { left = true; continue; }
                    moved = true;
                }
            }
            if (!backend.setDefault(role, target) || !backend.readDefault(role, check) || check != target) left = true;
        }
        pending_ = left;
        if (left) {
            if (failedRestores_ < 2) ++failedRestores_;
            return false;
        }
        if (!backend.removeJournal()) return false;
        failedRestores_ = 0;
        movedToOther_ = moved;
        backend.dismissWatchdog();
        return true;
    }

    // At app start, on a device change, and in the watchdog.
    bool recoverAtStartup(bool lastTry = false) { return held_ || giveBack(lastTry); }

    // True while the equalizer is on and a role no longer points to FxSound.
    bool changedByUser() {
        if (!held_) return false;
        for (const auto role : roles) {
            std::wstring now;
            if (backend.readDefault(role, now) && now != fx_) return true;
        }
        return false;
    }

    // Every end of the equalizer: Windows first, then the engine, so no app plays into a dead endpoint.
    template <class StopEngine> bool release(StopEngine&& stopEngine) {
        const bool restored = giveBack();
        held_ = false;                                              // also after a busy lock: the regular check tries again
        pending_ = !restored;
        stopEngine();
        return restored;
    }

    // The regular check while on. `engineOn` false = the engine turned its power off (output busy or gone).
    // Any answer but no: the equalizer has ended, through release().
    template <class StopEngine> Stop watch(bool engineOn, StopEngine&& stopEngine) {
        if (!held_) return Stop::no;
        const auto why = !engineOn ? Stop::engineOff : changedByUser() ? Stop::userChanged : Stop::no;
        if (why == Stop::no) return why;
        return release(stopEngine) ? why : Stop::stuck;
    }

private:
    // The equalizer is on: a journal with a live owner. An unreadable journal counts as on.
    bool on() {
        Journal journal;
        bool damaged = false;
        const auto found = load(journal, damaged);
        return found == Found::unreadable || (found == Found::yes && !damaged && backend.alive(journal.owner));
    }
    Found load(Journal& journal, bool& damaged) {
        std::string bytes;
        const auto found = backend.readJournal(bytes);
        damaged = found == Found::yes && !decode(bytes, journal);
        return found;
    }
    bool anotherOwns(const Journal& journal) {
        return !(journal.owner == backend.self()) && backend.alive(journal.owner);
    }

    Backend& backend;
    bool held_ = false;
    bool pending_ = false, movedToOther_ = false;
    int failedRestores_ = 0;
    std::wstring fx_;
};

} // namespace ez::eqdefault
