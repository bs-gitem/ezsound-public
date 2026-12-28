"""Validate the EZS-041 offscreen captures and the separate guest peer evidence."""
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import stat
import subprocess
import sys


def fixture_env(root: Path) -> dict[str, str]:
    if not root.is_absolute():
        raise ValueError("Fixture root must be absolute")
    original = Path(os.environ["APPDATA"]).resolve(strict=True)
    root = root.resolve()
    if original == root or original in root.parents or root in original.parents:
        raise ValueError("Fixture root is inside the original APPDATA")
    env = os.environ.copy()
    env.update(
        EZS041_FIXTURE="1",
        EZS041_FIXTURE_ROOT=str(root),
        EZS041_ORIGINAL_APPDATA=str(original),
    )
    for key, directory in {
        "EZSOUND_DATA_DIR": "data",
        "APPDATA": "roaming",
        "LOCALAPPDATA": "local",
        "TEMP": "temp",
        "TMP": "temp",
    }.items():
        folder = root / directory
        folder.mkdir(parents=True, exist_ok=True)
        if folder.resolve() != folder:
            raise ValueError(f"Fixture path resolves outside its declared path: {folder}")
        env[key] = str(folder)
    return env


def sha256_tree(root: Path) -> str:
    """Hash a sorted manifest of root existence, directories and regular files."""
    manifest: dict[str, str] = {}

    def scan(folder: Path) -> None:
        for path in folder.iterdir():
            info = path.lstat()
            relative = path.relative_to(root).as_posix()
            if getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                manifest[relative] = "reparse"
            elif stat.S_ISDIR(info.st_mode):
                manifest[relative] = "directory"
                scan(path)
            elif stat.S_ISREG(info.st_mode):
                manifest[relative] = hashlib.sha256(path.read_bytes()).hexdigest()

    try:
        info = root.lstat()
    except FileNotFoundError:
        manifest["."] = "absent"
    else:
        if getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError(f"Digest root is a reparse point: {root}")
        manifest["."] = "exists"
        scan(root)

    digest = hashlib.sha256()
    for key in sorted(manifest, key=lambda name: name.encode("utf-16-be")):
        digest.update(f"{json.dumps(key, ensure_ascii=False)} {manifest[key]}\n".encode("utf-8"))
    return digest.hexdigest()


def require(condition: bool, message: str) -> None:
    if not condition:
        raise ValueError(message)


def near(actual, expected, tolerance: int = 1) -> bool:
    return len(actual) == len(expected) and all(abs(a - b) <= tolerance for a, b in zip(actual, expected))


def by_id(record: dict) -> dict:
    elements = {item["semanticId"]: item for item in record["elements"]}
    require(len(elements) == len(record["elements"]), "Duplicate semantic ID")
    return elements


def assert_bounds(record: dict, expected: dict[str, tuple[int, int, int, int]]) -> None:
    elements = by_id(record)
    for name, bounds in expected.items():
        require(name in elements and near(elements[name]["bounds"], bounds),
                f"{name} bounds: expected {bounds}, received {elements.get(name)}")


def assert_hazard_band(image, record: dict, signal: dict, stripe: bool) -> None:
    x, y, _, _ = record["mic"]
    face = signal["stripFace"]   # the Signal Yellow strip face; its stripes are 85% textMain over it
    ink = signal["textMain"]
    target = tuple(round(.15 * background + .85 * foreground) for background, foreground in zip(face, ink))
    pixels = [image.getpixel((x + i, y + 5))[:3] for i in range(12, 128)]
    matches = [near(pixel, target, 2) for pixel in pixels]
    transitions = sum(a != b for a, b in zip(matches[1:-2], matches[2:-1]))
    if stripe:
        require(sum(matches) >= 35 and sum(near(pixel, face, 2) for pixel in pixels) >= 35
                and transitions >= 12, "Signal Yellow hazard band failed")
    else:
        require(not any(matches) and transitions == 0, "Cyberpunk contains hazard ink")


