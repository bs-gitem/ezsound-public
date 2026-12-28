// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace ezmix {

inline constexpr std::array<std::string_view, 5> sessionChannelIds{
    "system", "browser", "music", "game", "chat"
};

inline std::optional<std::size_t> sessionChannelIndex(std::string_view id) {
    for (std::size_t i = 0; i < sessionChannelIds.size(); ++i)
        if (sessionChannelIds[i] == id) return i;
    return {};
}

using SessionAssignments = std::map<std::string, std::string, std::less<>>;
using SessionChannelPeaks = std::array<std::optional<float>, sessionChannelIds.size()>;

struct StereoPeak { float left{}, right{}; };
// hasApp with no peak: an app is on the channel and its level cannot be read.
struct SessionLevel { bool hasApp{}; std::optional<StereoPeak> peak; };
using SessionChannelLevels = std::array<SessionLevel, sessionChannelIds.size()>;

inline bool validSessionScalar(float value) noexcept { return value >= 0.f && value <= 1.f; }

struct SessionVolumeKey {
    std::wstring output, instance;

    bool operator<(const SessionVolumeKey& other) const {
        return std::tie(output, instance) < std::tie(other.output, other.instance);
    }
};

struct VolumeSession {
    SessionVolumeKey key;
    std::string exe; // The same normalized name as the saved assignment.
    bool systemSounds{};
    bool onActiveOutput{}; // A live session may still be reachable for restore after an output changes.
    std::wstring persistent; // Windows keeps a level under this identifier across app restarts.
    std::uint32_t pid{};     // pid and created name one process run. Zero for system sounds.
    std::uint64_t created{};
};

struct SessionVolumeValues {
    std::optional<float> gain; // Windows scalar, 0 to 1. Empty until explicitly saved or set.
    std::optional<bool> mute;
};

// ended: the session or its app is gone. Nothing was written, and Windows keeps the last level for the app.
enum class SessionWrite { retry, failed, unchanged, written, changedOutside, ended };

struct SessionVolumeEdit {
    SessionVolumeKey key;
    SessionVolumeValues target;
    SessionVolumeValues expected; // During restore, compare each field just before writing it.
    SessionVolumeValues before;
    SessionWrite gainResult{SessionWrite::retry}, muteResult{SessionWrite::retry};
    // A live write tried again: expected holds the value before the first attempt.
    bool reapply{};
};

// One Windows value that EZ Sound changed. Windows holds written or pending if nobody else changed it.
template <class T> struct SessionJournalValue {
    std::optional<T> original, written, pending; // pending: saved before the Windows write.

    bool owed() const { return written || pending; }
    bool operator==(const SessionJournalValue& other) const {
        return original == other.original && written == other.written && pending == other.pending;
    }
};

struct SessionJournalEntry {
    SessionVolumeKey key;
    std::wstring persistent;
    std::string exe;
    bool systemSounds{};
    std::uint32_t pid{};
    std::uint64_t created{};
    std::uint64_t saved{}; // Unix seconds when the session was last known. Zero: now.
    SessionJournalValue<float> gain;
    SessionJournalValue<bool> mute;
};

// Keeps the originals across a forced stop. save() replaces the whole record or leaves the old one.
// It returns false when the owner must try again. discard() removes the record.
class SessionJournal {
public:
    virtual ~SessionJournal() = default;
    virtual std::vector<SessionJournalEntry> load() = 0;
    virtual bool ready() const = 0;
    virtual bool save(const std::vector<SessionJournalEntry>& entries, bool writeAhead = false) = 0;
    virtual void discard() = 0;
    virtual std::uint64_t now() const = 0;
};

class SessionVolumeAdapter {
public:
    virtual ~SessionVolumeAdapter() = default;
    // Include live sessions on inactive outputs while they are still reachable for restore.
    // Omit an existing key only when its old session is gone. Keep it on a transient scan error.
    virtual std::vector<VolumeSession> scan() = 0;
    // Report each field separately. An unguarded write requires a snapshot of both fields.
    // Call writeAhead once, after every before value is read. Write only if it returns true.
    virtual void applyBatch(std::vector<SessionVolumeEdit>& edits, const std::function<bool()>& writeAhead) = 0;
    virtual SessionVolumeValues read(const SessionVolumeKey& key) = 0; // A field that cannot be read is empty.
    virtual bool ended(std::uint32_t pid, std::uint64_t created) = 0; // That process run is over.
    virtual std::optional<StereoPeak> peak(const SessionVolumeKey& key) = 0;
};

