"""An unknown Public command says what to do next, and that step is real.

usage: test_unknown_command.py [ezSound.exe]
Without the exe the check reads the sources. With it, the built program is also asked.
"""
import json
import pathlib
import re
import subprocess
import sys

SOURCE = pathlib.Path(__file__).resolve().parent.parent / "engine" / "fxsound" / "Source"
STEP = "run ezSound.exe with nothing after it"


def public_text(source):
    """The text the Public branch of mixerCommand returns for an unknown operation."""
    found = re.search(r'(?:#else\s+)?else result=failure\("mixer",\s*"([^"]*)"\);\s+(?:#endif\s+)?put\(result,"build_id"', source)
    return found.group(1) if found else ""


def main():
    failures = []
    text = public_text((SOURCE / "BJMixer.cpp").read_text(encoding="utf-8"))
    if STEP not in text:
        failures.append(f"Public unknown-command text does not name the next step: {text!r}")
    # The named step: in Public, no arguments opens the mixer window.
    if not re.search(r"(?:#else\s+)?if \(args\.isEmpty\(\)\) return minimized \? openWindowMinimized\(true\) : ez::openWindow\(true, true\);",
                     (SOURCE / "Main.cpp").read_text(encoding="utf-8")):
        failures.append("Main.cpp no longer opens the Public mixer for a start with no arguments")
    if len(sys.argv) > 1:
        ran = subprocess.run([sys.argv[1], "--mixer", "no-such-command"], capture_output=True, text=True, timeout=30)
        reply = json.loads(ran.stdout or "{}")
        if ran.returncode != 2 or STEP not in str(reply.get("error")):
            failures.append(f"exe: exit {ran.returncode}, reply {ran.stdout.strip()!r}")
    for failure in failures:
        print("FAIL:", failure)
    print("FAIL" if failures else "PASS", "unknown command text")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