def assert_meter_style(record: dict) -> None:
    require(near(record["normalized"], (.90, .80), .002), "Mic lane levels differ from fixture")
    require(record["styleFallbacks"] == 0, "Unexpected meter style fallback")
    if record["theme"] == "cyberpunk":
        require(record["segments"] == [23, 23] and record["lit"] == [19, 16], "Cyberpunk segment projection")
    elif all(record["segments"]):
        lit = [int(count * level + .5) for count, level in zip(record["segments"], (.90, .80))]
        require(record["lit"] == lit, f"{record['theme']} segment projection")
    else:
        require(record["continuousGeometryVerified"], f"{record['theme']} continuous meter geometry")



def assert_focus_order(record: dict) -> None:
    forward = record["focusForward"]
    reverse = record["focusReverse"]
    require(forward == record["expectedFocusOrder"] and reverse == forward[::-1],
            "Keyboard traversal differs from the declared order")
    require(len(forward) == len(set(forward)), "Duplicate keyboard focus target")
    elements = by_id(record)
    require(all(elements[key]["enabled"] and elements[key]["focusable"] for key in forward),
            "Disabled or decorative item in keyboard traversal")


def assert_glass_pair(off, on, matte: dict, glass: dict) -> None:
    for field in ("theme", "edge", "glow", "surface"):
        require(matte[field] == glass[field], f"Glass changed {field}")
    assert_bounds(glass, {key: tuple(item["bounds"]) for key, item in by_id(matte).items()})
    sampled = []
    crops = []
    for image, record in ((off, matte), (on, glass)):
        x, y, width, height = record["mic"]
        sampled.append(image.getpixel((x + 30, y + 10))[:3])
        require(near(sampled[-1], record["stripHeader"], 2), "Mic header differs from its effective channel token")
        crops.append(hashlib.sha256(image.crop((x, y, x + width, y + height)).tobytes()).digest())
    require(crops[0] != crops[1] and any(abs(a - b) >= 8 for a, b in zip(*sampled)), "Glass has no visible effect")


def assert_routing(records: dict) -> None:
    top = records["EZS041-S03-routing-1672"]
    scrolled = records["EZS041-S03-routing-scrolled-1672"]
    for record in (top, scrolled):
        assert_bounds(record, {"routing.header": (236, 754, 1412, 30),
                               "routing.body": (236, 784, 1412, 125)})
        elements = by_id(record)
        groups = [item for key, item in elements.items() if key.startswith("routing.group.")]
        require(len(groups) == 3 and all(abs(item["bounds"][3] - 25) <= 1 for item in groups),
                "Routing group count or heights differ")
        rows = [item for item in elements.values() if item["semanticId"].startswith("routing.row.")
                and item["parentId"] == "routing.body"]
        require(len(rows) == 12 and all(abs(item["bounds"][3] - 28) <= 1 for item in rows),
                "Routing data row count or heights differ")
        if record is top:
            visible = sorted((item for item in rows if item["visibleRect"][3] > 0), key=lambda item: item["bounds"][1])
            require(near([item["visibleRect"][3] for item in visible], (28, 28, 19)),
                    "Expected two full routing rows and 19 pixels of the third")
        for row in rows:
            key = row["semanticId"]
            require(not elements[f"{key}.input"]["focusable"], f"{key} Input is editable")
            if key.casefold().endswith(".exe"):
                require(not any(elements[f"{key}.{bus}"]["enabled"] for bus in ("personal", "audience")),
                        f"{key} has editable sends")
    require(records["routingChangedSendCount"] == 1, "Routing edit changed more or less than one canonical send")
    app_group = by_id(scrolled)["routing.group.2"]
    require(app_group["visibleRect"][3] > 0, "Scrolled routing capture does not show Applications")



# Window bounds of the reference mixer capture. The self-test moves each one and needs a failure.
MIXER_BOUNDS = {
    "minimize": (1534, 0, 46, 32), "maximize": (1580, 0, 46, 32), "close": (1626, 0, 46, 32),
    "rail": (0, 32, 213, 909), "mascot": (1628, 903, 36, 36),
}


