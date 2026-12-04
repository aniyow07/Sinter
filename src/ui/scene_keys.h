#pragma once

// The scene row of the jam screen: a key per scene (go to it, save, empty), and the Scenes key
// that plays them in order by itself (session::SceneChain).

#include "session/mix_session.h"
#include "ui/hardware.h"
#include "ui/notice.h"

namespace sinter::ui {

// The beat being heard, for the countdown on the scene coming next.
struct SceneClock {
    bool playing = false;
    double beat = 0.0;
    int beatsPerBar = 4;
};

// `label`: where the Scenes key goes; `keys`: the row of scene keys. The scene coming next
// flashes with the bars left until it is heard.
void drawSceneKeys(Hardware& hw, const Box& label, const Box& keys, session::MixSession& mix, const SceneClock& clock, Notice& notice);

}  // namespace sinter::ui
