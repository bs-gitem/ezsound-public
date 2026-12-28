"""Scan exported paths and bytes, including nested ZIP members, for retired names."""
import hashlib
from io import BytesIO
import json
import shutil
from pathlib import Path
from zipfile import ZipFile, is_zipfile

NAMES = ("beacn", "Mix Create", "Mix-Create", "MixCreate")
ENCODINGS = ("ascii", "utf-16-le", "utf-16-be")
NEEDLES = tuple((encoding, name.lower().encode(encoding))
                for encoding in ENCODINGS for name in NAMES)
OVERLAP = max(len(needle) for _, needle in NEEDLES) - 1
BLOCK = 1024 * 1024

def byte_matches(stream):
    """Yield encoding and absolute offset, even across a read boundary."""
    head = stream.read(BLOCK)
    base = 0
    while head:
        tail = stream.read(BLOCK)
        data = (head + tail[:OVERLAP]).lower()
        for encoding, needle in NEEDLES:
            offset = data.find(needle)
            while 0 <= offset < len(head):
                yield encoding, base + offset
                offset = data.find(needle, offset + 1)
        base += len(head)
        head = tail


def scan_stream(scope, path, stream, allowed, depth=0):
    if depth > 8:
        raise ValueError(f"ZIP nesting exceeds scan limit: {path}")
    is_zip = stream.read(4) in (b"PK\x03\x04", b"PK\x05\x06", b"PK\x07\x08") or path.lower().endswith(".zip")
    stream.seek(0)
    hits = [("path", offset) for _, offset in byte_matches(BytesIO(path.encode("utf-8")))]
    if not is_zip:
        hits.extend(byte_matches(stream))
    if hits and (scope, path) in allowed:
        stream.seek(0)
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
        hits = [hit for hit in hits if (*hit, digest) not in allowed[scope, path]]
    for encoding, offset in sorted(set(hits)):
        yield scope, path, encoding, offset
    if is_zip or path.lower().endswith(".zip"):
        with ZipFile(stream) as archive:
            if not path and not any(not member.is_dir() for member in archive.infolist()):
                raise ValueError(f"Empty source export: {scope}")
            for member in archive.infolist():
                name = member.filename.replace("\\", "/")
                inner = f"{path}!/{name}" if path else name
                if member.is_dir():
                    if list(byte_matches(BytesIO(inner.encode("utf-8")))):
                        yield scope, inner, "directory path", 0
                    continue
                with archive.open(member) as child:
                    yield from scan_stream(scope, inner, child, allowed, depth + 1)


def scan(scope, root, allowed):
    if root.is_file():
        with root.open("rb") as stream:
            if not is_zipfile(stream):
                raise ValueError(f"Expected a ZIP source export: {scope}")
            stream.seek(0)
            # Scan the members of a source export with paths relative to its root.
            yield from scan_stream(scope, "", stream, allowed)
        return
    if not root.is_dir() or not any(root.iterdir()):
        raise ValueError(f"Missing or empty scan input: {scope}")
    for path in sorted(root.rglob("*")):
        if path.is_symlink() or path.is_junction():
            raise ValueError(f"Linked scan input: {path.relative_to(root)}")
        if path.is_file():
            with path.open("rb") as stream:
                yield from scan_stream(scope, path.relative_to(root).as_posix(), stream, allowed)
        elif path.is_dir():
            name = path.relative_to(root).as_posix()
            if any(byte_matches(BytesIO(name.encode("utf-8")))):
                yield scope, name, "directory path", 0


def load_allow_list(path):
    allowed = {}
    if path is None:
        return allowed
    for row in json.loads(path.read_text(encoding="utf-8")):
        scope, name = row["scope"], row["path"]
        digest, offset, encoding = row["sha256"], row["offset"], row["encoding"]
        if (scope not in ("source", "package") or encoding not in (*ENCODINGS, "path")
                or not isinstance(offset, int) or offset < 0 or len(digest) != 64
                or any(c not in "0123456789abcdef" for c in digest)
                or row["purpose"] not in ("required notice", "loop protection", "scanner terms")
                or not isinstance(row["reason"], str) or not row["reason"].strip()):
            raise ValueError("Invalid AT-11 allow-list entry")
        allowed.setdefault((scope, name), set()).add((encoding, offset, digest))
    return allowed


def self_test(exe, work):
    """Plant two distinguishable controls in copies. Never launch the copied exe."""
    fixtures = work / "scan-controls"
    fixtures.mkdir()
    controls = ((Path(__file__).with_name("run_public.py"), fixtures / "control.py", NAMES[0], "ascii"),
                (exe, fixtures / "control.exe", NAMES[1], "utf-16-le"))
    expected = set()
    for source, copy, name, encoding in controls:
        shutil.copyfile(source, copy)
        with copy.open("ab") as stream:
            stream.write(b"\n\x00")
            offset = stream.tell()
            stream.write(name.swapcase().encode(encoding))
        expected.add(("control", copy.name, encoding, offset))
    observed = set(scan("control", fixtures, {}))
    if not expected <= observed:
        raise AssertionError("Name scanner self-test missed a planted ASCII or UTF-16 match")
