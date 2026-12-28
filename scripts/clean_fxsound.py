"""Remove the restricted resources from a staged Public FxSound source tree."""

import argparse
import re
from pathlib import Path


FONTS = {"Gilroy-Bold.ttf", "Gilroy-Regular.ttf", "Gilroy-Semibold.ttf"}
IMAGES = {
    "logo-black.svg", "logo-blue.svg", "logo-red.svg", "logo-white.svg",
    "FxSound Black Bars.svg", "FxSound White Bars.svg", "FxSound Logo.svg",
    "fxsound.png", "fxsound_large.png",
    "donate.svg", "donate_blue.svg", "donate_hover.svg", "donate_hover_blue.svg",
}
ARM_IMAGES = {"FxSound Logo White.png", "FxSound White Bars.png", "logo-red.png", "logo-white.png"}
ICONS = {f"{colour}_logo.ico" for colour in ("blue", "gray", "red", "white")}
RESOURCE_BLOCK = re.compile(
    r"^//={2,} (?P<filename>[^\r\n]+?) ={2,}\r?\n"
    r"static const unsigned char (?P<array>temp_binary_data_\d+)\[\] =\s*"
    r".*?^const char\* (?P<symbol>\w+) = \(const char\*\) (?P=array);\r?\n"
    r"(?:\r?\n)?",
    re.M | re.S,
)
PROJECT_ENTRY = re.compile(
    r'^\s*<(?:FILE\b[^<>]*?file|None\b[^<>]*?Include)="(?P<path>[^"]+)"'
    r'[^<>]*?(?:/>|>\s*<Filter>[^<>]*</Filter>\s*</None>)[ \t]*\r?\n',
    re.M,
)


def require_names(label, found, expected):
    missing = expected - set(found)
    duplicates = len(found) != len(set(found))
    if missing or duplicates:
        raise ValueError(f"{label}: missing {', '.join(sorted(missing)) or 'none'}"
                         + ("; duplicate entries" if duplicates else ""))


def resource_symbol(filename):
    stem, extension = filename.rsplit(".", 1)
    return stem.replace("-", "").replace(" ", "_") + "_" + extension


def strip_binary_data(cpp, header, filenames):
    """Remove whole data blocks and their entries in JUCE's parallel tables."""
    symbols = {resource_symbol(name) for name in filenames}
    found = []

    def remove_block(match):
        name, symbol = match["filename"], match["symbol"]
        if name in filenames:
            if symbol != resource_symbol(name):
                raise ValueError(f"BinaryData.cpp: unexpected symbol {symbol} for {name}")
            found.append(name)
            return ""
        return match[0]

    cpp = RESOURCE_BLOCK.sub(remove_block, cpp)
    require_names("BinaryData.cpp data blocks", found, filenames)

    def remove_entries(text, pattern, expected, label):
        found = []

        def remove_entry(match):
            if match[1] in expected:
                found.append(match[1])
                return ""
            return match[0]

        text = re.sub(pattern, remove_entry, text, flags=re.M)
        require_names(label, found, expected)
        return text

    cpp = remove_entries(cpp, r"^[ \t]+case 0x[0-9a-fA-F]+: +numBytes = \d+; return (\w+);\r?\n",
                         symbols, "BinaryData.cpp lookup")
    for names, label in ((symbols, "symbols"), (filenames, "filenames")):
        cpp = remove_entries(cpp, r'^[ \t]+"([^"\r\n]+)",?[ \t]*\r?\n',
                             names, f"BinaryData.cpp {label}")
    header = remove_entries(header, r"^[ \t]*extern const char\*[ \t]+(\w+);[ \t]*\r?\n",
                            symbols, "BinaryData.h declarations")
    header = remove_entries(header, r"^[ \t]*const int[ \t]+(\w+)Size = \d+;[ \t]*\r?\n",
                            symbols, "BinaryData.h sizes")

    count_pattern = r"(const int namedResourceListSize = )(\d+)(;)"
    count = re.search(count_pattern, header)
    if not count or int(count[2]) <= len(symbols):
        raise ValueError("BinaryData.h: invalid resource count")
    remaining = int(count[2]) - len(symbols)
    for table in ("namedResourceList", "originalFilenames"):
        match = re.search(rf"{table}\[\] =\s*\{{([^}}]*)\}};", cpp)
        if not match or len(re.findall(r'"[^"\r\n]+"', match[1])) != remaining:
            raise ValueError(f"BinaryData.cpp: count does not match {table}")
    header = re.sub(count_pattern, lambda m: f"{m[1]}{remaining}{m[3]}", header)
    return cpp, header


