// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../src/mix/SessionChannelVolume.h"
#include "../src/mix/SessionJournalFile.h"
#include "../src/mix/ChannelPeaks.h"
#include <chrono>
#include <cstdio>
#include <thread>

using namespace ezmix;

namespace {
int failures = 0;

void expect(bool ok, const char* detail) {
    if (!ok) { ++failures; std::printf("FAIL %s\n", detail); }
}

class FakePeakMeter final : public IAudioMeterInformation {
public:
    explicit FakePeakMeter(UINT channels) : channelCount(channels) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE GetPeakValue(float*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD*) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT* count) override {
        *count = channelCount;
        return countResult;
    }

    HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT32 count, float* values) override {
        valuesCalled = true;
        if (FAILED(valuesResult)) return valuesResult;
        if (count != 2) return E_INVALIDARG;
        values[0] = 0.25f;
        values[1] = 0.75f;
        return S_OK;
    }

    HRESULT countResult{S_OK};
    HRESULT valuesResult{S_OK};
    bool valuesCalled{};

private:
    UINT channelCount;
};

void testReadStereoPeak() {
    FakePeakMeter idle(0);
    const auto silence = readStereoPeak(idle);
    expect(silence && silence->left == 0.0f && silence->right == 0.0f && !idle.valuesCalled,
           "an idle session with no channel reads as silence");

    FakePeakMeter playing(2);
    const auto peak = readStereoPeak(playing);
    expect(peak && peak->left == 0.25f && peak->right == 0.75f,
           "a playing session keeps its left and right peak");

    FakePeakMeter failedCount(0);
    failedCount.countResult = E_FAIL;
    expect(!readStereoPeak(failedCount), "a failed channel count gives no value");

    FakePeakMeter failedValues(2);
    failedValues.valuesResult = E_FAIL;
    expect(!readStereoPeak(failedValues), "a failed peak read gives no value");
}

class FakeAdapter final : public SessionVolumeAdapter {
public:
    struct Running {
        VolumeSession info;
        float gain{0.8f};
        bool mute{};
        float meter{}, meterRight{-1.f};   // below zero: a mono app
        bool meterReadable{true};
        bool canWriteGain{true};
        bool readable{true};
        bool exited{}; // The app ended between the scan and the write.
    };

    Running& add(const wchar_t* output, const wchar_t* instance, const char* exe, bool system = false) {
        const SessionVolumeKey key{output, instance};
        auto& session = running.emplace(key, Running{{key, exe, system, true}}).first->second;
        session.info.persistent = std::wstring(output) + L"|" + std::wstring(session.info.exe.begin(), session.info.exe.end());
        if (!system) session.info.created = session.info.pid = ++processes;
        return session;
    }

    std::vector<VolumeSession> scan() override {
        ++scans;
        std::vector<VolumeSession> result;
        for (const auto& entry : running) result.push_back(entry.second.info);
        return result;
    }

    SessionVolumeValues read(const SessionVolumeKey& key) override {
        const auto& session = running.at(key);
        if (!session.readable) return {};
        return {session.gain, session.mute};
    }

    bool ended(std::uint32_t, std::uint64_t created) override {
        for (const auto& entry : running)
            if (entry.second.info.created == created && created) return false;
        return true;
    }

    void applyBatch(std::vector<SessionVolumeEdit>& edits, const std::function<bool()>& writeAhead) override {
        for (auto& edit : edits) {
            auto& session = running.at(edit.key);
            edit.before = {session.gain, session.mute};
        }
        if (!writeAhead()) return;
        if (stopBeforeWrite) throw ForcedStop{};
        for (auto& edit : edits) {
            auto& session = running.at(edit.key);
            if (session.exited) {
                edit.gainResult = edit.muteResult = SessionWrite::ended;
                continue;
            }
            if (session.canWriteGain) edit.gainResult = apply(session.gain, edit.target.gain, edit.expected.gain);
            else if (edit.target.gain && !edit.expected.gain) edit.gainResult = SessionWrite::failed;
            edit.muteResult = apply(session.mute, edit.target.mute, edit.expected.mute);
        }
        batches.push_back(edits);
        if (stopAfterWrite) throw ForcedStop{};
    }

    std::optional<StereoPeak> peak(const SessionVolumeKey& key) override {
        const auto& app = running.at(key);
        if (!app.meterReadable) return {};
        return StereoPeak{app.meter, app.meterRight < 0.f ? app.meter : app.meterRight};
    }

    struct ForcedStop {};
    bool stopBeforeWrite{}, stopAfterWrite{};
    std::uint32_t processes{100};
    int scans{};
    std::vector<std::vector<SessionVolumeEdit>> batches;
    std::map<SessionVolumeKey, Running> running;

private:
    template <class T> static SessionWrite apply(T& current, std::optional<T> target, std::optional<T> expected) {
        if (!target) return SessionWrite::unchanged;
        if (expected && current != *expected) return SessionWrite::changedOutside;
        if (current == *target) return SessionWrite::unchanged;
        current = *target;
        return SessionWrite::written;
    }
};

// Fault: insert edits.resize(1) before the applyBatch call in flush().
void testBatchAcrossOutputs() {
    FakeAdapter io;
    SessionChannelVolume channels(io);
    const auto& first = io.add(L"headphones", L"instance-one", "player.exe");
    const auto& second = io.add(L"speakers", L"instance-one", "player.exe");
    const auto& third = io.add(L"speakers", L"instance-two", "radio.exe");
    const auto& other = io.add(L"speakers", L"instance-three", "game.exe");
    channels.setAssignments({{"player.exe", "music"}, {"radio.exe", "music"}, {"game.exe", "game"}});
    channels.rescan();
    channels.setChannel("music", {0.2f, {}});
    channels.setChannel("music", {0.5f, false});
    channels.setChannel("music", {0.4f, true});
    expect(io.batches.empty(), "drag samples wait for the worker flush");
    channels.flush();
    expect(io.scans == 1, "slider and mute edits reuse the session cache");
    expect(io.batches.size() == 1 && io.batches.front().size() == 3, "one batch covers all three sessions");
    expect(first.gain == 0.4f && second.gain == 0.4f && third.gain == 0.4f, "latest drag value reaches both outputs");
    expect(first.mute && second.mute && third.mute && other.gain == 0.8f && !other.mute, "mute stays within the channel");
}

