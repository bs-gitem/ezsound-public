"""Run EZ Sound Public acceptance checks on an isolated Windows test machine."""
import argparse
from contextlib import ExitStack
import csv
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import traceback
import uuid
from zipfile import ZipFile

TESTS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TESTS))

from test_mixer import run_exe


class Skip(Exception):
    pass


class UnsafeOutput(Exception):
    pass


def require(condition, reason):
    if not condition:
        raise AssertionError(reason)


class Case:
    def __init__(self, args, work, stack, exe=None):
        self.args, self.work, self.stack = args, work, stack
        self.exe = args.package / "ezSound.exe" if exe is None else exe
        self.data = work / "data"
        self.data.mkdir(parents=True)
        temp = work / "tmp"
        temp.mkdir()
        # Match the existing review runner's profile/temp isolation.
        self.env = {**os.environ, "EZSOUND_DATA_DIR": str(self.data),
                    "APPDATA": str(work / "roaming"), "LOCALAPPDATA": str(work / "local"),
                    "TEMP": str(temp), "TMP": str(temp), "EZ_DSP_CONTROL_DIR": str(work / "mailbox")}
        for name in ("APPDATA", "LOCALAPPDATA", "EZ_DSP_CONTROL_DIR"):
            Path(self.env[name]).mkdir()
        self.proc = None
        self.ui = None
        # The first-start guide opens once for a new profile. connect() presses Skip as a user does.
        self.new_profile = True

    def audio(self):
        from windows_fixtures import Audio
        return Audio()

    def launch(self):
        require(self.proc is None, "The previous EZ Sound process is still open")
        output = self.stack.enter_context((self.work / "app.log").open("ab"))
        proc = subprocess.Popen([self.exe], cwd=self.exe.parent, env=self.env,
                                stdout=output, stderr=subprocess.STDOUT)
        self.proc = proc
        self.stack.callback(self.cleanup_app, proc)

    def connect(self, skip_guide=True):
        from windows_fixtures import MixerUI
        self.ui = MixerUI(self.proc.pid)
        if skip_guide and self.new_profile:
            self.ui.skip_guide()
        self.new_profile = False

    @staticmethod
    def cleanup_app(proc):
        if proc.poll() is None:
            try:
                from windows_fixtures import MixerUI
                MixerUI(proc.pid).close()
                proc.wait(timeout=8)
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=5)

    def close(self):
        if self.ui is None:
            self.connect()
        self.ui.close()
        require(self.proc.wait(timeout=10) == 0, "EZ Sound did not exit cleanly")
        self.proc, self.ui = None, None

    def force_stop(self):
        require(self.proc is not None and self.proc.poll() is None, "EZ Sound is not running")
        self.proc.kill()
        self.proc.wait(timeout=10)
        self.proc, self.ui = None, None

    def new_player(self):
        require(self.args.player is not None and self.args.player.is_file(), "Missing --player fixture executable")
        path = self.work / f"ez-qa-{uuid.uuid4().hex}.exe"
        shutil.copyfile(self.args.player, path)
        return path

    def play(self, path, endpoints=("default",), count=1, gain="fresh", muted=False):
        log = self.stack.enter_context((path.with_suffix(".log")).open("ab"))
        proc = subprocess.Popen([path, str(count), str(gain), str(int(muted)), *endpoints],
                                stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT,
                                cwd=self.work, env=self.env, creationflags=subprocess.CREATE_NO_WINDOW)
        self.stack.callback(self.stop_player, proc)
        return proc

    @staticmethod
    def stop_player(proc):
        if not proc.stdin.closed:
            proc.stdin.close()
        try:
            proc.wait(timeout=4)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=5)
        require(proc.returncode == 0, "Silent player failed; see the player log")



class Target:
    """Expected live sessions for one executable instance on each requested endpoint."""

    def __init__(self, process, endpoints, count=1):
        self.process, self.endpoints, self.count = process, tuple(endpoints), count

    def find(self, snapshot):
        sessions = [session for session in snapshot if session.pid == self.process.pid and session.active]
        if len(sessions) != self.count * len(self.endpoints):
            return []
        if any(sum(s.endpoint == endpoint for s in sessions) != self.count for endpoint in self.endpoints):
            return []
        return sessions

    def has(self, snapshot, gain=None, muted=None, tolerance=.001):
        sessions = self.find(snapshot)
        return bool(sessions) and all(same_state(session.state, gain, muted, tolerance) for session in sessions)


def same_state(state, gain, muted, tolerance=.001):
    level, mute = state
    return (gain is None or abs(level - gain) <= tolerance + 1e-7) and (muted is None or mute == muted)


