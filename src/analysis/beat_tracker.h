#pragma once

// Beat tracking with Beat This! (C++ port of tools/export/beat_this_host.py):
//
//   trackBeats(mono 22050 Hz)         song -> beat times, Beat 1 times (seconds)
//     logMel(x)                       STFT (1024, hop 441, /sqrt(1024)) -> |.| -> slaney mel 128 -> log1p(1000 x)
//     1500-frame chunks               6-frame borders, last chunk aligned to the end
//     network(chunk)                  ONNX: beat + downbeat logits per frame
//     decodeBeats (beat_decoder.h)    sigmoid -> bar-pointer Viterbi, gaps, holes, sub-frame timing
//   or, with decode = false (Beat This!'s own way, kept for the parity tests):
//     pickPeaks                       local max within +-3 frames, logit > 0, adjacent peaks merged
//     each Beat 1 moved to the nearest beat
//
// Background threads only (allocates; the network takes ~0.1-1 s per song).

#include "separation/planar.h"

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace sinter::analysis {

struct BeatConfig {
    int sampleRate = 22050;
    int nfft = 1024;
    int hop = 441;
    int mels = 128;
    double fMin = 30.0;
    double fMax = 11000.0;
    double logMultiplier = 1000.0;
    int chunk = 1500;
    int border = 6;
    bool decode = true;  // beats from the bar decoder (false: peak picking)

    double fps() const { return static_cast<double>(sampleRate) / hop; }  // 50
};

struct Beats {
    std::vector<double> beats;      // seconds
    std::vector<double> downbeats;  // seconds, each equal to one of `beats`
};

// spect (1, T, mels) -> beat logits (T) + downbeat logits (T).
using BeatNetwork = std::function<void(std::span<const float> spect, int frames, std::vector<float>& beat,
                                       std::vector<float>& downbeat)>;

// (nfft/2+1) x mels triangular filters, row-major [freq][mel] (torchaudio melscale_fbanks, slaney, no norm).
std::vector<float> melFilterbank(const BeatConfig& config);

// Mono audio at config.sampleRate -> (frames x mels) log-mel spectrogram, row-major [frame][mel].
std::vector<float> logMel(std::span<const float> mono, const BeatConfig& config);

// Chunk start frames (may be negative: zero padding before the song).
std::vector<int> beatChunkStarts(int frames, const BeatConfig& config);

// Log-mel (frames x mels) -> beat and downbeat logits per frame, through `network`.
void frameLogits(std::span<const float> spect, int frames, const BeatNetwork& network, const BeatConfig& config,
                 std::vector<float>& beat, std::vector<float>& downbeat);

// Peak frames (fractional where adjacent peaks were merged).
std::vector<double> pickPeaks(std::span<const float> logits);

Beats beatsFromLogits(std::span<const float> beat, std::span<const float> downbeat, const BeatConfig& config);

// Logits -> probabilities -> the bar decoder (beat_decoder.h).
Beats decodeFromLogits(std::span<const float> beat, std::span<const float> downbeat, const BeatConfig& config);

// The whole chain on mono audio at config.sampleRate.
Beats trackBeats(std::span<const float> mono, const BeatNetwork& network, const BeatConfig& config = {});

// Song (any rate, any channels) -> mono at config.sampleRate, as Beat This! expects.
std::vector<float> beatInput(const separation::Planar& channels, double sampleRate, const BeatConfig& config = {});

// Median tempo in BPM from beat times (0 if fewer than 2 beats).
double medianBpm(std::span<const double> beats);

// How steady a song's beats are, for the "check this song" warning. A song is shaky when more
// than 5% of its bars have an unusual number of beats (the decoder could not find one bar length:
// rubato, tempo or metre changes) or more than 5% of its beat gaps are 15% off the median.
struct BeatQuality {
    double oddGaps = 0.0;        // share of beat gaps more than 15% off the median gap
    double irregularBars = 0.0;  // share of bars whose beat count is not the most common one
    int beatsPerBar = 0;         // the most common beat count per bar (0: under 2 Beat 1s)
    bool shaky = false;
};
BeatQuality beatQuality(std::span<const double> beats, std::span<const std::int32_t> downbeatIndices);

}  // namespace sinter::analysis