// Fault: remove flush() at the end of rescan().
void testLateSession() {
    FakeAdapter io;
    SessionChannelVolume channels(io);
    channels.setAssignments({{"player.exe", "music"}, {"radio.exe", "music"}});
    channels.setChannel("music", {0.3f, true});
    channels.rescan();
    const auto& first = io.add(L"speakers", L"late", "player.exe");
    channels.flush();
    expect(io.batches.empty(), "flush alone does not discover a late app");
    channels.rescan();
    expect(first.gain == 0.3f && first.mute, "next scan applies both saved fields to a late app");
    const auto& second = io.add(L"speakers", L"late-again", "player.exe");
    const auto& third = io.add(L"speakers", L"late-radio", "radio.exe");
    channels.rescan();
    expect(second.gain == 0.3f && second.mute && third.gain == 0.3f && third.mute,
           "new sessions and new assigned apps also inherit the setting");
    expect(io.batches.size() == 2 && io.batches.back().size() == 2, "the first session is never rewritten by the second scan");

    // Observe a missed scan between lifetimes, even if the adapter reuses a key.
    const auto key = first.info.key;
    io.running.erase(key);
    channels.rescan();
    const auto& returning = io.add(L"speakers", L"late", "player.exe");
    channels.rescan();
    expect(returning.gain == 0.3f && returning.mute, "a returning session inherits both settings");
    expect(io.batches.size() == 3 && io.batches.back().size() == 1, "only the returning session is written");
    expect(channels.close() && returning.gain == 0.8f && !returning.mute, "the returning lifetime restores its own values");
}

// Fault: key the rescan cache by instance alone.
void testOutputChange() {
    FakeAdapter io;
    SessionChannelVolume channels(io);
    auto& old = io.add(L"headphones", L"session", "player.exe");
    channels.setAssignments({{"player.exe", "music"}});
    channels.setChannel("music", {0.4f, {}});
    channels.rescan();
    old.info.onActiveOutput = false;
    auto& replacement = io.add(L"speakers", L"session", "player.exe");
    channels.rescan();
    expect(replacement.gain == 0.4f, "a same-named instance on the new output receives the level");
    channels.setChannel("music", {0.2f, {}});
    channels.flush();
    expect(old.gain == 0.4f && replacement.gain == 0.2f, "fader writes target active outputs only");
    expect(channels.close() && old.gain == 0.8f && replacement.gain == 0.8f, "both reachable output sessions restore");
}

// Fault: replace the pending gain with pending(...).value_or(1.f).
void testNoImplicitWrites() {
    FakeAdapter io;
    SessionChannelVolume channels(io);
    const auto& assigned = io.add(L"speakers", L"one", "player.exe");
    const auto& unknown = io.add(L"speakers", L"two", "other.exe");
    channels.setAssignments({{"player.exe", "music"}});
    channels.rescan();
    channels.setChannel("music", {1.1f, {}});
    channels.flush();
    expect(io.batches.empty(), "unset fields and an invalid gain do not write to Windows");
    channels.setChannel("music", {{}, true});
    channels.flush();
    expect(assigned.gain == 0.8f && assigned.mute, "a mute-only edit leaves the original level alone");
    channels.setChannel("music", {1.f, {}});
    channels.flush();
    expect(assigned.gain == 1.f && assigned.mute, "an explicit 100 percent edit is valid");
    expect(unknown.gain == 0.8f && !unknown.mute, "the unassigned app never receives the edit");
}

// Fault: pass an empty expected value to the restore batch instead of the last written fields.
void testConditionalRestore() {
    FakeAdapter io;
    SessionChannelVolume channels(io);
    auto& leaving = io.add(L"speakers", L"one", "player.exe");
    auto& closing = io.add(L"headphones", L"two", "radio.exe");
    auto& ended = io.add(L"headphones", L"three", "radio.exe");
    leaving.gain = 0.65f;
    closing.mute = true;
    const auto endedKey = ended.info.key;
    channels.setAssignments({{"player.exe", "music"}, {"radio.exe", "chat"}});
    channels.setChannel("music", {0.4f, true});
    channels.setChannel("chat", {0.5f, false});
    channels.setChannel("game", {0.2f, true});
    channels.rescan();

    leaving.gain = 0.7f; // Windows override after EZ Sound's last gain write.
    channels.setAssignments({{"player.exe", "game"}, {"radio.exe", "chat"}});
    channels.flush();
    expect(leaving.gain == 0.7f && leaving.mute, "moving to a channel with a saved gain preserves a Windows override");
    channels.setAssignments({{"radio.exe", "chat"}});
    channels.flush();
    expect(leaving.gain == 0.7f && !leaving.mute, "unassign restores mute and preserves the Windows gain");

    io.running.erase(endedKey);
    channels.rescan();
    closing.canWriteGain = false;
    expect(!channels.close() && closing.gain == 0.5f && closing.mute, "failed gain restore reports incomplete while mute restores");
    closing.mute = false;
    closing.canWriteGain = true;
    expect(channels.close() && closing.gain == 0.8f && !closing.mute,
           "retry restores only the pending gain and leaves the later Windows mute alone");
}

