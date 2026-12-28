"""Compile and run the B2/B4 audio-operation fixtures, then check production code calls them.

The C++ fixture proves the logic in include/ezAudioOperations.h with recording fakes. The production
files only adapt Windows objects to that logic, so the source checks below pin each adapter line.
A check passes only on the exact call shape. A mutant that bypasses the helper turns one check red.
"""
import pathlib
import re
import subprocess
import sys
import os
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ENGINE = HERE.parent / "engine" / "audiopassthru"
EDITION = HERE.parent / "engine" / "dsp" / "include"   # EZEdition.h
VCVARS = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"


def fx_source():
    """The FxSound headers the production files include (not part of this source tree)."""
    return pathlib.Path(os.environ.get("EZSOUND_FX_SOURCE") or HERE.parents[2] / ".build" / "fxsound-source")


def production_fixture(work, name, sources):
    """B6: compile REAL production .cpp files with fake Windows objects and run. No window, no real device, no real registry."""
    fx = fx_source()
    includes = [ENGINE / "include", EDITION, ENGINE / "src" / "sndDevices", fx / "audiopassthru" / "include",
                fx / "audiopassthru" / "src" / "sndDevices", fx / "dsp" / "ptutil" / "include", fx / "dsp" / "include", HERE]
    flags = " ".join(f'/I"{i}"' for i in includes)
    exe = work / f"{name}.exe"
    obj = work / name
    obj.mkdir()
    files = " ".join(f'"{s}"' for s in sources)
    command = (f'call "{VCVARS}" >nul 2>&1 && cl /nologo /std:c++17 /EHsc /utf-8 /W1 /D_CRT_SECURE_NO_WARNINGS {flags} '
               f'/FI"{HERE / "test_ezsb2_nobox.h"}" /Fe"{exe}" /Fo"{obj.as_posix()}/" {files} ole32.lib uuid.lib advapi32.lib user32.lib avrt.lib')
    built = subprocess.run(command, shell=True, cwd=work, capture_output=True, text=True)
    if not exe.is_file():
        print(built.stdout[-3000:])
        return 1
    try:
        done = subprocess.run([str(exe)], cwd=work, timeout=60)   # a fixture that hangs is a failure, never a window
    except subprocess.TimeoutExpired:
        print(f"ezsb2 production {name} TIMEOUT")
        return 1
    return done.returncode


def source(relative):
    return (ENGINE / relative).read_text(encoding="utf-8-sig").replace("\r\n", "\n")


def has(pattern, text):
    return re.search(pattern, text, re.S) is not None


def main():
    work = pathlib.Path(tempfile.mkdtemp(prefix="ezsb2-"))
    exe = work / "ezsb2.exe"
    command = (f'call "{VCVARS}" >nul 2>&1 && cl /nologo /std:c++17 /EHsc /utf-8 /W3 /I"{ENGINE / "include"}" /I"{EDITION}" '
               f'/Fe"{exe}" /Fo"{work / "t.obj"}" "{HERE / "test_ezsb2_ops.cpp"}" ole32.lib && "{exe}"')
    ran = subprocess.run(command, shell=True, cwd=work)
    print("ezsb2 fixture exit", ran.returncode)
    sd = ENGINE / "src" / "sndDevices"
    engine_rc = production_fixture(work, "prod_engine", [HERE / "test_ezsb2_prod_engine.cpp", sd / "sndDevicesInit.cpp",
        sd / "sndDevicesDoCapture.cpp", sd / "sndDevicesVolCallbacks.cpp", ENGINE / "src" / "AudioPassthru" / "AudioPassthruPrivate.cpp"])
    print("ezsb2 production engine fixture exit", engine_rc)
    setup_rc = production_fixture(work, "prod_setup", [HERE / "test_ezsb2_prod_setup.cpp", sd / "sndDevicesSetupDevices.cpp",
        sd / "sndDevicesVolCallbacks.cpp"])
    print("ezsb2 production setup fixture exit", setup_rc)
    ran.returncode = ran.returncode or engine_rc or setup_rc
    setup = source("src/sndDevices/sndDevicesSetupDevices.cpp")
    capture = source("src/sndDevices/sndDevicesDoCapture.cpp")
    private = source("src/AudioPassthru/AudioPassthruPrivate.cpp")
    init = source("src/sndDevices/sndDevicesInit.cpp")
    dtor = private[private.index("AudioPassthruPrivate::~AudioPassthruPrivate()"):private.index("bool AudioPassthruPrivate::shutdownWorker()")]
    checks = {
        # Finding 1
        "capture Initialize is one helper call": has(r"initializeSharedEvent\(\*cast_handle->pAudioClientCapture, AUDCLNT_SHAREMODE_SHARED, StreamFlags, pwfx\)", setup),
        "playback Initialize is one helper call": has(r"initializeSharedEvent\(\*cast_handle->pAudioClientPlayback,[^;]*accepted\)", setup),
        "no raw Initialize in setup": "Initialize(AUDCLNT_SHAREMODE_SHARED" not in setup and "hnsRequestedDurationCapture);" not in setup,
        "capture Initialize HRESULT logged": has(r"setup\.final capture Initialize hr=", setup),
        # Finding 2
        "capture goes through pumpCapture": "ez::audio::pumpCapture(" in capture and "renderSpaceFrames(" in capture,
        "backlog leaves the loop": has(r"if \(backlog\)\s*goto DoneGrabbingFrames", capture),
        "no packet reject path": "decidePacket" not in capture and "BUFFER_TOO_LARGE" not in capture,
        # Finding 3 (format)
        "capture format rechecked before Initialize": has(r"captureLayoutKept = ez::audio::sameFrameLayout\(cast_handle->wfxCapture, \*pwfx\) && ez::audio::isFloatMixFormat\(pwfx\)", setup)
            and has(r"if \(!captureLayoutKept\)\s*\{", setup),
        # Finding 3 (notices)
        "callback posts a generation only": "deviceChangeGate.notify()" in private
            and "playbackDeviceIsUnavailable = FALSE;\n\n\tconst std::lock_guard" not in private,
        "attempt start kept until exit handling": private.count("deviceChangeGate.beginAttempt()") == 1
            and private.count("deviceChangeGate.pauseAfterAttempt()") == 2
            and "snapshot(" not in private and "pauseAt(" not in private,
        "fifo cleared at worker start": "captureFifo.clear()" in private,
        # Finding 4 and 5
        "start is one transaction": has(r"ez::audio::startOwner\(start\) != 0\)\s*return\(NOT_OKAY\)", init) and "struct ComInit" not in init,
        "teardown is one owner-thread transaction": "ez::audio::teardownOnOwner(teardown)" in init
            and "ez::audio::comOwnerMatches(h->comOwnerThreadId, GetCurrentThreadId())" in init,
        "enumerator unregistered and released": init.count("UnregisterEndpointNotificationCallback") == 1
            and "h->pNotifyEnumerator->Release()" in init and "enumerator->Release()" in init,
        "COM uninitialize in rollback and teardown": init.count("CoUninitialize()") == 2,
        "destructor checks the owner thread first": "comOwnerMatches(s_sndDevices_.comOwnerThreadId" in dtor
            and dtor.index("comOwnerMatches") < dtor.index("sndDevicesRestoreDefaultDevice"),
    }
    bad = [name for name, ok in checks.items() if not ok]
    for name in bad:
        print("FAIL source check:", name)
    return 1 if ran.returncode or bad else 0


if __name__ == "__main__":
    raise SystemExit(main())
