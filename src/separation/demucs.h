#pragma once

// Host code around one exported htdemucs network (C++ port of tools/export/demucs_host.py,
// itself a copy of demucs 4.0.1 apply_model with shifts=0, overlap 0.25):
//
//   separateDemucs(mix)                 whole song -> 4 stems
//     for each overlapping chunk:       demucsChunkPlacement()
//       inputs(chunk)                   STFT -> complex-as-channels spectrogram
//       network(chunk, mag)             ONNX: frequency-branch + time-branch outputs
//       outputs(freq, time)             iSTFT of the frequency branch + the time branch
//       triangle-weighted overlap-add
//
// htdemucs_ft is a bag of 4 such networks; the stem splitter averages them.
// Background threads only.

#include "separation/planar.h"
#include "separation/stft.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace sinter::separation {

struct DemucsConfig {
    int sampleRate = 44100;
    int channels = 2;
    std::vector<std::string> sources{"drums", "bass", "other", "vocals"};
    int segmentSamples = 343980;  // the network's fixed input length (7.8 s)
    int nfft = 4096;
    int hop = 1024;
    double overlap = 0.25;

    int bins() const { return nfft / 2; }  // the Nyquist bin is dropped
    int frames() const { return (segmentSamples + hop - 1) / hop; }
    int stride() const { return static_cast<int>((1.0 - overlap) * segmentSamples); }
};

// mix (1, C, L) + mag (1, 2C, F, T) -> freqOut (1, S, 2C, F, T) + timeOut (1, S, C, L).
using DemucsNetwork = std::function<void(std::span<const float> mix, std::span<const float> mag,
                                         std::vector<float>& freqOut, std::vector<float>& timeOut)>;

// Where a chunk's audio comes from. The network input is segmentSamples long and starts
// at `inputStart` (may be negative or run past the end: zeros there); the chunk's own
// `valid` samples (from `offset`) sit at input[trim, trim + valid).
struct DemucsChunkPlacement {
    int64_t offset;
    int64_t inputStart;
    int valid;
    int trim;
};
std::vector<DemucsChunkPlacement> demucsChunkPlacements(int64_t length, const DemucsConfig& config);

// Triangle weight used to blend overlapping chunks (transition_power 1), peak 1.
std::vector<float> demucsTransitionWeight(int segmentSamples);

class DemucsChunk {
public:
    explicit DemucsChunk(const DemucsConfig& config);

    // chunk: C x segmentSamples, channel after channel -> mag (2C, F, T): [c0.re, c0.im, c1.re, c1.im].
    void inputs(std::span<const float> chunk, std::vector<float>& mag);

    // Network outputs -> stems (S, C, segmentSamples).
    void outputs(std::span<const float> freqOut, std::span<const float> timeOut, std::vector<float>& stems);

private:
    DemucsConfig config_;
    Stft stft_;
    std::vector<float> padded_;
    std::vector<Complex> spectrum_;  // full STFT of one padded channel
    std::vector<float> audio_;       // iSTFT output of one channel
};

// Whole song (C channels) -> stems[source][channel]. False if `progress` stopped it.
bool separateDemucs(const Planar& mix, const DemucsNetwork& network, const DemucsConfig& config,
                    std::vector<Planar>& stems, const Progress& progress = {});

}  // namespace sinter::separation
