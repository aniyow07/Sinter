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
//
// Part beats: the warp's own beat axis (part beat 0 = the song's first Beat 1). Normally the
// part plays part beat = master beat; start() can add an offset, so the mixer can play a section
// at any point of the master grid (and loop it with a second renderer on the same source).

#include "dsp/beat_warp.h"
#include "dsp/stretcher.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace sinter {

struct PartSource {
    std::vector<std::vector<float>> channels;  // the stem, 1 or 2 channels
    double sampleRate = 44100.0;
    float gain = 1.0f;                         // the stem's stored gain
    float matchGain = 1.0f;                    // loudness matching; the mixer applies it when matched
    dsp::BeatWarp warp;                        // master beat -> song time
    double transposeSemitones = 0.0;           // key shift + tuning (rate change is added here)

    // A section of the song in part beats, whole bars: [start, end).
    struct SectionLoop {
        double start = 0.0;
        double end = 0.0;
        bool operator==(const SectionLoop&) const = default;
    };
    std::optional<SectionLoop> loop;           // play only this section, over and over (nullopt: the whole song)
};

// A section (song seconds, its first Beat 1 to the next section's) as a loop on the part's bar
// grid: both ends rounded to the nearest bar line of the warp, at least one bar long.
PartSource::SectionLoop sectionLoop(const dsp::BeatWarp& warp, double startSeconds, double endSeconds, int beatsPerBar);

class PartRenderer {
public:
    PartRenderer(PartSource source, double outputRate, int maxFrames = 4096);
    // Shares the source (and its audio) with other renderers.
    PartRenderer(std::shared_ptr<const PartSource> source, double outputRate, int maxFrames = 4096);

    // Jumps to `masterBeat` (primes the stretcher with the audio before it). Output frames
    // advance by `beatsPerFrame` master beats each (master BPM / 60 / output rate). The part
    // plays part beat masterBeat + partOffset.
    void start(double masterBeat, double beatsPerFrame, double partOffset = 0.0);
    // Writes the next `frames` (<= maxFrames) stereo frames into out[0], out[1] (overwrites).
    void render(float* const* out, int frames);

    double masterBeat() const;  // master beat of the next frame render() writes
    double partOffset() const { return offset_; }
    const PartSource& source() const { return *source_; }
    const std::shared_ptr<const PartSource>& sharedSource() const { return source_; }

private:
    double inputPosition(double masterBeat) const;  // source frame (fractional) incl. look-ahead
    void readInput(int64_t from, int frames);       // into input_ (zeros outside the song)

    std::shared_ptr<const PartSource> source_;
    double outputRate_;
    int maxFrames_;
    dsp::Stretcher stretcher_;
    std::vector<std::vector<float>> input_;
    std::vector<std::vector<float>> output_;
    double startBeat_ = 0.0;
    double beatsPerFrame_ = 0.0;
    double offset_ = 0.0;     // part beat - master beat
    int64_t rendered_ = 0;    // output frames since start()
    int64_t inputCursor_ = 0; // next source frame to feed
};

}  // namespace sinter
