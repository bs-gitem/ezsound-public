"""EZS-010 acceptance: `--minimized` starts with no restored window, and the Run value is the quoted path + --minimized.

Safe by design. The window opens on a private Windows desktop (same trick as panel_window.py) and uses
`--isolated-panel-window --minimized`, so no audio recovery runs and no shared lock is taken. The registry check
uses only HKCU\\Software\\EZSoundTest and removes it. The real Run key is never opened.
Usage: python tests\\minimized_window.py <ezSound.exe>
"""
import ctypes as C
import ctypes.wintypes as W
import os
import subprocess
import sys
import tempfile
import time
import uuid
import winreg
from pathlib import Path

u = C.WinDLL("user32", use_last_error=True)
k = C.WinDLL("kernel32", use_last_error=True)


class Startup(C.Structure):
    _fields_ = [("cb", W.DWORD), ("reserved", W.LPWSTR), ("desktop", W.LPWSTR), ("title", W.LPWSTR)] + \
        [(n, W.DWORD) for n in ("x", "y", "cx", "cy", "cols", "rows", "fill", "flags")] + \
        [("show", W.WORD), ("count", W.WORD), ("reserved2", C.c_void_p)] + [(n, W.HANDLE) for n in ("stdin", "stdout", "stderr")]


class Process(C.Structure):
    _fields_ = [("process", W.HANDLE), ("thread", W.HANDLE), ("pid", W.DWORD), ("tid", W.DWORD)]


def sig(fn, ret, *args):
    fn.restype = ret
    fn.argtypes = args
    return fn


create = sig(u.CreateDesktopW, W.HANDLE, W.LPCWSTR, C.c_void_p, C.c_void_p, W.DWORD, W.DWORD, C.c_void_p)
close_desktop = sig(u.CloseDesktop, W.BOOL, W.HANDLE)
close = sig(k.CloseHandle, W.BOOL, W.HANDLE)
launch = sig(k.CreateProcessW, W.BOOL, W.LPCWSTR, W.LPWSTR, C.c_void_p, C.c_void_p, W.BOOL, W.DWORD, C.c_void_p,
             W.LPCWSTR, C.POINTER(Startup), C.POINTER(Process))
callback = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
enum = sig(u.EnumDesktopWindows, W.BOOL, W.HANDLE, callback, W.LPARAM)
pid_of = sig(u.GetWindowThreadProcessId, W.DWORD, W.HWND, C.POINTER(W.DWORD))
title_of = sig(u.GetWindowTextW, C.c_int, W.HWND, W.LPWSTR, C.c_int)
visible = sig(u.IsWindowVisible, W.BOOL, W.HWND)
iconic = sig(u.IsIconic, W.BOOL, W.HWND)
owner_of = sig(u.GetWindow, W.HWND, W.HWND, W.UINT)
post = sig(u.PostMessageW, W.BOOL, W.HWND, W.UINT, W.WPARAM, W.LPARAM)
wait = sig(k.WaitForSingleObject, W.DWORD, W.HANDLE, W.DWORD)
end = sig(k.TerminateProcess, W.BOOL, W.HANDLE, W.UINT)
exitcode = sig(k.GetExitCodeProcess, W.BOOL, W.HANDLE, C.POINTER(W.DWORD))


def window_states(exe, args, settle):
    """Start the app on a private desktop; return [(title, visible, iconic)] for its top-level windows after `settle` seconds."""
    name = "EZMinQA" + uuid.uuid4().hex
    desktop = create(name, None, None, 0, 0x1ff, None)
    assert desktop, C.get_last_error()
    p = Process()
    try:
        si = Startup()
        si.cb = C.sizeof(si)
        si.desktop = name
        line = subprocess.list2cmdline([str(exe), *args])
        assert launch(str(exe), C.create_unicode_buffer(line), None, None, False, 0, None, str(exe.parent), C.byref(si), C.byref(p)), C.get_last_error()
        found = []

        @callback
        def inspect(hwnd, _):
            pid = W.DWORD()
            pid_of(hwnd, C.byref(pid))
            # Windows injects 0-area helper windows (class "UAC Input Indicator" and
            # "UAC_InputIndicatorOverlayWnd") into every GUI process. They are visible
            # but cannot be seen, so a visible window with no area is skipped.
            rect = W.RECT()
            u.GetWindowRect(hwnd, C.byref(rect))
            has_area = rect.right > rect.left and rect.bottom > rect.top
            if pid.value == p.pid and not owner_of(hwnd, 4) and (has_area or not visible(hwnd)):   # GW_OWNER
                buf = C.create_unicode_buffer(256)
                title_of(hwnd, buf, 256)
                found.append((buf.value, bool(visible(hwnd)), bool(iconic(hwnd)), hwnd))
            return True

        deadline = time.monotonic() + 12
        while time.monotonic() < deadline and not any(t == "EZ Sound" for t, *_ in found):
            found.clear()
            enum(desktop, inspect, 0)
            time.sleep(.05)
        assert any(t == "EZ Sound" for t, *_ in found), "the EZ Sound window never appeared"
        time.sleep(settle)   # the minimize runs on the first message-loop turn
        found.clear()
        enum(desktop, inspect, 0)
        states = list(found)
        main = [h for t, _, _, h in states if t == "EZ Sound"][0]
        post(main, 0x10, 0, 0)   # WM_CLOSE. A minimized window still closes.
        assert wait(p.process, 8000) == 0, "the app did not close"
        code = W.DWORD()
        exitcode(p.process, C.byref(code))
        assert code.value == 0, code.value
        return [(t, v, i) for t, v, i, _ in states]
    finally:
        if p.process:
            if wait(p.process, 0) != 0:
                end(p.process, 1)
                wait(p.process, 2000)
            close(p.thread)
            close(p.process)
        close_desktop(desktop)


