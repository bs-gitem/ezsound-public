"""Compile and run one offline C++ test from this folder. Opens no audio device and starts no EZ Sound.

usage: run_cpp_test.py test_name.cpp
"""
import pathlib
import subprocess
import sys
import tempfile

from cl_build import build

HERE = pathlib.Path(__file__).resolve().parent


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: run_cpp_test.py test_name.cpp")
    source = HERE / sys.argv[1]
    with tempfile.TemporaryDirectory(prefix="ez-cpp-") as temp:
        work = pathlib.Path(temp)
        exe = build(source, work, source.stem)
        code = 1 if exe is None else subprocess.run([str(exe)], cwd=work, timeout=60).returncode
    print(f"{'PASS' if code == 0 else 'FAIL'} {source.name} exit {code}")
    return code


if __name__ == "__main__":
    raise SystemExit(main())
