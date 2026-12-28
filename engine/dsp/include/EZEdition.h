#pragma once

// The Windows build overlays the engine and places the edition header in the app source.
#define EZ_ENGINE_APP_EDITION "../../fxsound/Source/EZEdition.h"
#define EZ_ENGINE_TREE_EDITION "../../../src/EZEdition.h"
#if __has_include(EZ_ENGINE_APP_EDITION)
#include EZ_ENGINE_APP_EDITION
#else
#include EZ_ENGINE_TREE_EDITION
#endif
#undef EZ_ENGINE_TREE_EDITION
#undef EZ_ENGINE_APP_EDITION
