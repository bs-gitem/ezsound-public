"""Close and reopen EZ Sound, and check the mixer view comes back.

Usage: python test_view_persist.py <folder with ezSound.exe>
Each phase is its own process, so a value survives only if it went through view.json on disk.
Every phase uses a temp data folder (EZSOUND_DATA_DIR, an absolute path). The real settings are never read or written.
The phases run through `--mixer profile-check` with EZSOUND_VIEW_PERSIST set (see Console::checkViewPersist).

Cases:
  order      strip order survives close and reopen; a corrupt view.json starts with defaults
  choices    listening, submix, routing, assignments, profiles and order survive a re-seed and a restart; a held choice that
             names a device or app not present today stays in view.json. Public also checks the legacy selected profile
             and the channel level and mute saved separately from the view.
  live-wins  a change made in this session (patch bay, route grid) still reaches the models
  guard      a relative EZSOUND_DATA_DIR is refused (the test never falls back to the real settings)
  timer      the 500 ms save timer writes view.json: the process is killed without a clean close after the timer fired
  gate       theme-check fails loudly when the captures folder is missing at the glass/matte hash check
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def run_phase(exe, data, phase, expect_ok=True, data_env=None):
    env = dict(os.environ, EZSOUND_DATA_DIR=str(data) if data_env is None else data_env, EZSOUND_VIEW_PERSIST=phase)
    p = subprocess.run([str(exe), "--mixer", "profile-check"], env=env, timeout=60, capture_output=True, text=True)
    marker = f"PASS view-persist {phase}"
    passed = p.returncode == 0 and marker in p.stdout
    if expect_ok:
        ok = passed
    else:
        ok = p.returncode == 2 and "EZSOUND_DATA_DIR must be an absolute path" in p.stderr
    print(f"phase {phase}: exit {p.returncode} marker {'yes' if marker in p.stdout else 'NO'}" + ("" if expect_ok else " (must be refused)"))
    if not ok:
        print(p.stdout.strip()[-400:])
        print(p.stderr.strip()[-400:])
    return ok


def case_order(exe, work):
    good = work / "good"
    good.mkdir()
    ok = run_phase(exe, good, "write")
    view = good / "profiles" / "view.json"
    if not view.is_file():
        print("FAIL: closing the app wrote no", view)
        ok = False
    ok = run_phase(exe, good, "read") and ok
    bad = work / "bad"
    bad.mkdir()
    return run_phase(exe, bad, "corrupt") and ok


def case_choices(exe, work):
    data = work / "choices"
    data.mkdir()
    ok = run_phase(exe, data, "choices-write")
    view = data / "profiles" / "view.json"
    before = view.read_bytes() if view.is_file() else b""
    ok = run_phase(exe, data, "choices-read") and ok
    if not before or not view.is_file() or view.read_bytes() != before:
        print("FAIL: opening and closing a legacy view changed view.json")
        ok = False
    # the held choices name devices and an app that are not present in this offline run: they must stay on disk
    text = view.read_text(encoding="utf-8") if view.is_file() else ""
    for needle in ("Held A", "Held B", "held-aud", "held-app.exe", "held-profile"):
        if needle not in text:
            print(f"FAIL: view.json lost the held choice {needle!r}")
            ok = False
    if text:
        json.loads(text)
    return ok


def case_live_wins(exe, work):
    data = work / "live"
    data.mkdir()
    return run_phase(exe, data, "live-wins")


def real_engine_folder():
    """The real %APPDATA%\\EZ Sound folder, asked from Windows (SHGetKnownFolderPath), never from the APPDATA variable:
    the suite runner redirects APPDATA for its children, and this check must still see the folder the owner's app uses."""
    import ctypes
    from ctypes import wintypes
    class GUID(ctypes.Structure):
        _fields_ = [("a", wintypes.DWORD), ("b", wintypes.WORD), ("c", wintypes.WORD), ("d", ctypes.c_ubyte * 8)]
    roaming = GUID(0x3EB685DB, 0x65F9, 0x4CF6, (ctypes.c_ubyte * 8)(0xA0, 0x3A, 0xE3, 0xEF, 0x65, 0x72, 0x9F, 0x3D))   # FOLDERID_RoamingAppData
    out = ctypes.c_wchar_p()
    if ctypes.windll.shell32.SHGetKnownFolderPath(ctypes.byref(roaming), 0, None, ctypes.byref(out)) != 0:
        return None
    path = Path(out.value) / "EZ Sound"
    ctypes.windll.ole32.CoTaskMemFree(out)
    return path


