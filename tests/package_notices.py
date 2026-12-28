"""Exact, hardware-free checks for license notices in a packaged EZ Sound directory."""
import hashlib
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
from zipfile import ZipFile

# SHA-256 values of the LF-normalised text of the source/pinned dependency notices copied by build.ps1.
# A checkout may write CRLF or LF, so line endings must not change the result.
EXPECTED = {
    "GPL-3.0.txt": "3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986",
    "LICENSE": "8486a10c4393cee1c25392769ddd3b2d6c242d6ec7928e1414efff7dfb2f07ef",
    "Mix-Create-LICENSE.txt": "a051e90a8a556b6615e6b5e769d1e501fea9f97f9d71fc53b969bb409ae2f69d",
    "LICENSE.md": "23d565e0e2ed28a686137a3f608a78ed502fdaea83babe3094a70763859345de",
    "assets/Barlow-OFL.txt": "186d750eb496a4c17a76385f82be6aea2ac1cf2de074a811d63786cf374ea73f",
    "assets/BarlowCondensed-OFL.txt": "186d750eb496a4c17a76385f82be6aea2ac1cf2de074a811d63786cf374ea73f",
}

# EZS-011: ONE combined file holds the third-party texts; each heading must be present.
THIRD_PARTY = "THIRD-PARTY-NOTICES.txt"
THIRD_PARTY_HEADINGS = [
    "== libpng 1.6.59 (PNG Reference Library License) ==",
    "== zlib 1.4 (zlib License) ==",
    "== libjpeg (Independent JPEG Group, JUCE jpglib README) ==",
    "== FLAC (libFLAC, JUCE) ==",
    "== libogg (JUCE, Ogg Vorbis Licence.txt) ==",
    "== libvorbis 1.3.7 (JUCE) ==",
    "== oboe (JUCE) ==",
    "== VST3 SDK (Steinberg, JUCE) ==",
    "== OpenGL headers (GLEW, Mesa and Khronos, JUCE juce_opengl) ==",
    "== Blade Type of DLL Interface for Lame encoder (LGPL 2 or later, FxSound AudioPassthru) ==",
    "== beacn-lib (MIT) ==",
    "== FxSound virtual audio driver 14.1.0.0 ==",
]

# A heading over an empty section must not pass.
THIRD_PARTY_LINES = ["Milan Ikits", "2008-2018 The Khronos Group Inc.",
                     "https://github.com/fxsound2/fxsound-driver (tag v14.1.0.0)", "Credit: FxSound LLC.",
                     "MICROSOFT LIMITED PUBLIC LICENSE version 1.1",
                     "By using or distributing this program, you agree to these terms for the Microsoft code."]

# The signed FxSound driver package: raw bytes, because a changed line end breaks it.
DRIVER_FILES = {
    "fxvad.inf": "ba175cfddd91b87bdda3f1df2a70249e1742e846b843381eb0438b70f91a110a",
    "fxvad.sys": "425629b6309000013e8cd1a9b827bee365d21c9f743873aadd0c3bc96a999d2a",
    "fxvadntamd64.cat": "25c8dae186155d20f74feedefb4f84161e4215925b8fd0c898f68f3e50ebcd7d",
    "LICENSE": "6f1e622c82a380075843bb084a7ec3b1f1d12a4a02526d75e78b0924a860aa75",
    "license.rtf": "77b42c31c00e37c3d090287104dddda02b265fb117ce9426506ff6bfee38730a",
}

def check_driver(folder, names=()):
    """Problems of one driver folder. names are further files that must be there; fxdevcon must not be."""
    folder = pathlib.Path(folder)
    problems = []
    for name, expected in DRIVER_FILES.items():
        path = folder / name
        if not path.is_file():
            problems.append("missing driver file: " + name)
        elif hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            problems.append("altered driver file: " + name)
    problems += ["missing driver file: " + name for name in names if not (folder / name).is_file()]
    if folder.is_dir():
        problems += ["unexpected driver file: " + p.name for p in folder.iterdir() if p.name.lower().startswith("fxdevcon")]
    return problems

def notice_hash(data):
    """SHA-256 of notice bytes with CRLF read as LF."""
    return hashlib.sha256(data.replace(b"\r\n", b"\n")).hexdigest()


def check_third_party(data):
    """Return problems for the combined third-party notices bytes (None = file missing)."""
    if data is None:
        return ["missing: " + THIRD_PARTY]
    text = data.decode("utf-8", "replace")
    problems = ["missing notice heading: " + h for h in THIRD_PARTY_HEADINGS if h not in text]
    problems += ["missing notice line: " + n for n in THIRD_PARTY_LINES if n not in text]
    return problems

def check_notices(root, files=None):
    """Return a list of missing/altered notices; files permits deterministic in-memory checks."""
    root = pathlib.Path(root)
    problems = []
    for name, expected_hash in EXPECTED.items():
        if files is not None:
            data = files.get(name)
        else:
            try:
                data = (root / name).read_bytes()
            except OSError:
                data = None
        if data is None:
            problems.append("missing: " + name)
        elif notice_hash(data) != expected_hash:
            problems.append("altered: " + name)
    if files is not None:
        problems += check_third_party(files.get(THIRD_PARTY))
    else:
        try:
            tp = (root / THIRD_PARTY).read_bytes()
        except OSError:
            tp = None
        problems += check_third_party(tp)
    return problems

