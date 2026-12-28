"""Compile the production shutdown, format and CLI decisions with offline fakes."""
import argparse
import os
from pathlib import Path
import re
import subprocess

from test_ezs013_contract import function


TESTS = Path(__file__).resolve().parent
SOURCE = TESTS.parent
ENGINE = Path("engine/audiopassthru")
WORKER = ENGINE / "src/AudioPassthru"


def read(root, path):
    return (root / path).read_text(encoding="utf-8-sig")


def replace_markers(text, replacements):
    for marker, replacement in replacements.items():
        assert text.count(f"// INSERT_{marker}") == 1, marker
        text = text.replace(f"// INSERT_{marker}", replacement)
    return text


def worker_and_identity(root, old):
    private = read(root, WORKER / "AudioPassthruPrivate.cpp")
    public = read(root, WORKER / "AudioPassthru.cpp")
    worker_h = read(root, ENGINE / "include/u_AudioPassthru.h")
    devices_h = read(root, ENGINE / "include/sndDevices.h")
    cli = read(root, "src/EZRouteCheck.h")
    methods = [
        "AudioPassthruPrivate::~AudioPassthruPrivate(",
        "int AudioPassthruPrivate::killProcessingThread(",
        "int AudioPassthruPrivate::stopWorker(",
        "void AudioPassthruPrivate::mute(",
    ]
    if not old:
        methods.append("bool AudioPassthruPrivate::shutdownWorker(")
    begin = cli.index("e.engineCapture=e.name.find" if old else "e.driver=endpoint::driverForWindowsEndpoint")
    preflight = cli[begin:cli.index("ComPtr<IAudioClient> client;", begin)].rstrip()
    preflight = preflight.replace("endpoint::driverForWindowsEndpoint(e.id.c_str())", r"""
        e.id == L"physical" ? endpoint::classifyDriver(L"HDAUDIO", L"HDAudBus") :
        e.id == L"usb" ? endpoint::classifyDriver(L"USB\\VID_33AE&PID_0007\\004", L"") :
        e.id == L"fx" ? endpoint::classifyDriver(L"ROOT\\FXVAD\\0000", L"FXVAD") :
        endpoint::Driver::unresolved""")
    stop_field = re.search(r"^\s*(.*stopAudioCaptureAndPlaybackLoop\{.*\};)", devices_h, re.M)[1]
    fields = re.findall(r"^\s*(.* (?:mute_|stopRequested_)\{.*\};)", worker_h, re.M)
    assert len(fields) == 2
    stop_declaration = re.search(r"^\s*(int stopWorker\([^\n]+;)", worker_h, re.M)[1]
    actual = "\n\n".join([function(private, method) for method in methods] +
                         [function(public, "AudioPassthru::~AudioPassthru(")])
    template = read(TESTS, "test_ezs013_job4.cpp").replace(
        "bool snapshotWouldProbe(Endpoint e)\n{", "bool snapshotWouldProbe(Endpoint e)\n{\n    using namespace ez;")
    return replace_markers(template, {
        "STOP_FIELD": stop_field, "STOP_DECLARATION": stop_declaration,
        "WORKER_FIELDS": "\n    ".join(fields), "WORKER": actual, "PREFLIGHT": preflight,
        "CALLBACK_STUB": "void AudioPassthruPrivate::registerCallback(void*) {}",
    })


