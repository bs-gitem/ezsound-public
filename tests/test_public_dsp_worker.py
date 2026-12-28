"""Check the Public worker path, or point the checks at an earlier Git revision."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

DSP = "engine/dsp/"
AUDIO = "engine/audiopassthru/src/"
SNAPSHOT = DSP + "include/EZPublicDspSnapshot.h"
REVISION = None
TSAN = False


def source(path):
    if REVISION is None:
        return (ROOT / path).read_text(encoding="utf-8")
    result = subprocess.run(
        ["git", "show", f"{REVISION}:./{path}"], cwd=ROOT, capture_output=True, text=True
    )
    return result.stdout if result.returncode == 0 else ""


def public_source(path):
    public = source(path)
    if (ROOT / "scripts/edition.py").is_file():
        sys.path.insert(0, str(ROOT / "scripts"))
        from edition import strip
        public = strip(public, Path(path).suffix, False)
    return public


def function(path, name):
    code = re.sub(r'//[^\n]*|/\*.*?\*/', '', public_source(path), flags=re.S)
    declaration = re.search(rf"\b{re.escape(name)}\s*\([^;]*?\)\s*\{{", code)
    if declaration is None:
        raise AssertionError(f"{path}: missing {name}")
    start = declaration.end()
    depth = 1
    for index in range(start, len(code)):
        depth += (code[index] == "{") - (code[index] == "}")
        if depth == 0:
            return code[start:index]
    raise AssertionError(f"{path}: unterminated {name}")


def run_relay_registry():
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary)
        header = public_source("src/EZRelayDsp.h")
        generic, backend = header.split('#if defined(_WIN32)\n#include "DfxDsp.h"', 1)
        backend = backend.split("class RelayDfxDsp", 1)[1].split("using WindowsRelayDsp", 1)[0]
        (directory / "registry_relay_template.inc").write_text(generic, encoding="utf-8")
        (directory / "registry_relay_backend.inc").write_text("class RelayDfxDsp" + backend, encoding="utf-8")

        session = public_source(DSP + "ptutil/dfxp/dfxpSession.cpp").split("namespace", 1)[1]
        session = "namespace" + session
        keys = sorted(set(re.findall(r"\bDFXP_REGISTRY_[A-Z0-9_]+_WIDE\b", session)))
        definitions = [f'constexpr auto {key} = L"{key}";' for key in keys]
        definitions += ['constexpr auto DFXP_REGISTRY_EQ_ON_WIDE = L"on";',
                        'constexpr auto DFXP_REGISTRY_EQ_FOLDER_NAME_WIDE = L"EQ";', session]
        eq = DSP + "ptutil/dfxp/dfxpEq.cpp"
        private = DSP + "DfxDspPrivate.cpp"
        for path, name, signature in (
            (eq, "dfxpEqSetProcessingOn", "int dfxpEqSetProcessingOn(PT_HANDLE *hp_dfxp, int i_storage_type, int i_on)"),
            (eq, "dfxpEqGetProcessingOn", "int dfxpEqGetProcessingOn(PT_HANDLE *hp_dfxp, int i_storage_type, int *ip_on)"),
            (private, "DfxDspPrivate::useRelaySettings", "bool DfxDspPrivate::useRelaySettings()"),
            (private, "DfxDspPrivate::publishSettingsTo", "bool DfxDspPrivate::publishSettingsTo(DfxDspPrivate& worker, bool refreshSession)"),
            (DSP + "DfxDspEq.cpp", "DfxDspPrivate::eqOn", "void DfxDspPrivate::eqOn(bool on)"),
        ):
            definitions.append(signature + "{" + function(path, name) + "}")
        implementation = "\n".join(definitions).replace("%s", "%ls")
        implementation = re.sub(r"\bswprintf\(", "fixtureSwprintf(", implementation)
        implementation = re.sub(r"\b_wtoi\(([^)]*)\)", r"int(std::wcstol(\1, nullptr, 10))", implementation)
        implementation = re.sub(r"\b_wtof\(([^)]*)\)", r"std::wcstod(\1, nullptr)", implementation)
        (directory / "registry_relay_settings.inc").write_text(implementation, encoding="utf-8")

        fixture = ROOT / "tests/registry_relay.cpp"
        include = ROOT / "engine/dsp/include"
        if os.name == "nt":
            from cl_build import build
            executable = build(fixture, directory, "registry-relay", f'/O1 /I"{directory}" /I"{include}" /I"{ROOT / "src"}"')
            if not executable:
                return 2
        else:
            executable = directory / "registry-relay"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O1", "-pthread",
                            "-I", str(directory), "-I", str(include), str(fixture), "-o", str(executable)], check=True)
        return subprocess.run([str(executable)], timeout=30).returncode


class PublicDspWorker(unittest.TestCase):
    def test_snapshot_exchange(self):
        header = source(SNAPSHOT)
        self.assertTrue(header, "snapshot exchange is missing")
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            (directory / Path(SNAPSHOT).name).write_text(header, encoding="utf-8")
            executable = directory / "snapshot"
            if os.name == "nt":
                from cl_build import build
                built = build(ROOT / "tests/public_dsp_snapshot.cpp", directory, "snapshot", f'/O1 /I"{directory}"')
                self.assertIsNotNone(built, "snapshot test did not compile")
                subprocess.run([str(built)], check=True, timeout=30)
                return
            flags = ["-fsanitize=thread", "-g"] if TSAN else []
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++17", "-O1", "-pthread", *flags,
                 "-I", str(directory), str(ROOT / "tests/public_dsp_snapshot.cpp"),
                 "-o", str(executable)], check=True
            )
            subprocess.run([str(executable)], check=True, timeout=30)

    def test_worker_buffer_preparation(self):
        entry = AUDIO + "AudioPassthru/AudioPassthruPrivate.cpp"
        worker = function(entry, "AudioPassthruPrivate::threadWorker")
        capture = function(AUDIO + "sndDevices/sndDevicesDoCapture.cpp", "sndDevicesDoCapture")
        self.assertNotRegex(worker + capture, r"\b(setSignalFormat|configure|prepareWorker)\s*\(")
        timer = function(entry, "AudioPassthruPrivate::processTimer")
        self.assertLess(timer.index("prepareWorker("), timer.index("CreateThread("))
        self.assertIn("setSignalFormat(", function(entry, "AudioPassthruPrivate::prepareWorker"))
        self.assertRegex(worker, r"if\s*\(formatChanged\)\s*goto KillProcessingThread")
        for body in (worker, capture, function(DSP + "DfxDsp.cpp", "DfxDsp::processAudio")):
            self.assertNotRegex(body, r"\b(resize|reserve|malloc|calloc|realloc)\s*\(|\bnew\b")

    def test_relay_registry_isolation(self):
        self.assertEqual(run_relay_registry(), 0)

    def test_worker_registry_isolation(self):
        private = DSP + "DfxDspPrivate.cpp"
        process = function(private, "DfxDspPrivate::processAudio")
        self.assertNotRegex(process, r"\bprocessTimer\s*\(")
        for path, name in (
            (AUDIO + "AudioPassthru/AudioPassthruPrivate.cpp", "AudioPassthruPrivate::threadWorker"),
            (AUDIO + "sndDevices/sndDevicesDoCapture.cpp", "sndDevicesDoCapture"),
            (DSP + "DfxDsp.cpp", "DfxDsp::processAudio"),
            (private, "DfxDspPrivate::applyPendingSettings"),
            (private, "DfxDspPrivate::applyBypassGain"),
            (private, "DfxDspPrivate::publishMeters"),
            (DSP + "ptutil/dfxp/dfxpUniversal.cpp", "dfxpUniversalModifySamples"),
        ):
            self.assertNotRegex(function(path, name),
                                r"\b\w*Registry\w*\s*\(|\breg(?:Read|Create)\w*\s*\(")
        for name, registry in (
            ("dfxp_SessionReadIntegerValue", "regReadKey_Wide("),
            ("dfxp_SessionWriteIntegerValue", "regCreateKey_Wide("),
            ("dfxp_SessionReadRealValue", "regReadKey_Wide("),
            ("dfxp_SessionWriteRealValue", "regCreateKey_Wide("),
        ):
            body = function(DSP + "ptutil/dfxp/dfxpSession.cpp", name)
            memory = re.search(r"if \(cast_handle->audioSession\)\s*(\{[^{}]*\}|return\s+\w+;)", body)
            self.assertIsNotNone(memory, name)
            self.assertIn("return", memory[1])
            self.assertLess(memory.end(), body.index(registry))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--revision")
    parser.add_argument("--relay-registry", action="store_true")
    parser.add_argument("--tsan", action="store_true")
    args = parser.parse_args()
    REVISION, TSAN = args.revision, args.tsan
    if args.relay_registry:
        sys.exit(run_relay_registry())
    unittest.main(argv=[sys.argv[0]], verbosity=2)
