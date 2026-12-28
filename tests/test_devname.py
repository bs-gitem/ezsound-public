"""Check that renaming the device in Device Settings reaches the rail button and the device card title.

Usage: python test_devname.py <folder with ezSound.exe>
The check is Console::checkDeviceName(), run inside `--mixer rack-check`. It types a new name into the
Device Name editor (the same path as the user) and reads the rail label and the card title.
Exit 0 = the pass line was printed and rack-check exited 0. Uses a temp data folder; real settings are never touched.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

MARKER = "PASS rack-check: device name reaches the rail and the device card title"


def main():
    exe = Path(sys.argv[1]).resolve() / "ezSound.exe"
    with tempfile.TemporaryDirectory() as data:
        env = dict(os.environ, EZSOUND_DATA_DIR=str(Path(data).resolve()))
        p = subprocess.run([str(exe), "--mixer", "rack-check"], env=env, timeout=120, capture_output=True, text=True)
    found = MARKER in p.stdout
    print(f"rack-check exit {p.returncode}, device-name marker {'yes' if found else 'NO'}")
    if p.returncode != 0 or not found:
        print(p.stdout.strip()[-400:])
        print(p.stderr.strip()[-400:])
        return 1
    print("PASS test_devname")
    return 0


if __name__ == "__main__":
    sys.exit(main())
