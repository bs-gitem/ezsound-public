// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "SessionChannelVolume.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstring>
#include <ctime>
#include <sstream>

namespace ezmix {

// The session journal on disk. One line for each session, then "end <count>", so a cut file is refused.
// Each save replaces the file with one rename: a forced stop leaves the old or the new complete file.
// The newest owner wins. A worker of an earlier start can no longer change the file.
class SessionJournalFile final : public SessionJournal {
public:
    static constexpr std::size_t maxBytes = 256 * 1024, maxEntries = 64, maxText = 1024;
    static constexpr std::uint64_t maxAgeSeconds = 30ull * 24 * 60 * 60;

    explicit SessionJournalFile(std::wstring target)
        : path(std::move(target)), ownerPath(path + L".owner"),
          token(std::to_string(GetCurrentProcessId()) + "-" + std::to_string(ticks())),
          lock(CreateMutexW(nullptr, FALSE, L"Local\\EZSoundSessionJournal")) {}
    ~SessionJournalFile() override { if (lock) CloseHandle(lock); }
    SessionJournalFile(const SessionJournalFile&) = delete;
    SessionJournalFile& operator=(const SessionJournalFile&) = delete;

    // Claims the file. Returns nothing when the file cannot be read or rewritten:
    // an entry that cannot be removed later could restore an old value over a newer choice.
    std::vector<SessionJournalEntry> load() override {
        Held held(lock);
        usable = false;
        if (!held) return {};
        if (claimed) {
            if (ownership() != Owner::current) return {};
        } else {
            if (!makeParent() || !replace(ownerPath, token)) return {};
            claimed = true;
        }
        std::vector<SessionJournalEntry> entries;
        std::string text;
        const auto found = readFile(path, text);
        if (found == Found::unreadable) return {};
        if (found == Found::tooLarge || (found == Found::yes && !parse(text, entries))) {
            entries.clear(); // Damaged or from a newer version. Keep it aside and start again.
            if (!MoveFileExW(path.c_str(), (path + L".invalid").c_str(), MOVEFILE_REPLACE_EXISTING)) return {};
        }
        prune(entries);
        const auto written = serialize(entries);
        if (!replace(path, written)) return {};
        last = written;
        usable = true;
        return entries;
    }

    bool ready() const override { return usable; }

    // A live write needs a record that contains every live original and pending value.
    bool save(const std::vector<SessionJournalEntry>& entries, bool writeAhead = false) override {
        if (!usable) return !writeAhead;
        auto kept = entries;
        prune(kept);
        if (writeAhead) {
            const auto live = [](const auto& entry) { return entry.saved == 0; };
            if (std::count_if(kept.begin(), kept.end(), live) != std::count_if(entries.begin(), entries.end(), live))
                return false;
        }
        const auto text = serialize(kept);
        if (text.size() > maxBytes) return false;
        Held held(lock);
        if (!held) return false;
        const auto owner = ownership();
        if (owner != Owner::current) return !writeAhead && owner == Owner::other;
        if (!writeAhead && text == last) return true;
        if (!replace(path, text)) return false;
        last = text;
        return true;
    }

    void discard() override {
        Held held(lock);
        if (!usable || !held || ownership() != Owner::current) return;
        DeleteFileW(path.c_str());
        last.clear(); // The next save writes the file again.
    }

    std::uint64_t now() const override { return static_cast<std::uint64_t>(std::time(nullptr)); }

private:
    enum class Found { no, yes, tooLarge, unreadable };

    struct Held {
        explicit Held(HANDLE mutex) : handle(mutex) {
            const auto result = handle ? WaitForSingleObject(handle, 200) : WAIT_FAILED;
            owned = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED; // Abandoned: the owner was killed.
        }
        ~Held() { if (owned) ReleaseMutex(handle); }
        explicit operator bool() const { return owned; }
        HANDLE handle;
        bool owned{};
    };

    enum class Owner { current, other, unknown };

    Owner ownership() const {
        std::string owner;
        const auto found = readFile(ownerPath, owner);
        if (found == Found::unreadable) return Owner::unknown;
        return found == Found::yes && owner == token ? Owner::current : Owner::other;
    }

