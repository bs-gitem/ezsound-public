// SPDX-License-Identifier: AGPL-3.0-or-later
// Prints the path that the install rule accepts. Touches nothing. usage: <programFiles> <file> <relative>
#include "../src/InstallPlace.h"

#include <cstdio>

int wmain(int argc, wchar_t** argv) {
    if (argc != 4) return 2;
    const std::wstring accepted = ez::place::installedFile(argv[2], argv[1], argv[3]);
    std::printf("%s", accepted.empty() ? "refused" : "accepted");
    if (!accepted.empty() && accepted != ez::place::finalPath(argv[2])) return 1;
    return 0;
}
