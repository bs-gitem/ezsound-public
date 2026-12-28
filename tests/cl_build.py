"""Compile one C++17 test fixture with MSVC, found the same way as test_ez_presets.py finds it."""
import os
import subprocess

from test_ez_presets import VCVARS


def build(source, work, name, flags=""):
    """Compile `source` into work/name.exe. Returns the exe path, or None after printing the compiler output."""
    exe = work / f"{name}.exe"
    command = (f'call "{VCVARS}" >nul 2>&1 && cl /nologo /std:c++17 /EHsc /utf-8 /W1 {flags} '
               f'/Fe"{exe.name}" "{source}" ole32.lib user32.lib')
    built = subprocess.run(command, shell=True, cwd=work, capture_output=True, text=True, timeout=240)
    if built.returncode or not exe.is_file():
        print(f"FAIL: {name} did not compile\n" + built.stdout[-4000:])
        return None
    return exe


def compile_fixture(text, work, name):
    """Build a generated Public fixture: c++ elsewhere, cl on Windows. Warnings are errors on both."""
    if os.name != "nt":
        subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-DEZ_PERSONAL=0",
                        "-x", "c++", "-", "-o", str(work / name)], input=text, text=True, check=True)
        return
    source = work / f"{name}.cpp"
    source.write_text(text, encoding="utf-8")
    if build(source, work, name, "/W4 /WX /DEZ_PERSONAL=0") is None:
        raise AssertionError(f"{name} fixture did not compile")
