#pragma once

// SettingsScreen: theme, fonts, text size, guitar and piano columns, sound delay; and the credits.

#include "session/app_settings.h"
#include "ui/hardware.h"

namespace sinter::ui {

class SettingsScreen {
public:
    void draw(Hardware& hw, session::AppSettings& settings);  // changes them
    bool showsCredits() const { return credits_; }            // Esc closes them

private:
    bool credits_ = false;
};

}  // namespace sinter::ui
