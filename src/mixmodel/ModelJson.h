// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ez::mixmodel::json {
// The model schemas use only arrays, strings and booleans.
inline std::string quote(std::string_view value)
{
    constexpr char hex[] = "0123456789abcdef";
    std::string out(1, '"');
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') out += '\\';
        if (c < 32) {
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else out += static_cast<char>(c);
    }
    return out + '"';
}

class Reader {
public:
    explicit Reader(std::string_view input) : remaining(input) {}

    bool take(std::string_view token)
    {
        while (!remaining.empty() && std::string_view(" \t\r\n").find(remaining.front()) != std::string_view::npos)
            remaining.remove_prefix(1);
        if (remaining.substr(0, token.size()) != token) return false;
        remaining.remove_prefix(token.size());
        return true;
    }

    bool done() { take(""); return remaining.empty(); }

    bool boolean(bool& value)
    {
        if (take("true")) { value = true; return true; }
        if (take("false")) { value = false; return true; }
        return false;
    }

    bool string(std::string& value)
    {
        if (!take("\"")) return false;
        value.clear();
        while (!remaining.empty()) {
            const unsigned char c = static_cast<unsigned char>(remaining.front());
            remaining.remove_prefix(1);
            if (c == '"') return true;
            if (c < 32) return false;
            if (c != '\\') { value += static_cast<char>(c); continue; }
            if (remaining.empty()) return false;
            const char escape = remaining.front();
            remaining.remove_prefix(1);
            constexpr std::string_view tags = "\"\\/bfnrt";
            const auto i = tags.find(escape);
            if (i != std::string_view::npos) {
                value += "\"\\/\b\f\n\r\t"[i];
                continue;
            }
            std::uint32_t point = 0;
            if (escape != 'u' || !hex4(point)) return false;
            if (point >= 0xd800 && point <= 0xdbff) {
                std::uint32_t low = 0;
                if (remaining.substr(0, 2) != "\\u") return false;
                remaining.remove_prefix(2);
                if (!hex4(low) || low < 0xdc00 || low > 0xdfff) return false;
                point = 0x10000 + ((point - 0xd800) << 10) + (low - 0xdc00);
            } else if (point >= 0xdc00 && point <= 0xdfff) return false;
            appendUtf8(value, point);
        }
        return false;
    }

    template<class ReadItem>
    bool array(ReadItem readItem)
    {
        if (!take("[")) return false;
        if (take("]")) return true;
        do {
            if (!readItem()) return false;
        } while (take(","));
        return take("]");
    }

private:
    bool hex4(std::uint32_t& value)
    {
        constexpr std::string_view lower = "0123456789abcdef";
        constexpr std::string_view upper = "0123456789ABCDEF";
        if (remaining.size() < 4) return false;
        value = 0;
        for (char c : remaining.substr(0, 4)) {
            auto digit = lower.find(c);
            if (digit == std::string_view::npos) digit = upper.find(c);
            if (digit == std::string_view::npos) return false;
            value = value * 16 + static_cast<std::uint32_t>(digit);
        }
        remaining.remove_prefix(4);
        return true;
    }

    static void appendUtf8(std::string& out, std::uint32_t point)
    {
        if (point < 0x80) { out += static_cast<char>(point); return; }
        const auto count = point < 0x800 ? 1u : point < 0x10000 ? 2u : 3u;
        const unsigned prefix[] = {0, 0xc0, 0xe0, 0xf0};
        out += static_cast<char>(prefix[count] | (point >> (6 * count)));
        for (auto tail = count; tail > 0; --tail)
            out += static_cast<char>(0x80 | ((point >> (6 * (tail - 1))) & 0x3f));
    }

    std::string_view remaining;
};

inline void append(std::string& array, const std::string& item)
{
    if (array.back() != '[' || array.size() > 1) array += ',';
    array += item;
}

inline std::string strings(const std::vector<std::string>& values)
{
    std::string out = "[";
    for (const auto& value : values) append(out, quote(value));
    return out + ']';
}

inline bool strings(Reader& reader, std::vector<std::string>& values)
{
    return reader.array([&] {
        std::string item;
        if (!reader.string(item)) return false;
        values.push_back(std::move(item));
        return true;
    });
}

inline const char* boolean(bool value) { return value ? "true" : "false"; }
} // namespace ez::mixmodel::json
