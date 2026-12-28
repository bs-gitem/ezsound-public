// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "DataFolder.h"
#include "mix/ChannelState.h"

#include <charconv>
#include <cstring>

namespace ez {
class ChannelStateFile {
public:
    explicit ChannelStateFile(const juce::StringArray& ids, juce::File folder = ezs::dataFolder())
        : file(folder.getChildFile("channel-state.json")), state(channelIds(ids)) {}

    mix::ChannelState& levels() { return state; }
    const mix::ChannelState& levels() const { return state; }

    void load() {
        using Input = mix::ChannelState::Input;
        if (!file.exists()) {
            state.load(Input::missing);
            return;
        }

        juce::FileInputStream input(file);
        if (!input.openedOk()) {
            state.load(Input::invalid);
            return;
        }

        // Read at most one byte past the limit, even if the file grows during the read.
        juce::MemoryOutputStream bytes;
        bytes.writeFromInputStream(input, mix::ChannelState::maxFileBytes + 1);
        const auto size = bytes.getDataSize();
        if (input.getStatus().failed() || size == 0 || size > mix::ChannelState::maxFileBytes ||
            std::memchr(bytes.getData(), 0, size) != nullptr) {
            state.load(Input::invalid);
            return;
        }

        const std::string_view utf8(static_cast<const char*>(bytes.getData()), size);
        std::string json;
        juce::var root;
        if (!validUtf8(utf8) || !checkedJson(utf8, json) ||
            juce::JSON::parse(juce::String(json), root).failed() ||
            !root.isObject()) {
            state.load(Input::invalid);
            return;
        }

        const auto version = root["version"];
        const auto rows = root["channels"];
        if (!(version.isInt() || version.isInt64()) || !rows.isArray()) {
            state.load(Input::invalid);
            return;
        }

        mix::ChannelState::Document document{static_cast<juce::int64>(version), {}};
        for (const auto& row : *rows.getArray()) {
            if (row.isObject() && row["id"].isString())
                document.channels.push_back({row["id"].toString().toStdString(),
                                             field(row["level"]), field(row["mute"])});
        }
        state.load(Input::parsed, size, document);
    }

    mix::ChannelState::SaveResult save(mix::ChannelState::Clock::time_point now, bool closing = false) {
        return state.save(now, closing, [this] {
            const auto name = file.getParentDirectory().getNonexistentChildFile("channel-state.invalid", ".json", false);
            juce::TemporaryFile backup(name);
            return file.copyFileTo(backup.getFile()) && backup.overwriteTargetFileWithTemporary();
        }, [this](const auto& document) {
            return replace(document);
        });
    }

private:
    static std::set<std::string, std::less<>> channelIds(const juce::StringArray& labels) {
        std::set<std::string, std::less<>> ids;
        for (const auto& id : labels) ids.insert(id.toStdString());
        return ids;
    }

    static bool validUtf8(std::string_view text) {
        for (std::size_t i = 0; i < text.size();) {
            const auto first = static_cast<unsigned char>(text[i++]);
            if (first < 0x80) continue;
            if (first < 0xc2 || first > 0xf4) return false;
            const std::size_t more = first < 0xe0 ? 1 : (first < 0xf0 ? 2 : 3);
            if (more > text.size() - i) return false;
            const auto second = static_cast<unsigned char>(text[i]);
            if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
                (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) return false;
            for (std::size_t end = i + more; i < end; ++i)
                if ((static_cast<unsigned char>(text[i]) & 0xc0) != 0x80) return false;
        }
        return true;
    }

    static bool digit(char c) { return c >= '0' && c <= '9'; }

    // JUCE 6 accumulates integer digits in a signed 64-bit value before validating
    // the token. Replace numbers outside the state format with null before parsing.
    static bool appendNumber(std::string_view text, std::size_t& index, std::string& json) {
        const auto first = index;
        if (text[index] == '-') ++index;
        if (index == text.size() || !digit(text[index])) return false;
        const auto digits = index++;
        while (index < text.size() && digit(text[index])) ++index;
        const auto count = index - digits;
        if (count > 1 && text[digits] == '0') return false;

        bool integer = true;
        if (index < text.size() && text[index] == '.') {
            integer = false;
            const auto fraction = ++index;
            while (index < text.size() && digit(text[index])) ++index;
            if (index == fraction) return false;
        }
        if (index < text.size() && (text[index] == 'e' || text[index] == 'E')) {
            integer = false;
            ++index;
            if (index < text.size() && (text[index] == '+' || text[index] == '-')) ++index;
            const auto exponent = index;
            while (index < text.size() && digit(text[index])) ++index;
            if (index == exponent) return false;
        }

        if (index < text.size() && std::string_view(" \t\r\n,}]").find(text[index]) == text.npos)
            return false;
        if (integer && count <= 18) json.append(text.substr(first, index - first));
        else json.append("null");
        return true;
    }

