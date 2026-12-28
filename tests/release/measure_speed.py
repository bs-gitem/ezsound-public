"""Measure EZ Sound on an interactive Windows desktop."""
import argparse
import csv
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
import time


PHASES = ("idle", "minimized", "slider")
RUNS = 5


def positive(value):
    import math

    number = float(value)
    if not math.isfinite(number) or number <= 0:
        raise argparse.ArgumentTypeError("expected a finite positive number")
    return number


def powershell(script):
    result = subprocess.run(
        ["powershell.exe", "-NoProfile", "-NonInteractive", "-MTA", "-Command",
         "$ErrorActionPreference='Stop'; "
         "[Console]::OutputEncoding=New-Object System.Text.UTF8Encoding; " + script],
        capture_output=True, check=True, encoding="utf-8", timeout=120,
    )
    return json.loads(result.stdout)


def api(dll, name, result, *arguments):
    function = getattr(dll, name)
    function.restype = result
    function.argtypes = arguments
    return function


def launch(executable, scratch, *arguments):
    executable = Path(executable).resolve(strict=True)
    return subprocess.Popen(
        [str(executable), *arguments], cwd=executable.parent,
        env={**os.environ, "EZSOUND_DATA_DIR": str(Path(scratch).resolve())},
    )


def stop(process):
    if process.poll() is None:
        process.terminate()
        process.wait(timeout=5)


def stop_app(process, executable, scratch):
    if process.poll() is not None:
        return
    try:
        command = launch(executable, scratch, "--quit")
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            print("EZ Sound did not quit within five seconds. Terminating it.", file=sys.stderr)
        finally:
            stop(command)
    finally:
        stop(process)


class MemoryCounters(C.Structure):
    _fields_ = [("size", W.DWORD), ("faults", W.DWORD)] + [
        (name, C.c_size_t) for name in (
            "peak_working_set", "working_set", "peak_paged_pool", "paged_pool",
            "peak_nonpaged_pool", "nonpaged_pool", "pagefile", "peak_pagefile",
        )
    ]


class PowerStatus(C.Structure):
    _fields_ = [(name, C.c_ubyte) for name in ("ac", "battery", "level", "saver")] + [
        ("life", W.DWORD), ("full_life", W.DWORD),
    ]


class ProcessorPower(C.Structure):
    _fields_ = [(name, W.ULONG) for name in (
        "number", "max_mhz", "current_mhz", "limit_mhz", "max_idle", "current_idle",
    )]


