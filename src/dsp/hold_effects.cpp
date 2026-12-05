#include "dsp/hold_effects.h"

#include "dsp/effects/auto_wah.h"
#include "dsp/effects/backspin.h"
#include "dsp/effects/crush.h"
#include "dsp/effects/echo.h"
#include "dsp/effects/echo_throw.h"
#include "dsp/effects/fade.h"
#include "dsp/effects/filters.h"
#include "dsp/effects/flanger.h"
#include "dsp/effects/freeze.h"
#include "dsp/effects/gate.h"
#include "dsp/effects/lo_fi.h"
#include "dsp/effects/metal.h"
#include "dsp/effects/phaser.h"
#include "dsp/effects/ping_pong.h"
#include "dsp/effects/reverb.h"
#include "dsp/effects/reverse.h"
#include "dsp/effects/slicer.h"
#include "dsp/effects/stutter.h"
#include "dsp/effects/tape_stop.h"
#include "dsp/effects/telephone.h"

#include <algorithm>

namespace sinter::dsp {

// In the order the sound goes through them: what plays the past first, the tails, then the fade
// (so it fades the tails too).
HoldEffects::HoldEffects()
    : chain_{{
          {Kind::Stutter, std::make_unique<Stutter>(), {}},
          {Kind::Slicer, std::make_unique<Slicer>(), {}},
          {Kind::Reverse, std::make_unique<Reverse>(), {}},
          {Kind::Backspin, std::make_unique<Backspin>(), {}},
          {Kind::TapeStop, std::make_unique<TapeStop>(), {}},
          {Kind::Crush, std::make_unique<Crush>(), {}},
          {Kind::LoFi, std::make_unique<LoFi>(), {}},
          {Kind::Telephone, std::make_unique<Telephone>(), {}},
          {Kind::Filter, std::make_unique<Filter>(), {}},
          {Kind::BassCut, std::make_unique<BassCut>(), {}},
          {Kind::AutoWah, std::make_unique<AutoWah>(), {}},
          {Kind::Phaser, std::make_unique<Phaser>(), {}},
          {Kind::Flanger, std::make_unique<Flanger>(), {}},
          {Kind::Metal, std::make_unique<Metal>(), {}},
          {Kind::Gate, std::make_unique<Gate>(), {}},
          {Kind::EchoThrow, std::make_unique<EchoThrow>(), {}},
          {Kind::Echo, std::make_unique<Echo>(), {}},
          {Kind::PingPong, std::make_unique<PingPong>(), {}},
          {Kind::Freeze, std::make_unique<Freeze>(), {}},
          {Kind::Reverb, std::make_unique<Reverb>(), {}},
          {Kind::Fade, std::make_unique<Fade>(), {}},
      }}
{
}

void HoldEffects::prepare(double sampleRate)
{
    for (auto& s : chain_) {
        s.effect->prepare(sampleRate);
        s.wet.prepare(sampleRate, kFadeSeconds);
    }
    tails_.prepare(sampleRate, kFadeSeconds);
    reset();
}

void HoldEffects::reset() noexcept
{
    for (auto& s : chain_) {
        s.effect->reset();
        s.wet.reset(0.0f);
        s.held = false;
    }
    tails_.reset(1.0f);
}

void HoldEffects::setAmount(Kind kind, float amount) noexcept
{
    for (auto& s : chain_)
        if (s.kind == kind) s.amount = std::clamp(amount, 0.0f, 1.0f);
}

bool HoldEffects::active() const noexcept
{
    return std::any_of(chain_.begin(), chain_.end(), [&](const Stage& s) {
        if (s.held || s.wet.current() > 0.0f) return true;
        return s.effect->ringing() && (tails_.current() > 0.0f || tails_.target() > 0.0f);
    });
}

void HoldEffects::process(float* left, float* right, int frames, Held held, EffectTime time, bool tails) noexcept
{
    for (auto& s : chain_) {
        const bool want = (held & bit(s.kind)) != 0;
        time.amount = s.amount;
        if (want && !s.held) s.effect->press(time);
        if (!want && s.held) s.effect->release();
        s.held = want;
        const bool on = want || (!s.effect->hasTail() && s.effect->ringing());  // a replacing effect still ringing stays in
        s.wet.setTarget(!on ? 0.0f : s.effect->usesAmount() ? 1.0f : s.amount);
    }
    tails_.setTarget(tails ? 1.0f : 0.0f);

    const double startBeat = time.beat, beatsPerFrame = 1.0 / std::max(1.0, time.framesPerBeat);
    for (int f = 0; f < frames; ++f) {
        time.beat = startBeat + f * beatsPerFrame;
        Stereo mix{left[f], right[f]};
        const float tailGain = tails_.next();
        for (auto& s : chain_) {
            s.effect->listen(mix);
            const bool off = s.wet.isSettled() && s.wet.current() == 0.0f;
            if (off && !s.effect->ringing()) continue;
            const float w = s.wet.next();
            time.amount = s.amount;
            if (s.effect->hasTail()) {
                const Stereo add = s.effect->process({w * mix.l, w * mix.r}, time);
                mix.l += tailGain * add.l;
                mix.r += tailGain * add.r;
            } else {
                const Stereo fx = s.effect->process(mix, time);
                mix.l += w * (fx.l - mix.l);
                mix.r += w * (fx.r - mix.r);
            }
        }
        left[f] = mix.l;
        right[f] = mix.r;
    }
}

}  // namespace sinter::dsp
