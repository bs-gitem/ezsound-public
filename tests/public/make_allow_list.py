"""Generate the AT-11 occurrence list from a clean Public package and source export.

reviewed_names.json pins the exact strings (ezSound.exe) and exact lines (other
files) that may hold a retired name. Offsets and file hashes come from the build.
"""
import argparse
from collections import Counter
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import sys
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from package_notices import EXPECTED, notice_hash
from scan_names import NAMES, scan


NOTICE_NAME = NAMES[2] + "-LICENSE.txt"
REVIEWED = Path(__file__).with_name("reviewed_names.json")
# The list holds the names, so AT-11 finds them in its exported copy too. That copy
# is accepted only when it equals the list this script reads.
SELF_PATH = "tests/public/reviewed_names.json"
SOURCE_ZIP = "ezSound-source.zip!/"
PRINTABLE = frozenset(range(0x20, 0x7f)) | {9, 10, 13}


def normalized(data):
    return data.replace(b"\r\n", b"\n")


def load_reviewed(path):
    """Return the pinned entry for every reviewed (scope, path)."""
    data = path.read_bytes()
    listed = json.loads(data)
    files = {}
    for scope in ("source", "package"):
        for name, entry in listed[scope].items():
            kind = "strings" if "strings" in entry else "lines"
            pins = {}
            for pin in entry[kind]:
                key = (pin.get("encoding", "ascii"), pin["text"])
                if (key in pins or type(pin["count"]) is not int or pin["count"] < 1
                        or not pin.get("reason", entry["reason"]).strip()):
                    raise ValueError(f"Invalid pinned entry for {name}")
                pins[key] = pin["count"]
            files[scope, name] = (entry["purpose"], entry["reason"], kind, pins)
    for (scope, name), entry in list(files.items()):
        if scope == "source":
            files["package", SOURCE_ZIP + name] = entry
    return files, normalized(data)


def read_file(root, path):
    outer, *members = path.split("!/")
    with ExitStack() as stack:
        stream = stack.enter_context((root / outer if root.is_dir() else root).open("rb"))
        if root.is_file():
            members.insert(0, outer)
        for member in members:
            archive = stack.enter_context(ZipFile(stream))
            matches = [entry for entry in archive.infolist()
                       if not entry.is_dir() and entry.filename.replace("\\", "/") == member]
            if len(matches) != 1:
                raise ValueError(f"Expected one ZIP member at {path}")
            stream = stack.enter_context(archive.open(matches[0]))
        return stream.read()


def printable_run(data, encoding, offset):
    """Return the start and text of the whole printable string around a hit."""
    size = 1 if encoding == "ascii" else 2
    low = 1 if encoding == "utf-16-be" else 0

    def printable(at):
        unit = data[at:at + size]
        return (at >= 0 and len(unit) == size and unit[low] in PRINTABLE
                and (size == 1 or unit[1 - low] == 0))

    start = end = offset
    while printable(start - size):
        start -= size
    while printable(end):
        end += size
    return start, data[start:end].decode(encoding).replace("\r\n", "\n")


def line_at(data, offset):
    start = data.rfind(b"\n", 0, offset) + 1
    end = data.find(b"\n", offset)
    line = data[start:len(data) if end < 0 else end].rstrip(b"\r")
    return start, line.removeprefix(b"\xef\xbb\xbf").decode("utf-8", "backslashreplace")


