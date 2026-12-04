#pragma once

// HelpScreen: the keys and mouse moves.

#include "ui/hardware.h"

#include "ui/effect_tabs.h"

namespace sinter::ui {

class HelpScreen {
public:
    bool draw(Hardware& hw, const EffectTabs& tabs);  // true: back
};

}  // namespace sinter::ui
