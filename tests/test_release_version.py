"""The package name, ProjectInfo versionString and the exe FileVersion must name one version.

usage: test_release_version.py PACKAGE_DIRECTORY [PACKAGE_NAME]
PACKAGE_NAME (a release tag or ZIP name) defaults to the folder name; a name without a version is accepted.
"""
import pathlib
import re
import subprocess
import sys

SOURCE = pathlib.Path(__file__).resolve().parents[1]


def problems(header, file_version, name):
    found = re.search(r'versionString\s*=\s*"([^"]+)"', header)
    if not found:
        return ["no versionString in JuceHeader.h"]
    version = found.group(1)
    result = []
    if file_version not in (version, version + ".0"):
        result.append("exe FileVersion %s is not versionString %s" % (file_version, version))
    result += ["package name %s is not versionString %s" % (name, version)
               for named in re.findall(r"\d+\.\d+\.\d+", name) if named != version]
    return result


def self_check():
    header = 'const char* const  versionString  = "1.2.3";'
    assert problems(header, "1.2.3.0", "ezSound") == []
    assert problems(header, "1.2.3.0", "ezSound-v1.2.3.zip") == []
    assert problems(header, "1.2.4.0", "ezSound")
    assert problems(header, "1.2.3.0", "v1.2.4")


def main():
    if len(sys.argv) not in (2, 3):
        raise SystemExit("usage: test_release_version.py PACKAGE_DIRECTORY [PACKAGE_NAME]")
    self_check()
    package = pathlib.Path(sys.argv[1]).resolve()
    exe = str(package / "ezSound.exe").replace("'", "''")
    file_version = subprocess.run(
        ["powershell", "-NoProfile", "-Command", "(Get-Item -LiteralPath '%s').VersionInfo.FileVersion" % exe],
        capture_output=True, text=True, timeout=60, check=True).stdout.strip()
    header = (SOURCE / "engine/fxsound/JuceLibraryCode/JuceHeader.h").read_text(encoding="utf-8-sig")
    found = problems(header, file_version, sys.argv[2] if len(sys.argv) == 3 else package.name)
    if found:
        raise SystemExit("FAIL release-version: " + "; ".join(found))
    print("PASS release-version: " + file_version)


if __name__ == "__main__":
    main()