def assert_public_rack(record: dict) -> None:
    elements = by_id(record)
    slots = sorted(key for key in elements if key.startswith("chrome.channelSlot.") and key.count(".") == 2)
    require(slots == [f"chrome.channelSlot.{i}" for i in range(5)], "Expected all five source strips")
    focus = record["focusForward"] + record["focusReverse"]
    require(not any(key == "chrome.profileCard" or key.startswith(("profiles.", "profile."))
                    for key in (*elements, *focus)), "Found a mixer profile control or focus stop")
    require(record["rackHorizontalScroll"] is False, "Public rack scrolls sideways")
    rack_x, rack_y, rack_width, rack_height = record["rackVisibleBounds"]
    scale = record["rackScale"]
    inset, gap = (int(unit * scale + .5) for unit in (7, 16))
    widths = []
    right = rack_x + inset - gap
    for key in slots:
        item = elements[key]
        x, y, width, height = item["bounds"]
        require(width > 0 and height > 0 and item["visibleRect"] == item["bounds"], f"{key} is clipped")
        require(x == right + gap and rack_y <= y < y + height <= rack_y + rack_height,
                f"{key} has the wrong gap or position")
        widths.append(width)
        right = x + width
    require(right + inset == rack_x + rack_width and max(widths) - min(widths) <= 1,
            "The five strips do not share the full rack width evenly")


def assert_offscreen(records: dict, shots: Path) -> None:
    from PIL import Image

    mixer = records["EZS041-S01-assignments-1672"]
    require((mixer["width"], mixer["height"]) == (1672, 941), "Reference frame size")
    assert_bounds(mixer, MIXER_BOUNDS)
    elements = by_id(mixer)
    assert_public_rack(mixer)
    require(sum(key.startswith("assignments.app.") for key in elements) == 5, "Expected five application rows")
    meter_checks = records["meterChecks"]
    require(all(meter_checks[key] for key in ("freshAt249Ms", "staleAt250Ms", "oldGenerationRejected",
                                               "clipClears", "holdsOneSecond", "releaseAt11_76DbPerSecond",
                                               "distinctOutputPeaks")),
            "Meter expiry, generation or ballistics mismatch")
    require(records["meterLabels"] == ["Silent", "Off", "Muted", "Stale", "Unavailable"],
            "Meter accessibility labels differ")
    themes = {name: item for name, item in records.items() if name.startswith("EZS041-theme-")}
    require(len(themes) == 13, "Expected exactly 13 theme captures")
    bounds = {key: tuple(item["bounds"]) for key, item in elements.items()}
    for name, record in themes.items():
        require(name == f"EZS041-theme-{record['theme']}-1672", f"{name} records the wrong theme")
        assert_meter_style(record)
        assert_bounds(record, bounds)
        require(record["textContrast"] >= 4.5, f"Panel text contrast below 4.5:1 for {record['theme']}")
        with Image.open(shots / f"{name}.png") as image:
            require(image.size == (1672, 941), f"{name} image dimensions differ")
            for xy, token in (((1658, 120), "windowToken"), ((32, 815), "panelToken")):
                require(near(image.getpixel(xy)[:3], record[token], 2), f"{name} {token} sample differs")
    signal = themes["EZS041-theme-signal-yellow-1672"]
    for theme in ("cyberpunk", "signal-yellow"):
        name = f"EZS041-theme-{theme}-1672"
        with Image.open(shots / f"{name}.png") as image:
            assert_hazard_band(image, themes[name], signal, theme == "signal-yellow")
    names = ("EZS041-glass-off-1672", "EZS041-glass-on-1672")
    with Image.open(shots / f"{names[0]}.png") as matte, Image.open(shots / f"{names[1]}.png") as glass:
        assert_glass_pair(matte, glass, records[names[0]], records[names[1]])
    for name, width, height in (("compact-835", 835, 640), ("legacy-1160", 1160, 778)):
        record = records[f"EZS041-{name}"]
        require((record["width"], record["height"], record["dpi"]) == (width, height, 96)
                and abs(record["scale"] - .8) <= .001, f"{name} bounds, scale or DPI")
        compact = by_id(record)
        assert_public_rack(record)
        for key in ("mascot",):
            require(key in compact, f"{name} is missing {key}")
    wide = records["EZS041-wide-1672"]
    require((wide["width"], wide["height"], wide["dpi"]) == (1672, 940, 96), "Wide frame size")
    assert_public_rack(wide)
    for name in ("EZS041-wide-1672",
                 "EZS041-meter-silence-1672", "EZS041-meter-active-1672"):
        require(name in records and (shots / f"{name}.png").is_file(), f"Missing {name}")


