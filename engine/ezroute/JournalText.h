// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>

// The text form of a recovery journal: a checksum for the whole payload, and ids as hex code units.
namespace ez::ownaudio::journaltext {

inline std::uint32_t checksum(const std::string& payload)
{
    std::uint32_t digest = 2166136261u;
    for (const unsigned char byte : payload) digest = (digest ^ byte) * 16777619u;
    return digest;
}

inline std::string encodeId(const std::wstring& id)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::hex << std::setfill('0');
    for (const auto ch : id) out << std::setw(4) << static_cast<unsigned>(ch);
    return out.str();
}

// Appends to id. False for empty or malformed text.
inline bool decodeId(const std::string& hex, std::wstring& id)
{
    if (hex.empty() || hex.size() % 4) return false;
    constexpr std::string_view digits = "0123456789abcdef";
    for (std::size_t i = 0; i < hex.size(); i += 4) {
        unsigned value = 0;
        for (std::size_t j = 0; j < 4; ++j) {
            const auto digit = digits.find(hex[i + j]);
            if (digit == std::string_view::npos) return false;
            value = value * 16 + static_cast<unsigned>(digit);
        }
        if (!value) return false;
        id.push_back(static_cast<wchar_t>(value));
    }
    return true;
}

} // namespace ez::ownaudio::journaltext
