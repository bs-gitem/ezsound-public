#pragma once
#include <JuceHeader.h>
#include <cstdint>
#include <string>
#include "../EZEdition.h"

// Shipped listening presets. Each one is named prefix + profile and stored as ez-*.fac.
namespace EZPresets {
inline constexpr const char* prefix = "EZ - ";
inline constexpr const char* filePrefix = "ez-";
inline constexpr int shippedCount = 16;
// Releases before the rename used these two. Only this header and its tests may use the old names: they open
// saved selections and skip unchanged old files left by an unzip over an old folder.
inline constexpr const char* legacyPrefix = "Legacy - ";
inline constexpr const char* legacyFilePrefix = "legacy-";

inline juce::String fullName(const juce::String& profile) { return juce::String(prefix) + profile; }
// Presets that got a new name when the list went from 47 to 16: {old, new}.
inline constexpr const char* renamed[][2] = {{"Pop (31-band)", "Pop"}, {"Gaming Balanced", "Gaming"},
                                             {"Podcasts", "Podcasts & Audiobooks"}, {"Audiobooks", "Podcasts & Audiobooks"}};
// The new form of a saved name. Any other name is returned as it is.
inline juce::String currentName(const juce::String& name) {
    const auto current = name.startsWith(legacyPrefix) ? fullName(name.substring(juce::String(legacyPrefix).length())) : name;
    for (const auto& pair : renamed)
        if (current == fullName(pair[0])) return fullName(pair[1]);
    return current;
}
// The profile that a quick preset button opens.
inline juce::String quickProfile(const juce::String& button) {
    return button;
}
// The old form of a new name, else empty.
inline juce::String legacyName(const juce::String& name) {
    return name.startsWith(prefix) ? legacyPrefix + name.substring(juce::String(prefix).length()) : juce::String();
}
// The bare profile name of a shipped preset, else empty. A changed old file keeps its old name and its profile.
inline juce::String profileName(const juce::String& name) {
    const auto current = currentName(name);
    return current.startsWith(prefix) ? current.substring(juce::String(prefix).length()) : juce::String();
}
// A saved name, moved to the new form. A listed preset with the saved name (a user's own file) wins.
template <class Listed> juce::String resolve(const juce::String& saved, Listed&& listed) {
    if (listed(saved)) return saved;
    const auto current = currentName(saved);
    return listed(current) ? current : saved;
}
// A preset file's text with CR removed.
inline std::string fileText(const juce::File& file) {
    juce::MemoryBlock block;
    file.loadFileAsData(block);
    std::string result;
    for (size_t i = 0; i < block.getSize(); ++i)
        if (block[i] != '\r') result += block[i];
    return result;
}
// True only for an old shipped file that differs from its new copy in the name alone (line endings aside).
inline bool isUnchangedOldCopy(const juce::File& file) {
    const auto name = file.getFileName();
    if (!name.startsWithIgnoreCase(legacyFilePrefix)) return false;
    const auto current = file.getSiblingFile(filePrefix + name.substring(juce::String(legacyFilePrefix).length()));
    if (!current.existsAsFile()) return false;
    auto expected = fileText(current);
    const auto at = expected.find(prefix);
    if (at == std::string::npos) return false;
    expected.replace(at, std::string(prefix).size(), legacyPrefix);
    return fileText(file) == expected;
}
// The files of the 47-preset release that the 16-preset release drops (31) or renames (3): {number, FNV-1a of the text}.
struct Retired { const char* number; std::uint64_t hash; };
inline constexpr Retired retired[] = {
    {"2", 0x9f6e17b9c35e38c2ull}, {"3", 0xc4ef0264b70a565eull}, {"4", 0x84bdc57477cba572ull}, {"7", 0x1efd2026b75de3e3ull},
    {"8", 0x9541a4361d7ea1f7ull}, {"9", 0xcbc6e13d4cf12092ull}, {"11", 0xb4bab380602bbf49ull}, {"13", 0xe3209f077be0f2e1ull},
    {"14", 0x4e14d94bf03d77c3ull}, {"15", 0x29f4224277a1ca27ull}, {"16", 0x3bd4e483bd0ed640ull}, {"17", 0x4a6822f82eb39c62ull},
    {"18", 0x82b1a64e2542f875ull}, {"19", 0xb89e1b91478c4e35ull}, {"20", 0x2dbca413195a46aaull}, {"21", 0x39206252f2c5612dull},
    {"22", 0x15a0e77fe4e82638ull}, {"23", 0x85af16ad0babd4b7ull}, {"24", 0x265ca4613d54231full}, {"25", 0xd5106eace13200c5ull},
    {"26", 0x57b6e65a833135baull}, {"27", 0x868f6623c8a828fbull}, {"28", 0x59202f3e174ef891ull}, {"29", 0x46b5a4828274e61dull},
    {"30", 0x40a3576da1fde725ull}, {"31", 0xc071b1d50e727e1bull}, {"32", 0x5d2eae48bfb8efebull}, {"33", 0x18199637ee6e47b4ull},
    {"34", 0x2cbae0ede873d0d0ull}, {"35", 0xc5217b1662ae0188ull}, {"36", 0xf49a4aa8fb843937ull},
    // Kept under a new name: an oldest-name copy no longer matches its new sibling.
    {"5", 0x5d1ac127de14f478ull}, {"10", 0x46231808b777488dull}, {"music-3", 0x519525cf884b3b84ull}};
// A shipped file left by an unzip over an older folder. It is not listed and not deleted. A changed file is listed.
inline bool isStaleShipped(const juce::File& file) {
    if (isUnchangedOldCopy(file)) return true;
    auto name = file.getFileName();
    const bool oldest = name.startsWithIgnoreCase(legacyFilePrefix);
    if (oldest) name = filePrefix + name.substring(juce::String(legacyFilePrefix).length());
    for (const auto& item : retired) {
        if (!name.equalsIgnoreCase(juce::String(filePrefix) + item.number + ".fac")) continue;
        auto text = fileText(file);
        if (oldest) {
            const auto at = text.find(legacyPrefix);
            if (at != std::string::npos) text.replace(at, std::string(legacyPrefix).size(), prefix);
        }
        std::uint64_t hash = 14695981039346656037ull;
        for (const unsigned char byte : text) hash = (hash ^ byte) * 1099511628211ull;
        return hash == item.hash;
    }
    return false;
}
// The 47-preset "EZ - Pop" had 10 bands. Its auto-save must not load into the new Pop, so it is renamed, once per
// folder. A later 10-band save is the user's own band choice and stays.
inline void setAsideOldPopSave(const juce::File& folder) {
    const auto done = folder.getChildFile("renamed-presets.done");
    if (done.exists() || !folder.createDirectory()) return;
    const auto save = folder.getChildFile(fullName("Pop") + ".fac");
    if (save.existsAsFile() && fileText(save).find("\n10: Number of EQ Bands\n") != std::string::npos
        && !save.moveFileTo(folder.getNonexistentChildFile(fullName("Pop") + ".10-band", ".bak", false))) return;
    done.create();
}
// Unsaved adjustments follow the rename. Nothing is overwritten, and a preset that keeps the old name keeps its file.
template <class Listed> void moveOldAutoSave(const juce::File& folder, const juce::String& name, Listed&& listed) {
    juce::StringArray olds{legacyName(name)};
    if (name == fullName("Pop")) {
        setAsideOldPopSave(folder);
        olds.clear(); // The oldest name of Pop is the old 10-band preset
    }
    for (const auto& pair : renamed)
        if (name == fullName(pair[1])) {
            olds.add(fullName(pair[0]));
            olds.add(legacyName(fullName(pair[0])));
        }
    const auto to = folder.getChildFile(name + ".fac");
    for (const auto& old : olds) {
        if (old.isEmpty() || listed(old)) continue;
        const auto from = folder.getChildFile(old + ".fac");
        if (from.existsAsFile() && !to.existsAsFile()) from.moveFileTo(to);
    }
}
// Headroom and description of a profile.
inline bool get(const juce::String& name, float& gain, juce::String& description) {
    if (name == "Music") { gain = -3.0f; description = "Fuller bass and a little sparkle; vocals stay present."; return true; }
    if (name == "Movies") { gain = -5.0f; description = "Deep impact, less muddy dialogue, and brighter detail."; return true; }
    if (name == "Dialogue") { gain = -5.0f; description = "Strong voice focus; much less rumble and bass."; return true; }
    if (name == "Night") { gain = -3.0f; description = "Reduced bass impact and treble, with stronger dynamic boost for quiet listening. Not a maximum-volume limiter."; return true; }
    if (name == "Bass Boosted") { gain = -7.0f; description = "Heavy low-end emphasis with recessed mids and softer treble."; return true; }
    if (name == "EDM") { gain = -7.0f; description = "Sub and kick emphasis, scooped low mids, crisp percussion."; return true; }
    if (name == "Rock & Metal") { gain = -5.0f; description = "Punchy kick and guitars, with controlled cymbal brightness."; return true; }
    if (name == "Hip-Hop & RnB") { gain = -7.0f; description = "Deep sub bass, warm body, and present vocals without sharp highs."; return true; }
    if (name == "Pop" || name == "Pop (31-band)") { gain = -5.0f; description = "Forward vocals, tight bass, and bright upper detail."; return true; }
    if (name == "Acoustic & Folk") { gain = -3.0f; description = "Less low-end weight, with vocal and string presence."; return true; }
    if (name == "Jazz & Classical") { gain = -2.0f; description = "Gentle warmth and open highs, preserving musical dynamics."; return true; }
    if (name == "Neutral") { gain = 0.0f; description = "Flat EQ and no effects."; return true; }
    return false;
}
}
