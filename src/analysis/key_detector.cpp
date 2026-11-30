#include "analysis/key_detector.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace sinter::analysis {

namespace {

constexpr double kC1 = 32.70319566257483;
constexpr int kBinsPerOctave = 24;
constexpr int kTuningFft = 2048;
constexpr int kTuningHop = 512;

int fftOrder(int n)
{
    int order = 0;
    while ((1 << order) < n) ++order;
    return order;
}

double periodicHann(int i, int n) { return 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / n); }

}  // namespace

std::string keyName(int key)
{
    static const char* const tonics[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    if (key < 0 || key >= 24) return "?";
    return std::string(tonics[key / 2]) + (key % 2 ? " minor" : " major");
}

std::vector<double> tuningPeaks(std::span<const float> x)
{
    const int n = kTuningFft;
    const int bins = n / 2 + 1;
    juce::dsp::FFT fft(fftOrder(n));
    std::vector<float> window(static_cast<size_t>(n)), buffer(2 * static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) window[static_cast<size_t>(i)] = static_cast<float>(periodicHann(i, n));

    const auto length = static_cast<int64_t>(x.size());
    const int frames = static_cast<int>(1 + length / kTuningHop);  // centered, zero padding
    std::vector<double> s(static_cast<size_t>(bins));
    std::vector<double> pitches, mags;
    for (int t = 0; t < frames; ++t) {
        const int64_t start = static_cast<int64_t>(t) * kTuningHop - n / 2;
        for (int i = 0; i < n; ++i) {
            const int64_t at = start + i;
            buffer[static_cast<size_t>(i)] =
                at >= 0 && at < length ? x[static_cast<size_t>(at)] * window[static_cast<size_t>(i)] : 0.0f;
        }
        std::fill(buffer.begin() + n, buffer.end(), 0.0f);
        fft.performRealOnlyForwardTransform(buffer.data(), true);
        double maximum = 0.0;
        for (int k = 0; k < bins; ++k) {
            s[static_cast<size_t>(k)] = std::hypot(static_cast<double>(buffer[2 * static_cast<size_t>(k)]),
                                                   static_cast<double>(buffer[2 * static_cast<size_t>(k) + 1]));
            maximum = std::max(maximum, s[static_cast<size_t>(k)]);
        }
        const double ref = 0.1 * maximum;
        for (int k = 1; k < bins - 1; ++k) {
            const double f = static_cast<double>(k) * kKeySampleRate / n;
            if (f < 150.0 || f >= 4000.0) continue;
            const double c = s[static_cast<size_t>(k)], lo = s[static_cast<size_t>(k) - 1], hi = s[static_cast<size_t>(k) + 1];
            if (!(c > lo && c >= hi && c > ref)) continue;
            const double a = hi + lo - 2.0 * c;
            const double b = 0.5 * (hi - lo);
            const double shift = std::abs(b) < std::abs(a) ? -b / a : 0.0;
            pitches.push_back((k + shift) * kKeySampleRate / n);
            mags.push_back(c + 0.5 * b * shift);
        }
    }
    if (mags.empty()) return {};

    // Keep the peaks at or above the median magnitude (numpy median: mean of the middle two).
    std::vector<double> sorted = mags;
    const size_t m = sorted.size() / 2;
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(m), sorted.end());
    double median = sorted[m];
    if (sorted.size() % 2 == 0) median = 0.5 * (median + *std::max_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(m)));
    std::vector<double> out;
    for (size_t i = 0; i < pitches.size(); ++i)
        if (mags[i] >= median) out.push_back(pitches[i]);
    return out;
}

