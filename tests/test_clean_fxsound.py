"""Exercise Public source cleanup and scan release artifacts for font bytes."""

import io
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from clean_fxsound import (ARM_IMAGES, FONTS, ICONS, IMAGES, clean_fxsound,
                           resource_symbol, strip_binary_data)


def contains_font_slice(artifact, font, reference_fonts=()):
    """Check an exe or zip for 64-byte font slices, excluding padding and known shared slices."""
    width = 64
    font_data = Path(font).read_bytes()
    if len(font_data) < width:
        raise ValueError("the font must contain at least 64 bytes")
    slices = {font_data[i:i + width] for i in range(len(font_data) - width + 1)}
    slices.discard(bytes(width))
    for reference in reference_fonts:
        data = Path(reference).read_bytes()
        slices.difference_update(data[i:i + width] for i in range(len(data) - width + 1))
    if not slices:
        raise ValueError("the font has no distinguishing 64-byte slices")

    def scan(stream):
        tail = b""
        while chunk := stream.read(1024 * 1024):
            data = tail + chunk
            if not slices.isdisjoint(data[i:i + width] for i in range(len(data) - width + 1)):
                return True
            tail = data[-(width - 1):]
        return False

    def scan_zip(stream):
        with zipfile.ZipFile(stream) as archive:
            for entry in archive.infolist():
                if entry.is_dir():
                    continue
                with archive.open(entry) as member:
                    if scan(member):
                        return True
                    if entry.filename.lower().endswith(".zip"):
                        member.seek(0)
                        if scan_zip(io.BytesIO(member.read())):
                            return True
        return False

    with Path(artifact).open("rb") as stream:
        if scan(stream):
            return True
        stream.seek(0)
        return zipfile.is_zipfile(stream) and scan_zip(stream)


def fake_binary_data(names):
    blocks = ""
    header = ""
    cases, symbols, filenames = [], [], []
    for index, name in enumerate(names):
        symbol = resource_symbol(name)
        data = f"temp_binary_data_{index}"
        blocks += (f"//================== {name} ==================\n"
                   f"static const unsigned char {data}[] =\n{{ {index},0,0 }};\n"
                   f"const char* {symbol} = (const char*) {data};\n\n")
        header += f"    extern const char*   {symbol};\n    const int {symbol}Size = 1;\n"
        cases.append(f"        case 0x{index:x}:  numBytes = 1; return {symbol};\n")
        symbols.append(symbol)
        filenames.append(name)
    cpp = blocks + "".join(cases)
    for table, entries in (("namedResourceList", symbols), ("originalFilenames", filenames)):
        cpp += f"const char* {table}[] =\n{{\n"
        cpp += "".join(f'    "{entry}",\n' for entry in entries)
        cpp += "};\n"
    return cpp, header + f"    const int namedResourceListSize = {len(names)};\n"


