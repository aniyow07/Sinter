#pragma once

// SettingsScreen: theme, fonts, text size and the guitar and piano columns.

#include "session/app_settings.h"
#include "ui/hardware.h"

namespace sinter::ui {

// Draws it and changes `settings`; true when Back was pressed.
bool drawSettingsScreen(Hardware& hw, session::AppSettings& settings);

}  // namespace sinter::ui