    static std::uint64_t ticks() {
        LARGE_INTEGER value{};
        QueryPerformanceCounter(&value);
        return static_cast<std::uint64_t>(value.QuadPart);
    }

    bool makeParent() const {
        for (auto slash = path.find_first_of(L"\\/", 3); slash != std::wstring::npos;
             slash = path.find_first_of(L"\\/", slash + 1))
            CreateDirectoryW(path.substr(0, slash).c_str(), nullptr); // Existing folders fail harmlessly.
        const auto slash = path.find_last_of(L"\\/");
        return slash == std::wstring::npos ||
               GetFileAttributesW(path.substr(0, slash).c_str()) != INVALID_FILE_ATTRIBUTES;
    }

    static Found readFile(const std::wstring& name, std::string& text) {
        const auto file = CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? Found::no : Found::unreadable;
        }
        text.resize(maxBytes + 1);
        DWORD total{}, count{};
        bool ok = true;
        while (total < text.size() &&
               (ok = ReadFile(file, &text[total], static_cast<DWORD>(text.size() - total), &count, nullptr) != 0) &&
               count)
            total += count;
        CloseHandle(file);
        if (!ok) return Found::unreadable;
        text.resize(total);
        return total > maxBytes ? Found::tooLarge : Found::yes;
    }

