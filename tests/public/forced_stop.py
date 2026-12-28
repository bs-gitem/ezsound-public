"""Record one app's Windows level and mute around two forced stops of EZ Sound.

The saved channel file is removed before each later start, so only the session journal can know the old values.
Expected (the EXPECTED table): 0.5 and muted until the button is pressed, the button says unmute, and the close
gives 0.73, not muted.

Run on a dedicated Windows test machine with the interactive desktop, with no other EZ Sound open:

    py -3.12 -B tests/public/forced_stop.py <package folder> <new evidence folder>
        --test-machine --player <ez-silent-player.exe>

The script writes forced-stop.json and prints one line per record. After the last step it prints PASS or FAIL
for each expected record. Exit code 0 means every step ran and every record passed.
"""
import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import sys
import time

# step, level, muted, button text (None: not read)
EXPECTED = (
    ("player started", .73, False, None),
    ("set to 50% and muted", .5, True, None),
    ("EZ Sound ended by force, first time", .5, True, None),
    ("5 s after the start that follows the first forced stop", .5, True, "Music unmute"),
    ("EZ Sound ended by force, second time", .5, True, None),
    ("5 s after the start that follows the second forced stop", .5, True, "Music unmute"),
    ("mute button pressed once", .5, False, "Music mute"),
    ("closed normally", .73, False, None),
)


def judge(records):
    """(passed, line) for each expected record. Needs no Windows. Text matches as MixerUI.find() matches names."""
    results = []
    for index, (step, level, muted, button) in enumerate(EXPECTED):
        record = records[index] if index < len(records) else {}
        sessions = record.get("sessions", [])
        passed = (record.get("step") == step and bool(sessions)
                  and all(abs(s["level"] - level) <= .005 + 1e-7 and s["muted"] == muted for s in sessions)
                  and (button is None or (record.get("button") or "").casefold() == button.casefold()))
        results.append((passed, step if passed else
                        f"{step}: expected level={level} muted={muted} button={button}, got {record or 'no record'}"))
    extra = len(records) - len(EXPECTED)
    if extra > 0:
        results.append((False, f"{extra} record(s) more than expected"))
    return results


def forced_stop(case, evidence):
    from run_public import Target, check_audio

    audio = case.audio()
    endpoint = (audio.default(),)
    name = case.new_player()
    target = Target(case.play(name, endpoint, gain=.73), endpoint)
    check_audio(audio, time.monotonic() + 10, "Silent fixture did not start at 73%",
                lambda rows: target.has(rows, .73, False))
    records = []

    def button():
        case.ui.show_mix()
        control = case.ui.control(("public-music-mute", "Music mute"), "Button", "CheckBox")
        return control.element_info.element.CurrentHelpText

    def record(step, wait=2, read_button=False):
        time.sleep(wait)
        states = [session.state for session in target.find(list(audio.sessions()))]
        records.append({"step": step, "sessions": [{"level": round(level, 3), "muted": muted}
                                                   for level, muted in states]})
        if read_button:
            records[-1]["button"] = button()
            print(f"{step}: button {records[-1]['button']}", flush=True)
        # Written after every step, so a later failure keeps the earlier facts.
        (evidence / "forced-stop.json").write_text(json.dumps(records, indent=2), encoding="utf-8")
        print(f"{step}: " + (", ".join(f"level={level:.3f} muted={muted}" for level, muted in states)
                             or "no active session"), flush=True)

    record("player started", wait=0)
    case.launch()
    case.connect()
    case.ui.assign_apps([name.name])
    case.ui.level_action(50)()
    case.ui.mute_action()()
    record("set to 50% and muted")
    for stop in ("first", "second"):
        case.force_stop()
        record(f"EZ Sound ended by force, {stop} time")
        (case.data / "channel-state.json").unlink(missing_ok=True)
        case.launch()
        case.connect()
        record(f"5 s after the start that follows the {stop} forced stop", wait=5, read_button=True)
    case.ui.mute_action()()
    record("mute button pressed once", read_button=True)
    case.close()
    record("closed normally")
    return records


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("package", type=Path, help="Unzipped Public folder containing ezSound.exe")
    parser.add_argument("evidence", type=Path, help="New folder for the records and scratch data")
    parser.add_argument("--test-machine", action="store_true", help="Permit changes to live app volumes")
    parser.add_argument("--player", type=Path, required=True, help="Compiled silent_player.exe")
    args = parser.parse_args()
    if not args.test_machine:
        parser.error("--test-machine is required. Use a dedicated Windows test machine.")
    if sys.platform != "win32":
        parser.error("This script requires Windows.")
    args.package, args.evidence, args.player = (p.resolve() for p in (args.package, args.evidence, args.player))
    if not (args.package / "ezSound.exe").is_file():
        parser.error("package must contain ezSound.exe")
    args.evidence.mkdir(parents=True)
    work = args.evidence / "work"
    work.mkdir()
    from run_public import Case

    with ExitStack() as stack:
        records = forced_stop(Case(args, work, stack), args.evidence)
    results = judge(records)
    for passed, line in results:
        print(f"{'PASS' if passed else 'FAIL'} {line}", flush=True)
    return 0 if all(passed for passed, _ in results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
