"""Compile the real Utils/Settings/Settings.cpp against JUCE and run it on real files. No audio device, no EZ Sound.

Both editions run: the file is shared. EZSOUND_DATA_DIR points every case at a temp folder.
"""
import pathlib
import shutil
import subprocess
import sys
import tempfile

from test_ez_presets import HERE, PRODUCT, VCVARS, juce_modules

MODULES = ("juce_core", "juce_events", "juce_data_structures")


def main():
    modules = juce_modules()
    if not (modules / "juce_core" / "juce_core.cpp").is_file():
        print(f"FAIL: JUCE source not found at {modules}; set EZSOUND_JUCE")
        return 1
    source = PRODUCT / "engine" / "fxsound" / "Source"
    failed = 0
    with tempfile.TemporaryDirectory(prefix="ez-settings-") as temp:
        root = pathlib.Path(temp)
        for personal in (0, 1):
            work = root / str(personal)
            layout = work / "Source" / "Utils" / "Settings"
            layout.mkdir(parents=True)
            # The build puts DataFolder.h beside the engine sources.
            shutil.copy(PRODUCT / "src" / "DataFolder.h", work / "Source")
            for name in ("Settings.cpp", "Settings.h"):
                shutil.copy(source / "Utils" / "Settings" / name, layout)
            (work / "JuceHeader.h").write_text(
                "#pragma once\n" + "".join(f"#include <{m}/{m}.h>\n" for m in MODULES) + "using namespace juce;\n")
            flags = " ".join(f'/I"{i}"' for i in (work, work / "Source", modules))
            units = " ".join(f'"{u}"' for u in [HERE / "test_settings_rescue.cpp", layout / "Settings.cpp",
                                                *(modules / m / f"{m}.cpp" for m in MODULES)])
            command = (f'call "{VCVARS}" >nul 2>&1 && cl /nologo /std:c++17 /EHsc /utf-8 /W1 /MT /DNDEBUG '
                       f'/DEZ_PERSONAL={personal} /DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 '
                       f'/DJUCE_STANDALONE_APPLICATION=1 {flags} /Fe"test.exe" {units} '
                       'shell32.lib ole32.lib oleaut32.lib advapi32.lib user32.lib')
            built = subprocess.run(command, shell=True, cwd=work, capture_output=True, text=True, timeout=240)
            if built.returncode or not (work / "test.exe").is_file():
                print("FAIL: settings rescue test did not compile\n" + built.stdout[-4000:])
                return 1
            data = work / "data"
            data.mkdir()
            failed |= subprocess.run([str(work / "test.exe"), str(data)], cwd=work, timeout=60).returncode
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