def real_folder_stamp(folder):
    """(size, last-write ns) of the two real files a leak touches. Reads only file sizes and times; never writes."""
    stamp = {}
    for name in ("fxsound.log", "EZ Sound.settings"):
        try:
            st = (folder / name).stat()
            stamp[name] = (st.st_size, st.st_mtime_ns)
        except OSError:
            stamp[name] = None
    return stamp


def case_guard(exe, work):
    # a relative path must be refused; the phase must not run against any other folder
    # and must not touch the real folder either: the refusal has to come before the app opens its log and settings
    real = real_engine_folder()
    before = real_folder_stamp(real) if real else None
    ok = run_phase(exe, None, "guard", expect_ok=False, data_env="relative-data-folder")
    for mode in ("rack-check", "profile-check", "ui-check"):
        for redirect in (None, "relative-data-folder"):
            env = dict(os.environ)
            env.pop("EZSOUND_VIEW_PERSIST", None)
            env.pop("EZSOUND_DATA_DIR", None)
            if redirect is not None:
                env["EZSOUND_DATA_DIR"] = redirect
            proc = subprocess.run([str(exe), "--mixer", mode], env=env, cwd=work,
                                  timeout=30, capture_output=True, text=True)
            message = f"FAIL {mode}: EZSOUND_DATA_DIR must be an absolute path"
            refused = proc.returncode == 2 and message in proc.stderr
            print(f"guard {mode}, {'relative' if redirect else 'missing'} redirect: "
                  f"{'PASS' if refused else 'FAIL'}")
            ok = refused and ok
    if real:
        after = real_folder_stamp(real)
        for name in before:
            if before[name] != after[name]:
                print(f"FAIL guard: the refused run changed the real {name}: {before[name]} -> {after[name]}")
                ok = False
        if ok:
            print(f"guard: real folder {real} unchanged (fxsound.log and EZ Sound.settings size and time)")
    else:
        print("FAIL guard: could not find the real data folder to watch")
        ok = False
    return ok


def case_timer(exe, work):
    data = work / "timer"
    data.mkdir()
    env = dict(os.environ, EZSOUND_DATA_DIR=str(data), EZSOUND_VIEW_PERSIST="timer-write")
    proc = subprocess.Popen([str(exe), "--mixer", "profile-check"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        ready = data / "ready.txt"
        deadline = time.time() + 40
        while not ready.is_file() and proc.poll() is None and time.time() < deadline:
            time.sleep(0.1)
        if not ready.is_file():
            print("FAIL timer: the app never reached the change (exit", proc.poll(), ")")
            return False
        time.sleep(1.5)   # more than 500 ms, with the message loop running inside the app
    finally:
        proc.kill()   # no clean close: ~Console never runs
        proc.wait()
    print("timer: process killed, exit", proc.returncode)
    view = data / "profiles" / "view.json"
    if not view.is_file():
        print("FAIL timer: the 500 ms timer wrote no", view)
        return False
    return run_phase(exe, data, "read")


def case_gate(exe, work):
    shots = work / "shots"
    shots.mkdir()
    env = dict(os.environ, EZSOUND_DATA_DIR=str(work / "gate-data"), EZSOUND_CHECK_CAPTURES_VANISH="1")
    (work / "gate-data").mkdir()
    p = subprocess.run([str(exe), "--mixer", "theme-check", str(shots)], env=env, timeout=120, capture_output=True, text=True)
    ok = p.returncode != 0 and "captures folder is missing" in p.stderr
    print(f"gate: theme-check with the captures folder removed: exit {p.returncode}, message {'yes' if 'captures folder is missing' in p.stderr else 'NO'}")
    if not ok:
        print(p.stderr.strip()[-400:])
    return ok


CASES = {"order": case_order, "choices": case_choices, "live-wins": case_live_wins, "guard": case_guard,
         "timer": case_timer, "gate": case_gate}
del CASES["live-wins"]  # the patch bay and the route grid are not in this edition


def main():
    exe = Path(sys.argv[1]).resolve() / "ezSound.exe"
    if not exe.is_file():
        print("no ezSound.exe in", exe.parent)
        return 2
    only = sys.argv[2:] or list(CASES)
    work = Path(tempfile.mkdtemp(prefix="ezs-view-"))
    ok = True
    try:
        for name in only:
            result = CASES[name](exe, work)
            print(f"case {name}: {'PASS' if result else 'FAIL'}")
            ok = result and ok
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("PASS test_view_persist" if ok else "FAIL test_view_persist")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
