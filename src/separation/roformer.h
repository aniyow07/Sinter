#pragma once

// Host code around an exported RoFormer vocal network (BS or Mel-Band: same interface) (C++ port of tools/export/roformer_host.py):
//
//   separateRoformer(mix)              whole song -> vocals (instrumental = mix - vocals)
//     peak-limit the input to 0.9
//     for each chunk (8 s, step 2 s):  roformerChunkStarts()
//       features(chunk)                STFT -> network input (1, T, F*S*2)
//       network(features)              ONNX: complex mask, same layout
//       applyMask(mask)                complex multiply + iSTFT -> audio
//       Hamming-weighted overlap-add
//
// Background threads only (allocates, takes seconds per chunk).

#include "separation/planar.h"
#include "separation/stft.h"

#include <cstdint>
#include <span>
#include <vector>

namespace sinter::separation {

struct RoformerConfig {
    int sampleRate = 44100;
    int channels = 2;
    int nfft = 2048;
    int hop = 441;
    int frames = 801;        // frames per chunk
    int overlap = 4;         // chunks covering each sample
    float inputPeak = 0.9f;  // louder input is scaled down to this peak, and back up after

    int chunkSamples() const { return hop * (frames - 1); }  // 352800 = 8 s
    int step() const { return chunkSamples() / overlap; }
    int bins() const { return nfft / 2 + 1; }
    int featureSize() const { return bins() * channels * 2; }
};

// features (1, frames, featureSize) -> mask (1, 1, frames, featureSize), both [frame][freq][channel][re, im].
using RoformerNetwork = std::function<void(std::span<const float> features, std::vector<float>& mask)>;

// Symmetric Hamming window (scipy.signal.windows.hamming).
std::vector<float> hammingWindow(int n);

// Chunk start offsets: every `step`, and the last chunk ends exactly at `length`.
std::vector<int64_t> roformerChunkStarts(int64_t length, int64_t chunk, int64_t step);

// One chunk: features in, mask in, audio out. Keeps the chunk's spectrogram in between.
class RoformerChunk {
public:
    explicit RoformerChunk(const RoformerConfig& config);

    // chunk: channels x chunkSamples, channel after channel -> network input.
    void features(std::span<const float> chunk, std::vector<float>& features);

    // mask (from the network) x the last features() spectrogram -> out: channels x chunkSamples.
    void applyMask(std::span<const float> mask, std::span<float> out);

private:
    RoformerConfig config_;
    Stft stft_;
    std::vector<Complex> spectrum_;  // [channel][bin][frame]
    std::vector<Complex> masked_;    // one channel
};

// Whole song -> vocals at the mix's own level. False if `progress` stopped it.
// Songs shorter than one chunk are zero-padded (the network has a fixed length).
bool separateRoformer(const Planar& mix, const RoformerNetwork& network, const RoformerConfig& config,
                      Planar& vocals, const Progress& progress = {});

}  // namespace sinter::separation
