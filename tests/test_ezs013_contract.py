"""Compile production function bodies with fakes and prove three regressions."""
import argparse
import pathlib
import re
import subprocess

HERE = pathlib.Path(__file__).resolve().parent
SOURCE = HERE.parent
ENGINE = SOURCE / "engine" / "audiopassthru"


def function(source, name):
    start = source.index(name)
    opening = source.index("\n{", start)
    return source[start:source.index("\n}", opening) + 2]


def contents(root, name):
    return (root / "src" / name).read_text(encoding="utf-8-sig")


def enumeration(root, baseline):
    body = contents(root, "sndDevices/sndDevices_GetAll.cpp")
    support = ""
    if not baseline:
        start = body.index("struct PropertyValue")
        end = body.index(";", body.index("using EndpointId =", start)) + 1
        support = body[start:end]
    implementation = function(body, "int PT_DECLSPEC sndDevices_GetAll(")
    implementation = implementation.replace("ez::endpoint::driverForWindowsEndpoint(", "fixtureidentity::endpointDriver(")
    return {
        "// INSERT_ENUMERATION_SUPPORT": support,
        "// INSERT_ENUMERATION": implementation,
    }


def worker(root, baseline):
    body = contents(root, "AudioPassthru/AudioPassthruPrivate.cpp")
    header = (root / "include/u_AudioPassthru.h").read_text(encoding="utf-8-sig")
    fields = re.findall(r"^\s*(.* (?:mute_|stopRequested_|i_kill_processing_thread_)(?:\{[^}]+\})?;)", header, re.M)
    if len(fields) != 2:
        raise ValueError("Could not find stop and mute fields")
    functions = [
        function(body, "AudioPassthruPrivate::~AudioPassthruPrivate("),
        function(body, "int AudioPassthruPrivate::killProcessingThread("),
    ]
    restore = ""
    if not baseline:
        functions.extend([
            function(body, "bool AudioPassthruPrivate::shutdownWorker("),
            function(body, "int AudioPassthruPrivate::stopWorker("),
            function(body, "void AudioPassthruPrivate::mute("),
        ])
        setup = contents(root, "sndDevices/sndDevicesSetupDevices.cpp")
        restore = function(setup, "int PT_DECLSPEC sndDevicesRestoreDefaultDevice(")
    else:
        fields = [field.replace("i_kill_processing_thread_;", "i_kill_processing_thread_ = 0;")
                  for field in fields]
    return {
        "// INSERT_FIELDS": "\n    ".join(fields),
        "// INSERT_RESTORE": restore,
        "// INSERT_WORKER": "\n\n".join(functions),
    }


def journal(root):
    body = contents(root, "sndDevices/sndDevicesSetupDevices.cpp")
    start = body.index("using PlaybackSnapshot =")
    prefix = body[start:body.index("LSTATUS savePlaybackSnapshot(", start)]
    signatures = (
        "LSTATUS savePlaybackSnapshot(",
        "LSTATUS readPlaybackSnapshot(",
        "LSTATUS clearPlaybackSnapshot(",
    )
    return {"// INSERT_JOURNAL": prefix + "\n\n".join(function(body, name) for name in signatures)}


def run_fixture(name, replacements, work, baseline=False):
    text = (HERE / ("test_ezs013_" + name + "_fixture.cpp")).read_text(encoding="utf-8")
    for marker, implementation in replacements.items():
        if text.count(marker) != 1:
            raise ValueError(f"Missing or duplicate fixture marker: {marker}")
        text = text.replace(marker, implementation)
    run_name = name + ("-old" if baseline else "-fixed")
    cpp = work / (run_name + ".cpp")
    cpp.write_text(text, encoding="utf-8")
    exe = work / (run_name + ".exe")
    args = ["cl.exe", "/nologo", "/std:c++17", "/EHsc", "/utf-8", f"/I{ENGINE / 'include'}", f"/Fe{exe}",
            f"/Fo{work / (run_name + '.obj')}", str(cpp), "ole32.lib"]
    if baseline:
        args.insert(1, "/DEZS013_BASELINE")
    compiled = subprocess.run(args, cwd=work)
    print(f"{run_name} compile exit {compiled.returncode}", flush=True)
    if compiled.returncode:
        return False
    exercised = subprocess.run([exe], cwd=work)
    print(f"{run_name} test exit {exercised.returncode}", flush=True)
    return exercised.returncode == (1 if baseline else 0)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("work", type=pathlib.Path)
    parser.add_argument("baseline", type=pathlib.Path)
    opts = parser.parse_args()
    work = opts.work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    baseline = opts.baseline.resolve()
    from test_ezs013_job4 import policy as capture_fixture, run as run_capture_fixture

    cases = [
        ("enumeration", enumeration(ENGINE, False), False),
        ("enumeration", enumeration(baseline, True), True),
        ("worker", worker(ENGINE, False), False),
        ("worker", worker(baseline, True), True),
        ("journal", journal(ENGINE), False),
    ]
    return 0 if all([run_fixture(name, replacements, work, old)
                     for name, replacements, old in cases] + [
                         run_capture_fixture(work, "policy-fixed", capture_fixture(SOURCE, False),
                                             [(0,)], ENGINE / "include")]) else 1


if __name__ == "__main__":
    raise SystemExit(main())
