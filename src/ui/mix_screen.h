#pragma once

// MixScreen: export the mix, the hold effects, and how the mix plays.

#include "audio/exporter.h"
#include "audio/mixer.h"
#include "session/app_settings.h"
#include "session/mix_session.h"
#include "ui/hardware.h"

namespace sinter::ui {

class MixScreen {
public:
    enum class Action { None, Back, Visuals };
    struct Context {
        session::MixSession& mix;
        Mixer& mixer;
        Exporter& exporter;
        const session::AppSettings& settings;  // the file format
    };
    Action draw(Hardware& hw, const Context& c);
    int heldEffect() const { return held_; }  // this frame: 1 stutter, 2 filter, 3 tape stop; 0 none

private:
    void drawExport(Hardware& hw, const Context& c);

    int bars_ = 16;
    bool fade_ = true;
    int held_ = 0;
};

}  // namespace sinter::ui
