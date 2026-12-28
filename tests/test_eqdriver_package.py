"""The signed driver package: bytes, pinned hashes, committed bytes and the package check. Touches no device."""
import hashlib
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

from package_notices import DRIVER_FILES, check_driver

ROOT = pathlib.Path(__file__).resolve().parents[1]
DRIVER = ROOT / "drivers/fxsound/win10-x64"
SIGNED = ("fxvad.inf", "fxvad.sys", "fxvadntamd64.cat")


def digest(data):
    return hashlib.sha256(data).hexdigest()


class DriverPackage(unittest.TestCase):
    def test_folder_matches_every_pinned_hash(self):
        self.assertEqual(check_driver(DRIVER, ["README.md"]), [])
        setup = (ROOT / "tools/eqdriver-setup/setup.h").read_text(encoding="utf-8")
        build = (ROOT / "scripts/build.ps1").read_text(encoding="utf-8")
        readme = (DRIVER / "README.md").read_text(encoding="utf-8")
        for name, expected in DRIVER_FILES.items():
            self.assertIn(f"| {name} | {expected} |", readme)
            self.assertRegex(build, re.escape(f"'{name}'='{expected}'"))
            if name in SIGNED:
                self.assertIn(f'L"{name}", "{expected}"', setup)

    def test_committed_bytes_are_the_signed_bytes(self):
        if subprocess.run(["git", "rev-parse"], cwd=ROOT, capture_output=True).returncode:
            self.skipTest("not a git checkout")
        for name, expected in DRIVER_FILES.items():
            blob = subprocess.run(["git", "show", f"HEAD:./drivers/fxsound/win10-x64/{name}"], cwd=ROOT,
                                  capture_output=True, check=True).stdout
            self.assertEqual(digest(blob), expected, name)

    def test_app_is_built_after_the_helper_and_gets_its_hash(self):
        build = (ROOT / "scripts/build.ps1").read_text(encoding="utf-8")
        order = ["/Fe:ezSound-eq-driver.exe", "$helperHash=(Get-FileHash", "#define EZ_EQDRIVER_HELPER_SHA256",
                 "MSBuild.exe\" \"$fx", "-ne $helperHash", "check_runtime.ps1') $Output"]
        for text in order:
            self.assertEqual(build.count(text), 1, text)
        self.assertEqual(sorted(order, key=build.index), order)

    def test_package_check_is_red_for_each_fault(self):
        with tempfile.TemporaryDirectory() as temp:
            folder = pathlib.Path(temp) / "driver"
            shutil.copytree(DRIVER, folder)
            for name in DRIVER_FILES:
                original = (folder / name).read_bytes()
                (folder / name).write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
                self.assertEqual(check_driver(folder), ["altered driver file: " + name])
                (folder / name).unlink()
                self.assertEqual(check_driver(folder), ["missing driver file: " + name])
                (folder / name).write_bytes(original)
            self.assertEqual(check_driver(folder, ["ezSound-eq-driver.exe"]),
                             ["missing driver file: ezSound-eq-driver.exe"])
            (folder / "fxdevcon64.exe").write_bytes(b"MZ")
            self.assertEqual(check_driver(folder), ["unexpected driver file: fxdevcon64.exe"])


if __name__ == "__main__":
    unittest.main()
