"""Run the offline parts of the shared release suites for EZS-013."""
import argparse
import os
import pathlib
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent


def portable(package):
    source = HERE / "portable.py"
    text = source.read_text(encoding="utf-8")
    offline = text[:text.index('subprocess.run([str(exe), "--mixer", "rack-check"]')]
    validators = text[text.index('source = {"endpoint": "fixture-input"'):]
    validators = validators.replace("Native routing controls, feedback protection and 45 measured EQ responses passed",
                                    "Offline routing and feedback protection fixtures passed")
    sys.argv = [str(source), str(package)]
    exec(compile(offline + validators, str(source), "exec"), {"__name__": "__main__"})


def mixer(package):
    from test_mixer import check_release

    check_release(package, offline=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("suite", choices=("portable", "mixer"))
    parser.add_argument("package", type=pathlib.Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ezs013-offline-") as fixture:
        os.environ["EZSOUND_DATA_DIR"] = str(pathlib.Path(fixture).resolve())
        {"portable": portable, "mixer": mixer}[args.suite](args.package.resolve())