def reject_references(text, names, label):
    tokens = names | {resource_symbol(name) for name in names}
    pattern = re.compile(
        r"(?<![\w])(?:" + "|".join(re.escape(token) for token in sorted(tokens))
        + r")(?:Size)?(?![\w])|\bGilroy[\w.-]*", re.I,
    )
    match = pattern.search(text)
    if match:
        line = text.count("\n", 0, match.start()) + 1
        raise ValueError(f"{label}:{line}: removed resource still referenced: {match[0]}")


def strip_project(text, expected, label, *, allow_clean=False):
    found = []

    def remove_entry(match):
        name = match["path"].replace("\\", "/").rsplit("/", 1)[-1]
        if name in expected:
            found.append(name)
            return ""
        return match[0]

    text = PROJECT_ENTRY.sub(remove_entry, text)
    if found or not allow_clean:
        require_names(label, found, expected)
    return text


def clean_fxsound(root, icon_bytes):
    """Validate the overlaid source before applying changes to the staging tree."""
    embedded = FONTS | IMAGES
    retired = embedded | ARM_IMAGES | ICONS
    removed = (
        {root / "Fonts" / name for name in FONTS}
        | {root / "Images" / name for name in IMAGES | ARM_IMAGES}
        | {root / project / name for project in ("Project", "ProjectARM") for name in ICONS}
    )
    present = {path for path in removed if path.is_file()}
    if present and present != removed:
        missing = ", ".join(sorted(str(path.relative_to(root)) for path in removed - present))
        raise ValueError(f"missing expected FxSound assets: {missing}")
    if not (root / "Source").is_dir():
        raise ValueError("missing FxSound Source directory")
    for path in (root / "Fonts").glob("Gilroy*"):
        if path not in removed:
            raise ValueError(f"unexpected restricted font: {path}")
    for path in (root / "Source").rglob("*"):
        if path.suffix.lower() in {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".inl", ".inc", ".rc"}:
            reject_references(path.read_bytes().decode("utf-8", "surrogateescape"), retired, path)

    planned = {}

    def read(path):
        # Keep BOMs and line endings in the generated files.
        return path.read_bytes().decode("utf-8")

    def stage(path, text, *, reapplied_overlay=False):
        reject_references(text, retired, path)
        data = text.encode("utf-8")
        if data != path.read_bytes():
            if not present and not reapplied_overlay:
                raise ValueError(f"clean FxSound tree still needs changes: {path}")
            planned[path] = data

    cpp = root / "JuceLibraryCode/BinaryData.cpp"
    header = cpp.with_suffix(".h")
    cpp_data, header_data = strip_binary_data(read(cpp), read(header), embedded if present else set())
    stage(cpp, cpp_data)
    stage(header, header_data)

    for suffix in ("", "ARM"):
        project = root / f"Project{suffix}"
        expected = embedded | (ARM_IMAGES if suffix else set())
        for path in (root / f"FxSound{suffix}.jucer", project / "FxSound_App.vcxproj",
                     project / "FxSound_App.vcxproj.filters"):
            # An offline build may overlay the x64 project onto a cleaned dependency ZIP.
            overlay_project = not suffix and path.suffix in {".vcxproj", ".filters"}
            # The overlay names no font. reject_references still refuses one that comes back.
            names = expected - FONTS if overlay_project else expected if present else set()
            stage(path, strip_project(read(path), names, path,
                                      allow_clean=overlay_project and not present),
                  reapplied_overlay=overlay_project)
        for path in sorted(project.glob("*.rc")):
            text = read(path)
            for name in sorted(ICONS):
                text = text.replace(f'"{name}"', '"icon.ico"')
            if not suffix and path.name == "resources.rc":
                text = text.replace('"Copyright (C) 2026 FxSound LLC\\0"',
                                    '"Copyright (C) 2026 FxSound LLC and the EZ Sound project\\0"')
            stage(path, text, reapplied_overlay=not suffix and path.name == "resources.rc")
        icon = project / "icon.ico"
        if icon.read_bytes() != icon_bytes:
            if not present:
                raise ValueError(f"clean FxSound tree still needs changes: {icon}")
            planned[icon] = icon_bytes

    for path, data in planned.items():
        path.write_bytes(data)
    for path in sorted(present):
        path.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="staged FxSound folder after the Public overlay copy")
    parser.add_argument("--icon", type=Path, required=True, help="EZ Sound's assets/favicon.ico")
    args = parser.parse_args()
    try:
        clean_fxsound(args.source, args.icon.read_bytes())
    except (OSError, ValueError) as error:
        parser.exit(1, f"clean_fxsound: {error}\n")


if __name__ == "__main__":
    main()
