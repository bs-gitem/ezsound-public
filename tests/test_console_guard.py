r"""EZS-046: every --mixer check that builds ez::Console refuses to run without an absolute EZSOUND_DATA_DIR.

Usage: python test_console_guard.py <folder with ezSound.exe> [--modes a,b,c]
The mode list comes from the exe itself (`--mixer console-check-modes`, one list in src\DataFolder.h). For each mode and for
both a missing and a relative EZSOUND_DATA_DIR the run must exit 2 and print the refusal on stderr. The real
%APPDATA%\EZ Sound fxsound.log and settings file (read-only stat) must not change.
Static check: every mode that Main.cpp builds an ez::Console for must be in that list, so a new mode cannot skip the gate.
--modes runs only the named modes (positive control: an exe without the gate must FAIL for a gated-by-list mode).
"""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_view_persist import real_engine_folder, real_folder_stamp  # the same read-only watcher as the view-persist guard

MAIN_CPP = Path(__file__).resolve().parent.parent / "engine" / "fxsound" / "Source" / "Main.cpp"
# Modes that mention a Console only through a static call or carry their own guard (checked by reading Main.cpp).
OWN_GUARD = {"ezs041-check", "label-check"}


def list_modes(exe):
    proc = subprocess.run([str(exe), "--mixer", "console-check-modes"], timeout=30, capture_output=True, text=True)
    modes = proc.stdout.split()
    return modes if proc.returncode == 0 else []


def console_modes_in_source():
    """Modes whose dispatch block in Main.cpp builds a Console instance (`ez::Console name`)."""
    found = set()
    lines = MAIN_CPP.read_text(encoding="utf-8", errors="replace").splitlines()
    for i, line in enumerate(lines):
        names = [n for n in re.findall(r'args\[0\]\s*==\s*"([^"]+)"', line) if not n.startswith("-")]
        if not names:
            continue
        block = []
        for nxt in lines[i + 1:i + 40]:
            if re.match(r"\s*if\s*\(\s*args", nxt):
                break
            block.append(nxt)
        if re.search(r"ez::Console\s+\w+", "\n".join([line] + block)):
            found.update(names)
    return found


def check_static(modes):
    if not MAIN_CPP.is_file():
        print(f"FAIL static: {MAIN_CPP} not found")
        return False
    missing = sorted(console_modes_in_source() - set(modes) - OWN_GUARD)
    for mode in missing:
        print(f"FAIL static: Main.cpp builds an ez::Console for '{mode}' but it is not in consoleCheckModes()")
    print(f"static: {len(modes)} gated modes, Main.cpp Console modes all listed: {'PASS' if not missing else 'FAIL'}")
    return not missing


def check_modes(exe, modes, work):
    real = real_engine_folder()
    if not real:
        print("FAIL could not find the real data folder to watch")
        return False
    before = real_folder_stamp(real)
    ok = True
    for mode in modes:
        for label, redirect in (("missing", None), ("relative", "relative-data-folder")):
            env = dict(os.environ)
            env.pop("EZSOUND_VIEW_PERSIST", None)
            env.pop("EZSOUND_DATA_DIR", None)
            if redirect:
                env["EZSOUND_DATA_DIR"] = redirect
            proc = subprocess.run([str(exe), "--mixer", mode], env=env, cwd=work, timeout=30, capture_output=True, text=True)
            refused = proc.returncode == 2 and f"FAIL {mode}: EZSOUND_DATA_DIR must be an absolute path" in proc.stderr
            print(f"console-guard {mode}, {label} redirect: {'PASS' if refused else f'FAIL (exit {proc.returncode})'}")
            ok = refused and ok
    after = real_folder_stamp(real)
    for name in before:
        if before[name] != after[name]:
            print(f"FAIL the refused runs changed the real {name}: {before[name]} -> {after[name]}")
            ok = False
    if ok:
        print(f"real folder {real} unchanged (fxsound.log and EZ Sound.settings size and time)")
    return ok


def main():
    exe = Path(sys.argv[1]).resolve() / "ezSound.exe"
    if not exe.is_file():
        print("no ezSound.exe in", exe.parent)
        return 2
    only = sys.argv[sys.argv.index("--modes") + 1].split(",") if "--modes" in sys.argv else None
    modes = only or list_modes(exe)
    if not modes:
        print("FAIL the exe lists no console-check modes (--mixer console-check-modes)")
        return 1
    with tempfile.TemporaryDirectory(prefix="ezs-guard-") as work:
        ok = check_modes(exe, modes, work)
    ok = (only is not None or check_static(modes)) and ok
    print("PASS test_console_guard" if ok else "FAIL test_console_guard")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