class Windows:
    def __init__(self):
        user = C.WinDLL("user32", use_last_error=True)
        kernel = C.WinDLL("kernel32", use_last_error=True)
        power = C.WinDLL("powrprof")
        self.callback = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
        self.enum = api(user, "EnumWindows", W.BOOL, self.callback, W.LPARAM)
        self.pid = api(user, "GetWindowThreadProcessId", W.DWORD, W.HWND, C.POINTER(W.DWORD))
        self.title = api(user, "GetWindowTextW", C.c_int, W.HWND, W.LPWSTR, C.c_int)
        self.is_window = api(user, "IsWindow", W.BOOL, W.HWND)
        self.visible = api(user, "IsWindowVisible", W.BOOL, W.HWND)
        self.owner = api(user, "GetWindow", W.HWND, W.HWND, W.UINT)
        self.iconic = api(user, "IsIconic", W.BOOL, W.HWND)
        self.foreground = api(user, "GetForegroundWindow", W.HWND)
        self.post = api(user, "PostMessageW", W.BOOL, W.HWND, W.UINT, W.WPARAM, W.LPARAM)
        self.ping = api(
            user, "SendMessageTimeoutW", W.LPARAM, W.HWND, W.UINT, W.WPARAM,
            W.LPARAM, W.UINT, W.UINT, C.POINTER(C.c_size_t),
        )
        self.open = api(kernel, "OpenProcess", W.HANDLE, W.DWORD, W.BOOL, W.DWORD)
        self.close = api(kernel, "CloseHandle", W.BOOL, W.HANDLE)
        self.times = api(
            kernel, "GetProcessTimes", W.BOOL, W.HANDLE, *([C.POINTER(W.FILETIME)] * 4)
        )
        self.memory = api(
            kernel, "K32GetProcessMemoryInfo", W.BOOL, W.HANDLE,
            C.POINTER(MemoryCounters), W.DWORD,
        )
        self.power = api(kernel, "GetSystemPowerStatus", W.BOOL, C.POINTER(PowerStatus))
        self.processor_count = api(kernel, "GetActiveProcessorCount", W.DWORD, W.WORD)(0xffff)
        self.power_info = api(
            power, "CallNtPowerInformation", C.c_long, C.c_int, C.c_void_p,
            W.ULONG, C.c_void_p, W.ULONG,
        )

    def responsive_window(self, pid, expected_title):
        found = []

        @self.callback
        def visit(window, _):
            owner_pid = W.DWORD()
            self.pid(window, C.byref(owner_pid))
            if owner_pid.value == pid and self.visible(window) and not self.owner(window, 4):
                title = C.create_unicode_buffer(512)
                self.title(window, title, len(title))
                if title.value == expected_title and not self.iconic(window):
                    if self.ping(window, 0, 0, 0, 0x22, 100, C.byref(C.c_size_t())):
                        found.append(window)
            return True

        if not self.enum(visit, 0):
            raise C.WinError(C.get_last_error())
        return found[0] if found else None

    def counters(self, handle):
        now = time.perf_counter()
        times = [W.FILETIME() for _ in range(4)]
        memory = MemoryCounters(size=C.sizeof(MemoryCounters))
        if not self.times(handle, *(C.byref(value) for value in times)):
            raise C.WinError(C.get_last_error())
        if not self.memory(handle, C.byref(memory), memory.size):
            raise C.WinError(C.get_last_error())
        ticks = sum((value.dwHighDateTime << 32) + value.dwLowDateTime for value in times[2:])
        return now, ticks / 10_000_000, memory.working_set

    def power_snapshot(self):
        status = PowerStatus()
        if not self.power(C.byref(status)):
            raise C.WinError(C.get_last_error())
        processors = (ProcessorPower * self.processor_count)()
        result = self.power_info(11, None, 0, processors, C.sizeof(processors))
        if result or not processors or any(not cpu.limit_mhz for cpu in processors):
            raise RuntimeError(f"Could not read per-CPU speed limits (NTSTATUS {result:#x})")
        return {
            "ac": {0: "battery", 1: "AC"}.get(status.ac, "unknown"),
            "battery_percent": status.level if status.level <= 100 else None,
            "battery_saver": bool(status.saver),
            "cpu_limit_mhz": [cpu.limit_mhz for cpu in processors],
            "max_mhz": [cpu.max_mhz for cpu in processors],
            "current_mhz": [cpu.current_mhz for cpu in processors],
        }


def phase_result(samples, logical_cpus):
    first, last = samples[0], samples[-1]
    elapsed = last[0] - first[0]
    cpu = 100 * (last[1] - first[1]) / (elapsed * logical_cpus)
    ram = max(sample[2] for sample in samples) / 2**20
    return {"cpu_pct": cpu, "peak_working_set_mib": ram}


def sample_phase(windows, handle, window, phase, seconds):
    def sample():
        if not windows.is_window(window) or not windows.visible(window):
            raise RuntimeError(f"The app window disappeared during {phase}")
        if bool(windows.iconic(window)) != (phase == "minimized"):
            raise RuntimeError(f"The window changed state during {phase}")
        if phase == "slider" and windows.foreground() != window:
            raise RuntimeError("Keep EZ Sound in the foreground during slider measurement")
        return windows.counters(handle)

    samples = [sample()]
    deadline = samples[0][0] + seconds
    while samples[-1][0] < deadline:
        time.sleep(max(0, min(0.2, deadline - time.perf_counter())))
        samples.append(sample())
    return phase_result(samples, windows.processor_count)