def check_audio(audio, deadline, reason, *conditions):
    from windows_fixtures import until

    def read():
        snapshot = list(audio.sessions())
        return all(condition(snapshot) for condition in conditions)

    until(read, deadline, reason)


def music_group(case, audio, endpoints, two_apps=False, count=1):
    names = [case.new_player() for _ in range(2 if two_apps else 1)]
    targets = [Target(case.play(name, endpoints, count=count, gain=.73), endpoints, count) for name in names]
    check_audio(audio, time.monotonic() + 10, "Silent Music fixtures did not start",
                *(lambda rows, target=t: target.has(rows, .73, False) for t in targets))
    return names, targets


def mix_fifty(case, audio, targets, reason, *others):
    move = case.ui.level_action(50)
    deadline = time.monotonic() + 2
    move()
    check_audio(audio, deadline, reason,
                *(lambda rows, target=t: target.has(rows, .5, False, .01) for t in targets),
                *others)
    return deadline


def at_01(case, reason="Music sessions did not reach 50% within 2 s"):
    audio = case.audio()
    outputs = audio.outputs()
    require(outputs, "No active playback output")
    names, targets = music_group(case, audio, outputs, two_apps=True, count=2)
    outsider = Target(case.play(case.new_player(), outputs, gain=.33), outputs)
    check_audio(audio, time.monotonic() + 10, "Unassigned player did not start",
                lambda rows: outsider.has(rows, .33, False))
    pids = {target.process.pid for target in targets}
    before = {(s.endpoint, s.instance): s.state for s in audio.sessions() if s.pid not in pids}

    def unchanged(rows):
        require(outsider.has(rows, .33, False), "Unassigned fixture volume or mute changed")
        for session in rows:
            state = before.get((session.endpoint, session.instance))
            if state is not None:
                require(same_state(session.state, *state), "Unassigned Windows session volume or mute changed")
        return True

    case.launch()
    case.connect()
    case.ui.assign_apps([name.name for name in names])
    unchanged(list(audio.sessions()))
    deadline = mix_fifty(case, audio, targets, reason, unchanged)
    while time.monotonic() < deadline:
        time.sleep(min(.05, max(0, deadline - time.monotonic())))
        unchanged(list(audio.sessions()))
    final = list(audio.sessions())
    unchanged(final)
    require(all(target.has(final, .5, False, .01) for target in targets), reason)
    return f"Two apps, two sessions each, on {len(outputs)} output(s); other sessions unchanged"


def keep_logs(source, evidence, prefix):
    """Evidence collection reads the row folder only, so copy a trial's logs up to it."""
    for log in source.glob("*.log"):
        shutil.copyfile(log, evidence / f"{prefix}-{log.name}")


def at_02(case):
    for minimized in (False, True):
        mode = "minimized" if minimized else "visible"
        with ExitStack() as stack:
            # Registered first, so it runs last: after the app and the players have closed their logs.
            stack.callback(keep_logs, case.work / mode, case.work, mode)
            trial = Case(case.args, case.work / mode, stack)
            audio = trial.audio()
            endpoint = (audio.default(),)
            names, targets = music_group(trial, audio, endpoint, two_apps=True)
            late = trial.new_player()
            trial.launch()
            trial.connect()
            trial.ui.assign_apps([name.name for name in (*names, late)])
            mix_fifty(trial, audio, targets, "Music setup did not reach 50%")
            if minimized:
                trial.ui.minimize()
            deadline = time.monotonic() + 3
            target = Target(trial.play(late), endpoint)
            check_audio(audio, deadline, f"New Music app did not reach 50% within 3 s ({mode})",
                        lambda rows: target.has(rows, .5, False, .01))
            start = late.with_suffix(".log").read_text(encoding="utf-8").split()
            require(start == ["start", "level=1.000"], f"New Music app did not start at 100% ({mode}): {start}")
            if minimized:
                require(trial.ui.is_minimized(), "EZ Sound did not stay minimized")
            trial.close()
    return "A third app that started at 100% inherited 50% with EZ Sound visible and minimized"


