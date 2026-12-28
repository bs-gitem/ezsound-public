#!/usr/bin/env python3
"""Update the embedded image libraries in the pinned EZ Sound JUCE dependency."""

import argparse
from hashlib import sha256
from io import BytesIO
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import tempfile
from urllib.request import urlopen

JUCE_COMMIT = "2f980209cc4091a4490bb1bafc5d530f16834e58"

ZLIB_DIR = "modules/juce_core/zip/zlib"
PNG_DIR = "modules/juce_graphics/image_formats/pnglib"
ZLIB_URL = "https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz"
PNG_URL = "https://codeload.github.com/pnggroup/libpng/tar.gz/refs/tags/v1.6.59"
ZLIB_SHA256 = "4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c"
PNG_SHA256 = "2540302a1844ad2b2b501977abecfa850f265f97b78f065a712ab4074a89f5b5"

JUCE_FILES = {
    "modules/juce_core/juce_core.h": "81f53ef8efa2ce9d9bfe9e0618942cdcedf39f3d500fce0ba87f23bbd303ec66",
    "modules/juce_core/juce_core.cpp": "6362fc54d020be4c935aebb7233d07f643709556ee4054a730cd50b0d54dcc32",
    "modules/juce_core/zip/juce_GZIPDecompressorInputStream.cpp": "4fd9e8a41f9048eea1d6627dce08fa1b32f062978bc3f2751d129d1c37f347c1",
    "modules/juce_graphics/juce_graphics.h": "7fee164ea9e5313d50b185b8929787eaaa8398b825c1cd1a5fe32f6e6bdeac8d",
    "modules/juce_graphics/juce_graphics.cpp": "8ae02a4664ed1a6fe23f70f8f5205c5282608a5707aac00c50b2f9c2bbbc68fc",
    "modules/juce_graphics/image_formats/juce_PNGLoader.cpp": "8ac24ffe76e6cfc107251dd696c16dd0620604bce3be68afb4f9d3d29b077046",
}
ORIGINAL_ZLIB = {
    "README": "365db9b693fda6c66ddd97d81ae3eb17be32c890909553973a77439d85900494",
    "adler32.c": "e93a71f01e8555e493bfe78f552773249c03fa182f7ea6fce2b6488f52f1a80d",
    "compress.c": "5e86a7f7ffc474d96bc7a9220adcab60665cda133400f6ba87c58aa188f2df07",
    "crc32.c": "e7309589df620b1e1b501bfefc405f7ed60d2d322e2e79fd996d34b6ab448151",
    "crc32.h": "b8252ca25db989e06910c09b031a328a18ab9c32fb3ab6e6f5c98c0e2b0089cb",
    "deflate.c": "cc74250cc57b54e0a6ff7cf584e1b3cec610922eaaad620c9c194e5115082f21",
    "deflate.h": "9bcdfe054e3f08254e6ed79f05e78f8691589c6b6dd8c39aaae9d2ec9ec167f8",
    "infback.c": "5d554b1be68ad6e7897e99eb010085f2e3fed75c050c506ad5cf30dc01116943",
    "inffast.c": "ce486ec1377f2753b86e71aeaf7dcfaec81abfc34cf4ae0d454d908317d78071",
    "inffast.h": "b338cc7381a11473014404298bc89c5c3d6d4f3f5bd4e5c7ca3a8c1c1216ad6a",
    "inffixed.h": "88a340c8e628d56682a99c3a9a38e44fafeb8b4c609e0df85ea17c66011e0f42",
    "inflate.c": "52924988b89bb3699ffb7feca66b62788142e27c4e85c57683abe90ac43ed8b2",
    "inflate.h": "678635326d873a10cf97f105825a0d47451e5450d5058bd3b8902da526ce7fde",
    "inftrees.c": "fe5fcf1b572a4f730a87f224e1ba8c1d3967182f6c0d4e6129f2220b5cfb7847",
    "inftrees.h": "0d9ae5ddf194a819509822c0e0630c218df4a22bd2a198519ad14f75fde5c945",
    "trees.c": "f847fe94d5d8445978d142869ccffa2aa3876b3aab4d78ab4a19bdd32b760926",
    "trees.h": "0c623274db201f70c76308dba0ee0ccf34266e08f98dea0b0399651a367e5828",
    "uncompr.c": "9bb0643a38dcd3a71de0330da0a0d89d21a7724eea8eda47508eacc5edf8ac05",
    "zconf.h": "c1c500f6aaf8004cccb175b6f707fc478bf38173bc1de73752619869b7a08a96",
    "zconf.in.h": "8c7f2180613586295a82881993cd4f746e2d42d1c127972716ae0f4d030b811d",
    "zlib.h": "bf76435e3ee78c524fa68cb75cd4248b14ddbd231cd8d8239986e7d2b880754c",
    "zutil.c": "85831d4da5fbbbf4917dc12326f89642680d365cdf08b61ffde6fd859913100e",
    "zutil.h": "09f24ea2d449d1fc3482faca5c173edc14c112bac1f1001c918b86c08ed99a64",
}
ORIGINAL_PNG = {
    "LICENSE": "bf5e22b9dce8464064ae17a48ea1133c3369ac9e1d80ef9e320e5219aa14ea9b",
    "libpng_readme.txt": "1eab1021fde3c5630f3f58b21c0ec5137565c9c5af9c07c4f1f4de16d6fbbd4b",
    "png.c": "076016c5c68222b59b3634bf4730dbf5e0d11825fb077e1fcebfff1802e9b41f",
    "png.h": "0b4713ebc682be4a03927198f20170b0b13fe7363e5d878f3ed6df20f8a80f61",
    "pngconf.h": "0ba884e89c5bfa8f86ad9286fedc4d26bb6f51f0dba7aaaf67e70baa6fd17a30",
    "pngdebug.h": "58941a11daeee436541b19684f711efc84354e9c36a3be274315a412be219e45",
    "pngerror.c": "eff6d2c20c58c2ace633aae6e2a0cafefc0a81c1e8f7a3717b0afcd1266af6e3",
    "pngget.c": "edee02d7d95d99a6ab94660c91d47b39f037f3ca3883f97eb7f8aff37a976661",
    "pnginfo.h": "87cb3efc4dcf22b46f2a01225d5c6eea7722753d85cb4e6f69cc48bb61b7687c",
    "pngmem.c": "9de067f559b202f63be02e26cc6bd6e320131727de5533eb51728b50af5c4b3b",
    "pngpread.c": "408d18c3226201a1fc6433fae88b9b28c5a2def2462dceb5b6952a787ed77282",
    "pngpriv.h": "d181c73e2941ac5078e024874e8808836c7e9de524accca47ff57d9b054d6a2a",
    "pngread.c": "04da40a295a22c6b151b91a20940d2a6d0f98287dcc548a10e4af24b82a595a7",
    "pngrio.c": "e82f31b39701aa872f9c38a66e98d3d58fa2c681e2d027543404d5e52312a92d",
    "pngrtran.c": "6a736e2461042c7ae583cad44c1bb6fa951fb13cc8da3c4f7b5c83b766e6e091",
    "pngrutil.c": "60fccdea9db5574a3783deaa1c7e55c4eaf63a2cf1e2cc183dfa3644b4276fe2",
    "pngset.c": "c05f540e61c84f448f0ebfdac21414f621788436ba83cff28b2624141b66a738",
    "pngstruct.h": "b972cfd6cf38a0f33e0edc47c5d11dff6979ea32a79318dcf872ca0c0076ecdb",
    "pngtrans.c": "7897d8e254c4a4d5b4531217bf91383c4f82ad542458efa9530acf56c9b3b39b",
    "pngwio.c": "c598db8a3d4232c23418199c047a784a735307dd655486fcb7d4edc34b753418",
    "pngwrite.c": "c8024698ffb538565afeb5615512dcc6e7205fcdae4f46afacc420e7cbda8cae",
    "pngwtran.c": "4a2d12ae441b33383f7ea30e90c7c3da8006b36629dffdc54de10dcd074e6b5a",
    "pngwutil.c": "433a3451e9398d3dd6af4ae10727ac62692b150cf785de21c4c919eb16c729f5",
}
OUTPUT_ZLIB_SHA256 = "ee846173e4dea552d2fc96beae829a95ce977231d989cc5cb1d0fbde68075940"
OUTPUT_PNG_SHA256 = "d801eb853c3d4d355902fd38f11c45248b0df80ff688c6bc2e84febaec28739d"


