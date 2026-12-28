// Fixture for GUI/EZPresets.h: preset names, saved-name move, old-folder overlay and auto-save move.
// Usage: test_ez_presets <shipped Factsoft folder> <empty work folder> [folder with all 47 originals]
#include <JuceHeader.h>
#include "EZPresets.h"
#include <cstdio>

using namespace juce;
namespace {
int failures = 0;
void expect(bool ok, const String& what) {
    if (!ok) { ++failures; std::printf("FAIL %s\n", what.toRawUTF8()); }
}
String bytes(const File& file) {
    MemoryBlock block;
    file.loadFileAsData(block);
    return String::toHexString(block.getData(), int(block.getSize()), 0);
}
void write(const File& file, const String& text) { file.replaceWithData(text.toRawUTF8(), text.getNumBytesAsUTF8()); }
// The names the preset list shows for one Factsoft folder, as FxController::initPresets reads it.
StringArray shownNames(const File& folder) {
    StringArray names;
    for (const auto& file : folder.findChildFiles(File::findFiles, false, "*.fac")) {
        if (EZPresets::isStaleShipped(file)) continue;
        StringArray lines;
        lines.addLines(file.loadFileAsString());
        names.add(lines[2]);
    }
    return names;
}
bool anyFileHolds(const File& folder, const String& text) {
    for (const auto& file : folder.findChildFiles(File::findFiles, false, "*"))
        if (file.loadFileAsString() == text) return true;
    return false;
}

// EZS-073: the 16-preset folder unzipped over a folder from the 47-preset release.
void checkUpgrade(const File& shipped, const File& originals, const File& work) {
    const auto all = originals.findChildFiles(File::findFiles, false, "ez-*.fac");
    expect(all.size() == 47, "47 originals: " + String(all.size()));
    for (const bool oldestNames : {false, true}) {
        const auto folder = work.getChildFile(oldestNames ? "over-oldest" : "over-ez");
        folder.createDirectory();
        for (const auto& file : all) {
            if (oldestNames)
                write(folder.getChildFile(EZPresets::legacyFilePrefix + file.getFileName().substring(3)),
                      file.loadFileAsString().replaceFirstOccurrenceOf(EZPresets::prefix, EZPresets::legacyPrefix));
            else
                file.copyFileTo(folder.getChildFile(file.getFileName()));
        }
        for (const auto& file : shipped.findChildFiles(File::findFiles, false, "ez-*.fac"))
            file.copyFileTo(folder.getChildFile(file.getFileName()));
        const auto names = shownNames(folder);
        auto unique = names;
        unique.removeDuplicates(false);
        const String what = oldestNames ? "over the oldest folder" : "over the EZ folder";
        expect(names.size() == 16 && unique.size() == 16, what + ": lists " + String(names.size()) + ", unique " + String(unique.size()));
        expect(folder.getNumberOfChildFiles(File::findFiles) >= 47, what + ": no file is deleted");
    }
    const auto folder = work.getChildFile("over-ez");
    const auto changed = folder.getChildFile("ez-22.fac"), made = folder.getChildFile("my-own.fac");
    write(changed, changed.loadFileAsString().replaceFirstOccurrenceOf("Boost/Cut", "Boost/Cut "));
    originals.getChildFile("ez-2.fac").copyFileTo(made);
    expect(!EZPresets::isStaleShipped(changed), "a changed leftover stays listed");
    expect(!EZPresets::isStaleShipped(made), "a user's copy under another name stays listed");
    expect(shownNames(folder).size() == 18, "16 shipped, one changed, one made");
    const auto lf = folder.getChildFile("ez-3.fac");
    write(lf, lf.loadFileAsString().replace("\r\n", "\n"));
    expect(EZPresets::isStaleShipped(lf), "line endings alone do not show a leftover");
}

void checkRenamedSaves(const File& originals, const File& work) {
    const auto oldPop = originals.getChildFile("ez-22.fac").loadFileAsString();       // 10 bands
    const auto newPop = originals.getChildFile("ez-music-3.fac").loadFileAsString();  // 31 bands
    const auto none = [](const String&) { return false; };
    const auto oldest = [](const char* name) { return EZPresets::legacyPrefix + String(name) + ".fac"; };
    const auto fresh = [&work](const char* name) { const auto f = work.getChildFile(name); f.createDirectory(); return f; };

    auto saves = fresh("pop-both");
    write(saves.getChildFile("EZ - Pop.fac"), oldPop);
    write(saves.getChildFile("EZ - Pop (31-band).fac"), newPop);
    EZPresets::moveOldAutoSave(saves, "EZ - Pop", none);
    expect(saves.getChildFile("EZ - Pop.fac").loadFileAsString() == newPop, "the 31-band save follows to the new Pop");
    expect(anyFileHolds(saves, oldPop), "the old 10-band Pop save stays on disk");

    saves = fresh("pop-old-only");
    write(saves.getChildFile("EZ - Pop.fac"), oldPop);
    write(saves.getChildFile(oldest("Pop")), "oldest 10-band");
    EZPresets::moveOldAutoSave(saves, "EZ - Pop", none);
    expect(!saves.getChildFile("EZ - Pop.fac").exists(), "an old 10-band save does not load into the new Pop");
    expect(anyFileHolds(saves, oldPop) && saves.getChildFile(oldest("Pop")).loadFileAsString() == "oldest 10-band",
           "both old 10-band saves stay on disk");
    // Later the user picks 10 bands on the new Pop: that save is current and stays.
    write(saves.getChildFile("EZ - Pop.fac"), oldPop);
    EZPresets::moveOldAutoSave(saves, "EZ - Pop", none);
    expect(saves.getChildFile("EZ - Pop.fac").loadFileAsString() == oldPop, "the old-save step runs only once");

    saves = fresh("renamed");
    write(saves.getChildFile("EZ - Gaming Balanced.fac"), "gaming");
    write(saves.getChildFile("EZ - Podcasts.fac"), "podcasts");
    write(saves.getChildFile("EZ - Audiobooks.fac"), "audiobooks");
    EZPresets::moveOldAutoSave(saves, "EZ - Gaming", none);
    EZPresets::moveOldAutoSave(saves, "EZ - Podcasts & Audiobooks", none);
    expect(saves.getChildFile("EZ - Gaming.fac").loadFileAsString() == "gaming", "Gaming Balanced save follows");
    expect(saves.getChildFile("EZ - Podcasts & Audiobooks.fac").loadFileAsString() == "podcasts", "Podcasts save follows");
    expect(saves.getChildFile("EZ - Audiobooks.fac").loadFileAsString() == "audiobooks", "the second save is not overwritten");

    saves = fresh("oldest");
    write(saves.getChildFile(oldest("Gaming Balanced")), "oldest");
    EZPresets::moveOldAutoSave(saves, "EZ - Gaming", none);
    expect(saves.getChildFile("EZ - Gaming.fac").loadFileAsString() == "oldest", "the oldest name follows too");
    write(saves.getChildFile("EZ - Podcasts.fac"), "mine");
    EZPresets::moveOldAutoSave(saves, "EZ - Podcasts & Audiobooks", [](const String& n) { return n == "EZ - Podcasts"; });
    expect(saves.getChildFile("EZ - Podcasts.fac").loadFileAsString() == "mine", "a listed preset keeps its save");
}
}