# Native rows the ezs041-check capture cannot make: they need a real peer window (EZS-047 ruling 3).
NATIVE_ROWS = {
    "EZS041-legacy-144dpi": "needs a 150% (144 DPI) display; the laptop desktop is 125% (120 DPI)",
    "EZS041-peer-window-1672": "needs a native peer-window capture path in the ezs041-check dispatcher (Main.cpp, other lane)",
}


def validate(shots: Path, *, offscreen_only: bool = False) -> None:
    records = json.loads((shots / "layout.json").read_text(encoding="utf-8-sig"))
    assert_offscreen(records, shots)
    if offscreen_only:
        return
    for name in ("compact-835", "legacy-1160", "legacy-144dpi"):
        key = f"EZS041-{name}"
        if key not in records and key in NATIVE_ROWS:
            print(f"SKIP {key}: {NATIVE_ROWS[key]}")   # a visible skip, never a silent pass
            continue
        record = records[key]
        if name == "legacy-144dpi":
            require((record["width"], record["height"], record["dpi"]) == (1740, 1167, 144)
                    and abs(record["scale"] - .8) <= .001, "144 DPI dimensions or scale differ")
        assert_focus_order(record)
    name = "EZS041-peer-window-1672"
    if name not in records and name in NATIVE_ROWS:
        print(f"SKIP {name}: {NATIVE_ROWS[name]}")
        return
    require(name in records and (shots / f"{name}.png").is_file(), f"Missing {name}")