def digest(data):
    return sha256(data).hexdigest()


def lf(data):
    return data.replace(b"\r\n", b"\n")


def tree_digest(files):
    manifest = "".join(f"{digest(files[name])}  {name}\n" for name in sorted(files))
    return digest(manifest.encode("ascii"))


def verify_archive(path, data, expected_sha):
    actual = digest(data)
    if actual != expected_sha:
        raise ValueError(f"SHA-256 mismatch for {path.name}: expected {expected_sha}, got {actual}")

def archive_files(path, expected_sha, top_level, members):
    data = path.read_bytes()
    verify_archive(path, data, expected_sha)
    # Read only explicitly named regular members from the verified bytes.
    with tarfile.open(fileobj=BytesIO(data), mode="r:*") as archive:
        result = {}
        for name in members:
            member = archive.getmember(f"{top_level}/{name}")
            if not member.isfile():
                raise ValueError(f"Expected a regular archive member: {name}")
            with archive.extractfile(member) as stream:
                result[name] = lf(stream.read())
        return result


def replace_once(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"Unexpected upstream source near {old!r}")
    return source.replace(old, new, 1)


def cpp_linkage(source):
    for line in (b'extern "C" {', b"}"):
        old = b"#ifdef __cplusplus\n" + line + b"\n#endif"
        pattern = re.escape(old) + rb"(?: /\* __cplusplus \*/)?\n"
        source, count = re.subn(pattern, b"", source)
        if count != 1:
            raise ValueError(f"Unexpected upstream C linkage near {line!r}")
    return source


