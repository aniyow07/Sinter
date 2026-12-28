#pragma once

// HelpScreen: the keys and mouse moves.

#include "ui/hardware.h"

#include "ui/effect_tabs.h"

namespace sinter::ui {

class HelpScreen {
public:
    void draw(Hardware& hw, const EffectTabs& tabs);
};

}  // namespace sinter::ui