// UI side of adoptedMutes(). It never overrides a mute that the user or the saved state chose.
class AdoptedMuteView {
public:
    void choose(int channel) { chosen |= 1u << channel; }

    template <class Show> void update(unsigned adopted, Show&& show) {
        const auto changed = (adopted ^ shown) & ~chosen;
        shown = adopted;
        for (int i = 0; i < static_cast<int>(sessionChannelIds.size()); ++i)
            if (changed & (1u << i)) show(i, (adopted & (1u << i)) != 0);
    }

private:
    unsigned chosen{}, shown{};
};

// One owner thread. Call rescan on discovery and flush after a group of queued edits.
// Scan and meter reads do not reapply an edit a live session has already accepted.
class SessionChannelVolume {
public:
    explicit SessionChannelVolume(SessionVolumeAdapter& source, SessionJournal* record = nullptr)
        : adapter(source), journal(record) {
        if (journal) orphans = journal->load();
    }

    void setAssignments(SessionAssignments rules) {
        if (rules == assignments) return;
        assignments = std::move(rules);
        assignmentRevision = revision;
        retrySave = true;
    }

    void setChannel(std::string_view id, const SessionVolumeValues& values) {
        const auto channel = sessionChannelIndex(id);
        if (!channel) return;
        auto& setting = settings[*channel];
        if (values.gain && validSessionScalar(*values.gain))
            setting.gain = {*values.gain, ++revision};
        if (values.mute) setting.mute = {*values.mute, ++revision};
        retrySave = true;
    }

    void rescan() {
        std::map<SessionVolumeKey, Managed> found;
        for (auto& info : adapter.scan()) {
            auto prior = sessions.extract(info.key);
            const auto& key = info.key;
            auto& session = found[key];
            if (!prior.empty()) session = std::move(prior.mapped());
            session.info = std::move(info);
        }
        for (const auto& [key, session] : sessions) keepForLater(session); // Only ended sessions are left.
        sessions.swap(found);
        if (!journal || journal->ready()) adopt();
        flush();
    }

    void flush() {
        if (retrySave && revision && journal && !journal->ready()) {
            orphans = journal->load();
            if (journal->ready()) adopt();
            else {
                retrySave = false;
                recoveryBlocked = true;
            }
        }
        restoreDeparted(false);
        if (!retrySave) return;
        std::vector<SessionVolumeEdit> edits;
        for (const auto& [key, session] : sessions) {
            if (!session.info.onActiveOutput || !session.channel || session.channel != channelOf(session.info) ||
                session.unread)
                continue;
            const auto& setting = settings[*session.channel];
            SessionVolumeValues target{pending(setting.gain, session.gain), pending(setting.mute, session.mute)};
            if (!target.gain && !target.mute) continue;
            SessionVolumeEdit edit{key, target, {}, {}};
            if (target.gain) edit.expected.gain = retryFrom(setting.gain, session.gain);
            if (target.mute) edit.expected.mute = retryFrom(setting.mute, session.mute);
            edit.reapply = edit.expected.gain || edit.expected.mute;
            edits.push_back(std::move(edit));
        }
        if (edits.empty()) {
            if (unsaved) persist(); // Drop the pending values of the last write, once the edits stop.
            return;
        }

        adapter.applyBatch(edits, [this, &edits] {
            recoveryBlocked = !persist(&edits);
            return !recoveryBlocked;
        });
        if (recoveryBlocked) {
            retrySave = false;
            return;
        }
        for (const auto& edit : edits) {
            auto& session = sessions.at(edit.key);
            if (!session.gain.lastWrite && edit.gainResult == SessionWrite::written)
                session.original.gain = edit.before.gain;
            if (!session.mute.lastWrite && edit.muteResult == SessionWrite::written)
                session.original.mute = edit.before.mute;
            const auto& setting = settings[*session.channel];
            accept(session.gain, setting.gain, edit.target.gain, edit.before.gain, edit.gainResult);
            accept(session.mute, setting.mute, edit.target.mute, edit.before.mute, edit.muteResult);
        }
    }

