#pragma once

// The scene row of the jam screen: a key per scene (go to it, save, empty), and the Scenes key
// that plays them in order by itself (session::SceneChain).

#include "session/mix_session.h"
#include "ui/hardware.h"
#include "ui/notice.h"

namespace sinter::ui {

// `label`: where the Scenes key goes; `keys`: the row of scene keys.
void drawSceneKeys(Hardware& hw, const Box& label, const Box& keys, session::MixSession& mix, Notice& notice);

}  // namespace sinter::ui