def at_03(case):
    audio = case.audio()
    endpoint = (audio.default(),)
    paths = [case.new_player() for _ in range(3)]
    # Create assignments by using the UI. Leave the Music slider untouched.
    case.launch()
    case.connect()
    case.ui.assign_apps([path.name for path in paths[1:]])
    case.close()

    targets = [Target(case.play(path, gain=.3, muted=index == 2), endpoint)
               for index, path in enumerate(paths)]
    expected = [(target, index == 2) for index, target in enumerate(targets)]

    def original(rows):
        return all(target.has(rows, .3, muted) for target, muted in expected)

    check_audio(audio, time.monotonic() + 10, "30% baseline fixtures did not start", original)
    deadline = time.monotonic() + 10
    case.launch()
    while True:
        require(case.proc.poll() is None, "EZ Sound exited during the 10 s observation")
        require(original(list(audio.sessions())), "Startup without a saved level changed a session")
        if time.monotonic() >= deadline:
            break
        time.sleep(.1)

    case.connect()
    case.ui.show_mix()
    case.ui.level_action(50)()

    def saved_level(rows):
        return (targets[0].has(rows, .3, False)
                and all(target.has(rows, .5, muted, .01) for target, muted in expected[1:]))

    check_audio(audio, time.monotonic() + 2, "Music setup did not reach 50% with mutes unchanged", saved_level)
    case.close()
    for session in audio.sessions():
        if session.pid in {target.process.pid for target in targets}:
            session.volume.SetMasterVolume(.3, None)
    check_audio(audio, time.monotonic() + 2, "Could not reset the saved-level fixture to 30%", original)
    case.launch()
    check_audio(audio, time.monotonic() + 10, "Startup did not apply the saved Music level with mutes unchanged",
                saved_level)
    return "30% and original mutes held for 10 s without a saved level; saved 50% applied on restart"


def at_04(case):
    from windows_fixtures import RestoreError

    audio = case.audio()
    outputs = audio.outputs()
    if len(outputs) == 1:
        raise Skip("One active playback output; device B is required")
    original = audio.default()
    alternate = next((device for device in outputs if device != original), None)
    require(alternate, "No second active playback output")
    path = case.new_player()
    first = Target(case.play(path, gain=.73), (original,))
    check_audio(audio, time.monotonic() + 10, "Silent fixture did not start on A",
                lambda rows: first.has(rows, .73, False))
    case.launch()
    case.connect()
    case.ui.assign_apps([path.name])
    mix_fifty(case, audio, [first], "Music setup did not reach 50% on A")
    case.stop_player(first.process)
    try:
        with audio.default_on(alternate, case.work):
            deadline = time.monotonic() + 3
            second = Target(case.play(path), (alternate,))
            try:
                check_audio(audio, deadline, "Music did not reach 50% on device B within 3 s",
                            lambda rows: second.has(rows, .5, False, .01))
            finally:
                case.stop_player(second.process)
    except RestoreError as exc:
        raise UnsafeOutput(str(exc)) from exc
    return "The reopened app inherited 50% on device B; Windows default roles restored"


def at_05(case):
    audio = case.audio()
    outputs = audio.outputs()
    require(outputs, "No active playback output")
    names, targets = music_group(case, audio, outputs, two_apps=True, count=2)
    case.launch()
    case.connect()
    case.ui.assign_apps([name.name for name in names])
    mix_fifty(case, audio, targets, "Music setup did not reach 50%")
    for muted in (True, False):
        toggle = case.ui.mute_action()
        deadline = time.monotonic() + 2
        toggle()
        message = ("Mute did not reach every session within 2 s" if muted
                   else "Unmute did not restore every session at 50% within 2 s")
        check_audio(audio, deadline, message,
                    lambda rows: all(target.has(rows, None if muted else .5, muted, .01)
                                     for target in targets))
    return "Both apps muted and then unmuted at 50% on every output"


def at_06(case):
    audio = case.audio()
    endpoint = (audio.default(),)
    names = [case.new_player(), case.new_player()]
    targets = [Target(case.play(name, gain=.73), endpoint) for name in names]
    check_audio(audio, time.monotonic() + 10, "Restart fixtures did not start",
                lambda rows: all(target.has(rows, .73, False) for target in targets))

    def restored(rows, music_muted):
        return targets[0].has(rows, .5, music_muted, .01) and targets[1].has(rows, .25, False, .01)

    case.launch()
    case.connect()
    case.ui.assign_apps([names[0].name])
    case.ui.assign_apps([names[1].name], channel="Game")
    mix_fifty(case, audio, [targets[0]], "Music setup did not reach 50%")
    case.ui.level_action(25, "Game")()
    case.ui.mute_action()()
    check_audio(audio, time.monotonic() + 2, "Music and Game did not reach their saved test states",
                lambda rows: restored(rows, True))
    case.close()
    snapshot = list(audio.sessions())
    for target in targets:
        for session in target.find(snapshot):
            session.volume.SetMasterVolume(.36, None)
            session.volume.SetMute(False, None)
    check_audio(audio, time.monotonic() + 2, "Could not reset the restart fixtures",
                lambda rows: all(target.has(rows, .36, False) for target in targets))
    deadline = time.monotonic() + 3
    case.launch()
    check_audio(audio, deadline, "Restart did not restore both assignments, levels and mutes",
                lambda rows: restored(rows, True))
    case.connect()
    case.ui.show_mix()
    case.ui.mute_action()()
    check_audio(audio, time.monotonic() + 2, "Restarted Music controls did not unmute its saved assignment",
                lambda rows: restored(rows, False))
    case.ui.level_action(40, "Game")()
    check_audio(audio, time.monotonic() + 2, "Restarted Game slider did not change its saved assignment",
                lambda rows: targets[0].has(rows, .5, False, .01)
                and targets[1].has(rows, .4, False, .01))
    return "Restart restored muted Music at 50% and unmuted Game at 25% without Save"


