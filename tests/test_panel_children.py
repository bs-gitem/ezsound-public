"""Offline test for Windows parent PID reuse."""
from unittest.mock import patch
import panel_window as panel


def test_children_reject_reused_parent_pid():
    entries = iter([(42, 101, "old-orphan.exe"), (42, 102, "real-child.exe"),
                    (42, 103, "same-time.exe"), (41, 104, "unrelated.exe")])
    times = {42: 500, 101: 400, 102: 600, 103: 500}

    def next_entry(snapshot, entry):
        row = next(entries, None)
        if row is None:
            return False
        entry._obj.parent, entry._obj.pid, entry._obj.exe = row
        return True

    def process_times(handle, created, *_):
        created._obj.dwLowDateTime = times[handle]
        return True

    functions = {
        "CreateToolhelp32Snapshot": lambda *_: 17,
        "Process32FirstW": next_entry,
        "Process32NextW": next_entry,
        "OpenProcess": lambda access, inherit, pid: pid,
        "GetProcessTimes": process_times,
    }
    with patch.object(panel, "sig", side_effect=lambda fn, *_: functions[fn.__name__]), patch.object(panel, "close"):
        assert panel.children(42) == ["real-child.exe"], "an older orphan or equal creation time matched"


if __name__ == "__main__":
    test_children_reject_reused_parent_pid()
    print("PASS children reject stale and equal-time child records for a reused PID")
