#pragma once

// Effect: one hold-to-play effect (dsp/hold_effects.h runs them). Realtime safe after prepare().
// A new effect is one file here, plus its line in the lists of hold_effects.h/.cpp.

namespace sinter::dsp {

struct Stereo {
    float l = 0.0f, r = 0.0f;
};

// What an effect may follow.
struct EffectTime {
    double framesPerBeat = 24000.0;  // master tempo
    double beat = 0.0;               // master beat of the first frame of the block; then of each frame
    double stutterBeats = 0.125;
    float amount = 1.0f;             // of this effect, 0 to 1
};

class Effect {
public:
    virtual ~Effect() = default;
    virtual void prepare(double sampleRate) = 0;  // allocates
    virtual void reset() noexcept = 0;            // forget the past (a new playback)
    virtual void press(const EffectTime& time) noexcept = 0;
    virtual void release() noexcept {}

    // Every frame, also while the effect is off: for effects that play the past.
    virtual void listen(Stereo) noexcept {}

    // Replacing effects: the sound instead of `in`. The runner fades between the two.
    virtual Stereo process(Stereo in, const EffectTime& time) noexcept = 0;

    // True: it follows EffectTime::amount by itself; else the runner mixes that much of it in.
    virtual bool usesAmount() const noexcept { return false; }

    // Tail effects (echo, reverb): process() gets the sound sent to them, gives what is added to
    // the mix, and keeps being called after the release until ringing() is false.
    // A replacing effect may ring too (fade): after the release the runner keeps it in,
    // without its 10 ms fade back, until ringing() is false. It must end where it gives `in`.
    virtual bool hasTail() const noexcept { return false; }
    virtual bool ringing() const noexcept { return false; }
};

}  // namespace sinter::dsp