def at_07(case):
    audio = case.audio()
    outputs = audio.outputs()
    require(outputs, "No active playback output")
    names = [case.new_player() for _ in range(3)]
    original = [(.28, False), (.67, True), (.81, False)]
    targets = [Target(case.play(name, outputs, count=2, gain=gain, muted=muted), outputs, 2)
               for name, (gain, muted) in zip(names, original)]

    def matches(rows, states):
        return all(target.has(rows, *state) for target, state in zip(targets, states))

    check_audio(audio, time.monotonic() + 10, "Original close-restore fixtures did not start",
                lambda rows: matches(rows, original))
    case.launch()
    case.connect()
    case.ui.assign_apps([names[0].name, names[2].name])
    case.ui.assign_apps([names[1].name], channel="Game")
    case.ui.level_action(50)()
    case.ui.mute_action()()
    case.ui.level_action(40, "Game")()
    case.ui.mute_action("Game")()
    check_audio(audio, time.monotonic() + 2, "Game mute was not engaged before testing unmute",
                lambda rows: targets[1].has(rows, .4, True, .01))
    case.ui.mute_action("Game")()
    check_audio(audio, time.monotonic() + 2, "Session volumes and mutes were not changed before close",
                lambda rows: all(target.has(rows, gain, muted, .01) for target, (gain, muted)
                                 in zip(targets, ((.5, True), (.4, False), (.5, True)))))
    sessions = targets[2].find(list(audio.sessions()))
    require(sessions, "Third fixture disappeared before the Windows volume override")
    for session in sessions:
        session.volume.SetMasterVolume(.43, None)
    check_audio(audio, time.monotonic() + 2, "Windows volume override did not reach the third app",
                lambda rows: targets[2].has(rows, .43, True))
    case.close()
    expected = [original[0], original[1], (.43, False)]
    check_audio(audio, time.monotonic() + 2, "Close did not restore original session volumes and mutes",
                lambda rows: matches(rows, expected))
    return "Close restored original level and mute for both apps; a third app kept its Windows volume override"


def at_08(case):
    require(case.args.package_zip is not None, "AT-08 requires --package-zip")
    stage = case.work / "unzipped"
    with ZipFile(case.args.package_zip) as archive:
        archive.extractall(stage)
    executables = list(stage.rglob("ezSound.exe"))
    require(len(executables) == 1, "Expected one EZ Sound executable in the fresh ZIP")
    with ExitStack() as stack:
        fresh = Case(case.args, case.work / "fresh-profile", stack, exe=executables[0])
        detail = at_01(fresh, "Fresh ZIP did not set every Music session to 50% within 2 s")
        fresh.close()
    return "Fresh ZIP extraction and AT-01 completed: " + detail + "; fresh Windows user and README walkthrough pending"


def at_09(case):
    """The equalizer page without and with the FxSound endpoint. Never presses Power or the install button."""
    from windows_fixtures import fxsound_endpoint, until

    present = fxsound_endpoint()
    audio = case.audio()
    names, targets = music_group(case, audio, (audio.default(),))
    case.launch()
    case.connect()
    case.ui.assign_apps([names[0].name])
    case.ui.page("public-equalizer", "Equalizer", "Sound Enhancer")
    if present:
        case.ui.control(("public-equalizer-power", "Power"), "Button", "CheckBox")
        case.ui.control(("Equalizer output",), "ComboBox")
    else:
        until(lambda: case.ui.find(("equalizer-driver-install",), ("Button", "Hyperlink")) is not None
              and any("install the fxsound driver" in text.casefold() for text in case.ui.messages()),
              time.monotonic() + 5, "Equalizer did not show the text 'Install the FxSound driver'")
    require(case.proc.poll() is None, "EZ Sound closed after opening the equalizer page")
    case.ui.show_mix()
    mix_fifty(case, audio, targets, "Music slider stopped working after opening the equalizer page")
    require(case.proc.poll() is None, "EZ Sound closed after using the Music slider")
    shown = "Power and the output list (FxSound endpoint present)" if present else \
        "'Install the FxSound driver' (no FxSound endpoint)"
    return f"The equalizer page showed {shown}; Music reached 50%"