int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) return 2;
    const File shipped(argv[1]), work(argv[2]);
    const String old = EZPresets::legacyPrefix;

    for (const auto* profile : {"Music", "Movies", "Dialogue", "Night", "Bass Boosted", "EDM", "Neutral", "Rock & Metal",
                                "Hip-Hop & RnB", "Pop", "Acoustic & Folk", "Jazz & Classical"}) {
        float gain = 1.0f; String description;
        const auto opened = EZPresets::quickProfile(profile);
        const auto bare = EZPresets::profileName(EZPresets::fullName(opened));
        expect(bare == opened, String("profile name of ") + profile + " is '" + bare + "'");
        expect(EZPresets::get(bare, gain, description) && gain <= 0.0f, String("headroom for ") + profile);
        expect(EZPresets::profileName(old + opened) == opened, String("a kept old file keeps the profile ") + profile);
    }
    expect(EZPresets::profileName("My preset").isEmpty(), "a user name has no profile");

    StringArray names{"EZ - Neutral", "EZ - Music"};
    const auto listed = [&names](const String& name) { return names.contains(name); };
    expect(EZPresets::resolve(old + "Neutral", listed) == "EZ - Neutral", "saved old name opens the new preset");
    expect(EZPresets::resolve("EZ - Music", listed) == "EZ - Music", "new name is unchanged");
    expect(EZPresets::resolve(old + "Gone", listed) == old + "Gone", "unknown old name is unchanged");
    names.addArray({"EZ - Pop", "EZ - Gaming", "EZ - Podcasts & Audiobooks"});
    expect(EZPresets::resolve("EZ - Pop (31-band)", listed) == "EZ - Pop", "renamed Pop opens");
    expect(EZPresets::resolve(old + "Gaming Balanced", listed) == "EZ - Gaming", "renamed Gaming opens from the oldest name");
    expect(EZPresets::resolve("EZ - Podcasts", listed) == "EZ - Podcasts & Audiobooks", "renamed Podcasts opens");
    expect(EZPresets::resolve("EZ - Audiobooks", listed) == "EZ - Podcasts & Audiobooks", "merged Audiobooks opens");
    names.add("EZ - Podcasts");
    expect(EZPresets::resolve("EZ - Podcasts", listed) == "EZ - Podcasts", "a user's own preset with an old name wins");
    names.add(old + "Neutral");
    expect(EZPresets::resolve(old + "Neutral", listed) == old + "Neutral", "a listed old name wins");

    const auto files = shipped.findChildFiles(File::findFiles, false, String(EZPresets::filePrefix) + "*.fac");
    expect(files.size() == EZPresets::shippedCount, "shipped preset count is " + String(files.size()));
    StringArray shippedNames;
    for (const auto& file : files) {
        StringArray lines;
        lines.addLines(file.loadFileAsString());
        shippedNames.addIfNotAlreadyThere(lines[2]);
        expect(EZPresets::currentName(lines[2]) == lines[2], "shipped name is current: " + lines[2]);
    }
    expect(shippedNames.size() == EZPresets::shippedCount, "shipped names are unique: " + String(shippedNames.size()));
    for (const auto* button : {"Music", "Movies", "Dialogue", "Night", "Bass Boosted", "EDM", "Neutral", "Rock & Metal",
                               "Hip-Hop & RnB", "Pop", "Acoustic & Folk", "Jazz & Classical"})
        expect(shippedNames.contains(EZPresets::fullName(EZPresets::quickProfile(button))), String("a file for the button ") + button);
    expect(shippedNames.contains("EZ - Everyday TV"), "a file for the start preset");
    const auto folder = work.getChildFile("Factsoft");
    folder.createDirectory();
    for (const auto& file : files) {
        const auto current = folder.getChildFile(file.getFileName());
        file.copyFileTo(current);
        const auto stale = folder.getChildFile(EZPresets::legacyFilePrefix + file.getFileName().substring(3));
        const auto original = file.loadFileAsString().replaceFirstOccurrenceOf(EZPresets::prefix, old);
        write(stale, original);
        expect(EZPresets::isUnchangedOldCopy(stale), "unchanged " + stale.getFileName() + " is skipped");
        write(stale, original.replace("\r\n", "\n"));
        expect(EZPresets::isUnchangedOldCopy(stale), "line endings alone do not show " + stale.getFileName());
        expect(!EZPresets::isUnchangedOldCopy(current), "a new file is never skipped");
    }
    const auto changed = folder.getChildFile(String(EZPresets::legacyFilePrefix) + "1.fac");
    write(changed, changed.loadFileAsString().replaceFirstOccurrenceOf("Boost/Cut", "Boost/Cut "));
    const auto before = bytes(changed);
    int shown = 0;
    for (const auto& file : folder.findChildFiles(File::findFiles, false, "*.fac"))
        if (!EZPresets::isUnchangedOldCopy(file)) ++shown;
    expect(!EZPresets::isUnchangedOldCopy(changed), "a changed old file stays listed");
    expect(shown == EZPresets::shippedCount + 1, "overlay lists " + String(shown) + " presets");
    expect(changed.existsAsFile() && bytes(changed) == before, "the changed old file is byte-equal after listing");
    const auto lone = folder.getChildFile(String(EZPresets::legacyFilePrefix) + "mine.fac");
    write(lone, "text");
    expect(!EZPresets::isUnchangedOldCopy(lone), "an old-named file with no new copy stays listed");

    const auto saves = work.getChildFile("AutoSave");
    saves.createDirectory();
    const auto none = [](const String&) { return false; };
    const auto oldest = [](const char* name) { return EZPresets::legacyPrefix + String(name) + ".fac"; };
    const auto from = saves.getChildFile(old + "Music.fac"), to = saves.getChildFile("EZ - Music.fac");
    write(from, "adjusted");
    EZPresets::moveOldAutoSave(saves, "EZ - Music", [](const String&) { return true; });
    expect(from.existsAsFile() && !to.existsAsFile(), "a listed old preset keeps its auto-save");
    EZPresets::moveOldAutoSave(saves, "EZ - Music", none);
    expect(!from.existsAsFile() && to.loadFileAsString() == "adjusted", "auto-save follows the rename");
    write(from, "older");
    EZPresets::moveOldAutoSave(saves, "EZ - Music", none);
    expect(from.loadFileAsString() == "older" && to.loadFileAsString() == "adjusted", "auto-save is never overwritten");

    if (argc == 4) {
        checkUpgrade(shipped, File(argv[3]), work);
        checkRenamedSaves(File(argv[3]), work);
    }
    std::printf("%s EZ preset names: %d failure(s)\n", failures == 0 ? "PASS" : "FAIL", failures);
    return failures == 0 ? 0 : 1;
}
