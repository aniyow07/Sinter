#include "separation/roformer.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace sinter::separation {

std::vector<float> hammingWindow(int n)
{
    std::vector<float> w(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
        w[static_cast<size_t>(i)] = static_cast<float>(0.54 - 0.46 * std::cos(2.0 * std::numbers::pi * i / (n - 1)));
    return w;
}

std::vector<int64_t> roformerChunkStarts(int64_t length, int64_t chunk, int64_t step)
{
    std::vector<int64_t> starts;
    for (int64_t offset = 0; offset < length; offset += step) {
        if (offset + chunk >= length) {
            const int64_t tail = std::max<int64_t>(length - chunk, 0);
            if (starts.empty() || starts.back() != tail) starts.push_back(tail);
            break;
        }
        starts.push_back(offset);
    }
    return starts;
}

RoformerChunk::RoformerChunk(const RoformerConfig& config)
    : config_(config), stft_(config.nfft, config.hop, false)
{
    if (stft_.frames(config.chunkSamples()) != config.frames)
        throw std::invalid_argument("RoformerConfig: frames do not match chunk length");
}

void RoformerChunk::features(std::span<const float> chunk, std::vector<float>& features)
{
    const int S = config_.channels, F = config_.bins(), T = config_.frames;
    const size_t L = static_cast<size_t>(config_.chunkSamples());
    if (chunk.size() != L * S) throw std::invalid_argument("RoformerChunk::features: wrong chunk size");

    const size_t perChannel = static_cast<size_t>(F) * T;
    spectrum_.resize(perChannel * S);
    for (int s = 0; s < S; ++s)
        stft_.forward(chunk.subspan(L * s, L), std::span(spectrum_).subspan(perChannel * s, perChannel));

    // (S, F, T) complex -> (T, F, S, 2) real
    features.resize(static_cast<size_t>(T) * F * S * 2);
    for (int s = 0; s < S; ++s)
        for (int f = 0; f < F; ++f)
            for (int t = 0; t < T; ++t) {
                const Complex c = spectrum_[perChannel * s + static_cast<size_t>(f) * T + t];
                const size_t k = ((static_cast<size_t>(t) * F + f) * S + s) * 2;
                features[k] = c.real();
                features[k + 1] = c.imag();
            }
}

void RoformerChunk::applyMask(std::span<const float> mask, std::span<float> out)
{
    const int S = config_.channels, F = config_.bins(), T = config_.frames;
    const size_t L = static_cast<size_t>(config_.chunkSamples());
    if (mask.size() != static_cast<size_t>(T) * F * S * 2 || out.size() != L * S)
        throw std::invalid_argument("RoformerChunk::applyMask: wrong size");

    const size_t perChannel = static_cast<size_t>(F) * T;
    masked_.resize(perChannel);
    for (int s = 0; s < S; ++s) {
        for (int f = 0; f < F; ++f)
            for (int t = 0; t < T; ++t) {
                const size_t k = ((static_cast<size_t>(t) * F + f) * S + s) * 2;
                const size_t i = static_cast<size_t>(f) * T + t;
                masked_[i] = spectrum_[perChannel * s + i] * Complex(mask[k], mask[k + 1]);
            }
        stft_.inverse(masked_, T, out.subspan(L * s, L));
    }
}

bool separateRoformer(const Planar& mix, const RoformerNetwork& network, const RoformerConfig& config,
                      Planar& vocals, const Progress& progress)
{
    const int S = config.channels;
    if (static_cast<int>(mix.size()) != S) throw std::invalid_argument("separateRoformer: wrong channel count");
    const int64_t length = static_cast<int64_t>(mix[0].size());
    const int64_t chunk = config.chunkSamples();
    const int64_t padded = std::max(length, chunk);

    float peak = 0.0f;
    for (const auto& channel : mix)
        for (float v : channel) peak = std::max(peak, std::abs(v));
    const double gain = peak > config.inputPeak ? config.inputPeak / static_cast<double>(peak) : 1.0;

    const std::vector<float> window = hammingWindow(static_cast<int>(chunk));
    Planar out(static_cast<size_t>(S), std::vector<float>(static_cast<size_t>(padded), 0.0f));
    std::vector<float> counter(static_cast<size_t>(padded), 0.0f);

    RoformerChunk worker(config);
    std::vector<float> part(static_cast<size_t>(chunk * S)), features, mask, result(part.size());
    const auto starts = roformerChunkStarts(padded, chunk, config.step());
    for (size_t n = 0; n < starts.size(); ++n) {
        const int64_t start = starts[n];
        for (int s = 0; s < S; ++s)
            for (int64_t i = 0; i < chunk; ++i) {
                const int64_t j = start + i;
                part[static_cast<size_t>(s * chunk + i)] =
                    j < length ? static_cast<float>(mix[static_cast<size_t>(s)][static_cast<size_t>(j)] * gain) : 0.0f;
            }
        worker.features(part, features);
        network(features, mask);
        worker.applyMask(mask, result);
        for (int64_t i = 0; i < chunk; ++i) {
            const float w = window[static_cast<size_t>(i)];
            for (int s = 0; s < S; ++s)
                out[static_cast<size_t>(s)][static_cast<size_t>(start + i)] += result[static_cast<size_t>(s * chunk + i)] * w;
            counter[static_cast<size_t>(start + i)] += w;
        }
        if (progress && !progress(static_cast<int>(n + 1), static_cast<int>(starts.size()))) return false;
    }

    vocals.assign(static_cast<size_t>(S), std::vector<float>(static_cast<size_t>(length)));
    for (int s = 0; s < S; ++s)
        for (int64_t i = 0; i < length; ++i)
            vocals[static_cast<size_t>(s)][static_cast<size_t>(i)] = static_cast<float>(
                out[static_cast<size_t>(s)][static_cast<size_t>(i)] /
                std::max(static_cast<double>(counter[static_cast<size_t>(i)]), 1e-10) / gain);
    return true;
}

}  // namespace sinter::separation
