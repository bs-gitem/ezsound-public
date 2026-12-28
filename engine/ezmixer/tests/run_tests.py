#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Build and run the ezmixer tests, then prove that each test can fail.

Needs a GCC or Clang driver with thread and address sanitizers, and nm. Usage: run_tests.py [compiler]
Each planted fault edits a temporary copy of SoftMixer.cpp. The named test must then fail on its own check.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CXX = sys.argv[1] if len(sys.argv) > 1 else "g++"
FLAGS = ["-std=c++17", "-O2", "-g", "-Wall", "-Wextra", "-Wshadow", "-Wconversion", "-Werror", "-pthread"]
TSAN, ASAN = ["-fsanitize=thread"], ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
THREADS = "settings-during-processing"
NO_LOCKS = "no-locks-or-files"
PLAIN = ("struct Plain { float v = 0; void store(float x, std::memory_order) noexcept { v = x; } "
         "float load(std::memory_order) const noexcept { return v; } }; std::array<Plain, busCount> gain{};")

# (test that must fail, what is broken, text in SoftMixer.cpp, replacement)
FAULTS = [
    ("unity-shared-clock", "gain 1 is almost 1", "scratch[std::size_t(i * 2)] * gain", "scratch[std::size_t(i * 2)] * gain * 0.999999f"),
    ("unity-own-clock", "the read position starts between two samples", "fraction = 0.0;", "fraction = 0.25;"),
    ("mute-per-bus", "both buses use the personal mute", "input->muted[b]", "input->muted[0]"),
    ("no-bus-leak", "both buses use the personal gain", "input->gain[b]", "input->gain[0]"),
    ("eight-inputs", "the eighth input is refused", "input < maxInputs;", "input < maxInputs - 1;"),
    ("gain-ramp", "gains jump", "left = gainRampFrames;", "left = 1;"),
    ("clip-rule", "a hidden clip at full scale", "sample *= gain;", "sample = std::max(-1.f, std::min(1.f, sample * gain));"),
    ("drift-10-minutes", "no drift correction", "most = 1000e-6;", "most = 0.0;"),
    ("drift-10-minutes", "nearest sample instead of the resampler", "if (fraction == 0.0) {", "if (fraction < 1.0) {"),
    ("resampler-treble", "linear interpolation", "sinc(x) * kaiser(x / after)", "std::max(0.0, 1 - std::abs(x)) * (0 * sinc(x) * kaiser(x / after) + 1)"),
    ("starvation-and-return", "a starved input holds its last sample", "if (playing) take(sample);", "if (playing) take(sample); else sample = last;"),
    ("starvation-and-return", "a starved input never returns", "playing = true;", "playing = starvations.load() == 0;"),
    ("starvation-and-return", "no fade at an edge", "fadeLeft = edgeFadeFrames;", "fadeLeft = 1;"),
    ("overflow-recovers", "dropped packets are not noticed", "if (gap != gapsSeen) {", "if (gap != gapsSeen && frames < 0) {"),
    ("block-sizes", "the buffer has no room for a large block", "limit(maxFrames) + maxFrames +", "limit(maxFrames) +"),
    ("block-sizes", "the second part of a block lands in the wrong place", "out[b] + offset * 2;", "out[b] + offset;"),
    ("bad-samples", "NaN and infinity pass", "good ? sample : 0.f", "sample"),
    ("refuses-bad-calls", "no upper gain limit", "&& gain <= maxGain", ""),
    ("audio-path-no-heap", "process() allocates", "impl->largestBlock = std::max(",
     "std::vector<float> extra(std::size_t(frames), 1.f); out[0][0] = extra[0];\n    impl->largestBlock = std::max("),
    (NO_LOCKS, "process() takes a lock", "impl->largestBlock = std::max(",
     "static std::mutex m; const std::lock_guard<std::mutex> hold(m);\n    impl->largestBlock = std::max("),
    (THREADS, "gains are plain floats", "std::array<std::atomic<float>, busCount> gain{};", PLAIN),
    (THREADS, "new frames are published without ordering", "written.store(at + std::uint64_t(frames), std::memory_order_release);",
     "written.store(at + std::uint64_t(frames), std::memory_order_relaxed);"),
]