def mark_altered(source):
    return b"/* Altered for the EZ Sound JUCE 6.1.6 amalgamation. */\n" + source


def port_zlib(path):
    renamed = {"zconf.in.h": "zconf.h.in"}
    names = set(ORIGINAL_ZLIB) | {"LICENSE"}
    files = archive_files(path, ZLIB_SHA256, "zlib-1.4", {renamed.get(n, n) for n in names})
    files["zconf.in.h"] = files.pop("zconf.h.in")
    for name in ("zconf.h", "zconf.in.h"):
        guard = b"#define ZCONF_H\n"
        config = b"""
#define Z_PREFIX 1
#define ZLIB_CONST 1
#undef __MACTYPES__
#ifdef _MSC_VER
#  pragma warning (disable : 4131 4127 4244 4267)
#endif
"""
        files[name] = mark_altered(replace_once(files[name], guard, guard + config))
    files["zlib.h"] = mark_altered(cpp_linkage(files["zlib.h"]))
    for name, guard in (("inflate.h", b"JUCE_ZLIB_INFLATE_H"),
                        ("inftrees.h", b"JUCE_ZLIB_INFTREES_H")):
        files[name] = mark_altered(b"#ifndef " + guard + b"\n#define " + guard + b"\n" +
                                   files[name] + b"\n#endif\n")
    files["zutil.c"] = replace_once(
        files["zutil.c"], b'#ifndef Z_SOLO\n#  include "gzguts.h"\n#endif\n', b"")
    files["zutil.h"] = replace_once(
        files["zutil.h"], b"#if defined(MACOS)\n",
        b"#if defined(MACOS) || (defined(TARGET_OS_MAC) && TARGET_OS_MAC)\n")
    # The amalgamation excludes zlib's standalone debug and gzFile machinery.
    for name in ("zutil.h", "zutil.c"):
        files[name] = mark_altered(files[name].replace(b"#ifdef ZLIB_DEBUG\n", b"#if 0\n"))
    return files


