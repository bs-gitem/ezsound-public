"""Prove the comparison of tests/public/forced_stop.py on recorded rows. Starts no EZ Sound; needs no Windows."""
import copy
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent / "public"))

from forced_stop import judge


def row(step, level, muted, button=None):
    record = {"step": step, "sessions": [{"level": level, "muted": muted}]}
    if button:
        record["button"] = button
    return record


GOOD = [
    row("player started", .73, False),
    row("set to 50% and muted", .5, True),
    row("EZ Sound ended by force, first time", .5, True),
    row("5 s after the start that follows the first forced stop", .5, True, "Music unmute"),
    row("EZ Sound ended by force, second time", .5, True),
    row("5 s after the start that follows the second forced stop", .5, True, "Music Unmute"),
    row("mute button pressed once", .5, False, "Music mute"),
    row("closed normally", .73, False),
]


def passes(records):
    return all(ok for ok, _ in judge(records))


def changed(index, key, value):
    records = copy.deepcopy(GOOD)
    records[index]["sessions"][0][key] = value
    return records


def main():
    no_session = copy.deepcopy(GOOD)
    no_session[-1]["sessions"] = []
    no_button = copy.deepcopy(GOOD)
    del no_button[3]["button"]
    wrong_button = copy.deepcopy(GOOD)
    wrong_button[3]["button"] = "Music mute"
    cases = [
        ("the good table passes", passes(GOOD)),
        ("a level within 0.005 passes", passes(changed(-1, "level", .734))),
        ("0.5 after the close fails", not passes(changed(-1, "level", .5))),
        ("a wrong mute fails", not passes(changed(1, "muted", False))),
        ("an empty record list fails", not passes([])),
        ("a missing last record fails", not passes(GOOD[:-1])),
        ("no active session fails", not passes(no_session)),
        ("a missing button text fails", not passes(no_button)),
        ("a wrong button text fails", not passes(wrong_button)),
    ]
    failed = [name for name, ok in cases if not ok]
    for name in failed:
        print(f"FAIL {name}")
    print(f"{'FAIL' if failed else 'PASS'} forced stop comparison: {len(failed)} failure(s)")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