def run(command):
    done = subprocess.run([str(part) for part in command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                          env={**os.environ, "TSAN_OPTIONS": "halt_on_error=1"}, timeout=300)
    return done.returncode, done.stdout


def build(source_dir, output, extra=()):
    code, text = run([CXX, *FLAGS, *extra, source_dir / "SoftMixer.cpp", source_dir / "tests/test_ezmixer.cpp", "-o", output])
    if code:
        raise RuntimeError(f"BUILD FAILED\n{text}")
    return output


def locks_or_files(source_dir, obj):
    """Names of lock, thread, file and wait functions that the compiled module refers to."""
    code, text = run([CXX, *FLAGS, "-c", source_dir / "SoftMixer.cpp", "-o", obj])
    if code:
        raise RuntimeError(f"BUILD FAILED\n{text}")
    code, text = run(["nm", "-u", "-C", obj])
    if code:
        raise RuntimeError(f"nm failed\n{text}")
    return re.findall(r"\S*(?:pthread_|mutex|futex|condition_variable|sem_|fopen|fwrite|fread|fstream|filebuf|printf|sleep|syscall|__cxa_guard)\S*", text)


def one_test(program, name):
    code, text = run([program, name])
    clean = code == 0 and f"PASS {name}" in text and "WARNING: ThreadSanitizer" not in text
    return clean, "\n".join(text.rstrip().splitlines()[:-1])   # without the "1 run" line


def one_fault(work, number, test, what, old, new):
    original = (ROOT / "SoftMixer.cpp").read_text()
    if original.count(old) != 1:
        return False, f"MISSED fault text found {original.count(old)} times: {what}"
    workspace = work / f"fault{number}"
    copy = workspace / "ezmixer"
    (copy / "tests").mkdir(parents=True)
    route = workspace / "ezroute"
    route.mkdir()
    shutil.copy(ROOT.parent / "ezroute/RenderBuffer.h", route)
    shutil.copy(ROOT / "SoftMixer.h", copy)
    shutil.copy(ROOT / "tests/test_ezmixer.cpp", copy / "tests")
    extra = "#include <mutex>\n" if "std::mutex" in new else ""
    (copy / "SoftMixer.cpp").write_text(extra + original.replace(old, new))
    if test == NO_LOCKS:
        caught = bool(locks_or_files(copy, copy / "module.o"))
    else:
        code, text = run([build(copy, copy / "test", TSAN if test == THREADS else ()), test])
        caught = "WARNING: ThreadSanitizer: data race" in text if test == THREADS else code == 1 and f"FAIL {test}" in text
    return caught, f"{'CAUGHT' if caught else 'MISSED'} {test}: {what}"


def main():
    good = True
    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor(os.cpu_count()) as pool:
        work = Path(folder)
        plain, tsan, asan = pool.map(lambda job: build(ROOT, work / job[0], job[1]), (("plain", ()), ("tsan", TSAN), ("asan", ASAN)))
        names = run([plain, "--list"])[1].split()
        # Only one test starts threads, so the thread sanitizer has nothing to see in the others.
        sections = [
            ("address and undefined sanitizers", [pool.submit(one_test, asan, name) for name in names]),
            ("thread sanitizer", [pool.submit(one_test, tsan, THREADS)]),
            (f"tests ({CXX} -O2)", [pool.submit(one_test, plain, name) for name in names]),
            ("planted faults: each named test must fail", [pool.submit(one_fault, work, n, *fault) for n, fault in enumerate(FAULTS)]),
        ]
        for title, jobs in sections:
            print(f"== {title}", flush=True)
            for job in jobs:
                passed, text = job.result()
                good &= passed
                print(text, flush=True)
        found = locks_or_files(ROOT, work / "module.o")
        print("PASS" if not found else "FAIL", NO_LOCKS, *found)
        good &= not found
    print("ALL GOOD" if good else "NOT GOOD")
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
