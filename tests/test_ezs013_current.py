"""Run the EZS-013 worker, endpoint and capture-format fixtures on the current source.

test_ezs013_contract.py and test_ezs013_job4.py also need an old source tree, to show that the fixtures fail on it.
This row runs their current-source half: the production functions with fake Windows objects. No device, window or registry.
"""
import os
import pathlib
import subprocess
import tempfile

import test_ezs013_contract as contract
import test_ezs013_job4 as job4
from test_ez_presets import VCVARS

TREE = pathlib.Path(__file__).resolve().parent.parent


def use_compiler():
    listed = subprocess.run(f'call "{VCVARS}" >nul 2>&1 && set', shell=True, capture_output=True, text=True, check=True)
    os.environ.update(line.split("=", 1) for line in listed.stdout.splitlines() if "=" in line[1:])
    os.environ["INCLUDE"] += f";{TREE / 'engine' / 'dsp' / 'include'}"   # EZEdition.h


def main():
    # The fixtures replace every registry call and expect the normal key; the suite's data folder selects the test key.
    os.environ.pop("EZSOUND_DATA_DIR", None)
    use_compiler()
    work = pathlib.Path(tempfile.mkdtemp(prefix="ezs013-"))
    include = contract.ENGINE / "include"
    results = [contract.run_fixture(name, parts, work) for name, parts in (
        ("enumeration", contract.enumeration(contract.ENGINE, False)),
        ("worker", contract.worker(contract.ENGINE, False)),
        ("journal", contract.journal(contract.ENGINE)))]
    results.append(job4.run(work, "worker-cli", job4.worker_and_identity(TREE, False),
                            [(0, "timeout"), (0, "identity"), (0, "stress")], include))
    results.append(job4.run(work, "format", job4.policy(TREE, False), [(0,)], include))
    print(f"ezs013 current source: {sum(results)} of {len(results)} PASS")
    return 0 if all(results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
