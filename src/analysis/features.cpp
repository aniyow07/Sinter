#include "analysis/features.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sinter::analysis {

namespace {

constexpr int kFftOrder = 12;  // 4096 samples: 10.8 Hz bins at 44.1 kHz, fine enough for the 60 Hz edge
constexpr int kFft = 1 << kFftOrder;
constexpr int kHop = kFft / 4;

// Power below this (about -150 dB) counts as silence.
constexpr double kSilentPower = 1e-15;

}  // namespace

FeatureFrames measureFeatures(std::span<const std::vector<float>> channels, double sampleRate)
{
    FeatureFrames out;
    out.version = kFeatureVersion;
    if (channels.empty() || channels[0].empty() || !(sampleRate > 0.0)) return out;
    const auto length = static_cast<std::int64_t>(channels[0].size());
    const double seconds = static_cast<double>(length) / sampleRate;
    const int frames = std::max(1, static_cast<int>(std::ceil(seconds / kFeatureHopSeconds)));

    // Which band each FFT bin adds to (DC left out).
    const int bins = kFft / 2 + 1;
    std::vector<int> bandOf(static_cast<size_t>(bins), -1);
    for (int k = 1; k < bins; ++k) {
        const double hz = k * sampleRate / kFft;
        int band = 0;
        while (band + 1 < kFeatureBands && hz >= kFeatureBandStarts[static_cast<size_t>(band) + 1]) ++band;
        bandOf[static_cast<size_t>(k)] = band;
    }

    // Periodic Hann. With this scale a frame's band powers add up to its mean square (Parseval).
    std::vector<float> window(kFft);
    double windowEnergy = 0.0;
    for (int i = 0; i < kFft; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / kFft);
        window[static_cast<size_t>(i)] = static_cast<float>(w);
        windowEnergy += w * w;
    }
    const double scale = 1.0 / (static_cast<double>(kFft) * windowEnergy * static_cast<double>(channels.size()));

    std::vector<double> sum(static_cast<size_t>(frames) * kFeatureBands, 0.0);
    std::vector<int> count(static_cast<size_t>(frames), 0);
    juce::dsp::FFT fft(kFftOrder);
    std::vector<float> buffer(2 * static_cast<size_t>(kFft));

    // Windows start at every hop, the first centred on sample 0 (zeros outside the audio).
    for (std::int64_t centre = 0; centre < length; centre += kHop) {
        const int frame = std::min(frames - 1, static_cast<int>(static_cast<double>(centre) / sampleRate / kFeatureHopSeconds));
        double* bands = &sum[static_cast<size_t>(frame) * kFeatureBands];
        for (const auto& channel : channels) {
            const std::int64_t start = centre - kFft / 2;
            for (int i = 0; i < kFft; ++i) {
                const std::int64_t at = start + i;
                buffer[static_cast<size_t>(i)] =
                    at >= 0 && at < length ? channel[static_cast<size_t>(at)] * window[static_cast<size_t>(i)] : 0.0f;
            }
            std::fill(buffer.begin() + kFft, buffer.end(), 0.0f);
            fft.performRealOnlyForwardTransform(buffer.data(), true);
            for (int k = 1; k < bins; ++k) {
                const double re = buffer[2 * static_cast<size_t>(k)], im = buffer[2 * static_cast<size_t>(k) + 1];
                const double twoSided = k == bins - 1 ? 1.0 : 2.0;  // the other half of the spectrum
                bands[bandOf[static_cast<size_t>(k)]] += twoSided * (re * re + im * im) * scale;
            }
        }
        ++count[static_cast<size_t>(frame)];
    }

    out.power.resize(sum.size());
    for (int f = 0; f < frames; ++f)
        for (int b = 0; b < kFeatureBands; ++b) {
            const auto i = static_cast<size_t>(f) * kFeatureBands + static_cast<size_t>(b);
            const int n = count[static_cast<size_t>(f)];
            out.power[i] = n > 0 ? static_cast<float>(sum[i] / n) : 0.0f;
        }
    return out;
}

FeatureSummary summarize(const FeatureFrames& frames, double start, double end, float gain)
{
    FeatureSummary out;
    const int n = frames.frames();
    if (n == 0 || !(frames.hopSeconds > 0.0f)) return out;
    const double hop = frames.hopSeconds;
    // Frame f covers [f * hop, (f + 1) * hop); take those whose middle is in [start, end).
    int first = static_cast<int>(std::ceil(start / hop - 0.5));
    int last = static_cast<int>(std::ceil(end / hop - 0.5));  // one past
    first = std::clamp(first, 0, n);
    last = std::clamp(last, 0, n);
    if (last <= first) {  // shorter than a frame: the frame it falls in
        first = std::clamp(static_cast<int>(std::floor(std::max(0.0, start) / hop)), 0, n - 1);
        last = first + 1;
    }

    std::array<double, kFeatureBands> bands{};
    for (int f = first; f < last; ++f)
        for (int b = 0; b < kFeatureBands; ++b)
            bands[static_cast<size_t>(b)] += frames.power[static_cast<size_t>(f) * kFeatureBands + static_cast<size_t>(b)];
    double total = 0.0;
    for (const double p : bands) total += p;
    const double mean = total / (last - first) * static_cast<double>(gain) * static_cast<double>(gain);
    if (!(mean > kSilentPower)) return out;
    out.energyDb = 10.0 * std::log10(mean);
    for (int b = 0; b < kFeatureBands; ++b)
        out.balance[static_cast<size_t>(b)] = static_cast<float>(bands[static_cast<size_t>(b)] / total);
    return out;
}

}  // namespace sinter::analysis
