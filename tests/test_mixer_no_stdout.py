"""A --mixer command started without stdout must keep its real exit code and log the error. Opens no audio device.

usage: test_mixer_no_stdout.py EZSOUND_EXE
"""
import os
import pathlib
import subprocess
import sys
import tempfile


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: test_mixer_no_stdout.py EZSOUND_EXE")
    with tempfile.TemporaryDirectory() as data:
        # STARTF_USESTDHANDLES with null handles: the child gets no stdout, as under the listener watchdog.
        startup = subprocess.STARTUPINFO()
        startup.dwFlags = subprocess.STARTF_USESTDHANDLES
        startup.hStdInput = startup.hStdOutput = startup.hStdError = 0
        # Public has no recovery log. A refused command stays 2 and a good one stays 0: no stdout is not a stream failure (3).
        def run(*args):
            return subprocess.run([str(pathlib.Path(sys.argv[1]).resolve()), "--mixer", *args], startupinfo=startup,
                                  env={**os.environ, "EZSOUND_DATA_DIR": data}, timeout=30).returncode
        block = '{"channels":1,"sources":[{"id":"mic","samples":[0.5],"routes":{}}]}'
        refused, good = run("no-such-operation"), run("render", block)
        if (refused, good) != (2, 0):
            raise SystemExit("FAIL mixer-no-stdout: refused command exit %s (want 2), render exit %s (want 0)" % (refused, good))
    print("PASS mixer-no-stdout: a refused command exits 2 and a good one exits 0 without stdout")


if __name__ == "__main__":
    main()
