"""Compile and run test_eqdriver_setup.cpp, then plant each fault; each one must turn it red.
Also preprocess EqualizerDriverSetup.h: a Public build without the helper hash must stop.

usage: test_eqdriver_setup.py [--patterns-only]
--patterns-only compiles nothing: it proves that FILES holds every quoted include and that each fault still matches.
"""
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
RULES = "tools/eqdriver-setup/setup.cpp"
HELPER = "src/EqualizerDriverFile.h"
APP = "src/EqualizerDriverSetup.h"
TEST = "tests/test_eqdriver_setup.cpp"
FILES = ["src/EqualizerDriverCodes.h", "src/EqualizerDriverProbe.h", HELPER, "tools/eqdriver-setup/setup.h", RULES, TEST]
APP_FILES = [APP, "src/EZEdition.h", "src/InstallPlace.h", "src/EqualizerDriverCodes.h", "src/EqualizerDriverProbe.h", HELPER]
# name -> (source, the check that must fail, [(old text, new text)])
FAULTS = {
    "the package is checked before the copy": (RULES, "code != ok || f.installedFiles[file.name] == file.sha256", [
        ("        if (const Code code = copyFiles(backend, folder); code != ok) return code;\n"
         "        if (const Code code = checkFiles(backend, folder); code != ok) return code;\n",
         "        if (const Code code = checkFiles(backend, {}); code != ok) return code;\n"
         "        if (const Code code = copyFiles(backend, folder); code != ok) return code;\n"),
    ]),
    "removal takes every device with the hardware ID": (RULES, "remove(f, false) == ok", [
        ("        if (!sameId(device.id, recorded)) continue;   // only the device that EZ Sound made\n", ""),
        ("        if (dryRun) return ok;\n        bool restart = false;\n"
         "        if (!backend.removeDevice(device.id, restart)) return failedRemove;\n"
         "        backend.clearRecord();\n        return restart ? restartNeeded : ok;\n",
         "        if (dryRun) return ok;\n        bool restart = false;\n"
         "        if (!backend.removeDevice(device.id, restart)) return failedRemove;\n"
         "        backend.clearRecord();\n"),
    ]),
    "removal runs while FxSound is installed": (RULES, "remove(f, false) == refusedFxSoundInstalled", [
        ("    if (backend.fxSoundInstalled()) return refusedFxSoundInstalled;   // FxSound uses the same hardware ID\n",
         ""),
    ]),
    "the helper is started without the compare": (HELPER, "startVerified(helper, abc, start) == refusedChangedFile", [
        ("    if (sha256(file.handle) != expected) return refusedChangedFile;\n", ""),
    ]),
    "the helper is released before the start": (HELPER, '!writes(helper, "swapped")', [
        ("    return start(program);\n",
         "    CloseHandle(file.handle);\n    file.handle = INVALID_HANDLE_VALUE;\n    return start(program);\n"),
    ]),
    "a kept driver counts as a failure": (RULES, "code == ok && f.present.size() == 1", [
        ("    const Install result = backend.installDriver(folder);\n",
         "    const Install installed = backend.installDriver(folder);\n"
         "    const Install result = installed == Install::kept ? Install::failed : installed;\n"),
    ]),
    "a kept driver is accepted without the version check": (RULES, "code == failedInstall && f.present.empty()", [
        ("sameId(device.id, id) && device.version >= packagedVersion", "sameId(device.id, id)"),
    ]),
}


def planted(text, changes, name):
    for old, new in changes:
        assert text.count(old) == 1, f"planted fault no longer matches the source: {name}"
        text = text.replace(old, new)
    return text


def run(work, fault):
    from cl_build import build
    for name in FILES:
        target = work / name
        target.parent.mkdir(parents=True, exist_ok=True)
        text = (ROOT / name).read_text(encoding="utf-8")
        if fault and name == FAULTS[fault][0]:
            text = planted(text, FAULTS[fault][2], fault)
        target.write_text(text, encoding="utf-8")
    exe = build(work / "tests/test_eqdriver_setup.cpp", work, "eqdriver")
    assert exe is not None, "the test did not compile: " + (fault or "no fault")
    return subprocess.run([str(exe)], cwd=work, capture_output=True, text=True, timeout=60)


def quoted_includes(start):
    """Every repo file that `start` reaches by a quoted include, itself too. Ignores #if, so it can only list more."""
    found, todo = set(), [(ROOT / start).resolve()]
    while todo:
        path = todo.pop()
        if path in found or not path.is_file():
            continue
        found.add(path)
        todo += [(path.parent / name).resolve()
                 for name in re.findall(r'(?m)^\s*#\s*include\s+"([^"]+)"', path.read_text(encoding="utf-8"))]
    return {path.relative_to(ROOT).as_posix() for path in found}


def app_needs_hash():
    from test_ez_presets import VCVARS
    with tempfile.TemporaryDirectory(prefix="ez-eqdriver-") as temp:
        work = pathlib.Path(temp)
        for name in APP_FILES:
            (work / pathlib.Path(name).name).write_text((ROOT / name).read_text(encoding="utf-8"), encoding="utf-8")
        (work / "JuceHeader.h").write_text("", encoding="utf-8")   # preprocessing needs no JUCE
        for flags, stops in (("", True), ('/DEZ_EQDRIVER_HELPER_SHA256#0', False)):
            done = subprocess.run(f'call "{VCVARS}" >nul 2>&1 && cl /nologo /std:c++17 /EP /I. /DEZ_PERSONAL#0 '
                                  f'{flags} /Tp {pathlib.Path(APP).name}',
                                  shell=True, cwd=work, capture_output=True, text=True, timeout=240)
            said = "EZ_EQDRIVER_HELPER_SHA256 is missing" in done.stdout + done.stderr
            assert (done.returncode != 0 and said) if stops else done.returncode == 0, done.stderr[-2000:]
    print("PASS a Public build without the helper hash stops with the message")


def main():
    assert quoted_includes(TEST) <= set(FILES), "FILES lacks: " + str(quoted_includes(TEST) - set(FILES))
    assert quoted_includes(APP) <= set(APP_FILES), "APP_FILES lacks: " + str(quoted_includes(APP) - set(APP_FILES))
    for name, (source, _, changes) in FAULTS.items():
        planted((ROOT / source).read_text(encoding="utf-8"), changes, name)
    if "--patterns-only" in sys.argv[1:]:
        print(f"PASS {len(FAULTS)} planted faults match the source (nothing compiled)")
        return 0
    app_needs_hash()
    for fault in [*FAULTS, None]:   # red first, then the real source
        with tempfile.TemporaryDirectory(prefix="ez-eqdriver-") as temp:
            done = run(pathlib.Path(temp), fault)
        print(done.stdout.strip())
        if fault:
            _, check, _ = FAULTS[fault]
            assert done.returncode == 1 and any(line.endswith(": " + check) for line in done.stdout.splitlines()), \
                "named check stayed green with the fault: " + fault
            print("PASS red with the fault: " + fault)
        else:
            assert done.returncode == 0, "the rules fail their test"
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