def at_10(case):
    result = run_exe([case.exe, "--mixer", "label-check"], cwd=case.exe.parent, env=case.env,
                     encoding="utf-8", errors="replace")
    (case.work / "label-check.log").write_text(result.stdout + result.stderr, encoding="utf-8")
    case.launch()
    case.connect()
    case.ui.show_mix()
    case.ui.screenshot(case.work / "mixer.png")
    require(result.returncode == 0 and any(line.startswith("PASS label-check:") for line in result.stdout.splitlines()),
            "label-check rejected the channel icons; see label-check.log")
    return "label-check accepted the icon row; review mixer.png for the visible icons"


def at_11(case):
    from scan_names import load_allow_list, scan, self_test

    require(case.args.source_export is not None, "AT-11 requires --source-export")
    self_test(case.exe, case.work)
    allowed = load_allow_list(case.args.allow_list)
    hits = [*scan("source", case.args.source_export, allowed),
            *scan("package", case.args.package, allowed)]
    (case.work / "name-scan.json").write_text(json.dumps(hits, indent=2), encoding="utf-8")
    require(not hits, "Retired name found outside the allow-list; see name-scan.json")
    return "ASCII and UTF-16 controls detected; no unallowed name in either export"


# The controls each guide step names: (accessible name, accepted UI Automation types[, "above"]). The name only
# finds the control. The words the step quotes must be drawn at it; "above" reads the strip title over a slider.
GUIDE_STEPS = (
    (("Applications", ("Text",)),),
    (("Music menu", ("Button", "Group", "Custom")),),
    (("Music level", ("Slider",), "above"), ("Music mute", ("Button", "CheckBox"))),
    (("Equalizer", ("Button",)),),
    (("Settings", ("Button",)),),
)


def at_12(case):
    from windows_fixtures import shows
    audio = case.audio()
    endpoint = (audio.default(),)
    states = ((.3, False), (.6, True))
    targets = [Target(case.play(case.new_player(), endpoint, gain=gain, muted=muted), endpoint)
               for gain, muted in states]

    def held(rows):
        return all(target.has(rows, *state) for target, state in zip(targets, states))

    def untouched(when):
        require(held(list(audio.sessions())), f"The guide changed an app level or mute ({when})")
        saved = case.data / "assignments.json"
        rules = json.loads(saved.read_text(encoding="utf-8"))["rules"] if saved.exists() else []
        require(not rules, f"The guide made an assignment ({when})")

    check_audio(audio, time.monotonic() + 10, "Guide fixtures did not start", held)
    case.launch()
    case.connect(skip_guide=False)
    require(case.ui.guide_opens(), "The guide did not open at the first start")
    for step, named in enumerate(GUIDE_STEPS, 1):
        missing = case.ui.check_guide_step(step, len(GUIDE_STEPS), named, case.work / f"step-{step}.png")
        # The last step also quotes a button of the Settings page. Check that button below.
        require(not missing or step == len(GUIDE_STEPS),
                f"Guide step {step} names text that the window does not show: {', '.join(missing)}")
        untouched(f"step {step}")
        if named[0][0] == "Equalizer":
            case.ui.control(("Equalizer",), "Button").click_input()
            require(case.ui.guide_opens(), "Clicking Sound Enhancer closed the guide")
            case.ui.control(("Equalizer output", "Install the FxSound driver", "Update the FxSound driver"),
                            "ComboBox", "Button")
            untouched("Sound Enhancer opened from the guide")
        if step < len(GUIDE_STEPS):
            case.ui.press_guide("Next guide step")
    case.ui.check_focus("Finish guide", "Finish guide did not have the keyboard focus on the last step")
    case.ui.press_guide("Finish guide")
    case.ui.guide_closes("Done did not close the guide")
    untouched("Done")
    case.close()
    case.launch()
    case.connect(skip_guide=False)
    require(not case.ui.guide_opens(3), "The guide opened again at the second start")
    case.ui.page("Settings")
    box = case.ui.control(("Show the guide",), "Button").rectangle()
    text, = case.ui.drawn_text(case.work / "settings.png", [(box.left, box.top, box.right, box.bottom)])
    unseen = [phrase for phrase in missing if not shows(text, phrase)]
    require(not unseen, f"Guide step {len(GUIDE_STEPS)} names text that the window does not show: {', '.join(unseen)}")
    case.ui.press_guide("Show the guide")
    require(case.ui.guide_opens(), "Show the guide did not open the guide")
    case.ui.press_escape()
    case.ui.guide_closes("Esc did not close the guide")
    untouched("Esc")
    case.close()
    return "The guide named visible controls in five steps, let the user open Sound Enhancer and changed no app. Settings reopened it."


