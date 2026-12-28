#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Run the portable route, with optional fault evidence and ThreadSanitizer."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCES = ("Route.cpp", "Journal.cpp", "tests.cpp")
FAULTS = (
    ("none", "Route.cpp", "if (mode_ == Silence::none) {", "if (false) {"),
    ("order", "Route.cpp", "                            if (!io->writeJournal(saved)) {", "                            io->fadeIn(slot);\n                            if (!io->writeJournal(saved)) {"),
    ("volume", "Route.cpp", "before.level.volume / trialVolume", "1.f"),
    ("loop-guard", "Route.cpp", "under(pid, inventory.ownProcess, inventory.processes) ||", "false ||"),
    ("eight-app-limit", "Route.cpp", "result.size() == maxApps", "result.size() == maxApps + 1"),
    ("journal", "Journal.cpp", 'const bool hasWait = header == "EZROUTE4 " + digest;', 'const bool hasWait = header.rfind("EZROUTE4 ", 0) == 0;'),
    ("startup", "Route.cpp", '        recovery = recoverJournal(*io);\n        require(!recovery.blocked, "Session journal is damaged or recovery is pending.");\n        io->open([this](DeviceEvent event) { deviceChanged(event); });', '        io->open([this](DeviceEvent event) { deviceChanged(event); });\n        recovery = recoverJournal(*io);\n        require(!recovery.blocked, "Session journal is damaged or recovery is pending.");'),
    ("watchdog", "Route.cpp", 'require(watchdogStart == WatchdogStart::ready, "Could not arm the session recovery watchdog.");', '(void)watchdogStart;'),
    ("stall", "Route.cpp", "sampleTime - capture.lastSample >= stallLimit", "sampleTime - capture.lastSample >= 20ms"),
    ("capture-failure", "Route.cpp",  "const auto packet = io->pumpCapture(slot);", "CapturePacket packet;\n                try { packet = io->pumpCapture(slot); } catch (...) { packet = {true, true}; }"),
    ("device-change", "Route.cpp", "if (deviceEvent_ == DeviceEvent::unchanged) deviceEvent_ = event;",
     "if (deviceEvent_ != DeviceEvent::unchanged) deviceEvent_ = event;"),
    ("watchdog-wait", "Route.cpp", "if (event == WatchdogEvent::dismissed) return 0;",
     "if (event == WatchdogEvent::dismissed) return restore() ? 0 : 3;"),
    ("dsp-owner", "EZRelayDsp.h", "if (exclusiveOwner_) return false;", "if (false) return false;"),
)
THREAD_FAULT = ("threads", "Route.cpp",
                "void Route::publish(const Settings& settings)\n{\n    const std::lock_guard lock(mutex_);",
                "void Route::publish(const Settings& settings)\n{")


def build(folder, compiler, sanitized=False, output=None):
    executable = output or folder / ("route-tsan" if sanitized else "route-tests")
    flags = ["-fsanitize=thread", "-fno-omit-frame-pointer", "-no-pie"] if sanitized else []
    subprocess.run([compiler, "-std=c++17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-pthread", *flags, "-I", str(folder), "-I", str(ROOT / "src"),
                    "-I", str(ROOT / "engine/dsp/include"),
                    *(str(folder / source) for source in SOURCES), "-o", str(executable)],
                   check=True, timeout=180)
    return executable


def run(exe, name=None, tsan=False):
    args = [str(exe)] + ([name] if name else [])
    env = dict(os.environ, TSAN_OPTIONS="halt_on_error=1")
    outputs = []
    for _ in range(30 if tsan else 1):
        proc = subprocess.run(args, capture_output=True, text=True, env=env, timeout=15)
        output = proc.stdout + proc.stderr
        outputs.append((proc.returncode, output))
        if not tsan or ("unexpected memory mapping" not in output and proc.returncode != -11):
            break
    return outputs


def report(stream, label, attempts):
    for code, output in attempts:
        print(f"{label} exit={code}", file=stream, flush=True)
        print(output, end="" if not output or output.endswith("\n") else "\n", file=stream, flush=True)


def fault_source(folder, fault):
    case, file, old, _ = fault
    path = folder / file
    original = path.read_text(encoding="utf-8")
    if original.count(old) != 1:
        raise RuntimeError(f"{case}: fault anchor changed")
    return path, original


def mutate(folder, fault):
    path, original = fault_source(folder, fault)
    _, _, old, new = fault
    path.write_text(original.replace(old, new), encoding="utf-8")
    return path, original


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scratch", type=Path)
    parser.add_argument("--source", action="store_true", help="check fault anchors without compiling")
    parser.add_argument("--evidence", type=Path)
    parser.add_argument("--compiler", default=os.environ.get("CXX", "g++"))
    args = parser.parse_args()
    if args.source:
        for fault in (*FAULTS, THREAD_FAULT):
            folder = ROOT / "src" if fault[1] == "EZRelayDsp.h" else HERE
            fault_source(folder, fault)
        print(f"PASS source checks: {len(FAULTS) + 1} planted faults match")
        return 0
    if args.scratch is None:
        parser.error("--scratch is required for a build")
    with tempfile.TemporaryDirectory(dir=args.scratch, prefix="route-tests-") as work:
        folder = Path(work)
        for file in (*SOURCES, "Route.h", "JournalText.h"):
            shutil.copyfile(HERE / file, folder / file)
        shutil.copyfile(ROOT / "src/EZRelayDsp.h", folder / "EZRelayDsp.h")
        plain = build(folder, args.compiler)
        if not args.evidence:
            subprocess.run([plain], check=True, timeout=15)
            return 0
        with args.evidence.open("w", encoding="utf-8", newline="\n") as evidence:
            green = run(plain)
            report(evidence, "GREEN all", green)
            passed = green[-1][0] == 0
            for fault in FAULTS:
                name = fault[0]
                path, original = mutate(folder, fault)
                try:
                    red = run(build(folder, args.compiler, output=folder / "route-fault"), name)
                finally:
                    path.write_text(original, encoding="utf-8")
                report(evidence, f"RED {name}", red)
                passed &= red[-1][0] == 1 and f"FAIL {name} " in red[-1][1]
                green = run(plain, name)
                report(evidence, f"GREEN {name}", green)
                passed &= green[-1][0] == 0
            path, original = mutate(folder, THREAD_FAULT)
            try:
                red = run(build(folder, args.compiler, sanitized=True), "threads", tsan=True)
            finally:
                path.write_text(original, encoding="utf-8")
            report(evidence, "RED threads (ThreadSanitizer)", red)
            green = run(build(folder, args.compiler, sanitized=True), "threads", tsan=True)
            report(evidence, "GREEN threads (ThreadSanitizer)", green)
            passed &= "data race" in red[-1][1] and green[-1][0] == 0
            return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