def wait_until(process, timeout, probe):
    deadline = time.perf_counter() + timeout
    while time.perf_counter() < deadline:
        if process.poll() is not None:
            raise RuntimeError(f"EZ Sound exited with code {process.returncode}")
        match = probe()
        if match:
            return match
        time.sleep(0.02)
    raise RuntimeError("Timed out waiting for the EZ Sound window state")


def run(windows, options, number, scratch):
    started = time.perf_counter()
    process = launch(options.exe, scratch)
    handle = None
    try:
        window = wait_until(
            process, options.timeout,
            lambda: windows.responsive_window(process.pid, options.title),
        )
        startup = (time.perf_counter() - started) * 1000
        handle = windows.open(0x0400 | 0x0010, False, process.pid)
        if not handle:
            raise C.WinError(C.get_last_error())
        results = [("startup", "responsive_ms", startup)]
        for phase in PHASES:
            if phase == "minimized":
                if not windows.post(window, 0x112, 0xf020, 0):  # WM_SYSCOMMAND / SC_MINIMIZE
                    raise C.WinError(C.get_last_error())
                wait_until(process, options.timeout, lambda: windows.iconic(window))
            if phase == "slider":
                if not windows.post(window, 0x112, 0xf120, 0):  # SC_RESTORE
                    raise C.WinError(C.get_last_error())
                print("Focus EZ Sound and start moving the empty channel slider now.", flush=True)
                wait_until(
                    process, options.timeout,
                    lambda: not windows.iconic(window) and windows.foreground() == window,
                )
            if phase != "slider":
                print(f"Run {number}/{RUNS}, {phase}.", flush=True)
            for metric, value in sample_phase(windows, handle, window, phase, options.seconds).items():
                results.append((phase, metric, value))
            if phase == "slider":
                print("Stop moving the slider.", flush=True)
        return results
    finally:
        if handle:
            windows.close(handle)
        stop_app(process, options.exe, scratch)


def write_tsv(stream, runs):
    writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
    writer.writerow(("record", "run", "phase", "metric", "value"))
    metrics = {}
    for number, (measurements, context) in enumerate(runs, 1):
        for phase, metric, value in measurements:
            writer.writerow(("run", number, phase, metric, f"{value:.6f}"))
            metrics.setdefault((phase, metric), []).append(value)
        for name, value in context.items():
            writer.writerow(("context", number, "", name, json.dumps(value, sort_keys=True)))
    for (phase, metric), values in metrics.items():
        writer.writerow(("median", "", phase, metric, f"{statistics.median(values):.6f}"))
        writer.writerow(("worst", "", phase, metric, f"{max(values):.6f}"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--selftest", action="store_true")
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--seconds", type=positive, default=10)
    parser.add_argument("--timeout", type=positive, default=30)
    parser.add_argument("--title", default="EZ Sound")
    options = parser.parse_args()
    if options.selftest:
        from test_release import SpeedTests, selftest
        return selftest(SpeedTests)
    if os.name != "nt" or not (options.exe and options.output):
        parser.error("measurement requires Windows, --exe and --output")
    windows = Windows()
    runs = []
    print("Use an unassigned slider. Start each run with EZ Sound closed.", flush=True)
    for number in range(1, RUNS + 1):
        input(f"Press Enter to start run {number}/{RUNS}. ")
        with tempfile.TemporaryDirectory(prefix="ezsound-speed-") as scratch:
            before = windows.power_snapshot()
            measurements = run(windows, options, number, scratch)
            after = windows.power_snapshot()
            runs.append((measurements, {"before": before, "after": after,
                                        "logical_cpus": windows.processor_count}))
    with options.output.open("x", encoding="utf-8", newline="") as stream:
        write_tsv(stream, runs)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        sys.exit(f"ERROR: {error}")