double pitchTuning(std::span<const double> frequencies, int binsPerOctave)
{
    constexpr int kBins = 100;  // resolution 0.01
    std::array<int, kBins> counts{};
    bool any = false;
    for (const double f : frequencies) {
        if (!(f > 0.0)) continue;
        double r = std::fmod(binsPerOctave * std::log2(f / (440.0 / 16.0)), 1.0);
        if (r < 0.0) r += 1.0;
        if (r >= 0.5) r -= 1.0;
        // numpy.histogram over linspace(-0.5, 0.5, 101): [e_i, e_i+1), the last bin closed.
        int bin = static_cast<int>(std::floor((r + 0.5) * kBins));
        bin = std::clamp(bin, 0, kBins - 1);
        ++counts[static_cast<size_t>(bin)];
        any = true;
    }
    if (!any) return 0.0;
    const auto best = std::max_element(counts.begin(), counts.end()) - counts.begin();
    return -0.5 + static_cast<double>(best) / kBins;
}

double tuningCents(std::span<const float> mono22k)
{
    const auto peaks = tuningPeaks(mono22k);
    return 100.0 * pitchTuning(peaks, 12);
}

CqtKernel::CqtKernel(double tuningBins)
{
    const double fmin = kC1 * std::pow(2.0, -4.0 / 12.0) * std::pow(2.0, tuningBins / kBinsPerOctave);
    const double r = std::pow(2.0, 2.0 / kBinsPerOctave);
    const double alpha = (r - 1.0) / (r + 1.0);
    std::array<double, kCqtBins> freqs{}, lengths{};
    double longest = 0.0;
    for (int b = 0; b < kCqtBins; ++b) {
        freqs[static_cast<size_t>(b)] = fmin * std::pow(2.0, static_cast<double>(b) / kBinsPerOctave);
        lengths[static_cast<size_t>(b)] = (1.0 / alpha) * kKeySampleRate / freqs[static_cast<size_t>(b)];
        longest = std::max(longest, lengths[static_cast<size_t>(b)]);
    }
    const int order = static_cast<int>(std::ceil(std::log2(longest)));
    fftSize_ = 1 << order;
    const int n = fftSize_;
    juce::dsp::FFT fft(order);
    std::vector<juce::dsp::Complex<float>> sig(static_cast<size_t>(n)), spec(static_cast<size_t>(n));
    std::vector<float> mags(static_cast<size_t>(n / 2 + 1)), sorted;

    rows_.resize(kCqtBins);
    scale_.resize(kCqtBins);
    for (int b = 0; b < kCqtBins; ++b) {
        const double length = lengths[static_cast<size_t>(b)];
        const double f = freqs[static_cast<size_t>(b)];
        // librosa.filters.wavelet: phasor over arange(-L//2, L//2), Hann, L1 norm, centered in n.
        const double first = std::floor(-length / 2.0);
        const int m = static_cast<int>(std::ceil(std::floor(length / 2.0) - first));  // numpy arange count
        std::vector<std::complex<double>> w(static_cast<size_t>(m));
        double l1 = 0.0;
        for (int i = 0; i < m; ++i) {
            const double phase = 2.0 * std::numbers::pi * f * (first + i) / kKeySampleRate;
            w[static_cast<size_t>(i)] = std::polar(periodicHann(i, m), phase);
            l1 += std::abs(w[static_cast<size_t>(i)]);
        }
        std::fill(sig.begin(), sig.end(), juce::dsp::Complex<float>{});
        const int start = (n - m) / 2;
        const double gain = length / n / l1;
        for (int i = 0; i < m; ++i)
            sig[static_cast<size_t>(start + i)] = juce::dsp::Complex<float>(w[static_cast<size_t>(i)] * gain);
        fft.perform(sig.data(), spec.data(), false);

        // sparsify_rows(quantile 0.01): drop the smallest values holding 1% of the total.
        double total = 0.0;
        for (int k = 0; k <= n / 2; ++k) {
            mags[static_cast<size_t>(k)] = std::abs(spec[static_cast<size_t>(k)]);
            total += mags[static_cast<size_t>(k)];
        }
        sorted = mags;
        std::sort(sorted.begin(), sorted.end());
        double cumulative = 0.0;
        float threshold = sorted.back();
        for (const float v : sorted) {
            cumulative += v / total;
            if (!(cumulative < 0.01)) {
                threshold = v;
                break;
            }
        }
        int lo = -1, hi = -1;
        for (int k = 0; k <= n / 2; ++k)
            if (mags[static_cast<size_t>(k)] >= threshold) {
                if (lo < 0) lo = k;
                hi = k;
            }
        Row& row = rows_[static_cast<size_t>(b)];
        row.first = lo;
        row.weights.resize(static_cast<size_t>(hi - lo + 1));
        for (int k = lo; k <= hi; ++k)
            row.weights[static_cast<size_t>(k - lo)] =
                mags[static_cast<size_t>(k)] >= threshold ? spec[static_cast<size_t>(k)] : std::complex<float>{};
        scale_[static_cast<size_t>(b)] = static_cast<float>(1.0 / std::sqrt(length));
    }
}

