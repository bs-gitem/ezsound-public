"""EZS-081: the Windows default output of the Public equalizer. Opens no audio device and starts no EZ Sound.

usage: test_equalizer_default.py             compile test_equalizer_default.cpp, then plant each fault (needs MSVC)
       test_equalizer_default.py --source    only the checks that need no compiler
"""
import pathlib
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
HEADER = ROOT / "src/EqualizerDefault.h"
CHILD_PROCESS = ROOT / "engine/ezroute/ChildProcess.h"
JOURNAL = "        if (!backend.writeJournal(encode(next))) return journalMessage;\n"
HELD = "        held_ = true;\n"

# name -> (the check that must fail, [(old text, new text)])
FAULTS = {
    "journal after the switch": ("take order", [(JOURNAL, ""), (HELD, JOURNAL + HELD)]),
    "give back overwrites a newer choice": ("newer choice", [("if (!ours) continue;", "(void) ours;")]),
    "give back after the engine stop": ("before the engine stops", [(
        "        const bool restored = giveBack();\n", "        stopEngine();\n        const bool restored = giveBack();\n"), (
        "        pending_ = !restored;\n        stopEngine();\n",
        "        pending_ = !restored;\n")]),
    "no watchdog wait": ("no watchdog", [(
        "if (!backend.startWatchdog()) return abandon(watchdogMessage);", "backend.startWatchdog();")]),
    "abandon writes roles that take did not try": ("no writes when the watchdog and later reads fail", [(
        "if (!tried[i]) continue;", "(void) tried[i];")]),
    "give back compares only the journal endpoint ID": ("driver reinstall", [(
        "!now.empty() && (now == journal.fx || backend.isFxSound(now))", "!now.empty() && now == journal.fx")]),
    "engine power off not checked": ("engine power off", [("!engineOn ? Stop::engineOff", "engineOn == !engineOn ? Stop::engineOff")]),
    "second instance restores": ("second instance", [(
        "return !(journal.owner == backend.self()) && backend.alive(journal.owner);",
        "(void) journal; return false;")]),
    "driver install overwrites a newer choice": ("install choice", [(
        "if (!backend.isFxSound(now)) continue;", "")]),
    "no put back after a failed helper": ("install failed", [(
        "const auto result = install();\n",
        "const auto result = install();\n        if (result != 0) return result;\n")]),
    "a refused restore is never tried again": ("equalizer ended without a restore", [
        ("        pending_ = !restored;\n", "        pending_ = !restored;\n        held_ = !restored;\n")]),
    "no other output is tried": ("headset loss: third check must move to speakers", [
        ("moved = true;", "left = true; continue;")]),
    "the first check already takes the other output": ("headset loss: first check must wait", [
        ("if (!allowOther) { left = true; continue; }", "(void) allowOther;")]),
    "other output wins over the page output": ("headset loss: page output must win", [
        ("if (target.empty() || !backend.usableOutput(target)) {",
         "if (allowOther || target.empty() || !backend.usableOutput(target)) {")]),
    "communications is written": ("headset loss: communications must not be written", [
        ("                    moved = true;",
         "                    moved = true;\n                    backend.setDefault(Role::communications, target);")]),
    "the roles can go to different outputs": ("headset forced stop: both roles stay together", [
        ("                    const auto peer = role == Role::console ? Role::multimedia : Role::console;\n", ""),
        ("if (!backend.readDefault(peer, target) || !backend.usableOutput(target)) {",
         "if (!backend.usableOutput(target)) {")]),
}


JOB_RULE = ("return (limitFlags & (JOB_OBJECT_LIMIT_BREAKAWAY_OK | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK)) != 0 &&\n"
            "           (limitFlags & JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE) == 0;")
JOB_FAULTS = {
    "any job is accepted": ("watchdog job flags refuse no breakaway", [
        (JOB_RULE, "(void)limitFlags; return true;")]),
    "a kill job is accepted": ("watchdog job flags refuse kill on close", [
        (JOB_RULE, JOB_RULE.split(" &&")[0] + ";")]),
}


def read(path):
    return path.read_text(encoding="utf-8")


def mutate(text, edits):
    for old, new in edits:
        if text.count(old) != 1:
            raise AssertionError(f"fault anchor changed: {old.strip()!r}")
        text = text.replace(old, new)
    return text


