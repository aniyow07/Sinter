#pragma once

// Song sections with SongFormer (C++ port of tools/export/songformer_host.py):
//
//   findSections(mono 24 kHz)        song -> sections (start, end in seconds, label)
//     windows of 420 s               one window for any song under 7 minutes
//       per encoder (MuQ, MusicFM):  the whole window and every 30 s piece of it
//         mel(wave)                  ONNX: dB mel spectrogram, 100 frames per second
//         frontChunked               ONNX conv front end, 4000 mel frames at a time with 16 frames
//                                    of real context each side (identical to one run), -> 25 per second
//         encoder                    ONNX: Conformer layers 0..9 -> 1024 values per frame
//       4 embeddings stacked         MusicFM 30 s, MuQ 30 s, MusicFM 420 s, MuQ 420 s -> 4096 per frame
//       head                         ONNX: boundary + label logits, 8.333 frames per second
//     sectionsFromLogits             local maxima, peak picking over +-12 s, mean label probability
//                                    per segment, infer.py's rules for very short first / last parts
//   snapToBars(sections, Beat 1s)    each boundary moved to the nearest Beat 1
//
// Takes the networks as functions, so it is testable without the models. Background threads only.

#include "separation/planar.h"

#include <functional>
#include <span>
#include <string>
#include <vector>

namespace sinter::analysis {

struct SectionConfig {
    int sampleRate = 24000;
    int melBands = 128;
    int subsample = 4;          // mel frames per encoder frame
    int frontContext = 16;      // mel frames of context each side of a front-end chunk
    int frontChunk = 4000;      // mel frames per front-end run
    int width = 1024;           // values per encoder frame
    int windowSeconds = 420;
    int pieceSeconds = 30;
    double frameRate = 8.333;   // head frames per second
    int localMaximaSize = 3;
    double peakWindowSeconds = 12.0;
    std::vector<std::string> labels{"intro", "verse", "chorus", "bridge", "inst", "outro", "silence", "pre-chorus"};
};

struct Section {
    double start = 0.0;  // seconds
    double end = 0.0;
    std::string label;
};

// One encoder's three networks.
struct EncoderNetworks {
    // wave (N samples at 24 kHz) -> dB mel, row-major [band][frame]; sets `frames`.
    std::function<std::vector<float>(std::span<const float> wave, int& frames)> mel;
    // mel [band][frame] (frames columns) -> [step][width]; sets `steps` (= ceil(frames / 4)).
    std::function<std::vector<float>(std::span<const float> mel, int frames, int& steps)> front;
    // [step][width] -> [step][width] (the hidden state entering Conformer layer 10).
    std::function<std::vector<float>(std::span<const float> hidden, int steps)> encoder;
};

struct SectionNetworks {
    EncoderNetworks muq;
    EncoderNetworks musicfm;
    // embeddings [step][4 * width] -> boundary logits [frame], label logits [frame][label].
    std::function<void(std::span<const float> embeddings, int steps, std::vector<float>& boundary,
                       std::vector<float>& labels)> head;
};

// The front end over `frames` mel frames, config.frontChunk at a time. Returns [step][width].
std::vector<float> frontChunked(const EncoderNetworks& net, std::span<const float> mel, int frames,
                                const SectionConfig& config, int& steps);

// One encoder on mono 24 kHz audio: [step][width].
std::vector<float> embed(const EncoderNetworks& net, std::span<const float> wave, const SectionConfig& config,
                         int& steps);

// Boundary logits [frame] and label logits [frame][label] for the whole song.
void songLogits(std::span<const float> mono, const SectionNetworks& nets, const SectionConfig& config,
                std::vector<double>& boundary, std::vector<double>& labels);

// x where it is the largest within `size` around it (ties keep all), else 0.
std::vector<double> localMaxima(std::span<const double> x, int size);
// Strength at each local maximum over past + 1 + future frames that is above 0; 0 elsewhere.
std::vector<double> peakPicking(std::span<const double> activation, int past, int future);

// infer.py's rules on (time, label) points ending with (duration, "end").
struct SectionPoint {
    double time = 0.0;
    std::string label;
};
std::vector<SectionPoint> ruleCleanup(std::vector<SectionPoint> points);

std::vector<Section> sectionsFromLogits(std::span<const double> boundary, std::span<const double> labels,
                                        const SectionConfig& config);

// The whole chain on mono audio at config.sampleRate.
std::vector<Section> findSections(std::span<const float> mono, const SectionNetworks& nets,
                                  const SectionConfig& config = {});

// Song (any rate, any channels) -> mono at config.sampleRate (channel mean, then resampled).
std::vector<float> sectionInput(const separation::Planar& channels, double sampleRate, const SectionConfig& config = {});

// Sections on the bar grid. Bar k starts at barStarts[k] (a song's Beat 1s); the last bar runs
// to the end of the song.
struct BarSection {
    int startBar = 0;  // first bar of the section
    int endBar = 0;    // one past its last bar
    std::string label;
    int index = 0;     // which of the input sections it is
};

// Each boundary between sections moves to the nearest Beat 1; the first section starts at bar 0
// and the last ends after the last bar. A section that shrinks to nothing is dropped (the one
// after it starts where it would have). Empty if there are no bars.
std::vector<BarSection> snapToBars(std::span<const Section> sections, std::span<const double> barStarts);

}  // namespace sinter::analysis
