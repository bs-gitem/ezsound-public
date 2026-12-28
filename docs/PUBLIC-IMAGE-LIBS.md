# Public image libraries

Public builds replace the embedded zlib and libpng in JUCE 6.1.6 at
`2f980209cc4091a4490bb1bafc5d530f16834e58` before MSBuild. The updater
checks the affected JUCE sources and verifies the generated library files.
It preserves the JUCE namespace linkage, include order and build configuration
used to compile both libraries as C++.

| Library | Archive name | SHA-256 |
| --- | --- | --- |
| zlib 1.4 | [zlib-1.4.tar.xz](https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz) | `4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c` |
| libpng 1.6.59 | [libpng-1.6.59.tar.gz](https://codeload.github.com/pnggroup/libpng/tar.gz/refs/tags/v1.6.59) | `2540302a1844ad2b2b501977abecfa850f265f97b78f065a712ab4074a89f5b5` |

Run the exported `scripts/build.ps1` with Windows PowerShell 5.1 and Python
3.8 or later. The build fetches missing archives into `BuildRoot/image-libs`. Every
build verifies both image archives, including when JUCE is already updated.
Replace a failed archive with the exact bytes specified above.

The source ZIP includes both image archives under `dependencies/`. Its
combined notice matches the package and contains the upstream license texts
for the two pinned versions. The standalone export currently carries the
original combined notice. Its exporter has a dedicated notice path that
truncates the Rust section and bypasses edition filtering
(`scripts/export_public.py:224`).

## IJG JPEG

Public still embeds IJG JPEG 6b
(`modules/juce_graphics/image_formats/jpglib/jpeglib.h:33` in JUCE 6.1.6).
JUCE compiles a customized JPEG amalgamation inside its graphics translation
unit (`engine/fxsound/Project/FxSound_App.vcxproj:1579`).
The wrapper depends on the 6b source layout, including separate progressive
Huffman implementations and its no-backing-store memory backend
(`modules/juce_graphics/image_formats/juce_JPEGLoader.cpp:69`, `:91`, `:117`).
A newer IJG drop needs a port of that wrapper and validation with the
Windows compiler. The current IJG archive could not be retrieved for a
compatibility check from this environment.

The Public window mark reads a local `ezsound.png` through JUCE's
format-sniffing loader (`engine/fxsound/Source/GUI/FxTheme.cpp:52`).
A replacement local asset with JPEG bytes can reach the embedded decoder
because JUCE checks the content signature before choosing the decoder
(`modules/juce_graphics/images/juce_ImageFileFormat.cpp:44`, `:53`,
`:79`). The texture and character atlas readers also route local asset
files through that loader (`src/ui/Texture.h:43`, `src/ui/Character.h:88`).

## Updater tests

From the product directory, run the following with Python 3.11 or later.
Set `EZ_IMAGE_LIBS_TEST_INPUTS` to a folder with the two verified archives and
a pristine `JUCE-pristine` checkout to include the release-backed test.

```sh
python -X utf8 -B -m unittest discover -s tests -p test_update_image_libs.py -v
```