def check_scope(scope, root, files, trusted):
    """Return allow-list rows, unreviewed occurrences and stale pins for one input."""
    found = {}
    for _, path, encoding, offset in scan(scope, root, {}):
        found.setdefault(path, []).append((encoding, offset))
    rows, unexpected, stale = [], [], []
    seen = {}
    for path, hits in found.items():
        entry = files.get((scope, path))
        own_list = path == (SELF_PATH if scope == "source" else SOURCE_ZIP + SELF_PATH)
        if any(encoding == "directory path" for encoding, _ in hits):
            unexpected.append(f"{scope}/{path} (directory path): {path!a}")
            continue
        data = read_file(root, path)
        if own_list:
            if normalized(data) != trusted:
                unexpected.append(f"{scope}/{path}: differs from the pinned list in use")
                continue
            purpose, reason, kind, pins = ("scanner terms", "The pinned list of reviewed occurrences",
                                           None, {})
        elif entry:
            purpose, reason, kind, pins = entry
        else:
            purpose, reason, kind, pins = None, None, "lines", {}
        if entry and path.rsplit("/", 1)[-1] == NOTICE_NAME:
            if notice_hash(data) != EXPECTED[NOTICE_NAME]:
                raise ValueError(f"Standalone license notice does not match the pinned text: {path}")
        # One instance is one string or line, however many names or hits it holds.
        instances = {}
        for encoding, offset in hits:
            if own_list:
                continue
            if encoding == "path":
                if not entry:
                    unexpected.append(f"{scope}/{path} (path): {path!a}")
                continue
            # Little-endian text also reads as big-endian one byte earlier.
            if encoding == "utf-16-be" and ("utf-16-le", offset + 1) in hits:
                continue
            if kind == "lines" and encoding == "ascii":
                start, text = line_at(data, offset)
            else:
                start, text = printable_run(data, encoding, offset)
            instances[encoding, start] = text
        counts = Counter((encoding, text) for (encoding, _), text in instances.items())
        for (encoding, text), count in sorted(counts.items()):
            allowed = pins.get((encoding, text), 0)
            if count > allowed:
                unexpected.append(f"{scope}/{path} ({encoding}) found {count}, pinned {allowed}: {text!a}")
        seen[path] = counts
        if purpose:
            digest = hashlib.sha256(data).hexdigest()
            rows.extend(dict(scope=scope, path=path, encoding=encoding, offset=offset,
                             sha256=digest, purpose=purpose, reason=reason)
                        for encoding, offset in hits)
    for (pinned_scope, path), (_, _, _, pins) in files.items():
        if pinned_scope != scope:
            continue
        for (encoding, text), count in pins.items():
            present = seen.get(path, {}).get((encoding, text), 0)
            if present < count:
                stale.append(f"{scope}/{path} ({encoding}) found {present}, pinned {count}: {text!a}")
    return rows, unexpected, stale


def make_allow_list(source, package, reviewed=REVIEWED):
    files, trusted = load_reviewed(reviewed)
    rows, unexpected, stale = [], [], []
    for scope, root in (("source", source), ("package", package)):
        for total, part in zip((rows, unexpected, stale), check_scope(scope, root, files, trusted)):
            total.extend(part)
    for line in sorted(stale):
        print(f"Stale pinned entry: {line}")
    if unexpected:
        raise ValueError("Unreviewed AT-11 occurrences:\n" + "\n".join(sorted(unexpected)))
    return sorted(rows, key=lambda row: (row["scope"], row["path"], row["offset"], row["encoding"]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-export", type=Path, required=True)
    parser.add_argument("--package", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--reviewed", type=Path, default=REVIEWED,
                        help="Pinned list of reviewed strings and lines")
    args = parser.parse_args()
    output = args.out.resolve()
    if not args.package.is_dir():
        parser.error("--package must be the unpacked Public package")
    if any(output.is_relative_to(path.resolve()) for path in (args.source_export, args.package)):
        parser.error("Place the allow-list outside both scan inputs")
    try:
        rows = make_allow_list(args.source_export, args.package, args.reviewed)
        with output.open("x", encoding="utf-8") as stream:
            json.dump(rows, stream, indent=2)
            stream.write("\n")
    except (KeyError, OSError, ValueError) as exc:
        parser.exit(1, f"{exc}\n")
    print(f"Wrote {len(rows)} AT-11 occurrences to {output}")


if __name__ == "__main__":
    main()
