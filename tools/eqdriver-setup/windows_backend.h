// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <memory>

#include "../../src/EqualizerDriverProbe.h"
#include "setup.h"

namespace ez::eqdriver {

// packageFolder holds the driver files beside the program.
std::unique_ptr<Backend> makeWindowsBackend(std::wstring packageFolder);

}
