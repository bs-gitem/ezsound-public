"""Exercise the Public view-save control flow against a Linux filesystem fixture."""

from pathlib import Path
import subprocess
import tempfile
import unittest

from cl_build import compile_fixture

PRODUCT = Path(__file__).resolve().parents[1]
CONSOLE = PRODUCT / "src/EZConsole.h"
MODELS = PRODUCT / "src/EZMixerModels.h"


class PublicViewSaveTest(unittest.TestCase):
    def test_backup_precedes_save_and_failed_save_retries(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            source = CONSOLE.read_text()
            methods = source.split("    void loadViewState()", 1)[1].split("    bool appearanceExpanded", 1)[0]
            models = MODELS.read_text()
            staged_write = models.split("juce::TemporaryFile pending(viewFile(folder));", 1)[1]
            staged_write = staged_write.split("\n    }", 1)[0]
            fixture = r'''
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>

namespace fs = std::filesystem;
struct String : std::string {
    using std::string::string;
    bool isNotEmpty() const { return !empty(); }
};
bool blockBackup = false;
struct File {
    fs::path path;
    bool exists() const { return fs::exists(path); }
    File getSiblingFile(const char* name) const { return {path.parent_path()/name}; }
    File getNonexistentSibling() const {
        return exists() ? File{path.string()+".2"} : *this;
    }
    bool copyFileTo(const File& other) const {
        return !blockBackup && fs::copy_file(path, other.path);
    }
};
struct Timer {
    int interval = 0;
    std::function<void()> save;
    void stopTimer() { interval = 0; }
    void startTimer(int next) { interval = next; }
    bool isTimerRunning() const { return interval != 0; }
};
std::string read(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}
namespace mixbind {
struct MixerModels {
    int writes = 0;
    bool fail = false;
    bool valid = false;
    static File viewFile(const File& folder) { return {folder.path/"view.json"}; }
    bool load(const File&) const { return valid; }
    bool save(const File& folder) {
        ++writes;
        if (fail) return false;
        std::ofstream out(viewFile(folder).path, std::ios::binary);
        out << "saved";
        return bool(out);
    }
};
}
namespace juce {
using int64 = long long;
struct Text {
    size_t getNumBytesAsUTF8() const { return 4; }
    const char* toRawUTF8() const { return "view"; }
};
struct var { explicit var(int) {} };
struct JSON { static Text toString(var, bool) { return {}; } };
struct Stage {
    fs::path file;
    int64 getSize() const { return fs::file_size(file); }
};
struct TemporaryFile {
    fs::path target;
    Stage getFile() const { return {target.string()+".pending"}; }
    bool overwriteTargetFileWithTemporary() const {
        fs::rename(getFile().file,target);
        return true;
    }
    ~TemporaryFile() { fs::remove(getFile().file); }
};
enum class Failure { none, open, write, flush, shortWrite };
Failure failure = Failure::none;
struct FileOutputStream {
    std::ofstream stream;
    explicit FileOutputStream(const Stage& stage, int bufferSize) {
        assert(bufferSize == 0);
        if (failure != Failure::open) stream.open(stage.file, std::ios::binary);
    }
    bool openedOk() const { return stream.is_open(); }
    bool write(const char* data, size_t size) {
        stream.write(data, failure == Failure::shortWrite ? size-1 : size);
        return failure != Failure::write && bool(stream);
    }
    void flush() { stream.flush(); }
    struct Status { bool failed() const { return failure == Failure::flush; } };
    Status getStatus() const { return {}; }
};
}
bool saveStagedView(const fs::path& target) {
    juce::TemporaryFile pending{target};
    const int root = 0;
''' + staged_write + r'''
}
struct Console {
    mixbind::MixerModels models;
    Timer viewSaver;
    String viewSaved;
    String viewSaveError;
    String current = "defaults";
    bool viewLoaded = false;
    bool viewNeedsBackup = false;
    bool persistAppearance = true;
    const File folder;
    File viewFolder() const { return folder; }
    String viewSnapshot() const { return current; }
    void repaint() {}
    void loadViewState()''' + methods + r'''
};

int main(int argc, char** argv) {
    assert(argc == 2);
    const fs::path folder = argv[1];
    const auto target = folder/"view.json";
    const auto previous = folder/"view.json.corrupt";
    const auto backup = folder/"view.json.corrupt.2";
    const std::string damaged("broken\0view", 11);
    std::ofstream(target, std::ios::binary) << damaged;
    std::ofstream(previous) << "older copy";
    Console console{{}, {}, {}, {}, "defaults", false, false, true, {folder}};
    console.loadViewState();
    assert(console.viewNeedsBackup && !console.viewLoaded);
    console.scheduleViewSave();
    assert(console.viewSaver.interval == 500);
    blockBackup = true;
    console.viewSaver.save();
    assert(read(target) == damaged && console.models.writes == 0);
    assert(console.viewSaveError.isNotEmpty() && console.viewSaver.interval == 5000);

    blockBackup = false;
    console.models.fail = true;
    console.viewSaver.save();
    assert(read(previous) == "older copy" && read(backup) == damaged && read(target) == damaged);
    assert(console.models.writes == 1 && console.viewSaved.empty());
    assert(console.viewSaveError.isNotEmpty() && console.viewSaver.interval == 5000);

    console.models.fail = false;
    console.current = "latest change";
    console.viewSaver.save();
    assert(read(target) == "saved" && read(backup) == damaged);
    assert(console.models.writes == 2 && console.viewSaved == "latest change");
    assert(console.viewSaveError.empty() && console.viewSaver.interval == 0);

    console.models.fail = true;
    console.current = "temporary change";
    assert(!console.saveViewNow());
    console.current = "latest change";
    assert(console.saveViewNow());
    assert(console.viewSaveError.empty() && console.viewSaver.interval == 0);

    for (auto failure : {juce::Failure::open, juce::Failure::write,
                         juce::Failure::flush, juce::Failure::shortWrite}) {
        juce::failure = failure;
        assert(!saveStagedView(target) && read(target) == "saved");
    }
    juce::failure = juce::Failure::none;
    assert(saveStagedView(target) && read(target) == "view");

    console.models.valid = true;
    const auto writes = console.models.writes;
    console.loadViewState();
    assert(console.viewLoaded && console.saveViewNow() && console.models.writes == writes);
}
'''
            compile_fixture(fixture, work, "view")
            subprocess.run([str(work / "view"), str(work)], check=True)


if __name__ == "__main__":
    unittest.main()
