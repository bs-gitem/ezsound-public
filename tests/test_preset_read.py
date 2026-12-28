"""Check the FAC reader with a shipped preset, damaged files, and four planted faults."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
VALS = ROOT / "engine/dsp/ptutil/VALS/Valsfile.cpp"
DSP = ROOT / "engine/dsp/DfxDspPreset.cpp"
GOOD = ROOT / "release-data/Factsoft/ez-1.fac"

# Each fault has a named runtime check and one exact source anchor.
FAULTS = {
    "cut after each line": (
        "\tif (next == EOF && (length == 0 || ferror(stream)))\n\t\treturn false;",
        "\tif (next == EOF && (length == 0 || ferror(stream)))\n"
        "\t{\n\t\tline[0] = '0';\n\t\tline[1] = '\\0';\n\t\treturn true;\n\t}",
    ),
    "element count rejected before main parameters": (
        "vals.total_num_elements < 0 || vals.total_num_elements > VALS_MAX_NUM_ELEMENTS",
        "vals.total_num_elements < 0",
    ),
    "closed after failure": (
        "\tfclose(stream);\n\n\tauto* handle = reinterpret_cast<PT_HANDLE*>(vals);",
        "\tif (result == OKAY)\n\t\tfclose(stream);\n\n"
        "\tauto* handle = reinterpret_cast<PT_HANDLE*>(vals);",
    ),
    "failed metadata read skips comment": (
        "\tif (valsRead(&preset_file_full_path[0], IS_FALSE, nullptr, &vals_hdl) != OKAY)\n"
        "\t\treturn dfx_preset;",
        "\tvalsRead(&preset_file_full_path[0], IS_FALSE, nullptr, &vals_hdl);",
    ),
}

FIXTURE = r"""
#define _CRT_SECURE_NO_WARNINGS
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <type_traits>
#ifdef _WIN32
#include <windows.h>
#else
#include <codecvt>
#include <locale>
#endif

namespace fs = std::filesystem;
#define PT_DECLSPEC
constexpr int OKAY = 0, NOT_OKAY_NO_BREAK = 1, IS_FALSE = 0, FIRST_LINE = 0;
constexpr int LINE_LENGTH = 128, VALS_PARAM_SET_1 = 1;
constexpr int VALS_MAX_NUM_ELEMENTS = 8, VALS_NUM_MAIN_PARAMS = 6, VALS_NUM_ELEMENT_PARAMS = 7;
constexpr int GRAPHIC_EQ_MAX_NUM_BANDS = 32;
using PT_HANDLE = void;
using realtype = float;

struct CSlout {
    void Message_Wide(int, wchar_t*) {}
};

struct Eq {
    int bands;
    realtype gains[GRAPHIC_EQ_MAX_NUM_BANDS];
};

struct valsHdlType {
    CSlout* slout_hdl;
    wchar_t wcp_msg1[1024];
    int i_trace_mode, total_num_elements;
    realtype file_version;
    wchar_t* wcp_comment;
    int double_params, param_set;
    int main_params[VALS_NUM_MAIN_PARAMS], main_params_2[VALS_NUM_MAIN_PARAMS];
    int element_params[VALS_MAX_NUM_ELEMENTS][VALS_NUM_ELEMENT_PARAMS];
    int element_params_2[VALS_MAX_NUM_ELEMENTS][VALS_NUM_ELEMENT_PARAMS];
    struct {
        int num_ints, num_reals, num_strings;
        int* int_vals;
        realtype* real_vals;
        wchar_t** wcpp_strings;
    } app_depend;
    PT_HANDLE* hp_graphicEq;
    int i_eq_on;
};

struct DfxPreset {
    std::wstring full_path, name;
};

int boxes, handles, linesRead, commentLookups, eqCreations;
FILE* openStream;
#define NOT_OKAY (++boxes, NOT_OKAY_NO_BREAK)

void check(bool ok, const char* name)
{
    if (!ok) {
        std::printf("FAIL %s\n", name);
        std::exit(1);
    }
}

#ifndef _WIN32
constexpr int CP_UTF8 = 65001, MB_ERR_INVALID_CHARS = 8;
int MultiByteToWideChar(int, int, const char* text, int, wchar_t* output, int capacity)
{
    try {
        const auto converted = std::wstring_convert<std::codecvt_utf8<wchar_t>>{}.from_bytes(text);
        if (converted.size() >= static_cast<size_t>(capacity))
            return 0;
        std::wmemcpy(output, converted.c_str(), converted.size() + 1);
        return static_cast<int>(converted.size() + 1);
    } catch (const std::range_error&) {
        return 0;
    }
}
#endif