def port_png(path):
    renamed = {"libpng_readme.txt": "README"}
    files = archive_files(path, PNG_SHA256, "libpng-1.6.59",
                          {renamed.get(n, n) for n in ORIGINAL_PNG} |
                          {"scripts/pnglibconf.h.prebuilt"})
    files["libpng_readme.txt"] = files.pop("README")
    config = files.pop("scripts/pnglibconf.h.prebuilt")
    settings = config.split(b"/* settings */\n")[1].split(b"/* end of settings */")[0]
    # JUCE supplies the feature switches before including png.h. Fill in new
    # settings from upstream defaults without overriding JUCE's values.
    supplements = [b"/* Settings for JUCE's inline pnglib configuration. */\n"]
    for setting in settings.splitlines():
        macro = setting.split()[1]
        supplements.append(b"#ifndef " + macro + b"\n" + setting + b"\n#endif\n")
    files["pnglibconf.h"] = mark_altered(b"".join(supplements))
    files["png.h"] = mark_altered(cpp_linkage(files["png.h"]))
    guard = b"""#ifndef PNGPRIV_H
#  define PNGPRIV_H
#else
#  error Duplicate inclusion of pngpriv.h; please check the libpng source files
#endif

#if defined(PNG_H) || defined(PNGCONF_H) || defined(PNGLCONF_H)
#  error This file must not be included by applications; please include <png.h>
#endif
"""
    private = replace_once(cpp_linkage(files["pngpriv.h"]), guard,
                           b"#ifndef PNGPRIV_H\n#define PNGPRIV_H\n")
    files["pngpriv.h"] = mark_altered(private + b"\n#endif /* PNGPRIV_H */\n")
    files["pngstruct.h"] = mark_altered(replace_once(
        files["pngstruct.h"], b'#include "zlib.h"\n',
        b'#if ! JUCE_INCLUDE_ZLIB_CODE\n#  include "zlib.h"\n#endif\n'))
    # New upstream file-local identifiers share a translation unit in JUCE.
    for name, prefix in (("pngpread.c", b"progressive"), ("pngwutil.c", b"write")):
        files[name] = mark_altered(re.sub(
            rb"\bpng_pass_(start|inc|ystart|yinc)\b",
            rb"png_" + prefix + rb"_pass_\1", files[name]))
    # JUCE forward-declares these helpers under their 1.6.37 names.
    helpers = (
        "expand_palette expand chop quantize gray_to_rgb unshift unpack rgb_to_gray "
        "compose gamma encode_alpha scale_16_to_8 expand_16 read_filler "
        "read_invert_alpha read_swap_alpha"
    )
    names = b"|".join(part.encode("ascii") for part in helpers.split())
    files["pngrtran.c"] = mark_altered(re.sub(
        rb"\bpng_do_(" + names + rb")\b", rb"png_read_transform_\1", files["pngrtran.c"]))
    # Keep JUCE's unused-value silencing in the alpha inversion branches.
    files["pngwtran.c"], count = re.subn(
        rb"(^ +\*dp += \(png_byte\)\(255 - \*\(sp\+\+\)\);\n +\}\n)( +\})",
        rb"\1            (void) dp;\n\2", files["pngwtran.c"], flags=re.MULTILINE)
    if count != 3:
        raise ValueError("Unexpected upstream PNG alpha inversion")
    files["pngwtran.c"] = mark_altered(files["pngwtran.c"])
    return files


def checked_directory(root, relative):
    target = root
    for part in Path(relative).parts:
        target /= part
        if target.is_symlink() or not target.is_dir():
            raise ValueError(f"Expected a JUCE directory: {target}")
    return target


def check_juce(root):
    if (root / ".git").exists():
        result = subprocess.run(
            ["git", "-C", str(root), "rev-parse", "--verify", "HEAD"],
            check=False, capture_output=True, text=True,
        )
        if result.returncode or result.stdout.strip() != JUCE_COMMIT:
            raise ValueError(f"Unknown JUCE revision, expected {JUCE_COMMIT}")
    for name, expected in JUCE_FILES.items():
        relative = Path(name)
        file = checked_directory(root, relative.parent) / relative.name
        if file.is_symlink() or not file.is_file() or digest(lf(file.read_bytes())) != expected:
            raise ValueError(f"Unknown JUCE source at {name}, expected JUCE 6.1.6")