std::vector<float> CqtKernel::transform(std::span<const float> x) const
{
    const int n = fftSize_;
    const auto length = static_cast<int64_t>(x.size());
    const int frames = static_cast<int>(1 + length / kCqtHop);
    juce::dsp::FFT fft(fftOrder(n));
    std::vector<float> buffer(2 * static_cast<size_t>(n));
    std::vector<float> out(static_cast<size_t>(kCqtBins) * frames);
    for (int t = 0; t < frames; ++t) {
        const int64_t start = static_cast<int64_t>(t) * kCqtHop - n / 2;  // centered, zero padding
        for (int i = 0; i < n; ++i) {
            const int64_t at = start + i;
            buffer[static_cast<size_t>(i)] = at >= 0 && at < length ? x[static_cast<size_t>(at)] : 0.0f;
        }
        std::fill(buffer.begin() + n, buffer.end(), 0.0f);
        fft.performRealOnlyForwardTransform(buffer.data(), true);
        const auto* spec = reinterpret_cast<const std::complex<float>*>(buffer.data());
        for (int b = 0; b < kCqtBins; ++b) {
            const Row& row = rows_[static_cast<size_t>(b)];
            std::complex<double> sum = 0.0;
            for (size_t k = 0; k < row.weights.size(); ++k)
                sum += std::complex<double>(row.weights[k]) * std::complex<double>(spec[static_cast<size_t>(row.first) + k]);
            out[static_cast<size_t>(b) * frames + t] =
                static_cast<float>(std::log1p(std::abs(sum) * scale_[static_cast<size_t>(b)]));
        }
    }
    return out;
}

KeyResult detectKey(std::span<const float> mono22k, const KeyNetwork& network)
{
    KeyResult result;
    result.tuningCents = tuningCents(mono22k);
    const CqtKernel kernel(result.tuningCents / 50.0);  // tuned to the semitone (see drone_host.analyze)
    const std::vector<float> cqt = kernel.transform(mono22k);
    const int frames = static_cast<int>(cqt.size() / kCqtBins);
    const std::span<const float> core(cqt.data() + static_cast<size_t>(kCqtPadBins) * frames,
                                      static_cast<size_t>(kCqtCoreBins) * frames);
    const auto logits = network(core, frames);

    const float top = *std::max_element(logits.begin(), logits.end());
    double sum = 0.0;
    for (size_t i = 0; i < 24; ++i) sum += std::exp(static_cast<double>(logits[i] - top));
    for (size_t i = 0; i < 24; ++i)
        result.probabilities[i] = static_cast<float>(std::exp(static_cast<double>(logits[i] - top)) / sum);
    result.key = static_cast<int>(std::max_element(result.probabilities.begin(), result.probabilities.end()) -
                                  result.probabilities.begin());
    result.confidence = result.probabilities[static_cast<size_t>(result.key)];
    return result;
}

}  // namespace sinter::analysis