int fixtureOpen(FILE** stream, const wchar_t* path, const wchar_t* mode)
{
    check(openStream == nullptr, "previous stream closed");
    linesRead = 0;
#ifdef _WIN32
    const int result = _wfopen_s(stream, path, mode);
#else
    (void)mode;
    *stream = std::fopen(fs::path(path).c_str(), "r");
    const int result = *stream == nullptr;
#endif
    openStream = *stream;
    return result;
}

int fixtureGetc(FILE* stream)
{
    const int result = std::fgetc(stream);
    if (result == '\n')
        ++linesRead;
    return result;
}

int fixtureClose(FILE* stream)
{
    check(stream == openStream, "close the opened stream");
    openStream = nullptr;
    return std::fclose(stream);
}

void* fixtureCalloc(size_t count, size_t size)
{
    void* result = std::calloc(count, size);
    if (result != nullptr && size == sizeof(valsHdlType))
        ++handles;
    return result;
}

int valsInitAppDependentInfo(PT_HANDLE* handle, int ints, int reals, int strings)
{
    auto& app = static_cast<valsHdlType*>(handle)->app_depend;
    app.num_ints = ints;
    app.num_reals = reals;
    app.num_strings = strings;
    if (ints > 0)
        app.int_vals = static_cast<int*>(std::calloc(static_cast<size_t>(ints), sizeof(int)));
    if (reals > 0)
        app.real_vals = static_cast<realtype*>(std::calloc(static_cast<size_t>(reals), sizeof(realtype)));
    if (strings > 0)
        app.wcpp_strings = static_cast<wchar_t**>(std::calloc(static_cast<size_t>(strings), sizeof(wchar_t*)));
    if ((ints > 0 && !app.int_vals) || (reals > 0 && !app.real_vals) || (strings > 0 && !app.wcpp_strings))
        return NOT_OKAY;
    return OKAY;
}

int valsSetAppDependentString(PT_HANDLE* handle, int index, wchar_t* text)
{
    auto& slot = static_cast<valsHdlType*>(handle)->app_depend.wcpp_strings[index];
    const size_t length = std::wcslen(text) + 1;
    slot = static_cast<wchar_t*>(std::calloc(length, sizeof(wchar_t)));
    if (slot == nullptr)
        return NOT_OKAY;
    std::wmemcpy(slot, text, length);
    return OKAY;
}

int GraphicEqNew(PT_HANDLE** eq, int bands, int, CSlout*)
{
    ++eqCreations;
    if (bands < 1 || bands > GRAPHIC_EQ_MAX_NUM_BANDS)
        return NOT_OKAY;
    *eq = new Eq{bands, {}};
    return OKAY;
}

int GraphicEqSetBandBoostCut(PT_HANDLE* eq, int band, realtype gain)
{
    static_cast<Eq*>(eq)->gains[band - 1] = gain;
    return OKAY;
}

int GraphicEqSetBandFreq(PT_HANDLE*, int, realtype)
{
    return OKAY;
}

int valsGetComment(PT_HANDLE* handle, wchar_t** comment)
{
    ++commentLookups;
    if (handle == nullptr)
        return NOT_OKAY;
    *comment = static_cast<valsHdlType*>(handle)->wcp_comment;
    return OKAY;
}

int valsFreeUp(PT_HANDLE** handle)
{
    auto* vals = static_cast<valsHdlType*>(*handle);
    if (vals == nullptr)
        return OKAY;
    std::free(vals->wcp_comment);
    std::free(vals->app_depend.int_vals);
    std::free(vals->app_depend.real_vals);
    for (int index = 0; index < vals->app_depend.num_strings; ++index)
        std::free(vals->app_depend.wcpp_strings[index]);
    std::free(vals->app_depend.wcpp_strings);
    delete static_cast<Eq*>(vals->hp_graphicEq);
    std::free(vals);
    *handle = nullptr;
    --handles;
    return OKAY;
}

#define _wfopen_s fixtureOpen
#define fgetc fixtureGetc
#define fclose fixtureClose
#define calloc fixtureCalloc
"""

CHECKS = r"""
#undef _wfopen_s
#undef fgetc
#undef fclose
#undef calloc

