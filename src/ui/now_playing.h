#pragma once

// What the mix plays, for the display and the beat lights at the top of every page.

#include "session/mix_session.h"
#include "ui/hardware.h"

namespace sinter::ui {

struct Heard {  // the beat being heard
    bool playing = false;
    double beat = 0.0;
    int beatsPerBar = 4;
};

// Its tempo and key (empty while there is no song to follow) and the light of the beat.
Hardware::Playing nowPlaying(const session::MixSession& mix, const Heard& heard);
// Which light of the bar is on: 0 on the first beat. Beats before 0 (the count-in) count too.
int beatLight(double beat, int lights);

}  // namespace sinter::ui