// Fault: replace the prior.mapped() move in rescan() with a default Managed value.
void testWindowsOverrideSurvivesPoll() {
    FakeAdapter io;
    SessionChannelVolume channels(io);
    auto& app = io.add(L"speakers", L"one", "player.exe");
    channels.setAssignments({{"player.exe", "music"}});
    channels.setChannel("music", {0.4f, true});
    channels.rescan();
    app.gain = 0.7f;
    app.mute = false;
    channels.rescan();
    channels.flush();
    expect(app.gain == 0.7f && !app.mute && io.batches.size() == 1, "polling leaves both Windows changes in place");
    channels.setChannel("music", {0.4f, {}});
    channels.flush();
    expect(app.gain == 0.4f && !app.mute, "a fresh fader edit reapplies gain alone, even at the same slider value");
    app.gain = 0.6f;
    channels.setChannel("music", {{}, true});
    channels.flush();
    expect(app.gain == 0.6f && app.mute, "a mute edit leaves the Windows gain override in place");
    app.canWriteGain = false;
    channels.setChannel("music", {0.1f, {}});
    channels.flush();
    app.gain = 0.9f;
    app.canWriteGain = true;
    channels.rescan();
    expect(app.gain == 0.9f, "polling does not replay a failed setter against a later Windows edit");
}

// Fault: drop the onActiveOutput check in peaks().
void testAssignmentMeters() {
    FakeAdapter io;
    SessionChannelVolume channels(io);
    io.add(L"speakers", L"one", "player.exe").meter = 0.2f;
    io.add(L"headphones", L"two", "player.exe").meter = 0.6f;
    io.add(L"headphones", L"three", "game.exe").meter = 0.3f;
    io.add(L"headphones", L"four", "unassigned.exe").meter = 0.99f;
    auto& inactive = io.add(L"old", L"five", "player.exe");
    inactive.meter = 0.9f;
    inactive.info.onActiveOutput = false;
    channels.setAssignments({{"player.exe", "music"}, {"game.exe", "game"}});
    channels.rescan();
    const auto peaks = channels.peaks();
    expect(peaks[*sessionChannelIndex("music")] == 0.6f, "music shows its highest active-output session peak");
    expect(peaks[*sessionChannelIndex("game")] == 0.3f, "game excludes the louder unassigned app on the same output");
    expect(!peaks[*sessionChannelIndex("chat")] && io.batches.empty(), "an empty channel has no peak and metering does not write");

    // Fault: fold the two sides into one value, or report an unreadable app as no app.
    for (auto& [key, app] : io.running) {
        if (app.info.exe == "game.exe") app.meterRight = 0.7f;
        if (app.info.exe == "player.exe") app.meterReadable = false;
    }
    const auto levels = channels.levels();
    const auto& game = levels[*sessionChannelIndex("game")];
    expect(game.peak && game.peak->left == 0.3f && game.peak->right == 0.7f, "left and right peaks stay apart");
    const auto& music = levels[*sessionChannelIndex("music")];
    expect(music.hasApp && !music.peak, "an app that cannot be read is not reported as no app");
    expect(!levels[*sessionChannelIndex("chat")].hasApp, "an empty channel says it has no app");
}

// Fault: remove the systemSounds branch in channelOf().
void testSystemAndAuxChannels() {
    FakeAdapter io;
    SessionChannelVolume channels(io);
    const auto& system = io.add(L"speakers", L"pid-zero", "shell.exe", true);
    const auto& aux1 = io.add(L"speakers", L"one", "aux-one.exe");
    const auto& aux2 = io.add(L"speakers", L"two", "aux-two.exe");
    channels.setAssignments({{"shell.exe", "music"}, {"aux-one.exe", "aux1"}, {"aux-two.exe", "aux2"}});
    channels.setChannel("music", {0.2f, true});
    channels.setChannel("aux1", {0.3f, true});
    channels.setChannel("aux2", {0.3f, true});
    channels.rescan();
    expect(io.batches.empty(), "PID zero ignores the app assignment and neither aux channel can write");
    channels.setChannel("system", {0.35f, true});
    channels.flush();
    expect(system.gain == 0.35f && system.mute, "PID zero uses the explicit System settings");
    expect(!sessionChannelIndex("aux1") && !sessionChannelIndex("aux2") &&
           aux1.gain == 0.8f && !aux1.mute && aux2.gain == 0.8f && !aux2.mute, "Public exposes neither aux channel");
}
// ---- The journal. A forced stop drops the objects without close(); the next start builds new ones
// on the same fake Windows state and the same real file.
const std::wstring journalPath = L"data\\session-journal.txt";

