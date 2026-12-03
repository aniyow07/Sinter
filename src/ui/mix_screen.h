#pragma once

// MixScreen: export the mix, the hold effects, and how the mix plays.

#include "audio/exporter.h"
#include "audio/mixer.h"
#include "session/app_settings.h"
#include "session/mix_session.h"
#include "ui/effect_keys.h"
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
        EffectControls& effects;
        dsp::HoldEffects::Held held;  // playing now
    };
    Action draw(Hardware& hw, const Context& c);
    dsp::HoldEffects::Held heldEffects() const { return held_; }  // with the mouse, this frame

private:
    void drawExport(Hardware& hw, const Context& c);

    int bars_ = 16;
    bool fade_ = true;
    dsp::HoldEffects::Held held_ = 0;
};

}  // namespace sinter::ui
