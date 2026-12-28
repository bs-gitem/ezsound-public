"""Compile and run the GUI/EZPresets.h fixture against juce_core. No application build and no audio device.

JUCE comes from EZSOUND_JUCE, else beside the FxSound checkout (EZSOUND_FX_SOURCE), else .build.
"""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
PRODUCT = HERE.parent
VCVARS = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"


def juce_modules():
    fx = os.environ.get("EZSOUND_FX_SOURCE")
    root = os.environ.get("EZSOUND_JUCE") or (pathlib.Path(fx).parent / "JUCE-6.1.6" if fx else PRODUCT.parents[1] / ".build" / "JUCE-6.1.6")
    return pathlib.Path(root) / "modules"


def main():
    modules = juce_modules()
    core = modules / "juce_core" / "juce_core.cpp"
    if not core.is_file():
        print(f"FAIL: JUCE source not found at {modules}; set EZSOUND_JUCE")
        return 1
    with tempfile.TemporaryDirectory(prefix="ez-presets-") as temp:
        work = pathlib.Path(temp)
        (work / "JuceHeader.h").write_text("#pragma once\n#include <juce_core/juce_core.h>\n")
        # EZPresets.h includes "../EZEdition.h", which the application build puts one folder above GUI.
        gui = work / "Source" / "GUI"
        gui.mkdir(parents=True)
        shutil.copy(PRODUCT / "src" / "EZEdition.h", gui.parent)
        includes = [work, gui, modules, PRODUCT / "engine" / "fxsound" / "Source" / "GUI"]
        flags = " ".join(f'/I"{i}"' for i in includes)
        shipped = PRODUCT / "release-data" / "Factsoft"
        # The development tree holds both editions and all 47 originals. The Public tree holds only its own.
        both = "#define EZ_PERSONAL 1" in (PRODUCT / "src" / "EZEdition.h").read_text(encoding="utf-8")
        public = shipped
        if both:
            sys.path.insert(0, str(PRODUCT / "scripts"))
            from export_public import PUBLIC_PRESETS  # the Public tree has no export script
            public = work / "public-factsoft"
            public.mkdir()
            for name, (old, new) in PUBLIC_PRESETS.items():
                text = (PRODUCT / name).read_bytes().replace(f"EZ - {old}".encode(), f"EZ - {new}".encode())
                (public / pathlib.Path(name).name).write_bytes(text)
        for personal in (0, 1) if both else (0,):
            command = (f'call "{VCVARS}" >nul 2>&1 && cl /nologo /std:c++17 /EHsc /utf-8 /W1 /MT /DNDEBUG /DEZ_PERSONAL={personal} '
                       f'/DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 /DJUCE_STANDALONE_APPLICATION=1 {flags} /Fe"test.exe" '
                       f'"{HERE / "test_ez_presets.cpp"}" "{core}" shell32.lib ole32.lib oleaut32.lib advapi32.lib user32.lib')
            built = subprocess.run(command, shell=True, cwd=work, capture_output=True, text=True)
            if built.returncode or not (work / "test.exe").is_file():
                print("FAIL: fixture did not compile\n" + built.stdout[-4000:])
                return 1
            data = work / f"data{personal}"
            data.mkdir()
            arguments = [str(shipped if personal else public), str(data)]
            if both and not personal:
                arguments.append(str(shipped))
            environment = {**os.environ, "EZSOUND_DATA_DIR": str(data)}
            if subprocess.run([str(work / "test.exe"), *arguments], cwd=work, env=environment, timeout=60).returncode:
                return 1
            (work / "test.exe").unlink()
        return 0

if __name__ == "__main__":
    raise SystemExit(main())
