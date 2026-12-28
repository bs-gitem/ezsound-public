"""EZS-081: the installer and the rule that only the installed helper runs as administrator. Installs nothing.

usage: test_public_installer.py            compile test_install_place.cpp against faked folders, plus --source (needs MSVC)
       test_public_installer.py --source   only the checks that need no compiler, each with a planted fault
The install itself is tests/test_public_installer.ps1, on a test PC.
"""
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
APP = "src/EqualizerDriverSetup.h"
PLACE = "src/InstallPlace.h"
HELPER = "tools/eqdriver-setup/main.cpp"
RULES = "tools/eqdriver-setup/setup.cpp"
ISS = "installer/ezsound.iss"

# What must be in each file. Each entry: what it protects, file, text that must be there exactly once.
NEEDS = [
    ("the app checks the helper's place", APP, "if (path.empty()\n"),
    ("the app checks its own place", APP, 'folder, L"ezSound.exe").empty()) {'),
    ("the app starts the resolved helper path", APP, "eqdriver::startVerified(path,"),
    ("Program Files comes from Windows", PLACE, "SHGetKnownFolderPath(FOLDERID_ProgramFiles,"),
    ("links and junctions are followed", PLACE, "actual = finalPath(file), root = finalPath(programFilesFolder);"),
    ("the whole path must be equal", PLACE,
     "return CompareStringOrdinal(actual.c_str(), -1, expected.c_str(), -1, TRUE) == CSTR_EQUAL ? actual"),
    ("the helper refuses another place", HELPER, "if (folder.empty()) return refusedNotInstalled;"),
    ("removal stops while FxSound is installed", RULES,
     "if (backend.fxSoundInstalled()) return refusedFxSoundInstalled;   // FxSound uses the same hardware ID"),
    ("the folder is fixed", ISS, "DisableDirPage=yes\nUsePreviousAppDir=no\n"),
    ("the license page shows the package license", ISS, "LicenseFile={#Package}\\LICENSE"),
    ("the setup name is EZ Sound", ISS, "AppName=EZ Sound"),
    ("setup displays the packaged executable version", ISS, "AppVersion={#AppVersion}"),
    ("the Start menu shortcut is EZ Sound", ISS, 'Name: "{autoprograms}\\EZ Sound"; Filename: "{app}\\ezSound.exe"'),
    ("another folder is refused", ISS, "if CompareText(RemoveBackslash(ExpandConstant('{app}')), InstallFolder) <> 0 then"),
    ("a downgrade is refused", ISS, "(ComparePackedVersion(NewVersion, OldVersion) < 0)"),
    ("the app closes itself", ISS, "CloseApplications=no"),
    ("the driver goes only through the helper", ISS, "'remove', '', SW_HIDE, ewWaitUntilTerminated, Code)"),
    ("a failed removal is not hidden", ISS, "mbError, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES;"),
    ("the app is started not elevated", ISS, 'Filename: "{win}\\explorer.exe"'),
]
# The installer never changes rights, never touches a driver by itself and never deletes user data.
BANNED = [(ISS, "Permissions:"), (ISS, "pnputil"), (ISS, "devcon"), (ISS, "taskkill"),
          (ISS, "DelTree"), (ISS, "userappdata"), (ISS, "[UninstallDelete]"), (ISS, "RegDeleteKey")]

FAULTS = {
    "the helper starts from a writable folder": (APP, "if (path.empty()\n", "if (false\n"),
    "a prefix is enough": (PLACE, "return CompareStringOrdinal(actual.c_str(), -1, expected.c_str(), -1, TRUE)",
                           "return CompareStringOrdinal(actual.c_str(), (int)root.size(), root.c_str(), -1, TRUE)"),
    "a junction is not followed": (PLACE, "actual = finalPath(file), root", "actual = file, root"),
    "removal runs while FxSound is installed": (RULES, "    if (backend.fxSoundInstalled()) return refusedFxSoundInstalled;   // FxSound uses the same hardware ID\n", ""),
    "the uninstaller deletes user data": (ISS, "  RemoveStartWithWindows;\nend;",
                                          "  RemoveStartWithWindows;\n  DelTree(ExpandConstant('{userappdata}\\EZSound'), True, True, True);\nend;"),
}


def problems(files):
    found = [what for what, name, text in NEEDS if files[name].count(text) != 1]
    return found + [f"{name} holds {text}" for name, text in BANNED if text in files[name]]


def source_checks():
    files = {name: (ROOT / name).read_text(encoding="utf-8").replace("\r\n", "\n")
             for name in {name for _, name, _ in NEEDS}}
    assert problems(files) == [], problems(files)
    for fault, (name, old, new) in FAULTS.items():
        assert files[name].count(old) == 1, "planted fault no longer matches the source: " + fault
        assert problems({**files, name: files[name].replace(old, new)}), "stayed green with the fault: " + fault
        print("PASS red with the fault: " + fault)
    print(f"PASS {len(NEEDS)} installer rules are in the source")


def place_rule():
    from cl_build import build
    with tempfile.TemporaryDirectory(prefix="ez-place-") as temp:
        work = pathlib.Path(temp)
        exe = build(ROOT / "tests/test_install_place.cpp", work, "install_place")
        assert exe is not None, "the test did not compile"
        programs = work / "Program Files"
        installed = programs / "EZ Sound" / "ezSound.exe"
        others = [programs / "EZ Sound Evil" / "ezSound.exe", programs / "EZ Sound" / "sub" / "ezSound.exe",
                  work / "writable" / "ezSound.exe"]
        for path in [installed, *others]:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"")

        def junction(link, target):
            subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(target)], check=True, capture_output=True)
            return link

        def check(want, root, file, what):
            done = subprocess.run([str(exe), str(root), str(file), "ezSound.exe"], capture_output=True, text=True,
                                  timeout=60)
            assert (done.returncode, done.stdout) == (0, want), f"{what}: {done.returncode} {done.stdout}"
            print(f"PASS {what}: {want}")

        check("accepted", programs, installed, "the installed program")
        check("accepted", programs, str(installed).upper(), "another letter case")
        check("refused", programs, others[0], "a folder whose name only starts the same")
        check("refused", programs, others[1], "a folder below the installed one")
        check("refused", programs, others[2], "a writable folder")
        check("refused", programs, programs / "EZ Sound" / "missing.exe", "a missing file")
        check("refused", work / "no such folder", installed, "no Program Files")
        link = junction(work / "link", programs / "EZ Sound")
        check("accepted", programs, link / "ezSound.exe", "a junction into the installed folder, resolved")
        fake = work / "Fake Files"
        fake.mkdir()
        junction(fake / "EZ Sound", work / "writable")
        check("refused", fake, fake / "EZ Sound" / "ezSound.exe", "an installed folder that is a junction elsewhere")


def main():
    source_checks()
    if "--source" not in sys.argv[1:]:
        place_rule()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