def at_12b(case):
    # A settings file that EZ Sound wrote before it had a guide.
    (case.data / "appearance.json").write_text("{}", encoding="utf-8")
    case.launch()
    case.connect(skip_guide=False)
    require(not case.ui.guide_opens(3), "The guide opened for a profile with saved data from before the guide")
    case.close()
    return "Saved data from before the guide kept the guide closed"


def at_12c(case):
    """The keyboard alone, with no mouse click."""
    from windows_fixtures import until
    audio = case.audio()
    endpoint = (audio.default(),)
    path = case.new_player()
    target = Target(case.play(path, endpoint, gain=.73), endpoint)
    check_audio(audio, time.monotonic() + 10, "Keyboard fixture did not start",
                lambda rows: target.has(rows, .73, False))

    def on_first(when, picture):
        case.ui.set_front()
        try:
            until(lambda: case.ui.focused() == "System menu", time.monotonic() + 3, "")
        except AssertionError:
            raise AssertionError(f"The first mixer control did not have the keyboard focus {when}: "
                                 f"{case.ui.focused()!r}") from None
        finally:
            case.ui.screenshot(case.work / picture)

    case.launch()
    case.connect(skip_guide=False)
    require(case.ui.guide_opens(), "The guide did not open at the first start")
    case.ui.press_escape()
    case.ui.guide_closes("Esc did not close the guide")
    on_first("after Esc closed the guide", "focus-after-esc.png")
    case.ui.assign_apps([path.name], channel="System")
    case.close()

    case.launch()
    case.connect(skip_guide=False)
    on_first("when the window opened", "focus-at-start.png")  # look for the focus mark in this picture
    move_id = f"assignments.app.{path.name.lower()}"
    move_button = case.ui.control((move_id,), "Button")
    move_label = move_button.window_text()
    wanted = {"Add by file name", "System level", "System mute", move_label}
    for _ in range(60):
        case.ui.press("{TAB}")
        name = case.ui.focused()
        require(name is not None, "Tab took the keyboard focus out of EZ Sound")
        if name not in wanted:
            continue
        wanted.discard(name)
        if name == "System mute":
            # Enter presses a button here; Space does nothing.
            for muted in (True, False):
                case.ui.press("{ENTER}")
                check_audio(audio, time.monotonic() + 2, f"Enter did not set the System mute to {muted}",
                            lambda rows: target.has(rows, None, muted))
        elif name == "System level":
            slider = case.ui.control(("System level",), "Slider").iface_range_value
            before = slider.CurrentValue
            case.ui.press("{DOWN}")
            after = slider.CurrentValue
            require(after < before, f"Arrow Down did not move the System slider: {before} to {after}")
            check_audio(audio, time.monotonic() + 2, "The key on the slider did not reach the app level",
                        lambda rows: target.has(rows, after / slider.CurrentMaximum, False, .005))
        if not wanted:
            break
    require(not wanted, f"Tab did not reach: {', '.join(sorted(wanted))}")
    # Use the application row, then choose the first enabled channel (Browser) with the keyboard.
    move_button.set_focus()
    case.ui.press("{ENTER}")
    case.ui.control(("Browser",), "MenuItem", "ListItem")
    case.ui.press("{DOWN}{ENTER}")
    def moved():
        rules = json.loads((case.data / "assignments.json").read_text(encoding="utf-8"))["rules"]
        return any(row["exe"] == path.name.lower() and row["channel"] == "browser" for row in rules)
    until(moved, time.monotonic() + 5, "The Applications menu did not save a keyboard move")
    case.ui.screenshot(case.work / "keyboard-end.png")
    case.close()
    return "With no click, Tab reached the name box, channel list, add button, slider and mute; keys changed both"


