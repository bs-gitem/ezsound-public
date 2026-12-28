// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Route.h"
#include "JournalText.h"

#include <cmath>
#include <limits>

namespace ez::ownaudio {
namespace {
using namespace journaltext;
constexpr std::size_t maxJournalBytes = 1024 * 1024;
constexpr std::size_t maxEntries = 1024;

bool valid(const Entry& entry)
{
    const auto& before = entry.before;
    const auto& applied = entry.applied;
    return entry.session.pid && entry.session.created && !before.mute &&
           before.volume > trialVolume && before.volume <= 1 &&
           ((applied.mute && applied.volume == before.volume) ||
            (!applied.mute && applied.volume == trialVolume));
}
} // namespace

std::string encodeJournal(const std::vector<Entry>& entries)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << entries.size() << '\n'
        << std::setprecision(std::numeric_limits<float>::max_digits10);
    for (const auto& entry : entries) {
        const auto& id = entry.session;
        out << id.pid << ' ' << id.created << ' ' << encodeId(id.endpoint) << ' '
            << encodeId(id.instance) << ' ' << entry.before.mute << ' ' << entry.before.volume
            << ' ' << entry.applied.mute << ' ' << entry.applied.volume
            << ' ' << (id.identifier.empty() ? "-" : encodeId(id.identifier))
            << ' ' << (id.ownerImage.empty() ? "-" : encodeId(id.ownerImage))
            << ' ' << entry.waitingSince << '\n';
    }
    const auto payload = out.str();
    return "EZROUTE4 " + std::to_string(checksum(payload)) + "\n" + payload;
}

bool decodeJournal(const std::string& bytes, std::vector<Entry>& entries)
{
    if (bytes.size() > maxJournalBytes) return false;
    const auto newline = bytes.find('\n');
    if (newline == std::string::npos) return false;
    const auto payload = bytes.substr(newline + 1);
    const auto header = bytes.substr(0, newline);
    const auto digest = std::to_string(checksum(payload));
    const bool hasIdentifier = header == "EZROUTE2 " + digest;
    const bool hasOwner = header == "EZROUTE3 " + digest;
    const bool hasWait = header == "EZROUTE4 " + digest;
    if (!hasWait && !hasOwner && !hasIdentifier && header != "EZROUTE1 " + digest) return false;
    std::istringstream in(payload);
    in.imbue(std::locale::classic());
    std::size_t count = 0;
    if (!(in >> count) || count > maxEntries) return false;
    std::vector<Entry> parsed;
    for (std::size_t i = 0; i < count; ++i) {
        Entry entry;
        std::string endpoint, instance;
        auto& id = entry.session;
        if (!(in >> id.pid >> id.created >> endpoint >> instance >>
              entry.before.mute >> entry.before.volume >> entry.applied.mute >> entry.applied.volume) ||
            !decodeId(endpoint, id.endpoint) || !decodeId(instance, id.instance) ||
            !valid(entry)) return false;
        if (hasIdentifier || hasOwner || hasWait) {
            std::string identifier;
            if (!(in >> identifier) || (identifier != "-" && !decodeId(identifier, id.identifier)))
                return false;
        }
        if (hasOwner || hasWait) {
            std::string owner;
            if (!(in >> owner) || (owner != "-" && !decodeId(owner, id.ownerImage))) return false;
        }
        if (hasWait && (!(in >> entry.waitingSince) || entry.waitingSince < 0)) return false;
        for (const auto& previous : parsed) {
            const auto& other = previous.session;
            if (other == id || (!id.identifier.empty() && id.identifier == other.identifier &&
                                id.endpoint == other.endpoint)) return false;
        }
        parsed.push_back(std::move(entry));
    }
    in >> std::ws;
    if (!in.eof()) return false;
    entries = std::move(parsed);
    return true;
}
} // namespace ez::ownaudio
