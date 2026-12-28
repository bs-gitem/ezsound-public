"""Exercise the Public icon resolver from the console with stubbed Windows drive classification."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from cl_build import compile_fixture

PRODUCT = Path(__file__).resolve().parents[1]
CONSOLE = PRODUCT / "src/EZConsole.h"
PATH_HELPER = PRODUCT / "src/LocalProgramPath.h"


class PublicIconTest(unittest.TestCase):
    def test_paths_are_only_taken_from_discovered_sessions(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            edition = PRODUCT / "scripts/edition.py"
            source = (
                subprocess.check_output(
                    [sys.executable, "-B", str(edition), "strip", "public", str(CONSOLE)],
                    text=True, encoding="utf-8",
                )
                if edition.is_file() else CONSOLE.read_text(encoding="utf-8")
            )
            resolver = source.split("    String resolveExePath(", 1)[1].split("\n    }", 1)[0]
            public_strip = source.split("const auto chId=ChannelLabels::ids()[i];", 1)[1].split("strips[i]->show(v);", 1)[0]
            self.assertIn("String iconSrc;", public_strip)
            self.assertNotIn("iconPath(", public_strip)
            self.assertIn("resolveExePath(app)", public_strip)
            helper = PATH_HELPER.read_text(encoding="utf-8").replace("#include <windows.h>", "")
            fixture = r'''
#include <cassert>
#include <cwctype>
#include <map>
#include <string>
#include <string_view>

namespace juce {
struct String : std::wstring {
    using std::wstring::wstring;
    String() = default;
    String(std::wstring value) : std::wstring(value) {}
    String trim() const { return *this; }
    String toLowerCase() const {
        String result = *this;
        for (auto& letter : result) letter = std::towlower(letter);
        return result;
    }
    const wchar_t* toWideCharPointer() const { return c_str(); }
};
}
using juce::String;
constexpr int DRIVE_UNKNOWN = 0;
constexpr int DRIVE_NO_ROOT_DIR = 1;
constexpr int DRIVE_FIXED = 3;
constexpr int DRIVE_REMOTE = 4;
int driveQueries = 0;
int GetDriveTypeW(const wchar_t* root) {
    ++driveQueries;
    assert(std::wstring_view(root).substr(1) == L":\\");
    if (root[0] == L'C') return DRIVE_FIXED;
    if (root[0] == L'Z') return DRIVE_REMOTE;
    return DRIVE_NO_ROOT_DIR;
}
''' + helper + r'''
using ez::isLocalProgramPath;
struct Console {
    std::map<String,String> exePaths;
    String resolveExePath(''' + resolver + r'''
    }
};

int main() {
    const Console console{{
        {L"player.exe", LR"(C:\Apps\player.exe)"},
        {L"remote.exe", LR"(\\server\share\remote.exe)"},
        {L"mapped.exe", LR"(Z:\mapped.exe)"}
    }};
    assert(console.resolveExePath(LR"(\\server\share\image.exe)").empty());
    assert(console.resolveExePath(LR"(C:\unlisted.exe)").empty());
    assert(console.resolveExePath(L"missing.exe").empty());
    assert(console.resolveExePath(L"remote.exe").empty());
    assert(driveQueries == 0);
    assert(console.resolveExePath(L"mapped.exe").empty());
    assert(console.resolveExePath(L"PLAYER.EXE") == LR"(C:\Apps\player.exe)");
    assert(driveQueries == 2);
    assert(ez::isLocalProgramPath(LR"(C:\Apps\player.exe)"));
    assert(ez::isLocalProgramPath(LR"(\\?\C:\Apps\player.exe)"));
    assert(!ez::isLocalProgramPath(LR"(Z:\mapped.exe)"));
    assert(!ez::isLocalProgramPath(LR"(X:\missing.exe)"));
    assert(driveQueries == 6);
    assert(!ez::isLocalProgramPath(LR"(\\server\share\remote.exe)"));
    assert(!ez::isLocalProgramPath(LR"(\\?\UNC\server\share\remote.exe)"));
    assert(driveQueries == 6);
}
'''
            compile_fixture(fixture, work, "icons")
            subprocess.run([str(work / "icons")], check=True)


if __name__ == "__main__":
    unittest.main()