def output_list(case):
    """The names in the equalizer output list equal the active Windows playback outputs that can be chosen."""
    from windows_fixtures import fxsound_endpoint

    if not fxsound_endpoint():
        raise Skip("No FxSound playback device; the output list shows only after the driver is installed")
    active = case.audio().output_names()
    case.launch()
    case.connect()
    case.ui.page("public-equalizer", "Equalizer", "Sound Enhancer")
    box = case.ui.control(("Equalizer output",), "ComboBox")
    shown = sorted(case.ui.open_list(box, case.work))
    (case.work / "output-list.json").write_text(json.dumps({"windows": active, "shown": shown}, indent=2),
                                                encoding="utf-8")
    # A blocked row is disabled, so UI Automation does not list it. The FxSound output and one-channel outputs
    # are blocked, so they are expected to be absent. Row output-check covers the grey FxSound row.
    expected = sorted(name for name, channels in active
                      if channels >= 2 and "FxSound Audio Enhancer" not in name)
    require(shown == expected, f"Equalizer outputs differ from Windows: shown {shown}, expected {expected}")
    case.ui.press_escape()
    case.close()
    return f"The list held the {len(expected)} active outputs that can be chosen"


def session_end(case):
    """The end of a Windows session, SIMULATED: the two messages go to EZ Sound's own main window only.

    Cases: ends-at-once and ends-after-autosave = query, end TRUE, then the process ends; the first sends right
    after a change, the second after the settings file holds it. cancelled = query, end FALSE; control = a
    normal close.
    """
    records = {"messages": "SIMULATED: SendMessageTimeout to the EZ Sound main window only. "
                           "Windows did not sign out, shut down or restart."}
    for key in ("ends-at-once", "ends-after-autosave", "cancelled", "control"):
        data = records[key] = {}
        with ExitStack() as stack:
            stack.callback(keep_logs, case.work / key, case.work, key)
            trial = Case(case.args, case.work / key, stack)
            try:
                session_end_trial(trial, key, data)
            finally:
                (case.work / "session-end.json").write_text(json.dumps(records, indent=2), encoding="utf-8")
    return ("Simulated messages: after an ending session, at once and after the autosave, the app had its level and "
            "mute back, the settings were saved and the next start had control; a cancelled one left EZ Sound in "
            "control; normal close agreed")


def session_end_trial(case, key, data):
    from windows_fixtures import until
    original, changed, again = .18, 9, 7  # app level before (scalar); levels set through EZ Sound (percent)
    audio = case.audio()
    path = case.new_player()
    target = Target(case.play(path, (audio.default(),), gain=original), (audio.default(),))

    def state(gain, muted, reason, seconds=3):
        check_audio(audio, time.monotonic() + seconds, reason, lambda rows: target.has(rows, gain, muted, .005))

    def saved_rows():
        file = case.data / "channel-state.json"
        return json.loads(file.read_text(encoding="utf-8"))["channels"] if file.exists() else []

    def holds(rows, level):
        return any(r.get("id") == "music" and r.get("level") == level and r.get("mute") is True for r in rows)

    def saved(level):
        rows = saved_rows()
        require(holds(rows, level), f"The settings file does not hold Music at {level} and muted: {rows}")

    def restored(reason):
        state(original, False, reason)

    try:
        restored("Test app did not start at its level")
        case.launch()
        case.connect()
        case.ui.assign_apps([path.name])
        time.sleep(2)
        restored("Assigning the app changed it before the test change")
        level, mute = case.ui.level_action(changed), case.ui.mute_action()
        level()
        mute()
        changed_at = time.monotonic()
        state(changed / 100, True, "The change did not reach the Windows session")
        if key == "ends-after-autosave":
            until(lambda: holds(saved_rows(), changed), time.monotonic() + 5,
                  "The autosave did not write the change before the messages")
        data["saved_before_messages"] = saved_rows()

        def message(number, wparam):
            answer = case.ui.send(number, wparam)
            data.setdefault("messages", []).append(
                {"message": number, "wParam": wparam, "reply": answer,
                 "ms_after_change": round((time.monotonic() - changed_at) * 1000)})
            return answer

        if key == "control":
            case.close()
            restored("Normal close did not restore the original level and mute")
            saved(changed)
            return

        require(message(0x0011, 0) != 0, "EZ Sound vetoed the end of the Windows session")  # WM_QUERYENDSESSION
        sent = time.monotonic()
        message(0x0016, int(key.startswith("ends")))  # WM_ENDSESSION
        data["endsession_seconds"] = round(time.monotonic() - sent, 3)
        if key.startswith("ends"):
            case.force_stop()  # Windows can end the process as soon as the message returns.
            restored("Session end did not restore the original level and mute")
            saved(changed)
            require(data["endsession_seconds"] < 2, f"Session end took {data['endsession_seconds']} s")
            case.launch()
            case.connect()
            case.ui.show_mix()
            state(changed / 100, True, "The next start did not apply the saved level and mute", 10)
            case.ui.level_action(again)()
            state(again / 100, True, "After the next start EZ Sound did not control the app")
            case.close()
            restored("Close after the next start did not restore the original level and mute")
            saved(again)
        else:
            until_time = time.monotonic() + 3
            while time.monotonic() < until_time:
                require(case.proc.poll() is None, "EZ Sound closed after WM_ENDSESSION FALSE")
                state(changed / 100, True, "A cancelled shutdown changed the app level or mute")
                time.sleep(.1)
            case.ui.level_action(again)()
            state(again / 100, True, "EZ Sound no longer controls the app")
            case.close()
            restored("Close after a cancelled shutdown did not restore the original level and mute")
            saved(again)
    finally:
        # Put the test app's own level back before its player stops (Windows remembers it).
        for session in target.find(list(audio.sessions())):
            session.volume.SetMasterVolume(original, None)
            session.volume.SetMute(False, None)


