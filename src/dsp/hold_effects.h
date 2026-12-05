#pragma once

// HoldEffects: performance effects on the master bus that play only while their key is held
// (docs/DESIGN.md, Features 11). Realtime safe after prepare(). Each effect is its own file in
// dsp/effects; this class runs them one after the other, so any of them can be held together.
//
// The input keeps flowing underneath every effect (the mixer's beat grid never stops). A
// replacing effect gives  in + wet * (effect - in)  with `wet` ramped over 10 ms, so a press
// fades it in and a release fades straight back: whatever was skipped while holding is gone, and
// the music lands exactly where it would have been. A tail effect (echo, reverb) is sent the
// sound while held, adds to it, and rings on after the release.
//
// To add one: its file in dsp/effects, its Kind and line in kEffects here, and its place in the
// chain in hold_effects.cpp. The screens and keys read kEffects.

#include "dsp/effects/effect.h"
#include "dsp/linear_ramp.h"

#include <array>
#include <cstdint>
#include <memory>

namespace sinter::dsp {

class HoldEffects {
public:
    enum class Kind { Stutter, Filter, TapeStop, Echo, Reverb, BassCut, Reverse, Gate, Crush, EchoThrow, PingPong, Freeze, Backspin, Slicer, Flanger, Phaser,
                      AutoWah, Telephone, Metal, LoFi, Fade };
    struct Info {
        Kind kind;
        const char* id;    // stable: saved in the settings (the effect tabs); never change one
        const char* name;
        const char* help;
    };
    // In key order: the first is key 1.
    static constexpr std::array<Info, 21> kEffects{{
        {Kind::Stutter, "stutter", "Stutter", "Repeats the last moment; Roll sets how long"},
        {Kind::Filter, "filter", "Filter", "Closes down to the lows over 2 beats"},
        {Kind::TapeStop, "tape-stop", "Tape stop", "Slows to a stop over 1 beat"},
        {Kind::Echo, "echo", "Echo", "Repeats every 3/4 beat, fading out"},
        {Kind::Reverb, "reverb", "Reverb", "A big room that rings on after you let go"},
        {Kind::BassCut, "bass-cut", "Bass cut", "Takes the lows away over 2 beats"},
        {Kind::Reverse, "reverse", "Reverse", "Plays the last beat backwards"},
        {Kind::Gate, "gate", "Gate", "Chops the sound 4 times a beat"},
        {Kind::Crush, "crush", "Crush", "Crunchy, lo-fi sound"},
        {Kind::EchoThrow, "throw", "Throw", "Only the last half beat echoes on, over the music"},
        {Kind::PingPong, "ping-pong", "Ping-pong", "Echoes that jump from side to side"},
        {Kind::Freeze, "freeze", "Freeze", "Holds this moment as an endless wash"},
        {Kind::Backspin, "backspin", "Backspin", "Pulls the record back, to a stop"},
        {Kind::Slicer, "slicer", "Slicer", "Plays the half beats in another order"},
        {Kind::Flanger, "flanger", "Flanger", "A jet plane sweep"},
        {Kind::Phaser, "phaser", "Phaser", "A soft, swirling sweep"},
        {Kind::AutoWah, "wah", "Wah", "A ringing filter that opens on every 1/8 note"},
        {Kind::Telephone, "phone", "Phone", "Only the middle: a voice on the radio"},
        {Kind::Metal, "metal", "Metal", "The whole mix rings like a sheet of metal"},
        {Kind::LoFi, "lo-fi", "Lo-fi", "An old record: dull, wobbly, crackling"},
        {Kind::Fade, "fade", "Fade", "Fades the mix out over 1 bar; back in over 1 bar on release"},
    }};
    static constexpr int kCount = static_cast<int>(kEffects.size());
    static constexpr double kFadeSeconds = 0.010;  // press and release

    using Held = std::uint32_t;  // the held effects, one bit each
    static constexpr Held bit(Kind k) noexcept { return 1u << static_cast<unsigned>(k); }

    HoldEffects();

    // Allocates. Not realtime safe.
    void prepare(double sampleRate);
    void reset() noexcept;  // forget the past (a new playback)

    // Audio thread. In place, stereo. `tails` false: the mix has stopped, what still rings fades
    // out over 10 ms.
    void process(float* left, float* right, int frames, Held held, EffectTime time, bool tails = true) noexcept;

    // Audio thread: how much of an effect, 0 to 1 (1 until told otherwise).
    void setAmount(Kind kind, float amount) noexcept;

    bool active() const noexcept;  // something is held, fading out or ringing

private:
    struct Stage {
        Kind kind;
        std::unique_ptr<Effect> effect;
        LinearRamp wet;
        bool held = false;
        float amount = 1.0f;
    };
    std::array<Stage, kEffects.size()> chain_;
    LinearRamp tails_;
};

}  // namespace sinter::dsp
