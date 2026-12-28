#pragma once
#include "EZEdition.h"
// Offline checks for the hands-free control actions. Included by EZConsole.h after the Console class.
// which: relay, controller (needs the mock sidecar), quit, gate, name. No audio engine, no device.
inline bool Console::checkControl(const String&) { return false; }
