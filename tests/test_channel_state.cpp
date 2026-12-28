// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../src/mix/ChannelState.h"

#include <iostream>

namespace {
using State = ez::mix::ChannelState;
using namespace std::chrono_literals;
using Save = State::SaveResult;
using Input = State::Input;
using Integer = std::int64_t;
const auto start = State::Clock::time_point{};

struct Checks {
    int failures = 0;
    void expect(bool ok, const char* detail) {
        if (!ok) {
            std::cerr << detail << '\n';
            ++failures;
        }
    }
};

State newState() {
    return State({"system", "browser", "music", "game", "chat", "mic", "aux1", "aux2"});
}

struct Disk {
    State::Document current;
    bool canWrite = true;
    bool canPreserve = true;
    int writes = 0;
    int backups = 0;

    Save save(State& state, State::Clock::time_point now, bool closing = false) {
        return state.save(now, closing, [this] {
            ++backups;
            return canPreserve;
        }, [this](const State::Document& document) {
            ++writes;
            if (!canWrite) return false;
            current = document;
            return true;
        });
    }
};

void optionalById(Checks& check) {
    // Fault 1: return Values{100, false} instead of Values{} on a lookup miss.
    auto state = newState();
    check.expect(!state.get("game").level && !state.get("game").mute, "untouched game must be unset");
    check.expect(state.setLevel("game", 0, start) && state.setMute("music", false, start), "explicit zero and false");
    check.expect(state.get("game").level == 0 && !state.get("game").mute, "level must be independent of mute");
    check.expect(!state.get("music").level && state.get("music").mute == false, "mute must be independent of level");
    check.expect(!state.setLevel("game", 101, start) && !state.setLevel("game", -1, start), "reject invalid user levels");
    Disk disk;
    disk.save(state, start, true);
    auto reloaded = newState();
    reloaded.load(Input::parsed, 100, disk.current);
    check.expect(reloaded.get("game").level == 0 && reloaded.get("music").mute == false &&
                 !reloaded.get("music").level && !reloaded.get("game").mute, "independent fields round trip");
}

void debounceAndClose(Checks& check) {
    // Fault 2: set saveDelay to 0 milliseconds.
    auto state = newState();
    Disk disk;
    check.expect(disk.save(state, start, true) == Save::idle && disk.writes == 0, "clean close must skip write");
    state.setLevel("game", 20, start);
    state.setMute("game", true, start + 300ms);
    check.expect(!state.setMute("game", true, start + 700ms), "same value must skip dirtying");
    check.expect(disk.save(state, start + 799ms) == Save::idle && disk.writes == 0, "wait 500 ms after final change");
    check.expect(disk.save(state, start + 800ms) == Save::saved && !state.dirty(), "save at the deadline");
    check.expect(disk.save(state, start + 900ms) == Save::idle && disk.writes == 1, "skip redundant write");
    state.setLevel("game", 35, start + 900ms);
    check.expect(disk.save(state, start + 901ms, true) == Save::saved && disk.writes == 2, "close bypasses debounce");
}

void failedWrite(Checks& check) {
    // Fault 3: return SaveResult::reportFailure unconditionally in failed().
    auto state = newState();
    Disk disk;
    disk.current = {1, {{"game", Integer{14}, {}}}};
    state.load(Input::parsed, 100, disk.current);
    state.setLevel("game", 30, start);
    disk.canWrite = false;
    check.expect(disk.save(state, start + 500ms) == Save::reportFailure, "report first write failure");
    check.expect(state.dirty() && std::get<Integer>(disk.current.channels.at(0).level) == 14, "keep pending state and old file");
    check.expect(disk.save(state, start + 501ms) == Save::idle, "space out write retries");
    check.expect(disk.save(state, start + 501ms, true) == Save::stillFailing, "report consecutive failures once");
    disk.canWrite = true;
    check.expect(disk.save(state, start + 502ms, true) == Save::saved && !state.dirty() &&
                 std::get<Integer>(disk.current.channels.at(0).level) == 30, "retry with latest state");
    state.setLevel("game", 42, start + 502ms);
    disk.canWrite = false;
    check.expect(disk.save(state, start + 503ms, true) == Save::reportFailure, "report a new failure after recovery");
}

void invalidFile(Checks& check) {
    // Fault 4: remove the document.version != version check in load().
    auto state = newState();
    Disk disk;
    state.load(Input::missing);
    check.expect(!state.get("game").level && disk.save(state, start, true) == Save::idle && disk.backups == 0,
                 "missing file must stay unset");
    const State::Document valid{1, {{"game", Integer{42}, true}}};
    const State::Document newer{2, valid.channels};
    struct Case {
        Input input;
        std::size_t size;
        State::Document document;
    };
    for (const auto& input : {Case{Input::invalid, 100, {}},
                             Case{Input::parsed, State::maxFileBytes + 1, valid},
                             Case{Input::parsed, 100, newer}}) {
        Disk original;
        original.current = input.document;
        state.load(Input::parsed, 100, valid);
        state.load(input.input, input.size, input.document);
        check.expect(!state.get("game").level && !state.get("game").mute && !state.dirty(), "unusable file must stay unset");
        check.expect(original.save(state, start, true) == Save::idle && original.backups == 0, "wait for a change before backup");
        state.setMute("game", false, start);
        original.canPreserve = false;
        check.expect(original.save(state, start, true) == Save::reportFailure && original.writes == 0,
                     "preserve original before replacing");
        original.canPreserve = true;
        original.canWrite = false;
        check.expect(original.save(state, start, true) == Save::stillFailing && original.backups == 2,
                     "keep backup when replacement fails");
        original.canWrite = true;
        check.expect(original.save(state, start, true) == Save::saved && original.backups == 2,
                     "retry replacement after backup");
    }
}

void validationAndUnknown(Checks& check) {
    // Fault 5: skip unknown IDs in the load loop with if (known.find(row.id) == known.end()) continue;.
    auto state = newState();
    Disk disk;
    state.load(Input::parsed, 100, {1, {{"game", Integer{101}, true}, {"mic", Integer{-1}, {}},
                                        {"music", false, Integer{1}}, {"chat", Integer{100}, false},
                                        {"future", Integer{73}, false}, {"future-bad", true, Integer{0}}}});
    check.expect(!state.get("game").level && state.get("game").mute == true, "ignore invalid level only");
    check.expect(!state.get("mic").level && !state.get("music").level && !state.get("music").mute,
                 "ignore negative level and wrong field types");
    check.expect(state.get("chat").level == 100 && state.get("chat").mute == false, "valid rows still load");
    check.expect(!state.get("future").level && !state.get("future").mute &&
                 !state.setLevel("future", 0, start), "unknown ID has no active values");
    state.setLevel("chat", 40, start);
    disk.save(state, start, true);
    State future({"future", "future-bad"});
    future.load(Input::parsed, 100, disk.current);
    check.expect(future.get("future").level == 73 && future.get("future").mute == false, "keep valid unknown values on disk");
    check.expect(!future.get("future-bad").level && !future.get("future-bad").mute, "discard invalid unknown values");
}

void hiddenAux(Checks& check) {
    // Fault 6: skip aux1 and aux2 when serializing snapshot().
    auto state = newState();
    state.load(Input::parsed, 100, {1, {{"aux2", Integer{90}, true}, {"aux1", Integer{10}, false}}});
    state.setLevel("music", 20, start);
    Disk disk;
    disk.save(state, start, true);
    auto reloaded = newState();
    reloaded.load(Input::parsed, 100, disk.current);
    check.expect(reloaded.get("aux1").level == 10 && reloaded.get("aux1").mute == false &&
                 reloaded.get("aux2").level == 90 && reloaded.get("aux2").mute == true, "hidden auxiliary channels survive");
}
}

int main(int argc, char** argv) {
    Checks check;
    const std::pair<const char*, void (*)(Checks&)> tests[] = {
        {"1", optionalById}, {"2", debounceAndClose}, {"3", failedWrite},
        {"4", invalidFile}, {"5", validationAndUnknown}, {"6", hiddenAux}
    };
    bool ran = false;
    for (const auto& [number, test] : tests) {
        if (argc == 1 || (argc == 2 && std::string_view(argv[1]) == number)) {
            const auto before = check.failures;
            test(check);
            std::cout << "channel state " << number << (check.failures == before ? " PASS" : " FAIL") << '\n';
            ran = true;
        }
    }
    return ran ? (check.failures != 0) : 2;
}