def policy(root, old):
    source = read(root, ENGINE / "src/sndDevices/sndDevicesSet.cpp")
    header = read(root, ENGINE / "include/sndDevices.h")
    actual = [function(source, text) for text in (
        "int PT_DECLSPEC sndDevicesSetDeviceType(",
        "HRESULT sndDevicesRestoreCaptureFormat(",
        "int PT_DECLSPEC sndDevicesSetDfxDeviceSampleRateAndChannels(",
    )]
    if not old:
        actual[:0] = [function(source, "static HRESULT applyCaptureFormat("),
                      function(source, "HRESULT sndDevicesRecoverCaptureFormat(")]
    template = read(TESTS, "test_ezs013_policy_fixture.cpp").replace(
        "#include <cstdio>", '#include <cstdio>\n#include <cstring>\n#include "ezCaptureFormatJournal.h"\n#include "ezEndpointIdentity.h"')
    template = template.replace("    WAVEFORMATEXTENSIBLE savedCaptureFormat{};\n    bool captureFormatIsSaved = false;",
        "    HANDLE captureFormatLock = nullptr;" if "captureFormatLock" in header else
        "    WAVEFORMATEXTENSIBLE savedCaptureFormat{};\n    bool captureFormatIsSaved = false;")
    template = template.replace("HRESULT SetDeviceFormat(const wchar_t*,", "HRESULT SetDeviceFormat(const wchar_t* id,")
    template = template.replace("bool allocateOnFailure = false;", "bool allocateOnFailure = false;\nbool ignoreFormatWrite = false;")
    template = template.replace("        current = *value;",
        '        if (wcscmp(id, L"fixture") != 0) return E_INVALIDARG;\n        if (!ignoreFormatWrite) current = *value;')
    template = template.replace("// INSERT_POLICY", r"""
namespace fixture {
ez::endpoint::Driver driverForWindowsEndpoint(const wchar_t* id)
{
    return wcscmp(id, L"fixture") == 0 ? ez::endpoint::Driver::fxSound : ez::endpoint::Driver::unresolved;
}
}
namespace ez::trace { template<class... Args> void line(Args...) {} }
""" + "\n\n".join(actual).replace("ez::endpoint::driverForWindowsEndpoint(", "fixture::driverForWindowsEndpoint("))
    test = r"""
int main()
{
    if (!test01_default_roles_are_never_written() || !test09_failed_format_queries_release_policy() ||
        !test20_restores_exact_format())
        return 1;

    // Save through the production change path. Simulate the OS closing the handle
    // when the process exits. A fresh startup must recover without the old owner.
    const auto original = current;
    sndDevicesHdlType prior;
    int status = 0;
    if (sndDevicesSetDfxDeviceSampleRateAndChannels(&prior, SND_DEVICES_DFX_SAMP_FREQ_48, 2, &status) != OKAY ||
        current.Format.nSamplesPerSec != 48000 || current.Format.nChannels != 2)
        return 1;

    const auto path = ez::capture::directory() + L"\\capture-format.restore";
    // INSERT_RELEASE_ON_CRASH
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        std::puts("crash recovery FAIL: capture change left no restore file");
        return 1;
    }
    // A failed restore preserves the original journal for the next startup.
    ez::capture::Journal journal(ez::capture::directory());
    if (journal.recover([](auto&) { return E_ACCESSDENIED; }) != E_ACCESSDENIED ||
        GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        return 1;
    // INSERT_VERIFY_READBACK
    // INSERT_RECOVER
    if (result != S_OK || std::memcmp(&current, &original, sizeof(current)) != 0 ||
        GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ||
        journal.recover([](auto&) { return E_UNEXPECTED; }) != S_FALSE)
        return 1;
    std::puts("crash recovery PASS: fake endpoint restored byte-for-byte and journal cleared");
    // INSERT_CONFLICT
    return 0;
}
"""
    test = replace_markers(test, {
        "RELEASE_ON_CRASH": "" if old else "CloseHandle(prior.captureFormatLock);",
        "VERIFY_READBACK": "" if old else """
    ignoreFormatWrite = true;
    const auto unverified = sndDevicesRecoverCaptureFormat();
    ignoreFormatWrite = false;
    if (SUCCEEDED(unverified) || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        return 1;
""",
        "CONFLICT": "" if old else r"""
    const auto set = [&](sndDevicesHdlType& handle, int rate, int channels) {
        status = 0;
        return sndDevicesSetDfxDeviceSampleRateAndChannels(&handle, rate, channels, &status) == OKAY &&
            status == SND_DEVICES_DEVICE_OPERATION_COMPLETED;
    };
    const auto exists = [&] { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; };

    sndDevicesHdlType externalChange;
    if (!set(externalChange, SND_DEVICES_DFX_SAMP_FREQ_48, 2) || !externalChange.captureFormatLock)
        return 2;
    current.Format.nSamplesPerSec = 96000;
    current.Format.nAvgBytesPerSec = 96000 * current.Format.nBlockAlign;
    const auto independent = current;
    if (set(externalChange, SND_DEVICES_DFX_SAMP_FREQ_44_1, 2) ||
        !ez::capture::Record::matches(current, independent))
        return 3;
    CloseHandle(externalChange.captureFormatLock);
    if (sndDevicesRecoverCaptureFormat() != S_OK || exists() ||
        !ez::capture::Record::matches(current, independent))
        return 4;
    std::puts("capture conflict PASS: live reconfiguration and crash recovery preserved independent format");

    // Publish a second transition, then fail to apply it. Recovery must still
    // recognize the first target and restore the original after the crash.
    current = original;
    sndDevicesHdlType interrupted;
    if (!set(interrupted, SND_DEVICES_DFX_SAMP_FREQ_48, 2) || !interrupted.captureFormatLock)
        return 5;
    const auto first = current;
    ignoreFormatWrite = true;
    const bool accepted = set(interrupted, SND_DEVICES_DFX_SAMP_FREQ_44_1, 2);
    ignoreFormatWrite = false;
    if (accepted || status != SND_DEVICES_DEVICE_SET_FORMAT_FAILED ||
        !ez::capture::Record::matches(current, first))
        return 6;
    CloseHandle(interrupted.captureFormatLock);
    if (sndDevicesRecoverCaptureFormat() != S_OK || exists() ||
        !ez::capture::Record::matches(current, original))
        return 7;
    std::puts("capture transition PASS: pending second change kept both prior target and original");

    // Simulate a version 1 record left by an earlier binary.
    ez::capture::Record legacy{};
    legacy.version = 1;
    wcscpy_s(legacy.endpoint, L"fixture");
    legacy.format = original;
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return 8;
    DWORD written = 0;
    constexpr DWORD legacySize = offsetof(ez::capture::Record, previous);
    const bool saved = WriteFile(handle, &legacy, legacySize, &written, nullptr) && written == legacySize;
    CloseHandle(handle);
    current = independent;
    if (!saved || sndDevicesRecoverCaptureFormat() != HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH) ||
        !exists() || !ez::capture::Record::matches(current, independent))
        return 9;
    current = original;
    if (sndDevicesRecoverCaptureFormat() != S_OK || exists())
        return 10;
    std::puts("capture legacy PASS: ambiguous record stayed intact; resolved record cleared without a format write");
""",
        "RECOVER": "sndDevicesHdlType next;\n    const auto result = sndDevicesRestoreCaptureFormat(&next);" if old else
                   "const auto result = sndDevicesRecoverCaptureFormat();",
    })
    return template[:template.index("\nint main()")] + test


