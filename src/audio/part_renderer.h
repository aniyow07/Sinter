#pragma once

// PartRenderer: one part (a stem) played on the master beat grid, stretched to the master tempo
// and shifted to the master key. Render-ahead worker only (heavy; see dsp::Stretcher).
//
//     PartRenderer part(std::move(source), 48000.0);   // allocates
//     part.start(masterBeat, beatsPerFrame);            // primes the stretcher at that beat
//     part.render(out, frames);                         // the next `frames` output frames
//
// Output frame n of a render() call sits at master beat start + (rendered + n) * beatsPerFrame.
// The stretcher's own delay is compensated: it is fed input ahead of the output it returns.

#include "dsp/beat_warp.h"
#include "dsp/stretcher.h"

#include <cstdint>
#include <vector>

namespace sinter {

struct PartSource {
    std::vector<std::vector<float>> channels;  // the stem, 1 or 2 channels
    double sampleRate = 44100.0;
    float gain = 1.0f;                         // the stem's stored gain
    float matchGain = 1.0f;                    // loudness matching; the mixer applies it when matched
    dsp::BeatWarp warp;                        // master beat -> song time
    double transposeSemitones = 0.0;           // key shift + tuning (rate change is added here)
};

class PartRenderer {
public:
    PartRenderer(PartSource source, double outputRate, int maxFrames = 4096);

    // Jumps to `masterBeat` (primes the stretcher with the audio before it). Output frames
    // advance by `beatsPerFrame` master beats each (master BPM / 60 / output rate).
    void start(double masterBeat, double beatsPerFrame);
    // Writes the next `frames` (<= maxFrames) stereo frames into out[0], out[1] (overwrites).
    void render(float* const* out, int frames);

    double masterBeat() const;  // master beat of the next frame render() writes
    const PartSource& source() const { return source_; }

private:
    double inputPosition(double masterBeat) const;  // source frame (fractional) incl. look-ahead
    void readInput(int64_t from, int frames);       // into input_ (zeros outside the song)

    PartSource source_;
    double outputRate_;
    int maxFrames_;
    dsp::Stretcher stretcher_;
    std::vector<std::vector<float>> input_;
    std::vector<std::vector<float>> output_;
    double startBeat_ = 0.0;
    double beatsPerFrame_ = 0.0;
    int64_t rendered_ = 0;    // output frames since start()
    int64_t inputCursor_ = 0; // next source frame to feed
};

}  // namespace sinter