def synthetic_records() -> tuple[dict, dict[str, tuple[int, int, int]]]:
    """One internally consistent layout.json plus the PNG fill colour of every capture."""
    def item(key, bounds, parent="", visible=None, enabled=True, focusable=True, text=""):
        return {"semanticId": key, "bounds": list(bounds), "parentId": parent,
                "visibleRect": list(visible if visible is not None else bounds),
                "enabled": enabled, "focusable": focusable, "text": text}

    elements = [item(key, bounds) for key, bounds in MIXER_BOUNDS.items()]
    elements += [item(f"assignments.app.{i}", (240, 710 + 20 * i, 300, 18)) for i in range(5)]
    records: dict = {"EZS041-S01-assignments-1672": {"width": 1672, "height": 941, "elements": elements}}
    colours: dict[str, tuple[int, int, int]] = {}

    def routing(scrolled: bool) -> dict:
        rows = [item(f"routing.row.{i}{'.exe' if i == 0 else ''}", (236, 784 + 28 * i, 1412, 28), "routing.body",
                     (236, 784 + 28 * i, 1412, (28, 28, 19)[i] if i < 3 else 0)) for i in range(12)]
        parts = []
        for row in rows:
            key = row["semanticId"]
            parts.append(item(f"{key}.input", row["bounds"], key, focusable=False))
            if key.endswith(".exe"):
                parts += [item(f"{key}.{bus}", row["bounds"], key, enabled=False) for bus in ("personal", "audience")]
        groups = [item(f"routing.group.{i}", (236, 784, 1412, 25), "routing.body", (236, 784, 1412, 25))
                  for i in range(3)]
        return {"elements": [item("routing.header", (236, 754, 1412, 30)),
                             item("routing.body", (236, 784, 1412, 125))] + groups + rows + parts}

    records["EZS041-S03-routing-1672"] = routing(False)
    records["EZS041-S03-routing-scrolled-1672"] = routing(True)
    records["routingChangedSendCount"] = 1

    def public_rack(width, height):
        scale = .56 if width == 835 else .69 if width == 1160 else 1.
        inset, gap = (int(unit * scale + .5) for unit in (7, 16))
        rack_x, rack_y, rack_width, rack_height = 219, 100, width - 225, height - 134
        strip_budget = rack_width - 2 * inset - 4 * gap
        strips = []
        for i in range(5):
            left, right = i * strip_budget // 5, (i + 1) * strip_budget // 5
            strips.append(item(f"chrome.channelSlot.{i}", (rack_x + inset + i * gap + left,
                               rack_y, right - left, int(503 * scale))))
        return {"rackVisibleBounds": [rack_x, rack_y, rack_width, rack_height],
                "rackHorizontalScroll": False, "rackScale": scale, "focusForward": [], "focusReverse": [],
                "elements": strips}
    rack = public_rack(1672, 941)
    elements.extend(rack.pop("elements"))
    records["EZS041-S01-assignments-1672"].update(rack)
    records["EZS041-wide-1672"] = {"width": 1672, "height": 940, "dpi": 96, **public_rack(1672, 940)}
    records["meterChecks"] = {key: True for key in ("freshAt249Ms", "staleAt250Ms", "oldGenerationRejected",
                                                     "clipClears", "holdsOneSecond", "releaseAt11_76DbPerSecond",
                                                     "distinctOutputPeaks")}
    records["meterLabels"] = ["Silent", "Off", "Muted", "Stale", "Unavailable"]
    panel, ink, window = (30, 30, 30), (250, 250, 250), (10, 20, 30)
    for i in range(13):
        theme = ("cyberpunk", "signal-yellow")[i] if i < 2 else f"theme-{i}"
        name = f"EZS041-theme-{theme}-1672"
        records[name] = {"theme": theme, "elements": elements, "normalized": [.90, .80], "styleFallbacks": 0,
                         "segments": [23, 23] if theme == "cyberpunk" else [0, 0],
                         "lit": [19, 16], "continuousGeometryVerified": True, "textContrast": 7.0,
                         "windowToken": list(window), "panelToken": list(panel), "mic": [100, 200, 130, 40],
                         "panel": list(panel), "stripFace": list(panel), "textMain": list(ink)}
        colours[name] = window
    for name, width, height in (("compact-835", 835, 640), ("legacy-1160", 1160, 778)):
        record = {"width": width, "height": height, "dpi": 96, "scale": .8}
        record.update(public_rack(width, height))
        record["elements"].append(item("mascot", (10, 10, 50, 50)))
        records[f"EZS041-{name}"] = record
    for name, fill in (("EZS041-glass-off-1672", (40, 40, 40)), ("EZS041-glass-on-1672", (90, 90, 90))):
        records[name] = {"theme": "glass", "edge": 1, "glow": 2, "surface": 3, "mic": [100, 200, 130, 40],
                         "panel": list(fill), "stripHeader": list(fill), "elements": elements}
        colours[name] = fill
    for name in ("EZS041-meter-silence-1672", "EZS041-meter-active-1672",
                 ):
        records[name] = {}
        colours[name] = window
    colours["EZS041-wide-1672"] = window
    return records, colours


