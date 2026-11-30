#include "separation/demucs.h"

#include <algorithm>
#include <stdexcept>

namespace sinter::separation {

std::vector<DemucsChunkPlacement> demucsChunkPlacements(int64_t length, const DemucsConfig& config)
{
    std::vector<DemucsChunkPlacement> result;
    const int64_t seg = config.segmentSamples;
    for (int64_t offset = 0; offset < length; offset += config.stride()) {
        const int64_t valid = std::min(seg, length - offset);
        const int64_t delta = seg - valid;
        result.push_back({offset, offset - delta / 2, static_cast<int>(valid), static_cast<int>(delta / 2)});
    }
    return result;
}

std::vector<float> demucsTransitionWeight(int seg)
{
    std::vector<float> w(static_cast<size_t>(seg));
    const int half = seg / 2;
    for (int i = 0; i < half; ++i) w[static_cast<size_t>(i)] = static_cast<float>(i + 1);
    for (int i = half; i < seg; ++i) w[static_cast<size_t>(i)] = static_cast<float>(seg - i);
    const float peak = *std::max_element(w.begin(), w.end());
    for (float& v : w) v /= peak;
    return w;
}

DemucsChunk::DemucsChunk(const DemucsConfig& config) : config_(config), stft_(config.nfft, config.hop, true) {}

void DemucsChunk::inputs(std::span<const float> chunk, std::vector<float>& mag)
{
    const int C = config_.channels, F = config_.bins(), T = config_.frames(), hop = config_.hop;
    const size_t L = static_cast<size_t>(config_.segmentSamples);
    if (chunk.size() != L * C) throw std::invalid_argument("DemucsChunk::inputs: wrong chunk size");

    // HTDemucs._spec: reflect-pad by 1.5 hops (plus up to a whole number of hops), STFT,
    // drop the Nyquist bin and the 2 frames at each side.
    const int pad = hop / 2 * 3;
    const int extra = T * hop - static_cast<int>(L);
    const int fullFrames = T + 4;
    const int fullBins = stft_.bins();
    mag.resize(static_cast<size_t>(2 * C) * F * T);
    for (int c = 0; c < C; ++c) {
        reflectPad(chunk.subspan(L * c, L), pad, pad + extra, padded_);
        spectrum_.resize(static_cast<size_t>(fullBins) * fullFrames);
        if (stft_.frames(static_cast<int64_t>(padded_.size())) != fullFrames)
            throw std::logic_error("DemucsChunk::inputs: unexpected frame count");
        stft_.forward(padded_, spectrum_);
        float* re = mag.data() + static_cast<size_t>(2 * c) * F * T;
        float* im = re + static_cast<size_t>(F) * T;
        for (int f = 0; f < F; ++f)
            for (int t = 0; t < T; ++t) {
                const Complex z = spectrum_[static_cast<size_t>(f) * fullFrames + t + 2];
                re[static_cast<size_t>(f) * T + t] = z.real();
                im[static_cast<size_t>(f) * T + t] = z.imag();
            }
    }
}

void DemucsChunk::outputs(std::span<const float> freqOut, std::span<const float> timeOut, std::vector<float>& stems)
{
    const int C = config_.channels, F = config_.bins(), T = config_.frames(), hop = config_.hop;
    const int S = static_cast<int>(config_.sources.size());
    const size_t L = static_cast<size_t>(config_.segmentSamples);
    if (freqOut.size() != static_cast<size_t>(S) * 2 * C * F * T || timeOut.size() != static_cast<size_t>(S) * C * L)
        throw std::invalid_argument("DemucsChunk::outputs: wrong size");

    // HTDemucs._ispec: restore the Nyquist bin and 2 frames at each side (zeros), iSTFT,
    // then cut the 1.5-hop padding.
    const int pad = hop / 2 * 3;
    const int fullFrames = T + 4;
    const int fullBins = stft_.bins();
    audio_.resize(static_cast<size_t>(hop) * T + 2 * static_cast<size_t>(pad));
    stems.resize(static_cast<size_t>(S) * C * L);
    for (int s = 0; s < S; ++s)
        for (int c = 0; c < C; ++c) {
            spectrum_.resize(static_cast<size_t>(fullBins) * fullFrames);
            std::fill(spectrum_.begin(), spectrum_.end(), Complex{});
            const float* re = freqOut.data() + (static_cast<size_t>(s) * 2 * C + 2 * c) * F * T;
            const float* im = re + static_cast<size_t>(F) * T;
            for (int f = 0; f < F; ++f)
                for (int t = 0; t < T; ++t)
                    spectrum_[static_cast<size_t>(f) * fullFrames + t + 2] =
                        Complex(re[static_cast<size_t>(f) * T + t], im[static_cast<size_t>(f) * T + t]);
            stft_.inverse(spectrum_, fullFrames, audio_);
            const float* time = timeOut.data() + (static_cast<size_t>(s) * C + c) * L;
            float* dst = stems.data() + (static_cast<size_t>(s) * C + c) * L;
            for (size_t i = 0; i < L; ++i) dst[i] = audio_[pad + i] + time[i];
        }
}

bool separateDemucs(const Planar& mix, const DemucsNetwork& network, const DemucsConfig& config,
                    std::vector<Planar>& stems, const Progress& progress)
{
    const int C = config.channels;
    const int S = static_cast<int>(config.sources.size());
    if (static_cast<int>(mix.size()) != C) throw std::invalid_argument("separateDemucs: wrong channel count");
    const int64_t length = static_cast<int64_t>(mix[0].size());
    const size_t seg = static_cast<size_t>(config.segmentSamples);

    stems.assign(static_cast<size_t>(S), Planar(static_cast<size_t>(C), std::vector<float>(static_cast<size_t>(length), 0.0f)));
    std::vector<float> weightSum(static_cast<size_t>(length), 0.0f);
    const std::vector<float> weight = demucsTransitionWeight(config.segmentSamples);

    DemucsChunk worker(config);
    std::vector<float> input(seg * C), mag, freqOut, timeOut, chunkStems;
    const auto placements = demucsChunkPlacements(length, config);
    for (size_t n = 0; n < placements.size(); ++n) {
        const auto& p = placements[n];
        for (int c = 0; c < C; ++c)
            for (size_t i = 0; i < seg; ++i) {
                const int64_t j = p.inputStart + static_cast<int64_t>(i);
                input[seg * c + i] = (j >= 0 && j < length) ? mix[static_cast<size_t>(c)][static_cast<size_t>(j)] : 0.0f;
            }
        worker.inputs(input, mag);
        network(input, mag, freqOut, timeOut);
        worker.outputs(freqOut, timeOut, chunkStems);
        for (int s = 0; s < S; ++s)
            for (int c = 0; c < C; ++c) {
                const float* src = chunkStems.data() + (static_cast<size_t>(s) * C + c) * seg + p.trim;
                float* dst = stems[static_cast<size_t>(s)][static_cast<size_t>(c)].data() + p.offset;
                for (int i = 0; i < p.valid; ++i) dst[i] += weight[static_cast<size_t>(i)] * src[i];
            }
        for (int i = 0; i < p.valid; ++i) weightSum[static_cast<size_t>(p.offset + i)] += weight[static_cast<size_t>(i)];
        if (progress && !progress(static_cast<int>(n + 1), static_cast<int>(placements.size()))) return false;
    }

    for (auto& stem : stems)
        for (auto& channel : stem)
            for (int64_t i = 0; i < length; ++i) channel[static_cast<size_t>(i)] /= weightSum[static_cast<size_t>(i)];
    return true;
}

}  // namespace sinter::separation