    SessionChannelLevels levels() {
        SessionChannelLevels result{};
        for (const auto& [key, session] : sessions) {
            const auto channel = channelOf(session.info);
            if (!channel || !session.info.onActiveOutput) continue;
            auto& level = result[*channel];
            level.hasApp = true;
            const auto value = adapter.peak(key);
            if (!value || !validSessionScalar(value->left) || !validSessionScalar(value->right)) continue;
            if (!level.peak) level.peak = value;
            else level.peak = StereoPeak{(std::max)(level.peak->left, value->left),
                                         (std::max)(level.peak->right, value->right)};
        }
        return result;
    }

    // The larger side of each channel.
    SessionChannelPeaks peaks() {
        SessionChannelPeaks result{};
        const auto all = levels();
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all[i].peak) result[i] = (std::max)(all[i].peak->left, all[i].peak->right);
        return result;
    }

    // Live writes given up after repeated setter failures. The owner reports them.
    unsigned abandonedWrites() const { return abandoned; }
    bool recoverySaveBlocked() const { return recoveryBlocked; }

    // Returns false when a running session could not be restored. Pending slider edits are dropped.
    bool close() {
        const bool restored = restoreDeparted(true);
        // Also when nothing needed a write. After a normal close an old record must not restore
        // over a newer choice, so a record that could not be brought up to date is removed.
        bool saved = persist();
        for (int i = 0; i < 4 && !saved; ++i) { // A scanner can hold the file for a moment.
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            saved = persist();
        }
        if (!saved) journal->discard();
        return restored;
    }

    // A bit for each channel with no mute setting that holds an app an earlier run left muted.
    unsigned adoptedMutes() const {
        unsigned result{};
        for (const auto& [key, session] : sessions) {
            const auto channel = channelOf(session.info);
            if (channel && session.info.onActiveOutput && session.adoptedMute && !settings[*channel].mute.value)
                result |= 1u << *channel;
        }
        return result;
    }

