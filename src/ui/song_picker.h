#pragma once

// SongPicker: which songs of the library the project uses. Lit ones get a row of pads.

#include "session/mix_session.h"
#include "ui/hardware.h"
#include "ui/song_list_view.h"

#include <string>

namespace sinter::ui {

class SongPicker {
public:
    enum class Action { None, Done, Library };
    Action draw(Hardware& hw, session::MixSession& mix);

private:
    SongListView list_;
    std::string note_;  // why a song could not be taken out
};

}  // namespace sinter::ui
