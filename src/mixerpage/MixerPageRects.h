#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>
#include "../EZMixerModels.h"
#include "../EZRack.h"
#include "../ui/All.h"
#include "../EZEdition.h"

namespace ez {

inline constexpr ui::MixerRect ezs041MixerPageRects[] {
    {"submix.card",226,568,323,116}, {"listen.card",558,568,581,116}, {"audience.card",1148,568,510,116},
    {"submix.glyph",245,578,22,22}, {"listen.glyph",575,578,24,24}, {"audience.glyph",1165,578,24,24},
    {"submix.heading",279,577,240,26}, {"listen.heading",613,577,350,26}, {"audience.heading",1204,577,430,26},
    {"submix.button.0",251,616,138,46}, {"submix.button.1",397,616,138,46},
    {"listen.row.0",574,609,410,31}, {"listen.row.1",574,645,410,31}, {"audience.row",1170,621,358,33},
    {"listen.typeLabel",1000,597,124,22}, {"listen.type",1000,623,124,32},
    {"audience.formatLabel",1540,597,106,22}, {"audience.format",1540,621,106,33},
    {"mixer.tabs",226,702,452,42}, {"mixer.panel",226,744,1432,175}, {"mixer.tab.0",226,702,230,42}, {"mixer.tab.1",456,702,222,42},
    {"mixer.tabGlyph.0",256,711,24,24}, {"mixer.tabGlyph.1",486,711,24,24},
    {"mixer.tabLabel.0",296,702,160,42}, {"mixer.tabLabel.1",526,702,152,42},
    {"assignments.column.0",245,756,438,151}, {"assignments.column.1",722,756,443,151},
    {"assignments.column.2",1204,756,433,151}, {"assignments.divider.0",700,756,1,151},
    {"assignments.divider.1",1183,756,1,151}, {"assignments.heading",0,0,0,40},
    {"assignments.row",0,41,0,33}, {"assignments.appContent",1204,797,415,110}, {"assignments.scroll",1627,797,10,110},
    {"routing.header",236,754,1412,30}, {"routing.body",236,784,1412,125},
    {"routing.column.0",236,754,422,155}, {"routing.column.1",658,754,311,155},
    {"routing.column.2",969,754,330,155}, {"routing.column.3",1299,754,349,155},
    {"routing.group",0,0,1412,25}, {"routing.row",0,0,1412,28},
    {"routing.cell",10,2,20,4}, {"routing.scroll",1638,784,10,125}
};

inline const ui::MixerRect& mixerPageRect(std::string_view id) {
    const auto it=std::find_if(std::begin(ezs041MixerPageRects),std::end(ezs041MixerPageRects),
        [id](const auto& entry){return id==entry.id;});
    jassert(it!=std::end(ezs041MixerPageRects));
    return it!=std::end(ezs041MixerPageRects)?*it:ezs041MixerPageRects[0];
}

}
