"""The project files parse and name no Gilroy font, and the asset credits match the icon files."""
import pathlib
import re
import sys
import xml.etree.ElementTree as ElementTree

ROOT = pathlib.Path(__file__).resolve().parent.parent
PROJECT = ROOT / "engine" / "fxsound" / "Project"


def credit_failures():
    """Every icon is either Lucide or one of the named EZ Sound icons, and no icon is a trademark sign."""
    text = (ROOT / "assets" / "DESIGN-ASSET-CREDITS.md").read_text(encoding="utf-8")
    icons = {path.stem for path in (ROOT / "assets" / "icons" / "lucide").glob("*.svg")}
    lucide = re.search(r"(\d+) Lucide [\d.]+ icons in icons/lucide", text)
    own = re.search(r"these (\d+) icons in icons/lucide, which are not Lucide files: ([^.]+)\.", text)
    if not lucide or not own:
        return ["the credits do not give the icon counts"]
    names = set(own[2].split(", "))
    failures = [f"the credits name a missing icon: {name}" for name in sorted(names - icons)]
    failures += [f"icon with a trademark sign: {name}" for name in sorted({"bluetooth", "usb"} & icons)]
    if (int(own[1]), int(lucide[1])) != (len(names), len(icons - names)):
        failures.append(f"the credits count {lucide[1]} + {own[1]} icons, the folder has "
                        f"{len(icons - names)} + {len(names)}")
    return failures


def main():
    failures = credit_failures()
    for name in ("FxSound_App.vcxproj", "FxSound_App.vcxproj.filters"):
        for item in ElementTree.parse(PROJECT / name).iter():
            if "gilroy" in item.get("Include", "").lower():
                failures.append(f"{name} names {item.get('Include')}")
    for failure in failures:
        print("FAIL:", failure)
    print("FAIL" if failures else "PASS", "project files")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
