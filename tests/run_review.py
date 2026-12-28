"""Run release checks against one executable with an isolated EZ Sound profile."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from zipfile import ZipFile

TESTS = Path(__file__).resolve().parent
NATIVE = (
    "label-check", "theme-tokens",
    "ui-environment", "source-audio-check", "dsp-transition-check", "meter-check",
    "rack-check", "rack-link-check", "dsp-control-check",
    "patch-check", "app-route-check", "app-route-ui-check", "app-route-rollback-check",
    "mute-matrix-check",
    "profile-check", "picker-check", "page-order-check", "channeleq-check",
    "sidetone-check", "echo-check", "ui-check", "micchain-check",
    "ui-render-check",
)


def digest(stream):
    sha = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        sha.update(block)
    return sha.hexdigest()


def windows_motion():
    value = ctypes.c_int()
    if not ctypes.windll.user32.SystemParametersInfoW(0x1042, 0, ctypes.byref(value), 0):
        raise ctypes.WinError()
    return bool(value.value)


def check_package(exe, source):
    if not re.fullmatch(r"[0-9a-f]{64}", source):
        raise ValueError(f"Missing or invalid native build ID {source!r}")
    with exe.open("rb") as native:
        print(f"Executable SHA-256 {digest(native)}")
    package = exe.with_name("ezSound-source.zip")
    with package.open("rb") as archive:
        print(f"Source ZIP SHA-256 {digest(archive)}")
    with ZipFile(package) as archive:
        bundled = {"dependencies/fxsound-source.zip", "dependencies/JUCE-6.1.6.zip"}
        if not bundled.isdisjoint(archive.namelist()):
            raise ValueError("Source ZIP must not hold the FxSound or JUCE source archive")


def jobs_for(exe, work, prior_hardware):
    package = exe.parent
    native_ops = (
        *((op,) for op in NATIVE),
        ("theme-check", work / "appearance"),
        ("analyzer-check", work / "analyzers"),
    )
    for name, *args in native_ops:
        yield name, [exe, "--mixer", name, *args]
    scripts = (
        ("portable", "portable.py", package),
        ("read-only-mixer", "test_mixer.py", package),
        ("isolated-panel", "panel_window.py", exe, work / "panel"),
    )
    for name, script, *args in scripts:
        yield name, [sys.executable, "-B", TESTS / script, *args]
    if prior_hardware:
        yield "isolated-unstarted-session", [sys.executable, "-B", TESTS / "silent_session.py", exe]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="Folder containing ezSound.exe")
    parser.add_argument("evidence", type=Path, help="New directory for results and screenshots")
    parser.add_argument("--endpoint-checks", action="store_true",
                        help="Read current named endpoints and test a fresh, unstarted audio session")
    args = parser.parse_args()
    exe = args.package.resolve(strict=True) / "ezSound.exe"
    work = args.evidence.resolve()
    work.mkdir(parents=True)
    for name in ("roaming", "local", "mailbox", "data", "tmp", "appearance", "analyzers", "panel", "surface"):
        (work / name).mkdir()
    env = {**os.environ, "APPDATA": str(work / "roaming"), "LOCALAPPDATA": str(work / "local"),
           "EZ_DSP_CONTROL_DIR": str(work / "mailbox"), "EZSOUND_DATA_DIR": str(work / "data"),
           "TEMP": str(work / "tmp"), "TMP": str(work / "tmp")}
    before = windows_motion()
    identity = subprocess.run([exe, "--build-id"], cwd=work, env=env, check=True,
                              capture_output=True, timeout=10, encoding="utf-8").stdout.strip()
    check_package(exe, identity)
    outcomes = {}
    with (work / "checks.log").open("x", encoding="utf-8") as log:
        log.write(f"Executable {exe}\nSource ID {identity}\n")
        for name, cmd in jobs_for(exe, work, args.endpoint_checks):
            try:
                result = subprocess.run(cmd, cwd=work, env=env, timeout=70,
                                        capture_output=True, text=True, encoding="utf-8", errors="replace")
                outcome = str(result.returncode)
                output = result.stdout + result.stderr
            except (OSError, subprocess.TimeoutExpired) as exc:
                outcome = "error"
                output = str(exc)
            outcomes[name] = outcome
            line = f"{name} exit={outcome}"
            print(line, flush=True)
            log.write(f"{line}\n{output}\n")
            log.flush()
        after = windows_motion()
        motion = f"Windows animation preference before={before} after={after}"
        print(motion)
        log.write(motion + "\n")
        failed = sum(outcome != "0" for outcome in outcomes.values())
        summary = f"{len(outcomes)} checks, {failed} failed"
        print(summary)
        log.write(summary + "\n")
    (work / "results.json").write_text(
        json.dumps(dict(source_id=identity, passed=not failed and before == after, checks=outcomes), indent=2),
        encoding="utf-8",
    )
    return int(bool(failed or before != after))


if __name__ == "__main__":
    raise SystemExit(main())