    static bool appendEscape(std::string_view text, std::size_t& index, std::string& json) {
        if (index == text.size() || std::string_view("\"\\/bfnrtu").find(text[index]) == text.npos)
            return false;
        const auto first = index - 1;
        if (text[index++] != 'u') {
            json.append(text.substr(first, 2));
            return true;
        }

        const auto codeUnit = [&]() -> unsigned {
            if (text.size() - index < 4) return 0;
            unsigned unit = 0;
            const auto* from = text.data() + index;
            const auto result = std::from_chars(from, from + 4, unit, 16);
            if (result.ec != std::errc{} || result.ptr != from + 4) return 0;
            index += 4;
            return unit;
        };
        const auto high = codeUnit();
        if (high == 0 || (high >= 0xdc00 && high <= 0xdfff)) return false;
        if (high < 0xd800 || high > 0xdbff) {
            json.append(text.substr(first, index - first));
            return true;
        }

        // JUCE writes surrogate pairs for these code points but parses each half separately.
        if (text.substr(index, 2) != "\\u") return false;
        index += 2;
        const auto low = codeUnit();
        if (low < 0xdc00 || low > 0xdfff) return false;
        char utf8[4];
        juce::CharPointer_UTF8 output(utf8);
        output.write(0x10000u + ((high - 0xd800u) << 10) + (low - 0xdc00u));
        json.append(utf8, static_cast<std::size_t>(output.getAddress() - utf8));
        return true;
    }

    // Bound nesting and check lexical rules that JUCE's parser accepts as extensions.
    // JUCE still checks the object/array grammar and decodes strings.
    static bool checkedJson(std::string_view text, std::string& json) {
        const auto first = text.find_first_not_of(" \t\r\n");
        if (first == text.npos || text[first] != '{') return false;
        constexpr std::string_view space = " \t\r\n";
        int depth = 0;
        bool quoted = false;
        char previous = 0;
        for (auto i = first; i < text.size();) {
            const char c = text[i++];
            if (quoted) {
                if (static_cast<unsigned char>(c) < 0x20) return false;
                if (c == '\\') {
                    if (!appendEscape(text, i, json)) return false;
                    continue;
                }
                if (c == '"') quoted = false;
            } else if (c == '"') {
                quoted = true;
            } else if (c == '{' || c == '[') {
                if (++depth > 32) return false;
            } else if (c == '}' || c == ']') {
                if (previous == ',') return false;
                if (--depth == 0) {
                    json += c;
                    return text.find_first_not_of(space, i) == text.npos;
                }
            } else if (c == '-' || digit(c)) {
                --i;
                if (!appendNumber(text, i, json)) return false;
                previous = '0';
                continue;
            } else if (space.find(c) == text.npos && std::string_view(":,truefalsn").find(c) == text.npos) {
                return false;
            }
            json += c;
            if (space.find(c) == text.npos) previous = c;
        }
        return false;
    }

    static mix::ChannelState::Value field(const juce::var& value) {
        if (value.isBool()) return static_cast<bool>(value);
        if (value.isInt() || value.isInt64()) return static_cast<std::int64_t>(static_cast<juce::int64>(value));
        return {};
    }

    bool replace(const mix::ChannelState::Document& document) const {
        if ((file.exists() && !file.hasWriteAccess()) || !file.getParentDirectory().createDirectory()) return false;
        juce::Array<juce::var> rows;
        for (const auto& row : document.channels) {
            juce::var value(new juce::DynamicObject());
            auto* object = value.getDynamicObject();
            object->setProperty("id", juce::String(row.id));
            if (const auto* level = std::get_if<std::int64_t>(&row.level))
                object->setProperty("level", static_cast<juce::int64>(*level));
            if (const auto* mute = std::get_if<bool>(&row.mute)) object->setProperty("mute", *mute);
            rows.add(value);
        }
        juce::var root(new juce::DynamicObject());
        root.getDynamicObject()->setProperty("version", mix::ChannelState::version);
        root.getDynamicObject()->setProperty("channels", rows);
        auto json = juce::JSON::toString(root, true).toStdString();
        // Convert JUCE's bell escape to standard JSON without changing escaped backslashes.
        for (std::size_t i = 0; i + 1 < json.size(); ++i) {
            if (json[i] != '\\') continue;
            if (json[++i] == 'a') {
                json.replace(i, 1, "u0007");
                i += 4;
            }
        }
        const auto size = json.size();
        if (size > mix::ChannelState::maxFileBytes) return false;
        juce::TemporaryFile pending(file);
        {
            // Check both the write and flush before allowing JUCE to replace the target.
            juce::FileOutputStream output(pending.getFile(), 0);
            if (!output.openedOk() || !output.write(json.data(), size)) return false;
            output.flush();
            if (output.getStatus().failed()) return false;
        }
        return pending.overwriteTargetFileWithTemporary();
    }

    juce::File file;
    mix::ChannelState state;
};
}
