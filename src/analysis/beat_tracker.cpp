#include "analysis/beat_tracker.h"

#include "analysis/beat_decoder.h"

#include "audio/audio_file.h"
#include "separation/stft.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace sinter::analysis {

namespace {

constexpr double kMinLogHz = 1000.0;
constexpr double kMinLogMel = 15.0;
const double kLogStep = std::log(6.4) / 27.0;

double hzToMel(double f)
{
    return f >= kMinLogHz ? kMinLogMel + std::log(f / kMinLogHz) / kLogStep : f / (200.0 / 3.0);
}

double melToHz(double m)
{
    return m >= kMinLogMel ? kMinLogHz * std::exp(kLogStep * (m - kMinLogMel)) : m * (200.0 / 3.0);
}

}  // namespace

std::vector<float> melFilterbank(const BeatConfig& c)
{
    const int freqs = c.nfft / 2 + 1;
    const int points = c.mels + 2;
    std::vector<double> fPts(static_cast<size_t>(points));
    const double mMin = hzToMel(c.fMin), mMax = hzToMel(c.fMax);
    for (int i = 0; i < points; ++i) fPts[static_cast<size_t>(i)] = melToHz(mMin + (mMax - mMin) * i / (points - 1));

    std::vector<float> fb(static_cast<size_t>(freqs) * c.mels);
    for (int k = 0; k < freqs; ++k) {
        const double f = static_cast<double>(c.sampleRate / 2) * k / (freqs - 1);
        for (int m = 0; m < c.mels; ++m) {
            const double lo = fPts[static_cast<size_t>(m)], mid = fPts[static_cast<size_t>(m) + 1],
                         hi = fPts[static_cast<size_t>(m) + 2];
            const double down = (f - lo) / (mid - lo);
            const double up = (hi - f) / (hi - mid);
            fb[static_cast<size_t>(k) * c.mels + m] = static_cast<float>(std::max(0.0, std::min(down, up)));
        }
    }
    return fb;
}

std::vector<float> logMel(std::span<const float> mono, const BeatConfig& c)
{
    separation::Stft stft(c.nfft, c.hop, true);
    const int frames = stft.frames(static_cast<int64_t>(mono.size()));
    const int bins = stft.bins();
    std::vector<separation::Complex> z(static_cast<size_t>(bins) * frames);
    stft.forward(mono, z);
    const std::vector<float> fb = melFilterbank(c);

    // Each triangle covers only a few bins: sum over those.
    std::vector<int> first(static_cast<size_t>(c.mels), bins), last(static_cast<size_t>(c.mels), -1);
    for (int k = 0; k < bins; ++k)
        for (int m = 0; m < c.mels; ++m)
            if (fb[static_cast<size_t>(k) * c.mels + m] != 0.0f) {
                first[static_cast<size_t>(m)] = std::min(first[static_cast<size_t>(m)], k);
                last[static_cast<size_t>(m)] = k;
            }

    std::vector<float> out(static_cast<size_t>(frames) * c.mels);
    std::vector<double> magnitude(static_cast<size_t>(bins));
    for (int t = 0; t < frames; ++t) {
        for (int k = 0; k < bins; ++k) magnitude[static_cast<size_t>(k)] = std::abs(z[static_cast<size_t>(k) * frames + t]);
        for (int m = 0; m < c.mels; ++m) {
            double sum = 0.0;
            for (int k = first[static_cast<size_t>(m)]; k <= last[static_cast<size_t>(m)]; ++k)
                sum += magnitude[static_cast<size_t>(k)] * fb[static_cast<size_t>(k) * c.mels + m];
            out[static_cast<size_t>(t) * c.mels + m] = static_cast<float>(std::log1p(c.logMultiplier * sum));
        }
    }
    return out;
}

std::vector<int> beatChunkStarts(int frames, const BeatConfig& c)
{
    const int step = c.chunk - 2 * c.border;
    std::vector<int> starts;
    for (int s = -c.border; s < frames - c.border; s += step) starts.push_back(s);
    if (frames > step && !starts.empty()) starts.back() = frames - (c.chunk - c.border);
    return starts;
}

void frameLogits(std::span<const float> spect, int frames, const BeatNetwork& network, const BeatConfig& c,
                 std::vector<float>& beat, std::vector<float>& downbeat)
{
    const size_t M = static_cast<size_t>(c.mels);
    if (spect.size() != static_cast<size_t>(frames) * M) throw std::invalid_argument("frameLogits: wrong size");
    beat.assign(static_cast<size_t>(frames), -1000.0f);
    downbeat.assign(static_cast<size_t>(frames), -1000.0f);

    const auto starts = beatChunkStarts(frames, c);
    std::vector<float> input, b, d;
    // Earlier chunks win where chunks overlap: run them last.
    for (auto it = starts.rbegin(); it != starts.rend(); ++it) {
        const int start = *it;
        const int lo = std::max(start, 0), hi = std::min(start + c.chunk, frames);
        const int left = std::max(0, -start);
        const int right = std::max(0, std::min(c.border, start + c.chunk - frames));
        const int length = left + (hi - lo) + right;
        input.assign(static_cast<size_t>(length) * M, 0.0f);
        std::copy(spect.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(lo) * M),
                  spect.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(hi) * M),
                  input.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(left) * M));
        network(input, length, b, d);
        if (static_cast<int>(b.size()) != length || static_cast<int>(d.size()) != length)
            throw std::runtime_error("beat network returned the wrong number of frames");

        // Drop the borders; copy what falls inside the song.
        for (int i = c.border; i < length - c.border; ++i) {
            const int frame = start + i;
            if (frame < 0 || frame >= frames) continue;
            beat[static_cast<size_t>(frame)] = b[static_cast<size_t>(i)];
            downbeat[static_cast<size_t>(frame)] = d[static_cast<size_t>(i)];
        }
    }
}