class CleanFxSoundTests(unittest.TestCase):
    def test_removes_whole_binary_blocks_and_keeps_other_data(self):
        names = ["Gilroy-Regular.ttf", "logo-red.svg", "menu.svg"]
        cpp, header = fake_binary_data(names)
        expected_cpp, expected_header = fake_binary_data(["menu.svg"])
        expected_cpp = (expected_cpp.replace("temp_binary_data_0", "temp_binary_data_2")
                        .replace("{ 0,0,0 }", "{ 2,0,0 }").replace("0x0:", "0x2:"))
        self.assertEqual(strip_binary_data(cpp, header, set(names[:2])),
                         (expected_cpp, expected_header))
        with self.assertRaisesRegex(ValueError, "missing logo-white.svg"):
            strip_binary_data(cpp, header, {"logo-white.svg"})

    def test_cleanup_rejects_live_source_then_leaves_a_stable_tree(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def write(relative, data):
                path = root / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data.encode() if isinstance(data, str) else data)
                return path

            cpp, header = fake_binary_data([*sorted(FONTS | IMAGES), "menu.svg"])
            write("JuceLibraryCode/BinaryData.cpp", cpp)
            write("JuceLibraryCode/BinaryData.h", header)
            for folder, names in (("Fonts", FONTS), ("Images", IMAGES | ARM_IMAGES)):
                for name in names:
                    write(f"{folder}/{name}", b"restricted")
            for suffix in ("", "ARM"):
                folder = f"Project{suffix}"
                resources = sorted(FONTS | IMAGES | (ARM_IMAGES if suffix else set()))
                entries = {name: f"../{'Fonts' if name in FONTS else 'Images'}/{name}"
                           for name in resources}
                write(f"FxSound{suffix}.jucer", "".join(f'<FILE file="{path}"/>\n' for path in entries.values()))
                # EZ Sound's x64 project files name no font.
                listed = [path for name, path in entries.items() if suffix or name not in FONTS]
                write(f"{folder}/FxSound_App.vcxproj", "".join(f'<None Include="{path}"/>\n' for path in listed))
                write(f"{folder}/FxSound_App.vcxproj.filters",
                      "".join(f'<None Include="{path}">\n<Filter>Resources</Filter>\n</None>\n' for path in listed))
                write(f"{folder}/icon.ico", b"upstream icon")
                write(f"{folder}/resources.rc", 'IDI_LOGO_RED ICON DISCARDABLE "red_logo.ico"\n')
                for name in ICONS:
                    write(f"{folder}/{name}", b"restricted")
            source = write("Source/Window.cpp", "auto art = BinaryData::logored_svg;\n")
            with self.assertRaisesRegex(ValueError, "Window.cpp:1: .*logored_svg"):
                clean_fxsound(root, b"EZ icon")
            self.assertTrue((root / "Images/logo-red.svg").exists())
            source.write_text("auto art = BinaryData::menu_svg;\n", encoding="utf-8")
            overlay_project = root / "Project/FxSound_App.vcxproj"
            overlay_data = overlay_project.read_bytes()
            overlay_project.write_bytes(overlay_data + b'<None Include="../Fonts/Gilroy-Bold.ttf"/>\n')
            with self.assertRaisesRegex(ValueError, "still referenced: Gilroy-Bold.ttf"):
                clean_fxsound(root, b"EZ icon")
            overlay_project.write_bytes(overlay_data)
            clean_fxsound(root, b"EZ icon")
            self.assertFalse((root / "Images/logo-red.svg").exists())
            self.assertEqual((root / "ProjectARM/icon.ico").read_bytes(), b"EZ icon")
            snapshot = {path: path.read_bytes() for path in root.rglob("*") if path.is_file()}
            clean_fxsound(root, b"EZ icon")
            self.assertEqual(snapshot, {path: path.read_bytes() for path in root.rglob("*") if path.is_file()})
            overlay_project.write_bytes(overlay_data)
            clean_fxsound(root, b"EZ icon")
            self.assertEqual(snapshot[overlay_project], overlay_project.read_bytes())
            with self.assertRaisesRegex(ValueError, "clean FxSound tree still needs changes"):
                clean_fxsound(root, b"different icon")

    def test_scans_executable_and_nested_zip(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            font, exe, package = root / "font.ttf", root / "ezSound.exe", root / "source.zip"
            font.write_bytes(bytes(64) + bytes(range(128)))
            fragment = font.read_bytes()[81:145]
            exe.write_bytes(b"a" * (1024 * 1024 - 16) + fragment)
            self.assertTrue(contains_font_slice(exe, font))
            exe.write_bytes(fragment[:-1])
            self.assertFalse(contains_font_slice(exe, font))
            reference = root / "reference.ttf"
            reference.write_bytes(fragment)
            exe.write_bytes(bytes(64) + b"x" * 64 + fragment)
            self.assertFalse(contains_font_slice(exe, font, [reference]))
            nested = io.BytesIO()
            with zipfile.ZipFile(nested, "w", zipfile.ZIP_DEFLATED) as archive:
                archive.writestr("Fonts/sample.ttf", fragment)
            with zipfile.ZipFile(package, "w", zipfile.ZIP_DEFLATED) as archive:
                archive.writestr("dependency.zip", nested.getvalue())
            self.assertTrue(contains_font_slice(package, font))


if __name__ == "__main__":
    unittest.main()