private:
    enum class Match { sameRun, endedRun, sibling };

    template <class T> struct Setting {
        std::optional<T> value;
        std::uint64_t revision{};
    };
    template <class T> struct Field {
        std::optional<T> lastWrite;
        std::uint64_t revision{};
        bool overridden{};
        std::optional<T> failedFrom; // The value before the first failed attempt at failedRevision.
        std::uint64_t failedRevision{};
        int failures{};
    };
    struct Managed {
        VolumeSession info;
        std::optional<std::size_t> channel;
        SessionVolumeValues original;
        Field<float> gain;
        Field<bool> mute;
        bool examined{};    // The journal was searched for this session.
        bool unread{};      // It has a journal entry but Windows did not answer. Write nothing yet.
        bool adoptedMute{}; // Windows had it muted when its journal entry was adopted.
    };
    struct ChannelSettings { Setting<float> gain; Setting<bool> mute; };

    std::optional<std::size_t> channelOf(const VolumeSession& session) const {
        if (session.systemSounds) return sessionChannelIndex("system");
        const auto rule = assignments.find(session.exe);
        return rule == assignments.end() || session.exe.empty() ? std::nullopt : sessionChannelIndex(rule->second);
    }

    template <class T> static std::optional<T> pending(const Setting<T>& setting, const Field<T>& field) {
        return setting.revision != field.revision ? setting.value : std::nullopt;
    }

    template <class T> static std::optional<T> retryFrom(const Setting<T>& setting, const Field<T>& field) {
        return field.failures && field.failedRevision == setting.revision ? field.failedFrom : std::nullopt;
    }

    template <class T> void accept(Field<T>& field, const Setting<T>& setting, std::optional<T> target,
                                   std::optional<T> before, SessionWrite result) {
        if (!target || result == SessionWrite::retry || result == SessionWrite::ended) return;
        if (result == SessionWrite::failed) {
            if (!field.failures || field.failedRevision != setting.revision) {
                field.failedFrom = before;
                field.failedRevision = setting.revision;
                field.failures = 0;
            }
            if (++field.failures < maxWriteAttempts) return; // Stays pending.
            field.revision = setting.revision;
            field.failures = 0;
            ++abandoned;
            return;
        }
        field.failures = 0;
        field.revision = setting.revision;
        field.overridden = false;
        if (result == SessionWrite::written) field.lastWrite = target;
        else if (field.lastWrite != target) field.lastWrite.reset();
    }

    static bool sameApp(const SessionJournalEntry& entry, const VolumeSession& info) {
        return entry.exe == info.exe && entry.systemSounds == info.systemSounds;
    }

    static bool sameRun(const SessionJournalEntry& entry, const VolumeSession& info) {
        return !(info.key < entry.key) && !(entry.key < info.key) && sameApp(entry, info) &&
               entry.created == info.created;
    }

    // Two instances of one app can share the Windows identifier. Their entries are used only when each
    // field that two of them owe had the same original.
    static bool agree(const std::vector<std::size_t>& matches, const std::vector<SessionJournalEntry>& entries) {
        const auto same = [&](auto field) {
            const SessionJournalEntry* first{};
            for (const auto i : matches) {
                const auto& value = entries[i].*field;
                if (!value.owed()) continue;
                if (!first) first = &entries[i];
                else if (value.original != (first->*field).original) return false;
            }
            return true;
        };
        return same(&SessionJournalEntry::gain) && same(&SessionJournalEntry::mute);
    }

    // Takes back the originals of sessions that an earlier run changed, and gives a new instance of a
    // running app the originals of the instance that was here before it. Writes nothing to Windows.
    void adopt() {
        std::vector<SessionJournalEntry> siblings; // What the sessions examined before this scan hold.
        for (auto& [key, session] : sessions) {
            session.unread = false; // Only a failed read of this scan counts.
            if (!session.examined) continue;
            if (auto entry = entryOf(session, nullptr)) siblings.push_back(std::move(*entry));
        }
        std::vector<bool> used(orphans.size());
        for (const auto pass : {Match::sameRun, Match::endedRun, Match::sibling}) {
            const bool sibling = pass == Match::sibling;
            const auto& entries = sibling ? siblings : orphans;
            for (auto& [key, session] : sessions) {
                const auto& info = session.info;
                if (session.examined || session.unread || (!info.systemSounds && info.exe.empty()))
                    continue; // Done, to be read again, or the owner is not known yet.
                std::vector<std::size_t> matches;
                for (std::size_t i = 0; i < entries.size(); ++i) {
                    const auto& entry = entries[i];
                    if (pass == Match::sameRun ? !used[i] && sameRun(entry, info)
                              : !info.persistent.empty() && entry.persistent == info.persistent &&
                                entry.key.output == key.output && sameApp(entry, info) &&
                                (sibling || info.systemSounds || adapter.ended(entry.pid, entry.created)))
                        matches.push_back(i);
                }
                if (matches.empty()) continue;
                if (pass != Match::sameRun && !agree(matches, entries)) {
                    session.examined = true; // Nobody can tell which original is its own.
                    continue;
                }
                const auto current = adapter.read(key);
                session.unread = !current.gain || !current.mute;
                if (session.unread) continue; // Try again at the next scan.
                for (const auto i : matches) {
                    take(session.gain, session.original.gain, entries[i].gain, *current.gain);
                    take(session.mute, session.original.mute, entries[i].mute, *current.mute);
                    if (!sibling) used[i] = true;
                }
                if (session.gain.lastWrite || session.mute.lastWrite) {
                    session.channel = channelOf(info); // Otherwise flush() would restore it at once.
                    session.adoptedMute = sibling ? session.mute.lastWrite == true : *current.mute;
                }
                // An entry of an ended run can be older than the level that a running instance has now.
                session.examined = pass != Match::endedRun;
                unsaved = true; // A field that the user changed leaves the journal.
            }
        }
        std::size_t next{};
        for (std::size_t i = 0; i < orphans.size(); ++i)
            if (!used[i]) { if (next != i) orphans[next] = std::move(orphans[i]); ++next; }
        orphans.resize(next);
        for (auto& [key, session] : sessions)
            if (!session.unread && (session.info.systemSounds || !session.info.exe.empty())) session.examined = true;
    }

    template <class T> static void take(Field<T>& field, std::optional<T>& original,
                                        const SessionJournalValue<T>& saved, T current) {
        if (field.lastWrite || (saved.pending != current && saved.written != current))
            return; // Already taken, or not our value: it is the user's.
        field.lastWrite = current;
        original = saved.original;
    }

    // The journal entry of a session, with the values that are about to be written when edit is given.
    static std::optional<SessionJournalEntry> entryOf(const Managed& session, const SessionVolumeEdit* edit) {
        SessionJournalEntry entry{session.info.key, session.info.persistent, session.info.exe,
                                  session.info.systemSounds, session.info.pid, session.info.created};
        const auto fill = [edit](auto& saved, const auto& field, const auto& original, auto target, auto before) {
            saved.written = field.lastWrite;
            if (edit && target && before && target != before) saved.pending = target;
            if (saved.owed()) saved.original = field.lastWrite ? original : before;
        };
        const SessionVolumeValues none;
        const auto& target = edit ? edit->target : none;
        const auto& before = edit ? edit->before : none;
        fill(entry.gain, session.gain, session.original.gain, target.gain, before.gain);
        fill(entry.mute, session.mute, session.original.mute, target.mute, before.mute);
        if (!entry.gain.owed() && !entry.mute.owed()) return {};
        return entry;
    }

    // False when the record on disk is out of date. unsaved then makes a later flush() try again.
    bool persist(const std::vector<SessionVolumeEdit>* edits = nullptr) {
        if (!journal) return true;
        unsaved = false;
        auto entries = orphans;
        for (const auto& [key, session] : sessions) {
            const SessionVolumeEdit* edit{};
            if (edits)
                for (const auto& candidate : *edits)
                    if (!(candidate.key < key) && !(key < candidate.key)) edit = &candidate;
            if (auto entry = entryOf(session, edit)) {
                unsaved = unsaved || entry->gain.pending || entry->mute.pending;
                entries.push_back(std::move(*entry));
            }
        }
        if (journal->save(entries, edits != nullptr)) return true;
        unsaved = true;
        return false;
    }

    // A session that ended with our values: Windows keeps them for the app, so keep the originals.
    void keepForLater(const Managed& session) {
        if (!journal) return;
        unsaved = true;
        if (auto entry = entryOf(session, nullptr)) {
            entry->saved = journal->now();
            orphans.push_back(std::move(*entry));
        }
    }

    template <class T> static void finishRestore(Field<T>& field, SessionWrite result) {
        if (!field.lastWrite || result == SessionWrite::retry) return;
        field.lastWrite.reset();
        if (result == SessionWrite::ended) return;
        field.overridden = result == SessionWrite::changedOutside;
        if (!field.overridden) field.revision = 0;
    }

    bool restoreDeparted(bool closing) {
        std::vector<SessionVolumeEdit> edits;
        for (const auto& [key, session] : sessions) {
            if (!closing && session.channel == channelOf(session.info)) continue;
            const SessionVolumeValues expected{session.gain.lastWrite, session.mute.lastWrite};
            const SessionVolumeValues target{expected.gain ? session.original.gain : std::nullopt,
                                             expected.mute ? session.original.mute : std::nullopt};
            if (target.gain || target.mute) edits.push_back({key, target, expected, {}});
        }
        if (!edits.empty()) adapter.applyBatch(edits, [] { return true; }); // Restore uses the saved originals.
        for (const auto& edit : edits) {
            auto& session = sessions.at(edit.key);
            if (edit.gainResult == SessionWrite::ended || edit.muteResult == SessionWrite::ended) keepForLater(session);
            finishRestore(session.gain, edit.gainResult);
            finishRestore(session.mute, edit.muteResult);
        }

        bool allRestored = true;
        for (auto& entry : sessions) {
            auto& session = entry.second;
            const auto next = closing ? std::nullopt : channelOf(session.info);
            if (!closing && session.channel == next) continue;
            if (session.gain.lastWrite || session.mute.lastWrite) {
                allRestored = false;
                continue;
            }
            // A direct move to another channel still respects a Windows override until the next edit.
            const auto gainRevision = next ? holdOverride(settings[*next].gain, session.gain) : 0;
            const auto muteRevision = next ? holdOverride(settings[*next].mute, session.mute) : 0;
            session.gain = {{}, gainRevision, next.has_value() && session.gain.overridden};
            session.mute = {{}, muteRevision, next.has_value() && session.mute.overridden};
            session.original = {};
            session.adoptedMute = false;
            session.channel = next;
        }
        if (!edits.empty()) persist();
        return allRestored;
    }

    template <class T> std::uint64_t holdOverride(const Setting<T>& setting, const Field<T>& field) const {
        return field.overridden && setting.revision <= assignmentRevision ? setting.revision : 0;
    }

    static constexpr int maxWriteAttempts = 3;
    unsigned abandoned{};
    SessionVolumeAdapter& adapter;
    SessionJournal* journal{};
    std::vector<SessionJournalEntry> orphans; // Saved entries with no live session.
    bool unsaved{}, retrySave{true}, recoveryBlocked{};
    SessionAssignments assignments;
    std::map<SessionVolumeKey, Managed> sessions;
    std::array<ChannelSettings, sessionChannelIds.size()> settings{};
    std::uint64_t revision{}, assignmentRevision{};
};

} // namespace ezmix
