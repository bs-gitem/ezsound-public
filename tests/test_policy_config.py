# SPDX-License-Identifier: AGPL-3.0-or-later
"""EZS-081: EZ Sound builds with its own engine/audiopassthru/include/PolicyConfig.h.

usage: test_policy_config.py             source checks, compile test_policy_config.cpp and run it; then each
                                         planted fault must turn it red (needs MSVC; no audio device is used)
       test_policy_config.py --source    only the source checks and their planted faults, no compiler
"""
import pathlib
import re
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
HEADER = ROOT / "engine/audiopassthru/include/PolicyConfig.h"
EXPORTER = ROOT / "scripts/export_public.py"     # not part of the released source

IDS = {
    "CPolicyConfigClient": "870af99c-171d-4f9e-af0d-e63df40c2bc9",
    "CPolicyConfigVistaClient": "294935ce-f637-4e7c-a41b-ab255460b862",
    "IPolicyConfig": "f8679f50-850a-41cf-9c72-430f290290c8",
    "IPolicyConfigVista": "568b9108-44bf-40b4-9006-86afe5b5a620",
}
# The table after the three IUnknown entries. "" is a placeholder.
SLOTS = {
    "IPolicyConfig": [""] * 11 + ["SetEndpointVisibility"],
    "IPolicyConfigVista": ["", "GetDeviceFormat", "SetDeviceFormat", "", "", "", "", "", "",
                           "SetDefaultEndpoint", "SetEndpointVisibility"],
}
SLOT_LINE = "    virtual HRESULT STDMETHODCALLTYPE unused1() = 0;\n"
# name -> (the source check that must fail, the compiled check that must fail; None = it does not compile)
FAULTS = {
    "one slot missing": ("slot order", "IPolicyConfig slot 14"),
    "one wrong id": ("wrong id", "wrong id: IPolicyConfigVista"),
    "header taken out of our tree": ("header is missing", None),
    "caller uses a placeholder": ("caller uses no declared method", ""),
}


def read(path):
    return path.read_text(encoding="utf-8-sig").replace("\r\n", "\n")


def planted(fault):
    """The header text with the fault in it; None = no header."""
    text = read(HEADER) if HEADER.is_file() else None
    if fault == "one slot missing":
        assert text.count(SLOT_LINE) == 2, "fault anchor changed: one slot missing"
        return text.replace(SLOT_LINE, "", 1)
    if fault == "one wrong id":
        old = IDS["IPolicyConfigVista"]
        assert text.count(old) == 1, "fault anchor changed: one wrong id"
        return text.replace(old, old[:-1] + "1")
    return None if fault == "header taken out of our tree" else text


def callers():
    """Every source file of ours that includes the header."""
    files = [path for folder in ("engine", "src") for path in (ROOT / folder).rglob("*")
             if path.suffix in (".cpp", ".h") and path != HEADER]
    texts = {path: path.read_text(encoding="utf-8", errors="replace") for path in files}
    return {path: text for path, text in texts.items() if re.search(r'#include\s+"PolicyConfig\.h"', text)}


def caller_failures(sources):
    failures, used = [], set()
    for path, text in sources.items():
        kinds = {}
        for kind, name in re.findall(r"\b(IPolicyConfig(?:Vista)?)\b\s*[*>]\s*(\w+)\s*;", text):
            kinds.setdefault(name, set()).add(kind)
        for name, declared in kinds.items():
            for method in re.findall(rf"\b{name}->(\w+)\s*\(", text):
                for kind in declared:
                    used.add((kind, method))
                    if method != "Release" and method not in SLOTS[kind]:
                        failures.append(f"{path.name}: caller uses no declared method: {kind}::{method}")
    if ("IPolicyConfigVista", "SetDefaultEndpoint") not in used or ("IPolicyConfig", "SetEndpointVisibility") not in used:
        failures.append("the caller search found too little to be a check")
    return failures


def source_failures(fault=None):
    header = planted(fault)
    failures = []
    if header is None:
        failures.append("our header is missing: the header is missing from engine/audiopassthru/include")
    else:
        if not header.startswith("// SPDX-License-Identifier: AGPL-3.0-or-later\n#pragma once\n"):
            failures.append("the header does not start with the SPDX line and #pragma once")
        ids = {name: value for value, name in re.findall(r'struct __declspec\(uuid\("([^"]+)"\)\) (\w+)', header)}
        failures += [f"wrong id: {name}" for name, value in IDS.items() if ids.get(name) != value]
        for kind, slots in SLOTS.items():
            body = re.search(rf"\b{kind} : public IUnknown\n\{{\n(.*?)\n\}};", header, re.S)
            names = re.findall(r"virtual HRESULT STDMETHODCALLTYPE (\w+)\(", body[1]) if body else []
            if ["" if re.fullmatch(r"unused\d+", name) else name for name in names] != slots:
                failures.append(f"wrong slot order in {kind}")
    sources = callers()
    if fault == "caller uses a placeholder":
        path = next(path for path in sources if path.name == "sndDevicesSet.cpp")
        sources[path] += "\npPolicyConfigVista->unused1();\n"
    failures += caller_failures(sources)
    notices = read(ROOT / "THIRD-PARTY-NOTICES.txt")
    if "== PolicyConfig.h" in notices or "include/PolicyConfig.h from the FxSound source" in notices:
        failures.append("the notices still say that EZ Sound compiles with the FxSound header")
    if EXPORTER.is_file():
        sys.path.insert(0, str(EXPORTER.parent))
        from export_public import UPSTREAM_HEADERS, excluded
        if "PolicyConfig.h" in UPSTREAM_HEADERS or excluded(HEADER.relative_to(ROOT).as_posix()):
            failures.append("the export does not take our header")
    return failures


def run(work, fault=None):
    from cl_build import build
    header = planted(fault)
    if header is not None:
        (work / "PolicyConfig.h").write_text(header, encoding="utf-8")
    exe = build(HERE / "test_policy_config.cpp", work, "policyconfig", f'/W4 /WX /I"{work}"')
    return None if exe is None else subprocess.run([str(exe)], cwd=work, capture_output=True, text=True, timeout=60)


def main():
    args = sys.argv[1:]
    if args not in ([], ["--source"]):
        print(__doc__)
        return 2
    failures = source_failures()
    for failure in failures:
        print("FAIL:", failure)
    print("FAIL" if failures else "PASS", "source checks")
    failed = len(failures)
    for fault, (check, _) in FAULTS.items():
        good = any(check in failure for failure in source_failures(fault))
        print(f"{'PASS' if good else 'FAIL'} planted fault turns the source checks red: {fault}")
        failed += not good
    if not args:
        for fault in [*FAULTS, None]:
            if fault and FAULTS[fault][1] == "":
                continue    # a caller fault has no compiled part
            with tempfile.TemporaryDirectory(prefix="ez-policy-") as temp:
                result = run(pathlib.Path(temp), fault)
            if fault:
                wanted = FAULTS[fault][1]
                good = result is None if wanted is None else (
                    result is not None and result.returncode == 1 and wanted in result.stdout)
                print(f"{'PASS' if good else 'FAIL'} planted fault turns the compiled test red: {fault}")
            else:
                good = result is not None and result.returncode == 0
                print(result.stdout if result else "", end="")
            failed += not good
    print("FAIL" if failed else "PASS", "test_policy_config")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
