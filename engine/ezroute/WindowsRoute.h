// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "Route.h"

namespace ez::ownaudio {

// Called before normal application startup. It only opens Core Audio for
// recovery when a journal from an earlier run exists.
void recoverAtStartup();
std::string recoveryProblem();
std::size_t startupWaitingRestores();
int watchdogMain(const wchar_t* parent, const wchar_t* ready, const wchar_t* stopEvents);
Route::Factory windowsPlatform(RelayDspGate&);
}
