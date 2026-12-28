"""Read live relay process IDs for routing tests.
One helper for the tests. Run-FullSuite.ps1 has the same search (Get-RelayPids). The relay is never touched here: read-only.
Use:  python relay_guard.py            -> prints one PID per line
      from relay_guard import relay_pids, assert_relay_unchanged"""
import os, subprocess

PATTERN = "--mixer listen-personal"
_PS = ("Get-CimInstance Win32_Process -ErrorAction Stop | Where-Object { $_.CommandLine -like '*" + PATTERN + "*' "
       "-and $_.ProcessId -ne $PID -and $_.Name -notmatch '^(powershell|pwsh|cmd|conhost|bash|sh|node|claude)[.]exe$' } "
       "| ForEach-Object { $_.ProcessId }")


def relay_pids():
    """Sorted PIDs of every process whose command line holds `--mixer listen-personal` (not this process)."""
    out = subprocess.run(["powershell", "-NoProfile", "-Command", _PS], check=True, capture_output=True, text=True, timeout=15).stdout
    return sorted(int(x) for x in out.split() if x.isdigit() and int(x) != os.getpid())


def assert_relay_unchanged(before, label=""):
    """Fail loudly if a relay PID seen before is gone now."""
    gone = sorted(set(before) - set(relay_pids()))
    assert not gone, f"RELAY GUARD FAIL {label}: live relay PID(s) {gone} are gone"


if __name__ == "__main__":
    for pid in relay_pids():
        print(pid)