def self_check(package):
    """Prove actual notice bytes pass and missing/altered in-memory controls fail."""
    source = pathlib.Path(__file__).resolve().parents[1]
    archive = source / "dependencies/JUCE-6.1.6.zip"
    if archive.is_file():
        with ZipFile(archive) as bundled:
            juce_notice = bundled.read("LICENSE.md")
    else:
        juce_notice = (pathlib.Path(package) / "LICENSE.md").read_bytes()
    files = {
        "LICENSE": (source / "LICENSE").read_bytes(),
        "GPL-3.0.txt": (source / "GPL-3.0.txt").read_bytes(),
        "Mix-Create-LICENSE.txt": (source / "engine/Mix-Create-LICENSE.txt").read_bytes(),
        "LICENSE.md": juce_notice,
        "assets/Barlow-OFL.txt": (source / "assets/Barlow-OFL.txt").read_bytes(),
        "assets/BarlowCondensed-OFL.txt": (source / "assets/BarlowCondensed-OFL.txt").read_bytes(),
        THIRD_PARTY: (pathlib.Path(package) / THIRD_PARTY).read_bytes(),
    }
    assert check_notices(".", files) == []
    for name in EXPECTED:
        lf = files[name].replace(b"\r\n", b"\n")
        for ending in (b"\n", b"\r\n"):
            variant = lf.replace(b"\n", ending)
            assert check_notices(".", {**files, name: variant}) == []
            changed = (b"#" if variant[:1] != b"#" else b"!") + variant[1:]
            assert check_notices(".", {**files, name: changed}) == ["altered: " + name]
    missing = dict(files)
    del missing["LICENSE"]
    assert "missing: LICENSE" in check_notices(".", missing)
    altered = dict(files)
    altered["LICENSE"] += b"\n altered-control"
    assert "altered: LICENSE" in check_notices(".", altered)
    gone = dict(files)
    del gone[THIRD_PARTY]
    assert "missing: " + THIRD_PARTY in check_notices(".", gone)
    for heading in THIRD_PARTY_HEADINGS:
        cut = dict(files)
        cut[THIRD_PARTY] = files[THIRD_PARTY].replace(heading.encode(), b"")
        assert "missing notice heading: " + heading in check_notices(".", cut)
    for line in THIRD_PARTY_LINES:
        cut = {**files, THIRD_PARTY: files[THIRD_PARTY].replace(line.encode(), b"")}
        assert "missing notice line: " + line in check_notices(".", cut)

def check_output_guard(script=None):
    """build.ps1 cleans only its default output folder. An empty offline folder stops it before any build."""
    script = script or pathlib.Path(__file__).resolve().parents[1] / "scripts/build.ps1"
    with tempfile.TemporaryDirectory() as temp:
        repo = pathlib.Path(temp).resolve() / "repo"
        (repo / "scripts").mkdir(parents=True)
        shutil.copy(script, repo / "scripts/build.ps1")
        no_dependencies = repo / "no-dependencies"
        no_dependencies.mkdir()

        def run(folder, *arguments):
            folder.mkdir(parents=True)
            for name in ("ezSound.exe", "personal.txt"):
                (folder / name).write_text("keep")
            done = subprocess.run(
                ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(repo / "scripts/build.ps1"),
                 "-BuildRoot", str(repo / "build"), "-OfflineDependencies", str(no_dependencies), *arguments],
                capture_output=True, text=True, timeout=60)
            assert done.returncode, "the build must stop in this fixture"
            return done.stderr, sorted(p.name for p in folder.iterdir())

        custom = repo / "custom"
        error, left = run(custom, "-Output", str(custom))
        assert left == ["ezSound.exe", "personal.txt"], "build.ps1 deleted files from a custom output folder: %s" % left
        assert "Refusing output folder" in error, error
        error, left = run(repo / "dist/ezSound")
        assert left == [], "build.ps1 did not clean its default output folder: %s" % left

def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: package_notices.py PACKAGE_DIRECTORY")
    self_check(sys.argv[1])
    package = pathlib.Path(sys.argv[1])
    with ZipFile(package / "ezSound-source.zip") as bundled:
        if bundled.read(THIRD_PARTY) != (package / THIRD_PARTY).read_bytes():
            raise SystemExit("Package and source ZIP third-party notices differ")
    check_output_guard()
    problems = check_notices(sys.argv[1])
    problems += check_driver(package / "driver", ("README.md", "ezSound-eq-driver.exe"))
    with ZipFile(package / "ezSound-source.zip") as bundled:
        inside = set(bundled.namelist())
        problems += ["source ZIP lacks " + name for name in
                     ["drivers/fxsound/win10-x64/" + n for n in (*DRIVER_FILES, "README.md")]
                     + ["tools/eqdriver-setup/setup.cpp", "tools/eqdriver-setup/windows_backend.cpp"]
                     if name not in inside]
        problems += ["source ZIP must not hold " + name for name in
                     ("dependencies/fxsound-source.zip", "dependencies/JUCE-6.1.6.zip") if name in inside]
    if problems:
        raise SystemExit("Package notice check failed: " + "; ".join(problems))
    print("All five packaged notices match the pinned contents and the combined notice has all eleven headings and the driver folder matches")

if __name__ == "__main__":
    main()