CASES = dict(zip((f"AT-{number:02}" for number in range(1, 12)),
                 (at_01, at_02, at_03, at_04, at_05, at_06, at_07, at_08, at_09, at_10, at_11)))
CASES.update({"AT-12": at_12, "AT-12b": at_12b, "AT-12c": at_12c, "output-list": output_list,
              "session-end": session_end})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="Unzipped Public folder containing ezSound.exe")
    parser.add_argument("evidence", type=Path, help="New folder for results and scratch data")
    parser.add_argument("--test-machine", action="store_true", help="Permit live mixer and default-output checks")
    parser.add_argument("--test", choices=CASES, action="append", help="Run one ID; repeat to select several")
    parser.add_argument("--player", type=Path, help="Compiled silent_player.exe")
    parser.add_argument("--package-zip", type=Path, help="Original Public ZIP for AT-08")
    parser.add_argument("--source-export", type=Path, help="Public source ZIP or unpacked source for AT-11")
    parser.add_argument("--allow-list", type=Path, help="Optional reviewed AT-11 occurrence list in JSON")
    parser.add_argument("--commit", help="Source commit to record in each result")
    parser.add_argument("--exe-sha256", help="Executable SHA-256 to record in each result")
    parser.add_argument("--zip-sha256", help="Package ZIP SHA-256 to record in each result")
    args = parser.parse_args()
    if not args.test_machine:
        parser.error("--test-machine is required. Use a dedicated Windows test machine.")
    if sys.platform != "win32":
        parser.error("This harness requires Windows.")
    for key in ("package", "evidence", "player", "package_zip", "source_export", "allow_list"):
        value = getattr(args, key)
        if value is not None:
            setattr(args, key, value.resolve())
    if not (args.package / "ezSound.exe").is_file():
        parser.error("package must contain ezSound.exe")
    scan_roots = (args.package, args.source_export)
    if any(root and args.evidence.is_relative_to(root) for root in scan_roots):
        parser.error("Place evidence outside the inputs so the scanner reads only release files.")
    args.evidence.mkdir(parents=True)
    incomplete = False
    unsafe_output = False
    with (args.evidence / "results.tsv").open("x", encoding="utf-8", newline="") as report:
        writer = csv.writer(report, delimiter="\t", lineterminator="\n")
        writer.writerow(("test", "result", "reason", "commit", "exe_sha256", "zip_sha256"))
        for test in dict.fromkeys(args.test or CASES):
            work = args.evidence / test
            work.mkdir()
            try:
                if unsafe_output and test != "AT-11":
                    raise Skip("AT-04 could not restore the Windows defaults")
                with ExitStack() as stack:
                    reason = CASES[test](Case(args, work, stack))
                status = "UNPROVEN" if test == "AT-08" else "PASS"
            except Skip as exc:
                status, reason = "SKIP", str(exc)
            except Exception as exc:
                status, reason = "FAIL", str(exc) or type(exc).__name__
                unsafe_output |= isinstance(exc, UnsafeOutput)
                (work / "failure.log").write_text(traceback.format_exc(), encoding="utf-8")
            incomplete |= status != "PASS"
            writer.writerow((test, status, " ".join(reason.splitlines()).replace("\t", " "),
                             args.commit, args.exe_sha256, args.zip_sha256))
            report.flush()
    return int(incomplete)


if __name__ == "__main__":
    raise SystemExit(main())
