"""Exercise the Public FAC writer with file failures injected on a Linux host."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
WRITER = ROOT / "engine/dsp/ptutil/VALS/Valsfile.cpp"
FIXTURE = r"""
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#define PT_DECLSPEC
constexpr int OKAY = 0, NOT_OKAY = 1, MAX_PATH = 260;
constexpr int MOVEFILE_REPLACE_EXISTING = 1, MOVEFILE_WRITE_THROUGH = 2;
constexpr int VALS_NUM_MAIN_PARAMS = 2, VALS_NUM_ELEMENT_PARAMS = 2;
using PT_HANDLE = void;
using realtype = float;
struct valsHdlType {
    float file_version = 9;
    wchar_t* wcp_comment = nullptr;
    int double_params = 0, total_num_elements = 0;
    int main_params[2]{}, main_params_2[2]{};
    int element_params[1][2]{}, element_params_2[1][2]{};
    struct {
        int num_ints = 0, num_reals = 0, num_strings = 0;
        int int_vals[1]{};
        float real_vals[1]{};
        wchar_t* wcpp_strings[1]{};
    } app_depend;
    void* hp_graphicEq = nullptr;
    int i_eq_on = 1;
};

enum class Failure { none, staging, open, write, encoding, flush, close, replace };
Failure failure;
bool staged, closed;
int writes;
std::string pending, destination;
int GetTempFileNameW(const wchar_t*, const wchar_t*, int, wchar_t* name) {
    if (failure == Failure::staging) return 0;
    std::wcscpy(name, L"fixture.tmp");
    staged = true;
    return 1;
}
int _wfopen_s(FILE** stream, const wchar_t*, const wchar_t*) {
    if (failure == Failure::open) return 1;
    *stream = std::tmpfile();
    return *stream == nullptr;
}
int fixturePrint(FILE* stream, const char* format, ...) {
    if (failure == Failure::write && ++writes == 5) return -1;
    va_list args;
    va_start(args, format);
    const int result = std::vfprintf(stream, format, args);
    va_end(args);
    return result;
}
int fixtureFlush(FILE* stream) {
    const int result = std::fflush(stream);
    return failure == Failure::flush ? EOF : result;
}
int fixtureClose(FILE* stream) {
    std::rewind(stream);
    for (int ch; (ch = std::fgetc(stream)) != EOF;) pending += char(ch);
    const int result = std::fclose(stream);
    closed = true;
    return failure == Failure::close ? EOF : result;
}
bool MoveFileExW(const wchar_t*, const wchar_t* target, int flags) {
    assert(closed && staged && std::wstring(target) == L"fixture\\name.fac");
    assert(flags == (MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
    assert(failure == Failure::none || failure == Failure::replace);
    if (failure == Failure::replace) return false;
    destination = pending;
    staged = false;
    return true;
}
void DeleteFileW(const wchar_t*) { assert(staged); staged = false; }
int pstrCovertWideCharStringToUTF8String_WithAlloc(wchar_t*, char** bytes, int* length) {
    if (failure == Failure::encoding) return NOT_OKAY;
    const char name[] = "Studio preset";
    *bytes = static_cast<char*>(std::malloc(sizeof(name)));
    std::memcpy(*bytes, name, sizeof(name));
    *length = int(sizeof(name));
    return OKAY;
}
int GraphicEqGetNumBands(void*, int* out) { *out = 1; return OKAY; }
int GraphicEqGetBandCenterFrequency(void*, int, float* out) { *out = 100; return OKAY; }
int GraphicEqGetBandBoostCut(void*, int, float* out) { *out = 4; return OKAY; }

#define fprintf fixturePrint
#define fflush fixtureFlush
#define fclose fixtureClose
"""
CHECK = r"""
int main() {
    wchar_t comment[] = L"Studio preset", folder[] = L"fixture", name[] = L"name.fac";
    valsHdlType vals;
    vals.wcp_comment = comment;
    vals.hp_graphicEq = &vals;
    for (const auto fault : {Failure::staging, Failure::open, Failure::write, Failure::encoding,
                             Failure::flush, Failure::close, Failure::replace, Failure::none}) {
        failure = fault;
        closed = staged = false;
        writes = 0;
        pending.clear();
        destination = "last good preset";
        const int result = valsSave(&vals, folder, name);
        assert(!staged);
        if (fault != Failure::none) {
            assert(result == NOT_OKAY && destination == "last good preset");
            assert(closed == (fault != Failure::open && fault != Failure::staging));
        } else {
            assert(result == OKAY && destination.find("\nStudio preset\n") != std::string::npos);
            assert(destination.find("   4: Boost/Cut\n") != std::string::npos);
        }
    }
}
"""


def test():
    edition = ROOT / "scripts/edition.py"
    code = (subprocess.check_output([sys.executable, "-B", edition, "strip", "public", WRITER], text=True)
            if edition.exists() else WRITER.read_text(encoding="utf8"))
    start = code.index("namespace {\nbool writePreset(")
    end = code.index("\n/*", start)
    with tempfile.TemporaryDirectory(prefix="public-preset-", dir=Path.cwd()) as work:
        source = Path(work) / "preset.cpp"
        exe = Path(work) / "preset"
        source.write_text(FIXTURE + code[start:end] + CHECK, encoding="utf8")
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra",
                        "-Werror", source, "-o", exe], check=True)
        subprocess.run([exe], check=True)
    print("PASS Public FAC write, encoding, flush, close, replacement and failure cleanup")


if __name__ == "__main__":
    test()