int main(int argc, char** argv)
{
    check(argc == 3, "variant and truncation count provided");
    const auto& entry = variants[std::atoi(argv[1])];

    const auto reject = [&](const fs::path& path, const char* name) {
        auto widePath = path.wstring();
        int sentinel = 0;
        PT_HANDLE* handle = &sentinel;
        const int result = entry.read(widePath.data(), IS_FALSE, nullptr, &handle);
        check(result == NOT_OKAY_NO_BREAK && handle == nullptr, name);
        check(boxes == 0 && handles == 0, "damaged read leaves no boxes or handles");
        check(openStream == nullptr, "closed after failure");
        check(fs::remove(path), "damaged file can be deleted");
    };

    for (int line = 0; line < std::atoi(argv[2]); ++line)
        reject("cut-" + std::to_string(line) + ".fac", "cut after each line");

    // The rest of this file has one element. Without the limit the parser reaches
    // the next element label and rejects its wrong number before indexing slot 8.
    reject("elements-9.fac", "element count 9 rejected");
    check(linesRead == 5, "element count rejected before main parameters");
    reject("elements-negative.fac", "negative element count");
    reject("element-number.fac", "wrong element number");
    const int eqBeforeInvalidBands = eqCreations;
    reject("bands-0.fac", "zero band count");
    reject("bands-32.fac", "32 band count");
    reject("bands-999.fac", "999 band count");
    check(eqCreations == eqBeforeInvalidBands, "invalid band count rejected before EQ creation");
    reject("text.fac", "text in place of number");
    reject("overflow.fac", "integer overflow");
    for (const std::string kind : {"integers", "reals", "strings"}) {
        reject(kind + "-negative.fac", "negative application count");
        reject(kind + "-huge.fac", "oversized application count");
    }

#ifdef _WIN32
    const HANDLE locked = CreateFileW(L"folder/locked.fac", GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                     FILE_ATTRIBUTE_NORMAL, nullptr);
    check(locked != INVALID_HANDLE_VALUE, "lock preset with no sharing");
#endif

    int names = 0;
    for (const auto& file : fs::directory_iterator("folder")) {
        const auto path = file.path().wstring();
        const int before = commentLookups;
        const auto info = entry.info(path);
        check(info.full_path == path, "metadata retains path");
        if (file.path().filename() == "good.fac") {
            check(info.name == L"EZ - Everyday TV", "shipped preset name");
            ++names;
        } else {
            check(info.name.empty() && commentLookups == before, "failed metadata read skips comment");
        }
        check(boxes == 0 && handles == 0 && openStream == nullptr, "folder read leaves no boxes or handles");
    }
    check(names == 1, "only the shipped preset has a name");
    const int before = commentLookups;
    check(entry.info(L"").name.empty() && commentLookups == before && boxes == 0, "empty path is safe");

#ifdef _WIN32
    check(CloseHandle(locked) != 0, "unlock preset");
    check(fs::remove("folder/locked.fac"), "locked file can be deleted after unlock");
#endif
    check(fs::remove("folder/empty.fac") && fs::remove("folder/cut.fac"), "folder damage can be deleted");

    std::wstring good = L"folder/good.fac";
    PT_HANDLE* handle = nullptr;
    check(entry.read(good.data(), IS_FALSE, nullptr, &handle) == OKAY && handle != nullptr,
          "shipped preset read succeeds");
    const auto* eq = static_cast<const Eq*>(static_cast<valsHdlType*>(handle)->hp_graphicEq);
    const realtype expected[] = {-1, -1, -1, 0, 1, 2, 2, 1, 0, 0};
    check(eq != nullptr && eq->bands == 10, "shipped preset band count");
    for (int band = 0; band < eq->bands; ++band)
        check(eq->gains[band] == expected[band], "shipped preset band gains");
    valsFreeUp(&handle);
    check(boxes == 0 && handles == 0 && openStream == nullptr, "good read leaves no boxes or handles");
    check(fs::remove("folder/good.fac"), "good file can be deleted");
    std::puts("PASS shipped preset, folder metadata, truncations, counts, numbers, and cleanup");
}
"""


def extract(text, start, stop):
    assert text.count(start) == 1, f"expected one start marker: {start!r}"
    assert text.count(stop) == 1, f"expected one stop marker: {stop!r}"
    begin = text.index(start)
    end = text.index(stop, begin + len(start))
    return text[begin:end]


def fixture_source():
    reader = extract(VALS.read_text(encoding="utf-8"),
                     "namespace {\nconstexpr int MAX_PRESET_APP_ITEMS",
                     "/*\n * FUNCTION: valsCheckFileType()")
    info = extract(DSP.read_text(encoding="utf-8"),
                   "DfxPreset DfxDspPrivate::getPresetInfo(",
                   "\n/*\nint dfxg_DlgPresetInit(")
    for marker in ("bool readPresetLine(", "bool readPresetNumber(", "int parsePreset(", "int PT_DECLSPEC valsRead("):
        assert reader.count(marker) == 1, f"expected one extraction marker: {marker!r}"

    original = reader + info
    variants = [original]
    for check, (old, new) in FAULTS.items():
        assert original.count(old) == 1, f"expected one fault anchor for {check}"
        assert CHECKS.count(f'"{check}"') == 1, f"expected one runtime check for {check}"
        variants.append(original.replace(old, new))

    generated = [FIXTURE]
    entries = []
    for index, text in enumerate(variants):
        name = f"variant{index}"
        generated.append(f"\nnamespace {name} {{\n"
                         "struct DfxDspPrivate { static DfxPreset getPresetInfo(std::wstring); };\n"
                         f"{text}\n}}\n")
        entries.append(f"    {{{name}::valsRead, {name}::DfxDspPrivate::getPresetInfo}},\n")
    generated.append("struct Entry {\n"
                     "    int (*read)(wchar_t*, int, CSlout*, PT_HANDLE**);\n"
                     "    DfxPreset (*info)(std::wstring);\n"
                     "} variants[] = {\n" + "".join(entries) + "};\n")
    return "".join(generated) + CHECKS


def write_cases(work):
    lines = GOOD.read_text(encoding="utf-8").splitlines(keepends=True)
    assert lines[2].strip() == "EZ - Everyday TV"

    def write(name, content):
        (work / f"{name}.fac").write_bytes("".join(content).encode("utf-8"))

    folder = work / "folder"
    folder.mkdir()
    shutil.copyfile(GOOD, folder / "good.fac")
    write("folder/empty", [])
    write("folder/cut", lines[:-1])
    if os.name == "nt":
        write("folder/locked", lines)

    for line in range(len(lines)):
        write(f"cut-{line}", lines[:line])

    def replace(name, label, value):
        matched = [index for index, line in enumerate(lines) if line.partition(":")[2].strip() == label]
        assert len(matched) == 1, label
        index, = matched
        write(name, lines[:index] + [f"{value}: {label}\n"] + lines[index + 1:])

    replace("elements-9", "Total number of elements", 9)
    replace("elements-negative", "Total number of elements", -1)
    replace("element-number", "Element Number", 7)
    for bands in (0, 32, 999):
        replace(f"bands-{bands}", "Number of EQ Bands", bands)
    replace("text", "Main 0", "blank")
    replace("overflow", "Main 0", "999999999999999999999999")
    for kind in ("Integers", "Reals", "Strings"):
        replace(f"{kind.lower()}-negative", f"Number of Application Dependent {kind}", -1)
        replace(f"{kind.lower()}-huge", f"Number of Application Dependent {kind}", 999)
    return len(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", action="store_true", help="verify extraction and mutation anchors only")
    args = parser.parse_args()
    source = fixture_source()
    print("PASS source checks: extraction markers and four planted faults")
    if args.source:
        return 0

    from cl_build import compile_fixture

    with tempfile.TemporaryDirectory(prefix="ez-preset-read-") as temp:
        work = Path(temp)
        compile_fixture(source, work, "preset_read")
        exe = work / ("preset_read.exe" if os.name == "nt" else "preset_read")
        for index, check in enumerate((None, *FAULTS)):
            case = work / str(index)
            case.mkdir()
            count = write_cases(case)
            result = subprocess.run([str(exe), str(index), str(count)], cwd=case,
                                    capture_output=True, text=True, timeout=60)
            if check is None:
                assert result.returncode == 0, result.stdout + result.stderr
                print(result.stdout, end="")
            else:
                assert result.returncode == 1 and f"FAIL {check}" in result.stdout.splitlines(), (
                    f"expected failure for {check!r}, got {result.returncode}\n{result.stdout}{result.stderr}")
                print(f"PASS planted fault: {check}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
