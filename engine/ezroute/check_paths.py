#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Verify the own-audio project file entries and their overlay sources."""
import argparse
from pathlib import Path, PureWindowsPath
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
PROJECT = "engine/fxsound/Project/FxSound_App.vcxproj"
NS = {"ms": "http://schemas.microsoft.com/developer/msbuild/2003"}
SHARED = {
    "ezroute/Route.cpp", "ezroute/Journal.cpp", "ezroute/WindowsRoute.cpp",
    "ezroute/WindowsSessions.cpp", "ezroute/Route.h", "ezroute/WindowsRoute.h",
    "ezroute/WindowsSessions.h", "ezroute/Wasapi.h", "ezroute/ChildProcess.h", "ezmixer/SoftMixer.cpp",
    "ezmixer/SoftMixer.h",
}


def check(root, expected):
    build = (root / "scripts/build.ps1").read_text(encoding="utf-8-sig")
    for overlay in {name.split("/")[0] for name in expected}:
        assert overlay in build, f"missing build overlay {overlay}"
    for file in (PROJECT, PROJECT + ".filters"):
        tree = ET.parse(root / file)
        items = set()
        for name in ("ClCompile", "ClInclude"):
            for item in tree.findall(f".//ms:{name}[@Include]", NS):
                parts = PureWindowsPath(item.get("Include")).parts
                if len(parts) != 4 or parts[:2] != ("..", "Source") or not parts[2].startswith("ez"):
                    continue
                if parts[2] not in {value.split("/")[0] for value in expected}:
                    continue
                entry = "/".join(parts[2:])
                assert entry not in items, f"duplicate project entry {entry}"
                assert (root / "engine" / entry).is_file(), f"missing overlay source {entry}"
                items.add(entry)
        assert items == expected, f"{file}: expected {sorted(expected)}, found {sorted(items)}"
    print(f"PASS {len(expected)} project and filter entries; every overlay source exists")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT)
    args = parser.parse_args()
    expected = set(SHARED)
    check(args.root, expected)


if __name__ == "__main__":
    main()