def run(out, name, code, checks, include):
    cpp = out / f"{name}.cpp"
    exe = out / f"{name}.exe"
    cpp.write_text(code, encoding="utf-8")
    proc = subprocess.run(["cl", "/nologo", "/std:c++17", "/utf-8", "/EHsc",
        f"/I{include}", f"/I{SOURCE / ENGINE / 'include'}", f"/Fe{exe}",
        f"/Fo{out / (name + '.obj')}", str(cpp), "ole32.lib"], cwd=out)
    print(f"{name} compile exit {proc.returncode}", flush=True)
    if proc.returncode != 0:
        return False
    env = dict(os.environ, APPDATA=str(out / f"{name}-appdata"))
    Path(env["APPDATA"]).mkdir()
    success = True
    for result, *args in checks:
        ran = subprocess.run([str(exe), *args], cwd=out, env=env, timeout=30)
        print(f"{name} {' '.join(args) or 'crash recovery'} exit {ran.returncode} expected {result}", flush=True)
        success &= ran.returncode == result
    return success


def stress_positive_control(out, pinned):
    # Row 08's immediate baseline already uses atomics. Verify the type
    # prerequisite fails using the pinned pre-atomic FxSound declarations.
    old = []
    for file, name in (("u_AudioPassthru.h", "i_kill_processing_thread_"),
                       ("u_AudioPassthru.h", "mute_"),
                       ("sndDevices.h", "stopAudioCaptureAndPlaybackLoop")):
        header = subprocess.check_output(["git", "-C", str(pinned), "show",
            f"HEAD:audiopassthru/include/{file}"], encoding="utf-8", errors="replace")
        field = re.search(rf"^\s*((?:bool|int) {name});", header, re.M)[1]
        old.append(field)
    source = out / "stress-pre-atomic.cpp"
    source.write_text("#include <atomic>\n#include <type_traits>\n" +
        ";\n".join(old) + ";\n" +
        f"static_assert(std::is_same_v<decltype({old[0].split()[-1]}), std::atomic<bool>>, \"pre-atomic stop\");\n" +
        f"static_assert(std::is_same_v<decltype({old[1].split()[-1]}), std::atomic<bool>>, \"pre-atomic mute\");\n" +
        f"static_assert(std::is_same_v<decltype({old[2].split()[-1]}), std::atomic<int>>, \"pre-atomic capture stop\");\n",
        encoding="utf-8")
    result = subprocess.run(["cl", "/nologo", "/std:c++17", "/Zs", str(source)],
                            capture_output=True, text=True, cwd=out)
    print(result.stdout, end="")
    print(f"stress pre-atomic type control compile exit {result.returncode}, expected 2", flush=True)
    return result.returncode == 2 and result.stdout.count("error C2338") == 3


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("pinned", type=Path)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True)
    baseline = args.baseline.resolve()
    fixed_inc = SOURCE / ENGINE / "include"
    old_inc = baseline / ENGINE / "include"
    return 0 if all([
        run(out, "worker-cli-old", worker_and_identity(baseline, True), [(1, "timeout"), (1, "identity"), (0, "stress")], old_inc),
        run(out, "worker-cli-fixed", worker_and_identity(SOURCE, False), [(0, "timeout"), (0, "identity"), (0, "stress")], fixed_inc),
        run(out, "format-old", policy(baseline, True), [(1,)], old_inc),
        run(out, "format-fixed", policy(SOURCE, False), [(0,)], fixed_inc),
        stress_positive_control(out, args.pinned.resolve()),
    ]) else 1


if __name__ == "__main__":
    raise SystemExit(main())
