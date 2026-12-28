"""EZS-081 engine repairs: put the REAL engine code into test_eq_engine_repairs.cpp and run it as a Public build.

usage: test_eq_engine_repairs.py            compile and run; then each planted fault must turn the run red
       test_eq_engine_repairs.py --emit DIR write the generated sources only (no compiler needed)
Any other argument prints the usage and returns 2 before any work.
"""
import pathlib
import re
import subprocess
import sys
import tempfile

from test_ezs013_contract import function

HERE = pathlib.Path(__file__).resolve().parent
ENGINE = HERE.parent / "engine" / "audiopassthru"


def engine(name):
    return (ENGINE / "src" / "sndDevices" / name).read_text(encoding="utf-8-sig").replace("\r\n", "\n")


def between(text, start, end):
    assert text.count(start) == 1, start
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


def once(text, old, new):
    assert text.count(old) == 1, old
    return text.replace(old, new)


def fakes(code):
    """Point the real code's Windows calls at the fixture's fakes."""
    code = re.sub(r"CoCreateInstance\([^;]*?(\w+)\.GetAddressOf\(\)\)\)?(?=;)",
                  r"fakeCreate(\1.GetAddressOf())", code)
    for real, fake in (("Microsoft::WRL::ComPtr", "FakePtr"), ("IMMDeviceEnumerator", "FakeEnumerator"),
                       ("IMMDevice>", "FakeDevice>"), ("IAudioEndpointVolume>", "FakeVolume>"),
                       ("__uuidof(IAudioEndpointVolume)", "0"), ("CLSCTX_ALL", "0"),
                       ("CoInitializeEx(nullptr, COINIT_MULTITHREADED)", "S_OK"), ("CoUninitialize();", ";")):
        code = code.replace(real, fake)
    return code


def parts():
    setup = engine("sndDevicesSetupDevices.cpp")
    reinit = engine("sndDevicesReInit.cpp")
    callbacks = engine("sndDevicesVolCallbacks.cpp")
    devices = engine("sndDevicesSet.cpp")
    snapshot = "\n\n".join(function(setup, name) for name in (
        "HRESULT rememberPlayback(", "HRESULT sndDevicesUpdatePlaybackSnapshot(",
        "HRESULT sndDevicesRestorePlaybackSettings("))
    helpers = "\n\n".join(function(reinit, name) for name in (
        "static bool outputKeepsItsLevel(", "static HRESULT giveOutputLevelToCapture(",
        "static void rememberAttach("))
    # The fixture runs rememberAttach() on success. Pin the same place in the engine.
    assert re.search(r"rememberAttach\(cast_handle\);\n#endif\n(\t+[^\n]*\n){2}\t+rollback\.keep\(\);", reinit), \
        "rememberAttach() is not on the success path of sndDevicesReInit()"
    select = between(setup, "\t\tconst auto playbackId =", "\t\t// Setup playback device volume control callback")
    sync = between(reinit, "#if !EZ_PERSONAL\n\t\t\tif (outputKeepsItsLevel", "\t\t\t// Setup capture and playback buffers")
    notify = []
    for kind, name in (("Capture", "captureNotify"), ("Playback", "playbackNotify")):
        head = f"HRESULT STDMETHODCALLTYPE CsndDevicesAudioEndpointVolumeCallback{kind}::OnNotify("
        body = function(callbacks, head)
        body = body[body.index("\n{"):]
        body = once(body, f"g_sndDevicesVolumeCallback{kind}_hdl;", "g_hdl;")
        notify.append(f"HRESULT {name}(Notify* pNotify){body}")
    head = between(devices, "\tif (ez::endpoint::driverForWindowsEndpoint(record.endpoint)",
                   "\n\tconst HRESULT initialized")
    head = once(head, "ez::endpoint::driverForWindowsEndpoint(record.endpoint)", "ez::endpoint::Driver::unresolved")
    journal = "HRESULT applyHead(ez::capture::Record& record)\n{\n" + head + "\treturn S_OK;\n}"
    return {"SNAPSHOT": fakes(snapshot), "ATTACH_HELPERS": helpers, "SELECT": select, "SYNC": sync,
            "CALLBACKS": "\n\n".join(notify), "JOURNAL_HEAD": fakes(journal)}