std::vector<double> pickPeaks(std::span<const float> logits)
{
    const int n = static_cast<int>(logits.size());
    std::vector<int> peaks;
    for (int i = 0; i < n; ++i) {
        const float v = logits[static_cast<size_t>(i)];
        if (!(v > 0.0f)) continue;
        bool isMax = true;
        for (int j = std::max(0, i - 3); j <= std::min(n - 1, i + 3) && isMax; ++j)
            if (logits[static_cast<size_t>(j)] > v) isMax = false;
        if (isMax) peaks.push_back(i);
    }
    std::vector<double> result;
    if (peaks.empty()) return result;
    double p = peaks[0];
    int count = 1;
    for (size_t k = 1; k < peaks.size(); ++k) {
        const double p2 = peaks[k];
        if (p2 - p <= 1.0) {
            ++count;
            p += (p2 - p) / count;
        } else {
            result.push_back(p);
            p = p2;
            count = 1;
        }
    }
    result.push_back(p);
    return result;
}

Beats beatsFromLogits(std::span<const float> beat, std::span<const float> downbeat, const BeatConfig& c)
{
    Beats out;
    for (double f : pickPeaks(beat)) out.beats.push_back(f / c.fps());
    for (double f : pickPeaks(downbeat)) {
        double t = f / c.fps();
        if (!out.beats.empty()) {
            // The nearest beat (the first one on a tie, like numpy argmin).
            double best = out.beats[0];
            for (double b : out.beats)
                if (std::abs(b - t) < std::abs(best - t)) best = b;
            t = best;
        }
        out.downbeats.push_back(t);
    }
    std::sort(out.downbeats.begin(), out.downbeats.end());
    out.downbeats.erase(std::unique(out.downbeats.begin(), out.downbeats.end()), out.downbeats.end());
    return out;
}

Beats trackBeats(std::span<const float> mono, const BeatNetwork& network, const BeatConfig& c)
{
    const std::vector<float> spect = logMel(mono, c);
    const int frames = static_cast<int>(spect.size() / static_cast<size_t>(c.mels));
    std::vector<float> beat, downbeat;
    frameLogits(spect, frames, network, c, beat, downbeat);
    return c.decode ? decodeFromLogits(beat, downbeat, c) : beatsFromLogits(beat, downbeat, c);
}

Beats decodeFromLogits(std::span<const float> beat, std::span<const float> downbeat, const BeatConfig& c)
{
    auto sigmoid = [](std::span<const float> x) {
        std::vector<double> p(x.size());
        for (size_t i = 0; i < x.size(); ++i) p[i] = 1.0 / (1.0 + std::exp(-static_cast<double>(x[i])));
        return p;
    };
    DecoderConfig dc;
    dc.fps = c.fps();
    DecodedBeats d = decodeBeats(sigmoid(beat), sigmoid(downbeat), dc);
    return Beats{std::move(d.beats), std::move(d.downbeats)};
}

std::vector<float> beatInput(const separation::Planar& channels, double sampleRate, const BeatConfig& c)
{
    if (channels.empty()) return {};
    AudioData mono;
    mono.sampleRate = sampleRate;
    mono.channels.assign(1, std::vector<float>(channels[0].size(), 0.0f));
    const float scale = 1.0f / static_cast<float>(channels.size());
    for (const auto& channel : channels)
        for (size_t i = 0; i < channel.size(); ++i) mono.channels[0][i] += channel[i] * scale;
    AudioData resampled = resample(mono, c.sampleRate);
    return std::move(resampled.channels[0]);
}

double medianBpm(std::span<const double> beats)
{
    if (beats.size() < 2) return 0.0;
    std::vector<double> d;
    for (size_t i = 1; i < beats.size(); ++i) d.push_back(beats[i] - beats[i - 1]);
    std::sort(d.begin(), d.end());
    const size_t n = d.size();
    const double median = n % 2 ? d[n / 2] : 0.5 * (d[n / 2 - 1] + d[n / 2]);
    return median > 0.0 ? 60.0 / median : 0.0;
}

BeatQuality beatQuality(std::span<const double> beats, std::span<const std::int32_t> downbeatIndices)
{
    BeatQuality q;
    if (beats.size() >= 3) {
        std::vector<double> gaps;
        for (size_t i = 1; i < beats.size(); ++i) gaps.push_back(beats[i] - beats[i - 1]);
        std::vector<double> sorted = gaps;
        std::sort(sorted.begin(), sorted.end());
        const size_t n = sorted.size();
        const double median = n % 2 ? sorted[n / 2] : 0.5 * (sorted[n / 2 - 1] + sorted[n / 2]);
        size_t odd = 0;
        for (double g : gaps) odd += std::abs(g - median) > 0.15 * median;
        q.oddGaps = static_cast<double>(odd) / static_cast<double>(gaps.size());
    }
    if (downbeatIndices.size() >= 2) {
        std::vector<int> counts;
        for (size_t i = 1; i < downbeatIndices.size(); ++i) counts.push_back(downbeatIndices[i] - downbeatIndices[i - 1]);
        std::vector<int> histogram(static_cast<size_t>(*std::max_element(counts.begin(), counts.end())) + 1, 0);
        for (int c : counts) ++histogram[static_cast<size_t>(std::max(c, 0))];
        q.beatsPerBar = static_cast<int>(std::max_element(histogram.begin(), histogram.end()) - histogram.begin());
        q.irregularBars = 1.0 - static_cast<double>(histogram[static_cast<size_t>(q.beatsPerBar)]) / static_cast<double>(counts.size());
    }
    q.shaky = q.oddGaps > 0.05 || q.irregularBars > 0.05;
    return q;
}

}  // namespace sinter::analysis