void forgetJournal() {
    for (const auto* suffix : {L"", L".invalid", L".owner", L".new"}) {
        SetFileAttributesW((journalPath + suffix).c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW((journalPath + suffix).c_str());
    }
}

std::string contents(const std::wstring& name = journalPath) {
    std::string result;
    if (FILE* file = _wfopen(name.c_str(), L"rb")) {
        char buffer[4096];
        for (std::size_t n; (n = std::fread(buffer, 1, sizeof buffer, file)) != 0;) result.append(buffer, n);
        std::fclose(file);
    }
    return result;
}

void put(const std::string& text) {
    CreateDirectoryW(L"data", nullptr);
    FILE* file = _wfopen(journalPath.c_str(), L"wb");
    std::fwrite(text.data(), 1, text.size(), file);
    std::fclose(file);
}

bool noEntries() { return contents() == "EZSJ 1\nend 0\n"; }

struct Start {
    SessionJournalFile journal{journalPath};
    SessionChannelVolume channels;
    explicit Start(FakeAdapter& io, SessionAssignments rules = {{"player.exe", "music"}, {"radio.exe", "chat"}})
        : channels(io, &journal) {
        channels.setAssignments(std::move(rules));
    }
};

// One run that sets music and is then ended by force.
void runAndStop(FakeAdapter& io, SessionVolumeValues values = {0.5f, true}) {
    Start run(io);
    run.channels.setChannel("music", values);
    run.channels.rescan();
}

// Fault: remove adopt() from rescan().
void testAdoption() {
    forgetJournal();
    FakeAdapter io;
    auto& app = io.add(L"speakers", L"one", "player.exe");
    runAndStop(io);
    expect(app.gain == 0.5f && app.mute, "the forced stop leaves the changed values in Windows");
    const auto writes = io.batches.size();
    {
        Start run(io);
        run.channels.rescan();
        expect(io.batches.size() == writes, "adoption writes nothing");
        expect(run.channels.adoptedMutes() == 1u << *sessionChannelIndex("music"), "the adopted mute is reported");
    }
    Start third(io); // The second forced stop was at the end of the block above.
    third.channels.rescan();
    expect(third.channels.close() && app.gain == 0.8f && !app.mute, "two forced stops still restore the first originals");
    expect(noEntries(), "a clean close with everything restored leaves no entries");
}

// Fault: show the adopted mute over a mute that the user chose.
void testMuteButton() {
    forgetJournal();
    FakeAdapter io;
    auto& loud = io.add(L"speakers", L"one", "player.exe");
    runAndStop(io, {{}, true});
    auto& other = io.add(L"speakers", L"two", "player.exe"); // Joined the channel after the stop, not muted.
    Start run(io);
    run.channels.rescan();
    bool muted = false;
    AdoptedMuteView view;
    const auto show = [&muted](int, bool value) { muted = value; };
    view.update(run.channels.adoptedMutes(), show);
    expect(muted, "one muted app on a mixed channel makes the button offer unmute");
    muted = !muted; // The press.
    view.choose(static_cast<int>(*sessionChannelIndex("music")));
    run.channels.setChannel("music", {{}, muted});
    run.channels.flush();
    expect(!loud.mute && !other.mute, "one press unmutes every app on the channel");
    view.update(run.channels.adoptedMutes(), show);
    expect(!muted && !run.channels.adoptedMutes(), "the channel setting then owns the button");
    expect(run.channels.close() && loud.mute == false && !other.mute, "close restores the originals");
}

// Fault: adopt a field without comparing its value.
void testUserChoiceStays() {
    forgetJournal();
    FakeAdapter io;
    auto& app = io.add(L"speakers", L"one", "player.exe");
    runAndStop(io);
    app.gain = 0.3f; // The user's choice while EZ Sound was not running.
    Start run(io);
    run.channels.rescan();
    expect(run.channels.close() && app.gain == 0.3f && !app.mute, "only the unchanged field is restored");
    expect(noEntries(), "the overridden field left the journal");
}

// Fault: remove the writeAhead() call, or keep only one written value in the journal.
void testStopAroundAWrite() {
    for (int point = 0; point < 4; ++point) {
        forgetJournal();
        FakeAdapter io;
        auto& app = io.add(L"speakers", L"one", "player.exe");
        const bool second = point >= 2, after = point % 2 != 0;
        try {
            Start run(io);
            run.channels.setChannel("music", {second ? 0.5f : 0.4f, true});
            if (!second) (after ? io.stopAfterWrite : io.stopBeforeWrite) = true;
            run.channels.rescan();
            (after ? io.stopAfterWrite : io.stopBeforeWrite) = true;
            run.channels.setChannel("music", {0.4f, false});
            run.channels.flush();
        } catch (const FakeAdapter::ForcedStop&) {}
        io.stopAfterWrite = io.stopBeforeWrite = false;
        Start run(io);
        run.channels.rescan();
        expect(run.channels.close() && app.gain == 0.8f && !app.mute,
               point == 0 ? "stop before the first write" : point == 1 ? "stop after the first write"
               : point == 2 ? "stop before a second write restores the originals"
                            : "stop after a second write restores the originals");
    }
}

// Fault: match the journal by instance identifier alone.
void testSessionIdentity() {
    // The app restarted while EZ Sound was not running: a new instance with Windows' persisted level.
    forgetJournal();
    FakeAdapter io;
    io.add(L"speakers", L"old", "player.exe");
    runAndStop(io);
    io.running.clear();
    auto& restarted = io.add(L"speakers", L"new", "player.exe");
    restarted.gain = 0.5f;
    restarted.mute = true;
    {
        Start run(io);
        run.channels.rescan();
        expect(run.channels.close() && restarted.gain == 0.8f && !restarted.mute, "a restarted app is adopted");
    }
    // The same identifiers on a reused process id: the creation time differs, the values too.
    forgetJournal();
    io.running.clear();
    io.add(L"speakers", L"same", "player.exe");
    runAndStop(io);
    io.running.clear();
    auto& reused = io.add(L"speakers", L"same", "player.exe");
    reused.gain = 0.9f;
    {
        Start run(io);
        run.channels.rescan();
        expect(run.channels.close() && reused.gain == 0.9f && !reused.mute, "values that do not match stay");
        expect(noEntries(), "and their entry leaves the journal");
    }
    // Two instances with different originals: after a restart nobody can tell which is which.
    forgetJournal();
    io.running.clear();
    io.add(L"speakers", L"a", "player.exe").gain = 0.7f;
    io.add(L"speakers", L"b", "player.exe").gain = 0.9f;
    runAndStop(io, {0.5f, {}});
    io.running.clear();
    auto& unclear = io.add(L"speakers", L"c", "player.exe");
    unclear.gain = 0.5f;
    {
        Start run(io);
        run.channels.rescan();
        expect(run.channels.close() && unclear.gain == 0.5f, "an ambiguous entry writes nothing");
        expect(contents().find("end 2\n") != std::string::npos, "and both entries are kept");
    }
    // Two instances that agree: every new instance gets the originals.
    forgetJournal();
    io.running.clear();
    io.add(L"speakers", L"a", "player.exe");
    io.add(L"speakers", L"b", "player.exe");
    runAndStop(io, {0.5f, {}});
    io.running.clear();
    auto& first = io.add(L"speakers", L"c", "player.exe");
    auto& next = io.add(L"speakers", L"d", "player.exe");
    first.gain = next.gain = 0.5f;
    {
        Start run(io);
        run.channels.rescan();
        expect(run.channels.close() && first.gain == 0.8f && next.gain == 0.8f, "agreeing entries are unambiguous");
    }
    // The journaled process still runs (its session is not listed now): its entry is not for another instance.
    forgetJournal();
    io.running.clear();
    const auto hidden = io.add(L"speakers", L"a", "player.exe").info;
    runAndStop(io, {0.5f, {}});
    io.running.clear();
    auto& stillRunning = io.add(L"elsewhere", L"z", "other.exe");
    stillRunning.info.created = hidden.created;
    auto& sibling = io.add(L"speakers", L"b", "player.exe");
    sibling.gain = 0.5f;
    Start run(io);
    run.channels.rescan();
    expect(run.channels.close() && sibling.gain == 0.5f, "a live process keeps its own entry");
}

// Fault: save only the live sessions.
void testAbsentApp() {
    forgetJournal();
    FakeAdapter io;
    const auto saved = io.add(L"speakers", L"one", "player.exe");
    runAndStop(io);
    auto held = io.running.begin()->second;
    io.running.clear();
    {
        Start run(io);
        run.channels.rescan();
        expect(run.channels.close(), "nothing to restore while the app is closed");
    }
    Start run(io);
    run.channels.rescan();
    auto& back = io.add(L"speakers", L"later", "player.exe");
    back.gain = held.gain;
    back.mute = held.mute;
    run.channels.rescan();
    expect(run.channels.close() && back.gain == 0.8f && !back.mute, "an app that starts later is still adopted");
    expect(noEntries(), "its entry is then gone");
}

// Fault: drop the orphan push in keepForLater().
void testAppEndsWhileRunning() {
    forgetJournal();
    FakeAdapter io;
    io.add(L"speakers", L"one", "player.exe");
    {
        Start run(io);
        run.channels.setChannel("music", {0.5f, {}});
        run.channels.rescan();
        io.running.clear();
        run.channels.rescan();
        auto& back = io.add(L"speakers", L"two", "player.exe");
        back.gain = 0.5f; // Windows' persisted level.
        run.channels.rescan();
        expect(run.channels.close() && back.gain == 0.8f, "an app that closed and returned is restored");
    }
}

// Fault: let accept() treat a write to an ended session as a value that was left alone.
void testAppEndsBeforeAWrite() {
    forgetJournal();
    FakeAdapter io;
    auto& app = io.add(L"speakers", L"one", "player.exe");
    Start run(io);
    run.channels.setChannel("music", {0.5f, {}});
    run.channels.rescan();
    app.exited = true;
    run.channels.setChannel("music", {0.4f, {}});
    run.channels.flush();
    io.running.clear();
    run.channels.rescan();
    auto& back = io.add(L"speakers", L"two", "player.exe");
    back.gain = 0.5f;
    run.channels.rescan();
    expect(run.channels.close() && back.gain == 0.8f, "a write to an ended app keeps its entry");
}

// Fault: search the journal for a session that was already here when the entry appeared.
void testSiblingKeepsItsOriginal() {
    forgetJournal();
    FakeAdapter io;
    const auto first = io.add(L"speakers", L"a", "player.exe").info.key;
    auto& second = io.add(L"speakers", L"b", "player.exe");
    second.gain = 0.9f;
    Start run(io);
    run.channels.setChannel("music", {0.5f, {}});
    run.channels.rescan();
    io.running.erase(first);
    run.channels.rescan();
    run.channels.rescan();
    expect(run.channels.close() && second.gain == 0.9f, "a running app keeps its own original");
}

// Fault: let two entries of one app disagree on anything other than their originals.
void testSameOriginals() {
    forgetJournal();
    FakeAdapter io;
    const auto first = io.add(L"speakers", L"a", "player.exe").info.key;
    const auto second = io.add(L"speakers", L"b", "player.exe").info.key;
    Start run(io);
    run.channels.setChannel("music", {0.5f, {}});
    run.channels.rescan();
    io.running.erase(first); // Its entry: original 80, written 50.
    run.channels.rescan();
    run.channels.setChannel("music", {0.3f, {}});
    run.channels.flush();
    io.running.erase(second); // Its entry: original 80, written 30.
    run.channels.rescan();
    auto& back = io.add(L"speakers", L"c", "player.exe");
    back.gain = 0.3f;
    run.channels.rescan();
    expect(run.channels.close() && back.gain == 0.8f, "entries with the same original restore the app");

    // Only the second entry owes the mute. The first does not disagree about it.
    forgetJournal();
    io.running.clear();
    const auto early = io.add(L"speakers", L"a", "player.exe").info.key;
    const auto late = io.add(L"speakers", L"b", "player.exe").info.key;
    Start mixed(io);
    mixed.channels.setChannel("music", {0.5f, {}});
    mixed.channels.rescan();
    io.running.erase(early);
    mixed.channels.rescan();
    mixed.channels.setChannel("music", {0.3f, true});
    mixed.channels.flush();
    io.running.erase(late);
    mixed.channels.rescan();
    auto& again = io.add(L"speakers", L"c", "player.exe");
    again.gain = 0.3f;
    again.mute = true;
    mixed.channels.rescan();
    expect(mixed.channels.close() && again.gain == 0.8f && !again.mute, "a field that one entry owes is restored");
}

// Fault: remove the sibling rule, so a second instance has no original.
void testSecondInstance() {
    for (const bool moved : {false, true}) {
        forgetJournal();
        FakeAdapter io;
        const auto first = io.add(L"speakers", L"a", "player.exe").info.key;
        Start run(io);
        run.channels.setChannel("music", {0.5f, {}});
        run.channels.rescan();
        auto& second = io.add(L"speakers", L"b", "player.exe");
        second.gain = 0.5f; // Windows gives it the saved level.
        run.channels.rescan();
        io.running.erase(first);
        run.channels.rescan();
        if (moved) {
            run.channels.setChannel("music", {0.3f, {}});
            run.channels.flush();
        }
        expect(run.channels.close() && second.gain == 0.8f,
               moved ? "a second instance keeps the first original after a slider move"
                     : "a second instance is restored after the first one ends");
    }

    // The second instance ends and opens again after a slider move: its own entry no longer fits its level.
    {
        forgetJournal();
        FakeAdapter io;
        auto& first = io.add(L"speakers", L"a", "player.exe");
        Start run(io);
        run.channels.setChannel("music", {0.5f, {}});
        run.channels.rescan();
        const auto open = [&](const wchar_t* id, float level) {
            auto& next = io.add(L"speakers", id, "player.exe");
            next.gain = level;
            run.channels.rescan();
            return next.info.key;
        };
        const auto closed = open(L"b", 0.5f);
        io.running.erase(closed);
        run.channels.rescan();
        run.channels.setChannel("music", {0.3f, {}});
        run.channels.flush();
        const auto again = open(L"c", 0.3f);
        expect(run.channels.close() && first.gain == 0.8f && io.running.at(again).gain == 0.8f,
               "an instance opened again after a slider move is restored");
    }

    // A failed read leaves the new instance unread: no write until the next scan.
    forgetJournal();
    FakeAdapter io;
    io.add(L"speakers", L"a", "player.exe");
    Start run(io);
    run.channels.setChannel("music", {0.5f, {}});
    run.channels.rescan();
    auto& late = io.add(L"speakers", L"b", "player.exe");
    late.gain = 0.5f;
    late.readable = false;
    run.channels.rescan();
    run.channels.setChannel("music", {0.3f, {}});
    run.channels.flush();
    expect(late.gain == 0.5f, "an unread second instance is not written");
    late.readable = true;
    late.gain = 0.3f; // The level the running instance now has.
    run.channels.rescan();
    expect(run.channels.close() && late.gain == 0.8f, "the next scan gives it the original");

    // Siblings with different originals: nothing is taken.
    forgetJournal();
    io.running.clear();
    io.add(L"speakers", L"a", "player.exe").gain = 0.7f;
    io.add(L"speakers", L"b", "player.exe").gain = 0.9f;
    Start two(io);
    two.channels.setChannel("music", {0.5f, {}});
    two.channels.rescan();
    auto& third = io.add(L"speakers", L"c", "player.exe");
    third.gain = 0.5f;
    two.channels.rescan();
    expect(two.channels.close() && third.gain == 0.5f, "different sibling originals give nothing");
}

// Fault: count a session that was first seen in the same scan as a sibling.
void testSameScanKeepsOwnOriginal() {
    forgetJournal();
    FakeAdapter io;
    auto& running = io.add(L"speakers", L"a", "player.exe");
    runAndStop(io, {0.5f, {}});
    auto& fresh = io.add(L"speakers", L"b", "player.exe");
    fresh.gain = 0.5f; // Its own level.
    Start run(io);
    run.channels.rescan();
    expect(run.channels.close() && running.gain == 0.8f && fresh.gain == 0.5f,
           "each session of one scan keeps its own original");
}

// Fault: leave a session unread when it has no journal entry any more.
void testNoStuckUnread() {
    // Both instances still hold our value, or the user changed both while EZ Sound was stopped.
    for (const float found : {0.5f, 0.9f}) {
        forgetJournal();
        FakeAdapter io;
        io.add(L"speakers", L"old", "player.exe");
        runAndStop(io, {0.5f, {}});
        io.running.clear();
        auto& first = io.add(L"speakers", L"a", "player.exe");
        auto& second = io.add(L"speakers", L"b", "player.exe");
        first.gain = second.gain = found;
        first.readable = false; // One failed Core Audio read.
        Start run(io);
        run.channels.rescan(); // The other instance takes the only entry.
        first.readable = true;
        run.channels.rescan();
        run.channels.setChannel("music", {0.2f, {}});
        run.channels.flush();
        expect(first.gain == 0.2f && second.gain == 0.2f, "the slider reaches an instance whose read failed once");
    }
}

// Holds the temporary file of the journal, as a scanner does: no save can replace the record.
struct BlockedSave {
    HANDLE file{CreateFileW((journalPath + L".new").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr)};
    void release() {
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        file = INVALID_HANDLE_VALUE;
    }
    ~BlockedSave() { release(); }
};

bool noRecord() { return GetFileAttributesW(journalPath.c_str()) == INVALID_FILE_ATTRIBUTES; }

// Fault: delete the record when a save fails, or do not try the save again.
void testFailedSave() {
    forgetJournal();
    FakeAdapter io;
    auto& app = io.add(L"speakers", L"one", "player.exe");
    {
        Start run(io);
        run.channels.setChannel("music", {0.5f, true});
        run.channels.rescan();
        const auto before = contents();
        BlockedSave blocked;
        run.channels.setChannel("music", {0.3f, {}});
        run.channels.flush();
        expect(app.gain == 0.5f && contents() == before, "a failed save keeps the old complete record and writes no volume");
    } // Forced stop.
    {
        Start run(io);
        run.channels.rescan();
        expect(run.channels.close() && !app.mute, "the next start still has the earlier originals");
    }

    forgetJournal();
    app.gain = 0.8f;
    Start again(io);
    again.channels.setChannel("music", {0.5f, true});
    again.channels.rescan();
    BlockedSave blocked;
    again.channels.setChannel("music", {0.3f, {}});
    again.channels.flush();
    const auto stale = contents();
    blocked.release();
    again.channels.flush();
    Start reader(io); // A forced stop after that flush.
    reader.channels.rescan();
    expect(contents() != stale && reader.channels.close() && app.gain == 0.8f && !app.mute,
           "the next flush writes the new record");

    // A save with no value still to be written is tried again too.
    forgetJournal();
    Start moved(io);
    moved.channels.setChannel("music", {0.5f, true});
    moved.channels.rescan();
    moved.channels.flush();
    BlockedSave atMove;
    moved.channels.setAssignments({});
    moved.channels.flush(); // The app left its channel and is restored.
    atMove.release();
    moved.channels.flush();
    expect(app.gain == 0.8f && noEntries(), "a later flush saves a restore that was not saved");

    forgetJournal();
    Start closing(io);
    closing.channels.setChannel("music", {0.5f, true});
    closing.channels.rescan();
    {
        BlockedSave brief;
        std::thread release([&] { std::this_thread::sleep_for(std::chrono::milliseconds(60)); brief.release(); });
        const bool closed = closing.channels.close();
        release.join();
        expect(closed && noEntries(), "a short block at close does not remove the record");
    }
    closing.channels.setChannel("music", {0.4f, true});
    closing.channels.rescan();
    BlockedSave atClose;
    expect(closing.channels.close() && app.gain == 0.8f && noRecord(), "a failed save at close leaves no record");
    atClose.release();
    forgetJournal();
}

// Fault: restore before the new channel is known, or forget an app that has no channel now.
void testAssignmentChangedWhileStopped() {
    forgetJournal();
    FakeAdapter io;
    auto& app = io.add(L"speakers", L"one", "player.exe");
    runAndStop(io);
    const auto writes = io.batches.size();
    Start run(io, {});
    run.channels.rescan();
    run.channels.flush();
    expect(io.batches.size() == writes, "an app with no channel now is not written at start");
    expect(run.channels.close() && app.gain == 0.8f && !app.mute, "and is restored at close");
}

// Fault: mark a session examined when Windows could not be read.
void testUnreadableSession() {
    forgetJournal();
    FakeAdapter io;
    auto& app = io.add(L"speakers", L"one", "player.exe");
    runAndStop(io);
    app.readable = false;
    const auto writes = io.batches.size();
    Start run(io);
    run.channels.setChannel("music", {0.2f, false});
    run.channels.rescan();
    expect(io.batches.size() == writes, "no write before the journal entry is checked");
    app.readable = true;
    run.channels.rescan();
    expect(app.gain == 0.2f && run.channels.close() && app.gain == 0.8f && !app.mute, "the next scan adopts it");
}

// Fault: accept a number without a range check, or keep reading a damaged file.
void testBadJournal() {
    forgetJournal();
    FakeAdapter io;
    io.add(L"speakers", L"one", "player.exe");
    runAndStop(io);
    const auto good = contents();
    const auto line = good.substr(7, good.find("end ") - 7);
    const auto with = [&](int field, const std::string& value) {
        std::string result = "EZSJ 1\n", part = line.substr(0, line.size() - 1);
        std::size_t from = 0;
        for (int i = 0; i < field; ++i) from = part.find(' ', from) + 1;
        const auto to = part.find(' ', from);
        part.replace(from, to == std::string::npos ? std::string::npos : to - from, value);
        return result + part + "\nend 1\n";
    };
    const std::pair<const char*, std::string> bad[]{
        {"empty file", ""}, {"cut file", good.substr(0, good.size() - 6)}, {"no end line", "EZSJ 1\n" + line},
        {"wrong count", "EZSJ 1\n" + line + "end 2\n"}, {"trailing data", good + "x\n"},
        {"newer version", "EZSJ 2\nend 0\n"}, {"too large", std::string(300000, 'x')},
        {"gain above 1", with(9, "40000000")}, {"gain not a number", with(10, "7fc00000")},
        {"negative gain", with(10, "bf000000")}, {"mute out of range", with(12, "2")},
        {"no original", with(9, "-")}, {"huge pid", with(2, "99999999999")}, {"bad hex", with(5, "zzzz")},
        {"binary", std::string("\0\1\2", 3)}};
    for (const auto& [name, text] : bad) {
        forgetJournal();
        put(text);
        FakeAdapter windows;
        auto& app = windows.add(L"speakers", L"one", "player.exe");
        Start run(windows);
        run.channels.rescan();
        expect(windows.batches.empty() && run.channels.close() && windows.batches.empty(), name);
        expect(noEntries() && contents(journalPath + L".invalid") == text, name);
        run.channels.setChannel("music", {0.5f, {}});
        run.channels.flush();
        expect(app.gain == 0.5f && run.channels.close() && app.gain == 0.8f, name);
    }
}

// Fault: keep adopting when the file cannot be rewritten.
void testUnwritableJournal() {
    forgetJournal();
    FakeAdapter io;
    auto& app = io.add(L"speakers", L"one", "player.exe");
    runAndStop(io);
    SetFileAttributesW(journalPath.c_str(), FILE_ATTRIBUTE_READONLY);
    {
        Start run(io);
        run.channels.rescan();
        expect(run.channels.close() && app.gain == 0.5f && app.mute, "a read-only journal adopts nothing");
    }
    forgetJournal();
    io.batches.clear();
    put("x"); // "data" exists; a file cannot also be a folder.
    SessionJournalFile nowhere(journalPath + L"\\journal.txt");
    SessionChannelVolume channels(io, &nowhere);
    channels.setAssignments({{"player.exe", "music"}});
    channels.setChannel("music", {0.2f, false});
    channels.rescan();
    expect(io.batches.empty() && channels.recoverySaveBlocked() && app.gain == 0.5f && app.mute,
           "an unavailable journal blocks both writes");
    channels.setChannel("music", {0.3f, false});
    channels.flush();
    expect(io.batches.empty() && channels.recoverySaveBlocked(), "a second failed change still blocks writes");
    forgetJournal(); // The next change can create the folder and the journal.
    channels.setChannel("music", {0.4f, false});
    channels.flush();
    expect(!channels.recoverySaveBlocked() && app.gain == 0.4f && !app.mute, "a later change retries the journal");

    const auto recoveredPath = journalPath + L"\\journal.txt";
    expect(SetFileAttributesW(recoveredPath.c_str(), FILE_ATTRIBUTE_READONLY), "make the live journal read-only");
    channels.setChannel("music", {0.6f, true});
    channels.flush();
    expect(io.batches.size() == 1 && channels.recoverySaveBlocked() && app.gain == 0.4f && !app.mute,
           "a failed save blocks both writes after an earlier change");
    expect(channels.close() && app.gain == 0.5f && app.mute, "a failed save does not block restore at close");
    SetFileAttributesW(recoveredPath.c_str(), FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(recoveredPath.c_str());
    DeleteFileW((recoveredPath + L".owner").c_str());
    RemoveDirectoryW(journalPath.c_str());
}

// Fault: drop the owner check in save().
void testOldWorker() {
    forgetJournal();
    FakeAdapter io;
    auto& app = io.add(L"speakers", L"one", "player.exe");
    Start old(io);
    old.channels.setChannel("music", {0.5f, true});
    old.channels.rescan();
    Start current(io);
    current.channels.rescan();
    current.channels.setChannel("music", {0.3f, true});
    current.channels.flush();
    const auto newest = contents();
    old.channels.close(); // The detached worker answers late.
    expect(contents() == newest, "an earlier owner cannot change the journal");
    expect(app.gain == 0.3f, "and its guarded restore leaves the newer level");
}

// Fault: keep entries without an age or count limit.
void testBounds() {
    forgetJournal();
    SessionJournalFile journal(journalPath);
    journal.load();
    SessionJournalEntry entry{{L"speakers", L"x"}, L"sid", "player.exe", false, 1, 1};
    entry.gain = {0.8f, 0.5f, {}};
    std::vector<SessionJournalEntry> entries;
    for (std::size_t i = 0; i < SessionJournalFile::maxEntries + 10; ++i) {
        entry.saved = journal.now() - 100 - i;
        entry.key.instance = L"n" + std::to_wstring(i);
        entries.push_back(entry);
    }
    entry.saved = journal.now() - SessionJournalFile::maxAgeSeconds - 10;
    entry.key.instance = L"ancient";
    entries.push_back(entry);
    journal.save(entries);
    const auto kept = SessionJournalFile(journalPath).load();
    bool ancient = false, oldest = false;
    for (const auto& item : kept) {
        ancient = ancient || item.key.instance == L"ancient";
        oldest = oldest || item.key.instance == L"n73";
    }
    expect(kept.size() == SessionJournalFile::maxEntries && !ancient && !oldest, "30 days and 64 entries, newest kept");
    expect(!kept.empty() && kept.front().gain.original == 0.8f && kept.front().gain.written == 0.5f,
           "levels survive the file exactly");
}

// The worker has a 33 ms frame. One drag frame costs one save.
void testCost() {
    forgetJournal();
    FakeAdapter io;
    for (int i = 0; i < 16; ++i)
        io.add(L"speakers", (L"{0.0.0.00000000}.{aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee}|HarddiskVolume3-Program-Files-long-player-folder-name-player"
                             + std::to_wstring(i)).c_str(), "player.exe");
    Start run(io);
    run.channels.setChannel("music", {0.1f, {}});
    run.channels.rescan();
    double total = 0, worst = 0;
    constexpr int frames = 150;
    for (int i = 0; i < frames; ++i) {
        run.channels.setChannel("music", {(i % 90 + 5) / 100.f, {}});
        const auto from = std::chrono::steady_clock::now();
        run.channels.flush();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
        total += ms;
        if (ms > worst) worst = ms;
    }
    std::printf("journal cost per drag frame, 16 sessions, %zu bytes: mean %.2f ms, worst %.2f ms\n",
                contents().size(), total / frames, worst);
    expect(total / frames < 10.0, "the journal leaves the 33 ms frame free");
    run.channels.close();
    forgetJournal();
}
} // namespace

int main() {
    testReadStereoPeak();
    testBatchAcrossOutputs();
    testLateSession();
    testOutputChange();
    testNoImplicitWrites();
    testConditionalRestore();
    testWindowsOverrideSurvivesPoll();
    testAssignmentMeters();
    testSystemAndAuxChannels();
    testAdoption();
    testMuteButton();
    testUserChoiceStays();
    testStopAroundAWrite();
    testSessionIdentity();
    testAbsentApp();
    testAppEndsWhileRunning();
    testAssignmentChangedWhileStopped();
    testAppEndsBeforeAWrite();
    testSiblingKeepsItsOriginal();
    testUnreadableSession();
    testSameOriginals();
    testSecondInstance();
    testSameScanKeepsOwnOriginal();
    testNoStuckUnread();
    testFailedSave();
    testBadJournal();
    testUnwritableJournal();
    testOldWorker();
    testBounds();
    testCost();
    std::printf("%s Session channel volume: %d failure(s)\n", failures == 0 ? "PASS" : "FAIL", failures);
    return failures == 0 ? 0 : 1;
}
