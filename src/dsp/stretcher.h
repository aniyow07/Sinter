#pragma once

// Stretcher: time-stretch and pitch-shift one stereo part (Signalsmith Stretch, MIT).
// Render-ahead worker only: process() does not allocate after configure(), but it is far too
// heavy for the audio callback.
//
//     Stretcher s;
//     s.configure(2, 48000.0);                 // allocates
//     s.setTransposeSemitones(-2.0 + 0.31);    // key shift + tuning (+ rate change, see below)
//     s.process(in, inFrames, out, outFrames); // inFrames != outFrames stretches time
//
// Pitch is kept per sample: to play 44.1 kHz input at 48 kHz, transpose by
// 12 * log2(44100 / 48000) semitones as well (rateChangeSemitones).

#include <memory>

namespace sinter::dsp {

class Stretcher {
public:
    Stretcher();
    ~Stretcher();
    Stretcher(const Stretcher&) = delete;
    Stretcher& operator=(const Stretcher&) = delete;

    // Allocates. sampleRate: the rate process() works at (the input's).
    void configure(int channels, double sampleRate);
    void reset();
    void setTransposeSemitones(double semitones);

    // Samples of input the stretcher looks ahead, and samples of delay on its output.
    int inputLatency() const;
    int outputLatency() const;

    // in[channel][0..inFrames), out[channel][0..outFrames). out is overwritten.
    void process(const float* const* in, int inFrames, float* const* out, int outFrames);

    // Primes the stretcher with input that ends at the next sample to be processed, so output
    // starts right away (no fade-in). playbackRate: input frames per output frame.
    void seek(const float* const* in, int inFrames, double playbackRate);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Semitones that make audio at `fromRate` keep its pitch when played at `toRate`.
double rateChangeSemitones(double fromRate, double toRate);

}  // namespace sinter::dsp
