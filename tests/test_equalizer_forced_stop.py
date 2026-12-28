"""EZS-081, LAPTOP ONLY, with the FxSound driver installed: a killed EZ Sound gives Windows its output back.

usage: test_equalizer_forced_stop.py <package folder with ezSound.exe>

Changes the Windows default output of this PC and always puts the saved one back. Start it outside a job that
forbids breakaway (a scheduled task may; see the laptop task rule), or Power refuses with no safety helper.
"""
import os
import pathlib
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent / "public"))

ROLES = (0, 1)          # console and multimedia
LIMIT = 2.0             # seconds from the kill to the old output


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    from windows_fixtures import Audio, MixerUI, until
    exe = pathlib.Path(sys.argv[1]).resolve() / "ezSound.exe"
    audio = Audio()
    original = {role: audio.default(role) for role in (0, 1, 2)}
    print("saved default outputs:", original)
    with tempfile.TemporaryDirectory(prefix="ez-eqstop-") as temp:
        env = {**os.environ, "EZSOUND_DATA_DIR": temp}
        app = subprocess.Popen([str(exe)], cwd=exe.parent, env=env)
        try:
            ui = MixerUI(app.pid)
            ui.skip_guide()
            ui.page("public-equalizer", "Equalizer", "Sound Enhancer")
            ui.invoke(ui.control(("public-equalizer-power", "Power"), "Button", "CheckBox"))
            until(lambda: all(audio.default(role) != original[role] for role in ROLES),
                  time.monotonic() + 10, "Power on did not move the default output to the equalizer")
            assert audio.default(2) == original[2], "the communications output changed"
            app.kill()
            killed = time.monotonic()
            until(lambda: all(audio.default(role) == original[role] for role in ROLES),
                  killed + LIMIT, f"the old default output was not back within {LIMIT} s")
            print(f"PASS old default output back {time.monotonic() - killed:.2f} s after the kill")
        finally:
            if app.poll() is None:
                app.kill()
                app.wait(timeout=5)
            time.sleep(1)       # let the safety helper end before the check below
            audio.restore_defaults(original)


if __name__ == "__main__":
    main()