def write_synthetic(folder: Path, mutate=None) -> None:
    """Write the synthetic layout.json and PNGs; `mutate` edits the records before they are saved."""
    from PIL import Image

    records, colours = synthetic_records()
    if mutate:
        mutate(records)
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "layout.json").write_text(json.dumps(records), encoding="utf-8")
    for name, colour in colours.items():
        size = (1672, 940) if name == "EZS041-wide-1672" else (1672, 941)
        image = Image.new("RGB", size, colour)
        if name.startswith("EZS041-theme-"):
            record = records[name]
            image.putpixel((32, 815), tuple(record["panelToken"]))
            if record["theme"] == "signal-yellow":
                x, y, _, _ = record["mic"]
                blend = tuple(round(.15 * a + .85 * b) for a, b in zip(record["panel"], record["textMain"]))
                for i in range(12, 128):
                    image.putpixel((x + i, y + 5), blend if (i // 4) % 2 else tuple(record["panel"]))
            else:
                x, y, _, _ = record["mic"]
                for i in range(12, 128):
                    image.putpixel((x + i, y + 5), tuple(record["panel"]))
        image.save(folder / f"{name}.png")


def shift(records: dict, name: str) -> None:
    found = next(item for item in records["EZS041-S01-assignments-1672"]["elements"] if item["semanticId"] == name)
    found["bounds"] = [found["bounds"][0] + 2, *found["bounds"][1:]]


MUTATIONS = {
    "profile-focus-stop": lambda records: records["EZS041-compact-835"]["focusForward"].append("profile.row.0"),
    "horizontal-scroll": lambda records: records["EZS041-legacy-1160"].update(rackHorizontalScroll=True),
    "unused-width": lambda records: records["EZS041-wide-1672"]["rackVisibleBounds"].__setitem__(2, 1450),
    "missing-strip": lambda records: records["EZS041-compact-835"]["elements"].pop(0),
    **{f"{name}-shifted-2px": (lambda records, name=name: shift(records, name)) for name in MIXER_BOUNDS},
}


def selftest(work: Path) -> int:
    """The validator must accept one good record (exit 0) and reject every mutation (exit 2)."""
    failures = []
    for name, mutate in ((None, None), *MUTATIONS.items()):
        folder = work / (name or "good")
        write_synthetic(folder, mutate)
        code = main(["test_ezs041_layout.py", "--validate-offscreen", str(folder)])
        expected = 0 if name is None else 2
        print(f"selftest {name or 'good'}: exit {code}, expected {expected}")
        if code != expected:
            failures.append(name or "good")
    if failures:
        print(f"SELFTEST FAIL: {failures}", file=sys.stderr)
        return 2
    print("PASS EZS-041 validator self-test")
    return 0


def main(argv: list[str]) -> int:
    if len(argv) in (2, 3) and argv[1] == "--selftest":
        import tempfile
        if len(argv) == 3:   # a kept folder lets one mutation be validated alone with --validate-offscreen
            return selftest(Path(argv[2]))
        with tempfile.TemporaryDirectory() as work:
            return selftest(Path(work))
    if len(argv) != 3:
        print("usage: test_ezs041_layout.py <absolute exe|--validate-offscreen> <absolute shots> | --selftest [absolute folder]", file=sys.stderr)
        return 2
    try:
        if argv[1] == "--validate-offscreen":
            shots = Path(argv[2])
            require(shots.is_absolute(), "Provide an absolute shots directory")
            validate(shots, offscreen_only=True)
            print("PASS EZS-041 offscreen assertions")
            return 0
        exe, shots = map(Path, argv[1:])
        require(exe.is_absolute() and exe.is_file() and shots.is_absolute(),
                "Provide an existing absolute executable and an absolute shots directory")
        real_settings = Path(os.environ["APPDATA"]) / "EZSound"
        env = fixture_env(shots.parent.parent)
        require(shots.resolve().is_relative_to(Path(env["EZSOUND_DATA_DIR"])),
                "Shots must be inside the fixture root's data folder")
        before = sha256_tree(real_settings)
        try:
            result = subprocess.run([str(exe), "--mixer", "ezs041-check", str(shots)], env=env, timeout=720)
        finally:
            after = sha256_tree(real_settings)
            print(f"Real settings SHA-256 before={before} after={after}")
            require(before == after, "Real settings digest changed")
        require(result.returncode == 0, f"Native fixture exit {result.returncode}")
        validate(shots)
    except (ValueError, KeyError, OSError, subprocess.TimeoutExpired) as error:
        print(f"EZS-041 fixture failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
