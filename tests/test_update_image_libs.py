"""Regression checks for the JUCE image library updater."""

import contextlib
from io import StringIO
import os
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import update_image_libs as updater


class UpdateImageLibsTest(unittest.TestCase):
    def setUp(self):
        self.work = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.juce = self.work / "JUCE"
        self.juce.mkdir()

    def test_wrong_archive_hash_refused(self):
        archive = self.work / "source.tar"
        archive.write_bytes(b"bad archive")
        for port in (updater.port_zlib, updater.port_png):
            with self.subTest(port=port.__name__):
                with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                    port(archive)

    def test_unknown_juce_refused(self):
        for name in updater.JUCE_FILES:
            file = self.juce / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(b"unknown JUCE source")
        with self.assertRaisesRegex(ValueError, "Unknown JUCE source"):
            updater.update(self.juce, self.work / "zlib", self.work / "libpng")

    def test_second_run_does_not_write_files(self):
        # Test the update transaction without requiring upstream downloads.
        original = b"previous library\r\n"
        output = {"library.c": b"new library\n", "LICENSE": b"license\n"}
        for relative in (updater.ZLIB_DIR, updater.PNG_DIR):
            directory = self.juce / relative
            directory.mkdir(parents=True)
            (directory / "library.c").write_bytes(original)
        previous = {"library.c": updater.digest(updater.lf(original))}
        expected = updater.tree_digest(output)
        with (
            patch.object(updater, "check_juce"),
            patch.object(updater, "port_zlib", return_value=output),
            patch.object(updater, "port_png", return_value=output),
            patch.object(updater, "ORIGINAL_ZLIB", previous),
            patch.object(updater, "ORIGINAL_PNG", previous),
            patch.object(updater, "OUTPUT_ZLIB_SHA256", expected),
            patch.object(updater, "OUTPUT_PNG_SHA256", expected),
            contextlib.redirect_stdout(StringIO()) as log,
        ):
            args = (self.juce, self.work / "zlib", self.work / "libpng")
            updater.update(*args)
            snapshot = self.snapshot()
            with patch.object(updater, "atomic_write", wraps=updater.atomic_write) as write:
                updater.update(*args)
                write.assert_not_called()
            self.assertEqual(self.snapshot(), snapshot)
            self.assertIn("Updated 4 files.", log.getvalue())
            self.assertIn("Already up to date.", log.getvalue())

    @unittest.skipUnless(os.environ.get("EZ_IMAGE_LIBS_TEST_INPUTS"), "no local upstream fixtures")
    def test_with_verified_releases(self):
        inputs = Path(os.environ["EZ_IMAGE_LIBS_TEST_INPUTS"])
        pristine = inputs / "JUCE-pristine"
        for relative in (updater.ZLIB_DIR, updater.PNG_DIR):
            target = self.juce / relative
            shutil.copytree(pristine / relative, target)
        for name in updater.JUCE_FILES:
            target = self.juce / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(pristine / name, target)

        args = (self.juce, inputs / "zlib-1.4.tar.xz", inputs / "libpng-1.6.59.tar.gz")
        original = self.snapshot()
        bad_archive = self.work / "unverified-libpng.tar.gz"
        bad_archive.write_bytes(args[2].read_bytes() + b"corruption")
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            updater.update(*args[:2], bad_archive)
        self.assertEqual(original, self.snapshot())

        with contextlib.redirect_stdout(StringIO()) as log:
            updater.update(*args)
            updated = self.snapshot()
            self.assertNotEqual(original, updated)
            updater.update(*args)
        self.assertEqual(updated, self.snapshot())
        self.assertIn("Already up to date.", log.getvalue())

        # A previously updated tree still requires both verified archives.
        for index in (1, 2):
            with self.subTest(archive=args[index].name):
                bad_archive.write_bytes(args[index].read_bytes() + b"corruption")
                replaced = list(args)
                replaced[index] = bad_archive
                with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                    updater.update(*replaced)
                self.assertEqual(updated, self.snapshot())

        notice = self.work / "THIRD-PARTY-NOTICES.txt"
        source_notice = Path(__file__).resolve().parents[1] / notice.name
        shutil.copyfile(source_notice, notice)
        updater.update_notice(notice, *args[1:])
        text = notice.read_bytes()
        for relative in (updater.ZLIB_DIR, updater.PNG_DIR):
            self.assertIn((self.juce / relative / "LICENSE").read_bytes().rstrip(), text)
        self.assertIn(b"== libpng 1.6.59 (PNG Reference Library License) ==", text)
        self.assertIn(b"== zlib 1.4 (zlib License) ==", text)
        self.assertNotIn(b"== libpng (JUCE pnglib) ==", text)
        self.assertNotIn(b"== zlib (JUCE, header notice of zlib.h 1.2.3) ==", text)
        updater.update_notice(notice, *args[1:])
        self.assertEqual(text, notice.read_bytes())

    def snapshot(self):
        return {
            file.relative_to(self.juce): (file.read_bytes(), file.stat().st_mtime_ns)
            for file in self.juce.rglob("*") if file.is_file()
        }


if __name__ == "__main__":
    unittest.main()
