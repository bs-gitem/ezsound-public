// SPDX-License-Identifier: AGPL-3.0-or-later
// A damaged "EZ Sound.settings" keeps a copy before anything can save over it (run by test_settings_rescue.py).
#include "Utils/Settings/Settings.h"
#include <Windows.h>
#include <cstdio>
#include <cstdlib>

static int failures = 0;
static void expect(bool ok, const char* what)
{
    if (!ok) { ++failures; std::printf("FAIL: %s\n", what); }
}

static File root, folder, settingsFile;

static void fresh(const char* name)
{
    folder = root.getChildFile(name);
    folder.createDirectory();
    SetEnvironmentVariableW(L"EZSOUND_DATA_DIR", folder.getFullPathName().toWideCharPointer());
    folder = folder.getChildFile("EZ Sound");
    folder.createDirectory();
    settingsFile = folder.getChildFile("EZ Sound.settings");
}

static void put(const MemoryBlock& bytes)
{
    settingsFile.deleteFile();
    FileOutputStream out(settingsFile);
    out.write(bytes.getData(), bytes.getSize());
}

static MemoryBlock text(const char* s) { return MemoryBlock(s, strlen(s)); }

static bool holds(const File& file, const MemoryBlock& bytes)
{
    MemoryBlock found;
    return file.existsAsFile() && file.loadFileAsData(found) && found == bytes;
}

// One run of the app: open the settings, change one value, close (which saves).
static String run()
{
    FxSound::Settings settings;
    settings.setString("preset", "changed by this run");
    return settings.loadProblem();
}

static int copies() { return folder.findChildFiles(File::findFiles, false, "EZ Sound.invalid*").size(); }

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    root = File(String::fromUTF8(argv[1]));
    const auto copy1 = [] { return folder.getChildFile("EZ Sound.invalid.settings"); };
    const auto copy2 = [] { return folder.getChildFile("EZ Sound.invalid2.settings"); };

    const auto cut = text("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<PROPERTIES>\n  <VALUE name=\"preset\" val=\"Mi");
    fresh("cut");
    put(cut);
    expect(run().isEmpty(), "cut-off XML: a kept copy needs no message");
    expect(holds(copy1(), cut), "cut-off XML: byte-identical copy");
    expect(settingsFile.loadFileAsString().contains("changed by this run"), "cut-off XML: saving stays on after the copy");

    Random random(7);
    MemoryBlock noise(4096);
    for (size_t i = 0; i < noise.getSize(); ++i) noise[i] = (char) random.nextInt(256);
    put(noise);
    run();
    expect(holds(copy1(), cut), "second damage: the first copy is untouched");
    expect(holds(copy2(), noise), "second damage: random bytes get a second name, byte-identical");

    put(noise);
    run();
    expect(copies() == 2, "the same damaged bytes are not copied twice");

    fresh("zero");
    put(MemoryBlock());
    run();
    expect(holds(copy1(), MemoryBlock()), "zero-byte file counts as damaged and is copied");

    const auto valid = text("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<PROPERTIES>\n  <VALUE name=\"power\" val=\"0\"/>\n</PROPERTIES>\n");
    fresh("valid");
    put(valid);
    {
        FxSound::Settings settings;
        expect(settings.loadProblem().isEmpty() && settings.getInt("power", 1) == 0, "valid file loads as before");
    }
    expect(holds(settingsFile, valid) && copies() == 0, "valid file: unchanged, no copy");

    fresh("novalues");
    put(text("<PROPERTIES/>"));
    expect(run().isEmpty() && copies() == 0, "valid file with no values: no copy");

    fresh("missing");
    expect(run().isEmpty() && copies() == 0 && settingsFile.existsAsFile(), "missing file: saved as before, no copy");

    // The folder refuses new files, so the copy fails. Permission returns before the run saves.
    fresh("copyfails");
    put(cut);
    const auto deny = "icacls \"" + folder.getFullPathName() + "\" /deny *S-1-1-0:(WD) >nul";
    const auto allow = "icacls \"" + folder.getFullPathName() + "\" /remove:d *S-1-1-0 >nul";
    expect(std::system(deny.toRawUTF8()) == 0, "setup: deny new files");
    {
        FxSound::Settings settings;
        expect(std::system(allow.toRawUTF8()) == 0, "setup: allow again");
        const auto problem = settings.loadProblem();
        expect(problem.contains(settingsFile.getFullPathName()), "copy failure: the message names the file");
        expect(problem.contains("start EZ Sound again"), "copy failure: the message says what to do");
        settings.setString("preset", "changed by this run");
    }
    expect(holds(settingsFile, cut) && copies() == 0, "copy failure: the original stays unchanged");

    // Another program holds a good file: not damaged, not copied, not overwritten.
    fresh("locked");
    put(valid);
    HANDLE lock = CreateFileW(settingsFile.getFullPathName().toWideCharPointer(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    expect(lock != INVALID_HANDLE_VALUE, "setup: lock");
    {
        FxSound::Settings settings;
        CloseHandle(lock);
        expect(settings.loadProblem().contains(settingsFile.getFullPathName()), "locked file: the message names the file");
        settings.setString("preset", "changed by this run");
    }
    expect(holds(settingsFile, valid) && copies() == 0, "locked file: unchanged, no copy");

    // A short lock (a scanner) ends during the retries: the file loads and saves as normal.
    fresh("shortlock");
    put(valid);
    lock = CreateFileW(settingsFile.getFullPathName().toWideCharPointer(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    HANDLE release = CreateThread(nullptr, 0, [](void* h) -> DWORD { Sleep(150); CloseHandle(h); return 0; }, lock, 0, nullptr);
    {
        FxSound::Settings settings;
        expect(settings.loadProblem().isEmpty() && settings.getInt("power", 1) == 0, "short lock: loads after a retry");
    }
    WaitForSingleObject(release, INFINITE);
    CloseHandle(release);
    expect(copies() == 0, "short lock: no copy");

    std::printf("%s settings rescue, EZ_PERSONAL=%d\n", failures == 0 ? "PASS" : "FAIL", EZ_PERSONAL);
    return failures == 0 ? 0 : 1;
}