# The public restore rule. Without it the restore writes the saved values as they are.
LOWER_WINS = """			float present = 0.0f;
			BOOL muted = FALSE;
			result = controls->GetMasterVolumeLevelScalar(&present);
			if (SUCCEEDED(result))
				result = controls->GetMute(&muted);
			if (FAILED(result))
				return result;
			if (present < snapshot.volume)
				snapshot.volume = present;
			if (muted)
				snapshot.muted = 1;
"""

# name: (part, engine text, replacement)
FAULTS = {
    "old unconditional restore write": ("SNAPSHOT", LOWER_WINS, ""),
    "old write direction": ("SYNC", "if (outputKeepsItsLevel(cast_handle))", "if (false)"),
    "no snapshot update": ("CALLBACKS",
        "sndDevicesUpdatePlaybackSnapshot(cast_handle, captureVolSetting, captureMute)", "S_OK"),
    "first-attach rule on every attach": ("ATTACH_HELPERS",
        "return !IsEqualGUID(", "return true || !IsEqualGUID("),
    "no state check": ("SNAPSHOT", "if (state != DEVICE_STATE_ACTIVE)", "if (false)"),
    "NOT_FOUND returned": ("JOURNAL_HEAD",
        "(SUCCEEDED(found) && state == DEVICE_STATE_NOTPRESENT))\n\t\t\treturn S_OK;",
        "(SUCCEEDED(found) && state == DEVICE_STATE_NOTPRESENT))\n\t\t\treturn notFound;"),
}


def generate(fault=None):
    inserted = parts()
    if fault:
        part, old, new = FAULTS[fault]
        inserted[part] = once(inserted[part], old, new)
    text = (HERE / "test_eq_engine_repairs.cpp").read_text(encoding="utf-8")
    for mark, code in inserted.items():
        text = once(text, f"// INSERT_{mark}\n", code + "\n")
    return text


def run(work, fault=None):
    from cl_build import VCVARS
    name = "eq-" + re.sub(r"\W+", "-", fault or "real")
    source, exe = work / f"{name}.cpp", work / f"{name}.exe"
    source.write_text(generate(fault), encoding="utf-8")
    command = (f'call "{VCVARS}" >nul 2>&1 && cl /nologo /std:c++17 /EHsc /utf-8 /W1 /DEZ_PERSONAL=0 '
               f'/I"{ENGINE / "include"}" /Fe"{exe.name}" "{source.name}" ole32.lib')
    built = subprocess.run(command, shell=True, cwd=work, capture_output=True, text=True, timeout=240)
    if built.returncode or not exe.is_file():
        print(f"FAIL: {name} did not compile\n" + built.stdout[-4000:])
        return None
    return subprocess.run([str(exe)], cwd=work, timeout=60).returncode


def main():
    args = sys.argv[1:]
    if args and (len(args) != 2 or args[0] != "--emit"):
        print(__doc__)
        return 2
    if args:
        work = pathlib.Path(args[1])
        work.mkdir(parents=True, exist_ok=True)
        for index, fault in enumerate([None, *FAULTS]):
            (work / f"eq-{index}.cpp").write_text(generate(fault), encoding="utf-8")
        print(f"emitted {1 + len(FAULTS)} sources")
        return 0
    with tempfile.TemporaryDirectory(prefix="ez-eq-") as temp:
        work = pathlib.Path(temp)
        ok = True
        for fault in FAULTS:
            code = run(work, fault)
            print(f"planted fault '{fault}': exit {code}, expected 1")
            ok &= code == 1
        code = run(work)
        print(f"real code: exit {code}, expected 0")
        ok &= code == 0
    print("PASS" if ok else "FAIL", "test_eq_engine_repairs")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
