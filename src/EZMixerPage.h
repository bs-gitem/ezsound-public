#pragma once
// Lane B5: the parts of the reference mixer page that are not a strip. One header per widget in mixerpage/.
//   MixerBottomBar  : Submix + Listening Device (A and B) + Audience Mix Device, below the strips (ui::DeviceRow).
//   MixerTabs       : ASSIGNMENTS / ROUTING TABLE (ui::TabBar), each pane reads its model from EZMixerModels.h.
// All are views. They draw with src/ui parts and keep no mixer state of their own.
#include "mixerpage/MixerPageRects.h"
#include "mixerpage/MixerListViewport.h"
#include "mixerpage/MixerBottomBar.h"
#include "mixerpage/InfoBox.h"
#include "mixerpage/AssignmentsPane.h"
#include "mixerpage/RoutingPane.h"
#include "mixerpage/MixerTabs.h"
#include "EZEdition.h"