def planned_writes(directory, original, output):
    present = {file.name for file in directory.iterdir()}
    if missing := set(original) - present:
        raise ValueError(f"Missing JUCE library files in {directory}: {', '.join(sorted(missing))}")
    if extra := present - set(output):
        raise ValueError(f"Unknown JUCE library files in {directory}: {', '.join(sorted(extra))}")
    for name, data in output.items():
        file = directory / name
        if name in present:
            if file.is_symlink() or not file.is_file():
                raise ValueError(f"Expected a regular JUCE library file: {file}")
            current = lf(file.read_bytes())
            if current == data:
                continue
            if digest(current) != original.get(name):
                raise ValueError(f"Unknown JUCE library content: {file}")
        yield file, data


def atomic_write(file, data, *, temp_dir=None):
    with tempfile.NamedTemporaryFile(dir=temp_dir or file.parent.parent, delete=False) as stream:
        temp = Path(stream.name)
        try:
            stream.write(data)
            stream.close()
            temp.replace(file)
        finally:
            temp.unlink(missing_ok=True)


def update(juce, zlib, png):
    check_juce(juce)
    libraries = (
        (ZLIB_DIR, ORIGINAL_ZLIB, port_zlib(zlib), OUTPUT_ZLIB_SHA256),
        (PNG_DIR, ORIGINAL_PNG, port_png(png), OUTPUT_PNG_SHA256),
    )
    writes = []
    for relative, original, output, expected in libraries:
        if tree_digest(output) != expected:
            raise ValueError(f"Generated library failed SHA-256 check for {relative}")
        directory = checked_directory(juce, relative)
        writes.extend(planned_writes(directory, original, output))
    for file, data in writes:
        atomic_write(file, data)
    for relative, _, output, expected in libraries:
        directory = juce / relative
        actual = tree_digest({name: lf((directory / name).read_bytes()) for name in output})
        if actual != expected:
            raise ValueError(f"Installed library failed SHA-256 check for {relative}")
        print(f"{relative} SHA-256 {actual}")
    print(f"Updated {len(writes)} files." if writes else "Already up to date.")


def ensure_archive(path, url, expected_sha):
    if path.exists():
        return
    with urlopen(url, timeout=60) as response:
        data = response.read()
    verify_archive(path, data, expected_sha)
    atomic_write(path, data, temp_dir=path.parent)


def update_notice(path, zlib, png):
    original = lf(path.read_bytes())
    licenses = (
        (b"== libpng (JUCE pnglib) ==",
         b"== libpng 1.6.59 (PNG Reference Library License) ==",
         archive_files(png, PNG_SHA256, "libpng-1.6.59", {"LICENSE"})["LICENSE"]),
        (b"== zlib (JUCE, header notice of zlib.h 1.2.3) ==",
         b"== zlib 1.4 (zlib License) ==",
         archive_files(zlib, ZLIB_SHA256, "zlib-1.4", {"LICENSE"})["LICENSE"]),
    )
    rule = b"=" * 72 + b"\n"
    for old, new, license_text in licenses:
        heading = rule + old + b"\n" + rule
        start = original.find(heading)
        if start < 0:
            if rule + new + b"\n" + rule + b"\n" + license_text.rstrip() + b"\n\n" in original:
                continue
            raise ValueError(f"Missing image library notice: {old.decode('ascii')}")
        end = original.index(rule + b"== ", start + len(heading))
        section = rule + new + b"\n" + rule + b"\n" + license_text.rstrip() + b"\n\n"
        original = original[:start] + section + original[end:]
    atomic_write(path, original, temp_dir=path.parent)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("juce", type=Path)
    parser.add_argument("archives", type=Path, help="folder with the two pinned release archives")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--download", action="store_true", help="download missing archives")
    mode.add_argument("--notice", type=Path, help="update a copy of the combined notice")
    args = parser.parse_args()
    zlib = args.archives / "zlib-1.4.tar.xz"
    png = args.archives / "libpng-1.6.59.tar.gz"
    try:
        if args.download:
            args.archives.mkdir(parents=True, exist_ok=True)
            ensure_archive(zlib, ZLIB_URL, ZLIB_SHA256)
            ensure_archive(png, PNG_URL, PNG_SHA256)
        if args.notice:
            update_notice(args.notice, zlib, png)
        else:
            update(args.juce, zlib, png)
    except (OSError, ValueError, tarfile.TarError, KeyError) as error:
        print(f"Image library update refused: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
