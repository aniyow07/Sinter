#pragma once

// HelpScreen: the keys and mouse moves.

#include "ui/hardware.h"

namespace sinter::ui {

class HelpScreen {
public:
    bool draw(Hardware& hw);  // true: back
};

}  // namespace sinter::ui
