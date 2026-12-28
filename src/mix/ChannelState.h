// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace ez::mix {
// Message-thread state. A missing field carries no instruction for the session volume service.
class ChannelState {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr auto saveDelay = std::chrono::milliseconds{500};
    static constexpr std::size_t maxFileBytes = 64 * 1024;
    static constexpr int version = 1;

    struct Values {
        std::optional<int> level;
        std::optional<bool> mute;
    };

    using Value = std::variant<std::monostate, std::int64_t, bool>;
    struct Row {
        std::string id;
        Value level;
        Value mute;
    };
    struct Document {
        std::int64_t version = 0;
        std::vector<Row> channels;
    };
    enum class Input { missing, invalid, parsed };
    enum class SaveResult { idle, saved, reportFailure, stillFailing };

    explicit ChannelState(std::set<std::string, std::less<>> ids) : known(std::move(ids)) {}

    Values get(std::string_view id) const {
        if (known.find(id) == known.end()) return {};
        const auto found = channels.find(id);
        return found == channels.end() ? Values{} : found->second;
    }

    bool setLevel(std::string_view id, int level, Clock::time_point now) {
        return validLevel(level) && set(id, &Values::level, level, now);
    }

    bool setMute(std::string_view id, bool mute, Clock::time_point now) {
        return set(id, &Values::mute, mute, now);
    }

    // Called before controls or the session volume service are initialized.
    void load(Input input) { load(input, 0, Document{}); }

    void load(Input input, std::size_t bytes, const Document& document) {
        channels.clear();
        due.reset();
        failureReported = false;
        preserveOriginal = input != Input::missing &&
            (input != Input::parsed || bytes > maxFileBytes || document.version != version);
        if (input == Input::missing || preserveOriginal) return;

        for (const auto& row : document.channels) {
            if (row.id.empty()) continue;
            Values values;
            if (const auto* level = std::get_if<std::int64_t>(&row.level); level && validLevel(*level))
                values.level = static_cast<int>(*level);
            if (const auto* mute = std::get_if<bool>(&row.mute)) values.mute = *mute;
            if (values.level || values.mute) channels.emplace(row.id, values);
        }
    }

    bool dirty() const { return due.has_value(); }

    // Preserve copies the old file without moving it. Write replaces the file only after
    // successfully writing a temporary file. Keeping these operations separate allows a retry.
    template<class Preserve, class Write>
    SaveResult save(Clock::time_point now, bool closing, Preserve&& preserve, Write&& write) {
        if (!due || (!closing && now < *due)) return SaveResult::idle;
        if (preserveOriginal) {
            if (!preserve()) return failed(now);
            preserveOriginal = false;
        }
        if (!write(snapshot())) return failed(now);
        due.reset();
        failureReported = false;
        return SaveResult::saved;
    }

private:
    static bool validLevel(std::int64_t level) { return level >= 0 && level <= 100; }

    template<class T>
    bool set(std::string_view id, std::optional<T> Values::*field, T value, Clock::time_point now) {
        if (known.find(id) == known.end()) return false;
        auto& current = channels[std::string(id)].*field;
        if (current == value) return false;
        current = value;
        due = now + saveDelay;
        return true;
    }

    Document snapshot() const {
        Document result{version, {}};
        for (const auto& [id, values] : channels) {
            Row row{id, {}, {}};
            if (values.level) row.level = static_cast<std::int64_t>(*values.level);
            if (values.mute) row.mute = *values.mute;
            result.channels.push_back(std::move(row));
        }
        return result;
    }

    SaveResult failed(Clock::time_point now) {
        due = now + saveDelay;
        return std::exchange(failureReported, true) ? SaveResult::stillFailing : SaveResult::reportFailure;
    }

    std::set<std::string, std::less<>> known;
    std::map<std::string, Values, std::less<>> channels;
    std::optional<Clock::time_point> due;
    bool preserveOriginal = false;
    bool failureReported = false;
};
}