RUN_KEY = r"Software\Microsoft\Windows\CurrentVersion\Run"


def real_run_values():
    """Every name and value of the real Run key. Read only: the checks below must leave it unchanged."""
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_KEY) as key:
        out, i = {}, 0
        while True:
            try:
                name, value, kind = winreg.EnumValue(key, i)
            except OSError:
                return out
            out[name] = (value, kind)
            i += 1


def startup_toggle(exe):
    """The Start with Windows checkbox is OFF on a fresh key; its click writes and removes the value (test key only)."""
    name = f"ezs010-{os.getpid()}"
    test_key = rf"Software\EZSoundTest\{name}"
    before = real_run_values()
    try:
        # This command uses Console with audio discovery disabled. Enable its
        # checkbox only for the one invocation that supplies a private Run key.
        env = dict(os.environ, EZ_SOUND_STARTUP_KEY_TEST=name, EZSOUND_STRICT_OFFLINE="0")
        ran = subprocess.run([str(exe), "--mixer", "startup-toggle-check"], capture_output=True, timeout=60, env=env)
        out = ran.stdout.decode("utf-8", "replace")
        assert ran.returncode == 0, (ran.returncode, out, ran.stderr.decode("utf-8", "replace"))
        assert f'value="{exe}" --minimized'.lower() in out.lower(), ("stored text", out)
        print("PASS startup-toggle-check: checkbox OFF by default; ON writes", f'"{exe}" --minimized', "to the test key; OFF removes it")
        assert "PASS startup-toggle-check" in out, out
        # EZS-043 positive control: the check clicks with JUCE triggerClick(). With the handler disconnected it must FAIL.
        mutant = subprocess.run([str(exe), "--mixer", "startup-toggle-check"], capture_output=True, timeout=60,
                                env=dict(env, EZ_SOUND_STARTUP_MUTANT="1"))
        assert mutant.returncode == 2 and b"click ON stores the quoted exe path" in mutant.stderr, ("mutant must fail", mutant)
        print("PASS startup-toggle-check positive control: a disconnected click handler fails the check")
        missing_data = dict(env)
        missing_data.pop("EZSOUND_DATA_DIR")
        refused_data = subprocess.run([str(exe), "--mixer", "startup-toggle-check"], capture_output=True, timeout=60,
                                      env=missing_data)
        assert refused_data.returncode == 2 and b"EZSOUND_DATA_DIR must be an absolute path" in refused_data.stderr, refused_data
        print("PASS startup-toggle-check refuses a missing test data folder")
        # Without the test variable the check must refuse, so it can never reach the real key.
        refuse = subprocess.run([str(exe), "--mixer", "startup-toggle-check"], capture_output=True, timeout=60,
                                env={k: v for k, v in os.environ.items() if k != "EZ_SOUND_STARTUP_KEY_TEST"})
        assert refuse.returncode == 2, refuse
        print("PASS startup-toggle-check refuses to run without EZ_SOUND_STARTUP_KEY_TEST")
    finally:
        for sub in (test_key,):
            try:
                winreg.DeleteKey(winreg.HKEY_CURRENT_USER, sub)
            except OSError:
                pass
        try:
            winreg.DeleteKey(winreg.HKEY_CURRENT_USER, r"Software\EZSoundTest")   # fails on purpose when another test key lives there
        except OSError:
            pass
    assert real_run_values() == before, "the real Run key changed"
    print("PASS real Run key unchanged")


def main(exe):
    exe = exe.resolve()
    # Positive control: without --minimized the checker must see a restored, visible window.
    normal = window_states(exe, ["--isolated-panel-window"], 1.5)
    assert any(t == "EZ Sound" and v and not i for t, v, i in normal), ("control: expected a restored window", normal)
    print("PASS control: a normal start shows a restored window", normal)
    mini = window_states(exe, ["--isolated-panel-window", "--minimized"], 1.5)
    assert mini and all(i or not v for _, v, i in mini), ("a window is restored on screen", mini)
    assert any(t == "EZ Sound" and i for t, _, i in mini), ("the EZ Sound window is not minimized", mini)
    print("PASS --minimized: no restored window, EZ Sound is minimized", mini)

    # The Run value. The exe writes its own real path to the test key and leaves it. We read it, then remove it.
    path = r"Software\EZSoundTest\StartupCheck"
    ran = subprocess.run([str(exe), "--startup-check", "keep"], capture_output=True, timeout=25)
    assert ran.returncode == 0, ran
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, path) as key:
            value, kind = winreg.QueryValueEx(key, "EZ Sound")
        assert kind == winreg.REG_SZ and value == f'"{exe}" --minimized', (value, kind)
        print("PASS test key holds:", value)
    finally:
        for sub in (path, r"Software\EZSoundTest"):
            try:
                winreg.DeleteKey(winreg.HKEY_CURRENT_USER, sub)
            except OSError:
                pass
    try:
        winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\EZSoundTest")
        raise AssertionError("the test key was not removed")
    except FileNotFoundError:
        print("PASS test key removed")
    own = subprocess.run([str(exe), "--startup-check"], capture_output=True, timeout=25)
    assert own.returncode == 0, own
    print("PASS --startup-check (write, read back, exact length, remove) exit 0")
    startup_toggle(exe)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ezs-minimized-") as data:
        os.environ["EZSOUND_DATA_DIR"] = str(Path(data).resolve())
        main(Path(sys.argv[1]))