    static bool replace(const std::wstring& name, const std::string& text) {
        const auto pending = name + L".new";
        const auto file = CreateFileW(pending.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD count{};
        const bool wrote = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &count, nullptr) &&
                           count == text.size();
        CloseHandle(file);
        // A scanner can hold the target for a moment.
        for (int attempt = 0; wrote && attempt < 3; ++attempt) {
            if (MoveFileExW(pending.c_str(), name.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
            Sleep(2);
        }
        DeleteFileW(pending.c_str());
        return false;
    }

    // Drops entries that are too old, then the oldest above the limit. A live entry has saved == 0.
    void prune(std::vector<SessionJournalEntry>& entries) const {
        const auto time = now();
        const auto age = [time](const SessionJournalEntry& e) { return !e.saved || e.saved > time ? 0 : time - e.saved; };
        entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const SessionJournalEntry& e) {
            return age(e) > maxAgeSeconds || e.key.output.size() > maxText || e.key.instance.size() > maxText ||
                   e.persistent.size() > maxText || e.exe.size() > maxText;
        }), entries.end());
        if (entries.size() <= maxEntries) return;
        std::stable_sort(entries.begin(), entries.end(),
                         [&](const auto& a, const auto& b) { return age(a) < age(b); });
        entries.resize(maxEntries);
    }

    // Text is stored as hex code units, so no character can break a line. A level is stored as its
    // exact float bits, because the restore guard compares for equality.
    template <class Char> static std::string hex(const std::basic_string<Char>& text) {
        static constexpr char digits[] = "0123456789abcdef";
        std::string result;
        for (const auto c : text) {
            const auto unit = static_cast<std::uint32_t>(c) & (sizeof(Char) == 1 ? 0xffu : 0xffffu);
            for (int shift = static_cast<int>(sizeof(Char)) * 8 - 4; shift >= 0; shift -= 4)
                result += digits[(unit >> shift) & 15];
        }
        return result.empty() ? "-" : result;
    }

    static bool number(const std::string& text, unsigned base, std::uint64_t& value) {
        if (text.empty() || text.size() > (base == 16 ? 16u : 19u)) return false;
        value = 0;
        for (const char c : text) {
            const unsigned digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 16;
            if (digit >= base) return false;
            value = value * base + digit;
        }
        return true;
    }

    template <class Char> static bool unhex(const std::string& text, std::basic_string<Char>& result) {
        result.clear();
        if (text == "-") return true;
        const std::size_t width = sizeof(Char) * 2;
        if (text.size() % width || text.size() / width > maxText) return false;
        for (std::size_t i = 0; i < text.size(); i += width) {
            std::uint64_t unit{};
            if (!number(text.substr(i, width), 16, unit) || !unit) return false;
            result += static_cast<Char>(unit);
        }
        return true;
    }

    static std::string value(const std::optional<float>& level) {
        if (!level) return "-";
        std::uint32_t bits{};
        std::memcpy(&bits, &*level, sizeof bits);
        std::ostringstream out;
        out << std::hex << bits;
        return out.str();
    }
    static std::string value(const std::optional<bool>& mute) { return mute ? (*mute ? "1" : "0") : "-"; }

    static bool parseValue(const std::string& text, std::optional<float>& level) {
        level.reset();
        if (text == "-") return true;
        std::uint64_t bits{};
        if (!number(text, 16, bits) || bits > 0xffffffffu) return false;
        const auto narrow = static_cast<std::uint32_t>(bits);
        float result{};
        std::memcpy(&result, &narrow, sizeof result);
        if (!validSessionScalar(result)) return false; // Also refuses NaN.
        level = result;
        return true;
    }
    static bool parseValue(const std::string& text, std::optional<bool>& mute) {
        mute.reset();
        if (text == "-") return true;
        if (text != "0" && text != "1") return false;
        mute = text == "1";
        return true;
    }

    static std::string serialize(const std::vector<SessionJournalEntry>& entries) {
        const auto time = static_cast<std::uint64_t>(std::time(nullptr));
        std::ostringstream out;
        out << "EZSJ 1\n";
        for (const auto& e : entries) {
            // A live entry takes the time of its last change. An unchanged record is not written again.
            out << "s " << (e.saved ? e.saved : time / 86400 * 86400) << ' ' << e.pid << ' ' << e.created << ' '
                << (e.systemSounds ? 1 : 0) << ' ' << hex(e.key.output) << ' ' << hex(e.key.instance) << ' '
                << hex(e.persistent) << ' ' << hex(e.exe);
            for (const auto* v : {&e.gain.original, &e.gain.written, &e.gain.pending}) out << ' ' << value(*v);
            for (const auto* v : {&e.mute.original, &e.mute.written, &e.mute.pending}) out << ' ' << value(*v);
            out << '\n';
        }
        out << "end " << entries.size() << '\n';
        return out.str();
    }

    static bool parse(const std::string& text, std::vector<SessionJournalEntry>& entries) {
        std::istringstream lines(text);
        std::string line;
        if (!std::getline(lines, line) || line != "EZSJ 1" || text.back() != '\n') return false;
        while (std::getline(lines, line)) {
            std::istringstream in(line);
            std::vector<std::string> t;
            for (std::string part; in >> part;) t.push_back(part);
            if (t.size() == 2 && t[0] == "end")
                return t[1] == std::to_string(entries.size()) && !std::getline(lines, line);
            SessionJournalEntry e;
            std::uint64_t pid{};
            if (t.size() != 15 || t[0] != "s" || entries.size() >= maxEntries ||
                !number(t[1], 10, e.saved) || !e.saved || !number(t[2], 10, pid) || pid > 0xffffffffu ||
                !number(t[3], 10, e.created) || (t[4] != "0" && t[4] != "1") ||
                !unhex(t[5], e.key.output) || !unhex(t[6], e.key.instance) || e.key.instance.empty() ||
                !unhex(t[7], e.persistent) || !unhex(t[8], e.exe) ||
                !parseValue(t[9], e.gain.original) || !parseValue(t[10], e.gain.written) ||
                !parseValue(t[11], e.gain.pending) || !parseValue(t[12], e.mute.original) ||
                !parseValue(t[13], e.mute.written) || !parseValue(t[14], e.mute.pending) ||
                (e.gain.owed() && !e.gain.original) || (e.mute.owed() && !e.mute.original)) return false;
            e.pid = static_cast<std::uint32_t>(pid);
            e.systemSounds = t[4] == "1";
            entries.push_back(std::move(e));
        }
        return false;
    }

    const std::wstring path, ownerPath;
    const std::string token;
    HANDLE lock{};
    std::string last;
    bool usable{}, claimed{};
};

} // namespace ezmix
