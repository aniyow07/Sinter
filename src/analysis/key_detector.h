#pragma once

// Key and tuning with drone (C++ port of tools/export/drone_host.py):
//
//   detectKey(mono 22050 Hz)        song -> 24 key probabilities + tuning (cents from A440)
//     tuningCents(x)                 librosa.estimate_tuning: STFT 2048/512 peaks (150-4000 Hz),
//                                    parabolic interpolation, histogram of offsets from the semitone
//     CqtKernel(tuning) / cqt(x)     librosa.cqt as drone calls it (24 bins/octave, 208 bins from
//                                    4 semitones below C1, hop 4096), in one pass at the full rate
//     network(1, 192, T) -> 24       class = tonic * 2 + minor; softmax
//
// Background threads only (allocates; a few seconds per song).

#include <array>
#include <complex>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace sinter::analysis {

inline constexpr int kKeySampleRate = 22050;
inline constexpr int kCqtHop = 4096;
inline constexpr int kCqtBins = 208;      // 8 octaves + 4 semitones each side, 2 bins per semitone
inline constexpr int kCqtCoreBins = 192;  // what the network sees
inline constexpr int kCqtPadBins = 8;

struct KeyResult {
    std::array<float, 24> probabilities{};  // class = tonic * 2 + (minor ? 1 : 0), tonic 0 = C
    int key = 0;                            // the most likely class
    float confidence = 0.0f;                // its probability
    double tuningCents = 0.0;               // in [-50, 50): the song's offset from A440 tuning
};

// "C major", "A# minor", ...
std::string keyName(int key);

// features (1, 192, frames) -> 24 logits.
using KeyNetwork = std::function<std::array<float, 24>(std::span<const float> features, int frames)>;

// Peak frequencies used for tuning (estimate_tuning's selection), Hz.
std::vector<double> tuningPeaks(std::span<const float> mono22k);
// librosa.pitch_tuning: the most common offset from the nearest bin, in fractions of a bin [-0.5, 0.5).
double pitchTuning(std::span<const double> frequencies, int binsPerOctave);
double tuningCents(std::span<const float> mono22k);

class CqtKernel {
public:
    // tuningBins: offset of the first bin in fractions of a CQT bin (a quarter tone).
    explicit CqtKernel(double tuningBins);
    int fftSize() const { return fftSize_; }
    // (kCqtBins x frames) log1p |CQT|, row-major [bin][frame]; frames = 1 + len / kCqtHop.
    std::vector<float> transform(std::span<const float> mono22k) const;

private:
    struct Row {
        int first = 0;  // first FFT bin
        std::vector<std::complex<float>> weights;
    };
    int fftSize_ = 0;
    std::vector<Row> rows_;
    std::vector<float> scale_;  // 1 / sqrt(filter length)
};

// The whole chain on mono audio at 22050 Hz.
KeyResult detectKey(std::span<const float> mono22k, const KeyNetwork& network);

}  // namespace sinter::analysis
