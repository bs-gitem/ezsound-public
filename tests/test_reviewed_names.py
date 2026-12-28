"""Offline controls for the pinned retired-name list behind the allow-list."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent / "public"))
from scan_names import NAMES


SCRIPT = Path(__file__).resolve().parent / "public" / "make_allow_list.py"
NAME = NAMES[0]
WIDE = f"Pinned ({NAME}) suffix"
NARROW = f"pinned {NAME} check"
LINE = f"// Pinned {NAME} comment"
ADDED = f"Added {NAME.upper()} text"


class ReviewedNamesTests(unittest.TestCase):
    def setUp(self):
        workspace = TemporaryDirectory()
        self.addCleanup(workspace.cleanup)
        self.root = Path(workspace.name)
        self.source = self.root / "source"
        self.package = self.root / "package"
        self.source.mkdir()
        self.package.mkdir()
        self.out = self.root / "allow.json"
        self.reviewed = self.root / "reviewed.json"
        entry = {"purpose": "loop protection", "reason": "Synthetic fixture"}
        self.listed = {
            "source": {"a.h": entry | {"lines": [{"text": LINE, "count": 1}]}},
            "package": {"ezSound.exe": entry | {"strings": [
                {"encoding": "utf-16-le", "text": WIDE, "count": 1},
                {"encoding": "ascii", "text": NARROW, "count": 1},
            ]}},
        }
        self.reviewed.write_text(json.dumps(self.listed), encoding="utf-8")
        self.header(LINE)
        self.exe = (b"MZ\x00\x00" + WIDE.encode("utf-16-le") + b"\x00\x00"
                    + NARROW.encode("ascii") + b"\x00")
        self.executable(b"")

    def header(self, *lines, end="\n"):
        (self.source / "a.h").write_bytes("".join(line + end for line in lines).encode("utf-8"))

    def executable(self, added):
        (self.package / "ezSound.exe").write_bytes(self.exe + added)

    def generate(self):
        return subprocess.run(
            [sys.executable, "-X", "utf8", "-B", str(SCRIPT), "--source-export", str(self.source),
             "--package", str(self.package), "--reviewed", str(self.reviewed), "--out", str(self.out)],
            capture_output=True, encoding="utf-8", timeout=60)

    def rejected(self, text):
        result = self.generate()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertFalse(self.out.exists())
        self.assertIn(text, result.stderr)
        return result.stderr

    def test_clean_input_gives_a_list(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        rows = json.loads(self.out.read_text(encoding="utf-8"))
        self.assertEqual({row["scope"] for row in rows}, {"source", "package"})

    def test_new_utf16_text_in_the_executable_fails(self):
        self.executable(b"\x00\x00" + ADDED.encode("utf-16-le") + b"\x00\x00")
        self.assertIn("ezSound.exe (utf-16-le)", self.rejected(repr(ADDED)))

    def test_new_ascii_text_in_the_executable_fails(self):
        self.executable(ADDED.encode("ascii") + b"\x00")
        self.assertIn("ezSound.exe (ascii)", self.rejected(repr(ADDED)))

    def test_extra_copy_of_a_pinned_string_fails(self):
        self.executable(NARROW.encode("ascii") + b"\x00")
        self.rejected("found 2, pinned 1")

    def test_new_source_line_fails(self):
        self.header(LINE, f"// {ADDED}")
        self.assertIn("a.h (ascii)", self.rejected(ADDED))

    def test_extra_copy_of_a_pinned_line_fails(self):
        self.header(LINE, LINE)
        self.rejected("found 2, pinned 1")

    def test_line_ends_do_not_change_the_text(self):
        self.header(LINE, end="\r\n")
        self.assertEqual(self.generate().returncode, 0)

    def test_missing_pin_is_stale_and_passes(self):
        self.header("// no name here")
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Stale pinned entry: source/a.h", result.stdout)

    def test_only_an_equal_copy_of_the_list_is_accepted(self):
        copy = self.source / "tests" / "public" / "reviewed_names.json"
        copy.parent.mkdir(parents=True)
        copy.write_bytes(self.reviewed.read_bytes())
        self.assertEqual(self.generate().returncode, 0)
        self.out.unlink()
        copy.write_bytes(self.reviewed.read_bytes() + json.dumps(ADDED).encode("utf-8"))
        self.rejected("differs from the pinned list in use")


if __name__ == "__main__":
    unittest.main()
