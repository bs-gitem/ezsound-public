"""Public: the old control inbox does nothing. A command file placed there is not read, changed, deleted or answered.

Starts the normal EZ Sound window on an isolated Windows desktop with its own data and inbox folders. Close any running
EZ Sound first: a second copy exits at once, and that is a FAIL here, not a pass.
usage: test_control_inbox.py EZSOUND_EXE WORK_FOLDER
"""
import ctypes as C
import json
import os
import subprocess
import sys
import time
import uuid
from pathlib import Path

WAIT_SECONDS = 8  # the old inbox was polled by the window timer, several times a second


def request(mailbox, action, value):
    """A valid, fresh request that needs no approval, so an active inbox would take it at once."""
    key = uuid.uuid4().hex
    body = {"action": action, "value": value, "approved": False, "nonce": key, "issued_at_ms": int(time.time() * 1000)}
    path = mailbox / f"{key}.request.json"
    path.write_text(json.dumps(body), encoding="utf-8")
    return path


def state(mailbox):
    return {p.name: (p.stat().st_size, p.stat().st_mtime_ns, p.read_bytes()) for p in mailbox.iterdir()}


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: test_control_inbox.py EZSOUND_EXE WORK_FOLDER")
    import panel_window as panel  # Windows only: the isolated-desktop helpers
    exe = Path(sys.argv[1]).resolve()
    work = Path(sys.argv[2]).resolve()
    mailbox, data = work / "mailbox", work / "data"
    mailbox.mkdir(parents=True)
    data.mkdir()
    os.environ["EZSOUND_DATA_DIR"] = str(data)
    os.environ["EZ_DSP_CONTROL_DIR"] = str(mailbox)
    # "preview" would write a reply and "quit" would close the app.
    request(mailbox, "preview", "demo")
    request(mailbox, "quit", None)
    before = state(mailbox)
    name = "EZInboxQA" + uuid.uuid4().hex
    desktop = panel.create(name, None, None, 0, 0x1ff, None)
    assert desktop, C.get_last_error()
    process = panel.Process()
    try:
        startup = panel.Startup()
        startup.cb = C.sizeof(startup)
        startup.desktop = name
        command = C.create_unicode_buffer(subprocess.list2cmdline([str(exe)]))
        assert panel.launch(str(exe), command, None, None, False, 0, None, str(exe.parent),
                            C.byref(startup), C.byref(process)), C.get_last_error()
        assert panel.wait(process.process, WAIT_SECONDS * 1000) != 0, \
            "FAIL: EZ Sound exited (another copy is running, or it obeyed quit)"
        assert state(mailbox) == before, "FAIL: the inbox changed: %r" % sorted(state(mailbox))
    finally:
        if process.process:
            if panel.wait(process.process, 0) != 0:
                panel.end(process.process, 1)
                panel.wait(process.process, 2000)
            panel.close(process.thread)
            panel.close(process.process)
        panel.close_desktop(desktop)
    print(f"PASS control inbox ignored: {len(before)} command files untouched for {WAIT_SECONDS} s, no reply")


if __name__ == "__main__":
    main()
