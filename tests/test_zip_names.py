"""No ZIP entry name may hold a backslash, in a ZIP or in a ZIP stored inside it.

usage: test_zip_names.py PACKAGE_DIRECTORY_OR_ZIP
"""
import io
import pathlib
import sys
import zipfile


def backslash_names(source, label):
    """Entry names with a backslash, as "zip: name". Reads nested ZIPs from memory."""
    found = []
    with zipfile.ZipFile(source) as archive:
        for info in archive.infolist():
            # orig_filename is the stored name; filename has backslashes already replaced on Windows.
            if "\\" in info.orig_filename:
                found.append("%s: %s" % (label, info.orig_filename))
            if info.filename.lower().endswith(".zip"):
                found += backslash_names(io.BytesIO(archive.read(info)), label + "/" + info.filename)
    return found


def self_check():
    def made(name, payload=b""):
        data = io.BytesIO()
        with zipfile.ZipFile(data, "w") as archive:
            info = zipfile.ZipInfo("placeholder")
            info.filename = name  # assigned after construction, which would rewrite the separator
            archive.writestr(info, payload)
        data.seek(0)
        return data

    assert backslash_names(made("a/b.txt"), "ok") == []
    assert len(backslash_names(made("a\\b.txt"), "outer")) == 1
    assert len(backslash_names(made("in.zip", made("a\\b.txt").getvalue()), "outer")) == 1


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: test_zip_names.py PACKAGE_DIRECTORY_OR_ZIP")
    self_check()
    target = pathlib.Path(sys.argv[1]).resolve()
    archives = [target] if target.is_file() else sorted(target.rglob("*.zip"))
    if not archives:
        raise SystemExit("FAIL zip-names: no ZIP in " + str(target))
    found = [hit for archive in archives for hit in backslash_names(archive, archive.name)]
    if found:
        raise SystemExit("FAIL zip-names: %d entry names hold a backslash, first: %s" % (len(found), found[0]))
    print("PASS zip-names: %d archive(s), no backslash in any entry name" % len(archives))


if __name__ == "__main__":
    main()
