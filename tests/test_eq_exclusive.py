"""EZS-081 exclusive use: put the REAL processTimer() and onSoundDeviceChange() into test_eq_exclusive.cpp.

usage: test_eq_exclusive.py             compile and run; then each planted fault must turn the run red (needs MSVC)
       test_eq_exclusive.py --source    only check the fault patterns against the source, no compiler
"""
import pathlib
import shutil
import sys
import tempfile
import subprocess

from test_ezs013_contract import function

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
ENGINE = ROOT / "engine/audiopassthru"

# name -> (the check that must fail, part, engine text, replacement)
FAULTS = {
    "stopped worker not reported": ("while running, worker exit 1", "PROCESS_TIMER",
        "reportAt_ = GetTickCount64() + 1000;", ""),
    "no wait for the notice": ("notice after 300 ms", "PROCESS_TIMER", "GetTickCount64() >= reportAt_", "true"),
    "report repeated": ("not exactly one report", "PROCESS_TIMER",
        "reportAt_ = 0;\n\t\t\tif (s_callback_", "if (s_callback_"),
    "failed start not reported": ("at Power on", "PROCESS_TIMER",
        "\t\tif (s_callback_ != nullptr)\n\t\t\ts_callback_->onSoundDeviceChange(true);\n\n\t\t/* Check", "\t\t/* Check"),
    "failed start not paused": ("tight retry", "PROCESS_TIMER",
        "pauseAfterAttempt();\n\t\t\thProcessingThread_ = INVALID_HANDLE_VALUE;\n\t\t}",
        "beginAttempt();\n\t\t\thProcessingThread_ = INVALID_HANDLE_VALUE;\n\t\t}"),
    "power stays on": ("at Power on", "DEVICE_CHANGE", "model.setPowerState(false);", ""),
}


def read(path):
    return path.read_text(encoding="utf-8-sig").replace("\r\n", "\n")


def generate(fault=None):
    parts = {
        "PROCESS_TIMER": function(read(ENGINE / "src/AudioPassthru/AudioPassthruPrivate.cpp"),
                                  "int AudioPassthruPrivate::processTimer()"),
        "DEVICE_CHANGE": function(read(ROOT / "engine/fxsound/Source/GUI/FxController.cpp"),
                                  "void FxController::onSoundDeviceChange(bool processing)"),
    }
    if fault:
        _, part, old, new = FAULTS[fault]
        assert parts[part].count(old) == 1, f"fault anchor changed: {fault}"
        parts[part] = parts[part].replace(old, new)
    text = read(HERE / "test_eq_exclusive.cpp")
    for mark, code in parts.items():
        assert text.count(f"// INSERT_{mark}\n") == 1, mark
        text = text.replace(f"// INSERT_{mark}\n", code + "\n")
    return text


def source_checks():
    for fault in [None, *FAULTS]:
        generate(fault)
    stop = function(read(ENGINE / "src/AudioPassthru/AudioPassthruPrivate.cpp"),
                    "int AudioPassthruPrivate::stopWorker(int* timedOut)")
    assert "reportAt_ = 0;" in stop, "a stopped engine must drop the pending report"
    tab = read(ROOT / "src/DspStudioTab.h")
    start = tab.index("    void timerCallback() override {\n")
    timer = tab[start:tab.index("\n    }\n", start)]
    calls = [line.strip() for line in timer.split("\n") if line.strip() in ("watchEqualizer();", "scanOutputs();", "refresh();")]
    assert calls == ["watchEqualizer();", "scanOutputs();", "refresh();"], "the Public timer no longer watches the equalizer"
    assert "return" not in timer, "a timer tick can skip a call"
    assert "watch(FxModel::getModel().getPowerState()," in tab, "the watch no longer reads the model power"
    print(f"PASS source checks: {len(FAULTS)} fault anchors, the timer watches the model power")


def run(work, fault=None):
    from cl_build import build
    for name in ("src/EqualizerDefault.h", "src/EZEdition.h", "tests/test_equalizer_default.cpp"):
        shutil.copyfile(ROOT / name, work / pathlib.Path(name).name)
    source = work / "test_eq_exclusive.cpp"
    source.write_text(generate(fault), encoding="utf-8")
    exe = build(source, work, "eqexclusive", f'/W3 /DEZ_PERSONAL=0 /I"{ENGINE / "include"}" /I"{ROOT / "engine"}"')
    if exe is None:
        raise AssertionError("the test did not compile")
    return subprocess.run([str(exe)], cwd=work, capture_output=True, text=True, timeout=60)


def main():
    args = sys.argv[1:]
    if args not in ([], ["--source"]):
        print(__doc__)
        return 2
    source_checks()
    if args:
        return 0
    failed = 0
    for fault in [*FAULTS, None]:
        with tempfile.TemporaryDirectory(prefix="ez-excl-") as temp:
            result = run(pathlib.Path(temp), fault)
        if fault:
            good = result.returncode == 1 and FAULTS[fault][0] in result.stdout
            print(f"{'PASS' if good else 'FAIL'} planted fault turns the test red: {fault}")
        else:
            good = result.returncode == 0
            print(result.stdout, end="")
        failed += not good
    print("FAIL" if failed else "PASS", "test_eq_exclusive")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