def source_checks():
    """The order in the app files, and the FxSound code that lets a new engine clear an old output error."""
    for path, faults in ((HEADER, FAULTS), (CHILD_PROCESS, JOB_FAULTS)):
        for _, edits in faults.values():
            mutate(read(path), edits)

    tab = read(ROOT / "src/DspStudioTab.h")
    take = tab[tab.index("void takeOutput()"):tab.index("void watchEqualizer()")]
    assert take.index("setPowerState(true)") < take.index("getPowerState()") < take.index(".take("), \
        "take() may run only when the model power is true after setPower(true)"

    console = read(ROOT / "src/EZConsole.h")
    assert "if (!eqdefault::windowsDefault().giveBack(true))" in console, "close must use the last try"
    assert "eqdefault::windowsDefault().recoverAtStartup();" in console, "timer must use regular tries"
    windows = read(ROOT / "src/EqualizerDefaultWindows.h")
    watchdog = windows[windows.index("inline int watchdogMain("):]
    assert ".recoverAtStartup(true)" in watchdog, "watchdog must use the last try"

    setup = read(ROOT / "src/EqualizerDriverSetup.h")
    assert setup.index("around([&] {") < setup.index("eqdriver::startVerified(path"), \
        "the helper must start inside the rule that keeps the default outputs"
    for name in ("src/DspStudioTab.h", "src/EZConsole.h"):
        assert "installFxSound{eqdefault::keepOutputsAroundInstall};" in read(ROOT / name), \
            f"{name}: the install button does not keep the default outputs"

    controller = read(ROOT / "engine/fxsound/Source/GUI/FxController.cpp")
    init = controller[controller.index("bool FxController::init("):controller.index("void FxController::detachEngine()")]
    assert init.index("initOutputs(output_devices_);") < init.index("setPowerState(settings_.getBool(\"power\"));"), \
        "init() must rebuild the outputs before it sets the power"
    outputs = controller[controller.index("void FxController::initOutputs("):]
    outputs = outputs[:outputs.index("void FxController::updateOutputs(")]
    assert outputs.rstrip().endswith("updateOutputs(sound_devices);\n}"), "initOutputs must end in updateOutputs"
    update = controller[controller.index("void FxController::updateOutputs("):]
    assert "output_error_.clear();" in update[:update.index("\n}\n")], "a usable output must clear output_error_"
    print(f"PASS source checks: {len(FAULTS) + len(JOB_FAULTS)} planted faults match, "
          "take after power on, app and watchdog retries, a new engine clears the output error")


def run(work, path=None, edits=()):
    from cl_build import build
    (work / "ezroute").mkdir()
    for header, target in ((HEADER, HEADER.name), (CHILD_PROCESS, "ezroute/ChildProcess.h")):
        text = read(header)
        (work / target).write_text(mutate(text, edits) if path == header else text, encoding="utf-8")
    shutil.copyfile(ROOT / "src/EZEdition.h", work / "EZEdition.h")
    source = work / "test_equalizer_default.cpp"
    shutil.copyfile(HERE / "test_equalizer_default.cpp", source)
    exe = build(source, work, "eqdefault",
                f'/W4 /WX /DEZ_PERSONAL=0 /DNOMINMAX /I"{ROOT / "engine"}" /I"{CHILD_PROCESS.parent}"')
    if exe is None:
        raise AssertionError("the test did not compile")
    return subprocess.run([str(exe)], cwd=work, capture_output=True, text=True, timeout=60)


def main():
    source_checks()
    if sys.argv[1:] == ["--source"]:
        return 0
    failed = 0
    with tempfile.TemporaryDirectory(prefix="ez-eqdefault-") as temp:
        green = run(pathlib.Path(temp))
        print(green.stdout, end="")
        failed += green.returncode != 0
    for path, faults in ((HEADER, FAULTS), (CHILD_PROCESS, JOB_FAULTS)):
        for name, (check, edits) in faults.items():
            with tempfile.TemporaryDirectory(prefix="ez-eqdefault-") as temp:
                red = run(pathlib.Path(temp), path, edits)
            caught = red.returncode == 1 and check in red.stdout
            print(f"{'PASS' if caught else 'FAIL'} planted fault turns the test red: {name}")
            failed += not caught
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
